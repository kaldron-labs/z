//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <etherfabric/capabilities.h>

#include <zof/ZmAssert.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZpktNif.hh>

#include "ZpktSfNif.hh"

namespace Zpkt::Sf {

static ZeException deviceError(const char *operation, int code)
{
  return ZeEXCEPT(Error, "Zpkt.Sf", ([operation, code](auto &s) {
    s << operation << ": " << ZeError{code};
  }));
}

// A virtual function or a function with active VFs cannot be assumed
// to be the sole consumer of the physical wire.
static int dedicatedPort(ZuCSpan name)
{
  char path[PATH_MAX];
  int n = snprintf(path, sizeof(path), "/sys/class/net/%.*s/device", int(name.length()),
    name.data());
  if (n < 0 || size_t(n) >= sizeof(path)) return EINVAL;
  int fd = ::open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return errno;
  int result = 0;
  char target[1];
  if (::readlinkat(fd, "physfn", target, sizeof(target)) >= 0) result = EOPNOTSUPP;
  else if (errno != ENOENT) result = errno;
  if (!result) {
    int vfs = ::openat(fd, "sriov_numvfs", O_RDONLY | O_CLOEXEC);
    if (vfs < 0) {
      if (errno != ENOENT) result = errno;
    } else {
      char value[32];
      ssize_t count = ::read(vfs, value, sizeof(value));
      if (count < 0) result = errno;
      else if (count != 2 || value[0] != '0' || value[1] != '\n') result = EOPNOTSUPP;
      ::close(vfs);
    }
  }
  if (!result) {
    int net = ::openat(fd, "net", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (net < 0) result = errno;
    else if (auto dir = ::fdopendir(net)) {
      for (;;) {
	errno = 0;
	auto entry = ::readdir(dir);
	if (!entry) { result = errno; break; }
	if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
	if (name != entry->d_name) { result = EOPNOTSUPP; break; }
      }
      ::closedir(dir);
    } else {
      result = errno;
      ::close(net);
    }
  }
  ::close(fd);
  return result;
}

OpenedPort Nif::openPort(ZuCSpan name, const NifCf &config, const NifInfo &info)
{
  if (!info.ifindex || info.ifindex > INT_MAX || !info.mtu || info.mtu > UINT16_MAX)
    throw deviceError("validate Solarflare interface geometry", EINVAL);
  if (auto flags = getenv("EF_VI_PD_FLAGS"); flags && *flags)
    throw deviceError("unset EF_VI_PD_FLAGS and configure datapath instead", EINVAL);
  OpenedPort port;
  if (int rc = ef_driver_open(&port.driver); rc < 0)
    throw deviceError("open ef_vi driver", -rc);
  auto fail = [&port](const char *op, int code, bool pdOpen = false) {
    if (pdOpen) ef_pd_free(&port.pd, port.driver);
    ef_driver_close(port.driver);
    throw deviceError(op, code);
  };
  unsigned long datapaths = 0;
  int rc = ef_vi_capabilities_get(
    port.driver, int(info.ifindex), EF_VI_CAP_EXTRA_DATAPATHS, &datapaths);
  if (rc < 0 && rc != -EOPNOTSUPP && rc != -ENOSYS)
    fail("query ef_vi extra datapaths", -rc);
  const bool express = config.datapath == "express";
  if (express && (rc < 0 || !(datapaths & EF_VI_EXTRA_DATAPATH_EXPRESS)))
    fail("require ef_vi Express datapath", EOPNOTSUPP);
  rc = ef_pd_alloc(
    &port.pd, port.driver, int(info.ifindex), express ? EF_PD_EXPRESS : EF_PD_DEFAULT);
  if (rc < 0) fail("allocate ef_vi protection domain", -rc);
  if (bool(port.pd.pd_flags & EF_PD_EXPRESS) != express)
    fail("verify effective ef_vi protection domain datapath", EOPNOTSUPP, true);
  if (rc = dedicatedPort(name); rc)
    fail("require a dedicated Solarflare capture port", rc, true);
  port.ingress = nifClaimIngress(info.ifindex);
  if (port.ingress < 0) fail("claim Solarflare netdev ingress", -port.ingress, true);
  return port;
}

Nif::Nif(ZiMultiplex *mx, const NifCf &config, const NifInfo &info, OpenedPort port) :
  Zpkt::Nif{mx, info}, m_config{config},
  m_pd{port.pd}, m_driver{port.driver}, m_ingressFD{port.ingress},
  m_physical{port.driver >= 0}, m_pdOpen{m_physical}
{
  ZmAssert_(mx && mx->state() == ZmEngineState::Stopped);
  if (m_physical) rxQueues(1);
  else nifInfo({0, 1500, 1, {0x02, 0, 0, 0, 0, 1}});
}

Nif::~Nif()
{
  ZmAssert_(state() == ZmEngineState::Stopped);
  if (mx()) final();
  ZmAssert_(!mx());
}

ZmRef<Zi::IOBufPool> Nif::bufPool(
  Zi::IOBufType::T type, unsigned count, unsigned size,
  unsigned headRoom, unsigned tailRoom, unsigned align)
{
  return new BufPool{type, count, size, headRoom, tailRoom, align};
}

void Nif::reserveTxPools(ZuSpan<Zi::IOBufPool *const> pools)
{
  ZmAssert_(mx() && state() == ZmEngineState::Stopped && !allocated());
  m_reserves.null();
  for (auto pool : pools) {
    auto native = dynamic_cast<BufPool *>(pool);
    ZmAssert_(native && (native->type == Zi::IOBufType::TxTCP ||
      native->type == Zi::IOBufType::TxUDP));
    m_reserves.push(ZmRef<BufPool>{native});
  }
}

Nif::Result Nif::alloc(Zi::IOBufPool *rxPool, const Zi::IOBufPoolList &txPools)
{
  if (!mx() || m_finalizing || state() != ZmEngineState::Stopped)
    return deviceError("allocate Solarflare packet pools while stopped", EBUSY);
  bool hadPools = allocated();
  if (!hadPools && m_physical && !m_queue.opened()) {
    if (int rc = m_queue.close())
      return deviceError("close partial Solarflare VI allocation", rc);
    if (int rc = m_queue.open(m_pd, m_driver, m_config, mtu() + 22))
      return deviceError("allocate dormant Solarflare Rx and Tx VIs", rc);
  }
  auto dma = m_physical ? m_queue.dma() : DmaConfig{};
  auto result = m_pools.alloc(rxPool, txPools, m_reserves, mtu(), dma);
  if (!hadPools && result.is<void>()) {
    m_txDma = dma.txDma;
    m_pools.rx()->returned([this] { returned(); });
  }
  return result;
}

void Nif::final()
{
  ZmAssert_(state() == ZmEngineState::Stopped);
  if (!mx()) return;
  if (m_cleanup) {
    if (!mx()->running()) {
      error(deviceError("Solarflare stop retry requires a running mux", EBUSY));
      return;
    }
    stop();
    if (m_cleanup) return;
  }
  ZmGuard guard(m_observe);
  if (int rc = m_queue.close()) { error(deviceError("free Solarflare VIs", rc)); return; }
  m_steering = 0;
  if (!m_pools.released()) {
    error(deviceError("Solarflare packet buffers still held", EBUSY));
    return;
  }
  m_finalizing = true;
  auto result = m_pools.final();
  if (result.is<ZeException>()) { error(ZuMv(result).p<ZeException>()); return; }
  if (m_pdOpen) {
    if (int rc = ef_pd_free(&m_pd, m_driver); rc < 0) {
      error(deviceError("release ef_vi protection domain", -rc));
      return;
    }
    m_pdOpen = false;
  }
  if (m_driver >= 0) {
    int rc = ef_driver_close(m_driver);
    m_driver = -1;
    if (rc < 0) { error(deviceError("close ef_vi driver", -rc)); return; }
  }
  if (m_ingressFD >= 0) { ::close(m_ingressFD); m_ingressFD = -1; }
  m_reserves.null();
  resetInfo();
  error({});
  final_();
}

int Nif::activate()
{
  auto &pool = *m_pools.rx();
  if (!m_physical) return m_loop.start(pool, m_config.rxDepth, m_config.txDepth);
  if (m_cleanup) return EBUSY;
  if (!m_queue.opened())
    if (int rc = m_queue.open(m_pd, m_driver, m_config, mtu() + 22)) {
      m_cleanup = m_queue.cleanupPending();
      return rc;
    }
  int rc = m_queue.dma().txDma != m_txDma ? EOPNOTSUPP :
    m_queue.prepare(pool, m_pools.txCapacity());
  if (!rc) rc = m_queue.steer(bool(m_config.rxInterval));
  m_steering = m_queue.steered();
  if (!rc) return 0;
  int cleanup = m_queue.flushRx(&pool);
  if (!cleanup) cleanup = m_queue.close();
  m_cleanup = bool(cleanup);
  if (cleanup) ZiLogEvent(deviceError("clean up failed Solarflare start", cleanup));
  return rc;
}

void Nif::start_()
{
  if (m_cleanup) {
    clearCallbacks();
    Engine::started(false);
    return;
  }
  error({});
  if (!mx() || m_finalizing || !mx()->running() || !allocated() || !receiving()) {
    error(deviceError("start requires allocated pools, a running mux and Rx callback", EINVAL));
  } else if (int fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC); fd < 0) {
    error(deviceError("create Solarflare wake eventfd", errno));
  } else {
    wakeFD(fd);
    if (int rc = activate()) {
      auto operation = m_physical ?
	"activate Solarflare VIs and promiscuous port sniff" : "start Solarflare software loop";
      error(deviceError(operation, rc));
      closeWake();
    } else {
      resetWake();
      zeroCopy(m_physical && m_queue.zeroCopy());
      {
	ZmGuard guard(m_observe);
	m_rxMode = m_physical ? m_queue.rxMode() : "Zpkt copy";
	m_txMode = m_physical ? m_queue.txMode() : "Zpkt copy";
      }
      m_waitMode = !m_config.rxInterval ? 3 : !m_physical ? 0 : m_queue.fd() >= 0 ? 1 : 2;
      m_rxDepth = m_physical ? m_queue.rxDepth() : m_config.rxDepth;
      m_txDepth = m_physical ? m_queue.txDepth() : m_config.txDepth;
      m_starved = m_badFrames = m_unresolved = 0;
      m_runningCallbacks = true;
      m_serviceError = 0;
      m_rxPackets = m_rxBytes = m_discards = 0;
      m_txPackets = m_txBytes = m_txRetired = m_txRetiredBytes = 0;
      m_txPending = 0;
      m_txStopDeadline = {};
      m_gate = ((m_gate.load_() & RunMask) + RunStep) | Ready;
      Engine::started(true);
      return;
    }
  }
  clearCallbacks();
  Engine::started(false);
}

void Nif::stop_()
{
  m_gate.xchAnd(~uint64_t(Ready));
  signal();
  drainRun([this](bool ok) {
    if (ok && m_serviceError) ok = false;
    m_stopOK = ok;
    finishStop();
  });
}

bool Nif::retryStop(StartFn &done)
{
  if (!m_cleanup) return false;
  if (!mx()->running()) {
    error(deviceError("Solarflare stop retry requires a running mux", EBUSY));
    if (done) done(false);
    return true;
  }
  drainRun(ZuMv(done));
  return true;
}

void Nif::drainRun(StartFn done)
{
  int filter = m_physical ? m_queue.unsteer() : 0;
  m_steering = m_queue.steered();
  mx()->rxRun([this, filter, done = ZuMv(done)]() mutable {
    auto pool = m_pools.rx();
    m_discards.xchAdd(m_rxEnd - m_rxPos);
    while (m_rxPos < m_rxEnd) pool->discard(m_rxFrames[m_rxPos++].data);
    m_rxPos = m_rxEnd = 0;
    int rx = m_physical ? m_queue.flushRx(pool) : 0;
    mx()->txRun([this, filter, rx, done = ZuMv(done)]() mutable {
      int tx = 0;
      if (m_physical) {
	while (m_txPending && drainTx() == MaxTxBatch) { }
	unsigned unresolved = 0;
	tx = m_queue.flushTx(unresolved);
	if (!tx) {
	  m_unresolved.xchAdd(unresolved);
	  m_txPending.xchSub(unresolved);
	  m_txRetired.xchAdd(unresolved);
	}
      } else {
	while (drainTx() == MaxTxBatch) { }
      }
      if (m_runningCallbacks) {
	m_runningCallbacks = false;
	m_pendingStopped = takeTxStopped();
	clearCallbacks();
      }
      if (!tx) {
	auto stopped = ZuMv(m_pendingStopped);
	if (stopped) stopped();
      }
      int rc = filter ? filter : rx ? rx : tx;
      if (!rc && m_physical) rc = m_queue.close();
      mx()->rxRun([this, rc, done = ZuMv(done)]() mutable {
	m_cleanup = bool(rc);
	if (rc) error(deviceError("quiesce or free Solarflare VIs", rc));
	if (done) done(!rc);
      });
    });
  });
}

void Nif::fail(int code)
{
  if (m_serviceError.cmpXch(code, 0)) return;
  error(deviceError("service Solarflare packet queues", code));
  m_gate.xchAnd(~uint64_t(Ready));
  if (wakeFD() >= 0) signal();
}

void Nif::finishStop()
{
  uint64_t gate = m_gate;
  while (gate & WriterMask) {
    auto observed = m_gate.cmpXch(gate | FinishWaiting, gate);
    if (observed == gate) return;
    gate = observed;
  }
  m_gate.xchAnd(~uint64_t(FinishWaiting));
  if (!m_physical) m_loop.stop(*m_pools.rx());
  closeWake();
  zeroCopy(false);
  Engine::stopped(m_stopOK);
}

bool Nif::admitWriter()
{
  uint64_t gate = m_gate;
  uint64_t run = gate & RunMask;
  while ((gate & Ready) && (gate & RunMask) == run) {
    ZmAssert_((gate & WriterMask) != WriterMask);
    auto observed = m_gate.cmpXch(gate + Writer, gate);
    if (observed == gate) return true;
    gate = observed;
  }
  return false;
}

void Nif::releaseWriter()
{
  auto previous = m_gate.xchSub(Writer);
  if ((previous & (WriterMask | FinishWaiting)) == (Writer | FinishWaiting))
    mx()->rxRun([this] { finishStop(); });
}

void Nif::signal()
{
  uint64_t one = 1;
  while (::write(wakeFD(), &one, sizeof(one)) < 0) {
    if (errno == EINTR) continue;
    ZmAssert_(errno == EAGAIN);
    break;
  }
}

void Nif::wake()
{
  if (!admitWriter()) return;
  Zpkt::Nif::wake();
  releaseWriter();
}

void Nif::returned()
{
  if (!m_refillArmed || !admitWriter()) return;
  if (m_refillArmed.xch(0)) wake_();
  releaseWriter();
}

unsigned Nif::receive()
{
  auto pool = m_pools.rx();
  if (m_rxPos == m_rxEnd) {
    unsigned limit = mx()->rxQuantum();
    if (limit > RxBurst) limit = RxBurst;
    m_rxPos = m_rxEnd = 0;
    if (m_physical) {
      int rc = 0;
      m_rxEnd = unsigned(m_queue.receive(*pool, {m_rxFrames, limit}, rc));
      if (rc) fail(rc);
      m_starved = m_queue.rxStarved();
      m_badFrames = m_queue.rxDropped();
    } else {
      while (m_rxEnd < limit && m_loop.receive(*pool, m_rxFrames[m_rxEnd])) ++m_rxEnd;
    }
  }

  ZiRxBurst burst;
  const auto pos = m_rxPos;
  auto scope = m_rxEnd - pos > 1 ? &burst : nullptr;
  unsigned delivered = 0;
  uint64_t bytes = 0;
  while (m_rxPos < m_rxEnd && ready() && !wakePendingRelaxed()) {
    const auto &frame = m_rxFrames[m_rxPos++];
    if (frameFitsMTU(frame.data, frame.length, mtu())) {
      recv(frame.data, frame.length, scope);
      ++delivered;
      bytes += frame.length;
    } else {
      burst.flush();
      pool->discard(frame.data);
    }
  }
  burst.flush();
  const auto count = m_rxPos - pos;
  if (delivered) {
    m_rxPackets.xchAdd(delivered);
    m_rxBytes.xchAdd(bytes);
  }
  if (count > delivered) m_discards.xchAdd(count - delivered);
  return count;
}

void Nif::rx()
{
  const unsigned spinBudget = m_config.spin;
  const unsigned interval = m_config.rxInterval;
  const unsigned initial = interval < 4 ? interval : 4;
  unsigned delay = initial;
  unsigned spin = spinBudget;
  auto pool = m_pools.rx();
  while (ready()) {
    if (woken()) return;
    if (m_physical) {
      auto posted = m_queue.rxPosted();
      if (int rc = m_queue.refill(*pool)) { fail(rc); return; }
      if (posted != m_queue.rxPosted()) { spin = spinBudget; delay = initial; }
    } else {
      auto posted = m_loop.rxPosted();
      m_loop.refill(*pool);
      if (posted != m_loop.rxPosted()) { spin = spinBudget; delay = initial; }
    }
    if (receive() || (m_physical && m_queue.rxPending())) {
      spin = spinBudget;
      delay = initial;
      continue;
    }
    if (!ready()) break;
    if (spin) { --spin; continue; }
    if (!delay) continue;

    startBlocking();
    if (m_physical) {
      if (int rc = m_queue.arm()) fail(rc);
      if (m_queue.fd() < 0) m_waitMode = 2;
    }
    const bool idle = ready() && !wakePending() &&
      (m_physical ? !receive() && !m_queue.rxPending() : !m_loop.rxReady());
    // Recheck supply after the arm. Processing completions can lower it.
    if (idle)
      m_refillArmed.xch(m_physical ? m_queue.rxLow() :
	m_loop.rxPosted() <= (m_config.rxDepth>>1));
    const bool refill = m_physical ? m_queue.refillReady(*pool) :
      m_loop.rxPosted() < m_config.rxDepth && pool->hasFree();
    if (idle && !refill && ready() && !wakePending()) {
      int driver = m_physical ? m_queue.fd() : -1;
      pollfd fds[]{{wakeFD(), POLLIN, 0}, {driver, POLLIN, 0}};
      timespec timeout{time_t(delay/1000000), long(delay % 1000000) * 1000};
      int n = ::ppoll(fds, driver < 0 ? 1 : 2, &timeout, nullptr);
      if (n < 0) {
	if (errno != EINTR) fail(errno);
      } else {
	constexpr short errors = POLLERR | POLLHUP | POLLNVAL;
	if ((fds[0].revents | fds[1].revents) & errors) fail(EIO);
	if (fds[0].revents & POLLIN) ackWake();
      }
    }
    m_refillArmed = 0;
    stopBlocking();
    if (!idle || refill) {
      spin = spinBudget;
      delay = initial;
    } else {
      auto room = interval - delay;
      delay += delay < room ? delay : room;
    }
  }
}

Slot *Nif::txSlot(uint8_t *packet) const
{
  auto slot = m_pools.findTx(packet);
  return slot && (slot->leases.load_() & Slot::Caller) ? slot : nullptr;
}

Slot *Nif::txSlot(uint8_t *packet, unsigned length) const
{
  auto slot = txSlot(packet);
  if (!slot) return nullptr;
  unsigned offset = uintptr_t(packet) - uintptr_t(slot->packet());
  if (length > slot->pool->size - offset || length > mtu() + 22 ||
      !frameFitsMTU(packet, length, mtu())) return nullptr;
  return slot;
}

int Nif::txReady(uint8_t *packet) const
{
  if (!ready()) return Zi::IOError;
  auto slot = txSlot(packet);
  if (!slot) return Zi::IOError;
  return slot->leases.load_() & Slot::Submitted ? Zi::NotReady : Zi::OK;
}

int Nif::send(uint8_t *packet, unsigned length)
{
  if (!ready()) return Zi::IOError;
  auto slot = txSlot(packet, length);
  if (!slot) return Zi::IOError;
  if (m_physical) {
    const auto result = m_queue.send(slot, packet, length);
    if (!result.accepted) {
      if (result.error == EAGAIN || result.error == ENOBUFS) return Zi::NotReady;
      fail(result.error);
      return Zi::IOError;
    }
    if (result.error) fail(result.error);
  } else {
    if (!m_loop.send(*m_pools.rx(), slot, packet, length)) return Zi::NotReady;
    wake_(); // Teardown crosses the Tx owner before closing the eventfd.
  }
  sent(1, length);
  return Zi::OK;
}

void Nif::sent(unsigned count, uint64_t bytes)
{
  m_txPending.xchAdd(count);
  m_txPackets.xchAdd(count);
  m_txBytes.xchAdd(bytes);
}

unsigned Nif::send(ZuSpan<const TxPacket> frames)
{
  if (!ready()) return 0;
  unsigned limit = mx()->txQuantum();
  if (frames.length() < limit) limit = frames.length();
  unsigned i = 0;
  if (m_physical && !m_queue.dmaTx()) {
    for (; i < limit && send(frames[i].data, frames[i].length) == Zi::OK; ++i) { }
    return i;
  }
  uint64_t bytes = 0;
  int rc = 0;
  for (; i < limit && ready(); ++i) {
    const auto &frame = frames[i];
    auto slot = txSlot(frame.data, frame.length);
    if (!slot) break;
    if (m_physical) {
      if ((rc = m_queue.stageTx(slot, frame.data, frame.length))) break;
    } else if (!m_loop.send(*m_pools.rx(), slot, frame.data, frame.length)) {
      break;
    }
    bytes += frame.length;
  }
  if (i) {
    if (m_physical) m_queue.pushTx();
    else wake_();
    sent(i, bytes);
  }
  if (rc && rc != EAGAIN && rc != ENOBUFS) fail(rc);
  return i;
}

unsigned Nif::pollTx()
{
  if (!m_txPending) return 0;
  auto retired = drainTx(mx()->txQuantum());
  if (retired || !m_txPending || !mx()->stopping()) {
    m_txStopDeadline = {};
  } else if (ready()) {
    // Let the transport reach device stop if the VI needs a flush to make progress.
    auto now = monotonicNow();
    if (!m_txStopDeadline) m_txStopDeadline = now + ZuTime{2};
    else if (now >= m_txStopDeadline) {
      m_gate.xchAnd(~uint64_t(Ready));
      signal();
    }
  }
  return retired;
}

unsigned Nif::drainTx(unsigned limit)
{
  unsigned count = 0;
  uint64_t bytes = 0;
  if (m_physical) {
    Completion retired[MaxTxBatch];
    int rc = 0;
    count = unsigned(m_queue.retire({retired, limit}, rc));
    for (unsigned i = 0; i < count; ++i) {
      bytes += retired[i].length;
      retired[i].slot->release(Slot::Submitted);
    }
    if (rc) fail(rc);
  } else {
    Completion retired;
    while (count < limit && m_loop.retire(retired)) {
      bytes += retired.length;
      retired.slot->release(Slot::Submitted);
      ++count;
    }
  }
  if (count) {
    m_txPending.xchSub(count);
    m_txRetired.xchAdd(count);
    m_txRetiredBytes.xchAdd(bytes);
  }
  return count;
}

void Nif::status()
{
  ZmGuard guard(m_observe);
  ZiLOG(Info, "Zpkt.Sf", ([
    name = CfString{name()}, active = ready(), physical = m_physical,
    requested = m_config.datapath, sdk = ef_vi_version_str(),
    effective = !m_physical ? "software loop" :
      m_pd.pd_flags & EF_PD_EXPRESS ? "express" : "native",
    rxMode = m_rxMode, txMode = m_txMode, wait = unsigned(m_waitMode),
    steering = unsigned(m_steering), rxDepth = unsigned(m_rxDepth), txDepth = unsigned(m_txDepth),
    pending = unsigned(m_txPending), discards = uint64_t(m_discards),
    starved = unsigned(m_starved), badFrames = unsigned(m_badFrames),
    unresolved = unsigned(m_unresolved), error = int(m_serviceError)
  ](auto &s) {
    s << "Solarflare " << name << (active ? " running" : " stopped")
      << " SDK " << sdk
      << " requested datapath " << requested << " effective datapath " << effective
      << " rxBufferMode " << rxMode << " Tx mechanism " << txMode
      << " wait " << (wait == 1 ? "ef_vi and eventfd" :
	wait == 2 ? "bounded eventfd repoll" : wait == 3 ? "busy polling" : "eventfd")
      << " ingressSteering " << (steering ? "promiscuous port sniff with netdev guard" :
	physical ? "netdev guard only" : "software loop")
      << " Rx depth " << ZuBoxed(rxDepth) << " Tx depth " << ZuBoxed(txDepth)
      << " pending Tx " << ZuBoxed(pending) << " local discards " << ZuBoxed(discards)
      << " Rx starvation " << ZuBoxed(starved) << " Rx discards " << ZuBoxed(badFrames)
      << " unresolved Tx outcomes " << ZuBoxed(unresolved)
      << " service error " << ZuBoxed(error);
  }));
}

struct QueueView : public Ztc::Queue {
  Ztc::QueueTelemetry	data;
  TelKey telKey() const override { return {data.ownerID, data.id, data.type}; }
  void telemetry(Ztc::QueueTelemetry &dst) const override { dst = data; }
};

unsigned Nif::allQueues(Ztc::QueueMgr::AllFn fn) const
{
  QueueView rx, tx;
  {
    ZmGuard guard(m_observe);
    if (!ready()) return 0;
    rx.data.ownerID = tx.data.ownerID = ZuID{mx()->id()};
    auto id = ZuID{} << "sf." << ZuBoxed(ifindex()) << '.';
    rx.data.id = ZuID{id} << "rx";
    tx.data.id = ZuID{id} << "tx";
    rx.data.ownerKind = tx.data.ownerKind = Ztc::QueueOwnerKind::Multiplexer;
    rx.data.ownerObjectID = tx.data.ownerObjectID = rx.data.ownerID;
    rx.data.departureUnit = tx.data.departureUnit = Ztc::QueueUnit::Packets;
    rx.data.capacityUnit = tx.data.capacityUnit = Ztc::QueueUnit::Packets;
    tx.data.occupancyUnit = Ztc::QueueUnit::Packets;
    rx.data.type = Ztc::QueueType::Rx;
    tx.data.type = Ztc::QueueType::Tx;
    rx.data.size = m_rxDepth.load_();
    rx.data.outCount = m_rxPackets.load_();
    rx.data.outBytes = m_rxBytes.load_();
    tx.data.size = m_txDepth.load_();
    tx.data.count = m_txPending.load_();
    tx.data.inCount = m_txPackets.load_();
    tx.data.inBytes = m_txBytes.load_();
    tx.data.outCount = m_txRetired.load_();
    tx.data.outBytes = m_txRetiredBytes.load_();
  }
  fn(&rx);
  fn(&tx);
  return 2;
}

} // namespace Zpkt::Sf

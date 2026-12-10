//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <zof/ZmAssert.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZpktNif.hh>

#include "ZpktMlx.hh"
#include "ZpktMlxEnv.hh"
#include "ZpktMlxNif.hh"

namespace Zpkt::Mlx {

static ZeException deviceError(const char *operation, int code)
{
  return ZeEXCEPT(Error, "Zpkt.Mlx", ([operation, code](auto &s) {
    s << operation << ": " << ZeError{code};
  }));
}

Nif::Nif(
  Env &env, ZiMultiplex *mx, const NifCf &config, const NifInfo &info, bool loopback) :
  Zpkt::Nif{mx, info}, m_env{env}, m_config{config}
{
  ZmAssert_(mx && mx->state() == ZmEngineState::Stopped);
  if (loopback) {
    nifInfo({0, 1500, 1, {0x02, 0, 0, 0, 0, 1}});
    return;
  }
  if (!info.ifindex || info.ifindex > INT_MAX || !info.mtu)
    throw deviceError("validate mlx interface geometry", EINVAL);
  auto discovered = findPort(info.ifindex);
  if (discovered.is<ZeException>()) throw ZuMv(discovered).p<ZeException>();
  auto port = discovered.p<Port>();
  if (port.number > UINT8_MAX) throw deviceError("validate mlx RDMA port number", EINVAL);
  auto opened = m_env.context(port.device);
  if (opened.is<ZeException>()) throw ZuMv(opened).p<ZeException>();
  auto context = opened.p<ibv_context *>();
  ibv_port_attr attr{};
  if (int rc = ibv_query_port(context, uint8_t(port.number), &attr))
    throw deviceError("query mlx RDMA port", rc);
  if (attr.link_layer != IBV_LINK_LAYER_ETHERNET)
    throw deviceError("require an Ethernet mlx RDMA port", ENOTSUP);
  m_ingressFD = nifClaimIngress(info.ifindex);
  if (m_ingressFD < 0) throw deviceError("claim mlx netdev ingress", -m_ingressFD);
  m_pd = ibv_alloc_pd(context);
  if (!m_pd) {
    int rc = errno;
    ::close(m_ingressFD);
    throw deviceError("allocate mlx protection domain", rc);
  }
  m_port = port.number;
  rxQueues(1);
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
    return deviceError("allocate mlx packet pools while stopped", EBUSY);
  bool hadPools = allocated();
  auto result = m_pools.alloc(rxPool, txPools, m_reserves, mtu(), m_pd);
  if (!hadPools && result.is<void>()) m_pools.rx()->returned([this] { returned(); });
  return result;
}

void Nif::final()
{
  ZmAssert_(state() == ZmEngineState::Stopped);
  if (!mx()) return;
  if (m_cleanup) {
    stop();
    if (m_cleanup) return;
  }
  ZmGuard guard(m_observe);
  if (int rc = m_queue.close()) { error(deviceError("close mlx queues", rc)); return; }
  m_steering = 0;
  m_txPending = 0;
  if (!m_pools.released()) {
    error(deviceError("mlx packet buffers still held", EBUSY));
    return;
  }
  m_finalizing = true;
  auto result = m_pools.final();
  if (result.is<ZeException>()) { error(ZuMv(result).p<ZeException>()); return; }
  if (m_pd) {
    if (int rc = ibv_dealloc_pd(m_pd)) {
      error(deviceError("release mlx protection domain", rc));
      return;
    }
    m_pd = nullptr;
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
  if (m_config.rxDepth > pool.count) return EINVAL;
  int rc = m_queue.close(); // retry any incomplete teardown before using backing
  if (rc) return rc;
  if (m_port) {
    rc = m_queue.start(m_pd, m_port, m_config.rxDepth, m_config.txDepth);
    if (!rc) rc = m_queue.refill(pool);
    if (!rc && !m_queue.rxPosted()) rc = ENOBUFS;
    if (!rc) rc = m_queue.steer(m_port);
    m_steering = m_queue.steered();
    if (rc) {
      if (int cleanup = m_queue.close())
	ZiLogEvent(deviceError("clean up failed mlx start", cleanup));
      m_steering = m_queue.steered();
      return rc;
    }
  } else {
    rc = m_loop.start(pool, m_config.rxDepth, m_config.txDepth);
  }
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
    error(deviceError("create mlx wake eventfd", errno));
  } else {
    wakeFD(fd);
    if (int rc = activate()) {
      auto operation = m_port ? "activate mlx raw packet queues" : "start mlx software loop";
      error(deviceError(operation, rc));
      closeWake();
    } else {
      resetWake();
      zeroCopy(bool(m_port));
      udpChksumOffload(m_port && m_queue.udpChksumOffload());
      m_serviceError = 0;
      m_rxPackets = m_rxBytes = m_discards = 0;
      m_txPackets = m_txBytes = m_txRetired = m_txRetiredBytes = 0;
      m_txPending = 0;
      m_unresolved = 0;
      m_txStopDeadline = {};
      m_runningCallbacks = true;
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
  drainRun([this](bool) { finishStop(); });
}

bool Nif::retryStop(StartFn &done)
{
  if (!m_cleanup) return false;
  if (!mx()->running()) {
    error(deviceError("mlx stop retry requires a running mux", EBUSY));
    if (done) done(false);
    return true;
  }
  drainRun(ZuMv(done));
  return true;
}

void Nif::drainRun(StartFn done)
{
  int filter = m_port ? m_queue.unsteer() : 0;
  m_steering = m_queue.steered();
  mx()->rxRun([this, filter, done = ZuMv(done)]() mutable {
    auto pool = m_pools.rx();
    m_discards.xchAdd(m_rxEnd - m_rxPos);
    while (m_rxPos < m_rxEnd) pool->discard(m_rxFrames[m_rxPos++].data);
    m_rxPos = m_rxEnd = 0;
    mx()->txRun([this, filter, done = ZuMv(done)]() mutable {
      while (m_txPending && drainTx() == MaxTxBatch) { }
      int rc = filter;
      if (m_port && !rc) rc = m_queue.close();
      m_steering = m_queue.steered();
      if (m_port) {
	auto pending = m_queue.txPending();
	auto reclaimed = unsigned(m_txPending) - pending;
	m_txPending = pending;
	m_txRetired.xchAdd(reclaimed);
	m_unresolved.xchAdd(reclaimed);
      }
      if (m_runningCallbacks) {
	m_runningCallbacks = false;
	m_pendingStopped = takeTxStopped();
	clearCallbacks();
      }
      if (!rc && !m_txPending) {
	auto stopped = ZuMv(m_pendingStopped);
	if (stopped) stopped();
      }
      mx()->rxRun([this, rc, done = ZuMv(done)]() mutable {
	m_cleanup = bool(rc);
	if (rc) {
	  m_serviceError.cmpXch(rc, 0);
	  error(deviceError("quiesce mlx packet queues", rc));
	}
	if (done) done(!rc);
      });
    });
  });
}

void Nif::fail(int code)
{
  if (m_serviceError.cmpXch(code, 0)) return;
  error(deviceError("service mlx packet queues", code));
  m_gate.xchAnd(~uint64_t(Ready));
  if (wakeFD() >= 0) signal();
  if (!stopping()) mx()->rxRun([this] {
    if (!stopping() && state() != ZmEngineState::Stopped) stop(StartFn{});
  });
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
  if (!m_port) m_loop.stop(*m_pools.rx());
  closeWake();
  zeroCopy(false);
  Engine::stopped(!failed());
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
    if (m_port) {
      int rc = 0;
      m_rxEnd = unsigned(m_queue.receive(m_rxFrames, limit, rc));
      if (rc) fail(rc);
    } else {
      while (m_rxEnd < limit && m_loop.receive(m_rxFrames[m_rxEnd])) ++m_rxEnd;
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
    if (m_port) {
      auto posted = m_queue.rxPosted();
      if (int rc = m_queue.refill(*pool)) { fail(rc); return; }
      if (posted != m_queue.rxPosted()) { spin = spinBudget; delay = initial; }
    } else {
      auto posted = m_loop.rxPosted();
      m_loop.refill(*pool);
      if (posted != m_loop.rxPosted()) { spin = spinBudget; delay = initial; }
    }
    if (receive()) {
      spin = spinBudget;
      delay = initial;
      continue;
    }
    if (!ready()) break;
    if (spin) { --spin; continue; }
    if (!delay) continue;

    startBlocking();
    if (m_port) {
      if (int rc = m_queue.arm()) fail(rc);
    }
    const bool idle = ready() && !wakePending() &&
      (m_port ? !receive() : !m_loop.rxReady());
    // Recheck supply after the arm. Processing completions can lower it.
    auto posted = m_port ? m_queue.rxPosted() : m_loop.rxPosted();
    if (idle) m_refillArmed.xch(posted <= (m_config.rxDepth>>1));
    const bool refill = posted < m_config.rxDepth && pool->hasFree();
    if (idle && !refill && ready() && !wakePending()) {
      int driver = m_port ? m_queue.fd() : -1;
      pollfd fds[]{{wakeFD(), POLLIN, 0}, {driver, POLLIN, 0}};
      timespec timeout{time_t(delay/1000000), long(delay % 1000000) * 1000};
      int n = ::ppoll(fds, driver < 0 ? 1 : 2, &timeout, nullptr);
      if (n < 0) {
	if (errno != EINTR) fail(errno);
      } else {
	constexpr short errors = POLLERR | POLLHUP | POLLNVAL;
	if ((fds[0].revents | fds[1].revents) & errors) fail(EIO);
	if (fds[0].revents & POLLIN) ackWake();
	if (fds[1].revents & POLLIN)
	  if (int rc = m_queue.ack()) fail(rc);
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
  ZmAssert_(slot && (slot->leases.load_() & Slot::Caller));
  return slot;
}

int Nif::txReady(uint8_t *packet) const
{
  if (!ready()) return Zi::IOError;
  return txSlot(packet)->leases.load_() & Slot::Submitted ? Zi::NotReady : Zi::OK;
}

Slot *Nif::txSlot(uint8_t *packet, unsigned length) const
{
  auto slot = txSlot(packet);
  unsigned offset = uintptr_t(packet) - uintptr_t(slot->packet());
  if (length > slot->pool->size - offset || (!m_port && length > m_pools.rx()->size) ||
      !frameFitsMTU(packet, length, mtu())) return nullptr;
  return slot;
}

int Nif::send(uint8_t *packet, unsigned length)
{
  if (!ready()) return Zi::IOError;
  auto slot = txSlot(packet, length);
  if (!slot) return Zi::IOError;
  if (m_port) {
    int rc = m_queue.send(slot, packet, length);
    if (rc == EAGAIN || rc == ENOMEM || rc == ENOBUFS) return Zi::NotReady;
    if (rc) { fail(rc); return Zi::IOError; }
  } else {
    if (!m_loop.send(slot, packet, length)) return Zi::NotReady;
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
  uint64_t bytes = 0;
  for (; i < limit && ready(); ++i) {
    const auto &frame = frames[i];
    auto slot = txSlot(frame.data, frame.length);
    if (!slot) break;
    if (m_port) {
      if (!m_queue.stageTx(slot, frame.data, frame.length)) break;
    } else if (!m_loop.send(slot, frame.data, frame.length)) {
      break;
    }
    bytes += frame.length;
  }
  if (!i) return 0;
  if (m_port) {
    if (int rc = m_queue.pushTx()) {
      if (rc != EAGAIN && rc != ENOMEM && rc != ENOBUFS) fail(rc);
      return 0;
    }
  } else {
    wake_();
  }
  sent(i, bytes);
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
  if (m_port) {
    Completion retired[MaxTxBatch];
    int rc = 0;
    count = unsigned(m_queue.retire(retired, limit, rc));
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
  ZiLOG(Info, "Zpkt.Mlx", ([
    name = CfString{name()}, active = ready(), port = m_port,
    steering = unsigned(m_steering), rxDepth = m_config.rxDepth, txDepth = m_config.txDepth,
    pending = unsigned(m_txPending), unresolved = unsigned(m_unresolved),
    discards = uint64_t(m_discards), rxInterval = m_config.rxInterval,
    error = int(m_serviceError), udpOffload = udpChksumOffload()
  ](auto &s) {
    s << "mlx " << name << (port ? " physical " : " software loop ")
      << (active ? "running" : "stopped") << " RDMA port " << ZuBoxed(port)
      << " catch-all steering " << (steering ? "on" : "off")
      << " Rx depth " << ZuBoxed(rxDepth) << " Tx depth " << ZuBoxed(txDepth)
      << " pending Tx " << ZuBoxed(pending) << " local discards " << ZuBoxed(discards)
      << " unresolved Tx outcomes " << ZuBoxed(unresolved)
      << " Rx poll interval us " << ZuBoxed(rxInterval)
      << " UDP checksum " << (udpOffload ? "offload" : "offload unavailable")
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
    auto id = ZuID{} << "mlx." << ZuBoxed(ifindex()) << '.';
    rx.data.id = ZuID{id} << "rx";
    tx.data.id = ZuID{id} << "tx";
    rx.data.ownerKind = tx.data.ownerKind = Ztc::QueueOwnerKind::Multiplexer;
    rx.data.ownerObjectID = tx.data.ownerObjectID = rx.data.ownerID;
    rx.data.departureUnit = tx.data.departureUnit = Ztc::QueueUnit::Packets;
    rx.data.capacityUnit = tx.data.capacityUnit = Ztc::QueueUnit::Packets;
    tx.data.occupancyUnit = Ztc::QueueUnit::Packets;
    rx.data.type = Ztc::QueueType::Rx;
    tx.data.type = Ztc::QueueType::Tx;
    rx.data.size = m_config.rxDepth;
    rx.data.outCount = m_rxPackets.load_();
    rx.data.outBytes = m_rxBytes.load_();
    tx.data.size = m_config.txDepth;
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

} // namespace Zpkt::Mlx

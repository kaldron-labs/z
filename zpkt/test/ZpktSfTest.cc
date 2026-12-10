//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>


#include <etherfabric/capabilities.h>
#include <etherfabric/efct_vi.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmThread.hh>
#include <zof/ZmTime.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZpktEnv.hh>

#include "ZpktSfCf.hh"
#include "ZpktSfNif.hh"
#include "ZpktSfQueue.hh"
#include "ZpktTestCf.hh"

using namespace ZuTestUtil;

static ZuUnion<Zpkt::NifInfo, ZeException> unexpectedQuery(ZuCSpan)
{
  ZmAssert_(false);
  return ZeEXCEPT(Error, "Zpkt.SfTest", "unexpected host interface query");
}

template <typename Fn>
static bool onTx(ZiMultiplex &mx, Fn fn)
{
  return ZmBlock<bool>{}([&mx, &fn](auto done) {
    mx.txRun([&fn, done]() mutable { done(fn()); });
  });
}

static void loop()
{
  ZuTestScope(loop);
  ZiMultiplex mx{ZiMxParams{}};
  ZmRef<Zpkt::Env> env = new Zpkt::Env;
  env->nifQueryFn(unexpectedQuery);
  auto cf = ZpktTest::object();
  ZpktTest::value(cf.ptr(), "module", Zpkt_SF_MODULE);
  auto entry = ZpktTest::object(ZpktTest::object(cf.ptr(), "interfaces"), "_loop");
  ZpktTest::value(entry, "rxDepth", 1);
  ZpktTest::value(entry, "txDepth", 1);
  env->init(cf.ptr());
  cf = nullptr;
  ZuCHECK(env->loopback(), "configured Solarflare module advertises software loopback");

  auto opened = env->nif(&mx, "_loop");
  if (opened.is<ZeException>()) { ZuCHECK(false, opened.p<ZeException>()); return; }
  ZmRef<Zpkt::Nif> nif = opened.p<Zpkt::Nif *>();
  auto cached = env->nif(&mx, "_loop");
  ZuCHECK(cached.is<Zpkt::Nif *>() && cached.p<Zpkt::Nif *>() == nif.ptr() &&
    nif->ifindex() == 0 && nif->mtu() == 1500 && nif->rxQueues() == 1,
    "same name reuses the software Nif and reports its geometry");

  auto ingress = nif->bufPool(Zi::IOBufType::Rx, 1, 1514);
  auto tx = nif->bufPool(Zi::IOBufType::TxUDP, 2, 64);
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  auto allocation = nif->alloc(ingress.ptr(), pools);
  if (allocation.is<ZeException>()) { ZuCHECK(false, allocation.p<ZeException>()); return; }
  if (!mx.start()) { ZuCHECK(false, "start Solarflare fixture multiplexer"); return; }

  auto a = tx->alloc(), b = tx->alloc();
  ZmAssert_(a && b);
  memset(a, 0x6a, 64);
  memset(b, 0x6b, 64);
  ZmSemaphore received, rxDone;
  uint8_t *held = nullptr;
  bool bytesOK = false;
  auto receive = [&nif, &received, &held, &bytesOK, a](
    uint8_t *data, unsigned length, ZiRxBurst *burst) {
    bytesOK = !burst && data != a && length == 64 && !memcmp(data, a, length);
    held = data;
    nif->wake();
    received.post();
  };
  bool started = nif->start(receive);
  ZuCHECK(started && nif->ready() && !nif->zeroCopy() && !nif->tcpChksumOffload(),
    "software loop uses normal start and reports copy mode");
  if (started) {
    mx.rxRun([&nif, &rxDone] { nif->rx(); rxDone.post(); });
    ZuCHECK(onTx(mx, [&nif, a, b] {
      const Zpkt::TxPacket frames[]{{a, 64}, {b, 64}};
      return nif->send(frames) == 1 && nif->txReady(a) == Zi::NotReady &&
	nif->txReady(b) == Zi::OK;
    }), "loop accepts only the leading frame at depth one");

    auto deadline = Zm::now() + ZuTime{5};
    bool delivered = !received.timedwait(deadline);
    if (!delivered) nif->wake();
    rxDone.wait();
    ZuCHECK(delivered && bytesOK, "Rx owner receives an exact copy in a distinct pool slot");
    ZuCHECK(onTx(mx, [&nif, a, b] {
      return nif->pollTx() == 1 && !nif->pollTx() && nif->txReady(a) == Zi::OK &&
	nif->send(b, 64) == Zi::NotReady;
    }), "isolated send retires while an exhausted Rx pool still applies backpressure");
    if (held) {
      auto first = held;
      held = nullptr;
      mx.rxRun([&nif, &rxDone] { nif->rx(); rxDone.post(); });
      ingress->free(first);
      bool resubmitted = onTx(mx, [&nif, a] {
	auto end = Zm::now() + ZuTime{2};
	do {
	  auto result = nif->send(a, 64);
	  if (result == Zi::OK) return nif->pollTx() == 1;
	  if (result != Zi::NotReady) return false;
	  Zm::sleep(ZuTime{0, 100000});
	} while (Zm::now() < end);
	return false;
      });
      bool receivedAgain = resubmitted && !received.timedwait(Zm::now() + ZuTime{3});
      if (!receivedAgain) nif->wake();
      rxDone.wait();
      ZuCHECK(receivedAgain && bytesOK, "off-owner return replenishes the blocked receiver");
      if (held) ingress->free(held);
    }
    ZuCHECK(nif->stop(), "stop before attempting to finalize with held buffers");
    nif->final();
    ZuCHECK(nif->env() == env.ptr() && !!nif->error(),
      "finalization with caller leases leaves the device registered");
    ZuCHECK(nif->start(receive) &&
      onTx(mx, [&nif, a] { return nif->send(a, 64) == Zi::OK && nif->pollTx() == 1; }) &&
      nif->stop(), "restart reuses retained Tx backing and safely discards queued ingress");
  }
  if (started && nif->state() == ZmEngineState::Stopped) {
    ZmSemaphore stopped;
    bool txOwner = false, stopOK = false;
    bool run = nif->start(
      [&nif, &ingress, &stopped, &stopOK](uint8_t *data, unsigned, ZiRxBurst *) {
	ingress->free(data);
	nif->stop([&stopped, &stopOK](bool ok) { stopOK = ok; stopped.post(); });
      },
      [&mx, &txOwner] { txOwner = mx.invoked(mx.txThread()); });
    if (run) {
      mx.rxRun([&nif, &rxDone] { nif->rx(); rxDone.post(); });
      bool sent = onTx(mx, [&nif, a] { return nif->send(a, 64) == Zi::OK; });
      bool complete = sent && !stopped.timedwait(Zm::now() + ZuTime{3});
      if (!complete) nif->stop();
      rxDone.wait();
      ZuCHECK(complete && stopOK && txOwner,
	"asynchronous stop from Rx drains the accepted send and calls back on Tx");
    } else {
      ZuCHECK(false, "start asynchronous stop fixture");
    }
  }
  tx->free(a);
  tx->free(b);
  if (nif->state() != ZmEngineState::Stopped) nif->stop();
  nif->final();
  mx.stop();
  auto replacement = env->nif(&mx, "_loop");
  ZuCHECK(!nif->env() && replacement.is<Zpkt::Nif *>() &&
    replacement.p<Zpkt::Nif *>() != nif.ptr() && env->final().is<void>(),
    "software Nif finalization retires the cached child and permits reopen");
}

static void loopBurst()
{
  ZuTestScope(loopBurst);
  ZiMultiplex mx;
  ZmRef<Zpkt::Env> env = new Zpkt::Env;
  auto cf = ZpktTest::object();
  ZpktTest::value(cf.ptr(), "module", Zpkt_SF_MODULE);
  auto entry = ZpktTest::object(ZpktTest::object(cf.ptr(), "interfaces"), "_loop");
  ZpktTest::value(entry, "rxDepth", 2);
  ZpktTest::value(entry, "txDepth", 2);
  ZpktTest::value(entry, "spin", 0);
  ZpktTest::value(entry, "rxInterval", 0);
  env->init(cf.ptr());
  auto opened = env->nif(&mx, "_loop");
  ZmAssert_(opened.is<Zpkt::Nif *>());
  auto nif = opened.p<Zpkt::Nif *>();
  auto rx = nif->bufPool(Zi::IOBufType::Rx, 2, 1514);
  auto tx = nif->bufPool(Zi::IOBufType::TxUDP, 2, 64);
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  ZmAssert_(nif->alloc(rx.ptr(), pools).is<void>() && mx.start());
  unsigned count = 0;
  uint8_t frames[2]{};
  ZmAssert_(nif->start([nif, &rx, &count, &frames](uint8_t *p, unsigned, ZiRxBurst *) {
    if (count < 2) frames[count++] = p[0];
    rx->free(p);
    nif->wake();
  }));
  auto a = tx->alloc(), b = tx->alloc();
  ZmAssert_(a && b);
  memset(a, 0x6a, 64);
  memset(b, 0x6b, 64);
  ZmAssert_(onTx(mx, [nif, a, b] {
    const Zpkt::TxPacket packets[]{{a, 64}, {b, 64}};
    return nif->send(packets) == 2;
  }));
  ZmSemaphore done;
  auto receive = [&mx, &done, nif] {
    mx.rxRun([&done, nif] { nif->rx(); done.post(); });
    if (done.timedwait(Zm::now() + ZuTime{2})) {
      nif->wake();
      done.wait();
      return false;
    }
    return true;
  };
  ZuCHECK(receive() && count == 1 && frames[0] == 0x6a,
    "a callback wake ends delivery within a pulled burst");
  ZuCHECK(receive() && count == 2 && frames[1] == 0x6b,
    "the next Rx turn resumes the accepted suffix");
  ZmAssert_(nif->stop());
  tx->free(a);
  tx->free(b);
  mx.stop();
  ZmAssert_(env->final().is<void>());
}

using namespace Zpkt::Sf;

struct Provider {
  ef_vi_state	rx{}, tx{};
  ef_event	rxEvents[16]{}, txEvents[16]{};
  unsigned	nRx = 0, nTx = 0;
  uint8_t	frame[64]{};
  unsigned	gets = 0, releases = 0, writes = 0, fallbacks = 0, fallbackFailAt = 0;
  unsigned	added = 0, published = 0, segments = 0;
  unsigned	txPushes = 0, txPushed = 0;
  ef_iovec	txSegments[4]{};
  ef_request_id	rxIDs[32]{}, ids[8]{};
  ef_addr	rxAddresses[32]{};
  ef_vi_compat_data compatibility{};
  unsigned	nIDs = 0;
  unsigned	prefix = 14;
  int		nextDriver = 10, drivers = 0, regCalls = 0, registrations = 0;
  int		regFail = 0, flushError = 0, fallbackError = 0;
  bool		reference = false, compat = false, pressure = false;
};

static Provider *provider;

extern "C" int __wrap_ef_driver_open(ef_driver_handle *driver)
{
  *driver = provider->nextDriver++;
  ++provider->drivers;
  return 0;
}

extern "C" int __wrap_ef_driver_close(ef_driver_handle)
{
  --provider->drivers;
  return 0;
}

// The linker -wrap option requires the exact provider symbol.
extern "C" int __wrap_ef_pd_capabilities_get( // @z{suppress: identifier_length}
  ef_driver_handle, ef_pd *, ef_driver_handle, ef_vi_capability cap, unsigned long *value)
{
  if (!provider->reference || provider->compat) return -EOPNOTSUPP;
  *value = cap == EF_VI_CAP_RX_REF || cap == EF_VI_CAP_CTPIO_ONLY;
  return 0;
}

extern "C" int __wrap_ef_eventq_capacity(ef_vi *) { return 128; }
extern "C" unsigned __wrap_ef_vi_mtu(ef_vi *, ef_driver_handle) { return 1500; }
extern "C" const char *__wrap_ef_vi_version_str() { return "9.2.1.70 ef_vi"; }

extern "C" int __wrap_ef_vi_alloc_from_pd(
  ef_vi *vi, ef_driver_handle driver, ef_pd *, ef_driver_handle pd, int evq,
  int rx, int tx, ef_vi *shared, ef_driver_handle evqDriver, ViFlags flags)
{
  if (pd != 3 || evq != -1 || shared || evqDriver != driver || (rx > 0) == (tx > 0))
    return -EINVAL;
  vi->nic_type.arch = provider->reference && !provider->compat ?
    EF_VI_ARCH_EFCT : EF_VI_ARCH_EF10;
  if (provider->compat) vi->compat_data = &provider->compatibility;
  vi->ep_state = rx ? &provider->rx : &provider->tx;
  *vi->ep_state = {};
  vi->evq_vi = vi;
  vi->ep_state->evq.min_unused_evq_slots = 1;
  vi->vi_rxq.mask = rx ? 31 : 0;
  vi->vi_txq.mask = tx ? 15 : 0;
  vi->vi_txq.ct_fifo_bytes = tx && !provider->pressure ? 2048 : 0;
  vi->rx_prefix_len = provider->prefix;
  vi->rx_buffer_len = provider->reference ? 0 : 2048;
  vi->vi_flags = tx && provider->compat ? ViFlags(flags | EF_VI_TX_CTPIO) : flags;
  vi->ops.eventq_poll = [](ef_vi *vi, ef_event *events, int len) {
    if (len < EF_VI_EVENT_POLL_MIN_EVS) return -EINVAL;
    bool rx = vi->ep_state == &provider->rx;
    auto &count = rx ? provider->nRx : provider->nTx;
    memcpy(events, rx ? provider->rxEvents : provider->txEvents, count * sizeof(ef_event));
    int result = int(count);
    count = 0;
    return result;
  };
  vi->ops.receive_init = [](ef_vi *vi, ef_addr address, ef_request_id id) {
    unsigned slot = vi->ep_state->rxq.added & vi->vi_rxq.mask;
    provider->rxIDs[slot] = id;
    provider->rxAddresses[slot] = address;
    ++vi->ep_state->rxq.added;
    ++provider->added;
    return 0;
  };
  vi->ops.receive_push = [](ef_vi *vi) {
    provider->published = vi->ep_state->rxq.added & ~7U;
  };
  vi->ops.transmitv_init = [](ef_vi *vi, const ef_iovec *iov, int count, ef_request_id id) {
    provider->segments = unsigned(count);
    for (int i = 0; i < count; ++i) provider->txSegments[i] = iov[i];
    provider->ids[provider->nIDs++] = id;
    vi->ep_state->txq.added += count;
    return 0;
  };
  vi->ops.transmit_push = [](ef_vi *vi) {
    ++provider->txPushes;
    provider->txPushed = vi->ep_state->txq.added;
  };
  vi->ops.transmitv_ctpio = [](ef_vi *, size_t, const iovec *, int, unsigned) {
    ++provider->writes;
  };
  vi->ops.transmit_ctpio_fallback = [](ef_vi *, ef_addr, size_t, ef_request_id id) {
    ++provider->fallbacks;
    if (provider->fallbackError &&
	(!provider->fallbackFailAt || provider->fallbackFailAt == provider->fallbacks))
      return -provider->fallbackError;
    provider->ids[provider->nIDs++] = id;
    return 0;
  };
  return rx ? 1 : 2;
}

extern "C" int __wrap_ef_vi_free(ef_vi *, ef_driver_handle) { return 0; }
extern "C" int __wrap_ef_pd_free(ef_pd *, ef_driver_handle) { return 0; }

extern "C" int __wrap_ef_vi_filter_add(
  ef_vi *, ef_driver_handle, const ef_filter_spec *, ef_filter_cookie *)
{
  return 0;
}

extern "C" int __wrap_ef_vi_filter_del(
  ef_vi *, ef_driver_handle, ef_filter_cookie *)
{
  return 0;
}

extern "C" int __wrap_ef_vi_flush(ef_vi *vi, ef_driver_handle)
{
  return vi->ep_state == &provider->tx ? -provider->flushError : 0;
}

extern "C" int __wrap_ef_memreg_alloc(
  ef_memreg *mem, ef_driver_handle, ef_pd *, ef_driver_handle, void *base, size_t size)
{
  if (++provider->regCalls == provider->regFail) return -EIO;
  if ((uintptr_t(base) | size) & (EF_VI_NIC_PAGE_SIZE - 1)) return -EINVAL;
  size_t pages = size/EF_VI_NIC_PAGE_SIZE;
  mem->mr_dma_addrs_base = mem->mr_dma_addrs = new ef_addr[pages];
  for (size_t i = 0; i < pages; ++i)
    mem->mr_dma_addrs[i] = ef_addr(uintptr_t(base)) + i * (EF_VI_NIC_PAGE_SIZE<<1);
  ++provider->registrations;
  return 0;
}

extern "C" int __wrap_ef_memreg_free(ef_memreg *mem, ef_driver_handle)
{
  delete [] mem->mr_dma_addrs_base;
  --provider->registrations;
  return 0;
}

extern "C" const void *__wrap_efct_vi_rxpkt_get(ef_vi *, uint32_t)
{
  ++provider->gets;
  return provider->frame;
}

extern "C" void __wrap_efct_vi_rxpkt_release(ef_vi *, uint32_t) { ++provider->releases; }

// The linker -wrap option requires the exact provider symbol.
extern "C" int __wrap_ef_vi_transmit_unbundle( // @z{suppress: identifier_length}
  ef_vi *vi, const ef_event *, ef_request_id *ids)
{
  unsigned count = provider->nIDs;
  memcpy(ids, provider->ids, count * sizeof(ef_request_id));
  provider->nIDs = 0;
  vi->ep_state->txq.removed = vi->ep_state->txq.added;
  return int(count);
}

static void postedDMA()
{
  ZuTestScope(postedDMA);
  Provider device;
  provider = &device;
  ef_pd pd{};
  Queue queue;
  NifCf cf;
  cf.rxDepth = cf.txDepth = 8;
  ZmAssert_(!queue.open(pd, 3, cf, 1522));
  auto rx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::Rx, 8, 1514, 0, 0, 64}};
  auto tx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::TxTCP, 4, 8192, 0, 0, 4096}};
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  PoolSet backing;
  device.regFail = 2;
  ZuCHECK(backing.alloc(rx.ptr(), pools, {}, 1500, queue.dma()).is<ZeException>() &&
    !device.registrations && device.drivers == 2,
    "partial registration failure unwinds memory and driver handles");
  ZmAssert_(backing.alloc(rx.ptr(), pools, {}, 1500, queue.dma()).is<void>());
  ZuCHECK(backing.alloc(rx.ptr(), pools, {}, 1500, queue.dma()).is<void>() &&
    device.registrations == 2, "identical allocation retains successful registrations");
  uint8_t *retained[8];
  for (auto &p : retained) p = rx->alloc();
  rx->free(retained[0]);
  bool staged = queue.prepare(*rx, backing.txCapacity()) == ENOBUFS &&
    device.added == 1 && !device.published;
  for (unsigned i = 1; i < 7; ++i) {
    rx->free(retained[i]);
    staged &= !queue.refill(*rx) && device.added == i + 1 && !device.published;
  }
  ZuCHECK(staged, "one through seven staged descriptors cannot publish an eight-slot group");
  rx->free(retained[7]);
  ZuCHECK(queue.refillReady(*rx) && !queue.refill(*rx) && device.published == 8,
    "one returned slot enables the first complete posting group");
  auto a = tx->alloc();
  auto b = tx->alloc();
  auto tail = a + (EF_VI_NIC_PAGE_SIZE - 32);
  auto aSlot = backing.findTx(tail);
  auto bSlot = backing.findTx(b + 1);
  ZmAssert_(aSlot && bSlot);
  auto result = queue.send(aSlot, tail, 64);
  ZuCHECK(result.accepted && !result.error && device.segments == 2 &&
    device.txSegments[0].iov_len == 32 && device.txSegments[1].iov_len == 32 &&
    device.txSegments[1].iov_base - device.txSegments[0].iov_base == EF_VI_NIC_PAGE_SIZE + 32,
    "interior pointer DMA send splits a frame at the NIC page boundary");
  ZuCHECK(!queue.send(aSlot, tail, 64).accepted && queue.send(bSlot, b, 64).accepted,
    "duplicates take no second lease and a distinct slot remains available");
  tx->free(a);
  tx->free(b);
  device.txEvents[0].tx.type = EF_EVENT_TYPE_TX;
  device.nTx = 1;
  Completion completion[2]{};
  int error = 0;
  auto count = queue.retire(completion, error);
  ZuCHECK(count == 2 && !error && completion[0].slot == aSlot && completion[1].slot == bSlot,
    "one bundled Tx event retires both request IDs in order");
  for (int i = 0; i < count; ++i) completion[i].slot->release(Slot::Submitted);
  unsigned unresolved = 0;
  ZmAssert_(!queue.flushRx(rx.ptr()) && !queue.flushTx(unresolved) && !queue.close());
  auto saved = rx->alloc();
  memset(saved, 0x59, 64);
  device.prefix = 128;
  ZmAssert_(!queue.open(pd, 3, cf, 1522));
  ZuCHECK(queue.prepare(*rx, backing.txCapacity()) == EMSGSIZE && saved[63] == 0x59,
    "an incompatible restart layout leaves previously held bytes intact");
  ZmAssert_(!queue.close());
  rx->free(saved);
  ZmAssert_(backing.final().is<void>());
  ZuCHECK(!device.drivers && !device.registrations && !unresolved,
    "flush and final release registrations and driver handles exactly once");
}

static void referencesAndCTPIO()
{
  ZuTestScope(referencesAndCTPIO);
  Provider device;
  provider = &device;
  device.reference = true;
  memset(device.frame, 0x6a, sizeof(device.frame));
  ef_pd pd{};
  Queue queue;
  NifCf cf;
  cf.rxDepth = cf.txDepth = 8;
  ZmAssert_(!queue.open(pd, 3, cf, 1522));
  auto rx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::Rx, 1, 1514, 0, 0, 64}};
  auto tx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::TxUDP, 3, 64, 0, 0, 64}};
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  PoolSet backing;
  ZmAssert_(backing.alloc(rx.ptr(), pools, {}, 1500, queue.dma()).is<void>());
  ZmAssert_(!queue.prepare(*rx, backing.txCapacity()));
  device.rxEvents[0].rx_ref = {EF_EVENT_TYPE_RX_REF, 64, 5};
  device.rxEvents[1].rx_ref = {EF_EVENT_TYPE_RX_REF, 64, 6};
  device.rxEvents[2].rx_ref_discard = {EF_EVENT_TYPE_RX_REF_DISCARD, 64, 7};
  device.nRx = 3;
  RxFrame frame;
  int error = 0;
  auto rxCount = queue.receive(*rx, {&frame, 1}, error);
  ZuCHECK(rxCount == 1 && !error && queue.rxPending() && device.gets == 1 &&
    device.releases == 1 && frame.length == 64 && frame.data != device.frame &&
    !memcmp(frame.data, device.frame, frame.length),
    "Rx reference is released after copying and residual events remain ordered");
  auto held = frame.data;
  queue.receive(*rx, {&frame, 1}, error);
  queue.receive(*rx, {&frame, 1}, error);
  ZuCHECK(!error && device.releases == 3 && device.gets == 1 &&
    queue.rxStarved() == 1 && queue.rxDropped() == 1,
    "reference discard and pool exhaustion each release exactly once");

  auto a = tx->alloc(), b = tx->alloc(), c = tx->alloc();
  auto aSlot = backing.findTx(a), bSlot = backing.findTx(b), cSlot = backing.findTx(c);
  ZmAssert_(aSlot && bSlot && cSlot);
  device.tx.evq.min_unused_evq_slots = 0;
  auto pressure = queue.send(aSlot, a, 64);
  ZuCHECK(!pressure.accepted && pressure.error == EAGAIN && !device.writes &&
    unsigned(aSlot->leases) == Slot::Caller,
    "CTPIO pressure refuses before the first write or lease");
  device.tx.evq.min_unused_evq_slots = 1;
  auto first = queue.send(aSlot, a, 64);
  device.fallbackError = EIO;
  auto second = queue.send(bSlot, b, 64);
  ZuCHECK(first.accepted && !first.error && second.accepted && second.error == EIO &&
    device.writes == 2 && device.fallbacks == 2 && unsigned(cSlot->leases) == Slot::Caller,
    "post-write CTPIO fallback error preserves the accepted frame and native error");
  device.txEvents[0].tx.type = EF_EVENT_TYPE_TX;
  device.txEvents[1].tx_error.type = EF_EVENT_TYPE_TX_ERROR;
  device.nTx = 2;
  Completion retired[2]{};
  auto count = queue.retire(retired, error);
  ZuCHECK(count == 1 && error == EIO && retired[0].slot == aSlot,
    "first frame completion is correlated before a Tx error");
  if (count) retired[0].slot->release(Slot::Submitted);
  unsigned unresolved = 0;
  device.flushError = ETIMEDOUT;
  ZuCHECK(queue.flushTx(unresolved) == ETIMEDOUT && !unresolved &&
    unsigned(bSlot->leases) == (Slot::Caller | Slot::Submitted),
    "failed flush leaves unresolved CTPIO ownership intact");
  device.flushError = 0;
  ZuCHECK(!queue.flushTx(unresolved) && unresolved == 1 &&
    unsigned(aSlot->leases) == Slot::Caller && unsigned(bSlot->leases) == Slot::Caller,
    "successful flush retry retires the unresolved lease exactly once");
  ZmAssert_(!queue.flushRx(rx.ptr()) && !queue.close());
  ZuCHECK(!memcmp(held, device.frame, sizeof(device.frame)) &&
    backing.final().is<ZeException>(), "caller-held Rx backing survives VI teardown");
  rx->free(held);
  tx->free(a);
  tx->free(b);
  tx->free(c);
  ZmAssert_(backing.final().is<void>());
  ZuCHECK(!device.registrations && !device.drivers, "copy modes need no DMA backing");
}

static void recycle()
{
  ZuTestScope(recycle);
  auto rx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::Rx, 64, 1514, 0, 0, 64}};
  auto tx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::TxUDP, 1, 64, 0, 0, 64}};
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  PoolSet backing;
  ZmAssert_(backing.alloc(rx.ptr(), pools, {}, 1500, {}).is<void>());

  uint8_t *packets[64]{};
  for (auto &p : packets) p = rx->alloc();
  ZmSemaphore release;
  auto returnSlots = [&rx, &packets, &release](unsigned first) {
    release.wait();
    for (unsigned i = first; i < 64; i += 2) rx->free(packets[i] + 6);
  };
  ZmThread even{[&returnSlots] { returnSlots(0); }};
  ZmThread odd{[&returnSlots] { returnSlots(1); }};
  release.post();
  release.post();
  even.join();
  odd.join();
  uint64_t slots = 0;
  for (auto &p : packets) {
    p = rx->alloc();
    ZmAssert_(p);
    slots |= uint64_t(1) << rx->find(p)->id;
  }
  ZuCHECK(~slots == 0 && !rx->alloc(),
    "concurrent interior returns restore each distinct slot exactly once");
  for (auto p : packets) rx->free(p);

  Loop loop;
  ZmAssert_(!loop.start(*rx, 2, 1));
  auto packet = tx->alloc();
  auto slot = tx->find(packet);
  memset(packet, 0x76, 64);
  bool bytes = true;
  for (unsigned i = 0; i < 4096; ++i) {
    packet[63] = uint8_t(i);
    if (!loop.send(*rx, slot, packet, 64)) { bytes = false; break; }
    RxFrame received{};
    Completion done{};
    ZmAssert_(loop.receive(*rx, received) && loop.retire(done));
    bytes &= received.length == 64 && !memcmp(received.data, packet, 64) &&
      done.slot == slot && done.length == 64;
    rx->free(received.data);
    done.slot->release(Slot::Submitted);
    loop.refill(*rx);
  }
  ZuCHECK(bytes, "loop rings preserve bytes and request identities through repeated wrap");
  loop.stop(*rx);
  tx->free(packet);
  ZmAssert_(backing.final().is<void>());
}

static void compatibility()
{
  ZuTestScope(compatibility);
  Provider device;
  provider = &device;
  device.reference = device.compat = true;
  ef_pd pd{};
  Queue queue;
  NifCf cf;
  cf.rxDepth = cf.txDepth = 8;
  ZmAssert_(!queue.open(pd, 3, cf, 1522));
  auto rx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::Rx, 3, 1522, 0, 0, 64}};
  auto tx = ZmRef<BufPool>{new BufPool{Zi::IOBufType::TxUDP, 1, 64, 0, 0, 64}};
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  PoolSet backing;
  ZmAssert_(backing.alloc(rx.ptr(), pools, {}, 1500, queue.dma()).is<void>());
  ZmAssert_(!queue.prepare(*rx, backing.txCapacity()));
  ZuCHECK(!queue.zeroCopy() && !strcmp(queue.rxMode(), "SDK copy") && !device.registrations,
    "compatibility VI selects posted software copies and CTPIO");
  auto p = reinterpret_cast<uint8_t *>(uintptr_t(device.rxAddresses[0])) + device.prefix;
  memset(p, 0x69, 1522);
  device.rxEvents[0].rx.type = EF_EVENT_TYPE_RX;
  device.rxEvents[0].rx.rq_id = device.rxIDs[0];
  device.rxEvents[0].rx.len = 1522 + device.prefix;
  device.rxEvents[0].rx.flags = EF_EVENT_FLAG_SOP;
  device.rxEvents[1].rx.type = EF_EVENT_TYPE_RX;
  device.rxEvents[1].rx.rq_id = device.rxIDs[1];
  device.rxEvents[1].rx.len = 1523 + device.prefix;
  device.rxEvents[1].rx.flags = EF_EVENT_FLAG_SOP;
  device.rxEvents[2].rx_discard.type = EF_EVENT_TYPE_RX_DISCARD;
  device.rxEvents[2].rx_discard.rq_id = device.rxIDs[2];
  device.rxEvents[2].rx_discard.subtype = EF_EVENT_RX_DISCARD_TRUNC;
  device.nRx = 3;
  RxFrame frames[3]{};
  int error = 0;
  auto count = queue.receive(*rx, frames, error);
  ZuCHECK(count == 1 && !error && frames[0].data == p && frames[0].length == 1522 &&
    p[1521] == 0x69 && !device.releases && queue.rxDropped() == 2,
    "SDK copy events expose the canonical slot, reject oversized frames and handle discards");
  rx->free(p);
  unsigned unresolved = 0;
  ZmAssert_(!queue.flushRx(rx.ptr()) && !queue.flushTx(unresolved) &&
    !queue.close() && backing.final().is<void>());
}

static void dmaBurst()
{
  ZuTestScope(dmaBurst);
  Provider device;
  provider = &device;
  device.drivers = 1;
  ZiMultiplex mx;
  NifCf cf;
  cf.rxDepth = cf.txDepth = 8;
  ZmRef<Nif> nif = new Nif{
    &mx, cf, {42, 1500, 1, {2, 0, 0, 0, 0, 1}}, OpenedPort{{}, 3}};
  auto rx = nif->bufPool(Zi::IOBufType::Rx, 8, 1514, 0, 0, 64);
  auto tx = nif->bufPool(Zi::IOBufType::TxUDP, 32, 64, 0, 0, 4096);
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  ZmAssert_(nif->alloc(rx.ptr(), pools).is<void>() && mx.start());
  ZmAssert_(nif->start([&rx](uint8_t *data, unsigned, ZiRxBurst *) { rx->free(data); }));
  uint8_t *held[16];
  for (auto &p : held) p = tx->alloc();
  auto a = tx->alloc(), b = tx->alloc(), c = tx->alloc();
  for (auto p : {a, b, c}) {
    ZmAssert_(p);
    memset(p, 0x6a, 64);
  }
  ZuCHECK(onTx(mx, [&nif, &device, a, b, c] {
    const Zpkt::TxPacket frames[]{{a, 64}, {b, 64}, {c, 64}};
    // The fixture's transmit ring has 15 usable descriptor credits.
    device.tx.txq.added = device.tx.txq.removed + 13;
    if (nif->send(frames) != 2 || device.txPushes != 1 || device.txPushed != 15 ||
	device.nIDs != 2 || nif->txReady(a) != Zi::NotReady || nif->txReady(b) != Zi::NotReady ||
	nif->txReady(c) != Zi::OK || nif->send({frames + 2, 1}) || device.txPushes != 1)
      return false;
    device.txEvents[0].tx.type = EF_EVENT_TYPE_TX;
    device.nTx = 1;
    return nif->pollTx() == 2 && nif->txReady(a) == Zi::OK && nif->txReady(b) == Zi::OK;
  }), "DMA vector pushes the accepted prefix once and retires both leases on completion");
  ZuCHECK(onTx(mx, [&nif, &device, c] {
    return nif->send(c, 64) == Zi::OK && device.txPushes == 2 &&
      nif->txReady(c) == Zi::NotReady;
  }), "scalar DMA sends push immediately");
  ZmAssert_(nif->stop());
  for (auto p : held) tx->free(p);
  tx->free(a);
  tx->free(b);
  tx->free(c);
  nif->final();
  mx.stop();
  ZuCHECK(!device.registrations && !device.drivers,
    "quiescence releases outstanding DMA submissions and backing");
}

static void ctpioAdmission()
{
  ZuTestScope(ctpioAdmission);
  Provider device;
  provider = &device;
  device.reference = true;
  device.drivers = 1; // The fixture supplies the already opened PD handle.
  ZiMultiplex mx;
  NifCf cf;
  cf.rxDepth = cf.txDepth = 8;
  ZmRef<Nif> nif = new Nif{
    &mx, cf, {42, 1500, 1, {2, 0, 0, 0, 0, 1}}, OpenedPort{{}, 3}};
  auto rx = nif->bufPool(Zi::IOBufType::Rx, 1, 1514, 0, 0, 64);
  auto tx = nif->bufPool(Zi::IOBufType::TxUDP, 3, 64, 0, 0, 64);
  Zi::IOBufPoolList pools;
  pools.pushNode(tx.ptr());
  ZmAssert_(nif->alloc(rx.ptr(), pools).is<void>() && mx.start());

  auto receive = [&rx](uint8_t *data, unsigned, ZiRxBurst *) { rx->free(data); };
  auto held = rx->alloc();
  ZuCHECK(!nif->start(receive) && nif->error(),
    "reference mode requires a free writable Rx slot at startup");
  rx->free(held);
  unsigned callbacks = 0;
  auto stopped = [&mx, &callbacks] {
    ZmAssert_(mx.invoked(mx.txThread()));
    ++callbacks;
  };
  ZmAssert_(nif->start(receive, stopped));
  auto a = tx->alloc(), b = tx->alloc(), c = tx->alloc();
  for (auto packet : {a, b, c}) {
    ZmAssert_(packet);
    memset(packet, 0x6a, 64);
  }
  device.tx.evq.min_unused_evq_slots = 0;
  ZuCHECK(onTx(mx, [&nif, &device, a] {
    return nif->send(a, 64) == Zi::NotReady && nif->txReady(a) == Zi::OK &&
      !device.writes && !device.fallbacks;
  }), "scalar refusal precedes any CTPIO operation or lease");
  device.tx.evq.min_unused_evq_slots = 1;
  device.fallbackFailAt = 2;
  device.fallbackError = EIO;
  ZuCHECK(onTx(mx, [&nif, &device, a, b, c] {
    const Zpkt::TxPacket frames[]{{a, 64}, {b, 64}, {c, 64}};
    return nif->send(frames) == 2 && device.writes == 2 && device.fallbacks == 2 &&
      nif->error() && nif->send(c, 64) == Zi::IOError && !nif->send(frames);
  }), "post-write failure publishes the error after accepting exactly the first two frames");

  tx->free(b);
  device.txEvents[0].tx.type = EF_EVENT_TYPE_TX;
  device.nTx = 1;
  ZuCHECK(onTx(mx, [&nif] { return nif->pollTx() == 1 && !nif->pollTx(); }),
    "successful prefix entry still retires after admission closes");
  device.flushError = ETIMEDOUT;
  ZuCHECK(!nif->stop() && nif->error() && !callbacks && !tx->alloc(),
    "failed flush holds the unresolved Tx lease and defers the stopped callback");
  ZuCHECK(!nif->start(receive) && nif->error(),
    "restart refuses while native ownership is unresolved");
  device.flushError = 0;
  ZuCHECK(nif->stop() && callbacks == 1 && tx->alloc() == b,
    "retry retires the original slot and invokes the deferred callback once on Tx");

  device.fallbackError = EIO;
  device.fallbackFailAt = 0;
  ZmAssert_(nif->start(receive, stopped));
  ZuCHECK(onTx(mx, [&nif, a, c] {
    return nif->send(a, 64) == Zi::OK && nif->error() && nif->send(c, 64) == Zi::IOError;
  }), "a scalar send returns acceptance when fallback fails after CTPIO");
  ZmAssert_(nif->stop() == false && callbacks == 2);
  device.fallbackError = 0;
  ZmAssert_(nif->start(receive, stopped));
  ZuCHECK(onTx(mx, [&nif, &device, a, c] {
    if (nif->send(a, 64) != Zi::OK) return false;
    device.txEvents[0].tx_error.type = EF_EVENT_TYPE_TX_ERROR;
    device.nTx = 1;
    return !nif->pollTx() && nif->error() && nif->send(c, 64) == Zi::IOError;
  }), "a Tx error event also closes admission while the accepted slot remains leased");
  ZmAssert_(!nif->stop() && callbacks == 3);
  ZmAssert_(nif->start(receive, stopped));
  device.rxEvents[0].generic.type = EF_EVENT_TYPE_OFLOW;
  device.nRx = 1;
  ZmSemaphore rxDone;
  mx.rxRun([&nif, &rxDone] { nif->rx(); rxDone.post(); });
  ZuCHECK(!rxDone.timedwait(Zm::now() + ZuTime{2}) && nif->error() && !nif->ready(),
    "an Rx overflow closes the run and returns control to the receiver");
  ZmAssert_(!nif->stop() && callbacks == 4);
  tx->free(a);
  tx->free(b);
  tx->free(c);
  nif->final();
  mx.stop();
  ZuCHECK(!nif->mx() && !device.drivers, "final releases physical fixture ownership");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiLog::init("ZpktSfTest");
  ZiLog::start();
  ZuTestMain();
  ZuTestCall(loop);
  ZuTestCall(loopBurst);
  ZuTestCall(postedDMA);
  ZuTestCall(referencesAndCTPIO);
  ZuTestCall(recycle);
  ZuTestCall(compatibility);
  ZuTestCall(dmaBurst);
  ZuTestCall(ctpioAdmission);
  ZiLog::stop();
}

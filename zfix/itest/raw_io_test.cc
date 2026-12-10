//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "../test/ZfixTestAllocator.hh"

#include <stdlib.h>
#include "test_failure.hh"

#include <zof/ZuTestUtil.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiTx.hh>
#include <zof/ZfixClient.hh>
#include <zof/ZfixServer.hh>

#include "transport_fixture.hh"

using namespace ZuTestUtil;
using namespace Zfix;
#ifdef ZFIX_TEST_TLS
using Network = Zfix::TLS;
#else
using Network = Zfix::TCP;
#endif
struct Packet {
  ZuCSpan	value;
  ZuCSpan	data;
  uint64_t	seqNo = 0;
  bool		possDup = false;
};

ZfStruct(, (Packet), (value, (FIX::ID<11>), String),
  (data, (FIX::ID<58>), String));
using PacketFIXFields = ZuTypeConcat<Zfix::SessionFields<Packet>, ZfFields_Packet>;
PacketFIXFields ZuFields_(Packet *, ZuFacet::FIX *);
ZfStructImpl(Packet); ZfStructImpl(Packet, FIX);
// A deliberately external schema for a built-in control MsgType. There are
// no managed Session::Logon fields, admission, header matching or sequence semantics.
using Response = MT<Packet, "8">;
using Entry = MT<Packet, "A", ZuFacet::FIX, NoDiscrim, ZuTypeList<Response>>;
using Dictionary = MTList<Entry, Response>;
// RawOutput is a shared core object; its application FIFO needs its own links.
using OutputQueue = ZmList<RawOutput::Ref, ZmListHeapID<"Zfix.RawIOTest.Queue">>;
struct TestState {
  ZmSemaphore		listening, done, drained, stoppedOne, stopPending, rxStopped;
  ZmFn<void()>		release;
  ZmAtomic<unsigned>	errors{0}, received{0}, published{0}, complete{0}, closed{0}, paused{0},
    cancelled{0}, refused{0};
  unsigned		port = 0, payload = 4;
  bool			pause = false, deferStop = false, quota = false, setup = false;
  ZmRef<ZiIOBuf>	text;

  void markFailed() { ++errors; done.post(); }

  void stopped() { if (closed.xchAdd(1) == 1) drained.post(); stoppedOne.post(); }
};

static SessionConfig config() {
  SessionConfig c; c.mode = Transport::Raw; c.identity.version = Version::N;
  c.identity.local = "UNUSED"; c.identity.peer = "UNUSED";
  c.heartBtInt = 1; c.logonTimeout = ZuTime{0, 1}; return c;
}
static LinkLimits limits(TestState *s) {
  LinkLimits l; if (s->quota) l.wire.queuedBytes = l.wire.adminBytes = 0; return l;
}
static unsigned seq(unsigned i) { return i == 1 ? 2 : 17; }
template <typename Impl, typename Base, bool Client>
struct Peer : Base {
  // Application Rx owns input progression and deferred resume state.
  unsigned		received = 0;
  bool			allowed = false, retried = false;
  const RawInput	*pausedInput = nullptr;
  // Manager output belongs only to Tx.
  alignas(Zm::CacheLineSize)
  OutputQueue		queue;

  using Base::app;
#if defined(ZFIX_TEST_AFXDP) && !defined(ZFIX_TEST_TLS)
  Zfix::WireGeometry fixGeometryTx() { return ZfixTest::packetGeometry(this); }
#endif
  using W = Zfix::Work<ZmRef<const RawInput>, Impl>;
  struct WorkReply {
    Peer		*peer;
    typename W::Ref	work;
    ZuCSpan		data;
    unsigned		index;

    void operator ()() {
      auto c = peer->context(work->input()->connection, index); Fmt::Error error;
      if (!peer->template reply<Entry, Response>(*work->input(), Packet{"res", data},
	201 + index, peer->routing(), c, true,
	  error)) ZfixTest_FAIL(*peer->state());
    }
  };

  struct WorkRun {
    Peer		*peer;
    typename W::Ref	work;
    ZuCSpan		data;
    unsigned		index;

    void operator ()() {
      if (peer->app()->rxInvoked() || peer->app()->txInvoked() ||
	data != peer->state()->text->cspan() ||
	Fmt::frame(work->input()->frame.wire).state != Fmt::FrameState::Complete)
	ZfixTest_FAIL(*peer->state());
      peer->app()->rxRun(WorkReply{peer, work, data, index});
    }
  };

  template <typename Hub> explicit Peer(Hub *hub) : Base{hub, config()} { }

  auto self() { return static_cast<Impl *>(this); }
  auto state() { return this->app()->state; }

  TxConfig routing() {
    TxConfig c; c.mode = Transport::Raw; c.beginString = "FIX.9.9";
    c.identity.local = Client ? "EXTERNAL-C" : "EXTERNAL-S";
    c.identity.peer = Client ? "EXTERNAL-S" : "EXTERNAL-C";
    return c;
  }

  TxContext context(uint64_t connection, unsigned i) {
    TxContext c{0, connection, seq(i), i == 3};
    c.sendingTime = {ZuDateTimeScan::FIX{}, "20000101-00:00:00"};
    c.possDup = i == 3; if (c.possDup) c.origSendingTime = c.sendingTime;
    return c;
  }

  RawOutput::Ref packet(uint64_t connection, unsigned i) {
    Fmt::Error error;
    auto body = TxBody::encodeRaw<Entry>(this->app()->fixBodyAllocator(),
        Packet{Client ? "req" : "res", state()->text->cspan()},
      (Client ? 101 : 201) + i, true, error);
    if (error) { ZfixTest_FAIL(*state()); return {}; }
    auto out = RawOutput::encode(this->txAllocator()->allocBuf(this),
      body, routing(), context(connection, i), error);
    if (error) ZfixTest_FAIL(*state()); return out;
  }

  void enqueue(RawOutput::Ref out) {
    this->app()->txRun([this, out = ZuMv(out)]() mutable { queue.push(ZuMv(out)); flush(); });
  }

  void flush() {
    while (auto node = queue.headNode()) {
      auto result = this->sendRaw_(node->data());
      if (result == RawSend::Accepted) { queue.shift(); continue; }
      if (state()->quota && result == RawSend::Overload) {
	++state()->refused; state()->done.post(); return;
      }
      if (result != RawSend::Held && result != RawSend::Overload) ZfixTest_FAIL(*state());
      return;
    }
  }

  void fixRawUpRx(uint64_t connection) {
    if (!this->app()->rxInvoked() || connection != 1) ZfixTest_FAIL(*state());
    if constexpr (Client) for (unsigned i = 0; i < 4; ++i) enqueue(packet(connection, i));
  }

  bool fixRawRx(ZmRef<RawInput> msg, Fmt::Limits l) {
    if (!this->app()->rxInvoked() || msg->connection != 1) ZfixTest_FAIL(*state());
    if (!Client && state()->pause && !allowed) {
      if (pausedInput) ZfixTest_FAIL(*state()); pausedInput = msg.ptr(); ++state()->paused;
      this->app()->mx()->run([this, c = msg->connection] {
	this->app()->rxRun([this, c] { allowed = true; this->resumeRaw_(c); });
      }, 5);
      return false;
    }
    if (pausedInput && !retried) { if (msg.ptr() != pausedInput) ZfixTest_FAIL(*state());
      retried = true; }
    Fmt::MessageHandler<Packet> h{msg->frame, l}; auto p = h.ctor();
    if (!h.valid()) { ZfixTest_FAIL(*state()); return true; }
    if (msg->frame.msgType != (Client ? "8" : "A")) ZfixTest_FAIL(*state());
    if (p.value != (Client ? "res" : "req") || p.data != state()->text->cspan() ||
	p.seqNo != seq(received) || msg->frame.beginString != "FIX.9.9" ||
	p.possDup != (received == 3)) ZfixTest_FAIL(*state());
    ++state()->received;
    if constexpr (!Client) {
      constexpr uint64_t Extra =
	ZmHeapAllocSize<sizeof(WorkRun) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{} +
	ZmHeapAllocSize<sizeof(WorkReply) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{};
      Fmt::Error error; auto work = this->work(ZmRef<const RawInput>{msg}, error, Extra);
      if (!work || error) ZfixTest_FAIL(*state());
      else this->app()->mx()->run(WorkRun{this, work, p.data, received}, 5);
    }
    if (++received == 4 && Client) state()->done.post();
    return true;
  }

  Fmt::Error fixReplyRx(Entry *, Response *, const RawInput &input) {
    if (!this->app()->rxInvoked()) ZfixTest_FAIL(*state());
    // Raw manager accepts the fixture's repeated/low wire sequences explicitly.
    return input.connection == this->rawConnection() ? Fmt::Error{} :
      Fmt::Error{Fmt::ErrorCode::Unresolved, 35};
  }

  void fixRawSubmittedTx(RawOutput::Ref out, unsigned result) {
    if (result == RawSend::Accepted) return;
    if (result == RawSend::Held || result == RawSend::Overload) {
      queue.push(ZuMv(out)); return;
    }
    ZfixTest_FAIL(*state());
  }

  void fixRawPublishedTx(const RawOutput &out) {
    if (!this->app()->txInvoked() || out.context().epoch
      || out.body()->msgType() != (Client ? "A" : "8")) ZfixTest_FAIL(*state());
    ++state()->published;
  }

  void fixRawCompleteTx(TxBody::Ref b, TxContext c, bool ok) {
    if (!this->app()->txInvoked() || c.epoch || !ok
      || b->msgType() != (Client ? "A" : "8")) ZfixTest_FAIL(*state());
    ++state()->complete;
  }

  void fixRawWritableTx(uint64_t) { flush(); }

  void fixRawFaultRx(uint64_t, Fmt::Error) { ZfixTest_FAIL(*state()); }

  void fixRawFaultTx(uint64_t, Fmt::Error) { ZfixTest_FAIL(*state()); }

  void fixRawStopRx(uint64_t, RawStopRequest &request) {
    if (!this->app()->rxInvoked()) ZfixTest_FAIL(*state());
    if (!state()->deferStop) return;
    this->app()->mx()->run([this, done = request.defer()] {
      ++state()->cancelled; done();
      if (state()->setup) this->app()->rxRun([this] { state()->rxStopped.post(); });
    }, 5);
  }

  void fixRawStopTx(uint64_t, RawStopRequest &request) {
    if (!this->app()->txInvoked()) ZfixTest_FAIL(*state());
    queue.clean();
    if (!state()->deferStop) return;
    if (state()->setup) {
      state()->release = ZmFn<void()>{[this, done = request.defer()] {
	this->app()->txRun([this, done] { ++state()->cancelled; done(); });
      }};
      state()->stopPending.post(); return;
    }
    this->app()->mx()->run([this, done = request.defer()] {
      ++state()->cancelled; done();
    }, 5);
  }

  void fixRawStoppedRx(uint64_t c, bool) {
    if (!this->app()->rxInvoked() || c != (state()->setup ? 0 : 1)) ZfixTest_FAIL(*state());
      state()->stopped();
  }
};

struct CliHub : RawClient<CliHub, Dictionary, Network> {
  using Base = RawClient<CliHub, Dictionary, Network>;
  struct Link;
  TestState	*state;

  explicit CliHub(TestState *s) : Base{HubLimits{.link = limits(s)}}, state{s} { }

  unsigned reconnFreq() const { return 0; }

  bool init(Network::ClientParams params);
};

struct CliHub::Link : public ZmHeap<Link>, Peer<Link, RawCliLink<CliHub, Link, Dictionary,
  Network>, true> {
friend inline ZuStringT<"Zfix.raw_io_test.Link"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete; using Peer::Peer; };

bool CliHub::init(Network::ClientParams params) {
  Zi::IOBufAllocator *rx = nullptr;
  Zi::IOBufAllocator *tx = nullptr;
  if (!params.rxAllocator()) {
    rx = Link::rxAllocator(params.multiplex());
    params.rxAllocator(rx);
  }
  if (!params.txAllocator()) {
    tx = Link::txAllocator(params.multiplex());
    params.txAllocator(tx);
  }
  return Zfix::RawClient<CliHub, Dictionary, Network>::init(ZuMv(params));
}

struct SrvHub : RawServer<SrvHub, Dictionary, Network> {
  using Base = RawServer<SrvHub, Dictionary, Network>;
  struct Link;
  TestState	*state;

  explicit SrvHub(TestState *s) : Base{HubLimits{.link = limits(s)}}, state{s} { }

  ZiConnection *accepted(const ZiCxnInfo &);

  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 1; }

  void listening(const ZiListenInfo &i) { state->port = i.port; state->listening.post(); }

  void listenFailed(bool) { ZfixTest_FAIL(*state); state->listening.post(); }

  bool init(Network::ServerParams params);
};

struct SrvHub::Link : public ZmHeap<Link>, Peer<Link, RawSrvLink<SrvHub, Link, Dictionary,
  Network>, false> {
friend inline ZuStringT<"Zfix.raw_io_test.Link"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete; using Peer::Peer; };

bool SrvHub::init(Network::ServerParams params) {
  Zi::IOBufAllocator *rx = nullptr;
  Zi::IOBufAllocator *tx = nullptr;
  if (!params.rxAllocator()) {
    rx = Link::rxAllocator(params.multiplex());
    params.rxAllocator(rx);
  }
  if (!params.txAllocator()) {
    tx = Link::txAllocator(params.multiplex());
    params.txAllocator(tx);
  }
  return Zfix::RawServer<SrvHub, Dictionary, Network>::init(ZuMv(params));
}

ZiConnection *SrvHub::accepted(const ZiCxnInfo &i) {
  auto link = new Link{this};
  ownLink(ZmRef{link});
  return new Link::Cxn{this, i, link};
}
static void loopback(bool pause, bool stop, bool quota, unsigned payload = 4) {
  ZuTestScope(loopback);
  TestState state; state.pause = pause; state.deferStop = stop; state.quota = quota;
    state.payload = payload;
  state.text = ZfixTest::Allocator<Zi::IOBufBuiltinAllocator<Zi::IOBufType::App,
    ZiIOBuf, ZiIOBuf_DefltSize>>::get()->allocBuf();
  state.text->ensure(payload);
  constexpr char Bits[] = "ABCD";
  for (unsigned i = 0; i < payload; ++i) state.text->data()[i] = Bits[i % (sizeof(Bits) - 1)];
  state.text->length = payload;
  SrvHub server{&state}; CliHub client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(5)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  typename Network::ServerParams sp{&mx, "3", "4"}; typename Network::ClientParams cp{&mx, "3",
    "4"};
#ifdef ZFIX_TEST_TLS
  const char *cert = getenv("ZFIX_TEST_CERT"), *key = getenv("ZFIX_TEST_KEY");
  if (!cert || !key) { ZuCheck(cert && key); mx.stop(); return; }
  sp.certPath(cert).keyPath(key); cp.caPath(cert);
#endif
  bool si = server.init(ZuMv(sp)), ci = client.init(ZuMv(cp)); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  ZmRef<CliHub::Link> link = new CliHub::Link{&client};
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0);
  ZfixTest::connect(link.ptr(), state.port);
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0);
  link->disconnect(); ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop(); link = nullptr;
  ZuCheck(!state.errors.load_() && state.closed.load_() == 2);
  if (quota) ZuCheck(state.refused.load_() && !state.published.load_()
    && !state.complete.load_() && !state.received.load_());
  else {
    ZuCheck(state.published.load_() == 8 && state.complete.load_() == 8
      && state.received.load_() == 8);
    ZuCheck(state.paused.load_() == unsigned(pause));
  }
  ZuCheck(state.cancelled.load_() == (stop ? 4 : 0));
}
// Repeated stop during setup drains its continuation before notifying the manager.
// Each stop must await both owners even when the connection counter stays zero.
static void setupCleanup(bool deferred) {
  ZuTestScope(setupCleanup);
  TestState state; state.setup = true; state.deferStop = deferred;
  CliHub client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(5)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  typename Network::ClientParams params{&mx, "3", "4"};
#ifdef ZFIX_TEST_TLS
  params.caPath(getenv("ZFIX_TEST_CERT"));
#endif
  bool init = client.init(ZuMv(params)); ZuCheck(init);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool up = init && client.start(); ZuCheck(up);
  ZmRef<CliHub::Link> link = new CliHub::Link{&client};
  for (unsigned i = 0; i < 3; ++i) {
    client.rxRun([link] { link->connect(ZfixTest::ServerIP, 1); link->disconnect_(false); });
    if (deferred) {
      ZuCheck(state.stopPending.timedwait(Zm::now(5)) == 0 && state.release);
      ZuCheck(state.rxStopped.timedwait(Zm::now(5)) == 0);
      ZuCheck(state.stoppedOne.trywait() != 0);
      auto release = ZuMv(state.release); if (release) release();
    }
    ZuCheck(state.stoppedOne.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.closed.load_() == i + 1);
    ZuCheck(state.cancelled.load_() == (deferred ? 2*(i + 1) : 0));
    ZuCheck(!state.published.load_() && !state.complete.load_() && !state.received.load_());
  }
  bool stopped = client.stop(); ZuCheck(stopped);
  client.final(); mx.stop(); link = nullptr;
  ZuCheck(!state.errors.load_());
}

// Keep the application's server link while three physical clients displace one
// another. Old manager drains and a real native sent notification stay pending
// while successors exchange complete frames through the Raw engine.
struct SwapState {
  ZmSemaphore		listening, clientUp, serverUp, reply, oldOutput, rxPending, txPending,
    rxReleased, recordReleased, clientStopped, serverStopped, outputDone, lastClosed;
  ZmAtomic<unsigned>	errors{0}, clientUps{0}, serverUps{0}, replies{0}, clientStops{0},
    serverStops{0}, rxStops{0}, txStops{0}, completed{0}, failed{0};
  unsigned		port = 0;

  void markFailed() { ++errors; reply.post(); }
};

template <typename Impl, typename Base, bool Client>
struct SwapPeer : Base {
  // The application owns each deferred stop handle on its named shard.
  RawStopFn		rxStop;
  alignas(Zm::CacheLineSize)
  RawStopFn		txStop;
  ZmRef<ZiIOBuf>	oldOutput;
  ZmRef<ZiIOBuf>	firstOutput;
  bool		holdFirst = true;

  template <typename Hub> explicit SwapPeer(Hub *hub) : Base{hub, config()} { }

  auto state() { return this->app()->state; }

  void fixRawUpRx(uint64_t c) {
    if (!this->app()->rxInvoked()) ZfixTest_FAIL(*state());
    if constexpr (Client) {
      if (c != 1) ZfixTest_FAIL(*state());
      ++state()->clientUps; state()->clientUp.post();
    } else {
      if (c != state()->serverUps.xchAdd(1) + 1) ZfixTest_FAIL(*state());
      state()->serverUp.post();
    }
  }

  TxConfig routing() {
    TxConfig c; c.mode = Transport::Raw; c.beginString = "FIX.9.9";
    c.identity.local = Client ? "EXTERNAL-C" : "EXTERNAL-S";
    c.identity.peer = Client ? "EXTERNAL-S" : "EXTERNAL-C";
    return c;
  }

  TxContext context(uint64_t connection) {
    TxContext c{0, connection, 17};
    c.sendingTime = {ZuDateTimeScan::FIX{}, "20000101-00:00:00"}; return c;
  }

  void request() {
    this->app()->rxRun([this] {
      Fmt::Error error;
      if (!this->template send<Entry>(Packet{"req", "ABCD"}, 101, routing(),
	  context(this->rawConnection()), true, error)) ZfixTest_FAIL(*state());
    });
  }

  bool fixRawRx(ZmRef<RawInput> msg, Fmt::Limits limits) {
    Fmt::MessageHandler<Packet> handler{msg->frame, limits}; auto p = handler.ctor();
    if (!this->app()->rxInvoked() || !handler.valid() ||
	msg->connection != this->rawConnection() || p.data != "ABCD" ||
	p.value != (Client ? "res" : "req") || p.seqNo != 17) {
      ZfixTest_FAIL(*state()); return true;
    }
    if constexpr (Client) { ++state()->replies; state()->reply.post(); }
    else {
      Fmt::Error error;
      if (!this->template reply<Entry, Response>(*msg, Packet{"res", p.data}, 201, routing(),
	  context(msg->connection), true, error)) ZfixTest_FAIL(*state());
    }
    return true;
  }

  bool fixSendTx(ZmRef<ZiIOBuf> b) {
    if constexpr (!Client) if (holdFirst) {
      holdFirst = false;
      firstOutput = b;
    }
    return Base::fixSendTx(ZuMv(b));
  }

  Fmt::Error fixReplyRx(Entry *, Response *, const RawInput &input) {
    return input.connection == this->rawConnection() ? Fmt::Error{} :
      Fmt::Error{Fmt::ErrorCode::Unresolved, 35};
  }

  void txPacketized(const ZiIOBuf *plain, ZmRef<ZiIOBuf> packet) {
    if constexpr (!Client) if (firstOutput.ptr() == plain) firstOutput = packet;
    Base::txPacketized(plain, ZuMv(packet));
  }

  void sent(ZmRef<ZiIOBuf> b, bool ok) {
    if constexpr (Client) Base::sent(ZuMv(b), ok);
    else {
      // Keep native socket accounting intact. Hold only this real buffer's Raw
      // completion, which Wire must retire when the next connection is bound.
      this->app()->txRun([this, b, ok]() mutable {
	  if (b.ptr() == firstOutput.ptr()) {
	    if (oldOutput || !ok) ZfixTest_FAIL(*state());
	    oldOutput = ZuMv(b); state()->oldOutput.post(); return;
	  }
	  this->transportSent(b, ok);
	});
      using Native = typename Network::template SrvLink<
	typename Impl::Hub, Impl, typename Base::RxBufAlloc, typename Base::TxBufAlloc>;
      Native::sent(ZuMv(b), ok);
    }
  }

  void fixRawCompleteTx(TxBody::Ref, TxContext c, bool ok) {
    if (!this->app()->txInvoked() || c.epoch) ZfixTest_FAIL(*state());
    if constexpr (!Client) {
      if (!ok) {
	if (c.connection != 1) ZfixTest_FAIL(*state());
	++state()->failed;
      } else { ++state()->completed; state()->outputDone.post(); }
    } else if (!ok) ZfixTest_FAIL(*state());
  }

  void fixRawSubmittedTx(RawOutput::Ref, unsigned result) {
    if (result != RawSend::Accepted) ZfixTest_FAIL(*state());
  }

  void fixRawFaultRx(uint64_t, Fmt::Error) { ZfixTest_FAIL(*state()); }
  void fixRawFaultTx(uint64_t, Fmt::Error) { ZfixTest_FAIL(*state()); }

  void fixRawStopRx(uint64_t c, RawStopRequest &request) {
    if (!this->app()->rxInvoked()) ZfixTest_FAIL(*state());
    if constexpr (!Client) {
      ++state()->rxStops;
      if (c == 1) { rxStop = request.defer(); state()->rxPending.post(); }
      if (c == 3) state()->lastClosed.post();
    }
  }

  void fixRawStopTx(uint64_t c, RawStopRequest &request) {
    if (!this->app()->txInvoked()) ZfixTest_FAIL(*state());
    if constexpr (!Client) {
      ++state()->txStops;
      if (c == 1) { txStop = request.defer(); state()->txPending.post(); }
      if (c == 3) state()->lastClosed.post();
    }
  }

  void fixRawStoppedRx(uint64_t c, bool) {
    if (!this->app()->rxInvoked()) ZfixTest_FAIL(*state());
    if constexpr (Client) {
      if (c != 1) ZfixTest_FAIL(*state());
      ++state()->clientStops; state()->clientStopped.post();
    } else {
      if (c != 3) ZfixTest_FAIL(*state());
      ++state()->serverStops; state()->serverStopped.post();
    }
  }

  void releaseRx() {
    this->app()->rxRun([this] {
      auto done = ZuMv(rxStop); if (!done) { ZfixTest_FAIL(*state()); return; }
      done(); done();
      this->app()->rxRun([this] { state()->rxReleased.post(); });
    });
  }

  void releaseRecord() {
    this->app()->txRun([this] {
      auto b = ZuMv(oldOutput); if (!b) { ZfixTest_FAIL(*state()); return; }
      firstOutput = nullptr;
      this->transportSent(b, true);
      this->app()->txRun([this] { state()->recordReleased.post(); });
    });
  }

  void releaseTx() {
    this->app()->txRun([this] {
      auto done = ZuMv(txStop); if (!done) { ZfixTest_FAIL(*state()); return; }
      done(); done();
    });
  }
};

struct SwapClient : RawClient<SwapClient, Dictionary, Network> {
  struct Link;
  SwapState	*state;

  explicit SwapClient(SwapState *s) : state{s} { }

  unsigned reconnFreq() const { return 0; }

  bool init(Network::ClientParams params);
};

struct SwapClient::Link : ZmHeap<Link>, SwapPeer<Link,
  RawCliLink<SwapClient, Link, Dictionary, Network>, true> {
friend inline ZuStringT<"Zfix.RawSwap.Client"> ZmHeapID(Link *);
  using SwapPeer::SwapPeer;
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
};

bool SwapClient::init(Network::ClientParams params) {
  Zi::IOBufAllocator *rx = nullptr;
  Zi::IOBufAllocator *tx = nullptr;
  if (!params.rxAllocator()) {
    rx = Link::rxAllocator(params.multiplex());
    params.rxAllocator(rx);
  }
  if (!params.txAllocator()) {
    tx = Link::txAllocator(params.multiplex());
    params.txAllocator(tx);
  }
  return Zfix::RawClient<SwapClient, Dictionary, Network>::init(ZuMv(params));
}

struct SwapServer : RawServer<SwapServer, Dictionary, Network> {
  struct Link;
  SwapState	*state;
  ZmRef<Link>	link;

  explicit SwapServer(SwapState *s) : state{s} { }

  ZiConnection *accepted(const ZiCxnInfo &);
  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 1; }
  void listening(const ZiListenInfo &i) { state->port = i.port; state->listening.post(); }
  void listenFailed(bool) { ZfixTest_FAIL(*state); state->listening.post(); }

  bool init(Network::ServerParams params);
};

struct SwapServer::Link : ZmHeap<Link>, SwapPeer<Link,
  RawSrvLink<SwapServer, Link, Dictionary, Network>, false> {
friend inline ZuStringT<"Zfix.RawSwap.Server"> ZmHeapID(Link *);
  using Hub = SwapServer;
  using SwapPeer::SwapPeer;
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
};

bool SwapServer::init(Network::ServerParams params) {
  Zi::IOBufAllocator *rx = nullptr;
  Zi::IOBufAllocator *tx = nullptr;
  if (!params.rxAllocator()) {
    rx = Link::rxAllocator(params.multiplex());
    params.rxAllocator(rx);
  }
  if (!params.txAllocator()) {
    tx = Link::txAllocator(params.multiplex());
    params.txAllocator(tx);
  }
  return Zfix::RawServer<SwapServer, Dictionary, Network>::init(ZuMv(params));
}

ZiConnection *SwapServer::accepted(const ZiCxnInfo &i) {
  if (!link) link = new Link{this};
  return new Link::Cxn{this, i, link.ptr()};
}

static void replacement() {
  ZuTestScope(replacement);
  SwapState state; SwapServer server{&state}; SwapClient client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  typename Network::ServerParams sp{&mx, "3", "4"};
  typename Network::ClientParams cp{&mx, "3", "4"};
#ifdef ZFIX_TEST_TLS
  const char *cert = getenv("ZFIX_TEST_CERT"), *key = getenv("ZFIX_TEST_KEY");
  if (!cert || !key) { ZuCheck(cert && key); mx.stop(); return; }
  sp.certPath(cert).keyPath(key); cp.caPath(cert);
#endif
  bool si = server.init(ZuMv(sp)), ci = client.init(ZuMv(cp)); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0);
  ZmRef<SwapClient::Link> a = new SwapClient::Link{&client};
  ZmRef<SwapClient::Link> b = new SwapClient::Link{&client};
  ZmRef<SwapClient::Link> c = new SwapClient::Link{&client};
  for (auto link : {a, b, c}) {
    ZfixTest::connect(link.ptr(), state.port);
    ZuCheck(state.clientUp.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.serverUp.timedwait(Zm::now(5)) == 0);
    link->request(); ZuCheck(state.reply.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.replies.load_() == state.clientUps.load_());
    if (link == a) ZuCheck(state.oldOutput.timedwait(Zm::now(5)) == 0);
    else ZuCheck(state.outputDone.timedwait(Zm::now(5)) == 0);
    if (link == b) {
      ZuCheck(state.rxPending.timedwait(Zm::now(5)) == 0);
      ZuCheck(state.txPending.timedwait(Zm::now(5)) == 0);
      ZuCheck(!state.serverStops.load_());
      server.link->releaseRx(); ZuCheck(state.rxReleased.timedwait(Zm::now(5)) == 0);
      ZuCheck(!state.serverStops.load_());
    }
  }
  server.link->releaseRecord(); ZuCheck(state.recordReleased.timedwait(Zm::now(5)) == 0);
  c->request(); ZuCheck(state.reply.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.replies.load_() == 4);
  ZuCheck(state.outputDone.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.clientUps.load_() == 3 && state.serverUps.load_() == 3 &&
    state.replies.load_() == 4 && state.failed.load_() == 1 && !state.serverStops.load_());
  c->disconnect();
  for (unsigned i = 0; i < 3; ++i)
    ZuCheck(state.clientStopped.timedwait(Zm::now(5)) == 0);
  // Both actual C stop hooks ran. A's external Tx drain remains outstanding.
  for (unsigned i = 0; i < 2; ++i)
    ZuCheck(state.lastClosed.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.rxStops.load_() == 3 && state.txStops.load_() == 3 &&
    !state.serverStops.load_());
  server.link->releaseTx(); ZuCheck(state.serverStopped.timedwait(Zm::now(5)) == 0);
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop(); a = b = c = nullptr; server.link = nullptr;
  ZuCheck(!state.errors.load_() && state.serverStops.load_() == 1 &&
    state.clientStops.load_() == 3 && state.completed.load_() == 3);
}

int main(int argc, char **argv) {
  parse(argc, argv); ZuTestMain();
  ZuTestCall(setupCleanup, false);
  ZuTestCall(setupCleanup, true);
  ZuTestCall(loopback, false, false, false);
  ZuTestCall(loopback, true, true, false);
  ZuTestCall(loopback, false, false, true);
  ZuTestCall(loopback, true, true, false, 2 * (1U << 14) + 1);
  ZuTestCall(replacement);
  return 0;
}

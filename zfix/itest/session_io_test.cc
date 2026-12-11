//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "../test/ZfixTestAllocator.hh"

#include <string.h>
#include <stdlib.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiLog.hh>
#ifdef Zfix_TEST_TLS
#include <zof/ZfixNet.hh>
using Net = Zfix::TLS;
#else
#include <zof/ZfixNet.hh>
using Net = Zfix::TCP;
#endif
#include <zof/ZtlsHMAC.hh>
#include <zof/ZfixClient.hh>
#include <zof/ZfixRx.hh>
#include <zof/ZfixSeq.hh>
#include <zof/ZfixServer.hh>

#include "test_failure.hh"
#include "transport_fixture.hh"

using namespace ZuTestUtil;

template <bool AppThread = false, typename Link> auto writer(Link &link) {
  if constexpr (Net::Encrypted) {
    if constexpr (AppThread) return link.txStream(link.txAllocator());
    else return link.txStream_(link.txAllocator());
  } else {
    if constexpr (AppThread) return link.txStream();
    else return link.txStream_();
  }
}

using namespace Zfix;

struct Progress {
  uint64_t	epoch = 0;
  RxProgress	rx;
  TxProgress	tx;
};

struct Order {
  ZuCSpan	id;
  unsigned	lane = 0;
  ZuBSpan	data, signature;
  uint64_t	seqNo = 0;
  bool		possDup = false;
};

ZfStruct(, (Order), (id, (FIX::ID<11>), String),
  (lane, (FIX::ID<7001>), UInt32),
  (data, (FIX::ID<95>, FIX::Binary<96>, FIX::Opt), Bytes),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
using OrderFIXFields = ZuTypeConcat<SessionFields<Order>, ZfFields_Order>;
OrderFIXFields ZuFields_(Order *, ZuFacet::FIX *);
ZfStructImpl(Order); ZfStructImpl(Order, FIX);
using OrderMsg = MT<Order, "D">;
using Reply0 = MT<Order, "8", ZuFacet::FIX, Discrim<7001, "0">>;
using Reply1 = MT<Order, "8", ZuFacet::FIX, Discrim<7001, "1">>;
using Reply2 = MT<Order, "8", ZuFacet::FIX, Discrim<7001, "2">>;
using Reply3 = MT<Order, "8", ZuFacet::FIX, Discrim<7001, "3">>;
using Lane0 = MT<Order, "D", ZuFacet::FIX, Discrim<7001, "0">, ZuTypeList<Reply0>>;
using Lane1 = MT<Order, "D", ZuFacet::FIX, Discrim<7001, "1">, ZuTypeList<Reply1>>;
using Lane2 = MT<Order, "D", ZuFacet::FIX, Discrim<7001, "2">, ZuTypeList<Reply2>>;
using Lane3 = MT<Order, "D", ZuFacet::FIX, Discrim<7001, "3">, ZuTypeList<Reply3>>;
using Dictionary = MTList<Lane0, Lane1, Lane2, Lane3, Reply0, Reply1, Reply2, Reply3>;
#ifdef Zfix_TEST_TLS
using Network = Zfix::TLS;
#else
using Network = Zfix::TCP;
#endif
static constexpr char SignedPayload[] =
  "8=FIX.4.4\1" "9=13\1" "35=D\1" "58=ABCD\1" "10=155\1" "\0"
  "8=FIX.4.4\1" "9=13\1" "35=8\1" "58=ABCD\1" "10=143\1";

template <typename O>
static bool verifySignature(const Fmt::FrameView &frame, ZuBSpan signature) {
  if (signature.length() != Ztls::HMAC<>::Size) return false;
  Fmt::FieldPos length, payload;
  if (Fmt::inspect<O>(frame.content, 93, length) ||
      Fmt::inspect<O>(frame.content, 89, payload) ||
      length.offset == UINT_MAX || payload.offset == UINT_MAX ||
      payload.offset + payload.length + 1 != frame.content.length()) return false;
  if (signature.data() != reinterpret_cast<const uint8_t *>(
      frame.content.data() + payload.offset)) return false;
  auto first = frame.msgType.data() - 3; // the profile covers the complete 35= field
  auto last = frame.content.data() + length.offset - 3; // immediately before 93=
  Ztls::HMAC<> mac;
  mac.start(ZuBSpan{"session fixture"});
  mac.update(ZuBSpan{ZuCSpan{first, uint64_t(last - first)}});
  uint8_t digest[Ztls::HMAC<>::Size]; mac.finish(digest);
  return signature == ZuBSpan{digest};
}

template <typename T> using Items = ZtArray<T, ZtArrayHeapID<"Zfix.SessionIOTest">>;
// Shared core TxBody objects cannot carry this application FIFO's links.
using PendingQueue = ZmList<TxBody::Ref, ZmListHeapID<"Zfix.SessionIOTest.Queue">>;
namespace Scenario {

  enum { Normal, Refused, PendingClose, LoadClose, PrepareRefused,
    DrainHold, PostedOverflow };
}

struct ServerLink;
struct TestState {
  RequestContext	retained;
  ZuCSpan		retainedID;
  ZuBSpan		retainedData, retainedSignature;
  const char		*retainedWire = nullptr;
  bool			signing = false; // immutable before workers start
  ZmAtomic<unsigned>	signedClient{0}, signedServer{0}, verifiedData{0}, verifiedAdmin{0};
  ZmSemaphore		contextReady;
  unsigned		workCase = 0; // immutable before workers start
  ZmSemaphore		workReady, workStop, workClientStopped;
  ZmSemaphore		workSent, workStarted, workDrained;
  ZmFn<void()>		workRelease, workDrain;
  ZmFn<bool()>		workIsDrained;
  bool			reverse = false; // immutable before workers start
  bool			keepContext = false; // immutable before workers start
  ZmSemaphore		listening, done, drained, timerDone, pending, stopPending, stoppedOne,
    socketSubmitted, socketInstalled;
  ZmFn<RxStats()>	rxSample; // invoked only on application Rx
  bool			adminTest = false, cutReplay = false;
  PostedState		replayCut;
  ZmFn<PostedState()>	adminSample; // application Rx-only snapshots
  ZmFn<TxStats()>	adminTx; // application Tx-only snapshots
  ZmFn<TxProgress()>	adminProgress;
  ZmFn<void()>		release; // published by Tx through stopPending, consumed once by main
  ZmAtomic<unsigned>	errors{0}, closed{0}, ready{0}, received{0}, businessSent{0},
    admission{0}, blocked{0}, periodic{0}, cancelled{0}, failures{0}, snapshots{0};
  unsigned		port = 0, listenPort = 0, mode = Transport::FIX4, heartbeat = 30,
    scenario = Scenario::Normal;
  ZmAtomic<unsigned>	listenFailures{0}, setupFailures{0}, overloadEvents{0};
  bool			expectListenFailure = false;
  unsigned		lane = 0, reconn = 0;
  SessionString		sub;
  ZmRef<ServerLink>	serverLink; // network Rx-owned; released after owner drains
  bool			asyncAdmission = false, forceBusy = false, trace = false;
  bool			lateBind = false;
  ZmSemaphore		logonSelected;
  ZmFn<void()>		bindLogon; // published through logonSelected
  ZmAtomic<unsigned>	logons{0}, refusedLogons{0};
  bool			asymmetric = false;
  ZmAtomic<unsigned>	traceRx{0}, traceTx{0}, traceLogons{0};
  ZmAtomic<unsigned>	busy{0}, downEvents{0};
  bool			setup = false, socketGate = false;
  bool			gateLogon = false;
  ZmSemaphore		clientTransportUp, serverTransportUp;

  void markFailed() {
    ++errors; done.post();
  }

  void stopped() { if (closed.xchAdd(1) == 1) drained.post(); stoppedOne.post(); }
};

static SessionConfig config(bool client, const TestState *s) {
  auto mode = s->mode; auto heartbeat = s->heartbeat;
  SessionConfig c; c.mode = mode; c.initiator = client; c.heartBtInt = heartbeat;
  c.identity.version = mode == Transport::FIXT11 ? Version::VT1_1 : Version::V4_4;
  c.appVerID = AppVersion::V5_0_SP2; c.identity.local = client ? "CLIENT" : "SERVER";
  c.identity.peer = client ? "SERVER" : "CLIENT";
  (client ? c.identity.localSub : c.identity.peerSub) = s->sub; return c;
}
static bool contains(ZuCSpan text, ZuCSpan term) {
  return text.find(term) >= 0;
}
template <typename Impl> struct Peer {
  using Msg = RxQueue::Node;
  using W = Zfix::Work<RequestContext, Impl>;
  const bool		client; // constructor-published role, stable on every shard

  // Application Rx owns dispatch/admission and its retained diagnostics/work.
  unsigned		replyCalls = 0, stopReports = 0;
  bool			refuseReply = false;
  TraceRef		rxTrace;
  AdmitFn		admission;
  typename W::Ref	pendingWork;

  // Tx owns sequence history and unsequenced work awaiting native admission.
  alignas(Zm::CacheLineSize)
  Items<TxHistory>	history;
  PendingQueue		queue;
  uint64_t		lastLoad = 0, pendingLoad = 0;
  bool			submitted = false;
  TraceRef		txTrace;
  struct DropWork {
    typename W::Ref	work;

    void operator ()() { work = nullptr; }
  };

  struct DropDispatch {
    Impl	*link;

    void operator ()() { link->app()->mx()->run(DropWork{ZuMv(link->pendingWork)}, 5); }
  };

  template <typename Entry> struct WorkReply {
    Peer		*peer;
    typename W::Ref	work;
    Order		order;

    void operator ()() {
      using Response = ZuType<0, typename Entry::Responses>;
      Fmt::Error error;
      if (!peer->self()->template reply<Entry, Response>(work->input(), Order{"res",
	order.lane}, 201, error))
	ZfixTest_FAIL(*peer->state());
    }
  };

  template <typename Entry> struct WorkRun {
    Peer		*peer;
    typename W::Ref	work;
    Order		order;

    void operator ()() {
      if (peer->self()->app()->rxInvoked() || peer->self()->app()->txInvoked() ||
	order.id != "req" || !work->input().template is<Entry>()) ZfixTest_FAIL(*peer->state());
      peer->self()->app()->rxRun(WorkReply<Entry>{peer, work, order});
    }
  };

  template <typename Entry>
  auto admitWork(const RequestContext &context, uint64_t extra) {
    Fmt::Error error;
    auto work = self()->template work<Entry>(context, error, extra);
    if (!work || error) { ZfixTest_FAIL(*state()); return work; }
    auto &local = self()->workBudget(); auto &hub = self()->app()->fixWorkRx();
    if (local.limits_().count != 1 || hub.limits_().count != 1) ZfixTest_FAIL(*state());
    auto failed = self()->template work<Entry>(context, error, UINT64_MAX);
    if (failed || error.code != Fmt::ErrorCode::Size) ZfixTest_FAIL(*state());
    failed = self()->template work<Entry>(context, error, extra);
    if (failed || error.code != Fmt::ErrorCode::Size) ZfixTest_FAIL(*state());
    if (!local.limits_({WorkLimits{}.bytes, 2})) ZfixTest_FAIL(*state());
    failed = self()->template work<Entry>(context, error, extra);
    if (failed || error.code != Fmt::ErrorCode::Size) ZfixTest_FAIL(*state());
    auto bytes = work->bytes();
    if (local.limits_({bytes - 1, 2}) || hub.limits_({bytes - 1, 2})) ZfixTest_FAIL(*state());
    if (!local.limits_({2 * bytes - 1, 2}) || !hub.limits_({2 * bytes, 2}))
      ZfixTest_FAIL(*state());
    failed = self()->template work<Entry>(context, error, extra);
    if (failed || error.code != Fmt::ErrorCode::Size) ZfixTest_FAIL(*state());
    if (!local.limits_({2 * bytes, 2})) ZfixTest_FAIL(*state());
    auto second = self()->template work<Entry>(context, error, extra);
    if (!second || error || second->bytes() != bytes || local.state_().count != 2 ||
	hub.state_().count != 2 || local.state_().bytes != 2 * bytes) ZfixTest_FAIL(*state());
    second = nullptr; // retirement stays charged until the next Rx owner turn
    if (local.state_().count != 2 || !local.limits_({}) || !hub.limits_({}))
      ZfixTest_FAIL(*state());
    return work;
  }

  explicit Peer(bool client_) : client{client_} { }

  auto self() { return static_cast<Impl *>(this); }
  auto state() { return self()->test; }

  enum { SignMsg = 1 };
  template <typename S>
  void signMsg(S &out, const TxBody *, TxContext, ZuCSpan message) const {
    auto link = static_cast<const Impl *>(this);
    auto s = link->test;
    if (!s->signing) return;
    if (!link->app()->txInvoked()) {
      ZfixTest_FAIL(*s);
      out.fail(Fmt::ErrorCode::Output); return;
    }
    Ztls::HMAC<> mac;
    mac.start(ZuBSpan{"session fixture"}); mac.update(ZuBSpan{message});
    uint8_t digest[Ztls::HMAC<>::Size]; mac.finish(digest);
    Fmt::saveBinary<ZfField(Order, signature)>(out, digest);
    if (client) ++s->signedClient; else ++s->signedServer;
  }

  unsigned fixAssociateTx(TxBody::Ref b, TxContext c, uint64_t ticket) {
    if (!self()->app()->txInvoked() || c.epoch != 1 || c.seqNo != ++lastLoad)
      ZfixTest_FAIL(*state());
    if (!b->administrative() &&
	((client && state()->scenario == Scenario::LoadClose) ||
	 (!client && state()->scenario == Scenario::DrainHold))) {
      pendingLoad = ticket; state()->pending.post(); return TxLoad::Pending;
    }
    return TxLoad::Accepted;
  }

  void fixStopTx(uint64_t) {
    queue.clean();
    if (!self()->txProgress().loaded) ZfixTest_FAIL(*state());
    ++state()->snapshots;
    if (pendingLoad) {
      if (state()->scenario == Scenario::DrainHold) {
	state()->release = ZmFn<void()>{self(), [](Impl *link) {
	  link->app()->txRun([link] {
	    auto ticket = link->pendingLoad; link->pendingLoad = 0;
	    ++link->state()->cancelled; link->loaded(ticket, false);
	  });
	}};
	state()->stopPending.post(); return;
      }
      auto ticket = pendingLoad; pendingLoad = 0;
      ++state()->cancelled; self()->loaded(ticket, false);
    }
  }

  void fixStopRx(uint64_t, uint64_t) {
    if (!client && state()->workCase == 2)
      self()->app()->rxRun([this] { state()->workStop.post(); });
    if (!self()->rxProgress().processed) ZfixTest_FAIL(*state());
    ++state()->snapshots;
    if (admission) {
      ++state()->cancelled;
      auto reply = ZuMv(admission);
      reply(false);
    }
  }

  void fixPublishedTx(TxBody::Ref body, TxContext c, ZuDateTime original) {
    if (!c.replay)
      history.push(TxHistory{ZuMv(body), original, c.epoch, c.seqNo});
  }

  TxReload fixRetrieveTx(TxContext c, uint64_t, uint64_t) {
    for (const auto &h : history)
      if (h.epoch == c.epoch && h.seqNo == c.seqNo &&
	  (!h.body->administrative() || h.body->msgType() == "3")) return {h};
    return {};
  }

  TxBody::Ref fixLogonTx(TxBody::Ref body) {
    if (!self()->app()->txInvoked()) ZfixTest_FAIL(*state());
    if (client && state()->scenario == Scenario::PrepareRefused) return {};
    if (!state()->trace && !state()->signing) return body;
    SessionString auth;
    auth << body->body() << "95=" << ZuBoxed((sizeof(SignedPayload) - 1)) << '\1' <<
      "96=" << SignedPayload << '\1';
    if (state()->trace)
      auth << "553=trace-user\1" "554=trace-secret\1" "10001=auth-private\1";
    Fmt::Error error;
    auto out = TxBody::restoreControl(body->allocator(), "A", auth, body->id(), error);
    if (error) ZfixTest_FAIL(*state()); return out;
  }

  void fixCompleteTx(TxBody::Ref b, TxContext, bool ok) {
    if (!self()->app()->txInvoked() || (!ok
      && state()->scenario == Scenario::Normal)) ZfixTest_FAIL(*state());
    if (b->msgType() == "D" || b->msgType() == "8") ++state()->businessSent;
    if (state()->workCase >= 2 && ok && !b->administrative()) state()->workSent.post();
  }

  void fixAckdTx(TxContext, uint64_t previous, uint64_t next) {
    if (!state()->trace) return;
    if (!self()->app()->txInvoked() || next <= previous) ZfixTest_FAIL(*state());
    state()->done.post();
  }

  void traceCheck(TraceRef entry) {
    if (!state()->trace || !entry) { ZfixTest_FAIL(*state()); return; }
    auto text = entry->data().text();
    if (contains(text, "trace-user") || contains(text, "trace-secret") || contains(text,
      "auth-private")) ZfixTest_FAIL(*state());
    if (contains(text, "35=A")) {
      if (!contains(text, "<redacted>")) ZfixTest_FAIL(*state()); ++state()->traceLogons;
    }
    for (auto c : text) if (uint8_t(c) < 32 || uint8_t(c) >= 127) ZfixTest_FAIL(*state());
  }

  void fixTraceRx(TraceRef entry) {
    if (!self()->app()->rxInvoked()) ZfixTest_FAIL(*state());
    traceCheck(entry); rxTrace = ZuMv(entry); ++state()->traceRx;
  }

  void fixTraceTx(TraceRef entry) {
    if (!self()->app()->txInvoked()) ZfixTest_FAIL(*state());
    traceCheck(entry); txTrace = ZuMv(entry); ++state()->traceTx;
  }

  void fixFaultTx(TxContext, Fmt::Error) {
    if (state()->scenario == Scenario::Normal && state()->workCase != 2) ZfixTest_FAIL(*state());
  }

  unsigned fixAdmissionRx(SessionEvent, ZmRef<Msg> msg, AdmitRequest &request) {
    if (!self()->app()->rxInvoked() || !msg || !msg->data().control.template is<Session::Logon>())
      ZfixTest_FAIL(*state());
    if (state()->asymmetric && msg && msg->data().control.template is<Session::Logon>()) {
      // Peer receive capacity differs from both our receive and its Tx limit.
      unsigned expected = client ? 8192 : 4096;
      if (msg->data().control.template p<Session::Logon>().maxMessageSize != expected)
	ZfixTest_FAIL(*state());
    }
    if (state()->signing || state()->trace) {
      const auto &auth = msg->data().control.template p<Session::Logon>().rawAuth;
      Fmt::FieldPos pos;
      if (Fmt::inspect<Session::Logon>(msg->data().frame.content, 96, pos) ||
	  pos.offset == UINT_MAX || auth != ZuBSpan{SignedPayload} ||
	  auth.data() != reinterpret_cast<const uint8_t *>(
	    msg->data().frame.content.data() + pos.offset)) ZfixTest_FAIL(*state());
    }
    if (state()->signing) {
      const auto &logon = msg->data().control.template p<Session::Logon>();
      if (!verifySignature<Session::Logon>(msg->data().frame, logon.signature))
        ZfixTest_FAIL(*state());
      ++state()->verifiedAdmin;
    }
    ++state()->admission;
    if (!client && state()->scenario == Scenario::Refused) return Admission::Refused;
    if (!state()->asyncAdmission || !client) return Admission::Accepted;
    admission = request.defer();
    return Admission::Pending;
  }

  void fixBlockedRx(TxContext) {
    ++state()->blocked;
    if (!admission) return;
    if (state()->scenario == Scenario::PendingClose) { state()->pending.post(); return; }
    auto reply = ZuMv(admission);
    // Defer admission until a second control frame is actually paused. An
    // application owner then posts only the fixed admission continuation.
    self()->app()->mx()->run([reply = ZuMv(reply)] { reply(true); }, 5);
  }

  void fixControlRx(ZmRef<Msg> msg) {
    if (state()->signing) {
      bool verified = false;
      ZuSwitch::dispatch<Session::Msg::N>(msg->data().control.type(),
	[&verified, &msg]<typename I>(I) {
	  using O = Session::Msg::Type<I{}>;
	  if constexpr (!ZuIsSame<O, void>{}) verified = verifySignature<O>(
	    msg->data().frame, msg->data().control.template p<O>().signature);
	});
      if (!verified) ZfixTest_FAIL(*state());
      ++state()->verifiedAdmin;
    }
    if (client || !state()->cutReplay
      || !msg->data().control.template is<Session::ResendReq>()) return;
    // Recovery's fixed lifecycle event has been admitted. Leave exactly that
    // reservation in the hub so the following replay command must be refused.
    state()->replayCut = self()->adminPosted();
    if (!state()->replayCut.count ||
	!self()->app()->fixAdminRx().limits_({state()->replayCut.bytes})) ZfixTest_FAIL(*state());
    state()->cutReplay = false;
  }

  void fixControlTx(TxBody::Ref body, TxContext) {
    if (state()->lateBind && body->msgType() == "A") ++state()->logons;
    if (body->msgType() == "0" && !body->body().length())
      if (state()->periodic.xchAdd(1) == 1) state()->timerDone.post();
  }

  void fixEventRx(SessionEvent e, ZmRef<Msg>) {
    if (!client && state()->workCase == 3 && (e.actions & SessionAction::Drained))
      state()->workDrained.post();
    if (!self()->app()->rxInvoked()) ZfixTest_FAIL(*state());
    if (state()->adminTest && e.state == State::Disconnected) ++state()->downEvents;
    if (e.actions & SessionAction::Failure) {
      log("# session failure role=", client ? "client" : "server", " mode=", state()->mode,
	" lane=", state()->lane, " scenario=", state()->scenario, " work=", state()->workCase,
	" admin=", unsigned(state()->adminTest), " state=", e.state, " error=", e.error, " tag=",
	e.tag, " conn=", e.connection, " epoch=", e.epoch, " actions=", e.actions);
      ++state()->failures;
      if (e.error == SessionError::Overload) ++state()->overloadEvents;
      if (state()->scenario == Scenario::Normal && state()->workCase != 2)
        ZfixTest_FAIL(*state());
      else state()->done.post();
    }
    if ((e.actions & SessionAction::Ready) && !submitted) {
      submitted = true; ++state()->ready;
      // Deliberate application traffic supplies the second frame that tests
      // pending admission's backpressure. Ordinary readiness sends no probe.
      if (!client && state()->asyncAdmission) self()->probe_();
      if (!client && state()->adminTest)
	state()->rxSample = [link = ZmRef<Impl>{self()}] { return link->rxStats(); };
      if (!client && state()->adminTest) {
	state()->adminSample = [link = ZmRef<Impl>{self()}] { return link->adminPosted(); };
	state()->adminTx = [link = ZmRef<Impl>{self()}] { return link->txStats(); };
	state()->adminProgress = [link = ZmRef<Impl>{self()}] { return link->txProgress(); };
      }
      if (client != state()->reverse) {
	Fmt::Error error;
	if (state()->forceBusy) {
	  auto b = TxBody::encode<OrderMsg>(self()->app()->fixBodyAllocator(), Order{"req",
	      state()->lane}, 101, error);
	  if (error) ZfixTest_FAIL(*state());
	  else self()->app()->txRun([this, b = ZuMv(b)] {
	    // Submit on the same Tx turn, before the queued pump can clear the marker.
	    self()->queued();
	    if (!self()->submit(b)) ZfixTest_FAIL(*state());
	  });
	} else if (!sendOrder(Order{"req", state()->lane}, client ? 101 : 201,
	  error)) ZfixTest_FAIL(*state());
      }
    }
  }

  bool sendOrder(const Order &order, uint64_t id, Fmt::Error &error) {
    auto value = order;
    if (state()->signing) value.data = ZuBSpan{SignedPayload};
    switch (value.lane) {
      case 0: return self()->template send<Lane0>(value, id, error);
      case 1: return self()->template send<Lane1>(value, id, error);
      case 2: return self()->template send<Lane2>(value, id, error);
      case 3: return self()->template send<Lane3>(value, id, error);
      default: error = {Fmt::ErrorCode::Value, 7001}; return false;
    }
  }

  TxBody::Ref fixDequeueTx() {
    auto node = queue.shift(); return node ? ZuMv(node->data()) : TxBody::Ref{};
  }

  void fixSelectedTx(TxBody::Ref, TxContext, unsigned result) {
    bool cancelled = state()->scenario == Scenario::LoadClose ||
      (!client && state()->scenario == Scenario::DrainHold);
    if (!self()->app()->txInvoked() ||
	(result != TxSelect::Accepted && !(cancelled
	  && result == TxSelect::Refused))) ZfixTest_FAIL(*state());
  }

  void fixSubmittedTx(TxBody::Ref body, unsigned result) {
    if (result == TxSelect::Busy || result == TxSelect::Held) {
      if (result == TxSelect::Busy) {
	if (!state()->forceBusy)
	  log("# deferred Busy submission client=", client, " lane=", state()->lane);
	++state()->busy;
      }
      queue.push(ZuMv(body)); self()->queued(); return;
    }
    bool pending = state()->scenario == Scenario::LoadClose ||
      (!client && state()->scenario == Scenario::DrainHold);
    if (result != (pending ? TxSelect::Pending : TxSelect::Accepted)) {
      ZfixTest_FAIL(*state(), "submission result=", result, " client=", client,
	" lane=", state()->lane);
    }
  }

  template <typename Entry>
  Fmt::Error fixReceiveRx(Entry *, const Order &o, const RequestContext &context) {
    const auto &meta = context.context();
    const auto &session = self()->session_();
    if (!context || meta.session != session.instance_() || meta.epoch != session.epoch_() ||
	meta.connection != session.connection_() || meta.seqNo != o.seqNo ||
	meta.version != Version::Wire::v2s(session.config_().identity.version) ||
	meta.replay != o.possDup ||
	meta.possDup != o.possDup || context.sender() != session.config_().identity.peer ||
	context.target() != session.config_().identity.local || !*context.received()
	  || !*context.utc()) ZfixTest_FAIL(*state());
    if constexpr ((ZuIsSame<Entry, Lane0>{} || ZuIsSame<Entry,
      Reply0>{})) { if (o.lane) ZfixTest_FAIL(*state()); }
    else if constexpr ((ZuIsSame<Entry, Lane1>{} || ZuIsSame<Entry,
      Reply1>{})) { if (o.lane != 1) ZfixTest_FAIL(*state()); }
    else if constexpr ((ZuIsSame<Entry, Lane2>{} || ZuIsSame<Entry,
      Reply2>{})) { if (o.lane != 2) ZfixTest_FAIL(*state()); }
    else if constexpr ((ZuIsSame<Entry, Lane3>{} || ZuIsSame<Entry,
      Reply3>{})) { if (o.lane != 3) ZfixTest_FAIL(*state()); }
    else ZfixTest_FAIL(*state());
    if (state()->signing) {
      Fmt::FieldPos pos;
      if (o.data != ZuBSpan{SignedPayload} ||
	  !verifySignature<Order>(context.frame(), o.signature) ||
	  Fmt::inspect<Order>(context.frame().content, 96, pos) || pos.offset == UINT_MAX ||
	  o.data.data() != reinterpret_cast<const uint8_t *>(context.frame().content.data() +
	    pos.offset)) ZfixTest_FAIL(*state());
      ++state()->verifiedData;
    }
    if (!client && state()->keepContext) {
      state()->retained = context; state()->retainedID = o.id;
      state()->retainedData = o.data; state()->retainedSignature = o.signature;
      state()->retainedWire = context.frame().wire.data();
      state()->contextReady.post();
    }
    if (!self()->app()->rxInvoked() || o.id != (client != state()->reverse ? "res" : "req")
      || o.lane != state()->lane) ZfixTest_FAIL(*state());
    ++state()->received;
    if constexpr (Entry::Responses::N) {
      if (client != state()->reverse) { ZfixTest_FAIL(*state()); return {}; }
      using Response = ZuType<0, typename Entry::Responses>;
      if (state()->workCase && !client) {
	constexpr uint64_t RunBytes =
	  ZmHeapAllocSize<sizeof(WorkRun<Entry>) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{} +
	  ZmHeapAllocSize<sizeof(WorkReply<Entry>) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{};
	constexpr uint64_t DropBytes =
	  ZmHeapAllocSize<sizeof(DropWork) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{} +
	  ZmHeapAllocSize<sizeof(DropDispatch) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{};
	auto work = admitWork<Entry>(context, state()->workCase >= 2 ? DropBytes : RunBytes);
	if (!work) return {Fmt::ErrorCode::Size};
	if (state()->workCase >= 2) {
	  pendingWork = ZuMv(work);
	  state()->workRelease = ZmFn<void()>{self(), [](Impl *link) {
	    link->app()->rxRun(DropDispatch{link});
	  }};
	  if (state()->workCase == 3) {
	    state()->workIsDrained = ZmFn<bool()>{self(),
	      [](Impl *link) { return link->session_().drained_(); }};
	    state()->workDrain = ZmFn<void()>{self(), [](Impl *link) {
	      link->app()->rxRun([link] {
		const auto &session = link->session_();
		if (!link->reset_({session.connection_(), session.epoch_(),
		  ResetOp::Drain})) ZfixTest_FAIL(*link->state());
		Fmt::Error error;
		if (link->template work<Entry>(link->pendingWork->input(), error) ||
		    error.code != Fmt::ErrorCode::Output) ZfixTest_FAIL(*link->state());
		link->state()->workStarted.post();
	      });
	    }};
	  }
	  state()->workReady.post(); return {};
	}
	self()->app()->mx()->run(WorkRun<Entry>{this, work, o}, 5);
	return {};
      }
      Fmt::Error error; unsigned before = replyCalls;
      if (self()->template reply<Entry, Response>({}, Order{"res", state()->lane}, 201, error) ||
	error.code != Fmt::ErrorCode::Unresolved || error.tag != 35
	  || replyCalls != before) ZfixTest_FAIL(*state());
      if (state()->lane != 3 && (self()->template reply<Lane3, Reply3>(context,
	  Order{"res", 3}, 201, error) || error.code != Fmt::ErrorCode::Unresolved ||
	  error.tag != 35 || replyCalls != before)) ZfixTest_FAIL(*state());
      refuseReply = true;
      if (self()->template reply<Entry, Response>(context, Order{"res", state()->lane}, 201,
	error) ||
	error.code != Fmt::ErrorCode::Value || error.tag != 11 || error.offset != 37 ||
	replyCalls != before + 1) ZfixTest_FAIL(*state());
      refuseReply = false;
      Order response{"res", state()->lane};
      if (state()->signing) response.data = ZuBSpan{SignedPayload};
      if (!self()->template reply<Entry, Response>(context,
	response, client ? 101 : 201, error)) return error;
      if (replyCalls != before + 2) ZfixTest_FAIL(*state());
    } else {
      if (client == state()->reverse) ZfixTest_FAIL(*state());
      Fmt::Error error; unsigned before = replyCalls;
      if (self()->template reply<Lane0, Reply0>(context, Order{"res", state()->lane}, 201,
	error) ||
	error.code != Fmt::ErrorCode::Unresolved || error.tag != 35
	  || replyCalls != before) ZfixTest_FAIL(*state());
      state()->done.post();
    }
    return {};
  }

  template <typename Request, typename Response>
  Fmt::Error fixReplyRx(Request *, Response *, const RequestContext &context) {
    if (!self()->app()->rxInvoked()) ZfixTest_FAIL(*state());
    ++replyCalls;
    if (refuseReply) return {Fmt::ErrorCode::Value, 11, 37};
    // This fixture permits replies in the same runtime session/epoch, including
    // physical reconnect, but leaves replay/business-key policy explicit above.
    const auto &session = self()->session_();
    if (context.context().session != session.instance_() ||
	context.context().epoch != session.epoch_()) return {Fmt::ErrorCode::Unresolved, 35};
    return {};
  }

  void fixStoppedRx(bool) {
    if (!self()->app()->rxInvoked()
      || self()->session_().state_() != State::Disconnected) ZfixTest_FAIL(*state());
    ++stopReports;
    state()->stopped();
    if (client && state()->workCase == 2) state()->workClientStopped.post();
  }
};

struct CliHub : public Zfix::Client<CliHub, Dictionary, Network> {
  using Base = Zfix::Client<CliHub, Dictionary, Network>;
  struct Link;
  TestState	*state;

  explicit CliHub(TestState *s, HubLimits limits = {}) : Base{limits}, state{s} { }

  unsigned reconnFreq() const { return state->reconn; }

  bool init(Network::ClientParams params);
};

struct CliHub::Link : public ZmHeap<Link>, public Zfix::CliLink<CliHub, Link, Dictionary,
  Network>, public Peer<Link> {
friend inline ZuStringT<"Zfix.session_io_test.Link"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  using Base = Zfix::CliLink<CliHub, Link, Dictionary, Network>;
  using Base::app;
  TestState	*test;

  explicit Link(CliHub *app, TestState *s = nullptr, ZuID id = ZuID{"fixClient"}) : Base{app,
    ZuMv(id),
    config(true, s ? s : app->state)}, Peer<Link>{true}, test{s ? s : app->state} { }

#if defined(Zfix_TEST_AFXDP) && !defined(Zfix_TEST_TLS)
  WireGeometry fixGeometryTx() { return ZfixTest::packetGeometry(this); }
#endif

  void connected(Net::Connected event) {
    if (test->gateLogon) test->clientTransportUp.post();
    else Base::connected(event);
  }

  bool connectSocket_(bool replacing) {
    bool accepted = Base::connectSocket_(replacing);
    if (test->setup) test->socketInstalled.post();
    return accepted;
  }

  void connectFailed(bool transient) {
    if (!test->setup) { Base::connectFailed(transient); return; }
    if (!app()->rxInvoked()) ZfixTest_FAIL(*test);
    ++test->setupFailures;
    if (test->reconn) Base::connectFailed(transient); // opt into native retry
  }

  void connectIP_(ZiIP ip) {
    Base::connectIP_(ip);
    if (test->socketGate) test->socketSubmitted.post();
  }

  using Peer<Link>::SignMsg;
  using Peer<Link>::signMsg;
  using Peer<Link>::fixAssociateTx;
  using Peer<Link>::fixPublishedTx;
  using Peer<Link>::fixRetrieveTx;
  using Peer<Link>::fixCompleteTx;
  using Peer<Link>::fixAckdTx;
  using Peer<Link>::fixLogonTx;
  using Peer<Link>::fixTraceRx;
  using Peer<Link>::fixTraceTx;
  using Peer<Link>::fixFaultTx;
  using Peer<Link>::fixAdmissionRx;
  using Peer<Link>::fixBlockedRx;
  using Peer<Link>::fixControlTx;
  using Peer<Link>::fixControlRx;
  using Peer<Link>::fixEventRx;
  using Peer<Link>::fixSubmittedTx;
  using Peer<Link>::fixDequeueTx;
  using Peer<Link>::fixSelectedTx;
  using Peer<Link>::fixReceiveRx;
  using Peer<Link>::fixReplyRx;
  using Peer<Link>::fixStoppedRx;
  using Peer<Link>::fixStopRx;
  using Peer<Link>::fixStopTx;
};

bool CliHub::init(Network::ClientParams params) {
  if (!params.multiplex())
    return Zfix::Client<CliHub, Dictionary, Network>::init(ZuMv(params));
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
  return Zfix::Client<CliHub, Dictionary, Network>::init(ZuMv(params));
}

struct SrvHub : public Zfix::Server<SrvHub, Dictionary, Network> {
  using Base = Zfix::Server<SrvHub, Dictionary, Network>;
  using Link = ServerLink;
  struct PendingCxn;
  TestState		*state;
  Items<TestState *>	routes; // immutable after worker start
  unsigned		next = 0; // native network Rx owner, used only by accepted()

  explicit SrvHub(TestState *s, HubLimits limits = {}) : Base{limits}, state{s} { }

  void final();

  ZiConnection *accepted(const ZiCxnInfo &);
  int processPending(ZiConnection *, Network::RxStream &);

  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const {
    return state->listenPort ? state->listenPort : ZfixTest::ServerPort;
  }
  unsigned nAccepts() const { return 1; }

  void listening(const ZiListenInfo &i) { state->port = i.port; state->listening.post(); }

  void listenFailed(bool) {
    ++state->listenFailures;
    if (!state->expectListenFailure) ZfixTest_FAIL(*state);
    state->listening.post();
  }

  bool init(Network::ServerParams params);
};

struct ServerLink : public ZmHeap<ServerLink>,
  public Zfix::SrvLink<SrvHub, ServerLink, Dictionary, Network>, public Peer<ServerLink> {
friend inline ZuStringT<"Zfix.session_io_test.Link"> ZmHeapID(ServerLink *);
  using ZmHeap<ServerLink>::operator new;
  using ZmHeap<ServerLink>::operator delete;
  using Base = Zfix::SrvLink<SrvHub, ServerLink, Dictionary, Network>;
  using Base::app;
  TestState	*test;

  explicit ServerLink(SrvHub *app, TestState *s) : Base{app, config(false, s)},
    Peer<ServerLink>{false}, test{s} { }

#if defined(Zfix_TEST_AFXDP) && !defined(Zfix_TEST_TLS)
  WireGeometry fixGeometryTx() { return ZfixTest::packetGeometry(this); }
#endif

  void connected(Net::Connected event) {
    Base::connected(event);
    if (test->gateLogon) test->serverTransportUp.post();
  }

  using Peer<ServerLink>::SignMsg;
  using Peer<ServerLink>::signMsg;
  using Peer<ServerLink>::fixAssociateTx;
  using Peer<ServerLink>::fixPublishedTx;
  using Peer<ServerLink>::fixRetrieveTx;
  using Peer<ServerLink>::fixCompleteTx;
  using Peer<ServerLink>::fixAckdTx;
  using Peer<ServerLink>::fixLogonTx;
  using Peer<ServerLink>::fixTraceRx;
  using Peer<ServerLink>::fixTraceTx;
  using Peer<ServerLink>::fixFaultTx;
  using Peer<ServerLink>::fixAdmissionRx;
  using Peer<ServerLink>::fixBlockedRx;
  using Peer<ServerLink>::fixControlTx;
  using Peer<ServerLink>::fixControlRx;
  using Peer<ServerLink>::fixEventRx;
  using Peer<ServerLink>::fixSubmittedTx;
  using Peer<ServerLink>::fixDequeueTx;
  using Peer<ServerLink>::fixSelectedTx;
  using Peer<ServerLink>::fixReceiveRx;
  using Peer<ServerLink>::fixReplyRx;
  using Peer<ServerLink>::fixStoppedRx;
  using Peer<ServerLink>::fixStopRx;
  using Peer<ServerLink>::fixStopTx;
};

bool SrvHub::init(Network::ServerParams params) {
  if (!params.multiplex())
    return Zfix::Server<SrvHub, Dictionary, Network>::init(ZuMv(params));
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
  if (!Base::init(ZuMv(params))) return false;
  if (state->lateBind) state->serverLink = new Link{this, state};
  return true;
}

void SrvHub::final() {
  auto clear = [this](TestState *s) {
    if (s->serverLink && s->serverLink->app() == this) s->serverLink = nullptr;
  };
  clear(state); for (auto *s : routes) clear(s);
  Base::final();
}
struct SrvHub::PendingCxn : ZmHeap<PendingCxn>, Link::Cxn {
friend inline ZuStringT<"Zfix.Test.Pending"> ZmHeapID(PendingCxn *);
  using ZmHeap<PendingCxn>::operator new;
  using ZmHeap<PendingCxn>::operator delete;
  using Base = Link::Cxn;

  PendingLogon	logon;
  bool		selecting = false;

  PendingCxn(SrvHub *hub, const ZiCxnInfo &info) :
    Base{hub, info}, logon{hub->fixLinkLimits().rx.codec} { }
};

int SrvHub::processPending(ZiConnection *cxn, Network::RxStream &stream) {
  auto pending = static_cast<PendingCxn *>(cxn);
  if (pending->selecting) return 0;
  RxMsg input;
  int status = pending->logon.inspect_(stream, fixFrameAllocator(), input);
  if (status <= 0) return status;
  auto link = state->serverLink.ptr();
  if (link->session_().validateSession(input)) {
    ++state->refusedLogons;
    return -1;
  }
  pending->logon.reset_();
  pending->selecting = true;
  state->bindLogon = [this, pending = ZmRef{pending}] {
    rxRun([this, pending] {
      pending->bind_(state->serverLink.ptr(), [this, pending](bool bound) {
	if (!bound) { ZfixTest_FAIL(*state); pending->disconnect_(false); }
      });
    });
  };
  state->logonSelected.post();
  return 0;
}

ZiConnection *SrvHub::accepted(const ZiCxnInfo &ci) {
  if (state->lateBind) return new PendingCxn{this, ci};
  auto *s = routes.length() && next < routes.length() ? routes[next++] : state;
  if (!s->serverLink) s->serverLink = new Link{this, s};
  return new Link::Cxn{this, ci, s->serverLink.ptr()};
}
static void loopback(unsigned mode, bool async = false, unsigned heartbeat = 30,
  unsigned scenario = Scenario::Normal, bool forceBusy = false, bool keepContext = false,
  bool reverse = false, unsigned workCase = 0, bool signing = false, bool lateBind = false) {
  ZuTestScope(loopback);
  TestState state; state.mode = mode; state.asyncAdmission = async; state.heartbeat = heartbeat;
  TestState refused;
  refused.mode = mode; refused.scenario = Scenario::Refused; refused.sub = "WRONG";
    state.scenario = scenario; state.forceBusy = forceBusy;
  state.asymmetric = true; state.signing = signing; state.lateBind = lateBind;
  HubLimits sl, cl;
  sl.link.rx.codec.frameBytes = 8192; sl.link.tx.codec.frameBytes = 2048;
  cl.link.rx.codec.frameBytes = 4096; cl.link.tx.codec.frameBytes = 1024;
  state.keepContext = keepContext; state.reverse = reverse; state.workCase = workCase;
  if (workCase) sl.link.work.count = sl.work.count = 1;
  SrvHub server{&state, sl}; CliHub client{&state, cl};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(5)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  Net::ServerParams sp{&mx, "3", "4"}; Net::ClientParams cp{&mx, "3", "4"};
#ifdef Zfix_TEST_TLS
  const char *cert = getenv("Zfix_TEST_CERT"), *key = getenv("Zfix_TEST_KEY");
  if (!cert || !key) { ZuCheck(cert && key); mx.stop(); return; }
  sp.certPath(cert).keyPath(key); cp.caPath(cert);
#endif
  bool si = server.init(ZuMv(sp)), ci = client.init(ZuMv(cp)); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  ZmRef<CliHub::Link> link, wrong;
  if (ss && cs) {
    server.listen();
    bool listening = state.listening.timedwait(Zm::now(5)) == 0; ZuCheck(listening && state.port);
    if (listening && state.port) {
      link = new CliHub::Link{&client};
      ZfixTest::connect(link.ptr(), state.port);
      if (lateBind) {
	bool selected = state.logonSelected.timedwait(Zm::now(5)) == 0;
	ZuCheck(selected);
	if (selected) {
	  ZuCheck(state.admission.load_() == 0 && state.logons.load_() == 1);
	  auto bind = ZuMv(state.bindLogon);
	  bind();
	}
      }
      if (workCase >= 2) {
	ZuCheck(state.workReady.timedwait(Zm::now(5)) == 0);
	ZuCheck(state.workSent.timedwait(Zm::now(5)) == 0);
	if (workCase == 2) {
	  link->disconnect(); ZuCheck(state.workStop.timedwait(Zm::now(5)) == 0);
	  ZuCheck(state.workClientStopped.timedwait(Zm::now(5)) == 0);
	} else {
	  ZuCheck(bool(state.workDrain)); if (state.workDrain) state.workDrain();
	  ZuCheck(state.workStarted.timedwait(Zm::now(5)) == 0);
	}
	ZmBlock<>{}([&server](auto wake) {
	  server.txRun([&server, wake = ZuMv(wake)]() mutable {
	    server.rxRun([&server, wake = ZuMv(wake)]() mutable {
	      server.txRun([&server, wake = ZuMv(wake)]() mutable {
		server.rxRun([wake = ZuMv(wake)]() mutable { wake(); });
	      });
	    });
	  });
	});
	if (workCase == 2) {
	  ZuCheck(state.closed.load_() == 1 && state.drained.trywait() != 0);
	} else {
	  bool drained = true;
	  ZmBlock<>{}([&server, &state, &drained](auto wake) {
	    server.rxRun([&state, &drained, wake = ZuMv(wake)]() mutable {
	      if (state.workIsDrained) drained = state.workIsDrained(); wake();
	    });
	  });
	  ZuCheck(!drained && state.workDrained.trywait() != 0);
	}
	ZuCheck(bool(state.workRelease));
	if (state.workRelease) { auto release = ZuMv(state.workRelease); release(); }
	if (workCase == 3) {
	  ZuCheck(state.workDrained.timedwait(Zm::now(5)) == 0);
	  link->logout();
	}
      } else
      switch (scenario) {
	case Scenario::PendingClose:
	case Scenario::LoadClose:
	  ZuCheck(state.pending.timedwait(Zm::now(5)) == 0); link->disconnect(); break;
	case Scenario::PrepareRefused:
	case Scenario::Refused:
	  ZuCheck(state.done.timedwait(Zm::now(5)) == 0); break;
	default:
	  ZuCheck(state.done.timedwait(Zm::now(5)) == 0);
	  if (lateBind) {
	    wrong = new CliHub::Link{&client, &refused, ZuID{"wrongLogon"}};
	    ZfixTest::connect(wrong.ptr(), state.port);
	    ZuCheck(refused.stoppedOne.timedwait(Zm::now(5)) == 0);
	    ZuCheck(state.refusedLogons.load_() == 1 && !refused.errors.load_());
	    bool incumbent = ZmBlock<bool>{}([&server, &state](auto wake) {
	      server.rxRun([&state, wake = ZuMv(wake)]() mutable {
		auto link = state.serverLink.ptr();
		wake(link->session_().ready_() && link->cxn() && link->cxn()->up() &&
		  link->rxProgress().processed == 3);
	      });
	    });
	    ZuCheck(incumbent && !state.closed.load_());
	  }
	  if (heartbeat == 1) ZuCheck(state.timerDone.timedwait(Zm::now(5)) == 0);
	  if (async) ZuCheck(state.blocked.load_() > 0);
	  if (keepContext) ZuCheck(state.contextReady.timedwait(Zm::now(5)) == 0);
	  link->logout(); break;
      }
      ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
      if (workCase >= 2) {
	ZuCheck(state.ready.load_() == 2 && state.received.load_() == 1
	  && state.businessSent.load_() == 1);
      } else if (scenario == Scenario::Normal) {
	ZuCheck(state.ready.load_() == 2 && state.received.load_() == 2);
	ZuCheck(state.admission.load_() == 2 && state.businessSent.load_() == 2);
	if (lateBind) ZuCheck(state.logons.load_() == 2);
	if (forceBusy) ZuCheck(state.busy.load_() > 0);
      } else {
	ZuCheck(!state.received.load_() && !state.businessSent.load_() && state.failures.load_());
	if (scenario == Scenario::PendingClose || scenario == Scenario::LoadClose)
	  ZuCheck(state.cancelled.load_() == 1);
      }
    }
  }
  if (workCase) {
    WorkState work;
    ZmBlock<>{}([&server, &work](auto wake) {
      server.rxRun([&server, &work, wake = ZuMv(wake)]() mutable {
	work = server.fixWorkRx().state_(); wake();
      });
    });
    ZuCheck(!work.count && !work.bytes && work.peakCount == 2 && work.refused == 4);
  }
  if (cs) { bool stopped = client.stop(); ZuCheck(stopped); }
  if (ss) { bool stopped = server.stop(); ZuCheck(stopped); }
  client.final(); server.final(); mx.stop(); link = wrong = nullptr;
  if (keepContext) {
    auto copy = state.retained;
    state.retained = {};
    ZuCheck(bool(copy) && copy.context().session && copy.context().epoch == 1);
    if (copy) {
      ZuCheck(copy.context().connection == 1 && copy.context().seqNo >= 2
	&& !copy.context().replay);
      ZuCheck(copy.sender() == "CLIENT" && copy.target() == "SERVER");
      ZuCheck(state.retainedID == "req" && copy.frame().wire.length());
      auto parsed = Fmt::frame(copy.frame().wire);
      ZuCheck(parsed.state == Fmt::FrameState::Complete && parsed.view.msgType == "D");
      if (signing) {
	ZuCheck(copy.frame().wire.data() == state.retainedWire);
	ZuCheck(state.retainedData == ZuBSpan{SignedPayload} &&
	  verifySignature<Order>(copy.frame(), state.retainedSignature));
	Fmt::FieldPos data, signature;
	ZuCheck(!Fmt::inspect<Order>(copy.frame().content, 96, data));
	ZuCheck(!Fmt::inspect<Order>(copy.frame().content, 89, signature));
	ZuCheck(state.retainedData.data() == reinterpret_cast<const uint8_t *>(
	  copy.frame().content.data() + data.offset));
	ZuCheck(state.retainedSignature.data() == reinterpret_cast<const uint8_t *>(
	  copy.frame().content.data() + signature.offset));
      }
    }
  }
  if (signing) {
    ZuCheck(state.signedClient.load_() && state.signedServer.load_());
    ZuCheck(state.verifiedData.load_() == 2 && state.verifiedAdmin.load_() >= 2);
  }
  ZuCheck(!state.errors.load_() && state.closed.load_() == 2);
  ZuCheck(state.snapshots.load_() == 4);
}
// Independent application-routed logical links share the same hub owners.
// Closing one must not disturb traffic or lifecycle on the other links.
static void routeMatrix(unsigned mode) {
  ZuTestScope(routeMatrix);
  TestState first, second, third;
  Items<TestState *> states; states << &first << &second << &third;
  unsigned lane = 0;
  for (auto *s : states) {
    s->mode = mode; s->lane = ++lane;
  }
  third.listenPort = ZfixTest::OtherPort;
  SrvHub server{&first}, other{&third};
  server.routes << &first << &second; other.routes << &third;
  CliHub client{&first};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(5)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  auto srvParams = [&mx] {
    Net::ServerParams p{&mx, "3", "4"};
#ifdef Zfix_TEST_TLS
    p.certPath(getenv("Zfix_TEST_CERT")).keyPath(getenv("Zfix_TEST_KEY"));
#endif
    return p;
  };
  auto cliParams = [&mx] {
    Net::ClientParams p{&mx, "3", "4"};
#ifdef Zfix_TEST_TLS
    p.caPath(getenv("Zfix_TEST_CERT"));
#endif
    return p;
  };
  bool si = server.init(srvParams()), oi = other.init(srvParams());
  bool ci = client.init(cliParams()); ZuCheck(si && oi && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), os = oi && other.start();
  bool cs = ci && client.start(); ZuCheck(ss && os && cs);
  server.listen(); other.listen();
  ZuCheck(first.listening.timedwait(Zm::now(5)) == 0);
  ZuCheck(third.listening.timedwait(Zm::now(5)) == 0);
  Items<ZmRef<CliHub::Link>> links;
  auto connect = [&links](CliHub *hub, TestState *s, unsigned port) {
    ZmRef<CliHub::Link> link = new CliHub::Link{hub, s}; links << link;
    ZfixTest::connect(link.ptr(), port);
  };
  connect(&client, &first, first.port);
  ZuCheck(first.done.timedwait(Zm::now(5)) == 0);
  connect(&client, &second, first.port);
  ZuCheck(second.done.timedwait(Zm::now(5)) == 0);
  connect(&client, &third, third.port);
  ZuCheck(third.done.timedwait(Zm::now(5)) == 0);
  links[0]->logout(); ZuCheck(first.drained.timedwait(Zm::now(5)) == 0);
  ZuCheck(!second.closed.load_() && !third.closed.load_());
  unsigned begin = 1, end = links.length();
  for (unsigned i = begin; i < end; ++i) {
    auto *s = states[i]; Fmt::Error error;
    auto body = TxBody::encode<OrderMsg>(client.fixBodyAllocator(), Order{"req", s->lane},
        301 + i, error);
    ZuCheck(body && !error);
    client.rxRun([link = links[i], body = ZuMv(body), s] {
      if (!link->submit(body)) ++s->errors;
    });
  }
  for (unsigned i = begin; i < end; ++i) {
    auto *s = states[i]; ZuCheck(s->done.timedwait(Zm::now(5)) == 0);
    links[i]->logout(); ZuCheck(s->drained.timedwait(Zm::now(5)) == 0);
  }
  bool cstop = client.stop(), sstop = server.stop(), ostop = other.stop();
  ZuCheck(cstop && sstop && ostop);
  client.final(); server.final(); other.final(); mx.stop(); links.length(0);
  unsigned n = states.length();
  for (unsigned i = 0; i < n; ++i) {
    auto *s = states[i]; unsigned traffic = !i ? 2 : 4;
    ZuCheck(!s->errors.load_() && s->closed.load_() == 2 && s->snapshots.load_() == 4,
      log_("lane=", s->lane, " errors=", s->errors.load_(), " closed=", s->closed.load_(),
	" snapshots=", s->snapshots.load_()));
    ZuCheck(s->ready.load_() == 2 && s->admission.load_() == 2);
    ZuCheck(s->received.load_() == traffic && s->businessSent.load_() == traffic,
      log_("lane=", s->lane, " received=", s->received.load_(), " sent=",
	s->businessSent.load_(), " expected=", traffic));
  }
}
static Net::ServerParams srvParams(ZiMultiplex *mx, const char *rx = "3",
  const char *tx = "4") {
  Net::ServerParams p{mx, rx, tx};
#ifdef Zfix_TEST_TLS
  p.certPath(getenv("Zfix_TEST_CERT")).keyPath(getenv("Zfix_TEST_KEY"));
#endif
  return p;
}
static Net::ClientParams cliParams(ZiMultiplex *mx, const char *rx = "3",
  const char *tx = "4") {
  Net::ClientParams p{mx, rx, tx};
#ifdef Zfix_TEST_TLS
  p.caPath(getenv("Zfix_TEST_CERT"));
#endif
  return p;
}
// A live multiplexer must outlast hub stop/restart. Rebinding the exact old
// ephemeral address proves the old listening socket was actually removed.
static void listenerCleanup() {
  ZuTestScope(listenerCleanup);
  TestState state, retry; retry.expectListenFailure = true;
  SrvHub server{&state}, rival{&retry};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  bool si = server.init(srvParams(&mx)); ZuCheck(si);
  bool ri = rival.init(srvParams(&mx)); ZuCheck(ri);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(); ZuCheck(ss);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  retry.listenPort = state.port;
  bool rs = ri && rival.start(); ZuCheck(ri && rs);
  rival.listen(); ZuCheck(retry.listening.timedwait(Zm::now(5)) == 0);
  ZuCheck(retry.listenFailures.load_() == 1 && !retry.port);
  bool rstop = rival.stop(), sstop = server.stop(); ZuCheck(rstop && sstop);
  rs = rival.start(); ZuCheck(rs);
  rival.listen(); ZuCheck(retry.listening.timedwait(Zm::now(5)) == 0);
  ZuCheck(retry.listenFailures.load_() == 1 && retry.port == retry.listenPort);
  rstop = rival.stop(); ZuCheck(rstop);
  ss = server.start(); ZuCheck(ss);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  sstop = server.stop(); ZuCheck(sstop);
  rs = rival.start(); ZuCheck(rs);
  rival.listen(); ZuCheck(retry.listening.timedwait(Zm::now(5)) == 0);
  ZuCheck(retry.listenFailures.load_() == 1 && retry.port == retry.listenPort);
  rstop = rival.stop(); ZuCheck(rstop);
  state.listenPort = retry.listenPort;
  // Do not wait for bind completion before requesting stop. Each exact-port
  // rebind after stop proves a late success cannot leave its listener alive.
  for (unsigned i = 0; i < 32; ++i) {
    ss = server.start(); ZuCheck(ss); server.listen();
    sstop = server.stop(); ZuCheck(sstop);
    rs = rival.start(); ZuCheck(rs); rival.listen();
    ZuCheck(retry.listening.timedwait(Zm::now(5)) == 0);
    ZuCheck(retry.listenFailures.load_() == 1);
    rstop = rival.stop(); ZuCheck(rstop);
  }
  rival.final(); server.final(); mx.stop();
  ZuCheck(!state.errors.load_() && !retry.errors.load_());
}
static void startupCleanup(unsigned mode) {
  ZuTestScope(startupCleanup);
  TestState state; state.mode = mode;
  SrvHub server{&state}; CliHub client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  ZmAtomic<unsigned> errors{0};
  auto failInit = [&server, &client, &errors](auto sp, auto cp) {
    sp.errorFn([&errors](ZeException) { ++errors; });
    cp.errorFn([&errors](ZeException) { ++errors; });
    bool si = server.init(ZuMv(sp)), ci = client.init(ZuMv(cp));
    bool stopped = server.ZmEngine<SrvHub>::state() == ZmEngineState::Stopped &&
      client.ZmEngine<CliHub>::state() == ZmEngineState::Stopped;
    client.final(); server.final(); return !si && !ci && stopped;
  };
  ZuCheck(failInit(srvParams(nullptr), cliParams(nullptr)));
  ZuCheck(failInit(srvParams(&mx, "3", "3"), cliParams(&mx, "3", "3")));
  ZuCheck(failInit(srvParams(&mx, "9", "4"), cliParams(&mx, "9", "4")));
  ZuCheck(errors.load_() == 6);
#ifdef Zfix_TEST_TLS
  // Fail after CA/certificate allocation, then explicitly finalize. No rollback
  // or implicit reinitialization policy is imposed by the FIX endpoint wrapper.
  for (unsigned i = 0; i < 2; ++i) {
    SessionString missing; missing << getenv("Zfix_TEST_CERT") << ".missing";
    auto sp = srvParams(&mx); sp.keyPath(missing);
    auto cp = cliParams(&mx); cp.caPath(missing);
    ZuCheck(failInit(ZuMv(sp), ZuMv(cp)));
  }
#endif
  bool si = server.init(srvParams(&mx)), ci = client.init(cliParams(&mx)); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  ZmRef<CliHub::Link> link = new CliHub::Link{&client};
  ZfixTest::connect(link.ptr(), state.port);
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0); link->logout();
  ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop(); link = nullptr;
  ZuCheck(!state.errors.load_() && state.closed.load_() == 2 && state.snapshots.load_() == 4);
  ZuCheck(state.ready.load_() == 2 && state.admission.load_() == 2);
  ZuCheck(state.received.load_() == 2 && state.businessSent.load_() == 2);
}

// A raw peer drains TCP input without answering the TLS handshake. This also
// lets a graceful transport close retire the ClientHello before handling FIN.
class SetupSink : public ZmHeap<SetupSink>, public ZiConnection {
friend inline ZuStringT<"Zfix.SessionIO.SetupSink"> ZmHeapID(SetupSink *);
public:
  using ZmHeap<SetupSink>::operator new;
  using ZmHeap<SetupSink>::operator delete;

  SetupSink(ZiMultiplex *mx, const ZiCxnInfo &ci) : ZiConnection{mx, ci} { }

  void connected(ZiRxContext &io) override {
    auto buf = info().rxAllocator->allocBuf(this);
    if (!buf) { io.disconnect(); return; }
    io.init(ZiRxFn{[this](ZiRxContext &io) {
      if (io.buf && io.buf->length) {
	io.buf = io.cxn->info().rxAllocator->allocBuf(io.cxn);
	if (!m_seenInput) { m_seenInput = true; m_input.post(); }
	if (!io.buf) io.disconnect();
      }
      return true;
    }}, ZuMv(buf));
  }

  void disconnected(bool) override { m_closed.post(); }
  bool waitInput() { return m_input.timedwait(Zm::now(5)) == 0; }
  bool waitClosed() { return m_closed.timedwait(Zm::now(5)) == 0; }
private:
  ZmSemaphore	m_input, m_closed;
  bool		m_seenInput = false;
};

static void setupCleanup(unsigned mode) {
  ZuTestScope(setupCleanup);
  TestState state; state.mode = mode; state.setup = true;
  SrvHub server{&state}; CliHub client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(5)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
#ifdef Zfix_TEST_AFXDP
  // The test's unbound port has no responder. Let the native connect timer
  // produce a retryable failure before the listener opens there.
  bool opened = transport.init({.packet = [](ZmRef<ZiIOBuf>) {}, .connectTimeout = ZuTime{1}});
#else
  bool opened = transport.init();
#endif
  ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  Net::ServerParams sp{&mx, "3", "4"}; Net::ClientParams cp{&mx, "3", "4"};
#ifdef Zfix_TEST_TLS
  sp.certPath(getenv("Zfix_TEST_CERT")).keyPath(getenv("Zfix_TEST_KEY"));
  cp.caPath(getenv("Zfix_TEST_CERT"));
#endif
  bool si = server.init(ZuMv(sp)), ci = client.init(ZuMv(cp)); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  // A bound UDP socket with no responder makes DNS wait deterministically.
  auto dns = ::socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in addr{}; addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bool bound = !Zi::nullSocket(dns) && !::bind(dns, reinterpret_cast<sockaddr *>(&addr),
    sizeof(addr));
  ZuCheck(bound);
  socklen_t size = sizeof(addr);
  ZuCheck(!::getsockname(dns, reinterpret_cast<sockaddr *>(&addr), &size));
  Zi::Name servers; servers << "127.0.0.1:" << ZuBoxed(ntohs(addr.sin_port));
  ZiResolver::init(ZiResolverParams{}.ipv6(false).timeoutMS(200).tries(1).servers(servers));
#ifdef Zfix_TEST_AFXDP
  unsigned refusedPort = ZfixTest::OtherPort;
#else
  auto refused = ::socket(AF_INET, SOCK_STREAM, 0);
  addr.sin_port = 0;
  ZuCheck(!Zi::nullSocket(refused) && !::bind(refused, reinterpret_cast<sockaddr *>(&addr),
    sizeof(addr)));
  size = sizeof(addr);
  ZuCheck(!::getsockname(refused, reinterpret_cast<sockaddr *>(&addr), &size));
  unsigned refusedPort = ntohs(addr.sin_port);
#endif
  ZmRef<CliHub::Link> link = new CliHub::Link{&client};
  auto finish = [&client, &server, &mx, &link, dns
#ifndef Zfix_TEST_AFXDP
    , &refused
#endif
  ] {
    bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
    client.final(); server.final(); ZiResolver::stop(); ZiResolver::final();
#ifndef Zfix_TEST_AFXDP
    if (!Zi::nullSocket(refused)) Zi::closeSocket(refused);
#endif
    Zi::closeSocket(dns); mx.stop(); link = nullptr;
  };
  Progress progress;
  auto snapshot = [&client, &link, &progress] {
    return ZmBlock<bool>{}([&client, &link, &progress](auto wake) {
      client.rxRun([&client, &link, &progress, wake = ZuMv(wake)]() mutable {
	progress.epoch = link->session_().epoch_(); progress.rx = link->rxProgress();
	client.txRun([&link, &progress, wake = ZuMv(wake)]() mutable {
	  progress.tx = link->txProgress(); wake(true);
	});
      });
    });
  };
  auto restore = [&client, &link, &progress] {
    return ZmBlock<bool>{}([&client, &link, &progress](auto wake) {
      client.rxRun([&client, &link, &progress, wake = ZuMv(wake)]() mutable {
	bool ok = link->restoreRx(progress.epoch, progress.rx);
	client.txRun([&link, &progress, ok, wake = ZuMv(wake)]() mutable {
	  wake(link->restoreTx(progress.epoch, progress.tx) && ok);
	});
      });
    });
  };
  ZuCheck(snapshot());
  progress.rx.received = progress.rx.processed = 19;
  progress.tx.loaded = progress.tx.sent = progress.tx.acknowledged = 27;
  ZuCheck(restore());
  // Stop during numeric/DNS/socket setup. Submitted operations must finish
  // normally before the endpoint reports stopped; no application deadline cancels them.
  for (unsigned i = 0; i < 6; ++i) {
    auto failures = state.setupFailures.load_();
    ZmSemaphore blocked, release, cancelled;
    if (i == 5) {
      // The network Rx fence after release.post() drains this gate before scope exit.
      mx.rxRun([&blocked, &release] { // @z{suppress: escaping_callback_borrow}
	blocked.post(); release.wait();
      });
      ZuCheck(blocked.timedwait(Zm::now(5)) == 0);
    }
    client.rxRun([link, &state, i, refusedPort] {
      state.socketGate = i == 5;
      link->connect(i == 2 || i == 3 ? "setup.test" : ZfixTest::ServerIP,
	i >= 4 ? refusedPort : state.port);
      if (i < 3) link->disconnect_(false);
    });
    if (i == 5) {
      ZuCheck(state.socketSubmitted.timedwait(Zm::now(5)) == 0);
      client.rxRun([link, &cancelled] { link->disconnect_(false); cancelled.post(); });
      ZuCheck(cancelled.timedwait(Zm::now(5)) == 0);
      ZuCheck(state.stoppedOne.trywait() != 0);
      release.post();
      // Application shard snapshots do not drain the network Rx gate.
      ZmBlock<>{}([&mx](auto wake) { mx.rxRun(ZuMv(wake)); });
    }
    ZuCheck(state.stoppedOne.timedwait(Zm::now(3)) == 0);
    // Only the uncanceled DNS and socket failures notify the application.
    ZuCheck(state.setupFailures.load_() == failures + unsigned(i == 3 || i == 4));
    ZuCheck(snapshot());
    ZuCheck(progress.epoch == 1 && progress.rx.received == 19 && progress.rx.processed == 19);
    ZuCheck(progress.tx.loaded == 27 && progress.tx.sent == 27 && progress.tx.acknowledged == 27);
    ZuCheck(!state.ready.load_() && !state.admission.load_() && !link->lastLoad);
  }
#ifdef Zfix_TEST_TLS
  struct SilentPeer {
    ZmSemaphore listening, accepted;
    ZmRef<SetupSink> sink;
    unsigned port = 0;
  } peers[2];
  for (unsigned i = 0; i < 2; ++i) {
    auto &peer = peers[i];
    mx.listen([&peer](const ZiListenInfo &info) {
      peer.port = info.port; peer.listening.post();
    }, [&peer](bool) { peer.listening.post(); },
      [&mx, &peer](const ZiCxnInfo &info) -> ZiConnection * {
	peer.sink = new SetupSink{&mx, info}; peer.accepted.post(); return peer.sink;
      }, ZiIP{ZfixTest::ServerIP}, ZfixTest::SilentPort, 1, server.rxPktAllocator());
    bool listening = !peer.listening.timedwait(Zm::now(5)) && peer.port;
    ZuCheck(listening);
    if (!listening) { finish(); return; }
    ZfixTest::connect(link.ptr(), peer.port);
    bool accepted = !peer.accepted.timedwait(Zm::now(5)) && peer.sink;
    ZuCheck(accepted);
    if (!accepted) { finish(); return; }
    auto sink = peer.sink;
    bool installed = !state.socketInstalled.timedwait(Zm::now(5));
    ZuCheck(installed);
    bool receivedHello = sink->waitInput(); ZuCheck(receivedHello);
    if (!installed || !receivedHello) { sink->close(); finish(); return; }
    if (i) link->disconnect();
    else sink->close();
    bool stopped = !state.stoppedOne.timedwait(Zm::now(3)); ZuCheck(stopped);
    ZuCheck(snapshot());
    ZuCheck(progress.rx.received == 19 && progress.tx.loaded == 27 && !state.ready.load_()
      && !link->lastLoad);
    bool rawClosed = sink->waitClosed();
    ZuCheck(rawClosed);
    if (!rawClosed || !stopped) {
      if (!rawClosed) sink->close();
      finish(); return;
    }
    mx.stopListening(ZiIP{ZfixTest::ServerIP}, peer.port);
    ZmBlock<>{}([&mx](auto wake) { mx.rxRun(ZuMv(wake)); });
  }
#endif
  ZuCheck(state.setupFailures.load_() == 2);
  // A later prepared owner completes normal Session::Logon/business/logout.
  progress.rx.received = progress.rx.processed = 1;
  progress.tx.loaded = progress.tx.sent = progress.tx.acknowledged = 1;
#ifdef Zfix_TEST_TLS
  // TLS socket association now allocates its FIX connection before auth.
  // Restoring this used owner must fail; cold restore uses a fresh owner after
  // the preceding setup/owner stop obligations have all completed.
  ZuCheck(!restore());
  link = nullptr; link = new CliHub::Link{&client};
#endif
  ZuCheck(restore());
  client.rxRun([link, &state, refusedPort] {
    state.socketGate = false; state.reconn = 1;
#ifdef Zfix_TEST_AFXDP
    ZfixTest::connect(link.ptr(), refusedPort);
#else
    link->connect("localhost", refusedPort);
#endif
  });
  ZuCheck(state.stoppedOne.timedwait(Zm::now(5)) == 0);
  // The second failure is an automatic native attempt on the same owner.
  ZuCheck(state.stoppedOne.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.setupFailures.load_() == 4);
  ZuCheck(!state.ready.load_() && !link->lastLoad);
  bool stopped = server.stop(); ZuCheck(stopped);
#ifndef Zfix_TEST_AFXDP
  Zi::closeSocket(refused);
  refused = Zi::nullSocket();
#endif
  state.listenPort = refusedPort;
  bool restarted = server.start(); ZuCheck(restarted);
  server.listen();
  ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port == refusedPort);
  unsigned earlier = state.closed.load_();
  // The next automatic attempt reaches the new listener and exchanges FIX.
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0); link->logout();
  ZuCheck(state.stoppedOne.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.stoppedOne.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.closed.load_() == earlier + 2 && state.ready.load_() == 2
    && state.received.load_() == 2);
  ZuCheck(!state.errors.load_());
  finish();
}
struct AdminGate {
  ZmSemaphore	entered, release, done;

  void block() { entered.post(); release.wait(); }
};

// Public history completion admission is independent of application history
// retention. Repeated stale responses still need bounded owner handoffs.
static void reloadBudget(bool local) {
  ZuTestScope(reloadBudget);
  TestState state; state.heartbeat = 0; state.scenario = Scenario::PostedOverflow;
  HubLimits limits;
  // Between the jumbo response's serialized bytes and heap cache class.
  if (local) limits.link.postedAdminBytes = 24 * 1024;
  CliHub client{&state, limits}; SrvHub server{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(6)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); }).thread(6, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  bool si = server.init(srvParams(&mx)), ci = client.init(cliParams(&mx, "5", "6"));
  ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  ZmRef<CliHub::Link> link = new CliHub::Link{&client};
  ZfixTest::connect(link.ptr(), state.port);
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0 && state.received.load_() == 2);
  PostedState posted, hub;
  bool clientStopped = false;
  auto sample = [&client, &link, &posted, &hub, &clientStopped] {
    ZmBlock<>{}([&client, &link, &posted, &hub, &clientStopped](auto wake) {
      client.rxRun([&client, &link, &posted, &hub, &clientStopped,
	  wake = ZuMv(wake)]() mutable {
	posted = link->adminPosted(); hub = client.fixAdminRx().state_();
	clientStopped = link->stopReports != 0; wake();
      });
    });
  };
  auto settle = [&sample, &posted, &hub] {
    auto deadline = Zm::now(5);
    do { sample(); if (!posted.count && !hub.count) return true; } while (Zm::now() < deadline);
    return false;
  };
  ZuCheck(settle());
  ZtString text{16 * 1024, 16 * 1024 + 1};
  memset(text.data(), 'x', text.length());
  Fmt::Error error;
  TxHistory history{TxBody::encode<OrderMsg>(ZfixTest::sampleBodyAllocator(), Order{text}, 999,
      error), {}, 1, 1};
  ZuCheck(!error && history.body && !history.body->builtin());
  auto original = history.body;
  ZuCheck(!link->reloaded(UINT64_MAX, history)); // main is not an owner
  bool nativeRefused = false;
  ZmBlock<>{}([&mx, &link, &history, &nativeRefused](auto wake) {
    mx.run([&link, &history, &nativeRefused, wake = ZuMv(wake)]() mutable {
      nativeRefused = !link->reloaded(UINT64_MAX, history); wake();
    }, 1);
  }); ZuCheck(nativeRefused && history.body == original);
  bool accepted = false, empty = true, tuned = true;
  ZmBlock<>{}([&client, &link, &history, &accepted, &empty, &tuned, local](auto wake) {
    client.rxRun([&client, &link, &history, &accepted, &empty, &tuned, local,
      wake = ZuMv(wake)]() mutable {
      if (!local) tuned = client.fixAdminRx().limits_({0});
      accepted = link->reloaded(UINT64_MAX, history);
      empty = link->reloaded(UINT64_MAX, {}); wake();
    });
  });
  ZuCheck(tuned && !accepted && empty == local && history.body == original);
  ZuCheck(settle()); sample();
  ZuCheck(posted.refused == unsigned(local ? 1 : 2) && hub.refused == posted.refused);
  ZuCheck(!state.failures.load_() && !state.overloadEvents.load_() && !state.closed.load_());
  if (!local) {
    ZmBlock<>{}([&client](auto wake) {
      client.rxRun([&client, wake = ZuMv(wake)]() mutable {
	client.fixAdminRx().limits_({PostedLimits{}.bytes}); wake();
      });
    });
    AdminGate tx; client.txRun([&tx] { tx.block(); });
    ZuCheck(tx.entered.timedwait(Zm::now(5)) == 0);
    ZmBlock<>{}([&client, &link, &history, &accepted](auto wake) {
      client.rxRun([&link, &history, &accepted, wake = ZuMv(wake)]() mutable {
	accepted = link->reloaded(UINT64_MAX, history); wake();
      });
    }); ZuCheck(accepted);
    sample(); auto one = posted;
    ZuCheck(one.count == 1 && one.bytes > history.body->memory() && one.bytes == hub.bytes);
    bool refused = false;
    ZmBlock<>{}([&client, &link, &history, &refused, &tuned, one](auto wake) {
      client.rxRun([&client, &link, &history, &refused, &tuned, one,
	wake = ZuMv(wake)]() mutable {
	tuned = client.fixAdminRx().limits_({one.bytes});
	refused = !link->reloaded(UINT64_MAX, history); wake();
      });
    }); ZuCheck(tuned && refused && history.body == original);
    sample(); ZuCheck(posted.bytes == one.bytes && posted.count == 1 && posted.refused == 3);
    AdminGate rx; PostedState returning;
    client.rxRun([&link, &rx, &returning] {
      rx.entered.post(); rx.release.wait(); returning = link->adminPosted(); rx.done.post();
    });
    ZuCheck(rx.entered.timedwait(Zm::now(5)) == 0);
    tx.release.post();
    ZmBlock<>{}([&client](auto wake) { client.txRun([wake = ZuMv(wake)]() mutable { wake(); });
      });
    rx.release.post(); ZuCheck(rx.done.timedwait(Zm::now(5)) == 0);
    ZuCheck(returning.count == 1 && returning.bytes == one.bytes);
    ZuCheck(settle());
    // Reuse the exact returned reservation and close while Tx is held.
    AdminGate closing; client.txRun([&closing] { closing.block(); });
    ZuCheck(closing.entered.timedwait(Zm::now(5)) == 0);
    ZmBlock<>{}([&client, &link, &history, &accepted](auto wake) {
      client.rxRun([&link, &history, &accepted, wake = ZuMv(wake)]() mutable {
	accepted = link->reloaded(UINT64_MAX, history); wake();
      });
    }); ZuCheck(accepted);
    link->disconnect();
    // Only client Tx is held. The peer may finish its independent close first;
    // the client must retain this reservation until its own owner drain.
    sample();
    ZuCheck(posted.count == 1 && posted.bytes == one.bytes && !clientStopped,
      log_("count=", posted.count, " bytes=", posted.bytes, " expected=", one.bytes,
	" clientStopped=", clientStopped, " peerCloses=", state.closed.load_()));
    closing.release.post();
  } else link->disconnect();
  ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
  ZuCheck(settle());
  bool lateRefused = false, direct = false;
  ZmBlock<>{}([&client, &link, &history, &lateRefused, &direct](auto wake) {
    client.rxRun([&client, &link, &history, &lateRefused, &direct, wake = ZuMv(wake)]() mutable {
      lateRefused = !link->reloaded(UINT64_MAX, history);
      client.txRun([&link, &history, &direct, wake = ZuMv(wake)]() mutable {
	direct = link->reloaded(UINT64_MAX, history); wake();
      });
    });
  });
  ZuCheck(lateRefused && direct && history.body == original);
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop(); link = nullptr;
  ZuCheck(!state.errors.load_() && state.closed.load_() == 2);
}
static void adminBudget(unsigned kind) {
  ZuTestScope(adminBudget);
  TestState state; state.scenario = Scenario::PostedOverflow;
  state.heartbeat = 0; state.adminTest = true; state.cutReplay = kind == 4;
  state.gateLogon = kind < 2 || kind == 8;
  HubLimits cliLimits;
  if (kind == 0) cliLimits.link.postedAdminBytes = 0;
  if (kind == 1 || kind == 8) cliLimits.admin.bytes = 0;
  TestState other; other.scenario = Scenario::PostedOverflow;
  other.heartbeat = 0; other.adminTest = true; other.lane = 1;
  CliHub client{&state, cliLimits}; SrvHub server{&state};
  if (kind == 6) { server.routes << &state << &other; }
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(6)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); }).thread(6, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  bool si = server.init(srvParams(&mx)), ci = client.init(cliParams(&mx, kind == 8 ? "1" : "5",
    kind == 8 ? "2" : "6")); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  ZmRef<CliHub::Link> link = new CliHub::Link{&client}, rival;
  ZfixTest::connect(link.ptr(), state.port);
  if (state.gateLogon) {
    // Both transport owners must be ready before local Logon refusal can
    // close the connection. This case checks both FIX stop notifications.
    bool connected = !state.clientTransportUp.timedwait(Zm::now(5)) &&
      !state.serverTransportUp.timedwait(Zm::now(5));
    ZuCheck(connected);
    if (connected) client.rxRun([link] { link->Base::connected(Net::Connected{}); });
    else link->disconnect();
  }
  if (kind < 2 || kind == 8) {
    ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
    PostedState local, hub; TxProgress p;
    ZmBlock<>{}([&client, &link, &local, &hub](auto wake) {
      client.rxRun([&client, &link, &local, &hub, wake = ZuMv(wake)]() mutable {
	local = link->adminPosted(); hub = client.fixAdminRx().state_(); wake();
      });
    });
    ZmBlock<>{}([&client, &link, &p](auto wake) {
      client.txRun([&link, &p, wake = ZuMv(wake)]() mutable { p = link->txProgress(); wake(); });
    });
    ZuCheck(!local.bytes && !local.count && !local.peak && local.refused == 1);
    ZuCheck(!hub.bytes && !hub.count && !hub.peak && hub.refused == 1);
    ZuCheck(!state.ready.load_() && !state.received.load_() && !link->lastLoad);
    ZuCheck(p.loaded == 1 && p.sent == 1 && p.acknowledged == 1);
  } else {
    ZuCheck(state.done.timedwait(Zm::now(5)) == 0 && state.received.load_() == 2);
    if (kind == 6) {
      rival = new CliHub::Link{&client, &other, ZuID{"fixSecond"}};
      ZfixTest::connect(rival.ptr(), state.port);
      ZuCheck(other.done.timedwait(Zm::now(5)) == 0 && other.received.load_() == 2);
    }
    PostedState local, hub; RxStats rx; TxStats tx, otherTx;
    auto sampleRx = [&server, &state, &local, &hub, &rx] {
      ZmBlock<>{}([&server, &state, &local, &hub, &rx](auto wake) {
	server.rxRun([&server, &state, &local, &hub, &rx, wake = ZuMv(wake)]() mutable {
	  local = state.adminSample(); hub = server.fixAdminRx().state_();
	  rx = state.rxSample(); wake();
	});
      });
    };
    auto settle = [&server, &state, &other, &sampleRx, &local, &hub, &tx, &otherTx, kind] {
      auto deadline = Zm::now(5);
      do {
	ZmBlock<>{}([&server, &state, &other, &tx, &otherTx, kind](auto wake) {
	  server.txRun([&state, &other, &tx, &otherTx, kind, wake = ZuMv(wake)]() mutable {
	    tx = state.adminTx(); if (kind == 6) otherTx = other.adminTx(); wake();
	  });
	});
	sampleRx();
	if (!local.count && !hub.count && !tx.wire.queuedCount && !tx.inFlight
	  && !tx.controlBytes &&
	    !otherTx.wire.queuedCount && !otherTx.inFlight && !otherTx.controlBytes) return true;
      } while (Zm::now() < deadline);
      return false;
    };
    ZuCheck(settle());
    if (kind == 7) {
      bool tuned = false;
      ZmBlock<>{}([&server, &tuned](auto wake) {
	server.rxRun([&server, &tuned, wake = ZuMv(wake)]() mutable {
	  tuned = server.fixAdminRx().limits_({0}); wake();
	});
      }); ZuCheck(tuned);
      link->disconnect(); ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
      sampleRx();
      ZuCheck(!local.bytes && !local.count && local.refused == 1 && hub.refused == 1);
      ZuCheck(state.failures.load_() == 2 && state.downEvents.load_() == 2);
    } else {
      auto initial = rx.frames;
      Session::Msg control; control.p<Session::HeartBt>(Session::HeartBt{});
      Fmt::Error error; auto body = TxBody::control(client.fixBodyAllocator(), control, error);
          ZuCheck(body && !error);
      unsigned size = body->size;
      if (size < SrvHub::Link::RxBufAlloc::Size) size = SrvHub::Link::RxBufAlloc::Size;
      ZtString text(size + 1, size + 2);
      memset(text.data(), 'x', text.length());
      switch (kind) {
	case 2: case 6: control.p<Session::TestReq>(Session::TestReq{.testReqID = text}); break;
	case 3: control.p<Session::Reject>(Session::Reject{.refSeqNo = 2,
	  .refTagID = 11, .reason = 5,
	  .text = text}); break;
	case 4:
	  control.p<Session::ResendReq>(Session::ResendReq{
	    .beginSeqNo = 1, .endSeqNo = 1}); break;
	default:
	  control.p<Session::ResendReq>(Session::ResendReq{
	    .beginSeqNo = 2, .endSeqNo = 1}); break;
      }
      body = TxBody::control(client.fixBodyAllocator(), control, error); ZuCheck(body && !error);
      auto inject = [&client, &link, &rival, &body, kind](unsigned ordinal, bool second = false) {
	auto peer = second ? rival : link;
	client.txRun([link = ZuMv(peer), body, ordinal, kind] {
	  auto &state = *link->test;
	  Fmt::Error error;
	  auto cfg = txConfig(config(true, &state));
	  TxContext c{.seqNo = link->lastLoad + ordinal, .sendingTime = ZuDateTime{Zm::now()}};
	  auto frame = txFrame(link->fixAllocTx(0), *body, cfg, c, error); unsigned head = 0;
#ifdef Zfix_TEST_TLS
	  head = link->template txHeadRoom<false>();
#endif
	  auto buf = link->fixAllocTx(head);
	  if (error || !frame || !buf || !buf->append(frame->cspan())) {
	    ZfixTest_FAIL(state);
	    return;
	  }
	  if (kind == 5 && ordinal == 3) {
	    // Two complete frames in one native write/TLS record. Overload on the
	    // first must stop parsing the second, even before physical down arrives.
	    ++c.seqNo; frame = txFrame(link->fixAllocTx(0), *body, cfg, c, error);
	    if (error || !frame || !buf->append(frame->cspan())) { ZfixTest_FAIL(state); return; }
	  }
#if defined(Zfix_TEST_TLS) || defined(Zfix_TEST_AFXDP)
	  // Preserve the injected stream when a FIX frame needs multiple records.
	  auto stream = writer(*link);
	  stream << buf->cspan() << Zi::flush();
	  if (stream.failed()) ZfixTest_FAIL(state);
#else
	  if (!link->sendRecord(ZuMv(buf))) ZfixTest_FAIL(state);
#endif
	});
      };
      auto received = [&sampleRx, &rx, &local, &hub, initial](unsigned n) {
	auto deadline = Zm::now(5);
	do { sampleRx(); if (rx.frames >= initial + n) return true;
	  } while (Zm::now() < deadline);
	log("# wait frames=", rx.frames, " initial=", initial, " n=", n, " work=", local.count,
	  " bytes=", local.bytes, " refused=", local.refused, " hub=", hub.bytes);
	return false;
      };
      bool separated = false;
      ZmBlock<>{}([&server, &separated](auto wake) {
	server.rxRun([&server, &separated, wake = ZuMv(wake)]() mutable {
	  separated = server.fixSubmitRx().limits_({0}); wake();
	});
      }); ZuCheck(separated);
      TxProgress baseline;
      ZmBlock<>{}([&server, &state, &baseline](auto wake) {
	server.txRun([&state, &baseline, wake = ZuMv(wake)]() mutable {
	  baseline = state.adminProgress(); wake();
	});
      });
      AdminGate first; server.txRun([&first] { first.block(); });
      ZuCheck(first.entered.timedwait(Zm::now(5)) == 0);
      inject(1); ZuCheck(received(1));
      auto one = local;
      ZuCheck(one.count && one.bytes && one.bytes == hub.bytes && one.count == hub.count);
      if (kind == 2 || kind == 6) ZuCheck(one.bytes > body->memory());
      if (kind == 3) ZuCheck(one.bytes > body->body().length());
      if (kind == 4) {
	ZuCheck(state.done.timedwait(Zm::now(5)) == 0);
	sampleRx();
	ZuCheck(state.replayCut.count && local.count == state.replayCut.count &&
	  local.bytes == state.replayCut.bytes && local.refused == 1);
	ZuCheck(hub.bytes == local.bytes && hub.refused == 1 && state.closed.load_() < 2);
	first.release.post(); ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
	sampleRx(); ZuCheck(!local.bytes && !local.count && !hub.bytes && !hub.count);
	TxProgress after;
	ZmBlock<>{}([&server, &state, &after](auto wake) {
	  server.txRun([&state, &after, wake = ZuMv(wake)]() mutable {
	    after = state.adminProgress(); wake();
	  });
	});
	ZuCheck(after.loaded == baseline.loaded);
      } else {
	// Work may finish on Tx while its credit return waits behind Rx work.
	// Both observations stay on Rx; the ledger must remain reserved until
	// that owner can actually consume the return.
	AdminGate refund; PostedState returning;
	server.rxRun([&state, &refund, &returning] {
	  refund.entered.post(); refund.release.wait();
	  returning = state.adminSample(); refund.done.post();
	});
	ZuCheck(refund.entered.timedwait(Zm::now(5)) == 0);
	first.release.post();
	ZmBlock<>{}([&server](auto wake) {
	  server.txRun([wake = ZuMv(wake)]() mutable { wake(); });
	});
	refund.release.post(); ZuCheck(refund.done.timedwait(Zm::now(5)) == 0);
	ZuCheck(returning.count == one.count && returning.bytes == one.bytes);
	ZuCheck(settle());
	// Reuse exactly one packet's observed work reservation, then refuse the
	// next packet before it adds a second retained command to the Tx owner.
	bool tuned = false;
	ZmBlock<>{}([&server, &tuned, one](auto wake) {
	  server.rxRun([&server, &tuned, one, wake = ZuMv(wake)]() mutable {
	    tuned = server.fixAdminRx().limits_({one.bytes}); wake();
	  });
	}); ZuCheck(tuned);
	TxProgress before, after, rivalBefore, rivalAfter;
	ZmBlock<>{}([&server, &state, &other, &before, &rivalBefore, kind](auto wake) {
	  server.txRun([&state, &other, &before, &rivalBefore, kind,
	    wake = ZuMv(wake)]() mutable {
	    before = state.adminProgress();
	    if (kind == 6) rivalBefore = other.adminProgress(); wake();
	  });
	});
	AdminGate second; server.txRun([&second] { second.block(); });
	ZuCheck(second.entered.timedwait(Zm::now(5)) == 0);
	inject(2); ZuCheck(received(2));
	auto held = local;
	ZuCheck(held.bytes == one.bytes && held.count == one.count && !held.refused);
	auto &victim = kind == 6 ? other : state;
	inject(kind == 6 ? 1 : 3, kind == 6);
	ZuCheck(victim.done.timedwait(Zm::now(5)) == 0);
	sampleRx();
	ZuCheck(local.bytes == held.bytes && local.count == held.count
	  && local.refused == unsigned(kind != 6));
	ZuCheck(hub.bytes == held.bytes && hub.refused == 1 && local.peak == held.peak);
	ZuCheck(victim.closed.load_() < 2); // server Tx still owns admitted work
	second.release.post();
	ZuCheck(victim.drained.timedwait(Zm::now(5)) == 0);
	if (kind == 6) {
	  ZuCheck(settle());
	  ZuCheck(!state.closed.load_() && !state.overloadEvents.load_());
	  inject(3); ZuCheck(received(3)); ZuCheck(settle());
	  link->disconnect(); ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
	}
	sampleRx(); ZuCheck(!local.bytes && !local.count && !hub.bytes && !hub.count);
	ZuCheck(!rx.pendingBytes);
	if (kind == 5) ZuCheck(rx.frames == initial + 3 && !rx.framingErrors);
	ZmBlock<>{}([&server, &state, &other, &after, &rivalAfter, kind](auto wake) {
	  server.txRun([&state, &other, &after, &rivalAfter, kind, wake = ZuMv(wake)]() mutable {
	    after = state.adminProgress();
	    if (kind == 6) rivalAfter = other.adminProgress(); wake();
	  });
	});
	if (kind == 6) {
	  ZuCheck(after.loaded <= before.loaded + 2 && rivalAfter.loaded == rivalBefore.loaded);
	  PostedState refused;
	  ZmBlock<>{}([&server, &other, &refused](auto wake) {
	    server.rxRun([&other, &refused, wake = ZuMv(wake)]() mutable {
	      refused = other.adminSample(); wake();
	    });
	  });
	  ZuCheck(!refused.count && !refused.bytes && refused.refused == 1);
	} else if (kind == 2 || kind == 5) ZuCheck(after.loaded <= before.loaded + 1);
	else ZuCheck(after.loaded == before.loaded);
      }
    }
    state.adminSample = {}; state.adminTx = {}; state.rxSample = {}; state.adminProgress = {};
  }
  auto &failed = kind == 6 ? other : state;
  ZuCheck(failed.overloadEvents.load_() == unsigned(kind != 7) && failed.closed.load_() == 2);
  if (kind == 6) {
    ZuCheck(!state.overloadEvents.load_() && other.snapshots.load_() == 4
      && !other.errors.load_());
    other.adminSample = {}; other.adminTx = {}; other.rxSample = {}; other.adminProgress = {};
  }
  ZuCheck(state.snapshots.load_() == 4);
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop(); link = rival = nullptr;
  ZuCheck(!state.errors.load_());
}
static void readAheadOverload() {
  ZuTestScope(readAheadOverload);
  TestState state; state.scenario = Scenario::PostedOverflow; state.trace = true;
  HubLimits limits;
  {
    WireTrace sizing{TraceLimits{.bytes = UINT64_MAX}};
    sizing.allocator(ZfixTest::sampleTraceAllocator());
    auto record = sizing.capture_(ZuCSpan{}, {});
    ZuCheck(record);
    if (!record) return;
    // Admit two actual records, including the pool and jumbo size classes.
    limits.link.traceRx.bytes = limits.link.traceTx.bytes = 2 * record->data().charge;
  }
  CliHub client{&state, limits};
  limits.link.rx.readAheadCount = 0;
  SrvHub server{&state, limits};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(5)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  bool si = server.init(srvParams(&mx)), ci = client.init(cliParams(&mx)); ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  server.listen(); ZuCheck(state.listening.timedwait(Zm::now(5)) == 0 && state.port);
  ZmRef<CliHub::Link> link = new CliHub::Link{&client};
  ZfixTest::connect(link.ptr(), state.port);
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0);
  // Refusal at the public handoff must not invoke Tx selection or reserve a
  // sequence. The retained handle remains available for a later accepted post.
  Fmt::Error refusedError;
  auto refusedBody = TxBody::encode<OrderMsg>(client.fixBodyAllocator(), Order{"req", 0}, 300,
      refusedError);
  ZuCheck(refusedBody && !refusedError && !link->submit(refusedBody));
  ZuCheck(!link->send<Lane0>(Order{"req", 0}, 300, refusedError) &&
    refusedError.code == Fmt::ErrorCode::Output);
  bool refused = false;
  PostedState submitState;
  TxProgress before, after;
  ZmBlock<>{}([&client, &link, &before](auto wake) {
    client.txRun([&link, &before, wake = ZuMv(wake)]() mutable {
      before = link->txProgress(); wake();
    });
  });
  ZmBlock<>{}([&client, &link, &refused, &submitState](auto wake) {
    client.rxRun([&client, &link, &refused, &submitState,
	wake = ZuMv(wake)]() mutable {
      auto &budget = client.fixSubmitRx();
      bool tuned = budget.limits_({0});
      Fmt::Error error;
      refused = tuned && !link->send<Lane0>(Order{"req", 0}, 300, error) &&
	error.code == Fmt::ErrorCode::Output;
      submitState = budget.state_(); budget.limits_({PostedLimits{}.bytes}); wake();
    });
  });
  ZmBlock<>{}([&client, &link, &after](auto wake) {
    client.txRun([&link, &after, wake = ZuMv(wake)]() mutable {
      after = link->txProgress(); wake();
    });
  });
  ZuCheck(refused && refusedBody && !submitState.bytes && !submitState.count
    && submitState.refused == 1);
  ZuCheck(before.loaded == after.loaded && before.sent == after.sent &&
    before.acknowledged == after.acknowledged && state.received.load_() == 2);
  // Exercise rotation with an explicit application watermark exchange after
  // the two-record Logon/business baseline, waiting for its actual echo.
  link->probe();
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0);
  Fmt::Error error; auto body = TxBody::encode<OrderMsg>(client.fixBodyAllocator(), Order{"req",
      0}, 301, error);
  ZuCheck(body && !error);
  // Inject one valid but high-sequence FIX frame below managed publication.
  // The zero hub read-ahead count must refuse it before business dispatch.
  client.txRun([link, body = ZuMv(body), &state] {
    Fmt::Error error;
    auto cfg = txConfig(config(true, &state));
    TxContext c{.seqNo = link->txProgress().loaded + 1, .sendingTime = ZuDateTime{Zm::now()}};
    auto frame = txFrame(link->fixAllocTx(0), *body, cfg, c, error);
    unsigned head = 0;
#ifdef Zfix_TEST_TLS
    head = link->template txHeadRoom<false>();
#endif
    auto buf = link->fixAllocTx(head);
    if (error || !frame || !buf || !buf->append(frame->cspan()) ||
	  !link->sendRecord(ZuMv(buf))) ZfixTest_FAIL(state);
  });
  ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
  ZuCheck(state.overloadEvents.load_() == 1);
  ZuCheck(state.received.load_() == 2 && state.closed.load_() == 2
    && state.snapshots.load_() == 4);
  RxStats rx; TxStats tx; TraceStats rxTrace, txTrace;
  ZmBlock<>{}([&client, &link, &rx, &rxTrace](auto wake) {
    client.rxRun([&link, &rx, &rxTrace, wake = ZuMv(wake)]() mutable {
      rx = link->rxStats(); rxTrace = link->rxTraceStats(); wake();
    });
  });
  ZmBlock<>{}([&client, &link, &tx, &txTrace](auto wake) {
    client.txRun([&link, &tx, &txTrace, wake = ZuMv(wake)]() mutable {
      tx = link->txStats(); txTrace = link->txTraceStats(); wake();
    });
  });
  ZuCheck(rx.frames > 0 && rx.bytes > 0 && !rx.pendingBytes);
  ZuCheck(tx.wire.admitted == tx.wire.completed + tx.wire.failed && !tx.wire.queuedCount
    && !tx.inFlight);
  ZuCheck(tx.wire.bytes > 0 && !tx.loadRefused);
  ZuCheck(state.traceLogons.load_() == 4 && state.traceRx.load_() > 4
    && state.traceTx.load_() > 4);
  ZuCheck(rxTrace.records > 0 && txTrace.records > 0 && txTrace.rotated > 0);
  ZuCheck(rxTrace.bytes <= limits.link.traceRx.bytes
    && txTrace.bytes <= limits.link.traceTx.bytes);
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop(); link = nullptr;
  ZuCheck(!state.errors.load_());
}
// Exercise the real sequence receiver, timer queue and owner drain. Link's
// private timer dispatch is not exposed here. Before workers start, the open
// scheduler ring deterministically holds an already-due raw-owner callback.
struct GapDrainState {
  ZmSemaphore	done;
  unsigned	stage = 0, callbacks = 0, requests = 0, retries = 0;
  unsigned	arms = 0, cancels = 0, processed = 0, errors = 0;
};

struct GapDrainOwner : public ZmHeap<GapDrainOwner>, public ZmObject,
    public SeqRx<GapDrainOwner, RxQueue> {
friend inline ZuStringT<"Zfix.SessionIOTest.Gap"> ZmHeapID(GapDrainOwner *);
  ZmScheduler		&scheduler;
  GapDrainState		&state;
  ZmScheduler::Timer	gap;
  ZmRef<GapDrainOwner>	teardown;

  GapDrainOwner(ZmScheduler &s, GapDrainState &t) : scheduler{s}, state{t} { }

  ~GapDrainOwner() {
    if (state.stage != 3 || !scheduler.invoked(1)) ++state.errors;
    state.stage = 4;
    state.done.post();
  }

  void processRx(Msg *) { ++state.processed; }

  void requestRx(Span, Span) { ++state.requests; }

  void reRequestRx(Span) { ++state.retries; }

  void postRx(uint64_t ticket) {
    scheduler.run([this, ticket] { drain_(ticket); }, 1);
  }

  void armGap(uint64_t ticket) {
    ++state.arms;
    scheduler.add(&gap, Zm::now(), ZmScheduler::Update,
      [this, ticket](auto &&arm) {
	return arm([this, ticket] {
	  if (state.stage || !held_() || !scheduler.invoked(1)) ++state.errors;
	  ++state.callbacks;
	  state.stage = 1;
	  retry_(ticket);
	  if (expected_() != 5 || received_() != 10 || retained_()) ++state.errors;
	});
      }, 1);
  }

  void cancelGap() { ++state.cancels; scheduler.del(&gap); }

  void stop_() {
    if (!scheduler.invoked(1)) ++state.errors;
    hold_();
    scheduler.run([this] {
      if (state.stage != 1 || !scheduler.invoked(1)) ++state.errors;
      state.stage = 2;
      scheduler.run([this] {
	if (state.stage != 2 || !scheduler.invoked(2)) ++state.errors;
	state.stage = 3;
	scheduler.run([this] { teardown = nullptr; }, 1);
      }, 2);
    }, 1);
  }
};

static void gapTimerDrain()
{
  ZuTestScope(gapTimerDrain);
  GapDrainState state;
  ZmScheduler scheduler{ZmSchedParams{}.nThreads(2)
    .thread(1, [](auto &t) { t.isolated(1); })
    .thread(2, [](auto &t) { t.isolated(1); })};
  ZmRef<GapDrainOwner> owner = new GapDrainOwner{scheduler, state};
  // Cold restoration has one owner before workers exist. Queue shutdown first;
  // its Rx turn cancels the timer after its callback is already in the ring.
  owner->hold_();
  ZuCheck(owner->restore_(10, 5));
  owner->teardown = owner;
  auto raw = owner.ptr();
  scheduler.run([raw] { raw->stop_(); }, 1);
  auto stopBytes = scheduler.count_();
  owner->resume_();
  ZuCheck(state.requests == 1 && state.arms == 1 && !state.callbacks &&
    !state.stage && stopBytes && scheduler.count_() > stopBytes);
  owner = nullptr;
  ZuCheck(state.done.trywait() != 0);
  bool started = scheduler.start();
  ZuCheck(started);
  if (!started) { raw->teardown = nullptr; return; }
  ZuCheck(state.done.timedwait(Zm::now(5)) == 0);
  ZuCheck(scheduler.stop());
  ZuCheck(state.stage == 4 && state.callbacks == 1 && state.requests == 1 &&
    !state.retries && state.arms == 1 && state.cancels == 1 &&
    !state.processed && !state.errors);
}
struct OwnSrvLink;
struct OwnCliLink;
struct OwnState {
  const unsigned	mode;
  const bool		established, preauth, terminal, chain, independent;
  ZmSemaphore		listening, admission, bound, business, oldClosed, physicalOne,
    stoppedA, stoppedB, stoppedServer, workReady, loadStarted, authenticated,
    readyB, lateAccepted, lateClientBound, clientLogon, physicalAny, stoppedMiddle, prefix;
  ZmAtomic<unsigned>	errors{0}, accepted{0}, logical{0}, physicalOpen{0}, physicalClosed{0},
    serverStops{0}, aReady{0}, bReady{0}, bStarted{0}, served{0}, received{0}, oldDecisions{0},
    loadPublished{0}, workReplied{0}, stopOutputFaults{0}, stopOutputEvents{0},
    stopTransportEvents{0}, serverStopFaults{0};
  unsigned		port = 0;
  uint64_t		bLogon = 0; // client Tx; published before business semaphore
  AdmitFn		admit; // server AppRx
  ZmRef<OwnSrvLink>	serverLink; // native Rx; released after hub workers drain
  ZmFn<>		oldClose; // native Rx; retains A's physical close obligation
  bool			holdOld = true; // native Rx
  TxContext		loadContext; // one Tx offer, published by loadStarted
  AdminGate		stopGate;

  explicit OwnState(unsigned m, bool live = false,
      bool socketOnly = false, bool stopping = false, bool chained = false,
      bool separate = false) :
    mode{m}, established{live}, preauth{socketOnly}, terminal{stopping},
    chain{chained}, independent{separate} { }

  unsigned connection() const { return independent ? 1U : preauth || chain ? 3U : 2U; }

  void markFailed() {
    ++errors;
  }
};

static SessionConfig ownConfig(bool client, const OwnState *s)
{
  SessionConfig c; c.mode = s->mode; c.initiator = client;
  c.heartBtInt = 0; c.appVerID = AppVersion::V5_0_SP2;
  c.identity.version = c.mode == Transport::FIXT11 ? Version::VT1_1 : Version::V4_4;
  c.identity.local = client ? "CLIENT" : "SERVER";
  c.identity.peer = client ? "SERVER" : "CLIENT";
  return c;
}

// The application retains exactly this fixture's two business rounds. Missing
// old administrative history remains unavailable and is explicitly gap-filled.
struct OwnOutput {
  enum { Calls = 2 };
  PendingQueue		pending;
  Items<TxHistory>	history;

  bool enqueue(TxBody::Ref body) {
    if (pending.count_() >= Calls) return false;
    pending.push(ZuMv(body)); return true;
  }

  TxBody::Ref dequeue() {
    auto node = pending.shift();
    return node ? ZuMv(node->data()) : TxBody::Ref{};
  }

  bool published(TxBody::Ref body, TxContext c, ZuDateTime time) {
    if (c.replay || body->administrative()) return true;
    if (history.length() >= Calls) return false;
    history.push(TxHistory{ZuMv(body), time, c.epoch, c.seqNo}); return true;
  }

  TxReload retrieve(TxContext c) const {
    for (const auto &record : history)
      if (record.epoch == c.epoch && record.seqNo == c.seqNo) return {record};
    return {};
  }

  void archive(uint64_t epoch, uint64_t begin, uint64_t end) {
    for (unsigned i = 0; i < history.length();) {
      const auto &record = history[i];
      if (record.epoch == epoch && record.seqNo >= begin && record.seqNo < end)
	history.splice(i, 1);
      else ++i;
    }
  }
};

template <typename Impl>
static void ownSubmitted(Impl *link, TxBody::Ref body, unsigned result)
{
  switch (result) {
    case TxSelect::Busy: case TxSelect::Held:
      if (!link->output.enqueue(ZuMv(body))) ZfixTest_FAIL(*link->test);
      else link->queued();
      return;
    case TxSelect::Accepted: case TxSelect::Pending: return;
    default: ZfixTest_FAIL(*link->test); return;
  }
}

template <typename Impl> static void ownStopped(
  Impl *link, Ztc::LinkState::T expected, bool mayBeDown = false)
{
  Ztc::LinkTelemetry data;
  link->telemetry(data);
  if (link->cxn() ||
      (data.state != expected && !(mayBeDown && data.state == Ztc::LinkState::Down))) {
    ZfixTest_FAIL(*link->test, "stopped native state=", int(data.state), " id=", data.id,
      " expected=", int(expected), " connection=", bool(link->cxn()));
  }
}

struct OwnServer : Zfix::Server<OwnServer, Dictionary, Network> {
  using Base = Zfix::Server<OwnServer, Dictionary, Network>;
  using Link = OwnSrvLink;
  OwnState	*const state;
  OwnState	*side = nullptr; // init-stable application routing for the chain fixture

  explicit OwnServer(OwnState *s) : Base{[] {
    HubLimits limits; limits.work.count = limits.link.work.count = 1; return limits;
  }()}, state{s} { }

  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 1; }

  void listening(const ZiListenInfo &info) {
    state->port = info.port; state->listening.post();
  }

  void listenFailed(bool) { ZfixTest_FAIL(*state); state->listening.post(); }

  ZiConnection *accepted(const ZiCxnInfo &);

  void physicalConnected(ZiConnection *) { ++state->physicalOpen; }

  void physicalDisconnected(ZiConnection *) {
    if (state->physicalClosed.xchAdd(1) == 0) state->physicalOne.post();
    state->physicalAny.post();
  }

  void stop_() {
    if (state->terminal) this->rxRun([state = state] { state->stopGate.block(); });
    Base::stop_();
  }

  bool init(Network::ServerParams params);
};

struct OwnSrvLink : ZmHeap<OwnSrvLink>,
    Zfix::SrvLink<OwnServer, OwnSrvLink, Dictionary, Network> {
friend inline ZuStringT<"Zfix.Own.Server"> ZmHeapID(OwnSrvLink *);
  using ZmHeap<OwnSrvLink>::operator new;
  using ZmHeap<OwnSrvLink>::operator delete;
  using Base = Zfix::SrvLink<OwnServer, OwnSrvLink, Dictionary, Network>;
  using Base::app;
  using W = Zfix::Work<RequestContext, OwnSrvLink>;
  OwnOutput	output; // AppTx, following the engine's Tx group
  uint64_t	pendingLoad = 0;

  alignas(Zm::CacheLineSize)
  OwnState	*const test; // init-stable; published with the link
  bool		prefixSeen = false; // AppRx
  W::Ref	held; // AppRx; input owns heldID until the reply is encoded
  ZuCSpan	heldID;

  OwnSrvLink(OwnServer *hub, OwnState *s) : Base{hub, ownConfig(false, s)}, test{s} { }

  int process(typename Network::RxStream &stream) {
    int n = Base::process(stream);
    if (test->chain && !prefixSeen && session_().connection_() == 1 &&
	!n && stream.length() == 3 && stream.span() == ZuCSpan{"8=F"}) {
      prefixSeen = true; test->prefix.post();
    }
    return n;
  }

  bool connectSocket_(bool replacing) {
    if (!Base::connectSocket_(replacing)) return false;
    auto state = test;
    if (replacing || ((state->preauth || state->chain) && session_().connection_() >= 2)) {
      const auto &s = session_();
      if (s.connection_() < 2 || s.connection_() > state->connection() ||
	  s.state_() != State::Disconnected ||
	  s.ready_() || *s.deadline_(SessionTimer::Logon)) ZfixTest_FAIL(*state);
      if (s.connection_() == 2) {
	if (state->established) {
	  if (!held || held->input().context().connection != 1) ZfixTest_FAIL(*state);
	} else {
	  auto reply = ZuMv(state->admit);
	  if (!reply) ZfixTest_FAIL(*state);
	  else { reply(true); ++state->oldDecisions; }
	}
      }
      state->bound.post();
    }
    return true;
  }

  void connected(typename Network::Connected e) {
    Base::connected(e);
    if (session_().connection_() >= 2) test->authenticated.post();
  }

  unsigned fixAdmissionRx(SessionEvent event, ZmRef<Zfix::RxQueue::Node>,
      AdmitRequest &request) {
    if (test->established || test->independent || event.connection != 1)
      return Admission::Accepted;
    test->admit = request.defer(); test->admission.post();
    return Admission::Pending;
  }

  unsigned fixAssociateTx(TxBody::Ref body, TxContext c, uint64_t ticket) {
    auto state = test;
    if (state->established && body->id() == 502 && !state->loadContext.seqNo) {
      pendingLoad = ticket; state->loadContext = c; state->loadStarted.post();
      return TxLoad::Pending;
    }
    return TxLoad::Accepted;
  }

  void fixSubmittedTx(TxBody::Ref body, unsigned result) {
    ownSubmitted(this, ZuMv(body), result);
  }

  bool fixEnqueueTx(TxBody::Ref body) { return output.enqueue(ZuMv(body)); }
  TxBody::Ref fixDequeueTx() { return output.dequeue(); }

  void fixSelectedTx(TxBody::Ref, TxContext, unsigned result) {
    if (result != TxSelect::Accepted && result != TxSelect::Pending) ZfixTest_FAIL(*test);
  }

  void fixPublishedTx(TxBody::Ref body, TxContext c, ZuDateTime time) {
    if (test->established && body->id() == 502 && !c.replay) {
      if (c.epoch != 1 || c.connection != test->connection() ||
	  c.seqNo != test->loadContext.seqNo)
	ZfixTest_FAIL(*test);
      ++test->loadPublished;
    }
    if (!output.published(ZuMv(body), c, time)) ZfixTest_FAIL(*test);
  }

  TxReload fixRetrieveTx(TxContext c, uint64_t, uint64_t) { return output.retrieve(c); }

  void fixArchiveTx(uint64_t epoch, uint64_t begin, uint64_t end) {
    output.archive(epoch, begin, end);
  }

  Fmt::Error fixReplyRx(Lane0 *, Reply0 *, const RequestContext &context) {
    return context.context().session == session_().instance_() &&
      context.context().epoch == session_().epoch_() ? Fmt::Error{} :
      Fmt::Error{Fmt::ErrorCode::Unresolved, 35};
  }

  Fmt::Error fixReceiveRx(Lane0 *, const Order &order, const RequestContext &context) {
    auto state = test;
    if (context.context().epoch != 1) ZfixTest_FAIL(*state);
    ++test->served;
    Fmt::Error error;
    if (state->established && order.id == "held") {
      if (held || context.context().connection != 1) ZfixTest_FAIL(*state);
      held = work<Lane0>(context, error); heldID = order.id;
      if (!held || error) ZfixTest_FAIL(*state);
      state->workReady.post(); return error;
    }
    auto id = state->established ? 502U : 501U;
    if ((state->established && (order.id != "load" || context.context().connection != 1)) ||
	(!state->established && session_().connection_() != state->connection()))
      ZfixTest_FAIL(*state);
    if (!reply<Lane0, Reply0>(context, order, id, error) || error) ZfixTest_FAIL(*state);
    return error;
  }

  void completeWork() {
    auto work = ZuMv(held);
    if (!work) { ZfixTest_FAIL(*test); return; }
    const auto &context = work->input();
    if (session_().connection_() != test->connection() || context.context().connection != 1 ||
	context.context().epoch != 1 || context.context().session != session_().instance_() ||
	heldID != "held") ZfixTest_FAIL(*test);
    Fmt::Error error;
    if (!reply<Lane0, Reply0>(context, Order{heldID, 0}, 503, error) || error)
      ZfixTest_FAIL(*test);
    heldID = {}; ++test->workReplied;
  }

  void fixEventRx(SessionEvent e, ZmRef<Zfix::RxQueue::Node>) {
    if (e.actions & SessionAction::Failure) {
      if (test->terminal && e.connection == 1 && e.error == SessionError::Transport) {
	++test->serverStopFaults;
	return;
      }
      ZfixTest_FAIL(*test, "replacement server state=", e.state, " error=", e.error,
	" tag=", e.tag, " actions=", e.actions, " conn=", e.connection, " epoch=", e.epoch);
    }
  }

  void fixFaultTx(TxContext c, Fmt::Error error) {
    ZfixTest_FAIL(*test, "replacement server Tx fault code=", error.code, " tag=", error.tag,
      " epoch=", c.epoch, " conn=", c.connection, " seq=", c.seqNo);
  }

  void fixStopRx(uint64_t, uint64_t) {
    auto reply = ZuMv(test->admit);
    if (reply) reply(false);
    held = nullptr; heldID = {};
  }

  void fixStopTx(uint64_t) {
    if (!pendingLoad) return;
    auto ticket = pendingLoad; pendingLoad = 0;
    loaded(ticket, false);
  }

  void fixStoppedRx(bool) {
    // In the preauthentication fixture, only B closes before its TLS handshake completes.
    auto expected = test->preauth && session_().connection_() == 2 ?
      Ztc::LinkState::Failed : Ztc::LinkState::Down;
    ownStopped(this, expected);
    ++test->serverStops; test->stoppedServer.post();
  }
};

bool OwnServer::init(Network::ServerParams params) {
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
  return Zfix::Server<OwnServer, Dictionary, Network>::init(ZuMv(params));
}

struct OwnCxn : ZmHeap<OwnCxn>, OwnSrvLink::Cxn {
friend inline ZuStringT<"Zfix.Own.Cxn"> ZmHeapID(OwnCxn *);
  using ZmHeap<OwnCxn>::operator new;
  using ZmHeap<OwnCxn>::operator delete;
  using Base = OwnSrvLink::Cxn;
  OwnState	*const state;
  const bool	first;
  bool		held = false; // native Rx

  OwnCxn(OwnSrvLink *link, const ZiCxnInfo &info, bool initial) :
    Base{link->app(), info, link}, state{link->test}, first{initial} { }

  void disconnected(bool peer) override {
    if (held) return;
    if (!first || !state->holdOld) { Base::disconnected(peer); return; }
    held = true;
    state->oldClose = [self = ZmRef(this), peer] { self->Base::disconnected(peer); };
    state->oldClosed.post();
  }
};

ZiConnection *OwnServer::accepted(const ZiCxnInfo &info)
{
  unsigned ordinal = state->accepted.xchAdd(1);
  auto selected = state;
  if (state->chain) switch (ordinal) {
    case 0: case 2: case 3: break; // A, B, C share the application-owned session.
    case 1: selected = side; break;
    default: ZfixTest_FAIL(*state); return nullptr;
  }
  if (!selected) { ZfixTest_FAIL(*state); return nullptr; }
  if (!selected->serverLink) {
    selected->serverLink = new OwnSrvLink{this, selected}; ++selected->logical;
  }
  auto cxn = new OwnCxn{selected->serverLink.ptr(), info, ordinal == 0};
  if (state->terminal && ordinal) state->lateAccepted.post();
  return cxn;
}

struct OwnClient : Zfix::Client<OwnClient, Dictionary, Network> {
  using Link = OwnCliLink;
  OwnState	*const state;

  explicit OwnClient(OwnState *s) : state{s} { }

  bool init(Network::ClientParams params);
};

struct OwnCliLink : ZmHeap<OwnCliLink>,
    Zfix::CliLink<OwnClient, OwnCliLink, Dictionary, Network> {
friend inline ZuStringT<"Zfix.Own.Client"> ZmHeapID(OwnCliLink *);
  using ZmHeap<OwnCliLink>::operator new;
  using ZmHeap<OwnCliLink>::operator delete;
  using Base = Zfix::CliLink<OwnClient, OwnCliLink, Dictionary, Network>;
  using Base::app;

  // Application Rx starts the workload once; recovery can report Ready again.
  alignas(Zm::CacheLineSize)
  OwnState	*const test; // init-stable attachment; also read by AppTx
  const bool	primary, middle;
  bool		started = false;

  alignas(Zm::CacheLineSize)
  OwnOutput	output; // AppTx

  OwnCliLink(OwnClient *hub, bool first, OwnState *s = nullptr,
      ZuID id = ZuID{"ownB"}, bool interim = false) :
    Base{hub, first ? ZuID{"ownA"} : id, ownConfig(true, s ? s : hub->state)},
    test{s ? s : hub->state}, primary{first}, middle{interim} { }

  bool connectSocket_(bool replacing) {
    if (!Base::connectSocket_(replacing)) return false;
    if (test->terminal && !primary) test->lateClientBound.post();
    return true;
  }

  unsigned fixAssociateTx(TxBody::Ref, TxContext, uint64_t) { return TxLoad::Accepted; }

  void fixSubmittedTx(TxBody::Ref body, unsigned result) {
    ownSubmitted(this, ZuMv(body), result);
  }

  bool fixEnqueueTx(TxBody::Ref body) { return output.enqueue(ZuMv(body)); }
  TxBody::Ref fixDequeueTx() { return output.dequeue(); }

  void fixSelectedTx(TxBody::Ref, TxContext, unsigned result) {
    if (result != TxSelect::Accepted && result != TxSelect::Pending) ZfixTest_FAIL(*test);
  }

  TxReload fixRetrieveTx(TxContext c, uint64_t, uint64_t) { return output.retrieve(c); }

  void fixArchiveTx(uint64_t epoch, uint64_t begin, uint64_t end) {
    output.archive(epoch, begin, end);
  }

  void business(ZuCSpan id) {
    Fmt::Error error;
    if (!send<Lane0>(Order{id, 0}, 501, error) || error) ZfixTest_FAIL(*test);
  }

  void fixEventRx(SessionEvent e, ZmRef<Zfix::RxQueue::Node>) {
    // A queued Logon can lose the stop-before-bind race before native loss
    // reaches AppRx. Verify its output-failure pair as the terminal outcome.
    if (test->terminal && !primary && !started &&
	(e.actions & SessionAction::Failure) && !(e.actions & SessionAction::Ready) &&
	e.error == SessionError::Output &&
	e.epoch == 1 && e.connection == 1 && !e.tag &&
	test->stopOutputFaults.load_() == 1) {
      ++test->stopOutputEvents;
      return;
    }
    if (test->terminal && !primary && !started &&
	(e.actions & SessionAction::Failure) && !(e.actions & SessionAction::Ready) &&
	e.error == SessionError::Transport &&
	e.epoch == 1 && e.connection == 1 && !e.tag) ++test->stopTransportEvents;
    if ((e.actions & SessionAction::Failure) && !primary &&
	(e.error != SessionError::Transport ||
	 (!test->terminal && !(middle && test->accepted.load_() >= 4)))) {
      ZfixTest_FAIL(*test, "replacement B state=", e.state, " error=", e.error, " tag=", e.tag,
	" actions=", e.actions, " conn=", e.connection, " epoch=", e.epoch);
    }
    if (!(e.actions & SessionAction::Ready)) return;
    if (test->terminal || middle) { ZfixTest_FAIL(*test); return; }
    if (primary) {
      if (!test->established) { ZfixTest_FAIL(*test); return; }
      if (started) return;
      started = true; ++test->aReady;
      business("held"); business("load"); return;
    }
    auto ready = test->bReady.xchAdd(1) + 1;
    log("# replacement B ready=", ready, " mode=", test->mode, " conn=", e.connection, " epoch=",
      e.epoch, " actions=", e.actions);
    if (started) return;
    started = true; ++test->bStarted; test->readyB.post();
    if (!test->established && !test->independent) business("before");
  }

  void fixPublishedTx(TxBody::Ref body, TxContext c, ZuDateTime time) {
    if (!primary && !c.replay && body->msgType() == "A") {
      test->bLogon = c.seqNo; test->clientLogon.post();
    }
    if (!output.published(ZuMv(body), c, time)) ZfixTest_FAIL(*test);
  }

  Fmt::Error fixReceiveRx(Reply0 *, const Order &order, const RequestContext &context) {
    auto state = test;
    unsigned index = state->received.xchAdd(1);
    ZuCSpan expected = state->established ? (index ? "held" : "load") :
      (index ? "after" : "before");
    if (primary || index >= OwnOutput::Calls || order.id != expected ||
	context.context().epoch != 1) ZfixTest_FAIL(*state);
    state->business.post(); return {};
  }

  void fixFaultTx(TxContext c, Fmt::Error error) {
    if (primary) return;
    if (test->terminal && error.code == Fmt::ErrorCode::Output &&
	!error.tag && c.epoch == 1 && c.connection == 1 && c.seqNo &&
	!test->bReady.load_()) {
      ++test->stopOutputFaults;
      return;
    }
    ZfixTest_FAIL(*test, "replacement B Tx fault code=", error.code, " tag=", error.tag,
      " epoch=", c.epoch, " conn=", c.connection, " seq=", c.seqNo);
  }

  void fixStoppedRx(bool peer) {
    // The late TLS dial can see the server close before authentication, or retire
    // through local output teardown first.
    bool latePeer = Network::Encrypted && test->terminal && !primary && !started && peer;
    ownStopped(this, latePeer ? Ztc::LinkState::Failed : Ztc::LinkState::Down, latePeer);
    (primary ? test->stoppedA : middle ? test->stoppedMiddle : test->stoppedB).post();
  }
};

bool OwnClient::init(Network::ClientParams params) {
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
  return Zfix::Client<OwnClient, Dictionary, Network>::init(ZuMv(params));
}

// completeWork's local reference posts its budget return on destruction.
// Observe its return before sampling Rx so the sample follows that post.
static void completeWork(OwnServer &server, ZmRef<OwnSrvLink> link)
{
  ZmBlock<>{}([&server, link = ZuMv(link)](auto wake) mutable {
    server.rxRun([link = ZuMv(link), wake = ZuMv(wake)]() mutable {
      link->completeWork();
      wake();
    });
  });
}

static void nativeReplacement(unsigned mode, bool established = false)
{
  ZuTestScope(nativeReplacement);
  OwnState state{mode, established}; OwnServer server{&state}; OwnClient client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(6)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); }).thread(6, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  bool si = server.init(srvParams(&mx)), ci = client.init(cliParams(&mx, "5", "6"));
  ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  ZmRef<OwnCliLink> a, b;
  bool attemptedA = false, attemptedB = false, exchangedAll = false;
  if (ss && cs) do {
    server.listen();
    bool listening = state.listening.timedwait(Zm::now(5)) == 0 && state.port;
    ZuCheck(listening); if (!listening) break;
    a = new OwnCliLink{&client, true}; b = new OwnCliLink{&client, false};
    auto connect = [&state](OwnCliLink *link) {
      ZfixTest::connect(link, state.port);
    };
    attemptedA = true; connect(a.ptr());
    bool pending = established ? state.workReady.timedwait(Zm::now(5)) == 0 &&
      state.loadStarted.timedwait(Zm::now(5)) == 0 :
      state.admission.timedwait(Zm::now(5)) == 0;
    ZuCheck(pending); if (!pending) break;
    if (established) ZuCheck(state.aReady.load_() == 1 && state.loadContext.connection == 1 &&
      state.loadContext.epoch == 1 && state.loadContext.seqNo);
    Progress snapshot;
    bool saved = ZmBlock<bool>{}([&client, &a, &snapshot](auto wake) {
      client.rxRun([&client, &a, &snapshot, wake = ZuMv(wake)]() mutable {
	snapshot.epoch = a->session_().epoch_(); snapshot.rx = a->rxProgress();
	client.txRun([&a, &snapshot, wake = ZuMv(wake)]() mutable {
	  snapshot.tx = a->txProgress(); wake(true);
	});
      });
    });
    ZuCheck(saved && snapshot.epoch == 1 && snapshot.tx.loaded == (established ? 4U : 2U) &&
      snapshot.tx.sent == snapshot.tx.loaded && snapshot.rx.processed == (established ? 2U : 1U));
    bool restored = ZmBlock<bool>{}([&client, &b, &snapshot](auto wake) {
      client.rxRun([&client, &b, &snapshot, wake = ZuMv(wake)]() mutable {
	bool ok = b->restoreRx(snapshot.epoch, snapshot.rx);
	client.txRun([&b, &snapshot, ok, wake = ZuMv(wake)]() mutable {
	  wake(b->restoreTx(snapshot.epoch, snapshot.tx) && ok);
	});
      });
    });
    ZuCheck(restored); if (!restored) break;
    attemptedB = true; connect(b.ptr());
    ZuCheck(state.bound.timedwait(Zm::now(5)) == 0);
    if (established) {
      ZuCheck(state.authenticated.timedwait(Zm::now(5)) == 0);
      bool completed = ZmBlock<bool>{}([&server, link = state.serverLink](auto wake) {
	server.txRun([link, wake = ZuMv(wake)]() mutable {
	  auto ticket = link->pendingLoad; link->pendingLoad = 0;
	  if (ticket) link->loaded(ticket, true);
	  wake(bool(ticket));
	});
      });
      ZuCheck(completed);
    }
    bool exchanged = state.business.timedwait(Zm::now(5)) == 0;
    ZuCheck(exchanged); if (!exchanged) break;
    if (established) ZuCheck(state.readyB.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.oldClosed.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.logical.load_() == 1 && state.accepted.load_() == 2 &&
      state.physicalOpen.load_() == 2 && !state.physicalClosed.load_() &&
      !state.serverStops.load_() && state.oldDecisions.load_() == unsigned(!established) &&
      state.bReady.load_() >= 1 && state.bStarted.load_() == 1 &&
      state.bLogon == snapshot.tx.loaded);
    // The cleanup Rx fence drains this callback while state is still alive.
    mx.rxRun([&state] { // @z{suppress: escaping_callback_borrow}
      auto close = ZuMv(state.oldClose); if (close) close();
    });
    ZuCheck(state.physicalOne.timedwait(Zm::now(5)) == 0);
    ZuCheck(!state.serverStops.load_());
    if (established) {
      WorkState local, hub;
      auto sample = [&server, &state, &local, &hub] {
	ZmBlock<>{}([&server, &state, &local, &hub](auto wake) {
	  server.rxRun([&server, link = state.serverLink, &local, &hub,
	      wake = ZuMv(wake)]() mutable {
	    local = link->workState(); hub = server.fixWorkRx().state_(); wake();
	  });
	});
      };
      sample();
      ZuCheck(local.count == 1 && local.bytes && hub.count == 1 && hub.bytes == local.bytes &&
	state.loadPublished.load_() == 1);
      completeWork(server, state.serverLink);
      ZuCheck(state.business.timedwait(Zm::now(5)) == 0);
      sample();
      ZuCheck(!local.count && !local.bytes && !hub.count && !hub.bytes &&
	state.workReplied.load_() == 1);
    } else {
      client.rxRun([b] { b->business("after"); });
      ZuCheck(state.business.timedwait(Zm::now(5)) == 0);
    }
    ZuCheck(state.received.load_() == 2 && state.served.load_() == 2);
    b->logout();
    exchangedAll = true;
  } while (false);
  // Release held callbacks on their native owner even after an earlier failure.
  ZmBlock<>{}([&mx, &state](auto wake) {
    mx.rxRun([&state, wake = ZuMv(wake)]() mutable {
      state.holdOld = false;
      auto close = ZuMv(state.oldClose); if (close) close();
      wake();
    });
  });
  if (!exchangedAll) {
    if (attemptedA) a->disconnect(); if (attemptedB) b->disconnect();
  }
  // Logical callbacks retire before either hub finalizes its owner queues.
  // Never destroy an active fixture owner to conceal a failed protocol/drain.
  bool drained = true, stoppedA = true, stoppedB = true, stoppedServer = true;
  if (attemptedA) {
    stoppedA = state.stoppedA.timedwait(Zm::now(5)) == 0;
    ZuCheck(stoppedA); drained &= stoppedA;
  }
  if (attemptedB) {
    stoppedB = state.stoppedB.timedwait(Zm::now(5)) == 0;
    ZuCheck(stoppedB); drained &= stoppedB;
  }
  if (state.accepted.load_()) {
    stoppedServer = state.stoppedServer.timedwait(Zm::now(5)) == 0;
    ZuCheck(stoppedServer); drained &= stoppedServer;
  }
  if (!drained) {
    log_("Bail out! replacement owner did not drain mode=", mode,
      " established=", established, " exchangedAll=", exchangedAll,
      " attemptedA=", attemptedA, " attemptedB=", attemptedB,
      " stoppedA=", stoppedA, " stoppedB=", stoppedB, " stoppedServer=", stoppedServer,
      " accepted=", state.accepted.load_(), " physicalOpen=", state.physicalOpen.load_(),
      " physicalClosed=", state.physicalClosed.load_(),
      " serverStops=", state.serverStops.load_(), " errors=", state.errors.load_(),
      " served=", state.served.load_(),
      " received=", state.received.load_(), " loadPublished=", state.loadPublished.load_(),
      " workReplied=", state.workReplied.load_());
    abort();
  }
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop();
  state.serverLink = nullptr; a = b = nullptr;
  ZuCheck(exchangedAll && !state.errors.load_() && !state.admit && !state.oldClose);
  ZuCheck(state.serverStops.load_() == 1 && state.physicalClosed.load_() == 2 &&
    state.bReady.load_() >= 1 && state.bStarted.load_() == 1 &&
    state.received.load_() == 2 && state.served.load_() == 2);
}

// A/SIDE/B/C is the fixture's application routing order. A retains accepted
// work and an outstanding Tx association while SIDE exchanges across both swaps.
static void nativeChain(unsigned mode)
{
  ZuTestScope(nativeChain);
  OwnState state{mode, true, false, false, true}, side{mode, false, false, false,
    false, true};
  OwnServer server{&state}; server.side = &side;
  OwnClient client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(6)
      .thread(1, [](auto &t) { t.isolated(1); }).thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); }).thread(4, [](auto &t) { t.isolated(1); })
      .thread(5, [](auto &t) { t.isolated(1); }).thread(6, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  bool si = server.init(srvParams(&mx)), ci = client.init(cliParams(&mx, "5", "6"));
  ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start(); ZuCheck(ss && cs);
  ZmRef<OwnCliLink> a, b, c, other;
  bool triedA = false, triedB = false, triedC = false, triedSide = false, exchanged = false;
  auto connect = [&state](OwnCliLink *link) {
    ZfixTest::connect(link, state.port);
  };
  auto checkpoint = [&client](OwnCliLink *link, Progress &snapshot, bool restore) {
    return ZmBlock<bool>{}([&client, link, &snapshot, restore](auto wake) {
      client.rxRun([&client, link, &snapshot, restore, wake = ZuMv(wake)]() mutable {
	bool ok = true;
	if (restore) ok = link->restoreRx(snapshot.epoch, snapshot.rx);
	else {
	  snapshot.epoch = link->session_().epoch_(); snapshot.rx = link->rxProgress();
	}
	client.txRun([link, &snapshot, restore, ok, wake = ZuMv(wake)]() mutable {
	  if (restore) ok = link->restoreTx(snapshot.epoch, snapshot.tx) && ok;
	  else snapshot.tx = link->txProgress();
	  wake(ok);
	});
      });
    });
  };
  auto physical = [&state](unsigned count) {
    auto deadline = Zm::now(5);
    while (state.physicalClosed.load_() < count)
      if (state.physicalAny.timedwait(deadline)) return false;
    return state.physicalClosed.load_() == count;
  };
  if (ss && cs) do {
    server.listen();
    bool listening = state.listening.timedwait(Zm::now(5)) == 0 && state.port;
    ZuCheck(listening); if (!listening) break;
    a = new OwnCliLink{&client, true};
    b = new OwnCliLink{&client, false, &state, ZuID{"ownB"}, true};
    c = new OwnCliLink{&client, false, &state, ZuID{"ownC"}};
    other = new OwnCliLink{&client, false, &side, ZuID{"ownSide"}};
    triedA = true; connect(a.ptr());
    bool pending = state.workReady.timedwait(Zm::now(5)) == 0 &&
      state.loadStarted.timedwait(Zm::now(5)) == 0;
    ZuCheck(pending); if (!pending) break;
    ZuCheck(state.aReady.load_() == 1 && state.loadContext.connection == 1 &&
      state.loadContext.epoch == 1 && state.loadContext.seqNo == 2);
    client.txRun([a, &state] {
      auto output = writer(*a); output << "8=F";
      if (!output.flush()) ZfixTest_FAIL(state);
    });
    bool prefix = state.prefix.timedwait(Zm::now(5)) == 0;
    ZuCheck(prefix); if (!prefix) break;
    Progress snapshot;
    bool saved = checkpoint(a.ptr(), snapshot, false);
    ZuCheck(saved && snapshot.epoch == 1 && snapshot.tx.loaded == 4 &&
      snapshot.tx.sent == 4 && snapshot.rx.processed == 2);
    if (!saved) break;
    triedSide = true; connect(other.ptr());
    bool sideReady = side.readyB.timedwait(Zm::now(5)) == 0;
    ZuCheck(sideReady); if (!sideReady) break;
    bool restored = checkpoint(b.ptr(), snapshot, true);
    ZuCheck(restored); if (!restored) break;
    triedB = true; connect(b.ptr());
    bool boundB = state.bound.timedwait(Zm::now(5)) == 0;
    ZuCheck(boundB); if (!boundB) break;
    client.rxRun([other] { other->business("before"); });
    bool sideBefore = side.business.timedwait(Zm::now(5)) == 0;
    ZuCheck(sideBefore); if (!sideBefore) break;
    ZuCheck(state.authenticated.timedwait(Zm::now(5)) == 0);
    bool logonB = state.clientLogon.timedwait(Zm::now(5)) == 0;
    ZuCheck(logonB); if (!logonB) break;
    Progress successor;
    bool savedB = checkpoint(b.ptr(), successor, false);
    ZuCheck(savedB && successor.epoch == 1 && successor.tx.loaded == 5 &&
      successor.tx.sent == 5 && successor.rx.processed == 2 && state.bLogon == 4);
    if (!savedB) break;
    restored = checkpoint(c.ptr(), successor, true);
    ZuCheck(restored); if (!restored) break;
    triedC = true; connect(c.ptr());
    bool boundC = state.bound.timedwait(Zm::now(5)) == 0;
    ZuCheck(boundC); if (!boundC) break;
    client.rxRun([other] { other->business("after"); });
    bool sideAfter = side.business.timedwait(Zm::now(5)) == 0;
    ZuCheck(sideAfter); if (!sideAfter) break;
    ZuCheck(state.authenticated.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.clientLogon.timedwait(Zm::now(5)) == 0);
    ZuCheck(!state.bStarted.load_() && !state.loadPublished.load_() &&
      !state.workReplied.load_() && side.received.load_() == 2 && side.served.load_() == 2);
    bool completed = ZmBlock<bool>{}([&server, link = state.serverLink](auto wake) {
      server.txRun([link, wake = ZuMv(wake)]() mutable {
	auto ticket = link->pendingLoad; link->pendingLoad = 0;
	if (ticket) link->loaded(ticket, true);
	wake(bool(ticket));
      });
    });
    ZuCheck(completed);
    bool received = state.business.timedwait(Zm::now(5)) == 0;
    ZuCheck(received); if (!received) break;
    ZuCheck(state.readyB.timedwait(Zm::now(5)) == 0);
    ZuCheck(state.oldClosed.timedwait(Zm::now(5)) == 0);
    ZuCheck(physical(1)); // B retired, while A's physical callback remains held.
    ZuCheck(state.logical.load_() == 1 && side.logical.load_() == 1 &&
      state.accepted.load_() == 4 && state.physicalOpen.load_() == 4 &&
      !state.serverStops.load_() && !side.serverStops.load_() &&
      state.bStarted.load_() == 1 && state.bLogon == 5);
    WorkState local, hub;
    auto sample = [&server, &state, &local, &hub] {
      ZmBlock<>{}([&server, &state, &local, &hub](auto wake) {
	server.rxRun([&server, link = state.serverLink, &local, &hub,
	    wake = ZuMv(wake)]() mutable {
	  local = link->workState(); hub = server.fixWorkRx().state_(); wake();
	});
      });
    };
    sample();
    ZuCheck(local.count == 1 && local.bytes && hub.count == 1 && hub.bytes == local.bytes &&
      state.loadPublished.load_() == 1);
    // The cleanup Rx fence drains this callback while state is still alive.
    mx.rxRun([&state] { // @z{suppress: escaping_callback_borrow}
      auto close = ZuMv(state.oldClose); if (close) close();
    });
    ZuCheck(physical(2));
    ZuCheck(!state.serverStops.load_() && !side.serverStops.load_());
    completeWork(server, state.serverLink);
    ZuCheck(state.business.timedwait(Zm::now(5)) == 0);
    sample();
    ZuCheck(!local.count && !local.bytes && !hub.count && !hub.bytes &&
      state.workReplied.load_() == 1 && state.received.load_() == 2 &&
      state.served.load_() == 2);
    c->logout(); other->logout(); exchanged = true;
  } while (false);
  ZmBlock<>{}([&mx, &state](auto wake) {
    mx.rxRun([&state, wake = ZuMv(wake)]() mutable {
      state.holdOld = false;
      auto close = ZuMv(state.oldClose); if (close) close();
      wake();
    });
  });
  if (!exchanged) {
    if (triedA) a->disconnect(); if (triedB) b->disconnect();
    if (triedC) c->disconnect(); if (triedSide) other->disconnect();
  }
  bool drained = true;
  auto stop = [&drained](bool attempted, ZmSemaphore &done) {
    if (!attempted) return;
    bool stopped = done.timedwait(Zm::now(5)) == 0;
    ZuCheck(stopped); drained &= stopped;
  };
  stop(triedA, state.stoppedA); stop(triedB, state.stoppedMiddle);
  stop(triedC, state.stoppedB); stop(triedSide, side.stoppedB);
  stop(bool(state.logical.load_()), state.stoppedServer);
  stop(bool(side.logical.load_()), side.stoppedServer);
  if (!drained) {
    log_("Bail out! replacement chain owner did not drain mode=", mode);
    abort();
  }
  bool cstop = client.stop(), sstop = server.stop(); ZuCheck(cstop && sstop);
  client.final(); server.final(); mx.stop();
  state.serverLink = side.serverLink = nullptr; a = b = c = other = nullptr;
  ZuCheck(exchanged && !state.errors.load_() && !side.errors.load_() &&
    !state.admit && !side.admit && !state.oldClose);
  ZuCheck(state.serverStops.load_() == 1 && side.serverStops.load_() == 1 &&
    state.physicalClosed.load_() == 4 && state.bStarted.load_() == 1 &&
    side.bStarted.load_() == 1 && state.received.load_() == 2 &&
    state.served.load_() == 2 && side.received.load_() == 2 && side.served.load_() == 2);
}

#include "session_preauth_test.hh"

int main(int argc, char **argv) {
  parse(argc, argv);
  ZiLog::init("ZfixSessionIOTest"); ZiLog::level(0); ZiLog::start();
  ZuTestMain();
  ZuTestCall(gapTimerDrain);
  ZuTestCall(loopback, Transport::FIX4, false, 0, Scenario::Normal, false, true, false, 0, true);
  ZuTestCall(loopback, Transport::FIX44A, false, 0,
    Scenario::Normal, false, true, false, 0, true);
  ZuTestCall(loopback, Transport::FIXT11, false, 0,
    Scenario::Normal, false, true, false, 0, true);
  ZuTestCall(loopback, Transport::FIX4, false, 0, Scenario::Normal, false, false, false, 1);
  ZuTestCall(loopback, Transport::FIX44A, false, 0, Scenario::Normal, false, false, false, 1);
  ZuTestCall(loopback, Transport::FIXT11, false, 0, Scenario::Normal, false, false, false, 1);
  ZuTestCall(loopback, Transport::FIX4, false, 0, Scenario::Normal, false, true, false, 2);
  ZuTestCall(loopback, Transport::FIX44A, false, 0, Scenario::Normal, false, true, false, 2);
  ZuTestCall(loopback, Transport::FIXT11, false, 0, Scenario::Normal, false, true, false, 2);
  ZuTestCall(loopback, Transport::FIX4, false, 0, Scenario::Normal, false, true, false, 3);
  ZuTestCall(loopback, Transport::FIX44A, false, 0, Scenario::Normal, false, true, false, 3);
  ZuTestCall(loopback, Transport::FIXT11, false, 0, Scenario::Normal, false, true, false, 3);
  ZuTestCall(loopback, Transport::FIX4);
  ZuTestCall(loopback, Transport::FIX4, false, 0,
    Scenario::Normal, false, false, false, 0, false, true);
  ZuTestCall(loopback, Transport::FIX4, false, 0, Scenario::Normal, false, false, true);
  ZuTestCall(loopback, Transport::FIX44A, false, 0, Scenario::Normal, false, false, true);
  ZuTestCall(loopback, Transport::FIXT11, false, 0, Scenario::Normal, false, false, true);
  ZuTestCall(loopback, Transport::FIX4, false, 0, Scenario::Normal, false, true);
  ZuTestCall(loopback, Transport::FIX44A, false, 30, Scenario::Normal, true);
  ZuTestCall(loopback, Transport::FIX44A);
  ZuTestCall(loopback, Transport::FIXT11);
  ZuTestCall(loopback, Transport::FIX44A, true);
  ZuTestCall(loopback, Transport::FIX4, false, 1);
  ZuTestCall(loopback, Transport::FIX4, false, 30, Scenario::Refused);
  ZuTestCall(loopback, Transport::FIX44A, true, 30, Scenario::PendingClose);
  ZuTestCall(loopback, Transport::FIX4, false, 30, Scenario::LoadClose);
  ZuTestCall(loopback, Transport::FIX4, false, 30, Scenario::PrepareRefused);
  ZuTestCall(routeMatrix, Transport::FIX4);
  ZuTestCall(routeMatrix, Transport::FIX44A);
  ZuTestCall(routeMatrix, Transport::FIXT11);
  ZuTestCall(setupCleanup, Transport::FIX4);
  ZuTestCall(setupCleanup, Transport::FIX44A);
  ZuTestCall(setupCleanup, Transport::FIXT11);
  ZuTestCall(reloadBudget, false);
  ZuTestCall(reloadBudget, true);
  ZuTestCall(adminBudget, 0);
  ZuTestCall(adminBudget, 1);
  ZuTestCall(adminBudget, 2);
  ZuTestCall(adminBudget, 3);
  ZuTestCall(adminBudget, 4);
  ZuTestCall(adminBudget, 5);
  ZuTestCall(adminBudget, 6);
  ZuTestCall(adminBudget, 7);
  ZuTestCall(adminBudget, 8);
  ZuTestCall(readAheadOverload);
  ZuTestCall(listenerCleanup);
  ZuTestCall(startupCleanup, Transport::FIX4);
  ZuTestCall(startupCleanup, Transport::FIX44A);
  ZuTestCall(startupCleanup, Transport::FIXT11);
  ZuTestCall(nativeReplacement, Transport::FIX4);
  ZuTestCall(nativeReplacement, Transport::FIX44A);
  ZuTestCall(nativeReplacement, Transport::FIXT11);
  ZuTestCall(nativeReplacement, Transport::FIX4, true);
  ZuTestCall(nativeReplacement, Transport::FIX44A, true);
  ZuTestCall(nativeReplacement, Transport::FIXT11, true);
  ZuTestCall(nativeChain, Transport::FIX4);
  ZuTestCall(nativeChain, Transport::FIX44A);
  ZuTestCall(nativeChain, Transport::FIXT11);
#if defined(__linux__) && defined(Zfix_TEST_TLS)
  ZuTestCall(nativePreauth, Transport::FIX4, false);
  ZuTestCall(nativePreauth, Transport::FIX44A, false);
  ZuTestCall(nativePreauth, Transport::FIXT11, false);
  ZuTestCall(nativePreauth, Transport::FIX4, true);
  ZuTestCall(nativePreauth, Transport::FIX44A, true);
  ZuTestCall(nativePreauth, Transport::FIXT11, true);
#endif
#ifdef __linux__
  ZuTestCall(nativeStopBeforeBind, Transport::FIX4);
  ZuTestCall(nativeStopBeforeBind, Transport::FIX44A);
  ZuTestCall(nativeStopBeforeBind, Transport::FIXT11);
#endif
  ZiLog::stop();
  return 0;
}

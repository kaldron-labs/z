//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed under the MIT license (see LICENSE for details)

#ifndef fixp_initiator_HH
#define fixp_initiator_HH

#include <string.h>

namespace FIXPIOTest {

struct InitiatorState {
  const bool		mixed = false;
  Lane			lane;
  ZmSemaphore		listening, liveOrders, completed, served, replayDone, historyMissing;
  ZmAtomic<unsigned>	live{0}, local{0}, archived{0}, replayed{0}, replayLocal{0};
  ZmAtomic<unsigned>	orders{0}, retries{0}, stale{0};
  FIXP::RetransmitRequest nextRequest;
  unsigned		port = 0;
};

struct ReplayPeer : Native::Server<ReplayPeer> {
  struct Link;
  InitiatorState	&state;
  ZmRef<Link>		link;

  explicit ReplayPeer(InitiatorState &state_) : state{state_} { }
  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 1; }
  void listening(const ZiListenInfo &info) { state.port = info.port; state.listening.post(); }
  void listenFailed(bool) { ++state.lane.errors; state.listening.post(); }
  ZiConnection *accepted(const ZiCxnInfo &);
};

struct ReplayPeer::Link : Native::SrvLink<ReplayPeer, Link> {
  using Base = Native::SrvLink<ReplayPeer, Link>;
  using Inputs = ZfixSBE::MTList<Request, FIXP::Entry<FIXP::Negotiate>,
    FIXP::Entry<FIXP::Establish>, FIXP::Entry<FIXP::Sequence>,
    FIXP::Entry<FIXP::RetransmitRequest>, FIXP::Entry<FIXP::Retransmission>,
    FIXP::Entry<FIXP::RetransmitReject>>;
  enum { HistoryStamp = 801, MissingStamp = 802 };

  const FIXP::SessionID	id = sessionID(4);
  Zfix::SBERxFramer<Framing> framer;
  uint64_t		negotiated = 0, live = 0, replay = 0;
  bool			established = false, batch = false;

  explicit Link(ReplayPeer *app) : Base{app} { }
  void connected(Native::Connected) { }
  void disconnected(bool) {
    established = false;
    framer.reset_();
    app()->state.lane.closed.post();
  }

  template <typename M> bool sendControl(const M &msg) {
    auto packet = txAllocator()->allocBuf();
    return packet && Peer::append<FIXP::Entry<M>>(packet, msg) && send(ZuMv(packet));
  }

  int process(Native::RxStream &stream) {
    ZmRef<ZiIOBuf> frame;
    ZfixSBE::FrameInfo info;
    int n = framer.next_(stream, [this] { return txAllocator()->allocBuf(); }, frame, &info);
    if (n <= 0) return n;
    bool accepted = false;
    auto parsed = Framing::dispatch<Inputs>(frame->cspan(), info,
      [this, &accepted]<typename E>(const ZfixSBE::View<E> &view) {
	using Layout = typename ZfixSBE::Handler<E>::Layout;
	using M = E::Object;
	auto value = Layout::construct(view);
	if (value.template is<M>()) accepted = receive(value.template p<M>());
      });
    if (parsed && accepted) return 1;
    auto &state = app()->state;
    ++state.lane.errors;
    state.lane.replay.post();
    state.liveOrders.post();
    state.served.post();
    state.historyMissing.post();
    return -1;
  }

  bool receive(const FIXP::Negotiate &msg) {
    auto flow = app()->state.mixed ? FIXP::Flow::Idempotent : FIXP::Flow::Recoverable;
    if (negotiated || msg.sessionID != id || msg.clientFlow != flow || !msg.timestamp)
      return false;
    negotiated = msg.timestamp;
    return sendControl(FIXP::NegotiationResponse{id, msg.timestamp, FIXP::Flow::Recoverable});
  }

  bool receive(const FIXP::Establish &msg) {
    if (!negotiated || established || msg.sessionID != id || msg.timestamp <= negotiated)
      return false;
    negotiated = msg.timestamp;
    established = true;
    uint64_t nextReport = app()->state.mixed && live == 22 ? 74 : 1;
    return sendControl(FIXP::EstablishmentAck{id, msg.timestamp, 10000, nextReport});
  }

  bool receive(const FIXP::Sequence &msg) {
    if (!established) return false;
    if (batch) {
      auto &state = app()->state;
      if (replay || msg.nextSeqNo != 4 || state.replayed.load_() != 2) return false;
      batch = false;
      state.served.post();
    } else if (msg.nextSeqNo != (live ? live : 1)) {
      return false;
    }
    live = msg.nextSeqNo;
    return true;
  }

  bool receive(const Message &msg) {
    if (!established || msg.bytes.length() != 1) return false;
    auto &state = app()->state;
    if (state.mixed) {
      if (!live || live > 22 || msg.bytes[0] != (live == 22 ? 20 : live)) return false;
      if (live != 20) ++state.orders;
      if (live == 22) ++state.retries;
      if (live == 21 || live == 22) state.liveOrders.post();
      ++live;
      return true;
    }
    if (batch) {
      if (!replay || msg.bytes[0] != replay + 19) return false;
      if (state.replayed.xchAdd(1) + 1 == 2) replay = 0;
      else ++replay;
    } else {
      if (live < 1 || live > 3 || msg.bytes[0] != live + 19) return false;
      ++live;
      if (state.live.xchAdd(1) + 1 == 3) state.liveOrders.post();
    }
    return true;
  }

  bool receive(const FIXP::RetransmitRequest &msg) {
    auto &state = app()->state;
    auto &lane = state.lane;
    auto n = lane.requests.xchAdd(1);
    if (!established || msg.sessionID != id || !msg.timestamp) return false;
    if (n < 2) lane.request[n] = msg;
    else if (n == 2 && state.mixed) state.nextRequest = msg;
    else return false;
    lane.replay.post();
    return true;
  }

  bool receive(const FIXP::Retransmission &msg) {
    if (!established || batch || msg.sessionID != id || msg.requestTimestamp != HistoryStamp ||
        msg.nextSeqNo != 2 || msg.count != 2) return false;
    batch = true;
    replay = msg.nextSeqNo;
    return true;
  }

  bool receive(const FIXP::RetransmitReject &msg) {
    if (!established || msg.sessionID != id || msg.requestTimestamp != MissingStamp ||
        msg.code != FIXP::RetransmitRejectCode::OutOfRange ||
        msg.reason != "replay history unavailable") return false;
    app()->state.historyMissing.post();
    return true;
  }
};

ZiConnection *ReplayPeer::accepted(const ZiCxnInfo &info)
{
  return new Link::Cxn{this, info, link.ptr()};
}

struct RecoveringClient : FIXP::Client<RecoveringClient, Messages, Native> {
  struct Link;
  InitiatorState	&state;

  static Zfix::HubLimits limits() {
    Zfix::HubLimits value;
    value.link.tx.queuedOutputBytes = 0;
    return value;
  }

  explicit RecoveringClient(InitiatorState &state_) :
    FIXP::Client<RecoveringClient, Messages, Native>{limits()}, state{state_} { }
};

struct RecoveringClient::Link : RecoveringClient::LinkBase<Link> {
  using Base = RecoveringClient::LinkBase<Link>;

  FIXPRequestContext	paused;
  ZmRef<ZiIOBuf>	oldCompletion;
  uint64_t		oldBinding = 0;
  uint64_t		firstBinding = 0;
  uint64_t		last = 0;
  uint8_t		history[2][64]{};
  unsigned		length[2]{};

  static FIXP::SessionConfig config(bool mixed) {
    FIXP::SessionConfig value;
    value.sessionID = FIXPIOTest::sessionID(4);
    value.localFlow = mixed ? FIXP::Flow::Idempotent : FIXP::Flow::Recoverable;
    value.keepaliveInterval = 10000;
    return value;
  }

  explicit Link(RecoveringClient *app) : Base{app, config(app->state.mixed)} { }

  void fixEventRx(const FIXP::Action &action) {
    if (action.event != FIXP::Event::Established) return;
    auto &lane = app()->state.lane;
    if (!firstBinding) firstBinding = action.generation;
    lane.binding.store_(action.generation);
    lane.ready.post();
  }

  void fixStoppedRx(uint64_t, bool) { app()->state.lane.stopped.post(); }

  bool fixAdmitRx(const FIXPRequestContext &context) {
    if (context.seqNo() != 72) return true;
    auto &lane = app()->state.lane;
    if (!paused) {
      paused = context;
      lane.paused.post();
    }
    return bool(lane.permit.load_());
  }

  Error fixReceiveRx(Request *, const Message &message, const FIXPRequestContext &context) {
    auto &state = app()->state;
    auto &lane = state.lane;
    uint64_t seq = context.seqNo();
    if (seq != last + 1 || message.bytes.length() != 1 || message.bytes[0] != seq ||
        context.context().fromInitiator || context.context().sessionID != sessionID() ||
        context.context().retransmitted != (seq == 71 || seq == 72) ||
        (seq == 72 && (!paused || paused.bytes().data() != context.bytes().data() ||
          paused.context().binding != context.context().binding)))
      ++lane.errors;
    if (state.mixed && ((seq == 73 && context.context().binding != firstBinding) ||
        (seq == 72 && context.context().binding == firstBinding))) ++lane.errors;
    if (seq == 72) paused = {};
    last = seq;
    ++lane.received;
    if (seq == 70 || seq == 71 || seq == 73 || seq == 75) lane.delivered.post();
    return {};
  }

  void fixNotAppliedRx(const FIXP::NotApplied &notice, const FIXPRequestContext &context) {
    auto &state = app()->state;
    auto &lane = state.lane;
    if (!state.mixed || notice.fromSeqNo != 20 || notice.count != 1 || last != 73 ||
        context.seqNo() != 74 || context.context().binding != lane.binding.load_() ||
        lane.notices.xchAdd(1)) {
      ++lane.errors;
      return;
    }
    last = context.seqNo();
    const uint8_t marker = 20;
    Error error;
    if (!send<Request>(Message{{&marker, 1}}, 0, error)) ++lane.errors;
  }

  void fixArchiveTx(const FIXP::SessionID &id, uint64_t seq, ZuBSpan bytes) {
    auto &state = app()->state;
    if (id != sessionID() || seq < 1 || seq > 3 || bytes.length() > sizeof(history[0])) {
      ++state.lane.errors;
      return;
    }
    ++state.archived;
    // The first order exercises an unavailable history entry.
    if (seq == 1) return;
    auto i = unsigned(seq - 2);
    memcpy(history[i], bytes.data(), bytes.length());
    length[i] = unsigned(bytes.length());
  }

  ZmRef<ZiIOBuf> fixHistoryTx(const FIXP::SessionID &id, uint64_t seq) {
    if (id != sessionID() || seq < 2 || seq > 3) return {};
    auto i = unsigned(seq - 2);
    if (!length[i]) return {};
    auto out = app()->fixFrameAllocator()->allocBuf(this);
    if (!out || !out->append(history[i], length[i])) return {};
    return out;
  }

  void fixCompleteTx(ZmRef<ZiIOBuf>, Zfix::TxContext context, bool ok) {
    auto &state = app()->state;
    if (!ok) { ++state.lane.errors; return; }
    if (context.replay) {
      ++state.replayLocal;
    } else if (context.seqNo) {
      auto completed = state.local.xchAdd(1) + 1;
      if (state.mixed ? completed == 21 || completed == 22 : completed == 3)
        state.completed.post();
    } else if (state.replayLocal.load_() == 2) {
      state.replayDone.post();
    }
  }

  void sent(ZmRef<ZiIOBuf> record, bool ok) {
    if (ok && app()->state.mixed) {
      auto binding = app()->state.lane.binding.load_();
      if (binding) app()->txRun([owner = ZmRef{this}, record, binding] {
        if (owner->oldBinding) return;
        owner->oldBinding = binding;
        owner->oldCompletion = record;
      });
    }
    Base::sent(ZuMv(record), ok);
  }

  void staleCompletion(uint64_t binding) {
    auto &state = app()->state;
    if (!oldCompletion || oldBinding == binding) { ++state.lane.errors; return; }
    ++state.stale;
    transportSent(ZuMv(oldCompletion), false);
  }
};

template <bool Mixed> static void initiator()
{
  ZuTestScopeRT(initiator);
  InitiatorState state{.mixed = Mixed};
  RecoveringClient client{state};
  ReplayPeer server{state};
  ZfixTest::TransportFixture transport{transportParams()};
  ZuCheckRT(transport.init(), return);
  auto &mx = transport.mx();
  Native::ServerParams sp{&mx, "3", "4"};
  Native::ClientParams cp{&mx, "3", "4"};
#ifdef Zfix_TEST_TLS
  auto cert = getenv("Zfix_TEST_CERT"), key = getenv("Zfix_TEST_KEY");
  ZuCheckRT(cert && key, return);
  sp.certPath(cert).keyPath(key).pendingAccepts(1);
  cp.caPath(cert);
#endif
  sp.rxAllocator(ReplayPeer::Link::rxAllocator(&mx));
  sp.txAllocator(ReplayPeer::Link::txAllocator(&mx));
  cp.rxAllocator(RecoveringClient::Link::rxAllocator(&mx));
  cp.txAllocator(RecoveringClient::Link::txAllocator(&mx));
  ZuCheckRT(server.init(ZuMv(sp)) && client.init(ZuMv(cp)) && mx.start(), return);
  auto &lane = state.lane;
  ZmRef<RecoveringClient::Link> link;
  ZuGuard clean{[&client, &server, &link, &lane, &mx] {
    if (link) {
      link->disconnect();
      wait(lane.stopped);
    }
    client.stop();
    server.stop();
    link = nullptr;
    server.link = nullptr;
    client.final();
    server.final();
    mx.stop();
  }};
  ZuCheckRT(server.start() && client.start(), return);
  server.link = new ReplayPeer::Link{&server};
  link = new RecoveringClient::Link{&client};
  server.listen();
  ZuCheckRT(wait(state.listening) && state.port, return);
  ZfixTest::connect(link.ptr(), state.port);
  ZuCheckRT(wait(lane.ready) && lane.binding.load_() && !lane.errors.load_(), return);

  auto &peer = *server.link;
  ZuCheckRT(Peer::rangeTo(peer, 1, 70) && wait(lane.delivered) &&
    lane.received.load_() == 70, return);
  ZuCheckRT(Peer::rangeTo(peer, 73, 73) && wait(lane.replay) && !lane.errors.load_(), return);
  const auto &first = lane.request[0];
  ZuCheckRT(first.fromSeqNo == 71 && first.count == 2 &&
    Peer::partialTo(peer, peer.id, first, 71, 74) &&
    wait(lane.delivered) && wait(lane.replay) && !lane.errors.load_(), return);
  const auto &second = lane.request[1];
  ZuCheckRT(second.fromSeqNo == 72 && second.count == 1 && second.timestamp != first.timestamp,
    return);

  if constexpr (Mixed) {
    client.rxRun([link, &lane] {
      for (uint8_t marker = 1; marker <= 21; ++marker) {
        Error error;
        if (!link->send<Request>(Message{{&marker, 1}}, 0, error)) ++lane.errors;
      }
    });
    ZuCheckRT(wait(state.liveOrders) && wait(state.completed) && state.orders.load_() == 20 &&
      state.local.load_() == 21 && lane.received.load_() == 71 && !lane.errors.load_(), return);
    auto old = lane.binding.load_();
    link->disconnect();
    ZuCheckRT(wait(lane.closed) && wait(lane.stopped), return);
    ZfixTest::connect(link.ptr(), state.port);
    ZuCheckRT(wait(lane.ready) && lane.binding.load_() != old && wait(lane.replay) &&
      lane.received.load_() == 71 && !lane.errors.load_(), return);
    auto generation = lane.binding.load_();
    const auto &fresh = state.nextRequest;
    ZuCheckRT(fresh.fromSeqNo == 72 && fresh.count == 1 && fresh.timestamp != second.timestamp,
      return);
    (void)ZmBlock<bool>{}([&client, link, generation](auto wake) {
      client.txRun([&client, link, generation, wake = ZuMv(wake)]() mutable {
        link->staleCompletion(generation);
        client.txRun([wake = ZuMv(wake)]() mutable { wake(true); });
      });
    });
    ZuCheckRT(Peer::partialTo(peer, peer.id, fresh, 72, 74) &&
      wait(lane.paused) && lane.received.load_() == 71, return);
    lane.permit.store_(1);
    link->resumeFIXP(generation);
    ZuCheckRT(wait(lane.delivered) && lane.received.load_() == 73 &&
      !state.retries.load_() && !lane.notices.load_() && !lane.errors.load_(), return);
    ZuCheckRT(Peer::notifyAndReport(peer) && wait(lane.delivered) && wait(state.liveOrders) &&
      wait(state.completed) && lane.received.load_() == 74 && state.retries.load_() == 1 &&
      state.orders.load_() == 21 && state.local.load_() == 22 && state.stale.load_() == 1 &&
      lane.notices.load_() == 1 && lane.requests.load_() == 3 && !lane.errors.load_());
    return;
  }

  ZuCheckRT(Peer::partialTo(peer, peer.id, second, 72, 74) &&
    wait(lane.paused) && lane.received.load_() == 71, return);
  lane.permit.store_(1);
  link->resumeFIXP(lane.binding.load_());
  ZuCheckRT(wait(lane.delivered) && lane.received.load_() == 73 && !lane.errors.load_(), return);

  client.rxRun([link, &lane] {
    for (uint8_t marker = 20; marker <= 22; ++marker) {
      Error error;
      if (!link->send<Request>(Message{{&marker, 1}}, 0, error)) ++lane.errors;
    }
  });
  ZuCheckRT(wait(state.liveOrders) && wait(state.completed) && state.live.load_() == 3 &&
    state.local.load_() == 3 && state.archived.load_() == 3 && !lane.errors.load_(), return);
  using Raw = ReplayPeer::Link;
  ZuCheckRT(peer.sendControl(FIXP::RetransmitRequest{peer.id, Raw::HistoryStamp, 2, 2}) &&
    wait(state.served) && wait(state.replayDone) && state.replayed.load_() == 2 &&
    state.replayLocal.load_() == 2 && state.local.load_() == 3 && !lane.errors.load_(), return);
  (void)ZmBlock<bool>{}([&client](auto wake) {
    client.rxRun([wake = ZuMv(wake)]() mutable { wake(true); });
  });
  ZuCheckRT(peer.sendControl(FIXP::RetransmitRequest{peer.id, Raw::MissingStamp, 1, 1}) &&
    wait(state.historyMissing) && !lane.errors.load_());
}

} // FIXPIOTest

#endif /* fixp_initiator_HH */

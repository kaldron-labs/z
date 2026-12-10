//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include "test_failure.hh"

#include <zof/ZuTestUtil.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZiLog.hh>
#include <zof/ZfixFIXPLink.hh>

#include "transport_fixture.hh"

namespace FIXPIOTest {

using namespace ZuTestUtil;
using namespace ZuFieldProp;
namespace FIXP = Zfix::FIXP;
using Framing = FIXP::SOFH;
#ifdef ZFIX_TEST_TLS
using Native = Zfix::TLS;
#else
using Native = Zfix::TCP;
#endif
using Zfix::FIXPRequestContext;
using Zfix::Fmt::Error;

enum { Active, Unknown, Denied, Replay, Skip, Unavailable, Mixed };

struct Message {
  ZuBSpan	bytes;
};
ZfStruct(, (Message, SBE), (bytes, (SBE::VarData<uint8_t>), Bytes));
using Request = ZfixSBE::MT<Message, 71, 1>;
using Response = ZfixSBE::MT<Message, 71, 2>;
using Messages = ZfixSBE::MTList<Request, Response>;
using PeerMessages = ZfixSBE::MTList<Response, FIXP::Entry<FIXP::NegotiationResponse>,
  FIXP::Entry<FIXP::NegotiationReject>, FIXP::Entry<FIXP::EstablishmentAck>,
  FIXP::Entry<FIXP::EstablishmentReject>, FIXP::Entry<FIXP::Sequence>,
  FIXP::Entry<FIXP::RetransmitRequest>, FIXP::Entry<FIXP::NotApplied>,
  FIXP::Entry<FIXP::Terminate>>;

static FIXP::SessionID sessionID(unsigned lane)
{
  FIXP::SessionID id;
  id.octets[0] = 0xff;
  id.octets[6] = 0x40;
  id.octets[8] = 0x80;
  id.octets[15] = uint8_t(lane + 1);
  return id;
}

struct Lane {
  unsigned		scenario = Active;
  ZmSemaphore		response, closed, ready, replay, paused, delivered, stopped, rejected;
  ZmSemaphore		completed;
  ZmAtomic<unsigned>	received{0}, errors{0}, requests{0}, notices{0}, applied{0}, permit{0};
  ZmAtomic<unsigned>	orders{0}, local{0}, retries{0};
  ZmAtomic<uint64_t>	binding{0};
  FIXP::RetransmitRequest request[3];
  uint8_t		payload[4]{0, 0xff, 0, 'Q'};
};

struct TestState {
  Lane			lane[4];
  ZmSemaphore		listening, stopped;
  unsigned		port = 0;
  ZmAtomic<unsigned>	errors{0}, stoppedCount{0}, coalesced{0};
};

struct ServerLink;
struct Server : FIXP::Server<Server, Messages, Native> {
  using Link = ServerLink;

  TestState		&state;
  ZmRef<ServerLink>	link[3];

  explicit Server(TestState &state_) : state{state_} { }
  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 4; }
  void listening(const ZiListenInfo &info) { state.port = info.port; state.listening.post(); }
  void listenFailed(bool) { ++state.errors; state.listening.post(); }

  ZiConnection *accepted(const ZiCxnInfo &);
  int processPending(ZiConnection *, Native::RxStream &);
  void physicalDisconnected(ZiConnection *);
};

struct ServerLink : Server::LinkBase<ServerLink> {
  using Base = Server::LinkBase<ServerLink>;

  const unsigned	lane;
  Cxn			*pendingNative = nullptr;
  Cxn			*bound = nullptr;
  uint64_t		nativeGeneration = 0;
  FIXPRequestContext	paused;
  uint64_t		lastDelivered = 0;
  uint64_t		firstBinding = 0;

  static FIXP::SessionConfig config(unsigned lane) {
    FIXP::SessionConfig result;
    result.sessionID = FIXPIOTest::sessionID(lane);
    result.keepaliveInterval = 10000;
    result.keepaliveGrace = ZuTime{2};
    result.authenticate = [](unsigned, const FIXP::SessionID &, ZuBSpan credentials) {
      if (credentials == ZuBSpan{reinterpret_cast<const uint8_t *>("deny"), 4})
	return FIXP::CredentialDecision{false, "denied"};
      return FIXP::CredentialDecision{};
    };
    return result;
  }

  ServerLink(Server *app, unsigned lane_) : Base{app, config(lane_)}, lane{lane_} { }

  void fixEventRx(const FIXP::Action &action) {
    auto &state = app()->state.lane[lane];
    if (action.event == FIXP::Event::RecoveryRejected) {
      if (state.scenario != Unavailable ||
          action.code != FIXP::RetransmitRejectCode::OutOfRange ||
          action.reason != "unavailable") ++state.errors;
      state.rejected.post();
    }
    if (action.event != FIXP::Event::Established) return;
    if (!pendingNative || cxn() != pendingNative || bound) ++app()->state.errors;
    bound = cxn();
    nativeGeneration = rxBindingGeneration();
    pendingNative = nullptr;
    if (!firstBinding) firstBinding = action.generation;
    state.binding.store_(action.generation);
  }

  bool fixAdmitRx(const FIXPRequestContext &context) {
    auto &state = app()->state.lane[lane];
    if ((state.scenario != Replay && state.scenario != Mixed) || context.seqNo() != 72)
      return true;
    if (!paused) {
      paused = context;
      state.paused.post();
    } else if (context.seqNo() != paused.seqNo() ||
        context.bytes().data() != paused.bytes().data()) {
      ++state.errors;
    }
    return bool(state.permit.load_());
  }

  Error fixReceiveRx(Request *, const ZfixSBE::View<Request> &view,
    const FIXPRequestContext &context)
  {
    auto &state = app()->state.lane[lane];
    unsigned n = state.received.xchAdd(1);
    auto body = view.get<ZfField(Message, bytes)>();
    if (state.scenario >= Replay) {
      auto seq = context.seqNo();
      auto want = lastDelivered + 1;
      bool wasReplay = (state.scenario == Replay || state.scenario == Mixed) &&
        (seq == 71 || seq == 72);
      if (state.scenario == Skip && want == 20) want = 21;
      if (!body || body.value.length() != 1 || body.value[0] != seq || seq != want ||
          context.context().sessionID != sessionID() || !context.context().fromInitiator ||
          context.context().retransmitted != wasReplay)
        ++state.errors;
      if (seq == 72) {
        if (!paused || context.bytes().data() != paused.bytes().data() ||
            context.context().binding != paused.context().binding) ++state.errors;
        paused = {};
      }
      if (state.scenario == Mixed && ((seq == 73 && context.context().binding != firstBinding) ||
          (seq == 72 && context.context().binding == firstBinding))) ++state.errors;
      lastDelivered = seq;
      if (state.scenario == Skip ? (seq == 19 || seq == 21 || seq == 23) :
          (seq == 70 || seq == 71 || seq == 73 || seq == 74 || seq == 75)) state.delivered.post();
      return {};
    }
    if (!body || body.value != ZuBSpan(state.payload) ||
      context.seqNo() != n + 1 || context.context().sessionID != sessionID() ||
      !bound || bound != cxn() || nativeGeneration != rxBindingGeneration())
      ++state.errors;
    Error error;
    if (!reply<Request, Response>(context, Message{body.value}, 0, error)) ++state.errors;
    return {};
  }

  void fixAppliedRx(const FIXP::Applied &applied, const FIXPRequestContext &context)
  {
    auto &state = app()->state.lane[lane];
    if (state.scenario != Skip || lastDelivered != 21 || context.seqNo() != 22 ||
        applied.fromSeqNo != 1 || applied.count != 1) ++state.errors;
    lastDelivered = context.seqNo();
    ++state.applied;
  }

  void fixNotAppliedRx(const FIXP::NotApplied &notice, const FIXPRequestContext &context) {
    auto &state = app()->state.lane[lane];
    if (state.scenario != Mixed || notice.fromSeqNo != 20 || notice.count != 1 ||
        lastDelivered != 73 || context.seqNo() != 74 ||
        context.context().binding != state.binding.load_() || state.notices.xchAdd(1)) {
      ++state.errors;
      return;
    }
    lastDelivered = context.seqNo();
    const uint8_t marker = 20;
    Error error;
    if (!send<Response>(Message{{&marker, 1}}, 0, error)) ++state.errors;
  }

  void fixCompleteTx(ZmRef<ZiIOBuf>, Zfix::TxContext context, bool ok) {
    auto &state = app()->state.lane[lane];
    if (state.scenario != Mixed || !context.seqNo) return;
    if (!ok || context.replay) { ++state.errors; return; }
    auto completed = state.local.xchAdd(1) + 1;
    if (completed == 21 || completed == 22) state.completed.post();
  }

  Error fixReplyRx(Request *, Response *, const FIXPRequestContext &) { return {}; }

  void fixStoppedRx(uint64_t, bool) {
    bound = nullptr;
    ++app()->state.stoppedCount;
    app()->state.stopped.post();
    app()->state.lane[lane].stopped.post();
  }
};

struct PendingCxn : ZmHeap<PendingCxn>, ServerLink::Cxn {
friend inline ZuStringT<"Zfix.Test.FIXP.TLS.Pending"> ZmHeapID(PendingCxn *);
  using ZmHeap<PendingCxn>::operator new;
  using ZmHeap<PendingCxn>::operator delete;

  FIXP::Pending<ServerLink>	handshake;
  ServerLink			*selected = nullptr;

  PendingCxn(Server *app, const ZiCxnInfo &info) :
    ServerLink::Cxn{app, info}, handshake{app->fixLinkLimits().rx.codec} { }};

ZiConnection *Server::accepted(const ZiCxnInfo &info) { return new PendingCxn{this, info}; }

int Server::processPending(ZiConnection *cxn, Native::RxStream &stream)
{
  auto pending = static_cast<PendingCxn *>(cxn);
  auto selected = pending->selected;
  int result = pending->handshake.process(this, pending, stream,
    [this, pending](const FIXP::SessionID &id) -> ServerLink * {
      for (const auto &candidate : link) {
	if (!candidate || candidate->sessionID() != id) continue;
	pending->selected = candidate.ptr();
	if (!candidate->bound) candidate->pendingNative = pending;
	return candidate.ptr();
      }
      return nullptr;
    });
  // Establish consumed one frame, and the complete decrypted tail is still queued.
  constexpr auto sequenceBytes = Framing::PrefixLength +
    ZfixSBE::Handler<FIXP::Entry<FIXP::Sequence>>::EncodedLength;
  if (!result && selected && !selected->bound && state.lane[selected->lane].scenario == Active) {
    auto sized = Framing::size<Request>(Message{state.lane[selected->lane].payload});
    if (sized && stream.length() == sequenceBytes + sized.extent) ++state.coalesced;
  }
  return result;
}

void Server::physicalDisconnected(ZiConnection *cxn)
{
  auto pending = static_cast<PendingCxn *>(cxn);
  if (pending->selected && pending->selected->pendingNative == pending)
    pending->selected->pendingNative = nullptr;
  pending->handshake.closed(pending);
}

struct Peer;
struct PeerHub : Native::Client<PeerHub> {
  using Link = Peer;
  Zi::IOBufAllocator	*output = nullptr;
};

struct Peer : ZmHeap<Peer>, Native::CliLink<PeerHub, Peer> {
friend inline ZuStringT<"Zfix.Test.FIXP.TLS.Peer"> ZmHeapID(Peer *);
  using Base = Native::CliLink<PeerHub, Peer>;
  enum { NegotiateStamp = 123, EstablishStamp = 124, DeniedStamp = 125 };

  Lane				&lane;
  const FIXP::SessionID		id;
  const unsigned		mode;
  const bool			reconnect;
  Zfix::SBERxFramer<Framing>	framer;
  bool				established = false;
  uint64_t			live = 0;

  Peer(PeerHub *hub, Lane &lane_, FIXP::SessionID id_, unsigned mode_, bool reconnect_ = false) :
    Base{hub}, lane{lane_}, id{id_}, mode{mode_}, reconnect{reconnect_} { }

  template <typename Entry> static bool append(ZiIOBuf *buf, const typename Entry::Object &obj) {
    auto result = Framing::save<Entry>(
      {buf->data() + buf->length, buf->size - buf->skip - buf->length}, obj);
    if (!result) return false;
    buf->length += unsigned(result.extent);
    return true;
  }

  void connected(Native::Connected) {
    auto packet = app()->output->allocBuf();
    if (mode == Denied) {
      const auto credentials = ZuBSpan{reinterpret_cast<const uint8_t *>("deny"), 4};
      if (!append<FIXP::Entry<FIXP::Establish>>(packet,
	  FIXP::Establish{id, DeniedStamp, 10000, FIXP::NullSeqNo, credentials}) ||
	  !send(ZuMv(packet))) ZfixTest_FAIL(*this);
    } else if (reconnect) {
      uint64_t nextReport = mode == Mixed ? 74 : FIXP::NullSeqNo;
      FIXP::Establish request{id, EstablishStamp+1, 10000, nextReport};
      if (!append<FIXP::Entry<FIXP::Establish>>(packet, request) || !send(ZuMv(packet)))
        ZfixTest_FAIL(*this);
    } else {
      FIXP::Flow::T flow = mode == Replay || mode == Unavailable || mode == Mixed ?
        FIXP::Flow::Recoverable : FIXP::Flow::Idempotent;
      FIXP::Negotiate request{id, NegotiateStamp, flow};
      if (!append<FIXP::Entry<FIXP::Negotiate>>(packet, request) || !send(ZuMv(packet)))
        ZfixTest_FAIL(*this);
    }
  }

  void disconnected(bool) { lane.closed.post(); }
  void connectFailed(bool) { ZfixTest_FAIL(*this); lane.closed.post(); }

  bool request() {
    auto packet = app()->output->allocBuf();
    return append<Request>(packet, Message{lane.payload}) && send(ZuMv(packet));
  }

  bool range(uint8_t first, uint8_t last) {
    return rangeTo(*this, first, last);
  }

  template <typename Link> static bool rangeTo(Link &link, uint8_t first, uint8_t last) {
    FIXP::Sequence sequence{first};
    auto prefix = Framing::size<FIXP::Entry<FIXP::Sequence>>(sequence);
    auto entry = Framing::size<Request>(Message{{&first, 1}});
    if (!prefix || !entry || first > last) return false;
    auto packet = link.txAllocator()->allocBuf();
    if (!packet || !packet->ensure(unsigned(prefix.extent + (last - first + 1)*entry.extent)) ||
        !append<FIXP::Entry<FIXP::Sequence>>(packet, sequence)) return false;
    for (unsigned seq = first; seq <= last; ++seq)
      if (!report(packet, uint8_t(seq))) return false;
    return link.send(ZuMv(packet));
  }

  bool partial(const FIXP::RetransmitRequest &request, uint8_t seq, uint64_t nextLive) {
    return partialTo(*this, id, request, seq, nextLive);
  }

  template <typename Link> static bool partialTo(Link &link, const FIXP::SessionID &id,
    const FIXP::RetransmitRequest &request, uint8_t seq, uint64_t nextLive)
  {
    auto packet = link.txAllocator()->allocBuf();
    return append<FIXP::Entry<FIXP::Retransmission>>(packet,
        FIXP::Retransmission{id, request.timestamp, seq, 1}) &&
      report(packet, seq) &&
      append<FIXP::Entry<FIXP::Sequence>>(packet, FIXP::Sequence{nextLive}) &&
      link.send(ZuMv(packet));
  }

  bool unavailable(const FIXP::RetransmitRequest &request) {
    auto packet = app()->output->allocBuf();
    return append<FIXP::Entry<FIXP::RetransmitReject>>(packet,
        FIXP::RetransmitReject{id, request.timestamp, FIXP::RetransmitRejectCode::OutOfRange,
          "unavailable"}) && send(ZuMv(packet));
  }

  bool applyAndReport() {
    auto packet = app()->output->allocBuf();
    return append<FIXP::Entry<FIXP::Sequence>>(packet, FIXP::Sequence{22}) &&
      append<FIXP::Entry<FIXP::Applied>>(packet, FIXP::Applied{1, 1}) &&
      report(packet, 23) && send(ZuMv(packet));
  }

  template <typename Link> static bool notifyAndReport(Link &link) {
    auto packet = link.txAllocator()->allocBuf();
    return packet &&
      append<FIXP::Entry<FIXP::Sequence>>(packet, FIXP::Sequence{74}) &&
      append<FIXP::Entry<FIXP::NotApplied>>(packet, FIXP::NotApplied{20, 1}) &&
      report(packet, 75) && link.send(ZuMv(packet));
  }

  int process(Native::RxStream &stream) {
    ZmRef<ZiIOBuf> frame;
    ZfixSBE::FrameInfo info;
    int result = framer.next_(stream, [this] { return app()->output->allocBuf(); }, frame, &info);
    if (result <= 0) return result;
    bool accepted = false;
    auto read = Framing::dispatch<PeerMessages>(frame->cspan(), info,
      [this, &accepted]<typename E>(const ZfixSBE::View<E> &view) {
	using Layout = typename ZfixSBE::Handler<E>::Layout;
	using M = E::Object;
	auto value = Layout::construct(view);
	if (value.template is<M>()) accepted = receive(value.template p<M>());
      });
    if (read && accepted) return 1;
    ZfixTest_FAIL(*this);
    return -1;
  }

private:
  static bool report(ZiIOBuf *packet, uint8_t seq) {
    return append<Request>(packet, Message{{&seq, 1}});
  }

  void markFailed() {
    ++lane.errors;
    lane.response.post();
    lane.ready.post();
    lane.replay.post();
  }

  bool receive(const FIXP::NegotiationResponse &msg) {
    if ((mode != Active && mode < Replay) || msg.sessionID != id ||
        msg.requestTimestamp != NegotiateStamp ||
        (mode == Mixed && msg.serverFlow != FIXP::Flow::Idempotent)) return false;
    auto packet = app()->output->allocBuf();
    // Encrypt all three FIXP frames as one plaintext record on the pending Cxn.
    FIXP::Establish request{id, EstablishStamp, 10000};
    if (!append<FIXP::Entry<FIXP::Establish>>(packet, request)) return false;
    if (mode >= Replay) return send(ZuMv(packet));
    return append<FIXP::Entry<FIXP::Sequence>>(packet, FIXP::Sequence{1}) &&
      append<Request>(packet, Message{lane.payload}) && send(ZuMv(packet));
  }

  bool receive(const FIXP::EstablishmentAck &msg) {
    established = (mode == Active || mode >= Replay) && msg.sessionID == id &&
      msg.requestTimestamp == (reconnect ? EstablishStamp+1 : EstablishStamp) &&
      (mode != Mixed || msg.nextSeqNo == FIXP::NullSeqNo);
    if (established && mode >= Replay) lane.ready.post();
    return established;
  }

  bool receive(const FIXP::NegotiationReject &msg) {
    if (mode != Unknown || msg.sessionID != id || msg.requestTimestamp != NegotiateStamp ||
      msg.code != FIXP::NegotiationRejectCode::Credentials) return false;
    lane.response.post();
    return true;
  }

  bool receive(const FIXP::EstablishmentReject &msg) {
    if (msg.sessionID != id) return false;
    if (mode == Denied) {
      if (msg.requestTimestamp != DeniedStamp ||
          msg.code != FIXP::EstablishmentRejectCode::Credentials || msg.reason != "denied")
        return false;
    } else if (mode != Unknown || !reconnect || msg.requestTimestamp != EstablishStamp+1 ||
        msg.code != FIXP::EstablishmentRejectCode::Unnegotiated) {
      return false;
    }
    lane.response.post();
    return true;
  }

  bool receive(const FIXP::Sequence &msg) {
    if (!established) return false;
    if (mode == Mixed) {
      if (msg.nextSeqNo != (live ? live : reconnect ? 22 : 1)) return false;
      live = msg.nextSeqNo;
    }
    return true;
  }

  bool receive(const FIXP::RetransmitRequest &msg) {
    auto n = lane.requests.xchAdd(1);
    if ((mode != Replay && mode != Unavailable && mode != Mixed) || !established ||
        msg.sessionID != id || n >= (mode == Mixed ? 3U : 2U) || !msg.timestamp) return false;
    lane.request[n] = msg;
    lane.replay.post();
    return true;
  }

  bool receive(const FIXP::NotApplied &msg) {
    if (mode != Skip || !established || msg.fromSeqNo != 20 || msg.count != 1) return false;
    ++lane.notices;
    lane.replay.post();
    return true;
  }

  bool receive(const FIXP::Terminate &msg) { return mode == Unavailable && msg.sessionID == id; }

  bool receive(const Message &msg) {
    if (mode == Mixed) {
      if (!established || !live || live > 22 || msg.bytes.length() != 1 ||
          msg.bytes[0] != (live == 22 ? 20 : live)) return false;
      auto seq = live++;
      if (seq != 20) ++lane.orders;
      if (seq == 22) ++lane.retries;
      if (seq == 21 || seq == 22) lane.response.post();
      return true;
    }
    if (!established || msg.bytes != ZuBSpan(lane.payload)) return false;
    lane.response.post();
    return true;
  }
};

static bool wait(ZmSemaphore &signal) { return signal.timedwait(Zm::now(5)) == 0; }

static ZiMxParams transportParams()
{
  return ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2);
}

static bool init(Server &server, PeerHub &peers, ZiMultiplex &mx)
{
  Native::ServerParams sp{&mx, "3", "4"};
  Native::ClientParams cp{&mx, "3", "4"};
#ifdef ZFIX_TEST_TLS
  auto cert = getenv("ZFIX_TEST_CERT"), key = getenv("ZFIX_TEST_KEY");
  if (!cert || !key) return false;
  sp.certPath(cert).keyPath(key).pendingAccepts(4);
  cp.caPath(cert);
#endif
  sp.rxAllocator(ServerLink::rxAllocator(&mx));
  sp.txAllocator(ServerLink::txAllocator(&mx));
  cp.rxAllocator(Peer::rxAllocator(&mx));
  peers.output = Peer::txAllocator(&mx);
  cp.txAllocator(peers.output);
  return server.init(ZuMv(sp)) && peers.init(ZuMv(cp));
}

static void partialReplay(Server &server, PeerHub &peers, TestState &state,
  ZmRef<Peer> &peer, ZmRef<Peer> &foreign, ZmRef<Peer> &replacement)
{
  ZuTestScopeRT(partialReplay);
  auto &lane = state.lane[0];
  bool mixed = lane.scenario == Mixed;
  auto link = server.link[0].ptr();
  peer = new Peer{&peers, lane, sessionID(0), lane.scenario};
  ZfixTest::connect(peer.ptr(), state.port);
  ZuCheckRT(wait(lane.ready) && !lane.errors.load_(), return);
  ZuCheckRT(peer->range(1, 70), return);
  ZuCheckRT(wait(lane.delivered) && lane.received.load_() == 70, return);
  ZuCheckRT(peer->range(73, 73) && wait(lane.replay) && !lane.errors.load_(), return);
  const auto &first = lane.request[0];
  ZuCheckRT(first.fromSeqNo == 71 && first.count == 2, return);
  ZuCheckRT(peer->partial(first, 71, 74) && wait(lane.delivered) && wait(lane.replay) &&
    !lane.errors.load_(), return);
  const auto &second = lane.request[1];
  ZuCheckRT(second.fromSeqNo == 72 && second.count == 1 && second.timestamp != first.timestamp,
    return);
  if (mixed) {
    server.rxRun([link, &lane] {
      for (uint8_t marker = 1; marker <= 21; ++marker) {
        Error error;
        if (!link->send<Response>(Message{{&marker, 1}}, 0, error)) ++lane.errors;
      }
    });
    ZuCheckRT(wait(lane.response) && wait(lane.completed) && lane.orders.load_() == 20 &&
      lane.local.load_() == 21 && lane.received.load_() == 71 && !lane.errors.load_(), return);
  } else {
    ZuCheckRT(peer->partial(second, 72, 74) && wait(lane.paused) && lane.received.load_() == 71,
      return);
  }

  auto oldBinding = lane.binding.load_();
  peer->disconnect();
  ZuCheckRT(wait(lane.closed) && wait(lane.stopped), return);
  auto &unknown = state.lane[3];
  foreign = new Peer{&peers, unknown, sessionID(3), Unknown, true};
  ZfixTest::connect(foreign.ptr(), state.port);
  ZuCheckRT(wait(unknown.response) && wait(unknown.closed) && !unknown.errors.load_(), return);
  replacement = new Peer{&peers, lane, sessionID(0), lane.scenario, true};
  ZfixTest::connect(replacement.ptr(), state.port);
  ZuCheckRT(wait(lane.ready) && !lane.errors.load_(), return);
  auto binding = lane.binding.load_();
  ZuCheckRT(oldBinding && binding && binding != oldBinding && lane.received.load_() == 71,
    return);
  if (mixed) {
    ZuCheckRT(wait(lane.replay) && !lane.errors.load_(), return);
    const auto &fresh = lane.request[2];
    ZuCheckRT(fresh.fromSeqNo == 72 && fresh.count == 1 && fresh.timestamp != second.timestamp,
      return);
    ZuCheckRT(replacement->partial(fresh, 72, 74) && wait(lane.paused) &&
      lane.received.load_() == 71, return);
  }
  lane.permit.store_(1);
  link->resumeFIXP(oldBinding);
  auto delivered = ZmBlock<unsigned>{}([&server, &lane](auto wake) {
    server.rxRun([&lane, wake = ZuMv(wake)]() mutable { wake(lane.received.load_()); });
  });
  ZuCheckRT(delivered == 71, return);
  link->resumeFIXP(binding);
  ZuCheckRT(wait(lane.delivered) && lane.received.load_() == 73 && !lane.errors.load_(), return);
  if (mixed) {
    ZuCheckRT(!lane.retries.load_() && !lane.notices.load_(), return);
    ZuCheckRT(Peer::notifyAndReport(*replacement) && wait(lane.delivered) &&
      wait(lane.response) && wait(lane.completed) && lane.received.load_() == 74 &&
      lane.retries.load_() == 1 && lane.orders.load_() == 21 && lane.local.load_() == 22 &&
      lane.notices.load_() == 1 && lane.requests.load_() == 3 && !lane.errors.load_());
  } else {
    ZuCheckRT(replacement->range(74, 74) && wait(lane.delivered) &&
      lane.received.load_() == 74 && lane.requests.load_() == 2 && !lane.errors.load_());
  }
}

static void idempotent(PeerHub &peers, TestState &state, ZmRef<Peer> &peer)
{
  ZuTestScopeRT(idempotent);
  auto &lane = state.lane[1];
  peer = new Peer{&peers, lane, sessionID(1), Skip};
  ZfixTest::connect(peer.ptr(), state.port);
  ZuCheckRT(wait(lane.ready) && !lane.errors.load_(), return);
  ZuCheckRT(peer->range(1, 19) && wait(lane.delivered) && lane.received.load_() == 19, return);
  ZuCheckRT(peer->range(21, 21) && wait(lane.replay) && wait(lane.delivered) &&
    lane.received.load_() == 20 && lane.notices.load_() == 1 && !lane.errors.load_(), return);
  ZuCheckRT(peer->range(21, 21) && peer->applyAndReport() && wait(lane.delivered) &&
    lane.received.load_() == 21 && lane.applied.load_() == 1 && lane.notices.load_() == 1 &&
    !lane.errors.load_());
}

static void unavailable(PeerHub &peers, TestState &state, ZmRef<Peer> &peer)
{
  ZuTestScopeRT(unavailable);
  auto &lane = state.lane[2];
  peer = new Peer{&peers, lane, sessionID(2), Unavailable};
  ZfixTest::connect(peer.ptr(), state.port);
  ZuCheckRT(wait(lane.ready) && !lane.errors.load_(), return);
  ZuCheckRT(peer->range(1, 70) && wait(lane.delivered), return);
  ZuCheckRT(peer->range(73, 73) && wait(lane.replay) && !lane.errors.load_(), return);
  auto &request = lane.request[0];
  ZuCheckRT(request.fromSeqNo == 71 && request.count == 2, return);
  ZuCheckRT(peer->unavailable(request) && wait(lane.rejected) &&
    lane.received.load_() == 70 && !lane.errors.load_());
}

template <bool MixedFlow> static void recovery()
{
  ZuTestScopeRT(recovery);
  TestState state;
  state.lane[0].scenario = MixedFlow ? Mixed : Replay;
  state.lane[1].scenario = Skip;
  state.lane[2].scenario = Unavailable;
  Server server{state};
  PeerHub peers;
  ZfixTest::TransportFixture transport{transportParams()};
  ZuCheckRT(transport.init(), return);
  auto &mx = transport.mx();
  ZuCheckRT(init(server, peers, mx), return);
  ZuCheckRT(mx.start(), return);
  ZmRef<Peer> raw[5];
  ZuGuard clean{[&server, &peers, &mx, &raw] {
    for (auto &peer : raw) if (peer) peer->disconnect();
    peers.stop();
    server.stop();
    for (auto &link : server.link) link = nullptr;
    peers.final();
    server.final();
    mx.stop();
  }};
  ZuCheckRT(server.start() && peers.start(), return);
  server.link[0] = new ServerLink{&server, 0};
  if constexpr (!MixedFlow) {
    server.link[1] = new ServerLink{&server, 1};
    server.link[2] = new ServerLink{&server, 2};
  }
  server.listen();
  ZuCheckRT(wait(state.listening) && state.port, return);
  ZuTestCallRT(partialReplay, server, peers, state, raw[0], raw[1], raw[2]);
  if constexpr (!MixedFlow) {
    ZuTestCallRT(idempotent, peers, state, raw[3]);
    ZuTestCallRT(unavailable, peers, state, raw[4]);
  }
  ZuCheckRT(!state.errors.load_());
}

#ifdef ZFIX_TEST_TLS
static void routedTLS()
{
  ZuTestScope(routedTLS);
  auto cert = getenv("ZFIX_TEST_CERT"), key = getenv("ZFIX_TEST_KEY");
  ZuCheck(cert && key);
  if (!cert || !key) return;
  TestState state;
  state.lane[0].payload[2] = 1;
  state.lane[1].payload[2] = 2;
  Server server{state};
  PeerHub peers;
  ZfixTest::TransportFixture transport{transportParams()};
  bool initialized = transport.init();
  ZuCheck(initialized);
  if (!initialized) return;
  auto &mx = transport.mx();
  initialized = init(server, peers, mx);
  ZuCheck(initialized);
  if (!initialized) return;
  bool running = mx.start();
  ZuCheck(running);
  if (!running) return;
  bool started = server.start() && peers.start();
  ZuCheck(started);
  ZmRef<Peer> first, second, foreign, denied;
  if (started) {
    server.link[0] = new ServerLink{&server, 0};
    server.link[1] = new ServerLink{&server, 1};
    server.listen();
    bool listening = wait(state.listening) && state.port;
    ZuCheck(listening);
    if (listening) {
      first = new Peer{&peers, state.lane[0], sessionID(0), Active};
      second = new Peer{&peers, state.lane[1], sessionID(1), Active};
      foreign = new Peer{&peers, state.lane[2], sessionID(2), Unknown};
      denied = new Peer{&peers, state.lane[3], sessionID(0), Denied};
      ZfixTest::connect(first.ptr(), state.port);
      ZfixTest::connect(second.ptr(), state.port);
      bool received = wait(state.lane[0].response) && wait(state.lane[1].response);
      ZuCheck(received);
      if (received) {
	ZfixTest::connect(foreign.ptr(), state.port);
	ZuCheck(wait(state.lane[2].response) && wait(state.lane[2].closed));
	ZfixTest::connect(denied.ptr(), state.port);
	ZuCheck(wait(state.lane[3].response) && wait(state.lane[3].closed));
	bool stillBound = ZmBlock<bool>{}([&server, &first, &second](auto wake) {
	  server.rxRun([&server, &first, &second, wake = ZuMv(wake)]() mutable {
	    auto a = server.link[0].ptr(), b = server.link[1].ptr();
	    wake(a->bound && b->bound && a->bound != b->bound &&
	      a->cxn() == a->bound && b->cxn() == b->bound &&
	      a->rxBindingGeneration() == a->nativeGeneration &&
	      b->rxBindingGeneration() == b->nativeGeneration &&
	      first->request() && second->request());
	  });
	});
	ZuCheck(stillBound && wait(state.lane[0].response) && wait(state.lane[1].response));
      }
      first->disconnect(); second->disconnect();
      foreign->disconnect(); denied->disconnect();
      ZuCheck(wait(state.stopped) && wait(state.stopped));
      ZuCheck(state.stoppedCount.load_() == 2 && state.coalesced.load_() == 2);
      ZuCheck(state.lane[0].received.load_() == 2 && state.lane[1].received.load_() == 2);
      ZuCheck(!state.errors.load_());
      ZuCheck(!state.lane[0].errors.load_() && !state.lane[1].errors.load_() &&
	!state.lane[2].errors.load_() && !state.lane[3].errors.load_());
    }
  }
  peers.stop();
  server.stop();
  server.link[0] = server.link[1] = nullptr;
  peers.final();
  server.final();
  mx.stop();
}
#endif

} // FIXPIOTest

#include "fixp_initiator.hh"

int main(int argc, char **argv)
{
  ZuTestUtil::parse(argc, argv);
  ZiLog::init("ZfixFIXPIoTest");
  ZiLog::level(0);
  ZiLog::start();
  using namespace ZuTestUtil;
  ZuTestMain();
#ifdef ZFIX_TEST_TLS
  ZuTestCall(FIXPIOTest::routedTLS);
#endif
  ZuTestCall((FIXPIOTest::recovery<false>));
  ZuTestCall((FIXPIOTest::recovery<true>));
  ZuTestCall((FIXPIOTest::initiator<false>));
  ZuTestCall((FIXPIOTest::initiator<true>));
  ZiLog::stop();
  return 0;
}

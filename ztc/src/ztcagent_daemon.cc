//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// OAuth/WSS agent transport and local publisher routing

#include <zof/ztcagent_daemon.hh>

#include <limits.h>
#include <string.h>

#include <zof/ZuCmp.hh>
#include <zof/ZuBase64.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuUTF.hh>

#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmRBTree.hh>
#include <zof/ZmScheduler.hh>

#include <zof/ZiIOBuf.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZiDir.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZfJSON.hh>

#include <zof/ZtcAppTypes.hh>
#include <zof/ZtcFB.hh>
#include <zof/ZtcMsg.hh>
#include <zof/ZumURI.hh>

#include "../../zum/example/pinghttp.hh"

namespace Ztc {
namespace Agent_ {

struct Req;
struct Pub_;

struct Discovery {
  Zum::String issuerURL;
  Zum::String tokenEndpoint;
};
ZfStruct(, (Discovery, JSON),
  (issuerURL, (JSON::ID<"issuer">, Required),			String),
  (tokenEndpoint, (JSON::ID<"token_endpoint">, Required),	String));

struct Token {
  Zum::String accessToken;
  Zum::String tokenType;
  uint64_t expiresIn = 0;
};
ZfStruct(, (Token, JSON),
  (accessToken, (JSON::ID<"access_token">, Required),		String),
  (tokenType, (JSON::ID<"token_type">, Required),		String),
  (expiresIn, (JSON::ID<"expires_in">, Required),		UInt64));

struct Pub {
  ZuID	id;
  Ring	ring;
  bool	ready = false;

  Pub(ZuID id_, const AgentCf &cf) :
    id{ZuMv(id_)}, ring{ZiRingParams{id, 0}.timeout(cf.reqTimeout)}
  {
    ready = ring.open(Ring::Write) == Zu::OK &&
      ring.writeStatus() >= 0;
  }
  ~Pub() { ring.close(); }
};

struct Leg {
  Pub_	*pub;
  Req	*req;
  uint64_t	seqNo;
  bool	active = false;

  Leg(Pub_ *pub_, Req *req_, uint64_t seqNo_) :
    pub{pub_}, req{req_}, seqNo{seqNo_} { }
};

ZmListDerive(LegList, Leg, ZmListNode<Leg, ZmListShadow<>>);
inline uint64_t Leg_SeqAxor(const LegList::Node &leg) {
  return leg.val().seqNo;
}
ZmHashDerive(LegHash, LegList::Node,
  (ZmHashNode<LegList::Node,
    ZmHashKey<Leg_SeqAxor,
      ZmHashLock<ZmNoLock,
        ZmHashHeapID<"Ztc.Agent.PubLeg">>>>));

struct Pub_ : public Pub {
  using Pub::Pub;
  LegHash legs;
  ZmRef<ZiIOBuf> app;
  uint64_t appSeqNo = 0;
};

inline const ZuID &Pub_IDAxor(const Pub_ &pub) { return pub.id; }
ZmHashDerive(Pubs, Pub_,
  (ZmHashNode<Pub_,
    ZmHashKey<Pub_IDAxor,
      ZmHashLock<ZmNoLock,
        ZmHashHeapID<"Ztc.Agent.Pub">>>>));
using PubIdx = ZmRBTreeKV<ZuID, Pub_ *,
  ZmRBTreeUnique<true,
    ZmRBTreeLock<ZmNoLock,
      ZmRBTreeHeapID<"Ztc.Agent.PubIdx">>>>;

struct Req {
  Request	request;
  LegList	pending;
  LegList	legs;
  uint64_t	cxnGen;
  bool	failed = false;

  Req(Request request_, uint64_t cxnGen_) :
    request{ZuMv(request_)}, cxnGen{cxnGen_} { }
};

inline uint64_t Req_SeqAxor(const Req &req) { return req.request.seqNo; }
ZmHashDerive(Reqs, Req,
  (ZmHashNode<Req,
    ZmHashKey<Req_SeqAxor,
      ZmHashLock<ZmNoLock,
        ZmHashHeapID<"Ztc.Agent.PubReq">>>>));

struct Mx final : public ZmHeap<Mx>, public ZiMultiplex {
friend inline ZuStringT<"Ztc.Agent.Mx"> ZmHeapID(Mx *);
  using ZiMultiplex::ZiMultiplex;
};

struct StateData {
  Agent	*agent;
  AgentCf	cf;
  AgentEnv	env;
  Mx		*mx = nullptr;
  Zi::IOBufAllocator *frameAllocator = nullptr;
  Zi::IOBufAllocator *rxAllocator = nullptr;
  Zws::URI	uri;
  Zws::Client<Agent, Zhttp::H1TLS>	client;
  Zum::PingHTTP	http;
  Zum::ServiceHTTPFn httpFn;
  AgentString metadataURL;
  AgentString tokenURL;
  AgentSecret token;
  int64_t tokenExpires = 0;
  uint64_t authGeneration = 0;
  bool tokenPending = false;
  bool awaitingProvision = false;
  ZmRef<Agent::Link>	link;
  alignas(Zm::CacheLineSize) Ring telRing;
  ZmAtomic<unsigned>	stop = 0;
  ZmAtomic<uint64_t>	currentGeneration = 0;
  ZmAtomic<unsigned>	pendingTelFrames = 0;
  ZmAtomic<uint64_t>	pendingTelBytes = 0;
  alignas(Zm::CacheLineSize) uint64_t nextGeneration = 1;
  uint64_t	routeGeneration = 0;
  uint64_t	nextAppSeqNo = 1;
  ZuID	pubGCID;
  ZmScheduler::Timer	reconnectTimer;
  ZmScheduler::Timer	pubGCTimer;
  unsigned	reconnectDelay = 1;
  ZmRef<ZiIOBuf> rxFrame;
  Pubs	pubs;
  PubIdx	pubIdx;
  Reqs	reqs;
  ZiDir		scanDir;
  bool		telExited = true;
  bool		stopOK = true;
  bool		childrenDrained = false;
  bool		drainPosted = false;

  StateData(Agent *agent_, const AgentCf &cf_, AgentEnv env_) :
    agent{agent_}, cf{cf_}, env{ZuMv(env_)}, client{agent_} { }
  ~StateData() {
    if (env.clientSecret.mutable_()) ZuClear(env.clientSecret);
    if (token.mutable_()) ZuClear(token);
  }
};

} // Agent_

struct Agent::State final : public ZmHeap<State>, public ZmObject,
    public Agent_::StateData {
friend inline ZuStringT<"Ztc.Agent.State"> ZmHeapID(State *);
  using Agent_::StateData::StateData;
};

namespace Agent_ {

static bool rewriteSeq(uint8_t *data, uint64_t seqNo)
{
  auto message = Zfb::View<Msg>{Zfb::follow(data)};
  auto body = msgBody(message);
  auto rewrite = [body, seqNo]<typename F>() {
    auto value = Zfb::View<typename F::O>{body.data()};
    auto field = value.template field<F>();
    if (!field) return false;
    Zfb::write<uint64_t>(const_cast<uint8_t *>(field), seqNo);
    return true;
  };
  switch (body.tag()) {
    case Body::Telemetry: return rewrite.template operator()<ZfField(Telemetry, seqNo)>();
    case Body::Ack: return rewrite.template operator()<ZfField(Ack, seqNo)>();
    case Body::Error:
      return body.get<Body::Error>().get<ZfField(Error, seqNo)>() !=
	ZuCmp<uint64_t>::null() && rewrite.template operator()<ZfField(Error, seqNo)>();
    case Body::EOS: return rewrite.template operator()<ZfField(EOS, seqNo)>();
    default: return false;
  }
}

static ZmRef<ZiIOBuf> requestFrame(Agent::State *state, const Request &request)
{
  Ztc::Builder builder{
    frameBuf(state->frameAllocator->allocBuf())};
  auto nested = builder.startNested();
  auto value = Zfb::save(builder, request);
  builder.finish(saveMsg(builder, nested, Body::Request,
    value));
  return saveHdr(builder);
}

using BuildFn = ZmFn<ZmRef<ZiIOBuf>(ZmRef<ZiIOBuf>, unsigned),
  ZmFnHeapID<"Ztc.Agent.Build">>;

static BuildFn hubErrorFrame(
    const ZuID &id, uint64_t seqNo, int32_t code, ZuCSpan message)
{
  return BuildFn{[id, seqNo, code, message = ErrorMessage{message}](
    ZmRef<ZiIOBuf> frame, unsigned tailRoom) {
    Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, UINT32_MAX, tailRoom};
    auto nested = builder.startNested();
    auto error = Zfb::save(builder, Error{
      ErrorMessage{message}, id ? id : ZuID{"ztcagent"}, seqNo, code});
    builder.finish(saveMsg(builder, nested, Body::Error,
      error));
    return builder.buf();
  }};
}

static bool writeRequest(
    Agent::State *state, Ring &ring, ZmRef<ZiIOBuf> frame)
{
  if (!frame) return false;
  for (;;) {
    if (void *ptr = ring.push(frame->length)) {
      memcpy(ptr, frame->data(), frame->length);
      ring.push2(ptr, frame->length);
      return true;
    }
    if (ring.writeStatus() < 0 || state->stop.load_()) return false;
    ring.kill();
  }
}

static void transmit(
    Agent::State *state, ZmRef<ZiIOBuf> frame, uint64_t generation)
{
  if (!frame || !generation || state->stop.load_()) return;
  frame->owner = state;
  state->client.rxRun([frame = ZuMv(frame), generation]() mutable {
    auto state = static_cast<Agent::State *>(frame->owner);
    ZmAssert(state->client.mx()->invoked(state->client.rxThread()));
    if (state->stop.load_()) return;
    auto link = state->link;
    if (state->currentGeneration.load_() != generation || !link)
      return;
    link->txStream([frame = ZuMv(frame)](auto &tx) mutable {
      tx << frame->cspan();
      tx.flush();
    }, Zws::Opcode::Binary);
  });
}

static void transmit(Agent::State *state, BuildFn build, uint64_t generation)
{
  if (!build || !generation || state->stop.load_()) return;
  state->client.rxRun([state, build = ZuMv(build), generation]() mutable {
    if (state->stop.load_() || state->currentGeneration.load_() != generation) return;
    auto link = state->link;
    if (!link) return;
    ZmRef<ZiIOBuf> frame;
    link->channel().streamTx([&frame, &build](auto &lower) {
      unsigned head = lower.headRoom() + sizeof(uint16_t) + sizeof(uint64_t) +
	sizeof(uint32_t); // client mask key
      head = (head + Ztc::Builder::Align - 1) & ~(Ztc::Builder::Align - 1);
      auto buf = lower.allocBuf(head);
      if (buf) frame = build(ZuMv(buf), lower.tailRoom());
    });
    if (!frame) return;
    link->txStream([frame = ZuMv(frame)](auto &tx) mutable {
      tx.appendOwned(ZuMv(frame));
      tx.flush();
    }, Zws::Opcode::Binary);
  });
}

static void inventory(Agent::State *state, Pub_ *pub,
    ZmRef<ZiIOBuf> frame, uint64_t generation)
{
  if (!pub || !frame) return;
  pub->app = frame;
  transmit(state, ZuMv(frame), generation);
}

static bool requestApp(Agent::State *state, Pub_ *pub)
{
  auto seqNo = state->nextAppSeqNo++;
  if (!seqNo || seqNo == ZuCmp<uint64_t>::null()) return false;
  pub->appSeqNo = seqNo;
  Request request{
    .filter = "*",
    .id = pub->id,
    .seqNo = seqNo,
    .group = uint8_t(Group::App),
    .subscribe = true};
  if (!writeRequest(state, pub->ring, requestFrame(state, request))) {
    pub->appSeqNo = 0;
    return false;
  }
  return true;
}

static void inventoryAll(Agent::State *state, uint64_t generation)
{
  if (state->routeGeneration != generation) return;
  auto i = state->pubs.iter();
  while (auto pub = i())
    if (pub->val().app)
      transmit(state, pub->val().app, generation);
    else
      (void)requestApp(state, &pub->val());
}

static void shutdown(Agent::State *state, Pub_ *pub,
    uint64_t generation)
{
  if (!pub) return;
  auto build = BuildFn{[id = pub->id](ZmRef<ZiIOBuf> frame, unsigned tailRoom) {
    Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, UINT32_MAX, tailRoom};
    auto nested = builder.startNested();
    auto publisher = builder.string(id);
    auto value = Zfb::save(builder, Shutdown{});
    auto telemetry = saveTelemetry(builder, publisher, 0,
      TelemetryBody::Shutdown, value);
    builder.finish(saveMsg(builder, nested, Body::Telemetry, telemetry));
    return builder.buf();
  }};
  transmit(state, ZuMv(build), generation);
}

static void unlinkLeg(Leg *leg)
{
  auto req = leg->req;
  if (leg->active) {
    req->legs.delNode(static_cast<LegList::Node *>(leg));
  } else {
    auto i = req->pending.iter();
    while (auto node = i()) {
      if (&node->val() == leg) { i.del(); break; }
    }
  }
  leg->pub->legs.delNode(static_cast<LegHash::Node *>(leg));
}

static void delReq(Agent::State *state, Req *req)
{
  while (auto node = req->pending.shift()) {
    auto leg = &node->val();
    leg->active = false;
    unlinkLeg(leg);
  }
  while (auto node = req->legs.shift()) {
    auto leg = &node->val();
    Request request = req->request;
    request.id = leg->pub->id;
    request.seqNo = leg->seqNo;
    request.subscribe = false;
    (void)writeRequest(state, leg->pub->ring, requestFrame(state, request));
    leg->active = false;
    unlinkLeg(leg);
  }
  state->reqs.delNode(static_cast<Reqs::Node *>(req));
}

static void finishReq(Agent::State *state, Req *req)
{
  if (req->pending.count_() || req->legs.count_()) return;
  // A continuing wildcard request also owns future publishers.
  if (req->request.interval && !req->request.id) return;
  if (!req->request.interval && !req->request.id) {
    if (req->failed)
      transmit(state, hubErrorFrame({}, req->request.seqNo,
	HubError::SnapshotFailed, "snapshot incomplete"), req->cxnGen);
    else {
      auto build = BuildFn{[seqNo = req->request.seqNo](
	ZmRef<ZiIOBuf> frame, unsigned tailRoom) {
	Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, UINT32_MAX, tailRoom};
	auto nested = builder.startNested();
	auto eos = Zfb::save(builder, EOS{ZuID{"ztcagent"}, seqNo});
	builder.finish(saveMsg(builder, nested, Body::EOS, eos));
	return builder.buf();
      }};
      transmit(state, ZuMv(build), req->cxnGen);
    }
  }
  delReq(state, req);
}

static void delPub(Agent::State *state, Pub_ *pub)
{
  while (pub->legs.count_()) {
    LegHash::Node *node = nullptr;
    { auto i = pub->legs.iter(); node = i(); }
    if (!node) break;
    auto leg = &node->val();
    auto req = leg->req;
    req->failed = true;
    transmit(state, hubErrorFrame(pub->id, req->request.seqNo,
	1, "publisher retired"), req->cxnGen);
    unlinkLeg(leg);
    finishReq(state, req);
  }
  [[maybe_unused]] auto prior = state->pubIdx.delVal(pub->id);
  ZmAssert(!prior || prior == pub);
  state->pubs.delNode(static_cast<Pubs::Node *>(pub));
}

static bool addLeg(Agent::State *, Req *, Pub_ *);
static void drainReq(Agent::State *, uint64_t, uint64_t);

static bool addPub(Agent::State *state, ZuID id)
{
  if (!id || state->pubs.findPtr(id)) return true;
  auto pub = new Pubs::Node{ZuMv(id), state->cf};
  if (!pub->val().ready) { delete pub; return false; }
  // A restarted collector begins a new request sequence. Reset the previous
  // collector's subscriptions and sequence fence before requesting inventory.
  if (!writeRequest(state, pub->val().ring, requestFrame(state, Request{
      .id = pub->val().id, .seqNo = ZuCmp<uint64_t>::null()}))) {
    delete pub;
    return false;
  }
  state->pubs.addNode(pub);
  state->pubIdx.add(pub->val().id, &pub->val());
  auto i = state->reqs.iter();
  while (auto req = i()) {
    auto &value = req->val();
    if (value.request.interval && !value.request.id &&
	addLeg(state, &value, &pub->val()))
      drainReq(state, value.request.seqNo, value.cxnGen);
  }
  return requestApp(state, &pub->val());
}


static void drainReq(Agent::State *, uint64_t, uint64_t);

static bool addLeg(Agent::State *state, Req *req, Pub_ *pub)
{
  uint64_t seqNo = state->nextAppSeqNo++;
  if (!seqNo || seqNo == ZuCmp<uint64_t>::null()) return false;
  auto leg = new LegHash::Node{pub, req, seqNo};
  pub->legs.addNode(leg);
  req->pending.pushNode(leg);
  return true;
}

static void drainReq(Agent::State *state,
    uint64_t hubSeqNo, uint64_t generation)
{
  if (state->stop.load_() || state->routeGeneration != generation) return;
  auto req = state->reqs.findPtr(hubSeqNo);
  if (!req || req->cxnGen != generation) return;
  unsigned n = 0;
  while (n < state->cf.fanoutBatch) {
    auto node = req->pending.shift();
    if (!node) break;
    auto leg = &node->val();
    Request request = req->request;
    request.id = leg->pub->id;
    request.seqNo = leg->seqNo;
    request.subscribe = true;
    if (writeRequest(state, leg->pub->ring, requestFrame(state, request))) {
      req->legs.pushNode(static_cast<LegList::Node *>(leg));
      leg->active = true;
    } else {
      leg->active = false;
      req->failed = true;
      auto frame = hubErrorFrame(leg->pub->id, req->request.seqNo,
        1, "publisher request failed");
      unlinkLeg(leg);
      transmit(state, ZuMv(frame), generation);
    }
    ++n;
  }
  if (req->pending.count_()) {
    state->mx->run([state, hubSeqNo, generation]() {
      drainReq(state, hubSeqNo, generation);
    }, 1);
  } else finishReq(state, req);
}

static void admitRequest(Agent::State *state,
    ZmRef<ZiIOBuf> frame, uint64_t generation)
{
  if (state->stop.load_() || state->routeGeneration != generation || !frame) return;
  auto root = Zfb::view<Msg>(frame->cspan());
  if (msgBody(root).tag() != Body::Request) return;
  auto value = msgBody(root).get<Body::Request>();
  auto request = Zfb::handler<Request>(value).ctor();
  if (!request.subscribe) {
    if (auto req = state->reqs.findPtr(request.seqNo)) delReq(state, req);
    return;
  }
  if (!request.seqNo || request.seqNo == ZuCmp<uint64_t>::null() ||
      state->reqs.findPtr(request.seqNo)) {
    transmit(state, hubErrorFrame(request.id, request.seqNo, 1,
      "duplicate or invalid request"), generation);
    return;
  }
  auto req = new Reqs::Node{ZuMv(request), generation};
  state->reqs.addNode(req);
  if (req->val().request.id) {
    auto pub = state->pubs.findPtr(req->val().request.id);
    if (pub) (void)addLeg(state, &req->val(), &pub->val());
  } else {
    auto i = state->pubs.iter();
    while (auto pub = i()) (void)addLeg(state, &req->val(), &pub->val());
  }
  if (!req->val().pending.count_() && !req->val().legs.count_()) {
    transmit(state, hubErrorFrame(req->val().request.id,
      req->val().request.seqNo,
      !req->val().request.interval && !req->val().request.id ?
	HubError::SnapshotFailed : HubError::NoAgent,
      "publisher not running"), generation);
    if (req->val().request.interval && !req->val().request.id) return;
    delReq(state, &req->val());
    return;
  }
  drainReq(state, req->val().request.seqNo, generation);
}

static void routeTelemetry(Agent::State *state,
    ZmRef<ZiIOBuf> frame, uint64_t generation)
{
  if (state->stop.load_() || state->routeGeneration != generation || !frame) return;
  auto message = Zfb::view<Msg>({frame->data(), frame->length});
  if (!message) return;
  auto body = msgBody(message);
  if (!body.data()) return;
  ZuCSpan id;
  uint64_t seqNo = ZuCmp<uint64_t>::null();
  bool terminal = false;
  switch (body.tag()) {
    case Body::Telemetry: {
      auto value = body.get<Body::Telemetry>();
      if (!value) return;
      id = value.get<ZfField(Telemetry, id)>();
      if (value.get<ZfField(Telemetry, value)>().tag() == TelemetryBody::AppTelemetry && id) {
	ZuID pubID{id};
	if (pubID != id) return;
	if (!addPub(state, ZuMv(pubID))) return;
	auto pub = state->pubs.findPtr(id);
	if (!pub) return;
	seqNo = value.get<ZfField(Telemetry, seqNo)>();
	if (!seqNo || seqNo == pub->val().appSeqNo) {
	  if (seqNo) {
	    if (pub->val().app) {
	      pub->val().appSeqNo = 0;
	      return;
	    }
	    if (!rewriteSeq(frame->data(), 0)) return;
	    pub->val().appSeqNo = 0;
	  }
	  inventory(state, &pub->val(), ZuMv(frame), generation);
	  return;
	}
      }
      if (value.get<ZfField(Telemetry, value)>().tag() == TelemetryBody::Shutdown && id &&
	  !value.get<ZfField(Telemetry, seqNo)>()) {
        ZuID pubID{id};
        auto pub = pubID == id ? state->pubs.findPtr(pubID) : nullptr;
        if (!pub) return;
        transmit(state, ZuMv(frame), generation);
        delPub(state, &pub->val());
        return;
      }
      seqNo = value.get<ZfField(Telemetry, seqNo)>();
      if (!seqNo) return;
    } break;
    case Body::Ack: {
      auto value = body.get<Body::Ack>();
      if (!value) return;
      id = value.get<ZfField(Ack, id)>();
      seqNo = value.get<ZfField(Ack, seqNo)>();
	ZuID pubID{id};
	auto pub = pubID == id ? state->pubs.findPtr(pubID) : nullptr;
	if (pub && seqNo == pub->val().appSeqNo) {
	  if (value.get<ZfField(Ack, status)>() != AckStatus::OK)
	    pub->val().appSeqNo = 0;
	  return;
	}
      terminal = value.get<ZfField(Ack, status)>() != AckStatus::OK;
    } break;
    case Body::EOS: {
      auto value = body.get<Body::EOS>();
      if (!value) return;
      id = value.get<ZfField(EOS, id)>();
      seqNo = value.get<ZfField(EOS, seqNo)>();
	ZuID pubID{id};
	auto pub = pubID == id ? state->pubs.findPtr(pubID) : nullptr;
	if (pub && seqNo && seqNo == pub->val().appSeqNo) {
	  pub->val().appSeqNo = 0;
	  return;
	}
      // An unsolicited snapshot has no routed request. EOS never removes
      // its publisher or invalidates the cached App inventory.
      if (!seqNo) return;
      terminal = true;
    } break;
    case Body::Error: {
      auto value = body.get<Body::Error>();
      if (!value) return;
      id = value.get<ZfField(Error, id)>();
      seqNo = value.get<ZfField(Error, seqNo)>();
      terminal = true;
    } break;
    default: return;
  }
  ZuID pubID{id};
  if (pubID != id || seqNo == ZuCmp<uint64_t>::null()) return;
  auto pub = state->pubs.findPtr(pubID);
  auto leg = pub ? pub->val().legs.findPtr(seqNo) : nullptr;
  if (!leg || leg->val().req->cxnGen != generation) return;
  auto req = leg->val().req;
  bool eos = body.tag() == Body::EOS;
  if (eos) terminal = !req->request.interval;
  if (!rewriteSeq(frame->data(), req->request.seqNo)) return;
  // A one-shot fan-out has one aggregate EOS, emitted by finishReq().
  if (!(eos && !req->request.interval && !req->request.id))
    transmit(state, ZuMv(frame), generation);
  if (terminal) {
    if (!eos) req->failed = true;
    unlinkLeg(&leg->val());
    finishReq(state, req);
  }
}

static bool reserveTelemetry(Agent::State *state, unsigned size)
{
  if (!size || uint64_t(size) > state->cf.telBytes) return false;
  for (;;) {
    auto bytes = state->pendingTelBytes.load_();
    if (bytes > state->cf.telBytes - size) return false;
    if (state->pendingTelBytes.cmpXch(bytes + size, bytes) == bytes)
      break;
  }
  auto frames = state->pendingTelFrames++;
  if (frames < state->cf.telFrames) return true;
  --state->pendingTelFrames;
  state->pendingTelBytes -= size;
  return false;
}

static void releaseTelemetry(Agent::State *state, unsigned size)
{
  --state->pendingTelFrames;
  state->pendingTelBytes -= size;
}

static void telemetry(Agent::State *state)
{
  while (!state->stop.load_()) {
    auto ptr = state->telRing.shift();
    if (!ptr) {
      if (state->stop.load_()) break;
      if (state->telRing.readStatus() >= 0) continue;
      break;
    }
    auto hdr = static_cast<const Hdr *>(ptr);
    uint64_t body = uint32_t(hdr->length);
    uint64_t total = uint64_t(sizeof(Hdr)) + body;
    if (total > UINT_MAX) {
      state->stop = 1;
      break;
    }
    unsigned size = unsigned(body);
    unsigned recordSize = unsigned(total);
    if (size <= state->cf.maxFrame && Ztc::msg(hdr)) {
      if (!reserveTelemetry(state, size)) {
        state->stop = 1;
        state->client.rxRun([state]() {
          if (state->link) state->link->close(Zws::CloseCode::Policy);
        });
        state->telRing.shift2(recordSize);
        break;
      }
      ZmRef<ZiIOBuf> frame = state->frameAllocator->allocBuf();
      frame->alloc(size);
      memcpy(frame->data(), hdr->data(), size);
      frame->length = size;
      auto generation = state->currentGeneration.load_();
      frame->owner = state;
      state->mx->run([frame = ZuMv(frame), generation, size]() mutable {
	auto state = static_cast<Agent::State *>(frame->owner);
	Agent_::releaseTelemetry(state, size);
	Agent_::routeTelemetry(state, ZuMv(frame), generation);
      }, 1);
    }
    state->telRing.shift2(recordSize);
  }
}

static void pubGC(Agent::State *state)
{
  if (state->stop.load_()) return;
  unsigned n = 0;
  while (n++ < state->cf.pubGCBatch && state->pubs.count_()) {
    auto next = state->pubGCID ?
      state->pubIdx.citer<ZmRBTreeGreater>(state->pubGCID)() :
      state->pubIdx.minimum();
    if (!next) {
      state->pubGCID.null();
      break;
    }
    Pub_ *pub = next->val();
    state->pubGCID = pub->id;
    Zi::Path path{ZiFile::append(ZiFile::tmpDir(), state->env.pidDir)};
    path << '/' << pub->id << ".pid";
    if (ZiStat{path}.exists()) continue;
    shutdown(state, pub, state->routeGeneration);
    delPub(state, pub);
  }
  if (!state->stop.load_()) state->mx->add(&state->pubGCTimer,
    Zm::now(state->cf.pubGCInterval), ZmScheduler::Update,
    [state](auto &&arm) { return arm([state]() { pubGC(state); }); }, 1);
}

static void fence(Agent::State *state, uint64_t generation)
{
  if (generation && state->routeGeneration != generation) return;
  state->routeGeneration = 0;
  while (state->reqs.count_()) {
    Reqs::Node *node = nullptr;
    { auto i = state->reqs.iter(); node = i(); }
    if (!node) break;
    delReq(state, &node->val());
  }
}

static void requestToken(Agent::State *);

template <typename T>
static bool jsonLoad(Zum::String &json, T &value)
{
  if (!json || json.length() > 64U<<10) return false;
  if (!json.mutable_()) json.length(json.length());
  auto parsed = ZfJSON::scan(json);
  if (parsed.p<0>() != json.length() || !parsed.p<1>() ||
      !parsed.p<1>()->has<ZfJSON::AnyNode::Array>()) return false;
  auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
  if (roots.length() != 1) return false;
  auto handler = ZfJSON::handler<T>(roots[0]);
  if (!handler.valid) return false;
  value = handler.ctor();
  return true;
}

static bool tokenURL(Agent::State *state, ZuCSpan value)
{
  Zhttp::URL parsed{value};
  if (!parsed.ok()) return false;
  auto url = parsed.url();
  Zhttp::URL issuer{state->env.issuerURL};
  if (url.origin() != issuer.url().origin() || url.hasQuery ||
      url.hasFragment || !url.path) return false;
  Zum::AppEndpointPath path;
  AgentString source{url.path};
  Zum::AppIssuerPath issuerPath;
  AgentString issuerSource{issuer.url().path};
  return ZfURI::loadPath(path, source) &&
    ZfURI::loadPath(issuerPath, issuerSource) &&
    path.oauth2 == "oauth2" && path.appID == issuerPath.appID &&
    path.group == "v1" && path.endpoint == "token";
}

static Zum::String basicAuth(ZuCSpan clientID, ZuBSpan secret)
{
  AgentSecret plain;
  ZfURI::PathQuote::quote(plain, clientID);
  plain << ':';
  ZfURI::PathQuote::quote(plain, secret);
  AgentSecret encoded;
  encoded.length(ZuBase64::enclen(plain.length()));
  encoded.length(ZuBase64::encode(encoded.span(), ZuBSpan{plain}));
  ZuClear(plain);
  Zum::String authorization{"Basic "};
  authorization << encoded;
  ZuClear(encoded);
  return authorization;
}

static void retry(Agent::State *state)
{
  if (state->stop.load_()) return;
  auto delay = state->reconnectDelay;
  auto next = unsigned(double(delay) * state->cf.reconnBackoff);
  if (next <= delay || next > state->cf.reconnMax) next = state->cf.reconnMax;
  state->reconnectDelay = next;
  state->mx->add(&state->reconnectTimer, Zm::now(delay),
    ZmScheduler::Update, [state](auto &&arm) {
      return arm([state]() { requestToken(state); });
    }, 1);
}

static void linkDown(Agent::State *state)
{
  state->link = nullptr;
  retry(state);

}

static void connectToken(Agent::State *state)
{
  if (state->stop.load_()) return;
  if (!state->token || state->tokenExpires <=
      Zm::now().sec() + int64_t(state->cf.upgradeTimeout) + 1) {
    if (state->token.mutable_()) ZuClear(state->token);
    state->token.null();
    retry(state);
    return;
  }
  AgentSecret authorization{"Bearer "};
  authorization << state->token;
  state->link = new Agent::Link{&state->client, state->uri, Protocol,
    ZuBSpan{authorization}};
  ZuClear(authorization);
  ZuClear(state->token);
  state->token.null();
  state->link->connect();
}

static void tokenResult(Agent::State *state, uint64_t generation,
    Zum::ServiceHTTPResponse response)
{
  if (state->stop.load_() || generation != state->authGeneration) {
    if (response.body.mutable_()) ZuClear(response.body);
    return;
  }
  state->tokenPending = false;
  Token wire;
  bool ok = response.status == 200 && jsonLoad(response.body, wire) &&
    wire.accessToken && wire.tokenType == "Bearer" && wire.expiresIn > 1 &&
    wire.expiresIn <= uint64_t(INT64_MAX - Zm::now().sec());
  if (ok) {
    state->token.length(wire.accessToken.length());
    memcpy(state->token.data(), wire.accessToken.data(), wire.accessToken.length());
    state->tokenExpires = Zm::now().sec() + int64_t(wire.expiresIn);
  }
  if (wire.accessToken.mutable_()) ZuClear(wire.accessToken);
  if (response.body.mutable_()) ZuClear(response.body);
  if (!ok) { retry(state); return; }
  if (state->env.provision) {
    state->awaitingProvision = true;
    state->env.onProvision();
    return;
  }
  connectToken(state);
}

static void metadataResult(Agent::State *state, uint64_t generation,
    Zum::ServiceHTTPResponse response)
{
  if (state->stop.load_() || generation != state->authGeneration) return;
  Discovery wire;
  bool ok = response.status == 200 && jsonLoad(response.body, wire) &&
    wire.issuerURL == state->env.issuerURL &&
    tokenURL(state, wire.tokenEndpoint);
  if (response.body.mutable_()) ZuClear(response.body);
  if (!ok) {
    state->tokenPending = false;
    retry(state);
    return;
  }
  state->tokenURL = ZuMv(wire.tokenEndpoint);
  state->httpFn(Zum::ServiceHTTPRequest{
    .method = Zum::ServiceMethod::POST,
    .url = state->tokenURL,
    .authorization = basicAuth(state->env.clientID,
      ZuBSpan{state->env.clientSecret}),
    .contentType = "application/x-www-form-urlencoded",
    .body = "grant_type=client_credentials&scope=Agent"},
    [state, generation](Zum::ServiceHTTPResponse response) mutable {
      // The owned PingHTTP adapter completes on this multiplex's Rx owner.
      tokenResult(state, generation, ZuMv(response));
    });
}

static void requestToken(Agent::State *state)
{
  if (state->stop.load_() || state->tokenPending ||
      state->awaitingProvision || state->link) return;
  state->tokenPending = true;
  auto generation = ++state->authGeneration;
  state->httpFn(Zum::ServiceHTTPRequest{.url = state->metadataURL},
    [state, generation](Zum::ServiceHTTPResponse response) mutable {
      metadataResult(state, generation, ZuMv(response));
    });
}

} // Agent_

Agent::~Agent() { final(); }

bool Agent::init(const AgentCf &cf, AgentEnv env)
{
  ZmAssert_(Engine::state() == ZmEngineState::Stopped);
  if (m_state || !env.issuerURL || !env.clientID || !env.deviceID ||
      !env.wssURL || !env.clientSecret ||
      (env.provision && !env.onProvision) || !cf.reconnMin ||
      cf.reconnMin > cf.reconnMax || !cf.fanoutBatch ||
      cf.telBytes < cf.maxFrame || cf.reqBytes < cf.maxFrame ||
      !cf.idleTimeout || !cf.pingInterval || !cf.closeTimeout)
    return false;
  Zhttp::URL issuerURL{env.issuerURL};
  auto issuerView = issuerURL.url();
  bool loopback = cf.loopbackTest && issuerView.scheme == Zhttp::Scheme::http &&
    (issuerView.host == "localhost" || issuerView.host == "127.0.0.1" ||
      issuerView.host == "::1");
  if (!issuerURL.ok() || (!loopback && issuerView.scheme != Zhttp::Scheme::https) ||
      !issuerView.host || issuerView.hasQuery || issuerView.hasFragment ||
      !issuerView.path) return false;
  Zum::AppIssuerPath issuerPath;
  AgentString issuerSource{issuerView.path};
  if (!ZfURI::loadPath(issuerPath, issuerSource) ||
      issuerPath.oauth2 != "oauth2" || !issuerPath.appID) return false;
  auto state = new State{this, cf, ZuMv(env)};
  state->metadataURL << issuerView.origin();
  ZfURI::savePath(state->metadataURL, Zum::AppOAuthMetadataPath{
    .wellKnown = ".well-known",
    .endpoint = "oauth-authorization-server",
    .oauth2 = "oauth2", .appID = issuerPath.appID});
  if (!Zws::URI::parse(state->uri, state->env.wssURL).ok() ||
      !state->uri.secure() || !state->uri.host || !state->uri.port ||
      !state->uri.target) {
    delete state;
    return false;
  }
  m_state = state;
  return true;
}

void Agent::start_()
{
  if (!m_state) { Engine::started(false); return; }
  ZmAssert_(!m_state->mx && m_credit.load_() == AgentCredit::Closed);
  try {
    m_state->mx = new Agent_::Mx{
      ZiMxParams{}.scheduler([](auto &scheduler) {
        scheduler.nThreads(3)
          .thread(1, [](auto &thread) { thread.name("rx"); thread.isolated(true); })
          .thread(2, [](auto &thread) { thread.name("tx"); thread.isolated(true); })
          .thread(3, [](auto &thread) { thread.name("ztcTel"); thread.isolated(true); });
      }).rxThread(1).txThread(2)};
  } catch (...) {
    Engine::started(false);
    return;
  }
  if (!initRuntime_()) {
    m_state->client.final();
    m_state->http.final();
    delete m_state->mx;
    m_state->mx = nullptr;
    Engine::started(false);
    return;
  }
  m_state->mx->ZmEngine<ZmScheduler>::start([this](bool ok) {
    if (!ok) {
      m_state->client.final();
      m_state->http.final();
      delete m_state->mx;
      m_state->mx = nullptr;
      Engine::started(false);
      return;
    }
    m_state->mx->rxRun([this]() { start_0(); });
  });
}

bool Agent::initRuntime_()
{
  m_state->frameAllocator = m_state->mx->allocator<Zi::IOBufType::App, ZiIOBuf, 1024,
    ZiIOBuf_Align, ZuStringT<"Ztc.Agent.Frame">, AgentCf::MaxFrame>();
  m_state->rxAllocator = m_state->mx->allocator<Zi::IOBufType::App, ZiRxQueue::Node>();
  if (!m_state->frameAllocator || !m_state->rxAllocator) return false;
  // Register both transports before entering an I/O owner callback.
  if (!m_state->http.init(m_state->mx, m_state->env.issuerURL,
      m_state->env.issuerURL, m_state->env.issuerURL, m_state->env.caPath)) return false;
  Zws::Config ws;
  ws.maxMessage = m_state->cf.maxFrame;
  ws.maxQueuedInput = m_state->cf.reqBytes;
  ws.handshakeTimeout = m_state->cf.upgradeTimeout;
  ws.closeTimeout = m_state->cf.closeTimeout;
  ws.pingInterval = m_state->cf.pingInterval;
  ws.pongTimeout = m_state->cf.idleTimeout;
  Zhttp::TLSConfig tls;
  if (m_state->env.caPath) tls.caPath(m_state->env.caPath);
  return m_state->client.init(
    Zhttp::HubConfig{m_state->mx, "1", "2"}, ZuMv(tls),
    Zhttp::Destination{m_state->uri.host, m_state->uri.port, m_state->uri.ipv6Literal}, ws);
}

void Agent::start_0()
{
  m_state->http.start([this](bool ok) {
    m_state->mx->rxRun([this, ok]() {
      if (!ok) { stop_0(true); return; }
      m_state->httpFn = m_state->http.fn();
      start_1();
    });
  });
}

void Agent::start_1()
{
  m_state->client.start([this](bool ok) {
    m_state->mx->rxRun([this, ok]() {
      if (!ok) { stop_0(true); return; }
      start_2();
    });
  });
}

void Agent::start_2()
{
  m_state->telRing.init(ZiRingParams{m_state->env.ring, m_state->cf.telSize}
    .ll(m_state->cf.telLL).spin(m_state->cf.telSpin)
    .timeout(m_state->cf.telTimeout));
  if (m_state->telRing.open(Ring::Read) != Zu::OK ||
      m_state->telRing.attach() != Zu::OK) {
    stop_0(true);
    return;
  }
  // Routing initialization precedes the telemetry producer and public ingress.
  m_state->stop = 0;
  m_state->reconnectDelay = m_state->cf.reconnMin;
  if (m_state->scanDir.open(
      ZiFile::append(ZiFile::tmpDir(), m_state->env.pidDir)) != Zi::OK) {
    start_4(); // A missing publisher registry is an empty inventory.
    return;
  }
  start_3();
}

void Agent::start_3()
{
  unsigned budget = m_state->cf.fanoutBatch;
  while (budget--) {
    Zi::Path name;
    int result = m_state->scanDir.read(name);
    if (result == Zi::EndOfFile) {
      m_state->scanDir.close();
      start_4();
      return;
    }
    if (result != Zi::OK) { stop_0(true); return; }
    unsigned length = name.length();
    if (length <= 4 || length > ZuIDSize + 4) continue;
#ifdef _WIN32
    if (!name.rmatch(L".pid")) continue;
    ZuWSpan stem{name.data(), length - 4};
    auto encoded = ZuUTF<char, wchar_t>::span(stem);
    if (encoded.inLen() != stem.length() || encoded.outLen() > ZuIDSize) continue;
    ZuID id{stem};
#else
    if (!name.rmatch(".pid")) continue;
    ZuCSpan stem{name.data(), length - 4};
    ZuID id{stem};
    if (id != stem) continue;
#endif
    (void)Agent_::addPub(m_state, ZuMv(id));
  }
  m_state->mx->rxRun([this]() { start_3(); });
}

void Agent::start_4()
{
  m_state->telExited = false;
  m_state->mx->run([this]() {
    Agent_::telemetry(m_state);
    m_state->mx->rxRun([this]() { telDone(); });
  }, 3);
  m_credit = 0;
  Agent_::pubGC(m_state);
  m_state->mx->rxRun([state = m_state]() { Agent_::requestToken(state); });
  Engine::started(true);
}

void Agent::stop_()
{
  m_credit |= AgentCredit::Closed;
  m_state->stop = 1;
  m_state->mx->rxRun([this]() { stop_0(false); });
}

void Agent::stop_0(bool failed)
{
  m_state->stop = 1;
  m_state->stopOK = true;
  m_state->mx->del(&m_state->reconnectTimer);
  m_state->mx->del(&m_state->pubGCTimer);
  m_state->scanDir.close();
  m_state->routeGeneration = 0;
  m_state->currentGeneration = 0;
  if (!m_state->telExited) {
    Ring wake{ZiRingParams{m_state->env.ring, 0}};
    if (wake.open(Ring::Write) == Zu::OK) {
      if (void *ptr = wake.tryPush(sizeof(Hdr))) {
	static_cast<Hdr *>(ptr)->length = 0;
	wake.push2(ptr, sizeof(Hdr));
      }
    }
  }
  // The native WebSocket consumer must retire before PingHTTP stops its
  // owned resolver. Its stop includes codec and Rx/Tx completion drainage.
  m_state->client.stop([this, failed](bool ok) {
    m_state->mx->rxRun([this, failed, ok]() {
      m_state->stopOK &= ok;
      m_state->link = nullptr;
      m_state->http.stop([this, failed](bool ok) {
        m_state->mx->rxRun([this, failed, ok]() {
          m_state->stopOK &= ok;
          m_state->childrenDrained = true;
          stop_1(failed);
        });
      });
    });
  });
}

void Agent::telDone()
{
  m_state->telExited = true;
  stop_1(false);
}

void Agent::stop_1(bool failed)
{
  if (!m_state->childrenDrained || !m_state->telExited ||
      m_state->drainPosted || (m_credit.load_() & AgentCredit::Count)) return;
  m_state->drainPosted = true;
  stop_2(failed);
}

void Agent::stop_2(bool failed)
{
  unsigned budget = m_state->cf.fanoutBatch;
  while (budget && m_state->reqs.count_()) {
    Agent_::Reqs::Node *node = nullptr;
    { auto i = m_state->reqs.iter(); node = i(); }
    ZmAssert_(node);
    auto &req = node->val();
    auto legNode = req.pending.shift();
    if (!legNode) legNode = req.legs.shift();
    if (legNode) {
      auto &leg = legNode->val();
      if (leg.active) {
	Request request = req.request;
	request.id = leg.pub->id;
	request.seqNo = leg.seqNo;
	request.subscribe = false;
	(void)Agent_::writeRequest(m_state, leg.pub->ring, Agent_::requestFrame(m_state,
	    request));
      }
      // Both request lists are shadow links. The publisher hash owns storage.
      leg.pub->legs.delNode(static_cast<Agent_::LegHash::Node *>(&leg));
    } else {
      m_state->reqs.delNode(node);
    }
    --budget;
  }
  while (budget && m_state->pubs.count_()) {
    Agent_::Pubs::Node *node = nullptr;
    { auto i = m_state->pubs.iter(); node = i(); }
    ZmAssert_(node && !node->val().legs.count_());
    m_state->pubIdx.del(node->val().id);
    m_state->pubs.delNode(node);
    --budget;
  }
  if (m_state->reqs.count_() || m_state->pubs.count_()) {
    m_state->mx->rxRun([this, failed]() { stop_2(failed); });
    return;
  }
  m_state->mx->rxRun([this, failed]() {
    m_state->mx->txRun([this, failed]() {
      m_state->mx->rxRun([this, failed]() {
        ZmAssert_(!m_state->pendingTelFrames.load_() && !m_state->pendingTelBytes.load_());
        m_state->client.final();
        m_state->httpFn = {};
        m_state->http.final();
        m_state->mx->ZmEngine<ZmScheduler>::stop([this, failed](bool ok) {
          m_state->stopOK &= ok;
          stop_3(failed);
        });
      });
    });
  });
}

void Agent::stop_3(bool failed)
{
  // All workers, including the telemetry slot, have joined. Dispose the
  // multiplex on its existing control thread, which detaches its own handle.
  if (!m_state->telRing.closed()) {
    if (m_state->telRing.rdrID() >= 0) m_state->telRing.detach();
    m_state->telRing.close();
  }
  m_state->rxFrame = nullptr;
  delete m_state->mx;
  m_state->mx = nullptr;
  m_state->childrenDrained = false;
  m_state->drainPosted = false;
  m_state->awaitingProvision = false;
  m_state->tokenPending = false;
  m_state->pubGCID.null();
  if (m_state->token.mutable_()) ZuClear(m_state->token);
  m_state->token.null();
  if (failed) Engine::started(false);
  else Engine::stopped(m_state->stopOK);
}

ZuBSpan Agent::clientSecret() const
{
  return m_state && m_state->awaitingProvision ?
    ZuBSpan{m_state->env.clientSecret} : ZuBSpan{};
}

void Agent::provisioned(bool ok)
{
  uint64_t count;
  do {
    count = m_credit.load_();
    if (count & AgentCredit::Closed) return;
  } while (m_credit.cmpXch(count + 1, count) != count);
  m_state->mx->rxRun([this, ok]() {
    if (!m_state->stop.load_() && m_state->awaitingProvision) {
      m_state->awaitingProvision = false;
      if (ok) {
        m_state->env.provision = false;
        Agent_::connectToken(m_state);
      }
    }
    --m_credit;
    stop_1(false);
  });
}

void Agent::final()
{
  ZmAssert_(Engine::state() == ZmEngineState::Stopped);
  ZmAssert_(!(m_credit.load_() & AgentCredit::Count));
  if (!m_state) return;
  ZmAssert_(!m_state->mx && m_state->telExited && !m_state->link);
  ZmAssert_(!m_state->childrenDrained && !m_state->drainPosted);
  ZmAssert_(!m_state->reqs.count_() && !m_state->pubs.count_());
  delete m_state;
  m_state = nullptr;
}

template <typename Link_>
void Agent::connected(Link_ &link, const Zhttp::ConnectedInfo &)
{
  if (&link != m_state->link.ptr() || m_state->stop.load_()) return;
  uint64_t generation = m_state->nextGeneration++;
  if (!generation) generation = m_state->nextGeneration++;
  m_state->currentGeneration = generation;
  m_state->mx->run([state = m_state, generation]() {
    if (state->stop.load_()) return;
    Agent_::fence(state, 0);
    state->routeGeneration = generation;
    Agent_::inventoryAll(state, generation);
  }, 1);
  m_state->reconnectDelay = m_state->cf.reconnMin;
  m_state->mx->del(&m_state->reconnectTimer);
}

template <typename Link_>
void Agent::disconnected(Link_ &link, bool)
{
  if (&link != m_state->link.ptr()) return;
  auto generation = m_state->currentGeneration.load_();
  if (m_state->currentGeneration.load_() == generation)
    m_state->currentGeneration = 0;
  if (!m_state->stop.load_())
    m_state->mx->run([state = m_state, generation]() {
      if (!state->stop.load_()) Agent_::fence(state, generation);
    }, 1);
  Agent_::linkDown(m_state);
}

template <typename Link_>
void Agent::connectFailed(Link_ &link, bool)
{
  if (&link != m_state->link.ptr()) return;
  Agent_::linkDown(m_state);
}

template <typename Link_>
int Agent::messageStart(Link_ &link, Zws::Opcode::T opcode)
{
  if (&link != m_state->link.ptr()) return -1;
  if (opcode != Zws::Opcode::Binary) return -1;
  m_state->rxFrame = nullptr;
  return 1;
}

template <typename Link_, typename Rx>
int Agent::process(Link_ &link, Rx &rx)
{
  if (&link != m_state->link.ptr()) return -1;
  auto &message = m_state->rxFrame;
  unsigned incoming = rx.length();
  unsigned held = message ? message->length : 0;
  if (incoming > m_state->cf.maxFrame - held) return -1;
  auto alloc = [this]() -> ZmRef<ZiRxQueue::Node> {
    return m_state->rxAllocator->allocBuf();
  };
  while (rx.length()) {
    ZmRef<ZiIOBuf> buf;
    auto n = rx.extract(
      [](ZuBSpan span) -> int64_t { return span.length(); }, alloc, buf);
    if (n <= 0) return -1;
    if (!message) {
      message = ZuMv(buf);
      continue;
    }
    if (message->allocator()->type != Zi::IOBufType::App || message->refCount() > 1) {
      auto assembled = alloc();
      if (!assembled->append(message->cspan())) return -1;
      message = ZuMv(assembled);
    }
    if (!message->append(buf->cspan())) return -1;
  }
  return 1;
}

template <typename Link_>
int Agent::messageEnd(Link_ &link)
{
  if (m_state->stop.load_() || &link != m_state->link.ptr()) return -1;
  auto frame = ZuMv(m_state->rxFrame);
  auto msg = frame ? Ztc::msg(frame->cspan()) : Ztc::MsgView{};
  if (!msg || msgBody(msg).tag() != Body::Request ||
      !m_state->currentGeneration.load_()) {
    link.close(Zws::CloseCode::Protocol);
    return -1;
  }
  auto generation = m_state->currentGeneration.load_();
  frame->owner = m_state;
  m_state->mx->run([frame = ZuMv(frame), generation]() mutable {
    auto state = static_cast<Agent::State *>(frame->owner);
    Agent_::admitRequest(state, ZuMv(frame), generation);
  }, 1);
  return 1;
}

} // Ztc

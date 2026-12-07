//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ztchub daemon entry point

#include <stdlib.h>

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZtcFB.hh>
#include <zof/ZtcMsg.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmEngine.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmQueue.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZfCLI.hh>
#include <zof/ZvCf.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZhttpServer.hh>
#include <zof/ZhttpTransport.hh>
#include <zof/ZrestServer.hh>
#include <zof/Zws.hh>
#include <zof/ZumVaultService.hh>

#include <zof/ztchub_daemon.hh>
#include <zof/ZtcDB.hh>

#include "../../zum/example/pinghttp.hh"

namespace ZtcHub_ {

using Ztc::Protocol;

namespace SSF_ {

struct RawData : public ZmObject {
  Zum::String data;
  RawData &operator =(ZuSpan<uint8_t> value) { data = value; return *this; }
};

struct Reply : public ZmObject { };

struct SessionReply : public Reply {
  Ztc::HubString cookie;
};

template <unsigned Status_>
struct Response : public Zrest::ResBuilder<Response<Status_>, Reply> {
  using Base = Zrest::ResBuilder<Response<Status_>, Reply>;
  enum { Status = Status_, Body = Zrest::BodyPolicy::None };
  using Headers = ZhttpHeaders("cache-control", "content-length");
};
template <unsigned Status_>
struct SessionResponse : public Zrest::ResBuilder<
    SessionResponse<Status_>, SessionReply> {
  using Base = Zrest::ResBuilder<SessionResponse<Status_>, SessionReply>;
  using Base::header;
  enum { Status = Status_, Body = Zrest::BodyPolicy::None };
  using Headers = ZhttpHeaders("cache-control", "content-length",
    "set-cookie");

  template <typename Key, typename L> void header(L &&l) const {
    if constexpr (Key{}() == "cache-control") l("no-store");
    else if constexpr (Key{}() == "set-cookie") {
      if (this->object->cookie) l(this->object->cookie);
    } else Base::template header<Key>(ZuFwd<L>(l));
  }
};
using Responses = ZuTypeList<Response<202>, Response<400>, Response<401>,
  Response<503>>;
using SessionResponses = ZuTypeList<SessionResponse<201>, Response<400>,
  Response<401>, Response<503>>;

struct App;
static ZuCSpan browserPath(App *);
static ZuCSpan ssfPath(App *);
template <typename Impl>
struct Request : public Zrest::ReqParser<Impl, RawData> {
  using Base = Zrest::ReqParser<Impl, RawData>;
  enum { Body = Zrest::BodyPolicy::Raw };
  using Base::header;
  static constexpr uint64_t BodyLimit = 64U<<10;
  using Headers = ZhttpHeaders("authorization", "content-type");
  using Responses = SSF_::Responses;
  App *app = nullptr;
  Ztc::HubString authorization;
  Ztc::HubString contentType;
  void init() { Base::init(); authorization.null(); contentType.null(); }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t> value) {
    if constexpr (Key{}() == "authorization") authorization = value;
    else if constexpr (Key{}() == "content-type") contentType = value;
  }
  template <typename Link> void complete(Link *, bool);
};
struct SSF : public Request<SSF> {
  enum { Exact = 1, Method = Zhttp::Method::POST };
  using Path = ZuStringT<"/ssf">;
};
struct Session : public Request<Session> {
  enum { Exact = 1, Method = Zhttp::Method::POST, Body = Zrest::BodyPolicy::None };
  using Path = ZuStringT<"/session">;
  using Headers = ZhttpHeaders("authorization", "cookie", "origin");
  using Responses = SSF_::SessionResponses;
  using Request<Session>::header;
  Ztc::HubString cookie;
  Ztc::HubString origin;

  void init() {
    Request<Session>::init();
    cookie.null();
    origin.null();
  }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t> value) {
    if constexpr (Key{}() == "authorization") authorization = value;
    else if constexpr (Key{}() == "cookie") cookie = value;
    else if constexpr (Key{}() == "origin") origin = value;
  }
  template <typename Link> void complete(Link *, bool);
};
using Requests = ZuTypeList<SSF, Session>;
ZrestCatalogDerive(Catalog, Requests);
ZrestCatalogImpl(Catalog)

struct Parser : public Zrest::MReqParser<Catalog> {
  using Base = Zrest::MReqParser<Catalog>;

  App	*app = nullptr;

  void init(App &app_) { app = &app_; }
  bool operation(Zhttp::Method::T method, Zhttp::Target &target) {
    auto saved = target.path;
    static uint8_t sessionPath[] = "/session";
    static uint8_t ssfPathValue[] = "/ssf";
    if (target.path == browserPath(app))
      target.path = ZuSpan<uint8_t>{sessionPath, sizeof(sessionPath) - 1};
    else if (target.path == ssfPath(app))
      target.path = ZuSpan<uint8_t>{ssfPathValue,
        sizeof(ssfPathValue) - 1};
    bool ok = Base::operation(method, target);
    target.path = saved;
    if (!ok) return false;
    u.dispatch([this](auto, auto &request) { request.app = app; });
    return true;
  }
};
struct Builder : public ZmObject, public Zrest::MResBuilder<Catalog> { };
using BuilderQ = Zhttp::ResponseQ<Builder, ZuStringT<"Ztc.Hub.SSFReply">>;

struct App : public Zhttp::Server<App, SSF_::Parser, SSF_::BuilderQ,
  Zhttp::Profiles<Zhttp::H1TLS>> {
  using HTTP = Zhttp::Server<App, SSF_::Parser, SSF_::BuilderQ, Zhttp::Profiles<Zhttp::H1TLS>>;
  using Route = Zhttp::Route<BuilderQ::Node>;
  using HTTP::connected;
  using HTTP::disconnected;
  Ztc::Hubd *hub = nullptr;
  Ztc::HubString browserPath;
  Ztc::HubString ssfPath;
  Ztc::HubStrings origins;

  static bool bearer(ZuBSpan authorization) {
    return authorization.length() > 7 &&
      authorization.prefix("Bearer ") == 7;
  }

  void listening(int8_t, uint16_t) { }
  void listenFailed(int8_t, bool) { }
  void connected(int8_t) { }
  void disconnected(int8_t) { }

  template <typename Req>
  static void reply(Route link, unsigned status) {
    ZmRef<Reply> object = new Reply{};
    ZmRef<BuilderQ::Node> response = new BuilderQ::Node{};
    switch (status) {
#define ZTC_SSF_RESPONSE(N) case N: response->template init<Response<N>, Req>(object.ptr()); break
      ZTC_SSF_RESPONSE(202);
      ZTC_SSF_RESPONSE(400);
      ZTC_SSF_RESPONSE(401);
      default: response->template init<Response<503>, Req>(object.ptr()); break;
#undef ZTC_SSF_RESPONSE
    }
    link.send(ZuMv(response));
  }

  template <typename Req>
  static void sessionReply(Route link, unsigned status,
      Ztc::HubString cookie = {}) {
    auto object = ZmRef<SessionReply>{new SessionReply};
    object->cookie = ZuMv(cookie);
    ZmRef<BuilderQ::Node> response = new BuilderQ::Node{};
    switch (status) {
      case 201: response->template init<SessionResponse<201>, Req>(object.ptr()); break;
      case 400: response->template init<Response<400>, Req>(object.ptr()); break;
      case 401: response->template init<Response<401>, Req>(object.ptr()); break;
      default: response->template init<Response<503>, Req>(object.ptr()); break;
    }
    link.send(ZuMv(response));
  }

  template <typename Req, typename Link>
  void request(Link *link, const Req &request, bool ok) {
    if (!ok) return reply<Req>(Route{link, Req::Method}, 400);
    hub->receiveSET(Zum::ServiceSETRequest{
      .authorization = request.authorization,
      .contentType = request.contentType,
      .body = ZuMv(request.object->data)},
      [hold = Route{link, Req::Method}](int error) mutable {
        unsigned status = error == Zum::ServiceError::OK ? 202 :
          error == Zum::ServiceError::Unauthorized ? 401 :
          error == Zum::ServiceError::Unavailable ? 503 : 400;
        reply<Req>(ZuMv(hold), status);
      });
  }

  template <typename Link>
  void session(Link *link, const SSF_::Session &request, bool ok) {
    if (!ok) return sessionReply<SSF_::Session>(Route{link, SSF_::Session::Method}, 400);
    if (!bearer(request.authorization))
      return sessionReply<SSF_::Session>(Route{link, SSF_::Session::Method}, 401);
    bool originOK = false;
    for (auto &origin: origins)
      if (request.origin == origin) { originOK = true; break; }
    if (!originOK)
      return sessionReply<SSF_::Session>(Route{link, SSF_::Session::Method}, 401);
    Ztc::HubString token;
    token << ZuCSpan{request.authorization}.offset(7);
    auto hold = Route{link, SSF_::Session::Method};
    hub->verify(ZuMv(token), [this, hold = ZuMv(hold)](
        int error, Zum::ServicePrincipal principal) mutable {
      auto channel = hold.channel();
      channel->rxRun([this, hold = ZuMv(hold), error,
          principal = ZuMv(principal)]() mutable {
        if (error != Zum::ServiceError::OK) {
          sessionReply<SSF_::Session>(ZuMv(hold), 401);
          return;
        }
        Ztc::HubString cookie;
        if (!hub->createBrowserSession(principal, cookie)) {
          sessionReply<SSF_::Session>(ZuMv(hold), 503);
          return;
        }
        Ztc::HubString header;
        header << "__Host-ztc_session=" << cookie <<
          "; Path=/; Secure; HttpOnly; SameSite=Strict";
        sessionReply<SSF_::Session>(ZuMv(hold), 201, ZuMv(header));
      });
    });
  }
};

static ZuCSpan browserPath(App *app) { return app->browserPath; }
static ZuCSpan ssfPath(App *app) { return app->ssfPath; }

template <typename Impl>
template <typename Link>
void Request<Impl>::complete(Link *link, bool ok) {
  app->request(link, static_cast<const Impl &>(*this), ok);
}

template <typename Link>
void Session::complete(Link *link, bool ok) {
  app->session(link, *this, ok);
}

} // SSF_

static Ztc::HubBuildFn agentFrame(
    const Ztc::RouteInfo &route, Ztc::MsgView message, Ztc::HubFrame backing,
    unsigned maxFrame, bool *valid)
{
  auto bytes = message.get<Ztc::ZfField(Msg, data)>();
  backing->skip = unsigned(bytes.data() - backing->data_());
  backing->length = bytes.length();
  auto payload = ZuMv(backing);
  return Ztc::HubBuildFn{[route, payload = ZuMv(payload), maxFrame, valid](
    Ztc::HubFrame frame, unsigned tailRoom) {
    auto output = Ztc::wrapHubFrame(ZuMv(frame), payload,
      route.subID, route.deviceID, route.agentGeneration, tailRoom);
    if (output && output.length() > maxFrame) { *valid = false; return Ztc::HubPacket{}; }
    return output;
  }};
}

static Ztc::HubBuildFn errorFrame(uint64_t subID, ZuCSpan deviceID,
    uint64_t agentGeneration, Ztc::HubError::T code, ZuCSpan message)
{
  return Ztc::HubBuildFn{[
    subID, deviceID = Ztc::HubString{deviceID}, agentGeneration, code,
    message = Ztc::ErrorMessage{message}
  ](
    Ztc::HubFrame frame, unsigned tailRoom) {
    Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, UINT32_MAX, tailRoom};
    auto nested = builder.startNested();
    auto error = Zfb::save(builder, Ztc::Error{
      Ztc::ErrorMessage{message}, deviceID ? ZuID{deviceID} : ZuID{"inventory"},
      0, int(code)});
    builder.finish(Ztc::saveMsg(builder, nested, Ztc::Body::Error,
      error, subID, deviceID, agentGeneration));
    return Ztc::HubPacket{builder.buf()};
  }};
}

static Ztc::HubBuildFn unsubscribeFrame(const Ztc::RouteInfo &route)
{
  return Ztc::HubBuildFn{[route](
    Ztc::HubFrame frame, unsigned tailRoom) {
    Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, UINT32_MAX, tailRoom};
    auto nested = builder.startNested();
    auto request = Zfb::save(builder,
      Ztc::Request{.seqNo = route.requestSeqNo});
    builder.finish(Ztc::saveMsg(builder, nested,
      Ztc::Body::Request, request));
    return Ztc::HubPacket{builder.buf()};
  }};
}

struct App {
  Ztc::Hubd		*hub = nullptr;
  Ztc::ListenerCf	cf;
  ZmSemaphore		*done = nullptr;
  bool			failed = false;

  struct Egress {
    using FrameQ =
      ZmQueue<ZuTuple<uint64_t, Ztc::HubPacket, bool>,
	ZmQueueHeapID<"Ztc.Hub.Egress">>;

    uint64_t	id;
    uint64_t	sequence = 1;
    FrameQ	control;
    FrameQ	telemetry;
    uint64_t	controlBytes = 0;
    uint64_t	telemetryBytes = 0;
    bool	queued = false;
    bool	failed = false;

    Egress(uint64_t id_) : id{id_} { }
  };
  ZmListDerive(Ready, Egress,
    ZmListNode<Egress, ZmListHeapID<"Ztc.Hub.Egress">>);
  static uint64_t egressID(const Ready::Node &egress) {
    return egress.val().id;
  }
  ZmHashDerive(Egresses, Ready::Node,
    (ZmHashNode<Ready::Node,
      ZmHashKey<egressID,
        ZmHashShadow<ZmHashLock<ZmNoLock>>>>));

  struct LinkState {
    // Pooled transport buffers also serve other owners; they cannot carry
    // this link's queue intrusion. Retain/move their existing shared handles.
    using Pending = ZmQueue<Ztc::HubFrame,
      ZmQueueHeapID<"Ztc.Hub.Pending">>;

    Ztc::HubFrame		frame;
    Pending		pending;
    uint64_t		pendingBytes = 0;
    Egresses		egresses;
    Ready		ready;
    ZmScheduler::Timer	expiry;
    uint64_t		sessionID = 0;
    uint64_t		generation = 0;
    Ztc::HubString	deviceID;
    bool		sending = false;
    Zws::Opcode::T	opcode = Zws::Opcode::Binary;
    bool		agent = false;
    bool		authenticated = false;
    bool		closed = false;
  };

  static uint64_t nextSessionID() {
    static ZmAtomic<uint64_t> next = 1;
    return next.xchAdd(1);
  }

  // Routing queues are Rx-owned. Only one bounded frame per connection is
  // handed to Tx at a time; the Tx queue owns delivery after tx.flush().
  template <typename Link>
  static void pump(ZmRef<Link> hold) {
    auto &state = hold->state();
    if (state.closed || state.sending || !state.ready.count_()) return;
    auto egress = state.ready.shift();
    egress->queued = false;
    if (!egress->control.length() && !egress->telemetry.length()) {
      auto node = static_cast<Egresses::Node *>(
        static_cast<Ready::Node *>(egress));
      [[maybe_unused]] auto removed = state.egresses.delNode(node);
      ZmAssert(removed == node);
      pump(ZuMv(hold));
      return;
    }
    bool control = egress->control.length() &&
      (!egress->telemetry.length() || egress->control.head().template p<0>() <
        egress->telemetry.head().template p<0>());
    auto &queue = control ? egress->control : egress->telemetry;
    auto packet = queue.shift();
    auto frame = ZuMv(packet.template p<1>());
    bool writerOwned = packet.template p<2>();
    if (control) egress->controlBytes -= frame.length();
    else egress->telemetryBytes -= frame.length();
    if (egress->control.length() || egress->telemetry.length()) {
      egress->queued = true;
      state.ready.pushNode(ZuMv(egress).release());
    } else {
      auto node = static_cast<Egresses::Node *>(
        static_cast<Ready::Node *>(egress));
      [[maybe_unused]] auto removed = state.egresses.delNode(node);
      ZmAssert(removed == node);
    }
    state.sending = true;
    auto server = hold->app();
    server->txRun([server, hold = ZuMv(hold), frame = ZuMv(frame), writerOwned]() mutable {
      hold->txStream_([frame = ZuMv(frame), writerOwned](auto &tx) mutable {
	ZuMv(frame).write(tx, writerOwned);
	tx.flush();
      }, Zws::Opcode::Binary);
      server->rxRun([hold = ZuMv(hold)]() mutable {
	auto &state = hold->state();
	state.sending = false;
	pump(ZuMv(hold));
      });
    });
  }

  template <typename Link>
  static Ztc::HubPacket buildFrame(ZmRef<Link> hold, Ztc::HubBuildFn build) {
    Ztc::HubPacket frame;
    hold->channel().streamTx([&frame, &build](auto &lower) {
      // Server frames reserve the two fixed bytes plus the widest payload length.
      unsigned head = lower.headRoom() + sizeof(uint16_t) + sizeof(uint64_t);
      head = (head + Ztc::Builder::Align - 1) & ~(Ztc::Builder::Align - 1);
      auto buf = lower.allocBuf(head);
      // Rx reserves TLS overhead at the head; Tx divides it between head and tail.
      // Preserve enough trailing storage when the detached output changes owners.
      if (buf) frame = build(ZuMv(buf), lower.headRoom() + lower.tailRoom());
    });
    return frame;
  }

  template <typename Link>
  static void enqueue(ZmRef<Link> hold, Ztc::HubBuildFn build) {
    auto frame = buildFrame(hold, ZuMv(build));
    if (frame) enqueue(ZuMv(hold), ZuMv(frame), true);
  }

  template <typename Link>
  static void enqueue(ZmRef<Link> hold, Ztc::HubPacket frame, bool writerOwned) {
    if (!frame) return;
    // All hub routes and listeners share the multiplex Rx owner.
    auto &state = hold->state();
    if (state.closed) return;
    auto msg = frame.message();
    auto type = frame.body().tag();
    bool telemetry = type == Ztc::Body::Telemetry;
    bool completion = type == Ztc::Body::EOS || type == Ztc::Body::Error;
    auto id = msg.get<Ztc::ZfField(Msg, subID)>();
    auto &cf = hold->app()->app()->hub->config();
    auto egress = state.egresses.find(id);
    if (!egress) {
      if (state.egresses.count_() >= cf.subscriptionsPerFrontEnd + 1) {
        state.closed = true;
        hold->close(Zws::CloseCode::Policy);
        return;
      }
      egress = new Egresses::Node{id};
      state.egresses.addNode(egress);
    }
    if (telemetry && egress->failed) return;
    auto &queue = telemetry ? egress->telemetry : egress->control;
    auto &bytes = telemetry ? egress->telemetryBytes : egress->controlBytes;
    auto maxFrames = telemetry ? cf.telemetryFrames : cf.controlFrames;
    auto maxBytes = telemetry ? cf.telemetryBytes : cf.controlBytes;
    // Reserve control capacity for completion/failure, including sample EOS
    // on continuing routes. Route retirement is decided by its lifetime.
    if (!telemetry && !completion) { --maxFrames; maxBytes -= cf.maxFrame; }
    if (queue.length() >= maxFrames || frame.length() > maxBytes ||
        bytes > maxBytes - frame.length()) {
      if (telemetry && id) {
	egress->failed = true;
        queue.clean();
        bytes = 0;
        auto app = hold->app()->app();
	bool removed = false;
        app->hub->removeSubscription(state.sessionID, id,
          [hold, &removed](Ztc::RouteInfo route) mutable {
	    removed = true;
            auto app = hold->app()->app();
            app->hub->sendAgent(route.agentSessionID,
              route.agentGeneration, unsubscribeFrame(route));
            enqueue(hold, errorFrame(route.subID, route.deviceID,
              route.agentGeneration, Ztc::HubError::Overflow,
              "telemetry queue overflow"));
          });
	if (!removed) {
	  // Inventory has its own registry. Stop its stream and report the
	  // overflow even when no ordinary route owns this subscription ID.
	  // The inventory sender may be iterating that registry. Retire it
	  // on the next Rx turn; failed egress rejects the remaining records.
	  hold->app()->rxRun([hold, id]() {
	    hold->app()->app()->hub->appUnsubscribe(hold->state().sessionID, id);
	  });
	  enqueue(hold, errorFrame(id, {}, 0, Ztc::HubError::Overflow,
	    "inventory queue overflow"));
	}
        return;
      }
      state.closed = true;
      hold->close(Zws::CloseCode::Policy);
      return;
    }
    bytes += frame.length();
    queue.push(ZuTuple{egress->sequence++, ZuMv(frame), writerOwned});
    if (!egress->queued) {
      egress->queued = true;
      state.ready.pushNode(static_cast<Ready::Node *>(egress));
    }
    pump(ZuMv(hold));
  }

  template <typename Link>
  static Ztc::HubSendFn sender(ZmRef<Link> hold) {
    return Ztc::HubSendFn{[hold = ZuMv(hold)](
      Ztc::HubPacket frame, Ztc::HubBuildFn build) mutable {
      bool writerOwned = bool(build);
      if (build) frame = buildFrame(hold, ZuMv(build));
      if (frame) enqueue(ZmRef<Link>{hold}, ZuMv(frame), writerOwned);
    }};
  }

  static bool bearer(ZuBSpan authorization) {
    return authorization.length() > 7 && authorization.prefix("Bearer ") == 7;
  }

  void listening(const ZiListenInfo &info) {
    ZiLOG(Info, "Ztc.Hub", ([ip = info.ip, port = info.port](auto &s) {
      s << "listening on (" << ip << ':' << port << ')';
    }));
  }
  void listening() { ZiLOG(Info, "Ztc.Hub", "listening"); }
  void listenFailed(bool) {
    ZiLOG(Error, "Ztc.Hub", "listener failed");
    failed = true;
    if (done) done->post();
  }

  static bool cookieValue(ZuBSpan cookies, Ztc::HubString &value) {
    const ZuCSpan name = "__Host-ztc_session=";
    while (cookies) {
      while (cookies && cookies[0] == ' ') cookies.offset(1);
      int end = cookies.find([](char c) { return c == ';'; });
      auto item = cookies;
      if (end >= 0) item.trunc(unsigned(end));
      if (item.length() > name.length() &&
          item.prefix(name) == int(name.length())) {
        value = item.offset(name.length());
        return bool(value);
      }
      if (end < 0) break;
      cookies.offset(unsigned(end) + 1);
    }
    return false;
  }

  template <typename Link>
  bool accept(Link &link, ZuBSpan, ZuBSpan target, ZuBSpan offered,
      Zws::HandshakeString &selected) {
    if (target != cf.path) return false;
    if (!Zws::subprotocol(offered, Protocol)) return false;
    selected = Protocol;
    if (!bearer(link.authorization()) && !link.cookie()) return false;
    if (!bearer(link.authorization()) && !link.origin()) return false;
    if (link.origin()) {
      for (auto &origin: cf.origins)
        if (link.origin() == origin) return true;
      return false;
    }
    return true;
  }

  template <typename Link>
  int messageStart(Link &link, Zws::Opcode::T opcode) {
    auto &state = link.state();
    if (opcode != Zws::Opcode::Binary) {
      state.closed = true;
      link.close(Zws::CloseCode::Unsupported);
      return -1;
    }
    if ((!state.authenticated || state.pending.length()) &&
	state.pending.length() >= hub->config().controlFrames) {
      link.close(Zws::CloseCode::Policy);
      state.closed = true;
      return -1;
    }
    state.frame = nullptr;
    state.opcode = opcode;
    return 1;
  }

  template <typename Link, typename Rx>
  int process(Link &link, Rx &rx) {
    auto &state = link.state();
    unsigned size = unsigned((state.frame ? state.frame->length : 0) + rx.length());
    if ((!state.authenticated || state.pending.length()) &&
	(size > hub->config().controlBytes ||
	 state.pendingBytes > hub->config().controlBytes - size)) {
      state.closed = true; return -1;
    }
    auto &message = state.frame;
    unsigned incoming = rx.length();
    unsigned held = message ? message->length : 0;
    if (incoming > hub->config().maxFrame - held) { state.closed = true; return -1; }
    auto alloc = []() -> ZmRef<ZiRxQueue::Node> {
      static ZiMultiplex mx{ZiMxParams{}.scheduler(
	[](auto &params) { params.id("Ztc.Hub.Rx"); })};
      static auto allocator = mx.allocator<Zi::IOBufType::App, ZiRxQueue::Node>();
      return allocator->allocBuf();
    };
    while (rx.length()) {
      Ztc::HubFrame buf;
      auto n = rx.extract(
        [](ZuBSpan span) -> int64_t { return span.length(); }, alloc, buf);
      if (n <= 0) { state.closed = true; return -1; }
      if (!message) {
	message = ZuMv(buf);
	continue;
      }
      if (message->allocator()->type != Zi::IOBufType::App || message->refCount() > 1) {
	auto assembled = alloc();
	if (!assembled->append(message->cspan())) { state.closed = true; return -1; }
	message = ZuMv(assembled);
      }
      if (!message->append(buf->cspan())) { state.closed = true; return -1; }
    }
    return 1;
  }

  template <typename Link>
  int messageEnd(Link &link) {
    auto &state = link.state();
    if (!state.authenticated || state.pending.length()) {
      state.pendingBytes += state.frame ? state.frame->length : 0;
      state.pending.push(ZuMv(state.frame));
      return 1;
    }
    auto frame = ZuMv(state.frame);
    return processFrame(link, frame);
  }

  template <typename Link>
  int processFrame(Link &link, const Ztc::HubFrame &frame) {
    auto &state = link.state();
    auto msg = frame ? Ztc::msg(frame->cspan()) : Ztc::MsgView{};
    if (!msg) {
      ZiLOG(Warning, "Ztc.Hub", "invalid Ztc message");
      link.close(Zws::CloseCode::InvalidData);
      return -1;
    }
    auto body = Ztc::msgBody(msg);
    auto subID = msg.get<Ztc::ZfField(Msg, subID)>();
    auto deviceID = msg.get<Ztc::ZfField(Msg, deviceID)>();
    auto agentGen = msg.get<Ztc::ZfField(Msg, agentGen)>();
    if (state.agent) {
      if (body.tag() == Ztc::Body::Request) {
	link.close(Zws::CloseCode::Protocol);
	return -1;
      }
      if (body.tag() == Ztc::Body::Telemetry) {
	auto telemetry = body.get<Ztc::Body::Telemetry>();
	if (telemetry && !telemetry.get<Ztc::ZfField(Telemetry, seqNo)>() && !subID &&
	    !deviceID && !agentGen &&
	    telemetry
	      .get<Ztc::ZfField(Telemetry, value)>().tag() == Ztc::TelemetryBody::Shutdown) {
	  if (!hub->appRemove(state.sessionID, state.generation,
		telemetry.get<Ztc::ZfField(Telemetry, id)>())) {
	    link.close(Zws::CloseCode::Policy);
	    return -1;
	  }
	  return 1;
	}
	if (telemetry && !telemetry.get<Ztc::ZfField(Telemetry, seqNo)>() && !subID &&
	    !deviceID && !agentGen &&
	    telemetry
	      .get<Ztc::ZfField(Telemetry, value)>().tag() == Ztc::TelemetryBody::AppTelemetry) {
	  if (!hub->app(
		state.sessionID, state.generation, telemetry)) {
	    link.close(Zws::CloseCode::Policy);
	    return -1;
	  }
	  return 1;
	}
      }
      // Agent output is correlated by the forwarded sequence number.  The
      // payload is routed below while this link still owns the receive turn.
      uint64_t seqNo = 0;
      switch (body.tag()) {
	case Ztc::Body::Ack:
	  seqNo = body.get<Ztc::Body::Ack>().get<Ztc::ZfField(Ack, seqNo)>();
	  break;
	case Ztc::Body::Telemetry:
	  seqNo = body.get<Ztc::Body::Telemetry>().get<Ztc::ZfField(Telemetry, seqNo)>();
	  break;
	case Ztc::Body::EOS:
	  seqNo = body.get<Ztc::Body::EOS>().get<Ztc::ZfField(EOS, seqNo)>();
	  break;
	case Ztc::Body::Error:
	  seqNo = body.get<Ztc::Body::Error>().get<Ztc::ZfField(Error, seqNo)>();
	  break;
        default: break;
      }
      if (!body.data() || !seqNo ||
	  (deviceID && deviceID != state.deviceID) ||
	  (agentGen && agentGen != state.generation)) {
        link.close(Zws::CloseCode::Protocol);
        return -1;
      }
      Ztc::RouteInfo route;
      // Replies already in flight may arrive after unsubscribe or overflow.
      // Removing one route must not terminate the agent's other streams.
      if (!hub->route(state.sessionID, state.generation, seqNo, route)) return 1;
      if (subID && subID != route.subID) {
        link.close(Zws::CloseCode::Protocol);
        return -1;
      }
      bool valid = true;
      auto output = agentFrame(route, msg, frame, hub->config().maxFrame, &valid);
      if (!output) {
        link.close(Zws::CloseCode::InvalidData);
        return -1;
      }
      // The agent completes a fan-out snapshot only after every source leg.
      // Source-specific failures must leave the other legs routable.
      bool terminal =
	(body.tag() == Ztc::Body::EOS && !route.continuing) ||
	(body.tag() == Ztc::Body::Error &&
	  (!route.fanout || body.get<Ztc::Body::Error>().get<Ztc::ZfField(Error, code)>() ==
	    Ztc::HubError::SnapshotFailed)) ||
	(!route.fanout && body.tag() == Ztc::Body::Ack &&
	  body.get<Ztc::Body::Ack>().get<Ztc::ZfField(Ack, status)>() != Ztc::AckStatus::OK);
      bool sent = hub->sendFrontend(route.frontEndID, ZuMv(output));
      if (!valid) { link.close(Zws::CloseCode::TooLarge); return -1; }
      if (!sent || terminal)
        hub->removeSubscription(route.frontEndID, route.subID,
          [this](Ztc::RouteInfo route) {
            hub->sendAgent(route.agentSessionID, route.agentGeneration,
              unsubscribeFrame(route));
          });
    } else {
      if (body.tag() != Ztc::Body::Request) {
	link.close(Zws::CloseCode::Protocol);
	return -1;
      }
      auto request = body.get<Ztc::Body::Request>();
      auto interval = request.get<Ztc::ZfField(Request, interval)>();
      bool appRequest = Ztc::Hubd::validAppRequest(msg);
      if ((!appRequest && !Ztc::Hubd::validFrontMessage(msg)) ||
	  (interval &&
	    interval < hub->config().minRefreshMS)) {
	link.close(Zws::CloseCode::Protocol);
	return -1;
      }
      if (appRequest) {
	if (!request.get<Ztc::ZfField(Request, subscribe)>()) {
	  hub->appUnsubscribe(state.sessionID, subID);
	  return 1;
	}
	Ztc::HubError::T error = Ztc::HubError::BadReq;
	if (!hub->appSubscribe(
	      state.sessionID, subID, request.get<Ztc::ZfField(Request, interval)>(), error))
	  hub->sendFrontend(state.sessionID, errorFrame(subID, {}, 0,
	    error, error == Ztc::HubError::DuplicateSub ?
	    "duplicate subscription" : "invalid App request"));
	return 1;
      }
      if (!request.get<Ztc::ZfField(Request, subscribe)>()) {
        hub->removeSubscription(state.sessionID,
	  subID, [this](Ztc::RouteInfo route) {
            hub->sendAgent(route.agentSessionID, route.agentGeneration,
              unsubscribeFrame(route));
          });
        return 1;
      }
      uint64_t agent = 0, generation = 0, seqNo = 0;
      Ztc::HubError::T error = Ztc::HubError::BadReq;
      auto requestData = Zfb::handler<Ztc::Request>(request).ctor();
      if (!hub->addSubscription(state.sessionID, subID,
	  deviceID, requestData,
	  agent, generation, seqNo, error)) {
        auto message = error == Ztc::HubError::NoAgent ? "no agent" :
          error == Ztc::HubError::DuplicateSub ? "duplicate subscription" :
          "invalid subscription";
	hub->sendFrontend(state.sessionID, errorFrame(subID,
	  deviceID, generation, error, message));
        return 1;
      }
      auto build = Ztc::HubBuildFn{[requestData = ZuMv(requestData), seqNo](
	Ztc::HubFrame frame, unsigned tailRoom) mutable {
	Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, UINT32_MAX, tailRoom};
	auto nested = builder.startNested();
	requestData.seqNo = seqNo;
	auto request_ = Zfb::save(builder, requestData);
	builder.finish(Ztc::saveMsg(builder, nested, Ztc::Body::Request, request_));
	return Ztc::HubPacket{builder.buf()};
      }};
      if (!hub->sendAgent(agent, generation, ZuMv(build))) {
	hub->removeSubscription(state.sessionID, subID);
	hub->sendFrontend(state.sessionID, errorFrame(subID,
	  deviceID, generation,
          Ztc::HubError::AgentGone, "agent disconnected"));
      }
    }
    return 1;
  }

  template <typename Link>
  void authorize(ZmRef<Link> hold, int error,
      Zum::ServicePrincipal principal) {
    auto server = hold->app();
    server->rxRun([this, hold = ZuMv(hold), error,
        principal = ZuMv(principal)]() mutable {
      auto &state = hold->state();
      if (state.closed) return;
      if (error != Zum::ServiceError::OK) {
        ZiLOG(Warning, "Ztc.Hub", ([error](auto &s) {
          s << "WSS authentication failed error=" << int(error);
        }));
	state.closed = true;
        hold->close(Zws::CloseCode::Policy);
        return;
      }
      state.authenticated = true;
      state.agent = Ztc::Hubd::authorized(principal, "Telemetry");
      if (state.agent) {
        state.deviceID = principal.subject;
        Ztc::HubError::T error = Ztc::HubError::Unauthorized;
        if (!hub->addAgent(state.sessionID, state.deviceID,
            state.generation, principal, sender(hold), error)) {
          hold->close(Zws::CloseCode::Policy);
          state.closed = true;
        } else {
          std::cout << "agent accepted " << state.deviceID << '\n' <<
            std::flush;
        }
      } else {
        if (principal.audience != hub->config().audience ||
            !Ztc::Hubd::authorized(principal, "Request") ||
            !hub->addFrontend(state.sessionID, principal, sender(hold))) {
          ZiLOG(Warning, "Ztc.Hub", "front-end authorization failed");
          hold->close(Zws::CloseCode::Policy);
          state.closed = true;
        }
      }
      if (!state.closed) {
        auto server = hold->app();
        server->mx()->add(&state.expiry, ZuTime{principal.expires},
          ZmScheduler::Update, [hold](auto &&arm) mutable {
            return arm([hold]() mutable {
              hold->state().closed = true;
              hold->close(Zws::CloseCode::Policy);
            });
          }, server->rxThread());
      }
      drain(ZuMv(hold));
    });
  }

  // Yield after each admitted frame; the remaining queue also prevents new
  // authenticated arrivals from overtaking earlier frames.
  template <typename Link>
  static void drain(ZmRef<Link> hold) {
    auto &state = hold->state();
    if (state.closed || !state.pending.length()) return;
    auto frame = state.pending.shift();
    state.pendingBytes -= frame ? frame->length : 0;
    if (hold->app()->app()->processFrame(*hold, frame) < 0) state.closed = true;
    if (state.closed || !state.pending.length()) return;
    auto server = hold->app();
    server->rxRun([hold = ZuMv(hold)]() mutable {
      drain(ZuMv(hold));
    });
  }

  template <typename Link>
  void connected(Link &link, const Zhttp::ConnectedInfo &) {
    auto &state = link.state();
    state.sessionID = nextSessionID();
    state.generation = state.sessionID;
    auto hold = ZmRef<Link>{&link};
    ZuBSpan authorization = link.authorization();
    if (!state.agent && !bearer(authorization)) {
      Ztc::HubString cookie;
      Zum::ServicePrincipal principal;
      if (!cookieValue(link.cookie(), cookie) ||
          !hub->browserPrincipal(cookie, principal)) {
        link.close(Zws::CloseCode::Policy);
        state.closed = true;
        return;
      }
      authorize(ZuMv(hold), Zum::ServiceError::OK, ZuMv(principal));
      return;
    }
    if (!bearer(authorization)) {
      link.close(Zws::CloseCode::Policy);
      state.closed = true;
      return;
    }
    Ztc::HubString token;
    token << authorization.offset(7);
    hub->verify(ZuMv(token), [this, hold = ZuMv(hold)](
        int error, Zum::ServicePrincipal principal) mutable {
      authorize(ZuMv(hold), error, ZuMv(principal));
    });
  }

  template <typename Link>
  void disconnected(Link &link, bool) {
    auto &state = link.state();
    ZiLOG(Info, "Ztc.Hub", ([agent = state.agent](auto &s) {
      s << (agent ? "agent disconnected" : "client disconnected");
    }));
    state.closed = true;
    state.pending.clean();
    state.pendingBytes = 0;
    link.app()->mx()->del(&state.expiry);
    state.egresses.clean();
    state.ready.clean();
    if (!state.authenticated) return;
    if (state.agent) {
      hub->removeAgent(state.sessionID, state.deviceID, state.generation,
        [this](Ztc::RouteInfo route) {
          hub->sendFrontend(route.frontEndID, errorFrame(route.subID,
            route.deviceID, route.agentGeneration, Ztc::HubError::AgentGone,
            "agent disconnected"));
        });
    } else
      hub->removeSession(state.sessionID, [this](Ztc::RouteInfo route) {
        hub->sendAgent(route.agentSessionID, route.agentGeneration,
          unsubscribeFrame(route));
      });
  }
};

class Listener : public ZmHeap<Listener>, public ZmObject, public Zhttp::Hubs {
friend inline ZuStringT<"Ztc.Hub.Listener"> ZmHeapID(Listener *);
public:
  Listener(Ztc::Hubd *hub_, Ztc::ListenerCf cf_, ZmSemaphore *done_) :
    m_hub{hub_}, m_cf{ZuMv(cf_)}, m_done{done_},
    m_app{m_hub, m_cf, m_done},
    m_ssfApp{{}, hub_, m_cf.browserPath, m_hub->config().ssfCallbackPath,
	m_cf.origins},
    m_server{&m_app, ZiIP{m_cf.bind}, m_cf.port} { }

  bool init(ZiMultiplex *mx) {
    Zws::Config ws;
    ws.maxMessage = m_hub->config().maxFrame;
    ws.maxQueuedInput = m_hub->config().telemetryBytes;
    ws.handshakeTimeout = m_hub->config().upgradeTimeout;
    ws.closeTimeout = m_hub->config().closeTimeout;
    ws.pingInterval = m_hub->config().pingInterval;
    ws.pongTimeout = m_hub->config().idleTimeout;
    auto config = Zhttp::TLSConfig{}.certPath(m_cf.cert).keyPath(m_cf.key);
    if (!Zhttp::Hubs::init(m_server, Zhttp::HubConfig{mx, "1", "2"}, config, ws)) {
      m_server.final();
      return false;
    }
    auto ssfConfig = Zhttp::ServerConfig{}.localIP(ZiIP{m_cf.bind})
      .port(m_cf.ssfPort ? m_cf.ssfPort : uint16_t(m_cf.port + 1))
      .idleTimeout(m_hub->config().idleTimeout)
      .retainedBodyMax(m_hub->config().maxFrame)
      .tls(Zhttp::H2Config{}.policy(Zhttp::H2Policy::Disable).tls([this](auto &tls) {
        tls.certPath(m_cf.cert).keyPath(m_cf.key);
      }));
    if (Zhttp::Hubs::init(m_ssfApp, Zhttp::HubConfig{mx, "1", "2"}, ZuMv(ssfConfig)))
      return true;
    m_ssfApp.final();
    return false;
  }
  ~Listener() {
    ZmAssert_(state() == ZmEngineState::Stopped);
    final();
  }
  bool failed() const { return m_app.failed; }

private:
  using Server = Zws::Server<App, Zhttp::H1TLS>;

  Ztc::Hubd			*m_hub;
  Ztc::ListenerCf		m_cf;
  ZmSemaphore			*m_done;
  App				m_app;
  SSF_::App			m_ssfApp;
  Server			m_server;
};

} // namespace ZtcHub_

struct Options {
  Ztc::HubString config{"ztchub.conf"};
  bool help = false;
};

ZfStruct(, (Options, CLI),
  (config, (CLI::Opt<'c'>, CLI::Long<"config">),	String),
  (help, (CLI::Flag<'h'>, CLI::Long<"help">),		Bool));

static ZmSemaphore done;
static void trapped() { done.post(); }

int main(int argc, char **argv)
{
  Options options;
  try {
    argc = ZfCLI::load(options, argc, argv);
  } catch (const ZeException &e) {
    std::cerr << e << '\n';
    return 1;
  }
  if (options.help) {
    std::cout << "Usage: ztchub [-c|--config=PATH]\n";
    return 0;
  }
  if (argc != 1) return 1;

  ZiLog::init("ztchub");
  ZiLog::level(Ze::Info);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();
  struct LogStop { ~LogStop() { ZiLog::stop(); } } logStop;

  try {
    auto loaded = ZvCf::load(options.config);
    Ztc::HubdCf cf;
    ZfCf::handler<Ztc::HubdCf>(loaded.p<1>()).update(cf);
    auto secretEnv = ::getenv("ZUM_CLIENT_SECRET");
    auto callbackEnv = ::getenv("ZUM_SSF_AUTH");
    bool provision = secretEnv || callbackEnv;
    ZumVaultService::Credential credential{cf.issuerURL,
      cf.managementClientID};
    if (provision) {
      if (!secretEnv || !*secretEnv || !callbackEnv || !*callbackEnv) {
        std::cerr << "both service credentials are required\n";
        return 1;
      }
      credential.clientSecret = secretEnv;
      credential.callbackAuth = callbackEnv;
    } else if (ZumVaultService::load(credential)
        .is<ZeException>()) {
      std::cerr << "ztchub service credentials unavailable\n";
      return 1;
    }
    ZiMxParams params;

    params.scheduler([](auto &s) {
      s.nThreads(4)
        .thread(1, [](auto &t) { t.name("rx"); t.isolated(1); })
        .thread(2, [](auto &t) { t.name("tx"); t.isolated(1); })
        .thread(3, [](auto &t) { t.isolated(1); t.name("hubdb"); })
        .thread(4, [](auto &t) { t.isolated(1); t.name("hubstore"); });
    }).rxThread(1).txThread(2);
    ZiMultiplex mx{ZuMv(params)};
    Ztc::Hubd hub;
    Zum::PingHTTP transport;
    if (!transport.init(&mx, cf.issuerURL, cf.managementIssuer,
        cf.managementURL, cf.caPath) ||
        !hub.init(ZuMv(cf), &mx, transport.fn(),
          Zum::Bytes{ZuCSpan{credential.clientSecret}},
	  credential.callbackAuth)) {
      std::cerr << "ztchub initialization/startup failed\n";
      (void)transport.stop();
      mx.stop();
      hub.final();
      transport.final();
      return 1;
    }
    hub.setRefreshRevocationFn([](Zum::RefreshID, int64_t) {
      ZiLOG(Info, "Ztc.Hub", "refresh family revocation received");
      std::cout << "refresh family revocation received\n" << std::flush;
    });
    // Configure all listeners while stopped. Zdb up/down, rather than
    // process-runtime startup, controls this independent aggregate.
    Zhttp::Hubs listeners;
    ZtArray<ZmRef<ZtcHub_::Listener>,
      ZtArrayHeapID<"Ztc.Hub.Listeners">> listenerObjs;
    ZmAtomic<unsigned> listenerFailed = 0;
    bool finished = false;
    auto finish = [
      &hub, &listeners, &listenerObjs, &listenerFailed, &transport, &mx, &finished
    ]() {
      if (finished) return true;
      bool ok = hub.stop();
      for (auto &listener: listenerObjs)
        if (listener->failed()) listenerFailed = 1;
      ok = transport.stop() && ok;
      ok = mx.stop() && ok;
      listeners.final();
      listenerObjs.null();
      hub.final();
      transport.final();
      finished = true;
      return ok;
    };
    ZuGuard cleanup{[&finish]() { (void)finish(); }};
    listenerObjs.size(hub.config().listeners.length());
    for (auto &listenerCf: hub.config().listeners) {
      // Role transitions track each configured listener's pooled state independently.
      ZmRef<ZtcHub_::Listener> listener =
        new ZtcHub_::Listener{ // @z{suppress: allocation_in_loop}
          &hub, listenerCf, &done};
      if (!listener->init(&mx)) {
        std::cerr << "ztchub listener initialization failed\n";
        (void)finish();
        return 1;
      }
      bool added = listeners.add(*listener);
      ZmAssert_(added);
      listenerObjs.push(ZuMv(listener));
    }
    hub.activateFn([&listeners, &listenerFailed](bool active, Ztc::HubCtrlFn complete) {
      auto completed = [active, &listenerFailed, complete = ZuMv(complete)](bool ok) mutable {
        if (!ok) {
          listenerFailed = 1;
          std::cerr << "ztchub listener " << (active ? "activation" : "deactivation") <<
            " failed\n";
          done.post();
        } else if (active) {
          std::cout << "ztchub ready\n" << std::flush;
        }
        complete(ok);
      };
      if (active) listeners.start(ZuMv(completed));
      else listeners.stop(ZuMv(completed));
    });
    if (!mx.start() || !transport.start()) {
      std::cerr << "ztchub runtime startup failed\n";
      (void)finish();
      return 1;
    }
    bool ready = false;
    ZmSemaphore started;
    hub.start([&hub, &ready, &started](bool ok) {
      ready = ok;
      if (!ready) std::cerr << "ztchub startup error=" << hub.startError() << '\n';
      started.post();
    });
    started.wait();
    if (!ready) {
      std::cerr << "ztchub Zum service startup/publication failed\n";
      (void)finish();
      return 1;
    }
    if (provision && ZumVaultService::save(credential).is<ZeException>()) {
      std::cerr << "ztchub credential storage failed\n";
      (void)finish();
      return 1;
    }
    ZmTrap::sigintFn(trapped);
    ZmTrap::trap();
    done.wait();
    ZmTrap::sigintFn(nullptr);
    bool ok = finish();
    return ok && !listenerFailed.load_() ? 0 : 1;
  } catch (const ZeException &e) {
    std::cerr << e << '\n';
    return 1;
  }
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/Zquic.hh>

#include <zof/ZrestClient.hh>
#include <zof/ZrestServer.hh>

#include <zof/ZiMultiplex.hh>
#include <zof/ZiResolver.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZtcHeap.hh>
#include <zof/ZtcQueue.hh>

#include <stdio.h>

#include "ZhttpTestUtil.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

namespace ZrestEndpointTest_ {

struct RequestObject : public ZmObject { };
struct ResponseObject : public ZmObject {
  ZtString<> location;
};
struct BodyObject : public ZmObject {
  ZtString<> value;
};
ZfStruct(, (BodyObject, JSON),
  (value, (Required), String));

struct ServerResponse : public Zrest::ResBuilder<ServerResponse,
    ResponseObject> {
  enum { Status = 200, Body = Zrest::BodyPolicy::Zero };
};
struct ServerUnavailable : public Zrest::ResBuilder<ServerUnavailable,
    ResponseObject> {
  enum { Status = 503, Body = Zrest::BodyPolicy::Zero };
};
struct ServerRedirect : public Zrest::ResBuilder<ServerRedirect,
    ResponseObject> {
  using Base = Zrest::ResBuilder<ServerRedirect, ResponseObject>;
  using Base::header;
  using Headers = ZhttpHeaders("location", "content-length");
  enum { Status = 302, Body = Zrest::BodyPolicy::Raw };
  ZuCSpan bodyObject(const ResponseObject *) const { return "redirect"; }
  template <typename Key, typename L> void header(L &&l) const {
    if constexpr (Key{}() == "location") l(this->object->location);
    else Base::template header<Key>(ZuFwd<L>(l));
  }
};
struct ServerRequest : public Zrest::ReqParser<ServerRequest,
    RequestObject> {
  using Path = ZuStringT<"/ping">;
  using Responses = ZuTypeList<ServerResponse, ServerUnavailable,
    ServerRedirect>;
  enum { Exact = 1 };
};
struct ServerSSE : public Zrest::SSEBuilder<ServerSSE> {
  using Base = Zrest::SSEBuilder<ServerSSE>;
  using Base::header;
  using Headers = ZhttpHeaders("content-type");
  enum { Status = 200, Body = Zrest::BodyPolicy::SSE };
  template <typename Key, typename L> void header(L &&l) const {
    if constexpr (Key{}() == "content-type") l("text/event-stream");
  }
};
struct ServerEvents : public Zrest::ReqParser<ServerEvents,
    RequestObject> {
  using Path = ZuStringT<"/events">;
  using Responses = ZuTypeList<ServerSSE>;
  enum { Exact = 1 };
};
struct ServerRawResponse : public Zrest::ResBuilder<ServerRawResponse,
    BodyObject> {
  enum { Status = 200, Body = Zrest::BodyPolicy::Raw };
  const auto &bodyObject(const BodyObject *object) const {
    return object->value;
  }
};
struct ServerRawRequest : public Zrest::ReqParser<ServerRawRequest,
    BodyObject> {
  using Path = ZuStringT<"/raw">;
  using Responses = ZuTypeList<ServerRawResponse>;
  enum { Method = Zhttp::Method::POST, Exact = 1,
    Body = Zrest::BodyPolicy::Raw };
  auto &bodyObject(BodyObject *object) { return object->value; }
};
struct ServerJSONResponse : public Zrest::ResBuilder<ServerJSONResponse,
    BodyObject> {
  using Base = Zrest::ResBuilder<ServerJSONResponse, BodyObject>;
  using Base::header;
  using Headers = ZhttpHeaders("content-type", "content-length");
  enum { Status = 200, Body = Zrest::BodyPolicy::JSON };
  template <typename Key, typename L> void header(L &&l) const {
    if constexpr (Key{}() == "content-type") l("application/json");
    else Base::template header<Key>(ZuFwd<L>(l));
  }
};
struct ServerJSONRequest : public Zrest::ReqParser<ServerJSONRequest,
    BodyObject> {
  using Path = ZuStringT<"/json">;
  using Responses = ZuTypeList<ServerJSONResponse>;
  enum { Method = Zhttp::Method::POST, Exact = 1,
    Body = Zrest::BodyPolicy::JSON };
};
using ServerRequests = ZuTypeList<ServerRequest, ServerEvents,
  ServerRawRequest, ServerJSONRequest>;
ZrestCatalogDerive(ServerCatalog, ServerRequests);
ZrestCatalogImpl(ServerCatalog)

struct ClientResponse : public Zrest::ResParser<ClientResponse,
    ResponseObject> {
  enum { Status = 200, Body = Zrest::BodyPolicy::Zero };
};
struct ClientUnavailable : public Zrest::ResParser<ClientUnavailable,
    ResponseObject> {
  enum { Status = 503, Body = Zrest::BodyPolicy::Zero };
};
struct ClientRequest : public Zrest::ReqBuilder<ClientRequest,
    RequestObject> {
  using Path = ZuStringT<"/ping">;
  using Responses = ZuTypeList<ClientResponse, ClientUnavailable>;
  enum { Exact = 1 };
};
struct ClientSSE : public Zrest::ResParser<ClientSSE,
    ResponseObject> {
  using Headers = ZhttpHeaders("content-type");
  enum { Status = 200, Body = Zrest::BodyPolicy::SSE };
};
struct ClientEvents : public Zrest::ReqBuilder<ClientEvents,
    RequestObject> {
  using Path = ZuStringT<"/events">;
  using Responses = ZuTypeList<ClientSSE>;
  enum { Exact = 1 };
};
struct ClientPartialEvents : public Zrest::ReqBuilder<ClientPartialEvents,
    RequestObject> {
  using Path = ZuStringT<"/partial-events">;
  using Responses = ZuTypeList<ClientSSE>;
  enum { Exact = 1 };
};
struct ClientRawResponse : public Zrest::ResParser<ClientRawResponse,
    BodyObject> {
  enum { Status = 200, Body = Zrest::BodyPolicy::Raw };
  auto &bodyObject(BodyObject *object) { return object->value; }
};
struct ClientRawRequest : public Zrest::ReqBuilder<ClientRawRequest,
    BodyObject> {
  using Path = ZuStringT<"/raw">;
  using Responses = ZuTypeList<ClientRawResponse>;
  enum { Method = Zhttp::Method::POST, Exact = 1,
    Body = Zrest::BodyPolicy::Raw };
  const auto &bodyObject(const BodyObject *object) const {
    return object->value;
  }
};
struct ClientJSONResponse : public Zrest::ResParser<ClientJSONResponse,
    BodyObject> {
  using Headers = ZhttpHeaders("content-type", "content-length");
  enum { Status = 200, Body = Zrest::BodyPolicy::JSON };
};
struct ClientJSONRequest : public Zrest::ReqBuilder<ClientJSONRequest,
    BodyObject> {
  using Path = ZuStringT<"/json">;
  using Responses = ZuTypeList<ClientJSONResponse>;
  enum { Method = Zhttp::Method::POST, Exact = 1,
    Body = Zrest::BodyPolicy::JSON };
};
using ClientRequests = ZuTypeList<ClientRequest, ClientEvents,
  ClientPartialEvents, ClientRawRequest, ClientJSONRequest>;
ZrestCatalogDerive(ClientCatalog, ClientRequests);
ZrestCatalogImpl(ClientCatalog)

struct App;
using Decoder = Zrest::MReqParser<ServerCatalog>;
using Server = Zrest::Server<App, ServerCatalog, Decoder, Zhttp::AllProfiles>;

struct App {
  using Token = Zrest::Completion<ServerRequest, Server>;
  ZmSemaphore listeningSem;
  ZmSemaphore deferredSem;
  ZmSemaphore observedSem;
  ZmAtomic<unsigned> received = 0;
  ZmAtomic<unsigned> invalid = 0;
  ZmAtomic<unsigned> responseAccepted = 0;
  ZmAtomic<unsigned> deferNext = 0;
  ZmAtomic<unsigned> redirectNext = 0;
  ZmAtomic<unsigned> observeAt = 0;
  ZmAtomic<unsigned> errorAt = 0;
  ZmRef<Token> deferred;
  unsigned port = 0;
  Zhttp::Scheme::T expectedScheme = Zhttp::Scheme::http;

  void listening(int8_t, uint16_t port_) {
    port = port_;
    listeningSem.post();
  }
  void listenFailed(int8_t, bool) { listeningSem.post(); }
  void connected(int8_t) { }
  void disconnected(int8_t) { }

  void request(ServerRequest *, const ServerRequest &request,
      const Zrest::RequestContext &context,
      ZmRef<Token> token) {
    unsigned count = ++received;
    if (!context.ok() || !request.object ||
	context.target != "/ping" ||
	context.scheme != expectedScheme) ++invalid;
    if (deferNext.xch(0)) {
      deferred = ZuMv(token);
      deferredSem.post();
      return;
    }
    bool accepted;
    if (redirectNext.xch(0)) {
      ZmRef<ResponseObject> object = new ResponseObject{};
      object->location = "/ping";
      accepted = token->complete(Zrest::Reply<ServerRedirect>{
	ZuMv(object)});
    } else if (count == errorAt.load_())
      accepted = token->complete(Zrest::Reply<ServerUnavailable>{
	ZmRef<ResponseObject>{new ResponseObject{}}});
    else
      accepted = token->complete(Zrest::Reply<ServerResponse>{
	ZmRef<ResponseObject>{new ResponseObject{}}});
    if (accepted) ++responseAccepted;
    if (count == observeAt.load_()) observedSem.post();
  }

  void request(ServerEvents *, const ServerEvents &,
      const Zrest::RequestContext &context,
      ZmRef<Zrest::Completion<ServerEvents, Server>> token) {
    if (!context.ok()) { ++invalid; return; }
    auto producer = token->producer();
    if (!producer ||
	!producer->emit("first\nline", "one", 100, false) ||
	!producer->emit("second", "two", -1, true)) {
      ++invalid;
      return;
    }
    ServerSSE response;
    response.init(producer);
    if (!token->complete(Zrest::Reply<ServerSSE>{ZuMv(response)}))
      ++invalid;
  }

  void request(ServerRawRequest *, const ServerRawRequest &request,
      const Zrest::RequestContext &context,
      ZmRef<Zrest::Completion<ServerRawRequest, Server>> token) {
    ZmRef<BodyObject> object = request.object;
    if (!context.ok() || !object || object->value != "raw payload")
      ++invalid;
    if (!object) object = new BodyObject{};
    if (!token->complete(Zrest::Reply<ServerRawResponse>{ZuMv(object)}))
      ++invalid;
  }
  void request(ServerJSONRequest *, const ServerJSONRequest &request,
      const Zrest::RequestContext &context,
      ZmRef<Zrest::Completion<ServerJSONRequest, Server>> token) {
    ZmRef<BodyObject> object = request.object;
    if (!context.ok() || !object || object->value != "json payload")
      ++invalid;
    if (!object) object = new BodyObject{};
    if (!token->complete(Zrest::Reply<ServerJSONResponse>{ZuMv(object)}))
      ++invalid;
  }
};

struct ClientApp { };
using Client = Zrest::Client<ClientApp, ClientCatalog, Zhttp::AllProfiles>;
struct Call : public ZmObject {
  ZmSemaphore done;
  ZmAtomic<unsigned> processed = 0;
  ZmAtomic<unsigned> failures = 0;
  ZmAtomic<int> failureCode = -1;
  ZmAtomic<int> httpCode = -1;
  ZmAtomic<unsigned> unavailable = 0;
  ZmAtomic<unsigned> *order = nullptr;
  ZmAtomic<unsigned> ordinal = 0;
  void process(Zrest::Reply<ClientResponse> reply) {
    if (reply.response().object) ++processed;
    if (order) ordinal = ++*order;
    done.post();
  }
  void process(Zrest::Reply<ClientUnavailable> reply) {
    if (reply.response().object) {
      ++processed;
      ++unavailable;
    }
    if (order) ordinal = ++*order;
    done.post();
  }
  void failed() { ++failures; done.post(); }
  void failed(const Zrest::Failure &failure) {
    failureCode = int(failure.code);
    httpCode = int(failure.http.code);
    failed();
  }
};
struct EventCall : public ZmObject {
  ZmSemaphore done;
  ZmAtomic<unsigned> events = 0;
  ZmAtomic<unsigned> completed = 0;
  ZmAtomic<unsigned> failures = 0;
  ZmAtomic<int> failureCode = -1;
  ZmAtomic<int> httpCode = -1;
  ZmAtomic<unsigned> invalid = 0;
  bool receiveSSE(Zhttp::SSEEvent event,
      Zrest::SSEMeta<ClientSSE> meta) {
    unsigned n = ++events;
    if (meta.status != 200 ||
	(n == 1 && (event.data() != "first\nline" || event.id != "one" ||
	  event.retry != 100)) ||
	(n == 2 && (event.data() != "second" || event.id != "two" ||
	  event.retry != -1)) || n > 2) ++invalid;
    return true;
  }
  void process() {
    if (events.load_() != 2) ++invalid;
    ++completed;
    done.post();
  }
  void failed() { ++failures; done.post(); }
  void failed(const Zrest::Failure &failure) {
    failureCode = int(failure.code);
    httpCode = int(failure.http.code);
    failed();
  }
};
struct PartialEventCall : public ZmObject {
  ZmSemaphore done;
  ZmSemaphore received;
  ZmAtomic<unsigned> events = 0;
  ZmAtomic<unsigned> invalid = 0;
  ZmAtomic<unsigned> processed = 0;
  ZmAtomic<unsigned> failures = 0;
  bool receiveSSE(Zhttp::SSEEvent event, Zrest::SSEMeta<ClientSSE> meta) {
    if (event.data() != "ready" || meta.status != 200) ++invalid;
    ++events;
    received.post();
    return true;
  }
  void process() { ++processed; done.post(); }
  void failed() { ++failures; done.post(); }
};
struct BodyCall : public ZmObject {
  ZmSemaphore done;
  ZtString<> expected;
  ZmAtomic<unsigned> processed = 0;
  ZmAtomic<unsigned> failures = 0;
  ZmAtomic<unsigned> invalid = 0;
  void process(Zrest::Reply<ClientRawResponse> reply) {
    if (!reply.response().object ||
	reply.response().object->value != expected) ++invalid;
    ++processed;
    done.post();
  }
  void process(Zrest::Reply<ClientJSONResponse> reply) {
    if (!reply.response().object ||
	reply.response().object->value != expected) ++invalid;
    ++processed;
    done.post();
  }
  void failed() { ++failures; done.post(); }
};

struct BodyResult {
  bool rawAccepted = false;
  bool rawOK = false;
  bool jsonAccepted = false;
  bool jsonOK = false;
};

struct AuditSnapshot {
  uint64_t request = 0;
  uint64_t work = 0;
  uint64_t completion = 0;
  uint64_t response = 0;
  uint64_t input = 0;
  uint64_t sse = 0;
  uint64_t rxPosts = 0;
  uint64_t txPosts = 0;
};

AuditSnapshot audit(ZiMultiplex &mx)
{
  AuditSnapshot result;
  Ztc::HeapMgr::all(Ztc::HeapMgr::AllFn{[&result](Ztc::Heap *heap) {
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    ZuCSpan id{data.id};
    uint64_t n = data.cacheAllocs + data.heapAllocs;
    if (id == "Zrest.Client.Request") result.request += n;
    else if (id == "Zrest.Server.Work") result.work += n;
    else if (id == "Zrest.Completion") result.completion += n;
    else if (id == "Zrest.Server.Response") result.response += n;
    else if (id == "Zrest.Input") result.input += n;
    else if (id == "Zrest.SSE.Buffer") result.sse += n;
  }});
  mx.ZmScheduler::allQueues(Ztc::QueueMgr::AllFn{[&result](Ztc::Queue *queue) {
    Ztc::QueueTelemetry data;
    queue->telemetry(data);
    if (data.type != Ztc::QueueType::Thread) return;
    ZuCSpan id{data.id};
    if (id == "rx") result.rxPosts += data.inCount;
    else if (id == "tx") result.txPosts += data.inCount;
  }});
  return result;
}

BodyResult bodyRoundTrips(Client &client)
{
  BodyResult result;
  ZmRef<BodyObject> rawObject = new BodyObject{};
  rawObject->value = "raw payload";
  ZmRef<BodyCall> raw = new BodyCall{};
  raw->expected = rawObject->value;
  result.rawAccepted = client.call<ClientRawRequest>(0,
    ZuMv(rawObject), raw);
  bool rawFinished = result.rawAccepted &&
    raw->done.timedwait(Zm::now(10)) == 0;
  result.rawOK = rawFinished && raw->processed.load_() == 1 &&
    !raw->failures.load_() && !raw->invalid.load_();

  ZmRef<BodyObject> jsonObject = new BodyObject{};
  jsonObject->value = "json payload";
  ZmRef<BodyCall> json = new BodyCall{};
  json->expected = jsonObject->value;
  result.jsonAccepted = client.call<ClientJSONRequest>(0,
    ZuMv(jsonObject), json);
  bool jsonFinished = result.jsonAccepted &&
    json->done.timedwait(Zm::now(10)) == 0;
  result.jsonOK = jsonFinished && json->processed.load_() == 1 &&
    !json->failures.load_() && !json->invalid.load_();
  return result;
}

struct StreamState {
  ZmSemaphore done;
  ZmAtomic<unsigned> reported = 0;
  ZtString<> body;
  unsigned status = 0;
  bool complete = false;
  bool json = false;

  void report() {
    if (!reported.xch(1)) done.post();
  }
};

template <typename Profile> struct StreamClient;
template <typename Profile> struct StreamPool;
struct StreamRequest : public ZmObject, public Zhttp::ReqBuilder {
  StreamState *state = nullptr;
  uint64_t key() const { return 0; }
  Zhttp::BodyPolicy::T bodyPolicy() const { return Zhttp::BodyPolicy::Stream; }
  template <typename L> void operation(L &&l) const {
    l(Zhttp::Method::POST, [this](auto &&emit) {
      emit([this](auto &tx) { tx << (state->json ? "/json" : "/raw"); });
    });
  }
  template <typename Emit> void body(Emit &&emit) const {
    emit([this](auto &body) {
      if (state->json) {
	body << "{\"value\":\"json ";
	body.flush();
	body << "payload\"}";
      } else {
	body << "raw ";
	body.flush();
	body << "payload";
      }
      return body.flush() ? Zhttp::WriteOutcome::End : Zhttp::WriteOutcome::Abort;
    });
  }
  void connectFailed(bool) { state->report(); }
  void disconnected(bool) { state->report(); }
};
struct StreamParser : public Zhttp::Parser {
  StreamState *state = nullptr;
  void init(StreamRequest &request) { state = request.state; }
  void status(unsigned value) { state->status = value; }
  template <typename Rx> bool body(Rx &rx) {
    return Zhttp::bodyEach(rx, [this](ZuSpan<uint8_t> value) { state->body << value; });
  }
  void complete(Zhttp::Channel *, bool ok) {
    state->complete = ok;
    state->report();
  }
};
using StreamQ = ZmPQueue<StreamRequest, ZmPQueueOverlap<false,
  ZmPQueueNode<StreamRequest, ZmPQueueHeapID<"Zrest.Test.StreamReq">>>>;
template <typename Profile>
using StreamTxQ = ZmPQTx<StreamPool<Profile>, StreamQ, ZmPQTxOrdered<false>>;
template <typename Profile>
struct StreamPool : public ZmHeap<StreamPool<Profile>>,
  public Zhttp::Pool<StreamClient<Profile>, StreamTxQ<Profile>, StreamParser,
    Zhttp::Profiles<Profile>> {
  using Base = Zhttp::Pool<StreamClient<Profile>, StreamTxQ<Profile>, StreamParser,
    Zhttp::Profiles<Profile>>;
  friend inline ZuStringT<"Zrest.Test.StreamPool"> ZmHeapID(StreamPool *);
  StreamQ queue;

  StreamPool(StreamClient<Profile> *app) : Base{app} { }
  StreamQ *txQueue() { return &queue; }
  void archive_(StreamQ::Node *) { }
  ZmRef<StreamQ::Node> retrieve_(uint64_t, uint64_t) { return {}; }
};
template <typename Profile>
struct StreamClient : public Zhttp::Client<StreamClient<Profile>, StreamPool<Profile>> { };

template <typename Profile>
struct StreamProbe {
  using Protocol = Zhttp::ProfileTraits<Profile>::Protocol;
  StreamState state;
  StreamClient<Profile> client;
  ZmRef<StreamQ::Node> request;
  bool inited = false;

  bool init(const Zhttp::HubConfig &hub, uint16_t port, ZuCSpan cert, bool json) {
    state.json = json;
    Zhttp::H2Config tls;
    Zhttp::QUICConfig quic;
    if constexpr (ZuIsSame<Protocol, Zhttp::TLS>{})
      tls.tls([cert](auto &p) { p.caPath(cert); }).policy(Zhttp::H2Policy::Force);
    if constexpr (ZuIsSame<Protocol, Zhttp::QUIC>{})
      quic.caPath(cert).maxIdleTimeout(10000);
    inited = client.init(hub, 1, {}, {}, tls, quic);
    return inited && client.pool(0, Zhttp::Destination{"localhost", port});
  }

  bool run() {
    bool up = inited && client.start();
    if (up) {
      request = new StreamQ::Node{};
      request->state = &state;
      client.send(0, request);
    }
    bool done = request && state.done.timedwait(Zm::now(10)) == 0;
    return done && state.complete && state.status == 200 &&
      (state.json ? state.body.find("\"json payload\"") >= 0 : state.body == "raw payload");
  }
  void final() {
    if (inited) { client.stop(); client.final(); }
  }
};

using StreamResHeaderList = ZhttpHeaders("content-type", "content-length");
ZhttpHdrCatalogDerive(StreamResHeaders, StreamResHeaderList);
ZhttpHdrCatalogImpl(StreamResHeaders)

struct StreamResBuilder : public ZmObject, public Zhttp::ResBuilder {
  using HdrCatalog = StreamResHeaders;
  bool json = false;
  bool events = false;
  bool partial = false;
  ZmSemaphore *partialWritten = nullptr;
  mutable uint64_t bodyLength = 0;

  Zhttp::BodyPolicy::T bodyPolicy() const {
    return events ? Zhttp::BodyPolicy::Fixed : Zhttp::BodyPolicy::Stream;
  }
  Zhttp::Method::T method() const {
    return events || partial ? Zhttp::Method::GET : Zhttp::Method::POST;
  }
  unsigned status() const { return 200; }
  template <typename Key, typename L> void header(L &&l) const {
    if constexpr (Key{}() == "content-type") {
      if (events || partial) l("text/event-stream");
      else if (json) l("application/json");
    } else if constexpr (Key{}() == "content-length") {
      if (events) l(bodyLength);
    }
  }
  template <typename L> void header(L &&) const { }
  bool disconnect() const { return false; }
  template <typename Emit> void body(Emit &&emit) {
    emit([this](auto &body) {
      if (partial) {
	body << "data: ready\n\ndata: unfinished";
	body.flush();
	if (partialWritten) partialWritten->post();
	return Zhttp::WriteOutcome::Stream;
      } else if (events) {
	body << "data: first\ndata: line\nid: one\nretry: 100\n\n"
	  "data: second\nid: two\n\n";
	body.flush();
	bodyLength = body.produced();
      } else if (json) body << "{\"value\":\"json payload\"}";
      else body << "raw payload";
      return Zhttp::WriteOutcome::End;
    });
  }
  void close() { }
};
using StreamResQ = ZmList<StreamResBuilder,
  ZmListNode<StreamResBuilder, ZmListHeapID<"Zrest.Stream.Response">>>;

struct StreamResServer;
struct StreamResParser : public Zhttp::Parser {
  using HdrCatalog = Zhttp::DefltHdrCatalog;
  bool json = false;
  bool events = false;
  bool partial = false;
  ZmSemaphore *partialWritten = nullptr;

  void init(StreamResServer &);
  bool operation(Zhttp::Method::T method, Zhttp::Target &target) {
    json = target.path == "/json";
    events = target.path == "/events";
    partial = target.path == "/partial-events";
    return ((events || partial) && method == Zhttp::Method::GET) ||
      (method == Zhttp::Method::POST &&
	(json || target.path == "/raw"));
  }
  bool bodyInfo(Zhttp::BodyType::T, uint64_t) { return true; }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t>) { }
  template <typename Rx> bool body(Rx &rx) {
    return Zhttp::bodyDrain(rx);
  }
  template <typename Link> void complete(Link *link, bool ok) {
    if (!ok) return;
    ZmRef<StreamResQ::Node> response = new StreamResQ::Node{};
    response->json = json;
    response->events = events;
    response->partial = partial;
    response->partialWritten = partialWritten;
    link->send(ZuMv(response));
  }
  void reset() { json = events = partial = false; }
};

struct StreamResServer : public Zhttp::Server<StreamResServer,
    StreamResParser, StreamResQ, Zhttp::AllProfiles> {
  using Base = Zhttp::Server<StreamResServer, StreamResParser, StreamResQ, Zhttp::AllProfiles>;
  using Base::connected;
  using Base::disconnected;
  ZmSemaphore listeningSem;
  ZmSemaphore partialWritten;
  ZmAtomic<unsigned> listenFailures = 0;
  void listening(int8_t, uint16_t) { listeningSem.post(); }
  void listenFailed(int8_t, bool) {
    ++listenFailures;
    listeningSem.post();
  }
  void connected(int8_t) { }
  void disconnected(int8_t) { }
};

inline void StreamResParser::init(StreamResServer &server) {
  partialWritten = &server.partialWritten;
}

struct StreamResFixture {
  StreamResServer server;
  ClientApp clientApp;
  Client client;
  bool serverInited = false;
  bool clientInited = false;
  bool serverStopped = false;
  bool clientStopped = false;

  struct Result {
    BodyResult body;
    bool eventsAccepted = false;
    bool eventsOK = false;
    bool partialAccepted = false;
    bool partialWritten = false;
    bool partialReceived = false;
    bool partialStopped = false;
    bool partialFinished = false;
    unsigned partialEvents = 0;
    unsigned partialProcessed = 0;
    unsigned partialFailures = 0;
    unsigned partialInvalid = 0;
    bool partialOK = false;
  };

  bool init(const Zhttp::HubConfig &hub, uint16_t port, ZuCSpan cert,
      ZuCSpan key, bool h3, bool h1)
  {
    Zhttp::ServerConfig serverConfig;
    serverConfig.localIP(ZiIP{"127.0.0.1"}).port(port)
      .retainedBytesMax(4096);
    if (h1) serverConfig.tcp();
    else if (h3)
      serverConfig.quic(Zhttp::QUICConfig{}.certPath(cert).keyPath(key)
	.maxIdleTimeout(10000));
    else
      serverConfig.tls(Zhttp::H2Config{}.tls([&cert, &key](auto &tls) {
        tls.certPath(cert).keyPath(key);
      })
	.policy(Zhttp::H2Policy::Force));
    serverInited = server.init(hub, ZuMv(serverConfig));

    Zrest::ClientConfig clientConfig;
    clientConfig.links(1).concurrency(2).linkMax(2)
      .bodyMax(4096).retainedBodyMax(4096)
      .protocol(h3 ? Zhttp::ProtoPolicy::ForceH3 :
	Zhttp::ProtoPolicy::DisableH3)
      .h2Policy(Zhttp::H2Policy::Force).blindH3(h3)
      .secure(!h1).tcp(h1).tls(!h1 && !h3).quic(h3);
    if (h1)
      clientInited = client.init(hub, 1, ZuMv(clientConfig), &clientApp);
    else
      clientInited = client.init(hub, 1, ZuMv(clientConfig), &clientApp,
	Zhttp::TCPConfig{},
	Zhttp::H2Config{}.tls([&cert](auto &tls) {
	  tls.caPath(cert);
	}).policy(Zhttp::H2Policy::Force),
	Zhttp::QUICConfig{}.caPath(cert).maxIdleTimeout(10000));
    return serverInited && clientInited && client.pool(0,
      Zhttp::Destination{h1 ? "127.0.0.1" : "localhost", port, false});
  }

  Result run() {
    if (!serverInited || !server.start() ||
	server.listeningSem.timedwait(Zm::now(10)) != 0 ||
	server.listenFailures.load_() || !clientInited || !client.start()) return {};
    Result result;
    result.body = bodyRoundTrips(client);
    ZmRef<EventCall> events = new EventCall{};
    result.eventsAccepted = client.call<ClientEvents>(0,
      ZmRef<RequestObject>{new RequestObject{}}, events);
    bool finished = result.eventsAccepted &&
      events->done.timedwait(Zm::now(10)) == 0;
    result.eventsOK = finished && events->events.load_() == 2 &&
      events->completed.load_() == 1 && !events->failures.load_() &&
      !events->invalid.load_();
    ZmRef<PartialEventCall> partial = new PartialEventCall{};
    result.partialAccepted = client.call<ClientPartialEvents>(0,
      ZmRef<RequestObject>{new RequestObject{}}, partial);
    result.partialWritten = result.partialAccepted &&
      server.partialWritten.timedwait(Zm::now(10)) == 0;
    result.partialReceived = result.partialWritten &&
      partial->received.timedwait(Zm::now(10)) == 0;
    if (result.partialReceived) {
      clientStopped = client.stop();
      serverStopped = server.stop();
    }
    result.partialStopped = clientStopped && serverStopped;
    result.partialFinished = result.partialReceived &&
      partial->done.timedwait(Zm::now(10)) == 0;
    result.partialEvents = partial->events.load_();
    result.partialProcessed = partial->processed.load_();
    result.partialFailures = partial->failures.load_();
    result.partialInvalid = partial->invalid.load_();
    result.partialOK = result.partialFinished && result.partialStopped &&
      result.partialEvents == 1 && !result.partialInvalid &&
      !result.partialProcessed && result.partialFailures == 1;
    return result;
  }

  void final() {
    if (clientInited) {
      if (!clientStopped) (void)client.stop();
      client.final();
    }
    if (serverInited) {
      if (!serverStopped) (void)server.stop();
      server.final();
    }
  }
};

ZiMxParams mxParams()
{
  return ZiMxParams()

    .scheduler([](auto &scheduler) {
    scheduler.nThreads(2)
      .thread(1, [](auto &thread) {
	thread.name("rx");
	thread.isolated(1);
      })
      .thread(2, [](auto &thread) {
	thread.name("tx");
	thread.isolated(1);
      });
  }).rxThread(1).txThread(2);
}

// HTTP result delivery precedes Tx acknowledgement and Rx request retirement.
// End those continuations before the next phase reuses the admission budget.
void retire(ZiMultiplex &mx)
{
  ZmSemaphore done;
  mx.run([&mx, &done]() {
    mx.run([&mx, &done]() {
      mx.run([&done]() { done.post(); }, mx.rxThread());
    }, mx.txThread());
  }, mx.rxThread());
  done.wait();
}

// Hold the actual response record at the native boundary so retirement can be
// ordered independently of the REST work and transport stop prerequisites.
class CancelChannel : public ZmHeap<CancelChannel>, public ZmObject,
    public Zhttp::Channel {
friend inline ZuStringT<"Zrest.Test.CancelChannel"> ZmHeapID(CancelChannel *);

  static const Zhttp::ChannelOps &channelOps() {
    static const Zhttp::ChannelOps ops{
      .mx = [](const void *ctx) { return static_cast<const CancelChannel *>(ctx)->m_mx; },
      .rxThread = [](const void *ctx) {
	return static_cast<const CancelChannel *>(ctx)->m_mx->rxThread();
      },
      .txThread = [](const void *ctx) {
	return static_cast<const CancelChannel *>(ctx)->m_mx->txThread();
      },
      .disconnect = [](void *ctx) {
	auto channel = static_cast<CancelChannel *>(ctx);
	channel->m_server->disconnected(channel->session());
      },
      .send = [](void *ctx, uint64_t, bool, Zhttp::ResponseRef response) {
	static_cast<CancelChannel *>(ctx)->m_response = ZuMv(response);
      },
      .responseCatalog = [](const void *ctx) -> const Zhttp::CatalogView & {
	return static_cast<const CancelChannel *>(ctx)->m_server->responseCatalog();
      },
      .sequence = [](const void *) { return uint64_t(1); },
      .session = [](const void *ctx) {
	return Zhttp::Session{uintptr_t(ctx), Zhttp::Transport::TCP};
      }};
    return ops;
  }

public:
  CancelChannel(ZiMultiplex *mx, Server *server) :
    Zhttp::Channel{channelOps()}, m_mx{mx}, m_server{server} { bind(this); }

  void complete() {
    auto response = ZuMv(m_response);
    if (response) response->data().completed({Zhttp::ResponseCode::Discarded});
  }

private:
  ZiMultiplex *m_mx;
  Server *m_server;
  Zhttp::ResponseRef m_response;
};

void cancelDrain()
{
  ZuTestScope(cancelDrain);
  ZiMultiplex mx{mxParams()};
  App app;
  Server server;
  Zrest::ServerConfig config;
  Zrest::Limits limits;
  limits.workBatch = 1;
  config.localIP(ZiIP{"127.0.0.1"})
    .port(Zhttp::Test::loopbackPort(20820)).tcp();
  config.limits(limits);
  bool inited = server.init({&mx, "rx", "tx"}, ZuMv(config), &app);
  bool mxUp = mx.start();
  ZuCheck(mxUp);
  if (!mxUp) return;
  bool started = inited && server.start();
  ZuCheck(started);
  if (started) {
    ZmRef<CancelChannel> first = new CancelChannel{&mx, &server};
    ZmRef<CancelChannel> second = new CancelChannel{&mx, &server};
    ZmRef<CancelChannel> tail = new CancelChannel{&mx, &server};
    ZmSemaphore scanned, release, ownerDone, httpDone, stopDone;
    ZmAtomic<unsigned> completions = 0;
    ZmAtomic<unsigned> failures = 0;
    mx.run([&server, &app, first, second, tail, &scanned, &release]() {
      auto admit = [&server](CancelChannel *channel) {
	ServerRequest request;
	request.object = new RequestObject{};
	Zrest::RequestContext context;
	context.target = "/ping";
	context.decoded = true;
	server.admit(ZuMv(request), ZuMv(context),
	  Zhttp::Route<Server::Response>{channel, Zhttp::Method::POST});
      };
      app.deferNext = 1;
      admit(first);
      admit(second);
      admit(tail);
      // The first scan has registered its cursor and queued its next turn.
      // A second disconnect queues behind it; its last admitted Work retires.
      server.disconnected(first->session());
      server.disconnected(second->session());
      tail->complete();
      scanned.post();
      release.wait();
    }, mx.rxThread());
    scanned.wait();
    auto done = [&completions, &failures, &stopDone](bool ok) {
      if (!ok) ++failures;
      if (++completions == 2) stopDone.post();
    };
    server.stop(done);
    server.stop(done);
    using Parser = Zrest::Server_::Parser<Server, Decoder,
      ServerCatalog, Server::Response>;
    using Hub = Zhttp::Server<Server, Parser,
      Zrest::Server_::ResQ<ServerCatalog>, Zhttp::AllProfiles>;
    static_cast<Hub &>(server).stop([&httpDone, &failures](bool ok) {
      if (!ok) ++failures;
      httpDone.post();
    });
    release.post();
    httpDone.wait();
    mx.run([&ownerDone]() { ownerDone.post(); }, mx.rxThread());
    ownerDone.wait();
    ZuCheck(!completions.load_());
    mx.run([second]() { second->complete(); }, mx.rxThread());
    stopDone.wait();
    ZuCheck(completions.load_() == 2 && !failures.load_() &&
      server.state() == ZmEngineState::Stopped && !app.invalid.load_());
    ZuCheck(app.deferred && app.deferred->cancelled());
    app.deferred = nullptr;
    ZuCheck(server.start());
    ZuCheck(server.stop());
  }
  if (inited) { ZuCheck(server.stop()); server.final(); }
  ZuCheck(mx.stop());
}

void multiplexed(bool h3)
{
  ZuTestScope(multiplexed);
  StreamProbe<Zhttp::H2TLS> h2Raw, h2JSON;
  StreamProbe<Zhttp::H3QUIC> h3Raw, h3JSON;
  StreamResFixture responseStream;
  Zhttp::Test::TempDir temp;
  bool tempOK = temp.init(h3 ? "ZrestH3" : "ZrestH2");
  ZuCheck(tempOK);
  if (!tempOK) return;
  ZtString<> cert, key;
  bool certOK = Zhttp::Test::writeLocalhostCert(temp, cert, key);
  ZuCheck(certOK);
  if (!certOK) return;

  ZiMultiplex mx{mxParams()};
  Zhttp::HubConfig hub{&mx, "rx", "tx"};
  uint16_t port = uint16_t(Zhttp::Test::loopbackPort(20810 + h3));
  ZuCheck(port);

  App app;
  app.expectedScheme = Zhttp::Scheme::https;
  app.errorAt = 2;
  Server server;
  Zrest::ServerConfig serverConfig;
  serverConfig.localIP(ZiIP{"127.0.0.1"}).port(port)
    .bodyMax(4096).retainedBodyMax(4096);
  if (h3)
    serverConfig.quic(Zhttp::QUICConfig{}
      .certPath(cert).keyPath(key).maxIdleTimeout(10000));
  else
    serverConfig.tls(Zhttp::H2Config{}.tls([&cert, &key](auto &tls) {
      tls.certPath(cert).keyPath(key);
    }).policy(Zhttp::H2Policy::Force));
  bool serverInited = server.init(hub, ZuMv(serverConfig), &app);
  ZuCheck(serverInited);
  ClientApp clientApp;
  Client client;
  Zrest::ClientConfig clientConfig;
  Zrest::Limits limits;
  limits.maxPending = 2;
  clientConfig.links(1).concurrency(2).linkMax(2)
    .bodyMax(4096).retainedBodyMax(4096)
    .protocol(h3 ? Zhttp::ProtoPolicy::ForceH3 :
      Zhttp::ProtoPolicy::DisableH3)
    .h2Policy(Zhttp::H2Policy::Force).blindH3(h3)
    .secure(true).tcp(false).tls(!h3).quic(h3);
  clientConfig.limits(limits);
  bool clientInited = serverInited && client.init(hub, 1,
    ZuMv(clientConfig), &clientApp, Zhttp::TCPConfig{},
    Zhttp::H2Config{}.tls([&cert](auto &tls) {
      tls.caPath(cert);
    }).policy(Zhttp::H2Policy::Force),
    Zhttp::QUICConfig{}.caPath(cert).maxIdleTimeout(10000));
  ZuCheck(clientInited);
  bool pooled = clientInited && client.pool(0,
    Zhttp::Destination{"localhost", port, false});
  ZuCheck(pooled);
  ZuCheck(h3 ? h3Raw.init(hub, port, cert, false) :
    h2Raw.init(hub, port, cert, false));
  ZuCheck(h3 ? h3JSON.init(hub, port, cert, true) :
    h2JSON.init(hub, port, cert, true));
  ZuCheck(responseStream.init(hub,
    uint16_t(Zhttp::Test::loopbackPort(20820 + h3)), cert, key, h3, false));
  bool mxUp = mx.start();
  ZuCheck(mxUp);
  if (!mxUp) return;
  bool serverUp = serverInited && server.start();
  ZuCheck(serverUp);
  bool listening = serverUp &&
    app.listeningSem.timedwait(Zm::now(10)) == 0;
  ZuCheck(listening && app.port == port);

  bool clientUp = pooled && client.start();
  ZuCheck(clientUp);
  if (clientUp) {
    auto bodyResult = bodyRoundTrips(client);
    ZuCheck(bodyResult.rawAccepted);
    ZuCheck(bodyResult.rawOK);
    ZuCheck(bodyResult.jsonAccepted);
    ZuCheck(bodyResult.jsonOK);
    ZuCheck(h3 ? h3Raw.run() :
      h2Raw.run());
    ZuCheck(h3 ? h3JSON.run() :
      h2JSON.run());
  }
  if (clientUp) {
    auto responseResult = responseStream.run();
    ZuCheck(responseResult.body.rawAccepted && responseResult.body.rawOK);
    ZuCheck(responseResult.body.jsonAccepted && responseResult.body.jsonOK);
    ZuCheck(responseResult.eventsAccepted && responseResult.eventsOK);
    ZuCheck(responseResult.partialWritten && responseResult.partialReceived &&
      responseResult.partialStopped &&
      responseResult.partialFinished);
    ZuCheck(responseResult.partialEvents == 1 &&
      !responseResult.partialInvalid &&
      !responseResult.partialProcessed &&
      responseResult.partialFailures == 1);
    ZuCheck(responseResult.partialAccepted && responseResult.partialOK);
  }

  app.deferNext = 1;
  ZmRef<Call> first = new Call{};
  bool firstAccepted = clientUp && client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, first);
  ZuCheck(firstAccepted);
  bool firstDeferred = firstAccepted &&
    app.deferredSem.timedwait(Zm::now(10)) == 0;
  ZuCheck(firstDeferred && app.deferred && app.deferred->live());

  ZmRef<Call> second = new Call{};
  bool secondAccepted = firstDeferred && client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, second);
  ZuCheck(secondAccepted);
  bool secondFinished = secondAccepted &&
    second->done.timedwait(Zm::now(10)) == 0;
  ZuCheck(secondFinished && second->processed.load_() == 1 &&
    second->unavailable.load_() == 1 && !second->failures.load_());
  ZuCheck(!first->processed.load_() && !first->failures.load_());

  if (secondFinished) retire(mx);

  app.redirectNext = 1;
  ZmRef<Call> redirected = new Call{};
  bool redirectedAccepted = secondFinished && client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, redirected);
  ZuCheck(redirectedAccepted);
  bool redirectedFinished = redirectedAccepted &&
    redirected->done.timedwait(Zm::now(10)) == 0;
  if (!redirectedFinished || redirected->processed.load_() != 1 ||
      redirected->failures.load_() || app.received.load_() != 4)
    ZiLOG(Error, "zrestendpoint", (ZeString{} << "redirect: h3=" << h3 <<
      " finished=" << redirectedFinished << " processed=" << redirected->processed.load_() <<
      " failures=" << redirected->failures.load_() << " received=" << app.received.load_() <<
      " invalid=" << app.invalid.load_() << " failure=" << redirected->failureCode.load_() <<
      " http=" << redirected->httpCode.load_()));
  ZuCheck(redirectedFinished && redirected->processed.load_() == 1 &&
    !redirected->failures.load_() && app.received.load_() == 4);
  ZuCheck(!first->processed.load_() && !first->failures.load_());
  if (redirectedFinished) retire(mx);

  ZmRef<EventCall> events = new EventCall{};
  bool eventAccepted = redirectedFinished && client.call<ClientEvents>(0,
    ZmRef<RequestObject>{new RequestObject{}}, events);
  ZuCheck(eventAccepted);
  bool eventFinished = eventAccepted &&
    events->done.timedwait(Zm::now(10)) == 0;
  if (!eventFinished || events->events.load_() != 2 ||
      events->completed.load_() != 1 || events->failures.load_() ||
      events->invalid.load_())
    ZiLOG(Error, "zrestendpoint", (ZeString{} << "events: h3=" << h3 <<
      " finished=" << eventFinished << " events=" << events->events.load_() <<
      " completed=" << events->completed.load_() << " failures=" << events->failures.load_() <<
      " invalid=" << events->invalid.load_() << " failure=" << events->failureCode.load_() <<
      " http=" << events->httpCode.load_()));
  ZuCheck(eventFinished && events->events.load_() == 2 &&
    events->completed.load_() == 1 && !events->failures.load_() &&
    !events->invalid.load_());
  ZuCheck(!first->processed.load_() && !first->failures.load_());

  if (firstDeferred)
    ZuCheck(app.deferred->complete(Zrest::Reply<ServerResponse>{
      ZmRef<ResponseObject>{new ResponseObject{}}}));
  bool firstFinished = firstDeferred &&
    first->done.timedwait(Zm::now(10)) == 0;
  ZuCheck(firstFinished && first->processed.load_() == 1 &&
    !first->failures.load_());
  app.deferred = nullptr;
  ZuCheck(app.received.load_() == 4 && !app.invalid.load_());

  ZmSemaphore serverDone, clientDone;
  ZmAtomic<int> serverStopOK = -1, clientStopOK = -1;
  if (serverInited) server.stop([&serverStopOK, &serverDone](bool ok) {
    serverStopOK = ok;
    serverDone.post();
  });
  ZuCheck(serverInited &&
    serverDone.timedwait(Zm::now(10)) == 0 && serverStopOK.load_() == 1);
  if (clientInited) client.stop([&clientStopOK, &clientDone](bool ok) {
    clientStopOK = ok;
    clientDone.post();
  });
  ZuCheck(clientInited &&
    clientDone.timedwait(Zm::now(10)) == 0 && clientStopOK.load_() == 1);
  h2Raw.final();
  h2JSON.final();
  h3Raw.final();
  h3JSON.final();
  responseStream.final();
  client.final();
  server.final();
  mx.stop();
}

void h2()
{
  multiplexed(false);
}

void h3()
{
  multiplexed(true);
}

struct RetryCall : public ZmObject {
  ZmSemaphore done;
  ZmAtomic<unsigned> processed = 0;
  ZmAtomic<unsigned> failures = 0;
  ZmAtomic<unsigned> retries = 0;
  ZmAtomic<unsigned> code = unsigned(-1);

  void process(Zrest::Reply<ClientResponse>) {
    ++processed;
    done.post();
  }
  void process(Zrest::Reply<ClientUnavailable>) {
    ++processed;
    done.post();
  }
  void failed(const Zrest::Failure &failure) {
    retries = failure.http.retries;
    code = failure.code;
    ++failures;
    done.post();
  }
};

void retryLimit()
{
  ZuTestScope(retryLimit);
  ZiMultiplex mx{mxParams()};
  Zhttp::HubConfig hub{&mx, "rx", "tx"};
  uint16_t port = uint16_t(Zhttp::Test::loopbackPort(20840));
  ZuCheck(port);
  ClientApp app;
  Client client;
  Zrest::ClientConfig config;
  config.links(1).concurrency(1).linkMax(1)
    .protocol(Zhttp::ProtoPolicy::DisableH3)
    .secure(false).tcp(true).tls(false).quic(false);
  config.maxRetries(2);
  bool inited = client.init(hub, 1, ZuMv(config), &app);
  ZuCheck(inited);
  bool pooled = inited && client.pool(0,
    Zhttp::Destination{"127.0.0.1", port, false});
  ZuCheck(pooled);
  bool mxUp = mx.start();
  ZuCheck(mxUp);
  if (!mxUp) return;
  bool up = pooled && client.start();
  ZuCheck(up);
  ZmRef<RetryCall> call = new RetryCall{};
  bool accepted = up && client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, call);
  ZuCheck(accepted);
  bool finished = accepted && call->done.timedwait(Zm::now(10)) == 0;
  ZuCheck(finished && !call->processed.load_() &&
    call->failures.load_() == 1 && call->retries.load_() == 2 &&
    call->code.load_() == Zrest::Failure::Code::Transport);
  if (inited) {
    ZuCheck(client.stop());
    client.final();
  }
  mx.stop();
}

void call()
{
  ZuTestScopeRT(call);
  StreamProbe<Zhttp::H1TCP> streamRaw, streamJSON;
  StreamResFixture responseStream;
  ZiMultiplex mx{mxParams()}, reuseMx{mxParams()};
  Zhttp::HubConfig hub{&mx, "rx", "tx"};
  uint16_t port = uint16_t(Zhttp::Test::loopbackPort(20800));
  ZuCheckRT(port);

  App app;
  Zrest::Limits invalidLimits;
  invalidLimits.maxPending = 0;
  Server invalidServer;
  Zrest::ServerConfig invalidServerConfig;
  invalidServerConfig.localIP(ZiIP{"127.0.0.1"}).port(port).tcp();
  invalidServerConfig.limits(invalidLimits);
  ZuCheckRT(!invalidServer.init(hub, ZuMv(invalidServerConfig), &app));
  invalidServer.final();
  Server server;
  Zrest::ServerConfig serverConfig;
  serverConfig.localIP(ZiIP{"127.0.0.1"}).port(port)
    .bodyMax(4096).retainedBodyMax(4096).tcp();
  Zrest::Limits serverLimits;
  serverLimits.workBatch = 1;
  serverConfig.limits(serverLimits);
  bool serverInited = server.init(hub, ZuMv(serverConfig), &app);
  ZuCheckRT(serverInited);
  ClientApp clientApp;
  Client invalidClient;
  Zrest::ClientConfig invalidClientConfig;
  invalidClientConfig.links(1).concurrency(1).linkMax(1)
    .protocol(Zhttp::ProtoPolicy::DisableH3)
    .secure(false).tcp(true).tls(false).quic(false);
  invalidClientConfig.limits(invalidLimits);
  ZuCheckRT(!invalidClient.init(hub, 1, ZuMv(invalidClientConfig),
    &clientApp));
  invalidClient.final();
  Client client;
  Zrest::ClientConfig clientConfig;
  Zrest::Limits clientLimits;
  clientLimits.maxPending = 2;
  clientConfig.links(1).concurrency(2).linkMax(2)
    .bodyMax(4096).retainedBodyMax(4096).protocol(Zhttp::ProtoPolicy::DisableH3)
    .secure(false).tcp(true).tls(false).quic(false);
  clientConfig.limits(clientLimits);
  bool clientInited = serverInited &&
    client.init(hub, 1, ZuMv(clientConfig), &clientApp);
  ZuCheckRT(clientInited);
  bool pooled = clientInited && client.pool(0,
    Zhttp::Destination{"127.0.0.1", port, false});
  ZuCheckRT(pooled);
  ZuCheckRT(streamRaw.init(hub, port, {}, false));
  ZuCheckRT(streamJSON.init(hub, port, {}, true));
  ZuCheckRT(responseStream.init(hub,
    uint16_t(Zhttp::Test::loopbackPort(20830)), {}, {}, false, true));
  auto queueAllocator = Zrest::registerSSEAllocator<Zi::IOBufType::TxTCP>(&mx);
  ZuCheckRT(queueAllocator);
  bool mxUp = mx.start();
  ZuCheckRT(mxUp);
  if (!mxUp) return;
  bool serverUp = serverInited && server.start();
  ZuCheckRT(serverUp);
  bool listening = serverUp &&
    app.listeningSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(listening && app.port == port);

  bool clientUp = pooled && client.start();
  ZuCheckRT(clientUp);
  if (clientUp) {
    auto bodyResult = bodyRoundTrips(client);
    ZuCheckRT(bodyResult.rawAccepted);
    ZuCheckRT(bodyResult.rawOK);
    ZuCheckRT(bodyResult.jsonAccepted);
    ZuCheckRT(bodyResult.jsonOK);
    ZuCheckRT(streamRaw.run());
    ZuCheckRT(streamJSON.run());
  }
  if (clientUp) {
    auto responseResult = responseStream.run();
    ZuCheckRT(responseResult.body.rawAccepted && responseResult.body.rawOK);
    ZuCheckRT(responseResult.body.jsonAccepted && responseResult.body.jsonOK);
    ZuCheckRT(responseResult.eventsAccepted && responseResult.eventsOK);
    ZuCheckRT(responseResult.partialWritten && responseResult.partialReceived &&
      responseResult.partialStopped &&
      responseResult.partialFinished);
    ZuCheckRT(responseResult.partialEvents == 1 &&
      !responseResult.partialInvalid &&
      !responseResult.partialProcessed &&
      responseResult.partialFailures == 1);
    ZuCheckRT(responseResult.partialAccepted && responseResult.partialOK);
  }

  auto auditBefore = audit(mx);
  ZmRef<Call> result = new Call{};
  bool accepted = clientUp && client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, result);
  ZuCheckRT(accepted);
  bool finished = accepted &&
    result->done.timedwait(Zm::now(10)) == 0;
  if (!finished || result->processed.load_() != 1 ||
      result->failures.load_())
    ZiLOG(Error, "zrestendpoint", (ZeString{} << "endpoint: responseAccepted=" <<
      app.responseAccepted.load_() << " queued=" << server.queuedResponses() <<
      " buildFailures=" << server.responseBuildFailures() <<
      " transportFailures=" << server.transportFailures() <<
      " processed=" << result->processed.load_() << " failures=" << result->failures.load_()));
  ZuCheckRT(finished);
  ZuCheckRT(result->processed.load_() == 1 &&
    !result->failures.load_());
  ZuCheckRT(app.received.load_() == 1 && !app.invalid.load_());
  auto auditAfter = audit(mx);
  if (finished) {
    ZuCheckRT(auditAfter.request == auditBefore.request + 1 &&
      auditAfter.work == auditBefore.work + 1 &&
      auditAfter.completion == auditBefore.completion + 1 &&
      auditAfter.response == auditBefore.response + 1);
    ZuCheckRT(auditAfter.input == auditBefore.input &&
      auditAfter.sse == auditBefore.sse);
    ZuCheckRT(auditAfter.rxPosts > auditBefore.rxPosts &&
      auditAfter.txPosts > auditBefore.txPosts);
    ZuTestUtil::log("zrest ping: Rx posts=",
      auditAfter.rxPosts - auditBefore.rxPosts,
      " Tx posts=", auditAfter.txPosts - auditBefore.txPosts,
      " REST request/work/token/response allocations=",
      auditAfter.request - auditBefore.request, "/",
      auditAfter.work - auditBefore.work, "/",
      auditAfter.completion - auditBefore.completion, "/",
      auditAfter.response - auditBefore.response);
  }

  app.deferNext = 1;
  ZmRef<Call> deferred = new Call{};
  bool deferredAccepted = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, deferred);
  ZuCheckRT(deferredAccepted);
  bool admitted = deferredAccepted &&
    app.deferredSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(admitted && app.deferred && app.deferred->live());
  if (admitted) {
    ZuCheckRT(app.deferred->complete(Zrest::Reply<ServerResponse>{
      ZmRef<ResponseObject>{new ResponseObject{}}}));
    ZuCheckRT(!app.deferred->complete(Zrest::Reply<ServerResponse>{
      ZmRef<ResponseObject>{new ResponseObject{}}}));
  }
  bool deferredFinished = admitted &&
    deferred->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(deferredFinished);
  ZuCheckRT(deferred->processed.load_() == 1 &&
    !deferred->failures.load_());
  ZmAtomic<int> lateAccepted = -1;
  ZmSemaphore lateDone;
  ZmRef<App::Token> lateToken = app.deferred;
  mx.run([lateToken, &lateAccepted, &lateDone]() {
    lateAccepted = lateToken->complete(Zrest::Reply<ServerResponse>{
      ZmRef<ResponseObject>{new ResponseObject{}}});
    lateDone.post();
  }, mx.sid("tx"));
  ZuCheckRT(lateDone.timedwait(Zm::now(10)) == 0 &&
    lateAccepted.load_() == 0 && deferred->processed.load_() == 1 &&
    !deferred->failures.load_());
  ZuCheckRT(app.received.load_() == 2 && !app.invalid.load_());
  app.deferred = nullptr;

  app.redirectNext = 1;
  ZmRef<Call> redirected = new Call{};
  bool redirectedAccepted = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, redirected);
  ZuCheckRT(redirectedAccepted);
  bool redirectedFinished = redirectedAccepted &&
    redirected->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(redirectedFinished);
  ZuCheckRT(redirected->processed.load_() == 1 &&
    !redirected->failures.load_());
  ZuCheckRT(app.received.load_() == 4 && !app.invalid.load_());
  if (redirectedFinished) retire(mx);

  unsigned reverseEnd = app.received.load_() + 2;
  app.observeAt = reverseEnd;
  app.errorAt = reverseEnd;
  app.deferNext = 1;
  ZmAtomic<unsigned> order = 0;
  ZmRef<Call> first = new Call{}, second = new Call{};
  first->order = second->order = &order;
  bool firstAccepted = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, first);
  bool secondAccepted = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, second);
  ZuCheckRT(firstAccepted && secondAccepted);
  bool firstDeferred = firstAccepted &&
    app.deferredSem.timedwait(Zm::now(10)) == 0;
  bool secondObserved = secondAccepted &&
    app.observedSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(firstDeferred && secondObserved);
  ZuCheckRT(!first->processed.load_() && !first->failures.load_() &&
    !second->processed.load_() && !second->failures.load_());
  ZmRef<Call> refused = new Call{};
  bool transferred = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, refused);
  ZuCheckRT(transferred);
  bool limited = transferred &&
    refused->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(limited && !refused->processed.load_() &&
    refused->failures.load_() == 1);
  if (firstDeferred)
    ZuCheckRT(app.deferred->complete(Zrest::Reply<ServerResponse>{
      ZmRef<ResponseObject>{new ResponseObject{}}}));
  bool firstFinished = firstDeferred &&
    first->done.timedwait(Zm::now(10)) == 0;
  bool secondFinished = secondObserved &&
    second->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(firstFinished && secondFinished);
  ZuCheckRT(first->processed.load_() == 1 &&
    second->processed.load_() == 1 &&
    !first->unavailable.load_() && second->unavailable.load_() == 1 &&
    first->ordinal.load_() == 1 && second->ordinal.load_() == 2);
  ZuCheckRT(app.received.load_() == reverseEnd && !app.invalid.load_());
  app.deferred = nullptr;
  if (firstFinished && secondFinished) retire(mx);

  ZmRef<EventCall> events = new EventCall{};
  bool eventAccepted = client.call<ClientEvents>(0,
    ZmRef<RequestObject>{new RequestObject{}}, events);
  ZuCheckRT(eventAccepted);
  bool eventFinished = eventAccepted &&
    events->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(eventFinished);
  ZuCheckRT(events->events.load_() == 2 &&
    events->completed.load_() == 1 &&
    !events->failures.load_() && !events->invalid.load_() &&
    !app.invalid.load_());
  if (eventFinished) retire(mx);

  ZmSemaphore entered, release;
  mx.run([&entered, &release]() {
    entered.post();
    release.wait();
  }, mx.sid("rx"));
  bool ingressBlocked = entered.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(ingressBlocked);
  ZmRef<Call> queued1 = new Call{}, queued2 = new Call{};
  ZmRef<Call> ingressRefused = new Call{};
  bool queuedFirst = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, queued1);
  bool queuedSecond = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, queued2);
  bool rejectedIngress = !client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, ingressRefused);
  ZuCheckRT(queuedFirst && queuedSecond && rejectedIngress);
  ZuCheckRT(!ingressRefused->processed.load_() &&
    !ingressRefused->failures.load_());
  release.post();
  bool queuedFinished = queuedFirst && queuedSecond &&
    queued1->done.timedwait(Zm::now(10)) == 0 &&
    queued2->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(queuedFinished && queued1->processed.load_() == 1 &&
    queued2->processed.load_() == 1 && !queued1->failures.load_() &&
    !queued2->failures.load_());
  if (queuedFinished) retire(mx);
  ZmRef<Call> recovered = new Call{};
  bool recoveredAccepted = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, recovered);
  bool recoveredFinished = recoveredAccepted &&
    recovered->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(recoveredFinished && recovered->processed.load_() == 1 &&
    !recovered->failures.load_());
  if (recoveredFinished) retire(mx);

  Zrest::Limits queueLimits;
  queueLimits.maxQueue = 1;
  ZmRef<Zrest::SSEProducer> bounded = new Zrest::SSEProducer{
    &mx, mx.sid("tx"), queueLimits, queueAllocator};
  ZuCheckRT(bounded->emit("first"));
  ZmSemaphore queueEnqueued;
  mx.run([&queueEnqueued]() { queueEnqueued.post(); }, mx.sid("tx"));
  ZuCheckRT(queueEnqueued.timedwait(Zm::now(10)) == 0);
  ZuCheckRT(!bounded->emit("second") && bounded->failed());
  ZmSemaphore queueDrained;
  mx.run([&queueDrained]() { queueDrained.post(); }, mx.sid("tx"));
  ZuCheckRT(queueDrained.timedwait(Zm::now(10)) == 0 &&
    !bounded->queued() && !bounded->queuedBytes());
  bounded = nullptr;

  queueLimits.maxQueueBytes = 8;
  ZmRef<Zrest::SSEProducer> byteBounded = new Zrest::SSEProducer{
    &mx, mx.sid("tx"), queueLimits, queueAllocator};
  ZuCheckRT(!byteBounded->emit("a") && byteBounded->failed());
  ZmSemaphore byteDrained;
  mx.run([&byteDrained]() { byteDrained.post(); }, mx.sid("tx"));
  ZuCheckRT(byteDrained.timedwait(Zm::now(10)) == 0 &&
    !byteBounded->queued() && !byteBounded->queuedBytes());
  byteBounded = nullptr;

  unsigned responseBeforeStop = app.responseAccepted.load_();
  app.observeAt = app.received.load_() + 2;
  app.errorAt = app.observeAt.load_();
  app.deferNext = 1;
  ZmRef<Call> stopped = new Call{};
  bool stoppedAccepted = client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, stopped);
  ZuCheckRT(stoppedAccepted);
  bool stopDeferred = stoppedAccepted &&
    app.deferredSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(stopDeferred && app.deferred && app.deferred->live());
  ZmRef<Call> behind = new Call{};
  bool behindAccepted = stopDeferred && client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, behind);
  ZuCheckRT(behindAccepted);
  bool behindQueued = behindAccepted &&
    app.observedSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(behindQueued &&
    app.responseAccepted.load_() == responseBeforeStop + 1 &&
    !stopped->processed.load_() &&
    !behind->processed.load_() && !behind->failures.load_());
  if (serverInited) {
    ZmSemaphore held, release, ownerDone, stopDone;
    ZmAtomic<unsigned> completions = 0;
    ZmAtomic<unsigned> failures = 0;
    mx.run([&held, &release]() { held.post(); release.wait(); }, mx.sid("tx"));
    held.wait();
    auto done = [&completions, &failures, &stopDone](bool ok) {
      if (!ok) ++failures;
      if (++completions == 2) stopDone.post();
    };
    server.stop(done);
    server.stop(done);
    mx.run([&ownerDone]() { ownerDone.post(); }, mx.sid("rx"));
    ownerDone.wait();
    ZuCheckRT(!completions.load_());
    release.post();
    stopDone.wait();
    ZuCheckRT(completions.load_() == 2 && !failures.load_() &&
      server.state() == ZmEngineState::Stopped);
  }
  if (stopDeferred) {
    ZuCheckRT(!app.deferred->live() && app.deferred->cancelled());
    ZuCheckRT(!app.deferred->complete(Zrest::Reply<ServerResponse>{
      ZmRef<ResponseObject>{new ResponseObject{}}}));
  }
  bool stoppedFinished = stoppedAccepted &&
    stopped->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(stoppedFinished);
  ZuCheckRT(!stopped->processed.load_() &&
    stopped->failures.load_() == 1);
  bool behindFinished = behindQueued &&
    behind->done.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(behindFinished && !behind->processed.load_() &&
    behind->failures.load_() == 1);
  app.deferred = nullptr;

  if (clientInited) ZuCheckRT(client.stop());
  ZmRef<Call> refusedAfterStop = new Call{};
  ZuCheckRT(!client.call<ClientRequest>(0,
    ZmRef<RequestObject>{new RequestObject{}}, refusedAfterStop) &&
    !refusedAfterStop->processed.load_() &&
    !refusedAfterStop->failures.load_());
  app.errorAt = 0;
  app.observeAt = 0;
  app.deferNext = 0;
  app.redirectNext = 0;
  bool retainedServer = serverInited && server.start();
  bool retainedListening = retainedServer &&
    app.listeningSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(retainedListening);
  bool retainedClient = clientInited && retainedListening && client.start();
  ZuCheckRT(retainedClient);
  if (retainedClient) {
    ZuCheckRT(client.start());
    ZmRef<Call> fresh = new Call{};
    bool accepted = client.call<ClientRequest>(0,
      ZmRef<RequestObject>{new RequestObject{}}, fresh);
    bool completed = accepted && fresh->done.timedwait(Zm::now(10)) == 0;
    ZuCheckRT(completed && fresh->processed.load_() == 1 && !fresh->failures.load_());
  }
  if (clientInited) {
    ZuCheckRT(client.stop());
    ZuCheckRT(client.stop());
    client.final();
  }
  if (serverInited) {
    ZuCheckRT(server.stop());
    ZuCheckRT(server.stop());
    server.final();
  }
  streamRaw.final();
  streamJSON.final();
  responseStream.final();
  mx.stop();
  Zhttp::HubConfig reuseHub{&reuseMx, "rx", "tx"};
  Zrest::ServerConfig reuseServerConfig;
  reuseServerConfig.localIP(ZiIP{"127.0.0.1"}).port(port)
    .bodyMax(4096).retainedBodyMax(4096).tcp();
  bool serverReused = server.init(reuseHub, ZuMv(reuseServerConfig), &app);
  ZuCheckRT(serverReused);
  Zrest::ClientConfig reuseClientConfig;
  reuseClientConfig.links(1).concurrency(2).linkMax(2)
    .bodyMax(4096).retainedBodyMax(4096).protocol(Zhttp::ProtoPolicy::DisableH3)
    .secure(false).tcp(true).tls(false).quic(false);
  reuseClientConfig.limits(clientLimits);
  bool clientReused = serverReused &&
    client.init(reuseHub, 1, ZuMv(reuseClientConfig), &clientApp);
  ZuCheckRT(clientReused);
  bool clientReusedPool = clientReused && client.pool(0,
    Zhttp::Destination{"127.0.0.1", port, false});
  bool serverRestarted = clientReusedPool && reuseMx.start() && server.start() &&
    app.listeningSem.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(serverRestarted);
  bool clientRestarted = serverRestarted && client.start();
  ZuCheckRT(clientRestarted);
  if (clientRestarted) {
    ZmRef<Call> reused = new Call{};
    bool reuseAccepted = client.call<ClientRequest>(0,
      ZmRef<RequestObject>{new RequestObject{}}, reused);
    ZuCheckRT(reuseAccepted);
    bool reuseFinished = reuseAccepted &&
      reused->done.timedwait(Zm::now(10)) == 0;
    ZuCheckRT(reuseFinished && reused->processed.load_() == 1 &&
      !reused->failures.load_());
  }
  if (clientReused) { ZuCheckRT(client.stop()); client.final(); }
  if (serverReused) { ZuCheckRT(server.stop()); server.final(); }

  ZiResolver::stop();
  ZiResolver::final();
  reuseMx.stop();
}

} // ZrestEndpointTest_

int main(int argc, char **argv)
{
  ZuTestUtil::parse(argc, argv);
  ZiTest::init("zrestendpoint");
  ZuTestMain();
  ZuTestCall(ZrestEndpointTest_::h2);
  ZuTestCall(ZrestEndpointTest_::h3);
  ZuTestCall(ZrestEndpointTest_::retryLimit);
  ZuTestCall(ZrestEndpointTest_::call);
  ZuTestCall(ZrestEndpointTest_::cancelDrain);
  return 0;
}

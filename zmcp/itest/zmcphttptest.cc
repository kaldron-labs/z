//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuBox.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuObject.hh>
#include <zof/ZuRef.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>

#include <zof/ZiMultiplex.hh>
#include <zof/Zquic.hh>
#include <zof/ZhttpNative.hh>

#include <zof/ZmcpClient.hh>
#include <zof/ZmcpServer.hh>

#include "../../zquic/test/ZquicInteropTest.hh"

#include "zmcpitestports.hh"

#include "zmcpitestbatch.hh"

using namespace ZuTestUtil;

struct EchoReq { int value = 0; };
struct EchoResult { int value = 0; };
ZfStruct(, (EchoReq, JSON),
  (value, (Ctor<0>, Required),		Int32));
ZfStruct(, (EchoResult, JSON),
  (value, (Ctor<0>, Required),		Int32));

struct EchoOK : public Zmcp::Response {
  using Body = EchoResult;
};
struct Echo : public Zmcp::Request {
  using Object = EchoReq;
  using OperationID = ZuStringT<"echoValue">;
  using ToolID = ZuStringT<"echo">;
  using Responses = ZuTypeList<EchoOK>;
};
struct EchoStream : public Zmcp::Request {
  using Object = EchoReq;
  using OperationID = ZuStringT<"echoStreamValue">;
  using ToolID = ZuStringT<"echo_stream">;
  using Responses = ZuTypeList<EchoOK>;
  enum { ResponseBody = Zjrpc::BodyPolicy::SSE };
};
using Catalog = ZuTypeList<Echo, EchoStream>;

struct TransportContext : public ZmHeap<TransportContext>, public ZuObject {
friend inline ZuStringT<"ZmcpITest.Transport"> ZmHeapID(TransportContext *);

  uintptr_t id;

  TransportContext(uintptr_t id_) : id{id_} { }
};

struct SessionContext : public ZmHeap<SessionContext>, public ZuObject {
friend inline ZuStringT<"ZmcpITest.Session"> ZmHeapID(SessionContext *);
};

struct StreamContext : public ZmHeap<StreamContext>, public ZuObject {
friend inline ZuStringT<"ZmcpITest.Stream"> ZmHeapID(StreamContext *);
};

struct App {
  using Headers = ZhttpHeaders("authorization");
  using Authorization = ZuStringT<"authorization">;

  ZiMultiplex *mx = nullptr;
  ZmSemaphore listening_;
  ZmSemaphore cancelled_;
  ZmSemaphore called_;
  ZmSemaphore sessionClosed_;
  ZmFn<bool()> complete_;
  ZmFn<bool()> complete1;
  ZmFn<bool()> complete2;
  unsigned failures = 0;
  unsigned cancellations = 0;
  unsigned transportOpens = 0;
  unsigned transportCloses = 0;
  unsigned sessionOpens = 0;
  unsigned sessionCloses = 0;
  unsigned streamOpens = 0;
  unsigned streamCloses = 0;
  unsigned modernContexts = 0;
  unsigned legacyContexts = 0;
  unsigned authorizedCalls = 0;

  ZuRef<TransportContext> open(
      Zmcp::TransportTag, Zhttp::Session session) {
    ++transportOpens;
    return new TransportContext{session.id};
  }
  ZuRef<SessionContext> open(
      Zmcp::SessionTag, bool stdio, ZuCSpan id) {
    if (!stdio && id) ++sessionOpens;
    return new SessionContext{};
  }
  ZuRef<StreamContext> open(
      Zmcp::StreamTag, const Zmcp::Context &context) {
    if (context.transport<TransportContext>()) ++streamOpens;
    return new StreamContext{};
  }
  void close(Zmcp::TransportTag, TransportContext *) {
    ++transportCloses;
  }
  void close(Zmcp::SessionTag, SessionContext *) {
    ++sessionCloses;
    sessionClosed_.post();
  }
  void close(Zmcp::StreamTag, StreamContext *) { ++streamCloses; }

  bool origin(ZuCSpan) const { return true; }
  void listening(int, unsigned) { listening_.post(); }
  void listenFailed(int, bool) { ++failures; listening_.post(); }
  void connected(int) { }
  void disconnected(int) { }

  template <typename Req, typename Completion>
  void tool(
      Req *, const EchoReq &request, const auto &headers,
      const Zmcp::Context &context, Completion completion) {
    if (!mx->invoked(mx->rxThread())) ++failures;
    auto authorization = headers.template get<Authorization>();
    if (authorization.count == 1 && authorization.value == "Bearer test")
      ++authorizedCalls;
    if (context.transport<TransportContext>() &&
	context.stream<StreamContext>()) {
      if (context.session<SessionContext>()) ++legacyContexts;
      else ++modernContexts;
    }
    if (request.value == 65) {
      (void)completion->log("debug", "hidden", "echo");
      (void)completion->log("warning", "visible", "echo");
      completion->complete(
	Zjrpc::Reply<EchoOK>{EchoResult{request.value}});
      return;
    }
    ZmFn<bool()> complete;
    switch (request.value) {
      case 52:
      case 53:
      case 63:
      case 66:
      case 73:
      case 74:
	complete = [completion = ZuMv(completion), request]() mutable {
	  return completion->complete(
	    Zjrpc::Reply<EchoOK>{EchoResult{request.value}});
	};
	break;
      default:
	completion->complete(
	  Zjrpc::Reply<EchoOK>{EchoResult{request.value}});
	return;
    }
    switch (request.value) {
      case 73: complete1 = ZuMv(complete); break;
      case 74: complete2 = ZuMv(complete); break;
      default: complete_ = ZuMv(complete); break;
    }
    called_.post();
  }

  template <typename Req, typename Completion>
  void cancelled(Req *, Completion *token, ZuCSpan) {
    if (!mx->invoked(mx->rxThread())) ++failures;
    if (!token->cancelled() || token->live()) ++failures;
    ++cancellations;
    cancelled_.post();
  }
};

struct ClientApp {
  using Headers = ZhttpHeaders("authorization");

  ZmSemaphore ready_;
  ZmSemaphore closed_;
  ZmSemaphore tools_;
  ZmSemaphore cancelled_;
  ZmSemaphore terminated_;
  ZmSemaphore logged_;
  ZtString<> level;
  ZtString<> logger;
  ZtString<> data;
  int era = Zmcp::Era::Unknown;
  unsigned closes = 0;
  unsigned failures = 0;
  unsigned catalogs = 0;
  unsigned toolFailures = 0;
  unsigned logs = 0;
  bool cancelOK = false;
  bool terminateOK = false;

  template <typename Key, typename L>
  void header(L &&l) const {
    if constexpr (Key{}() == "authorization") l("Bearer test");
  }

  void ready(int era_) {
    era = era_;
    ready_.post();
  }
  void closed() {
    ++closes;
    closed_.post();
  }
  void failed() {
    ++failures;
    closed_.post();
  }
  void tools(const ZfJSON::AnyNode *catalog) {
    if (Zjrpc::member(catalog, "tools")) ++catalogs;
    tools_.post();
  }
  void toolsFailed() {
    ++toolFailures;
    tools_.post();
  }
  void cancelled(const Zjrpc::ID &, bool ok) {
    cancelOK = ok;
    cancelled_.post();
  }
  void terminated(bool ok) {
    terminateOK = ok;
    terminated_.post();
  }
  void logging(
      ZuCSpan level_, const ZfJSON::AnyNode *data_, ZuCSpan logger_) {
    level = level_;
    logger = logger_;
    if (data_ && data_->template has<ZfJSON::AnyNode::String>())
      data = data_->template data<ZfJSON::AnyNode::String>();
    ++logs;
    logged_.post();
  }

};

struct ClientCall : public ZmHeap<ClientCall>, public ZmObject {
friend inline ZuStringT<"ZmcpITest.ClientCall"> ZmHeapID(ClientCall *);

  ZmSemaphore done;
  ZmSemaphore started_;
  Zjrpc::ID id;
  int value = 0;
  unsigned controls = 0;
  unsigned failures = 0;

  void started(const Zjrpc::ID &id_) {
    id = id_;
    started_.post();
  }
  void process() {
    ++controls;
    done.post();
  }
  template <typename Reply>
  void process(const Reply &reply) {
    value = reply.body.value;
    done.post();
  }
  void failed(const Zjrpc::Error &) {
    ++failures;
    done.post();
  }
  void failed() {
    ++failures;
    done.post();
  }

};

class RawHTTP;
using RawRxAllocator = Zi::IOBufAllocator;
using RawTxAllocator = Zi::IOBufAllocator;

class RawHTTPCxn : public ZiConnection {
public:
  RawHTTPCxn(RawHTTP *, ZiMultiplex *, const ZiCxnInfo &);

  void connected(ZiRxContext &) override;
  void disconnected(bool) override;

private:
  bool recv_(ZiRxContext &);
  bool send_(ZiTxContext &);
  bool sent_(ZiTxContext &);

  RawHTTP		*m_owner;
};

class RawHTTP {
public:
  RawHTTP(ZiMultiplex &mx, RawRxAllocator *rx, RawTxAllocator *tx,
      unsigned port, ZuCSpan request) :
      m_mx{mx}, m_rx{rx}, m_tx{tx},
      m_request{m_tx->allocBuf()} {
    // Acquire the caller's borrowed malicious-peer wire bytes once.
    if (ZuUnlikely(!m_request)) { m_done.post(); return; }
    m_request->append(request);
    m_mx.connect(
      ZiConnectFn{this, ZmFnPtr<&RawHTTP::connected>{}},
      ZiFailFn{this, ZmFnPtr<&RawHTTP::failed>{}},
      ZiIP{}, 0, ZiIP{"127.0.0.1"}, uint16_t(port), m_rx);
  }

  ZiConnection *connected(const ZiCxnInfo &ci) {
    auto cxn = new RawHTTPCxn{this, &m_mx, ci};
    m_cxn = cxn;
    return cxn;
  }
  void failed(bool) { m_done.post(); }
  void disconnected(bool peer) {
    m_peerClosed = peer;
    m_done.post();
  }

  bool wait(ZtString<> &response, bool emptyOK = false) {
    m_done.wait();
    response = ZuMv(m_response);
    m_cxn = nullptr;
    return m_ok || (emptyOK && m_peerClosed);
  }

  ZmRef<ZiIOBuf> request() { return ZuMv(m_request); }

  bool received(ZuCSpan data) {
    m_response << data;
    if (m_response.length() >
	Zjrpc::Default::MaxJSONBytes + Zjrpc::Default::MaxLineBytes)
      return true;
    int64_t headerEnd = m_response.find("\r\n\r\n");
    if (headerEnd < 0) return false;
    ZuCSpan headers{m_response.data(), unsigned(headerEnd)};
    int64_t statusEnd = headers.find("\r\n");
    ZuCSpan status = statusEnd >= 0 ?
	ZuCSpan{headers.data(), unsigned(statusEnd)} : headers;
    if (status.find(" 202 ") >= 0 || status.find(" 204 ") >= 0) {
      m_ok = true;
      return true;
    }
    int64_t lengthOff = headers.find("content-length:");
    if (lengthOff < 0) lengthOff = headers.find("Content-Length:");
    if (lengthOff < 0) {
      int64_t chunked = headers.find("transfer-encoding: chunked");
      if (chunked < 0)
	chunked = headers.find("Transfer-Encoding: chunked");
      if (chunked >= 0 && m_response.find("\r\n0\r\n\r\n") >= 0) {
	m_ok = true;
	return true;
      }
      return false;
    }
    unsigned begin = unsigned(lengthOff) + sizeof("content-length:") - 1;
    while (begin < headers.length() && headers[begin] == ' ') ++begin;
    unsigned end = begin;
    while (end < headers.length() &&
	headers[end] >= '0' && headers[end] <= '9') ++end;
    if (end == begin) return true;
    unsigned length = ZuBox<unsigned>{
      ZuCSpan{headers.data() + begin, end - begin}};
    unsigned bodyOff = unsigned(headerEnd) + 4;
    if (m_response.length() - bodyOff < length) return false;
    m_ok = true;
    return true;
  }

private:
  ZiMultiplex		&m_mx;
  RawRxAllocator *m_rx = nullptr;
  RawTxAllocator *m_tx = nullptr;
  ZmRef<ZiIOBuf>		m_request;
  ZtString<>		m_response;
  ZmRef<RawHTTPCxn>	m_cxn;
  ZmSemaphore		m_done;
  bool			m_ok = false;
  bool			m_peerClosed = false;
};

RawHTTPCxn::RawHTTPCxn(
    RawHTTP *owner, ZiMultiplex *mx, const ZiCxnInfo &ci) :
    ZiConnection{mx, ci}, m_owner{owner}
{
}

void RawHTTPCxn::connected(ZiRxContext &io)
{
  auto buf = static_cast<RawRxAllocator *>(info().rxAllocator)->allocBuf(this);
  if (ZuUnlikely(!buf)) { io.disconnect(); return; }
  io.init(ZiRxFn{this, ZmFnPtr<&RawHTTPCxn::recv_>{}}, ZuMv(buf));
  send(ZiTxFn{this, ZmFnPtr<&RawHTTPCxn::send_>{}});
}

void RawHTTPCxn::disconnected(bool peer)
{
  if (auto owner = ZuMvPtr(m_owner)) owner->disconnected(peer);
}

bool RawHTTPCxn::recv_(ZiRxContext &io)
{
  if (!io.buf) return true;
  auto buf = ZuMv(io.buf);
  bool complete = m_owner->received(ZuCSpan{buf->cspan()});
  if (complete) io.disconnect();
  else {
    io.buf = static_cast<RawRxAllocator *>(info().rxAllocator)->allocBuf(this);
    if (ZuUnlikely(!io.buf)) io.disconnect();
  }
  return true;
}

bool RawHTTPCxn::send_(ZiTxContext &io)
{
  io.init(ZiTxFn{this, ZmFnPtr<&RawHTTPCxn::sent_>{}}, m_owner->request());
  return true;
}

bool RawHTTPCxn::sent_(ZiTxContext &io)
{
  if (io.length < 0) {
    io.close();
    return true;
  }
  io.offset += io.length;
  if (io.offset < io.buf->length) return true;
  io.complete();
  return true;
}

static bool rawHTTP(
    ZiMultiplex &mx, RawRxAllocator *rx, RawTxAllocator *tx,
    unsigned port, ZuCSpan request, ZtString<> &response)
{
  RawHTTP call{mx, rx, tx, port, request};
  return call.wait(response);
}

static ZtString<> headerValue(const ZtString<> &response, ZuCSpan name)
{
  int64_t offset = response.find(name);
  if (offset < 0) return {};
  unsigned begin = unsigned(offset) + name.length();
  while (begin < response.length() && response[begin] == ' ') ++begin;
  ZuCSpan tail{response};
  tail.offset(begin);
  int64_t end = tail.find("\r\n");
  if (end < 0) return {};
  return ZuCSpan{response.data() + begin, unsigned(end)};
}

template <typename Server>
class LegacyParser : public Zmcp::HTTPParser<LegacyParser<Server>> {
  using Base = Zmcp::HTTPParser<LegacyParser<Server>>;

public:
  void init(Server &app) { m_app = &app; }
  ZuCSpan endpoint() const { return "/mcp"; }
  const Zjrpc::Limits &limits() const { return m_app->limits; }
  bool origin(ZuCSpan) const { return true; }

  template <typename Link>
  void receiveHTTP(
      Link *link, ZmRef<ZiIOBuf> body, const Zmcp::HTTPMeta &meta) {
    m_app->receive(link, ZuMv(body), meta);
  }

  template <typename Link>
  void deleteHTTP(Link *link, const Zmcp::HTTPMeta &) {
    m_app->accepted(link);
  }

  template <typename Link>
  void originHTTP(Link *link) { m_app->accepted(link); }

  template <typename Link>
  void corruptHTTP(Link *link) { link->disconnect(); }

  void reset() {
    Base::reset();
    m_app = nullptr;
  }

private:
  Server *m_app = nullptr;
};

struct LegacyApp : public Zhttp::Server<LegacyApp, LegacyParser<LegacyApp>,
    Zmcp::HTTPBuilderQ<Catalog>, Zhttp::AllProfiles> {
  using HTTP = Zhttp::Server<LegacyApp, LegacyParser<LegacyApp>,
    Zmcp::HTTPBuilderQ<Catalog>, Zhttp::AllProfiles>;
  using HTTP::connected;
  using HTTP::disconnected;
  using ResBuilderQ = Zmcp::HTTPBuilderQ<Catalog>;

  static constexpr char SessionID[] = "legacy-session";

  ZmSemaphore listening_;
  Zmcp::Peer<Catalog> peer;
  Zjrpc::Limits limits;
  unsigned connections = 0;
  unsigned failures = 0;
  unsigned initializes = 0;
  unsigned toolCalls = 0;
  bool rejectSession = false;
  bool dropTransport = false;
  bool sessionless = false;

  template <typename Link>
  void receive(
      Link *link, ZmRef<ZiIOBuf> body, const Zmcp::HTTPMeta &meta) {
    if (!link || !body) return;
    if (dropTransport && meta.sessionID) {
      dropTransport = false;
      link->disconnect();
      return;
    }
    if (rejectSession && meta.sessionID) {
      rejectSession = false;
      ZmRef<typename ResBuilderQ::Node> response =
	new ResBuilderQ::Node{};
      response->data().missing();
      link->send(ZuMv(response));
      return;
    }
    auto parsed = Zjrpc::parse(
      body->span(), limits.maxJSONBytes);
    if (!parsed) {
      link->disconnect();
      return;
    }
    bool sent = false;
    auto emit = [this, link, &sent](auto message) {
      ZmRef<typename ResBuilderQ::Node> response =
	new ResBuilderQ::Node{};
      auto fixed = response->data().fixed(ZuMv(message));
      if (!sessionless) fixed->sessionID(SessionID);
      link->send(ZuMv(response));
      sent = true;
    };
    if (parsed.envelope.method() == "server/discover")
      emit(Zmcp::ErrorMessage{parsed.envelope.id(),
	"Method not found", Zjrpc::ErrorCode::MethodNotFound});
    else {
      if (parsed.envelope.method() == "initialize") ++initializes;
      auto tool = [this](auto *, const EchoReq &request, auto complete) {
	++toolCalls;
	complete(Zjrpc::Reply<EchoOK>{EchoResult{request.value}});
      };
      if (!peer.dispatch(parsed.envelope, emit, tool)) {
	link->disconnect();
	return;
      }
    }
    if (!sent) accepted(link);
  }

  template <typename Link>
  void accepted(Link *link) {
    ZmRef<typename ResBuilderQ::Node> response =
      new ResBuilderQ::Node{};
    auto fixed = response->data().accepted();
    if (!sessionless) fixed->sessionID(SessionID);
    link->send(ZuMv(response));
  }

  void listening(int, unsigned) { listening_.post(); }
  void listenFailed(int, bool) { ++failures; listening_.post(); }
  void connected(int) { ++connections; }
  void disconnected(int) { }
  void connected(Zhttp::Session) { }
  void disconnected(Zhttp::Session) { }

};

// Drain Rx work after cancellation before inspecting dispatcher-owned state.
static void ownerTurn(ZiMultiplex &mx)
{
  ZmBlock<>{}([&mx](auto wake) { mx.run(ZuMv(wake), mx.rxThread()); });
}

static void httpTest()
{
  ZuTestScope(http);
  unsigned port = Zquic::Test::loopbackPort(ZmcpITestPort::HTTP);
  ZuCheck(port);
  if (!port) return;

  auto params = ZiMxParams()
    .scheduler([](auto &scheduler) {
      scheduler.nThreads(2)
	.thread(1, [](auto &thread) { thread.isolated(1); })
	.thread(2, [](auto &thread) { thread.isolated(1); });
    }).rxThread(1).txThread(2);
  ZiMultiplex mx{ZuMv(params)};
  RawRxAllocator *rawRx = mx.allocator<Zi::IOBufType::Rx>();
  RawTxAllocator *rawTx = mx.allocator<Zi::IOBufType::TxTCP>();
  using TCP = Zhttp::NativeTraits<Zhttp::H1TCP>::Transport;
  Zi::IOBufAllocator *tcpRx = TCP::registerRx(&mx);
  Zi::IOBufAllocator *tcpTx = TCP::registerTx(&mx);
  ZuCheck(rawRx && rawTx && tcpRx && tcpTx);
  Zhttp::TCPConfig tcp;
  tcp.rxAllocator(tcpRx).txAllocator(tcpTx);

  App app;
  app.mx = &mx;
  Zmcp::HTTPServer<App, Catalog, Zhttp::AllProfiles> server;
  Zhttp::HubConfig hub{&mx, "1", "2"};
  auto serverConfig = [port, tcp](bool invalid) {
    Zmcp::ServerConfig config;
    config.localIP(ZiIP{"127.0.0.1"}).port(port).tcp(tcp);
    if (invalid)
      config.tls(Zhttp::H2Config{}.tls([](auto &tls) {
        tls.certPath("/nonexistent/mcp-retry-cert.pem").keyPath("/nonexistent/mcp-retry-key.pem");
      }));
    config.absentOrigin(true).legacyLifetime(1);
    return config;
  };
  ZuCheck(!server.init(hub, serverConfig(true), &app));
  bool initialized = server.init(hub, serverConfig(false), &app);
  ZuCheck(initialized);
  ZuCheck(mx.start());
  bool started = initialized && server.start();
  ZuCheck(started);
  ZmSemaphore httpStarted;
  bool httpStartOK = false;
  if (started) {
    server.start([&httpStartOK, &httpStarted](bool ok) {
      httpStartOK = ok;
      httpStarted.post();
    });
    httpStarted.wait();
    ZuCheck(httpStartOK);
  }
  if (started) app.listening_.wait();

  ZtString<> body;
  body << "{\"jsonrpc\":\"2.0\",\"id\":42,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":42}}}";
  ZtString<> request;
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "Content-Type: application/json\r\nAccept: application/json\r\n"
    "Connection: close\r\nContent-Length: " << body.length()
    << "\r\n\r\n" << body;
  ZtString<> response;
  ZuCheck(started && rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("HTTP/1.1 200") >= 0);
  ZuCheck(response.find(
    "{\"jsonrpc\":\"2.0\",\"id\":42,\"result\":{"
    "\"_meta\":{\"io.modelcontextprotocol/serverInfo\":{"
      "\"name\":\"zmcp\",\"version\":\"" Z_VERNAME "\"}},"
    "\"resultType\":\"complete\",\"content\":[],"
    "\"structuredContent\":{\"code\":200,\"data\":{\"value\":42}},"
    "\"isError\":false}}") >= 0);

  body.length_(0);
  body << "{\"jsonrpc\":\"2.0\",\"id\":44,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":44}}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "Mcp-Method: ping\r\nMcp-Name: missing\r\n"
    "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
    << ZuBoxed(body.length()).hex<false>() << "\r\n" << body
    << "\r\n0\r\n\r\n";
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("HTTP/1.1 200") >= 0);
  ZuCheck(response.find("\"id\":44") >= 0);
  ZuCheck(response.find("\"value\":44") >= 0);

  body.length_(0);
  body << "{\"jsonrpc\":\"2.0\",\"id\":43,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo_stream\","
    "\"arguments\":{\"value\":43}}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "Content-Type: application/json\r\nAccept: text/event-stream\r\n"
    "Connection: close\r\nContent-Length: " << body.length()
    << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("HTTP/1.1 200") >= 0);
  ZuCheck(response.find("text/event-stream") >= 0);
  ZuCheck(response.find("data: {\"jsonrpc\":\"2.0\",\"id\":43,"
    "\"result\":{\"_meta\":{\"io.modelcontextprotocol/serverInfo\":{"
      "\"name\":\"zmcp\",\"version\":\"" Z_VERNAME "\"}},"
    "\"resultType\":\"complete\",\"content\":[],"
    "\"structuredContent\":{\"code\":200,"
    "\"data\":{\"value\":43}},\"isError\":false}}") >= 0);

  body = "{\"jsonrpc\":\"2.0\",\"id\":50,\"method\":\"initialize\","
    "\"params\":{\"protocolVersion\":\"2025-11-25\"}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "Connection: close\r\nContent-Length: " << body.length()
    << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  auto sessionID = headerValue(response, "mcp-session-id:");
  if (!sessionID)
    sessionID = headerValue(response, "Mcp-Session-Id:");
  ZuCheck(sessionID.length() == Zmcp::Default::SessionIDBytes * 2);
  ZuCheck(response.find("\"protocolVersion\":\"2025-11-25\"") >= 0);

  body = "{\"jsonrpc\":\"2.0\","
    "\"method\":\"notifications/initialized\"}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Session-Id: " << sessionID << "\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("HTTP/1.1 202") >= 0);

  body = "{\"jsonrpc\":\"2.0\",\"id\":51,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":51}}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Session-Id: " << sessionID << "\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("\"id\":51") >= 0);
  ZuCheck(response.find("\"value\":51") >= 0);

  body = "{\"jsonrpc\":\"2.0\",\"id\":52,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":52}}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Session-Id: " << sessionID << "\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  RawHTTP call52{mx, rawRx, rawTx, port, request};
  app.called_.wait();

  body = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\","
    "\"params\":{\"requestId\":52,\"reason\":\"superseded\"}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Session-Id: " << sessionID << "\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("HTTP/1.1 202") >= 0);
  app.cancelled_.wait();
  ownerTurn(mx);
  ZuCheck(app.cancellations == 1);
  ZuCheck(bool(app.complete_));
  ZuCheck(app.complete_ && !app.complete_());
  response.length_(0);
  ZuCheck(call52.wait(response, true));
  ZuCheck(response.find("\"id\":52") < 0);

  body = "{\"jsonrpc\":\"2.0\",\"id\":53,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":53}}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Session-Id: " << sessionID << "\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  RawHTTP call53{mx, rawRx, rawTx, port, request};
  app.called_.wait();
  app.sessionClosed_.wait();
  ownerTurn(mx);
  ZuCheck(app.complete_ && !app.complete_());
  response.length_(0);
  ZuCheck(call53.wait(response, true));
  ZuCheck(response.find("\"id\":53") < 0);

  request.length_(0);
  request << "DELETE /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Session-Id: " << sessionID
    << "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, port, request, response));
  ZuCheck(response.find("HTTP/1.1 202") >= 0);
  ZuCheck(!app.failures);

  ClientApp clientApp;
  Zmcp::HTTPClient<ClientApp, Catalog, Zhttp::AllProfiles> client;
  Zmcp::ClientConfig clientConfig;
  Zjrpc::Limits clientLimits;
  clientLimits.workBatch = 1;
  clientConfig.limits(clientLimits);
  clientConfig.endpoint("/mcp");
  clientConfig.secure(false).tcp(true).tls(false).quic(false)
    .protocol(Zhttp::ProtoPolicy::DisableH3)
    .h2Policy(Zhttp::H2Policy::Disable)
    .links(1).concurrency(4).linkMax(1);
  clientConfig.requestTimeout(1);
  unsigned transportOpens = app.transportOpens;
  bool clientInited = client.init(
    Zhttp::HubConfig{&mx, "1", "2"},
    Zhttp::Destination{"127.0.0.1", uint16_t(port)},
    ZuMv(clientConfig), &clientApp, tcp);
  ZuCheck(clientInited);
  bool clientStarted = clientInited && client.start();
  ZuCheck(clientStarted);
  if (clientStarted) clientApp.ready_.wait();
  ZuCheck(clientApp.era == Zmcp::Era::Modern);

  ZmRef<ClientCall> ping = new ClientCall{};
  ZuCheck(client.ping(ping));
  ping->done.wait();
  ZuCheck(ping->controls == 1 && !ping->failures);

  ZmRef<ClientCall> setLevel = new ClientCall{};
  ZuCheck(client.setLevel("debug", setLevel));
  setLevel->done.wait();
  ZuCheck(!setLevel->controls && setLevel->failures == 1);

  ZuCheck(client.tools());
  clientApp.tools_.wait();
  ZuCheck(clientApp.catalogs == 1 && !clientApp.toolFailures);
  ZuCheck(client.tools());
  clientApp.tools_.wait();
  ZuCheck(clientApp.catalogs == 2 && !clientApp.toolFailures);
  ZuCheck(client.discardCatalog());
  ZuCheck(client.tools());
  clientApp.tools_.wait();
  ZuCheck(clientApp.catalogs == 3 && !clientApp.toolFailures);

  Zmcp::Batch<Catalog> batch;
  ZuCheck(batch.request<Echo>(int64_t{1001}, EchoReq{66}));
  ZuCheck(batch.request<Echo>(int64_t{1002}, EchoReq{82}));
  ZmRef<ZmcpITest::BatchCall> aggregate = new ZmcpITest::BatchCall{};
  ZuCheck(client.callBatch(ZuMv(batch), aggregate));
  app.called_.wait();
  auto completeBatch = ZuMv(app.complete_);
  ZuCheck(completeBatch && completeBatch());
  aggregate->done.wait();
  ZuCheck(aggregate->completions == 1 && !aggregate->failures);
  ZuCheck(aggregate->ids(1001, 1002));

  Zmcp::Batch<Catalog> mixed;
  ZuCheck(mixed.request<Echo>(int64_t{1101}, EchoReq{73}));
  ZuCheck(mixed.request<EchoStream>(int64_t{1102}, EchoReq{82}));
  ZmRef<ZmcpITest::BatchCall> mixedReply = new ZmcpITest::BatchCall{};
  ZuCheck(client.callBatch(ZuMv(mixed), mixedReply));
  app.called_.wait();
  auto completeMixed = ZuMv(app.complete1);
  ZuCheck(completeMixed && completeMixed());
  mixedReply->done.wait();
  ZuCheck(mixedReply->completions == 1 && !mixedReply->failures);
  ZuCheck(mixedReply->ids(1101, 1102));

  ZmRef<ClientCall> fixedCall = new ClientCall{};
  ZuCheck(client.call<Echo>(EchoReq{61}, fixedCall));
  fixedCall->done.wait();
  ZuCheck(!fixedCall->failures && fixedCall->value == 61);

  ZmRef<ClientCall> streamCall = new ClientCall{};
  ZuCheck(client.call<EchoStream>(EchoReq{62}, streamCall));
  streamCall->done.wait();
  ZuCheck(!streamCall->failures && streamCall->value == 62);

  ZmRef<ClientCall> loggedCall = new ClientCall{};
  ZuCheck(client.callLog<EchoStream>(EchoReq{65}, "warning", loggedCall));
  clientApp.logged_.wait();
  loggedCall->done.wait();
  ZuCheck(!loggedCall->failures && loggedCall->value == 65);
  ZuCheck(clientApp.logs == 1 && clientApp.level == "warning" &&
    clientApp.logger == "echo" && clientApp.data == "visible");

  ZmRef<ClientCall> timeoutCall = new ClientCall{};
  ZuCheck(client.call<Echo>(EchoReq{66}, timeoutCall));
  app.called_.wait();
  timeoutCall->done.wait();
  app.cancelled_.wait();
  ownerTurn(mx);
  ZuCheck(timeoutCall->failures == 1 && app.cancellations == 2);
  ZuCheck(bool(app.complete_) && !app.complete_());

  ZmRef<ClientCall> cancelCall = new ClientCall{};
  ZuCheck(client.call<Echo>(EchoReq{63}, cancelCall));
  cancelCall->started_.wait();
  app.called_.wait();
  ZuCheck(client.cancel(cancelCall->id, "no longer needed"));
  clientApp.cancelled_.wait();
  app.cancelled_.wait();
  ownerTurn(mx);
  cancelCall->done.wait();
  ZuCheck(clientApp.cancelOK && cancelCall->failures == 1);
  ZuCheck(app.cancellations == 3);
  ZuCheck(bool(app.complete_) && !app.complete_());
  ZuCheck(app.authorizedCalls == 9);

  if (clientInited) ZuCheck(client.stop());
  ZuCheck(clientApp.closes == 1 && !clientApp.failures);
  client.final();
  ZuCheck(app.transportOpens == transportOpens + 2);

  unsigned legacyPort =
    Zquic::Test::loopbackPort(ZmcpITestPort::Legacy);
  ZuCheck(legacyPort);
  LegacyApp legacyApp;
  Zhttp::ServerConfig legacyConfig;
  legacyConfig.localIP(ZiIP{"127.0.0.1"}).port(legacyPort).tcp(tcp);
  bool legacyInited = legacyApp.init(
    Zhttp::HubConfig{&mx, "1", "2"}, ZuMv(legacyConfig));
  ZuCheck(legacyInited);
  bool legacyStarted = legacyInited && legacyApp.start();
  ZuCheck(legacyStarted);
  if (legacyStarted) legacyApp.listening_.wait();

  ClientApp legacyClientApp;
  Zmcp::HTTPClient<ClientApp, Catalog, Zhttp::AllProfiles> legacyClient;
  Zmcp::ClientConfig legacyClientConfig;
  legacyClientConfig.endpoint("/mcp");
  legacyClientConfig.secure(false).tcp(true).tls(false).quic(false)
    .protocol(Zhttp::ProtoPolicy::DisableH3)
    .h2Policy(Zhttp::H2Policy::Disable)
    .links(1).concurrency(1).linkMax(1);
  bool legacyClientInited = legacyClient.init(
    Zhttp::HubConfig{&mx, "1", "2"},
    Zhttp::Destination{"127.0.0.1", uint16_t(legacyPort)},
    ZuMv(legacyClientConfig), &legacyClientApp, tcp);
  ZuCheck(legacyClientInited);
  bool legacyClientStarted = legacyClientInited && legacyClient.start();
  ZuCheck(legacyClientStarted);
  if (legacyClientStarted) legacyClientApp.ready_.wait();
  ZuCheck(legacyClientApp.era == Zmcp::Era::Legacy);
  ZmRef<ClientCall> legacyPing = new ClientCall{};
  ZuCheck(legacyClient.ping(legacyPing));
  legacyPing->done.wait();
  ZuCheck(legacyPing->controls == 1 && !legacyPing->failures);
  ZmRef<ClientCall> legacyLevel = new ClientCall{};
  ZuCheck(legacyClient.setLevel("warning", legacyLevel));
  legacyLevel->done.wait();
  ZuCheck(legacyLevel->controls == 1 && !legacyLevel->failures);
  ZmRef<ClientCall> legacyCall = new ClientCall{};
  ZmRef<ClientCall> legacyCall2 = new ClientCall{};
  ZmRef<ClientCall> legacyCall3 = new ClientCall{};
  ZuCheck(legacyClient.call<Echo>(EchoReq{64}, legacyCall));
  ZuCheck(legacyClient.call<Echo>(EchoReq{70}, legacyCall2));
  ZuCheck(legacyClient.call<Echo>(EchoReq{71}, legacyCall3));
  legacyCall->done.wait();
  legacyCall2->done.wait();
  legacyCall3->done.wait();
  ZuCheck(!legacyCall->failures && legacyCall->value == 64);
  ZuCheck(!legacyCall2->failures && legacyCall2->value == 70);
  ZuCheck(!legacyCall3->failures && legacyCall3->value == 71);
  ZuCheck(legacyApp.initializes == 1);

  legacyApp.dropTransport = true;
  ZmRef<ClientCall> transportFailed = new ClientCall{};
  ZuCheck(legacyClient.call<Echo>(EchoReq{72}, transportFailed));
  transportFailed->done.wait();
  ZuCheck(transportFailed->failures == 1);
  ZmRef<ClientCall> preservedCall = new ClientCall{};
  ZuCheck(legacyClient.call<Echo>(EchoReq{73}, preservedCall));
  preservedCall->done.wait();
  ZuCheck(!preservedCall->failures && preservedCall->value == 73);
  ZuCheck(legacyApp.initializes == 1);

  legacyApp.rejectSession = true;
  ZmRef<ClientCall> expiredCall = new ClientCall{};
  ZuCheck(legacyClient.call<Echo>(EchoReq{68}, expiredCall));
  expiredCall->done.wait();
  ZuCheck(expiredCall->failures == 1);
  legacyClientApp.ready_.wait();
  ZuCheck(legacyClientApp.era == Zmcp::Era::Legacy);
  ZmRef<ClientCall> recoveredCall = new ClientCall{};
  ZuCheck(legacyClient.call<Echo>(EchoReq{69}, recoveredCall));
  recoveredCall->done.wait();
  ZuCheck(!recoveredCall->failures && recoveredCall->value == 69);
  ZuCheck(legacyApp.initializes == 2);
  ZuCheck(legacyApp.toolCalls == 5);

  ZuCheck(legacyClient.terminate());
  legacyClientApp.terminated_.wait();
  ZuCheck(legacyClientApp.terminateOK);
  ZuCheck(!legacyClient.call<Echo>(EchoReq{67}, legacyCall));
  if (legacyClientInited) ZuCheck(legacyClient.stop());
  legacyClient.final();
  ZuCheck(legacyClientApp.closes == 1 && !legacyClientApp.failures);

  unsigned legacyConnections = legacyApp.connections;
  legacyApp.sessionless = true;
  ClientApp sessionlessApp;
  Zmcp::HTTPClient<ClientApp, Catalog, Zhttp::AllProfiles> sessionlessClient;
  Zmcp::ClientConfig sessionlessConfig;
  sessionlessConfig.endpoint("/mcp").legacySessions(false);
  sessionlessConfig.secure(false).tcp(true).tls(false).quic(false)
    .protocol(Zhttp::ProtoPolicy::DisableH3)
    .h2Policy(Zhttp::H2Policy::Disable)
    .links(1).concurrency(1).linkMax(1);
  bool sessionlessInited = sessionlessClient.init(
    Zhttp::HubConfig{&mx, "1", "2"},
    Zhttp::Destination{"127.0.0.1", uint16_t(legacyPort)},
    ZuMv(sessionlessConfig), &sessionlessApp, tcp);
  ZuCheck(sessionlessInited);
  bool sessionlessStarted =
    sessionlessInited && sessionlessClient.start();
  ZuCheck(sessionlessStarted);
  if (sessionlessStarted) sessionlessApp.ready_.wait();
  ZuCheck(sessionlessApp.era == Zmcp::Era::Legacy);
  ZmRef<ClientCall> sessionlessCall = new ClientCall{};
  ZuCheck(sessionlessClient.call<Echo>(EchoReq{75}, sessionlessCall));
  sessionlessCall->done.wait();
  ZuCheck(!sessionlessCall->failures && sessionlessCall->value == 75);
  ZuCheck(sessionlessClient.terminate());
  sessionlessApp.terminated_.wait();
  ZuCheck(sessionlessApp.terminateOK);
  if (sessionlessInited) ZuCheck(sessionlessClient.stop());
  sessionlessClient.final();
  ZuCheck(sessionlessApp.closes == 1 && !sessionlessApp.failures);
  ZuCheck(legacyApp.connections > legacyConnections && !legacyApp.failures);
  if (legacyStarted) ZuCheck(legacyApp.stop());
  legacyApp.final();

  unsigned statelessPort =
    Zquic::Test::loopbackPort(ZmcpITestPort::Stateless);
  ZuCheck(statelessPort);
  App statelessApp;
  statelessApp.mx = &mx;
  Zmcp::HTTPServer<App, Catalog, Zhttp::AllProfiles> statelessServer;
  Zmcp::ServerConfig statelessConfig;
  statelessConfig.localIP(ZiIP{"127.0.0.1"}).port(statelessPort).tcp(tcp);
  statelessConfig.absentOrigin(true).legacySessions(false);
  bool statelessInited = statelessServer.init(
    Zhttp::HubConfig{&mx, "1", "2"},
    ZuMv(statelessConfig), &statelessApp);
  ZuCheck(statelessInited);
  bool statelessStarted = statelessInited && statelessServer.start();
  ZuCheck(statelessStarted);
  if (statelessStarted) statelessApp.listening_.wait();

  body = "{\"jsonrpc\":\"2.0\",\"id\":80,\"method\":\"initialize\","
    "\"params\":{\"protocolVersion\":\"2025-11-25\"}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Protocol-Version: 2025-11-25\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(statelessStarted &&
    rawHTTP(mx, rawRx, rawTx, statelessPort, request, response));
  ZuCheck(response.find("\"protocolVersion\":\"2025-11-25\"") >= 0);
  ZuCheck(!headerValue(response, "mcp-session-id:") &&
    !headerValue(response, "Mcp-Session-Id:"));

  body = "{\"jsonrpc\":\"2.0\",\"id\":81,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":81}}}";
  request.length_(0);
  request << "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    "MCP-Protocol-Version: 2025-11-25\r\nConnection: close\r\n"
    "Content-Length: " << body.length() << "\r\n\r\n" << body;
  response.length_(0);
  ZuCheck(rawHTTP(mx, rawRx, rawTx, statelessPort, request, response));
  ZuCheck(response.find("\"id\":81") >= 0);
  ZuCheck(response.find("\"value\":81") >= 0);
  ZuCheck(response.find("\"resultType\"") < 0);
  ZuCheck(statelessApp.sessionOpens == 0);
  if (statelessStarted) ZuCheck(statelessServer.stop());
  ZuCheck(statelessApp.streamOpens == statelessApp.streamCloses);
  statelessServer.final();

  if (initialized) {
    ZmSemaphore httpStopped;
    bool httpStopOK = false;
    server.HTTP::stop([&httpStopOK, &httpStopped](bool ok) {
      httpStopOK = ok;
      httpStopped.post();
    });
    httpStopped.wait();
    ZuCheck(httpStopOK && server.state() == ZmEngineState::Running &&
      server.up());
    ZuCheck(server.stop());
    ZuCheck(!server.up());
  }
  ZuCheck(app.transportOpens > 0);
  ZuCheck(app.transportCloses == app.transportOpens);
  ZuCheck(app.sessionOpens == 1);
  ZuCheck(app.sessionCloses == 1);
  ZuCheck(app.streamOpens == app.streamCloses);
  ZuCheck(app.modernContexts == 12);
  ZuCheck(app.legacyContexts == 3);
  server.final();
  mx.stop();
  bool reused = server.init(hub, serverConfig(false), &app);
  ZuCheck(reused);
  if (reused) {
    bool restarted = mx.start() && server.start();
    ZuCheck(restarted);
    if (restarted) {
      app.listening_.wait();
      ZuCheck(server.stop());
    }
  }
  server.final();
  mx.stop();
  Zmcp::HTTPServer<App, Catalog, Zhttp::AllProfiles> partial;
  ZuCheck(!partial.init(hub, serverConfig(true), &app));
  partial.final();
  mx.stop();
}

namespace Secure {
  enum { H1, H2, H3, N };
}

static void secureTest()
{
  ZuTestScopeRT(secure);
  Zquic::Test::TempDir temp;
  bool tempOK = temp.init("ZmcpHTTPTest");
  ZuCheckRT(tempOK);
  if (!tempOK) return;
  ZtString<> cert, key;
  bool certOK = Zquic::Test::writeLocalhostCert(temp, cert, key);
  ZuCheckRT(certOK);
  if (!certOK) return;

  for (int transport = Secure::H1; transport < Secure::N; ++transport) {
    unsigned port = Zquic::Test::loopbackPort(
      ZmcpITestPort::SecureH1 + transport);
    ZuCheckRT(port);
    if (!port) continue;

    auto params = ZiMxParams()

      .scheduler([](auto &scheduler) {
	scheduler.nThreads(2)
	  .thread(1, [](auto &thread) { thread.isolated(1); })
	  .thread(2, [](auto &thread) { thread.isolated(1); });
      }).rxThread(1).txThread(2);
    ZiMultiplex mx{ZuMv(params)};

    bool h3 = transport == Secure::H3;
    bool multiplexed = transport != Secure::H1;
    App app;
    app.mx = &mx;
    Zmcp::HTTPServer<App, Catalog, Zhttp::AllProfiles> server;
    Zmcp::ServerConfig config;
    config.localIP(ZiIP{"127.0.0.1"}).port(port);
    config.absentOrigin(true);
    if (!h3)
      config.tls(Zhttp::H2Config{}.tls([&cert, &key](auto &tls) {
        tls.certPath(cert).keyPath(key);
      }).policy(
	multiplexed ? Zhttp::H2Policy::Force : Zhttp::H2Policy::Disable));
    else
      config.quic(Zhttp::QUICConfig{}.certPath(cert).keyPath(key)
	.maxIdleTimeout(10000));
    Zhttp::HubConfig hub{&mx, "1", "2"};
    bool initialized = server.init(hub, ZuMv(config), &app);
    ZuCheckRT(initialized);
    ClientApp clientApp;
    Zmcp::HTTPClient<ClientApp, Catalog, Zhttp::AllProfiles> client;
    Zmcp::ClientConfig clientConfig;
    clientConfig.endpoint("/mcp");
    clientConfig.secure(true).tcp(false).tls(!h3).quic(h3)
      .protocol(h3 ? Zhttp::ProtoPolicy::ForceH3 :
	Zhttp::ProtoPolicy::DisableH3)
      .blindH3(h3)
      .h2Policy(multiplexed ?
	Zhttp::H2Policy::Force : Zhttp::H2Policy::Disable)
      .links(1).concurrency(4).linkMax(multiplexed ? 4 : 1);
    Zhttp::H2Config h2;
    h2.tls([&cert](auto &p) { p.caPath(cert); }).policy(multiplexed ?
      Zhttp::H2Policy::Force : Zhttp::H2Policy::Disable);
    Zhttp::QUICConfig quic;
    quic.caPath(cert).maxIdleTimeout(10000);
    bool clientInited = initialized && client.init(
      hub, Zhttp::Destination{"localhost", uint16_t(port)},
      ZuMv(clientConfig), &clientApp, {}, h2, quic);
    ZuCheckRT(clientInited);
    bool mxUp = mx.start();
    ZuCheckRT(mxUp);
    if (!mxUp) continue;
    bool started = initialized && server.start();
    ZuCheckRT(started);
    if (started) app.listening_.wait();

    bool clientStarted = clientInited && client.start();
    ZuCheckRT(clientStarted);
    if (clientStarted) clientApp.ready_.wait();
    ZuCheckRT(clientApp.era == Zmcp::Era::Modern);

    // Each transport case tracks five independent completion lifetimes.
    ZmRef<ClientCall> fixedCall = new ClientCall{}; // @z{suppress: allocation_in_loop}
    ZmRef<ClientCall> streamCall = new ClientCall{}; // @z{suppress: allocation_in_loop}
    bool fixed = client.call<Echo>(EchoReq{71}, fixedCall);
    bool streamed = client.call<EchoStream>(EchoReq{72}, streamCall);
    ZuCheckRT(fixed);
    ZuCheckRT(streamed);
    if (fixed) fixedCall->done.wait();
    if (streamed) streamCall->done.wait();
    ZuCheckRT(!fixedCall->failures && fixedCall->value == 71);
    ZuCheckRT(!streamCall->failures && streamCall->value == 72);

    ZmRef<ClientCall> first = new ClientCall{}; // @z{suppress: allocation_in_loop}
    ZmRef<ClientCall> second = new ClientCall{}; // @z{suppress: allocation_in_loop}
    bool firstSent = client.call<Echo>(EchoReq{73}, first);
    ZuCheckRT(firstSent);
    if (firstSent) app.called_.wait();
    bool secondSent;
    if (multiplexed) {
      secondSent = client.call<Echo>(EchoReq{74}, second);
      ZuCheckRT(secondSent);
      if (secondSent) app.called_.wait();
      ZuCheckRT(bool(app.complete1) && bool(app.complete2));
      ZuCheckRT(app.complete1 && app.complete1());
      ZuCheckRT(app.complete2 && app.complete2());
    } else {
      ZuCheckRT(app.complete1 && app.complete1());
      if (firstSent) first->done.wait();
      secondSent = client.call<Echo>(EchoReq{74}, second);
      ZuCheckRT(secondSent);
      if (secondSent) app.called_.wait();
      ZuCheckRT(app.complete2 && app.complete2());
    }
    if (firstSent && multiplexed) first->done.wait();
    if (secondSent) second->done.wait();
    ZuCheckRT(!first->failures && first->value == 73);
    ZuCheckRT(!second->failures && second->value == 74);

    ZmRef<ClientCall> cancelCall = new ClientCall{}; // @z{suppress: allocation_in_loop}
    bool cancelSent = client.call<Echo>(EchoReq{63}, cancelCall);
    ZuCheckRT(cancelSent);
    if (cancelSent) {
      cancelCall->started_.wait();
      app.called_.wait();
    }
    bool cancelled = cancelSent &&
      client.cancel(cancelCall->id, "transport matrix");
    ZuCheckRT(cancelled);
    if (cancelled) {
      clientApp.cancelled_.wait();
      app.cancelled_.wait();
      ownerTurn(mx);
      cancelCall->done.wait();
    }
    ZuCheckRT(clientApp.cancelOK && cancelCall->failures == 1);
    ZuCheckRT(app.cancellations == 1);
    ZuCheckRT(app.complete_ && !app.complete_());
    ZuCheckRT(app.transportOpens == 1);
    ZuCheckRT(app.modernContexts == 5);
    ZuCheckRT(app.authorizedCalls == 5);

    if (clientInited) ZuCheckRT(client.stop());
    client.final();
    if (started) ZuCheckRT(server.stop());
    ZuCheckRT(app.transportCloses == app.transportOpens);
    ZuCheckRT(app.streamOpens == app.streamCloses);
    server.final();
    mx.stop();
  }
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTestResidue::init("zmcphttptest");
  ZuTestMain();
  ZuTestCall(httpTest);
  ZuTestCall(secureTest);
}

ZjrpcHTTPCatalogImpl()

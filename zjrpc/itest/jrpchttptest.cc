//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZjrpcClient.hh>
#include <zof/ZjrpcServer.hh>

using namespace ZuTestUtil;

struct Value { int value = 0; };
ZfStruct(, (Value, JSON), (value, (Ctor<0>, Required), Int32));
struct EchoOK : public Zjrpc::Response {
  using Body = Value;
  using Headers = ZhttpHeaders("x-result");
};
struct Echo : public Zjrpc::Request {
  using Object = Value;
  using Method = ZuStringT<"echo">;
  using Responses = ZuTypeList<EchoOK>;
  using Headers = ZhttpHeaders("x-call");
};
struct Stream : public Echo {
  using Method = ZuStringT<"stream">;
  enum { ResponseBody = Zjrpc::BodyPolicy::SSE };
};
using Catalog = ZuTypeList<Echo, Stream>;
using CallHdr = ZuStringT<"x-call">;
using ResultHdr = ZuStringT<"x-result">;

struct SrvApp {
  ZiMultiplex *mx = nullptr;
  ZmSemaphore listening_;
  ZmSemaphore disconnected_;
  ZmSemaphore arrived;
  ZmSemaphore notified;
  ZmFn<bool()> deferred;
  ZuRef<Zjrpc::HTTPPeer> context;
  unsigned calls = 0;
  unsigned enriched = 0;
  ZmAtomic<unsigned> failures = 0;

  void listening(int, unsigned) { listening_.post(); }
  void listenFailed(int, bool) { ++failures; listening_.post(); }
  void connected(int) { }
  void disconnected(int) { disconnected_.post(); }
  ZuRef<Zjrpc::HTTPPeer> peer(const auto &) {
    if (!mx->invoked(mx->rxThread())) ++failures;
    return context;
  }
  template <typename Req, typename Token>
  void request(Req *, const Value &value, const auto &http, Token token) {
    if (!mx->invoked(mx->rxThread())) ++failures;
    auto field = http.headers.template get<CallHdr>();
    if (field.count == 1 && field.value == "call") ++enriched;
    if (!token) { notified.post(); return; }
    ++calls;
    if (value.value == 42 || value.value == 19) {
      deferred = [value, token = ZuMv(token)]() mutable {
	return token->complete(Zjrpc::Reply<EchoOK>{value});
      };
      arrived.post();
    } else token->complete(Zjrpc::Reply<EchoOK>{value});
  }
  template <typename Res, typename Key, typename L>
  void responseHeader(const Zjrpc::Reply<Res> &, L &&l) {
    if (!mx->invoked(mx->txThread())) ++failures;
    if constexpr (ZuIsSame<Key, ResultHdr>{}) l("result");
  }
};

struct CliApp {
  ZmSemaphore ready_;
  unsigned enriched = 0;
  unsigned failures = 0;
  void ready() { ready_.post(); }
  void failed() { ++failures; }
  template <typename Req, typename Key, typename L>
  void requestHeader(const Value &, L &&l) {
    if constexpr (ZuIsSame<Key, CallHdr>{}) l("call");
  }
  void headers(const Zjrpc::ID &, const auto &headers) {
    auto field = headers.template get<ResultHdr>();
    if (field.count == 1 && field.value == "result") ++enriched;
  }
  template <typename Req, typename Token>
  void request(Req *, const Value &, Token) { ++failures; }
};

struct Call : public ZmHeap<Call>, public ZmObject {
friend inline ZuStringT<"ZjrpcHTTPTest.Call"> ZmHeapID(Call *);

  ZmSemaphore done;
  int value = 0;
  unsigned failures = 0;
  void process(Zjrpc::Reply<EchoOK> reply) { value = reply.body.value; done.post(); }
  void failed() { ++failures; done.post(); }
  void failed(const Zjrpc::Error &) { failed(); }
};

struct BatchCall : public ZmHeap<BatchCall>, public ZmObject {
friend inline ZuStringT<"ZjrpcITest.BatchCall"> ZmHeapID(BatchCall *);

  ZmSemaphore done;
  Zjrpc::BatchReply reply;
  unsigned completions = 0;
  unsigned failures = 0;
  void process(Zjrpc::BatchReply reply_) {
    reply = ZuMv(reply_);
    ++completions;
    done.post();
  }
  void failed() { ++failures; done.post(); }
};

static void testHTTP()
{
  ZuTestScopeRT(testHTTP);
  auto params = ZiMxParams{}.scheduler([](auto &scheduler) {
    scheduler.nThreads(2)
      .thread(1, [](auto &thread) { thread.isolated(1); })
      .thread(2, [](auto &thread) { thread.isolated(1); });
  }).rxThread(1).txThread(2);
  ZiMultiplex mx{params}, reuseMx{params};
  SrvApp srv;
  srv.mx = &mx;
  CliApp cli;
  Zjrpc::HTTPServer<SrvApp, Catalog, Zhttp::Profiles<Zhttp::H1TCP, Zhttp::H1TLS,
    Zhttp::H2TLS>> server;
  Zjrpc::HTTPClient<CliApp, Catalog, Zhttp::Profiles<Zhttp::H1TCP, Zhttp::H1TLS,
    Zhttp::H2TLS>> client;
  Zhttp::HubConfig hub{&mx, "1", "2"};
  auto serverConfig = [](bool invalid) {
    Zjrpc::ServerConfig config;
    config.endpoint("/rpc").http([invalid](auto &http) {
      http.localIP(ZiIP{"127.0.0.1"}).port(21100).tcp();
      if (invalid)
	http.tls(Zhttp::H2Config{}.tls([](auto &tls) {
	  tls.certPath("/nonexistent/jrpc-retry-cert.pem")
	    .keyPath("/nonexistent/jrpc-retry-key.pem");
	}));
    });
    return config;
  };
  ZuCheckRT(!server.init(hub, serverConfig(true), &srv));
  bool initialized = server.init(hub, serverConfig(false), &srv);
  ZuCheckRT(initialized);
  if (!initialized) { mx.stop(); return; }
  srv.context = Zjrpc::HTTPPeer::create(server);
  Zjrpc::ClientConfig clientConfig;
  clientConfig.endpoint("/rpc").http([](auto &http) {
    http.secure(false).tcp(true).tls(false).quic(false)
      .protocol(Zhttp::ProtoPolicy::DisableH3).h2Policy(Zhttp::H2Policy::Disable)
      .links(1).linkMax(1).concurrency(4).requestTimeout(5);
  });
  bool clientInited = client.init(hub,
    Zhttp::Destination{"127.0.0.1", 21100}, ZuMv(clientConfig), &cli);
  ZuCheckRT(mx.start(), (return));
  bool started = server.start();
  ZuCheckRT(started);
  if (!started) { server.final(); mx.stop(); return; }
  ZmSemaphore httpStarted;
  bool httpStartOK = false;
  server.start([&httpStartOK, &httpStarted](bool ok) {
    httpStartOK = ok;
    httpStarted.post();
  });
  httpStarted.wait();
  ZuCheckRT(httpStartOK);
  srv.listening_.wait();
  bool clientReady = !srv.failures && clientInited && client.start();
  ZuCheckRT(clientReady);
  if (clientReady) {
    cli.ready_.wait();
    ZmRef<Call> fixed = new Call{};
    ZuCheckRT(client.call<Echo>(Value{42}, fixed));
    srv.arrived.wait();
    auto complete = ZuMv(srv.deferred);
    ZuCheckRT(complete());
    fixed->done.wait();
    ZuCheckRT(fixed->value == 42 && !fixed->failures);
    ZmRef<Call> stream = new Call{};
    ZuCheckRT(client.call<Stream>(Value{73}, stream));
    stream->done.wait();
    ZuCheckRT(stream->value == 73 && !stream->failures);
    Zjrpc::Batch<Catalog> batch;
    ZuCheckRT(batch.request<Echo>(Zjrpc::ID{int64_t{2001}}, Value{12}));
    ZuCheckRT(batch.request<Stream>(Zjrpc::ID{int64_t{2002}}, Value{13}));
    ZmRef<BatchCall> aggregate = new BatchCall{};
    ZuCheckRT(client.callBatch(ZuMv(batch), aggregate));
    aggregate->done.wait();
    ZuCheckRT(aggregate->completions == 1 && !aggregate->failures);
    ZuCheckRT(aggregate->reply.entries().length() == 2);
    ZuCheckRT(client.notify<Echo>(Value{1}));
    srv.notified.wait();
    ZmRef<Call> abandoned = new Call{};
    bool arrived = client.call<Echo>(Value{42}, abandoned) &&
      !srv.arrived.timedwait(Zm::now(10));
    ZuCheckRT(arrived);
    auto stale = arrived ? ZuMv(srv.deferred) : ZmFn<bool()>{};
    ZmSemaphore clientStopped;
    bool clientStopOK = false;
    client.stop([&clientStopOK, &clientStopped](bool ok) {
      clientStopOK = ok;
      clientStopped.post();
    });
    clientStopped.wait();
    ZuCheckRT(clientStopOK && !client.up());
    ZuCheckRT(arrived && !abandoned->done.timedwait(Zm::now(10)) &&
      abandoned->failures == 1 && !abandoned->value);
    ZuCheckRT(!srv.disconnected_.timedwait(Zm::now(10)));
    bool restarted = client.start();
    ZuCheckRT(restarted);
    if (restarted) {
      bool readyAgain = !cli.ready_.timedwait(Zm::now(10));
      ZmRef<Call> fresh = new Call{};
      bool received = readyAgain && client.call<Echo>(Value{19}, fresh) &&
	!srv.arrived.timedwait(Zm::now(10));
      ZuCheckRT(received);
      ZuCheckRT(bool(stale));
      // The logical HTTP peer can accept completion after its old route retired.
      if (stale) stale();
      if (received) {
	auto finish = ZuMv(srv.deferred);
	ZuCheckRT(finish());
	ZuCheckRT(!fresh->done.timedwait(Zm::now(10)) &&
	  fresh->value == 19 && !fresh->failures);
      }
      ZuCheckRT(client.stop());
    }
  }
  client.final();
  ZmSemaphore httpStopped;
  bool httpStopOK = false;
  server.HTTP::stop([&httpStopOK, &httpStopped](bool ok) {
    httpStopOK = ok;
    httpStopped.post();
  });
  httpStopped.wait();
  ZuCheckRT(httpStopOK && server.state() == ZmEngineState::Running && server.up());
  ZuCheckRT(server.stop());
  ZuCheckRT(!server.up() && server.state() == ZmEngineState::Stopped);
  bool serverRestarted = server.start();
  ZuCheckRT(serverRestarted);
  if (serverRestarted)
    ZuCheckRT(!srv.listening_.timedwait(Zm::now() + ZuTime{5}));
  ZuCheckRT(server.stop());
  srv.context = nullptr;
  server.final();
  mx.stop();
  srv.mx = &reuseMx;
  Zhttp::HubConfig reuseHub{&reuseMx, "1", "2"};
  bool reused = server.init(reuseHub, serverConfig(false), &srv);
  ZuCheckRT(reused);
  if (reused) {
    bool restarted = reuseMx.start() && server.start();
    ZuCheckRT(restarted);
    if (restarted) {
      srv.listening_.wait();
      ZuCheckRT(server.stop());
    }
  }
  server.final();
  reuseMx.stop();
  ZiMultiplex validationMx{params};
  Zjrpc::HTTPServer<SrvApp, Catalog, Zhttp::Profiles<Zhttp::H1TCP, Zhttp::H1TLS,
    Zhttp::H2TLS>> partial;
  ZuCheckRT(!partial.init(Zhttp::HubConfig{&validationMx, "1", "2"}, serverConfig(true), &srv));
  partial.final();
  ZuCheckRT(srv.calls == 6 && srv.enriched == 5 && !srv.failures);
  ZuCheckRT(cli.enriched == 3 && !cli.failures);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testHTTP);
  return 0;
}

ZjrpcHTTPCatalogImpl()

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <iostream>
#include <net/if.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmSemaphore.hh>

#include <zof/ZePlatform.hh>
#ifdef Zutcp_APP_TLS
#include <zof/Ztls.hh>
#else
#include <zof/Ztcp.hh>
#endif

#include <zof/Zutcp.hh>

#include "../test/ZutcpTestMxPlugin.hh"

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

#ifdef Zutcp_APP_TLS
namespace AppIO = Ztls;
constexpr char Protocol[] = "Ztls";
constexpr char Program[] = "zutcptlsapptest";
#else
namespace AppIO = Ztcp;
constexpr char Protocol[] = "Ztcp";
constexpr char Program[] = "zutcpapptest";
#endif

struct AppState {
  bool native;
  ZmSemaphore done;
  ZmAtomic<unsigned> errors = 0, connected = 0, received = 0;
  ZtString<ZtStringHeapID<"Zutcp.App.Payload">> payload;

  AppState(bool native_) : native{native_} {
    for (unsigned i = 0; i < 4096; ++i) payload << char('a' + i % 26);
  }
};

static bool consume(AppIO::RxStream &rx, AppState *state)
{
  unsigned remaining = state->payload.length();
  return rx.consume([&remaining](auto part) -> int64_t {
    if (remaining > part.length()) { remaining -= part.length(); return 0; }
    return remaining;
  }, [state](auto part) {
    if (part.length() != state->payload.length() ||
        memcmp(part.data(), state->payload.data(), part.length())) ++state->errors;
    ++state->received;
  }) > 0;
}

template <typename Link> static void connected(Link *link, AppIO::Connected info)
{
  auto state = link->app()->state;
  auto cxn = link->cxn();
  if (!link->app()->rxInvoked() || !cxn || !cxn->up() ||
      bool(cxn->plugin()) != state->native ||
      Zi::nullSocket(cxn->info().socket) != state->native) ++state->errors;
#ifdef Zutcp_APP_TLS
  if (!info.version || info.alpn != "zutcp-test") ++state->errors;
#endif
  ++state->connected;
}

struct ClientApp : public AppIO::Client<ClientApp> {
#ifdef Zutcp_APP_TLS
  Zi::IOBufAllocator *txBufAllocator = nullptr;
#endif
  struct Link;
  AppState *state;
  ClientApp(AppState *state_) : state{state_} { }
  unsigned reconnFreq() const { return 0; }
};

struct ClientApp::Link : public ZmHeap<Link>, public AppIO::CliLink<ClientApp, Link> {
friend inline ZuStringT<"Zutcp.App.Client"> ZmHeapID(Link *);
  using Base = AppIO::CliLink<ClientApp, Link>;
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  Link(ClientApp *app) : Base{app} { }
  void connected(AppIO::Connected info) {
    ::connected(this, info);
#ifdef Zutcp_APP_TLS
    auto tx = txStream(app()->txBufAllocator);
#else
    auto tx = txStream();
#endif
    tx << app()->state->payload << Zi::flush();
  }
  int process(AppIO::RxStream &rx) {
    if (!consume(rx, app()->state)) return 0;
    disconnect();
    return 1;
  }
  void disconnected(bool) {
    app()->state->done.post();
  }
  void connectFailed(bool) { ++app()->state->errors; app()->state->done.post(); }
};

struct ServerApp : public AppIO::Server<ServerApp> {
#ifdef Zutcp_APP_TLS
  Zi::IOBufAllocator *txBufAllocator = nullptr;
#endif
  struct Link;
  AppState *state;
  ZiIP ip;
  uint16_t port;
  ServerApp(AppState *state_, ZiIP ip_, uint16_t port_) : state{state_}, ip{ip_}, port{port_} { }
  ZiIP localIP() const { return ip; }
  uint16_t localPort() const { return port; }
  unsigned nAccepts() const { return 4; }
  ZiConnection *accepted(const ZiCxnInfo &);
  void listening(const ZiListenInfo &) { std::cerr << "READY\n" << std::flush; }
  void listenFailed(bool) { ++state->errors; state->done.post(); }
};

struct ServerApp::Link : public ZmHeap<Link>, public AppIO::SrvLink<ServerApp, Link> {
friend inline ZuStringT<"Zutcp.App.Server"> ZmHeapID(Link *);
  using Base = AppIO::SrvLink<ServerApp, Link>;
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  Link(ServerApp *app) : Base{app} { }
  void connected(AppIO::Connected info) { ::connected(this, info); }
  int process(AppIO::RxStream &rx) {
    if (!consume(rx, app()->state)) return 0;
#ifdef Zutcp_APP_TLS
    auto tx = txStream(app()->txBufAllocator);
#else
    auto tx = txStream();
#endif
    tx << app()->state->payload << Zi::flush();
    return 1;
  }
  void disconnected(bool) {
    app()->state->done.post();
  }
};

ZiConnection *ServerApp::accepted(const ZiCxnInfo &info)
{
  ZmRef<Link> link = new Link{this};
  auto cxn = new Link::Cxn{this, info, link.ptr()};
  ownLink(ZuMv(link));
  return cxn;
}

static bool service(
  bool server, bool native, unsigned interface, const char *peerText, unsigned port)
{
  AppState state{native};
  ZiIP peer{peerText};
  ZmRef<Zpkt::Env> env = new Zpkt::Env;
  ZiMultiplex mx{ZiMxParams{}.rxBufSize(128).rxThread(1).txThread(2)
    .scheduler([](auto &s) {
      s.nThreads(6).thread(6, [](auto &t) { t.isolated(true); });
      for (unsigned i = 1; i <= 4; ++i) s.thread(i, [](auto &t) { t.isolated(1); });
    }), native ? ZmRef<Zutcp::MxPlugin>{new Zutcp::MxPlugin} : ZmRef<Zutcp::MxPlugin>{}};
  Zutcp::MxPlugin *stack = nullptr;
  if (native) {
    auto instance = ZutcpTest::initMxPlugin(env, &mx, interface, 6, {.rxRetainFramesPerCxn = 64});
    stack = instance.ptr();
  }
#ifdef Zutcp_APP_TLS
  ZuCSpan alpn[] = {"zutcp-test"};
#endif
  auto txCapacity = native ? stack->txAdmission().capacity : 0;
  bool ok = false;
  if (server) {
    ServerApp app{&state, peer, uint16_t(port)};
    AppIO::ServerParams params{&mx, "3", "4"};
    params.rxAllocator(ServerApp::Link::rxAllocator(&mx));
#ifdef Zutcp_APP_TLS
    app.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
#else
    params.txAllocator(ServerApp::Link::txAllocator(&mx));
#endif
#ifdef Zutcp_APP_TLS
    params.alpn(alpn).certPath(getenv("ZUTCP_TEST_CERT")).keyPath(getenv("ZUTCP_TEST_KEY"));
#endif
    bool initialized = app.init(ZuMv(params));
    if (native && stack->txAdmission().capacity != txCapacity + ZiIOBuf_DefltCount)
      ++state.errors;
    if (!initialized || !mx.start() || !app.start()) return false;
    app.listen();
    ok = !state.done.timedwait(Zm::now() + ZuTime{20});
    ok = app.stop() && ok;
    app.final();
    ok = mx.stop() && ok;
  } else {
    ClientApp app{&state};
    AppIO::ClientParams params{&mx, "3", "4"};
    params.rxAllocator(ClientApp::Link::rxAllocator(&mx));
#ifdef Zutcp_APP_TLS
    app.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
#else
    params.txAllocator(ClientApp::Link::txAllocator(&mx));
#endif
#ifdef Zutcp_APP_TLS
    params.alpn(alpn).caPath(getenv("ZUTCP_TEST_CERT"));
#endif
    bool initialized = app.init(ZuMv(params));
    if (native && stack->txAdmission().capacity != txCapacity + ZiIOBuf_DefltCount)
      ++state.errors;
    if (!initialized || !mx.start()) return false;
    if (!app.start()) { app.final(); mx.stop(); return false; }
    ZmRef<ClientApp::Link> link = new ClientApp::Link{&app};
    link->connect(AppIO::Host{peerText}, port);
    ok = !state.done.timedwait(Zm::now() + ZuTime{20});
    if (!ok)
      std::cerr << "WAIT errors=" << unsigned(state.errors) <<
	" connected=" << unsigned(state.connected) <<
	" received=" << unsigned(state.received) << '\n';
    ok = app.stop() && ok;
    app.final();
    ok = mx.stop() && ok;
    link = nullptr;
  }
  bool valid = ok && !unsigned(state.errors) && state.connected == 1 && state.received == 1;
  if (!valid)
    std::cerr << "RESULT ok=" << ok << " errors=" << unsigned(state.errors) <<
      " connected=" << unsigned(state.connected) <<
      " received=" << unsigned(state.received) << '\n';
  return valid;
}

static void testApp(bool v6, bool native)
{
  ZuTestScopeRT(testApp);
  ZiTestDir fixture;
  bool ready = fixture.init(native ?
    (v6 ? "native-v6" : "native-v4") : (v6 ? "kernel-v6" : "kernel-v4")) == Zi::OK;
  ZuCheckRT(ready, return);
  ZuGuard cleanupFixture{[&fixture]() {
    ZuCheckRT(fixture.close() == Zi::OK);
  }};
  auto directory = fixture.path();
  std::cout.flush();
  auto child = fork();
  if (!child) {
    execl("/bin/bash", "bash", "./zutcpappfixture.sh", v6 ? "6" : "4",
      directory.data(), Protocol, native ? "native" : "kernel",
      static_cast<char *>(nullptr));
    _exit(127);
  }
  int status = -1;
  if (child > 0) {
    pid_t result;
    do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
    if (result != child) status = -1;
  }
  ZuCheckRT(!status, log_(Protocol, " application exchange/drain over ",
    native ? "native" : "kernel", " IPv", v6 ? 6 : 4, "; logs ", directory));
}

int main(int argc, char **argv)
{
  if (argc == 5 && (!strcmp(argv[1], "--server") || !strcmp(argv[1], "--client") ||
      !strcmp(argv[1], "--kernel-server") || !strcmp(argv[1], "--kernel-client"))) {
    ZiTest::init(Program);
    ZiLog::start();
    bool native = !strcmp(argv[1], "--server") || !strcmp(argv[1], "--client");
    bool server = !strcmp(argv[1], "--server") || !strcmp(argv[1], "--kernel-server");
    bool ok = service(server, native, if_nametoindex(argv[2]),
      argv[3], ZuBox<unsigned>{argv[4]});
    ZiLog::stop();
    std::cout << "TAP version 14\n1..1\n" << (ok ? "ok" : "not ok") <<
      " 1 - " << (native ? "native " : "kernel ") << Protocol <<
      " application byte exchange and drain\n";
    return !ok;
  }
  parse(argc, argv);
  if (geteuid() || !getenv("ZPKT_RUN_FIXTURE")) {
    std::cout << "1..0 # SKIP requires private namespace fixture\n";
    return 0;
  }
  ZiTest::init(Program);
  ZuTestMain();
  ZuTestCall(testApp, false, true);
  ZuTestCall(testApp, true, true);
  ZuTestCall(testApp, false, false);
  ZuTestCall(testApp, true, false);
}

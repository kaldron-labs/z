//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// WebSocket-over-HTTP/1 hub integration tests

#include <zof/ZuTestUtil.hh>

#include <zof/ZmBlock.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/Zquic.hh>

#include <zof/Zws.hh>
#include <zof/Ztcp.hh>
#include <zof/Ztls.hh>

#include "ZhttpTestUtil.hh"
#include "ZwsTestPorts.hh"

#include "ZiTestResidue.hh"

using namespace ZuTestUtil;

namespace ZwsH1HubTest_ {

using Zhttp::Test::TempDir;
using Zhttp::Test::loopbackPort;

#if defined(ZWS_H2_TEST)
enum { TestPort = ZwsTestPort::H2Hub };
#elif defined(ZWS_H3_TEST)
enum { TestPort = ZwsTestPort::H3Hub };
#else
enum { TestPort = ZwsTestPort::H1Hub };
#endif

struct State {
  Zws::URI uri;
  ZmSemaphore		listening;
  ZmSemaphore		done;
  ZmAtomic<unsigned>	connected = 0;
  ZmAtomic<unsigned>	disconnected = 0;
  ZmAtomic<unsigned>	errors = 0;
  ZmAtomic<unsigned>	handshakeErrors = 0;
  ZmAtomic<unsigned>	lastError = Zws::Failure::None;
  ZmAtomic<unsigned>	srvMessages = 0;
  ZmAtomic<unsigned>	cliMessages = 0;
  ZmAtomic<unsigned>	closes = 0;
  ZmAtomic<unsigned>	reconnects = 0;
  unsigned		target = 4;
  bool			stress = false;
  bool			writerOwned = false;
  ZtArray<ZmRef<ZiIOBuf>, ZtArrayHeapID<"Zws.Hub.Owned">> ownedPrefixes; // Rx

  ZtString<>		request;
  ZtString<>		response;
  uint16_t		port = 0;

  void fail() {
    errors = 1;
    done.post();
  }
  void down() {
    if (disconnected.xchAdd(1) + 1 == target) done.post();
  }
};

ZiMxParams mxParams()
{
  return ZiMxParams()

    .scheduler([](auto &s) {
      s.nThreads(4)
	.thread(1, [](auto &t) { t.isolated(1); })
	.thread(2, [](auto &t) { t.isolated(1); })
	.thread(3, [](auto &t) { t.isolated(1); })
	.thread(4, [](auto &t) { t.isolated(1); });
    })
    .rxThread(1).txThread(2);
}

template <typename Link>
bool validInfo(const Zhttp::ConnectedInfo &info)
{
  return info.secure == bool(Link::TLS) &&
    info.multiplexed == bool(Link::Multiplexed) &&
    (!Link::TLS || Link::Multiplexed || info.alpn == "http/1.1");
}

struct ServerApp {
	struct LinkState { ZtString<> message; };
  State		*state;

  void listening(const ZiListenInfo &) { state->listening.post(); }
  void listening() { state->listening.post(); }
  void listenFailed(bool) { state->fail(); }

  template <typename Link>
  bool accept(
      Link &, ZuBSpan, ZuBSpan target, ZuBSpan protocols,
      Zws::HandshakeString &selected) {
    if (target != "/stream" || !Zws::token(protocols, "chat"))
      return false;
    selected = "chat";
    return true;
  }

  template <typename Link>
  void connected(Link &link, Zhttp::ConnectedInfo info) {
    if (link.protocol() != "chat" || !validInfo<Link>(info)) {
      state->fail();
      return;
    }
    ++state->connected;
  }

  template <typename Link>
  int messageStart(Link &link, Zws::Opcode::T opcode) {
    if (opcode != Zws::Opcode::Text) return -1;
    link.state().message.length(0);
    return 1;
  }
  template <typename Link, typename Rx>
  int process(Link &link, Rx &rx) {
    return Zhttp::bodyEach(
      rx, [&link](ZuSpan<uint8_t> span) {
	link.state().message << span;
	}) ? 1 : -1;
  }
  template <typename Link>
  int messageEnd(Link &link) {
    ++state->srvMessages;
    if (link.state().message != state->request) return -1;
    link.txStream([this](auto &tx) {
      tx << state->response;
      tx.flush();
    }, Zws::Opcode::Text);
    return 1;
  }

  template <typename Link>
  void disconnected(Link &, bool) { state->down(); }
  template <typename Link>
  void closed(Link &, uint16_t, ZuBSpan) { ++state->closes; }
  template <typename Link>
  void error(Link &, Zws::Failure::T failure) {
    if (failure == Zws::Failure::Handshake) {
      ++state->handshakeErrors;
      return;
    }
    state->lastError = failure;
    ++state->errors;
  }
};

struct ClientApp {
	struct LinkState { ZtString<> message; };
  State		*state;

  template <typename Link>
  void connected(Link &link, Zhttp::ConnectedInfo info) {
    if (link.protocol() != "chat" || !validInfo<Link>(info)) {
      state->fail();
      return;
    }
    ++state->connected;
    if (state->writerOwned) {
      ZmRef<ZiIOBuf> packet;
      link.channel().streamTx([this, &packet](auto &lower) {
	packet = lower.allocBuf(lower.headRoom() + 14);
	if (packet) *packet << state->request.cspan().offset(3);
      }); // the real Rx build writer is destroyed before AppTx submits it
      if (!packet) { state->fail(); return; }
      state->ownedPrefixes.push(packet);
      link.app()->txRun([
	hold = ZmRef<Link>{&link}, packet = ZuMv(packet), state = state
      ]() mutable {
	hold->txStream_([packet = ZuMv(packet), state](auto &tx) mutable {
	  tx << state->request.cspan().trunc(3);
	  if (!tx.appendOwned(ZuMv(packet)) || !tx.flush()) state->fail();
	}, Zws::Opcode::Text);
      });
    } else link.txStream([this](auto &tx) {
      tx << state->request;
      tx.flush();
    }, Zws::Opcode::Text);
  }

  template <typename Link>
  int messageStart(Link &link, Zws::Opcode::T opcode) {
    if (opcode != Zws::Opcode::Text) return -1;
    link.state().message.length(0);
    return 1;
  }
  template <typename Link, typename Rx>
  int process(Link &link, Rx &rx) {
    return Zhttp::bodyEach(
      rx, [&link](ZuSpan<uint8_t> span) {
	link.state().message << span;
	}) ? 1 : -1;
  }
  template <typename Link>
  int messageEnd(Link &link) {
    ++state->cliMessages;
    if (link.state().message != state->response) return -1;
    link.close();
    return 1;
  }

  template <typename Link>
  void disconnected(Link &link, bool) {
    state->down();
    if (state->stress) return;
    if (state->cliMessages.load_() != 1 ||
	state->reconnects.xchAdd(1))
      return;
    ZmRef<Link> next = new Link{link.app(), state->uri, "chat"};
    next->connect();
  }
  template <typename Link>
  void closed(Link &, uint16_t, ZuBSpan) { ++state->closes; }
  template <typename Link>
  void connectFailed(Link &, bool) { state->fail(); }
  template <typename Link>
  void error(Link &, Zws::Failure::T failure) {
    state->lastError = failure;
    ++state->errors;
  }
};

struct RejectState {
  ZmSemaphore	done;
  ZtString<>	response;
  bool		failed = false;
};

struct RejectClient : public Ztcp::Client<RejectClient> {
  struct Link;

  RejectState	*state;

  RejectClient(RejectState *state_) : state{state_} { }

  unsigned reconnFreq() const { return 0; }
};

struct RejectClient::Link :
  public ZmHeap<Link>, public Ztcp::CliLink<RejectClient, Link> {
  friend inline ZuStringT<"Zws.Test.RejectLink"> ZmHeapID(Link *);
  using Base = Ztcp::CliLink<RejectClient, Link>;

  Link(RejectClient *app) : Base{app} { }

  void connected(Ztcp::Connected) {
    auto tx = txStream();
    tx << "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n";
    tx.flush();
  }
  int process(Ztcp::RxStream &rx) {
    while (!rx.empty()) {
      int64_t n = rx.consume(
	[](ZuSpan<uint8_t> span) -> int64_t { return span.length(); },
	[this](ZuSpan<uint8_t> span) { app()->state->response << span; });
      if (n <= 0) break;
    }
    return 1;
  }
  void disconnected(bool) {
    if (app()->state->response.find("HTTP/1.1 400 \r\n") != 0)
      app()->state->failed = true;
    app()->state->done.post();
  }
  void connectFailed(bool) {
    app()->state->failed = true;
    app()->state->done.post();
  }
};

struct RejectTLSClient : public Ztls::Client<RejectTLSClient> {
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  struct Link;
  RejectState	*state;

  RejectTLSClient(RejectState *state_) : state{state_} { }

  unsigned reconnFreq() const { return 0; }
};

struct RejectTLSClient::Link :
  public ZmHeap<Link>, public Ztls::CliLink<RejectTLSClient, Link> {
  friend inline ZuStringT<"Zws.Test.RejectTLSLink"> ZmHeapID(Link *);
  using Base = Ztls::CliLink<RejectTLSClient, Link>;

  Link(RejectTLSClient *app) : Base{app} { }

  void connected(Ztls::Connected) {
    auto tx = txStream(app()->txBufAllocator);
    tx << "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n";
    tx.flush();
  }
  int process(Ztls::RxStream &rx) {
    while (!rx.empty()) {
      int64_t n = rx.consume(
	[](ZuSpan<uint8_t> span) -> int64_t { return span.length(); },
	[this](ZuSpan<uint8_t> span) { app()->state->response << span; });
      if (n <= 0) break;
    }
    return 1;
  }
  void disconnected(bool) {
    if (app()->state->response != "HTTP/1.1 400 \r\n\r\n")
      app()->state->failed = true;
    app()->state->done.post();
  }
  void connectFailed(bool) {
    app()->state->failed = true;
    app()->state->done.post();
  }
};

template <typename Profile> struct ProfileConfig;
template <> struct ProfileConfig<Zhttp::H1TCP> {
  static auto client(const TempDir &) { return Zhttp::TCPConfig{}; }
  static auto server(const TempDir &) { return Zhttp::TCPConfig{}; }
};
template <> struct ProfileConfig<Zhttp::H1TLS> {
  static auto client(const TempDir &temp) {
    return Zhttp::TLSConfig{}.caPath(temp.certPath.cspan());
  }
  static auto server(const TempDir &temp) {
    return Zhttp::TLSConfig{}
      .certPath(temp.certPath.cspan()).keyPath(temp.keyPath.cspan());
  }
};
#ifdef ZWS_H2_TEST
template <> struct ProfileConfig<Zhttp::H2TLS> {
  static auto client(const TempDir &temp) {
    return Zhttp::H2Config{}.tls([&temp](auto &tls) {
      tls.caPath(temp.certPath.cspan());
    })
      .maxConcurrentStreams(4).initialWindowSize(256);
  }
  static auto server(const TempDir &temp) {
    return Zhttp::H2Config{}.tls([&temp](auto &tls) {
      tls.certPath(temp.certPath.cspan()).keyPath(temp.keyPath.cspan());
    })
      .maxConcurrentStreams(4).initialWindowSize(256);
  }
};
#endif
#ifdef ZWS_H3_TEST
template <> struct ProfileConfig<Zhttp::H3QUIC> {
  static auto client(const TempDir &temp) {
    return Zhttp::QUICConfig{}.caPath(temp.certPath.cspan())
      .maxStreamsDuplex(4).maxStreamData(256);
  }
  static auto server(const TempDir &temp) {
    return Zhttp::QUICConfig{}
      .certPath(temp.certPath.cspan()).keyPath(temp.keyPath.cspan())
      .maxStreamsDuplex(4).maxStreamData(256);
  }
};
#endif
template <typename Profile>
void run(const TempDir &temp)
{
  ZuTestScope(run);

  State state;
  state.writerOwned = ZuIsSame<Profile, Zhttp::H1TCP>{};
  state.request.length(4096);
  state.response.length(4096);
  const unsigned payloadLen = state.request.length();
  char *request = state.request.data();
  char *response = state.response.data();
  for (unsigned i = 0; i < payloadLen; ++i) {
    request[i] = 'a' + (i % 26);
    response[i] = 'A' + (i % 26);
  }
  static unsigned nextPort = TestPort;
  state.port = loopbackPort(nextPort++);
  ZuCHECK(state.port);
  if (!state.port) return;

  ZiMultiplex mx{mxParams()};

  ServerApp serverApp{&state};
  ClientApp clientApp{&state};
  Zws::Server<ServerApp, Profile> server{
    &serverApp, ZiIP{"127.0.0.1"}, state.port};
  Zws::Client<ClientApp, Profile> client{&clientApp};
  Zhttp::HubConfig hub{&mx, "3", "4"};
  bool serverInit =
    server.init(hub, ProfileConfig<Profile>::server(temp));
  bool clientInit =
    client.init(hub, ProfileConfig<Profile>::client(temp),
      Zhttp::Destination{"127.0.0.1", uint16_t(state.port)});
  ZuCHECK(serverInit && clientInit);
  if (!serverInit || !clientInit) {
    if (clientInit) client.final();
    if (serverInit) server.final();
    mx.stop();
    return;
  }

  RejectState rejectState;
  RejectClient rejectClient{&rejectState};
  bool rejectInit = false;
  if constexpr (ZuIsSame<Profile, Zhttp::H1TCP>{}) {
    RejectClient::Link::RxAllocator *rejectRx =
      RejectClient::Link::rxAllocator(&mx);
    RejectClient::Link::TxAllocator *rejectTx =
      RejectClient::Link::txAllocator(&mx);
    Ztcp::ClientParams rejectParams{&mx, "3", "4"};
    rejectParams.rxAllocator(rejectRx).txAllocator(rejectTx);
    rejectInit = rejectClient.init(ZuMv(rejectParams));
    ZuCHECK(rejectInit);
  }
  ZuCHECK(mx.start());
  if (!mx.running()) return;

  bool serverStart = server.start();
  bool clientStart = client.start();
  ZuCHECK(serverStart && clientStart);
  if (!serverStart || !clientStart) {
    if (clientStart) client.stop();
    if (serverStart) server.stop();
    client.final();
    server.final();
    mx.stop();
    return;
  }

  bool listening = state.listening.timedwait(Zm::now(10)) == 0;
  ZuCHECK(listening);
  using Link = Zws::Client<ClientApp, Profile>::Link;
  ZmRef<Link> link;
  if (listening) {
    Zws::URI uri;
    ZtString<> text;
    text <<
      (ZuIsSame<Profile, Zhttp::H1TCP>{} ? "ws" : "wss") <<
      "://127.0.0.1:" << state.port << "/stream";
    ZuCHECK(Zws::URI::parse(uri, text).ok());
    link = new Link{&client, uri, "chat"};
    state.uri = uri;
    link->connect();
    ZuCHECK(state.done.timedwait(Zm::now(10)) == 0);
  }

  if constexpr (ZuIsSame<Profile, Zhttp::H1TCP>{}) {
    bool rejectStarted = rejectInit && rejectClient.start();
    ZuCHECK(rejectStarted);
    if (rejectStarted) {
      ZmRef<RejectClient::Link> reject =
	new RejectClient::Link{&rejectClient};
      reject->connect("127.0.0.1", state.port);
      ZuCHECK(rejectState.done.timedwait(Zm::now(10)) == 0);
      ZuCHECK(!rejectState.failed,
	"rejected H1 opening handshake did not drain its 400 response");
      reject = nullptr;
      ZmBlock<>{}([&rejectClient](auto wake) {
	rejectClient.rxRun(ZuMv(wake));
      });
      ZuCHECK(rejectClient.stop());
    }
    if (rejectInit) rejectClient.final();
  }

  server.stopAccepting();
  ZuCHECK(client.stop() && server.stop());
  if constexpr (ZuIsSame<Profile, Zhttp::H1TCP>{}) {
    // TCP tracks send progress in its I/O context. The original allocation
    // retains the exact masked continuation frame until our last ref releases.
    bool framed = state.ownedPrefixes.length() == 2;
    for (const auto &buf : state.ownedPrefixes) {
      bool geometry = buf->skip == 6 && buf->length == payloadLen - 3 + 8;
      framed &= geometry && buf->refCount() == 1;
      if (!geometry) continue;
      auto data = buf->data();
      framed &= data[0] == 0x80 && data[1] == 0xfe &&
	((unsigned(data[2])<<8) | data[3]) == payloadLen - 3;
      for (unsigned i = 0; i < payloadLen - 3; ++i)
	framed &= (data[8 + i] ^ data[4 + (i & 3)]) == uint8_t(request[3 + i]);
    }
    ZuCHECK(framed,
      "delayed owned output must retain exact framing and release TCP backing");
    state.ownedPrefixes.length(0); // before the real allocator owner finalizes
  }
  link = nullptr;
  client.final();
  server.final();
  mx.stop();

  if (!listening) return;
  ZuCHECK(!state.errors.load_(),
    "errors=", state.errors.load_(),
    " last=", Zws::Failure{}.name(state.lastError.load_()));
  ZuCHECK(state.connected.load_() == 4);
  ZuCHECK(state.srvMessages.load_() == 2);
  ZuCHECK(state.cliMessages.load_() == 2);
  ZuCHECK(state.closes.load_() == 4);
  ZuCHECK(state.reconnects.load_() == 1);
  if constexpr (ZuIsSame<Profile, Zhttp::H1TCP>{}) {
    ZuCHECK(state.handshakeErrors.load_() == 1);
    ZuCHECK(state.disconnected.load_() == 5);
  } else {
    ZuCHECK(!state.handshakeErrors.load_());
    ZuCHECK(state.disconnected.load_() == 4);
  }
}

void runConcurrentWSS(const TempDir &temp)
{
  ZuTestScope(runConcurrentWSS);
  constexpr unsigned Clients = 64;
  State state;
  state.stress = true;
  state.target = Clients * 2;
  state.request.length(4096);
  state.response.length(4096);
  for (unsigned i = 0; i < state.request.length(); ++i) {
    state.request.data()[i] = 'a' + (i % 26);
    state.response.data()[i] = 'A' + (i % 26);
  }
  static unsigned nextPort = TestPort + 100;
  for (unsigned i = 0; i < 100 && !state.port; ++i)
    state.port = loopbackPort(nextPort++);
  ZuCHECK(state.port);
  if (!state.port) return;
  ZiMultiplex mx{mxParams()};
  ServerApp serverApp{&state};
  ClientApp clientApp{&state};
  using Server = Zws::Server<ServerApp, Zhttp::H1TLS>;
  using Client = Zws::Client<ClientApp, Zhttp::H1TLS>;
  Server server{&serverApp, ZiIP{"127.0.0.1"}, state.port};
  Client client{&clientApp};
  Zhttp::HubConfig hub{&mx, "3", "4"};
  ZuCHECK(server.init(hub, ProfileConfig<Zhttp::H1TLS>::server(temp)));
  ZuCHECK(client.init(hub, ProfileConfig<Zhttp::H1TLS>::client(temp),
    Zhttp::Destination{"127.0.0.1", uint16_t(state.port)}, {},
    Zhttp::Config{}.links(Clients).concurrency(Clients)));
  ZuCHECK(mx.start());
  if (!mx.running()) return;
  ZuCHECK(server.start() && client.start());
  ZuCHECK(state.listening.timedwait(Zm::now(10)) == 0);
  Zws::URI uri;
  ZtString<> text;
  text << "wss://127.0.0.1:" << state.port << "/stream";
  ZuCHECK(Zws::URI::parse(uri, text).ok());
  using Link = Client::Link;
  ZtArray<ZmRef<Link>> links;
  links.length(Clients);
  // Give each simulated client its own link during fixture setup.
  for (unsigned i = 0; i < Clients; ++i) {
    links[i] = new Link{&client, uri, "chat"}; // @z{suppress: allocation_in_loop}
    links[i]->connect();
  }
  ZuCHECK(state.done.timedwait(Zm::now(30)) == 0);
  server.stopAccepting();
  client.stop();
  server.stop();
  links.length(0);
  client.final();
  server.final();
  mx.stop();
  ZuCHECK(!state.errors.load_(), "errors=", state.errors.load_(),
    " last=", Zws::Failure{}.name(state.lastError.load_()));
  ZuCHECK(state.cliMessages.load_() == Clients);
  ZuCHECK(state.srvMessages.load_() == Clients);
}


void rejectTLS(const TempDir &temp)
{
  ZuTestScopeRT(rejectTLS);
  State state;
  static unsigned nextPort = ZwsTestPort::H1Hub;
  state.port = loopbackPort(nextPort++);
  ZuCheckRT(state.port);
  if (!state.port) return;
  ZiMultiplex mx{mxParams()};
  ServerApp serverApp{&state};
  Zws::Server<ServerApp, Zhttp::H1TLS> server{
    &serverApp, ZiIP{"127.0.0.1"}, state.port};
  bool serverInit = server.init(Zhttp::HubConfig{&mx, "3", "4"},
    ProfileConfig<Zhttp::H1TLS>::server(temp));
  ZuCheckRT(serverInit);
  if (!serverInit) { mx.stop(); return; }
  RejectState response;
  RejectTLSClient client{&response};
  RejectTLSClient::Link::RxAllocator *rejectRx =
    RejectTLSClient::Link::rxAllocator(&mx);
  client.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
  Ztls::ClientParams rejectParams{&mx, "3", "4"};
  rejectParams.rxAllocator(rejectRx);
  rejectParams.hub([&temp](auto &p) {
    p.caPath(temp.certPath.cspan()).alpn(ZuSpan<ZuCSpan>{"http/1.1"});
  });
  bool clientInit = client.init(ZuMv(rejectParams));
  ZuCheckRT(clientInit);
  bool mxStarted = mx.start();
  ZuCheckRT(mxStarted);
  if (!mxStarted) return;
  bool started = server.start();
  ZuCheckRT(started);
  if (!started) { server.final(); mx.stop(); return; }
  bool listening = state.listening.timedwait(Zm::now(10)) == 0;
  ZuCheckRT(listening);
  bool clientStarted = clientInit && client.start();
  ZuCheckRT(clientStarted);
  ZmRef<RejectTLSClient::Link> link;
  if (listening && clientStarted) {
    link = new RejectTLSClient::Link{&client};
    link->connect("localhost", state.port, ZiIP{"127.0.0.1"});
    ZuCheckRT(response.done.timedwait(Zm::now(10)) == 0);
    ZuCheckRT(!response.failed,
      log_("rejected TLS H1 opening handshake did not drain its 400 response"));
  }
  server.stopAccepting();
  bool clientStopped = !clientStarted || client.stop();
  bool serverStopped = server.stop();
  ZuCheckRT(clientStopped && serverStopped);
  link = nullptr;
  if (clientInit) client.final();
  server.final();
  mx.stop();
  ZuCheckRT(!state.errors.load_() && state.handshakeErrors.load_() == 1 &&
    state.disconnected.load_() == 1);
}

} // namespace ZwsH1HubTest_

int main(int argc, char **argv)
{
  using namespace ZwsH1HubTest_;

  parse(argc, argv);
#ifdef ZWS_H2_TEST
  ZiTestResidue::init("ZwsH2HubTest");
#elif defined(ZWS_H3_TEST)
  ZiTestResidue::init("ZwsH3HubTest");
#else
  ZiTestResidue::init("ZwsH1HubTest");
#endif
  ZiLog::init("ZwsH1HubTest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();

  TempDir temp;
  ZuTestMain();
  ZuCHECK(temp.init());
  if (temp.certPath && temp.keyPath) {
#ifdef ZWS_H2_TEST
    ZuTestCall(run<Zhttp::H2TLS>, temp);
#elif defined(ZWS_H3_TEST)
    ZuTestCall(run<Zhttp::H3QUIC>, temp);
#else
    ZuTestCall(run<Zhttp::H1TCP>, temp);
    ZuTestCall(run<Zhttp::H1TLS>, temp);
    ZuTestCall(runConcurrentWSS, temp);
    ZuTestCall(rejectTLS, temp);
#endif
  }

  ZiLog::stop();
  return 0;
}

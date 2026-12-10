//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#ifndef _WIN32
#include <sys/socket.h>
#endif

#include <iostream>

#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmPlatform.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/Ztcp.hh>

#include "ZtcpTestPorts.hh"

#include "ZiTestResidue.hh"

using namespace ZuTestUtil;

namespace ZtcpLoopTest {

static Zm::ThreadID mainThread = 0;
static ZmAtomic<unsigned> cbErrors{0}, cbChecks{0};

// ZuTestMgr is single-threaded. Callbacks collect results; only the test thread
// emits TAP, after the native owners have drained.
#define Ztcp_CHECK_RT(x, ...) do { \
  if (Zm::getTID() == mainThread) { ZuCheckRT(x, log_(__VA_ARGS__)); } \
  else { \
    ++cbChecks; \
    if (!(x)) { ++cbErrors; log_(__VA_ARGS__); } \
  } \
} while (0)

constexpr char Ping[] = "ping\r\n";
constexpr char Pong[] = "pong\r\n";
namespace FinishCase {
  enum { None, Data, FlushData, EmptyAfterFlush, Empty };
}
constexpr unsigned FinishPings = ZiIOBuf_DefltSize / (sizeof(Ping) - 1) * 3 + 1;
constexpr unsigned QueuedPings = 128 * 1024 / (sizeof(Ping) - 1);
bool pendingCase(unsigned mode) {
  return mode == FinishCase::FlushData || mode == FinishCase::EmptyAfterFlush;
}
unsigned finishedBytes(unsigned mode) {
  unsigned pings = pendingCase(mode) ? QueuedPings : 0;
  if (mode == FinishCase::Data || mode == FinishCase::FlushData) pings += FinishPings;
  return pings * (sizeof(Ping) - 1);
}

struct State {
  ZmSemaphore		done;
  ZmSemaphore		listening;
  ZmSemaphore		creditParked;
  ZmSemaphore		partialInput;
  ZmSemaphore		finishQueued;
  ZmAtomic<unsigned>	errors{0};
  ZmAtomic<unsigned>	doneCount{0};
  ZmAtomic<unsigned>	clientConnected{0};
  ZmAtomic<unsigned>	serverConnected{0};
  ZmAtomic<unsigned>	creditHold{0}, creditSeen{0}, creditReplies{0};
  ZmAtomic<void *>	serverLink{nullptr};
  ZmAtomic<ZiConnection *>	serverCxn{nullptr};
  ZmAtomic<unsigned>	finishCase{unsigned(FinishCase::None)}, finishOnTx{0};
  Ztc::QueueTelemetry	clientRx;
  Ztc::QueueTelemetry	clientTx;
  Ztc::LinkTelemetry	serverTraffic;
  bool			traffic = false, sawPartial = false;
  ZiIP			ip;
  unsigned		port = 0;
  unsigned		creditMessages = 0;
  unsigned		creditCap = 128;

  void fail() {
    errors = 1;
    done.post();
  }
  void doneOne() {
    if (doneCount.xchAdd(1) < 1) done.post();
  }
};

template <typename Link>
void queueTelemetry(
  Link &link, Ztc::QueueTelemetry &rx, Ztc::QueueTelemetry &tx)
{
  auto linkKey = link.telKey();
  unsigned count = 0;
  unsigned allQueues = link.allQueues(
      [&linkKey, &rx, &tx, &count](Ztc::Queue *queue) {
    auto key = queue->telKey();
    Ztcp_CHECK_RT(key.template p<0>() == linkKey.template p<0>(),
      "telemetry queue owner ID mismatch");
    Ztcp_CHECK_RT(key.template p<1>() == linkKey.template p<1>(),
      "telemetry queue ID mismatch");
    Ztcp_CHECK_RT(key.template p<2>() ==
	(count ? Ztc::QueueType::Tx : Ztc::QueueType::Rx),
      "telemetry queue iteration order mismatch");

    Ztc::QueueTelemetry data;
    data.ownerID = ZuID{} << "dirtyOwner";
    data.id = ZuID{} << "dirty";
    data.inBytes = data.outBytes = data.inCount = data.outCount = 1;
    data.count = data.size = data.full = 1;
    data.type = Ztc::QueueType::Thread;
    queue->telemetry(data);
    Ztcp_CHECK_RT(data.ownerID == key.template p<0>(),
      "queue telemetry owner ID mismatch");
    Ztcp_CHECK_RT(data.id == key.template p<1>(),
      "queue telemetry ID mismatch");
    Ztcp_CHECK_RT(data.type == key.template p<2>(),
      "queue telemetry type mismatch");
    Ztcp_CHECK_RT(!data.full && data.ownerKind == Ztc::QueueOwnerKind::Link &&
        data.ownerProtocol == Ztc::LinkType::TCP &&
        data.occupancyUnit == Ztc::QueueUnit::Buffers,
      "queue capability or owner was not published");
    if (data.type == Ztc::QueueType::Rx) {
      Ztcp_CHECK_RT(!data.size && !data.fullMeasured && !data.outCount &&
          data.departureUnit == Ztc::QueueUnit::Bytes,
        "Rx telemetry units do not match plaintext drainage");
      rx = data;
    } else {
      tx = data;
    }
    ++count;
  });
  Ztcp_CHECK_RT(allQueues == 2, "allQueues returned incorrect count");
  Ztcp_CHECK_RT(count == allQueues,
    "allQueues did not enumerate returned count");
  unsigned repeat = 0;
  link.allQueues([&repeat](Ztc::Queue *queue) {
    auto key = queue->telKey();
    Ztcp_CHECK_RT(key.template p<2>() ==
	(repeat++ ? Ztc::QueueType::Tx : Ztc::QueueType::Rx),
      "allQueues queue order is not stable");
  });
  Ztcp_CHECK_RT(rx.ownerID == linkKey.template p<0>() &&
      tx.ownerID == linkKey.template p<0>(),
    "queue owner ID mismatch");
  Ztcp_CHECK_RT(rx.id == linkKey.template p<1>() &&
      tx.id == linkKey.template p<1>(),
    "queue ID mismatch");
  Ztcp_CHECK_RT(rx.type != tx.type,
    "Rx and Tx queue types do not discriminate the keys");
}

template <typename Link>
void checkQueues(Link &link)
{
  Ztc::QueueTelemetry rx;
  Ztc::QueueTelemetry tx;
  queueTelemetry(link, rx, tx);
}

ZiMxParams mxParams(bool credit = false)
{
  auto params = ZiMxParams()
    .scheduler([](auto &s) {
      s.nThreads(4)
	.thread(1, [](auto &t) { t.isolated(1); })
	.thread(2, [](auto &t) { t.isolated(1); })
	.thread(3, [](auto &t) { t.isolated(1); })
	.thread(4, [](auto &t) { t.isolated(1); }); })
    .rxThread(1).txThread(2);
  if (credit) params.rxBufSize(128);
  return params;
}

template <typename Link>
struct ReserveLayer : public ZiTxLayer<ReserveLayer<Link>, Link> {
  using Base = ZiTxLayer<ReserveLayer<Link>, Link>;

  ReserveLayer(Link &link, unsigned headRoom, unsigned tailRoom) :
    Base{link, headRoom, tailRoom} { }

  ~ReserveLayer() { this->flush(); }

  bool prepareBuf_(ZiIOBuf *, bool) { return true; }
};

template <typename Link>
void sendBytes(Link &link, ZuCSpan s)
{
  auto tx = link.txStream();
  ReserveLayer first{tx, 7, 3};
  ReserveLayer second{first, 11, 5};
  second << s << Zi::flush();
}

bool consume(Ztcp::RxStream &rx, ZuCSpan expected)
{
  unsigned remaining = expected.length();
  bool ok = false;
  rx.consume(
    [&remaining](ZuSpan<uint8_t> span) -> int64_t {
      if (remaining > span.length()) {
	remaining -= span.length();
	return 0;
      }
      return remaining;
    },
    [&ok, expected](ZuSpan<uint8_t> span) {
      ok = span.length() == expected.length() &&
	!memcmp(span.data(), expected.data(), expected.length());
    });
  return ok;
}

struct ClientApp : public Ztcp::Client<ClientApp> {
  struct Link;

  State *state = nullptr;

  ClientApp(State *state_) : state{state_} { }

  unsigned reconnFreq() const { return 0; }
};

struct ClientApp::Link : public Ztcp::CliLink<ClientApp, Link> {
  using Base = Ztcp::CliLink<ClientApp, Link>;
  bool sendEmpty_() { return send_({}, false); }

  Link(ClientApp *app) : Base(app, ZuID{"client"}) { }

  void connected(Ztcp::Connected) {
    m_physical = cxn();
    Ztcp_CHECK_RT(this->stream() == this, "client bidi stream is not link");
    Ztcp_CHECK_RT(cxn() && cxn()->info().rxAllocator == app()->rxAllocator(),
      "outbound connection did not use the hub Rx allocator");
    Link::StreamRef stream = this->stream();
    Ztcp_CHECK_RT(stream, "client stream ref is null");
    auto tx = stream->txStream();
    (void)tx;
    app()->state->clientConnected = 1;
    if (app()->state->traffic) {
      const char payload[100]{};
      sendBytes(*this, ZuCSpan{payload, sizeof(payload)});
      return;
    }
    unsigned count = app()->state->creditMessages;
    if (!count) count = 1;
    for (unsigned i = 0; i < count; ++i) sendBytes(*this, Ping);
  }
  void disconnected(bool) {
    Ztcp_CHECK_RT(!m_physical->txCount(),
      "disconnect completed before I/O Tx drained");
  }

  int process(Ztcp::RxStream &rx) {
    if (!consume(rx, Pong)) return 0;
    if (app()->state->creditMessages &&
	app()->state->creditReplies.xchAdd(1) + 1 < app()->state->creditMessages)
      return 1;
    queueTelemetry(
      *this, app()->state->clientRx, app()->state->clientTx);
    app()->state->doneOne();
    disconnect();
    return 1;
  }
private:
  ZmRef<Cxn> m_physical;
};

struct ServerApp : public Ztcp::Server<ServerApp> {
  struct Link;

  State *state = nullptr;
  unsigned submitted = 0; // physical Tx, reset after each retirement

  ServerApp(State *state_) : state{state_} { }

  ZiConnection *accepted(const ZiCxnInfo &ci);

  ZiIP localIP() const { return state->ip; }
  unsigned localPort() const { return state->port; }
  unsigned nAccepts() const { return 1; }

  void listening(const ZiListenInfo &info) {
    Ztcp_CHECK_RT(info.rxAllocator == rxAllocator(), "listener did not use the hub Rx allocator");
    state->port = info.port;
    state->listening.post();
  }
  void listenFailed(bool) { state->fail(); }
  template <typename Cxn>
  void physicalSending(Cxn *, ZiTxContext &io) {
    auto mode = state->finishCase.load_();
    if (mode == FinishCase::None || mode == FinishCase::Empty) return;
    submitted += io.buf->length;
    Ztcp_CHECK_RT(io.disconnected() == (submitted == finishedBytes(mode)),
      "physical buffer has incorrect finish flag");
  }

};

// Small receive backing makes the credit boundary deterministic with a bounded
// 100-message offer; the kernel TCP MPS itself may be much larger.
struct ServerApp::Link : public Ztcp::SrvLink<ServerApp, Link, Ztcp::RxBufAlloc<128>> {
  using Base = Ztcp::SrvLink<ServerApp, Link, Ztcp::RxBufAlloc<128>>;

  Link(ServerApp *app) : Base(app),
      m_finishCase{unsigned(app->state->finishCase)},
      m_finishOnTx{bool(app->state->finishOnTx)} {
    if (app->state->creditMessages) rxCap_(app->state->creditCap);
  }

  void connected(Ztcp::Connected) {
    m_physical = cxn();
    Ztcp_CHECK_RT(this->stream() == this, "server bidi stream is not link");
    Link::StreamRef stream = this->stream();
    Ztcp_CHECK_RT(stream, "server stream ref is null");
    auto tx = stream->txStream();
    (void)tx;
    app()->state->serverConnected = 1;
    if (m_finishCase != FinishCase::None) {
      if (m_finishOnTx)
	app()->txRun([link = ZmRef(this)] { link->finishOutput(link->txStream_()); });
      else
	finishOutput(txStream());
    }
  }
  template <typename Out>
  void finishOutput(Out out) {
    auto mode = m_finishCase;
    if (pendingCase(mode)) {
      for (unsigned i = 0; i < QueuedPings; ++i) out << Ping;
      out << Zi::flush();
    }
    if (mode == FinishCase::Data || mode == FinishCase::FlushData)
      for (unsigned i = 0; i < FinishPings; ++i) out << Ping;
    out << Zi::finish();
    Ztcp_CHECK_RT(!out.failed(), "public TCP stream rejected finish");
    if (pendingCase(mode)) {
      auto app = this->app();
      app->txRun([cxn = m_physical, app]() mutable {
	app->mx()->txRun([cxn = ZuMv(cxn), app] {
	  Ztcp_CHECK_RT(cxn->txQueue.count_() > 1, "final TCP entry did not queue behind data");
	  app->state->finishQueued.post();
	});
      });
    }
  }
  void disconnected(bool) {
    Ztcp_CHECK_RT(!m_physical->txCount(),
      "disconnect completed before I/O Tx drained");
    if (m_finishCase != FinishCase::None) app()->state->done.post();
  }

  int process(Ztcp::RxStream &rx) {
    auto state = app()->state;
    if (state->traffic) {
      const char payload[160]{};
      if (!consume(rx, ZuCSpan{payload, sizeof(payload)})) {
        if (!state->sawPartial) {
          state->sawPartial = true;
          telemetry(state->serverTraffic);
          state->partialInput.post();
        }
        return 0;
      }
      app()->rxRun([link = ZmRef(this), state] {
        link->telemetry(state->serverTraffic);
        sendBytes(*link, Pong);
      });
      return 1;
    }
    if (app()->state->creditMessages && app()->state->creditHold.load_()) {
      Ztcp_CHECK_RT(!!cxn(), "credit input arrived before connection publication");
      if (cxn() && rx.length() >= app()->state->creditCap +
	  cxn()->info().rxAllocator->capacity() &&
	  !app()->state->creditSeen.xch(1)) app()->state->creditParked.post();
      return 0;
    }
    if (!consume(rx, Ping)) return 0;
    sendBytes(*this, Pong);
    return 1;
  }
private:
  const unsigned m_finishCase;
  const bool m_finishOnTx;
  ZmRef<Cxn> m_physical;
};

ZiConnection *ServerApp::accepted(const ZiCxnInfo &ci)
{
  Ztcp_CHECK_RT(ci.rxAllocator == rxAllocator(), "accepted connection lost the hub Rx allocator");
  ZmRef<Link> link = new Link(this);
  auto cxn = new Link::Cxn(this, ci, link.ptr());
  state->serverLink = link.ptr();
  state->serverCxn = cxn;
  ownLink(ZuMv(link));
  return cxn;
}

void testLoop(
  const char *testName, ZiIP ip, const char *connectIP, unsigned port,
  unsigned creditMessages = 0, bool traffic = false)
{
  ZuTestScopeRT(testName);
  cbErrors = 0; auto priorChecks = cbChecks.load_();

  State state;
  state.ip = ip;
  state.port = port;
  state.creditMessages = creditMessages;
  state.traffic = traffic;
  state.creditHold = !!creditMessages;

  ServerApp server(&state);
  ClientApp client(&state);
  ZiMultiplex mx(mxParams(!!creditMessages));
  Zi::IOBufAllocator *serverTx = ServerApp::Link::txAllocator(&mx);
  Ztcp::ServerParams serverParams(&mx, "3", "4");
  serverParams.txAllocator(serverTx);
  Ztcp_CHECK_RT(server.init(ZuMv(serverParams)),
    "server init failed");
  auto serverRx = server.rxAllocator();
  Ztcp_CHECK_RT(serverRx && serverRx->capacity() == ServerApp::Link::RxBufAlloc::Size,
    "server init did not acquire the link's Rx policy");
  Zi::IOBufAllocator *clientRx = ClientApp::Link::rxAllocator(&mx);
  Zi::IOBufAllocator *clientTx = ClientApp::Link::txAllocator(&mx);
  Ztcp::ClientParams clientParams(&mx, "3", "4");
  clientParams.rxAllocator(clientRx).txAllocator(clientTx);
  Ztcp_CHECK_RT(client.init(ZuMv(clientParams)),
    "client init failed");
  Ztcp_CHECK_RT(client.rxAllocator() == clientRx && clientRx != serverRx,
    "client did not retain the supplied Rx allocator");
  bool mxStarted = mx.start();
  Ztcp_CHECK_RT(mxStarted, "ZiMultiplex start failed");
  if (!mxStarted) return;

  bool serverStarted = server.start();
  bool clientStarted = client.start();
  Ztcp_CHECK_RT(serverStarted && clientStarted,
    "TCP hubs failed to start");
  if (!serverStarted || !clientStarted) {
    if (clientStarted) client.stop();
    if (serverStarted) server.stop();
    client.final();
    server.final();
    mx.stop();
    return;
  }

  server.listen();
  Ztcp_CHECK_RT(state.listening.timedwait(Zm::now(5)) == 0,
    "server listen timed out");

  ZmRef<ClientApp::Link> link = new ClientApp::Link(&client);
  checkQueues(*link);
  link->connect(connectIP, state.port);

  if (traffic) {
    Ztcp_CHECK_RT(!state.partialInput.timedwait(Zm::now(5)), "partial input was not observed");
    Ztcp_CHECK_RT(state.serverTraffic.trafficMeasured && !state.serverTraffic.rxCalls &&
        !state.serverTraffic.rxBytes, "incomplete input contributed to traffic");
    client.txRun([link] {
      Ztcp_CHECK_RT(!link->sendEmpty_(), "empty application send was accepted");
      const char payload[60]{};
      auto tx = link->txStream_();
      tx << ZuCSpan{payload, sizeof(payload)} << Zi::flush();
    });
  }
  if (creditMessages) {
    Ztcp_CHECK_RT(state.creditParked.timedwait(Zm::now(5)) == 0,
      "bounded receive did not park");
    ZmBlock{}([&mx](auto wake) { mx.rxRun([wake = ZuMv(wake)]() mutable { wake(); }); });
    auto cxn = static_cast<ServerApp::Link::Cxn *>(state.serverCxn.load_());
    Ztcp_CHECK_RT(cxn && cxn->rxParked(), "bounded receive did not disarm ingress");
    Ztcp_CHECK_RT(cxn && cxn->rxQueued() <=
	state.creditCap + (uint64_t(cxn->info().rxAllocator->capacity())<<1),
      "queued ingress exceeded credit plus two receive buffers");
    state.creditHold = 0;
    auto serverLink = static_cast<ServerApp::Link *>(state.serverLink.load_());
    if (serverLink) server.rxRun([link = ZmRef<ServerApp::Link>{serverLink}] {
      link->drainRx_();
    });
  }
  Ztcp_CHECK_RT(state.done.timedwait(Zm::now(5)) == 0, "loopback timed out");
  Ztcp_CHECK_RT(!state.errors.load_(), "loopback error");
  Ztcp_CHECK_RT(state.doneCount.load_() == 1, "client did not receive response");
  Ztcp_CHECK_RT(state.clientConnected.load_(), "client did not connect");
  Ztcp_CHECK_RT(state.serverConnected.load_(), "server did not connect");
  Ztcp_CHECK_RT(state.clientTx.inCount >= 1, "Tx ingress count is zero");
  Ztcp_CHECK_RT(state.clientTx.inBytes >= (sizeof(Ping) - 1),
    "Tx ingress bytes omit ping");
  Ztcp_CHECK_RT(!state.clientRx.count, "Rx queue did not drain");
  Ztcp_CHECK_RT(!state.clientTx.count, "Tx queue did not drain");
  if (traffic) {
    ZmBlock{}([&client](auto wake) { client.rxRun([wake = ZuMv(wake)]() mutable { wake(); }); });
    Ztc::LinkTelemetry sample;
    link->telemetry(sample);
    Ztcp_CHECK_RT(sample.trafficMeasured && sample.txCalls == 2 && sample.txBytes == 160 &&
        sample.rxCalls == 1 && sample.rxBytes == sizeof(Pong) - 1,
      "link telemetry omitted an accepted transfer or counted a rejection");
    Ztcp_CHECK_RT(state.serverTraffic.rxCalls == 1 && state.serverTraffic.rxBytes == 160,
      "fragmented input did not produce one successful application call");
  }

  bool clientStopped = client.stop();
  bool serverStopped = server.stop();
  Ztcp_CHECK_RT(clientStopped && serverStopped, "TCP hubs failed to stop");
  client.final();
  server.final();
  mx.stop();
  link = nullptr;
  ZuCheckRT(!cbErrors.load_(), log_("callback checks failed"));
  ZuCheckRT(cbChecks.load_() > priorChecks, log_("callback checks did not run"));
}

void testFinish()
{
  ZuTestScopeRT(testFinish);
  cbErrors = 0;
  State state;
  state.ip = ZiIP{"127.0.0.1"};
  ServerApp server(&state);
  ZiMultiplex mx(mxParams().txBufSize(4096));
  Ztcp::ServerParams params(&mx, "3", "4");
  params.txAllocator(ServerApp::Link::txAllocator(&mx));
  if (!server.init(ZuMv(params)) || !mx.start()) {
    ZuCheckRT(false, log_("finish fixture initialization failed"));
    return;
  }
  if (!server.start()) {
    ZuCheckRT(false, log_("finish server start failed"));
    server.final();
    mx.stop();
    return;
  }
  server.listen();
  bool listening = !state.listening.timedwait(Zm::now(5));
  ZuCheckRT(listening, log_("finish server listen timed out"));
  sockaddr_in peer{};
  peer.sin_family = AF_INET;
  peer.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  peer.sin_port = htons(state.port);
  for (bool onTx : {false, true}) {
    for (auto mode : {FinishCase::Data, FinishCase::FlushData,
	FinishCase::EmptyAfterFlush, FinishCase::Empty}) {
      if (!listening) break;
      server.submitted = 0;
      state.finishOnTx = onTx;
      state.finishCase = unsigned(mode);
      Zi::Socket fd = ::socket(AF_INET, SOCK_STREAM, 0);
#ifdef _WIN32
      DWORD timeout = 5000;
#else
      timeval timeout{5, 0};
#endif
      int receiveBytes = 4096;
      if (Zi::nullSocket(fd) || ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF,
	    reinterpret_cast<const char *>(&receiveBytes), sizeof(receiveBytes)) ||
	  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO,
	    reinterpret_cast<const char *>(&timeout), sizeof(timeout)) ||
	  ::connect(fd, reinterpret_cast<sockaddr *>(&peer), sizeof(peer))) {
	ZuCheckRT(false, log_("finish peer connect failed"));
	if (!Zi::nullSocket(fd)) Zi::closeSocket(fd);
	break;
      }
      if (pendingCase(mode))
	ZuCheckRT(!state.finishQueued.timedwait(Zm::now(5)), log_("final TCP queue timed out"));
      unsigned expected = finishedBytes(mode);
      unsigned bytes = 0;
      bool ordered = true;
      char buf[512];
      int n;
      while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
	for (int i = 0; i < n; ++i, ++bytes)
	  if (buf[i] != Ping[bytes % (sizeof(Ping) - 1)]) ordered = false;
      }
      Zi::closeSocket(fd);
      ZuCheckRT(!n && ordered && bytes == expected,
	log_("finish peer expected ", expected, " bytes then EOF, received ",
	  bytes, ", recv ", n));
      listening = !state.done.timedwait(Zm::now(5));
      ZuCheckRT(listening, log_("finish teardown timed out"));
    }
  }
  server.stop();
  server.final();
  mx.stop();
  ZuCheckRT(!cbErrors.load_(), log_("finish callback checks failed"));
}

class BindPeer {
public:
  ~BindPeer() { if (!Zi::nullSocket(m_fd)) Zi::closeSocket(m_fd); }

  bool connect(uint16_t port) {
    m_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (Zi::nullSocket(m_fd)) return false;
#ifdef _WIN32
    DWORD timeout = 5000;
#else
    timeval timeout{5, 0};
#endif
    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    peer.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    peer.sin_port = htons(port);
    int window = 4096;
    return !::setsockopt(m_fd, SOL_SOCKET, SO_RCVBUF,
        reinterpret_cast<const char *>(&window), sizeof(window)) &&
      !::setsockopt(m_fd, SOL_SOCKET, SO_RCVTIMEO,
        reinterpret_cast<const char *>(&timeout), sizeof(timeout)) &&
      !::connect(m_fd, reinterpret_cast<const sockaddr *>(&peer), sizeof(peer));
  }
  bool send(ZuCSpan bytes) {
    while (bytes) {
      auto n = ::send(m_fd, bytes.data(), bytes.length(), 0);
      if (n <= 0) return false;
      bytes = {bytes.data() + n, bytes.length() - unsigned(n)};
    }
    return true;
  }
  bool expect(ZuCSpan bytes) {
    char buf[64];
    while (bytes) {
      unsigned length = bytes.length();
      if (length > sizeof(buf)) length = sizeof(buf);
      auto n = ::recv(m_fd, buf, length, 0);
      if (n <= 0 || memcmp(buf, bytes.data(), n)) return false;
      bytes = {bytes.data() + n, bytes.length() - unsigned(n)};
    }
    return true;
  }
  bool closed() {
    char buf[256];
    int n;
    do { n = ::recv(m_fd, buf, sizeof(buf), 0); } while (n > 0);
    if (!n) return true;
#ifdef _WIN32
    return WSAGetLastError() == WSAECONNRESET;
#else
    return errno == ECONNRESET;
#endif
  }

private:
  Zi::Socket m_fd = Zi::nullSocket();
};

struct BindServer : Ztcp::Server<BindServer> {
  struct Link;
  using Native = Ztcp::Cxn<BindServer, Link>;
  struct Wire;

  ZmRef<Link>		a, b;
  ZmRef<Wire>		late;
  ZmRef<Native>		displacing; // app Rx, pins the displaced identity
  ZmAtomic<Native *>	delay{nullptr};
  ZmSemaphore		listened, fragmented, parked, queued, moved, rejected, lateClose, pending,
			retired, discardedSetup;
  ZmAtomic<unsigned>	finishErrors{0}, staleBuffers{0}, discarded{0}, deliveries{0},
			admitted{0}, completed{0};
  uint16_t		port = 0;
  bool			fragmentSeen = false, holdB = true, latePeer = false;

  ZiIP localIP() const { return ZiIP{"127.0.0.1"}; }
  uint16_t localPort() const { return 0; }
  unsigned nAccepts() const { return 8; }
  void listening(const ZiListenInfo &info) { port = info.port; listened.post(); }
  void listenFailed(bool) { listened.post(); }
  void pendingConnected(Native *) { pending.post(); }
  void physicalDisconnected(Native *) { retired.post(); }
  ZiConnection *accepted(const ZiCxnInfo &ci);
  int processPending(Native *, Ztcp::RxStream &);
  void queueIncumbent();
  void move();
  void finishFirst();
};

struct BindServer::Link : Ztcp::SrvLink<BindServer, Link, Ztcp::RxBufAlloc<128>> {
  using Base = Ztcp::SrvLink<BindServer, Link, Ztcp::RxBufAlloc<128>>;
  unsigned ready = 0, lost = 0;
  bool setupRejected = false;

  Link(BindServer *app) : Base{app} {
    txErrorFn(ZiTxErrorFn{[app](ZeException &) {
      ++app->finishErrors;
      return false;
    }});
  }
  ~Link() {
    if (setupRejected) app()->discardedSetup.post();
  }
  void bindingRejected_(Cxn *cxn) {
    Ztcp_CHECK_RT(!cxn && app()->rxInvoked(), "native setup rejection identified a live socket");
    setupRejected = true;
  }
  void connected(Ztcp::Connected) { ++ready; }
  void bindingLost(Cxn *, bool, bool) { ++lost; }
  void bindingSent(Cxn *origin, uint64_t, ZmRef<ZiIOBuf>, bool ok) {
    if (origin == app()->displacing) {
      ++app()->completed;
      if (!ok) ++app()->discarded;
    } else if (!ok && app()->a == this) ++app()->staleBuffers;
  }
  int process(Ztcp::RxStream &rx) {
    if (app()->b == this && app()->holdB) {
      if (rx.length() >= 256) app()->parked.post();
      return 0;
    }
    if (!consume(rx, Ping)) return 0;
    ++app()->deliveries;
    sendBytes(*this, Pong);
    return 1;
  }
};

struct BindServer::Wire : Native {
  Wire(BindServer *app, const ZiCxnInfo &ci) : Native{app, ci} { }
  void retire(bool peer) { Native::disconnected(peer); }
  void disconnected(bool peer) override {
    auto server = app();
    if (server->delay.load_() != this) { Native::disconnected(peer); return; }
    server->rxRun([server, wire = ZmRef(this), peer]() mutable {
      server->late = ZuMv(wire);
      server->latePeer = peer;
      server->lateClose.post();
    });
  }
};

ZiConnection *BindServer::accepted(const ZiCxnInfo &ci)
{
  return new Wire(this, ci);
}

int BindServer::processPending(Native *cxn, Ztcp::RxStream &rx)
{
  if (rx.length() < 5) {
    if (!fragmentSeen) { fragmentSeen = true; fragmented.post(); }
    return 0;
  }
  uint8_t identity[5];
  rx.copy(0, identity);
  auto name = ZuCSpan{identity, sizeof(identity)};
  auto target = name == "openA" ? a.ptr() : name == "openB" ? b.ptr() : nullptr;
  if (!target) return -1;
  rx.advance(sizeof(identity));
  auto reply = cxn->allocTxBuf_();
  if (!reply) return -1;
  reply->append("ack");
  if (reply->failed() || !cxn->send(ZuMv(reply))) return -1;
  cxn->bind_(target, [cxn](bool ok) {
    Ztcp_CHECK_RT(ok, "pending bind rejected");
    if (!ok) cxn->disconnect_(false);
  });
  return 1;
}

void BindServer::queueIncumbent()
{
  auto cxn = ZmRef(b->cxn());
  if (!cxn) { Ztcp_CHECK_RT(false, "incumbent vanished"); queued.post(); return; }
  displacing = cxn;
  auto out = b->txStream();
  for (unsigned i = 0; i < QueuedPings; ++i) out << Ping;
  out.flush();
  txRun([this, incumbent = b, cxn = ZuMv(cxn)]() mutable {
    Ztc::LinkTelemetry traffic;
    incumbent->telemetry(traffic);
    admitted = unsigned(traffic.txCalls);
    mx()->txRun([this, cxn = ZuMv(cxn)] {
      Ztcp_CHECK_RT(cxn->txQueue.count_() > 1, "displaced output did not queue");
      queued.post();
    });
  });
}

void BindServer::move()
{
  auto cxn = a->cxn();
  auto incumbent = b->cxn();
  if (!cxn || !incumbent) {
    Ztcp_CHECK_RT(false, "missing original connection");
    moved.post();
    return;
  }
  Ztcp_CHECK_RT(incumbent->rxParked(), "displaced connection did not park");
  delay = incumbent;
  auto stale = a->txStream();
  stale << "stale";
  auto finish = a->txStream();
  cxn->bind_(b, [this, cxn, stale = ZuMv(stale)](bool ok) mutable {
    Ztcp_CHECK_RT(ok && b->cxn() == cxn && !a->cxn(), "move to occupied link failed");
    if (!ok) { moved.post(); return; }
    Ztcp_CHECK_RT(b->lost == 1 && a->lost == 1, "wrong binding loss count after displacement");
    holdB = false;
    auto ready = b->ready;
    bool same = false;
    cxn->bind_(b, [&same](bool ok) { same = ok; });
    Ztcp_CHECK_RT(same && b->ready == ready, "same-link bind was not idempotent");
    sendBytes(*b, "bound");
    cxn->bind_(a, [this, cxn, stale = ZuMv(stale)](bool ok) mutable {
      Ztcp_CHECK_RT(ok && a->cxn() == cxn && !b->cxn(), "move back to origin failed");
      Ztcp_CHECK_RT(a->ready == 2 && b->lost == 2, "wrong callback count after round trip");
      stale.flush();
      moved.post();
    });
  });
  finish << Zi::finish();
}

void BindServer::finishFirst()
{
  auto cxn = a->cxn();
  auto incumbent = b->cxn();
  if (!cxn || !incumbent) {
    Ztcp_CHECK_RT(false, "missing connection for finish-first case");
    rejected.post();
    return;
  }
  auto finish = a->txStream();
  finish << Zi::finish();
  cxn->bind_(b, [this, incumbent = ZmRef(incumbent)](bool ok) {
    Ztcp_CHECK_RT(!ok && b->cxn() == incumbent, "finish-first bind displaced incumbent");
    rejected.post();
  });
}


// Both hubs and workers drain before the stack fixture can be released.
// @z{push; disable: escaping_callback_borrow}
void testBinding()
{
  ZuTestScopeRT(testBinding);
  cbErrors = 0;
  BindServer server;
  ZiMultiplex mx(mxParams(true).txBufSize(4096));
  Ztcp::ServerParams params(&mx, "3", "4");
  params.txAllocator(BindServer::Link::txAllocator(&mx));
  params.pendingRxCap = 128;
  params.pendingTimeout = 30;
  if (!server.init(ZuMv(params)) || !mx.start() || !server.start()) {
    ZuCheckRT(false, log_("binding fixture initialization failed"));
    return;
  }
  // A failed native registration can discard a factory result before connected().
  mx.rxRun([&server] {
    ZmRef<BindServer::Link> initial = new BindServer::Link(&server);
    ZiCxnInfo info{.type = ZiCxnType::TCPIn, .socket = Zi::nullSocket()};
    ZmRef<BindServer::Native> discarded = new BindServer::Native(&server, info, initial.ptr());
    server.ownLink(ZuMv(initial));
  });
  ZuCheckRT(!server.discardedSetup.timedwait(Zm::now(5)),
    log_("never-installed socket left the tentative link owned"));
  server.a = new BindServer::Link(&server);
  server.b = new BindServer::Link(&server);
  server.listen();
  bool listening = !server.listened.timedwait(Zm::now(5)) && server.port;
  ZuCheckRT(listening, log_("binding fixture listen failed"));
  BindPeer c, d;
  bool first = listening && c.connect(server.port) && c.send("o") &&
    !server.fragmented.timedwait(Zm::now(5)) &&
    c.send("penAping\r\n") && c.expect("ackpong\r\n");
  ZuCheckRT(first, log_("fragmented admission or coalesced business input failed"));
  bool second = first && d.connect(server.port) && d.send("openB") && d.expect("ack");
  ZuCheckRT(second, log_("incumbent admission failed"));
  char backlog[512];
  memset(backlog, 'd', sizeof(backlog));
  if (second && d.send(ZuCSpan{backlog, sizeof(backlog)})) {
    ZuCheckRT(!server.parked.timedwait(Zm::now(5)), log_("incumbent park timed out"));
    server.rxRun([&server] { server.queueIncumbent(); });
    ZuCheckRT(!server.queued.timedwait(Zm::now(5)), log_("incumbent queue timed out"));
    server.rxRun([&server] { server.move(); });
    ZuCheckRT(!server.moved.timedwait(Zm::now(5)), log_("binding round trip timed out"));
    ZuCheckRT(!server.lateClose.timedwait(Zm::now(5)), log_("displaced socket did not close"));
    ZuCheckRT(d.closed() && c.expect("bound") && c.send(Ping) && c.expect(Pong),
      log_("move changed physical socket or allowed stale output"));
    server.rxRun([&server] {
      server.delay = nullptr;
      server.b = new BindServer::Link(&server);
      auto late = ZuMv(server.late);
      if (late) late->retire(server.latePeer);
    });
    ZuCheckRT(server.staleBuffers.load_() == 1 && server.finishErrors.load_() == 1,
      log_("old writer or old final did not fail exactly once"));
    BindPeer e;
    if (e.connect(server.port) && e.send("openB") && e.expect("ack")) {
      server.rxRun([&server] { server.finishFirst(); });
      ZuCheckRT(!server.rejected.timedwait(Zm::now(5)), log_("finish-first bind timed out"));
      ZuCheckRT(c.closed() && e.send(Ping) && e.expect(Pong),
        log_("finish-first bind changed incumbent or failed to finish origin"));
    } else {
      ZuCheckRT(false, log_("finish-first fixture could not install incumbent"));
    }
  }

  BindPeer pending;
  ZuCheckRT(listening && pending.connect(server.port), log_("pending stop peer connect failed"));
  ZuCheckRT(server.stop(), log_("TCP stop with pending peer failed"));
  ZuCheckRT(pending.closed(), log_("TCP stop left a pending peer open"));
  server.a = nullptr;
  server.b = nullptr;
  server.displacing = nullptr;
  server.final();
  mx.stop();
  ZuCheckRT(server.admitted.load_() == server.completed.load_() && server.discarded.load_(),
    log_("displaced socket did not complete every admitted buffer exactly once"));
  ZuCheckRT(server.deliveries.load_() == 3 && !cbErrors.load_(),
    log_("binding callback or suffix delivery checks failed"));
}

// @z{pop}

struct DialClient : Ztcp::Client<DialClient> {
  struct Link;
  using Native = Ztcp::Cxn<DialClient, Link>;

  ZmRef<Native>		cxn;
  ZmSemaphore		ready, stopped;
  unsigned		opened = 0, retired = 0; // application Rx

  void pendingConnected(Native *native) {
    ++opened;
    cxn = native;
    ready.post();
  }
  void physicalDisconnected(Native *) { ++retired; }
};

struct DialClient::Link : Ztcp::CliLink<DialClient, Link> {
  void connected(Ztcp::Connected) { }
  void disconnected(bool) { }
  int process(Ztcp::RxStream &) { return 0; }
};

// Shutdown drains the pending connect and the posted stop callback.
// @z{push; disable: escaping_callback_borrow}
void testDial()
{
  ZuTestScopeRT(testDial);
  BindServer server;
  DialClient client;
  ZiMultiplex mx(mxParams());
  Ztcp::ServerParams sp(&mx, "3", "4");
  Ztcp::ClientParams cp(&mx, "3", "4");
  sp.txAllocator(BindServer::Link::txAllocator(&mx));
  cp.txAllocator(DialClient::Link::txAllocator(&mx));
  sp.maxPending = 1;
  sp.pendingTimeout = 2;
  if (!server.init(ZuMv(sp)) || !client.init(ZuMv(cp)) || !mx.start() ||
      !server.start() || !client.start()) {
    ZuCheckRT(false, log_("unbound dial fixture initialization failed"));
    return;
  }
  server.listen();
  bool listening = !server.listened.timedwait(Zm::now(5)) && server.port;
  ZuCheckRT(listening, log_("unbound dial fixture listen failed"));
  if (listening) {
    client.dial<DialClient::Link>(server.localIP(), server.port);
    bool began = !client.ready.timedwait(Zm::now(5)) &&
      !server.pending.timedwait(Zm::now(5));
    ZuCheckRT(began, log_("client did not start an unbound connection"));
    if (began) {
      Ztc::HubTelemetry nativeClient, nativeServer;
      client.telemetry(nativeClient);
      server.telemetry(nativeServer);
      ZuCheckRT(nativeClient.nCxns == 1 && nativeClient.nPendingCxns == 1 &&
        !nativeClient.nLinks && nativeServer.nCxns == 1 &&
        nativeServer.nPendingCxns == 1 && !nativeServer.nLinks,
        log_("pending connections were not counted independently of links"));
      BindPeer extra;
      ZuCheckRT(extra.connect(server.port) && extra.closed(),
        log_("pending admission limit did not close the new peer"));
    }
  }
  ZuCheckRT(client.stop(), log_("client stop failed with unbound connection"));
  ZuCheckRT(client.opened == 1 && client.retired == 1 && client.cxn && !client.cxn->up(),
    log_("client stop did not retire the unbound connection"));
  client.cxn = nullptr;
  Ztc::HubTelemetry stoppedClient;
  client.telemetry(stoppedClient);
  ZuCheckRT(!stoppedClient.nCxns && !stoppedClient.nPendingCxns,
    log_("client stop left pending telemetry"));

  if (listening && !server.retired.timedwait(Zm::now(5)) &&
      !server.retired.timedwait(Zm::now(5))) {
    BindPeer idle;
    ZuCheckRT(idle.connect(server.port) && !server.pending.timedwait(Zm::now(5)) && idle.closed(),
      log_("pending admission deadline did not close the idle peer"));
  } else {
    ZuCheckRT(false, log_("pending peers did not retire before deadline case"));
  }

  if (listening && client.start()) {
    client.rxRun([&client, &server] {
      client.dial<DialClient::Link>(server.localIP(), server.port);
      client.stop([&client](bool ok) {
        Ztcp_CHECK_RT(ok, "client stop failed during pending dial");
        client.stopped.post();
      });
    });
    ZuCheckRT(!client.stopped.timedwait(Zm::now(5)), log_("stop did not await pending dial"));
    ZuCheckRT(client.opened == 1, log_("a cancelled dial published a pending connection"));
  }
  ZuCheckRT(server.stop(), log_("server stop failed after client cancellation"));
  client.final();
  server.final();
  mx.stop();
}

// @z{pop}


namespace ConnectRace {
  enum { Retry, Posted, Stop };
}

struct RaceClient : Ztcp::Client<RaceClient> {
  struct Link;
  using Base = Ztcp::Client<RaceClient>;
  using Native = Ztcp::Cxn<RaceClient, Link>;

  ZmRef<Link>		target;
  ZmSemaphore		ready, logicalClosed, captured, retired, stopped;
  ZmAtomic<unsigned>	connections{0}, holdNative{0};
  ZmFn<>		held;
  bool			pendingNative = false;

  unsigned reconnFreq() const { return 1; }

  template <typename L>
  void rxRun(L &&fn) {
    if (this->mx()->invoked(this->mx()->rxThread()) && holdNative.xch(0)) {
      held = ZuFwd<L>(fn);
      captured.post();
      return;
    }
    Base::rxRun(ZuFwd<L>(fn));
  }
  void release() {
    Base::rxRun([fn = ZuMv(held)]() mutable { if (fn) fn(); });
  }
  void physicalDisconnected(Native *) { retired.post(); }
  void pendingConnected(Native *cxn);
};

struct RaceClient::Link : Ztcp::CliLink<RaceClient, Link> {
  using Base = Ztcp::CliLink<RaceClient, Link>;

  Link(RaceClient *app, uint16_t port) : Base{app, Ztcp::Host{"127.0.0.1"}, port} { }

  void connected(Ztcp::Connected) { ++app()->connections; app()->ready.post(); }
  void connectIP_(ZiIP ip) {
    if (app()->pendingNative) app()->holdNative = 1;
    Base::connectIP_(ip);
  }
  void disconnected(bool) { app()->logicalClosed.post(); }
  int process(Ztcp::RxStream &) { return 0; }
};

void RaceClient::pendingConnected(Native *cxn) { cxn->bind_(target); }

// Stop or a full logical and physical close drains callbacks before teardown.
// @z{push; disable: escaping_callback_borrow}
void testConnectRace(unsigned mode)
{
  cbErrors = 0;
  BindServer server;
  RaceClient client;
  ZiMultiplex mx(mxParams());
  Ztcp::ServerParams sp(&mx, "3", "4");
  Ztcp::ClientParams cp(&mx, "3", "4");
  sp.txAllocator(BindServer::Link::txAllocator(&mx));
  cp.txAllocator(RaceClient::Link::txAllocator(&mx));
  sp.pendingTimeout = 30;
  if (!server.init(ZuMv(sp)) || !client.init(ZuMv(cp)) || !mx.start() ||
      !server.start() || !client.start()) {
    ZuCheckRT(false, log_("connect race fixture initialization failed"));
    return;
  }
  server.listen();
  bool listening = !server.listened.timedwait(Zm::now(5)) && server.port;
  ZuCheckRT(listening, log_("connect race fixture listen failed"));
  if (listening) {
    client.target = new RaceClient::Link(&client, server.port);
    client.pendingNative = mode != ConnectRace::Retry;
    if (client.pendingNative) {
      client.target->connect();
      bool captured = !client.captured.timedwait(Zm::now(5));
      ZuCheckRT(captured, log_("could not hold the native connect result"));
      if (!captured) mode = ConnectRace::Retry;
    }
    if (mode == ConnectRace::Stop) {
      client.stop([&client](bool ok) {
        Ztcp_CHECK_RT(ok, "client stop failed during preselected setup");
        client.stopped.post();
      });
      bool stoppedEarly = !client.stopped.timedwait(Zm::now(1));
      client.release();
      auto retired = !client.retired.timedwait(Zm::now(5));
      auto stopped = stoppedEarly || !client.stopped.timedwait(Zm::now(5));
      ZuCheckRT(!stoppedEarly && retired && stopped && !client.connections.load_(),
        log_("stop did not await rejected preselected native setup"));
    } else {
      client.rxRun([&client, &server, mode] {
        if (mode == ConnectRace::Retry) {
          client.target->connectFailed(true);
          client.target->connectFailed(true);
          Ztc::HubTelemetry sample;
          client.telemetry(sample);
          Ztcp_CHECK_RT(sample.failed == 1 && sample.nLinks == 1 && !sample.down,
            "repeated failures did not leave exactly one failed link");
        }
        client.dial<RaceClient::Link>(server.localIP(), server.port);
      });
      bool first = !client.ready.timedwait(Zm::now(5));
      ZuCheckRT(first, log_("unbound dial did not install the replacement"));
      if (mode == ConnectRace::Posted) {
        client.release();
        ZuCheckRT(!client.retired.timedwait(Zm::now(5)),
          log_("superseded preselected socket did not retire"));
      } else {
        ZuCheckRT(client.ready.timedwait(Zm::now(2)),
          log_("superseded retry reconnected the current link"));
      }
      ZuCheckRT(client.connections.load_() == 1,
        log_("an obsolete connect setup changed the link"));
      Ztc::HubTelemetry sample;
      client.telemetry(sample);
      ZuCheckRT(!sample.failed && sample.up == 1 && sample.nLinks == 1,
        log_("recovery did not remove the failed link contribution"));
    }
    if (client.connections.load_()) {
      client.rxRun([&client] { client.target->disconnect_(); });
      ZuCheckRT(!client.logicalClosed.timedwait(Zm::now(5)),
        log_("replacement link did not close"));
    }
  }
  bool clientStopped = client.stop();
  bool serverStopped = server.stop();
  ZuCheckRT(clientStopped && serverStopped && !cbErrors.load_(),
    log_("connect race fixture did not stop cleanly"));
  client.target = nullptr;
  Ztc::HubTelemetry retired;
  client.telemetry(retired);
  ZuCheckRT(!retired.failed && !retired.nLinks, log_("retired link left occupancy"));
  client.final();
  server.final();
  mx.stop();
}

// @z{pop}

void testStaleConnectRetry()
{
  ZuTestScopeRT(testStaleConnectRetry);
  testConnectRace(ConnectRace::Retry);
}

void testStalePostedConnect()
{
  ZuTestScopeRT(testStalePostedConnect);
  testConnectRace(ConnectRace::Posted);
}

void testStopPreselectedConnect()
{
  ZuTestScopeRT(testStopPreselectedConnect);
  testConnectRace(ConnectRace::Stop);
}

} // namespace ZtcpLoopTest

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZtcpLoopTest::mainThread = Zm::getTID();
  ZiTestResidue::init("ZtcpLoopTest");
  ZiLog::init("ZtcpLoopTest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();
  ZuTestMain();
  ZuTestCall(ZtcpLoopTest::testLoop, "testLoopIPv4", ZiIP{"127.0.0.1"}, "127.0.0.1",
    ZtcpTestPort::Loop4);
  ZuTestCall(ZtcpLoopTest::testLoop, "testLoopIPv6", ZiIP{"::1"}, "::1",
    ZtcpTestPort::Loop6);
  ZuTestCall(ZtcpLoopTest::testLoop, "testCreditIPv4", ZiIP{"127.0.0.1"}, "127.0.0.1",
    ZtcpTestPort::Loop4, 100);
  ZuTestCall(ZtcpLoopTest::testLoop, "testTrafficIPv4", ZiIP{"127.0.0.1"}, "127.0.0.1",
    ZtcpTestPort::Loop4, 0, true);
  ZuTestCall(ZtcpLoopTest::testFinish);
  ZuTestCall(ZtcpLoopTest::testBinding);
  ZuTestCall(ZtcpLoopTest::testDial);
  ZuTestCall(ZtcpLoopTest::testStaleConnectRetry);
  ZuTestCall(ZtcpLoopTest::testStalePostedConnect);
  ZuTestCall(ZtcpLoopTest::testStopPreselectedConnect);
  ZiLog::stop();
  return 0;
}

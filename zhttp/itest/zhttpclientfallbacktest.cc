//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Zhttp Client HTTP/3-to-TLS fallback test

#ifndef _WIN32
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZiFile.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/Zquic.hh>

#include <zof/ZhttpClient.hh>
#include <zof/ZhttpDiscovery.hh>

#include "ZhttpTestUtil.hh"
#include "zhttpitestports.hh"

using namespace ZuTestUtil;

namespace ZhttpClientFallbackTest_ {

using ResponseHeaderList = ZhttpHeaders("alt-svc");
ZhttpHdrCatalogDerive(ResponseHeaders, ResponseHeaderList);
ZhttpHdrCatalogImpl(ResponseHeaders)

struct Resolver {
  using ResolverOps = Zhttp::DiscoveryResolver;

  ResolverOps		ops;
  ZiResolver_::QueryFn	queryFn;
  ZmSemaphore		queried;

  Resolver() : ops{
    .context = this,
    .query = query_,
    .resolve = resolve_,
    .cancel = cancel_
  } { }

  static ZmRef<ZiResolver_::Query> query_(
    void *context, ZiResolver_::Host, uint16_t, uint16_t,
    ZiResolver_::QueryFn fn) {
    auto self = static_cast<Resolver *>(context);
    self->queryFn = ZuMv(fn);
    self->queried.post();
    return {};
  }
  static ZmRef<ZiResolver_::Query> resolve_(
    void *, ZiResolver_::Host, ZiResolver_::ResolveFn fn) {
    if (fn(ZiResolver_::ResolveResult{ZiIP{"127.0.0.1"}}))
      fn(ZiResolver_::ResolveResult{});
    return {};
  }
  static void cancel_(void *context, ZmRef<ZiResolver_::Query>) {
    static_cast<Resolver *>(context)->queryFn =
      ZiResolver_::QueryFn{};
  }

  void noRecord() {
    ZiResolver_::DNSMsg msg;
    for (unsigned i = 0; i < 12; ++i) msg.buf.push(0);
    auto fn = ZuMv(queryFn);
    fn(ZiResolver_::QueryResult{ZuMv(msg)});
  }
};

class ClientApp;
struct Pool;
struct ReqBuilder_;
struct ResParser;

struct ReqBuilder_ : public ZmObject, public Zhttp::ReqBuilder {
  using HdrCatalog = Zhttp::DefltHdrCatalog;

  ClientApp		*app = nullptr;
  Zhttp::URLString	target{"/"};
  uint64_t		key_ = 0;
  bool			replayable_ = true;

  constexpr Zhttp::BodyPolicy::T bodyPolicy() const {
    return Zhttp::BodyPolicy::None;
  }

  template <typename L>
  void operation(L &&l) const {
    l(Zhttp::Method::GET, [this](auto &&emit) {
      emit([this](auto &tx) { tx << target; });
    });
  }
  template <typename L> void protocol(L &&) const { }
  template <typename Key, typename L> void header(L &&) const { }
  template <typename L> void header(L &&) const { }

  void connected(const Zhttp::ConnectedInfo &) { }
  void disconnected(bool) { }
  void connectFailed(bool) { }
  void selected(
    const Zhttp::Endpoint *, uint64_t, uint64_t,
    unsigned, unsigned, Zhttp::Transport::T, Zhttp::Version::T);
  void attemptFailed(
    uint64_t, uint64_t, unsigned, unsigned, unsigned,
    Zhttp::Transport::T, Zhttp::Version::T, bool, bool);
  void fallback(
    uint64_t, uint64_t, uint64_t,
    Zhttp::Transport::T, Zhttp::Version::T);
  void completed(const Zhttp::Result &);

  uint64_t key() const { return key_; }
  uint64_t length() const { return 1; }
  bool replayable() const { return replayable_; }
};

struct ResParser : public Zhttp::Parser {
  using HdrCatalog = ResponseHeaders;

  uint64_t	*bodyBytes = nullptr;
  unsigned	*status_ = nullptr;
  ZtString<>	*altSvc = nullptr;

  bool enable1xx() const { return false; }
  void init(const ReqBuilder_ &);
  void status(unsigned value) { *status_ = value; }
  bool bodyInfo(Zhttp::BodyType::T, uint64_t) { return true; }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t> value) {
    if constexpr (Key{}() == "alt-svc") *altSvc = value;
  }
  template <typename Rx>
  bool body(Rx &rx) {
    return Zhttp::bodyEach(rx,
      [this](ZuSpan<uint8_t> value) { *bodyBytes += value.length(); });
  }
  template <typename Link>
  void complete(Link *, bool) { }

  void reset() {
    bodyBytes = nullptr;
    status_ = nullptr;
    altSvc = nullptr;
  }
};

ZmPQueueDerive(ReqBuilderQ, ReqBuilder_,
  ZmPQueueOverlap<false, ZmPQueueNode<ReqBuilder_,
    ZmPQueueHeapID<"Zhttp.Test.Fallback.ReqBuilder">>>);
using ReqBuilder = ReqBuilderQ::Node;
using TxQ = ZmPQTx<Pool, ReqBuilderQ, ZmPQTxOrdered<false>>;

struct Pool : public ZmHeap<Pool>, public Zhttp::Pool<ClientApp, TxQ, ResParser,
  Zhttp::AllProfiles> {
friend inline ZuStringT<"Zhttp.Test.Fallback.Pool"> ZmHeapID(Pool *);

  using Base = Zhttp::Pool<ClientApp, TxQ, ResParser, Zhttp::AllProfiles>;

  Pool(ClientApp *client) : Base{client} { }

  ReqBuilderQ *txQueue() { return &m_requests; }
  void archive_(ReqBuilder *) { }
  ZmRef<ReqBuilder> retrieve_(ReqBuilderQ::Key, ReqBuilderQ::Key) { return {}; }

private:
  ReqBuilderQ	m_requests;
};

struct ClientAppData {
  using Results = ZtArray<Zhttp::Result, ZtArrayHeapID<"Zhttp.Test.Fallback.Results">>;

  Zhttp::Result	result;
  Results	results;
  ZmSemaphore	done;
  uint64_t	bodyBytes = 0;
  uint64_t	failedRequest = 0;
  uint64_t	failedAttempt = 0;
  uint64_t	fallbackRequest = 0;
  uint64_t	fallbackAttempt = 0;
  uint64_t	fallbackPreviousAttempt = 0;
  unsigned	status = 0;
  unsigned	selectedEvents = 0;
  unsigned	attemptFailedEvents = 0;
  unsigned	fallbackEvents = 0;
  unsigned	completedEvents = 0;
  bool		selectedAltSvcH3 = false;
  bool		selectedQUIC = false;
  ZtString<>	altSvc;
};

class ClientApp : public Zhttp::Client<ClientApp, Pool>, public ClientAppData {
public:
  using Base = Zhttp::Client<ClientApp, Pool>;

  void idle() { }

  ZmRef<ReqBuilder> request() {
    ZmRef<ReqBuilder> request = new ReqBuilder;
    request->app = this;
    request->key_ = m_key++;
    return request;
  }

  void requestCompleted(const Zhttp::Result &result_) {
    result = result_;
    results.push(result_);
    done.post();
  }

private:
  uint64_t	m_key = 0;
};

void ResParser::init(const ReqBuilder_ &req) {
  bodyBytes = &req.app->bodyBytes;
  status_ = &req.app->status;
  altSvc = &req.app->altSvc;
}

void ReqBuilder_::selected(
    const Zhttp::Endpoint *endpoint,
    uint64_t, uint64_t,
    unsigned, unsigned, Zhttp::Transport::T transport,
    Zhttp::Version::T) {
  ++app->selectedEvents;
  app->selectedQUIC |= transport == Zhttp::Transport::QUIC;
  app->selectedAltSvcH3 |= transport == Zhttp::Transport::QUIC && endpoint &&
    endpoint->source == Zhttp::EndpointSource::AltSvc;
}
void ReqBuilder_::attemptFailed(
    uint64_t request, uint64_t attempt,
    unsigned, unsigned, unsigned,
    Zhttp::Transport::T, Zhttp::Version::T,
    bool, bool) {
  ++app->attemptFailedEvents;
  app->failedRequest = request;
  app->failedAttempt = attempt;
}
void ReqBuilder_::fallback(
    uint64_t request, uint64_t attempt, uint64_t previousAttempt,
    Zhttp::Transport::T, Zhttp::Version::T) {
  ++app->fallbackEvents;
  app->fallbackRequest = request;
  app->fallbackAttempt = attempt;
  app->fallbackPreviousAttempt = previousAttempt;
}
void ReqBuilder_::completed(const Zhttp::Result &result) {
  ++app->completedEvents;
  app->requestCompleted(result);
}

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

#ifndef _WIN32
struct ServerProcess {
  pid_t	pid = -1;
  int	eventFD = -1;
};

ServerProcess startServer(
  ZuCSpan root, uint16_t port, ZuCSpan cert, ZuCSpan key)
{
  int ready[2];
  if (::pipe(ready) < 0) return {};
#ifdef __linux__
  pid_t parent = ::getpid();
#endif
  pid_t pid = ::fork();
  if (pid) {
    ::close(ready[1]);
    if (pid < 0) {
      ::close(ready[0]);
      return {};
    }
    return {pid, ready[0]};
  }

  ::close(ready[0]);
#ifdef __linux__
  if (::prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || ::getppid() != parent)
    _exit(127);
#endif

  ZtString<> port_, eventFD;
  port_ << port;
  eventFD << ready[1];
  const char *server = "../util/zhttpd";
  ::execl(
    server, server, root.data(),
    "--https", "--http3", "--addr", "127.0.0.1", "--port", port_.data(),
    "--cert", cert.data(), "--key", key.data(), "--timeout", "5",
    "--event-fd", eventFD.data(),
    static_cast<char *>(nullptr));
  _exit(127);
}

bool serverResponses(int fd, unsigned count)
{
  while (count) {
    pollfd event{fd, POLLIN, 0};
    if (::poll(&event, 1, 10000) <= 0 || !(event.revents & POLLIN))
      return false;
    uint8_t value;
    if (::read(fd, &value, 1) != 1) return false;
    if (value != uint8_t(0x80))
      return false;
    --count;
  }
  return true;
}

bool serverReady(int fd)
{
  bool tls = false, quic = false;
  while (!tls || !quic) {
    pollfd event{fd, POLLIN, 0};
    if (::poll(&event, 1, 10000) <= 0 || !(event.revents & POLLIN))
      return false;
    uint8_t value;
    if (::read(fd, &value, 1) != 1) return false;
    tls |= value == Zhttp::Transport::TLS;
    quic |= value == Zhttp::Transport::QUIC;
  }
  return true;
}

bool stopServer(ServerProcess &server)
{
  if (server.pid <= 0) return false;
  ::kill(server.pid, SIGTERM);
  int status = 0;
  bool stopped = ::waitpid(server.pid, &status, 0) == server.pid &&
    (WIFEXITED(status) || WIFSIGNALED(status));
  ::close(server.eventFD);
  server = {};
  return stopped;
}
#endif

void fallback()
{
  ZuTestScope(fallback);

#ifdef _WIN32
  ZuCHECK(true, "fallback process fixture is POSIX-only");
#else
  Zhttp::Test::TempDir temp;
  ZuCHECK(temp.init("ZhttpFallback"), "create temporary directory");
  ZtString<> cert, key;
  ZuCHECK(
    Zhttp::Test::writeLocalhostCert(temp, cert, key),
    "create localhost certificate");
  Zhttp::Test::TempDir untrusted;
  ZuCHECK(untrusted.init("ZhttpFallbackUntrusted"),
    "create untrusted certificate directory");
  ZtString<> untrustedCert, untrustedKey;
  ZuCHECK(
    Zhttp::Test::writeLocalhostCert(
      untrusted, untrustedCert, untrustedKey),
    "create untrusted QUIC certificate");

  auto root = temp.pathOf("root");
  ZuCHECK(ZiFile::mkdir(root) == Zi::OK, "create fallback document root");
  auto body = temp.pathOf("root/ok");
  ZiFile file;
  ZuCSpan expected{"ok\n"};
  ZuCHECK(file.open(body, ZiFile::Write, 0666) == Zi::OK &&
      file.write(expected.data(), expected.length()) == Zi::OK,
    "create fallback response body");
  file.close();

  uint16_t port = Zhttp::Test::loopbackPort(ZhttpITestPort::ClientFallback);
  ZuCHECK(port, "allocate loopback port");
  if (!port) return;
  ServerProcess server = startServer(root, port, cert, key);
  ZuCHECK(server.pid > 0, "start TLS fallback server");
  if (server.pid <= 0) return;
  bool ready = serverReady(server.eventFD);
  ZuCHECK(ready, "fallback server listens for TLS");
  if (!ready) {
    (void)stopServer(server);
    return;
  }

  ZiMultiplex mx{mxParams()};
  Zhttp::HubConfig hub{&mx, "3", "4"};

  Resolver resolver;
  ClientApp agent;
  auto agentConfig = Zhttp::Config()
    .concurrency(1).requestTimeout(10)
    .protocol(Zhttp::ProtoPolicy::PreferH3).blindH3(true)
    .tcp(true).tls(true).quic(true);
  bool agentInited = agent.init(
    hub, 1, agentConfig, Zhttp::TCPConfig{},
    Zhttp::H2Config{}.tls([&cert](auto &tls) {
      tls.caPath(cert);
    }),
    Zhttp::QUICConfig{}.caPath(untrustedCert).maxIdleTimeout(500));
  agentInited = agentInited && agent.pool(
    0, Zhttp::Destination{ZuBSpan{"127.0.0.1"}, port});
  agent.discoveryResolver(&resolver.ops);
  ZuCHECK(agentInited, "initialize prefer-mode agent");
  bool mxUp = mx.start();
  ZuCHECK(mxUp, "start multiplexer");
  if (!mxUp) {
    (void)stopServer(server);
    return;
  }
  bool agentUp = agentInited && agent.start();
  ZuCHECK(agentUp, "start prefer-mode agent");

  if (agentUp) {
    auto request = agent.request();
    request->target = "/ok";
    {
      agent.send(0, request);
      agent.seal(0);
      bool queried =
	resolver.queried.timedwait(Zm::now(10)) == 0;
      ZuCHECK(queried, "agent requests HTTPS discovery");
      if (queried) {
	resolver.noRecord();
	bool completed = agent.done.timedwait(Zm::now(10)) == 0;
	ZuCHECK(completed, "H3 failure falls back to TLS");
	if (completed) {
	  ZuCHECK(agent.result.ok() &&
	      agent.result.transport == Zhttp::Transport::TLS &&
	      agent.result.httpVersion == Zhttp::Version::H2 &&
	      agent.status == 200 && agent.bodyBytes == expected.length(),
	    "fallback terminal result identifies TLS/H2");
	  ZuCHECK(agent.altSvc, "TLS response contains Alt-Svc");
	  ZuCHECK(agent.selectedEvents == 2 &&
	      agent.attemptFailedEvents == 1 &&
	      agent.fallbackEvents == 1 &&
	      agent.completedEvents == 1,
	    "typed H3-to-H2 fallback transition sequence");
	  ZuCHECK(agent.fallbackRequest == agent.failedRequest &&
	      agent.fallbackPreviousAttempt == agent.failedAttempt,
	    "fallback retains request ID and links distinct attempts");
	  ZuCHECK(agent.failedAttempt && agent.fallbackAttempt &&
	      agent.failedAttempt != agent.fallbackAttempt &&
	      agent.result.request == agent.failedRequest &&
	      agent.result.attempt == agent.fallbackAttempt,
	    "fallback terminal identity uses the TLS attempt");
	}
      }
    }
  }

  ZuCHECK(!agentUp || serverResponses(server.eventFD, 1),
    "fallback response completes before client teardown");

  if (agentInited) agent.stop();
  if (agentInited) agent.final();
  mx.stop();

  ZiMultiplex noReplayMx{mxParams()};
  Resolver noReplayResolver;
  ClientApp noReplayClient;
  bool noReplayInited = noReplayClient.init(
    Zhttp::HubConfig{&noReplayMx, "3", "4"}, 1, agentConfig, Zhttp::TCPConfig{},
    Zhttp::H2Config{}.tls([&cert](auto &tls) {
      tls.caPath(cert);
    }),
    Zhttp::QUICConfig{}.caPath(untrustedCert).maxIdleTimeout(500));
  noReplayInited = noReplayInited && noReplayClient.pool(
    0, Zhttp::Destination{ZuBSpan{"127.0.0.1"}, port});
  noReplayClient.discoveryResolver(&noReplayResolver.ops);
  ZuCHECK(noReplayInited, "initialize no-replay prefer-mode agent");
  mxUp = noReplayMx.start();
  ZuCHECK(mxUp, "start multiplexer for no-replay agent");
  bool noReplayUp = mxUp && noReplayInited && noReplayClient.start();
  ZuCHECK(noReplayUp, "start no-replay prefer-mode agent");
  if (noReplayUp) {
    auto request = noReplayClient.request();
    request->target = "/ok";
    request->replayable_ = false;
    noReplayClient.send(0, request);
    noReplayClient.seal(0);
    bool queried = noReplayResolver.queried.timedwait(Zm::now(10)) == 0;
    ZuCHECK(queried, "no-replay request permits initial HTTPS discovery");
    if (queried) {
      noReplayResolver.noRecord();
      bool completed = noReplayClient.done.timedwait(Zm::now(10)) == 0;
      ZuCHECK(completed, "no-replay H3 failure completes");
      if (completed) {
	ZuCHECK(noReplayClient.result.code == Zhttp::ResultCode::ReplayUnsafe &&
	    noReplayClient.result.transport == Zhttp::Transport::QUIC &&
	    noReplayClient.result.attempt == noReplayClient.failedAttempt,
	  "fallback refusal preserves the failed H3 attempt identity");
	ZuCHECK(noReplayClient.selectedEvents == 1 &&
	    noReplayClient.attemptFailedEvents == 1 &&
	    !noReplayClient.fallbackEvents &&
	    noReplayClient.completedEvents == 1 && !noReplayClient.bodyBytes,
	  "no-replay GET has one terminal attempt without TLS fallback");
      }
    }
  }
  if (noReplayInited) noReplayClient.stop();
  if (noReplayInited) noReplayClient.final();
  noReplayMx.stop();

  ZiMultiplex cacheMx{mxParams()};
  Resolver cacheResolver;
  ClientApp cachedClient;
  auto cacheConfig = Zhttp::Config()
    .concurrency(1).requestTimeout(10)
    .protocol(Zhttp::ProtoPolicy::PreferH3).blindH3(false)
    .tcp(true).tls(true).quic(true);
  bool cacheInited = cachedClient.init(
    Zhttp::HubConfig{&cacheMx, "3", "4"}, 1, cacheConfig, Zhttp::TCPConfig{},
    Zhttp::H2Config{}.tls([&cert](auto &tls) {
      tls.caPath(cert);
    }),
    Zhttp::QUICConfig{}.caPath(cert).maxIdleTimeout(500));
  cacheInited = cacheInited && cachedClient.pool(
    0, Zhttp::Destination{ZuBSpan{"127.0.0.1"}, port});
  cachedClient.discoveryResolver(&cacheResolver.ops);
  ZuCHECK(cacheInited, "initialize cached-routing agent");
  mxUp = cacheMx.start();
  ZuCHECK(mxUp, "start multiplexer for cached-routing agent");
  bool cacheUp = mxUp && cacheInited && cachedClient.start();
  ZuCHECK(cacheUp, "start cached-routing agent");
  if (cacheUp) {
    auto request0 = cachedClient.request();
    auto request1 = cachedClient.request();
    request0->target = "/ok";
    request1->target = "/ok";
    {
      cachedClient.send(0, request0);
      cachedClient.send(0, request1);
      cachedClient.seal(0);
      bool queried =
	cacheResolver.queried.timedwait(Zm::now(10)) == 0;
      ZuCHECK(queried, "first cached-routing request performs discovery");
      if (queried) {
	cacheResolver.noRecord();
	bool completed =
	  cachedClient.done.timedwait(Zm::now(10)) == 0 &&
	  cachedClient.done.timedwait(Zm::now(10)) == 0;
	ZuCHECK(completed, "TLS and cached H3 requests complete");
	if (completed) {
	  ZuCHECK(cachedClient.results.length() == 2 &&
	      cachedClient.results[0].ok() && cachedClient.results[1].ok() &&
	      cachedClient.results[0].transport == Zhttp::Transport::TLS &&
	      cachedClient.results[1].transport == Zhttp::Transport::QUIC &&
	      cachedClient.results[0].httpVersion == Zhttp::Version::H2 &&
	      cachedClient.results[1].httpVersion == Zhttp::Version::H3 &&
	      cachedClient.status == 200 &&
	      cachedClient.bodyBytes == expected.length() * 2,
	    "Alt-Svc moves the second request from TLS/H2 to QUIC/H3");
	  ZuCHECK(cachedClient.selectedAltSvcH3,
	    "second request selects H3 from library-managed Alt-Svc cache");
	}
      }
    }
  }
  ZuCHECK(!cacheUp || serverResponses(server.eventFD, 2),
    "Alt-Svc response wave completes before client teardown");
  if (cacheInited) cachedClient.stop();
  if (cacheInited) cachedClient.final();
  cacheMx.stop();

  ZiMultiplex forcedMx{mxParams()};
  ClientApp forcedClient;
  auto forcedDefaults = Zhttp::Config()
    .concurrency(1).requestTimeout(10)
    .protocol(Zhttp::ProtoPolicy::DisableH3)
    .tcp(true).tls(true).quic(false);
  bool forcedInited = forcedClient.init(
    Zhttp::HubConfig{&forcedMx, "3", "4"}, 1, forcedDefaults,
    Zhttp::TCPConfig{}, Zhttp::H2Config{},
    Zhttp::QUICConfig{}.caPath(cert).maxIdleTimeout(500));
  forcedInited = forcedInited && forcedClient.pool(
    0, Zhttp::Destination{ZuBSpan{"127.0.0.1"}, port},
    Zhttp::Config{}
      .protocol(Zhttp::ProtoPolicy::ForceH3).blindH3(true)
      .tls(false).quic(true));
  ZuCHECK(forcedInited, "initialize forced-H3 pool override");
  mxUp = forcedMx.start();
  ZuCHECK(mxUp, "start multiplexer for forced-H3 agent");
  bool forcedUp = mxUp && forcedInited && forcedClient.start();
  ZuCHECK(forcedUp, "start forced-H3 agent");
  if (forcedUp) {
    auto request = forcedClient.request();
    request->target = "/ok";
    forcedClient.send(0, request);
    forcedClient.seal(0);
    bool completed = forcedClient.done.timedwait(Zm::now(10)) == 0;
    ZuCHECK(completed && forcedClient.result.ok() &&
	forcedClient.result.transport == Zhttp::Transport::QUIC &&
	forcedClient.result.httpVersion == Zhttp::Version::H3 &&
	forcedClient.fallbackEvents == 0,
      "forced-H3 pool completes over QUIC without TLS fallback");
  }
  ZuCHECK(!forcedUp || serverResponses(server.eventFD, 1),
    "forced-H3 response completes before client teardown");
  if (forcedInited) forcedClient.stop();
  if (forcedInited) forcedClient.final();
  forcedMx.stop();

  ZiMultiplex disabledMx{mxParams()};
  ClientApp disabledClient;
  auto disabledDefaults = Zhttp::Config()
    .concurrency(1).requestTimeout(10)
    .protocol(Zhttp::ProtoPolicy::ForceH3)
    .h2Policy(Zhttp::H2Policy::Disable)
    .tcp(true).tls(false).quic(true);
  bool disabledInited = disabledClient.init(
    Zhttp::HubConfig{&disabledMx, "3", "4"}, 1, disabledDefaults, Zhttp::TCPConfig{},
    Zhttp::H2Config{}.tls([&cert](auto &tls) {
      tls.caPath(cert);
    }), Zhttp::QUICConfig{});
  disabledInited = disabledInited && disabledClient.pool(
    0, Zhttp::Destination{ZuBSpan{"127.0.0.1"}, port},
    Zhttp::Config{}
      .protocol(Zhttp::ProtoPolicy::DisableH3)
      .h2Policy(Zhttp::H2Policy::Force)
      .tls(true).quic(false));
  ZuCHECK(disabledInited, "initialize H3-disabled pool override");
  mxUp = disabledMx.start();
  ZuCHECK(mxUp, "start multiplexer for H3-disabled agent");
  bool disabledUp = mxUp && disabledInited && disabledClient.start();
  ZuCHECK(disabledUp, "start H3-disabled agent");
  if (disabledUp) {
    auto request = disabledClient.request();
    request->target = "/ok";
    disabledClient.send(0, request);
    disabledClient.seal(0);
    bool completed = disabledClient.done.timedwait(Zm::now(10)) == 0;
    ZuCHECK(completed && disabledClient.result.ok() &&
	disabledClient.result.transport == Zhttp::Transport::TLS &&
	disabledClient.result.httpVersion == Zhttp::Version::H2 &&
	!disabledClient.selectedQUIC,
      "H3-disabled pool remains on TLS/H2 despite advertised Alt-Svc");
  }
  ZuCHECK(!disabledUp || serverResponses(server.eventFD, 1),
    "H3-disabled response completes before client teardown");
  if (disabledInited) disabledClient.stop();
  if (disabledInited) disabledClient.final();

  disabledMx.stop();
  ZuCHECK(stopServer(server), "stop TLS fallback server");
#endif
}

} // namespace ZhttpClientFallbackTest_

int main(int argc, char **argv)
{
  using namespace ZhttpClientFallbackTest_;

  (void)argc;
  (void)argv;
  ZiTestResidue::init("zhttpclientfallbacktest");
  ZuTestMain();
  ZuTestCall(fallback);
  return 0;
}

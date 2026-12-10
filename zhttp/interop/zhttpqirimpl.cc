//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zhttpqir.hh"

#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <netdb.h>
#include <arpa/inet.h>

#include <zof/ZuMatcher.hh>
#include <zof/ZuTokenizer.hh>
#include <zof/ZtPlatform.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/Zquic.hh>
#include "../src/ZhttpWire.hh"

#include "zhttpd.hh"

namespace Zhttp::QIR {

static constexpr char DefaultWWW[] = "/www";
static constexpr char DefaultDownloads[] = "/downloads";
static constexpr char DefaultCA[] = "/certs/ca.pem";
static constexpr char DefaultCert[] = "/certs/cert.pem";
static constexpr char DefaultKey[] = "/certs/priv.key";
static constexpr char Scheme[] = "https://";
static constexpr char HQGet[] = "GET ";
static constexpr char HQALPN[] = "hq-interop";
static constexpr char H3ALPN[] = "h3";
static constexpr char QIRMigrationModeName[] = "active";
static constexpr char QIRMigrationCIDReserveName[] = "4";
// Rebind tests emulate transparent NAT remapping; a 1s PING restores path
// progress before the simulator's 5s rebind cadence can compound stalls.
static constexpr ZuTime QIRRebindHeartBeat{1};

using H3ReqHeaderList = ZhttpHeaders("user-agent", "accept");
ZhttpHdrCatalogDerive(H3ReqHeaders, H3ReqHeaderList);
ZhttpHdrCatalogImpl(H3ReqHeaders)
using H3RespHeaderList = ZhttpHeaders("location");
ZhttpHdrCatalogDerive(H3RespHeaders, H3RespHeaderList);
ZhttpHdrCatalogImpl(H3RespHeaders)

enum {
  H3DataMax = 100<<20,
  H3StreamDataMax = 16<<20,
  H3DuplexMax = 4096,
  H3UniMax = 16,
  H3RespBodyMax = 100<<20
};

Zquic::MigrationMode::T qirMigrationMode()
{
  return Zquic::MigrationMode::Active;
}

unsigned qirMigrationCIDReserve()
{
  return QIRMigrationCIDReserve;
}

ZuTime qirHeartBeat(Case testCase)
{
  switch (testCase) {
    case RebindPort:
    case RebindAddr:
      return QIRRebindHeartBeat;
    case Handshake:
    case Transfer:
    case HTTP3:
    case ConnectionMigration:
    case Resumption:
    case ZeroRTT:
    case ChaCha20:
    case Retry:
    case ECN:
    case MultiConnect:
    case KeyUpdate:
    case Unsupported:
      return {};
  }
  return {};
}

const char *qirMigrationModeArg()
{
  return QIRMigrationModeName;
}

const char *qirMigrationCIDReserveArg()
{
  return QIRMigrationCIDReserveName;
}

template <typename Params>
static Params qirParams(Params params, const Env &env)
{
  return ZuMv(params)
    .migrationMode(qirMigrationMode())
    .migCIDRes(qirMigrationCIDReserve())
    .chachaOnly(env.testCase == ChaCha20)
    .retryAddrValidate(env.testCase == Retry)
    .ecn(env.testCase == ECN)
    .heartBeat(env.heartBeat);
}

static void setString_(ZtString<> &out, ZuCSpan in)
{
  out.length(0);
  out << in;
}

static void setQLogPath(Zi::Path &out, Role role)
{
  if (!out.length()) return;
  if (out[out.length() - 1] != '/') out << '/';
  out << roleName(role) << ".sqlog";
}

static ZuCSpan env_(const char *(*getenvFn)(const char *), const char *name)
{
  if (const char *v = getenvFn(name)) return ZuCSpan{v};
  return {};
}

static const char *getenv_(const char *name)
{
  return ::getenv(name);
}

static void getpath_(const char *name, Zi::Path &out)
{
  out.length(0);
  if (auto path = Zt::getpath(name)) out = path;
}

static bool scanPort(ZuCSpan s, unsigned &port)
{
  if (!s.length()) return false;
  unsigned v = 0;
  for (unsigned i = 0; i < s.length(); ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    unsigned digit = s[i] - '0';
    if (v > (65535 - digit)/10) return false;
    v = v * 10 + digit;
  }
  if (!v) return false;
  port = v;
  return true;
}

// Numeric parsing deliberately bypasses ZiIP's hostname resolver.
static bool scanAddr(const char *text, bool v6, unsigned port, ZiSockAddr &out)
{
  out.null();
  if (!text || !::strcmp(text, "off")) return true;
  if (v6) {
    in6_addr addr;
    if (::inet_pton(AF_INET6, text, &addr) != 1) return false;
    out.init(ZiIP{addr}, port);
  } else {
    in_addr addr;
    if (::inet_pton(AF_INET, text, &addr) != 1) return false;
    out.init(ZiIP{addr}, port);
  }
  return Zquic::ServerAddrs::valid(out, v6);
}

static bool loadServerAddrs(Env &env, const char *(*getenvFn)(const char *))
{
  const char *prefPort = getenvFn("ZHTTP_QIR_PREF_PORT");
  env.preferredPort = DefaultPreferredPort;
  if (prefPort && !scanPort(ZuCSpan{prefPort}, env.preferredPort)) return false;
  const char *orig4 = getenvFn("ZHTTP_QIR_ORIG4");
  const char *orig6 = getenvFn("ZHTTP_QIR_ORIG6");
  const char *pref4 = getenvFn("ZHTTP_QIR_PREF4");
  const char *pref6 = getenvFn("ZHTTP_QIR_PREF6");
  env.serverAddrs = {};
  if (!scanAddr(orig4, false, env.port, env.serverAddrs.original4) ||
      !scanAddr(orig6, true, env.port, env.serverAddrs.original6) ||
      !scanAddr(pref4 ? pref4 : orig4, false, env.preferredPort,
	env.serverAddrs.preferred4) ||
      !scanAddr(pref6 ? pref6 : orig6, true, env.preferredPort,
	env.serverAddrs.preferred6))
    return false;
  return bool(env.serverAddrs) && env.serverAddrs.normalize();
}

static ZuCSpan trimCRLF(ZuCSpan s)
{
  while (s.length()) {
    char c = s[s.length() - 1];
    if (c != '\r' && c != '\n') break;
    s = ZuCSpan{s.data(), s.length() - 1};
  }
  return s;
}

static bool pathEscape(ZuCSpan path)
{
  if (!path.length() || path[0] != '/') return true;
  ZuCSpan rest{path.data() + 1, path.length() - 1};
  while (rest) {
    ZuCSpan part = ZuTokenizer::Delimited<'/'>::next(rest);
    if (part == "." || part == "..") return true;
  }
  return false;
}

static PathStatus appendOutput(ZuCSpan path, const Zi::Path &downloads,
    Zi::Path &out)
{
  if (!path.length() || path[0] != '/') return PathEmpty;
  if (path[path.length() - 1] == '/') return PathDir;
  if (pathEscape(path)) return PathEscape;
  out.length(0);
  out << downloads;
  if (downloads.length() && downloads[downloads.length() - 1] == '/')
    out << ZuCSpan{path.data() + 1, path.length() - 1};
  else
    out << path;
  return PathOK;
}

static ZiMxParams mxParams_()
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

static ZmSemaphore *sigDone_;

static void sigHandler(int)
{
  if (sigDone_) sigDone_->post();
}

static void installSigHandlers(
  ZmSemaphore *done, struct sigaction &oldInt, struct sigaction &oldTerm)
{
  sigDone_ = done;
  struct sigaction action{};
  action.sa_handler = sigHandler;
  sigemptyset(&action.sa_mask);
  sigaction(SIGINT, &action, &oldInt);
  sigaction(SIGTERM, &action, &oldTerm);
}

static void restoreSigHandlers(
  const struct sigaction &oldInt, const struct sigaction &oldTerm)
{
  sigaction(SIGINT, &oldInt, nullptr);
  sigaction(SIGTERM, &oldTerm, nullptr);
  sigDone_ = nullptr;
}

template <typename L>
static int consumeRx(Zquic::RxStream &rx, L l)
{
  int n = 0;
  while (!rx.empty()) {
    int64_t r = rx.consume(
      [](ZuSpan<uint8_t> span) -> int64_t { return span.length(); },
      [&l](ZuSpan<uint8_t> span) { l(span); });
    if (r < 0) return -1;
    if (!r) break;
    n += int(r);
  }
  return n;
}

struct H3ReqOps {
  const Request	*req = nullptr;

  H3ReqOps(const Request &request_) : req{&request_} { }

  template <typename L>
  void operation(L &&l) const {
    l(Zhttp::Method::GET, [this](auto &&emit) {
      emit([this](auto &tx) { tx << req->path; });
    });
  }
  template <typename L> void host(L &&l) const { l(req->host); }
  template <typename Key, typename L>
  void header(L &&l) const {
    if constexpr (Key{}() == "user-agent")
      l("zhttpqir/1.0");
    else if constexpr (Key{}() == "accept")
      l("*/*");
    else
      l("");
  }
};

template <typename H3Cxn_>
struct H3Request :
  public Zhttp::Builder,
  public Zhttp::H3::Request<H3Request<H3Cxn_>>,
  public H3ReqOps {
  using Base = Zhttp::H3::Request<H3Request<H3Cxn_>>;
  using H3Cxn = H3Cxn_;
  using HdrCatalog = H3ReqHeaders;

  H3Cxn		*h3 = nullptr;
  uint64_t	streamID_ = 0;

  void fields(Zhttp::FieldOutput &output) {
    Zhttp::BuilderFields<H3Request> fields{this,
      &Zhttp::CatalogData<HdrCatalog>::configure()};
    fields.fields(output);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  void headerBase(uint8_t *) { }
  void patch() { }

  H3Request(const Request &request_, H3Cxn &h3_, uint64_t streamID_) :
    H3ReqOps{request_}, h3{&h3_}, streamID_{streamID_} { }

  H3Cxn &h3Cxn() const { return *h3; }
  uint64_t streamID() const { return streamID_; }
  using H3ReqOps::host;
  using H3ReqOps::operation;
  template <typename Key, typename Value, typename L>
  constexpr void header(L &&l) const {
    Zhttp::Builder::template header<Key, Value>(ZuFwd<L>(l));
  }
  template <typename Key, typename L>
  void header(L &&l) const {
    H3ReqOps::template header<Key>(ZuFwd<L>(l));
  }
  template <typename L>
  void header(L &&l) const {
    Zhttp::Builder::header(ZuFwd<L>(l));
  }
};

template <typename StreamRef>
static bool sendH3Request_(const Request &request, StreamRef stream)
{
  using H3Cxn = ZuDecay<decltype(stream->cxn()->h3)>;
  H3Request<H3Cxn> builder{
    request, stream->cxn()->h3, uint64_t(stream->id())};
  auto tx = stream->txStream_();
  if (!builder.begin(tx)) return false;
  return tx.flush(true);
}

struct HQServerLink;
struct HQServerStream;
struct HQServer : public Zquic::Server<HQServer, HQServerLink> {
  using Link = HQServerLink;
  using Stream = HQServerStream;

  Env			env;
  ZmSemaphore		done;
  ZmAtomic<unsigned>	errors = 0;

  HQServer(const Env &env_) : env{env_} { }

  ZmRef<Link> accepted(const Zquic::InitialInfo &);
  ZiIP localIP() const { return ZiIP("::"); }
  unsigned localPort() const { return env.port; }
  Zquic::ServerAddrs serverAddrs() const { return env.serverAddrs; }
  uint32_t maxEarlyData(Link *) {
    return env.testCase == Resumption || env.testCase == ZeroRTT ? 1U<<20 : 0;
  }
  bool allowEarlyStream(Link *, uint64_t, bool) {
    return env.testCase == ZeroRTT;
  }
  void listenFailed(bool) {
    errors = 1;
    done.post();
  }
};

struct HQServerStream :
  public Zquic::SrvStream<HQServerLink, HQServerStream> {
  using Base = Zquic::SrvStream<HQServerLink, HQServerStream>;

  ZtString<>	request;
  ZiFile		file; // App Rx owns file progress; Tx posts producer-credit continuations
  uint64_t	remaining = 0;
  bool		done = false, finished = false;

  using Base::Base;

  int process(Zquic::RxStream &rx);
  bool pumpFile_();
  void txDequeued_();
};

struct HQServerLink :
  public Zquic::SrvCxn<HQServer, HQServerLink, HQServerStream> {
  using Base = Zquic::SrvCxn<HQServer, HQServerLink, HQServerStream>;
  using Base::Base;

  HQServerLink(HQServer *app) : Base{app} { }

  void connected(Zquic::Connected info) {
    if (info.alpn != HQALPN) {
      app()->errors = 1;
      disconnect();
    }
  }
  void disconnected(bool) { }
  void streamed(ZmRef<Stream>) { }
};

ZmRef<HQServer::Link> HQServer::accepted(const Zquic::InitialInfo &)
{
  return new Link{this};
}

int HQServerStream::process(Zquic::RxStream &rx)
{
  if (done) return -1;
  int n = consumeRx(rx, [this](ZuSpan<uint8_t> span) {
    request << span;
  });
  if (n < 0 || (n && !retireRx(unsigned(n)))) return -1;
  if (!this->rxComplete()) return n ? 1 : 0;

  done = true;
  HqRequest req;
  if (parseHQRequest(request, req) != PathOK) {
    this->cxn()->app()->errors = 1;
    this->cxn()->disconnect();
    return -1;
  }
  Zi::Path path;
  if (mapHQPath(req.path, this->cxn()->app()->env.www, path) != PathOK) {
    this->cxn()->app()->errors = 1;
    this->cxn()->disconnect();
    return -1;
  }
  if (file.open(path, ZiFile::ReadOnly | ZiFile::NoFollow | ZiFile::GC) != Zi::OK) {
    this->cxn()->app()->errors = 1;
    this->cxn()->disconnect();
    return -1;
  }
  auto stat = file.fstat();
  if (!stat || stat.isdir() || stat.size() > 128 * 1024 * 1024) {
    file.close();
    this->cxn()->app()->errors = 1;
    this->cxn()->disconnect();
    return -1;
  }
  remaining = stat.size();
  if (!pumpFile_()) {
    this->cxn()->app()->errors = 1;
    this->cxn()->disconnect();
    return -1;
  }
  return 1;
}

bool HQServerStream::pumpFile_()
{
  if (finished) return true;
  if (this->cxn()->disconnecting_() || this->stopReceived()) {
    finished = true;
    file.close();
    return true;
  }
  enum { ChunkSize = 64<<10 };
  if (!remaining) {
    finished = true;
    file.close();
    return this->cxn()->send(ZmRef<HQServerStream>{this}, ZuBSpan{}, true);
  }
  unsigned count = remaining < ChunkSize ? unsigned(remaining) : unsigned(ChunkSize);
  auto buf = this->cxn()->app()->streamTxAllocator()->allocBuf(nullptr, count);
  if (!buf) return false;
  int n = file.read(buf->data(), count);
  if (n <= 0 || unsigned(n) > count) {
    finished = true;
    file.close();
    return false;
  }
  buf->length = unsigned(n);
  remaining -= unsigned(n);
  bool final = !remaining;
  if (final) { finished = true; file.close(); }
  return this->cxn()->send(ZmRef<HQServerStream>{this}, ZuMv(buf), final);
}

void HQServerStream::txDequeued_()
{
  // Keep one unsent file chunk. QUIC recovery retains preceding chunks until
  // acknowledged; producer credit lets the next chunk sustain wire progress.
  auto link = ZmRef{this->cxn()};
  link->app()->rxRun([link = ZuMv(link), stream = ZmRef<HQServerStream>{this}]() mutable {
    if (!stream->pumpFile_()) {
      link->app()->errors = 1;
      link->disconnect();
    }
  });
}

struct HQClient : public Zquic::Client<HQClient> {
  struct Link;
  struct Stream;
  using Ticket = ZtArray<uint8_t, ZtArrayHeapID<"Zhttp.QIR.Ticket">>;
  using TicketParams = Zquic::TransportParams;

  Env			env;
  Requests		requests;
  ZmSemaphore		done;
  ZmSemaphore		ticketReady;
  Ticket		ticket;
  TicketParams		ticketParams;
  ZmAtomic<unsigned>	requestLimit = 0;
  ZmAtomic<unsigned>	doneCount = 0;
  ZmAtomic<unsigned>	errors = 0;

  HQClient(const Env &env_, Requests requests_) :
    env{env_}, requests{ZuMv(requests_)},
    requestLimit{unsigned(requests.length())} { }

  void finish(bool ok) {
    if (!ok) errors = 1;
    if (++doneCount >= requestLimit) done.post();
  }
  void fail() {
    errors = 1;
    done.post();
  }
  bool earlyData(Zquic::CliLink<HQClient, Link> *, ZuBSpan &sessionTicket,
      const Zquic::TransportParams *&remembered, ZuBSpan &appParams) {
    if ((env.testCase != Resumption && env.testCase != ZeroRTT) ||
	!ticket.length()) return false;
    sessionTicket = ZuBSpan{ticket.data(), ticket.length()};
    remembered = &ticketParams;
    appParams = {};
    return true;
  }
  void saveEarlyData(Zquic::CliLink<HQClient, Link> *, ZuBSpan sessionTicket,
      const Zquic::TransportParams &params) {
    if ((env.testCase != Resumption && env.testCase != ZeroRTT) ||
	!sessionTicket || ticket.length()) return;
    ticket.length(sessionTicket.length());
    memcpy(ticket.data(), sessionTicket.data(), sessionTicket.length());
    ticketParams = params;
    ticketReady.post();
  }
  bool allowEarlyStream(Link *, uint64_t, bool) {
    return env.testCase == ZeroRTT;
  }
  void earlyDataReady(Link *);
};

struct HQClient::Stream :
  public Zquic::CliStream<HQClient::Link, HQClient::Stream> {
  using Base = Zquic::CliStream<HQClient::Link, HQClient::Stream>;

  unsigned	requestIndex = unsigned(-1);
  ZiFile	file;
  bool		done = false;

  using Base::Base;

  int process(Zquic::RxStream &rx);
};

struct HQClient::Link :
  public Zquic::CliCxn<HQClient, HQClient::Link, HQClient::Stream> {
  using Base = Zquic::CliCxn<HQClient, HQClient::Link, HQClient::Stream>;
  using Base::Base;

  unsigned nextRequest = 0; // Rx owns stream admission and request ordering.

  HQClient::Stream *streamFor(uint64_t streamID) {
    return findStream(int64_t(streamID));
  }

  void connected(Zquic::Connected info) {
    if (info.alpn != HQALPN) {
      app()->fail();
      return;
    }
    connected_();
  }
  void handshakeConfirmed() {
    if (app()->env.testCase != KeyUpdate) return;
    auto link = ZmRef(this);
    app()->txInvoke([link = ZuMv(link)]() mutable {
      if (!link->txInitiateKeyUpdate() ||
	  !link->sendPingProbe(Zquic::PktNumSpace::AppData))
	link->app()->fail();
    });
  }
  void connected_() {
    while (nextRequest < app()->requestLimit &&
	localStreamsOpened(Zquic::StreamType::Duplex) <
	  peerStreamLimit(Zquic::StreamType::Duplex)) {
      unsigned i = nextRequest++;
      auto stream = this->stream(Zquic::StreamType::Duplex);
      if (!stream) {
	app()->fail();
	return;
      }
      stream->requestIndex = i;
      if (stream->file.open(app()->requests[i].output,
	  ZiFile::Write | ZiFile::Create | ZiFile::Truncate | ZiFile::GC,
	  0666) != Zi::OK) {
	app()->fail();
	return;
      }
      ZtString<> line;
      if (!buildHQRequestLine(app()->requests[i].path, line) ||
	  !send(stream, line, true)) {
	app()->fail();
	return;
      }
    }
  }
  void streamCredit(Zquic::StreamType::T type) {
    if (type == Zquic::StreamType::Duplex) connected_();
  }
  void disconnected(bool) {
    if (app()->doneCount < app()->requestLimit) app()->fail();
  }
  void connectFailed(bool) { app()->fail(); }
  void streamed(ZmRef<Stream>) { }
};

void HQClient::earlyDataReady(Link *link)
{
  if (env.testCase != ZeroRTT) return;
  rxInvoke([link = ZmRef{link}]() mutable { link->connected_(); });
}

int HQClient::Stream::process(Zquic::RxStream &rx)
{
  if (done) return -1;
  if (requestIndex >= this->cxn()->app()->requests.length()) {
    this->cxn()->app()->fail();
    return -1;
  }
  bool ok = true;
  int n = consumeRx(rx, [this, &ok](ZuSpan<uint8_t> span) {
    if (span.length() &&
	file.write(span.data(), span.length()) != Zi::OK)
      ok = false;
  });
  if (n < 0 || (n && !retireRx(unsigned(n))) || !ok) {
    this->cxn()->app()->fail();
    return -1;
  }
  if (this->rxComplete()) {
    done = true;
    file.close();
    this->cxn()->app()->finish(true);
    return 1;
  }
  return n ? 1 : 0;
}

struct H3Client : public Zquic::Client<H3Client> {
  struct Link;
  struct Stream;

  Env			env;
  Requests		requests;
  ZmSemaphore		done;
  ZmAtomic<unsigned>	doneCount = 0;
  ZmAtomic<unsigned>	errors = 0;

  H3Client(const Env &env_, Requests requests_) :
    env{env_}, requests{ZuMv(requests_)} { }

  void finish(bool ok) {
    if (!ok) errors = 1;
    if (++doneCount >= requests.length()) done.post();
  }
  void fail() {
    errors = 1;
    done.post();
  }
  uint64_t maxStreamsDuplex() const {
    return requests.length() > H3DuplexMax ? requests.length() : H3DuplexMax;
  }
  uint64_t maxStreamsSimplex() const { return H3UniMax; }
};

struct H3ResponseParser :
  public Zhttp::Parser,
  public Zhttp::H3::Parser<H3ResponseParser, false> {
  using Base = Zhttp::H3::Parser<H3ResponseParser, false>;
  using Base::reset;
  using State = Base::State;
  using HdrCatalog = H3RespHeaders;

  H3Client::Stream	*stream = nullptr;
  unsigned		status_ = 0;

  const Zhttp::CatalogView &catalog() const {
    return Zhttp::CatalogData<HdrCatalog>::configure();
  }
  using Zhttp::Parser::header;
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    Zhttp::parserHeader(*this, section, id,
      id < 0 ? -1 : catalog().valueMatch(id, value), name, value);
  }
  void header(Zhttp::FieldSection::T section, int id, int fixed, ZuBSpan name,
    ZuSpan<uint8_t> value) {
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  H3ResponseParser() : Base{H3RespBodyMax} { }

  void bind(H3Client::Stream *stream_);
  Zhttp::H3::QPackRxTable *qpackRx() const;
  bool qpackDecoderWrite(ZuBSpan span) const;
  uint64_t streamID() const;
  void status(unsigned status) { status_ = status; }
  template <typename Rx>
  bool body(Rx &rx);
  void complete(State::T state);
  bool bodyInfo(Zhttp::BodyType::T, uint64_t) { return true; }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t>) { }
};

struct H3Client::Stream :
  public Zquic::CliStream<H3Client::Link, H3Client::Stream>,
  public Zhttp::H3::CxnParser<H3Client::Stream> {
  using Base = Zquic::CliStream<H3Client::Link, H3Client::Stream>;
  using CxnParser = Zhttp::H3::CxnParser<H3Client::Stream>;

  H3ResponseParser	parser;
  unsigned	requestIndex = unsigned(-1);
  ZiFile	file;
  bool		done = false;

  using Base::Base;

  int process(Zquic::RxStream &rx);
  Zhttp::H3::CxnState::T h3State() const;
  void h3State(Zhttp::H3::CxnState::T);
  bool peerControlStream();
  bool peerEncoderStream();
  bool peerDecoderStream();
  Zhttp::H3::QPackRxTable *qpackRx();
  bool qpackTxInsn(Zhttp::H3::QPackInsn::T, uint64_t);
  bool qpackTxMaxCapacity(uint64_t);
  void complete(bool ok);
};

struct H3Client::Link :
  public Zquic::CliCxn<H3Client, H3Client::Link, H3Client::Stream> {
  using Base = Zquic::CliCxn<H3Client, H3Client::Link, H3Client::Stream>;
  using H3Cxn = Zhttp::H3::Cxn<Link, ZmRef<Stream>>;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  H3Cxn				h3;

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  Zhttp::H3::QPackTxTable	h3Tx;

  using Base::Base;

  H3Client::Stream *streamFor(uint64_t streamID) {
    return findStream(int64_t(streamID));
  }

  void connected(Zquic::Connected info) {
    if (info.alpn != H3ALPN) {
      app()->fail();
      return;
    }
    h3.link_ = this;
    ZiTxErrorFn txError = h3.txError;
    unsigned requests = app()->requests.length();
    auto link = ZmRef(this);
    auto streams = H3Cxn::openLocalStreams(*link, txError);
    app()->txInvoke([link, streams = ZuMv(streams), requests]() mutable {
      auto limits = Zhttp::H3::Params{}.qpackLimits();
      bool ok = link->h3Tx.init(limits.txCapacity, limits.txSections);
      link->app()->rxInvoke([link, streams = ZuMv(streams), ok, requests]() mutable {
        if (!ok || !link->h3.openLocal(*link, ZuMv(streams))) {
          link->app()->fail();
          return;
        }
        for (unsigned i = 0; i < requests; ++i)
          link->opened(i, link->stream(Zquic::StreamType::Duplex));
      });
    });
  }
  void opened(unsigned i, ZmRef<Stream> stream) {
    if (!h3.localOpen) return;
    if (!stream) {
      app()->fail();
      return;
    }
    stream->requestIndex = i;
    stream->parser.bind(stream);
    stream->parser.reset();
    if (stream->file.open(app()->requests[i].output,
	ZiFile::Write | ZiFile::Create | ZiFile::Truncate | ZiFile::GC,
	0666) != Zi::OK) {
      app()->fail();
      return;
    }
    app()->txRun([link = this, stream = ZuMv(stream), i]() mutable {
      if (!sendH3Request_(link->app()->requests[i], stream))
	link->app()->rxRun([link]() { link->app()->fail(); });
    });
  }
  void disconnected(bool) {
    if (app()->doneCount < app()->requests.length()) app()->fail();
  }
  void connectFailed(bool) { app()->fail(); }
  void streamed(ZmRef<Stream>) { }

  Zhttp::H3::QPackTxTable *qpackTx() {
    ZmAssert(app()->txInvoked());
    return &h3Tx;
  }
};

void H3ResponseParser::bind(H3Client::Stream *stream_)
{
  stream = stream_;
  bodyAllocator(stream->cxn()->app()->mx()->findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
}

Zhttp::H3::QPackRxTable *H3ResponseParser::qpackRx() const
{
  return stream ? &stream->cxn()->h3.qpackRxTable : nullptr;
}

bool H3ResponseParser::qpackDecoderWrite(ZuBSpan span) const
{
  return stream && stream->cxn()->h3.qpackDecoderWrite(span);
}

uint64_t H3ResponseParser::streamID() const
{
  return stream ? uint64_t(stream->id()) : 0;
}

template <typename Rx>
bool H3ResponseParser::body(Rx &rx)
{
  bool accepted = true;
  bool consumed = Zhttp::bodyEach(
    rx, [this, &accepted](ZuSpan<uint8_t> body) {
      if (!stream || !body.length()) return;
      if (stream->file.write(body.data(), body.length()) != Zi::OK) {
	accepted = false;
	stream->complete(false);
      }
    });
  return consumed && accepted;
}

void H3ResponseParser::complete(State::T state)
{
  if (!stream) return;
  bool ok = state == State::Complete && status_ >= 200 && status_ < 300;
  stream->complete(ok);
}

int H3Client::Stream::process(Zquic::RxStream &rx)
{
  if (Zquic::StreamID::uni(uint64_t(this->id()))) {
    auto s = this->CxnParser::process(*this);
    if (s == Zhttp::H3::CxnState::Error) {
      this->cxn()->app()->fail();
      return -1;
    }
    (void)rx;
    return 0;
  }
  auto s = parser.process(*this);
  if (s == H3ResponseParser::State::Error ||
      s == H3ResponseParser::State::Cancelled) {
    complete(false);
    return -1;
  }
  if (s == H3ResponseParser::State::Complete) return 1;
  return done ? -1 : 0;
}

Zhttp::H3::CxnState::T H3Client::Stream::h3State() const
{
  return this->cxn()->h3.state;
}

void H3Client::Stream::h3State(Zhttp::H3::CxnState::T state)
{
  this->cxn()->h3.state = state;
}

bool H3Client::Stream::peerControlStream()
{
  return this->cxn()->h3.peerControlStream();
}

bool H3Client::Stream::peerEncoderStream()
{
  return this->cxn()->h3.peerEncoderStream();
}

bool H3Client::Stream::peerDecoderStream()
{
  return this->cxn()->h3.peerDecoderStream();
}

Zhttp::H3::QPackRxTable *H3Client::Stream::qpackRx()
{
  return this->cxn()->h3.qpackRx();
}

bool H3Client::Stream::qpackTxInsn(
  Zhttp::H3::QPackInsn::T type, uint64_t value)
{
  return this->cxn()->h3.qpackTxInsn(type, value);
}

bool H3Client::Stream::qpackTxMaxCapacity(uint64_t capacity)
{
  return this->cxn()->h3.qpackTxMaxCapacity(capacity);
}

void H3Client::Stream::complete(bool ok)
{
  if (done) return;
  done = true;
  file.close();
  this->cxn()->app()->finish(ok);
}

ZuCSpan roleName(Role role)
{
  switch (role) {
    case Client: return "client";
    case Server: return "server";
  }
  return {};
}

struct RoleIDs { using Keys = ZuStringTL<"client", "server">; };
struct CaseIDs {
  using Keys = ZuStringTL<
    "handshake", "transfer", "http3", "rebind-port", "rebind-addr",
    "connectionmigration", "resumption", "zerortt", "chacha20", "retry",
    "ecn", "multiconnect", "keyupdate">;
};

bool parseRole(ZuCSpan s, Role &role)
{
  static constexpr auto matcher = ZuMatcher<RoleIDs>();
  int i = matcher.exact(s);
  if (i < 0) return false;
  role = i;
  return true;
}

ZuCSpan caseName(Case testCase)
{
  switch (testCase) {
    case Handshake: return "handshake";
    case Transfer: return "transfer";
    case HTTP3: return "http3";
    case RebindPort: return "rebind-port";
    case RebindAddr: return "rebind-addr";
    case ConnectionMigration: return "connectionmigration";
    case Resumption: return "resumption";
    case ZeroRTT: return "zerortt";
    case ChaCha20: return "chacha20";
    case Retry: return "retry";
    case ECN: return "ecn";
    case MultiConnect: return "multiconnect";
    case KeyUpdate: return "keyupdate";
    case Unsupported: return "unsupported";
  }
  return {};
}

Case parseCase(ZuCSpan s)
{
  static constexpr auto matcher = ZuMatcher<CaseIDs>();
  int i = matcher.exact(s);
  return i < 0 ? Unsupported : i;
}

bool caseSupported(Case testCase)
{
  switch (testCase) {
    case Handshake:
    case Transfer:
    case HTTP3:
    case RebindPort:
    case RebindAddr:
    case ConnectionMigration:
    case Resumption:
    case ZeroRTT:
    case ChaCha20:
    case Retry:
    case ECN:
    case MultiConnect:
    case KeyUpdate:
      return true;
    case Unsupported:
      return false;
  }
  return false;
}

bool caseH3(Case testCase)
{
  return testCase == HTTP3;
}

bool caseHQ(Case testCase)
{
  switch (testCase) {
    case Handshake:
    case Transfer:
    case RebindPort:
    case RebindAddr:
    case ConnectionMigration:
    case Resumption:
    case ZeroRTT:
    case ChaCha20:
    case Retry:
    case ECN:
    case MultiConnect:
    case KeyUpdate:
      return true;
    case HTTP3:
    case Unsupported:
      return false;
  }
  return false;
}

int loadEnv(Role role, Env &env, const char *(*getenvFn)(const char *),
    GetPathFn getpathFn)
{
  ZuCSpan testCase = env_(getenvFn, "TESTCASE");
  if (!testCase.length()) return Usage;
  env.testCase = parseCase(testCase);
  if (env.testCase == ConnectionMigration && role == Client) return Usage;
  if (env.testCase != ConnectionMigration && !caseSupported(env.testCase))
    return UnsupportedStatus;
  env.heartBeat = qirHeartBeat(env.testCase);

  setString_(env.requests, env_(getenvFn, "REQUESTS"));
  getpathFn("SSLKEYLOGFILE", env.keyLog);
  getpathFn("ZHTTP_QIR_WWW", env.www);
  if (!env.www) env.www = DefaultWWW;
  getpathFn("ZHTTP_QIR_DOWNLOADS", env.downloads);
  if (!env.downloads) env.downloads = DefaultDownloads;
  getpathFn("ZHTTP_QIR_CA", env.ca);
  if (!env.ca) env.ca = DefaultCA;
  getpathFn("ZHTTP_QIR_CERT", env.cert);
  if (!env.cert) env.cert = DefaultCert;
  getpathFn("ZHTTP_QIR_KEY", env.key);
  if (!env.key) env.key = DefaultKey;
  getpathFn("QLOGDIR", env.qlogPath);
  setQLogPath(env.qlogPath, role);

  env.port = DefaultPort;
  ZuCSpan port = env_(getenvFn, "ZHTTP_QIR_PORT");
  if (getenvFn("ZHTTP_QIR_PORT") && !scanPort(port, env.port)) return Usage;
  env.serverAddrs = {};
  env.preferredPort = DefaultPreferredPort;
  if (env.testCase == ConnectionMigration && !loadServerAddrs(env, getenvFn))
    return Usage;
  if (!caseSupported(env.testCase)) return UnsupportedStatus;
  if (role == Client && !env.requests.length()) return Usage;

  return OK;
}

int parseRequests(ZuCSpan requests, const Zi::Path &downloads, Requests &out)
{
  out.length(0);
  requests.trim();
  while (requests) {
    ZuCSpan url = ZuTokenizer::WhiteSpace::next(requests);
    if (!url.length()) break;
    Request request;
    if (mapURL(url, downloads, request) != PathOK)
      return Usage;
    out.push(request);
  }
  return out.length() ? OK : Usage;
}

PathStatus mapURL(ZuCSpan url, const Zi::Path &downloads, Request &request)
{
  if (!url.match(Scheme)) return PathBadScheme;
  setString_(request.url, url);

  unsigned i = (sizeof(Scheme) - 1), n = url.length();
  unsigned hostStart = i;
  while (i < n && url[i] != '/' && url[i] != ':' &&
      url[i] != '?' && url[i] != '#')
    ++i;
  if (i <= hostStart) return PathEmpty;
  setString_(request.host, ZuCSpan{url.data() + hostStart, i - hostStart});
  request.port = DefaultPort;
  if (i < n && url[i] == ':') {
    unsigned portStart = ++i;
    while (i < n && url[i] >= '0' && url[i] <= '9') ++i;
    if (i <= portStart ||
	!scanPort(ZuCSpan{url.data() + portStart, i - portStart},
	  request.port))
      return PathEmpty;
  }
  if (i >= n) return PathEmpty;
  if (url[i] != '/') return PathEmpty;
  unsigned pathStart = i;
  while (i < n && url[i] != '?' && url[i] != '#') ++i;
  ZuCSpan path{url.data() + pathStart, i - pathStart};
  if (!path.length() || path == "/") return PathEmpty;
  setString_(request.path, path);
  return appendOutput(path, downloads, request.output);
}

PathStatus parseHQRequest(ZuCSpan line, HqRequest &request)
{
  line = trimCRLF(line);
  if (!line.match(HQGet)) return PathEscape;
  ZuCSpan path{line.data() + (sizeof(HQGet) - 1), line.length() - (sizeof(HQGet) - 1)};
  if (!path.length()) return PathEmpty;
  if (path[path.length() - 1] == '/') return PathDir;
  if (pathEscape(path)) return PathEscape;
  setString_(request.path, path);
  return PathOK;
}

PathStatus mapHQPath(ZuCSpan path, const Zi::Path &www, Zi::Path &file)
{
  if (!path.length() || path[0] != '/') return PathEmpty;
  if (path[path.length() - 1] == '/') return PathDir;
  if (pathEscape(path)) return PathEscape;
  file.length(0);
  file << www;
  if (www.length() && www[www.length() - 1] == '/')
    file << ZuCSpan{path.data() + 1, path.length() - 1};
  else
    file << path;
  return PathOK;
}

bool buildHQRequestLine(ZuCSpan path, ZtString<> &line)
{
  if (!path.length() || path[0] != '/' || path[path.length() - 1] == '/' ||
      pathEscape(path))
    return false;
  line.length(0);
  line << "GET " << path << "\r\n";
  return true;
}

bool ensureParentDirs(const Zi::Path &path)
{
  Zi::Path dir = ZiFile::dirname(path);
  if (!dir || dir == "." || ZiStat{dir}.isdir()) return true;

  ZtArray<Zi::Path> stack;
  Zi::Path cur{dir};
  while (cur && cur != "." && !ZiStat{cur}.isdir()) {
    stack.push(cur);
    Zi::Path parent = ZiFile::dirname(cur);
    if (parent == cur) break;
    cur = ZuMv(parent);
  }
  for (int i = int(stack.length()); --i >= 0; )
    if (!ZiStat{stack[i]}.isdir() && ZiFile::mkdir(stack[i]) != Zi::OK)
      return false;
  return ZiStat{dir}.isdir();
}

static int runHQServer(const Env &env)
{
  ZiLog::init("zhttpqir");
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZiMultiplex mx{mxParams_()};

  HQServer server{env};
  struct sigaction oldInt{};
  struct sigaction oldTerm{};
  installSigHandlers(&server.done, oldInt, oldTerm);
  int rc = Error;
  if (server.init(
	qirParams(Zquic::ServerParams(&mx, "3", "4")
	  .certPath(env.cert).keyPath(env.key)
	  .alpn(ZuSpan<ZuCSpan>{HQALPN})
	  .keyLogPath(env.keyLog)
	  .qlog(bool(env.qlogPath))
	  .qlogPath(env.qlogPath), env)) &&
      mx.start() && server.start()) {
    server.done.wait();
    rc = server.errors ? Error : OK;
    server.stop();
  }
  server.final();
  restoreSigHandlers(oldInt, oldTerm);
  mx.stop();
  ZiLog::stop();
  return rc;
}

static ZiIP resolvePeer(const ZtString<> &host)
{
  // QIR's hosts file shares server46 across two families. Use the OS
  // lookup so aliases restricted to one family keep that restriction;
  // c-ares merges the entries through their shared alias.
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  addrinfo *result = nullptr;
  if (getaddrinfo(host.ndata(), nullptr, &hints, &result)) return {};
  ZiIP ip;
  for (auto p = result; p; p = p->ai_next) {
    if (p->ai_family == AF_INET) {
      ip = reinterpret_cast<const sockaddr_in *>(p->ai_addr)->sin_addr;
      break;
    }
    if (p->ai_family == AF_INET6) {
      ip = reinterpret_cast<const sockaddr_in6 *>(p->ai_addr)->sin6_addr;
      break;
    }
  }
  freeaddrinfo(result);
  return ip;
}

static int runHQClient(const Env &env, Requests requests)
{
  if (!requests.length()) return Usage;
  ZiIP remote = resolvePeer(requests[0].host);
  if (!remote) return Error;

  ZiLog::init("zhttpqir");
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZiMultiplex mx{mxParams_()};

  HQClient client{env, ZuMv(requests)};
  int rc = Error;
  if (client.init(
	qirParams(Zquic::ClientParams(&mx, "3", "4")
	  .caPath(env.ca)
	  .alpn(ZuSpan<ZuCSpan>{HQALPN})
	  .keyLogPath(env.keyLog)
	  .qlog(bool(env.qlogPath))
	  .qlogPath(env.qlogPath), env)) && mx.start()) {
    auto phase = [&client, remote](unsigned first, unsigned limit, bool waitTicket) {
      client.requestLimit = limit;
      client.doneCount = first;
      client.errors = 0;
      using Link = Zquic::CliLink<HQClient, HQClient::Link>;
      ZmRef<Link> link = new Link{&client};
      client.rxRun([&client, link, remote, first] {
	link->connect_(Zquic::Host{client.requests[0].host}, client.requests[0].port,
	  remote, [&client, first]() -> ZmRef<HQClient::Link> {
	    auto cxn = new HQClient::Link{&client};
	    cxn->nextRequest = first;
	    return cxn;
	  });
      });
      bool ok = client.done.timedwait(Zm::now(timeouts().total)) == 0 &&
	!client.errors;
      if (ok && waitTicket)
	ok = client.ticketReady.timedwait(Zm::now(timeouts().total)) == 0 &&
	  bool(client.ticket.length());
      ZmBlock<>{}([link = ZuMv(link)](auto wake) mutable {
	link->disconnect([wake = ZuMv(wake)]() mutable { wake(); });
      });
      return ok && !client.errors;
    };
    bool resumed = env.testCase == Resumption || env.testCase == ZeroRTT;
    bool multi = env.testCase == MultiConnect;
    bool ok = multi ? true : phase(0, resumed ? 1 : client.requests.length(), resumed);
    if (ok && resumed) ok = phase(0, client.requests.length(), false);
    if (multi)
      for (unsigned i = 0; ok && i < client.requests.length(); ++i)
	ok = phase(i, i + 1, false);
    rc = ok ? OK : Error;
  }
  client.final();
  mx.stop();
  ZiLog::stop();
  return rc;
}

static bool sameAuthority(const Requests &requests)
{
  if (!requests.length()) return false;
  ZuCSpan host{requests[0].host};
  unsigned port = requests[0].port;
  for (unsigned i = 1, n = requests.length(); i < n; ++i)
    if (ZuCSpan{requests[i].host} != host || requests[i].port != port)
      return false;
  return true;
}

static int runH3Client(const Env &env, Requests requests)
{
  if (!sameAuthority(requests)) return Usage;
  ZiIP remote = resolvePeer(requests[0].host);
  if (!remote) return Error;

  ZiLog::init("zhttpqir");
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZiMultiplex mx{mxParams_()};
  if (!Zhttp::BodyRx::registerAllocator(&mx)) return Error;

  H3Client client{env, ZuMv(requests)};
  int rc = Error;
  if (client.init(
	qirParams(Zquic::ClientParams(&mx, "3", "4")
	  .caPath(env.ca)
	  .alpn(ZuSpan<ZuCSpan>{H3ALPN})
	  .keyLogPath(env.keyLog)
	  .qlog(bool(env.qlogPath))
	  .qlogPath(env.qlogPath)
	  .maxData(H3DataMax)
	  .maxStreamData(H3StreamDataMax)
	  .maxStreamsDuplex(client.maxStreamsDuplex())
	  .maxStreamsSimplex(H3UniMax), env)) && mx.start()) {
    using Link = Zquic::CliLink<H3Client, H3Client::Link>;
    ZmRef<Link> link = new Link{&client};
    link->connect(
      Zquic::Host{client.requests[0].host}, client.requests[0].port, remote);
    if (client.done.timedwait(Zm::now(timeouts().total)) != 0)
      client.errors = 1;
    ZmBlock<>{}([link = ZuMv(link)](auto wake) mutable {
      link->disconnect([wake = ZuMv(wake)]() mutable { wake(); });
    });
    rc = client.errors ? Error : OK;
  }
  client.final();
  mx.stop();
  ZiLog::stop();
  return rc;
}

static int runH3Server(const Env &env)
{
  Zhttpd::Options options;
  options.root = env.www;
  options.addr = "0.0.0.0";
  options.port = env.port;
  options.cert = env.cert;
  options.key = env.key;
  options.keyLog = env.keyLog;
  options.logPath = "/dev/null";
  options.quicMigration = qirMigrationModeArg();
  options.quicMigrationCIDReserve = qirMigrationCIDReserve();
  options.http = false;
  options.http3 = true;
  options.noListing = true;
  options.noServerID = true;

  ZeString error;
  if (!Zhttpd::validate(options, error)) return Usage;

  ZiLog::init("zhttpqir");
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZmSemaphore done;
  struct sigaction oldInt{};
  struct sigaction oldTerm{};
  installSigHandlers(&done, oldInt, oldTerm);

  Zhttpd::Application app;
  int rc = Error;
  if (app.init(ZuMv(options), error)) {
    app.done(ZmFn<void(), ZmFnHeapID<"zhttpd.Done">>{
      [&done]() { done.post(); }});
    if (app.initServer() && app.startMultiplex() && app.startServer()) {
      done.wait();
      if (app.stopServer() && !app.errors()) rc = OK;
    }
    app.finalServer();
    app.stopMultiplex();
  }
  app.final();
  restoreSigHandlers(oldInt, oldTerm);
  ZiLog::stop();
  return rc;
}

int run(Role role)
{
  Env env;
  int status = loadEnv(role, env, getenv_, getpath_);
  if (status != OK) return status;
  if (role == Client) {
    Requests requests;
    status = parseRequests(env.requests, env.downloads, requests);
    if (status != OK) return status;
    for (unsigned i = 0, n = requests.length(); i < n; ++i)
      if (!ensureParentDirs(requests[i].output)) return Error;
    if (!ZiStat{env.ca}.exists()) return Usage;
    if (caseH3(env.testCase)) return runH3Client(env, ZuMv(requests));
    if (caseHQ(env.testCase)) return runHQClient(env, ZuMv(requests));
  } else {
    if (!ZiStat{env.www}.isdir() || !ZiStat{env.cert}.exists() ||
	!ZiStat{env.key}.exists())
      return Usage;
    if (caseH3(env.testCase)) return runH3Server(env);
    if (caseHQ(env.testCase)) return runHQServer(env);
  }
  return Error;
}

void usage()
{
  fputs("usage: zhttpqir server|client\n", stdout);
}

} // namespace Zhttp::QIR

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// test HTTP client

#include <iostream>
#include <string.h>

#include <zof/ZuBox.hh>
#include <zof/ZuLib.hh>
#include <zof/ZuDerive.hh>

#include <zof/ZmBitmap.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtPlatform.hh>
#include <zof/ZtString.hh>

#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZfCLI.hh>

#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiHashTune.hh>
#include <zof/ZiHeapTune.hh>

#include <zof/ZhttpClient.hh>

#include "runtime.hh"
#include "zhttpput.hh"

ZtEnumNS(, Http3Mode, int8_t, force, prefer, disable);
ZtEnumNS(, Http2Mode, int8_t, force, prefer, disable);

ZtEnumImplNS(Http3Mode);
ZtEnumImplNS(Http2Mode);

constexpr unsigned ClientTimeout = 15;
constexpr unsigned H3StallTimeout = 15;
constexpr unsigned H3QuietTimeout = 2;

enum { BodyMax = 100<<20, FileChunk = 16<<10 };

ZuDerive(HdrString, ZtString<ZtStringHeapID<"zhttp.HdrString">>);
ZuDerive(Args, (ZtArray<ZuCSpan, ZtArrayHeapID<"zhttp.Args">>));

struct Header {
  HdrString	name;
  ZuCSpan	value;
};

struct Request {
  using Headers = ZtArray<Header, ZtArrayHeapID<"zhttp.Headers">>;

  Zhttp::Method::T	method = Zhttp::Method::GET;
  Headers		headers;
  HdrString		body;
  ZuTime		interval{0};
  bool			hasBody = false;
  bool			json = false;
  bool			agent = true;
  bool			accept = true;
  bool			contentType = true;
};

struct Options {
  Request		request;
  ZuCSpan		method;
  Args			headers;
  Args			data;
  Args			raw;
  Args			binary;
  Args			json;
  ZuCSpan		upload;
  ZuCSpan		rate;
  ZuCSpan		ca;
  ZuCSpan		output{"index.html"};
  bool			discardResponse = false;
  bool			put = false;
  uint32_t		requests = 1;
  uint32_t		concurrency = 1;
  uint32_t		links = 1;
  uint32_t		linkMax = 1;
  uint32_t		retries = 0;
  uint32_t		timeout = ClientTimeout;
  uint32_t		stallTimeout = H3StallTimeout;
  uint32_t		quietTimeout = H3QuietTimeout;
  ZuCSpan		keyLog;
  ZuCSpan		url;
  Http3Mode::T		http3 = Http3Mode::prefer;
  Http2Mode::T		http2 = Http2Mode::prefer;
  ZuCSpan		quicMigration{"passive"};
  uint32_t		quicHeartbeat = 0;
  uint32_t		quicMigrationCIDReserve = 1;
  bool			quicMigrationCloseOnFailure = false;
  ZuCSpan		quicMigrationLocal;
  bool			quicMigrateLocal = false;
  bool			quicMigrateAfterHeaders = false;
  uint64_t		quicMigrateAfterBytes = 0;
  ZiSockAddr		quicMigrationLocalAddr;
  bool			verbose = false;
#if ZiMultiplex_DEBUG
  bool			debug = false;
  bool			frag = false;
  bool			yield = false;
#endif
#if ZiMultiplex_FILTER
  ZuCSpan		quicRxDrop;
  ZuCSpan		quicTxDrop;
#endif
#if Zquic_DEBUG
  uint32_t		quicDiag = 0;
#endif
  uint32_t		memDiag = 0;
  bool			help = false;
};

// Commas inside a header or JSON argument are literal.
ZuStructFacet(HttpCLI);
ZfCLIConfig(HttpCLI, (ZfCLI_Delimiter<0>));

ZfStruct(, (Options, HttpCLI),
  (method,		(CLI::Opt<'X'>, CLI::Long<"request">),			String),
  (headers,		(CLI::Opt<'H'>, CLI::Long<"header">),			StringVec),
  (data,		(CLI::Opt<'d'>, CLI::Long<"data">),			StringVec),
  (raw,			(CLI::Long<"data-raw">),				StringVec),
  (binary,		(CLI::Long<"data-binary">),				StringVec),
  (json,		(CLI::Long<"json">),					StringVec),
  (upload,		(CLI::Opt<'T'>, CLI::Long<"upload-file">),		String),
  (rate,		(CLI::Long<"rate">),					String),
  (ca,			(CLI::Opt<'c'>, CLI::Long<"ca">),			String),
  (output,		(CLI::Opt<'o'>, CLI::Long<"output">),			String),
  (discardResponse,	(CLI::Long<"discard-response">),			Bool),
  (put,			(CLI::Long<"put">),					Bool),
  (requests,		(CLI::Opt<'n'>, CLI::Long<"requests">),			UInt32),
  (concurrency,		(CLI::Opt<'j'>, CLI::Long<"jobs">),			UInt32),
  (links,		(CLI::Long<"links">),					UInt32),
  (linkMax,		(CLI::Long<"link-max">),				UInt32),
  (retries,		(CLI::Long<"retries">),					UInt32),
  (timeout,		(CLI::Long<"timeout">),					UInt32),
  (stallTimeout,	(CLI::Long<"stall-timeout">),				UInt32),
  (quietTimeout,	(CLI::Long<"quiet-timeout">),				UInt32),
  (keyLog,		(CLI::Long<"key-log">),					String),
  (http3,
    (Enum<Http3Mode::Map>, CLI::Opt<'3'>, CLI::Long<"http3">),			Int8),
  (http2,
    (Enum<Http2Mode::Map>, CLI::Opt<'2'>, CLI::Long<"http2">),			Int8),
  (quicMigration,	(CLI::Long<"quic-migration">),				String),
  (quicHeartbeat,	(CLI::Long<"quic-heartbeat">),				UInt32),
  (quicMigrationCIDReserve,
    (CLI::Long<"quic-migration-cid-reserve">),					UInt32),
  (quicMigrationCloseOnFailure,
    (CLI::Long<"quic-migration-close-on-failure">),				Bool),
  (quicMigrationLocal,	(CLI::Long<"quic-migration-local">),			String),
  (quicMigrateLocal,	(CLI::Long<"quic-migrate-local">),			Bool),
  (quicMigrateAfterHeaders,
    (CLI::Long<"quic-migrate-after-headers">),					Bool),
  (quicMigrateAfterBytes,
    (CLI::Long<"quic-migrate-after-bytes">),					UInt64),
  (verbose,		(CLI::Flag<'v'>, CLI::Long<"verbose">),			Bool),
#if ZiMultiplex_DEBUG
  (debug,		(CLI::Long<"debug">),					Bool),
  (frag,		(CLI::Long<"frag">),					Bool),
  (yield,		(CLI::Long<"yield">),					Bool),
#endif
#if ZiMultiplex_FILTER
  (quicRxDrop,		(CLI::Long<"quic-rx-drop">),				String),
  (quicTxDrop,		(CLI::Long<"quic-tx-drop">),				String),
#endif
#if Zquic_DEBUG
  (quicDiag,		(CLI::Long<"quic-diag">),				UInt32),
#endif
  (memDiag,		(CLI::Long<"mem-diag">),				UInt32),
  (url,			(CLI::Arg<1>),						String),
  (help,		(CLI::Flag<'h'>, CLI::Long<"help">),			Bool));

void usage(int code = 1)
{
  std::cerr <<
    "Usage: zhttp [OPTION]... URL\n\n"
    "Options:\n"
    "  -c, --ca=PATH       CA path for https:\n"
    "  -o, --output=PATH   response body output path\n"
    "  --discard-response  discard response bodies instead of writing files\n"
    "  -X, --request=NAME  GET, HEAD, POST, PUT, PATCH, DELETE, OPTIONS or TRACE\n"
    "  -H, --header=LINE   repeat Name: value, Name: to suppress or Name; for empty\n"
    "  -d, --data=DATA     POST form data, @file or @- (strip file CR, LF and NUL)\n"
    "  --data-raw=DATA     like -d with literal @\n"
    "  --data-binary=DATA  like -d preserving file bytes\n"
    "  --json=DATA         binary POST with JSON Content-Type and Accept defaults\n"
    "  -T, --upload-file=PATH\n"
    "                      PUT file bytes or use - for stdin\n"
    "  --rate=N[/[M]U]     pace request starts, e.g. 5/s or 3/10m (s,m,h,d; default h)\n"
    "  --put               PUT and validate a typed JSON record\n"
    "  -n, --requests=N    submit N requests, default 1\n"
    "  -j, --jobs=M        run up to M requests concurrently, default 1\n"
    "  --links=N           persistent links in pool 0, default 1\n"
    "  --link-max=N\n"
    "                      H1 pipeline/H2-H3 stream limit per link, default 1\n"
    "  --retries=N         retry transient connection failures N times\n"
    "  --timeout=N         completion timeout in seconds, default 15, 0 disables\n"
    "  --stall-timeout=N   no-progress stall timeout in seconds, default 15,\n"
    "                      0 disables; currently applies to HTTP/3\n"
    "  --quiet-timeout=N   quiet transport timeout in seconds, default 2,\n"
    "                      0 disables; currently applies to HTTP/3\n"
    "  --key-log=PATH      append HTTP/3 TLS secrets for tshark/Wireshark;\n"
    "                      defaults to SSLKEYLOGFILE when set\n"
    "  -3, --http3=MODE   HTTP/3 mode for https: force, prefer, disable;\n"
    "                      default prefer\n"
    "  -2, --http2=MODE   HTTP/2 mode within TLS: force, prefer, disable;\n"
    "                      default prefer\n"
    "  --quic-migration=MODE\n"
    "                      QUIC migration policy: disabled, passive, active;\n"
    "                      default passive\n"
    "  --quic-heartbeat=N  send QUIC PING after N idle seconds, 0 disables\n"
    "  --quic-migration-cid-reserve=N\n"
    "                      peer CID reserve for QUIC migration, default 1\n"
    "  --quic-migration-close-on-failure\n"
    "                      close active migration attempts on failure\n"
    "  --quic-migration-local=ADDR[:PORT]\n"
    "                      local address for HTTP/3 client migration\n"
    "  --quic-migrate-local\n"
    "                      request one HTTP/3 client local UDP port migration\n"
    "                      after H3 control streams open\n"
    "  --quic-migrate-after-headers\n"
    "                      request HTTP/3 client migration after response headers\n"
    "  --quic-migrate-after-bytes=N\n"
    "                      request HTTP/3 client migration after N response bytes\n"
    "  -v, --verbose       show DNS and Alt-Svc probing\n"
#if ZiMultiplex_DEBUG
    "  --debug             enable ZiMultiplex and HTTP/3 debug logging\n"
    "  --frag              fragment ZiMultiplex I/O in debug builds\n"
    "  --yield             yield in ZiMultiplex in debug builds\n"
#endif
#if ZiMultiplex_FILTER
    "  --quic-rx-drop=N%   randomly drop N% of received QUIC UDP packets\n"
    "  --quic-tx-drop=N%   randomly drop N% of transmitted QUIC UDP packets\n"
#endif
#if Zquic_DEBUG
    "  --quic-diag=N       print HTTP/3 QUIC counters every N seconds\n"
#endif
    "  --mem-diag=N        print memory counters every N seconds\n"
    "  -h, --help          show help\n\n"
    "Choose one body option. Repeat -d, --data-raw or --data-binary to join with &.\n"
    "Repeated --json values concatenate. Request bodies are limited to 100 MiB.\n"
    "For N > 1, response bodies are written to PATH.0, PATH.1, ...\n" <<
    std::flush;
  ::exit(code);
}

bool parseDrop(ZuCSpan s, double &drop)
{
  drop = 0.0;
  if (!s) return true;
  if (s.length() < 2 || s[s.length() - 1] != '%') return false;
  ZuBox<double> pct;
  if (pct.scan(s.data(), s.length() - 1) != s.length() - 1) return false;
  double v = pct;
  if (v < 0.0 || v > 100.0) return false;
  drop = v * 0.01;
  return true;
}

Zhttp::Migration::T migrationMode(const Options &options)
{
  return Zhttp::migrationMode(options.quicMigration);
}

ZuTime quicHeartbeat(const Options &options)
{
  return options.quicHeartbeat ? ZuTime{options.quicHeartbeat} : ZuTime{};
}

bool parseMigrationLocal(ZuCSpan s, ZiSockAddr &addr);

bool migrationConfigured(const Options &options)
{
  return options.quicMigrateLocal || options.quicMigrationLocal ||
    options.quicMigrateAfterHeaders || options.quicMigrateAfterBytes;
}

bool migrationOnOpen(const Options &options)
{
  return options.quicMigrateLocal ||
    (options.quicMigrationLocal && !options.quicMigrateAfterHeaders &&
      !options.quicMigrateAfterBytes);
}

static bool parseRate(ZuCSpan rate, ZuTime &interval)
{
  ZuBox<uint64_t> count;
  unsigned n = count.scan(rate.data(), rate.length());
  if (!n || n > 10 || !unsigned(count) || count > UINT_MAX) return false;
  rate.offset(n);
  uint64_t ms = 3600000;
  if (rate) {
    if (rate[0] != '/' || rate.length() < 2) return false;
    rate.offset(1);
    switch (rate[rate.length() - 1]) {
      case 's': ms = 1000; break;
      case 'm': ms = 60000; break;
      case 'h': break;
      case 'd': ms = 86400000; break;
      default: return false;
    }
    if (rate.length() > 1) {
      ZuBox<uint64_t> units;
      n = units.scan(rate.data(), rate.length() - 1);
      if (n != rate.length() - 1 || n > 10 || !unsigned(units) || units > UINT_MAX)
	return false;
      ms *= unsigned(units);
    }
  }
  if (ms < unsigned(count)) return true;
  ms = (ms + unsigned(count) - 1) / unsigned(count);
  if (ms / 1000 > UINT_MAX) return false;
  interval = ZuTime{int64_t(ms / 1000), int64_t(ms % 1000) * 1000000};
  return true;
}

static bool addHeader(Request &req, ZuCSpan line)
{
  int split = line.find([](char c) { return c == ':'; });
  bool empty = split < 0 && line && line[line.length() - 1] == ';';
  if (empty) split = line.length() - 1;
  if (split <= 0) return false;
  HdrString name{line.data(), unsigned(split)};
  for (auto &c : name.span()) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    else if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') &&
	!strchr("!#$%&'*+-.^_`|~", c)) return false;
  }
  // Authority, framing and connection state belong to the protocol encoder.
  if (name == "host" || name == "content-length" || name == "transfer-encoding" ||
      name == "connection" || name == "keep-alive" || name == "upgrade" ||
      name == "proxy-connection" || name == "te" || name == "trailer") return false;
  line.offset(split + 1);
  while (line && (line[0] == ' ' || line[0] == '\t')) line.offset(1);
  for (uint8_t c : line)
    if ((c < 32 && c != '\t') || c == 127) return false;
  if (name == "accept") req.accept = false;
  if (name == "user-agent") req.agent = false;
  if (name == "content-type") req.contentType = false;
  if (line || empty) req.headers.push(Header{ZuMv(name), line});
  return true;
}

static bool readBody(HdrString &body, ZuCSpan path, bool strip)
{
  ZiFile file;
  if (path == "-") file.openStdIn();
  else if (file.open(path, ZiFile::ReadOnly | ZiFile::GC) != Zi::OK) return false;
  // Read into the retained request body and compact form data in place.
  for (;;) {
    unsigned offset = body.length();
    char *buf = body.ensure(offset + FileChunk + 1) + offset;
    int n = file.read(buf, FileChunk, false);
    if (n == Zi::EndOfFile) return true;
    if (n <= 0) return false;
    if (strip) {
      int out = 0;
      for (int i = 0; i < n; ++i)
	if (buf[i] && buf[i] != '\r' && buf[i] != '\n') buf[out++] = buf[i];
      n = out;
    }
    if (unsigned(n) > BodyMax - offset) return false;
    body.length_(offset + n);
  }
}

static bool prepare(Options &options)
{
  auto &req = options.request;
  if (options.upload.data() && !options.upload) return false;
  if (options.rate.data() && !parseRate(options.rate, req.interval)) return false;
  for (auto line : options.headers)
    if (!addHeader(req, line)) return false;
  unsigned modes = bool(options.data) + bool(options.raw) + bool(options.binary) +
    bool(options.json) + bool(options.upload);
  if (modes > 1 || (options.put && (modes || options.method))) return false;
  req.json = bool(options.json);
  req.hasBody = modes;
  if (options.method.data()) {
    req.method = Zhttp::Method::lookup(options.method);
    if (req.method < 0 || req.method == Zhttp::Method::CONNECT) return false;
  } else if (options.put || options.upload) req.method = Zhttp::Method::PUT;
  else if (modes) req.method = Zhttp::Method::POST;
  if (!modes) return true;
  if (options.upload) {
    req.contentType = false;
    return readBody(req.body, options.upload, false);
  }
  const auto &parts = options.raw ? options.raw : options.binary ? options.binary :
    req.json ? options.json : options.data;
  for (unsigned i = 0; i < parts.length(); ++i) {
    if (i && !req.json) {
      if (req.body.length() == BodyMax) return false;
      req.body << '&';
    }
    ZuCSpan part = parts[i];
    if (!options.raw && part && part[0] == '@') {
      part.offset(1);
      if (!readBody(req.body, part, bool(options.data))) return false;
    } else req.body << part;
    if (req.body.length() > BodyMax) return false;
  }
  return true;
}

bool validateOptions(Options &options, int argc)
{
  if (argc < 0 || argc != 2) return false;
  if (!options.requests || !options.concurrency || !options.links ||
      !options.linkMax)
    return false;
  if (options.http3 < 0 || options.http3 >= Http3Mode::N) return false;
  if (options.http2 < 0 || options.http2 >= Http2Mode::N) return false;
  int8_t mode = Zhttp::migrationMode(options.quicMigration, -1);
  if (mode < 0) return false;
  if (migrationConfigured(options) && mode != Zhttp::Migration::Active)
    return false;
  if (options.quicMigrationLocal &&
      !parseMigrationLocal(options.quicMigrationLocal,
	options.quicMigrationLocalAddr))
    return false;
#if ZiMultiplex_FILTER
  double drop;
  if (!parseDrop(options.quicRxDrop, drop)) return false;
  if (!parseDrop(options.quicTxDrop, drop)) return false;
#endif
  return true;
}

void printMemDiag()
{
  ZiLOG(Info, "zhttp", ([](auto &s) {
    s << "Hash Tables:\n" << Ztc::hashCSV();
    s << "Heaps:\n" << Ztc::heapCSV();
  }));
}

HdrString outputPath(ZuCSpan base, unsigned reqID, unsigned requests)
{
  HdrString path;
  path << base;
  if (requests > 1) path << '.' << ZuBoxed(reqID);
  return path;
}

using RequestHeaderList = ZhttpHeaders(
  "user-agent",
  "accept",
  "content-type",
  "content-length");
using ResponseHeaderList = ZhttpHeaders(
  "alt-svc",
  "connection",
  "location");
ZhttpHdrCatalogDerive(RequestHeaders, RequestHeaderList);
ZhttpHdrCatalogImpl(RequestHeaders)
ZhttpHdrCatalogDerive(ResponseHeaders, ResponseHeaderList);
ZhttpHdrCatalogImpl(ResponseHeaders)

using URLView = Zhttp::URLView;

constexpr unsigned MaxRedirects = 8;

struct ResParser;

struct ReqBuilder_ : public ZmObject, public Zhttp::ReqBuilder {
  using HdrCatalog = RequestHeaders;
  using ContentLength = ZuStringT<"content-length">;

  const Request		*spec = nullptr;
  unsigned		id = 0;
  unsigned		requests = 1;
  unsigned		requestContentLength = 0;
  HdrString		target;
  HdrString		output;
  bool			discardResponse = false;
  bool			put = false;
  ZhttpPut::Record	putRecord;
  ZhttpPut::String	responseJSON;
  bool			logResponse = false;
  unsigned		status = 0;
  ZiFile		bodyFile;
  int64_t		contentLength = -1;
  uint64_t		bodyBytes = 0;
  unsigned		bodyChunks = 0;
  bool			bodyFileOpen = false;
  bool			chunked = false;
  bool			redirecting = false;
  bool			framingLogged = false;
  bool			responseHeadersDone = false;
  bool			truncateOutput = false;
  bool			done = false;
  bool			failed = false;

  Zhttp::BodyPolicy::T bodyPolicy() const {
    return put || spec->hasBody ? Zhttp::BodyPolicy::OptionalFixed : Zhttp::BodyPolicy::None;
  }

  template <typename L>
  void operation(L &&l) const {
    l(spec->method,
      [this](auto &&emit) {
	emit([this](auto &tx) { tx << target; });
      });
  }
  template <typename L> void protocol(L &&) const { }
  template <typename Key, typename L>
  void header(L &&l) const {
    if constexpr (Key{}() == "user-agent") {
      if (spec->agent) l("zhttp/1.0");
    } else if constexpr (Key{}() == "accept") {
      if (spec->accept) l(spec->json ? "application/json" : "*/*");
    } else if constexpr (Key{}() == "content-type") {
      if (spec->hasBody && spec->contentType)
	l(spec->json ? "application/json" : "application/x-www-form-urlencoded");
    } else if constexpr (ZuIsSame<Key, ContentLength>{}) {
      if (put || spec->hasBody) l(Zhttp::contentLengthPad());
    }
  }
  template <typename L> void header(L &&l) const {
    for (const auto &field : spec->headers) l(field.name.cspan(), field.value);
  }
  template <typename Emit>
  void body(Emit &&emit) {
    if (!put && !spec->hasBody) return;
    emit([this](auto &body) {
      if (put) ZfJSON::save(body, putRecord);
      else body << spec->body.cspan();
      body.flush();
      requestContentLength = body.produced();
      return Zhttp::WriteOutcome::End;
    });
  }
  template <typename L>
  void bodyHdrs(L &&l) const {
    Zhttp::contentLengthSet(l, requestContentLength);
  }

  void connected(const Zhttp::ConnectedInfo &);
  void disconnected(bool) { }
  void connectFailed(bool) { }
  void redirected(
    const URLView &, uint64_t, uint64_t, uint64_t, unsigned, uint16_t);
  void completed(const Zhttp::Result &);

  uint64_t key() const { return id; }
  uint64_t length() const { return 1; }
};

bool hotLog(const Options &options)
{
  return options.verbose
#if ZiMultiplex_DEBUG
    || options.debug
#endif
    ;
}

struct ReqLogCtx {
  unsigned	id = 0;
  unsigned	requests = 1;
};

inline ReqLogCtx reqLogCtx(const ReqBuilder_ &req)
{
  return {req.id, req.requests};
}

bool parseMigrationLocal(ZuCSpan s, ZiSockAddr &addr)
{
  Zhttp::AuthorityView authority;
  if (!Zhttp::parseAuthority(
      authority, s, 0, 0, false, true).ok()) return false;
  try {
    ZiIP ip;
    if (!ZiIP::parse(ip, authority.host)) return false;
    if (!ip) return false;
    addr.init(ip, authority.port);
    return true;
  } catch (...) {
    return false;
  }
}

void closeBody(ReqBuilder_ &req)
{
  if (req.bodyFileOpen) {
    req.bodyFile.close();
    req.bodyFileOpen = false;
  }
}

void resetResponse(ReqBuilder_ &req, bool truncateOutput)
{
  closeBody(req);
  req.status = 0;
  req.contentLength = -1;
  req.bodyBytes = 0;
  req.bodyChunks = 0;
  req.responseJSON.length(0);
  req.chunked = false;
  req.redirecting = false;
  req.framingLogged = false;
  req.responseHeadersDone = false;
  req.truncateOutput = truncateOutput;
  req.done = false;
  req.failed = false;
}

void initReq(
  ReqBuilder_ &req, const Options &options, const URLView &url, unsigned id)
{
  req.spec = &options.request;
  req.id = id;
  req.requests = options.requests;
  req.target.length(0);
  url.writeTarget(req.target);
  if (!options.discardResponse)
    req.output = outputPath(options.output, id, options.requests);
  req.discardResponse = options.discardResponse;
  req.put = options.put;
  if (req.put) {
    req.putRecord.id = id;
    req.putRecord.text << "zhttp-put-" << ZuBoxed(id);
  }
  req.logResponse = hotLog(options);
}

template <typename S>
void reqLogPrefix(const ReqBuilder_ &req, S &s)
{
  if (req.requests > 1) s << "req=" << req.id << ' ';
}
template <typename S>
void reqLogPrefix(const ReqLogCtx &ctx, S &s)
{
  if (ctx.requests > 1) s << "req=" << ctx.id << ' ';
}

bool truncateOutputPath(ReqBuilder_ &req)
{
  if (req.discardResponse) return true;
  if (!req.truncateOutput) return true;
  ZiFile f{req.output, ZiFile::Write | ZiFile::GC};
  if (!f) {
    auto ctx = reqLogCtx(req);
    ZiLOG(Error, "zhttp", ([ctx, output = ZeString(req.output)](auto &s) {
      reqLogPrefix(ctx, s);
      s << "failed to open " << output;
    }));
    req.failed = true;
    req.done = true;
    return false;
  }
  f.close();
  req.truncateOutput = false;
  return true;
}

bool redirectStatus(unsigned status)
{
  return status == 301 || status == 302 || status == 303 ||
    status == 307 || status == 308;
}

void logFraming(ReqBuilder_ &req)
{
  if (req.framingLogged) return;
  req.framingLogged = true;
  if (!req.logResponse) return;
  auto ctx = reqLogCtx(req);
  auto chunked = req.chunked;
  auto contentLength = req.contentLength;
  ZiLOG(Info, "zhttp.response", ([ctx, chunked, contentLength](auto &s) {
    reqLogPrefix(ctx, s);
    s << "framing: ";
    if (chunked)
      s << "chunked";
    else if (contentLength >= 0)
      s << "content-length=" << contentLength;
    else
      s << "no content-length";
  }));
}

void logConnected(const ReqBuilder_ &, const Zhttp::ConnectedInfo &);

struct ResParser : public Zhttp::Parser {
  using HdrCatalog = ResponseHeaders;

  ReqBuilder_ *req = nullptr;

  bool enable1xx() const { return false; }

  void init(const ReqBuilder_ &req_) {
    req = const_cast<ReqBuilder_ *>(&req_);
    resetResponse(*req, true);
  }
  void reset() { req = nullptr; }

  void headersDone() {
    if (req->responseHeadersDone) return;
    req->responseHeadersDone = true;
  }

  void status(unsigned value) {
    req->status = value;
    req->redirecting = redirectStatus(value);
    if (!req->redirecting && !req->discardResponse &&
	!truncateOutputPath(*req)) return;
    if (!req->logResponse) return;
    auto ctx = reqLogCtx(*req);
    ZiLOG(Info, "zhttp.response", ([ctx, value](auto &s) {
      reqLogPrefix(ctx, s);
      s << "status: " << value;
    }));
  }
  bool bodyInfo(Zhttp::BodyType::T type, uint64_t length) {
    req->chunked = type == Zhttp::BodyType::Streamed;
    req->contentLength = type == Zhttp::BodyType::Fixed ? int64_t(length) : -1;
    return true;
  }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t> value) {
    if (!req->logResponse) return;
    auto ctx = reqLogCtx(*req);
    ZeString value_;
    value_ << value;
    ZiLOG(Info, "zhttp.response", ([ctx, value = ZuMv(value_)](auto &s) {
      reqLogPrefix(ctx, s);
      s << "header " << Key{}() << ": " << value;
    }));
  }

  template <typename Rx>
  bool body(Rx &rx) {
    logFraming(*req);
    headersDone();
    return Zhttp::bodyEach(rx, [req = this->req](ZuSpan<uint8_t> span) {
      req->bodyBytes += span.length();
      ++req->bodyChunks;
      if (req->put) req->responseJSON << span;
      if (req->redirecting || req->discardResponse) return;
      if (!truncateOutputPath(*req)) return;
      if (!req->bodyFileOpen) {
	req->bodyFile = ZiFile(req->output, ZiFile::Write | ZiFile::GC);
	if (!req->bodyFile) {
	  auto ctx = reqLogCtx(*req);
	  ZiLOG(Error, "zhttp", ([
	    ctx, output = ZeString(req->output)](auto &s) {
	    reqLogPrefix(ctx, s);
	    s << "failed to open " << output;
	  }));
	  req->failed = true;
	  req->done = true;
	  return;
	}
	req->bodyFileOpen = true;
      }
      if (req->bodyFile.write(span.data(), span.length()) == Zi::OK)
	return;
      auto ctx = reqLogCtx(*req);
      ZiLOG(Error, "zhttp", ([ctx](auto &s) {
	reqLogPrefix(ctx, s);
	s << "failed to write body chunk";
      }));
      req->failed = true;
      req->done = true;
    });
  }

  template <typename Link>
  void complete(Link *, bool ok) {
    auto ctx = reqLogCtx(*req);
    if (ok && req->put && !req->redirecting) {
      ZhttpPut::Record record;
      if (!ZhttpPut::load(record, req->responseJSON) ||
	  !ZhttpPut::equals(record, req->putRecord)) {
	ok = false;
	req->failed = true;
      }
    }
    if (ok) {
      if (!req->redirecting) headersDone();
      if (req->logResponse) {
	auto bodyBytes = req->bodyBytes;
	auto bodyChunks = req->bodyChunks;
	ZiLOG(Info, "zhttp.response", ([ctx, bodyBytes, bodyChunks](auto &s) {
	  reqLogPrefix(ctx, s);
	  s << "body complete: " << bodyBytes << " bytes in " << bodyChunks <<
	    " chunks";
	}));
      }
    } else
      ZiLOG(Error, "zhttp.response", ([ctx](auto &s) {
	reqLogPrefix(ctx, s);
	s << "response failed";
      }));
    closeBody(*req);
  }
};

void ReqBuilder_::redirected(
    const URLView &url_, uint64_t, uint64_t, uint64_t, unsigned, uint16_t)
{
  target.length(0);
  url_.writeTarget(target);
}

void ReqBuilder_::completed(const Zhttp::Result &result)
{
  closeBody(*this);
  done = true;
  failed = !result.ok() ||
      (put &&
	(!result.requestBodyProduced ||
	 result.requestBodyProduced != result.requestBodyCommitted ||
	 result.requestBodyReset || result.requestBodyDiscarded ||
	 result.responseBodyReceived != bodyBytes ||
	 result.responseBodyConsumed != bodyBytes ||
	 result.responseBodyReset || result.responseBodyDiscarded));
}

void ReqBuilder_::connected(const Zhttp::ConnectedInfo &info)
{
  logConnected(*this, info);
}

struct Client;
struct Pool;
ZmPQueueDerive(ReqBuilderQ, ReqBuilder_,
  ZmPQueueOverlap<false, ZmPQueueNode<ReqBuilder_,
    ZmPQueueHeapID<"zhttp.ReqBuilder">>>);
using ReqBuilder = ReqBuilderQ::Node;
ZuAssert((ZuIsSame<ReqBuilderQ::HeapID, ZuStringT<"zhttp.ReqBuilder">>{}));
using TxQ = ZmPQTx<Pool, ReqBuilderQ, ZmPQTxOrdered<false>>;

struct Pool : public ZmHeap<Pool>, public Zhttp::Pool<Client, TxQ, ResParser,
  Zhttp::AllProfiles> {
friend inline ZuStringT<"zhttp.Pool"> ZmHeapID(Pool *);

  using Base = Zhttp::Pool<Client, TxQ, ResParser, Zhttp::AllProfiles>;

  Pool(Client *client) : Base{client} { }

  ReqBuilderQ *txQueue() { return &m_requests; }

  void archive_(ReqBuilder *request);
  ZmRef<ReqBuilder> retrieve_(ReqBuilderQ::Key, ReqBuilderQ::Key) { return {}; }

private:
  ReqBuilderQ	m_requests;
};

struct Client : public Zhttp::Client<Client, Pool> {
  using Base = Zhttp::Client<Client, Pool>;

  void idle() { ZhttpUtil::Runtime::post(); }

  void archive(ReqBuilder *) {
    --m_active;
    produce();
  }

  void workload(const Options &options, const URLView &url) {
    txRun(0, [this, options = &options, url = &url]() {
      m_options = options;
      m_url = url;
      produce();
    });
  }

  // Disarm on Tx and drain callbacks already queued there before stopping.
  void stopWorkload() {
    ZmSemaphore drained;
    txRun(0, [this, &drained]() {
      m_options = nullptr;
      mx()->del(&m_timer);
      txRun(0, [&drained]() { drained.post(); });
    });
    drained.wait();
  }

private:
  void produce() {
    if (!m_options || m_waiting || m_generated == m_options->requests) return;
    auto interval = m_options->request.interval;
    while (m_active < m_options->concurrency) {
      if (interval && m_generated && Zm::now() < m_next) {
	m_waiting = true;
	mx()->add(&m_timer, m_next, ZmScheduler::Update,
	  [this](auto &&arm) {
	    return arm([this]() {
	      m_waiting = false;
	      produce();
	    });
	  }, txThread());
	return;
      }
      ZmRef<ReqBuilder> request = new ReqBuilder;
      initReq(*request, *m_options, *m_url, m_generated++);
      ++m_active;
      send(0, ZuMv(request));
      if (m_generated == m_options->requests) { seal(0); return; }
      if (interval) m_next = Zm::now(interval);
    }
  }

  const Options		*m_options = nullptr;
  const URLView		*m_url = nullptr;
  unsigned		m_generated = 0;
  unsigned		m_active = 0;
  ZmScheduler::Timer	m_timer;
  ZuTime		m_next;
  bool			m_waiting = false;
};

void Pool::archive_(ReqBuilder *request)
{
  client()->archive(request);
}

void logConnected_(
  const ReqBuilder_ &req, ZuCSpan transport, ZuCSpan httpVersion,
  uint32_t version, ZuCSpan alpn)
{
  ZiLOG(Info, "zhttp", ([
    transport,
    httpVersion,
    version,
    alpn = ZeString(alpn)
  ](auto &s) {
    s << transport << " connected";
    if (httpVersion) s << " HTTP: " << httpVersion;
    if (version) s << " transport version: " << version;
    if (alpn) s << " ALPN: " << alpn;
  }));
}

void logConnected(const ReqBuilder_ &req, const Zhttp::ConnectedInfo &info)
{
  logConnected_(req,
    Zhttp::Transport{}.name(info.transport),
    Zhttp::Version{}.name(info.httpVersion), info.version, info.alpn);
}

ZiMxParams mxParams(const Options &options)
{
  auto params = ZiMxParams()
    .scheduler([](auto &s) {
      s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); }); })
    .rxThread(1).txThread(2);
#if ZiMultiplex_DEBUG
  if (options.debug) params.debug(true);
  if (options.frag) params.frag(true);
  if (options.yield) params.yield(true);
#else
  (void)options;
#endif
  return params;
}

int main(int argc, char **argv)
{
  ZiHeapTune::load();
  ZiHashTune::load();

  ZfCLI::InArgv<> in(argc, argv);
  Options options;
  try {
    ZfCLI::Parser<Options, ZuFacet::HttpCLI> parser;
    parser.scanArgv(in.argv);
    argc = parser.argc();
    bool data = parser.hasKey("data");
    bool raw = parser.hasKey("data-raw");
    bool binary = parser.hasKey("data-binary");
    bool json = parser.hasKey("json");
    bool header = parser.hasKey("header");
    ZfCLI::handler<Options, ZuFacet::HttpCLI>(parser.root()).load(options);
    // A single empty argument is still an explicit zero-length entity.
    if (!options.data && data) options.data.push(ZuCSpan{});
    if (!options.raw && raw) options.raw.push(ZuCSpan{});
    if (!options.binary && binary) options.binary.push(ZuCSpan{});
    if (!options.json && json) options.json.push(ZuCSpan{});
    if (!options.headers && header) usage();
  } catch (const ZeException &e) {
    std::cerr << e << '\n';
    usage();
  }
  if (options.help) usage(0);
  if (!validateOptions(options, argc)) usage();

  Zhttp::URL urlStorage;
  auto urlError = urlStorage.assign(options.url);
  if (!urlError.ok()) {
    auto code = urlError.code;
    auto offset = urlError.offset;
    ZiLOG(Error, "zhttp", ([code, offset](auto &s) {
      s << "invalid URL (code=" << int(code) << ", offset=" << offset << ')';
    }));
    usage();
  }
  URLView url = urlStorage.url();
  if (!prepare(options)) {
    std::cerr << "Invalid request options or unreadable request body\n";
    usage();
  }

  ZiLog::init("zhttp");
  ZiLog::level(
#if ZiMultiplex_DEBUG
    options.debug ? Ze::Debug :
#endif
#if Zquic_DEBUG
    options.quicDiag ? Ze::Info :
#endif
    options.memDiag ? Ze::Debug :
    options.verbose ? Ze::Info : Ze::Warning);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();

  ZmTrap::sigintFn(ZhttpUtil::Runtime::post);
  ZmTrap::trap();

  ZiMultiplex mx(mxParams(options));

  Zhttp::ProtoPolicy::T policy;
  switch (options.http3) {
    case Http3Mode::force:
      policy = Zhttp::ProtoPolicy::ForceH3;
      break;
    case Http3Mode::disable:
      policy = Zhttp::ProtoPolicy::DisableH3;
      break;
    default:
      policy = Zhttp::ProtoPolicy::PreferH3;
      break;
  }

  double rxDrop = 0, txDrop = 0;
#if ZiMultiplex_FILTER
  (void)parseDrop(options.quicRxDrop, rxDrop);
  (void)parseDrop(options.quicTxDrop, txDrop);
#endif
  Zhttp::H2Policy::T h2Policy;
  switch (options.http2) {
    case Http2Mode::force: h2Policy = Zhttp::H2Policy::Force; break;
    case Http2Mode::disable: h2Policy = Zhttp::H2Policy::Disable; break;
    default: h2Policy = Zhttp::H2Policy::Prefer; break;
  }
  bool secure = url.scheme == Zhttp::Scheme::https;
  auto clientConfig = Zhttp::Config()
    .links(options.links)
    .concurrency(options.concurrency)
    .linkMax(options.linkMax)
    .requestTimeout(options.timeout)
    .maxRedirects(MaxRedirects)
    .maxRetries(options.retries)
    .retainedBodyMax(BodyMax)
    .protocol(policy)
    .h2Policy(h2Policy)
    .secure(secure)
    .tcp(true)
    .tls(secure && policy != Zhttp::ProtoPolicy::ForceH3)
    .quic(secure && policy != Zhttp::ProtoPolicy::DisableH3);
  auto quic = Zhttp::QUICConfig()
    .caPath(options.ca).keyLogPath(options.keyLog)
    .heartbeat(quicHeartbeat(options))
    .migration(migrationMode(options))
    .migrationCIDReserve(options.quicMigrationCIDReserve)
    .migrationCloseOnFailure(options.quicMigrationCloseOnFailure)
    .migrationLocal(options.quicMigrationLocalAddr)
    .migrateOnOpen(migrationOnOpen(options))
    .migrateAfterHeaders(options.quicMigrateAfterHeaders)
    .migrateAfterBytes(options.quicMigrateAfterBytes)
    .rxDrop(rxDrop).txDrop(txDrop);

  Client app;
  bool appInited = app.init(
    Zhttp::HubConfig{&mx, "3", policy == Zhttp::ProtoPolicy::ForceH3 ? "2" : "4"},
    1, clientConfig, Zhttp::TCPConfig{},
    Zhttp::H2Config{}.tls([&options](auto &tls) {
      tls.caPath(options.ca);
    }).policy(h2Policy), quic);
  bool poolInited = appInited && app.pool(
    0, Zhttp::Destination{url.host, url.port, url.ipv6Literal});
  app.txErrorFn(ZiTxErrorFn{[](ZeException &e) {
    ZiLOG(Error, "zhttp", ([e](auto &s) {
      s << "transmit error: " << e;
    }));
    return false;
  }});
  bool appUp = poolInited && mx.start() && app.start();
  if (!appUp) {
    ZiLOG(Error, "zhttp", "client initialization/start failed");
    if (appInited) app.stop();
    app.final();
    mx.stop();
    ZiLog::stop();
    return 1;
  }
  app.workload(options, url);

  unsigned elapsed = 0;
  unsigned memElapsed = 0;
#if Zquic_DEBUG
  unsigned quicElapsed = 0;
#endif
  bool timedOut = false;
  for (;;) {
    unsigned step = options.timeout ? options.timeout - elapsed : 0;
    if (options.memDiag) {
      unsigned left = options.memDiag - memElapsed;
      if (!step || left < step) step = left;
    }
#if Zquic_DEBUG
    if (options.quicDiag) {
      unsigned left = options.quicDiag - quicElapsed;
      if (!step || left < step) step = left;
    }
#endif
    if (!step) {
      ZhttpUtil::Runtime::wait();
      break;
    }
    if (ZhttpUtil::Runtime::wait(step)) break;
    elapsed += step;
    if (options.memDiag && (memElapsed += step) >= options.memDiag) {
      memElapsed = 0;
      printMemDiag();
    }
#if Zquic_DEBUG
    if (options.quicDiag && (quicElapsed += step) >= options.quicDiag) {
      quicElapsed = 0;
      app.printQUICDiag();
    }
#endif
    if (options.timeout && elapsed >= options.timeout) {
      timedOut = !ZhttpUtil::Runtime::trywait();
      break;
    }
  }
  if (timedOut) ZiLOG(Error, "zhttp", "timed out");
  if (options.request.interval) app.stopWorkload();
  app.stop();
  bool incomplete = app.completed() != options.requests;
  if (incomplete)
    ZiLOG(Error, "zhttp", ([
      completed = app.completed(), expected = options.requests,
      active = app.active()
    ](auto &s) {
      s << "incomplete run (completed=" << completed <<
	", expected=" << expected << ", active=" << active << ')';
    }));
  int rc = timedOut || incomplete || app.failed() ? 1 : 0;
  app.final();

  mx.stop();
  ZiLog::stop();

  return rc;
}

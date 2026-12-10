//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <iostream>

#include <zof/ZuTestUtil.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiResolver.hh>
#include <zof/Ztcp.hh>
#include <zof/Ztls.hh>
#include <zof/Zquic.hh>
#include "../src/ZhttpWire.hh"

#include "ZhttpTestUtil.hh"
#include "zhttpinteropports.hh"

using namespace ZuTestUtil;

namespace Zhttp3InteropTest_ {

using Zhttp::Test::TempDir;
using Zhttp::Test::haveCurlH3;
using Zhttp::Test::loopbackPort;
using Zhttp::Test::printFile;
using Zhttp::Test::retry;
using Zhttp::Test::runCurlH3Retry;
using Zhttp::Test::systemOK;
using Zhttp::Test::writeLocalhostCert;
using Zquic::Test::CaddyProcess;
using Zquic::Test::haveCaddy;
using Zquic::Test::waitCaddyReady;
using Zquic::Test::writeCaddyfile;

using RequestHeaderList = ZhttpHeaders("content-length");
ZhttpHdrCatalogDerive(RequestHeaders, RequestHeaderList);
ZhttpHdrCatalogImpl(RequestHeaders)
using ResponseHeaderList = ZhttpHeaders("content-type", "content-length");
ZhttpHdrCatalogDerive(ResponseHeaders, ResponseHeaderList);
ZhttpHdrCatalogImpl(ResponseHeaders)

ZuCSpan Path = "/zhttp-interop";
ZuCSpan Host = "localhost";
bool frag = false;
bool yield = false;

void usage(ZuCSpan name)
{
  std::cerr <<
    "Usage: " << name << " [OPTION]...\n\n"
    "Options:\n"
    "  --frag    fragment ZiMultiplex I/O in debug builds\n"
    "  --yield   yield in ZiMultiplex in debug builds\n"
    "  -q        quiet output (default when test-harnessed)\n";
  ::exit(1);
}

void parseArgs(int argc, char **argv)
{
  ZuTestUtil::parse(1, argv);
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "-q")) {
      verbose = false;
      continue;
    }
    if (!strcmp(argv[i], "--frag")) {
      frag = true;
      continue;
    }
    if (!strcmp(argv[i], "--yield")) {
      yield = true;
      continue;
    }
    ZuCSpan argv0 = argv[0];
    for (int j = argv0.length(); --j >= 0; ) {
      auto c = argv0[j];
      if (c == '/'
#ifdef _WIN32
	  || c == '\\'
#endif
	) {
	argv0.offset(j + 1);
	break;
      }
    }
    usage(argv0);
  }
}

ZiMxParams mxParams(bool h3 = false)
{
  auto params = ZiMxParams()
    .scheduler([](auto &s) {
      s.nThreads(5)
	.thread(1, [](auto &t) { t.isolated(1); })
	.thread(2, [](auto &t) { t.isolated(1); })
	.thread(3, [](auto &t) { t.isolated(1); })
	.thread(4, [](auto &t) { t.isolated(1); });
    })
    .rxThread(1).txThread(2);
#if ZiMultiplex_DEBUG
  if (frag && !h3) params.frag(true);
  if (yield) params.yield(true);
#endif
  return params;
}

bool validQUICInfo(Zquic::Connected info)
{
  return
    info.version == Zquic::Version1 &&
    info.alpn == "h3";
}

struct ResponseBody {
  ZuCSpan	value;
};

template <typename Impl>
struct H1ResponseBuilder_ :
  public Zhttp::H1::Response<Impl, true> {
  using Base = Zhttp::H1::Response<Impl, true>;
};

template <typename Impl>
struct H3ResponseBuilder_ :
  public Zhttp::H3::Response<Impl, true> {
  using Base = Zhttp::H3::Response<Impl, true>;
};

template <template <typename> typename Builder_>
struct ResponseBuilder :
  public Zhttp::Builder,
  public Builder_<ResponseBuilder<Builder_>> {
  using Base = Builder_<ResponseBuilder<Builder_>>;
  using HdrCatalog = ResponseHeaders;
  using Base::body;
  using Zhttp::Builder::header;

  ZuCSpan			content;
  Zhttp::H3::QPackTxTable	*qpackTx_ = nullptr;
  void				*qpackEncoder_ = nullptr;
  bool				(*qpackEncoderWrite_)(void *, ZuBSpan) = nullptr;
  uint64_t			streamID_ = 0;

  void fields(Zhttp::FieldOutput &output) {
    Zhttp::BuilderFields<ResponseBuilder> fields{this,
      &Zhttp::CatalogData<HdrCatalog>::configure()};
    fields.fields(output);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  void headerBase(uint8_t *) { }
  void patch() { }

  ResponseBuilder(ZuCSpan body_) : content{body_} { }

  unsigned status() const { return 200; }
  uint64_t contentLength() const { return content.length(); }
  Zhttp::H3::QPackTxTable *qpackTx() const { return qpackTx_; }
  bool qpackEncoderWrite(ZuBSpan span) const {
    return qpackEncoderWrite_ && qpackEncoderWrite_(qpackEncoder_, span);
  }
  uint64_t streamID() const { return streamID_; }
  template <typename Key, typename L>
  void header(L &&l) const {
    if constexpr (Key{}() == "content-type")
      l("text/plain");
    else if constexpr (Key{}() == "content-length")
      l(ZuBoxed(content.length()));
    else
      l("");
  }
};

using H1ResponseBuilder = ResponseBuilder<H1ResponseBuilder_>;
using H3ResponseBuilder = ResponseBuilder<H3ResponseBuilder_>;

template <typename Stream, typename = decltype(
  ZuDeclVal<Stream &>().txStream(ZuDeclVal<Zi::IOBufAllocator *>()))>
auto writer(Stream &stream, int)
{ return stream.txStream(stream.app()->txBufAllocator); }

template <typename Stream> auto writer(Stream &stream, long)
{ return stream.txStream(); }

template <typename Stream>
void sendH1Response(Stream &stream, ZuCSpan body)
{
  auto tx = writer(stream, 0);
  H1ResponseBuilder builder{body};
  builder.begin(tx);
  if (body) {
    auto bodyTx = builder.body(tx);
    bodyTx << body;
  }
  builder.finish(tx);
}

template <typename Stream>
void sendH3Response(Stream &stream, ZuCSpan body)
{
  auto ref = stream.cxn()->findStream(stream.id());
  if (!ref) return;
  ZtString<> body_{body};
  stream.cxn()->app()->txInvoke([
    link = stream.cxn(), ref, body_ = ZuMv(body_)
  ]() mutable {
    auto tx = ref->txStream_();
    H3ResponseBuilder builder{body_};
    builder.qpackTx_ = link->qpackTx();
    builder.qpackEncoder_ = &link->h3;
    builder.qpackEncoderWrite_ = [](void *ptr, ZuBSpan span) {
      return static_cast<ZuDecay<decltype(link->h3)> *>(ptr)->
	qpackEncoderWrite(span);
    };
    builder.streamID_ = uint64_t(ref->id());
    builder.begin(tx);
    if (body_) {
      auto bodyTx = builder.body(tx);
      bodyTx << body_;
      bodyTx.flush(true);
    } else
      tx.flush(true);
  });
}

struct RequestSeen {
  Zhttp::Method::T	method = -1;
  ZtString<>		path;
  ZtString<>		body;
  unsigned		complete = 0;
  unsigned		errors = 0;
};

template <typename Impl, bool H3>
struct RequestParserBase;
template <typename Impl>
struct RequestParserBase<Impl, false> :
  public Zhttp::H1::Parser<Impl, true> {
  using Base = Zhttp::H1::Parser<Impl, true>;
  RequestParserBase() : Base{1<<20} { }
};
template <typename Impl>
struct RequestParserBase<Impl, true> :
  public Zhttp::H3::Parser<Impl, true> {
  using Base = Zhttp::H3::Parser<Impl, true>;
  RequestParserBase() : Base{1<<20} { }
};

template <bool H3>
struct RequestParser :
  public Zhttp::Parser,
  public RequestParserBase<RequestParser<H3>, H3> {
  using Base = RequestParserBase<RequestParser<H3>, H3>;
  using State = Base::State;
  using HdrCatalog = RequestHeaders;

  RequestSeen			seen;
  Zhttp::H3::QPackRxTable	*qpackRx_ = nullptr;
  void				*qpackDecoder_ = nullptr;
  bool				(*qpackDecoderWrite_)(void *, ZuBSpan) = nullptr;
  uint64_t			streamID_ = 0;

  const Zhttp::CatalogView &catalog() const {
    return Zhttp::CatalogData<HdrCatalog>::configure();
  }
  using Zhttp::Parser::header;
  void header(Zhttp::FieldSection::T section, int id, int fixed,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }
  void header(Zhttp::FieldSection::T section, int id, ZuBSpan name, ZuSpan<uint8_t> value) {
    Zhttp::parserHeader(*this, section, id,
      id < 0 ? -1 : catalog().valueMatch(id, value), name, value);
  }


  Zhttp::H3::QPackRxTable *qpackRx() const { return qpackRx_; }
  bool qpackDecoderWrite(ZuBSpan span) const {
    return qpackDecoderWrite_ && qpackDecoderWrite_(qpackDecoder_, span);
  }
  uint64_t streamID() const { return streamID_; }
  bool operation(
    Zhttp::Method::T method, Zhttp::Target &target) {
    seen.method = method;
    seen.path = target.path;
    return true;
  }
  template <typename Rx>
  bool body(Rx &rx) {
    return Zhttp::bodyEach(rx,
      [this](ZuSpan<uint8_t> body) { seen.body << body; });
  }
  void complete(State::T state) {
    if (state == State::Complete) seen.complete = 1;
    else if (state == State::Error) seen.errors = 1;
    else if constexpr (H3) {
      if (state == State::Cancelled) seen.errors = 1;
    }
  }
};

struct ResponseSeen {
  unsigned	status = 0;
  ZtString<>	body;
  unsigned	complete = 0;
  unsigned	errors = 0;
};

template <typename Impl, bool H3>
struct ResponseParserBase;
template <typename Impl>
struct ResponseParserBase<Impl, false> :
  public Zhttp::H1::Parser<Impl, false> {
  using Base = Zhttp::H1::Parser<Impl, false>;
  ResponseParserBase() : Base{4<<20} { }
};
template <typename Impl>
struct ResponseParserBase<Impl, true> :
  public Zhttp::H3::Parser<Impl, false> {
  using Base = Zhttp::H3::Parser<Impl, false>;
  ResponseParserBase() : Base{4<<20} { }
};

template <bool H3>
struct ResponseParser :
  public Zhttp::Parser,
  public ResponseParserBase<ResponseParser<H3>, H3> {
  using Base = ResponseParserBase<ResponseParser<H3>, H3>;
  using State = Base::State;
  using HdrCatalog = ResponseHeaders;

  ResponseSeen			seen;
  Zhttp::H3::QPackRxTable	*qpackRx_ = nullptr;
  void				*qpackDecoder_ = nullptr;
  bool				(*qpackDecoderWrite_)(void *, ZuBSpan) = nullptr;
  uint64_t			streamID_ = 0;

  const Zhttp::CatalogView &catalog() const {
    return Zhttp::CatalogData<HdrCatalog>::configure();
  }
  using Zhttp::Parser::header;
  void header(Zhttp::FieldSection::T section, int id, int fixed,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }
  void header(Zhttp::FieldSection::T section, int id, ZuBSpan name, ZuSpan<uint8_t> value) {
    Zhttp::parserHeader(*this, section, id,
      id < 0 ? -1 : catalog().valueMatch(id, value), name, value);
  }


  Zhttp::H3::QPackRxTable *qpackRx() const { return qpackRx_; }
  bool qpackDecoderWrite(ZuBSpan span) const {
    return qpackDecoderWrite_ && qpackDecoderWrite_(qpackDecoder_, span);
  }
  uint64_t streamID() const { return streamID_; }
  void status(unsigned status_) { seen.status = status_; }
  template <typename Rx>
  bool body(Rx &rx) {
    return Zhttp::bodyEach(rx,
      [this](ZuSpan<uint8_t> body) { seen.body << body; });
  }
  void complete(State::T state) {
    if (state == State::Complete) seen.complete = 1;
    else if (state == State::Error) seen.errors = 1;
    else if constexpr (H3) {
      if (state == State::Cancelled) seen.errors = 1;
    }
  }
};

template <typename Impl>
struct RequestBuilder_ :
  public Zhttp::H1::Request<Impl, false> {
  void fields(Zhttp::FieldOutput &) { }
  void headerBase(uint8_t *) { }
  void patch() { }
};
template <typename Impl>
struct RequestBuilderH3 :
  public Zhttp::H3::Request<Impl, false> {
  void fields(Zhttp::FieldOutput &) { }
  void headerBase(uint8_t *) { }
  void patch() { }
};

template <template <typename> typename Builder_>
struct RequestBuilder :
  public Zhttp::Builder,
  public Builder_<RequestBuilder<Builder_>> {
  using Base = Builder_<RequestBuilder<Builder_>>;
  using HdrCatalog = Zhttp::DefltHdrCatalog;

  ZuCSpan			content;
  Zhttp::H3::QPackTxTable	*qpackTx_ = nullptr;
  void				*qpackEncoder_ = nullptr;
  bool				(*qpackEncoderWrite_)(void *, ZuBSpan) = nullptr;
  uint64_t			streamID_ = 0;

  RequestBuilder(ZuCSpan body_) : content{body_} { }

  template <typename L> void operation(L &&l) const {
    l(Zhttp::Method::GET, [](auto &&emit) {
      emit([](auto &tx) { tx << Path; });
    });
  }
  template <typename L> void host(L &&l) const { l(Host); }
  uint64_t contentLength() const { return content.length(); }
  Zhttp::H3::QPackTxTable *qpackTx() const { return qpackTx_; }
  bool qpackEncoderWrite(ZuBSpan span) const {
    return qpackEncoderWrite_ && qpackEncoderWrite_(qpackEncoder_, span);
  }
  uint64_t streamID() const { return streamID_; }
};

using H1RequestBuilder = RequestBuilder<RequestBuilder_>;
using H3RequestBuilder = RequestBuilder<RequestBuilderH3>;

template <typename Stream>
void sendH1Request(Stream &stream, ZuCSpan body)
{
  auto tx = writer(stream, 0);
  H1RequestBuilder builder{body};
  builder.begin(tx);
  builder.finish(tx);
}

template <typename Stream>
void sendH3Request(Stream &stream, ZuCSpan body)
{
  auto ref = stream.cxn()->findStream(stream.id());
  if (!ref) return;
  ZtString<> body_{body};
  stream.cxn()->app()->txInvoke([
    link = stream.cxn(), ref, body_ = ZuMv(body_)
  ]() mutable {
    auto tx = ref->txStream_();
    H3RequestBuilder builder{body_};
    builder.qpackTx_ = link->qpackTx();
    builder.qpackEncoder_ = &link->h3;
    builder.qpackEncoderWrite_ = [](void *ptr, ZuBSpan span) {
      return static_cast<ZuDecay<decltype(link->h3)> *>(ptr)->
	qpackEncoderWrite(span);
    };
    builder.streamID_ = uint64_t(ref->id());
    builder.begin(tx);
    tx.flush(true);
  });
}

struct ServerTest {
  ZmSemaphore	listening;
  ZmSemaphore	done;
  ZtString<>	body{"zhttp-ok"};
  RequestSeen	request;
  unsigned	port = 0;
  ZmAtomic<unsigned> errors = 0;
  ZmAtomic<uint64_t> lastH3StreamID = 0;
  ZmAtomic<unsigned> h3UniStreams = 0;
  ZmAtomic<unsigned> h3DuplexStreams = 0;
  ZmAtomic<int>	h3State = Zhttp::H3::CxnState::Init;
  ZmAtomic<int>	h3ParserState = RequestParser<true>::State::Initial;
  ZmAtomic<uint64_t> h3Error = 0;
};

template <typename App>
struct H1ServerLinkOps {
  void respond(auto &stream) {
    auto link = static_cast<App *>(this);
    auto &state = *link->app()->state;
    sendH1Response(stream, state.body);
    state.done.post();
  }
};

struct TCPServer : public Ztcp::Server<TCPServer> {
  struct Link;

  ServerTest	*state = nullptr;

  TCPServer(ServerTest *state_) : state{state_} { }

  ZiConnection *accepted(const ZiCxnInfo &ci);
  ZiIP localIP() const { return ZiIP("127.0.0.1"); }
  unsigned localPort() const { return state->port; }
  void listening(const ZiListenInfo &info) {
    state->port = info.port;
    state->listening.post();
  }
  void listenFailed(bool) { state->errors = 1; state->done.post(); }
};

struct TCPServer::Link :
  public Ztcp::SrvLink<TCPServer, TCPServer::Link>,
  public H1ServerLinkOps<TCPServer::Link> {
  using Base = Ztcp::SrvLink<TCPServer, TCPServer::Link>;

  RequestParser<false>	parser;

  using Base::Base;

  Link(TCPServer *app) : Base{app} { }
  void connected(Ztcp::Connected) {
    parser.bodyAllocator(
      app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
  }
  void disconnected(bool) { }
  int process(Ztcp::RxStream &rx) {
    auto s = parser.process(rx);
    if (s == RequestParser<false>::State::Error) {
      app()->state->errors = 1;
      app()->state->done.post();
      return -1;
    }
    if (s == RequestParser<false>::State::Complete) {
      app()->state->request = parser.seen;
      respond(*this);
      return 1;
    }
    return 0;
  }
};

ZiConnection *TCPServer::accepted(const ZiCxnInfo &ci)
{
  auto link = new Link{this};
  ownLink(ZmRef{link});
  return new Link::Cxn{this, ci, link};
}

struct TLSServer : public Ztls::Server<TLSServer> {
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  using TxBufAlloc = Ztls::TxBufAlloc<Ztls_::TxRecordCapacity, 4<<20>;
  struct Link;

  ServerTest	*state = nullptr;

  TLSServer(ServerTest *state_) : state{state_} { }

  ZiConnection *accepted(const ZiCxnInfo &ci);
  ZiIP localIP() const { return ZiIP("127.0.0.1"); }
  unsigned localPort() const { return state->port; }
  void listening(const ZiListenInfo &info) {
    state->port = info.port;
    state->listening.post();
  }
  void listenFailed(bool) { state->errors = 1; state->done.post(); }
};

struct TLSServer::Link :
  public Ztls::SrvLink<TLSServer, TLSServer::Link,
    Ztls::RxBufAlloc<>>,
  public H1ServerLinkOps<TLSServer::Link> {
  using Base = Ztls::SrvLink<TLSServer, TLSServer::Link,
    Ztls::RxBufAlloc<>>;

  RequestParser<false>	parser;

  using Base::Base;

  Link(TLSServer *app) : Base{app} { }
  void connected(Ztls::Connected) {
    parser.bodyAllocator(
      app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
  }
  void disconnected(bool) { }
  int process(Ztls::RxStream &rx) {
    auto s = parser.process(rx);
    if (s == RequestParser<false>::State::Error) {
      app()->state->errors = 1;
      app()->state->done.post();
      return -1;
    }
    if (s == RequestParser<false>::State::Complete) {
      app()->state->request = parser.seen;
      respond(*this);
      return 1;
    }
    return 0;
  }
};

ZiConnection *TLSServer::accepted(const ZiCxnInfo &ci)
{
  auto link = new Link{this};
  ownLink(ZmRef{link});
  return new Link::Cxn{this, ci, link};
}

struct H3ServerLink;
struct H3ServerStream;
struct H3Server : public Zquic::Server<H3Server, H3ServerLink> {
  using Link = H3ServerLink;
  using Stream = H3ServerStream;

  ServerTest	*state = nullptr;
  ZmRef<Link>	link_;

  H3Server(ServerTest *state_) : state{state_} { }

  ZmRef<Link> accepted(const Zquic::InitialInfo &);
  ZmRef<Link> link() const { return link_; }
  void clearLink() { link_ = nullptr; }
  ZiIP localIP() const { return ZiIP("127.0.0.1"); }
  void listening() {
    state->port = this->local().port();
    state->listening.post();
  }
  void listenFailed(bool) { state->errors = 1; state->done.post(); }
};

struct H3ServerStream :
  public Zquic::SrvStream<H3ServerLink, H3ServerStream>,
  public Zhttp::H3::CxnParser<H3ServerStream> {
  using Base = Zquic::SrvStream<H3ServerLink, H3ServerStream>;
  using CxnParser = Zhttp::H3::CxnParser<H3ServerStream>;

  RequestParser<true>	parser;

  using Base::Base;

  int process(Zquic::RxStream &);
  Zhttp::H3::CxnState::T h3State() const;
  void h3State(Zhttp::H3::CxnState::T);
  void h3Error(uint64_t);
  bool peerControlStream();
  bool peerEncoderStream();
  bool peerDecoderStream();
  Zhttp::H3::QPackRxTable *qpackRx();
  bool qpackTxInsn(Zhttp::H3::QPackInsn::T, uint64_t);
  bool qpackTxMaxCapacity(uint64_t);
};

struct H3ServerLink :
  public Zquic::SrvCxn<H3Server, H3ServerLink, H3ServerStream> {
  using Base = Zquic::SrvCxn<H3Server, H3ServerLink, H3ServerStream>;
  using H3Cxn = Zhttp::H3::Cxn<H3ServerLink, ZmRef<Stream>>;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  H3Cxn				h3;

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  Zhttp::H3::QPackTxTable	h3Tx;

  H3ServerLink(H3Server *app) : Base{app} { }
  void connected(Zquic::Connected info) {
    if (!validQUICInfo(info)) app()->state->errors = 1;
    h3.link_ = this;
    ZiTxErrorFn txError = h3.txError;
    auto link = ZmRef(this);
    auto streams = H3Cxn::openLocalStreams(*link, txError);
    app()->txInvoke([link, streams = ZuMv(streams)]() mutable {
      auto limits = Zhttp::H3::Params{}.qpackLimits();
      bool ok = link->h3Tx.init(limits.txCapacity, limits.txSections);
      link->app()->rxInvoke([
	link = ZuMv(link), streams = ZuMv(streams), ok
      ]() mutable {
	if (!ok || !link->h3.openLocal(*link, ZuMv(streams)))
	  link->app()->state->errors = 1;
      });
    });
  }
  void disconnected(bool) { }
  void streamed(ZmRef<Stream>) { }

  Zhttp::H3::QPackTxTable *qpackTx() { return &h3Tx; }
};

ZmRef<H3Server::Link> H3Server::accepted(const Zquic::InitialInfo &)
{
  link_ = new Link{this};
  return link_;
}

int H3ServerStream::process(Zquic::RxStream &rx)
{
  auto state = this->cxn()->app()->state;
  state->lastH3StreamID = uint64_t(this->id());
  if (Zquic::StreamID::uni(uint64_t(this->id()))) {
    ++state->h3UniStreams;
    auto s = this->CxnParser::process(*this);
    state->h3State = s;
    if (s == Zhttp::H3::CxnState::Error) {
      state->errors = 1;
      state->done.post();
      return -1;
    }
    (void)rx;
    return 0;
  }
  ++state->h3DuplexStreams;
  parser.bodyAllocator(
    this->cxn()->app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
  parser.qpackRx_ = &this->cxn()->h3.qpackRxTable;
  using H3Cxn = ZuDecay<decltype(this->cxn()->h3)>;
  parser.qpackDecoder_ = &this->cxn()->h3;
  parser.qpackDecoderWrite_ = [](void *ptr, ZuBSpan span) {
    return static_cast<H3Cxn *>(ptr)->qpackDecoderWrite(span);
  };
  parser.streamID_ = uint64_t(this->id());
  auto s = parser.process(*this);
  state->h3ParserState = s;
  if (s == RequestParser<true>::State::Error ||
      s == RequestParser<true>::State::Cancelled) {
    state->errors = 1;
    state->done.post();
    return -1;
  }
  if (s == RequestParser<true>::State::Complete) {
    state->request = parser.seen;
    sendH3Response(*this, state->body);
    state->done.post();
    return 1;
  }
  (void)rx;
  return 0;
}

Zhttp::H3::CxnState::T H3ServerStream::h3State() const
{
  return this->cxn()->h3.state;
}

void H3ServerStream::h3State(Zhttp::H3::CxnState::T state)
{
  this->cxn()->h3.state = state;
}

void H3ServerStream::h3Error(uint64_t error)
{
  this->cxn()->app()->state->h3Error = error;
}

bool H3ServerStream::peerControlStream()
{
  return this->cxn()->h3.peerControlStream();
}

bool H3ServerStream::peerEncoderStream()
{
  return this->cxn()->h3.peerEncoderStream();
}

bool H3ServerStream::peerDecoderStream()
{
  return this->cxn()->h3.peerDecoderStream();
}

Zhttp::H3::QPackRxTable *H3ServerStream::qpackRx()
{
  return this->cxn()->h3.qpackRx();
}

bool H3ServerStream::qpackTxInsn(
  Zhttp::H3::QPackInsn::T type, uint64_t value)
{
  return this->cxn()->h3.qpackTxInsn(type, value);
}

bool H3ServerStream::qpackTxMaxCapacity(uint64_t capacity)
{
  return this->cxn()->h3.qpackTxMaxCapacity(capacity);
}

struct ClientState {
  ZmSemaphore	done;
  ZmSemaphore	disconnected;
  ResponseSeen	response;
  ZuCSpan	body{"zhttp-client"};
  ZmAtomic<unsigned> errors = 0;
};

template <bool H3, typename App, typename Parser, typename Stream>
int processResponse(App *app, Parser &parser, Stream &stream)
{
  using State = Parser::State;
  auto s = parser.process(stream);
  if (s == State::Error) {
    app->state->errors = 1;
    app->state->done.post();
    return -1;
  }
  if constexpr (H3) {
    if (s == State::Cancelled) {
      app->state->errors = 1;
      app->state->done.post();
      return -1;
    }
  }
  if (s == State::Complete) {
    app->state->response = parser.seen;
    app->state->done.post();
    return 1;
  }
  return 0;
}

template <typename App, typename Base>
struct H1ClientLinkOps : public Base {
  ResponseParser<false>	parser;

  using Base::Base;

  H1ClientLinkOps(App *app) : Base{app} { }

  template <typename Connected>
  void connected(Connected) {
    parser.bodyAllocator(
      this->app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
    sendH1Request(*this, this->app()->state->body);
  }
  void disconnected(bool) {
    auto state = this->app()->state;
    if (!state->response.complete) {
      auto s = parser.eof();
      using State = ResponseParser<false>::State;
      if (s == State::Complete)
	state->response = parser.seen;
      else
	state->errors = 1;
      state->done.post();
    }
    this->app()->rxRun([state]() { state->disconnected.post(); });
  }
  void connectFailed(bool) {
    this->app()->state->errors = 1;
    this->app()->state->done.post();
  }
  template <typename Rx>
  int process(Rx &rx) {
    return processResponse<false>(this->app(), parser, rx);
  }
};

struct TCPClient : public Ztcp::Client<TCPClient> {
  struct Link :
    public H1ClientLinkOps<TCPClient, Ztcp::CliLink<TCPClient, Link>> {
    using Base =
      H1ClientLinkOps<TCPClient, Ztcp::CliLink<TCPClient, Link>>;
    using Base::Base;
  };

  ClientState *state = nullptr;

  TCPClient(ClientState *state_) : state{state_} { }
  unsigned reconnFreq() const { return 0; }
};

struct TLSClient : public Ztls::Client<TLSClient> {
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  using TxBufAlloc = Ztls::TxBufAlloc<Ztls_::TxRecordCapacity, 4<<20>;
  struct Link :
    public H1ClientLinkOps<TLSClient,
      Ztls::CliLink<TLSClient, Link, Ztls::RxBufAlloc<>>> {
    using Base = H1ClientLinkOps<TLSClient,
      Ztls::CliLink<TLSClient, Link, Ztls::RxBufAlloc<>>>;
    using Base::Base;
  };

  ClientState *state = nullptr;

  TLSClient(ClientState *state_) : state{state_} { }
  unsigned reconnFreq() const { return 0; }
};

struct H3Client : public Zquic::Client<H3Client> {
  struct Link;
  struct Stream;

  ClientState	*state = nullptr;
  int64_t	responseStreamID = -1;

  H3Client(ClientState *state_) : state{state_} { }
  unsigned reconnFreq() const { return 0; }
  uint64_t maxStreamsDuplex() const { return 8; }
  uint64_t maxStreamsSimplex() const { return 8; }
};

struct H3Client::Stream :
  public Zquic::CliStream<H3Client::Link, H3Client::Stream>,
  public Zhttp::H3::CxnParser<H3Client::Stream> {
  using Base = Zquic::CliStream<H3Client::Link, H3Client::Stream>;
  using CxnParser = Zhttp::H3::CxnParser<H3Client::Stream>;

  ResponseParser<true>	parser;

  using Base::Base;

  int process(Zquic::RxStream &);
  Zhttp::H3::CxnState::T h3State() const;
  void h3State(Zhttp::H3::CxnState::T);
  bool peerControlStream();
  bool peerEncoderStream();
  bool peerDecoderStream();
  Zhttp::H3::QPackRxTable *qpackRx();
  bool qpackTxInsn(Zhttp::H3::QPackInsn::T, uint64_t);
  bool qpackTxMaxCapacity(uint64_t);
};

struct H3Client::Link :
  public Zquic::CliCxn<H3Client, H3Client::Link, H3Client::Stream> {
  using Base = Zquic::CliCxn<H3Client, H3Client::Link, H3Client::Stream>;
  using H3Cxn = Zhttp::H3::Cxn<Link, ZmRef<Stream>>;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  ZmRef<Stream>			request;
  H3Cxn				h3;

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  Zhttp::H3::QPackTxTable	h3Tx;

  Link(H3Client *app) : Base{app} { }

  void connected(Zquic::Connected info) {
    if (!validQUICInfo(info)) {
      app()->state->errors = 1;
      app()->state->done.post();
      return;
    }
    h3.link_ = this;
    ZiTxErrorFn txError = h3.txError;
    auto link = ZmRef(this);
    auto streams = H3Cxn::openLocalStreams(*link, txError);
    auto request = link->stream(Zquic::StreamType::Duplex);
    app()->txInvoke([link, streams = ZuMv(streams), request = ZuMv(request)]() mutable {
      auto limits = Zhttp::H3::Params{}.qpackLimits();
      bool ok = link->h3Tx.init(limits.txCapacity, limits.txSections);
      link->app()->rxInvoke([
	link = ZuMv(link), streams = ZuMv(streams),
	request = ZuMv(request), ok
      ]() mutable {
	if (!ok || !request ||
	    !link->h3.openLocal(*link, ZuMv(streams))) {
	  link->app()->state->errors = 1;
	  link->app()->state->done.post();
	  return;
	}
	link->opened(ZuMv(request));
      });
    });
  }
  void opened(ZmRef<Stream> request_) {
    request = ZuMv(request_);
    app()->responseStreamID = request->id();
    sendH3Request(*request, app()->state->body);
  }
  void disconnected(bool) {
    auto state = app()->state;
    if (!state->response.complete)
      state->errors = 1;
    state->done.post();
  }
  void connectFailed(bool) {
    app()->state->errors = 1;
    app()->state->done.post();
  }
  void streamed(ZmRef<Stream>) { }

  Zhttp::H3::QPackTxTable *qpackTx() { return &h3Tx; }
};

int H3Client::Stream::process(Zquic::RxStream &rx)
{
  if (Zquic::StreamID::uni(uint64_t(this->id()))) {
    auto s = this->CxnParser::process(*this);
    if (s == Zhttp::H3::CxnState::Error) {
      auto state = this->cxn()->app()->state;
      state->errors = 1;
      state->done.post();
      return -1;
    }
    (void)rx;
    return 0;
  }
  if (this->id() != this->cxn()->app()->responseStreamID) return 0;
  parser.bodyAllocator(
    this->cxn()->app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
  parser.qpackRx_ = &this->cxn()->h3.qpackRxTable;
  using H3Cxn = ZuDecay<decltype(this->cxn()->h3)>;
  parser.qpackDecoder_ = &this->cxn()->h3;
  parser.qpackDecoderWrite_ = [](void *ptr, ZuBSpan span) {
    return static_cast<H3Cxn *>(ptr)->qpackDecoderWrite(span);
  };
  parser.streamID_ = uint64_t(this->id());
  return processResponse<true>(this->cxn()->app(), parser, *this);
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

bool waitDone(ZmSemaphore &sem)
{
  return sem.timedwait(Zm::now(15)) == 0;
}

void waitThread(ZiMultiplex &mx, unsigned thread)
{
  ZmSemaphore done;
  mx.invoke([&done]() { done.post(); }, thread);
  done.wait();
}

void waitDisconnect(ZiMultiplex &mx)
{
  waitThread(mx, mx.txThread());
  waitThread(mx, mx.rxThread());
  waitThread(mx, mx.txThread());
}

template <typename Server>
bool stopServer(Server &server)
{
  bool stopped = ZmBlock<bool>{}([&server](auto wake) mutable {
    server.stop([wake = ZuMv(wake)](bool ok) mutable {
      wake(ok);
    });
  });
  if (stopped) server.final();
  return stopped;
}

bool writeHttpCaddyfile(ZuCSpan path, unsigned port, ZuCSpan body)
{
  ZtString<> data;
  data <<
    "{\n"
    "  admin off\n"
    "}\n"
    "http://127.0.0.1:" << port << " {\n"
    "  header Content-Length \"" << body.length() << "\"\n"
    "  respond " << Path << " \"" << body << "\" 200\n"
    "}\n";
  ZiFile file{Zi::Path{path}, ZiFile::Write | ZiFile::GC};
  return file && file.write(data.data(), data.length()) == Zi::OK;
}

bool waitHttpCaddyReady(unsigned port)
{
  return retry(100, 100, [port]() {
    ZtString<> cmd;
    cmd <<
      "curl --http1.1 --fail -sS --connect-timeout 1 --max-time 2 "
      "http://127.0.0.1:" << port << Path << " >/dev/null 2>&1";
    return systemOK(::system(cmd.data()));
  });
}

void testZhttpClientCaddyHttp()
{
  ZuTestScope(testZhttpClientCaddyHttp);

  TempDir temp;
  ZuCHECK(temp.init("ZhttpClientCaddyHttp"),
    "Zhttp client->Caddy HTTP temporary directory failed");
  unsigned port = loopbackPort(ZhttpInteropPort::ClientCaddyHTTP);
  ZuCHECK(port, "Zhttp client->Caddy HTTP port allocation failed");
  if (!port) return;
  auto caddyfile = temp.pathOf("Caddyfile");
  ZuCHECK(writeHttpCaddyfile(caddyfile, port, "caddy-http-ok"),
    "Zhttp client->Caddy HTTP Caddyfile generation failed");
  CaddyProcess caddy;
  ZuCHECK(caddy.start(temp, caddyfile.cspan()),
    "Zhttp client->Caddy HTTP start failed");
  ZuCHECK(waitHttpCaddyReady(port),
    "Zhttp client->Caddy HTTP did not become ready");

  ZiMultiplex mx(mxParams());
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  ClientState state;
  state.body = "";
  TCPClient client{&state};
  TCPClient::Link::RxAllocator *rxAllocator = TCPClient::Link::rxAllocator(&mx);
  TCPClient::Link::TxAllocator *txAllocator = TCPClient::Link::txAllocator(&mx);
  auto params = Ztcp::ClientParams(&mx, "3", "4");
  params.rxAllocator(rxAllocator).txAllocator(txAllocator);
  ZuCHECK(client.init(ZuMv(params)),
    "Zhttp client->Caddy HTTP client init failed");
  bool mxStarted = mx.start();
  ZuCHECK(mxStarted, "Zhttp client->Caddy HTTP multiplexer start failed");
  if (!mxStarted) return;
  ZuCHECK(client.start(), "Zhttp client->Caddy HTTP client start failed");
  ZmRef<TCPClient::Link> link = new TCPClient::Link{&client};
  link->connect("127.0.0.1", port);
  ZuCHECK(waitDone(state.done), "Zhttp client->Caddy HTTP timed out");
  ZuCHECK(!state.errors && state.response.complete &&
      state.response.status == 200,
    "Zhttp client->Caddy HTTP response mismatch");
  link->disconnect();
  ZuCHECK(waitDone(state.disconnected),
    "Zhttp client->Caddy HTTP disconnect timed out");
  link = nullptr;
  client.stop();
  client.final();
  mx.stop();
}

void testZhttpClientCaddyHttpsH1()
{
  ZuTestScope(testZhttpClientCaddyHttpsH1);

  TempDir temp;
  ZuCHECK(temp.init("ZhttpClientCaddyHttpsH1"),
    "Zhttp client->Caddy HTTPS/H1 temporary directory failed");
  ZtString<> certPath, keyPath;
  ZuCHECK(writeLocalhostCert(temp, certPath, keyPath),
    "Zhttp client->Caddy HTTPS/H1 certificate generation failed");
  unsigned port = loopbackPort(ZhttpInteropPort::ClientCaddyH1);
  ZuCHECK(port, "Zhttp client->Caddy HTTPS/H1 port allocation failed");
  if (!port) return;
  auto caddyfile = temp.pathOf("Caddyfile");
  ZuCHECK(writeCaddyfile(
      caddyfile, port, certPath, keyPath, Path, "caddy-h1-ok"),
    "Zhttp client->Caddy HTTPS/H1 Caddyfile generation failed");
  CaddyProcess caddy;
  ZuCHECK(caddy.start(temp, caddyfile.cspan()),
    "Zhttp client->Caddy HTTPS/H1 start failed");
  ZuCHECK(waitCaddyReady(port, Path),
    "Zhttp client->Caddy HTTPS/H1 did not become ready");

  ZiMultiplex mx(mxParams());
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  ClientState state;
  state.body = "";
  TLSClient client{&state};
  TLSClient::Link::RxAllocator *rxAllocator = TLSClient::Link::rxAllocator(&mx);
  client.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
  ZuCSpan alpn[] = { "http/1.1" };
  ZuCHECK(client.init(Ztls::ClientParams(&mx, "3", "4").hub(
      [&certPath, &alpn, &rxAllocator](auto &p) {
	p.caPath(certPath.cspan()).alpn(alpn)
	  .rxAllocator(rxAllocator);
      })),
    "Zhttp client->Caddy HTTPS/H1 client init failed");
  bool mxStarted = mx.start();
  ZuCHECK(mxStarted, "Zhttp client->Caddy HTTPS/H1 multiplexer start failed");
  if (!mxStarted) return;
  ZuCHECK(client.start(), "Zhttp client->Caddy HTTPS/H1 client start failed");
  ZmRef<TLSClient::Link> link = new TLSClient::Link{&client};
  link->connect("localhost", port);
  ZuCHECK(waitDone(state.done), "Zhttp client->Caddy HTTPS/H1 timed out");
  ZuCHECK(!state.errors && state.response.complete &&
      state.response.status == 200 && state.response.body == "caddy-h1-ok",
    "Zhttp client->Caddy HTTPS/H1 response mismatch");
  link->disconnect();
  ZuCHECK(waitDone(state.disconnected),
    "Zhttp client->Caddy HTTPS/H1 disconnect timed out");
  link = nullptr;
  client.stop();
  client.final();
  mx.stop();
}

void testZhttpClientCaddyHttpsH3()
{
  ZuTestScope(testZhttpClientCaddyHttpsH3);

  TempDir temp;
  ZuCHECK(temp.init("ZhttpClientCaddyHttpsH3"),
    "Zhttp client->Caddy HTTPS/H3 temporary directory failed");
  ZtString<> certPath, keyPath;
  ZuCHECK(writeLocalhostCert(temp, certPath, keyPath),
    "Zhttp client->Caddy HTTPS/H3 certificate generation failed");
  unsigned port = loopbackPort(ZhttpInteropPort::ClientCaddyH3);
  ZuCHECK(port, "Zhttp client->Caddy HTTPS/H3 port allocation failed");
  if (!port) return;
  auto caddyfile = temp.pathOf("Caddyfile");
  ZuCHECK(writeCaddyfile(
      caddyfile, port, certPath, keyPath, Path, "caddy-h3-ok"),
    "Zhttp client->Caddy HTTPS/H3 Caddyfile generation failed");
  CaddyProcess caddy;
  ZuCHECK(caddy.start(temp, caddyfile.cspan()),
    "Zhttp client->Caddy HTTPS/H3 start failed");
  ZuCHECK(waitCaddyReady(port, Path),
    "Zhttp client->Caddy HTTPS/H3 did not become ready");
  ZuCHECK(runCurlH3Retry(temp, port, Path, "caddy-h3-ok"),
    "Zhttp client->Caddy HTTPS/H3 did not become H3-ready");

  ZiMultiplex mx(mxParams(true));
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  ClientState state;
  state.body = "";
  H3Client client{&state};
  ZuCSpan alpn[] = { "h3" };
  ZuCHECK(client.init(
      Zquic::ClientParams(&mx, "3", "4").caPath(certPath.cspan()).alpn(alpn)
	.qlog(false)
	.maxData(32768).maxStreamData(8192)
	.maxStreamsDuplex(8).maxStreamsSimplex(8)),
    "Zhttp client->Caddy HTTPS/H3 client init failed");
  bool mxStarted = mx.start();
  ZuCHECK(mxStarted, "Zhttp client->Caddy HTTPS/H3 multiplexer start failed");
  if (!mxStarted) return;
  ZuCHECK(client.start(), "Zhttp client->Caddy HTTPS/H3 client start failed");
  using Link = Zquic::CliLink<H3Client, H3Client::Link>;
  ZmRef<Link> link = new Link{&client};
  link->connect(Zquic::Host{"localhost"}, port);
  ZuCHECK(waitDone(state.done), "Zhttp client->Caddy HTTPS/H3 timed out");
  if (!state.response.complete || state.errors)
    printFile("caddy log", caddy.logPath);
  ZuCHECK(!state.errors && state.response.complete &&
      state.response.status == 200 && state.response.body == "caddy-h3-ok",
    "Zhttp client->Caddy HTTPS/H3 response mismatch");
  ZmSemaphore disconnected;
  link->disconnect([&disconnected]() { disconnected.post(); });
  ZuCHECK(waitDone(disconnected),
    "Zhttp client->Caddy HTTPS/H3 disconnect timed out");
  waitDisconnect(mx);
  link = nullptr;
  client.stop();
  client.final();
  mx.stop();
}

bool curlHTTP(unsigned port, ZuCSpan expectedBody)
{
  TempDir temp;
  if (!temp.init("ZhttpCurlHTTP")) return false;
  auto body = temp.pathOf("body");
  auto version = temp.pathOf("version");
  auto err = temp.pathOf("curl.err");
  ZtString<> cmd;
  cmd <<
    "curl --http1.1 --fail -sS --connect-timeout 2 --max-time 5 "
    "-d curl-body -o " << body << " -w '%{http_version}' "
    "http://127.0.0.1:" << port << Path <<
    " >" << version << " 2>" << err;
  if (!systemOK(::system(cmd.data()))) {
    printFile("curl stderr", err);
    return false;
  }
  cmd.length(0);
  cmd << "grep -qx '" << expectedBody << "' " << body <<
    " && grep -qx '1.1' " << version;
  return systemOK(::system(cmd.data()));
}

bool curlHTTPSH1(unsigned port, ZuCSpan certPath, ZuCSpan expectedBody)
{
  TempDir temp;
  if (!temp.init("ZhttpCurlH1")) return false;
  auto body = temp.pathOf("body");
  auto version = temp.pathOf("version");
  auto err = temp.pathOf("curl.err");
  ZtString<> cmd;
  cmd <<
    "curl --http1.1 --cacert " << certPath <<
    " --fail -sS --connect-timeout 2 --max-time 5 "
    "--resolve localhost:" << port << ":127.0.0.1 "
    "-d curl-body -o " << body << " -w '%{http_version}' "
    "https://localhost:" << port << Path <<
    " >" << version << " 2>" << err;
  if (!systemOK(::system(cmd.data()))) {
    printFile("curl stderr", err);
    return false;
  }
  cmd.length(0);
  cmd << "grep -qx '" << expectedBody << "' " << body <<
    " && grep -qx '1.1' " << version;
  return systemOK(::system(cmd.data()));
}

void printH3ServerTest(ServerTest &state)
{
  std::cout <<
    "# h3 server state:"
    " errors=" << unsigned(state.errors) <<
    " requestComplete=" << state.request.complete <<
    " requestErrors=" << state.request.errors <<
    " method=" << int(state.request.method) <<
    " path=\"" << state.request.path << '"' <<
    " uniStreams=" << unsigned(state.h3UniStreams) <<
    " bidiStreams=" << unsigned(state.h3DuplexStreams) <<
    " lastStreamID=" << uint64_t(state.lastH3StreamID) <<
    " cxnState=" << int(state.h3State) <<
    " parserState=" << int(state.h3ParserState) <<
    " h3Error=" << uint64_t(state.h3Error) <<
    '\n';
}

void testCurlZhttpHttpServer()
{
  ZuTestScope(testCurlZhttpHttpServer);

  ServerTest state;
  state.body = "server-http-ok";
  state.port = loopbackPort(ZhttpInteropPort::ServerHTTP);
  ZuCHECK(state.port, "curl->Zhttp HTTP port allocation failed");
  if (!state.port) return;
  ZiMultiplex mx(mxParams());
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  TCPServer server{&state};
  TCPServer::Link::RxAllocator *rxAllocator = TCPServer::Link::rxAllocator(&mx);
  TCPServer::Link::TxAllocator *txAllocator = TCPServer::Link::txAllocator(&mx);
  auto params = Ztcp::ServerParams(&mx, "3", "4");
  params.rxAllocator(rxAllocator).txAllocator(txAllocator);
  ZuCHECK(server.init(ZuMv(params)),
    "curl->Zhttp HTTP server init failed");
  bool mxStarted = mx.start();
  ZuCHECK(mxStarted, "curl->Zhttp HTTP multiplexer start failed");
  if (!mxStarted) return;
  ZuCHECK(server.start(), "curl->Zhttp HTTP server start failed");
  server.listen();
  ZuCHECK(waitDone(state.listening), "curl->Zhttp HTTP listen timed out");
  ZuCHECK(curlHTTP(state.port, state.body),
    "curl HTTP request to local Zhttp server failed");
  ZuCHECK(waitDone(state.done), "curl->Zhttp HTTP server timed out");
  ZuCHECK(!state.errors && state.request.complete &&
      state.request.method == Zhttp::Method::POST &&
      state.request.path == Path && state.request.body == "curl-body",
    "curl->Zhttp HTTP decoded request mismatch");
  ZuCHECK(stopServer(server), "Zhttp interop HTTP server stop failed");
  mx.stop();
}

void testCurlZhttpHttpsH1Server()
{
  ZuTestScope(testCurlZhttpHttpsH1Server);

  TempDir temp;
  ZuCHECK(temp.init("ZhttpCurlHttpsH1"),
    "curl->Zhttp HTTPS/H1 temporary directory failed");
  ZtString<> certPath, keyPath;
  ZuCHECK(writeLocalhostCert(temp, certPath, keyPath),
    "curl->Zhttp HTTPS/H1 certificate generation failed");
  ServerTest state;
  state.body = "server-h1-ok";
  state.port = loopbackPort(ZhttpInteropPort::ServerH1);
  ZuCHECK(state.port, "curl->Zhttp HTTPS/H1 port allocation failed");
  if (!state.port) return;
  ZiMultiplex mx(mxParams());
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  TLSServer server{&state};
  TLSServer::Link::RxAllocator *rxAllocator = TLSServer::Link::rxAllocator(&mx);
  server.txBufAllocator = Ztls::allocator<Ztls::TxBufAlloc<>>(&mx);
  ZuCSpan alpn[] = { "http/1.1" };
  auto params = Ztls::ServerParams(&mx, "3", "4");
  params.rxAllocator(rxAllocator)
    .certPath(certPath.cspan()).keyPath(keyPath.cspan()).alpn(alpn);
  ZuCHECK(server.init(ZuMv(params)),
    "curl->Zhttp HTTPS/H1 server init failed");
  bool mxStarted = mx.start();
  ZuCHECK(mxStarted, "curl->Zhttp HTTPS/H1 multiplexer start failed");
  if (!mxStarted) return;
  ZuCHECK(server.start(), "curl->Zhttp HTTPS/H1 server start failed");
  server.listen();
  ZuCHECK(waitDone(state.listening), "curl->Zhttp HTTPS/H1 listen timed out");
  ZuCHECK(curlHTTPSH1(state.port, certPath.cspan(), state.body),
    "curl HTTPS/H1 request to local Zhttp server failed");
  ZuCHECK(waitDone(state.done), "curl->Zhttp HTTPS/H1 server timed out");
  ZuCHECK(!state.errors && state.request.complete &&
      state.request.method == Zhttp::Method::POST &&
      state.request.path == Path && state.request.body == "curl-body",
    "curl->Zhttp HTTPS/H1 decoded request mismatch");
  ZuCHECK(stopServer(server), "Zhttp interop TLS server stop failed");
  mx.stop();
}

void testCurlZhttpHttpsH3Server()
{
  ZuTestScope(testCurlZhttpHttpsH3Server);

  TempDir temp;
  ZuCHECK(temp.init("ZhttpCurlHttpsH3"),
    "curl->Zhttp HTTPS/H3 temporary directory failed");
  ZtString<> certPath, keyPath;
  ZuCHECK(writeLocalhostCert(temp, certPath, keyPath),
    "curl->Zhttp HTTPS/H3 certificate generation failed");
  ServerTest state;
  state.body = "server-h3-ok";
  ZiMultiplex mx(mxParams(true));
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  H3Server server{&state};
  ZuCSpan alpn[] = { "h3" };
  ZuCHECK(server.init(
      Zquic::ServerParams(&mx, "3", "4")
	.certPath(certPath.cspan()).keyPath(keyPath.cspan()).alpn(alpn)
	.qlog(false)
	.maxData(32768).maxStreamData(8192)
	.maxStreamsDuplex(8).maxStreamsSimplex(8)),
    "curl->Zhttp HTTPS/H3 server init failed");
  bool mxStarted = mx.start();
  ZuCHECK(mxStarted, "curl->Zhttp HTTPS/H3 multiplexer start failed");
  if (!mxStarted) return;
  ZuCHECK(server.start(), "curl->Zhttp HTTPS/H3 server listen failed");
  ZuCHECK(waitDone(state.listening),
    "curl->Zhttp HTTPS/H3 server did not become ready");
  ZuCHECK(runCurlH3Retry(temp, server.local().port(), Path, state.body),
    "curl HTTPS/H3 request to local Zhttp server failed");
  ZuCHECK(waitDone(state.done), "curl->Zhttp HTTPS/H3 server timed out");
  if (state.errors || !state.request.complete ||
      state.request.method != Zhttp::Method::GET || state.request.path != Path)
    printH3ServerTest(state);
  ZuCHECK(!state.errors && state.request.complete &&
      state.request.method == Zhttp::Method::GET &&
      state.request.path == Path,
    "curl->Zhttp HTTPS/H3 decoded request mismatch");
  server.stop();
  waitDisconnect(mx);
  server.clearLink();
  server.final();
  mx.stop();
}

void testInteropPrerequisites()
{
  ZuTestScope(testInteropPrerequisites);

  ZuCHECK(haveCaddy(), "caddy is required for Zhttp interop tests");
  ZuCHECK(haveCurlH3(),
    "curl with HTTP3/ngtcp2/nghttp3 is required for Zhttp H3 interop tests");
}

} // namespace Zhttp3InteropTest_

using namespace Zhttp3InteropTest_;

int main(int argc, char **argv)
{
  parseArgs(argc, argv);
  ZiTestResidue::init("zhttp3interoptest");
  ZuTestMain();
  ZuTestCall(testInteropPrerequisites);
  ZuTestCall(testZhttpClientCaddyHttp);
  ZuTestCall(testZhttpClientCaddyHttpsH1);
  ZuTestCall(testCurlZhttpHttpServer);
  ZuTestCall(testCurlZhttpHttpsH1Server);
  ZuTestCall(testCurlZhttpHttpsH3Server);
  ZuTestCall(testZhttpClientCaddyHttpsH3);
  ZiResolver::stop();
  ZiResolver::final();
  ZiLog::stop();
}

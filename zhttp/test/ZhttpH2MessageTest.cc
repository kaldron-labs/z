//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z HTTP/2 normalized message parser/builder test

#include "ZhttpTestAllocator.hh"

#include <zof/ZuTestUtil.hh>

#include <zof/ZmSingleton.hh>
#include <zof/Zhttp.hh>
#include "../src/ZhttpServerImpl.hh"

using namespace ZuTestUtil;

namespace ZhttpH2MessageTest_ {

ZuDerive(String, (ZtString<ZtStringHeapID<"ZhttpH2MessageTest.String">>));

using TestHeaderList = ZhttpHeaders("x-test");
ZhttpHdrCatalogDerive(TestHeaders, TestHeaderList);
ZhttpHdrCatalogImpl(TestHeaders)

using BuildHeaderList = ZhttpHeaders("content-length", "x-test");
ZhttpHdrCatalogDerive(BuildHeaders, BuildHeaderList);
ZhttpHdrCatalogImpl(BuildHeaders)

template <typename Base_>
struct SyntheticParser : public Base_ {
  template <typename ...Args>
  SyntheticParser(Args &&...args) : Base_(ZuFwd<Args>(args)...) {
    this->bodyAllocator(ZhttpTest::Allocator<Zhttp::BodyRx::MetaBufAlloc>::get());
  }
  using Base_::field;

  bool field(ZuBSpan name, ZuBSpan value) {
    ZtBArray<ZtArrayHeapID<"ZhttpH2MessageTest.Value">> storage{value};
    return Base_::field(name, storage.span());
  }
};

template <typename Parser>
bool data(Parser &parser, ZuBSpan payload, bool endStream = false)
{
  enum { Header = 9 };
  unsigned length = Header + payload.length();
  ZmRef<ZiRxQueue::Node> buf =
    ZhttpTest::Allocator<Zhttp::BodyRx::MetaBufAlloc>::get()->allocBuf();
  buf->alloc(length);
  buf->length = length;
  auto io = static_cast<ZiIOBuf *>(buf.ptr());
  memset(io->data(), 0, Header);
  if (payload) memcpy(&io->data()[Header], payload.data(), payload.length());
  ZiRxStream<ZiRxQueue> wire;
  wire.push(ZuMv(buf));
  bool transferred = false;
  return parser.data(wire, length, Header, 0, endStream, transferred) &&
    transferred && !wire;
}

struct Parsed :
  public Zhttp::Parser,
  public SyntheticParser<Zhttp::H2::Parser<Parsed, true>> {
  using HdrCatalog = TestHeaders;

  String			path;
  String			host;
  String			xTest;
  String			body_;
  uint64_t			contentLength_ = 0;
  uint64_t			bodyLength = 0;
  const Zhttp::CatalogView	*fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();
  unsigned			status_ = 0;
  unsigned			statusCalls = 0;
  unsigned			bodyInfoCalls = 0;
  unsigned			callbackOrder = 0;
  unsigned			operationOrder = 0;
  unsigned			headerOrder = 0;
  unsigned			bodyOrder = 0;
  unsigned			completeCalls = 0;
  Zhttp::Method::T		method = -1;
  Zhttp::BodyType::T		bodyType = Zhttp::BodyType::None;
  Zhttp::FieldSection::T	headerSection = Zhttp::FieldSection::Invalid;
  Zhttp::H2::ParserState::T	completeState = Zhttp::H2::ParserState::Initial;
  bool				partial = false;
  bool				noCopy = true;

  const Zhttp::CatalogView &catalog() const { return *fieldCatalog; }
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    int fixed = id < 0 ? -1 : fieldCatalog->valueMatch(id, value);
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  using Base = SyntheticParser<Zhttp::H2::Parser<Parsed, true>>;
  using Base::reset;

  Parsed() : Base{1024} { }

  bool operation(
    Zhttp::Method::T method_, Zhttp::Target &target) {
    operationOrder = ++callbackOrder;
    method = method_;
    path = target.path;
    return true;
  }
  void status(unsigned value) { status_ = value; ++statusCalls; }
  bool bodyInfo(Zhttp::BodyType::T type, uint64_t length) {
    bodyType = type;
    bodyLength = length;
    ++bodyInfoCalls;
    if (type == Zhttp::BodyType::Fixed) contentLength_ = length;
    return true;
  }
  template <typename Key>
  void header(
      Zhttp::FieldSection::T section, ZuSpan<uint8_t> value) {
    headerSection = section;
    if (!headerOrder) headerOrder = ++callbackOrder;
    if constexpr (Key{}() == "x-test") xTest = value;
  }
  void header(
      Zhttp::FieldSection::T section,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    headerSection = section;
    if (!headerOrder) headerOrder = ++callbackOrder;
    if (name == "host") host = value;
  }
  template <typename Rx>
  bool body(Rx &rx) {
    if (!bodyOrder) bodyOrder = ++callbackOrder;
    while (rx) {
      const uint8_t *offered = nullptr;
      if (rx.consume(
	  [&offered, this](ZuSpan<uint8_t> value) -> int64_t {
	    offered = value.data();
	    return partial ? 1 : value.length();
	  },
	  [this, &offered](ZuSpan<uint8_t> value) {
	    noCopy &= value.data() == offered;
	    body_ << value;
	  }) <= 0)
	return false;
      if (partial) break;
    }
    return true;
  }
  void complete(Zhttp::H2::ParserState::T state) {
    completeState = state;
    ++completeCalls;
  }
};

struct Response :
  public Zhttp::Parser,
  public SyntheticParser<Zhttp::H2::Parser<Response, false>> {
  using HdrCatalog = TestHeaders;

  String			xTest;
  String			body_;
  uint64_t			contentLength_ = 0;
  uint64_t			bodyLength = 0;
  const Zhttp::CatalogView	*fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();
  unsigned			status_ = 0;
  unsigned			statusCalls = 0;
  unsigned			bodyInfoCalls = 0;
  unsigned			callbackOrder = 0;
  unsigned			statusOrder = 0;
  unsigned			headerOrder = 0;
  unsigned			bodyOrder = 0;
  unsigned			completeCalls = 0;
  Zhttp::BodyType::T		bodyType = Zhttp::BodyType::None;
  Zhttp::FieldSection::T	headerSection = Zhttp::FieldSection::Invalid;
  Zhttp::H2::ParserState::T	completeState = Zhttp::H2::ParserState::Initial;
  bool				informational = false;

  const Zhttp::CatalogView &catalog() const { return *fieldCatalog; }
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    int fixed = id < 0 ? -1 : fieldCatalog->valueMatch(id, value);
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  using Base = SyntheticParser<Zhttp::H2::Parser<Response, false>>;
  using Base::reset;

  Response() : Base{1024} { }

  bool enable1xx() const { return informational; }
  bool operation(Zhttp::Method::T, Zhttp::Target &) { return true; }
  void status(unsigned value) {
    statusOrder = ++callbackOrder;
    headerOrder = bodyOrder = 0;
    status_ = value;
    ++statusCalls;
  }
  bool bodyInfo(Zhttp::BodyType::T type, uint64_t length) {
    bodyType = type;
    bodyLength = length;
    ++bodyInfoCalls;
    if (type == Zhttp::BodyType::Fixed) contentLength_ = length;
    return true;
  }
  template <typename Key>
  void header(
      Zhttp::FieldSection::T section, ZuSpan<uint8_t> value) {
    headerSection = section;
    if (!headerOrder) headerOrder = ++callbackOrder;
    if constexpr (Key{}() == "x-test") xTest = value;
  }
  template <typename Rx>
  bool body(Rx &rx) {
    if (!bodyOrder) bodyOrder = ++callbackOrder;
    return Zhttp::bodyEach(rx,
      [this](ZuSpan<uint8_t> value) { body_ << value; });
  }
  void complete(Zhttp::H2::ParserState::T state) {
    completeState = state;
    ++completeCalls;
  }
};

struct RejectingRequest :
  public Zhttp::Parser,
  public SyntheticParser<
    Zhttp::H2::Parser<RejectingRequest, true>> {
  using HdrCatalog = Zhttp::DefltHdrCatalog;
  using Catalog = Zhttp::CatalogView;
  using Completion = Zhttp::H2::ParserState::T;

  const Catalog	*fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();
  unsigned	operations = 0;
  unsigned	bodies = 0;
  unsigned	completions = 0;
  Completion	completeState = Zhttp::H2::ParserState::Initial;
  bool		rejectOperation = false;

  const Zhttp::CatalogView &catalog() const { return *fieldCatalog; }
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    int fixed = id < 0 ? -1 : fieldCatalog->valueMatch(id, value);
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  using Base = SyntheticParser<
    Zhttp::H2::Parser<RejectingRequest, true>>;
  using Base::reset;

  RejectingRequest() : Base{1024} { }

  bool operation(Zhttp::Method::T, Zhttp::Target &) {
    ++operations;
    return !rejectOperation;
  }
  template <typename Rx>
  bool body(Rx &) { ++bodies; return false; }
  void complete(Zhttp::H2::ParserState::T state) {
    completeState = state;
    ++completions;
  }
};

struct CapturedField {
  String	name;
  String	value;
  bool		never = false;
};
using CapturedFields =
  ZtArray<CapturedField,
    ZtArrayHeapID<"Zhttp.H2MessageTest.Fields">>;

struct CustomTarget {
  template <typename S>
  void print(S &s) const { s << "/printable?"; }

  friend ZuPrintFn ZuPrintType(CustomTarget *);
};

struct CaptureStream {
  CapturedFields	fields;
  unsigned		beginCalls = 0;
  unsigned		endHeadersCalls = 0;
  unsigned		endCalls = 0;
  unsigned		flushCalls = 0;
  bool			endStream = false;
  bool			beginEndStream = false;
  bool			extended = true;

  struct HeaderBytes : public Zhttp::H2::HPackBytes {
    explicit HeaderBytes(CaptureStream &) { }
  };
  using HeaderSection =
    Zhttp::Compression::FieldSectionBuffer<HeaderBytes>;

  bool extendedConnect() const { return extended; }
  void beginHeaders(HeaderSection &, bool end = false) {
    ++beginCalls;
    beginEndStream = end;
  }
  template <typename V>
  void field(ZuBSpan name, V &&value, bool never = false) {
    auto field_ = new (fields.push()) CapturedField{
      .name = String{name}, .never = never
    };
    field_->value << ZuFwd<V>(value);
  }
  void field(
    ZuBSpan name, ZuBSpan value1, char separator, ZuBSpan value2) {
    auto field_ = new (fields.push()) CapturedField{
      .name = String{name}
    };
    field_->value << value1 << separator << value2;
  }
  template <typename V> void fieldFixed(ZuBSpan name, V &&value, bool never = false) {
    field(name, ZuFwd<V>(value), never);
  }
  template <typename V> void fieldName(ZuBSpan name, V &&value, bool never = false) {
    field(name, ZuFwd<V>(value), never);
  }
  template <typename V> void fieldLiteral(ZuBSpan name, V &&value, bool never = false) {
    field(name, ZuFwd<V>(value), never);
  }
  void endHeaders(bool end) {
    ++endHeadersCalls;
    endStream = end;
  }
  CaptureStream &body() { return *this; }
  void end() { endStream = true; ++endCalls; }
  bool flush() { ++flushCalls; return true; }
};

struct BuildOps : public Zhttp::Builder {
  bool customTarget = false;

  template <typename L>
  void operation(L &&l) {
    if (customTarget)
      l(Zhttp::Method::POST, [](auto &&emit) {
	emit([](auto &tx) { tx << CustomTarget{}; });
      });
    else
      l(Zhttp::Method::POST, [](auto &&emit) {
	emit([](auto &tx) { tx << "/submit?a=1"; });
      });
  }
  template <typename L> void host(L &&l) { l("example.com"); }
  unsigned status() { return 201; }
  template <typename Key, typename L>
  void header(L &&l) {
    if constexpr (Key{}() == "content-length")
      l("3");
    else if constexpr (Key{}() == "x-test")
      l("request");
    else if constexpr (Key{}() == "x-trailer")
      l("done");
  }
  template <typename L> void header(L &&) { }
};

struct RequestBuild :
  public Zhttp::H2::Request<
    RequestBuild,
    true>,
  public BuildOps {
  const Zhttp::CatalogView *fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();

  void fields(Zhttp::FieldOutput &out) {
    using B = ZuDecay<decltype(*this)>;
    Zhttp::BuilderFields<B> adapter{this, fieldCatalog};
    adapter.fields(out);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  bool streamResponse() const { return false; }

  using HdrCatalog = BuildHeaders;
  using BuildOps::header;
  using BuildOps::host;
  using BuildOps::operation;
};

struct ResponseBuild :
  public Zhttp::H2::Response<
    ResponseBuild,
    true>,
  public BuildOps {
  const Zhttp::CatalogView *fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();

  void fields(Zhttp::FieldOutput &out) {
    using B = ZuDecay<decltype(*this)>;
    Zhttp::BuilderFields<B> adapter{this, fieldCatalog};
    adapter.fields(out);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  bool streamResponse() const { return false; }

  using HdrCatalog = BuildHeaders;
  using BuildOps::header;
  using BuildOps::status;
};

struct ConnectBuild :
  public Zhttp::Builder,
  public Zhttp::H2::Request<ConnectBuild> {
  const Zhttp::CatalogView *fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();

  void fields(Zhttp::FieldOutput &out) {
    using B = ZuDecay<decltype(*this)>;
    Zhttp::BuilderFields<B> adapter{this, fieldCatalog};
    adapter.fields(out);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  bool streamResponse() const { return false; }

  using HdrCatalog = Zhttp::DefltHdrCatalog;
  template <typename L>
  void operation(L &&l) {
    l(Zhttp::Method::CONNECT, [](auto &&emit) {
      emit([](auto &tx) { tx << "/chat?v=1"; });
    });
  }
  template <typename L> void host(L &&l) { l("example.com"); }
  template <typename L> void protocol(L &&l) { l("opaque"); }
};

struct StreamResponse;

struct AppLink {
  struct Tx { bool flush() { return true; } };

  bool streamLocalCap() const { return true; }
  bool streamPeerCap() const { return true; }
  template <typename L>
  void streamTx(L &&l) {
    Tx tx;
    ZuFwd<L>(l)(tx);
  }
  void streamTxEnd() { }
  void streamTxReset() { }
};

struct StreamConsumer {
  StreamResponse	*owner = nullptr;

  template <typename Stream, typename Rx>
  int process(Stream stream, Rx &rx);
};

struct StreamResponse :
  public Zhttp::Parser,
  public SyntheticParser<
    Zhttp::H2::Parser<StreamResponse, false>> {
  using HdrCatalog = Zhttp::DefltHdrCatalog;
  using Catalog = Zhttp::CatalogView;
  using Dispatch = Zhttp::StreamDispatch<AppLink, StreamConsumer>;

  String		data_;
  Dispatch		dispatch;
  StreamConsumer	consumer;
  const Catalog		*fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();
  unsigned		status_ = 0;
  unsigned		established = 0;
  unsigned		remoteEnds = 0;
  unsigned		resets = 0;
  unsigned		completions = 0;
  unsigned		starts = 0;
  AppLink		link;
  bool			noCopy = true;
  bool			partial = false;

  const Zhttp::CatalogView &catalog() const { return *fieldCatalog; }
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    int fixed = id < 0 ? -1 : fieldCatalog->valueMatch(id, value);
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  using Base = SyntheticParser<
    Zhttp::H2::Parser<StreamResponse, false>>;
  using Base::reset;

  StreamResponse() : Base{1}, consumer{this} {
    dispatch.init(link, consumer);
  }
  ~StreamResponse() {
    dispatch.disable_();
    dispatch.final_();
  }

  bool operation(Zhttp::Method::T, Zhttp::Target &) { return true; }
  void status(unsigned value) { status_ = value; }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t>) { }
  template <typename Rx>
  bool body(Rx &rx) { return Zhttp::bodyDrain(rx); }
  bool bodyInfo(Zhttp::BodyType::T type, uint64_t) {
    if (status_ >= 200 && status_ < 300 &&
	type != Zhttp::BodyType::None) {
      stream();
      ++established;
      ++starts;
    }
    return true;
  }
  template <typename Rx>
  void streamRx(Rx &rx) { dispatch.process(rx); }
  void streamPeerEnd() { ++remoteEnds; dispatch.peerEnd(); }
  void streamError_() { ++resets; dispatch.error(); }
  template <typename Rx>
  void processStream(Rx &rx) {
    while (rx) {
      const uint8_t *offered = nullptr;
      int64_t n = rx.consume(
	  [&offered](ZuSpan<uint8_t> span) -> int64_t {
	    offered = span.data();
	    return 1;
	  },
	  [this, &offered](ZuSpan<uint8_t> span) {
	    noCopy &= span.data() == offered;
	    data_ << span;
	  });
      if (n <= 0) break;
      if (partial) break;
    }
  }
  void complete(Zhttp::H2::ParserState::T) { ++completions; }
};

template <typename Stream, typename Rx>
int StreamConsumer::process(Stream, Rx &rx)
{
  owner->processStream(rx);
  return 1;
}

bool find(
  const CapturedFields &fields, ZuCSpan name, ZuCSpan value)
{
  for (unsigned i = 0, n = fields.length(); i < n; ++i)
    if (fields[i].name == name && fields[i].value == value) return true;
  return false;
}

void testRequest()
{
  ZuTestScope(testRequest);

  Parsed parser;
  parser.reset();
  ZuCHECK(parser.beginHeaders() &&
      parser.field(":method", "POST") &&
      parser.field(":scheme", "https") &&
      parser.field(":authority", "example.com") &&
      parser.field(":path", "/submit") &&
      parser.field("content-length", "3") &&
      parser.field("x-test", "request") &&
      parser.endHeaders(false),
    "request headers");
  ZuCHECK(parser.method == Zhttp::Method::POST &&
      parser.path == "/submit" && parser.host == "example.com" &&
      parser.xTest == "request" && parser.contentLength_ == 3 &&
      parser.headerSection == Zhttp::FieldSection::Final &&
      parser.bodyInfoCalls == 1 &&
      parser.bodyType == Zhttp::BodyType::Fixed && parser.bodyLength == 3 &&
      parser.operationOrder &&
      parser.operationOrder < parser.headerOrder,
    "shared request callbacks");
  ZuCHECK(data(parser, "abc", true) &&
      parser.body_ == "abc" && parser.completeCalls == 1 &&
      parser.completeState == Zhttp::H2::ParserState::Complete &&
      parser.noCopy && parser.headerOrder < parser.bodyOrder,
    "streaming request body completion");

  Parsed invalid;
  invalid.extendedConnect(true);
  ZuCHECK(invalid.beginHeaders() &&
      invalid.field(":method", "CONNECT") &&
      invalid.field(":scheme", "https") &&
      invalid.field(":authority", "example.com") &&
      invalid.field(":path", "/chat") &&
      invalid.field(":protocol", "opaque") &&
      invalid.field("x-test", "request") &&
      invalid.field("content-length", "0") &&
      !invalid.endHeaders(false) &&
      invalid.operationOrder < invalid.headerOrder &&
      invalid.completeCalls == 1 &&
      invalid.completeState == Zhttp::H2::ParserState::Error,
    "post-operation H2 validation failure completes with an error");

  Parsed partial;
  partial.partial = true;
  ZuCHECK(partial.beginHeaders() &&
      partial.field(":method", "POST") &&
      partial.field(":scheme", "https") &&
      partial.field(":authority", "example.com") &&
      partial.field(":path", "/submit") &&
      partial.field("content-length", "3") &&
      partial.endHeaders(false) &&
      data(partial, "abc", true) && partial.body_ == "a" &&
      partial.completeCalls == 1 &&
      partial.completeState == Zhttp::H2::ParserState::Complete,
    "unconsumed H2 message DATA was not discarded at completion");

  Parsed oversized;
  ZuCHECK(oversized.beginHeaders() &&
      oversized.field(":method", "POST") &&
      oversized.field(":scheme", "https") &&
      oversized.field(":authority", "example.com") &&
      oversized.field(":path", "/submit") &&
      oversized.field("content-length", "3") &&
      oversized.endHeaders(false) &&
      !oversized.dataLength(4, false) &&
      oversized.completeCalls == 1 &&
      oversized.completeState == Zhttp::H2::ParserState::Error,
    "prospective H2 DATA length was not rejected before transfer");
}

void testReceiveLimits()
{
  ZuTestScope(testReceiveLimits);

  Parsed parser;
  parser.reset(7, 2);
  ZuCHECK(parser.beginHeaders() &&
      parser.field(":method", "POST") &&
      parser.field(":scheme", "https") &&
      parser.field(":authority", "example.com") &&
      parser.field(":path", "/submit") &&
      parser.field("content-length", "7") && parser.endHeaders(false),
    "H2 Content-Length uses the cumulative limit rather than retained capacity");
  ZuCHECK(data(parser, "abcde") && data(parser, "fg", true) &&
      parser.body_ == "abcdefg" && parser.completeCalls == 1 &&
      parser.completeState == Zhttp::H2::ParserState::Complete,
    "H2 oversized DATA fragments reuse consumed capacity across frames");

  Parsed limited;
  limited.reset(3, 2);
  ZuCHECK(limited.beginHeaders() &&
      limited.field(":method", "POST") &&
      limited.field(":scheme", "https") &&
      limited.field(":authority", "example.com") &&
      limited.field(":path", "/submit") && limited.endHeaders(false) &&
      data(limited, "abc") && !data(limited, "d", true) &&
      limited.body_ == "abc" && limited.completeCalls == 1 &&
      limited.error().code == Zhttp::RequestErrorCode::ContentTooLarge,
    "H2 cumulative DATA limit remains independent of consumer progress");
}

void testBodyRejection()
{
  ZuTestScopeRT(testBodyRejection);

  RejectingRequest operationRejected;
  operationRejected.reset();
  operationRejected.rejectOperation = true;
  ZuCheckRT(operationRejected.beginHeaders() &&
      operationRejected.field(":method", "POST") &&
      operationRejected.field(":scheme", "https") &&
      operationRejected.field(":authority", "example.com") &&
      operationRejected.field(":path", "/") &&
      !operationRejected.endHeaders(false) &&
      operationRejected.state() == Zhttp::H2::ParserState::Error &&
      operationRejected.error().code ==
	Zhttp::RequestErrorCode::OperationRejected &&
      operationRejected.operations == 1 && !operationRejected.bodies &&
      operationRejected.completions == 1 &&
      operationRejected.completeState == Zhttp::H2::ParserState::Error, log_(
    "H2 operation rejection did not complete exactly once"));
  ZuCheckRT(!operationRejected.endHeaders(false) &&
      operationRejected.operations == 1 &&
      operationRejected.completions == 1, log_(
    "H2 operation rejection produced duplicate callbacks"));

  RejectingRequest rejected;
  rejected.reset();
  ZuCheckRT(rejected.beginHeaders() &&
      rejected.field(":method", "POST") &&
      rejected.field(":scheme", "https") &&
      rejected.field(":authority", "example.com") &&
      rejected.field(":path", "/") &&
      rejected.field("content-length", "3") &&
      rejected.endHeaders(false), log_(
    "H2 body rejection setup failed"));
  ZuCheckRT(!data(rejected, "abc", true) &&
      rejected.state() == Zhttp::H2::ParserState::Error &&
      rejected.error().code == Zhttp::RequestErrorCode::BodyRejected &&
      rejected.error().scope == Zhttp::RequestErrorScope::Request &&
      rejected.error().responsePossible && rejected.bodies == 1 &&
      rejected.completions == 1 &&
      rejected.completeState == Zhttp::H2::ParserState::Error, log_(
    "H2 body rejection was not a one-shot stream-local failure"));
  ZuCheckRT(!data(rejected, "later") && rejected.bodies == 1 &&
      rejected.completions == 1, log_(
    "H2 body rejection produced duplicate callbacks"));

  for (unsigned retained = 2; retained <= 3; ++retained) {
    RejectingRequest checked;
    checked.reset(3, retained);
    ZuCheckRT(checked.beginHeaders() &&
	checked.field(":method", "POST") &&
	checked.field(":scheme", "https") &&
	checked.field(":authority", "example.com") &&
	checked.field(":path", "/") && checked.endHeaders(false), log_(
      "H2 rejected-frame transfer setup"));
    enum { Head = Zhttp::H2::FrameHeaderSize, Payload = 3 };
    ZmRef<ZiRxQueue::Node> buf =
      ZhttpTest::Allocator<Zhttp::BodyRx::MetaBufAlloc>::get()->allocBuf();
    buf->length = Head + Payload + 2;
    auto io = static_cast<ZiIOBuf *>(buf.ptr());
    memset(io->data(), 0, Head);
    memcpy(io->data() + Head, "abcok", Payload + 2);
    ZiRxStream<ZiRxQueue> wire;
    wire.push(ZuMv(buf));
    bool transferred = false;
    ZuCheckRT(!checked.data(wire, Head + Payload, Head, 0, true, transferred) &&
	transferred && wire.length() == 2 && wire.span() == "ok" &&
	checked.consumed() == Payload && checked.bodies == 1 &&
	checked.completions == 1, log_(
      "H2 body rejection transfers exactly one DATA frame and all its credit"));
  }

  Parsed sibling;
  sibling.reset();
  ZuCheckRT(sibling.beginHeaders() &&
      sibling.field(":method", "POST") &&
      sibling.field(":scheme", "https") &&
      sibling.field(":authority", "example.com") &&
      sibling.field(":path", "/sibling") &&
      sibling.field("content-length", "2") &&
      sibling.endHeaders(false) && data(sibling, "ok", true) &&
      sibling.state() == Zhttp::H2::ParserState::Complete, log_(
    "independent H2 sibling parser did not survive body rejection"));
}

void testResponses()
{
  ZuTestScope(testResponses);

  Response suppressed;
  suppressed.reset();
  ZuCHECK(suppressed.beginHeaders() &&
      suppressed.field(":status", "103") &&
      suppressed.field("x-test", "early") &&
      suppressed.endHeaders(false) &&
      suppressed.beginHeaders() && suppressed.field(":status", "204") &&
      suppressed.endHeaders(true) && suppressed.statusCalls == 1 &&
      suppressed.status_ == 204 && !suppressed.xTest &&
      suppressed.completeCalls == 1,
    "H2 informational callbacks were not suppressed by default");

  Response parser;
  parser.informational = true;
  parser.reset();
  ZuCHECK(parser.beginHeaders() && parser.field(":status", "103") &&
      parser.field("x-test", "early") && parser.endHeaders(false) &&
      parser.state() == Zhttp::H2::ParserState::Initial &&
      parser.statusCalls == 1 && !parser.completeCalls &&
      parser.statusOrder < parser.headerOrder &&
      parser.headerSection == Zhttp::FieldSection::Informational &&
      !parser.bodyInfoCalls,
    "informational response does not complete the stream");
  ZuCHECK(parser.beginHeaders() && parser.field(":status", "200") &&
      parser.field("content-length", "3") &&
      parser.endHeaders(false) && data(parser, "abc") &&
      parser.beginHeaders(true) && parser.field("x-test", "trailer") &&
      parser.endHeaders(true) && parser.statusCalls == 2 &&
      parser.body_ == "abc" && parser.xTest == "trailer" &&
      parser.headerSection == Zhttp::FieldSection::Trailers &&
      parser.bodyInfoCalls == 1 &&
      parser.bodyType == Zhttp::BodyType::Fixed && parser.bodyLength == 3 &&
      parser.completeCalls == 1 &&
      parser.statusOrder < parser.bodyOrder &&
      parser.statusOrder < parser.headerOrder,
    "final response, body, and trailers");

  Response invalid;
  ZuCHECK(invalid.beginHeaders() &&
      invalid.field(":status", "200") &&
      invalid.field("x-test", "response") &&
      !invalid.field("connection", "close") &&
      invalid.statusOrder < invalid.headerOrder &&
      invalid.completeCalls == 1 &&
      invalid.completeState == Zhttp::H2::ParserState::Error,
    "post-status H2 validation failure completes with an error");

  Response head;
  head.reset();
  head.requestMethod(Zhttp::Method::HEAD);
  ZuCHECK(head.beginHeaders() && head.field(":status", "200") &&
      head.field("content-length", "99") && head.endHeaders(true) &&
      head.completeCalls == 1 && head.bodyInfoCalls == 1 &&
      head.bodyType == Zhttp::BodyType::None && !head.bodyLength &&
      !data(head, "x"),
    "HEAD response completes without DATA");

  Response cancelled;
  cancelled.reset();
  ZuCHECK(!cancelled.cancel() && cancelled.completeCalls == 1 &&
      cancelled.completeState == Zhttp::H2::ParserState::Error &&
      !cancelled.cancel() && cancelled.completeCalls == 1,
    "cancellation completes exactly once");
}

void testRequestErrors()
{
  ZuTestScope(testRequestErrors);

  Parsed oversized;
  ZuCHECK(oversized.beginHeaders() &&
      oversized.field(":method", "POST") &&
      oversized.field(":scheme", "https") &&
      oversized.field(":authority", "example.com") &&
      oversized.field(":path", "/submit") &&
      !oversized.field("content-length", "1025") &&
      oversized.error().code == Zhttp::RequestErrorCode::ContentTooLarge &&
      oversized.error().scope == Zhttp::RequestErrorScope::Request &&
      oversized.error().responsePossible &&
      Zhttp::requestErrorStatus(oversized.error().code) == 413,
    "oversized H2 request classification mismatch");
  ZuCHECK(!oversized.beginHeaders() &&
      oversized.error().code == Zhttp::RequestErrorCode::ContentTooLarge,
    "first H2 request error was overwritten");

  Parsed malformed;
  ZuCHECK(!malformed.endHeaders(false) &&
      malformed.error().code == Zhttp::RequestErrorCode::Malformed &&
      malformed.error().scope == Zhttp::RequestErrorScope::Stream &&
      !malformed.error().responsePossible,
    "malformed H2 request classification mismatch");
}

void testConnect()
{
  ZuTestScope(testConnect);

  Parsed parser;
  parser.reset();
  ZuCHECK(parser.beginHeaders() &&
      parser.field(":method", "CONNECT") &&
      parser.field(":authority", "example.com:443") &&
      parser.endHeaders(true) &&
      parser.method == Zhttp::Method::CONNECT &&
      parser.completeCalls == 1,
    "ordinary CONNECT syntax");
}

using SensitiveHdrList = ZhttpHeaders(
  ("x-fixed", "public"), "x-mutable");
ZhttpHdrCatalogDerive(SensitiveHdrs, SensitiveHdrList);
ZhttpHdrCatalogImpl(SensitiveHdrs)

struct CountedPrint {
  unsigned *count;
  ZuBSpan value;
  template <typename S> void print(S &s) const { ++*count; s << value; }
  friend ZuPrintFn ZuPrintType(CountedPrint *);
};

struct SensitiveFields : public Zhttp::Builder {
  using HdrCatalog = SensitiveHdrs;
  mutable unsigned policies = 0;
  unsigned fixed = 0, named = 0, names = 0, values = 0;

  bool neverIndex(ZuBSpan name) const {
    ++policies;
    return name != "x-repeat";
  }
  template <typename Key, typename Value, typename L>
  void header(L &&l) { ++fixed; l(); }
  template <typename Key, typename L>
  void header(L &&l) { ++named; l(CountedPrint{&values, "value"}); }
  template <typename L>
  void header(L &&l) {
    l(CountedPrint{&names, "x-dynamic"}, CountedPrint{&values, "secret"});
    l("x-repeat", CountedPrint{&values, "one"});
    l("x-repeat", CountedPrint{&values, "two"});
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
};

void testSensitivity()
{
  ZuTestScope(testSensitivity);
  SensitiveFields builder;
  Zhttp::BuilderFields<SensitiveFields> adapter{
    &builder, &Zhttp::CatalogData<SensitiveHdrs>::configure()};
  CaptureStream stream;
  auto output = Zhttp::Native_::compressedFields<CaptureStream,
    ZuStringT<"Zhttp.H2MessageTest.Name">>(stream);
  adapter.fields(output);
  ZuCHECK(builder.fixed == 1 && builder.named == 2 &&
      builder.names == 1 && builder.values == 5 && builder.policies == 6,
    "field forms evaluate policy once and print runtime values once");
  ZuCHECK(stream.fields.length() == 6 &&
      stream.fields[0].never && stream.fields[1].never &&
      stream.fields[2].never && stream.fields[3].never &&
      !stream.fields[4].never && !stream.fields[5].never &&
      stream.fields[3].name == "x-dynamic" &&
      stream.fields[4].value == "one" && stream.fields[5].value == "two",
    "fixed, declared, mutable and repeated dynamic fields retain individual policy");
}

struct FinalProvider : public Zhttp::Builder {
  String name = "x-done", value = "owned";
  unsigned calls = 0, prints = 0;

  void headerBase(uint8_t *) = delete;
  void patch() = delete;
  template <typename Key> void headerOffset(uint64_t, unsigned) = delete;
  template <typename L> void header(L &&l) {
    ++calls;
    l(name, CountedPrint{&prints, value});
  }
};

void testFinalFields()
{
  ZuTestScope(testFinalFields);
  using namespace Zhttp;
  const auto &catalog = CatalogData<SensitiveHdrs>::configure();
  SensitiveFields builder;
  BuilderFields<SensitiveFields, false> adapter{&builder, &catalog};
  auto provider = adapter.provider();
  static constexpr ChannelOps ops{
    .appAllocator = [](const void *) {
      return ZhttpTest::Allocator<Zi::IOBufBuiltinAllocator<Zi::IOBufType::App>>::get();
    }};
  Channel channel{ops};
  Native_::FinalFields owned{channel};
  ZuCHECK(owned.render(1024, catalog, provider) &&
      builder.fixed == 1 && builder.named == 2 &&
      builder.names == 1 && builder.values == 5 && builder.policies == 6,
    "final fields render all forms and each printable and policy once");
  CaptureStream stream;
  auto output = Native_::compressedFields<CaptureStream,
    ZuStringT<"Zhttp.H2MessageTest.Final">>(stream);
  owned.fields(output);
  owned.fields(output);
  ZuCHECK(stream.fields.length() == 12 && builder.values == 5 &&
      stream.fields[3].name == "x-dynamic" &&
      stream.fields[3].value == "secret" && stream.fields[3].never &&
      stream.fields[4].value == "one" && !stream.fields[4].never &&
      stream.fields[5].value == "two",
    "owned fields replay without application callbacks or lost repetitions");

  FinalProvider dynamic;
  const auto &empty = CatalogData<DefltHdrCatalog>::configure();
  BuilderFields<FinalProvider, false> dynamicAdapter{&dynamic, &empty};
  auto dynamicProvider = dynamicAdapter.provider();
  ZuCHECK(owned.render(43, empty, dynamicProvider),
    "final fields admit exact name plus value plus per-field overhead limit");
  dynamic.name = "reused";
  dynamic.value = "changed";
  CaptureStream copied;
  auto copiedOutput = Native_::compressedFields<CaptureStream,
    ZuStringT<"Zhttp.H2MessageTest.Final">>(copied);
  owned.fields(copiedOutput);
  ZuCHECK(copied.fields.length() == 1 &&
      copied.fields[0].name == "x-done" &&
      copied.fields[0].value == "owned" && dynamic.prints == 1,
    "queued final fields own names and values after provider storage changes");
  dynamic.name = "x-done";
  dynamic.value = "owned";
  ZuCHECK(!owned.render(42, empty, dynamicProvider),
    "final fields reject header list overflow");
  dynamic.name = ":status";
  ZuCHECK(!owned.render(1024, empty, dynamicProvider),
    "final fields reject pseudo-fields");
  dynamic.name = ":unknown";
  ZuCHECK(!owned.render(1024, empty, dynamicProvider),
    "final fields reject unknown pseudo-fields");
  dynamic.name = "content-length";
  dynamic.value = "1";
  ZuCHECK(!owned.render(1024, empty, dynamicProvider),
    "final fields reject content-length");
  dynamic.name = "connection";
  dynamic.value = "close";
  ZuCHECK(!owned.render(1024, empty, dynamicProvider),
    "final fields reject forbidden connection fields");

  struct Unsupported : public ZmObject {
    BodyEmitRecord record;
  };
  ZmRef<Unsupported> unsupported = new Unsupported{};
  unsupported->record.bind(unsupported.ptr());
  BodyEmitter emit{&unsupported->record};
  unsigned calls = dynamic.calls;
  ZuCHECK(!emit.trailers(dynamic) && dynamic.calls == calls,
    "unsupported emitters reject trailers before provider callbacks");
}

void testBuilder()
{
  ZuTestScope(testBuilder);

  RequestBuild builder;
  CaptureStream request;
  builder.begin(request);
  builder.finish(request);
  ZuCHECK(request.beginCalls == 1 && request.endHeadersCalls == 1 &&
      request.endStream && request.flushCalls == 1 &&
      find(request.fields, ":method", "POST") &&
      find(request.fields, ":scheme", "https") &&
      find(request.fields, ":authority", "example.com") &&
      find(request.fields, ":path", "/submit?a=1") &&
      find(request.fields, "content-length", "3") &&
      find(request.fields, "x-test", "request") &&
      !find(request.fields, "x-trailer", "done"),
    "request builder emits one initial field section");

  RequestBuild customBuilder;
  customBuilder.customTarget = true;
  CaptureStream custom;
  ZuCHECK(customBuilder.begin(custom) &&
      find(custom.fields, ":path", "/printable?"),
    "custom printable target survives H2 Builder dispatch");

  CaptureStream response;
  ResponseBuild responseBuilder;
  responseBuilder.begin(response);
  ZuCHECK(find(response.fields, ":status", "201"),
    "response builder emits status");
  ZuCHECK(find(response.fields, "content-length", "3"),
    "response builder emits content length");
}

void testExtendedConnect()
{
  ZuTestScope(testExtendedConnect);

  ConnectBuild builder;
  CaptureStream supported;
  ZuCHECK(builder.begin(supported) &&
      find(supported.fields, ":method", "CONNECT") &&
      find(supported.fields, ":scheme", "https") &&
      find(supported.fields, ":authority", "example.com") &&
      find(supported.fields, ":path", "/chat?v=1") &&
      find(supported.fields, ":protocol", "opaque") &&
      !supported.beginEndStream && !supported.endStream,
    "Extended CONNECT is emitted for an advertised peer");

  CaptureStream unsupported;
  unsupported.extended = false;
  ZuCHECK(!builder.begin(unsupported) && !unsupported.beginCalls &&
      !unsupported.fields,
    "Extended CONNECT is rejected before emission without capability");

  Parsed request;
  request.reset();
  request.extendedConnect(true);
  ZuCHECK(request.beginHeaders() &&
      request.field(":method", "CONNECT") &&
      request.field(":scheme", "https") &&
      request.field(":authority", "example.com") &&
      request.field(":path", "/chat") &&
      request.field(":protocol", "opaque") &&
      request.endHeaders(false),
    "enabled Extended CONNECT request semantics");

  Parsed disabled;
  disabled.reset();
  ZuCHECK(disabled.beginHeaders() &&
      disabled.field(":method", "CONNECT") &&
      disabled.field(":scheme", "https") &&
      disabled.field(":authority", "example.com") &&
      disabled.field(":path", "/chat") &&
      disabled.field(":protocol", "opaque") &&
      !disabled.endHeaders(false),
    "disabled Extended CONNECT request is rejected");

  StreamResponse response;
  response.reset();
  ZuCHECK(response.beginHeaders() &&
      response.field(":status", "200") &&
      response.endHeaders(false) &&
      response.state() == Zhttp::H2::ParserState::Stream &&
      response.established == 1 && data(response, "a") &&
      data(response, "bc") && response.data_ == "abc" &&
      response.starts == 1 && response.noCopy &&
      data(response, {}, true) &&
      response.state() == Zhttp::H2::ParserState::RemoteClosed &&
      response.remoteEnds == 1 && !response.completions,
    "successful response transitions to an unbounded ordered stream");
  ZuCHECK(!response.cancel() && response.resets == 0 &&
      response.completions == 1 &&
      response.state() == Zhttp::H2::ParserState::Error,
    "post-Final stream cleanup does not duplicate a terminal event");

  StreamResponse partial;
  partial.reset();
  partial.partial = true;
  ZuCHECK(partial.beginHeaders() &&
      partial.field(":status", "200") &&
      partial.endHeaders(false) &&
      data(partial, "abc", true) &&
      partial.data_ == "a" &&
      partial.remoteEnds == 1 && !partial.resets &&
      !partial.completions &&
      partial.state() == Zhttp::H2::ParserState::RemoteClosed &&
      !partial.cancel() && !partial.resets &&
      partial.completions == 1,
    "unconsumed stream input is discarded after peer end");

  StreamResponse rejected;
  rejected.reset();
  ZuCHECK(rejected.beginHeaders() &&
      rejected.field(":status", "403") &&
      rejected.endHeaders(true) &&
      rejected.state() == Zhttp::H2::ParserState::Complete &&
      !rejected.established && rejected.completions == 1,
    "non-2xx response completes without entering stream mode");
}

void testMessageTrait()
{
  ZuTestScope(testMessageTrait);
  using Message = Zhttp::MessageTraits<Zhttp::H2TLS>;
  ZuCHECK(Message::ID == Zhttp::Version::H2 &&
      Message::Multiplexed && Message::OneMessagePerLink &&
      !Message::CloseDelimited,
    "H2 profile uses the common message trait contract");
}

} // namespace ZhttpH2MessageTest_

int main(int argc, char **argv)
{
  using namespace ZhttpH2MessageTest_;

  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testRequest);
  ZuTestCall(testReceiveLimits);
  ZuTestCall(testBodyRejection);
  ZuTestCall(testResponses);
  ZuTestCall(testRequestErrors);
  ZuTestCall(testConnect);
  ZuTestCall(testBuilder);
  ZuTestCall(testSensitivity);
  ZuTestCall(testFinalFields);
  ZuTestCall(testExtendedConnect);
  ZuTestCall(testMessageTrait);
}

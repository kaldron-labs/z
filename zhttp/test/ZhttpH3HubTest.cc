//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZhttpTestAllocator.hh"

#include "ZhttpHubFixture.hh"
#include "../src/ZhttpServerImpl.hh"
#include "../src/ZhttpClientImpl.hh"

#include "ZiTestResidue.hh"

namespace ZhttpH3HubTest_ {

ZuDerive(String, (ZtString<ZtStringHeapID<"ZhttpH3HubTest.String">>));

using ResponseHeaderList = ZhttpHeaders("content-length", "x-test");
ZhttpHdrCatalogDerive(ResponseHeaders, ResponseHeaderList);
ZhttpHdrCatalogImpl(ResponseHeaders)

template <typename Link>
void streamContract(Link &link)
{
  Zhttp::Stream stream{link};
  (void)stream.peerCap();
  (void)stream.localCap();
  stream.txStream([](auto &tx) {
    tx << ZuCSpan{"x"};
    tx.flush();
  });
  stream.end();
  stream.reset();
}

template void streamContract<
  ZhttpH1HubTest_::Client<Zhttp::H3QUIC>::Link>(
    ZhttpH1HubTest_::Client<Zhttp::H3QUIC>::Link &);
template void streamContract<
  ZhttpH1HubTest_::ServerLink<Zhttp::H3QUIC>>(
    ZhttpH1HubTest_::ServerLink<Zhttp::H3QUIC> &);

struct StreamState {
  ZmSemaphore		listening;
  ZmSemaphore		response;
  ZmSemaphore		cleanEnd;
  ZmSemaphore		reset;
  ZmSemaphore		malformed;
  ZmSemaphore		stopped;
  ZmSemaphore		goaway;
  ZmSemaphore		migrated;
  ZmSemaphore		movedBody;
  ZmAtomic<unsigned>	errors = 0;
  ZmAtomic<unsigned>	admissions = 0;
  ZmAtomic<unsigned>	cleanEnds = 0;
  ZmAtomic<unsigned>	malformedErrors = 0;
  ZmAtomic<unsigned>	releases = 0;
  uint16_t		port = 0;
  bool			large = false;
  bool			drain = false;
};

struct RequestBuilder :
  public Zhttp::Builder,
  public Zhttp::H3::Request<RequestBuilder> {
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
    l(Zhttp::Method::GET, [](auto &&emit) {
      emit([](auto &tx) { tx << '/'; });
    });
  }
  template <typename L>
  void host(L &&l) { l("127.0.0.1"); }
};

struct StreamRequestBuilder :
  public Zhttp::Builder,
  public Zhttp::H3::Request<StreamRequestBuilder> {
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
      emit([](auto &tx) { tx << "/stream"; });
    });
  }
  template <typename L>
  void host(L &&l) { l("127.0.0.1"); }
  template <typename L>
  void protocol(L &&l) { l("opaque"); }
};

struct ResponseBuilder :
  public Zhttp::Builder,
  public Zhttp::H3::Response<
    ResponseBuilder, true> {
  bool large = false;

  const Zhttp::CatalogView *fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();

  void fields(Zhttp::FieldOutput &out) {
    using B = ZuDecay<decltype(*this)>;
    Zhttp::BuilderFields<B> adapter{this, fieldCatalog};
    adapter.fields(out);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  bool streamResponse() const { return false; }

  using HdrCatalog = ResponseHeaders;
  using Base = Zhttp::H3::Response<ResponseBuilder, true>;
  using Base::body;
  unsigned status() const { return 200; }
  template <typename Key, typename L>
  void header(L &&l) const {
    if constexpr (Key{}() == "content-length") l(large ? "1024" : "4");
    if constexpr (Key{}() == "x-test") {
      if (!large) return;
      String value;
      for (unsigned i = 0; i < 1024; ++i) value << 'a';
      l(value);
    }
  }
  template <typename L> void header(L &&) const { }
};

struct StreamResponseBuilder :
  public Zhttp::Builder,
  public Zhttp::H3::Response<StreamResponseBuilder> {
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
  using Base = Zhttp::H3::Response<StreamResponseBuilder>;
  using Base::body;
  unsigned status() const { return 200; }
};

struct StreamClient;
struct StreamClientLink;
struct ClientParser;

struct ClientStream {
  ClientParser	*parser = nullptr;

  template <typename Stream, typename Rx>
  int process(Stream stream, Rx &rx);
};

struct ClientParser :
  public Zhttp::Parser,
  public Zhttp::H3::Parser<ClientParser, false> {
  using HdrCatalog = ResponseHeaders;
  using Dispatch = Zhttp::StreamDispatch<StreamClientLink, ClientStream>;

  String			body_;
  String			streamBody;
  Dispatch			dispatch;
  ClientStream			consumer;
  uint64_t			length = 0;
  const Zhttp::CatalogView	*fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();
  unsigned			status_ = 0;
  unsigned			metaLength = 0;
  unsigned			streamEstablished = 0;
  unsigned			streamStarts = 0;
  unsigned			streamEnds = 0;
  unsigned			streamResets = 0;
  Zhttp::H3::ParserState::T	complete_ = Zhttp::H3::ParserState::Initial;
  bool				streamExpected = false;
  bool				streamNoCopy = true;

  const Zhttp::CatalogView &catalog() const { return *fieldCatalog; }
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    int fixed = id < 0 ? -1 : fieldCatalog->valueMatch(id, value);
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  using Base = Zhttp::H3::Parser<ClientParser, false>;

  ClientParser() : consumer{this} { }

  template <typename Link> void bind(Link &link) {
    bodyAllocator(link.app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
    dispatch.init(link, consumer);
  }
  void final() {
    dispatch.disable_();
    dispatch.final_();
  }
  bool operation(Zhttp::Method::T, Zhttp::Target &) { return true; }
  void status(unsigned value) { status_ = value; }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t> value) {
    if constexpr (Key{}() == "x-test") {
      metaLength = value.length();
      for (auto c: value) if (c != 'a') metaLength = 0;
    }
  }
  bool bodyInfo(Zhttp::BodyType::T type, uint64_t length_) {
    if (type == Zhttp::BodyType::Fixed) length = length_;
    if (streamExpected && status_ >= 200 && status_ < 300 &&
	type != Zhttp::BodyType::None) {
      Base::stream();
      ++streamEstablished;
      ++streamStarts;
    }
    return true;
  }
  template <typename Rx>
  bool body(Rx &rx) {
    return Zhttp::bodyEach(
      rx, [this](ZuSpan<uint8_t> value) { body_ << value; });
  }
  template <typename Rx>
  void streamRx(Rx &rx) { dispatch.process(rx); }
  void streamPeerEnd() { ++streamEnds; dispatch.peerEnd(); }
  void streamError_() { ++streamResets; dispatch.error(); }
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
	    streamNoCopy &= span.data() == offered;
	    streamBody << span;
	  });
      if (n <= 0) break;
    }
  }
  void complete(Zhttp::H3::ParserState::T state) { complete_ = state; }
};

template <typename Stream, typename Rx>
int ClientStream::process(Stream, Rx &rx)
{
  parser->processStream(rx);
  return 1;
}

struct StreamClient :
  public Zhttp::ClientHub<StreamClient, Zhttp::H3QUIC> {
  using Link = StreamClientLink;

  StreamState	*state = nullptr;
  ZmContext	cxn[2];

  StreamClient(StreamState *state_) : state{state_} { }

  void connected(Link &link, Zhttp::ConnectedInfo info);
  template <typename Cxn>
  void nativeUp(unsigned, uint64_t, const ZmRef<Cxn> &native) {
    if (!state->drain) return;
    if (native->h3.state != Zhttp::H3::CxnState::Init || native->h3.control ||
	native->h3.qpackRxTable.insertCount())
      ++state->errors;
    if (!cxn[0].object<void>()) cxn[0] = native;
    else cxn[1] = native;
  }
  void quicCapacity(unsigned, uint64_t, bool saturated) {
    if (state->drain && saturated) state->goaway.post();
  }
  void disconnected(Link &link, bool);
  void connectFailed(Link &, bool) {
    ++state->errors;
    state->response.post();
  }
  int process(Link &link, Zquic::RxStream &rx);
};

struct StreamClientLink :
  public Zhttp::ClientLink<
    StreamClient, StreamClientLink, Zhttp::H3QUIC> {
  using Base = Zhttp::ClientLink<
    StreamClient, StreamClientLink, Zhttp::H3QUIC>;
  using Base::Base;

  struct Mode { enum { REST, Echo, Reset, Malformed, Hold }; };

  ClientParser	parser;
  unsigned	id = 0;
  int8_t	mode = Mode::REST;
  bool		sent = false;

  void migrationComplete() {
    Base::migrationComplete();
    if (mode == Mode::Hold) this->app()->state->migrated.post();
  }

  template <typename Stream, typename Rx>
  int process(Stream stream, Rx &rx) {
    return Zhttp::Link_::process(*this->app(), ZuMv(stream), rx, 0);
  }
  template <typename Stream> void peerEnd(Stream stream) {
    Zhttp::Link_::peerEnd(*this->app(), ZuMv(stream), 0);
  }
  template <typename Stream> void error(Stream stream) {
    Zhttp::Link_::error(*this->app(), ZuMv(stream), 0);
  }
};

void StreamClient::disconnected(Link &link, bool)
{
  link.parser.final();
  if (link.mode == StreamClientLink::Mode::Echo) {
    ++state->cleanEnds;
    state->cleanEnd.post();
  } else if (link.mode == StreamClientLink::Mode::Malformed) {
    state->malformed.post();
  }
}

void StreamClient::connected(
  StreamClientLink &link, Zhttp::ConnectedInfo info)
{
  if (info.httpVersion != Zhttp::Version::H3 ||
      info.transport != Zhttp::Transport::QUIC ||
      info.alpn != "h3") {
    ++state->errors;
    state->response.post();
    return;
  }
  link.parser.bind(link);
  if (link.mode == StreamClientLink::Mode::Malformed) {
    static constexpr uint8_t dataBeforeHeaders[] = {0, 0};
    this->txRun([link = &link] {
      auto tx = link->txStream_();
      tx << dataBeforeHeaders << Zi::finish();
      link->finish();
    });
    return;
  }
  if (link.mode == StreamClientLink::Mode::REST) {
    this->txRun([link = &link, state = state]() {
      RequestBuilder builder;
      auto tx = link->transmit_(builder);
      if (!builder.begin(tx) || !tx.flush(true)) {
	++state->errors;
	state->response.post();
	return;
      }
      link->finish();
    });
    return;
  }
  link.parser.streamExpected = true;
  link.parser.requestMethod(Zhttp::Method::CONNECT);
  this->txRun([link = &link, state = state]() {
    StreamRequestBuilder builder;
    auto tx = link->transmit_(builder);
    if (!builder.begin(tx)) {
      ++state->errors;
      state->response.post();
    }
  });
}

int StreamClient::process(
  StreamClientLink &link, Zquic::RxStream &rx)
{
  auto state_ = link.receive(link.parser, rx);
  switch (state_) {
    case Zhttp::H3::ParserState::Stream:
      if (link.mode == StreamClientLink::Mode::Hold) {
	if (!link.sent) {
	  link.sent = true;
	  state->response.post();
	} else if (link.parser.streamBody == "moved")
	  state->movedBody.post();
	return 0;
      }
      if (link.sent) return 0;
      link.sent = true;
      if (link.mode == StreamClientLink::Mode::Reset) {
	Zhttp::Stream{link}.reset();
	return 0;
      }
      Zhttp::Stream{link}.txStream([](auto &body) {
	body << ZuCSpan{"ping"};
	body.flush();
      });
      Zhttp::Stream{link}.end();
      return 0;
    case Zhttp::H3::ParserState::RemoteClosed:
      if (link.mode != StreamClientLink::Mode::Echo ||
	  link.parser.streamEstablished != 1 ||
	  link.parser.streamStarts != 1 ||
	  link.parser.streamBody != "ping" ||
	  !link.parser.streamNoCopy ||
	  link.parser.streamEnds != 1 ||
	  link.parser.streamResets)
	++state->errors;
      state->response.post();
      return 0;
    case Zhttp::H3::ParserState::Complete:
      if (link.mode != StreamClientLink::Mode::REST ||
	  link.parser.status_ != 200 ||
	  link.parser.metaLength != (state->large ? 1024U : 0U) ||
	  link.parser.length != (state->large ? 1024U : 4U) ||
	  link.parser.body_.length() != link.parser.length)
	++state->errors;
      for (unsigned i = 0, n = link.parser.body_.length(); i < n; ++i)
	if (link.parser.body_[i] != ZuCSpan{"pong"}[i % 4])
	  ++state->errors;
      state->response.post();
      link.disconnect();
      return 0;
    case Zhttp::H3::ParserState::Error:
      ++state->errors;
      state->response.post();
      return -1;
    default:
      return 0;
  }
}

struct StreamServer;
struct StreamServerLink;
struct ServerParser;

struct ServerStream {
  ServerParser	*parser = nullptr;

  template <typename Stream, typename Rx>
  int process(Stream stream, Rx &rx);
};

struct ServerParser :
  public Zhttp::Parser,
  public Zhttp::H3::Parser<ServerParser, true> {
  using HdrCatalog = Zhttp::DefltHdrCatalog;
  using Dispatch = Zhttp::StreamDispatch<StreamServerLink, ServerStream>;

  String			path;
  String			protocol_;
  String			streamBody;
  Dispatch			dispatch;
  ServerStream			consumer;
  const Zhttp::CatalogView	*fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();
  unsigned			streamEstablished = 0;
  unsigned			streamStarts = 0;
  unsigned			streamResets = 0;
  Zhttp::Method::T		method = -1;
  Zhttp::H3::ParserState::T	complete_ = Zhttp::H3::ParserState::Initial;
  bool				remoteEnded = false;

  const Zhttp::CatalogView &catalog() const { return *fieldCatalog; }
  void header(Zhttp::FieldSection::T section, int id,
      ZuBSpan name, ZuSpan<uint8_t> value) {
    int fixed = id < 0 ? -1 : fieldCatalog->valueMatch(id, value);
    Zhttp::parserHeader(*this, section, id, fixed, name, value);
  }

  using Base = Zhttp::H3::Parser<ServerParser, true>;

  ServerParser() : consumer{this} { }

  template <typename Link> void bind(Link &link) {
    bodyAllocator(link.app()->mx()->template findAllocator<Zhttp::BodyRx::MetaBufAlloc>());
    dispatch.init(link, consumer);
  }
  void final() {
    dispatch.disable_();
    dispatch.final_();
  }
  bool operation(
    Zhttp::Method::T method_, Zhttp::Target &target) {
    method = method_;
    path = target.path;
    protocol_ = target.protocol;
    if (protocol_) {
      Base::stream();
      ++streamEstablished;
      ++streamStarts;
    }
    return true;
  }
  bool bodyInfo(Zhttp::BodyType::T, uint64_t) { return true; }
  void status(unsigned) { }
  template <typename Key>
  void header(Zhttp::FieldSection::T, ZuSpan<uint8_t>) { }
  template <typename Rx>
  bool body(Rx &rx) { return Zhttp::bodyDrain(rx); }
  template <typename Rx>
  void streamRx(Rx &rx) { dispatch.process(rx); }
  void streamPeerEnd() { remoteEnded = true; dispatch.peerEnd(); }
  void streamError_() { ++streamResets; dispatch.error(); }
  template <typename Rx>
  void processStream(Rx &rx) {
    while (rx) {
      int64_t n = rx.consume(
	[](ZuSpan<uint8_t> span) -> int64_t { return span.length(); },
	[this](ZuSpan<uint8_t> value) { streamBody << value; });
      if (n <= 0) break;
    }
  }
  void complete(Zhttp::H3::ParserState::T state) { complete_ = state; }
};

template <typename Stream, typename Rx>
int ServerStream::process(Stream, Rx &rx)
{
  parser->processStream(rx);
  return 1;
}

struct StreamServerSession {
  ServerParser parser;

  bool	responseSent = false;

  template <typename Link>
  void connected(Link &link) {
    parser.bind(link);
    parser.extendedConnect(Zhttp::Stream{link}.localCap());
  }
  template <typename Link>
  void disconnected(Link &, bool) { parser.final(); }
  template <typename Link>
  int process(Link &link, Zquic::RxStream &rx) {
    auto state = link.receive(parser, rx);
    switch (state) {
      case Zhttp::H3::ParserState::Stream:
      case Zhttp::H3::ParserState::RemoteClosed:
	if (!responseSent) {
	  responseSent = true;
	  using Control = decltype(link.h3Native()->h3.control);
	  auto control = link.app()->state->drain ? link.h3Native()->h3.control : Control{};
	  link.app()->txRun([link = &link, control = ZuMv(control)]() mutable {
	    StreamResponseBuilder builder;
	    auto tx = link->transmit_(builder);
	    builder.begin(tx);
	    if (!control) return;
	    Zhttp::H3::HdrBytes frame;
	    Zhttp::H3::putVar(frame, 0x07); // GOAWAY
	    Zhttp::H3::putVar(frame, 1);
	    Zhttp::H3::putVar(frame, 4); // keep request stream 0
	    auto controlTx = control->txStream_();
	    controlTx << ZuBSpan{frame};
	    if (!controlTx.flush()) ++link->app()->state->errors;
	  });
	}
	if (parser.streamBody) {
	  Zhttp::Stream{link}.txStream([this](auto &body) {
	    body << parser.streamBody;
	    body.flush();
	  });
	  parser.streamBody.null();
	}
	if (parser.remoteEnded) Zhttp::Stream{link}.end();
	return 0;
      case Zhttp::H3::ParserState::Cancelled:
	if (parser.streamResets == 1)
	  link.app()->state->reset.post();
	else
	  ++link.app()->state->errors;
	return 0;
      case Zhttp::H3::ParserState::Complete: {
	if (parser.method != Zhttp::Method::GET || parser.path != "/")
	  ++link.app()->state->errors;
	link.app()->txRun([link = &link]() {
	  ResponseBuilder builder;
	  builder.large = link->app()->state->large;
	  auto tx = link->transmit_(builder);
	  builder.begin(tx);
	  if (builder.large) {
	    // Deliberately bypass the local DATA writer's frame splitting:
	    // one peer frame must cross several native QUIC credit windows.
	    Zhttp::H3::HdrBytes header;
	    Zhttp::H3::putVar(header, 0x00);
	    Zhttp::H3::putVar(header, 1024);
	    tx << ZuBSpan{header};
	    for (unsigned i = 0; i < 256; ++i) tx << ZuCSpan{"pong"};
	    if (!tx.flush(true)) ++link->app()->state->errors;
	  } else {
	    auto body = builder.body(tx);
	    body << ZuCSpan{"pong"};
	    if (!body.flush(true)) ++link->app()->state->errors;
	  }
	  link->finish();
	});
	return 0;
      }
      case Zhttp::H3::ParserState::Error:
	link.app()->state->malformedErrors = 1;
	return -1;
      default:
	return 0;
    }
  }
};

struct StreamServer :
  public Zhttp::ProtocolServer<
    StreamServer, Zhttp::H3QUIC, StreamServerLink> {
  using Link = StreamServerLink;

  StreamState	*state = nullptr;

  StreamServer(StreamState *state_) : state{state_} { }

  ZiIP localIP() const { return ZiIP{"127.0.0.1"}; }
  unsigned localPort() const { return state->port; }
  void listening() { state->listening.post(); }
  void listenFailed(bool) {
    ++state->errors;
    state->listening.post();
  }
  bool admit(const Zhttp::ConnectedInfo &) {
    ++state->admissions;
    return true;
  }
  void release() { ++state->releases; }
  void disconnected(Link &, bool) { }
};

struct StreamServerLink :
  public Zhttp::ServerLink<
    StreamServer, StreamServerLink, Zhttp::H3QUIC,
    StreamServerSession> {
  using Base = Zhttp::ServerLink<
    StreamServer, StreamServerLink, Zhttp::H3QUIC,
    StreamServerSession>;
  using Base::Base;

  template <typename Stream, typename Rx>
  int process(Stream stream, Rx &rx) {
    return Zhttp::Link_::process(this->rxState(), ZuMv(stream), rx, 0);
  }
  template <typename Stream> void peerEnd(Stream stream) {
    Zhttp::Link_::peerEnd(this->rxState(), ZuMv(stream), 0);
  }
  template <typename Stream> void error(Stream stream) {
    Zhttp::Link_::error(this->rxState(), ZuMv(stream), 0);
  }
};

void runStream(const Zhttp::Test::TempDir &temp, bool large = false)
{
  ZuTestScope(runStream);

  StreamState state;
  state.large = large;
  state.port = ZhttpH1HubTest_::testPort();
  ZuCHECK(state.port, "H3 stream port allocation failed");
  if (!state.port) return;

  ZiMultiplex mx{ZhttpH1HubTest_::mxParams()};
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");

  Zhttp::HubConfig hub{&mx, "3", "4"};
  auto serverConfig = Zhttp::QUICConfig{}
    .certPath(temp.certPath.cspan()).keyPath(temp.keyPath.cspan())
    .maxStreamsDuplex(2)
    .extendedConnect(true);
  auto clientConfig = Zhttp::QUICConfig{}
    .caPath(temp.certPath.cspan()).extendedConnect(true);
  if (large) clientConfig.maxStreamData(128);
  StreamServer server{&state};
  StreamClient client{&state};
  bool initialized =
    server.init(hub, serverConfig) && client.init(hub, clientConfig);
  ZuCHECK(initialized, "H3 stream hubs initialized");
  if (!initialized) {
    client.final();
    server.final();
    mx.stop();
    return;
  }
  ZuCHECK(mx.start(), "H3 stream multiplexer start failed");
  if (!mx.running()) return;
  bool started = server.start() && client.start();
  ZuCHECK(started, "H3 stream hubs started");
  bool listening = state.listening.timedwait(Zm::now(10)) == 0;
  ZuCHECK(listening, "H3 stream server listening");

  ZmRef<StreamClientLink> stream = new StreamClientLink{&client};
  ZmRef<StreamClientLink> rest = new StreamClientLink{&client};
  ZmRef<StreamClientLink> queued = new StreamClientLink{&client};
  stream->mode = StreamClientLink::Mode::Echo;
  if (listening) {
    stream->connect("127.0.0.1", state.port);
    rest->connect("127.0.0.1", state.port);
    queued->connect("127.0.0.1", state.port);
  }
  bool first =
    state.response.timedwait(Zm::now(10)) == 0 &&
    state.response.timedwait(Zm::now(10)) == 0 &&
    state.response.timedwait(Zm::now(10)) == 0;
  bool cleanEnd = state.cleanEnd.timedwait(Zm::now(10)) == 0;
  ZuCHECK(first && cleanEnd && state.cleanEnds == 1 &&
      !state.errors && state.admissions == 1,
    "H3 stream-credit queue preserves one shared QUIC session");

  ZmRef<StreamClientLink> reset = new StreamClientLink{&client};
  reset->mode = StreamClientLink::Mode::Reset;
  if (first) reset->connect("127.0.0.1", state.port);
  bool resetSeen = state.reset.timedwait(Zm::now(10)) == 0;
  ZuCHECK(resetSeen && !state.errors && state.admissions == 1,
    "H3 stream reset preserved its shared QUIC session");
  reset->disconnect();

  ZmRef<StreamClientLink> malformed = new StreamClientLink{&client};
  malformed->mode = StreamClientLink::Mode::Malformed;
  if (resetSeen) malformed->connect("127.0.0.1", state.port);
  bool malformedSeen = state.malformed.timedwait(Zm::now(10)) == 0;
  ZuCHECK(malformedSeen && state.malformedErrors == 1 && !state.errors &&
      state.admissions == 1,
    "malformed H3 request reset only its stream (seen=", malformedSeen,
    ", parserErrors=", state.malformedErrors.load_(),
    ", errors=", state.errors.load_(),
    ", admissions=", state.admissions.load_(), ')');

  ZmRef<StreamClientLink> after = new StreamClientLink{&client};
  if (malformedSeen) after->connect("127.0.0.1", state.port);
  bool survived = state.response.timedwait(Zm::now(10)) == 0;
  ZuCHECK(survived && !state.errors && state.admissions == 1,
    "H3 request succeeded after stream reset on shared session");

  client.stop([&state](bool ok) {
    if (!ok) ++state.errors;
    state.stopped.post();
  });
  server.stop([&state](bool ok) {
    if (!ok || state.releases != 1) ++state.errors;
    state.stopped.post();
  });
  bool stopped =
    state.stopped.timedwait(Zm::now(10)) == 0 &&
    state.stopped.timedwait(Zm::now(10)) == 0;
  ZuCHECK(stopped && !state.errors && state.releases == 1,
    "H3 stream hubs drained before stop completion");

  stream = nullptr;
  rest = nullptr;
  queued = nullptr;
  reset = nullptr;
  after = nullptr;
  client.final();
  server.final();
  mx.stop();
}

void runGoaway(const Zhttp::Test::TempDir &temp)
{
  ZuTestScope(runGoaway);

  StreamState state;
  state.drain = true;
  state.port = ZhttpH1HubTest_::testPort();
  ZuCHECK(state.port, "H3 GOAWAY port allocation failed");
  if (!state.port) return;

  ZiMultiplex mx{ZhttpH1HubTest_::mxParams()};
  ZuCHECK(Zhttp::BodyRx::registerAllocator(&mx), "HTTP body allocator registration failed");
  Zhttp::HubConfig hub{&mx, "3", "4"};
  auto serverConfig = Zhttp::QUICConfig{}
    .certPath(temp.certPath.cspan()).keyPath(temp.keyPath.cspan())
    .maxStreamsDuplex(2).extendedConnect(true).migration(Zhttp::Migration::Active);
  auto clientConfig = Zhttp::QUICConfig{}
    .caPath(temp.certPath.cspan()).extendedConnect(true).migration(Zhttp::Migration::Active);
  StreamServer server{&state};
  StreamClient client{&state};
  bool initialized = server.init(hub, serverConfig) && client.init(hub, clientConfig);
  ZuCHECK(initialized, "H3 GOAWAY hubs initialized");
  if (!initialized) { client.final(); server.final(); return; }
  bool started = mx.start() && server.start() && client.start();
  ZuCHECK(started, "H3 GOAWAY hubs started");

  ZmRef<StreamClientLink> oldRequest = new StreamClientLink{&client};
  ZmRef<StreamClientLink> newRequest = new StreamClientLink{&client};
  oldRequest->mode = StreamClientLink::Mode::Hold;
  bool listening = started && state.listening.timedwait(Zm::now(10)) == 0;
  if (listening) oldRequest->connect("127.0.0.1", state.port);
  bool held = listening && state.response.timedwait(Zm::now(10)) == 0 &&
    state.goaway.timedwait(Zm::now(10)) == 0;
  ZuCHECK(held && state.admissions == 1, "first H3 request stayed active after GOAWAY");
  if (held) newRequest->connect("127.0.0.1", state.port);
  bool successor = held && state.response.timedwait(Zm::now(10)) == 0;
  bool distinct = successor && ZmBlock<bool>{}([&client](auto wake) {
    client.rxRun([&client, wake = ZuMv(wake)]() mutable {
      using Cxn = Zhttp::H3_::CliCxn<StreamClient, StreamClientLink>;
      auto old = client.cxn[0].object<Cxn>();
      auto next = client.cxn[1].object<Cxn>();
      wake(old && next && old != next && old->draining && !old->closed() &&
	old->streams.length() == 1 && old->h3.control && next->h3.control &&
	old->h3.control->cxn() == old && next->h3.control->cxn() == next &&
	old->h3.control != next->h3.control && !next->draining);
    });
  });
  ZuCHECK(successor && distinct && state.admissions == 2 && !state.errors,
    "successor opened fresh H3 control state while the original request was live");

  uint16_t oldPort = distinct ? ZmBlock<uint16_t>{}([&client](auto wake) {
    client.rxRun([&client, wake = ZuMv(wake)]() mutable {
      using Cxn = Zhttp::H3_::CliCxn<StreamClient, StreamClientLink>;
      auto old = client.cxn[0].object<Cxn>();
      uint16_t port = old->local().port();
      wake(old->migrate(ZiSockAddr{ZiIP{"127.0.0.1"}, 0}) ? port : 0);
    });
  }) : 0;
  bool migrated = oldPort && state.migrated.timedwait(Zm::now(10)) == 0;
  bool moved = migrated && ZmBlock<bool>{}([&client, oldRequest, oldPort](auto wake) {
    client.rxRun([&client, oldRequest, oldPort, wake = ZuMv(wake)]() mutable {
      using Cxn = Zhttp::H3_::CliCxn<StreamClient, StreamClientLink>;
      auto old = client.cxn[0].object<Cxn>();
      bool moved = old->local().port() != oldPort && oldRequest->native() == old &&
	oldRequest->active() && oldRequest->channelStreamID() == 0;
      if (moved) Zhttp::Stream{*oldRequest}.txStream([](auto &body) {
	body << ZuCSpan{"moved"};
	body.flush();
      });
      wake(moved);
    });
  });
  ZuCHECK(moved && state.movedBody.timedwait(Zm::now(10)) == 0,
    "active request migration (requested=", bool(oldPort), ", completed=", migrated,
    ", moved=", moved, ")");

  bool clientStopped = client.stop();
  bool serverStopped = server.stop();
  ZuCHECK(clientStopped && serverStopped && state.releases == 2 && !state.errors,
    "hub stop drained both the selected and the draining H3 generation");
  oldRequest = newRequest = nullptr;
  client.cxn[0] = client.cxn[1] = {};
  client.final();
  server.final();
  mx.stop();
}

void detachedResponse()
{
  ZuTestScopeRT(detachedResponse);
  using Client = ZhttpH1HubTest_::Client<Zhttp::H3QUIC>;
  using Stream = Zhttp::H3_::ClientStream<Client, Client::Link>;
  using Alloc = Zi::IOBufBuiltinAllocator<
    Zi::IOBufType::App, ZiRxQueue::Node, 128, ZiIOBuf_DefltAlign,
    ZuStringT<"Zhttp.Test.DetachedRx">, 256>;
  ZmRef<Stream> stream = new Stream{nullptr, 40};
  Zquic::RxStream rx;
  // A deadline can detach HTTP before the peer's final response arrives.
  // Neither an empty delivery nor retained late bytes are a QUIC error.
  ZuCheckRT(!stream->appLink);
  ZuCheckRT(stream->process(rx) == 0);
  ZmRef<ZiRxQueue::Node> buffer = ZhttpTest::Allocator<Alloc>::get()->allocBuf();
  buffer->length = 115;
  rx.push(buffer);
  ZuCheckRT(rx.count_() == 1 && buffer->refCount() == 2);
  ZuCheckRT(stream->process(rx) == 0);
  ZuCheckRT(!rx && buffer->refCount() == 1);
}

} // namespace ZhttpH3HubTest_

int main(int argc, char **argv)
{
  using namespace ZhttpH1HubTest_;

  parse(argc, argv);
  ZiTestResidue::init("ZhttpH3HubTest");
  ZiLog::init("ZhttpH3HubTest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();

  TempDir temp;
  ZuTestMain();
  ZuTestCall(ZhttpH3HubTest_::detachedResponse);
  ZuCHECK(temp.init(), "temporary certificate creation failed");
  if (temp.certPath && temp.keyPath) {
    ZuTestCall(run<Zhttp::H3QUIC>, temp, 1U, 2U);
    ZuTestCall(run<Zhttp::H3QUIC>, temp, 1U, 2U);
    ZuTestCall(run<Zhttp::H3QUIC>, temp, 1U, 2U, true);
    ZuTestCall(runServerStop<Zhttp::H3QUIC>, temp);
    ZuTestCall(ZhttpH3HubTest_::runStream, temp);
    ZuTestCall(ZhttpH3HubTest_::runStream, temp, true);
    ZuTestCall(ZhttpH3HubTest_::runGoaway, temp);
  }

  ZiLog::stop();
  return 0;
}

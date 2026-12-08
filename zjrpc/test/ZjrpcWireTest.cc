//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZiMultiplex.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZhttpSSE.hh>
#include <zof/ZjrpcHTTP.hh>
#include <zof/ZjrpcStdio.hh>
#include <zof/ZjrpcWS.hh>

static Zi::IOBufAllocator *sampleAppAllocator()
{
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::App> allocator;
  return &allocator;
}

struct SampleHub {
  auto appAllocator() const { return sampleAppAllocator(); }
};
static constexpr SampleHub sampleHub;
static Zi::IOBufAllocator *sampleNodeAllocator()
{
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiRxQueue::Node> allocator;
  return &allocator;
}


using namespace ZuTestUtil;

struct ErrorMessage {
  template <typename S>
  void write(S &out) const {
    Zjrpc::saveError(out, Zjrpc::ID{int64_t{1}}, -1, "message");
  }
};

struct Message {
  template <typename S>
  void write(S &out) const {
    Zjrpc::saveRequest(out, Zjrpc::ID{int64_t{7}}, "echo", Zjrpc::EmptyObject{});
  }
};

struct BodyOut {
  ZtString<> data;
  bool flushOK = true;
  bool failure = false;

  bool appendBuf(ZmRef<ZiIOBuf> buf) {
    data << buf->cspan();
    return !failure;
  }

  template <typename V>
  BodyOut &operator <<(V &&v) { data << ZuFwd<V>(v); return *this; }
  bool failed() const { return failure; }
  bool flush() { if (!flushOK) failure = true; return !failure; }
  uint64_t produced() const { return data.length(); }
};

struct Rx : public ZiRxStream<ZiRxQueue> {
  template <typename Span> Rx(Span bytes) {
    static Zi::IOBufBuiltinAllocator<
      Zi::IOBufType::App, ZiRxQueue::Node, ZiIOBuf_DefltSize, ZiIOBuf_DefltAlign,
      ZuStringT<"Zjrpc.Test.Rx">, ZiIOBuf_DefltVHMaxSize> storage;
    auto *allocator = &storage;
    ZmRef<ZiRxQueue::Node> buf = allocator->allocBuf();
    buf->append(bytes);
    push(ZuMv(buf));
  }
};

using AppHeaders = ZhttpHeaders("x-peer");
using PeerHeader = ZuStringT<"x-peer">;
struct ReqParser : public Zjrpc::HTTPRequestParser<ReqParser, AppHeaders> {
  Zjrpc::Limits bound;
  ZmRef<ZiIOBuf> received;
  Zjrpc::HTTPHeaders<AppHeaders> headers;
  unsigned corrupt = 0;

  ZuCSpan endpoint() const { return "/rpc"; }
  const Zjrpc::Limits &limits() const { return bound; }
  template <typename Link> void corruptHTTP(Link *) { ++corrupt; }
  template <typename Link>
  void receiveHTTP(Link *, ZmRef<ZiIOBuf> body, Zjrpc::HTTPHeaders<AppHeaders> app) {
    received = ZuMv(body);
    headers = ZuMv(app);
  }
};

static void sseTest()
{
  ZuTestScope(sse);
  Zhttp::SSEDecoder decoder{128, 128};
  decoder.bind(&sampleHub);
  unsigned events = 0;
  ZtString<> data, id;
  int64_t retry = -1;
  auto event = [&events, &data, &id, &retry](const Zhttp::SSEEvent &event) {
    ++events;
    data.length_(0);
    data << event.data();
    id.length_(0);
    id << event.id;
    retry = event.retry;
  };
  ZuCheck(decoder.feed("id: 7\ndata: {\"json", event));
  ZuCheck(decoder.feed("rpc\":\"2.0\"}\nretry: 250\n\n", event));
  ZuCheck(events == 1);
  ZuCheck(id == "7");
  ZuCheck(data == "{\"jsonrpc\":\"2.0\"}");
  ZuCheck(retry == 250);
  ZuCheck(decoder.feed("data: {}\n\ndata: {\"id\":2}\n\n", event));
  ZuCheck(events == 3);

  Zhttp::SSEDecoder bounded{8, 128};
  bounded.bind(&sampleHub);
  ZuCheck(bounded.feed("data: {}\n\n", event));
  ZuCheck(events == 4);
  ZuCheck(!bounded.feed("data: {}x\n\n", event));
  ZuCheck(bounded.state() == Zhttp::SSEDecoder::Closed && events == 4);
  bounded.reset(8, 128);
  ZuCheck(bounded.feed("data: ", event));
  ZuCheck(!bounded.feed("{}x\n\n", event));
  ZuCheck(bounded.state() == Zhttp::SSEDecoder::Closed && events == 4);

  ZtString<> out;
  Zhttp::saveSSE(out, "9", 1000, "{\"result\":{}}");
  ZuCheck(out ==
    "id: 9\nretry: 1000\ndata: {\"result\":{}}\n\n");
  out.length_(0);
  ZuCheck(Zhttp::saveSSE(out, "9", 1000, "first\nsecond"));
  ZuCheck(out == "id: 9\nretry: 1000\ndata: first\ndata: second\n\n");
  Zhttp::SSEDecoder round{128, 128};
  round.bind(&sampleHub);
  ZtString<> roundData;
  ZuCheck(round.feed(out, [&roundData](const Zhttp::SSEEvent &event) {
    roundData = event.data();
  }));
  ZuCheck(roundData == "first\nsecond");
  out.length_(0);
  ZuCheck(Zhttp::saveSSE(out, {}, -1, "\nsecond"));
  round.reset(128, 128);
  ZuCheck(round.feed(out, [&roundData](const Zhttp::SSEEvent &event) {
    roundData = event.data();
  }));
  ZuCheck(roundData == "\nsecond");
  out.length_(0);
  ZuCheck(!Zhttp::saveSSE(out, "bad\nid", -1, "data"));
  ZuCheck(!out);
}

static void sseLifetimeTest()
{
  ZuTestScope(sseLifetime);
  Zhttp::SSEDecoder decoder{128, 128};
  decoder.bind(&sampleHub);
  ZmRef<ZiIOBuf> first, next;
  auto event = [&first, &next](Zhttp::SSEEvent event) {
    if (!first) first = ZuMv(event.body);
    else next = ZuMv(event.body);
  };
  ZuCheck(decoder.feed("data: {\"jsonrpc\":\"2.0\",\"id\":1,", event));
  ZuCheck(decoder.feed("\"result\":\"retained\"}\n\n", event));
  ZuCheck(bool(first), (return));
  auto parsed = Zjrpc::parse(first->span(), first->length);
  ZuCheck(parsed.envelope.kind == Zjrpc::MessageKind::Result);
  ZuCheck(decoder.feed("data: {}\n\n", event));
  ZuCheck(next && next != first && ZuCSpan{*next} == "{}");
  auto result = Zjrpc::raw(parsed.envelope.result());
  ZuCheck(result && result->data<ZfJSON::AnyNode::String>() == "retained");
}

static void stdioTest()
{
  ZuTestScope(stdio);
  Zjrpc::StdioFramer framer{sampleAppAllocator(), 64};
  unsigned frames = 0;
  ZtString<> last;
  auto frame = [&frames, &last](ZmRef<ZiIOBuf> buf) {
    ++frames;
    last = ZuCSpan{*buf};
  };
  ZuCheck(framer.feed("{\"id\":1", frame));
  ZuCheck(framer.feed("}\r\n{}\n", frame));
  ZuCheck(frames == 2);
  ZuCheck(last == "{}");
  ZuCheck(framer.eof());

  Zjrpc::StdioFramer bounded{sampleAppAllocator(), 4};
  ZuCheck(!bounded.feed("12345", frame));
  ZuCheck(bounded.state() == Zjrpc::StdioFramer::Closed);

  auto out = Zjrpc::stdioFrame(sampleAppAllocator(), ZuCSpan{"{}"});
  ZuCheck(out->length == 3);
  ZuCheck(ZuCSpan{*out} == "{}\n");

  auto boundedOut = Zjrpc::stdioFrame(
    sampleAppAllocator(), ErrorMessage{}, 16);
  ZuCheck(!boundedOut);

  Zjrpc::BufOutput failedOut{*out, 64};
  ZuBSpan bytes{"x"};
  ZuCheck(!out->append(bytes.data(), UINT_MAX));
  ZuCheck(failedOut.failed() && !failedOut);
  failedOut << "ignored";
  ZuCheck(ZuCSpan{*out} == "{}\n");
}

struct BatchModel {
  template <typename S> void write(S &out) const {
    out << '[';
    Message{}.write(out);
    out << ']';
  }
};

struct FinalOut {
  ZmRef<ZiIOBuf> allocated;
  ZmRef<ZiIOBuf> sent;
  bool failure = false;
  unsigned allocs = 0;

  unsigned headRoom() const { return 19; }
  unsigned tailRoom() const { return 23; }
  ZmRef<ZiIOBuf> allocBuf(unsigned head) {
    allocated = sampleAppAllocator()->allocBuf();
    allocated->skip += head;
    ++allocs;
    return allocated;
  }
  FinalOut &operator <<(ZmRef<ZiIOBuf> buf) { sent = ZuMv(buf); return *this; }
  template <typename P> FinalOut &operator <<(const P &) { failure = true; return *this; }
  bool failed() const { return failure; }
  bool flush() { return !failure; }
};

static void finalBatchTest()
{
  ZuTestScope(finalBatch);
  FinalOut lower;
  Zjrpc::Output out{lower, 1024};
  Zjrpc::BatchWire batch{{}, BatchModel{}, 1024};
  batch.write(out);
  ZuCheck(!out.failed());
  ZuCheck(lower.allocs == 1 && lower.sent == lower.allocated);
  ZuCheck(lower.sent->skip == lower.headRoom());
  ZuCheck(lower.sent->avail() >= lower.tailRoom());
  ZuCheck(lower.sent->cspan() ==
    "[{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"echo\",\"params\":{}}]");
  ZuCheck(out.produced() == lower.sent->length);
}

static void finalSSETest()
{
  ZuTestScope(finalSSE);
  FinalOut lower;
  Zjrpc::HTTPSSEBuilder builder;
  ZuCheck(builder.emit(Message{}));
  ZuCheck(!lower.allocs);
  Zhttp::WriteOutcome::T outcome = Zhttp::WriteOutcome::Abort;
  builder.body([&lower, &outcome](auto write) {
    outcome = write(lower);
    return outcome;
  });
  ZuCheck(outcome == Zhttp::WriteOutcome::End && !lower.failed());
  ZuCheck(lower.allocs == 1 && lower.sent == lower.allocated);
  ZuCheck(lower.sent->skip == lower.headRoom());
  ZuCheck(lower.sent->avail() >= lower.tailRoom());
  ZuCheck(lower.sent->cspan().length() > 10);
  ZuCheck(ZuCSpan{lower.sent->cspan()}.trunc(6) == "id: 1\n");
}

static void retainedInputTest()
{
  ZuTestScope(retainedInput);
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::Rx, ZiRxQueue::Node,
    ZiIOBuf_DefltSize, ZiIOBuf_DefltAlign, ZuStringT<"Zjrpc.Wire.Rx">> storage;
  auto *allocator = &storage;
  ZmRef<ZiRxQueue::Node> source = allocator->allocBuf();
  *source << "padprefix{\"x\":1}tail";
  source->advance(9);
  source->length = 7;
  auto ptr = source->ZiIOBuf::data();
  auto owner = source.ptr();
  ZiRxStream<ZiRxQueue> rx;
  rx.push(ZuMv(source));
  Zjrpc::Input input;
  struct Hub {
    auto appAllocator() const { return sampleAppAllocator(); }
    auto nodeAllocator() const { return sampleNodeAllocator(); }
  } hub;
  input.bind(&hub);
  ZuCheck(input.begin(7, 64) && input.body(rx) && !rx);
  auto body = input.take();
  ZuCheck(body.ptr() == owner && body->data() == ptr && body->allocator() == allocator);
  ZuCheck(body->cspan() == "{\"x\":1}");
  rx.clean();
  ZuCheck(body->cspan() == "{\"x\":1}");

  ZiRxStream<ZiRxQueue> fragments;
  ZmRef<ZiRxQueue::Node> first = allocator->allocBuf();
  ZmRef<ZiRxQueue::Node> last = allocator->allocBuf();
  *first << "{\"x\":";
  *last << "1}";
  auto original = first.ptr();
  fragments.push(ZuMv(first));
  fragments.push(ZuMv(last));
  ZuCheck(input.begin(7, 64));
  ZuCheck(input.body(fragments));
  ZuCheck(input.buffer().ptr() != original && !fragments);
  body = input.take();
  ZuCheck(body->allocator()->type == Zi::IOBufType::App &&
    body->cspan() == "{\"x\":1}" && !fragments);
}

static void httpInputTest()
{
  ZuTestScope(httpInput);
  const Zhttp::ChannelOps ops{
    .appAllocator = [](const void *) { return sampleAppAllocator(); },
    .nodeAllocator = [](const void *) { return sampleNodeAllocator(); }};
  Zhttp::Channel channel{ops};
  ReqParser parser;
  Zhttp::Target target;
  char path[] = "/rpc";
  target.path = ZuSpan<char>{path, sizeof(path) - 1};
  ZuCheck(parser.operation(Zhttp::Method::POST, target));
  ZuCheck(!parser.operation(Zhttp::Method::GET, target));
  char peer[] = "peer-7";
  parser.header<PeerHeader>(Zhttp::FieldSection::Final,
    ZuSpan<char>{peer, sizeof(peer) - 1});
  parser.bound.maxJSONBytes = 7;
  ZuCheck(parser.bodyInfo(&channel, Zhttp::BodyType::Fixed, 7));
  char first[] = "{\"x\":";
  char last[] = "1}";
  Rx rx1{ZuSpan<char>{first, sizeof(first) - 1}};
  Rx rx2{ZuSpan<char>{last, sizeof(last) - 1}};
  ZuCheck(parser.body(rx1));
  ZuCheck(parser.body(rx2));
  parser.complete(static_cast<void *>(nullptr), true);
  ZuCheck(parser.received && ZuCSpan{*parser.received} == "{\"x\":1}");
  auto header = parser.headers.get<PeerHeader>();
  ZuCheck(header.count == 1 && header.value == "peer-7");
  parser.reset();
  ZuCheck(!parser.bodyInfo(&channel, Zhttp::BodyType::Fixed, 8));
  parser.complete(static_cast<void *>(nullptr), false);
  ZuCheck(parser.corrupt == 1);
  parser.reset();
  ZuCheck(parser.bodyInfo(&channel, Zhttp::BodyType::Streamed, 0));
  Rx over1{ZuSpan<char>{first, sizeof(first) - 1}};
  Rx over2{ZuSpan<char>{first, sizeof(first) - 1}};
  ZuCheck(parser.body(over1));
  ZuCheck(!parser.body(over2));
  parser.complete(static_cast<void *>(nullptr), true);
  ZuCheck(parser.corrupt == 2);
}

static void httpOutputTest()
{
  ZuTestScope(httpOutput);
  Zjrpc::HTTPRequestBuilder<Message> request;
  request.endpoint = "/rpc";
  request.sequence = 17;
  ZtString<> path;
  int method = -1;
  request.operation([&path, &method](auto op, auto emit) {
    method = op;
    emit([&path](auto write) { write(path); });
  });
  ZuCheck(method == Zhttp::Method::POST && path == "/rpc");
  ZuCheck(request.key() == 17);
  BodyOut out;
  int outcome = -1;
  request.body([&out, &outcome](auto write) { outcome = write(out); });
  ZuCheck(outcome == Zhttp::WriteOutcome::End);
  ZuCheck(out.data == "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"echo\",\"params\":{}}");
  request.maxBodyBytes = 8;
  BodyOut bounded;
  request.body([&bounded, &outcome](auto write) { outcome = write(bounded); });
  ZuCheck(outcome == Zhttp::WriteOutcome::Abort);
  ZuCheck(bounded.data.length() <= request.maxBodyBytes);

  Zjrpc::HTTPFixedBuilder<ErrorMessage> response;
  ZuCheck(response.status() == 200);
  BodyOut failed;
  failed.flushOK = false;
  response.body([&failed, &outcome](auto write) { outcome = write(failed); });
  ZuCheck(failed.failed() && outcome == Zhttp::WriteOutcome::Abort);
}

static void sseOutputTest()
{
  ZuTestScope(sseOutput);
  Zjrpc::HTTPSSEBuilder builder;
  ZuCheck(builder.status() == 200);
  ZuCheck(builder.emit(Message{}, false));
  ZuCheck(builder.emit(ErrorMessage{}));
  ZuCheck(!builder.emit(Message{}));
  BodyOut out;
  unsigned messages = 0;
  builder.body([&builder, &out, &messages](auto write) {
    ++messages;
    auto outcome = write(out);
    if (outcome == Zhttp::WriteOutcome::End) builder.close();
    return true;
  });
  ZuCheck(messages == 2);
  Zhttp::SSEDecoder decoder{1024, 1024};
  decoder.bind(&sampleHub);
  unsigned events = 0;
  ZuCheck(decoder.feed(out.data, [&events](const auto &) { ++events; }));
  ZuCheck(events == 2);
  Zjrpc::Limits limits;
  limits.maxQueue = 1;
  Zjrpc::HTTPSSEBuilder bounded{limits};
  ZuCheck(bounded.emit(Message{}, false));
  ZuCheck(!bounded.emit(ErrorMessage{}));
  bounded.close();
}

struct WSFixture : public Zjrpc::WSIO<WSFixture> {
  struct Link : public ZmHeap<Link>, public ZmObject {
  friend inline ZuStringT<"Zjrpc.Test.WS"> ZmHeapID(Link *);

    WSFixture *owner;
    Zjrpc::WSRx rx;
    unsigned closeCode = 0;
    Link(WSFixture *owner_) : owner{owner_} { }
    WSFixture *app() { return owner; }
    Link &state() { return *this; }
    Link &channel() { return *this; }
    void close(unsigned code) { closeCode = code; }
  };

  Zjrpc::Limits bound;
  ZmRef<ZiIOBuf> received;
  unsigned pongs = 0;
  const Zjrpc::Limits &limits() const { return bound; }
  Zi::IOBufAllocator *frameAllocator() const { return sampleNodeAllocator(); }
  bool wsAccept() const { return true; }
  WSFixture *impl() { return this; }
  template <typename L> void txRun(L &&l) { l(); }
  template <typename L> void rxRun(L &&l) { l(); }
  void wsFrame_(Link &, ZmRef<ZiIOBuf> body) { received = ZuMv(body); }
  void pong(Link &, ZuBSpan payload) { if (payload == ZuBSpan{"p"}) ++pongs; }
};

static void wsInputTest()
{
  ZuTestScope(wsInput);
  WSFixture fixture;
  ZmRef<WSFixture::Link> link = new WSFixture::Link{&fixture};
  link->rx.open(*link);
  ZuCheck(fixture.messageStart(*link, Zws::Opcode::Text) > 0);
  char first[] = "{\"jsonrpc\":\"2.0\",\"id\":7,";
  char last[] = "\"result\":{}}";
  Rx rx1{ZuSpan<char>{first, sizeof(first) - 1}};
  Rx rx2{ZuSpan<char>{last, sizeof(last) - 1}};
  ZuCheck(fixture.process(*link, rx1) > 0);
  // Zws owns frame/control decoding; its callbacks must preserve RPC assembly.
  fixture.Zjrpc::WSIO<WSFixture>::pong(*link, "p");
  ZuCheck(fixture.pongs == 1 && !fixture.received);
  ZuCheck(fixture.process(*link, rx2) > 0);
  ZuCheck(!fixture.received);
  ZuCheck(fixture.messageEnd(*link) > 0);
  ZuCheck(bool(fixture.received), (return));
  auto parsed = Zjrpc::parse(fixture.received->span(), fixture.received->length);
  ZuCheck(parsed && parsed.envelope.kind == Zjrpc::MessageKind::Result &&
    parsed.envelope.id() == Zjrpc::ID{int64_t{7}});
  ZuCheck(!link->closeCode);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(sseTest);
  ZuTestCall(sseLifetimeTest);
  ZuTestCall(stdioTest);
  ZuTestCall(httpInputTest);
  ZuTestCall(retainedInputTest);
  ZuTestCall(finalBatchTest);
  ZuTestCall(finalSSETest);
  ZuTestCall(httpOutputTest);
  ZuTestCall(sseOutputTest);
  ZuTestCall(wsInputTest);
  return 0;
}

ZjrpcHTTPCatalogImpl()

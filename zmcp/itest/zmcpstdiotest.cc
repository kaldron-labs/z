//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/ZuDerive.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZuObject.hh>
#include <zof/ZuRef.hh>

#include <zof/ZmSingleton.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZtArray.hh>

#include <zof/ZiFile.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiPlatform.hh>

#include <zof/Zmcp.hh>
#include <zof/ZmcpClient.hh>
#include <zof/ZmcpServer.hh>

#include "zmcpitestbatch.hh"

static Zi::IOBufAllocator *sampleAppAllocator()
{
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::App> allocator;
  return &allocator;
}

using namespace ZuTestUtil;

static void testFramer()
{
  ZuTestScope(testFramer);

  Zjrpc::StdioFramer framer{sampleAppAllocator(), 12};
  ZtString<> first;
  ZtString<> second;
  unsigned frames = 0;
  auto receive = [&first, &second, &frames](ZmRef<ZiIOBuf> frame) {
    (++frames == 1 ? first : second) << frame->cspan();
  };
  ZuCheck(framer.feed("{\"one\":", receive));
  ZuCheck(!frames);
  ZuCheck(framer.feed("1}\n{\"two\":2}\n", receive));
  ZuCheck(frames == 2);
  ZuCheck(first == "{\"one\":1}");
  ZuCheck(second == "{\"two\":2}");
  ZuCheck(framer.eof());

  Zjrpc::StdioFramer incomplete{sampleAppAllocator(), 12};
  ZuCheck(incomplete.feed("{\"one\":1}", receive));
  ZuCheck(!incomplete.eof());

  Zjrpc::StdioFramer bounded{sampleAppAllocator(), 4};
  ZuCheck(!bounded.feed("12345", receive));
  ZuCheck(bounded.state() == Zjrpc::StdioFramer::Closed);
}

struct Pipe {
  Zi::Handle read = Zi::nullHandle();
  Zi::Handle write = Zi::nullHandle();

  ~Pipe() {
    if (!Zi::nullHandle(read)) {
      ZiFile file;
      (void)file.init(read, ZiFile::ReadOnly | ZiFile::GC);
    }
    if (!Zi::nullHandle(write)) {
      ZiFile file;
      (void)file.init(write, ZiFile::WriteOnly | ZiFile::GC);
    }
  }
  bool open() {
#ifndef _WIN32
    int handles[2];
    if (::pipe(handles)) return false;
    read = handles[0];
    write = handles[1];
#else
    if (!CreatePipe(&read, &write, nullptr, 0)) return false;
#endif
    return true;
  }
};

struct Harness {
  ZmSemaphore received;
  ZmSemaphore stopped;
  ZtString<> first;
  ZtString<> second;
  unsigned frames = 0;
  unsigned closed = 0;
  unsigned failed = 0;

  bool stdioFrame(ZmRef<ZiIOBuf> frame) {
    if (!frames) first << frame->cspan();
    else second << frame->cspan();
    ++frames;
    received.post();
    return true;
  }

  void stdioClosed() {
    ++closed;
    stopped.post();
  }

  void stdioFailed() {
    ++failed;
    stopped.post();
  }
};

struct EchoReq { int value = 0; };
struct EchoResult { int value = 0; };
ZfStruct(, (EchoReq, JSON),
  (value, (Ctor<0>, Required),		Int32));
ZfStruct(, (EchoResult, JSON),
  (value, (Ctor<0>, Required),		Int32));
struct EchoOK : public Zmcp::Response {
  using Body = EchoResult;
};
struct Echo : public Zmcp::Request {
  using Object = EchoReq;
  using OperationID = ZuStringT<"echoValue">;
  using ToolID = ZuStringT<"echo">;
  using Responses = ZuTypeList<EchoOK>;
};
using EchoCatalog = ZuTypeList<Echo>;

struct PeerContext : public ZmHeap<PeerContext>, public ZuObject {
friend inline ZuStringT<"ZmcpTest.PeerContext"> ZmHeapID(PeerContext *);
};

struct StreamContext : public ZmHeap<StreamContext>, public ZuObject {
friend inline ZuStringT<"ZmcpTest.StreamContext"> ZmHeapID(StreamContext *);

  unsigned id;

  StreamContext(unsigned id_) : id{id_} { }
};

struct ServerApp {
  unsigned calls = 0;
  unsigned cancellations = 0;
  bool cancelOK = true;
  unsigned peerOpens = 0;
  unsigned peerCloses = 0;
  unsigned streamOpens = 0;
  unsigned streamCloses = 0;
  unsigned contextCalls = 0;
  bool async = false;
  ZmFn<bool()> complete;
  ZmSemaphore cancelled_;

  ZuRef<PeerContext> open(Zmcp::SessionTag, bool stdio, ZuCSpan id) {
    if (stdio && !id) ++peerOpens;
    return new PeerContext{};
  }
  ZuRef<StreamContext> open(
      Zmcp::StreamTag, const Zmcp::Context &context) {
    if (context.session<PeerContext>()) ++streamOpens;
    return new StreamContext{streamOpens};
  }
  void close(Zmcp::SessionTag, PeerContext *) { ++peerCloses; }
  void close(Zmcp::StreamTag, StreamContext *) { ++streamCloses; }

  template <typename Completion>
  void tool(
      Echo *, const EchoReq &request, const auto &,
      const Zmcp::Context &context, Completion completion) {
    if (context.session<PeerContext>() && context.stream<StreamContext>())
      ++contextCalls;
    ++calls;
    if (async) {
      complete = [completion = ZuMv(completion), request]() mutable {
	return completion->complete(Zjrpc::Reply<EchoOK>{EchoResult{request.value}});
      };
      return;
    }
    completion->complete(Zjrpc::Reply<EchoOK>{EchoResult{request.value}});
  }

  template <typename Req, typename Completion>
  void cancelled(Req *, Completion *token, ZuCSpan) {
    cancelOK &= token->cancelled() && !token->live();
    ++cancellations;
    cancelled_.post();
  }

  bool origin(ZuCSpan) const { return true; }
  void listening(int, unsigned) { }
  void listenFailed(int, bool) { }
  void connected(int) { }
  void disconnected(int) { }
};

struct ClientApp {
  ZmSemaphore ready_;
  ZmSemaphore closed_;
  ZmSemaphore progressed_;
  ZmSemaphore logged_;
  ZmSemaphore cancelled_;
  Zjrpc::ID token;
  Zjrpc::ID cancelledID;
  ZtString<> message;
  ZtString<> level;
  ZtString<> logger;
  ZtString<> data;
  double value = 0;
  double total = 0;
  int era = Zmcp::Era::Unknown;
  unsigned closes = 0;
  unsigned failures = 0;
  bool cancelOK = false;

  void ready(int era_) {
    era = era_;
    ready_.post();
  }
  void closed() {
    ++closes;
    closed_.post();
  }
  void failed() {
    ++failures;
    closed_.post();
  }
  void progress(
      const Zjrpc::ID &token_, double value_, double total_, ZuCSpan message_) {
    token = token_;
    value = value_;
    total = total_;
    message = message_;
    progressed_.post();
  }
  void logging(
      ZuCSpan level_, const ZfJSON::AnyNode *data_, ZuCSpan logger_) {
    level = level_;
    logger = logger_;
    if (data_ && data_->template has<ZfJSON::AnyNode::String>())
      data = data_->template data<ZfJSON::AnyNode::String>();
    logged_.post();
  }
  void cancelled(const Zjrpc::ID &id_, bool ok) {
    cancelledID = id_;
    cancelOK = ok;
    cancelled_.post();
  }
};

struct ClientCall : public ZmHeap<ClientCall>, public ZmObject {
friend inline ZuStringT<"ZmcpTest.ClientCall"> ZmHeapID(ClientCall *);

  ZmSemaphore done;
  ZmSemaphore started_;
  Zjrpc::ID id;
  int value = 0;
  unsigned controls = 0;
  unsigned failures = 0;

  void started(const Zjrpc::ID &id_) {
    id = id_;
    started_.post();
  }
  void process() {
    ++controls;
    done.post();
  }
  template <typename Reply>
  void process(const Reply &reply) {
    value = reply.body.value;
    done.post();
  }
  void failed(const Zjrpc::Error &) {
    ++failures;
    done.post();
  }
  void failed() {
    ++failures;
    done.post();
  }
};

static ZiMxParams mxParams()
{
  return ZiMxParams{}.scheduler([](auto &sched) {
    sched.nThreads(5)
      .thread(1, [](auto &thread) { thread.isolated(true).name("netRx"); })
      .thread(2, [](auto &thread) { thread.isolated(true).name("netTx"); })
      .thread(3, [](auto &thread) { thread.isolated(true).name("owner"); })
      .thread(4, [](auto &thread) { thread.isolated(true).name("stdioRx"); })
      .thread(5, [](auto &thread) { thread.isolated(true).name("stdioTx"); });
  }).rxThread(1).txThread(2);
}

static void testPipe()
{
  ZuTestScope(testPipe);

  Pipe input;
  Pipe output;
  ZuCHECK(input.open() && output.open(), "pipe creation failed");

  ZiFile inputWrite;
  ZiFile outputRead;
  ZuCHECK(inputWrite.init(input.write, ZiFile::WriteOnly | ZiFile::GC) == Zi::OK,
    "input writer initialization failed");
  input.write = Zi::nullHandle(); // transferred to inputWrite
  ZuCHECK(outputRead.init(output.read, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    "output reader initialization failed");
  output.read = Zi::nullHandle(); // transferred to outputRead

  ZiMultiplex mx{mxParams()};
  ZuCHECK(Zjrpc::registerStdioAllocators(&mx), "stdio allocator registration failed");
  ZuCHECK(mx.start(), "multiplexer start failed");

  Harness harness;
  Zjrpc::Limits limits;
  limits.workBatch = 1;
  auto config = Zjrpc::StdioConfig{}
    .limits(limits)
    .rxThread("stdioRx")
    .txThread("stdioTx")
    .input(input.read)
    .output(output.write);
  Zjrpc::IOLink<Harness> io{
    &harness, &mx, mx.sid("owner"), ZuMv(config)};

  ZmSemaphore started;
  bool startOK = false;
  mx.run([&io, &startOK, &started]() {
    startOK = io.start_();
    started.post();
  }, mx.sid("owner"));
  started.wait();
  ZuCheck(startOK);

  ZuCSpan request{"{\"one\":1}\n{\"two\":2}\r\n"};
  ZuCHECK(inputWrite.write(request.data(), request.length()) == Zi::OK,
    "stdin write failed: ", inputWrite.error());
  harness.received.wait();
  harness.received.wait();
  ZuCheck(harness.frames == 2);
  ZuCheck(harness.first == "{\"one\":1}");
  ZuCheck(harness.second == "{\"two\":2}");

  enum { WakeCycles = 32 };
  bool writesOK = true;
  for (unsigned i = 0; i < WakeCycles; ++i) {
    ZtString<> frame;
    frame << "{\"cycle\":" << i << "}\n";
    writesOK &= inputWrite.write(frame.data(), frame.length()) == Zi::OK;
    harness.received.wait();
  }
  ZuCheck(writesOK);
  ZuCheck(harness.frames == WakeCycles + 2);

  ZmSemaphore sent;
  bool sendOK = false;
  mx.run([&io, &sendOK, &sent]() {
    sendOK = io.send_(ZuCSpan{"{\"result\":3}"});
    sent.post();
  }, mx.sid("owner"));
  sent.wait();
  ZuCheck(sendOK);

  ZtArray<char> response;
  response.length(13, false);
  int length = outputRead.read(response.data(), response.length());
  ZuCHECK(length == 13, "stdout read failed: ", outputRead.error());
  ZuCSpan response_{response.data(), unsigned(length)};
  ZuCheck(response_ == "{\"result\":3}\n");

  enum { TerminalFrames = 32 };
  ZtString<> expected;
  bool terminalOK = true;
  ZmSemaphore terminalSent;
  mx.run([&io, &expected, &terminalOK, &terminalSent]() {
    for (unsigned i = 0; i < TerminalFrames; ++i) {
      ZtString<> frame;
      frame << "{\"terminal\":" << i << '}';
      expected << frame << '\n';
      terminalOK &= io.send_(ZuCSpan{frame});
    }
    terminalSent.post();
  }, mx.sid("owner"));
  terminalSent.wait();
  ZuCheck(terminalOK);
  inputWrite.close();
  harness.stopped.wait();
  ZuCheck(harness.closed == 1);
  ZuCheck(harness.failed == 0);
  response.length(expected.length(), false);
  length = outputRead.read(response.data(), response.length());
  ZuCHECK(length == int(expected.length()),
    "terminal stdout read failed: ", outputRead.error());
  response_ = ZuCSpan{response.data(), unsigned(length)};
  ZuCheck(response_ == expected);

  outputRead.close();
  ZuCheck(mx.stop());
}

static void testFailure()
{
  ZuTestScope(testFailure);

  Pipe input;
  Pipe output;
  ZuCHECK(input.open() && output.open(), "pipe creation failed");

  ZiFile inputWrite;
  ZiFile outputRead;
  ZuCHECK(inputWrite.init(input.write, ZiFile::WriteOnly | ZiFile::GC) == Zi::OK,
    "input writer initialization failed");
  input.write = Zi::nullHandle(); // transferred to inputWrite
  ZuCHECK(outputRead.init(output.read, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    "output reader initialization failed");
  output.read = Zi::nullHandle(); // transferred to outputRead

  ZiMultiplex mx{mxParams()};
  ZuCHECK(Zjrpc::registerStdioAllocators(&mx), "stdio allocator registration failed");
  ZuCHECK(mx.start(), "multiplexer start failed");

  enum { TestFrameBytes = 128U << 10 };
  Zjrpc::Limits limits;
  limits.maxLineBytes = TestFrameBytes;
  limits.maxQueue = 1;
  limits.maxQueueBytes = TestFrameBytes;
  auto config = Zjrpc::StdioConfig{}
    .limits(limits)
    .rxThread("stdioRx")
    .txThread("stdioTx")
    .input(input.read)
    .output(output.write);
  Harness harness;
  Zjrpc::IOLink<Harness> io{
    &harness, &mx, mx.sid("owner"), ZuMv(config)};

  ZmSemaphore started;
  bool startOK = false;
  mx.run([&io, &startOK, &started]() {
    startOK = io.start_();
    started.post();
  }, mx.sid("owner"));
  started.wait();
  ZuCheck(startOK);

  ZmRef<ZiIOBuf> first = mx.findAllocator<Zjrpc::StdioBufAlloc>()->allocBuf();
  ZmRef<ZiIOBuf> second = mx.findAllocator<Zjrpc::StdioBufAlloc>()->allocBuf();
  first->alloc(TestFrameBytes);
  second->alloc(TestFrameBytes);
  memset(first->data(), 'x', TestFrameBytes);
  memset(second->data(), 'y', TestFrameBytes);
  first->length = second->length = TestFrameBytes;
  first->end()[-1] = second->end()[-1] = '\n';

  outputRead.close();
  ZmSemaphore sent;
  bool firstOK = false;
  bool secondOK = true;
  mx.run([&io, &firstOK, &secondOK, &first, &second, &sent]() mutable {
    firstOK = io.send_(ZuMv(first));
    secondOK = io.send_(ZuMv(second));
    sent.post();
  }, mx.sid("owner"));
  sent.wait();
  ZuCheck(firstOK && !secondOK);
  harness.stopped.wait();
  ZuCheck(harness.failed == 1 && !harness.closed);
  inputWrite.close();
  ZuCheck(mx.stop());
}

static ZtString<> readLine(ZiFile &file)
{
  ZtString<> line;
  for (;;) {
    char buf[ZiIOBuf_DefltSize];
    int length = file.read(buf, sizeof(buf), false);
    if (length <= 0) return {};
    line << ZuCSpan{buf, unsigned(length)};
    if (line && line.end()[-1] == '\n') {
      line.length_(line.length() - 1);
      return line;
    }
  }
}

static void testServer()
{
  ZuTestScopeRT(testServer);

  Pipe input;
  Pipe output;
  ZuCheckRT(input.open() && output.open(), log_("pipe creation failed"));

  ZiFile inputWrite;
  ZiFile outputRead;
  ZuCheckRT(inputWrite.init(input.write, ZiFile::WriteOnly | ZiFile::GC) == Zi::OK,
    log_("input writer initialization failed"));
  input.write = Zi::nullHandle(); // transferred to inputWrite
  ZuCheckRT(outputRead.init(output.read, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    log_("output reader initialization failed"));
  output.read = Zi::nullHandle(); // transferred to outputRead

  ZiMultiplex mx{mxParams()};
  ZuCHECK(Zjrpc::registerStdioAllocators(&mx), "stdio allocator registration failed");
  ZuCheckRT(mx.start(), log_("multiplexer start failed"));

  ServerApp app;
  Zmcp::IOServer<ServerApp, EchoCatalog> server;
  auto config = Zjrpc::StdioConfig{}
    .rxThread("stdioRx")
    .txThread("stdioTx")
    .input(input.read)
    .output(output.write);
  ZuCheckRT(server.init(&mx, ZuMv(config), &app));
  ZuCheckRT(server.start());

  ZuCSpan discover{
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\","
    "\"params\":{}}\n"};
  ZuCheckRT(inputWrite.write(discover.data(), discover.length()) == Zi::OK,
    log_("discover write failed: ", inputWrite.error()));
  auto response = readLine(outputRead);
  ZuCheckRT(response.find("\"id\":1") >= 0);
  ZuCheckRT(response.find("\"supportedVersions\"") >= 0);

  ZuCSpan call{
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":7}}}\n"};
  ZuCheckRT(inputWrite.write(call.data(), call.length()) == Zi::OK,
    log_("tool write failed: ", inputWrite.error()));
  response = readLine(outputRead);
  ZuCheckRT(response.find("\"id\":2") >= 0);
  ZuCheckRT(response.find("\"value\":7") >= 0);
  ZuCheckRT(app.calls == 1);

  app.async = true;
  ZuCSpan asyncCall{
    "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\","
    "\"params\":{\"name\":\"echo\",\"arguments\":{\"value\":8}}}\n"};
  ZuCheckRT(inputWrite.write(asyncCall.data(), asyncCall.length()) == Zi::OK,
    log_("async tool write failed: ", inputWrite.error()));
  ZuCSpan cancel{
    "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\","
    "\"params\":{\"requestId\":3,\"reason\":\"superseded\"}}\n"};
  ZuCheckRT(inputWrite.write(cancel.data(), cancel.length()) == Zi::OK,
    log_("cancellation write failed: ", inputWrite.error()));
  app.cancelled_.wait();
  ZuCheckRT(app.cancelOK);
  ZuCheckRT(app.cancellations == 1 && app.cancelOK);
  ZuCheckRT(!app.complete());
  ZuCSpan ping{
    "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"ping\"}\n"};
  ZuCheckRT(inputWrite.write(ping.data(), ping.length()) == Zi::OK,
    log_("ping write failed: ", inputWrite.error()));
  response = readLine(outputRead);
  ZuCheckRT(response.find("\"id\":4") >= 0);
  ZuCheckRT(response.find("\"id\":3") < 0);

  ZuCheckRT(server.stop());
  bool restarted = server.start();
  ZuCheckRT(restarted);
  if (restarted) {
    ZuCheckRT(server.start());
    // Reusing a prior request ID must not hit the previous run's history.
    ZuCheckRT(inputWrite.write(ping.data(), ping.length()) == Zi::OK,
      log_("restart ping write failed: ", inputWrite.error()));
    response = readLine(outputRead);
    ZuCheckRT(response.find("\"id\":4") >= 0);
  }
  ZuCheckRT(server.stop());
  ZuCheckRT(server.stop());
  inputWrite.close();
  ZuCheckRT(app.peerOpens == 2);
  ZuCheckRT(app.peerCloses == 2);
  ZuCheckRT(app.streamOpens >= 4);
  ZuCheckRT(app.streamCloses == app.streamOpens);
  ZuCheckRT(app.contextCalls == 2);
  outputRead.close();
  server.final();
  ZuCheckRT(mx.stop());
}

static void testClient()
{
  ZuTestScopeRT(testClient);

  Pipe requests;
  Pipe responses;
  ZuCheckRT(requests.open() && responses.open(), log_("pipe creation failed"));

  ZiFile requestRead;
  ZiFile responseWrite;
  ZuCheckRT(requestRead.init(
      requests.read, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    log_("request reader initialization failed"));
  requests.read = Zi::nullHandle(); // transferred to requestRead
  ZuCheckRT(responseWrite.init(
      responses.write, ZiFile::WriteOnly | ZiFile::GC) == Zi::OK,
    log_("response writer initialization failed"));
  responses.write = Zi::nullHandle(); // transferred to responseWrite

  ZiMultiplex mx{mxParams()};
  ZuCHECK(Zjrpc::registerStdioAllocators(&mx), "stdio allocator registration failed");
  ZuCheckRT(mx.start(), log_("multiplexer start failed"));

  ClientApp app;
  Zmcp::IOClient<ClientApp, EchoCatalog> client;
  auto config = Zjrpc::StdioConfig{}
    .rxThread("stdioRx")
    .txThread("stdioTx")
    .input(responses.read)
    .output(requests.write);
  Zjrpc::Limits limits;
  limits.workBatch = 1;
  config.limits(limits);
  ZuCheckRT(client.init(&mx, ZuMv(config), &app));
  ZuCheckRT(client.start());

  auto request = readLine(requestRead);
  ZuCheckRT(request.find("\"method\":\"server/discover\"") >= 0);
  ZuCSpan discover{
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{"
    "\"supportedVersions\":[\"2026-07-28\"]}}\n"};
  ZuCheckRT(responseWrite.write(discover.data(), discover.length()) == Zi::OK,
    log_("discovery response write failed: ", responseWrite.error()));
  app.ready_.wait();
  ZuCheckRT(app.era == Zmcp::Era::Modern);

  ZmRef<ClientCall> ping = new ClientCall{};
  ZuCheckRT(client.ping(ping));
  request = readLine(requestRead);
  ZuCheckRT(request.find("\"id\":2") >= 0);
  ZuCheckRT(request.find("\"method\":\"ping\"") >= 0);
  ZuCSpan pong{
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}\n"};
  ZuCheckRT(responseWrite.write(pong.data(), pong.length()) == Zi::OK,
    log_("ping response write failed: ", responseWrite.error()));
  ping->done.wait();
  ZuCheckRT(ping->controls == 1 && !ping->failures);

  ZmRef<ClientCall> setLevel = new ClientCall{};
  ZuCheckRT(client.setLevel("debug", setLevel));
  setLevel->done.wait();
  ZuCheckRT(!setLevel->controls && setLevel->failures == 1);

  ZmRef<ClientCall> call = new ClientCall{};
  ZuCheckRT(client.template call<Echo>(EchoReq{11}, call));
  request = readLine(requestRead);
  ZuCheckRT(request.find("\"method\":\"tools/call\"") >= 0);
  ZuCheckRT(request.find("\"value\":11") >= 0);
  ZuCSpan result{
    "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"content\":[],"
    "\"structuredContent\":{\"code\":200,\"data\":{\"value\":11}},"
    "\"isError\":false}}\n"};
  ZuCheckRT(responseWrite.write(result.data(), result.length()) == Zi::OK,
    log_("tool response write failed: ", responseWrite.error()));
  call->done.wait();
  ZuCheckRT(call->value == 11);
  ZuCheckRT(!call->failures);

  Zmcp::Batch<EchoCatalog> batch;
  ZuCheckRT(batch.request<Echo>(int64_t{1001}, EchoReq{21}));
  ZuCheckRT(batch.request<Echo>(int64_t{1002}, EchoReq{22}));
  ZmRef<ZmcpITest::BatchCall> aggregate = new ZmcpITest::BatchCall{};
  ZuCheckRT(client.callBatch(ZuMv(batch), aggregate));
  request = readLine(requestRead);
  auto batchRequest = Zjrpc::parse(request.span(), request.length());
  ZuCheckRT(batchRequest.batch());
  ZuCSpan batchResponse{
    "[{\"jsonrpc\":\"2.0\",\"id\":1002,\"result\":{}},"
    "{\"jsonrpc\":\"2.0\",\"id\":1001,\"result\":{}}]\n"};
  ZuCheckRT(responseWrite.write(batchResponse.data(), batchResponse.length()) == Zi::OK,
    log_("batch response write failed: ", responseWrite.error()));
  aggregate->done.wait();
  ZuCheckRT(aggregate->completions == 1 && !aggregate->failures);
  ZuCheckRT(aggregate->ids(1001, 1002));

  ZmRef<ClientCall> reported = new ClientCall{};
  ZuCheckRT(client.callProgressLog<Echo>(
    EchoReq{12}, Zjrpc::IDString{"progress-12"},
    Zmcp::LogLevel::Info, reported));
  request = readLine(requestRead);
  ZuCheckRT(request.find("\"id\":4") >= 0);
  ZuCheckRT(request.find("\"progressToken\":\"progress-12\"") >= 0);
  ZuCheckRT(request.find(
    "\"io.modelcontextprotocol/logLevel\":\"info\"") >= 0);
  ZuCSpan progress{
    "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\","
    "\"params\":{\"progressToken\":\"progress-12\","
    "\"progress\":0.5,\"total\":1,\"message\":\"half\"}}\n"};
  ZuCSpan logging{
    "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/message\","
    "\"params\":{\"level\":\"info\",\"logger\":\"echo\","
    "\"data\":\"working\"}}\n"};
  ZuCSpan reportedResult{
    "{\"jsonrpc\":\"2.0\",\"id\":4,\"result\":{\"content\":[],"
    "\"structuredContent\":{\"code\":200,\"data\":{\"value\":12}},"
    "\"isError\":false}}\n"};
  ZuCheckRT(responseWrite.write(progress.data(), progress.length()) == Zi::OK,
    log_("progress write failed: ", responseWrite.error()));
  ZuCheckRT(responseWrite.write(logging.data(), logging.length()) == Zi::OK,
    log_("logging write failed: ", responseWrite.error()));
  ZuCheckRT(responseWrite.write(
      reportedResult.data(), reportedResult.length()) == Zi::OK,
    log_("reported response write failed: ", responseWrite.error()));
  app.progressed_.wait();
  app.logged_.wait();
  reported->done.wait();
  ZuCheckRT(app.token.is<Zjrpc::IDString>() &&
    app.token.p<Zjrpc::IDString>() == Zjrpc::IDString{"progress-12"} &&
    app.value == .5 && app.total == 1 && app.message == "half");
  ZuCheckRT(app.level == "info" && app.logger == "echo" &&
    app.data == "working");
  ZuCheckRT(!reported->failures && reported->value == 12);

  ZmRef<ClientCall> cancelled = new ClientCall{};
  ZuCheckRT(client.call<Echo>(EchoReq{13}, cancelled));
  request = readLine(requestRead);
  cancelled->started_.wait();
  ZuCheckRT(request.find("\"id\":5") >= 0 &&
    request.find("\"value\":13") >= 0);
  ZuCheckRT(client.cancel(cancelled->id, "superseded"));
  request = readLine(requestRead);
  ZuCheckRT(request.find("\"method\":\"notifications/cancelled\"") >= 0);
  ZuCheckRT(request.find("\"requestId\":5") >= 0);
  app.cancelled_.wait();
  ZuCheckRT(app.cancelOK);
  ZuCheckRT(app.cancelOK && app.cancelledID == cancelled->id);
  ZuCSpan cancelledResult{
    "{\"jsonrpc\":\"2.0\",\"id\":5,\"result\":{\"content\":[],"
    "\"structuredContent\":{\"code\":200,\"data\":{\"value\":13}},"
    "\"isError\":false}}\n"};
  ZuCheckRT(responseWrite.write(
      cancelledResult.data(), cancelledResult.length()) == Zi::OK,
    log_("cancelled response write failed: ", responseWrite.error()));
  cancelled->done.wait();
  ZuCheckRT(!cancelled->failures && cancelled->value == 13);

  ZuCheckRT(client.stop());
  app.closed_.wait();
  bool restarted = client.start();
  ZuCheckRT(restarted);
  if (restarted) {
    ZuCheckRT(client.start());
    request = readLine(requestRead);
    ZuCheckRT(request.find("\"method\":\"server/discover\"") >= 0);
    ZuCheckRT(request.find("\"id\":1") >= 0);
    ZuCheckRT(responseWrite.write(discover.data(), discover.length()) == Zi::OK,
      log_("restart discovery write failed: ", responseWrite.error()));
    ZuCheckRT(!app.ready_.timedwait(Zm::now() + ZuTime{5}));
    ZuCheckRT(app.era == Zmcp::Era::Modern);
  }
  responseWrite.close();
  if (restarted) app.closed_.wait();
  ZuCheckRT(app.closes == 2);
  ZuCheckRT(!app.failures);
  requestRead.close();
  ZuCheckRT(client.stop());
  ZuCheckRT(client.stop());
  client.final();
  ZuCheckRT(mx.stop());
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testFramer);
  ZuTestCall(testPipe);
  ZuTestCall(testFailure);
  ZuTestCall(testServer);
  ZuTestCall(testClient);
  return 0;
}

ZjrpcHTTPCatalogImpl()

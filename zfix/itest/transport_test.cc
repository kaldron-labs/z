//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "../test/ZfixTestAllocator.hh"
#include "test_failure.hh"
#include "transport_fixture.hh"

#include <iostream>
#include <stdlib.h>
#ifdef __linux__
#include <errno.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZtArray.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiTx.hh>
#include <zof/ZfixIOBuf.hh>
#include <zof/ZtlsHMAC.hh>
#ifdef Zfix_TEST_TLS
#include <zof/ZfixNet.hh>
using Net = Zfix::TLS;
#else
#include <zof/ZfixNet.hh>
using Net = Zfix::TCP;
#endif
#include <zof/ZfixRxFramer.hh>
#include <zof/ZfixTxMsg.hh>
#include <zof/ZfixWire.hh>

static ZmRef<ZiIOBuf> frameBuf() {
  using Allocator = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize>;
  return ZfixTest::Allocator<Allocator>::get()->allocBuf();
}

using namespace ZuTestUtil;

template <bool AppThread = false, typename Link> auto writer(Link &link) {
  if constexpr (Net::Encrypted) {
    if constexpr (AppThread) return link.txStream(link.txAllocator());
    else return link.txStream_(link.txAllocator());
  } else {
    if constexpr (AppThread) return link.txStream();
    else return link.txStream_();
  }
}


constexpr char Wire[] = "8=FIX.4.4\1" "9=13\1" "35=D\1" "58=ABCD\1" "10=155\1";
constexpr char HeldWire[] = "8=FIX.4.4\1" "9=13\1" "35=D\1" "58=ABCE\1" "10=156\1";
struct Payload {
  ZuBSpan text, bytes, signature;
};
ZfStruct(, (Payload, FIX),
  (text, (FIX::ID<58>, FIX::Opt), String),
  (bytes, (FIX::ID<212>, FIX::Binary<213>, FIX::Opt), Bytes),
  (signature, ((FIX::Sig<93, 89>)), Bytes));
ZfStructImpl(Payload); ZfStructImpl(Payload, FIX);
using Packet = Zfix::MT<Payload, "D">;
using Signature = ZfField(Payload, signature);

struct PacketSigner {
  enum { SignMsg = 1 };
  template <typename S>
  void signMsg(S &out, const Zfix::TxBody *, Zfix::TxContext, ZuCSpan message) const {
    Ztls::HMAC<> mac;
    mac.start(ZuBSpan{"transport test"}); mac.update(ZuBSpan{message});
    uint8_t digest[Ztls::HMAC<>::Size]; // fixed by SHA-256
    mac.finish(digest); Zfix::Fmt::saveBinary<Signature>(out, digest);
  }
};
static ZmRef<ZiIOBuf> makePacket(unsigned payload) {
  if (!payload) {
    ZmRef<ZiIOBuf> buf = ZfixTest::Allocator<Zi::IOBufBuiltinAllocator<Zi::IOBufType::App,
    ZiIOBuf, ZiIOBuf_DefltSize>>::get()->allocBuf();
  buf->append(Wire); return buf;
  }
  Zfix::TxFrame frame{frameBuf(), "FIX.4.4"}; auto &out = frame.body();
  out.field(35); out << 'D'; out.end();
  out.field(212); out << ZuBox<unsigned>{payload}; out.end();
  out.field(213);
  for (unsigned i = 0; i < payload; ++i) out << char(uint8_t(i));
  out.end();
  Zfix::Fmt::Error error;
  return frame.finish(error, PacketSigner{}, nullptr, {});
}

// Validate application bytes after native TCP/TLS extraction. Both borrowed
// spans must address this exact extracted allocation, including across echo.
static bool checkPacket(const ZiIOBuf &buffer, unsigned expected, Payload &object) {
  auto parsed = Zfix::Fmt::frame(buffer.cspan());
  if (parsed.state != Zfix::Fmt::FrameState::Complete ||
      Zfix::Fmt::load(object, parsed.view.content)) return false;
  if (!expected) return object.text == ZuBSpan{"ABCD"} && !object.bytes.length();
  if (object.bytes.length() != expected || object.signature.length() != Ztls::HMAC<>::Size)
    return false;
  Zfix::Fmt::FieldPos data, signature, length;
  if (Zfix::Fmt::inspect<Payload>(parsed.view.content, 213, data) ||
      Zfix::Fmt::inspect<Payload>(parsed.view.content, 89, signature) ||
      Zfix::Fmt::inspect<Payload>(parsed.view.content, 93, length) ||
      data.offset == UINT_MAX || signature.offset == UINT_MAX || length.offset == UINT_MAX)
    return false;
  if (object.bytes.data() != reinterpret_cast<const uint8_t *>(parsed.view.content.data() +
        data.offset) || object.signature.data() != reinterpret_cast<const uint8_t *>(
        parsed.view.content.data() + signature.offset)) return false;
  auto first = parsed.view.msgType.data() - 3; // fixed 35=
  auto last = parsed.view.content.data() + length.offset - 3; // application 93=
  Ztls::HMAC<> mac;
  mac.start(ZuBSpan{"transport test"});
  mac.update(ZuBSpan{ZuCSpan{first, uint64_t(last - first)}});
  uint8_t digest[Ztls::HMAC<>::Size]; mac.finish(digest);
  return object.signature == ZuBSpan{digest};
}
struct TestState {
  ZmSemaphore		listening, done, drained, ready, blocked;
  ZmSemaphore		held, release, peerReset, submitted;
  ZmAtomic<unsigned>	errors{0}, received{0}, closed{0}, completed{0}, failed{0};
  ZmAtomic<unsigned>	watch{0}, shortWrites{0}, wouldBlock{0};
  ZmAtomic<unsigned>	holds{0}, socketErrors{0};
  ZmAtomic<int>		holdSocket{-1};
  bool			partial = false, abort = false;
  unsigned		port = 0;
  unsigned		sessions = 1;
  unsigned		payload = 0;
  ZmAtomic<unsigned>	binaryViews{0}, retainedViews{0};
  ZmRef<ZiIOBuf>	packet;

  void markFailed() {
    errors = 1; done.post();
  }

  void disconnected() {
    if (closed.xchAdd(1) + 1 == 2 * sessions) drained.post();
  }
};

#ifdef __linux__
// Test-side ELF interposition observes real kernel results, without changing
// requested lengths or manufacturing EAGAIN. The pointer is published before
// worker creation and cleared only after all workers have stopped.
static TestState *sendState = nullptr;
extern "C" __attribute__((visibility("default")))
ssize_t send(int fd, const void *buf, size_t len, int flags)
{
  auto state = sendState;
  bool watch = state && state->watch.load_();
  bool held = state && fd == state->holdSocket.load_() && !state->holds.xch(1);
  if (held) { state->held.post(); state->release.wait(); }
  ssize_t n = syscall(SYS_sendto, fd, buf, len, flags, nullptr, 0);
  int error = errno;
  if (held && n < 0 && (error == ECONNRESET || error == EPIPE)) ++state->socketErrors;
  if (watch) {
    if (n > 0 && size_t(n) < len) ++state->shortWrites;
    if (n < 0 && (error == EAGAIN || error == EWOULDBLOCK)) {
      if (!state->wouldBlock.xchAdd(1)) state->blocked.post();
    }
  }
  errno = error; return n;
}

extern "C" __attribute__((visibility("default")))
ssize_t recv(int fd, void *buf, size_t len, int flags)
{
  ssize_t n = syscall(SYS_recvfrom, fd, buf, len, flags, nullptr, nullptr);
  int error = errno;
  auto state = sendState;
  if (state && fd == state->holdSocket.load_() && n < 0 && error == ECONNRESET)
    state->peerReset.post();
  errno = error; return n;
}
#endif

template <typename Link>
struct Output : public Zfix::WireTx<Output<Link>> {
  using Base = Zfix::WireTx<Output<Link>>;
  Link		*link;
  uint64_t	seq = 0, finished = 0;

  explicit Output(Link *link_) : link{link_} { }

  void open() {
    link->app()->txRun([this] {
      Zfix::WireGeometry geometry;
#ifdef Zfix_TEST_TLS
      geometry.size = link->txMaxSize();
      geometry.head = link->template txHeadRoom<false>();
      geometry.tail = link->template txTailRoom<false>();
      geometry.memory = ZmHeapAllocSize<sizeof(Zi::IOBufBuiltin<typename Link::TxBufAlloc::Buf,
	Link::TxBufAlloc::Size, ZiIOBuf_Align>)>{} +
	(geometry.size > Link::TxBufAlloc::Size ? Zfix::jumboBytes(geometry.size) : 0);
#elif defined(Zfix_TEST_AFXDP)
      geometry = ZfixTest::packetGeometry(link);
#endif
      if (!Base::open_(1, geometry)) ZfixTest_FAIL(*link->app()->state);
    });
  }

  void send_(ZmRef<ZiIOBuf> packet) {
    auto view = Zfix::Fmt::frame(ZuCSpan{packet->cspan()}).view;
    Zfix::Fmt::Error error;
    Payload object;
    error = Zfix::Fmt::load(object, view.content);
    auto body = error ? Zfix::TxBody::Ref{} :
      Zfix::TxBody::encode<Packet>(link->app()->bodyAllocator, object, ++seq, error);
    // The fixture packet remains unchanged; TLS encrypts record copies.
    auto buf = recordAlloc(0);
    if (error || !buf || !buf->append(packet->cspan()) ||
	!Base::admit_(ZuMv(body), {1, 1, seq}, ZuMv(buf))) {
      ZfixTest_FAIL(*link->app()->state); return;
    }
    // A managed endpoint posts LinkTx's Rx publication notice here.
    Base::flush_();
  }

  ZmRef<ZiIOBuf> recordAlloc(unsigned head) {
    auto buf = link->txAllocator()->allocBuf(link);
    if (ZuUnlikely(!buf)) return nullptr;
    if (head < buf->skip) head = buf->skip;
    if (head > buf->size) return nullptr;
    buf->skip = head;
#ifdef Zfix_TEST_TLS
    if (buf->size < link->txMaxSize() && !buf->ensure(link->txMaxSize() - head)) return nullptr;
#endif
    return buf;
  }

  bool recordSend(ZmRef<ZiIOBuf> buf) { return link->sendRecord(ZuMv(buf)); }

  void outputDone(Zfix::TxBody::Ref, Zfix::TxContext context, bool ok) {
    link->app()->txRun([this, context, ok] {
      if (!link->app()->txInvoked() || (!ok
	&& !link->app()->state->abort)) ZfixTest_FAIL(*link->app()->state);
      if (context.epoch != 1 || context.connection != 1 || context.seqNo != ++finished)
	ZfixTest_FAIL(*link->app()->state);
      if (!ok) ++link->app()->state->failed;
      ++link->app()->state->completed;
    });
  }

  void sent(ZmRef<ZiIOBuf> buf, bool ok) {
    buf->owner = this;
    link->app()->txRun([buf = ZuMv(buf), ok] {
      auto output = static_cast<Output *>(buf->owner);
      output->Base::record_(buf.ptr(), ok);
    });
  }

  void close() {
    link->app()->txRun([link = link] {
      link->output.close_(1);
      if (link->output.count_() || link->output.bytes_()) ZfixTest_FAIL(*link->app()->state);
      // Main retains both client/server links until this final Rx barrier.
      link->app()->txRun([link] {
	link->app()->rxRun([link] { link->app()->state->disconnected(); });
      });
    });
  }
};

template <typename Link>
static void sendFrames(Link *link) {
  link->app()->txRun([link, packet = link->app()->state->packet] {
    link->output.send_(packet); link->output.send_(packet);
    link->app()->state->submitted.post();
  });
}
struct Client : public Net::Client<Client> {
  using RxBufAlloc = Net::RxBufAlloc<>;
  using TxBufAlloc = Net::TxBufAlloc<>;
  Zi::IOBufAllocator *rxBufAllocator = nullptr;
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  Zi::IOBufAllocator *bodyAllocator = nullptr;

  struct Link;
  TestState	*state;

  template <typename Params>
  bool init(Params params) {
    bodyAllocator = Zfix::TxBody::registerAllocator(params.multiplex());
    if (!bodyAllocator) return false;
    if (!params.rxAllocator()) {
      rxBufAllocator = ZfixTest::Allocator<RxBufAlloc>::registerWith(*params.multiplex());
      params.rxAllocator(rxBufAllocator);
    }
    if (!params.txAllocator()) {
      txBufAllocator = ZfixTest::Allocator<TxBufAlloc>::registerWith(*params.multiplex());
      params.txAllocator(txBufAllocator);
    }
    return Net::Client<Client>::init(ZuMv(params));
  }

  explicit Client(TestState *s) : state{s} { }

  unsigned reconnFreq() const { return 0; }
};

struct Client::Link : public ZmHeap<Link>, public Net::CliLink<Client, Link,
  Net::RxBufAlloc<>, Net::TxBufAlloc<>> {
friend inline ZuStringT<"Zfix.transport_test.Link"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  using Base = Net::CliLink<Client, Link,
    Net::RxBufAlloc<>, Net::TxBufAlloc<>>;
  Output<Link>		output{this};
  Zfix::RxFramer	frame;
  ZmRef<typename Base::Cxn> physical;

  explicit Link(Client *app) : Base{app, ZuID{"fixClient"}} { }

  void connected(Net::Connected) {
    physical = this->cxn();
    frame.reset_(); output.open();
    if (app()->state->partial) app()->state->ready.post();
    else sendFrames(this);
  }

  void disconnected(bool) {
#ifdef Zfix_TEST_TLS
    if (physical && physical->txPacketCount()) app()->state->errors = 1;
#else
    if (physical && physical->txCount()) app()->state->errors = 1;
#endif
    physical = nullptr;
    frame.reset_(); output.close();
  }

  int process(Net::RxStream &stream) {
    if (!app()->rxInvoked()) { ZfixTest_FAIL(*app()->state); return -1; }
    ZmRef<ZiIOBuf> buf;
    int n = frame.next_(stream,
      [this] { return this->app()->rxAllocator()->allocBuf(this); }, buf);
    if (n < 0) { ZfixTest_FAIL(*app()->state); return -1; }
    if (!n) return 0;
    if (ZuCSpan{buf->cspan()} != ZuCSpan{app()->state->packet->cspan()}) {
      ZfixTest_FAIL(*app()->state);
      return -1;
    }
    Payload object;
    if (!checkPacket(*buf, app()->state->payload, object)) {
      ZfixTest_FAIL(*app()->state);
      return -1;
    }
    if (app()->state->payload) ++app()->state->binaryViews;
    if (app()->state->received.xchAdd(1) + 1 == 2 * app()->state->sessions)
      app()->state->done.post();
    return 1;
  }

  bool sendRecord(ZmRef<ZiIOBuf> buf) { return Base::send_(ZuMv(buf)); }

  void txPacketized(const ZiIOBuf *plain, ZmRef<ZiIOBuf> packet) {
    output.packetized_(plain, ZuMv(packet));
  }

  void sent(ZmRef<ZiIOBuf> buf, bool ok) {
    output.sent(buf, ok);
    Base::sent(ZuMv(buf), ok);
  }
};

struct Server : public Net::Server<Server> {
  using RxBufAlloc = Net::RxBufAlloc<>;
  using TxBufAlloc = Net::TxBufAlloc<>;
  Zi::IOBufAllocator *rxBufAllocator = nullptr;
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  Zi::IOBufAllocator *bodyAllocator = nullptr;

  struct Link;
  using Links = ZtArray<ZmRef<Link>, ZtArrayHeapID<"Zfix.TransportTest.SrvLinks">>;
  TestState	*state;
  Links		links;

  template <typename Params>
  bool init(Params params) {
    bodyAllocator = Zfix::TxBody::registerAllocator(params.multiplex());
    if (!bodyAllocator) return false;
    if (!params.rxAllocator()) {
      rxBufAllocator = ZfixTest::Allocator<RxBufAlloc>::registerWith(*params.multiplex());
      params.rxAllocator(rxBufAllocator);
    }
    if (!params.txAllocator()) {
      txBufAllocator = ZfixTest::Allocator<TxBufAlloc>::registerWith(*params.multiplex());
      params.txAllocator(txBufAllocator);
    }
    return Net::Server<Server>::init(ZuMv(params));
  }

  explicit Server(TestState *s) : state{s} { links.size(s->sessions); }

  ZiConnection *accepted(const ZiCxnInfo &);

  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 1; }

  void listening(const ZiListenInfo &info) { state->port = info.port; state->listening.post(); }

  void listenFailed(bool) { ZfixTest_FAIL(*state); state->listening.post(); }
};

struct Server::Link : public ZmHeap<Link>, public Net::SrvLink<Server, Link,
  Net::RxBufAlloc<>, Net::TxBufAlloc<>> {
friend inline ZuStringT<"Zfix.transport_test.Link"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  using Base = Net::SrvLink<Server, Link,
    Net::RxBufAlloc<>, Net::TxBufAlloc<>>;
  Output<Link>		output{this};
  Zfix::RxFramer	frame;
  ZmRef<typename Base::Cxn> physical;

  explicit Link(Server *app) : Base{app} { }

  void connected(Net::Connected) {
    physical = this->cxn();
    frame.reset_(); output.open();
    if (app()->state->partial) app()->state->ready.post();
  }

  void disconnected(bool) {
#ifdef Zfix_TEST_TLS
    if (physical && physical->txPacketCount()) app()->state->errors = 1;
#else
    if (physical && physical->txCount()) app()->state->errors = 1;
#endif
    physical = nullptr;
    frame.reset_(); output.close();
  }

  int process(Net::RxStream &stream) {
    if (!app()->rxInvoked()) { ZfixTest_FAIL(*app()->state); return -1; }
    ZmRef<ZiIOBuf> buf;
    int n = frame.next_(stream,
      [this] { return this->app()->rxAllocator()->allocBuf(this); }, buf);
    if (n < 0) { ZfixTest_FAIL(*app()->state); return -1; }
    if (!n) return 0;
    if (ZuCSpan{buf->cspan()} != ZuCSpan{app()->state->packet->cspan()}) {
      ZfixTest_FAIL(*app()->state);
      return -1;
    }
    Payload object;
    if (!checkPacket(*buf, app()->state->payload, object)) {
      ZfixTest_FAIL(*app()->state);
      return -1;
    }
    if (app()->state->payload) ++app()->state->binaryViews;
    // Preserve the extracted buffer across the Rx -> Tx handoff.
    buf->owner = this;
    app()->txRun([buf = ZuMv(buf), bytes = object.bytes, signature = object.signature] {
      auto link = static_cast<Link *>(buf->owner);
      if (link->app()->state->payload) {
	Payload retained;
	if (!checkPacket(*buf, link->app()->state->payload, retained) ||
	    retained.bytes.data() != bytes.data() ||
	    retained.signature.data() != signature.data()) {
	  ZfixTest_FAIL(*link->app()->state);
	  return;
	}
	++link->app()->state->retainedViews;
      }
      link->output.send_(ZuMv(buf));
    });
    return 1;
  }

  bool sendRecord(ZmRef<ZiIOBuf> buf) { return Base::send_(ZuMv(buf)); }

  void txPacketized(const ZiIOBuf *plain, ZmRef<ZiIOBuf> packet) {
    output.packetized_(plain, ZuMv(packet));
  }

  void sent(ZmRef<ZiIOBuf> buf, bool ok) {
    output.sent(buf, ok);
    Base::sent(ZuMv(buf), ok);
  }
};

ZiConnection *Server::accepted(const ZiCxnInfo &ci) {
  ZmRef<Link> link = new Link{this}; links.push(link);
  return new Link::Cxn{this, ci, link.ptr()};
}
static void loopback(const char *name, unsigned sessions, unsigned payload = 0,
  bool partial = false, bool abort = false) {
  ZuTestScopeRT(name);
  TestState state; state.sessions = sessions; state.packet = makePacket(payload);
  state.partial = partial; state.abort = abort; state.payload = payload;
  ZuCheck(state.packet); if (!state.packet) return;
#ifdef __linux__
  sendState = &state;
#endif
  Server server{&state}; Client client{&state};
  ZfixTest::TransportFixture transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); });
  }).rxThread(1).txThread(2).rxBufSize(partial ? 4096 : 0).txBufSize(partial ? 4096 : 0)};
  bool opened = transport.init(); ZuCheck(opened); if (!opened) return;
  auto &mx = transport.mx();
  Net::ServerParams sp{&mx, "3", "4"};
  Net::ClientParams cp{&mx, "3", "4"};
#ifdef Zfix_TEST_TLS
  const char *cert = getenv("Zfix_TEST_CERT"), *key = getenv("Zfix_TEST_KEY");
  if (!cert || !key) { ZuCheck(cert && key); mx.stop(); return; }
  sp.certPath(cert).keyPath(key); cp.caPath(cert);
  auto tlsError = [](ZeException e) {
    ZtString<> message; e.print(message); log_("# TLS transport: ", message);
  };
  sp.errorFn(tlsError); cp.errorFn(tlsError);
#endif
  bool si = server.init(ZuMv(sp)), ci = client.init(ZuMv(cp));
  ZuCheck(si && ci);
  bool started = mx.start(); ZuCheck(started); if (!started) return;
  bool ss = si && server.start(), cs = ci && client.start();
  ZuCheck(ss && cs);
  ZtArray<ZmRef<Client::Link>, ZtArrayHeapID<"Zfix.TransportTest">> links;
  if (ss && cs) {
    server.listen();
    bool listening = state.listening.timedwait(Zm::now(5)) == 0;
    ZuCheck(listening && state.port);
    if (listening && state.port) {
      // A distinct pooled link represents each concurrent fixture session.
      for (unsigned i = 0; i < sessions; ++i) {
	ZmRef<Client::Link> link = new Client::Link{&client}; // @z{suppress: allocation_in_loop}
	ZfixTest::connect(link.ptr(), state.port);
	links.push(ZuMv(link));
      }
      if (partial) {
	ZuCheck(state.ready.timedwait(Zm::now(5)) == 0);
	ZuCheck(state.ready.timedwait(Zm::now(5)) == 0);
	ZmSemaphore held, release;
	// Application Rx/Tx keep running while native receive is held. With a
	// small kernel send buffer, the actual write must become incomplete.
	mx.run([&held, &release] { held.post(); release.wait(); }, 1);
	ZuCheck(held.timedwait(Zm::now(5)) == 0);
	state.watch = 1; sendFrames(links[0].ptr());
	ZuCheck(state.blocked.timedwait(Zm::now(5)) == 0);
	ZuCheck(state.wouldBlock.load_());
	// EAGAIN observes native I/O progress, independently of the TLS producer.
	// Admit both frames before testing cancellation of their accepted output.
	ZuCheck(state.submitted.timedwait(Zm::now(5)) == 0);
	if (abort) links[0]->disconnect();
	release.post();
	// Keep stack-owned gate objects alive until the native callback exits.
	ZmSemaphore released; mx.run([&released] { released.post(); }, 1); released.wait();
      }
      if (!abort) {
	// Keep the constrained kernel windows throughout the transfer. Packet
	// receive chunks expose their TCP window-update cadence, so the guard
	// permits completion while the semaphore remains authoritative.
	auto started = Zm::now();
	ZuCheck(state.done.timedwait(Zm::now(partial ? 30 : 10)) == 0);
	if (partial) log_("# partial completion seconds=", (Zm::now() - started).as_fp());
	ZuCheck(state.received.load_() == 2 * sessions);
      }
    }
  }
  // Outbound links are application-owned. Drain their physical close before
  // finalizing the client hub's TLS context; Hub::stop alone does not own them.
  for (unsigned i = 0, n = links.length(); i < n; ++i) links[i]->disconnect();
  if (links.length()) ZuCheck(state.drained.timedwait(Zm::now(5)) == 0);
  if (cs) { bool stopped = client.stop(); ZuCheck(stopped); }
  if (ss) { bool stopped = server.stop(); ZuCheck(stopped); }
  client.final(); server.final(); mx.stop(); links.length(0); server.links.length(0);
#ifdef __linux__
  sendState = nullptr;
#endif
  ZuCheck(!state.errors.load_());
  ZuCheck(state.closed.load_() == 2 * sessions);
  if (state.errors.load_())
    log_("# transport totals completed=", state.completed.load_(), " failed=",
      state.failed.load_(), " received=", state.received.load_());
  ZuCheck(state.completed.load_() == (abort ? 2 : 4) * sessions);
  ZuCheck(state.failed.load_() == (abort ? 2 : 0) * sessions);
  if (payload && !abort) {
    ZuCheck(state.binaryViews.load_() == 4 * sessions);
    ZuCheck(state.retainedViews.load_() == 2 * sessions);
  }
  if (partial) {
    ZuCheck(state.wouldBlock.load_());
#ifdef Zfix_TEST_TLS
    if (!abort) ZuCheck(state.shortWrites.load_());
#else
    ZuCheck(state.shortWrites.load_());
#endif
    log("# native writes: short=", state.shortWrites.load_(), " EAGAIN=",
      state.wouldBlock.load_(), " close=", unsigned(abort));
    if (abort) ZuCheck(!state.received.load_());
  }
}
// The predecessor's native close callback is deferred on the test owner, not
// blocked on a worker. This makes B's input precede obsolete A cleanup.
struct SwapState {
  ZmSemaphore		listening, clientReady, serverReady, oldClosed, oldRetired,
    cleanupHeld, prefix, response, clientClosed, serverClosed, clientStopped, serverStopped,
    lateChecked, candidate, associated, protectedRecord, protectRelease, txError;
  ZmAtomic<unsigned>	errors{0}, replies{0}, staleCloses{0}, closed{0};
  ZmAtomic<unsigned>	connectedClients{0}, connectedServers{0};
  ZmAtomic<unsigned>	shutdowns{0}, protectNext{0}, txErrors{0};
  ZmAtomic<int>		oldSocket{-1};
  unsigned		port = 0;
  bool			late = false, refuse = false; // immutable before workers start
  bool			checkLate = false; // immutable before workers start

  void markFailed() {
    ++errors; response.post();
  }
};

#ifdef __linux__
static SwapState *swapState = nullptr;
extern "C" __attribute__((visibility("default")))
int shutdown(int fd, int how) noexcept
{
  auto state = swapState;
  if (state && fd == state->oldSocket.load_()) ++state->shutdowns;
  return syscall(SYS_shutdown, fd, how);
}
#endif

struct SwapCli : Net::Client<SwapCli> {
  using RxBufAlloc = Net::RxBufAlloc<>;
  using TxBufAlloc = Net::TxBufAlloc<>;
  Zi::IOBufAllocator *rxBufAllocator = nullptr;
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  Zi::IOBufAllocator *bodyAllocator = nullptr;

  struct Link;
  SwapState	*state;

  template <typename Params>
  bool init(Params params) {
    bodyAllocator = Zfix::TxBody::registerAllocator(params.multiplex());
    if (!bodyAllocator) return false;
    if (!params.rxAllocator()) {
      rxBufAllocator = ZfixTest::Allocator<RxBufAlloc>::registerWith(*params.multiplex());
      params.rxAllocator(rxBufAllocator);
    }
    if (!params.txAllocator()) {
      txBufAllocator = ZfixTest::Allocator<TxBufAlloc>::registerWith(*params.multiplex());
      params.txAllocator(txBufAllocator);
    }
    return Net::Client<SwapCli>::init(ZuMv(params));
  }

  explicit SwapCli(SwapState *s) : state{s} { }

  unsigned reconnFreq() const { return 0; }
};

struct SwapCli::Link : ZmHeap<Link>, Net::CliLink<SwapCli, Link> {
friend inline ZuStringT<"Zfix.TransportSwap.Cli"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  using Base = Net::CliLink<SwapCli, Link>;
  Zfix::RxFramer	frame;
  const bool	predecessor;

  explicit Link(SwapCli *hub, bool first = false) : Base{hub}, predecessor{first} { }

  void connected(Net::Connected) {
    ++app()->state->connectedClients; app()->state->clientReady.post();
  }

  void disconnected(bool) {
    frame.reset_(); ++app()->state->closed; app()->state->clientClosed.post();
  }

  void write(ZuCSpan bytes) {
    app()->txRun([this, bytes] {
      auto output = writer(*this); output << bytes;
      if (!output.flush()) ZfixTest_FAIL(*app()->state);
    });
  }

  int process(Net::RxStream &stream) {
    ZmRef<ZiIOBuf> bytes;
    int n = frame.next_(stream,
      [this] { return this->app()->rxAllocator()->allocBuf(this); }, bytes);
    if (n < 0) { ZfixTest_FAIL(*app()->state); return -1; }
    if (!n) return 0;
    if (predecessor && ZuCSpan{bytes->cspan()} == HeldWire) return 1;
    if (ZuCSpan{bytes->cspan()} != ZuCSpan{Wire}) { ZfixTest_FAIL(*app()->state); return -1; }
    ++app()->state->replies; app()->state->response.post(); return 1;
  }
};

struct SwapCxn;
struct SwapSrv : Net::Server<SwapSrv> {
  using RxBufAlloc = Net::RxBufAlloc<>;
  using TxBufAlloc = Net::TxBufAlloc<>;
  Zi::IOBufAllocator *rxBufAllocator = nullptr;
  Zi::IOBufAllocator *txBufAllocator = nullptr;
  Zi::IOBufAllocator *bodyAllocator = nullptr;

  struct Link;
  using Base = Net::Server<SwapSrv>;
  using CloseFn = ZmFn<void(), ZmFnHeapID<"Zfix.TransportSwap.Close">>;
  SwapState		*state;
  ZmRef<Link>		link;
  ZmRef<ZiConnection>	old;
  CloseFn		cleanup;
  unsigned		acceptedCount = 0; // native I/O Rx-owned
  bool			hold = true, oldPeer = false; // App Rx-owned
  bool			holdTx = false; // App Rx-owned

  template <typename Params>
  bool init(Params params) {
    bodyAllocator = Zfix::TxBody::registerAllocator(params.multiplex());
    if (!bodyAllocator) return false;
    if (!params.rxAllocator()) {
      rxBufAllocator = ZfixTest::Allocator<RxBufAlloc>::registerWith(*params.multiplex());
      params.rxAllocator(rxBufAllocator);
    }
    if (!params.txAllocator()) {
      txBufAllocator = ZfixTest::Allocator<TxBufAlloc>::registerWith(*params.multiplex());
      params.txAllocator(txBufAllocator);
    }
    return Net::Server<SwapSrv>::init(ZuMv(params));
  }

  explicit SwapSrv(SwapState *s) : state{s} { }

  ZiConnection *accepted(const ZiCxnInfo &);
  template <typename Fn> void txRun(Fn &&);
  void oldClose(ZmRef<ZiConnection>, bool);
  void beginClose();
  void checkClosed(ZmRef<ZiConnection>);
  void release();
  void retired();

  ZiIP localIP() const { return ZiIP{ZfixTest::ServerIP}; }
  unsigned localPort() const { return ZfixTest::ServerPort; }
  unsigned nAccepts() const { return 1; }

  void listening(const ZiListenInfo &i) { state->port = i.port; state->listening.post(); }

  void listenFailed(bool) { ZfixTest_FAIL(*state); state->listening.post(); }
};

struct SwapSrv::Link : ZmHeap<Link>, Net::SrvLink<SwapSrv, Link> {
friend inline ZuStringT<"Zfix.TransportSwap.Srv"> ZmHeapID(Link *);
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  using Base = Net::SrvLink<SwapSrv, Link>;
  Zfix::RxFramer	frame;
  unsigned		sockets = 0; // App Rx-owned association count
  bool			prefixSeen = false;

  explicit Link(SwapSrv *hub) : Base{hub} { }

  bool connectSocket_(bool) {
    if (++sockets != 2) return true;
    // Signal after the Rx turn that commits B's accepted Tx binding.
    auto state = app()->state;
    app()->rxRun([state] { state->associated.post(); });
    return !state->refuse;
  }

#ifdef Zfix_TEST_TLS
  void txProtected() {
    auto s = app()->state;
    if (!s->protectNext.xch(0)) return;
    s->protectedRecord.post();
    // A native accept may arrive here. Its bind waits in App Tx until A's
    // previously admitted output finishes protection and publication.
    s->protectRelease.wait();
  }
#endif

  void write(ZuCSpan bytes = Wire) {
    app()->txRun([this, bytes] {
      auto output = writer(*this); output << bytes;
#ifndef Zfix_TEST_TLS
      auto s = app()->state;
      if (s->protectNext.xch(0)) {
	s->protectedRecord.post(); s->protectRelease.wait();
      }
#endif
      if (!output.flush()) ZfixTest_FAIL(*app()->state);
    });
  }

  void connected(Net::Connected) {
    frame.reset_(); ++app()->state->connectedServers; app()->state->serverReady.post();
  }

  void disconnected(bool) {
    // A displaced predecessor cannot report the still-installed B as down.
    if (this->cxn()) { ++app()->state->staleCloses; return; }
    frame.reset_(); app()->state->serverClosed.post();
  }

  int process(Net::RxStream &stream) {
    ZmRef<ZiIOBuf> bytes;
    int n = frame.next_(stream,
      [this] { return this->app()->rxAllocator()->allocBuf(this); }, bytes);
    if (n < 0) { ZfixTest_FAIL(*app()->state); return -1; }
    if (!n) {
      if (!prefixSeen) { prefixSeen = true; app()->state->prefix.post(); }
      return 0;
    }
    if (ZuCSpan{bytes->cspan()} != ZuCSpan{Wire}) { ZfixTest_FAIL(*app()->state); return -1; }
    app()->txRun([this] {
      auto output = writer(*this); output << Wire;
      if (!output.flush()) ZfixTest_FAIL(*app()->state);
    });
    return 1;
  }
};

struct SwapCxn : ZmHeap<SwapCxn>, SwapSrv::Link::Cxn {
friend inline ZuStringT<"Zfix.TransportSwap.Cxn"> ZmHeapID(SwapCxn *);
  using ZmHeap<SwapCxn>::operator new;
  using ZmHeap<SwapCxn>::operator delete;
  using Base = SwapSrv::Link::Cxn;
  SwapSrv		*const hub;
  const unsigned	index;

  SwapCxn(SwapSrv *h, const ZiCxnInfo &ci, unsigned i) :
    Base{h, ci, h->link.ptr()}, hub{h}, index{i} { }

  void disconnected(bool peer) override {
    if (index != 1) { Base::disconnected(peer); return; }
    hub->state->oldSocket = -1;
    if (hub->state->late) {
      // Native Rx must observe A as current before the App-Tx task is held.
      // No retirement marker is posted until that task is actually released.
      Base::disconnected(peer); hub->state->oldClosed.post(); return;
    }
    hub->rxRun([keep = ZmRef<SwapCxn>{this}, peer]() mutable {
      auto hub = keep->hub; hub->oldClose(ZuMv(keep), peer);
    });
  }

  void finish(bool peer) { Base::disconnected(peer); hub->retired(); }
};

ZiConnection *SwapSrv::accepted(const ZiCxnInfo &ci) {
  unsigned index = ++acceptedCount;
  if (index == 1) state->oldSocket = int(ci.socket);
  if (index == 2) state->candidate.post();
  return new SwapCxn{this, ci, index};
}

template <typename Fn> void SwapSrv::txRun(Fn &&fn) {
  // TLS teardown reaches Tx after its mux-Rx admission barrier. Return the
  // test gate to its Rx owner before observing the displaced association.
  if (!this->rxInvoked()) {
    this->rxRun([this, fn = ZuFwd<Fn>(fn)]() mutable { txRun(ZuMv(fn)); });
    return;
  }
  if (holdTx && link && !link->cxn()) {
    // The native current-at-entry Rx close has cleared its current pointer and
    // is now dispatching its first App-Tx continuation. Retain that task only.
    holdTx = false; cleanup = ZuFwd<Fn>(fn); state->cleanupHeld.post(); return;
  }
  Base::txRun(ZuFwd<Fn>(fn));
}

void SwapSrv::oldClose(ZmRef<ZiConnection> cxn, bool peer) {
  state->oldClosed.post();
  if (hold) { old = ZuMv(cxn); oldPeer = peer; return; }
  static_cast<SwapCxn *>(cxn.ptr())->finish(peer);
}

void SwapSrv::beginClose() {
  this->rxRun([this] {
    if (!link || !link->cxn()) { ZfixTest_FAIL(*state); return; }
    holdTx = true;
#ifdef Zfix_TEST_TLS
    if (state->refuse) link->disconnect_(false);
    else
#endif
      link->cxn()->close();
  });
}

struct ClosedOutput : ZiTx<ClosedOutput> {
  ZiConnection	*socket;

  explicit ClosedOutput(ZiConnection *s) : socket{s} { }

  ZiConnection *cxn() { return socket; }
};

void SwapSrv::checkClosed(ZmRef<ZiConnection> cxn) {
  auto io = this->mx();
  io->txRun([s = state, cxn = ZuMv(cxn)] {
    if (cxn->up()) { ZfixTest_FAIL(*s); return; }
    using Policy = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf>;
    ZmRef<ZiIOBuf> buf = ZfixTest::Allocator<Policy>::get()->allocBuf();
    if (!buf->append(Wire)) { ZfixTest_FAIL(*s); return; }
    // ZiConnection::send invokes its real I/O-context starter inline on this
    // socket's I/O Tx owner. A down socket must not repopulate any Tx queue.
    ClosedOutput output{cxn.ptr()}; output.send(ZuMv(buf));
    if (!output.txQueue.empty_()) ZfixTest_FAIL(*s);
  });
  // This marker runs after the probe closure releases its old connection ref.
  io->txRun([s = state] { s->lateChecked.post(); });
}

void SwapSrv::release() {
  this->rxRun([this] {
    hold = holdTx = false;
    if (auto task = ZuMv(cleanup)) {
      Base::txRun([task = ZuMv(task)]() mutable { task(); });
      retired();
    }
    if (auto cxn = ZuMv(old)) {
      if (state->checkLate) checkClosed(cxn);
      static_cast<SwapCxn *>(cxn.ptr())->finish(oldPeer);
    }
  });
}

void SwapSrv::retired() {
  // Follow the native teardown's admission and output drains before allowing
  // the test to assert retirement of A while B keeps its partial input.
  this->rxRun([this] {
    this->mx()->rxRun([this] {
      this->txRun([this] {
	this->mx()->txRun([this] {
	  this->rxRun([this] { state->oldRetired.post(); });
	});
      });
    });
  });
}

struct SwapRun : ZmHeap<SwapRun> {
friend inline ZuStringT<"Zfix.TransportSwap.Run"> ZmHeapID(SwapRun *);
  SwapState		state;
  ZfixTest::TransportFixture transport;
  ZiMultiplex		&mx;
  SwapSrv		server{&state};
  SwapCli		client{&state};
  ZmRef<SwapCli::Link>	a, b;

  SwapRun() : transport{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(4)
      .thread(1, [](auto &t) { t.isolated(1); })
      .thread(2, [](auto &t) { t.isolated(1); })
      .thread(3, [](auto &t) { t.isolated(1); })
      .thread(4, [](auto &t) { t.isolated(1); });
    }).rxThread(1).txThread(2)}, mx{transport.mx()} { }
};

static bool swapUndrained = false; // main-only failure exit, never a pass condition
static bool swapWait(ZmSemaphore &s) { return s.timedwait(Zm::now(5)) == 0; }

static void replacement(bool late = false, bool refuse = false,
    bool protect = false, bool stale = false)
{
  ZuTestScopeRT(stale ? "staleTxPolicy" : protect ? "protectedReplacement" :
    late ? (refuse ? "refusedReplacement" : "closingReplacement") : "replacement");
  auto run = new SwapRun;
  bool opened = run->transport.init(); ZuCheck(opened);
  if (!opened) { delete run; return; }
  auto &s = run->state;
  s.late = late; s.refuse = refuse;
#ifdef __linux__
  swapState = &s;
#endif
  Net::ServerParams sp{&run->mx, "3", "4"};
  Net::ClientParams cp{&run->mx, "3", "4"};
#ifdef Zfix_TEST_TLS
  const char *cert = getenv("Zfix_TEST_CERT"), *key = getenv("Zfix_TEST_KEY");
  if (!cert || !key) {
    ZuCheck(cert && key); run->mx.stop(); delete run;
#ifdef __linux__
    swapState = nullptr;
#endif
    return;
  }
  sp.certPath(cert).keyPath(key); cp.caPath(cert);
  auto tlsError = [](ZeException e) {
    ZtString<> message; e.print(message); log_("# TLS transport: ", message);
  };
  sp.errorFn(tlsError); cp.errorFn(tlsError);
#endif
  bool si = run->server.init(ZuMv(sp)), ci = run->client.init(ZuMv(cp));
  ZuCheck(si && ci);
  bool started = run->mx.start(); ZuCheck(started);
  if (!started) { delete run; return; }
  bool ss = si && run->server.start(), cs = ci && run->client.start();
  ZuCheck(ss && cs);
  bool serverClosed = false;
  if (ss && cs) {
    run->server.link = new SwapSrv::Link{&run->server};
    if (stale) run->server.link->txErrorFn(ZiTxErrorFn{[hub = &run->server](ZeException &) {
      if (!hub->rxInvoked()) ZfixTest_FAIL(*hub->state);
      ++hub->state->txErrors;
      // Observe the policy after its complete Rx turn, including any close.
      hub->rxRun([s = hub->state] { s->txError.post(); });
      return false;
    }});
    run->a = new SwapCli::Link{&run->client, true}; run->b = new SwapCli::Link{&run->client};
    run->server.listen();
    bool listening = swapWait(s.listening); ZuCheck(listening && s.port);
    auto connect = [&s](SwapCli::Link *link) {
      ZfixTest::connect(link, s.port);
    };
    if (listening && s.port) {
      connect(run->a.ptr());
      bool aReady = swapWait(s.clientReady) && swapWait(s.serverReady); ZuCheck(aReady);
      if (aReady) {
	if (late) {
	  run->server.beginClose();
	  bool held = swapWait(s.cleanupHeld); ZuCheck(held);
	}
	if (protect) {
	  s.protectNext = 1; run->server.link->write(HeldWire);
	  bool protectedRecord = swapWait(s.protectedRecord); ZuCheck(protectedRecord);
	}
#ifdef Zfix_TEST_TLS
	auto oldStream = writer<true>(*run->server.link);
	if (stale) oldStream << Wire;
#endif
	connect(run->b.ptr());
	if (protect) {
	  ZuCheck(swapWait(s.candidate) && s.associated.trywait() != 0);
	  s.protectRelease.post();
	  ZuCheck(swapWait(s.associated));
	}
	bool bReady = false;
	if (refuse) {
	  serverClosed = swapWait(s.serverClosed); ZuCheck(serverClosed);
	  ZuCheck(s.connectedClients.load_() == 1 && s.connectedServers.load_() == 1);
	} else {
	  bReady = swapWait(s.clientReady) && swapWait(s.serverReady); ZuCheck(bReady);
	}
	bool oldClosed = swapWait(s.oldClosed); ZuCheck(oldClosed);
#ifdef Zfix_TEST_TLS
	if (stale && bReady) {
	  ZuCheck(!oldStream.flush());
	  ZuCheck(swapWait(s.txError) && s.txErrors.load_() == 1);
	}
#endif
	ZuCheck(!s.shutdowns.load_()); // actual old server fd never used graceful shutdown
	if (refuse) {
	  run->server.release();
	  bool retired = swapWait(s.oldRetired); ZuCheck(retired);
	  ZuCheck(!s.staleCloses.load_());
	} else if (bReady && oldClosed) {
	  unsigned half = (sizeof(Wire) - 1)/2;
	  run->b->write({Wire, half});
	  bool prefix = swapWait(s.prefix); ZuCheck(prefix);
	  run->server.release();
	  bool retired = swapWait(s.oldRetired); ZuCheck(retired);
	  ZuCheck(!s.staleCloses.load_());
	  if (prefix && retired) {
	    run->b->write({Wire + half, unsigned((sizeof(Wire) - 1)) - half});
	    bool response = swapWait(s.response); ZuCheck(response && s.replies.load_() == 1);
	  }
	}
      }
    }
  }
  if (protect) s.protectRelease.post();
  run->server.release();
  if (run->a) run->a->disconnect();
  if (run->b) run->b->disconnect();
  if (run->a) ZuCheck(swapWait(s.clientClosed));
  if (run->b) ZuCheck(swapWait(s.clientClosed));
  if (run->server.link && !serverClosed) ZuCheck(swapWait(s.serverClosed));
  if (cs) run->client.stop([&s](bool ok) { if (!ok) ZfixTest_FAIL(s); s.clientStopped.post(); });
  if (ss) run->server.stop([&s](bool ok) { if (!ok) ZfixTest_FAIL(s); s.serverStopped.post(); });
  bool clientStopped = !cs || swapWait(s.clientStopped);
  bool serverStopped = !ss || swapWait(s.serverStopped);
  ZuCheck(clientStopped && serverStopped);
  ZuCheck(!s.errors.load_() && s.replies.load_() == unsigned(!refuse) && !s.staleCloses.load_());
  ZuCheck(s.connectedClients.load_() == (refuse ? 1U : 2U) &&
    s.connectedServers.load_() == (refuse ? 1U : 2U));
  ZuCheck(s.closed.load_() == 2 && !s.shutdowns.load_());
  if (!clientStopped || !serverStopped) {
    // Do not destroy a still-running native owner to conceal broken accounting.
    // The final scope reports failure before main terminates this reproducer.
    log("# native replacement physical accounting did not drain");
    swapUndrained = true; return;
  }
  run->client.final(); run->server.final(); run->mx.stop();
  run->a = nullptr; run->b = nullptr; run->server.link = nullptr;
#ifdef __linux__
  swapState = nullptr;
#endif
  delete run;
}

#if defined(__linux__) && !defined(Zfix_TEST_TLS)
// A raw peer deliberately does not consume A's output. B must still acquire
// an independent socket send context after an actual kernel EAGAIN on A.
static void partialReplacement()
{
  ZuTestScopeRT("partialReplacement");
  auto run = new SwapRun;
  auto &s = run->state;
  s.checkLate = true;
  TestState writes;
  sendState = &writes; swapState = &s;
  Net::ServerParams sp{&run->mx, "3", "4"};
  Net::ClientParams cp{&run->mx, "3", "4"};
  bool si = run->server.init(ZuMv(sp)), ci = run->client.init(ZuMv(cp));
  ZuCheck(si && ci);
  bool started = run->mx.start(); ZuCheck(started);
  if (!started) { sendState = nullptr; swapState = nullptr; delete run; return; }
  bool ss = si && run->server.start(), cs = ci && run->client.start();
  ZuCheck(ss && cs);
  int raw = -1;
  if (ss && cs) {
    run->server.link = new SwapSrv::Link{&run->server};
    run->b = new SwapCli::Link{&run->client};
    run->server.listen();
    bool listening = swapWait(s.listening); ZuCheck(listening && s.port);
    if (listening && s.port) {
      raw = socket(AF_INET, SOCK_STREAM, 0); ZuCheck(raw >= 0);
      int size = 4096;
      bool tuned = raw >= 0 && !setsockopt(raw, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
      ZuCheck(tuned);
      sockaddr_in addr{};
      addr.sin_family = AF_INET; addr.sin_port = htons(s.port);
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      bool connected = tuned &&
	!::connect(raw, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
      ZuCheck(connected);
      bool aReady = connected && swapWait(s.serverReady); ZuCheck(aReady);
      if (aReady) {
	run->server.rxRun([&server = run->server, &writes] {
	  int size = 4096;
	  if (setsockopt(server.link->cxn()->info().socket, SOL_SOCKET,
	      SO_SNDBUF, &size, sizeof(size))) { ZfixTest_FAIL(*server.state); return; }
	  writes.watch = 1;
	  server.txRun([link = server.link, &writes] {
	    auto packet = makePacket(200 * 1024);
	    auto output = writer(*link); output << packet->cspan();
	    if (!output.flush()) ZfixTest_FAIL(*link->app()->state);
	    writes.ready.post();
	  });
	});
	bool blocked = swapWait(writes.blocked); ZuCheck(blocked && writes.wouldBlock.load_());
	bool submitted = swapWait(writes.ready); ZuCheck(submitted);
	if (blocked && submitted) {
	  run->b->connect("127.0.0.1", s.port);
	  bool bReady = swapWait(s.clientReady) && swapWait(s.serverReady); ZuCheck(bReady);
	  bool oldClosed = swapWait(s.oldClosed); ZuCheck(oldClosed);
	  run->server.release();
	  bool retired = swapWait(s.oldRetired); ZuCheck(retired);
	  ZuCheck(swapWait(s.lateChecked));
	  if (bReady && oldClosed && retired) {
	    run->b->write(Wire);
	    bool response = swapWait(s.response); ZuCheck(response && s.replies.load_() == 1);
	  }
	}
      }
    }
  }
  run->server.release();
  if (raw >= 0) ::close(raw);
  if (run->b) { run->b->disconnect(); ZuCheck(swapWait(s.clientClosed)); }
  if (run->server.link) ZuCheck(swapWait(s.serverClosed));
  if (cs) run->client.stop([&s](bool ok) { if (!ok) ZfixTest_FAIL(s); s.clientStopped.post(); });
  if (ss) run->server.stop([&s](bool ok) { if (!ok) ZfixTest_FAIL(s); s.serverStopped.post(); });
  bool clientStopped = !cs || swapWait(s.clientStopped);
  bool serverStopped = !ss || swapWait(s.serverStopped);
  ZuCheck(clientStopped && serverStopped);
  ZuCheck(!s.errors.load_() && !s.staleCloses.load_() && !s.shutdowns.load_());
  if (!clientStopped || !serverStopped) { swapUndrained = true; return; }
  run->client.final(); run->server.final(); run->mx.stop();
  run->b = nullptr; run->server.link = nullptr;
  sendState = nullptr; swapState = nullptr; delete run;
}

// Hold the real syscall, reset its actual peer, and associate B on independent
// I/O Rx before A's kernel error is delivered to the native send callback.
static void resetTxPolicy()
{
  ZuTestScopeRT("resetTxPolicy");
  auto run = new SwapRun;
  auto &s = run->state;
  TestState writes;
  sendState = &writes; swapState = &s;
  Net::ServerParams sp{&run->mx, "3", "4"};
  bool initialized = run->server.init(ZuMv(sp));
  ZuCheck(initialized);
  bool started = run->mx.start(); ZuCheck(started);
  if (!started) { sendState = nullptr; swapState = nullptr; delete run; return; }
  bool active = initialized && run->server.start(); ZuCheck(active);
  int a = -1, b = -1;
  if (active) {
    run->server.link = new SwapSrv::Link{&run->server};
    run->server.link->txErrorFn(ZiTxErrorFn{[&s](ZeException &) {
      ++s.txErrors; s.txError.post(); return false;
    }});
    run->server.listen();
    bool listening = swapWait(s.listening); ZuCheck(listening && s.port);
    auto connectRaw = [&s] {
      int fd = socket(AF_INET, SOCK_STREAM, 0);
      if (fd < 0) return fd;
      sockaddr_in addr{};
      addr.sin_family = AF_INET; addr.sin_port = htons(s.port);
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr))) {
	::close(fd); return -1;
      }
      return fd;
    };
    if (listening && s.port) {
      a = connectRaw(); ZuCheck(a >= 0);
      bool aReady = a >= 0 && swapWait(s.serverReady); ZuCheck(aReady);
      if (aReady) {
	writes.holdSocket = s.oldSocket.load_();
	run->server.link->write();
	bool held = swapWait(writes.held); ZuCheck(held);
	if (held) {
	  linger reset{1, 0};
	  bool lingered = !setsockopt(a, SOL_SOCKET, SO_LINGER, &reset, sizeof(reset));
	  ZuCheck(lingered);
	  ::close(a); a = -1;
	  // Observe the real reset on independent I/O Rx before allowing the
	  // held I/O Tx syscall to see its actual kernel error.
	  ZuCheck(swapWait(writes.peerReset));
	  b = connectRaw(); ZuCheck(b >= 0);
	  bool bReady = b >= 0 && swapWait(s.serverReady); ZuCheck(bReady);
	  writes.release.post();
	  bool error = swapWait(s.txError); ZuCheck(error && writes.socketErrors.load_() == 1);
	  bool oldClosed = swapWait(s.oldClosed); ZuCheck(oldClosed);
	  run->server.release();
	  bool retired = swapWait(s.oldRetired); ZuCheck(retired);
	  if (bReady && error && oldClosed && retired) {
	    timeval timeout{5, 0};
	    ZuCheck(!setsockopt(b, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)));
	    ZuCheck(::send(b, Wire, sizeof(Wire) - 1, MSG_NOSIGNAL) ==
	      ssize_t(sizeof(Wire) - 1));
	    ZtArray<uint8_t, ZtArrayHeapID<"Zfix.TransportSwap.Response">> response;
	    response.length((sizeof(Wire) - 1));
	    unsigned received = 0;
	    while (received < response.length()) {
	      auto n = ::recv(b, response.data() + received, response.length() - received, 0);
	      if (n < 0 && errno == EINTR) continue;
	      if (n <= 0) break;
	      received += unsigned(n);
	    }
	    ZuCheck((received == response.length() &&
	      ZuCSpan{response.data(), response.length()} == ZuCSpan{Wire}));
	  }
	}
      }
    }
  }
  writes.release.post(); run->server.release();
  if (a >= 0) ::close(a);
  if (b >= 0) ::close(b);
  if (run->server.link) ZuCheck(swapWait(s.serverClosed));
  if (active) run->server.stop([&s](bool ok) {
    if (!ok) ZfixTest_FAIL(s);
    s.serverStopped.post();
  });
  bool stopped = !active || swapWait(s.serverStopped); ZuCheck(stopped);
  ZuCheck(!s.errors.load_() && !s.staleCloses.load_() && !s.shutdowns.load_() &&
    s.connectedServers.load_() == 2 && s.txErrors.load_() == 1 &&
    writes.socketErrors.load_() == 1);
  if (!stopped) { swapUndrained = true; return; }
  if (initialized) run->server.final();
  run->mx.stop(); run->server.link = nullptr;
  sendState = nullptr; swapState = nullptr; delete run;
}
#endif

int main(int argc, char **argv) {
  parse(argc, argv); ZuTestMain();
  ZuTestCall(loopback, "single", 1);
  ZuTestCall(loopback, "multiple", 3);
  // TLS plaintext records are bounded at 2^14 bytes: cross two boundaries.
  ZuTestCall(loopback, "records", 2, 2 * (1U << 14) + 1);
#if defined(__linux__) && !defined(Zfix_TEST_AFXDP)
  // Bound both FIX field size and wire retention while exceeding socket space.
  ZuTestCall(loopback, "partial", 1, 200 * 1024, true);
  ZuTestCall(loopback, "partialClose", 1, 200 * 1024, true, true);
#endif
  ZuTestCall(replacement);
  ZuTestCall(replacement, true);
#ifdef Zfix_TEST_TLS
  ZuTestCall(replacement, true, true);
  ZuTestCall(replacement, false, false, false, true);
#endif
  ZuTestCall(replacement, false, false, true);
#if defined(__linux__) && !defined(Zfix_TEST_TLS) && !defined(Zfix_TEST_AFXDP)
  ZuTestCall(partialReplacement);
  ZuTestCall(resetTxPolicy);
#endif
  if (swapUndrained) { std::cout << std::flush; std::cerr << std::flush; _Exit(1); }
  return 0;
}

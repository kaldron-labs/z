//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// HTTP native transport trait and public configuration contract

#include "ZhttpTestAllocator.hh"

#include <string.h>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>

#include <zof/ZmSingleton.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZiResolver.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZiTxStream.hh>

#include <zof/Zquic.hh>

#include <zof/ZhttpClient.hh>
#include <zof/ZhttpDiscovery.hh>
#include <zof/ZhttpServer.hh>
#include <zof/ZhttpTransport.hh>
#include "../src/ZhttpServerImpl.hh"
#include "../src/ZhttpH2Hub.hh"
#include "ZhttpTestUtil.hh"

#include <zof/ZuTestUtil.hh>
using namespace ZuTestUtil;
namespace ZhttpContractTCP_ {

struct DrainApp {
  using Task = ZmFn<void(), ZmFnHeapID<"Zhttp.Test.DrainTask">>;
  using Tasks = ZtArray<Task, ZtArrayHeapID<"Zhttp.Test.DrainTasks">>;

  Tasks	posts;

  DrainApp *mx() { return this; }
  unsigned rxThread() const { return 0; }
  template <typename L> void txRun(L &&fn) { ZuFwd<L>(fn)(); }
  template <typename L> void run(L &&fn, unsigned) {
    posts.push(Task{ZuFwd<L>(fn)});
  }
  void deliver() {
    auto pending = ZuMv(posts);
    posts.init_();
    for (auto &fn : pending) {
      auto task = ZuMv(fn);
      task();
    }
  }
};

struct DrainBase : ZmPolymorph {
  DrainApp *application;

  DrainBase(DrainApp *app) : application{app} { }
  DrainApp *app() { return application; }
};
struct DrainLink;
using DrainProtocol = Zhttp::Transport_::TCPProtocol<
  DrainBase, DrainLink, Zhttp::Transport_::Traits<Zhttp::TCP>>;
struct DrainLink : ZmHeap<DrainLink>, DrainProtocol {
  friend inline ZuStringT<"Zhttp.Test.DrainLink"> ZmHeapID(DrainLink *);
  unsigned drained = 0, notified = 0, peers = 0;

  using DrainProtocol::DrainProtocol;
  void tcpDrained() { ++drained; }
};

void drainBatches()
{
  ZuTestScopeRT(drainBatches);
  using Header = Zhttp::Transport_::TCPHeader;
  using Alloc = Zi::IOBufBuiltinAllocator<
    Zi::IOBufType::App, Header, Zhttp::Transport_::H1BufSize, ZiIOBuf_DefltAlign,
    ZuStringT<"Zhttp.Test.DrainHeader">, Zhttp::Transport_::H1BufMax>;
  DrainApp app;
  ZmRef<DrainLink> link = new DrainLink{&app};
  // Two Tx drain batches precede either Rx delivery. Each callback belongs
  // only to its own batch, even while the previous batch still owns storage.
  for (unsigned i = 0; i < 2; ++i) {
    ZmRef<Header> header = ZhttpTest::Allocator<Alloc>::get()->allocBuf();
    header->link = ZmRef<ZmPolymorph>{link.ptr()};
    header->endIO();
    header->appTerminal = true;
    ZuCheckRT(header->posts == 1);
    link->registerTCP(header.ptr());
    link->drainTCP(i == 0, [](ZmRef<DrainLink> link, bool peer) {
      ZuCheckRT(bool(link));
      if (!link) return;
      ++link->notified;
      link->peers += peer;
    });
    link->ackTCP(ZuMv(header));
  }
  ZuCheckRT(link->drained == 2 && !link->notified && app.posts.length() == 2);
  app.deliver();
  ZuCheckRT(link->notified == 2 && link->peers == 1);
  ZuCheckRT(link->refCount() == 1 && !app.posts.length());
}

struct CleanupApp {
  ZmSemaphore		done;
  ZiMultiplex		*multiplex;
  ZmAtomic<unsigned>	destroyed = 0;
  ZmAtomic<unsigned>	closedTx = 0;
  ZmAtomic<unsigned>	notified = 0;

  ZiMultiplex *mx() { return multiplex; }
  unsigned rxThread() const { return 3; }
  template <typename L> void txRun(L &&fn) {
    multiplex->run(ZuFwd<L>(fn), 4);
  }
};
struct CleanupBase : ZmPolymorph {
  CleanupApp *application;
  CleanupBase(CleanupApp *app) : application{app} { }
  CleanupApp *app() { return application; }
};
struct CleanupLink;
using CleanupProtocol = Zhttp::Transport_::TCPProtocol<
  CleanupBase, CleanupLink, Zhttp::Transport_::Traits<Zhttp::TCP>>;
struct CleanupLink : ZmHeap<CleanupLink>, CleanupProtocol {
  friend inline ZuStringT<"Zhttp.Test.CleanupLink"> ZmHeapID(CleanupLink *);
  using CleanupProtocol::CleanupProtocol;
  void tcpDrained() { }
};
struct CleanupCxn : ZmHeap<CleanupCxn>, ZiConnection {
  friend inline ZuStringT<"Zhttp.Test.CleanupCxn"> ZmHeapID(CleanupCxn *);
  ZmRef<CleanupLink> link;

  CleanupCxn(ZiMultiplex *mx, ZmRef<CleanupLink> link_) :
    ZiConnection{mx, ZiCxnInfo{.type = ZiCxnType::TCPOut}},
    link{ZuMv(link_)} { }
  ~CleanupCxn() {
    link->app()->closedTx = txContext().closed();
    link->app()->destroyed = 1;
  }
  void connected(ZiRxContext &) override { }
  void disconnected(bool) override { }
};

struct CleanupBarriers : ZmObject, ZmHeap<CleanupBarriers> {
  friend inline ZuStringT<"Zhttp.Test.CleanupBarriers"> ZmHeapID(CleanupBarriers *);
  ZmSemaphore entered, release, queued, txBarrier, rxBarrier;
};

void cleanupDrain()
{
  ZuTestScopeRT(cleanupDrain);
  ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &params) { params.nThreads(4); })
    .rxThread(1).txThread(2)};
  CleanupApp app{.multiplex = &mx};
  bool started = mx.start();
  ZuCheckRT(started);
  if (!started) return;
  ZmRef<CleanupBarriers> barriers = new CleanupBarriers;
  mx.txRun([barriers] {
    barriers->entered.post();
    barriers->release.wait();
  });
  bool blocked = barriers->entered.timedwait(Zm::now(5)) == 0;
  ZuCheckRT(blocked);
  if (!blocked) { barriers->release.post(); mx.stop(); return; }

  ZmRef<CleanupLink> link = new CleanupLink{&app};
  ZmRef<ZiConnection> cxn = new CleanupCxn{&mx, link};
  app.txRun([link, cxn = ZuMv(cxn), barriers]() mutable {
    link->cleanupTCP_(ZuMv(cxn));
    link->drainTCP(false, [](ZmRef<CleanupLink> link, bool) {
      auto app = link->app();
      app->notified = 1;
      app->done.post();
    });
    barriers->queued.post();
  });
  bool submitted = barriers->queued.timedwait(Zm::now(5)) == 0;
  ZuCheckRT(submitted);
  app.txRun([barriers] { barriers->txBarrier.post(); });
  bool checkedTx = barriers->txBarrier.timedwait(Zm::now(5)) == 0;
  mx.run([barriers] { barriers->rxBarrier.post(); }, app.rxThread());
  bool checkedRx = barriers->rxBarrier.timedwait(Zm::now(5)) == 0;
  // Even an empty physical cleanup must hold the hub's stop notification.
  ZuCheckRT(checkedTx && checkedRx && !app.notified.load_());
  barriers->release.post();
  bool drained = app.done.timedwait(Zm::now(5)) == 0;
  ZuCheckRT(drained && app.destroyed.load_() && !app.closedTx.load_());
  mx.run([barriers] { barriers->rxBarrier.post(); }, app.rxThread());
  bool settled = barriers->rxBarrier.timedwait(Zm::now(5)) == 0;
  ZuCheckRT(settled && link->refCount() == 1);
  mx.stop();
}

struct Tx : ZiTxStream<Tx> {
  ZuDerive(Wire, (ZtString<ZtStringHeapID<"Zhttp.Contract.TCPWire">>));

  Wire	wire;
  bool	reject = false;

  Tx() : ZiTxStream<Tx>{128, 0, 0} { }
  ZmRef<ZiIOBuf> allocBuf_(unsigned) {
    ZmRef<ZiIOBuf> buffer = ZhttpTest::Allocator<Zhttp::BodyBufAlloc>::get()->allocBuf();
    return buffer;
  }
  bool appendBuf(ZmRef<ZiIOBuf> buf) {
      if (!this->flush() || !buf) return false;
    if (reject) return false;
    wire << buf->cspan();
    return true;
  }
  bool sendBuf_(ZmRef<ZiIOBuf> buffer, Zi::SendFlags::T flags) {
    if (flags & Zi::SendFlags::Finish()) return false;
    if (reject) return false;
    wire << buffer->cspan();
    return true;
  }
};
const Zhttp::WriterOps &writerOps() {
  static constexpr Zhttp::WriterOps ops{
    [](void *p, ZuBSpan v) { *static_cast<Tx *>(p) << v; },
    [](void *p, const Zhttp::BufferPrint &v) { *static_cast<Tx *>(p) << v; },
    [](void *p, ZmRef<ZiIOBuf> v) { *static_cast<Tx *>(p) << ZuMv(v); },
    [](void *p) { return static_cast<Tx *>(p)->flush(); },
    [](const void *p) { return static_cast<const Tx *>(p)->failed(); },
    [](const void *) -> uint64_t { return 0; },
    [](const void *p) { return static_cast<const Tx *>(p)->maxSize(); },
    [](const void *p) { return static_cast<const Tx *>(p)->headRoom(); },
    [](const void *p) { return static_cast<const Tx *>(p)->tailRoom(); },
    [](void *p, unsigned head) { return static_cast<Tx *>(p)->allocBuf(head); },
    [](void *p, unsigned n) { return static_cast<Tx *>(p)->reserve(n); },
    [](void *p, unsigned n) { static_cast<Tx *>(p)->commit(n); },
    [](void *p, ZmRef<ZiIOBuf> buf) {
      return static_cast<Tx *>(p)->appendBuf(ZuMv(buf));
    }};
  return ops;
}
void writer() {
  ZuTestScope(writer);
  Tx tx;
  {
    Zhttp::Writer out{&tx, writerOps()};
    ZuCHECK(out.reserve(3), "reserve a direct pooled output span");
    memcpy(out.span().data(), "abc", 3);
    out.commit(3);
    out << ZuCSpan{"def"};
    ZuCHECK(out.flush() && tx.wire == "abcdef", "span commits preserve append order");
    tx.reject = true;
    out << 'x';
    ZuCHECK(!out.flush() && out.failed(), "flush propagates sticky transport failure");
    out << "ignored";
    ZuCHECK(!out.flush() && tx.wire == "abcdef", "failed writer emits no later bytes");
  }
  Tx prefix;
  {
    Zhttp::Writer out{&prefix, writerOps()};
    out << "prefix";
    ZuCHECK(!out.reserve(129) && out.failed(), "contiguous admission retains existing bound");
  }
  ZuCHECK(prefix.wire == "prefix", "destructor preserves the accepted prefix");
}

struct Offset { uint64_t padding = 1; };
struct Response : Offset, ZmObject, Zhttp::ResBuilder {
  unsigned *destroyed = nullptr;

  ~Response() { ++*destroyed; }
};
using Responses = Zhttp::ResponseQ<Response, ZuStringT<"Zhttp.Test.ContractRes">>;
void intrusive() {
  ZuTestScope(intrusive);
  unsigned destroyed = 0;
  ZmRef<Responses::Node> node = new Responses::Node;
  node->destroyed = &destroyed;
  auto actual = node.ptr();
  auto record = Zhttp::bindResponse(ZuMv(node),
    Zhttp::CatalogData<Zhttp::DefltHdrCatalog>::configure());
  ZuCHECK(record->ctx == actual, "erased response retains the actual allocation address");
  {
    auto copy = record;
    record.reset();
    ZuCHECK(!destroyed && copy->ctx == actual, "intrusive copies pin adjusted nodes");
  }
  ZuCHECK(destroyed == 1, "last erased reference destroys the actual node once");
}

struct Context { unsigned starts = 0, complete = 0; };
struct Parser : Zhttp::Parser {
  Context *context = nullptr;
  static inline unsigned constructs = 0, destroys = 0;

  Parser() { ++constructs; }
  ~Parser() { ++destroys; }
  void init(Context &value) { context = &value; ++value.starts; }
  void complete(Zhttp::Channel *, bool) { ++context->complete; }
  void reset() { context = nullptr; }
};
void parser() {
  ZuTestScope(parser);
  Context first, second;
  auto binding = Zhttp::TypedParser<Parser, Context>::create(
    Zhttp::CatalogData<Zhttp::DefltHdrCatalog>::configure());
  binding.init(&first, 1024);
  binding.complete(nullptr, true);
  binding.reset();
  binding.init(&second, 1024);
  binding.complete(nullptr, true);
  binding.reset();
  ZuCHECK(Parser::constructs == 1 && !Parser::destroys,
    "message completion reuses the actual parser owner");
  ZuCHECK(first.starts == 1 && first.complete == 1 &&
    second.starts == 1 && second.complete == 1, "callbacks use the current message context");
  binding.destroy();
  ZuCHECK(Parser::destroys == 1, "owner shutdown destroys the parser once");
}
}
using namespace ZuTestUtil;

namespace ZhttpTransportContractTest_ {

ZuDerive(BodyData, (ZtString<ZtStringHeapID<"Zhttp.Contract.BodyData">>));

using TCP = Zhttp::Transport_::Traits<Zhttp::TCP>;
using TLS = Zhttp::Transport_::Traits<Zhttp::TLS>;
using QUIC = Zhttp::Transport_::Traits<Zhttp::QUIC>;

struct Rx { };
struct Tx { };

struct BodyTx : public ZiTxStream<BodyTx> {
  using Base = ZiTxStream<BodyTx>;

  BodyTx(unsigned, unsigned, unsigned);

  ZmRef<ZiIOBuf> allocBuf_(unsigned);
  bool sendBuf_(ZmRef<ZiIOBuf>, Zi::SendFlags::T flags);
};

using BodyRx = Zhttp::BodyRx::Stream;

struct Frame {
  int64_t operator ()(ZuSpan<uint8_t>) const;
};
struct Data {
  void operator ()(ZuSpan<uint8_t>) const;
};

template <typename Stream, typename = void>
struct HasBodyTx : public ZuFalse { };
template <typename Stream>
struct HasBodyTx<Stream, decltype(
  ZuDeclVal<Stream &>() << ZuDeclVal<ZuBSpan>(),
  ZuDeclVal<Stream &>().flush(), void())> : public ZuTrue { };

template <typename Stream, typename = void>
struct HasFinalSend : public ZuFalse { };
template <typename Stream>
struct HasFinalSend<Stream, decltype(
  ZuDeclVal<Stream &>().sendBuf_(
    ZuDeclVal<ZmRef<ZiIOBuf>>(), ZuDeclVal<Zi::SendFlags::T>()),
  void())> : public ZuTrue { };

template <typename Stream, typename = void>
struct HasBodyRx : public ZuFalse { };
template <typename Stream>
struct HasBodyRx<Stream, decltype(
  ZuDeclVal<Stream &>().consume(Frame{}, Data{}),
  ZuDeclVal<Stream &>().empty(),
  ZuDeclVal<Stream &>().length(),
  void())> : public ZuTrue { };

struct MuxTx {
  BodyTx body();
  BodyTx body(uint64_t);
};

template <int Version> struct LinkTx;
template <> struct LinkTx<Zhttp::Version::H1> {
  BodyTx &txStream();
};
template <> struct LinkTx<Zhttp::Version::H2> {
  MuxTx &txStream();
};
template <> struct LinkTx<Zhttp::Version::H3> {
  BodyTx &txStream();
};

template <typename Profile>
struct BodyLink : public LinkTx<Profile::HTTPVersion> {
  BodyRx rxBody();
};

template <typename Message>
struct BodyBuilder :
  public Zhttp::Builder,
  public Message::template Request<
    BodyBuilder<Message>, true, false> {
  const Zhttp::CatalogView *fieldCatalog =
    &Zhttp::CatalogData<HdrCatalog>::configure();

  void fields(Zhttp::FieldOutput &out) {
    using B = ZuDecay<decltype(*this)>;
    Zhttp::BuilderFields<B> adapter{this, fieldCatalog};
    adapter.fields(out);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  bool streamResponse() const { return false; }

  using Base = Message::template Request<
    BodyBuilder, true, false>;
  using HdrCatalog = Zhttp::DefltHdrCatalog;
  using Base::body;
  uint64_t contentLength() const { return 1; }
};

template <typename Link, typename Builder, typename = void>
struct HasLinkBody : public ZuFalse { };
template <typename Link, typename Builder>
struct HasLinkBody<Link, Builder, decltype(
  ZuDeclVal<Builder &>().body(ZuDeclVal<Link &>().txStream()),
  ZuDeclVal<Link &>().rxBody(), void())> : public ZuTrue { };

template <typename Profile>
using ProfileBuilder =
  BodyBuilder<Zhttp::MessageTraits<Profile>>;

struct SyntheticProfile {
  enum {
    HTTPVersion = Zhttp::Version::H2,
    Multiplexed = true
  };
};
struct SyntheticTraits {
  using Transport = void;
  enum {
    HTTPVersion = Zhttp::Version::H2,
    Multiplexed = true
  };
};
using SyntheticMessage =
  Zhttp::MessageTraits<SyntheticProfile, SyntheticTraits>;
using SyntheticBuilder = BodyBuilder<SyntheticMessage>;

struct ReqWithoutEvents : public Zhttp::ReqBuilder { };
struct ReqWithSelected : public Zhttp::ReqBuilder {
  void selected(
    const Zhttp::Endpoint *, uint64_t, uint64_t, unsigned, unsigned,
    Zhttp::Transport::T, Zhttp::Version::T);
};

ZuAssert(!Zhttp::HasReqSelected<ReqWithoutEvents>{});
ZuAssert(!Zhttp::HasReqCompleted<ReqWithoutEvents>{});
ZuAssert(Zhttp::HasReqSelected<ReqWithSelected>{});
ZuAssert(!Zhttp::HasReqCompleted<ReqWithSelected>{});

ZuAssert(HasBodyTx<BodyTx>{});
ZuAssert(HasFinalSend<BodyTx>{});
ZuAssert(HasBodyRx<BodyRx>{});
ZuAssert((HasLinkBody<
  BodyLink<Zhttp::H1TCP>, ProfileBuilder<Zhttp::H1TCP>>{}));
ZuAssert((HasLinkBody<
  BodyLink<Zhttp::H1TLS>, ProfileBuilder<Zhttp::H1TLS>>{}));
ZuAssert((HasLinkBody<
  BodyLink<Zhttp::H2TLS>, ProfileBuilder<Zhttp::H2TLS>>{}));
ZuAssert((HasLinkBody<
  BodyLink<Zhttp::H3QUIC>, ProfileBuilder<Zhttp::H3QUIC>>{}));
ZuAssert(SyntheticMessage::Multiplexed);
ZuAssert((HasLinkBody<
  BodyLink<SyntheticProfile>, SyntheticBuilder>{}));

template <typename Profile, typename = void>
struct HasProfileTraits : public ZuFalse { };
template <typename Profile>
struct HasProfileTraits<Profile,
  decltype(sizeof(Zhttp::NativeTraits<Profile>), void())> : public ZuTrue { };

using Invalid =
  Zhttp::Profile<Zhttp::QUIC, Zhttp::Version::H1>;
ZuAssert(Zhttp::IsProfile<Zhttp::H1TCP>{});
ZuAssert(Zhttp::IsProfile<Zhttp::H1TLS>{});
ZuAssert(Zhttp::IsProfile<Zhttp::H2TLS>{});
ZuAssert(Zhttp::IsProfile<Zhttp::H3QUIC>{});
ZuAssert(!Zhttp::IsProfile<Invalid>{});
ZuAssert(HasProfileTraits<Zhttp::H1TCP>{});
ZuAssert(!HasProfileTraits<Invalid>{});

struct Link {
  Tx txStream() { return {}; }
  int process(Rx &) { return 0; }
  void connected(Zhttp::ConnectedInfo) { }
  void disconnected(bool) { }
};

ZuAssert(Zhttp::Transport_::HasTxStream<Link>{});
ZuAssert((Zhttp::Transport_::HasProcess<Link, Rx>{}));
ZuAssert((Zhttp::Transport_::HasConnected<
  Link, Zhttp::ConnectedInfo>{}));
ZuAssert(Zhttp::Transport_::HasDisconnected<Link>{});
using Contract =
  Zhttp::Transport_::LinkContract<Link, Rx, Zhttp::ConnectedInfo>;
ZuAssert(sizeof(Contract) == 1);

using TxBufAlloc =
  Zi::IOBufBuiltinAllocator<
    Zi::IOBufType::App, Zhttp::Transport_::TxBufNode, 64, ZiIOBuf_DefltAlign,
    ZuStringT<"Zhttp.Contract.TxBuf">, 256>;

struct AppLink {
  ZuDerive(Wire, (ZtString<ZtStringHeapID<"Zhttp.Contract.StreamWire">>));

  Wire		wire;
  unsigned	handoffs = 0;
  unsigned	ends = 0;
  unsigned	resets = 0;
  bool		localCap = true;
  bool		peerCap = false;

  struct Tx : public ZiTxStream<Tx> {
    using Base = ZiTxStream<Tx>;

    AppLink	*link;

    Tx(AppLink &link_) : Base{64, 0, 0}, link{&link_} { }
    Tx(Tx &&) = default;
    Tx &operator =(Tx &&) = default;

    ~Tx() { this->flush(); }

    ZmRef<ZiIOBuf> allocBuf_(unsigned headRoom) {
      ZmRef<ZiIOBuf> buf = ZhttpTest::Allocator<TxBufAlloc>::get()->allocBuf();
      buf->skip += headRoom;
      buf->length = 0;
      return buf;
    }
    bool appendBuf(ZmRef<ZiIOBuf> buf) {
      if (!this->flush() || !buf) return false;
      ++link->handoffs;
      link->wire << buf->cspan();
      return true;
    }
    bool sendBuf_(ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
      if (flags & Zi::SendFlags::Finish()) return false;
      ++link->handoffs;
      link->wire << buf->cspan();
      return true;
    }
  };

  bool streamLocalCap() const { return localCap; }
  bool streamPeerCap() const { return peerCap; }
  template <typename L>
  void streamTx(L &&l) {
    Tx tx{*this};
    ZuFwd<L>(l)(tx);
  }
  void streamTxEnd() { ++ends; }
  void streamTxReset() { ++resets; }

};

struct StreamConsumer {
  ZuDerive(Data, (ZtString<ZtStringHeapID<"Zhttp.Contract.StreamData">>));

  Data		data;
  unsigned	calls = 0;
  unsigned	peerEnds = 0;
  unsigned	errors = 0;
  int		result = 1;

  template <typename Stream, typename Rx>
  int process(Stream, Rx &rx) {
    ++calls;
    Zhttp::bodyEach(rx,
      [this](ZuSpan<uint8_t> span) { data << span; });
    return result;
  }
  template <typename Stream>
  void peerEnd(Stream) { ++peerEnds; }
  template <typename Stream>
  void error(Stream) { ++errors; }
};

using AppStream = Zhttp::Stream<AppLink>;
using Dispatch = Zhttp::StreamDispatch<AppLink, StreamConsumer>;
ZuAssert(sizeof(AppStream) == sizeof(void *));
ZuAssert(sizeof(Dispatch) == sizeof(void *) * 2);

struct TxLink {
  ZuDerive(Wire, (ZtString<ZtStringHeapID<"Zhttp.Contract.Wire">>));

  Wire		wire;
  unsigned	finishes = 0;
  unsigned	sends = 0;
  unsigned	rejectAt = 0;

  struct Stream : public ZiTxStream<Stream> {
    using Base = ZiTxStream<Stream>;

    TxLink	*link;

    Stream(TxLink &link_) : Base{64, 0, 0}, link{&link_} { }
    Stream(Stream &&) = default;
    Stream &operator =(Stream &&) = default;

    ~Stream() { this->flush(); }

    ZmRef<ZiIOBuf> allocBuf_(unsigned headRoom) {
      ZmRef<ZiIOBuf> buf = ZhttpTest::Allocator<TxBufAlloc>::get()->allocBuf();
      buf->skip += headRoom;
      buf->length = 0;
      return buf;
    }
    bool appendBuf(ZmRef<ZiIOBuf> buf) {
      if (!this->flush() || !buf) return false;
      if (++link->sends == link->rejectAt) return false;
      link->wire << buf->cspan();
      return true;
    }
    bool sendBuf_(ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
      if (flags & Zi::SendFlags::Finish()) return false;
      if (++link->sends == link->rejectAt) return false;
      link->wire << buf->cspan();
      return true;
    }
  };

  auto transmit(auto &) { return Stream{*this}; }
  auto transmit_(auto &) { return Stream{*this}; }
  void finish() { ++finishes; }
};

struct ContractMessage { enum { ID = Zhttp::Version::H1 }; };

template <typename Tx_>
struct ContractBody {
  Tx_	*tx;
  uint64_t	produced_ = 0;

  template <typename V>
  ContractBody &operator <<(V &&v) {
    *tx << ZuFwd<V>(v);
    ++produced_;
    return *this;
  }
  bool flush() { return tx->flush(); }
  uint64_t produced() const { return produced_; }
  bool valid() const { return tx->valid(); }
};

struct ContractBuilder {
  using Outcome = Zhttp::WriteOutcome::T;

  uint64_t	produced = 0;
  unsigned	emissions = 1;
  unsigned	writerCalls = 0;
  unsigned	beginCalls = 0;
  unsigned	finishCalls = 0;
  Outcome	outcome = Zhttp::WriteOutcome::End;
  bool		writeByte = true;

  template <typename Emit>
  void emitBody(Emit &&emit) {
    for (unsigned i = 0; i < emissions; ++i)
      emit([this](auto &body) {
	++writerCalls;
	if (writeByte) body << 'x';
	return outcome;
      });
  }
  template <typename Tx_>
  bool begin(Tx_ &tx) {
    ++beginCalls;
    tx << 'h';
    return true;
  }
  template <typename Tx_>
  ContractBody<Tx_> body(Tx_ &tx, uint64_t) { return {&tx}; }
  template <typename Tx_>
  void finish(Tx_ &) { ++finishCalls; }
  ContractBuilder &appBuilder() { return *this; }
};

struct ContractOps {
  TxLink	link_;
  uint64_t producedBytes = 0;
  unsigned headerCalls = 0;
  unsigned emptyCalls = 0;
  unsigned failCalls = 0;
  unsigned completeCalls = 0;

  TxLink &link() { return link_; }
  uint64_t fixedBodyMax() const { return 64; }
  uint64_t retainedMax() const { return 4096; }
  void headers() { ++headerCalls; }
  template <bool> void produced(uint64_t n) { producedBytes = n; }
  bool empty(ContractBuilder &) { ++emptyCalls; return true; }
  template <bool> bool fail() { ++failCalls; return false; }
  bool complete(uint64_t) { ++completeCalls; return true; }
};

#ifndef _WIN32
template <typename L>
bool assertionFails(L &&l)
{
  pid_t pid = ::fork();
  if (pid < 0) return false;
  if (!pid) {
    (void)::close(STDERR_FILENO);
    ZuFwd<L>(l)();
    ::_exit(0);
  }
  int status = 0;
  return ::waitpid(pid, &status, 0) == pid &&
    (!WIFEXITED(status) || WEXITSTATUS(status));
}
#endif

struct H2Native {
  bool headerOK = true;
  bool dataOK = true;
  bool endOK = true;
  bool admitOK = true;
  unsigned headers = 0;
  unsigned headerFrames = 0;
  unsigned data = 0;
  unsigned ends = 0;

  H2Native *app() { return this; }
  Zi::IOBufAllocator *txAllocator() const {
    return ZhttpTest::Allocator<TxBufAlloc>::get();
  }
  bool txInvoked() const { return true; }
  // No native writer: H2 must obtain geometry/allocation at the origin.
  static unsigned txMaxSize() { return 64; }
  template <bool> unsigned txHeadRoom() const { return 0; }
  template <bool> unsigned txTailRoom() const { return 0; }
  template <bool> ZmRef<ZiIOBuf> txAllocBuf(Zi::IOBufAllocator *allocator, unsigned headRoom) {
    // Admission can reject a request before any Z heap allocation.
    if (!admitOK) return nullptr;
    ZmRef<ZiIOBuf> buf = allocator->allocBuf();
    buf->skip += headRoom;
    buf->length = 0;
    return buf;
  }
  template <bool>
  unsigned dataMaxSize(uint32_t) const { return 64; }
  template <bool>
  bool peerExtendedConnect() const { return false; }
  bool localExtendedConnect() const { return false; }
  template <bool>
  bool sendHeaders(
    uint32_t, Zhttp::H2_::HeaderFrames frames, bool) {
    ++headers;
    headerFrames += frames.count_();
    return headerOK;
  }
  template <bool>
  bool sendData(uint32_t, Zhttp::H2_::TxFrame) {
    ++data;
    return dataOK;
  }
  template <bool> bool endData(uint32_t) { ++ends; return endOK; }
};

struct CustomValue {
  template <typename S>
  void print(S &s) const { s << "custom"; }

  friend ZuPrintFn ZuPrintType(CustomValue *);
};

struct CustomTarget {
  template <typename S>
  void print(S &s) const { s << "/printable?"; }

  friend ZuPrintFn ZuPrintType(CustomTarget *);
};

struct QueryPath {
  template <typename S>
  void print(S &s) const { s << "/printable"; }

  friend ZuPrintFn ZuPrintType(QueryPath *);
};

using TxHeaderList = ZuTypeList<ZuStringT<"x-custom">, ZuTypeList<>>;
ZhttpHdrCatalogDerive(TxHeaders, TxHeaderList);
ZhttpHdrCatalogImpl(TxHeaders)
using ContentLength = ZuStringT<"content-length">;
using BodySize = ZuStringT<"x-body-size">;
using FixedHeaderList = ZuTypeList<
  ContentLength, ZuTypeList<>, BodySize, ZuTypeList<>>;
ZhttpHdrCatalogDerive(FixedHeaders, FixedHeaderList);
ZhttpHdrCatalogImpl(FixedHeaders)

struct TxBuilder :
  public Zhttp::Builder,
  public Zhttp::H1::Request<
    TxBuilder, true, true> {

  using HdrCatalog = TxHeaders;

  ZuCSpan query = "q=test&page=2";

  bool streamResponse() const { return false; }
  void fields(Zhttp::FieldOutput &out) {
    Zhttp::BuilderFields<TxBuilder> adapter{
      this, &Zhttp::CatalogData<HdrCatalog>::configure()};
    adapter.fields(out);
  }
  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  using Base = Zhttp::H1::Request<TxBuilder, true, true>;
  using Base::body;
  template <typename L>
  void operation(L &&l) {
    l(Zhttp::Method::POST, [this](auto &&emit) {
      emit([this](auto &tx) { tx << QueryPath{} << '?' << query; });
    });
  }
  template <typename L>
  void host(L &&l) { l("localhost"); }
  template <typename Key, typename L>
  void header(L &&l) { l(CustomValue{}); }
  template <typename L>
  void header(L &&l) { l("x-runtime", CustomValue{}); }
};

struct ResponseTxBuilder :
  public Zhttp::Builder,
  public Zhttp::H1::Response<ResponseTxBuilder> {  bool streamResponse() const { return false; }

  using HdrCatalog = Zhttp::DefltHdrCatalog;
  void fields(Zhttp::FieldOutput &out) {
    Zhttp::BuilderFields<ResponseTxBuilder> adapter{
      this, &Zhttp::CatalogData<HdrCatalog>::configure()};
    adapter.fields(out);
  }

  template <typename Key> void headerOffset(uint64_t, unsigned) { }
  unsigned status() const { return 204; }
};

struct FixedTxBuilder :
  public Zhttp::Builder,
  public Zhttp::H1::Request<
    FixedTxBuilder, true, false> {

  using HdrCatalog = FixedHeaders;
  using Base = Zhttp::H1::Request<FixedTxBuilder, true, false>;
  using Spans = Zhttp::HeaderSpans<FixedHeaders>;
  using Base::body;

  struct App {
    ZuSpan<uint8_t> contentSpan;
    ZuSpan<uint8_t> bodySpan;
    uint64_t contentLength = 0;
    unsigned providers = 0;

    template <typename Key, typename L>
    void header(L &&l) {
      ++providers;
      if constexpr (ZuIsSame<Key, ContentLength>{})
	l(Zhttp::contentLengthPad());
      else
	l(CustomValue{});
    }
    template <typename L>
    void bodyHdrs(L &&l) {
      l.template operator()<ContentLength>(
	[this](ZuSpan<uint8_t> span) {
	  contentSpan = span;
	  Zhttp::contentLengthSet(span, contentLength);
	});
      l.template operator()<BodySize>(
	[this](ZuSpan<uint8_t> span) {
	  bodySpan = span;
	  memcpy(span.data(), "000200", 6);
	});
    }
  } app;
  Spans	spans;

  bool streamResponse() const { return false; }
  void fields(Zhttp::FieldOutput &out) {
    Zhttp::BuilderFields<FixedTxBuilder> adapter{
      this, &Zhttp::CatalogData<HdrCatalog>::configure()};
    adapter.fields(out);
  }

  template <typename L>
  void operation(L &&l) {
    l(Zhttp::Method::PUT, [](auto &&emit) {
      emit([](auto &tx) { tx << "/fixed-edge"; });
    });
  }
  template <typename L>
  void host(L &&l) { l("localhost"); }
  template <typename Key, typename L>
  void header(L &&l) {
    app.template header<Key>(ZuFwd<L>(l));
  }
  template <typename L> void header(L &&) { }
  template <typename Key>
  void headerOffset(uint64_t offset, unsigned length) {
    spans.template recordOffset<Key>(offset, length);
  }
  void headerBase(uint8_t *base) { spans.resolve(base); }
  void patch() { spans.patch(app); }

};

template <typename T, typename = void>
struct HasBegin : public ZuFalse { };
template <typename T>
struct HasBegin<T, decltype(
  ZuDeclVal<T &>().begin(ZuDeclVal<TxLink::Stream &>()), void())> :
  public ZuTrue { };

template <typename T, typename = void>
struct HasReset : public ZuFalse { };
template <typename T>
struct HasReset<T, decltype(ZuDeclVal<T &>().reset(), void())> :
  public ZuTrue { };

using ReqFacade = Zhttp::H1::Request<
  TxBuilder, true, true>;
using RespFacade = Zhttp::H1::Response<
  TxBuilder, true, true>;
ZuAssert(HasBegin<ReqFacade>{});
ZuAssert(HasBegin<RespFacade>{});
ZuAssert(HasReset<Zhttp::Parser>{});
ZuAssert(!HasReset<Zhttp::Builder>{});
ZuAssert(!HasReset<ReqFacade>{});
ZuAssert(!HasReset<RespFacade>{});

void testBodyTx()
{
  ZuTestScope(testBodyTx);
  TxLink link;
  TxBuilder builder;
  auto tx = link.transmit(builder);
  ZuCHECK(builder.begin(tx), "request header construction failed");
  auto body = builder.body(tx);
  body << "abcdefgh";
  body.flush();
  builder.finish(tx);
  link.finish();
  ZuCHECK(body.produced() == 8 && link.finishes == 1,
    "synchronous body accounting mismatch");
  ZuCHECK(link.wire.find(
	"POST /printable?q=test&page=2 HTTP/1.1\r\n") >= 0,
    "request line mismatch");
  ZuCHECK(link.wire.find("transfer-encoding: chunked\r\n") >= 0,
    "streaming request is not chunked");
  ZuCHECK(link.wire.find("x-custom: custom\r\n") >= 0,
    "typed custom header mismatch");
  ZuCHECK(link.wire.find("x-runtime: custom\r\n") >= 0,
    "runtime custom header mismatch");
  ZuCHECK(link.wire.find("abcdefgh") >= 0,
    "body payload mismatch");
  ZuCHECK(link.wire.find("0\r\n") >= 0,
    "chunk terminator mismatch");
  ZuCSpan terminal{"0\r\n\r\n"};
  ZuCSpan wire{link.wire};
  int first = wire.find(terminal);
  if (first >= 0) wire.offset(unsigned(first) + terminal.length());
  ZuCHECK(first >= 0 && wire.find(terminal) < 0,
    "H1 emitted the final chunk boundary more than once");
}

void testBodyContract()
{
  ZuTestScope(testBodyContract);
  auto run = [](ContractBuilder &builder, ContractOps &ops, bool optional) {
    return Zhttp::MessageTx<ContractMessage, ContractOps>{ops}.fixed(
      builder, optional);
  };
  {
    ContractBuilder builder;
    ContractOps ops;
    ZuCHECK(run(builder, ops, false) && builder.writerCalls == 1 &&
	builder.beginCalls == 1 && builder.finishCalls == 1 &&
	ops.completeCalls == 1 && ops.producedBytes == 1,
      "fixed End writer completes exactly once");
  }
  {
    ContractBuilder builder;
    ContractOps ops;
    builder.outcome = Zhttp::WriteOutcome::Failed;
    ZuCHECK(!run(builder, ops, false) && builder.writerCalls == 1 &&
	ops.failCalls == 1 && !ops.completeCalls,
      "fixed Failed writer rejects the message");
  }
  {
    ContractBuilder builder;
    ContractOps ops;
    builder.emissions = 0;
    ZuCHECK(run(builder, ops, true) && ops.emptyCalls == 1 &&
	!builder.writerCalls && !ops.failCalls,
      "optional fixed body may emit no writer");
  }

#ifdef ZDEBUG
#ifndef _WIN32
  ZuCHECK(assertionFails([run]() {
    ContractBuilder builder;
    ContractOps ops;
    builder.emissions = 0;
    (void)run(builder, ops, false);
  }), "required fixed body omission asserts");
  ZuCHECK(assertionFails([run]() {
    ContractBuilder builder;
    ContractOps ops;
    builder.emissions = 2;
    (void)run(builder, ops, false);
  }), "duplicate fixed-body emission asserts");
  ZuCHECK(assertionFails([run]() {
    ContractBuilder builder;
    ContractOps ops;
    builder.outcome = Zhttp::WriteOutcome::Stream;
    (void)run(builder, ops, false);
  }), "fixed Stream outcome asserts");
  ZuCHECK(assertionFails([run]() {
    ContractBuilder builder;
    ContractOps ops;
    builder.outcome = Zhttp::WriteOutcome::Abort;
    (void)run(builder, ops, false);
  }), "fixed Abort outcome asserts");
  ZuCHECK(assertionFails([]() {
    int8_t state = Zhttp::StreamState::Writing;
    bool beginHeaders = false;
    (void)Zhttp::Server_::streamEnter(state, beginHeaders);
  }), "reentrant stream emission asserts");
  ZuCHECK(assertionFails([]() {
    int8_t state = int8_t(-1);
    bool beginHeaders = false;
    (void)Zhttp::Server_::streamEnter(state, beginHeaders);
  }), "malformed stream state asserts");
  ZuCHECK(assertionFails([]() {
    int txThread = ZmSelf() ? ZmSelf()->sid() + 1 : 0;
    (void)Zhttp::Server_::streamTxThread(txThread);
  }), "wrong-shard stream emission asserts");
  ZuCHECK(assertionFails([]() {
    (void)Zhttp::Server_::streamContentLength();
  }), "streaming Content-Length asserts");
  ZuCHECK(assertionFails([]() {
    (void)Zhttp::Server_::streamBodyAbsent(false);
  }), "required streaming body omission asserts");
#endif
#else
  {
    ContractBuilder builder;
    ContractOps ops;
    builder.emissions = 0;
    ZuCHECK(!run(builder, ops, false),
      "required fixed body omission fails in release");
  }
  {
    ContractBuilder builder;
    ContractOps ops;
    builder.emissions = 2;
    ZuCHECK(!run(builder, ops, false),
      "duplicate fixed-body emission fails in release");
  }
  {
    int8_t state = Zhttp::StreamState::Terminal;
    bool beginHeaders = false;
    ZuCHECK(!Zhttp::Server_::streamEnter(state, beginHeaders),
      "terminal stream emission returns false");
  }
#endif
  int8_t state = Zhttp::StreamState::Terminal;
  bool beginHeaders = false;
  ZuCHECK(!Zhttp::Server_::streamEnter(state, beginHeaders),
    "late terminal stream emission returns false");
}

void testResponseStatusLine()
{
  ZuTestScope(testResponseStatusLine);
  TxLink link;
  ResponseTxBuilder builder;
  auto tx = link.transmit(builder);
  builder.begin(tx);
  builder.finish(tx);
  link.finish();
  ZuCHECK(link.wire.find("HTTP/1.1 204 \r\n\r\n") >= 0,
    "response status line contains a reason phrase");
}

void testFixedPatch()
{
  ZuTestScope(testFixedPatch);
  TxLink link;
  FixedTxBuilder builder;
  auto native = link.transmit(builder);
  Zhttp::RetainedBudget budget{.max = 4096};
  Zhttp::RetainedTx headerTx{native, budget};
  Zhttp::RetainedTx bodyTx{native, budget};

  auto body = builder.body(bodyTx, 200);
  for (unsigned i = 0; i < 200; ++i) body << 'x';
  body.flush();
  ZuCHECK(body.valid() && body.produced() == 200,
    "fixed body accounting mismatch");

  builder.app.contentLength = body.produced();
  ZuCHECK(builder.begin(headerTx), "fixed request rendering failed");
  builder.finish(bodyTx);
  ZuCHECK(headerTx.seal() && bodyTx.seal(),
    "retained fixed message sealing failed");
  ZuCHECK(!link.wire && builder.app.providers == 2 &&
      builder.app.contentSpan.length() == 10 &&
      builder.app.bodySpan.length() == 6,
    "fixed message escaped before one-pass in-place patching");
  headerTx.commit();
  bodyTx.commit();
  link.finish();
  ZuCHECK(link.wire.find("content-length: 0000000200\r\n") >= 0,
    "fixed-width H1 content-length mismatch");
  ZuCHECK(link.wire.find("x-body-size: 000200\r\n") >= 0,
    "ordinary printable H1 patch mismatch");
  ZuCSpan rest{link.wire};
  int first = rest.find("content-length:");
  rest.offset(unsigned(first + 1));
  ZuCHECK(first >= 0 && rest.find("content-length:") < 0,
    "fixed H1 field was rendered more than once");
}

void testH2DeferredState()
{
  ZuTestScope(testH2DeferredState);
  Zhttp::H2::HPackEncoder encoder;
  ZuCHECK(encoder.init(4096), "HPACK encoder initialization failed");
  Zhttp::HPackSeedPlans seeds;
  ZuCHECK(encoder.bind(seeds), "empty HPACK warm-plan binding failed");
  uint64_t before = encoder.table().insertCount();
  {
    H2Native native;
    Zhttp::H2_::HeaderBlock<H2Native, false> block{native, encoder, 1, 64};
    decltype(block)::HeaderBytes bytes{block};
    decltype(block)::HeaderSection section{bytes};
    block.defer(1);
    block.beginHeaders(section, true);
    block.field("x-deferred", "discarded");
    block.endHeaders(true);
    ZuCHECK(!block.valid() && !native.headers,
      "oversized deferred H2 headers became visible");
  }
  ZuCHECK(encoder.table().insertCount() == before,
    "discarded H2 message mutated HPACK state");
  {
    H2Native native;
    Zhttp::H2_::HeaderBlock<H2Native, false> block{native, encoder, 3, 64};
    decltype(block)::HeaderBytes bytes{block};
    decltype(block)::HeaderSection section{bytes};
    block.defer(4096);
    block.beginHeaders(section, true);
    block.field(":path", CustomTarget{});
    block.field("x-deferred", "committed");
    block.endHeaders(true);
    ZuCHECK(block.valid() && !native.headers,
      "deferred H2 headers escaped before commit");
    block.commit();
    ZuCHECK(native.headers == 1 && native.headerFrames,
      "deferred H2 headers did not commit");
  }
  ZuCHECK(encoder.table().insertCount() == before,
    "committed H2 message mutated frozen HPACK state");
  encoder.final();
}

void testHeaderAndRetainedLimits()
{
  ZuTestScope(testHeaderAndRetainedLimits);
  TxLink link;
  FixedTxBuilder builder;
  auto native = link.transmit(builder);
  Zhttp::RetainedBudget budget{.max = 4096};
  Zhttp::RetainedTx headerTx{native, budget};
  Zhttp::RetainedTx bodyTx{native, budget};
  auto body = builder.body(bodyTx, 5);
  body << "123456";
  body.flush();
  ZuCHECK(!body.valid() && body.produced() == 5 && !link.wire,
    "fixed entity crossed its configured cap or became visible");

  TxLink messageLink;
  FixedTxBuilder messageBuilder;
  auto messageNative = messageLink.transmit(messageBuilder);
  Zhttp::RetainedBudget messageBudget{.max = 8};
  Zhttp::RetainedTx messageTx{messageNative, messageBudget};
  ZuCHECK(messageBuilder.begin(messageTx) && !messageTx.seal() &&
      !messageLink.wire,
    "retained-message cap exposed a partial header block");
}

void testRetainedBufAdmission()
{
  ZuTestScope(testRetainedBufAdmission);
  ZhttpContractTCP_::Tx lower;
  Zhttp::RetainedBudget budget{.max = 4};
  Zhttp::RetainedTx tx{lower, budget};
  ZmRef<ZiIOBuf> source = ZhttpTest::Allocator<Zhttp::BodyBufAlloc>::get()->allocBuf();
  *source << "abcdef";
  source->advance(1); source->length = 3;
  ZuCheck(tx.appendBuf(source));
  ZmRef<ZiIOBuf> excess = ZhttpTest::Allocator<Zhttp::BodyBufAlloc>::get()->allocBuf();
  *excess << "xy";
  ZuCheck(!tx.appendBuf(excess) && tx.failed());
  ZuCheck(!tx.appendBuf(source) && !tx.commit() && !lower.wire);
  ZuCheck(source->skip == 1 && source->cspan() == "bcd");

  ZhttpContractTCP_::Tx accepted;
  Zhttp::RetainedBudget acceptedBudget{.max = 4};
  Zhttp::RetainedTx output{accepted, acceptedBudget};
  ZuCheck(output.appendBuf(ZuMv(source)) && !source &&
    output.commit() && accepted.wire == "bcd");
}

void testRetainedTCPBatch()
{
  ZuTestScope(testRetainedTCPBatch);
  struct Owner {
    Zhttp::RetainedEntries entries;
    bool sendRetained(Zhttp::RetainedEntries entries_) {
      entries = ZuMv(entries_);
      return true;
    }
  } owner;
  ZhttpContractTCP_::Tx lower;
  Zhttp::RetainedBudget budget{.max = 512};
  Zhttp::RetainedTx<decltype(lower), true> header{lower, budget}, body{lower, budget};
  header << "HTTP-header";
  ZmRef<ZiIOBuf> source = ZhttpTest::Allocator<Zhttp::BodyBufAlloc>::get()->allocBuf();
  source->skip = 5;
  *source << "xpayloady";
  source->advance(1); source->length = 7;
  ZuCheck(body.appendBuf(source));
  ZmRef<ZiIOBuf> whole = ZhttpTest::Allocator<Zhttp::BodyBufAlloc>::get()->allocBuf();
  whole->ensure(257);
  whole->length = 257;
  memset(whole->data(), 'x', whole->length);
  auto layer = Zhttp::H1::bodyStream(body, whole->length);
  layer << "" << whole; // chained base-return write exceeds layer capacity
  ZuCheck(layer.flush() && layer.complete() && layer.produced() == 257);
  ZuCheck(header.commitWith(body, owner) && !lower.wire);
  ZuCHECK(owner.entries.length() == 3 &&
      owner.entries[0].buf->cspan() == "HTTP-header" &&
      owner.entries[1].buf == source && source->skip == 6 && source->length == 7 &&
      owner.entries[1].buf->cspan() == "payload" &&
      owner.entries[2].buf == whole && whole->length == 257,
    "retained TCP admission moves the header and actual narrowed body buffers");
  owner.entries.length(0);
  ZuCheck(whole->refCount() == 1);
  ZuCheck(source->refCount() == 1);

  Zhttp::RetainedBudget directBudget{.max = 64};
  Zhttp::RetainedTx directHeader{lower, directBudget}, directBody{lower, directBudget};
  directHeader << "H";
  directBody << "B";
  ZuCheck(directHeader.commitWith(directBody, owner) &&
    !owner.entries.length() && lower.wire == "HB");
}

void testCommitFailures()
{
  ZuTestScopeRT(testCommitFailures);

  for (unsigned rejectAt : {1U, 2U}) {
    ContractOps ops;
    ops.link_.rejectAt = rejectAt;
    ContractBuilder builder;
    Zhttp::MessageTx<ContractMessage, ContractOps> tx{ops};
    ZuCheckRT(!tx.fixed(builder, false));
    ZuCheckRT(ops.failCalls == 1 && !ops.completeCalls);
    ZuCheckRT(!ops.link_.finishes && ops.link_.sends == rejectAt);
  }

  Zhttp::H2::HPackEncoder encoder;
  ZuCheckRT(encoder.init(4096));
  Zhttp::HPackSeedPlans seeds;
  ZuCheckRT(encoder.bind(seeds));
  for (unsigned failure = 0; failure < 4; ++failure) {
    H2Native native;
    native.admitOK = failure != 0;
    native.headerOK = failure != 1;
    native.dataOK = failure != 2;
    native.endOK = failure != 3;
    Zhttp::H2_::HeaderBlock<H2Native, false> block{native, encoder, 1, 64};
    decltype(block)::HeaderBytes bytes{block};
    decltype(block)::HeaderSection section{bytes};
    block.defer(4096);
    block.beginHeaders(section, false);
    block.field("x-test", "value");
    block.endHeaders(false);
    {
      auto body = block.body();
      body << "x";
      body.flush();
    }
    block.end();
    ZuCheckRT(!block.commit());
    ZuCheckRT(block.failed() && !block.flush());
    unsigned attempts = native.headers + native.data + native.ends;
    ZuCheckRT(!block.commit());
    ZuCheckRT(native.headers + native.data + native.ends == attempts);
    ZuCheckRT(native.headers == unsigned(failure != 0));
    ZuCheckRT(native.data == unsigned(failure >= 2));
    ZuCheckRT(native.ends == unsigned(failure == 3));
  }
  {
    H2Native native;
    Zhttp::H2_::HeaderBlock<H2Native, false> block{native, encoder, 1, 64};
    decltype(block)::HeaderBytes bytes{block};
    decltype(block)::HeaderSection section{bytes};
    block.beginHeaders(section, false);
    block.field("x-test", "value");
    ZuCheckRT(block.endHeaders(false) && native.headers == 1);
    ZuCheckRT(block.flush() && block.valid());
    block.end();
    ZuCheckRT(block.flush() && native.ends == 1);
  }
  encoder.final();
}

void testTraits()
{
  ZuTestScope(testTraits);

  ZuCHECK(TCP::ID == Zhttp::Transport::TCP &&
      !TCP::Secure && !TCP::Datagram,
    "TCP trait identity mismatch");
  ZuCHECK(TLS::ID == Zhttp::Transport::TLS &&
      TLS::Secure && !TLS::Datagram,
    "TLS trait identity mismatch");
  ZuCHECK(QUIC::ID == Zhttp::Transport::QUIC &&
      QUIC::Secure && QUIC::Datagram,
    "QUIC trait identity mismatch");

  using H1TCP = Zhttp::MessageTraits<Zhttp::H1TCP>;
  using H1TLS = Zhttp::MessageTraits<Zhttp::H1TLS>;
  using H2TLS = Zhttp::MessageTraits<Zhttp::H2TLS>;
  using H3QUIC = Zhttp::MessageTraits<Zhttp::H3QUIC>;
  ZuCHECK(H1TCP::ID == Zhttp::Version::H1 &&
      H1TCP::Transport::ID == Zhttp::Transport::TCP &&
      !H1TCP::Multiplexed && !H1TCP::OneMessagePerLink &&
      H1TCP::CloseDelimited,
    "H1/TCP profile mismatch");
  ZuCHECK(H1TLS::ID == Zhttp::Version::H1 &&
      H1TLS::Transport::ID == Zhttp::Transport::TLS &&
      !H1TLS::Multiplexed && !H1TLS::OneMessagePerLink &&
      H1TLS::CloseDelimited,
    "H1/TLS profile mismatch");
  ZuCHECK(H2TLS::ID == Zhttp::Version::H2 &&
      H2TLS::Transport::ID == Zhttp::Transport::TLS &&
      H2TLS::Multiplexed && H2TLS::OneMessagePerLink &&
      !H2TLS::CloseDelimited,
    "H2/TLS metadata placeholder mismatch");
  ZuCHECK(H3QUIC::ID == Zhttp::Version::H3 &&
      H3QUIC::Transport::ID == Zhttp::Transport::QUIC &&
      H3QUIC::Multiplexed && H3QUIC::OneMessagePerLink &&
      !H3QUIC::CloseDelimited,
    "H3/QUIC profile mismatch");
}

void testParams()
{
  ZuTestScope(testParams);

  Zhttp::HubConfig hub{nullptr, "rx", "tx"};
  auto tcpCli = TCP::clientParams(hub, Zhttp::TCPConfig{});
  auto tcpSrv = TCP::serverParams(hub, Zhttp::TCPConfig{});
  ZuCHECK(tcpCli.rxThread == "rx" && tcpCli.txThread == "tx" &&
      tcpSrv.rxThread == "rx" && tcpSrv.txThread == "tx",
    "TCP common parameter mapping mismatch");

  auto tlsCli = TLS::clientParams(
    hub, Zhttp::TLSConfig{}.caPath("ca.pem"));
  auto tlsSrv = TLS::serverParams(
    hub, Zhttp::TLSConfig{}
      .certPath("cert.pem").keyPath("key.pem"));
  ZuCHECK(tlsCli.caPath() == "ca.pem" &&
      tlsCli.alpn().length() == 1 &&
      tlsCli.alpn()[0] == "http/1.1",
    "TLS client defaults mismatch");
  ZuCHECK(tlsSrv.certPath() == "cert.pem" &&
      tlsSrv.keyPath() == "key.pem" &&
      tlsSrv.alpn().length() == 1 &&
      tlsSrv.alpn()[0] == "http/1.1",
    "TLS server defaults mismatch");

  ZiMultiplex mx;
  auto rx = TLS::registerRx(&mx);
  auto tx = TLS::registerTx(&mx);
  auto socketRx = TCP::registerRx(&mx);
  auto prepared = Zhttp::TLSConfig{}.rxAllocator(rx).txAllocator(tx)
    .rxPktAllocator(socketRx);
  Zhttp::HubConfig preparedHub{&mx};
  auto preparedCli = TLS::clientParams(preparedHub, prepared);
  auto preparedSrv = TLS::serverParams(preparedHub, prepared);
  auto preparedH2 = Zhttp::H2Config{}.tls([&prepared](auto &tls) { tls = prepared; });
  auto preparedH2Cli = Zhttp::TLS_::clientParams(preparedHub, preparedH2);
  auto preparedH2Srv = Zhttp::TLS_::serverParams(preparedHub, preparedH2);
  auto checkPrepared = [rx, tx, socketRx, &mx](const auto &params) {
    return params.rxAllocator() == rx && params.txAllocator() == tx &&
      tx->type == Zi::IOBufType::TxTLS && tx->mx == &mx &&
      params.rxPktAllocator() == socketRx;
  };
  ZuCHECK(checkPrepared(preparedCli) && checkPrepared(preparedSrv) &&
      checkPrepared(preparedH2Cli) && checkPrepared(preparedH2Srv),
    "H1/H2 client/server preserve prepared application and socket TLS allocator roles");

  auto force = Zhttp::H2Config{}.tls([](auto &tls) {
    tls.caPath("h2-ca.pem").certPath("h2-cert.pem").keyPath("h2-key.pem")
      .mTLS(true).cacheTimeout(23);
  }).policy(Zhttp::H2Policy::Force).maxPending(17);
  ZuAssert((ZuIsSame<decltype(force), Zhttp::H2Config>{}));
  ZuAssert((!ZuIsConvertible<Zhttp::H2Config *, Zhttp::TLSConfig *>{}));
  const auto &forceTLS = force.tls();
  ZuCHECK(forceTLS.caPath() == "h2-ca.pem" &&
      forceTLS.certPath() == "h2-cert.pem" && forceTLS.keyPath() == "h2-key.pem" &&
      forceTLS.mTLS() && forceTLS.cacheTimeout() == 23 && force.maxPending() == 17,
    "nested TLS configuration preserves the H2 fluent type and settings");
  auto prefer = Zhttp::H2Config().policy(Zhttp::H2Policy::Prefer);
  auto disable = Zhttp::H2Config().policy(Zhttp::H2Policy::Disable);
  auto forceCli = Zhttp::TLS_::clientParams(hub, force);
  auto preferSrv = Zhttp::TLS_::serverParams(hub, prefer);
  auto disableCli = Zhttp::TLS_::clientParams(hub, disable);
  ZuCHECK(forceCli.caPath() == "h2-ca.pem" && forceCli.certPath() == "h2-cert.pem" &&
      forceCli.keyPath() == "h2-key.pem",
    "nested TLS trust and identity reach the native client parameters");
  ZuCHECK(forceCli.alpn().length() == 1 &&
      forceCli.alpn()[0] == "h2",
    "force-H2 ALPN mismatch");
  ZuCHECK(preferSrv.alpn().length() == 2 &&
      preferSrv.alpn()[0] == "h2" &&
      preferSrv.alpn()[1] == "http/1.1",
    "prefer-H2 ALPN mismatch");
  ZuCHECK(disableCli.alpn().length() == 1 &&
      disableCli.alpn()[0] == "http/1.1",
    "disable-H2 ALPN mismatch");
  ZuCHECK(Zhttp::TLS_::valid(force) &&
      !Zhttp::TLS_::valid(
	Zhttp::H2Config{}.maxFrameSize(
	  Zhttp::H2::DefltFrameSize - 1)) &&
      !Zhttp::TLS_::valid(Zhttp::H2Config{}.maxPending(0)) &&
      !Zhttp::TLS_::valid(Zhttp::H2Config{}.maxStreamID(2)) &&
      !Zhttp::TLS_::valid(Zhttp::H2Config{}.hpackTxCapacity(
	Zhttp::H2Config::MaxHPackCapacity + 1)),
    "shared TLS/H2 validation mismatch");
  auto hpack = Zhttp::H2Config{}.
    hpackRxCapacity(4096).hpackTxCapacity(8192);
  ZuCHECK(hpack.hpackRxCapacity() == 4096 &&
      hpack.hpackTxCapacity() == 8192,
    "H2 HPACK local limits mismatch");
  ZuCHECK(
    Zhttp::TLS_::version("h2", Zhttp::H2Policy::Force) ==
      Zhttp::Version::H2 &&
    Zhttp::TLS_::version("h2", Zhttp::H2Policy::Prefer) ==
      Zhttp::Version::H2 &&
    Zhttp::TLS_::version("http/1.1", Zhttp::H2Policy::Prefer) ==
      Zhttp::Version::H1 &&
    Zhttp::TLS_::version("http/1.1", Zhttp::H2Policy::Disable) ==
      Zhttp::Version::H1 &&
    Zhttp::TLS_::version("http/1.1", Zhttp::H2Policy::Force) < 0 &&
    Zhttp::TLS_::version("h2", Zhttp::H2Policy::Disable) < 0 &&
    Zhttp::TLS_::version({}, Zhttp::H2Policy::Prefer) < 0,
    "shared TLS negotiated-profile classification mismatch");

  auto quicCli = QUIC::clientParams(hub, Zhttp::QUICConfig{});
  auto quicSrv = QUIC::serverParams(hub, Zhttp::QUICConfig{});
  ZuCHECK(quicCli.alpn().length() == 1 && quicCli.alpn()[0] == "h3" &&
      quicSrv.alpn().length() == 1 && quicSrv.alpn()[0] == "h3",
    "H3 ALPN defaults mismatch");
  ZuCHECK(
    quicCli.maxData() == Zhttp::QUICConfig::DefltMaxData &&
    quicCli.maxStreamData() == Zhttp::QUICConfig::DefltMaxStreamData &&
    quicCli.maxStreamsDuplex() ==
      Zhttp::QUICConfig::DefltClientStreams &&
    quicSrv.maxStreamsDuplex() ==
      Zhttp::QUICConfig::DefltServerStreams &&
    quicCli.maxStreamsSimplex() ==
      Zhttp::QUICConfig::DefltControlStreams,
    "H3 transport defaults mismatch");
  auto qpack = Zhttp::QUICConfig{}.
    qpackRxCapacity(4096).qpackTxCapacity(8192).
    qpackRxBlocked(16).qpackTxSections(32);
  ZuCHECK(qpack.qpackValid() &&
      qpack.qpackRxCapacity() == 4096 &&
      qpack.qpackTxCapacity() == 8192 &&
      qpack.qpackRxBlocked() == 16 &&
      qpack.qpackTxSections() == 32 &&
      !Zhttp::QUICConfig{}.
	qpackTxCapacity(Zhttp::QUICConfig::MaxQPackCapacity + 1).
	qpackValid(),
    "H3 QPACK local-limit validation mismatch");

  auto serverQUIC = Zhttp::ServerConfig{}.idleTimeout(7)
    .quic(Zhttp::QUICConfig{}).quicHubConfig();
  auto explicitQUIC = Zhttp::ServerConfig{}.idleTimeout(7)
    .quic(Zhttp::QUICConfig{}.maxIdleTimeout(2500)).quicHubConfig();
  ZuCHECK(serverQUIC.maxIdleTimeout() == 7000 &&
      explicitQUIC.maxIdleTimeout() == 2500,
    "server idle timeout mapping mismatch");

  Zhttp::DiscoveryLimits limits{
    .maxRecords = 3, .maxHints = 5,
    .maxEndpoints = 7, .maxAliasDepth = 2};
  auto client = Zhttp::Config{}
    .requestTimeout(13).maxAltSvc(11)
    .bodyMax(47).retainedBodyMax(17).retainedMessageMax(23)
    .discoveryLimits(limits).altSvcCrossHost(true)
    .h2Policy(Zhttp::H2Policy::Disable);
  ZuCHECK(client.requestTimeout() == 13 &&
      client.maxAltSvc() == 11 && client.altSvcCrossHost() &&
      client.bodyMax() == 47 && client.retainedBodyMax() == 17 &&
      client.retainedMessageMax() == 23 &&
      client.h2Policy() == Zhttp::H2Policy::Disable &&
      client.discoveryLimits().maxRecords == 3 &&
      client.discoveryLimits().maxHints == 5 &&
      client.discoveryLimits().maxEndpoints == 7 &&
      client.discoveryLimits().maxAliasDepth == 2,
    "client discovery bounds mapping mismatch");
  ZuCHECK(
    Zhttp::ServerConfig{}.tlsConfig().policy() ==
      Zhttp::H2Policy::Prefer &&
    Zhttp::ServerConfig{}
      .tls(Zhttp::H2Config{}.policy(Zhttp::H2Policy::Force))
      .tlsConfig().policy() == Zhttp::H2Policy::Force,
    "server H2 policy mapping mismatch");
  auto server = Zhttp::ServerConfig{}
    .bodyMax(53).retainedBodyMax(29).retainedMessageMax(31);
  ZuCHECK(server.bodyMax() == 53 && server.retainedBodyMax() == 29 &&
      server.retainedMessageMax() == 31,
    "server retained-message bounds mapping mismatch");
}

void testMetadata()
{
  ZuTestScope(testMetadata);

  auto tcp = Zhttp::NativeTraits<Zhttp::H1TCP>::connected(
    Ztcp::Connected{});
  auto tls = Zhttp::NativeTraits<Zhttp::H1TLS>::connected(
    Ztls::Connected{"http/1.1", 0x304});
  auto h2 = Zhttp::NativeTraits<Zhttp::H2TLS>::connected(
    Ztls::Connected{"h2", 0x304});
  auto quic = Zhttp::NativeTraits<Zhttp::H3QUIC>::connected(
    Zquic::Connected{"h3", 1});
  ZuCHECK(tcp.transport == Zhttp::Transport::TCP &&
      !tcp.secure && tcp.httpVersion == Zhttp::Version::H1,
    "TCP connected metadata mismatch");
  ZuCHECK(tls.transport == Zhttp::Transport::TLS &&
      tls.secure && !tls.multiplexed && tls.alpn == "http/1.1",
    "TLS connected metadata mismatch");
  ZuCHECK(h2.transport == Zhttp::Transport::TLS &&
      h2.secure && h2.multiplexed &&
      h2.httpVersion == Zhttp::Version::H2 && h2.alpn == "h2",
    "H2 connected metadata mismatch");
  ZuCHECK(quic.transport == Zhttp::Transport::QUIC &&
      quic.secure && quic.multiplexed &&
      quic.httpVersion == Zhttp::Version::H3 && quic.alpn == "h3",
    "QUIC connected metadata mismatch");
  ZuCHECK(
    Zhttp::Transport{}.name(Zhttp::Transport::QUIC) == "QUIC" &&
    Zhttp::Version{}.name(Zhttp::Version::H3) == "H3" &&
    Zhttp::Migration{}.name(Zhttp::Migration::Active) == "Active" &&
    Zhttp::ProtoPolicy{}.name(Zhttp::ProtoPolicy::PreferH3) ==
      "PreferH3" &&
    Zhttp::H2Policy{}.name(Zhttp::H2Policy::Disable) == "Disable" &&
    Zhttp::EndpointSource{}.name(Zhttp::EndpointSource::AltSvc) == "AltSvc" &&
    Zhttp::ResultCode{}.name(Zhttp::ResultCode::TimedOut) == "TimedOut",
    "configuration enum names mismatch");
  ZuCHECK(
    Zhttp::migrationMode("disabled") == Zhttp::Migration::Disabled &&
    Zhttp::migrationMode("DISABLE") == Zhttp::Migration::Disabled &&
    Zhttp::migrationMode("passive") == Zhttp::Migration::Passive &&
    Zhttp::migrationMode("active") == Zhttp::Migration::Active &&
    Zhttp::migrationMode("unknown", Zhttp::Migration::Passive) ==
      Zhttp::Migration::Passive,
    "migration configuration vocabulary mismatch");
}

void testBodyRx()
{
  ZuTestScope(testBodyRx);

  auto buf = [](ZuCSpan value) {
    ZmRef<Zhttp::BodyRx::Queue::Node> buf =
      ZhttpTest::Allocator<Zhttp::BodyRx::BufAlloc>::get()->allocBuf();
    auto io = static_cast<ZiIOBuf *>(buf.ptr());
    memcpy(io->data(), value.data(), value.length());
    buf->length = value.length();
    return buf;
  };

  Zhttp::BodyRx body{5};
  body.allocator(ZhttpTest::Allocator<Zhttp::BodyRx::MetaBufAlloc>::get());
  unsigned calls = 0;
  unsigned remaining = 5;
  BodyData gathered;
  auto consume = [&calls, &remaining, &gathered](auto &rx) {
    ++calls;
    (void)rx.consume(
      [&remaining](ZuSpan<uint8_t> span) -> int64_t {
	if (remaining > span.length()) {
	  remaining -= span.length();
	  return 0;
	}
	return remaining;
      },
      [&gathered](ZuSpan<uint8_t> span) { gathered << span; });
  };

  ZuCHECK(body.push(buf("abc"), consume), "first body append failed");
  ZuCHECK(calls == 1 && body.rx().length() == 3 &&
      body.received() == 3 && !body.consumed(),
    "incomplete application frame was not retained");
  remaining = 5;
  ZuCHECK(body.push(buf("de"), consume), "second body append failed");
  ZuCHECK(calls == 2 && !body.rx() && body.received() == 5 &&
      body.consumed() == 5 && gathered == "abcde",
    "completed application frame was not consumed across appends");

  ZuCHECK(body.push(buf("123456789"), [&gathered](auto &rx) {
      Zhttp::bodyEach(rx, [&gathered](ZuSpan<uint8_t> span) { gathered << span; });
    }) && !body.rx() && body.received() == 14 && body.consumed() == 14 &&
      gathered == "abcde123456789",
    "consumed capacity is reused across oversized body appends");

  ZuCHECK(body.push(buf("12345"), [](auto &) { }), "fill retained body capacity");
  unsigned rejectedCalls = 0;
  ZuCHECK(!body.push(buf("x"), [&rejectedCalls](auto &) {
      ++rejectedCalls;
    }) && !rejectedCalls && body.rx().length() == 5,
    "full retained body queue rejects without a repeated consumer prompt");

  body.reset(10);
  ZuCHECK(body.push(buf("xyz"), [&calls](auto &) { ++calls; }) &&
      body.rx().length() == 3 && body.discard() == 3 && !body.rx() &&
      body.received() == 3 && body.consumed() == 3,
    "body discard accounting mismatch");

  body.reset();
  body.push(buf("ab"), [](auto &) { });
  body.push(buf("cd"), [](auto &) { });
  BodyData eager;
  ZuCHECK(Zhttp::bodyEach(body.rx(),
      [&eager](ZuSpan<uint8_t> span) { eager << span; }) &&
      eager == "abcd" && !body.rx(),
    "bodyEach did not eagerly consume queued spans in order");
  unsigned emptyCalls = 0;
  ZuCHECK(Zhttp::bodyEach(body.rx(), [&emptyCalls](ZuSpan<uint8_t>) {
      ++emptyCalls;
    }) && !emptyCalls,
    "bodyEach did not return immediately for an empty queue");
}

void testBodySplitOwnership()
{
  ZuTestScope(testBodySplitOwnership);

  ZmRef<ZiRxQueue::Node> node = ZhttpTest::Allocator<Zhttp::BodyRx::BufAlloc>::get()->allocBuf();
  node->append(reinterpret_cast<const uint8_t *>("HbodyTnext"), 10);
  auto backing = node.ptr();
  auto payload = node->span().data() + 1;
  ZiRxStream<ZiRxQueue> wire;
  wire.push(ZuMv(node));
  Zhttp::BodyRx body;
  body.allocator(ZhttpTest::Allocator<Zhttp::BodyRx::MetaBufAlloc>::get());
  ZuCHECK(body.splice(wire, 4,
      [](ZuBSpan) { return int64_t(6); }, 1, 1, [](auto &) { }) == 6,
    "body envelope split failed");
  ZuCHECK(wire.length() == 4 && body.rx().length() == 4 &&
      body.rx().span() == ZuBSpan{ZuCSpan{"body"}} && wire.span().data() == payload + 5,
    "body split must preserve exact payload bytes and the original wire tail");
  ZmRef<ZiIOBuf> extracted;
  ZuCHECK(body.rx().extract([](ZuBSpan) { return int64_t(4); },
      []() {
	return ZhttpTest::Allocator<Zhttp::BodyRx::BufAlloc>::get()->allocBuf();
      }, extracted) == 4 && extracted &&
      extracted.ptr() != backing && extracted->cspan() == "body",
    "contiguous body extraction must own the smaller copied payload");
  wire.clean();
  ZuCHECK(extracted->cspan() == ZuBSpan{ZuCSpan{"body"}},
    "wire-tail release must preserve the retained body");
}

void testStream()
{
  ZuTestScope(testStream);

  AppLink link;
  Zhttp::Stream stream{link};
  ZuCHECK(stream.localCap() && !stream.peerCap(),
    "logical-stream capabilities mismatch");
  stream.txStream([](auto &tx) {
    tx << ZuCSpan{"a"};
    tx.flush();
    tx << ZuCSpan{"b"} << Zi::flush();
    tx << ZuCSpan{"c"};
  });
  ZuCHECK(link.handoffs == 3 && link.wire == "abc",
    "explicit and residual logical-stream flushes mismatch");
  stream.end();
  stream.reset();
  ZuCHECK(link.ends == 1 && link.resets == 1,
    "logical-stream Tx terminal forwarding mismatch");

  auto buf = [](ZuCSpan value) {
    ZmRef<Zhttp::BodyRx::Queue::Node> buf =
      ZhttpTest::Allocator<Zhttp::BodyRx::BufAlloc>::get()->allocBuf();
    auto io = static_cast<ZiIOBuf *>(buf.ptr());
    memcpy(io->data(), value.data(), value.length());
    buf->length = value.length();
    return buf;
  };
  StreamConsumer consumer;
  Dispatch dispatch;
  Zhttp::BodyRx body;
  body.allocator(ZhttpTest::Allocator<Zhttp::BodyRx::MetaBufAlloc>::get());
  dispatch.init(link, consumer);
  ZuCHECK(body.push(buf("ef"),
      [&dispatch](auto &rx) { dispatch.process(rx); }) &&
      consumer.calls == 1 && consumer.data == "ef",
    "stream dispatch did not consume populated input");

  consumer.result = -1;
  ZuCHECK(body.push(buf("x"),
      [&dispatch](auto &rx) { dispatch.process(rx); }) &&
      consumer.calls == 2 && link.resets == 2,
    "negative stream result did not reset the logical stream");

  dispatch.disable_();
  unsigned calls = consumer.calls;
  ZuCHECK(body.push(buf("y"),
      [&dispatch](auto &rx) { dispatch.process(rx); }) &&
      consumer.calls == calls && body.rx().length() == 1,
    "disabled stream dispatch consumed input");
  body.discard();
  dispatch.final_();

  Dispatch ended;
  ended.init(link, consumer);
  ended.peerEnd();
  ended.final_();
  Dispatch failed;
  failed.init(link, consumer);
  failed.error();
  failed.final_();
  ZuCHECK(consumer.peerEnds == 1 && consumer.errors == 1,
    "logical-stream terminals were not dispatched explicitly");
}

struct SubsetRequest : ZmObject, Zhttp::ReqBuilder {
  uint64_t key() const { return 0; }
};
struct SubsetResponse : ZmObject, Zhttp::ResBuilder { };
using SubsetResQ = Zhttp::ResponseQ<SubsetResponse,
  ZuStringT<"Zhttp.Test.SubsetRes">>;
using SubsetReqQ = ZmPQueue<SubsetRequest, ZmPQueueOverlap<false,
  ZmPQueueNode<SubsetRequest, ZmPQueueHeapID<"Zhttp.Test.SubsetReq">>>>;

template <typename S> struct SubsetClient;
template <typename S> struct SubsetPool;
template <typename S>
using SubsetTxQ = ZmPQTx<SubsetPool<S>, SubsetReqQ, ZmPQTxOrdered<false>>;

template <typename S>
struct SubsetPool : ZmHeap<SubsetPool<S>>,
  Zhttp::Pool<SubsetClient<S>, SubsetTxQ<S>, Zhttp::Parser, S> {
  friend inline ZuStringT<"Zhttp.Test.SubsetPool"> ZmHeapID(SubsetPool *);
  using Base = Zhttp::Pool<SubsetClient<S>, SubsetTxQ<S>, Zhttp::Parser, S>;
  SubsetReqQ requests;

  SubsetPool(SubsetClient<S> *app) : Base{app} { }
  SubsetReqQ *txQueue() { return &requests; }
  void archive_(SubsetReqQ::Node *) { }
  ZmRef<SubsetReqQ::Node> retrieve_(uint64_t, uint64_t) { return {}; }
};
template <typename S>
struct SubsetClient : Zhttp::Client<SubsetClient<S>, SubsetPool<S>> {
  unsigned hubs() const { return this->pool_(0)->hubCount(); }
};
template <typename S>
struct SubsetServer : Zhttp::Server<SubsetServer<S>, Zhttp::Parser, SubsetResQ, S> {
  using Base = Zhttp::Server<SubsetServer<S>, Zhttp::Parser, SubsetResQ, S>;
  using Base::connected;
  using Base::disconnected;
  void connected(int8_t) { }
  void disconnected(int8_t) { }
  void listening(int8_t, unsigned) { }
  void listenFailed(int8_t, bool) { }
};

template <typename S>
void subset(ZiMultiplex &mx, const Zhttp::Test::TempDir &cert)
{
  ZuTestScopeRT(subset);
  constexpr bool tcp = bool(typename S::template Has<Zhttp::H1TCP>{});
  constexpr bool h1 = bool(typename S::template Has<Zhttp::H1TLS>{});
  constexpr bool h2 = bool(typename S::template Has<Zhttp::H2TLS>{});
  constexpr bool h3 = bool(typename S::template Has<Zhttp::H3QUIC>{});
  constexpr bool secure = h1 || h2 || h3;
  Zhttp::HubConfig hub{&mx};
  SubsetServer<S> server;
  ZuCheckRT(!server.init(hub, Zhttp::ServerConfig{}.port(ZhttpTestPort::Profiles)) &&
    !server.hubCount(), log_( "selection does not activate a listener"));
  server.final();
  auto serverConfig = Zhttp::ServerConfig{}.localIP(ZiIP{"127.0.0.1"})
    .port(ZhttpTestPort::Profiles);
  if constexpr (tcp) serverConfig.tcp();
  if constexpr (h1 || h2) serverConfig.tls(Zhttp::H2Config{}.tls([&cert](auto &tls) {
    tls.certPath(cert.certPath.cspan()).keyPath(cert.keyPath.cspan());
  }));
  if constexpr (h3) serverConfig.quic(Zhttp::QUICConfig{}
    .certPath(cert.certPath.cspan()).keyPath(cert.keyPath.cspan()));
  auto ephemeral = serverConfig;
  ephemeral.port(0);
  ZuCheckRT(server.init(hub, ZuMv(ephemeral)) == (tcp && !secure),
    log_("only a TCP-only listener accepts port zero"));
  server.final();
  bool serverOK = server.init(hub, ZuMv(serverConfig));
  ZuCheckRT(serverOK &&
    server.hubCount() == unsigned(tcp) + unsigned(h1 || h2) + unsigned(h3), log_(
      "each selected family registers once, including shared TLS"));
  server.final();

  SubsetClient<S> client;
  bool initialized = client.init(hub, 1, {}, {},
    Zhttp::H2Config{}.tls([&cert](auto &tls) {
      tls.caPath(cert.certPath.cspan());
    }),
    Zhttp::QUICConfig{}.caPath(cert.certPath.cspan()));
  bool pooled = initialized && client.pool(0,
    Zhttp::Destination{"127.0.0.1", ZhttpTestPort::Profiles});
  ZuCheckRT(pooled, log_( "selected client defaults produce a legal candidate"));
  const auto *config = client.config(0);
  ZuCheckRT(config && config->secure() == secure && config->tcp() == tcp &&
    config->tls() == (h1 || h2) && config->quic() == h3, log_(
    "merged defaults respect the immutable capability ceiling"));
  if (pooled)
    ZuCheckRT(client.hubs() == (secure ? unsigned(h1 || h2) + unsigned(h3) : 1), log_(
      "only runtime-enabled selected families allocate backends"));
  client.final();
}

void subsets()
{
  ZuTestScopeRT(subsets);
  using A = Zhttp::H1TCP;
  using B = Zhttp::H1TLS;
  using C = Zhttp::H2TLS;
  using D = Zhttp::H3QUIC;
  using Sets = ZuTypeList<
    Zhttp::Profiles<A>, Zhttp::Profiles<B>, Zhttp::Profiles<C>, Zhttp::Profiles<D>,
    Zhttp::Profiles<A, B>, Zhttp::Profiles<A, C>, Zhttp::Profiles<A, D>,
    Zhttp::Profiles<B, C>, Zhttp::Profiles<B, D>, Zhttp::Profiles<C, D>,
    Zhttp::Profiles<A, B, C>, Zhttp::Profiles<A, B, D>,
    Zhttp::Profiles<A, C, D>, Zhttp::Profiles<B, C, D>, Zhttp::AllProfiles>;
  Zhttp::Test::TempDir cert;
  bool certOK = cert.init();
  ZuCheckRT(certOK, log_( "create subset fixture credentials"));
  if (!certOK) return;
  ZiMultiplex mx{ZiMxParams{}

    .scheduler([](auto &s) { s.nThreads(4); })
    .rxThread(1).txThread(2)};
  ZiResolver::start();
  ZuUnroll::all<Sets>([&mx, &cert]<typename S>() { ZuTestCallRT((subset<S>), mx, cert); });
  using Repeated = Zhttp::Profiles<B, B, C, C>;
  ZuAssert(Repeated::N == 2);
  ZuTestCallRT((subset<Repeated>), mx, cert);
  ZiResolver::stop();
  ZiResolver::final();
  mx.stop();
}

} // namespace ZhttpTransportContractTest_

int main(int argc, char **argv)
{
  using namespace ZhttpTransportContractTest_;

  parse(argc, argv);
  ZiTest::init("ZhttpTransportContractTest");
  ZuTestMain();
  ZuTestCall(ZhttpContractTCP_::writer);
  ZuTestCall(ZhttpContractTCP_::intrusive);
  ZuTestCall(ZhttpContractTCP_::parser);
  ZuTestCall(ZhttpContractTCP_::drainBatches);
  ZuTestCall(ZhttpContractTCP_::cleanupDrain);
  ZuTestCall(testTraits);
  ZuTestCall(testParams);
  ZuTestCall(testMetadata);
  ZuTestCall(testBodyTx);
  ZuTestCall(testBodyContract);
  ZuTestCall(testResponseStatusLine);
  ZuTestCall(testFixedPatch);
  ZuTestCall(testH2DeferredState);
  ZuTestCall(testHeaderAndRetainedLimits);
  ZuTestCall(testCommitFailures);
  ZuTestCall(testRetainedBufAdmission);
  ZuTestCall(testRetainedTCPBatch);
  ZuTestCall(testBodyRx);
  ZuTestCall(testBodySplitOwnership);
  ZuTestCall(testStream);
  ZuTestCall(subsets);
  return 0;
}

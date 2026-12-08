//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Compile-time TCP/TLS transport bindings for managed and raw endpoints

#ifndef ZfixNet_HH
#define ZfixNet_HH

#ifndef ZfixLib_HH
#include <zof/ZfixLib.hh>
#endif

#include <zof/Ztcp.hh>
#include <zof/Ztls.hh>
#include <zof/ZfixLink.hh>
#include <zof/ZfixRaw.hh>

namespace Zfix {

// Borrow the transport-owned stream while the link is alive. Application
// continuations reuse its existing extraction operations and return plain-TCP
// ingress credit when bytes leave the stream.
template <typename Impl, typename Net> class NetInput {
  using Stream = typename Net::RxStream;

public:
  void resumeRx() {
    auto impl = static_cast<Impl *>(this);
    ZmAssert(impl->app()->rxInvoked());
    if constexpr (!Net::Encrypted) {
      impl->drainRx_();
    } else {
      auto &input = impl->nativeRx().input;
      auto stream = input;
      if (!stream) return;
      while (input == stream && *stream) {
	int n = impl->process_(*stream);
	if (!n) return;
	if (n < 0) { impl->fixCloseRx(true); return; }
      }
    }
  }

protected:
  void input_(Stream &stream) { static_cast<Impl *>(this)->nativeRx().input = &stream; }
  void clearInput() { static_cast<Impl *>(this)->nativeRx().input = nullptr; }
};

struct TCP {
  enum { Encrypted = false };
  using Connected = Ztcp::Connected;
  using ClientParams = Ztcp::ClientParams;
  using ServerParams = Ztcp::ServerParams;
  template <typename App> using Client = Ztcp::Client<App>;
  template <typename App> using Server = Ztcp::Server<App>;
  template <typename App, typename Impl,
    typename Rx = Ztcp::RxBufAlloc<>, typename Tx = Ztcp::TxBufAlloc<>>
  using CliLink = Ztcp::CliLink<App, Impl, Rx, Tx>;
  template <typename App, typename Impl,
    typename Rx = Ztcp::RxBufAlloc<>, typename Tx = Ztcp::TxBufAlloc<>>
  using SrvLink = Ztcp::SrvLink<App, Impl, Rx, Tx>;
  using RxStream = Ztcp::RxStream;
  template <unsigned Size = ZiIOBuf_DefltSize,
    unsigned Max = ZiIOBuf_DefltVHMaxSize, ZuString Heap = "Zfix.TCP.Rx">
  using RxBufAlloc = Ztcp::RxBufAlloc<Size, Max, Heap>;
  template <unsigned Size = ZiIOBuf_DefltSize,
    unsigned Max = ZiIOBuf_DefltVHMaxSize, ZuString Heap = ZiIOBuf_HeapID{}()>
  using TxBufAlloc = Ztcp::TxBufAlloc<Size, Max, Heap>;
};

template <typename Native> class TLSParams : public Native {
public:
  using Native::Native;
  Zi::IOBufAllocator *txAllocator() const { return m_txAllocator; }
  TLSParams &txAllocator(Zi::IOBufAllocator *v) { m_txAllocator = v; return *this; }
  template <typename L> TLSParams &&hub(L &&l) {
    ZuFwd<L>(l)(*this);
    return ZuMv(*this);
  }
private:
  Zi::IOBufAllocator *m_txAllocator = nullptr;
};

template <typename Native> class TLSHub : public Native {
public:
  using Native::Native;
  template <typename Params> bool init(Params params) {
    m_txAllocator = params.txAllocator();
    return Native::init(ZuMv(params));
  }
  Zi::IOBufAllocator *txAllocator() const { return m_txAllocator; }
private:
  Zi::IOBufAllocator *m_txAllocator = nullptr;
};

template <typename Native, typename Tx> class TLSLink : public Native {
public:
  using Native::Native;
  using TxBufAlloc = Tx;
  static Zi::IOBufAllocator *txAllocator(ZiMultiplex *mx)
  { return Ztls::allocator<Tx>(mx); }
  Zi::IOBufAllocator *txAllocator() const { return this->app()->txAllocator(); }
};

struct TLS {
  enum { Encrypted = true };
  using Connected = Ztls::Connected;
  using ClientParams = TLSParams<Ztls::ClientParams>;
  using ServerParams = TLSParams<Ztls::ServerParams>;
  template <typename App> using Client = TLSHub<Ztls::Client<App>>;
  template <typename App> using Server = TLSHub<Ztls::Server<App>>;
  template <typename App, typename Impl,
    typename Rx = Ztls::RxBufAlloc<>, typename Tx = Ztls::TxBufAlloc<>>
  using CliLink = TLSLink<Ztls::CliLink<App, Impl, Rx>, Tx>;
  template <typename App, typename Impl,
    typename Rx = Ztls::RxBufAlloc<>, typename Tx = Ztls::TxBufAlloc<>>
  using SrvLink = TLSLink<Ztls::SrvLink<App, Impl, Rx>, Tx>;
  using RxStream = Ztls::RxStream;
  template <unsigned Size = Ztls_::RxRecordCapacity,
    unsigned Max = ZiIOBuf_DefltVHMaxSize, ZuString Heap = "Zfix.TLS.Rx">
  using RxBufAlloc = Ztls::RxBufAlloc<Size, Max, Heap>;
  template <unsigned Size = Ztls_::TxRecordCapacity,
    unsigned Max = ZiIOBuf_DefltVHMaxSize, ZuString Heap = ZiIOBuf_HeapID{}()>
  using TxBufAlloc = Ztls::TxBufAlloc<Size, Max, Heap>;
};

// Immutable defaults shared by newly constructed links; posted quotas are hub
// aggregates with the owners documented by PostedHub.
struct HubLimits {
  LinkLimits	link;
  PostedLimits	submit;
  PostedLimits	admin;
  WorkLimits	work;
};

template <typename App>
class EndpointHub : public PostedHub<App>, public WorkHub<App> {
public:
  explicit EndpointHub(HubLimits limits = {}) :
    PostedHub<App>{limits.submit, limits.admin},
    WorkHub<App>{limits.work}, m_limits{limits.link} { }

  const LinkLimits &fixLinkLimits() const { return m_limits; }
  Zi::IOBufAllocator *fixFrameAllocator() const { return m_frameAllocator; }
  Zi::IOBufAllocator *fixBodyAllocator() const { return m_bodyAllocator; }
  Zi::IOBufAllocator *fixTraceAllocator() const { return m_traceAllocator; }

protected:
  bool registerAllocators(ZiMultiplex *mx) {
    if (!mx) return false;
    m_frameAllocator = mx->allocator<Zi::IOBufType::App, ZiRxQueue::Node,
      ZiIOBuf_DefltSize, ZiIOBuf_Align, ZuStringT<"Zfix.Frame.Rx">>();
    m_bodyAllocator = TxBody::registerAllocator(mx);
    m_traceAllocator = WireTrace::registerAllocator(mx);
    return m_frameAllocator && m_bodyAllocator && m_traceAllocator;
  }

private:
  const LinkLimits	m_limits;
  Zi::IOBufAllocator	*m_frameAllocator = nullptr;
  Zi::IOBufAllocator	*m_bodyAllocator = nullptr;
  Zi::IOBufAllocator	*m_traceAllocator = nullptr;
};

// Stored inside the selected engine's Rx group, never in an additional base
// after that engine's Tx group. Both managed and raw engines use these credits.
template <typename Net> struct NativeRx {
  PostedIngress			submit;
  WorkBudget			work;
  typename Net::RxStream	*input = nullptr;

  explicit NativeRx(const LinkLimits &limits) :
    submit{{limits.postedSubmitBytes}}, work{limits.work} { }
};

// Stateless native hooks for managed and raw links.
template <typename Impl, typename Net> class LinkHooks {
public:
  static constexpr bool fixSharedRx() { return !Net::Encrypted; }

  static uint64_t fixRxCap(const LinkLimits &limits) {
    uint64_t cap = limits.rx.readAheadBytes;
    if (cap < limits.rx.codec.frameBytes) cap = limits.rx.codec.frameBytes;
    return cap;
  }

  void fixCloseRx(bool notify) {
    // A queued protocol notice may arrive after native Rx has discharged the
    // physical close, while the FIX owner drain is still pending.
    if (impl()->cxn()) impl()->disconnect_(notify);
  }

  TraceField fixTraceField(ZuCSpan type, int32_t tag) {
    return traceField<typename Impl::MessageCatalog>(type, tag);
  }

  bool fixTraceSecret(ZuCSpan, unsigned) { return false; }

  bool txPost_(uint64_t bytes) {
    auto &hub = impl()->app()->fixSubmitRx();
    auto &submit = impl()->nativeRx().submit;
    if (!submit.fits_(bytes)) { submit.refuse_(); hub.refuse_(); return false; }
    if (!hub.acquire_(bytes)) { submit.refuse_(); return false; }
    [[maybe_unused]] bool acquired = submit.acquire_(bytes); ZmAssert(acquired);
    return true;
  }

  void txUnpost(uint64_t bytes) {
    auto &hub = impl()->app()->fixSubmitRx();
    impl()->nativeRx().submit.release_(bytes); hub.release_(bytes);
  }

  PostedState txPosted() {
    ZmAssert(impl()->app()->rxInvoked()); return impl()->nativeRx().submit.state_();
  }

  WorkState workState() {
    ZmAssert(impl()->app()->rxInvoked()); return impl()->nativeRx().work.state_();
  }

  WorkBudget &workBudget() {
    ZmAssert(impl()->app()->rxInvoked()); return impl()->nativeRx().work;
  }

  template <typename Input> struct WorkReturn {
    LinkHooks				*link;
    const Zfix::Work<Input, Impl>	*work;

    void operator ()() {
      auto bytes = work->bytes();
      delete work;
      link->workDone_1(bytes);
    }
  };

  template <typename Input> void workDone_0(const Zfix::Work<Input, Impl> *work) {
    impl()->app()->rxRun(WorkReturn<Input>{this, work});
  }

  template <typename Input>
  auto workRx(const Input &input, uint64_t retained, uint64_t extra, Fmt::Error &error) {
    ZmAssert(impl()->app()->rxInvoked());
    using W = Zfix::Work<Input, Impl>;
    constexpr uint64_t Overhead = ZmHeapAllocSize<sizeof(W)>{} +
      ZmHeapAllocSize<sizeof(WorkReturn<Input>) + sizeof(ZmRingFn<ZmRingFn_Defaults>)>{};
    auto &hub = impl()->app()->fixWorkRx();
    auto &work = impl()->nativeRx().work;
    if (!retained || Overhead > UINT64_MAX - retained ||
	extra > UINT64_MAX - (retained + Overhead)) {
      work.refuse_(); hub.refuse_(); error = {Fmt::ErrorCode::Size}; return typename W::Ref{};
    }
    uint64_t bytes = retained + Overhead + extra;
    if (!work.fits_(bytes)) {
      work.refuse_(); hub.refuse_(); error = {Fmt::ErrorCode::Size}; return typename W::Ref{};
    }
    if (!hub.acquire_(bytes)) {
      work.refuse_(); error = {Fmt::ErrorCode::Size}; return typename W::Ref{};
    }
    [[maybe_unused]] bool acquired = work.acquire_(bytes); ZmAssert(acquired);
    error = {}; return W::alloc_(impl(), input, bytes);
  }

  ZmRef<ZiRxQueue::Node> fixAllocRx() {
    if constexpr (Net::Encrypted) return impl()->app()->rxAllocator()->allocBuf(impl());
    else return impl()->app()->fixFrameAllocator()->allocBuf(impl());
  }

  ZmRef<ZiRxQueue::Node> fixAllocSliceRx(
      ZiRxQueue::Node *source, uint8_t *data, unsigned length) {
    if constexpr (!Net::Encrypted)
      return new Zi::RxSlice<ZiRxQueue::Node>{
	source, data, length, impl()->app()->fixFrameAllocator()};
    else return nullptr;
  }

  WireGeometry fixGeometryTx() {
    ZmAssert(impl()->app()->txInvoked());
    WireGeometry g;
    if constexpr (Net::Encrypted) {
      g.size = impl()->txMaxSize();
      g.head = impl()->template txHeadRoom<false>();
      g.tail = impl()->template txTailRoom<false>();
      g.memory = ZmHeapAllocSize<sizeof(Zi::IOBufBuiltin<typename Impl::TxBufAlloc::Buf,
	Impl::TxBufAlloc::Size, ZiIOBuf_Align>)>{} +
	(g.size > Impl::TxBufAlloc::Size ? Zfix::jumboBytes(g.size) : 0);
    }
    return g;
  }

  ZmRef<ZiIOBuf> fixAllocTx(unsigned head) {
    auto allocator = impl()->txAllocator();
    auto b = allocator->allocBuf(impl());
    if (ZuUnlikely(!b)) return nullptr;
    if (head < b->skip) head = b->skip;
    if (head > b->size || allocator->tailRoom > b->size - head) return nullptr;
    b->skip = head;
    if constexpr (Net::Encrypted) {
      unsigned size = impl()->txMaxSize();
      if (b->size < size && !b->ensure(size - head)) return nullptr;
    }
    return b;
  }

  bool fixSendTx(ZmRef<ZiIOBuf> b) { return impl()->sendRecord(ZuMv(b)); }

  static SessionConfig role(SessionConfig config, bool initiator) {
    config.initiator = initiator; return config;
  }

private:
  auto impl() { return static_cast<Impl *>(this); }

  void workDone_1(uint64_t bytes) {
    impl()->nativeRx().work.release_(bytes); impl()->app()->fixWorkRx().release_(bytes);
    impl()->workDrainedRx();
  }
};

} // Zfix

#endif /* ZfixNet_HH */

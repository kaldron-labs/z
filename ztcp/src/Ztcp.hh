//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Raw TCP/IP transport

#ifndef Ztcp_HH
#define Ztcp_HH

#include <zof/ZtcpLib.hh>

#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmAssert.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmEngine.hh>
#include <zof/ZmPLock.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtString.hh>

#include <zof/ZiAssert.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiResolver.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZiTx.hh>
#include <zof/ZiTxStream.hh>
#include <zof/ZtcHub.hh>

namespace Ztcp_ {

using RxQueue = ZiRxQueue;
using TxQueue = Zi::IOQueue;
using RxStream = ZiRxStream<RxQueue>;

template <
  unsigned Size = ZiIOBuf_DefltSize,
  unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = ZiIOBuf_HeapID{}()>
using RxBufAlloc =
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::Rx,
    RxQueue::Node, Size, ZiIOBuf_Align, ZuStringT<HeapID>, MaxSize>;

template <
  unsigned Size = ZiIOBuf_DefltSize,
  unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = ZiIOBuf_HeapID{}()>
using TxBufAlloc =
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxTCP,
    ZiIOBuf, Size, ZiIOBuf_Align, ZuStringT<HeapID>, MaxSize>;

} // namespace Ztcp_

namespace Ztcp {

namespace LinkState {
  using namespace Ztc::LinkState;
}

struct Connected { };

ZuDerive(LogMsg, ZtString<ZtStringHeapID<"Ztcp.Log">>);
ZuDerive(Host, ZtString<ZtStringHeapID<"Ztcp.Host">>);
using ErrorFn = ZmFn<void(ZeException), ZmFnHeapID<"Ztcp.ErrorFn">>;
ZuDerive(ParamString, ZtString<ZtStringHeapID<"Ztcp.Param">>);

inline ErrorFn defaultErrorFn()
{
  return ErrorFn{[](ZeException e) { ZiLogEvent(ZuMv(e)); }};
}

struct HubParams {
  Zi::IOBufAllocator	*rxAllocator_ = nullptr;
  Zi::IOBufAllocator	*txAllocator_ = nullptr;
  ZiMultiplex		*mx = nullptr;
  ParamString		rxThread;
  ParamString		txThread;
  uint64_t		pendingRxCap = 64U<<10;
  unsigned		maxPending = 128;
  unsigned		pendingTimeout = 5; // seconds
  ErrorFn		errorFn_;

  HubParams(
    ZiMultiplex *mx_ = nullptr,
    ZuCSpan rxThread_ = {},
    ZuCSpan txThread_ = {}) :
      mx{mx_}, rxThread{rxThread_}, txThread{txThread_},
      errorFn_{defaultErrorFn()} { }

  HubParams &&errorFn(ErrorFn v) { errorFn_ = ZuMv(v); return ZuMv(*this); }
  HubParams &&rxAllocator(Zi::IOBufAllocator *v) {
    rxAllocator_ = v; return ZuMv(*this);
  }
  HubParams &&txAllocator(Zi::IOBufAllocator *v) {
    txAllocator_ = v; return ZuMv(*this);
  }
  ZiMultiplex *multiplex() const { return mx; }
  Zi::IOBufAllocator *rxAllocator() const { return rxAllocator_; }
  Zi::IOBufAllocator *txAllocator() const { return txAllocator_; }
};

struct ClientParams : public HubParams {
  using HubParams::HubParams;

  ClientParams &&errorFn(ErrorFn v)
    { HubParams::errorFn(ZuMv(v)); return ZuMv(*this); }
};

struct ServerParams : public HubParams {
  using HubParams::HubParams;

  ServerParams &&errorFn(ErrorFn v)
    { HubParams::errorFn(ZuMv(v)); return ZuMv(*this); }
};

using RxStream = Ztcp_::RxStream;

template <
  typename App, typename Impl, typename RxBufAlloc, typename TxBufAlloc>
class Link;

template <
  typename App, typename Impl, typename RxBufAlloc, typename TxBufAlloc>
class CliLink;

template <typename App, typename Link>
class Cxn : public ZiConnection, public ZmHeap<Cxn<App, Link>>, public ZiTx<Cxn<App, Link>> {
friend inline ZuStringT<"Ztcp.Cxn"> ZmHeapID(Cxn *);
template <typename, typename, typename, typename> friend class Ztcp::Link;
template <typename, typename, typename, typename> friend class CliLink;

  using Tx = ZiTx<Cxn>;
  using LinkFn = ZmFn<void(Link *), ZmFnHeapID<"Ztcp.Cxn.LinkFn">>;

  struct TxOrigin {
    ZmRef<Link>	link;
    uint64_t	gen = 0;
  };
  struct TxRun {
    TxOrigin	origin;
    unsigned	count = 0;
  };
  using TxRuns = ZmList<TxRun, ZmListHeapID<"Ztcp.Cxn.TxRuns">>;

public:
  using BindFn = ZmFn<void(bool), ZmFnHeapID<"Ztcp.Cxn.Bind">>;
  void send(ZiTxFn fn) { ZiConnection::send(ZuMv(fn)); }
  using ZiConnection::send_;

  Cxn(App *app, const ZiCxnInfo &ci, Link *initial = nullptr, bool dial = false) :
    ZiConnection(app->mx(), ci), m_app{app}, m_txAllocator{app->txAllocator()},
    m_rxCap{initial ? initial->rxCap_() : app->pendingRxCap_()},
    m_initial{initial}, m_dial{dial} { }

  ~Cxn() override {
    // Native registration can fail after the factory returns, before connected().
    if ((!m_initial && !m_dial) || !mx()->running()) return;
    app()->rxRun([
      app = app(), initial = ZuMv(m_initial), attempt = m_initialAttempt, dial = m_dial
    ] {
      if (initial && initial->app() == app && initial->connectAttempt_(attempt)) {
        initial->bindingRejected_(static_cast<Cxn *>(nullptr));
        app->releaseLink_(initial.ptr());
      }
      if (dial) app->pendingDialDone_();
    });
  }

  App *app() const { return m_app; }
  Link *link() const {
    ZmAssert(app()->rxInvoked());
    return m_link;
  }

  void connected(ZiRxContext &io) override {
    bool dial = m_dial;
    m_dial = false;
    app()->rxRun([cxn = ZmRef(this), initial = ZuMv(m_initial), dial]() mutable {
      cxn->connected_(ZuMv(initial), dial);
    });
    auto buf = allocRxBuf_();
    if (ZuUnlikely(!buf)) { io.disconnect(); return; }
    io.init(rxFn_(), ZuMv(buf));
  }
  void disconnected(bool peer) override {
    app()->rxRun([cxn = ZmRef(this), peer] { cxn->disconnected_(peer); });
  }

  uint64_t rxQueued() const { return m_rxQueued.load_(); }
  bool rxParked() const { return m_rxParked.load_(); }
  void disconnect_(bool notify = true) {
    ZmAssert(app()->rxInvoked());
    m_rxCurrent = 0;
    app()->txRun([cxn = ZmRef(this), notify] { cxn->closeTx_(notify); });
  }
  unsigned rxCount() const { return m_rxCount.load_(); }
  unsigned txCount() const { return m_txCount.load_(); }

  // Application Rx. Successful admission completes after Tx publication.
  bool bind_(Link *target, BindFn done = {}) {
    ZmAssert(app()->rxInvoked());
    if (ZuUnlikely(!bindable_(target))) {
      if (done) done(false);
      return false;
    }
    if (target == m_link) {
      if (done) done(true);
      return true;
    }
    auto owner = ZmRef(target);
    auto source = ZmRef(m_link);
    if (ZuUnlikely(!target->bindAllowed_(this, true) ||
        (source && (source->bindTo_() || !source->bindAllowed_(this, false))) ||
        !bindable_(target) || m_link != source || (source && source->bindTo_()))) {
      if (done) done(false);
      return false;
    }
    auto incumbent = target->cxn();
    auto incGen = incumbent ? incumbent->m_rxGen : 0;
    m_binding = true;
    target->bindTo_(this);
    if (m_link) m_link->bindTo_(this);
    app()->txRun([
      cxn = ZmRef(this), target = ZuMv(owner), source = ZuMv(source),
      incumbent = ZmRef(incumbent), incGen, gen = m_rxGen, done = ZuMv(done)
    ]() mutable {
      bool ok = cxn->canSend_(gen) &&
        (!incumbent || (incumbent->txGen_() == incGen && !incumbent->m_txTerminal));
      if (ok) {
        ++cxn->m_txGen;
        if (source) source->publishTx_({});
        if (incumbent) {
          incumbent->m_txTerminal = true;
          target->publishTx_({});
        }
      }
      cxn->app()->rxRun([
        cxn = ZuMv(cxn), target = ZuMv(target), source = ZuMv(source),
        incumbent = ZuMv(incumbent), ok, done = ZuMv(done)
      ]() mutable {
        cxn->bound_(ZuMv(target), ZuMv(source), ZuMv(incumbent), ok, ZuMv(done));
      });
    });
    return true;
  }

  void pausePending_() {
    ZmAssert(app()->rxInvoked());
    if (!m_link) m_paused = true;
  }
  void resumePending_() {
    ZmAssert(app()->rxInvoked());
    if (!m_link) { m_paused = false; drainRx_(); }
  }
  bool send(ZmRef<ZiIOBuf> buf, bool finish = false) {
    ZmAssert(app()->rxInvoked());
    if (m_link || !m_rxCurrent.load_() || m_nativeGone) return false;
    app()->txRun([cxn = ZmRef(this), buf = ZuMv(buf), finish]() mutable {
      cxn->send_(ZuMv(buf), finish);
    });
    return true;
  }
  bool send_(ZmRef<ZiIOBuf> buf, bool finish = false) {
    ZmAssert(app()->txInvoked());
    if (!canSend_(0) || (buf ? buf->failed() || !buf->length : !finish)) return false;
    sendBuf_({}, ZuMv(buf), finish);
    return true;
  }
  bool finishTx_(uint64_t gen) {
    ZmAssert(app()->txInvoked());
    if (!canSend_(gen)) return false;
    m_txTerminal = true;
    return true;
  }

  unsigned txBufSize_() const {
    auto cap = m_txAllocator->capacity();
    auto mps = info().mps;
    return (cap < mps ? cap : mps) + m_txAllocator->headRoom + m_txAllocator->tailRoom;
  }
  ZmRef<ZiIOBuf> allocTxBuf_() {
    auto buf = m_txAllocator->allocBuf(this, 0, info().mps);
    if (ZuUnlikely(!buf)) close();
    return buf;
  }

  void txEnqueued(ZiIOBuf *buf) {
    auto setup = ZuMv(*m_txSetup);
    m_txSetup = nullptr;
    if (setup.link) setup.link->m_txIngress.add(buf->length);
    auto tail = m_txRuns.tailPtr();
    auto &run = tail ? tail->data() : m_txHead;
    if (!run.count) run = {ZuMv(setup), 1};
    else if (run.origin.gen == setup.gen) ++run.count;
    else m_txRuns.push(TxRun{ZuMv(setup), 1});
  }
  void txRejected(ZmRef<ZiIOBuf> buf) { sent(ZuMv(buf), false); }
  void txQueueFull(ZiTxContext &io, ZmRef<ZiIOBuf> buf) {
    if (m_txSetup && m_txSetup->link) {
      auto &full = m_txSetup->link->m_txFull;
      full.store_(full.load_() + 1);
    }
    sent(ZuMv(buf), false);
    io.close();
  }
  void txFailed() {
    while (auto buf = Tx::txQueue.shift()) sent(ZuMv(buf), false);
  }
  void sent(ZmRef<ZiIOBuf> buf, bool ok) {
    m_txCount = Tx::txQueue.count_();
    TxOrigin origin;
    if (m_txSetup) {
      origin = ZuMv(*m_txSetup);
      m_txSetup = nullptr;
    } else {
      ZmAssert(m_txHead.count);
      if (--m_txHead.count) origin = m_txHead.origin;
      else {
        origin = ZuMv(m_txHead.origin);
        if (auto next = m_txRuns.shift()) m_txHead = ZuMv(next->data());
      }
    }
    if (ok && origin.link) {
      auto &out = origin.link->m_txOutCount;
      out.store_(out.load_() + 1);
    }
    completeTx_(ZuMv(origin), ZuMv(buf), ok);
  }

  void sending(ZiTxContext &io) {
    if constexpr (decltype(physicalSending_<App>(0)){})
      app()->physicalSending(this, io);
  }

protected:
  void withLink_(LinkFn fn) {
    app()->rxRun([cxn = ZmRef(this), fn = ZuMv(fn)]() mutable {
      if (cxn->m_link && cxn->m_ready && !cxn->m_binding) fn(cxn->m_link);
      else if (!cxn->m_nativeGone) cxn->m_linkFn = ZuMv(fn);
    });
  }

private:
  template <typename A>
  static auto physicalSending_(int) ->
    decltype(ZuDeclVal<A *>()->physicalSending(ZuDeclVal<Cxn *>(),
      ZuDeclVal<ZiTxContext &>()), ZuTrue{});
  template <typename> static ZuFalse physicalSending_(long);

  void initialAttempt_(uint64_t attempt) {
    m_initialAttempt = attempt;
    m_dial = true;
  }
  void finishInitialDial_() {
    if (!m_initialDial) return;
    m_initialDial = false;
    app()->pendingDialDone_();
  }

  bool bindable_(Link *target) const {
    return m_tracked && m_rxCurrent.load_() && !m_nativeGone && !m_binding &&
      up() && target && target->app() == app() && !target->closing_() &&
      !target->bindTo_() && app()->bindAllowed_();
  }

  void rejectInitial_(Link *initial) {
    if (m_rxGen) return;
    if (initial && initial->app() == app() && initial->connectAttempt_(m_initialAttempt)) {
      initial->bindingRejected_(this);
      app()->releaseLink_(initial);
    }
    disconnect_(false);
  }

  void connected_(ZmRef<Link> initial, bool dial) {
    ZmAssert(app()->rxInvoked());
    m_tracked = true;
    bool admit = app()->trackCxn_(this, !initial);
    m_rxCurrent = admit;
    // A preselected dial still owns its stop barrier until attach or retirement.
    if (dial && initial) m_initialDial = true;
    else if (dial) app()->pendingDialDone_();
    if (admit && initial && initial->app() == app() &&
        initial->connectAttempt_(m_initialAttempt)) {
      auto target = initial.ptr();
      bind_(target, [cxn = this, initial = ZuMv(initial)](bool ok) {
	if (!ok) cxn->rejectInitial_(initial.ptr());
      });
      app()->physicalConnected(this);
      return;
    }
    app()->physicalConnected(this);
    if (!admit || initial) {
      rejectInitial_(initial.ptr());
      return;
    }
    if (!m_rxCurrent.load_()) return;
    unsigned timeout = app()->pendingTimeout_();
    if (timeout) mx()->add(
      &m_pendingTimer, Zm::now(timeout), ZmScheduler::Update,
      [cxn = ZmRef(this)](auto &&arm) {
        return arm([cxn] {
          cxn->app()->txRun([cxn] { if (!cxn->txGen_()) cxn->closeTx_(false); });
        });
      }, app()->rxThread());
    app()->pendingConnected(this);
  }

  void disconnected_(bool peer) {
    ZmAssert(app()->rxInvoked());
    m_nativeGone = true;
    m_peerClosed = peer;
    m_rxCurrent = 0;
    mx()->del(&m_pendingTimer);
    if (!m_binding && (!m_link || !m_link->bindTo_())) retireClosed_();
  }

  void retireClosed_() {
    ZmAssert(app()->rxInvoked());
    if (m_retiring) return;
    m_retiring = true;
    ZmRef<Link> owner = m_link;
    m_link = nullptr;
    if (owner) {
      owner->detach_();
      owner->retiring_(this);
    }
    if (m_rxCap) m_rxQueued.xchAdd(-m_rxStream.length());
    m_rxStream.clean();
    m_linkFn = {};
    m_rxCount = 0;
    app()->txRun([cxn = ZmRef(this), owner = ZuMv(owner)]() mutable {
      cxn->m_txTerminal = true;
      if (owner && owner->txCxn_() == cxn) owner->publishTx_({});
      cxn->mx()->txRun([cxn = ZuMv(cxn), owner = ZuMv(owner)]() mutable {
        cxn->txFailed();
        cxn->m_txCount = 0;
        cxn->app()->rxRun([cxn = ZuMv(cxn), owner = ZuMv(owner)] {
          if (owner && owner->retiring_() == cxn) {
            owner->retiring_(nullptr);
            owner->lost_(cxn.ptr(), cxn->m_peerClosed, false);
          }
          if (cxn->m_tracked) {
            cxn->app()->physicalDisconnected(cxn.ptr());
            cxn->app()->retireCxn_(cxn.ptr());
            cxn->finishInitialDial_();
          }
        });
      });
    });
  }

  uint64_t txGen_() const {
    ZmAssert(app()->txInvoked());
    return m_txGen;
  }
  bool canSend_(uint64_t gen) const {
    ZmAssert(app()->txInvoked());
    return m_txGen == gen && !m_txTerminal && up();
  }
  void closeTx_(bool notify) {
    ZmAssert(app()->txInvoked());
    m_txTerminal = true;
    if (notify) ZiConnection::disconnect();
    else close();
  }

  void bound_(
    ZmRef<Link> target, ZmRef<Link> source, ZmRef<Cxn> incumbent,
    bool ok, BindFn done)
  {
    ZmAssert(app()->rxInvoked());
    m_binding = false;
    target->bindTo_(nullptr);
    if (source) source->bindTo_(nullptr);
    if (!ok) {
      if (done) done(false);
      if (incumbent && incumbent->m_nativeGone) incumbent->retireClosed_();
      if (m_nativeGone) retireClosed_();
      else if (source) drainRx_();
      return;
    }
    const auto gen = ++m_rxGen;
    auto retiring = ZmRef(target->retiring_());
    target->retiring_(nullptr);
    if (source) source->detach_();
    if (incumbent) {
      incumbent->m_link = nullptr;
      incumbent->m_rxCurrent = 0;
      if (incumbent->m_nativeGone) incumbent->retireClosed_();
      else incumbent->close();
    }
    m_link = target.ptr();
    m_ready = false;
    m_paused = false;
    mx()->del(&m_pendingTimer);
    target->attach_(this, gen);
    app()->boundCxn_(this);
    finishInitialDial_();
    app()->linkConnected_();
    if (source) source->lost_(this, false, false);
    if (incumbent) target->lost_(incumbent.ptr(), false, true);
    if (retiring) target->lost_(retiring.ptr(), retiring->m_peerClosed, true);

    if (m_link != target || m_rxGen != gen || m_nativeGone) {
      if (done) done(false);
      if (m_nativeGone) retireClosed_();
      return;
    }
    if (!target->connectSocket_(incumbent || retiring)) {
      if (done) done(false);
      if (m_link == target && m_rxGen == gen) target->disconnect_(false);
      return;
    }
    // Protocol Tx bind work posted by connectSocket_ precedes the ready callback.
    app()->txRun([
      cxn = ZmRef(this), target = ZuMv(target), gen, done = ZuMv(done)
    ]() mutable {
      bool published = cxn->canSend_(gen);
      if (published) target->publishTx_({cxn, gen});
      cxn->app()->rxRun([
        cxn = ZuMv(cxn), target = ZuMv(target), gen, published, done = ZuMv(done)
      ]() mutable {
        bool ready = published && cxn->m_link == target && cxn->m_rxGen == gen &&
          !cxn->m_nativeGone && !target->closing_() && target->connectReady_();
        if (ready) {
          cxn->m_ready = true;
          target->connected(Connected{});
        }
        if (done) done(ready && cxn->m_link == target && cxn->m_rxGen == gen);
        if (!ready && cxn->m_link == target && cxn->m_rxGen == gen && !cxn->m_binding)
          target->disconnect_(false);
        cxn->drainRx_();
        if (cxn->m_linkFn && cxn->m_rxGen == gen && cxn->m_ready && !cxn->m_binding &&
            !target->closing_()) {
          auto fn = ZuMv(cxn->m_linkFn);
          fn(target.ptr());
        }
      });
    });
  }

  ZiRxFn rxFn_() {
    return ZiRxFn{this, [](Cxn *cxn, ZiRxContext &io) { return cxn->recvBuf_(io); }};
  }
  ZmRef<ZiIOBuf> allocRxBuf_() {
    const auto &ci = info();
    return ci.rxAllocator->allocBuf(this, 0, ci.mps);
  }
  bool recvBuf_(ZiRxContext &io) {
    if (io.buf && io.buf->length) {
      auto buf = ZuMv(io.buf);
      if (m_rxCap) m_rxQueued.xchAdd(buf->length);
      app()->rxRun([cxn = ZmRef(this), buf = ZuMv(buf)]() mutable {
        cxn->rcvd_(ZuMv(buf));
      });
      if (m_rxCap && rxQueued() >= rxHigh_()) {
        io.complete();
        m_rxParked = 1;
        // Consumption may have crossed the watermark before the park.
        rxWake_();
        return true;
      }
    }
    io.buf = allocRxBuf_();
    if (ZuUnlikely(!io.buf)) io.disconnect();
    return true;
  }
  uint64_t rxHigh_() const {
    const auto &ci = info();
    unsigned size = ci.rxAllocator->capacity();
    if (size > ci.mps) size = ci.mps;
    return m_rxCap > UINT64_MAX - size ? UINT64_MAX : m_rxCap + size;
  }
  void rxWake_() {
    if (rxQueued() >= m_rxCap || !m_rxParked.xch(0)) return;
    mx()->rxRun([cxn = ZmRef(this)] {
      if (cxn->m_rxCurrent.load_() && cxn->rxUp().load_())
        cxn->ZiConnection::recv_(cxn->rxFn_());
    });
  }
  void rcvd_(ZmRef<ZiIOBuf> buf) {
    ZmAssert(app()->rxInvoked());
    if (ZuUnlikely(!m_rxCurrent.load_())) {
      if (m_rxCap) m_rxQueued.xchAdd(-uint64_t(buf->length));
      return;
    }
    if (m_link) m_link->m_rxIngress.add(buf->length);
    m_rxStream.push(ZuMv(buf));
    drainRx_();
  }
  void drainRx_() {
    ZmAssert(app()->rxInvoked());
    if (m_rxAccounting) return;
    if (m_binding || !m_rxCurrent.load_() ||
        (m_link ? (!m_ready || m_link->closing_()) : m_paused)) {
      m_rxCount.store_(m_rxStream.count_());
      return;
    }
    uint64_t before = m_rxStream.length();
    m_rxAccounting = true;
    while (m_rxStream && m_rxCurrent.load_() && !m_binding && !m_paused) {
      auto link = ZmRef(m_link);
      if (link && link->closing_()) break;
      uint64_t beforeCall = m_rxStream.length();
      int n = link ? link->process(m_rxStream) : app()->processPending(this, m_rxStream);
      if (link && m_rxStream.length() < beforeCall)
        link->m_rxTraffic.add(beforeCall - m_rxStream.length());
      if (!n) break;
      if (ZuUnlikely(n < 0)) {
        if (link) link->disconnect_();
        else disconnect_(false);
        break;
      }
    }
    m_rxAccounting = false;
    m_rxCount = m_rxStream.count_();
    rxProgress_(before - m_rxStream.length());
  }
  void rxProgress_(uint64_t n) {
    ZmAssert(app()->rxInvoked());
    if (!m_rxCap || !n || m_rxAccounting) return;
    m_rxQueued.xchAdd(-n);
    if (m_rxCurrent.load_()) rxWake_();
  }

  void completeTx_(TxOrigin origin, ZmRef<ZiIOBuf> buf, bool ok) {
    if (!origin.link) return;
    app()->rxRun([
      cxn = ZmRef(this), origin = ZuMv(origin), buf = ZuMv(buf), ok
    ]() mutable {
      // Completion belongs to the admitting binding even if Rx has moved on.
      origin.link->bindingSent(cxn.ptr(), origin.gen, ZuMv(buf), ok);
    });
  }

  void sendBuf_(TxOrigin origin, ZmRef<ZiIOBuf> buf, bool finish) {
    ZmAssert(app()->txInvoked());
    if (finish) m_txTerminal = true;
    if (buf) buf->owner = this;
    mx()->txRun([
      cxn = ZmRef(this), origin = ZuMv(origin), buf = ZuMv(buf), finish
    ]() mutable {
      if (ZuUnlikely(!cxn->up() || cxn->txContext().state)) {
        if (buf) cxn->completeTx_(ZuMv(origin), ZuMv(buf), false);
        return;
      }
      cxn->m_txSetup = buf ? &origin : nullptr;
      cxn->ZiConnection::send_(ZiTxFn{
        [buf = ZuMv(buf), finish](ZiTxContext &io) mutable {
          auto cxn = static_cast<Cxn *>(io.cxn);
          bool ready = cxn->Tx::send_(ZuMv(buf), io, finish);
          cxn->m_txCount = cxn->Tx::txQueue.count_();
          return ready;
        }});
      cxn->m_txSetup = nullptr;
    });
  }

  // Native I/O Tx. The inline head covers the common single-binding queue.
  TxRun			m_txHead;
  TxRuns		m_txRuns;
  TxOrigin		*m_txSetup = nullptr;

  // Immutable physical configuration.
  using Allocator = Zi::IOBufAllocator;
  App			*const m_app;
  Allocator		*const m_txAllocator;
  const uint64_t	m_rxCap;
  // Consumed by native Rx during installation.
  ZmRef<Link>		m_initial;
  uint64_t		m_initialAttempt = 0;
  bool			m_dial;
  bool			m_initialDial = false; // application Rx

  // Application Tx.
  uint64_t		m_txGen = 0;
  bool			m_txTerminal = false;

  // Shared between the application and native I/O owners.
  alignas(Zm::CacheLineSize)
  ZmAtomic<uint64_t>	m_rxQueued{0};
  ZmAtomic<unsigned>	m_rxParked{0};
  ZmAtomic<unsigned>	m_rxCurrent{0};
  ZmAtomic<unsigned>	m_rxCount{0};
  ZmAtomic<unsigned>	m_txCount{0};

  // Application Rx.
  alignas(Zm::CacheLineSize)
  RxStream		m_rxStream;
  ZmScheduler::Timer	m_pendingTimer;
  LinkFn		m_linkFn;
  Link			*m_link = nullptr;
  uint64_t		m_rxGen = 0;
  bool			m_rxAccounting = false;
  bool			m_ready = false;
  bool			m_tracked = false;
  bool			m_binding = false;
  bool			m_paused = false;
  bool			m_nativeGone = false;
  bool			m_peerClosed = false;
  bool			m_retiring = false;
};

template <
  unsigned Size = ZiIOBuf_DefltSize,
  unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = "Ztcp.RxBuf">
using RxBufAlloc = Ztcp_::RxBufAlloc<Size, MaxSize, HeapID>;

template <
  unsigned Size = ZiIOBuf_DefltSize,
  unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = "Ztcp.TxBuf">
using TxBufAlloc = Ztcp_::TxBufAlloc<Size, MaxSize, HeapID>;

template <
  typename App, typename Impl, typename RxBufAlloc_, typename TxBufAlloc_>
class Link :
  public ZmPolymorph,
  public Ztc::Link
{
  ZuAssert((ZuIs_<typename RxBufAlloc_::Buf, Ztcp_::RxQueue::Node>{}));
  ZuAssert((ZuIs_<typename TxBufAlloc_::Buf, ZiIOBuf>{}));

  class TelQueue final : public Ztc::Queue {
  public:
    TelQueue(const Link *link, Ztc::QueueType::T type) :
      m_link{link}, m_type{type} { }

    TelKey telKey() const override {
      auto linkKey = m_link->telKey();
      return {linkKey.template p<0>(), linkKey.template p<1>(), m_type};
    }
    void telemetry(Ztc::QueueTelemetry &data) const override {
      if (m_type == Ztc::QueueType::Rx)
	m_link->rxQueueTelemetry_(data);
      else
	m_link->txQueueTelemetry_(data);
    }

  private:
    const Link			*m_link;
    const Ztc::QueueType::T	m_type;
  };

public:
  using RxBufAlloc = RxBufAlloc_;
  using TxBufAlloc = TxBufAlloc_;
  using RxAllocator = Zi::IOBufAllocator;
  using TxAllocator = Zi::IOBufAllocator;
  using Cxn = Ztcp::Cxn<App, Impl>;
  using CxnRef = ZmRef<Cxn>;
  using Stream = Impl;
  using StreamRef = Impl *;

friend Cxn;

  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }

  Link(App *app) : Link{app, ZuID{} << "tcp:" <<
    ZuBoxPtr(this).hex<false, ZuFmt::Alt<>>()} { }
  Link(App *app, ZuID id) : m_app{app}, m_id{ZuMv(id)} {
    app->linkAdded_(this);
  }
  ~Link() { app()->linkDeleted_(this, state_()); }

  App *app() const { return m_app; }
  static Zi::IOBufAllocator *rxAllocator(ZiMultiplex *mx) {
    return [mx]<
      Zi::IOBufType::T Type, typename Buf, unsigned Size, unsigned Align,
      typename HeapID, unsigned VHMaxSize, auto Grow
    >(Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow> *) {
      return mx->allocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>();
    }(static_cast<RxBufAlloc *>(nullptr));
  }
  static Zi::IOBufAllocator *txAllocator(ZiMultiplex *mx) {
    return [mx]<
      Zi::IOBufType::T Type, typename Buf, unsigned Size, unsigned Align,
      typename HeapID, unsigned VHMaxSize, auto Grow
    >(Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow> *) {
      return mx->allocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>();
    }(static_cast<TxBufAlloc *>(nullptr));
  }
  RxAllocator *rxAllocator() const {
    return static_cast<RxAllocator *>(app()->rxAllocator());
  }
  TxAllocator *txAllocator() const {
    return static_cast<TxAllocator *>(app()->txAllocator());
  }
  Cxn *cxn() const { return m_cxn; } // application Rx
  uint64_t rxBindingGeneration() const {
    ZmAssert(app()->rxInvoked());
    return m_rxGen;
  }
  CxnRef cxnRef() const { return route_().cxn; }
  StreamRef stream() { return impl(); }

  TelKey telKey() const override {
    return {app()->telKey().template p<1>(), m_id, Ztc::LinkType::TCP};
  }
  void telemetry(Ztc::LinkTelemetry &data) const override {
    data.hubID = app()->telKey().template p<1>();
    data.id = m_id;
    m_rxTraffic.read(data.rxCalls, data.rxBytes);
    m_txTraffic.read(data.txCalls, data.txBytes);
    data.trafficMeasured = true;
    data.reconnects = 0;
    data.type = Ztc::LinkType::TCP;
    data.state = state_();
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn fn) const override {
    TelQueue rxQueue{this, Ztc::QueueType::Rx};
    fn(&rxQueue);
    TelQueue txQueue{this, Ztc::QueueType::Tx};
    fn(&txQueue);
    return 2;
  }
  void up() override { impl()->up_(); }
  void down() override { disconnect(); }

private:
  struct Route {
    CxnRef		cxn;
    uint64_t		gen = 0;

    bool operator !() const { return !cxn; }
    ZuOpBool
    bool operator ==(const Route &r) const { return cxn == r.cxn && gen == r.gen; }
  };

  Cxn *bindTo_() const { return m_bindTo; }
  void bindTo_(Cxn *cxn) { m_bindTo = cxn; }
  Cxn *retiring_() const { return m_retiring; }
  void retiring_(Cxn *cxn) { m_retiring = cxn; }
  bool closing_() const { return state_() == LinkState::Disconnecting; }

  void attach_(Cxn *cxn, uint64_t gen) {
    ZmAssert(app()->rxInvoked());
    m_cxn = cxn;
    m_rxGen = gen;
    impl()->connectBound_();
    state_(LinkState::Up);
  }
  void detach_() {
    ZmAssert(app()->rxInvoked());
    m_cxn = nullptr;
    m_rxGen = 0;
    state_(LinkState::Down);
  }
  void lost_(Cxn *origin, bool peer, bool replacing) {
    ZmAssert(app()->rxInvoked());
    if (!m_cxn) impl()->connectClosed_();
    impl()->bindingLost(origin, peer, replacing);
    if (!m_cxn && !m_bindTo) app()->releaseLink_(impl());
    app()->linkDisconnected_();
  }

  void publishTx_(Route route) {
    ZmAssert(app()->txInvoked());
    ZmGuard guard{m_routeLock};
    m_txRoute = ZuMv(route);
  }
  Route txRoute() const {
    ZmGuard guard{m_routeLock};
    return m_txRoute;
  }

public:
  void drainRx_() {
    ZmAssert(app()->rxInvoked());
    if (auto cxn = m_cxn) cxn->drainRx_();
  }
  void rxCap_(uint64_t cap) { m_rxCap = cap; }
  uint64_t rxCap_() const { return m_rxCap; }

  void rxProgress_(Cxn *cxn, uint64_t n) {
    ZmAssert(app()->rxInvoked());
    if (m_cxn == cxn && cxn) cxn->rxProgress_(n);
  }

  Cxn *txCxn_() const {
    ZmAssert(app()->txInvoked());
    return m_txRoute.cxn;
  }
  uint64_t txBindingGen_() const {
    ZmAssert(app()->txInvoked());
    return m_txRoute.gen;
  }
  unsigned txBufSize_() const {
    if (auto route = route_()) return route.cxn->txBufSize_();
    return txAllocator()->size;
  }
  ZmRef<ZiIOBuf> allocTxBuf_() {
    if (auto route = route_()) return route.cxn->allocTxBuf_();
    return nullptr;
  }

private:
  Route route_() const {
    if (app()->txInvoked()) return m_txRoute;
    if (app()->rxInvoked()) return {m_cxn, m_rxGen};
    return txRoute();
  }

public:
  template <bool AppThread>
  class TxStream_ : public Zi::TxStream<TxStream_<AppThread>> {
    using Base = Zi::TxStream<TxStream_<AppThread>>;

  public:
    TxStream_(Link &link) :
      Base(link.txBufSize_(),
	link.txAllocator()->headRoom, link.txAllocator()->tailRoom),
      m_link{link.impl()}, m_route{link.route_()}
    {
    }

    ~TxStream_() { this->flush(); }
    TxStream_(TxStream_ &&) = default;
    TxStream_ &operator =(TxStream_ &&) = default;

    ZmRef<ZiIOBuf> allocBuf_(unsigned skip) {
      if (!m_route) return nullptr;
      auto buf = m_route.cxn->allocTxBuf_();
      if (ZuUnlikely(!buf)) return nullptr;
      if (skip < buf->skip) skip = buf->skip;
      if (ZuUnlikely(skip > buf->size ||
	  Base::tailRoom() > buf->size - skip))
	return nullptr;
      buf->skip = skip;
      return buf;
    }

    bool sendBuf_(ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
      bool finish = flags & Zi::SendFlags::Finish();
      if constexpr (AppThread)
	return static_cast<Link *>(m_link.ptr())->send(m_route, ZuMv(buf), finish);
      else
	return static_cast<Link *>(m_link.ptr())->send_(m_route, ZuMv(buf), finish);
    }

  private:
    // immutable
    ZmRef<Impl>	m_link;
    Route	m_route;
  };


public:
  void txErrorFn(ZiTxErrorFn fn) { m_txErrorFn = ZuMv(fn); }

  auto txStream() {
    ZmAssert(!app()->txInvoked());
    return TxStream_<true>{*this};
  }
  auto txStream_() { // direct call from within tx thread
    ZmAssert(app()->txInvoked());
    return TxStream_<false>{*this};
  }

  bool send(ZmRef<ZiIOBuf> buf, bool finish = false) {
    return send(route_(), ZuMv(buf), finish);
  }

private:
  bool send(Route route, ZmRef<ZiIOBuf> buf, bool finish) {
    if (ZuUnlikely(!route || (buf ? buf->failed() || !buf->length : !finish)))
      return tcpTxError_("TCP connection is closed for transmission");
    app()->txInvoke([
      impl = ZmRef(this->impl()), route = ZuMv(route), buf = ZuMv(buf), finish
    ]() mutable {
      static_cast<Link *>(impl.ptr())->send_(route, ZuMv(buf), finish);
    });
    return true;
  }

protected:
  bool send_(ZmRef<ZiIOBuf> buf, bool finish = false) {
    return send_(m_txRoute, ZuMv(buf), finish);
  }

  bool sendBound_(ZmRef<ZiIOBuf> buf, const Cxn *cxn, uint64_t generation) {
    ZmAssert(app()->txInvoked());
    return m_txRoute.cxn.ptr() == cxn && m_txRoute.gen == generation &&
      send_(m_txRoute, ZuMv(buf), false);
  }

  void txAccepted_(uint64_t bytes) {
    ZmAssert(app()->txInvoked());
    m_txTraffic.add(bytes);
  }

private:
  bool send_(const Route &route, ZmRef<ZiIOBuf> buf, bool finish) {
    ZmAssert(app()->txInvoked());
    if (ZuUnlikely(!route || route != m_txRoute ||
        !route.cxn->canSend_(route.gen) || (buf ? buf->failed() || !buf->length : !finish))) {
      queueTxError_(route, ZuMv(buf));
      return false;
    }
    if (buf) txAccepted_(buf->length);
    route.cxn->sendBuf_({ZmRef(impl()), route.gen}, ZuMv(buf), finish);
    return true;
  }

public:
  void bindingLost(Cxn *, bool peer, bool replacing) {
    if (!replacing) impl()->disconnected(peer);
  }

  void bindingSent(Cxn *, uint64_t, ZmRef<ZiIOBuf> buf, bool ok) {
    impl()->sent(ZuMv(buf), ok);
  }
  void sent(ZmRef<ZiIOBuf>, bool ok) {
    if (ZuUnlikely(!ok)) tcpTxError_("TCP transmit failed");
  }

public:
  void disconnect() {
    if (app()->rxInvoked()) { disconnect_(); return; }
    app()->rxRun([owner = ZmRef(impl()), route = route_()] {
      if (route == owner->route_()) owner->disconnect_();
    });
  }
  void disconnect_(bool notify = true) {
    ZmAssert(app()->rxInvoked());
    impl()->cancelReconn_();
    impl()->stopConnect_();
    if (!m_cxn) {
      state_(LinkState::Down);
      return;
    }
    if (closing_()) return;
    state_(LinkState::Disconnecting);
    app()->txRun([cxn = m_cxn, gen = m_rxGen, notify] {
      if (cxn->txGen_() == gen) cxn->closeTx_(notify);
    });
  }

protected:
  void up_() { }
  void cancelReconn_() { }
  void stopConnect_() { }
  bool bindAllowed_(Cxn *, bool) { return true; }
  void bindingRejected_(Cxn *) { }
  bool connectAttempt_(uint64_t) const { return true; }
  void connectBound_() { }
  bool connectSocket_(bool) { return true; }
  bool connectReady_() { return true; }
  void connectClosed_() { }


private:
  bool tcpTxError_(ZuCSpan message) {
    auto e = ZeEXCEPT(Error, "Ztcp", message);
    if (m_txErrorFn) m_txErrorFn(e);
    return false;
  }

  void queueTxError_(Route route, ZmRef<ZiIOBuf> buf) {
    app()->rxRun([
      owner = ZmRef(impl()), route = ZuMv(route), buf = ZuMv(buf)
    ]() mutable {
      if (buf) {
        owner->bindingSent(route.cxn.ptr(), route.gen, ZuMv(buf), false);
      } else {
        auto e = ZeEXCEPT(Error, "Ztcp", "TCP connection is closed for transmission");
        bool close = owner->m_txErrorFn && !owner->m_txErrorFn(e);
        if (close && route && route == owner->route_()) owner->disconnect_(false);
      }
    });
  }

  LinkState::T state_() const { return LinkState::T(m_state.load_()); }

protected:
  void state_(LinkState::T state) {
    auto old = LinkState::T(m_state.xch(unsigned(state)));
    if (old != state) app()->linkState_(old, state);
  }

private:
  void rxQueueTelemetry_(Ztc::QueueTelemetry &data) const {
    data.ownerID = app()->telKey().template p<1>();
    data.id = m_id;
    m_rxIngress.read(data.inCount, data.inBytes);
    uint64_t calls;
    m_rxTraffic.read(calls, data.outBytes);
    data.outCount = 0;
    auto cxn = txRoute();
    data.count = cxn ? cxn.cxn->rxCount() : 0;
    data.size = 0;
    data.full = 0;
    data.type = Ztc::QueueType::Rx;
    data.occupancyUnit = Ztc::QueueUnit::Buffers;
    data.occupancyNs = 0;
    data.capacityUnit = Ztc::QueueUnit::None;
    data.departureUnit = Ztc::QueueUnit::Bytes;
    data.fullMeasured = false;
    data.ownerKind = Ztc::QueueOwnerKind::Link;
    data.ownerProtocol = Ztc::LinkType::TCP;
    data.ownerEngineID = data.ownerID;
    data.ownerObjectID = data.id;
  }

  void txQueueTelemetry_(Ztc::QueueTelemetry &data) const {
    data.ownerID = app()->telKey().template p<1>();
    data.id = m_id;
    m_txIngress.read(data.inCount, data.inBytes);
    data.outBytes = 0;
    data.outCount = m_txOutCount.load_();
    auto cxn = txRoute();
    data.count = cxn ? cxn.cxn->txCount() : 0;
    data.size = cxn ? cxn.cxn->maxQueueLen() : 0;
    data.full = m_txFull.load_();
    data.type = Ztc::QueueType::Tx;
    data.occupancyUnit = Ztc::QueueUnit::Buffers;
    data.occupancyNs = 0;
    data.capacityUnit = Ztc::QueueUnit::Buffers;
    data.departureUnit = Ztc::QueueUnit::Buffers;
    data.fullMeasured = true;
    data.ownerKind = Ztc::QueueOwnerKind::Link;
    data.ownerProtocol = Ztc::LinkType::TCP;
    data.ownerEngineID = data.ownerID;
    data.ownerObjectID = data.id;
  }

  // immutable
  App			*m_app = nullptr;
  const ZuID		m_id;

  // shared
  ZmAtomic<unsigned>	m_state = unsigned(LinkState::Down);
  // Configured before the link is used, then stable.
  ZiTxErrorFn		m_txErrorFn;
  // Set by the enclosing FIX link before connection setup, then immutable.
  uint64_t		m_rxCap = 0;
  // Application Rx.
  alignas(Zm::CacheLineSize)
  Ztc::LinkTraffic	m_rxTraffic;
  Ztc::LinkTraffic	m_rxIngress;
  CxnRef		m_cxn;
  Cxn			*m_bindTo = nullptr;
  Cxn			*m_retiring = nullptr;
  uint64_t		m_rxGen = 0;

  // App Tx publishes the retained route for public writers and telemetry.
  mutable ZmPLock	m_routeLock;
  Route			m_txRoute;

  // Application Tx writes, telemetry reads.
  alignas(Zm::CacheLineSize)
  Ztc::LinkTraffic	m_txTraffic;

  // Native Tx owns completion and overflow observations.
  alignas(Zm::CacheLineSize)
  Ztc::LinkTraffic	m_txIngress;
  ZmAtomic<uint64_t>	m_txOutCount = 0;
  ZmAtomic<uint32_t>	m_txFull = 0;
};

template <
  typename App, typename Impl,
  typename RxBufAlloc_ = Ztcp::RxBufAlloc<>,
  typename TxBufAlloc_ = Ztcp::TxBufAlloc<>>
class CliLink :
  public Link<App, Impl, RxBufAlloc_, TxBufAlloc_> {
public:
  using Cxn = Ztcp::Cxn<App, Impl>;
  using RxBufAlloc = RxBufAlloc_;
  using TxBufAlloc = TxBufAlloc_;
  using Base = Link<App, Impl, RxBufAlloc, TxBufAlloc>;

  using Base::impl;
  using Base::app;

friend Base;
template <typename> friend class Client;

  CliLink(App *app) : Base{app} { }
  CliLink(App *app, ZuID id) : Base{app, ZuMv(id)} { }
  CliLink(App *app, Host server, uint16_t port) :
      Base{app}, m_server{ZuMv(server)}, m_port{port} { }
  CliLink(App *app, ZuID id, Host server, uint16_t port) :
      Base{app, ZuMv(id)}, m_server{ZuMv(server)}, m_port{port} { }

  void connect() {
    app()->rxInvoke([owner = ZmRef(impl())] { owner->connect_(); });
  }
  void connect(Host server, uint16_t port) {
    app()->rxInvoke([
      owner = ZmRef(impl()), server = ZuMv(server), port
    ]() mutable {
      static_cast<CliLink *>(owner.ptr())->connect_(ZuMv(server), port);
    });
  }


  const Host &server() const { return m_server; }
  uint16_t port() const { return m_port; }

  void connect_() { // direct call from within rx thread
    ZiAssert(app()->rxInvoked(), "Ztcp", (),
      "TCP connect outside Rx thread", return);
    if (m_connectBusy || Base::cxn() || !app()->running()) return;
    if (!impl()->connectAllowed_()) { retryConnect_(); return; }
    if (!app()->beginDial_()) return;
    cancelReconn_();
    m_connectBusy = true;
    m_connectStopping = false;
    this->state_(LinkState::Connecting);
    auto attempt = ++m_connectAttempt;
    // Consume the resolver through its terminal continuation, including both
    // address families. Move the retained owner into the application post.
    ZiResolver::resolve(m_server, ZiResolver_::ResolveFn{
      [owner = ZmRef(impl()), attempt, ip = ZiIP{}](auto result) mutable {
	if (result.template is<ZiIP>()) {
	  if (!ip) ip = result.template p<ZiIP>();
	  return true;
	}
	auto app = owner->app();
	app->rxRun([owner = ZuMv(owner), ip, attempt] { owner->resolved_(ip, attempt); });
	return false;
      }});
  }

private:
  void connect_(Host server, uint16_t port) {
    ZmAssert(app()->rxInvoked());
    if (m_connectBusy || Base::cxn() || !impl()->connectAllowed_()) return;
    m_server = ZuMv(server);
    m_port = port;
    connect_();
  }

public:
  bool connectAllowed_() const { return true; }
  void connectRetired_() { }
  bool connectAttempt_(uint64_t attempt) const {
    return !attempt || attempt == m_connectAttempt;
  }
  void connectBound_() {
    cancelReconn_();
    ++m_connectAttempt;
    m_connectBusy = true;
  }
  bool connectSocket_(bool) { return !m_connectStopping; }
  bool connectReady_() { return !m_connectStopping; }
  bool bindAllowed_(Cxn *, bool attaching) const { return !attaching || !m_connectStopping; }
  void bindingRejected_(Cxn *) {
    m_connectBusy = false;
    if (!Base::cxn()) this->state_(
      m_connectStopping || !app()->bindAllowed_() ? LinkState::Down : LinkState::Failed);
    impl()->connectRetired_();
  }
  void connectClosed_() { m_connectBusy = false; }
  // Shutdown stops new setup work, but submitted DNS/socket operations drain
  // through their ordinary completion. The hub/multiplex must remain alive.
  void stopConnect_() { m_connectStopping = true; }
  void resolved_(ZiIP ip, uint64_t attempt) {
    if (!connectAttempt_(attempt)) {
      app()->pendingDialDone_();
      return;
    }
    // A submitted DNS failure still completes the originating link setup.
    if (!ip) { setupFailed_(true, attempt); return; }
    if (m_connectStopping || !app()->bindAllowed_()) {
      m_connectBusy = false;
      this->state_(LinkState::Down);
      impl()->connectRetired_();
      app()->pendingDialDone_();
      return;
    }
    impl()->connectIP_(ip);
  }
  void setupFailed_(bool transient, uint64_t attempt) {
    if (connectAttempt_(attempt)) {
      m_connectBusy = false;
      impl()->connectRetired_();
      if (!m_connectStopping && app()->bindAllowed_()) {
        this->state_(LinkState::Failed);
        impl()->connectFailed(transient);
      }
    }
    app()->pendingDialDone_();
  }
  void connectIP_(ZiIP ip) {
    auto attempt = m_connectAttempt;
    app()->mx()->connect(
      ZiConnectFn{[owner = ZmRef(impl()), attempt](const ZiCxnInfo &ci) -> ZiConnection * {
        auto cxn = new Cxn(owner->app(), ci, owner.ptr());
        cxn->initialAttempt_(attempt);
        return cxn;
      }},
      ZiFailFn{[owner = ZmRef(impl()), attempt](bool transient) {
        owner->app()->rxRun([owner, transient, attempt] {
          owner->setupFailed_(transient, attempt);
        });
      }}, ZiIP{}, 0, ip, m_port, app()->rxAllocator());
  }

  void connectFailed(bool transient) {
    ZiAssert(app()->rxInvoked(), "Ztcp", (),
      "TCP connect failure outside Rx thread", return);
    if (m_connectStopping) return;
    if (!Base::cxn()) this->state_(LinkState::Failed);
    if (!transient || !retryConnect_())
      app()->error_(ZeEXCEPT(Error, "Ztcp", "connect failed"));
  }

protected:
  void up_() { connect(); }

private:
  void retryConnect_(uint64_t serial) {
    if (m_reconnSerial == serial) connect_();
  }
  bool retryConnect_() {
    unsigned freq = app()->reconnFreq();
    if (!freq) return false;
    auto serial = ++m_reconnSerial;
    app()->mx()->del(&m_reconnTimer);
    app()->mx()->add(&m_reconnTimer, Zm::now(freq), ZmScheduler::Update,
      [this, serial](auto &&arm) {
	return arm([this, serial]() { retryConnect_(serial); });
      }, app()->rxThread());
    return true;
  }
  void cancelReconn_() {
    ZiAssert(app()->rxInvoked(), "Ztcp", (),
      "TCP reconnect cancellation outside Rx thread", return);
    ++m_reconnSerial;
    app()->mx()->del(&m_reconnTimer);
  }

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  ZmScheduler::Timer	m_reconnTimer;
  uint64_t m_reconnSerial = 0;
  uint64_t m_connectAttempt = 0;
  bool m_connectBusy = false, m_connectStopping = false;
  Host			m_server;
  uint16_t		m_port = 0;
};

template <
  typename App, typename Impl,
  typename RxBufAlloc_ = Ztcp::RxBufAlloc<>,
  typename TxBufAlloc_ = Ztcp::TxBufAlloc<>>
class SrvLink :
  public Link<App, Impl, RxBufAlloc_, TxBufAlloc_> {
public:
  using Cxn = Ztcp::Cxn<App, Impl>;
  using RxBufAlloc = RxBufAlloc_;
  using TxBufAlloc = TxBufAlloc_;
  using Base = Link<App, Impl, RxBufAlloc, TxBufAlloc>;

  using Base::impl;
  using Base::app;

friend Base;
template <typename> friend class Server;

  SrvLink(App *app) : Base(app) { }
};

template <typename App_> class Hub :
  public ZmEngine<App_>,
  public Ztc::Hub {
friend ZmEngine<App_>;
template <typename, typename, typename, typename> friend class Link;
template <typename, typename, typename, typename> friend class CliLink;
template <typename, typename, typename, typename> friend class SrvLink;

public:
  using App = App_;
  using HubCtl = ZmEngine<App>;
  using Links = ZmHash<Ztc::Link *,
    ZmHashLock<ZmPLock,
      ZmHashHeapID<"Ztcp.Hub.Links">>>;

  using HubCtl::start;
  using HubCtl::stop;
  using HubCtl::state;

  const App *app() const { return static_cast<const App *>(this); }
  App *app() { return static_cast<App *>(this); }

  Hub() : m_id{ZuID{} << "tcp:" <<
    ZuBoxPtr(this).hex<false, ZuFmt::Alt<>>()} { }

  bool init(HubParams params) {
    return init_(ZuMv(params), [](const HubParams &) { return true; });
  }
  bool start() override { return HubCtl::start(); }
  bool stop() override { return HubCtl::stop(); }

  TelKey telKey() const override {
    return {Ztc::LinkType::TCP, m_id};
  }
  void telemetry(Ztc::HubTelemetry &data) const override {
    data.id = m_id;
    if (m_mx) data.mxID = m_mx->id();
    data.down = m_down.load_();
    data.disabled = 0;
    data.transient = m_transient.load_();
    data.up = m_up.load_();
    data.reconn = 0;
    data.failed = m_failed.load_();
    data.failedMeasured = true;
    data.nLinks = m_nLinks.load_();
    data.rxThread = m_rxThread;
    data.txThread = m_txThread;
    data.linkType = Ztc::LinkType::TCP;
    data.state = state();
    data.nCxns = m_live.count_();
    data.nPendingCxns = m_nPending.load_();
  }
  unsigned allLinks(Ztc::Hub::AllLinksFn fn) const override {
    return app()->allLinks_(ZuMv(fn));
  }
  unsigned allPools(Ztc::Hub::AllPoolsFn fn) const override {
    return app()->allPools_(ZuMv(fn));
  }

protected:
  template <typename Params, typename L>
  bool init_(Params params, L &&l) {
    m_errorFn = ZuMv(params.errorFn_);
    if (!m_errorFn) m_errorFn = defaultErrorFn();
    if (!validate_(params)) return false;
    auto rxAllocator = params.rxAllocator();
    if (!rxAllocator) rxAllocator = rxAlloc_(params.mx, 0);
    if (!rxAllocator || rxAllocator->type != Zi::IOBufType::Rx ||
	rxAllocator->mx != params.mx) {
      error_(ZeEXCEPT(Error, "Ztcp", "TCP Rx allocator must belong to the multiplexer"));
      return false;
    }
    m_mx = params.mx;
    m_rxAllocator = rxAllocator;
    m_txAllocator = params.txAllocator();
    m_pendingRxCap = params.pendingRxCap;
    m_pendingTimeout = params.pendingTimeout;
    m_maxPending = params.maxPending;
    m_rxThread = thread_(params.rxThread, m_mx->rxThread());
    m_txThread = thread_(params.txThread, m_mx->txThread());
    if (!ZuFwd<L>(l)(params)) return false;
    Ztc::HubMgr::add(this);
    m_registered = true;
    return true;
  }

private:
  template <typename A = App>
  static auto rxAlloc_(ZiMultiplex *mx, int) -> decltype(A::Link::rxAllocator(mx)) {
    return A::Link::rxAllocator(mx);
  }

  static Zi::IOBufAllocator *rxAlloc_(ZiMultiplex *mx, long) {
    return mx->allocator<Zi::IOBufType::Rx, ZiRxQueue::Node>();
  }

  unsigned thread_(const ParamString &id, unsigned deflt) const {
    return id ? m_mx->sid(id) : deflt;
  }

  template <typename Params>
  bool validate_(const Params &params) {
    if (ZuUnlikely(!params.mx)) {
      error_(ZeEXCEPT(Error, "Ztcp", "multiplexer is null"));
      return false;
    }
    unsigned rxThread = params.rxThread ?
      params.mx->sid(params.rxThread) : params.mx->rxThread();
    unsigned txThread = params.txThread ?
      params.mx->sid(params.txThread) : params.mx->txThread();
    if (!rxThread || rxThread > params.mx->params().nThreads()) {
      error_(ZeEXCEPT(Error, "Ztcp", ([thread = LogMsg{params.rxThread}](auto &s) {
	s << "invalid TCP Rx thread ID \"" << thread << '"';
      })));
      return false;
    }
    if (!txThread || txThread > params.mx->params().nThreads()) {
      error_(ZeEXCEPT(Error, "Ztcp", ([thread = LogMsg{params.txThread}](auto &s) {
	s << "invalid TCP Tx thread ID \"" << thread << '"';
      })));
      return false;
    }
    if (rxThread == txThread) {
      error_(ZeEXCEPT(Error, "Ztcp",
	"TCP Rx and Tx threads must differ"));
      return false;
    }
    if (!params.txAllocator() ||
	params.txAllocator()->type != Zi::IOBufType::TxTCP ||
	params.txAllocator()->mx != params.mx) {
      error_(ZeEXCEPT(Error, "Ztcp", "TCP Tx allocator must belong to the multiplexer"));
      return false;
    }
    return true;
  }

public:
  void final() {
    bool ok = HubCtl::lock(ZmEngineState::Stopped, [this]() {
      if (m_registered) {
	Ztc::HubMgr::del(this);
	m_registered = false;
      }
      final_();
      return true;
    });
    ZiAssert(ok, "Ztcp", (),
      "TCP hub finalization while not stopped", return);
  }

  ZiMultiplex *mx() const { return m_mx; }
  unsigned rxThread() const { return m_rxThread; }
  unsigned txThread() const { return m_txThread; }

  template <typename ...Args>
  void rxRun(Args &&...args) {
    m_mx->run(ZuFwd<Args>(args)..., m_rxThread);
  }
  template <typename ...Args>
  void rxInvoke(Args &&...args) {
    m_mx->invoke(ZuFwd<Args>(args)..., m_rxThread);
  }
  bool rxInvoked() { return m_mx->invoked(m_rxThread); }
  template <typename ...Args>
  void txRun(Args &&...args) {
    m_mx->run(ZuFwd<Args>(args)..., m_txThread);
  }
  template <typename ...Args>
  void txInvoke(Args &&...args) {
    m_mx->invoke(ZuFwd<Args>(args)..., m_txThread);
  }
  bool txInvoked() { return m_mx->invoked(m_txThread); }

  // Validate Tx TCP backing created by the underlying Mx.
  bool allocator(Zi::IOBufAllocator *a) {
    return a && a->type == Zi::IOBufType::TxTCP && m_mx &&
      a->mx == m_mx;
  }

  Zi::IOBufAllocator *rxAllocator() const { return m_rxAllocator; }
  Zi::IOBufAllocator *txAllocator() const { return m_txAllocator; }

  template <typename Cxn> int processPending(Cxn *, RxStream &) { return -1; }
  template <typename Cxn> void pendingConnected(Cxn *) { }
  template <typename Cxn> void physicalConnected(Cxn *) { }
  template <typename Cxn> void physicalDisconnected(Cxn *) { }
  void pendingDialDone_() { }

  bool bindAllowed_() const { return !this->stopping(); }
  unsigned pendingTimeout_() const { return m_pendingTimeout; }
  uint64_t pendingRxCap_() const { return m_pendingRxCap; }

  bool trackCxn_(ZiConnection *cxn, bool unbound) {
    ZmAssert(rxInvoked());
    bool admit = app()->bindAllowed_() && (!unbound || m_nPending.load_() < m_maxPending);
    ZmRef<ZiConnection> pending;
    if (unbound) {
      pending = cxn;
      ++m_nPending;
    }
    m_live.add(cxn, ZuMv(pending));
    return admit;
  }
  void boundCxn_(ZiConnection *cxn) {
    ZmAssert(rxInvoked());
    auto node = m_live.findPtr(cxn);
    ZmAssert(node);
    if (node->val()) { node->val() = nullptr; --m_nPending; }
  }
  void retireCxn_(ZiConnection *cxn) {
    ZmAssert(rxInvoked());
    auto node = m_live.del(cxn);
    ZmAssert(node);
    if (node->val()) --m_nPending;
    app()->cxnDrain_();
  }

  void releaseLink_(Ztc::Link *) { }
  void linkConnected_() { }
  void linkDisconnected_() { }

private:
  void linkAdded_(Ztc::Link *link) {
    m_links.add(link);
    Ztc::Hub::linkAdded_(link);
  }
  void linkDeleted_(Ztc::Link *link, LinkState::T state) {
    if (m_links.del(link)) {
      linkOccupancyAdd_(state, -1);
      Ztc::Hub::linkDeleted_(link);
    }
  }

public:
  void linkState_(
      LinkState::T oldState, LinkState::T newState) {
    if (oldState == newState) return;
    linkOccupancyAdd_(oldState, -1);
    linkOccupancyAdd_(newState, 1);
  }

protected:
  unsigned allLinks_(Ztc::Hub::AllLinksFn fn) const {
    unsigned n = 0;
    auto i = m_links.citer();
    while (Ztc::Link *link = i.key()) {
      ++n;
      fn(link);
    }
    return n;
  }
  template <typename Link>
  unsigned downLinks_() {
    using DrainLinks = ZtArray<ZmRef<Link>,
      ZtArrayHeapID<"Ztcp.Hub.Drain">>;
    unsigned capacity = m_links.count_();
    auto links = ZtScratch(DrainLinks, capacity);
    {
      auto i = m_links.citer();
      while (Ztc::Link *base = i.key()) {
	auto link = static_cast<Link *>(base);
	// A destructor can wait on the iterator lock after its final deref.
	link->template withRef<Link>([&links](ZmRef<Link> ref) {
	  links.push(ZuMv(ref));
	});
      }
    }
    for (auto &link: links) link->down();
    return links.length();
  }
  unsigned allPools_(Ztc::Hub::AllPoolsFn) const { return 0; }

  void start_() {
    this->started(true);
  }

  void closePending_() {
    ZmAssert(rxInvoked());
    auto iter = m_live.citer();
    while (auto entry = iter()) if (auto cxn = entry->val()) cxn->close();
  }
  bool hasLiveCxn_() const { return m_live.count_(); }
  bool hasPendingCxn_() const { return bool(m_nPending.load_()); }

  // The client has no listener. Its application still owns its logical links.
  void stop_() {
    rxRun([this] {
      m_stopWait = true;
      closePending_();
      app()->cxnDrain_();
    });
  }
public:
  void cxnDrain_() {
    if (m_stopWait && !hasPendingCxn_()) {
      m_stopWait = false;
      stop_0();
    }
  }

protected:
  void stop_0() {		// Rx thread - enter Tx thread
    txRun([this]() { stop_1(); });
  }

  void stop_1() {		// Tx thread - complete stop
    this->stopped(true);
  }

  template <typename L>
  bool spawn(L &&l) {
    if (!m_mx || !m_mx->running()) return false;
    rxRun(ZuFwd<L>(l));
    return true;
  }

  void wake() {
    if (!m_mx || !m_mx->running()) return;
    rxRun([this]() { this->stopped(); });
  }

  void error_(ZeException e) {
    if (m_errorFn)
      m_errorFn(ZuMv(e));
    else
      ZiLogEvent(ZuMv(e));
  }

private:
  void final_() { m_errorFn = ErrorFn{}; } // lifecycle finalization

  // stable after init(); m_errorFn is cleared during final()
  const ZuID		m_id;
  using AllocatorRef = Zi::IOBufAllocator *;
  AllocatorRef		m_rxAllocator = nullptr;
  AllocatorRef		m_txAllocator = nullptr;
  ZiMultiplex		*m_mx = nullptr;
  ErrorFn		m_errorFn;
  uint64_t		m_pendingRxCap = 0;
  unsigned		m_maxPending = 0;
  unsigned		m_pendingTimeout = 0;
  bool			m_registered = false;
  unsigned		m_rxThread = 0;
  unsigned		m_txThread = 0;

  // Application Rx. Bound sockets have a live index entry and no pending reference.
  using Live = ZmHashKV<ZiConnection *, ZmRef<ZiConnection>,
    ZmHashHeapID<"Ztcp.Hub.Live">>;
  Live			m_live;
  ZmAtomic<unsigned>	m_nPending = 0;
  bool			m_stopWait = false;

  // shared
  // Exceptional lock-guarded registry used by lifecycle and telemetry callers.
  Links			m_links;
};

template <typename App> class Client : public Hub<App> {
template <typename, typename, typename, typename> friend class CliLink;
public:
  using Base = Hub<App>;
friend Base;

  using Base::error_;

  const App *app() const { return static_cast<const App *>(this); }
  App *app() { return static_cast<App *>(this); }

  bool init(ClientParams params) {
    return Base::init_(ZuMv(params), [](const ClientParams &) { return true; });
  }

  template <typename Link>
  void dial(ZiIP ip, uint16_t port) {
    this->rxInvoke([this, ip, port] {
      if (!beginDial_()) return;
      this->mx()->connect(
        ZiConnectFn{this, [](Client *client, const ZiCxnInfo &ci) -> ZiConnection * {
          return new Cxn<App, Link>(client->app(), ci, nullptr, true);
        }},
        ZiFailFn{this, [](Client *client, bool transient) {
          client->rxRun([client, transient] {
            auto app = client->app();
            if (app->bindAllowed_()) app->pendingConnectFailed(transient);
            client->pendingDialDone_();
          });
        }}, ZiIP{}, 0, ip, port, this->rxAllocator());
    });
  }

  void pendingConnectFailed(bool transient) {
    auto message = transient ?
      "pending TCP connect failed transiently" : "pending TCP connect failed";
    this->error_(ZeEXCEPT(Error, "Ztcp", message));
  }
  bool beginDial_() {
    ZmAssert(this->rxInvoked());
    if (!this->running() || !app()->bindAllowed_()) return false;
    ++m_dials;
    return true;
  }
  void pendingDialDone_() {
    ZmAssert(this->rxInvoked() && m_dials);
    --m_dials;
    cxnDrain_();
  }
  void cxnDrain_() {
    if (!m_dials) Base::cxnDrain_();
  }

  void final() { Base::final(); }

protected:
  unsigned reconnFreq() const { return 0; }
private:
  unsigned m_dials = 0; // application Rx
};

template <typename App_>
class Server : public Hub<App_> {
friend ZmEngine<App_>;

public:
  using App = App_;
  using Base = Hub<App>;
friend Base;

  using Base::mx;
  using Base::error_;
  using Base::stop;

  const App *app() const { return static_cast<const App *>(this); }
  App *app() { return static_cast<App *>(this); }

  bool init(ServerParams params) {
    return Base::init_(ZuMv(params), [](const ServerParams &) { return true; });
  }

  void final() { Base::final(); }

  void listen() {
    if (!this->running()) return;
    mx()->listen(
      ZiListenFn{app(),
	[](App *app, const ZiListenInfo &info) {
	  auto server = static_cast<Server *>(app);
	  server->rxRun([server, info = ZiListenInfo{info}]() {
	    server->listening_(info);
	  });
	}},
      ZiFailFn{app(),
	[](App *app, bool transient) {
	  auto server = static_cast<Server *>(app);
	  server->rxRun([server, transient]() {
	    server->listenFailed_(transient);
	  });
	}},
      ZiConnectFn{app(),
	[](App *app, const ZiCxnInfo &ci) -> ZiConnection * {
	  return app->accepted(ci);
	}},
      app()->localIP(), app()->localPort(), app()->nAccepts(),
      this->rxAllocator(), ZiCxnOptions());
  }

  template <typename Link>
  void ownLink(ZmRef<Link> link) {
    this->rxInvoke([this, link = ZuMv(link)]() mutable {
      auto key = static_cast<Ztc::Link *>(link.ptr());
      m_ownedLinks.add(key, ZmRef<ZmPolymorph>{ZuMv(link)});
    });
  }

  void releaseLink_(Ztc::Link *link) { m_ownedLinks.del(link); }

  void stopListening() {
    mx()->del(&m_rebindTimer);
    if (m_listening)
      mx()->stopListening(m_listenIP, m_listenPort);
    m_listening = false;
  }

  bool bindAllowed_() const { return this->running(); }

  void cxnDrain_() {
    if (this->stopping() && m_stopDrained && !m_pending && !this->hasLiveCxn_()) {
      m_stopDrained = false;
      Base::stop_0();
    }
  }

  void linkConnected_() {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP server link admission outside Rx thread", return);
    ++m_pending;
  }
  void linkDisconnected_() {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP server link completion outside Rx thread", return);
    ZiAssert(m_pending, "Ztcp", (),
      "TCP server disconnect without pending connection", return);
    --m_pending;
    cxnDrain_();
  }

protected:
  unsigned nAccepts() const { return 8; }
  unsigned rebindFreq() const { return 0; }

  void listening_(const ZiListenInfo &info) {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP listen completion outside Rx thread", return);
    if (!this->running()) {
      m_listenClosing = true;
      mx()->stopListening(info.ip, info.port); return;
    }
    m_listenIP = info.ip; m_listenPort = info.port;
    m_listening = true;
    app()->listening(info);
  }
  void listenFailed_(bool transient) {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP listen failure outside Rx thread", return);
    if (!this->running()) return;
    app()->listenFailed(transient);
  }

  void listening(const ZiListenInfo &info) {
    ZiLOG(Info, "Ztcp", ([info](auto &s) {
      s << "listening(" << info.ip << ':' << info.port << ')';
    }));
  }
  void listenFailed(bool transient) {
    unsigned rebindFreq = app()->rebindFreq();
    if (transient && rebindFreq > 0)
      app()->mx()->add(
	  &m_rebindTimer, Zm::now(rebindFreq), ZmScheduler::Update,
	  [this](auto &&arm) { return arm([this]() { listen(); }); },
	  app()->rxThread());
    else
      app()->error_(ZeEXCEPT(Error, "Ztcp", ([transient](auto &s) {
	s << "listen() failed " << (transient ? "(transient)" : "");
      })));
  }

  // ZmEngine hook.  Public stop(done) retains done until Base::stop_1()
  // calls stopped(true) after every continuation below has drained.
  void stop_() {
    this->rxRun([this]() { stopRx_(); });
  }

  void stopRx_() {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP server stop initialization outside Rx thread", return);
    stopListening();
    m_stopDrained = false;
    // Stop the listener on the I/O Rx shard before draining accepted
    // connections on our Rx shard; down() requires the installed m_cxn.
    mx()->rxRun([this]() {
      this->rxRun([this]() { stop_0(); });
    });
  }

  void stop_0() {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP server stop drain outside Rx thread", return);
    if (m_listenClosing) {
      m_listenClosing = false;
      // A late bind queued its close after the initial I/O barrier. Drain that
      // close and any accepted-connection notifications before downLinks_().
      mx()->rxRun([this]() {
	this->rxRun([this]() { stop_0(); });
      });
      return;
    }
    // Link lifetime can extend beyond disconnect completion. Count accepted
    // connections until their completion, not retained telemetry links.
    this->closePending_();
    this->template downLinks_<typename App::Link>();
    this->rxRun([this]() { stop_2(); });
  }

  void stop_2() {
    ZiAssert(this->rxInvoked(), "Ztcp", (),
      "TCP server stop completion outside Rx thread", return);
    m_stopDrained = true;
    cxnDrain_();
  }

private:
  // Rx thread exclusive
  using OwnedLinks = ZmHashKV<Ztc::Link *, ZmRef<ZmPolymorph>,
    ZmHashHeapID<"Ztcp.Server.Links">>;
  alignas(Zm::CacheLineSize)
  OwnedLinks		m_ownedLinks;
  ZmScheduler::Timer	m_rebindTimer;
  unsigned		m_pending = 0;
  ZiIP			m_listenIP;
  uint16_t		m_listenPort = 0;
  bool			m_listening = false;
  bool			m_listenClosing = false;
  bool			m_stopDrained = false;
};

}

#endif /* Ztcp_HH */

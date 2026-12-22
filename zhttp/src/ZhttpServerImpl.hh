//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z http library - HTTP server

#ifndef ZhttpServerImpl_HH
#define ZhttpServerImpl_HH

#ifndef ZhttpLib_HH
#include <zof/ZhttpLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuObject.hh>
#include <zof/ZuObjectTraits.hh>
#include <zof/ZuRef.hh>

#include <zof/ZmBlock.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmEngine.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmRBTree.hh>
#include <zof/ZmScheduler.hh>

#include <zof/ZtArray.hh>

#include <zof/ZiIOBuf.hh>

#include <zof/ZhttpServer.hh>
#include "ZhttpWire.hh"
#include <zof/ZhttpCore.hh>
#include <zof/ZhttpURL.hh>
#include <zof/ZhttpH2Hub.hh>
#include <zof/ZhttpH3.hh>
#include "ZhttpNative.hh"
#include "ZhttpStreamState.hh"

namespace Zhttp {

namespace Server_ {

template <typename App,
  typename = decltype(ZuDeclVal<App * &>()->connected(ZuDeclVal<Session &>()), void())>
void connected(App *app, Session session, int)
{
  app->connected(session);
}
template <typename App>
void connected(App *, Session, ...) { }

template <typename App,
  typename = decltype(ZuDeclVal<App * &>()->disconnected(ZuDeclVal<Session &>()), void())>
void disconnected(App *app, Session session, int)
{
  app->disconnected(session);
}
template <typename App>
void disconnected(App *, Session, ...) { }

using Stream_::streamTxThread;
using Stream_::streamEnter;
using Stream_::streamContentLength;
using Stream_::streamBodyAbsent;

struct RxStats {
  uint64_t serverFaults = 0;
  uint64_t rejectedRequests = 0;
  uint64_t parseFailures = 0;
  uint64_t bodyFailures = 0;
};

struct TxStats {
  uint64_t responseBuildFailures = 0;
  uint64_t transportFailures = 0;
};

struct Stats {
  ZmAtomic<unsigned> activeConnections = 0;
  ZmAtomic<unsigned> activeRequests = 0;
  ZmAtomic<unsigned> queuedResponses = 0;
  ZmAtomic<uint64_t> retainedBytes = 0;
  // Diagnostics have one writer shard; telemetry readers may be unclean.
  alignas(Zm::CacheLineSize) RxStats rx;
  alignas(Zm::CacheLineSize) TxStats tx;
};

inline bool bodyAllowed_(Method::T method, unsigned status)
{
  if (method == Method::HEAD || (status >= 100 && status < 200) ||
      status == 204 || status == 304)
    return false;
  return method != Method::CONNECT || status < 200 || status >= 300;
}

inline bool contentLengthForbidden(Method::T method, unsigned status)
{
  return (status >= 100 && status < 200) || status == 204 ||
    (method == Method::CONNECT && status >= 200 && status < 300);
}

} // namespace Server_

struct StreamTask {
  void	*driver = nullptr;
  void	(*stopFn)(void *) = nullptr;
  void	(*releaseFn)(void *) = nullptr;

  StreamTask() = default;
  StreamTask(const StreamTask &) = delete;
  StreamTask &operator =(const StreamTask &) = delete;
  StreamTask(StreamTask &&task) :
    driver{task.driver}, stopFn{task.stopFn}, releaseFn{task.releaseFn} {
    task.driver = nullptr;
  }
  StreamTask &operator =(StreamTask &&task) {
    if (this == &task) return *this;
    release_();
    driver = task.driver;
    stopFn = task.stopFn;
    releaseFn = task.releaseFn;
    task.driver = nullptr;
    return *this;
  }
  template <typename Driver>
  StreamTask(ZuRef<Driver> driver_) :
    driver{ZuMv(driver_).release()},
    stopFn{[](void *ptr) { static_cast<Driver *>(ptr)->stopTask(); }},
    releaseFn{[](void *ptr) {
      auto driver_ = static_cast<Driver *>(ptr);
      if (driver_->deref()) delete driver_;
    }} { }
  ~StreamTask() { release_(); }

  void stop_() { if (driver) stopFn(driver); }
  void release_() {
    if (!driver) return;
    auto driver_ = driver;
    driver = nullptr;
    releaseFn(driver_);
  }

};
ZmListDerive(StreamTaskQ, StreamTask,
  ZmListNode<StreamTask, ZmListHeapID<"Zhttp.StreamTask">>);

// Per-turn budget for producer tasks and response queue/retirement steps.
enum { StreamStopBatch = 64 };

template <typename AppLink>
struct H2ClearState : ZmHeap<H2ClearState<AppLink>>, ZmObject {
friend inline ZuStringT<"Zhttp.Server.H2Clear"> ZmHeapID(H2ClearState *);

  using Active =
    ZtArray<ZmRef<AppLink>, ZtArrayHeapID<"Zhttp.Server.H2Clear">>;

  Active active;
};

template <typename Impl, typename Parser_, typename Message_>
struct ServerSession {
  using Parser = Parser_;
  using State = Parser::State;
  using Message = Message_;

  Parser	parser;
  bool		complete = false;

  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }

  void connected(auto &) { }
  void disconnected(auto &, bool) { }

  template <typename Link, typename Rx>
  ZuInline int process(Link &link, Rx &rx) {
    auto state = link.receive(parser, rx);
    if (state == State::Error) return impl()->error(link, parser);
    if (state != State::Complete) {
      if constexpr (Message::ID == Version::H1)
	return parser.progressed();
      return 0;
    }
    int rc = impl()->request(link, parser);
    if constexpr (Message::OneMessagePerLink)
      complete = true;
    else
      parser.reset();
    return rc;
  }

  template <typename Link>
  int error(Link &, Parser &) { return -1; }
  template <typename Link>
  int request(Link &, Parser &) { return 1; }
};

template <typename App, typename Profile, typename AppLink>
class ProtocolServer :
  public NativeTraits<Profile>::Transport::template Server<App> {
  using HTTP = NativeTraits<Profile>;
  using Traits = HTTP::Transport;

public:
  using Base = Traits::template Server<App>;
  using Base::init;
  using Base::start;
  enum {
    TLS = Traits::Secure,
    Multiplexed = HTTP::Multiplexed
  };

  auto impl() const { return static_cast<const App *>(this); }
  auto impl() { return static_cast<App *>(this); }

  bool init(const HubConfig &hub, const Traits::Config &config) {
    return Base::init(Traits::serverParams(hub, config));
  }
  bool start() {
    if (!Base::start()) return false;
    Base::listen();
    return true;
  }
  template <typename Done>
  void start(Done &&done) {
    Base::start([this, done = ZuFwd<Done>(done)](bool ok) mutable {
      if (ok) Base::listen();
      done(ok);
    });
  }
  void stopAccepting() { Base::stopListening(); }

  void linkDisconnected_() { }
  void linkDrained() { Base::linkDisconnected_(); }

  ZiConnection *accepted(const ZiCxnInfo &ci) {
    if (!impl()->admit(ci)) return nullptr;
    auto link = new AppLink{impl(), ci};
    this->ownLink(ZmRef{link});
    return new AppLink::Cxn{impl(), ci, link};
  }

  bool admit(const ZiCxnInfo &) { return true; }
  void release() { }
  unsigned idleTimeout() const { return 0; }

  template <typename Link>
  void connected(Link &, ConnectedInfo) { }
  template <typename Link>
  void disconnected(Link &, bool) { }
};

namespace H2_ {

template <typename App, typename AppLink> class ServerHub;
template <typename App, typename AppLink> class SrvLink;

template <typename App, typename AppLink>
class ServerHub :
  public Transport_::Traits<Zhttp::TLS>::template Server<ServerHub<App, AppLink>> {
public:
  using Base = Transport_::Traits<Zhttp::TLS>::template Server<ServerHub>;
  using Link = SrvLink<App, AppLink>;
  using StopFn = ZmFn<void(bool), ZmFnHeapID<"Zhttp.H2">>;
  using StopFns = ZtArray<StopFn,
    ZtArrayHeapID<"Zhttp.H2">>;

  App *user() { return static_cast<App *>(this); }
  const App *user() const { return static_cast<const App *>(this); }

  bool init(const HubConfig &hub, const H2Config &config) {
    if (!TLS_::valid(config) || config.policy() != H2Policy::Force)
      return false;
    m_config = config;
    auto params = TLS_::serverParams(hub, config);
    return Base::init(ZuMv(params));
  }
  ZiIP localIP() const { return user()->localIP(); }
  unsigned localPort() const { return user()->localPort(); }
  unsigned nAccepts() const { return 8; }
  void listening(const ZiListenInfo &info) { user()->listening(info); }
  void listenFailed(bool transient) { user()->listenFailed(transient); }
  ZiConnection *accepted(const ZiCxnInfo &ci) {
    if (!user()->admit(ci)) return nullptr;
    auto link = new Link{this, ci, m_config};
    this->ownLink(ZmRef{link});
    return new Link::Cxn{this, ci, link};
  }
  bool start() {
    if (!Base::start()) return false;
    Base::listen();
    return true;
  }
  template <typename Done>
  void start(Done &&done) {
    Base::start([this, done = ZuFwd<Done>(done)](bool ok) mutable {
      if (ok) Base::listen();
      done(ok);
    });
  }
  void stopAccepting() { Base::stopListening(); }
  bool stop() {
    return ZmBlock<bool>{}(
      [this](auto wake) { stop(StopFn{ZuMv(wake)}); });
  }
  template <typename Done>
  void stop(Done &&done) {
    StopFn fn{ZuFwd<Done>(done)};
    Base::stopListening();
    this->rxRun([this, fn = ZuMv(fn)]() mutable {
      m_stopFns.push(ZuMv(fn));
      if (m_stopping) return;
      m_stopping = true;
      this->rxRun([this]() {
	m_stopPending = 0;
	Base::allLinks_({this, [](ServerHub *hub, Ztc::Link *link) {
	  static_cast<Link *>(link)->beginStop(hub->m_stopPending);
	}});
	if (!m_stopPending) stopDrain_0();
      });
    });
  }
  void linkDown() {
    if (m_stopping && m_stopPending && !--m_stopPending)
      stopDrain_0();
  }
  void final() {
    ZmAssert(!m_stopPending);
    ZmAssert(!m_stopFns);
    Base::final();
  }
  const H2Config &h2Config() const { return m_config; }

private:
  void stopDrain_0() {
    this->rxRun([this]() {
      this->txRun([this]() {
	this->rxRun([this]() {
	  Base::stop([this](bool ok) {
	    this->rxRun([this, ok]() { stopped_(ok); });
	  });
	});
      });
    });
  }
  void stopped_(bool ok) {
    auto fns = ZuMv(m_stopFns);
    m_stopFns.init_();
    m_stopPending = 0;
    m_stopping = false;
    for (auto &fn: fns) {
      fn(ok);
      fn = {};
    }
  }

  H2Config	m_config;
  StopFns	m_stopFns;
  unsigned	m_stopPending = 0;
  bool		m_stopping = false;
};

template <typename App, typename AppLink>
class SrvLink :
  public ZmHeap<SrvLink<App, AppLink>>,
  public Ztls::SrvLink<ServerHub<App, AppLink>, SrvLink<App, AppLink>,
    Transport_::TLSRxBufAlloc>,
  public Wire<SrvLink<App, AppLink>, AppLink> {
  friend inline ZuStringT<"Zhttp.Server.H2Link"> ZmHeapID(SrvLink *);
public:
  using Hub = ServerHub<App, AppLink>;
  using Base = Ztls::SrvLink<Hub, SrvLink,
    Transport_::TLSRxBufAlloc>;
  using Wire_ = Wire<SrvLink, AppLink>;
friend Wire_;
  using Cxn = Base::Cxn;
  using Active = typename H2ClearState<AppLink>::Active;

  SrvLink(
    Hub *app, const ZiCxnInfo &ci, const H2Config &config) :
      Base{app}, m_remoteIP{ci.remote.ip()}, m_remotePort{ci.remote.port()}
  {
    Wire_::initWire(true, config);
    Base::txErrorFn(ZiTxErrorFn{ZmFnPtr<&H2_::nativeTxError>{}});
  }
  ~SrvLink() {
    Wire_::finalWire();
  }

  bool bindAllowed_(Cxn *, bool attaching) {
    return attaching && !this->cxn();
  }
  void bindingRejected_(Cxn *) { this->app()->user()->release(); }

  void connected(Ztls::Connected info) {
    if (info.alpn != "h2") {
      Base::disconnect();
      return;
    }
    Wire_::sendInitial();
  }
  void h2SettingsReceived() { }
  void disconnected(bool peer) {
    if (m_down) return;
    m_down = true;
    Wire_::stopWire();
    auto clear = ZmRef<H2ClearState<AppLink>>{
      new H2ClearState<AppLink>{}};
    auto collect = [clear](auto &entry) {
      if (!entry.notified) clear->active.push(entry.appLink);
    };
    Wire_::clearStreams(ZuMv(collect), [
      link = ZmRef(this), clear = ZuMv(clear), peer]() mutable {
      link->disconnectBatch_0(ZuMv(clear->active), 0, peer);
    });
  }
  int process(Ztls::RxStream &rx) { return Wire_::process(rx); }
  using Base::txStream;
  using Base::txStream_;
  void disconnectNative() { Base::disconnect(); }
  auto appTx(uint32_t id, unsigned plan = unsigned(-1)) {
    return HeaderBlock<SrvLink>{
      *this, Wire_::encoder(), id, Wire_::peerFrameSize(), plan};
  }
  auto appTx_(uint32_t id, unsigned plan = unsigned(-1)) {
    ZmAssert(this->app()->txInvoked());
    return HeaderBlock<SrvLink, false>{
      *this, Wire_::encoder(), id, Wire_::template peerFrameSize<false>(), plan};
  }
  const HPackSeedPlans &hpackSeedPlans() const {
    const auto &user = *this->app()->user();
    return AppHPackSeedPlans<ZuDecay<decltype(user)>>::get(user);
  }

  Stream<AppLink> *h2OpenPeer(uint32_t id) {
    if (m_draining || !Wire_::canOpenPeerStream(id)) return nullptr;
    ZmRef<AppLink> appLink = new AppLink{
      this->app()->user(), this, id, m_remoteIP, m_remotePort};
    auto entry = Wire_::openPeerStream(id, appLink);
    if (!entry) return nullptr;
    appLink->connected_(NativeTraits<H2TLS>::apply({
      .alpn = "h2",
      .version = uint32_t(13),
      .transport = Transport::TLS,
      .secure = true
    }));
    return entry;
  }
  bool h2Closed(uint32_t id) const { return Wire_::streamClosed(id); }
  Error::T h2OpenError(uint32_t id) {
    if (Wire_::recentStreamClosed(id)) return Error::StreamClosed;
    if (Wire_::peerStreamIdle(id)) {
      Wire_::refusePeerStream(id);
      return Error::RefusedStream;
    }
    return Error::ProtocolError;
  }
  void h2LocalEnd(uint32_t id) {
    if (auto entry = Wire_::h2Stream(id)) {
      entry->localEnd = true;
      if (entry->remoteEnd) closeLater(id, false);
      else if (entry->discarding) {
	if (!Wire_::resetStream(id, H2::Error::NoError)) return;
	notify_(id, false);
      }
    }
  }
  void h2RemoteEnd(uint32_t id) {
    Wire_::peerProcessed(id);
    if (auto entry = Wire_::h2Stream(id)) {
      entry->remoteEnd = true;
      if (entry->localEnd) closeLater(id, true);
    }
  }
  void close(AppLink *appLink, uint32_t id) {
    this->app()->rxInvoke([
      link = this, appLink = ZmRef(appLink), id
    ]() mutable {
      auto entry = link->h2Stream(id);
      if (!entry || entry->appLink.ptr() != appLink.ptr()) return;
      if (!link->Wire_::resetStream(id, Error::Cancel)) return;
      link->notify_(id, false);
    });
  }
  void h2ResetAppLink(uint32_t id, Error::T) { notify_(id, true); }
  void h2Cancel(uint32_t id) {
    if (!Wire_::resetStream(id, Error::Cancel)) return;
    notify_(id, false);
  }
  void h2Goaway_(uint32_t, Error::T) { m_draining = true; }
  void h2PeerSetting(uint16_t key, uint32_t value) {
    if (key == Setting::InitialWindowSize &&
	!Wire_::peerInitialWindow(value))
      this->h2Error(Error::FlowControlError);
  }
  void beginStop(unsigned &pending) {
    if (m_stopping || m_down) return;
    ++pending;
    m_stopping = true;
    m_draining = true;
    Wire_::stopWire();
    Wire_::graceful();
    Base::disconnect();
  }

private:
  void disconnectBatch_0(Active active, unsigned i, bool peer) {
    unsigned n = StreamStopBatch;
    while (n-- && i < active.length()) {
      auto appLink = ZuMv(active[i++]);
      appLink->disconnected_(peer);
    }
    if (i < active.length()) {
      this->app()->rxRun([
	link = ZmRef(this), active = ZuMv(active), i, peer]() mutable {
	link->disconnectBatch_0(ZuMv(active), i, peer);
      });
      return;
    }
    // Each app disconnect posts response cancellation and native-handle
    // retirement to Tx. Keep the physical link until those posts return to Rx.
    this->app()->txRun([link = ZmRef(this)]() mutable {
      link->app()->rxRun([link = ZuMv(link)]() mutable { link->down_(); });
    });
  }
  void closeLater(uint32_t id, bool peer) {
    auto entry = Wire_::h2Stream(id);
    if (!entry || entry->closing) return;
    entry->closing = true;
    this->app()->rxRun([
      link = this, id, peer]() {
      link->notify_(id, peer);
    });
  }
  void notify_(uint32_t id, bool peer) {
    auto entry = Wire_::h2Stream(id);
    if (!entry || entry->notified) return;
    entry->notified = true;
    auto appLink = entry->appLink;
    Wire_::removeStream(id, [appLink = ZuMv(appLink), peer]() mutable {
      appLink->disconnected_(peer);
    });
  }

  void down_() {
    if (!m_released) {
      m_released = true;
      this->app()->user()->release();
    }
    this->app()->linkDown();
  }

  ZiIP		m_remoteIP;
  uint16_t	m_remotePort = 0;
  bool		m_draining = false;
  bool		m_down = false;
  bool		m_released = false;
  bool		m_stopping = false;
};

template <typename App, typename Impl, typename Session, typename NativeLink>
class ServerAppLink : public ZmObject, public StreamOps<Impl> {
public:
  enum { TLS = 1, Multiplexed = 1 };

  ServerAppLink(
    App *app, NativeLink *native, uint32_t streamID,
    const ZiIP &remoteIP, uint16_t remotePort) :
      m_app{app}, m_remoteIP{remoteIP}, m_remotePort{remotePort},
      m_native{native}, m_streamID{streamID}
  {
#ifdef ZmObject_DEBUG
    this->ZmObject::debug();
#endif
  }
  App *app() const { return m_app; }
  auto impl() { return static_cast<Impl *>(this); }
  const ZiIP &remoteIP() const { return m_remoteIP; }
  uint16_t remotePort() const { return m_remotePort; }
  Zhttp::Session session() const {
    return {uintptr_t(m_app->txInvoked() ? m_txNative : m_native), Transport::TLS};
  }
  Session &rxState() { return m_session; }
  const Session &rxState() const { return m_session; }
  auto txStream(unsigned plan = unsigned(-1)) {
    ZmAssert(m_app->rxInvoked());
    return m_native->appTx(m_streamID, plan);
  }
  auto txStream_(unsigned plan = unsigned(-1)) {
    ZmAssert(m_app->txInvoked() && m_txNative);
    return m_txNative->appTx_(m_txStreamID, plan);
  }
  void txErrorFn(ZiTxErrorFn fn) {
    ZmAssert(m_app->rxInvoked());
    if (m_native)
      m_native->appTxErrorFn(m_streamID, ZuMv(fn));
  }
  template <typename Parser, typename Rx>
  auto receive(Parser &parser, Rx &rx) { return parser.process(rx); }
  // HPACK encoding is Tx-owned; construct headers with transmit_() on Tx.
  template <typename Builder>
  auto transmit_(Builder &builder) { return txStream_(builder.hdrPlan()); }
  bool queueFinal(RecordRef<Native_::FinalCmd> command) {
    ZmAssert(m_app->txInvoked());
    return m_txNative && m_txNative->queueFinal(m_txStreamID, ZuMv(command));
  }
  bool active() const {
    if (m_app->txInvoked()) return m_txNative && m_txStreamID;
    return m_native && m_streamID;
  }
  void finish() {
    bool tx = m_app->txInvoked();
    auto native = tx ? m_txNative : m_native;
    uint32_t id = tx ? m_txStreamID : m_streamID;
    if (!native) return;
    native->app()->rxRun([native, id]() {
      auto entry = native->h2Stream(id);
      if (!entry || entry->remoteEnd) return;
      native->discardRequest(id);
      if (entry->localEnd) native->h2LocalEnd(id);
    });
  }
  void disconnect() {
    bool tx = m_app->txInvoked();
    auto native = tx ? m_txNative : m_native;
    uint32_t id = tx ? m_txStreamID : m_streamID;
    if (native) native->close(impl(), id);
  }
  void connected_(ConnectedInfo info) {
    ZmAssert(m_app->rxInvoked());
    // Publish Tx state before application callbacks can enqueue a response.
    m_app->txRun([
      appLink = ZmRef(impl()), native = ZmRef(m_native), id = m_streamID]() {
      appLink->connectedTx_0(native.ptr(), id);
    });
    m_session.connected(*impl());
    m_app->connected(*impl(), ZuMv(info));
  }
  void disconnected_(bool peer) {
    ZmAssert(m_app->rxInvoked());
    if (!m_native) return;
    auto native = m_native;
    m_session.disconnected(*impl(), peer);
    m_app->disconnected(*impl(), peer);
    m_native = nullptr;
    m_streamID = 0;
    m_app->txRun([
      appLink = ZmRef(impl()), native = ZmRef(native)]() mutable {
      (void)native;
      appLink->disconnectedTx_0();
    });
  }
  template <typename Rx>
  int process_(Rx &rx) { return m_session.process(*impl(), rx); }

private:
  void connectedTx_0(NativeLink *native, uint32_t id) {
    ZmAssert(m_app->txInvoked());
    m_txNative = native;
    m_txStreamID = id;
  }
  void disconnectedTx_0() {
    ZmAssert(m_app->txInvoked());
    m_txNative = nullptr;
    m_txStreamID = 0;
  }

  // Shared: stable after construction.
  App		*m_app = nullptr;
  ZiIP		m_remoteIP;
  uint16_t	m_remotePort = 0;

  // Rx thread exclusive.
  alignas(Zm::CacheLineSize)
  NativeLink	*m_native = nullptr;
  uint32_t	m_streamID = 0;
  Session	m_session;

  // Tx thread exclusive; published before response admission.
  alignas(Zm::CacheLineSize)
  NativeLink	*m_txNative = nullptr;
  uint32_t	m_txStreamID = 0;
};

} // namespace H2_

template <typename App, typename Impl, typename Session>
class ServerLink<App, Impl, H2TLS, Session> :
  public H2_::ServerAppLink<
    App, Impl, Session, H2_::SrvLink<App, Impl>> {
  using Base = H2_::ServerAppLink<
    App, Impl, Session, H2_::SrvLink<App, Impl>>;

public:
  using Base::Base;
};

namespace TLS_ {

template <typename App> class ServerHub;
template <typename App> class SrvLink;
template <
  typename App, typename Impl, typename Session, typename NativeLink>
class ServerH1AppLink : public ZmObject {
public:
  enum { TLS = 1, Multiplexed = 0 };

  ServerH1AppLink(
      App *app, NativeLink *native,
      const ZiIP &remoteIP, uint16_t remotePort) :
    m_app{app}, m_remoteIP{remoteIP}, m_remotePort{remotePort},
    m_native{native}
  {
#ifdef ZmObject_DEBUG
    this->ZmObject::debug();
#endif
  }

  App *app() const { return m_app; }
  auto impl() { return static_cast<Impl *>(this); }
  const ZiIP &remoteIP() const { return m_remoteIP; }
  uint16_t remotePort() const { return m_remotePort; }
  Zhttp::Session session() const {
    return {uintptr_t(m_native), Transport::TLS};
  }
  Session &rxState() { return m_session; }
  const Session &rxState() const { return m_session; }
  // Negotiation and borrowed application-thread writers are Rx-affine.
  bool streamEnable(bool enabled = true) {
    ZmAssert(m_app->rxInvoked());
    if (!m_stream.enable(enabled)) return false;
    m_app->txRun([link = impl(), enabled]() {
      link->streamEnableTx(enabled);
    });
    return true;
  }
  bool streamAccept() {
    ZmAssert(m_app->rxInvoked());
    return m_stream.accept(*impl(), *impl());
  }
  bool streamLocalCap() const { return m_stream.localCap(); }
  bool streamPeerCap() const { return m_stream.peerCap(); }
  template <typename L>
  void streamTx_(L &&write) {
    ZmAssert(m_app->txInvoked());
    if (!m_streamTx || !m_txNative) return;
    auto tx = m_txNative->txStream_(m_txNative->app()->txAllocator());
    ZuFwd<L>(write)(tx);
  }
  template <typename L>
  void streamTx(L &&write) {
    ZmAssert(m_app->rxInvoked());
    if (!m_stream.tx() || !m_native) return;
    auto tx = m_native->txStream(m_native->app()->txAllocator());
    ZuFwd<L>(write)(tx);
  }
  void streamTxEnd() {
    m_app->rxInvoke([link = ZmRef(impl())]() { link->streamEnd_0(); });
  }
  void streamTxReset() {
    m_app->rxInvoke([link = ZmRef(impl())]() { link->streamResetRx(); });
  }
  template <typename Stream>
  int process(Stream, Input &input) { return impl()->channel().frameInput(input); }
  template <typename Stream>
  void peerEnd(Stream) { impl()->channel().frameEnd(); }
  template <typename Stream>
  void error(Stream) { impl()->channel().frameError(); }
  auto txStream() { return m_native->txStream(m_native->app()->txAllocator()); }
  void txErrorFn(ZiTxErrorFn fn) {
    if (m_native) m_native->txErrorFn(ZuMv(fn));
  }
  template <typename Parser, typename Rx>
  auto receive(Parser &parser, Rx &rx) { return parser.process(rx); }
  template <typename Builder>
  auto transmit(Builder &) { return txStream(); }
  template <typename Builder>
  auto transmit_(Builder &) {
    ZmAssert(m_app->txInvoked() && m_txNative);
    return m_txNative->txStream_(m_txNative->app()->txAllocator());
  }
  // Tx uses its published handle; quiescent observers use the Rx snapshot.
  bool active() const {
    if (m_app->txInvoked()) return m_txNative;
    return m_native;
  }
  void finish() { }
  void disconnect() {
    m_app->rxInvoke([link = ZmRef(impl())]() { link->disconnectRx(); });
  }
  void connected_(ConnectedInfo info) {
    m_app->txRun([link = impl(), native = m_native]() {
      link->streamNativeTx(native);
    });
    m_session.connected(*impl());
    m_app->connected(*impl(), ZuMv(info));
    touch_();
  }
  void disconnected_(bool peer) {
    if (!m_native) return;
    m_app->mx()->del(&m_idleTimer);
    m_stream.disconnected(peer);
    m_session.disconnected(*impl(), peer);
    m_app->disconnected(*impl(), peer);
    m_native = nullptr;
    m_app->txRun([link = impl()]() { link->disconnectedTx_0(); });
  }
  void appDrained(ServerDrainFn done) { done(); }
  int process_(Ztls::RxStream &rx) {
    if (m_stream.stream()) return m_stream.process(rx);
    if (m_stream.terminal()) return 0;
    int rc = m_session.process(*impl(), rx);
    if (m_stream.stream()) {
      int streamRC = m_stream.process(rx);
      if (streamRC) rc = streamRC;
    }
    if (rc >= 0) touch_();
    return rc;
  }

private:
  void disconnectRx() {
    ZmAssert(m_app->rxInvoked());
    if (m_native) m_native->disconnectNative();
  }
  void streamNativeTx(NativeLink *native) {
    ZmAssert(m_app->txInvoked());
    m_txNative = native;
  }
  void streamEnableTx(bool enabled) {
    ZmAssert(m_app->txInvoked());
    m_streamTx = enabled;
  }
  void streamEnd_0() {
    ZmAssert(m_app->rxInvoked());
    if (!m_stream.end() || !m_native) return;
    m_app->txRun([link = impl()]() { link->closeAfterTx(); });
  }
public:
  void closeAfterTx() {
    ZmAssert(m_app->txInvoked());
    m_streamTx = false;
    if (m_txNative) m_txNative->closeAfterTx();
  }
private:
  void streamResetRx() {
    ZmAssert(m_app->rxInvoked());
    if (!m_stream.reset() || !m_native) return;
    m_app->txRun([link = impl()]() {
      link->streamEnableTx(false);
      link->app()->rxRun([link]() { link->disconnectRx(); });
    });
  }
  void disconnectedTx_0() {
    ZmAssert(m_app->txInvoked());
    m_txNative = nullptr;
    m_streamTx = false;
  }

  void touch_() {
    if (!m_native) return;
    auto timeout = m_app->idleTimeout();
    if (!timeout) return;
    m_app->mx()->add(
      &m_idleTimer, Zm::now(timeout), ZmScheduler::Update,
      [this](auto &&arm) {
	return arm([link = impl()]() { link->disconnect(); });
      }, m_app->rxThread());
  }

  App		*m_app = nullptr;
  ZiIP		m_remoteIP;
  uint16_t	m_remotePort = 0;
  alignas(Zm::CacheLineSize)
  NativeLink	*m_native = nullptr;
  Session	m_session;
  using StreamBinding = H1::StreamBinding<Impl, Impl>;
  StreamBinding m_stream;
  ZmScheduler::Timer m_idleTimer;
  alignas(Zm::CacheLineSize)
  NativeLink	*m_txNative = nullptr;
  bool		m_streamTx = false;
};

template <typename App>
class ServerHub : public Transport_::Traits<Zhttp::TLS>::template Server<ServerHub<App>> {
public:
  using Base = Transport_::Traits<Zhttp::TLS>::template Server<ServerHub>;
  using Link = SrvLink<App>;
  using StopFn = ZmFn<void(bool), ZmFnHeapID<"Zhttp.H2">>;
  using StopFns = ZtArray<StopFn,
    ZtArrayHeapID<"Zhttp.H2">>;

  App *user() { return static_cast<App *>(this); }
  const App *user() const { return static_cast<const App *>(this); }

  bool init(const HubConfig &hub, const H2Config &config) {
    if (!TLS_::valid(config)) return false;
    m_config = config;
    return Base::init(TLS_::serverParams(hub, config));
  }
  ZiIP localIP() const { return user()->localIP(); }
  unsigned localPort() const { return user()->localPort(); }
  unsigned nAccepts() const { return 8; }
  void listening(const ZiListenInfo &info) { user()->listening(info); }
  void listenFailed(bool transient) { user()->listenFailed(transient); }
  ZiConnection *accepted(const ZiCxnInfo &ci) {
    if (!user()->admit(ci)) return nullptr;
    auto link = new Link{this, ci, m_config};
    this->ownLink(ZmRef{link});
    return new Link::Cxn{this, ci, link};
  }
  bool start() {
    if (!Base::start()) return false;
    Base::listen();
    return true;
  }
  template <typename Done>
  void start(Done &&done) {
    Base::start([this, done = ZuFwd<Done>(done)](bool ok) mutable {
      if (ok) Base::listen();
      done(ok);
    });
  }
  void stopAccepting() { Base::stopListening(); }
  template <typename Done>
  void drain(Done &&done) {
    this->rxRun([this, done = ZuFwd<Done>(done)]() mutable {
      Base::allLinks_({this, [](ServerHub *, Ztc::Link *link) {
	static_cast<Link *>(link)->drain();
      }});
      done();
    });
  }
  bool stop() {
    return ZmBlock<bool>{}(
      [this](auto wake) { stop(StopFn{ZuMv(wake)}); });
  }
  template <typename Done>
  void stop(Done &&done) {
    StopFn fn{ZuFwd<Done>(done)};
    Base::stopListening();
    this->rxRun([this, fn = ZuMv(fn)]() mutable {
      m_stopFns.push(ZuMv(fn));
      if (m_stopping) return;
      m_stopping = true;
      this->rxRun([this]() {
	m_stopPending = 0;
	Base::allLinks_({this, [](ServerHub *hub, Ztc::Link *link) {
	  static_cast<Link *>(link)->beginStop(hub->m_stopPending);
	}});
	if (!m_stopPending) stopDrain_0();
      });
    });
  }
  void linkDown() {
    if (m_stopping && m_stopPending && !--m_stopPending)
      stopDrain_0();
  }
  void final() {
    ZmAssert(!m_stopPending);
    ZmAssert(!m_stopFns);
    Base::final();
  }

private:
  void stopDrain_0() {
    this->rxRun([this]() {
      this->txRun([this]() {
	this->rxRun([this]() {
	  Base::stop([this](bool ok) {
	    this->rxRun([this, ok]() { stopped_(ok); });
	  });
	});
      });
    });
  }
  void stopped_(bool ok) {
    auto fns = ZuMv(m_stopFns);
    m_stopFns.init_();
    m_stopPending = 0;
    m_stopping = false;
    for (auto &fn: fns) {
      fn(ok);
      fn = {};
    }
  }

  H2Config	m_config;
  StopFns	m_stopFns;
  unsigned	m_stopPending = 0;
  bool		m_stopping = false;
};

template <typename App>
class SrvLink :
  public ZmHeap<SrvLink<App>>,
  public Ztls::SrvLink<ServerHub<App>, SrvLink<App>,
    Transport_::TLSRxBufAlloc>,
  public H2_::Wire<SrvLink<App>, typename App::H2Link> {
  friend inline ZuStringT<"Zhttp.Server.TLSLink"> ZmHeapID(SrvLink *);
public:
  using Hub = ServerHub<App>;
  using H1AppLink = App::H1Link;
  using H2AppLink = App::H2Link;
  using Base = Ztls::SrvLink<Hub, SrvLink,
    Transport_::TLSRxBufAlloc>;
  using Wire = H2_::Wire<SrvLink, H2AppLink>;
friend Wire;
  using Cxn = Base::Cxn;
  using Active = typename H2ClearState<H2AppLink>::Active;

  SrvLink(
    Hub *app, const ZiCxnInfo &ci, const H2Config &config) :
      Base{app}, m_remoteIP{ci.remote.ip()}, m_remotePort{ci.remote.port()},
      m_policy{config.policy()}
  {
    Wire::initWire(true, config);
    Base::txErrorFn(ZiTxErrorFn{ZmFnPtr<&H2_::nativeTxError>{}});
  }
  ~SrvLink() {
    Wire::finalWire();
  }

  bool bindAllowed_(Cxn *, bool attaching) {
    return attaching && !this->cxn();
  }
  void bindingRejected_(Cxn *) { this->app()->user()->release(); }

private:
  using Base::send;
public:

  void connected(Ztls::Connected info) {
    m_version = TLS_::version(info.alpn, m_policy);
    if (m_version == Version::H1 || m_version == Version::H2)
      Server_::connected(
	this->app()->user(), {uintptr_t(this), Transport::TLS}, 0);
    switch (m_version) {
	case Version::H1:
	m_h1 = new H1AppLink{
	  this->app()->user(), this, m_remoteIP, m_remotePort};
	m_h1->connected_(NativeTraits<H1TLS>::apply({
	  .alpn = ALPNString{info.alpn},
	  .version = uint32_t(info.version),
	  .transport = Transport::TLS,
	  .secure = true
	}));
	break;
      case Version::H2:
	Wire::sendInitial();
	break;
      default:
	Base::disconnect();
	break;
    }
  }
  void h2SettingsReceived() { }
  void disconnected(bool peer) {
    if (m_down) return;
    m_down = true;
    Wire::stopWire();
    if (m_h1) {
      m_h1->disconnected_(peer);
      m_h1->appDrained(ServerDrainFn::mvFn(ZmRef(this), [](ZmRef<SrvLink> link) {
	link->app()->txRun([link = ZuMv(link)]() mutable {
	  link->app()->rxRun([link = ZuMv(link)]() mutable {
	    link->m_h1 = nullptr;
	    link->down_();
	  });
	});
      }));
      return;
    }
    if (m_version != Version::H2) {
      down_();
      return;
    }
    auto clear = ZmRef<H2ClearState<H2AppLink>>{
      new H2ClearState<H2AppLink>{}};
    auto collect = [clear](auto &entry) {
      if (!entry.notified) clear->active.push(entry.appLink);
    };
    Wire::clearStreams(ZuMv(collect), [
      link = ZmRef(this), clear = ZuMv(clear), peer]() mutable {
      link->disconnectBatch_0(ZuMv(clear->active), 0, peer);
    });
  }
  int process(Ztls::RxStream &rx) {
    switch (m_version) {
      case Version::H1: return m_h1 ? m_h1->process_(rx) : -1;
      case Version::H2: return Wire::process(rx);
      default: return -1;
    }
  }
  using Base::txStream;
  using Base::txStream_;
  auto appTx(uint32_t id, unsigned plan = unsigned(-1)) {
    return H2_::HeaderBlock<SrvLink>{
      *this, Wire::encoder(), id, Wire::peerFrameSize(), plan};
  }
  auto appTx_(uint32_t id, unsigned plan = unsigned(-1)) {
    ZmAssert(this->app()->txInvoked());
    return H2_::HeaderBlock<SrvLink, false>{
      *this, Wire::encoder(), id, Wire::template peerFrameSize<false>(), plan};
  }
  const HPackSeedPlans &hpackSeedPlans() const {
    const auto &user = *this->app()->user();
    return AppHPackSeedPlans<ZuDecay<decltype(user)>>::get(user);
  }
  void closeAfterTx() { Base::finish_(); }
  void disconnectNative() { Base::disconnect(); }
  void drain() {
    if (m_version != Version::H2 || m_draining || m_down) return;
    m_draining = true;
    Wire::graceful();
  }

  H2_::Stream<H2AppLink> *h2OpenPeer(uint32_t id) {
    if (m_draining || !Wire::canOpenPeerStream(id)) return nullptr;
    ZmRef<H2AppLink> appLink = new H2AppLink{
      this->app()->user(), this, id, m_remoteIP, m_remotePort};
    auto entry = Wire::openPeerStream(id, appLink);
    if (!entry) return nullptr;
    appLink->connected_(NativeTraits<H2TLS>::apply({
      .alpn = "h2",
      .version = uint32_t(13),
      .transport = Transport::TLS,
      .secure = true
    }));
    return entry;
  }
  bool h2Closed(uint32_t id) const { return Wire::streamClosed(id); }
  H2::Error::T h2OpenError(uint32_t id) {
    if (Wire::recentStreamClosed(id)) return H2::Error::StreamClosed;
    if (Wire::peerStreamIdle(id)) {
      Wire::refusePeerStream(id);
      return H2::Error::RefusedStream;
    }
    return H2::Error::ProtocolError;
  }
  void h2LocalEnd(uint32_t id) {
    if (auto entry = Wire::h2Stream(id)) {
      entry->localEnd = true;
      if (entry->remoteEnd) closeLater(id, false);
      else if (entry->discarding) {
	if (!Wire::resetStream(id, H2::Error::NoError)) return;
	notify_(id, false);
      }
    }
  }
  void h2RemoteEnd(uint32_t id) {
    Wire::peerProcessed(id);
    if (auto entry = Wire::h2Stream(id)) {
      entry->remoteEnd = true;
      if (entry->localEnd) closeLater(id, true);
    }
  }
  void close(H2AppLink *appLink, uint32_t id) {
    this->app()->rxInvoke([
      link = this, appLink = ZmRef(appLink), id
    ]() mutable {
      auto entry = link->h2Stream(id);
      if (!entry || entry->appLink.ptr() != appLink.ptr()) return;
      if (!link->Wire::resetStream(id, H2::Error::Cancel)) return;
      link->notify_(id, false);
    });
  }
  void h2ResetAppLink(uint32_t id, H2::Error::T) {
    notify_(id, true);
  }
  void h2Cancel(uint32_t id) {
    if (!Wire::resetStream(id, H2::Error::Cancel)) return;
    notify_(id, false);
  }
  void h2Goaway_(uint32_t, H2::Error::T) { m_draining = true; }
  void h2PeerSetting(uint16_t key, uint32_t value) {
    if (key == H2::Setting::InitialWindowSize &&
	!Wire::peerInitialWindow(value))
      this->h2Error(H2::Error::FlowControlError);
  }
  void beginStop(unsigned &pending) {
    if (m_stopping || m_down) return;
    ++pending;
    m_stopping = true;
    m_draining = true;
    Wire::stopWire();
    if (m_version == Version::H2) Wire::graceful();
    Base::disconnect();
  }

private:
  void disconnectBatch_0(Active active, unsigned i, bool peer) {
    unsigned n = StreamStopBatch;
    while (n-- && i < active.length()) {
      auto appLink = ZuMv(active[i++]);
      appLink->disconnected_(peer);
    }
    if (i < active.length()) {
      this->app()->rxRun([
	link = ZmRef(this), active = ZuMv(active), i, peer]() mutable {
	link->disconnectBatch_0(ZuMv(active), i, peer);
      });
      return;
    }
    // Each app disconnect posts response cancellation and native-handle
    // retirement to Tx. Keep the physical link until those posts return to Rx.
    this->app()->txRun([link = ZmRef(this)]() mutable {
      link->app()->rxRun([link = ZuMv(link)]() mutable { link->down_(); });
    });
  }
  void closeLater(uint32_t id, bool peer) {
    auto entry = Wire::h2Stream(id);
    if (!entry || entry->closing) return;
    entry->closing = true;
    this->app()->rxRun([
      link = this, id, peer]() {
      link->notify_(id, peer);
    });
  }
  void notify_(uint32_t id, bool peer) {
    auto entry = Wire::h2Stream(id);
    if (!entry || entry->notified) return;
    entry->notified = true;
    auto appLink = entry->appLink;
    Wire::removeStream(id, [appLink = ZuMv(appLink), peer]() mutable {
      appLink->disconnected_(peer);
    });
  }
  void down_() {
    Server_::disconnected(
      this->app()->user(), {uintptr_t(this), Transport::TLS}, 0);
    this->app()->user()->release();
    this->app()->linkDown();
  }

  // shared: stable after construction/connection setup
  ZiIP			m_remoteIP;
  uint16_t		m_remotePort = 0;
  int8_t		m_policy = H2Policy::Force;
  // Shared published protocol selection; Rx initializes it before Tx use.
  int8_t		m_version = -1;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  ZmRef<H1AppLink>	m_h1;
  bool			m_draining = false;
  bool			m_down = false;
  bool			m_stopping = false;


};

} // namespace TLS_

template <typename App, typename AppLink>
class ProtocolServer<App, H2TLS, AppLink> :
    public H2_::ServerHub<App, AppLink> {
public:
  using Base = H2_::ServerHub<App, AppLink>;
  enum { TLS = 1, Multiplexed = 1 };
  using Base::init;
  using Base::start;

  bool admit(const ZiCxnInfo &) { return true; }
  void release() { }
  template <typename Link>
  void connected(Link &, ConnectedInfo) { }
  template <typename Link>
  void disconnected(Link &, bool) { }
};

namespace H3_ {

template <typename App, typename AppLink> struct SrvCxn;
template <typename App, typename AppLink> struct ServerStream;

template <typename App, typename AppLink>
class ServerHub :
  public Zquic::Server<ServerHub<App, AppLink>, SrvCxn<App, AppLink>>,
  public Faults<ServerHub<App, AppLink>> {
public:
  using Link = SrvCxn<App, AppLink>;
  using Base = Zquic::Server<ServerHub, Link>;
  App *user() { return static_cast<App *>(this); }
  const App *user() const { return static_cast<const App *>(this); }

  void final() {
    this->clearFaults();
    Base::final();
  }

  ZiIP localIP() const { return user()->localIP(); }
  uint16_t localPort() const { return user()->localPort(); }
  void listening() { user()->listening(); }
  void listenFailed(bool transient) { user()->listenFailed(transient); }
  void disconnected(Link *link, bool peer) {
    link->disconnectAppLinks(peer);
    Base::disconnected(link, peer);
  }

  ZmRef<Link> accepted(const Zquic::InitialInfo &info) {
    ConnectedInfo ci = NativeTraits<H3QUIC>::apply({
      .version = Zquic::Version1,
      .transport = Transport::QUIC,
      .secure = true
    });
    if (!user()->admit(ci)) return {};
    return new Link{this, info.peer.ip(), info.peer.port()};
  }

  void stopCxn(Link *link) {
    link->disconnectAppLinks(false);
    link->disconnect();
  }
};

template <typename App, typename AppLink>
struct ServerStream :
  public Zquic::SrvStream<SrvCxn<App, AppLink>, ServerStream<App, AppLink>>,
  public H3::CxnStream<ServerStream<App, AppLink>,
    H3::Cxn<SrvCxn<App, AppLink>, ZmRef<ServerStream<App, AppLink>>>> {
  using Link = SrvCxn<App, AppLink>;
  using Base = Zquic::SrvStream<Link, ServerStream>;
  using H3Cxn = H3::Cxn<Link, ZmRef<ServerStream>>;
  using CxnStream = H3::CxnStream<ServerStream, H3Cxn>;
  using FinalCmdRef = RecordRef<Native_::FinalCmd>;

  ZmRef<AppLink>	appLink;
  uint32_t		slot = QueueSlot::Invalid;
  bool			localEnd = false;
  bool			remoteEnd = false;
  bool			closing = false;

  // Tx thread exclusive
  FinalCmdRef		final;
  bool			finalQueued = false;
  bool			finalPosted = false;
  bool			stopOnAck = false;

  using Base::Base;

  int process(Zquic::RxStream &rx) {
    if (Zquic::StreamID::uni(uint64_t(this->id())))
      return CxnStream::process(*this);
    if (closing) { discardRx(); return 0; }
    if (!appLink) {
      if (this->resetReceived() || (this->rxComplete() && !rx)) return 0;
      auto link = this->cxn();
      appLink = new AppLink{
	link->app()->user(), link, this,
	link->remoteIP, link->remotePort};
      slot = link->activeStreams.length();
      link->activeStreams.push(ZmRef(this));
      appLink->connected_(NativeTraits<H3QUIC>::apply({
	.alpn = "h3",
	.version = Zquic::Version1,
	.transport = Transport::QUIC,
	.secure = true
      }));
    }
    int rc = appLink->process_(rx);
    if (rc < 0) return 0; // parser has scheduled a stream-local reset
    if (this->rxComplete()) this->cxn()->remoteEnd(this);
    return rc;
  }
  H3Cxn &h3Cxn() const { return this->cxn()->h3; }
  void discardRx() {
    this->rxStream().clean();
    uint64_t length = this->rxRetirable();
    if (length && !this->retireRx(length))
      this->cxn()->h3StreamError(ZmRef(this), H3::InternalError);
  }
  void quicReset(uint64_t error) { Base::reset(error); }
  bool queueFinal(RecordRef<Native_::FinalCmd> command) {
    ZmAssert(this->txInvoked_());
    if (!command || finalQueued || this->txCompleted() || this->resetSent() ||
	this->txQueueCount() >= this->txQueueMax()) return false;
    finalQueued = true;
    final = ZuMv(command);
    if (!this->txBufferedBytes()) postFinal();
    return true;
  }
  using Base::commitTxRange;
  bool commitTxRange(Zquic::TxRange &range,
      const Zquic::TxRange &selected, uint32_t length) {
    if (!Base::commitTxRange(range, selected, length)) return false;
    if (final && !this->txBufferedBytes()) postFinal();
    return true;
  }
  void cancelFinal() {
    ZmAssert(this->txInvoked_());
    if (auto command = ZuMv(final)) command->cancel(command->ctx);
  }
  void txComplete(bool ok) {
    if (!ok) cancelFinal();
    if (!stopOnAck) return;
    stopOnAck = false;
    if (ok)
      this->cxn()->app()->txRun([stream = ZmRef(this)]() mutable {
	stream->sendStopTx(H3::NoError);
      });
  }
  void postFinal() {
    if (finalPosted) return;
    finalPosted = true;
    // One queued stream handle owns the pending command slot through its Tx
    // continuation. Producer callbacks keep raw, invalidatable native links.
    this->cxn()->app()->txRun([stream = ZmRef(this)]() mutable {
      auto command = ZuMv(stream->final);
      if (!command) return;
      if (stream->txCompleted() || stream->resetSent())
	command->cancel(command->ctx);
      else
	command->emit(command->ctx);
    });
  }
};

template <typename App, typename AppLink>
struct SrvCxn :
  public Zquic::SrvCxn<
    ServerHub<App, AppLink>, SrvCxn<App, AppLink>,
    ServerStream<App, AppLink>> {
  using Hub = ServerHub<App, AppLink>;
  using Stream = ServerStream<App, AppLink>;
  using Base = Zquic::SrvCxn<Hub, SrvCxn, Stream>;
  using StreamRef = ZmRef<Stream>;
  using H3Cxn = H3::Cxn<SrvCxn, StreamRef>;
  using Streams =
    ZtArray<StreamRef, ZtArrayHeapID<"Zhttp.H3.ServerStreams">>;

  // Stable for the native connection lifetime
  ZiIP			remoteIP;
  uint16_t		remotePort = 0;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  H3Cxn			h3;
  Streams		activeStreams;
  bool			notified = false;

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  H3::QPackTxTable	h3Tx;
  bool			h3PeerCapTx = false;
  QPackSeedState::T	h3SeedStateTx = QPackSeedState::Unseeded;

  using Base::Base;

  unsigned txQueueMax() const {
    return this->app()->user()->quicConfig().maxQueuedFrames();
  }

  SrvCxn(Hub *app, const ZiIP &remoteIP_, uint16_t remotePort_) :
    Base{app}, remoteIP{remoteIP_}, remotePort{remotePort_} { }

  void connected(Zquic::Connected info) {
    if (info.version != Zquic::Version1 || info.alpn != "h3") {
      Base::disconnect(H3::SettingsError);
      return;
    }
    Server_::connected(
      this->app()->user(), {uintptr_t(this), Transport::QUIC}, 0);
    const auto &config = this->app()->user()->quicConfig();
    H3::QPackLimits limits{
      config.qpackRxCapacity(), config.qpackTxCapacity(),
      config.qpackRxBlocked(), config.qpackTxSections()
    };
    bool extendedConnect = config.extendedConnect();
    h3.link_ = this;
    ZiTxErrorFn txError = h3.txError;
    auto link = ZmRef(this);
    auto streams = H3Cxn::openLocalStreams(*link, txError);
    this->app()->txRun([
      link, limits, extendedConnect, streams = ZuMv(streams)
    ]() mutable {
      bool ok = link->h3Tx.init(limits.txCapacity, limits.txSections);
      link->app()->rxRun([
	link = ZuMv(link), limits, extendedConnect, ok,
	streams = ZuMv(streams)
      ]() mutable {
	if (!ok || link->closed()) return;
	auto params = H3::Params().qpackLimits(limits);
	if (!link->h3.openLocal(
	    *link, ZuMv(streams), params, extendedConnect))
	  link->disconnect(H3::SettingsError);
      });
    });
  }
  void disconnected(bool peer) {
    disconnectAppLinks(peer);
  }
  void disconnectAppLinks(bool peer) {
    if (notified) return;
    notified = true;
    for (unsigned i = 0, n = activeStreams.length(); i < n; ++i) {
      activeStreams[i]->slot = QueueSlot::Invalid;
      auto owner = ZuMv(activeStreams[i]->appLink);
      if (owner) owner->disconnected_(peer);
    }
    activeStreams.length(0);
    Server_::disconnected(
      this->app()->user(), {uintptr_t(this), Transport::QUIC}, 0);
    h3.qpackRxTable.final();
    auto link = ZmRef(this);
    this->app()->txRun([link]() mutable {
      link->h3Tx.final();
      link->app()->rxRun([link = ZuMv(link)]() mutable {
	link->app()->user()->release();
      });
    });
  }
  void streamed(StreamRef) { }
  void streamResetReceived(StreamRef stream, uint64_t error, uint64_t) {
    if (!stream) return;
    (void)stream->process(stream->rxStream());
    closeLater(stream, true);
    this->app()->txRun([stream = ZuMv(stream), error]() mutable {
      stream->quicReset(error);
    });
  }
  void streamStopSendingReceived(StreamRef stream, uint64_t error) {
    if (!stream) return;
    (void)stream->process(stream->rxStream());
    closeLater(stream, true);
    stream->stopRequestedRx(error);
    this->app()->txRun([stream = ZuMv(stream), error]() mutable {
      stream->sendStopTx(error);
      stream->quicReset(error);
    });
  }
  void h3StreamError(StreamRef stream, uint64_t error) {
    closeLater(stream, false);
    stream->stopRequestedRx(error);
    this->app()->txRun([stream = ZuMv(stream), error]() mutable {
      stream->sendStopTx(error);
      stream->quicReset(error);
    });
  }
  void h3RequestRejected(StreamRef stream, uint64_t error) {
    stream->stopRx(error);
  }
  void finish(Stream *stream, bool ordinary = false) {
    auto link = this;
    this->app()->rxInvoke(link, [
      link, stream = ZmRef(stream), ordinary
    ]() mutable {
      link->finish_(ZuMv(stream), ordinary);
      return link;
    });
  }
  void finish_(StreamRef stream, bool ordinary) {
    ZiAssert(this->app()->rxInvoked(), "Zhttp", (),
      "H3 logical end outside Rx thread", return);
    if (!stream || !stream->appLink || stream->localEnd) return;
    stream->localEnd = true;
    if (ordinary && !stream->remoteEnd) {
      closeLater(stream, false);
      stream->discardRx();
      stream->stopRequestedRx(H3::NoError);
      this->app()->txRun([stream = ZuMv(stream)]() mutable {
	// The final response may already have been acknowledged on Tx.
	if (!stream->txCompleted())
	  stream->stopOnAck = true;
	else if (stream->txError() == Zquic::StreamError::None)
	  stream->sendStopTx(H3::NoError);
      });
      return;
    }
    if (stream->remoteEnd) closeLater(stream, false);
  }
  void remoteEnd(Stream *stream) {
    ZiAssert(this->app()->rxInvoked(), "Zhttp", (),
      "H3 remote logical end outside Rx thread", return);
    if (!stream || !stream->appLink || stream->remoteEnd) return;
    stream->remoteEnd = true;
    if (stream->localEnd) closeLater(stream, true);
  }
  bool h3PeerCap() const {
    return h3.peerExtendedConnect;
  }
  bool h3PeerCap_() const { return h3PeerCapTx; }
  void h3PeerCap(bool value) {
    auto link = this;
    this->app()->txRun([link, value]() {
      link->h3PeerCapTx = value;
    });
  }
  H3::QPackTxTable *qpackTx() {
    ZmAssert(this->app()->txInvoked());
    return &h3Tx;
  }
  void qpackSeed(StreamRef encoder) {
    auto link = ZmRef(this);
    this->app()->txRun([link = ZuMv(link), encoder = ZuMv(encoder)]() mutable {
      if (link->h3SeedStateTx != QPackSeedState::Unseeded) return;
      auto result = installQPackSeeds(
	    link->h3Tx, AppHeaderSeeds<ZuDecay<
	      decltype(*link->app()->user())>>::get(*link->app()->user()),
	    [link, &encoder](ZuBSpan bytes) {
	      return link->send_(encoder, bytes, false);
	    });
      if (result == QPackSeedResult::Failed) {
	link->disconnect(H3::QPackEncoderError);
	return;
      }
      link->h3SeedStateTx = result == QPackSeedResult::Seeded ?
	QPackSeedState::Seeded : QPackSeedState::Disabled;
    });
  }

private:
  void closeLater(Stream *stream, bool peer) {
    if (!stream || stream->closing) return;
    stream->closing = true;
    this->app()->rxRun([
      link = ZmRef(this), stream = ZmRef(stream), peer
    ]() mutable {
      if (!stream->appLink) return;
      auto appLink = ZuMv(stream->appLink);
      link->removeStream_(stream);
      appLink->disconnected_(peer);
    });
  }

  void removeStream_(Stream *stream) {
    unsigned slot = stream->slot;
    ZmAssert(slot < activeStreams.length() &&
      activeStreams[slot].ptr() == stream);
    unsigned last = activeStreams.length() - 1;
    if (slot != last) {
      activeStreams[slot] = ZuMv(activeStreams[last]);
      activeStreams[slot]->slot = slot;
    }
    activeStreams.length(last);
    stream->slot = QueueSlot::Invalid;
  }
};

} // namespace H3_

template <typename App, typename Impl, typename Session>
class ServerLink<App, Impl, H3QUIC, Session> :
  public ZmObject, public H3_::StreamOps<Impl> {
  using Hub = H3_::ServerHub<App, Impl>;
  using NativeLink = H3_::SrvCxn<App, Impl>;
  using NativeStream = H3_::ServerStream<App, Impl>;

public:
  enum { TLS = 1, Multiplexed = 1 };
  using Protocol = QUIC;

  ServerLink(
    App *app, NativeLink *native, NativeStream *stream,
    const ZiIP &remoteIP, uint16_t remotePort) :
      m_app{app}, m_native{native}, m_stream{stream},
      m_remoteIP{remoteIP}, m_remotePort{remotePort}
  {
#ifdef ZmObject_DEBUG
    this->ZmObject::debug();
#endif
  }

  App *app() const { return m_app; }
  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }

  const ZiIP &remoteIP() const { return m_remoteIP; }
  uint16_t remotePort() const { return m_remotePort; }
  Zhttp::Session session() const {
    return {uintptr_t(m_native), Transport::QUIC};
  }
  Session &rxState() { return m_session; }
  const Session &rxState() const { return m_session; }
  auto txStream() { return m_stream->txStream(); }
  auto txStream_() { return m_stream->txStream_(); }
  void txErrorFn(ZiTxErrorFn fn) {
    if (m_native) m_native->h3.txErrorFn(fn);
    if (m_stream) m_stream->txErrorFn(ZuMv(fn));
  }
  NativeLink *h3Native() const { return m_native; }
  NativeStream *h3Stream() const { return m_stream; }
  template <typename Parser, typename Rx>
  auto receive(Parser &parser, Rx &rx) {
    using H3Cxn = ZuDecay<decltype(m_native->h3)>;
    parser.h3(
      m_native->h3.qpackRx(), &m_native->h3,
      [](void *ptr, ZuBSpan span) {
	return static_cast<H3Cxn *>(ptr)->qpackDecoderWrite(span);
      },
      m_stream,
      [](void *ptr, uint64_t error) {
	auto stream = static_cast<NativeStream *>(ptr);
	if (error == H3::RequestCancelled)
	  stream->cxn()->h3RequestRejected(ZmRef(stream), error);
	else
	  stream->h3StreamError(error);
      },
      uint64_t(m_stream->id()), &m_native->h3.params);
    parser.extendedConnect(m_native->h3.localExtendedConnect);
    (void)rx;
    return parser.process(*m_stream);
  }
  // QPACK encoding is Tx-owned; construct headers with transmit_() on Tx.
  template <typename Builder>
  auto transmit_(Builder &builder) {
    ZmAssert(m_native->app()->txInvoked());
    using H3Cxn = ZuDecay<decltype(m_native->h3)>;
    builder.h3(
      m_native->qpackTx(), &m_native->h3,
      [](void *ptr, ZuBSpan span) {
	return static_cast<H3Cxn *>(ptr)->qpackEncoderWrite(span);
      },
      uint64_t(m_stream->id()), m_native->h3PeerCap_(),
      &m_native->h3.params);
    return m_stream->txStream_();
  }
  bool queueFinal(RecordRef<Native_::FinalCmd> command) {
    return m_stream && m_stream->queueFinal(ZuMv(command));
  }
  bool active() const { return m_native && m_stream; }
  void finish() {
    if (m_native && m_stream) m_native->finish(m_stream, true);
  }
  void disconnect() {
    this->streamTxReset();
  }

  void connected_(ConnectedInfo info) {
    m_session.connected(*impl());
    m_app->connected(*impl(), info);
  }
  void disconnected_(bool peer) {
    m_session.disconnected(*impl(), peer);
    m_app->disconnected(*impl(), peer);
    m_app->txRun([
      appLink = ZmRef(impl()), native = ZmRef(m_native),
      stream = ZmRef(m_stream)]() mutable {
      (void)native;
      (void)stream;
      appLink->disconnectedTx_0();
    });
  }
  template <typename Rx>
  int process_(Rx &rx) {
    return m_session.process(*impl(), rx);
  }

private:
  void disconnectedTx_0() {
    if (m_stream) m_stream->cancelFinal();
    m_native = nullptr;
    m_stream = nullptr;
  }

  App			*m_app = nullptr;
  NativeLink		*m_native = nullptr;
  NativeStream		*m_stream = nullptr;
  Session		m_session;
  ZiIP			m_remoteIP;
  uint16_t		m_remotePort = 0;
};

template <typename App, typename AppLink>
class ProtocolServer<App, H3QUIC, AppLink> :
    public H3_::ServerHub<App, AppLink> {
public:
  using Base = H3_::ServerHub<App, AppLink>;
  using Traits = Transport_::Traits<QUIC>;
  enum { TLS = 1, Multiplexed = 1 };

  using Base::init;

  bool init(const HubConfig &hub, const QUICConfig &config) {
    if (!config.qpackValid() || !config.maxQueuedFrames()) return false;
    m_config = config;
    if (!Base::init(Traits::serverParams(hub, config))) return false;
    Base::faults(config);
    return true;
  }
  void stopAccepting() { }

  bool admit(const ConnectedInfo &) { return true; }
  void release() { }

  template <typename Link>
  void connected(Link &, ConnectedInfo) { }
  template <typename Link>
  void disconnected(Link &, bool) { }
  const QUICConfig &quicConfig() const { return m_config; }

private:
  QUICConfig	m_config;
};


// Out-of-order H1 responses own their existing message reference on Tx.
// Separate intrusive tree links make insertion logarithmic without node allocation.
class ServerRouteQ {
  static constexpr auto sequence = [](const ResponseRecord &response) {
    return response.routeSequence();
  };
  using Items = ZmRBTree<ResponseRecord,
    ZmRBTreeKey<sequence, ZmRBTreeUnique<true, ZmRBTreeShadow<>>>, ResponseRecord>;

public:
  ~ServerRouteQ() { while (auto response = shift()) { } }
  bool find(uint64_t id) const { return m_items.find(id); }
  void pushNode(ResponseRef response) {
    m_items.addNode(response.release(this));
  }
  ResponseRef shift() {
    return ResponseRef::acquire(m_items.delNode(m_items.minimumPtr()), this);
  }
  ResponseRecord *headNode() const { return m_items.minimumPtr(); }

private:
  Items m_items;
};

template <bool Ordered>
struct RouteState { };
template <>
struct RouteState<true> {
  ServerRouteQ routeResponses;
  ServerDrainFn responseDrained;
  uint64_t routeNext = 1;
  bool responseWorkRunning = false;
  bool responseWorkPosted = false;
  bool responseCancelling = false;
};

// The queue owns the transferred reference on Tx, using the actual message's
// existing intrusive allocation. Framework shadow links live in that record.
class ServerResponseQ {
  using Items = ResponseList;

public:
  ~ServerResponseQ() { clean(); }
  void pushNode(ResponseRef response) {
    m_items.pushNode(response.release(this));
  }
  ResponseRef shift() {
    return ResponseRef::acquire(
      static_cast<ResponseRecord *>(m_items.shift()), this);
  }
  ResponseRecord *headNode() const {
    return static_cast<ResponseRecord *>(m_items.headNode());
  }
  unsigned count() const { return m_items.count_(); }
  void clean() {
    while (auto response = shift()) { }
  }

private:
  Items m_items;
};


struct BoundReqParser : public Zhttp::Parser {
  ParserBinding binding{};

  BoundReqParser() = default;
  BoundReqParser(const BoundReqParser &) = delete;
  BoundReqParser &operator =(const BoundReqParser &) = delete;
  ~BoundReqParser() { if (binding.ctx) binding.destroy(); }

  void construct(ServerCore &owner, Channel *channel) {
    binding = owner.parser();
    binding.channel = channel;
  }
  void init(ServerCore &owner, Channel *channel) {
    channel->resetFrames();
    binding.channel = channel;
    binding.ops->init(binding.ctx, owner.context(), channel);
  }
  void bodyMax(uint64_t max) { binding.ops->bodyMax(binding.ctx, max); }
  void retainedBodyMax(uint64_t max) { binding.ops->retainedBodyMax(binding.ctx, max); }
  const CatalogView &catalog() const { return *binding.catalog; }
  bool operation(Method::T method, Target &target) {
    return binding.operation(method, target);
  }
  void header(FieldSection::T section, int id, ZuBSpan name, ZuSpan<uint8_t> value) {
    binding.header(section, id, name, value);
  }
  bool bodyInfo(BodyType::T type, uint64_t length) {
    return binding.bodyInfo(type, length);
  }
  bool body(Input &input) { return binding.body(input); }
  template <typename Link>
  ZuInline void complete(Link *link, bool ok) {
    binding.ops->complete(binding.ctx, &link->channel(), ok);
  }
  void reset() { binding.reset(); }
};

class ServerImpl : public ZmHeap<ServerImpl>, public ZmEngine<ServerImpl> {
  friend inline ZuStringT<"Zhttp.Server"> ZmHeapID(ServerImpl *);
  friend class ServerCore;
  friend struct TCPBackend;
  friend struct TLSBackend;
  friend struct QUICBackend;
  friend ZmEngine<ServerImpl>;
public:
  using Engine = ZmEngine<ServerImpl>;
  using Impl = ServerCore;
  using ReqParser = BoundReqParser;
  using ResQ = ServerResponseQ;
  using ReqHdrCatalog = ReqParser::HdrCatalog;
  using ResBuilder = ResponseRecord;
  using ResBuilder_ = ResponseData;
  using ResponseHeaders = ZuTypeList<>;
  using Engine::running;
  using Engine::start;
  using Engine::state;
  using Engine::stop;
  using Engine::stopping;

private:
  template <typename Protocol> struct Link;
  struct TLSHub;
  struct TLSH1Link;
  struct TLSH2Link;

  template <typename Profile>
  using ProfileLink = ZuIf<ZuIsSame<Profile, H1TLS>{}, TLSH1Link,
    ZuIf<ZuIsSame<Profile, H2TLS>{}, TLSH2Link, Link<Profile>>>;

  template <typename Profile, typename Link_ = ProfileLink<Profile>> class Session;
  template <typename Protocol> struct Hub;
  template <typename Profile, typename Link_ = ProfileLink<Profile>> struct Parser;
  template <typename Profile, typename Link_> struct Responses;

  const ServerConfig &config() const { return m_config; }
  auto impl() { return m_owner; }
  auto impl() const { return m_owner; }
  const MessageString &altSvc() const { return m_altSvc; }
  ZiMultiplex *mx() const { return m_mx; }
  unsigned rxThread() const { return m_rxThread; }
  unsigned txThread() const { return m_txThread; }
  Hubs &hubs() { return m_hubs; }
  Backend &tcpBackend() { return m_tcp; }
  Backend &tlsBackend() { return m_tls; }
  Backend &quicBackend() { return m_quic; }
  HeaderSeedCatalog &qpackCatalog() { return m_qpackSeeds; }
  HPackSeedCatalog &hpackCatalog() { return m_hpackSeeds; }
  Server_::Stats &stats() { return m_stats; }
  const Server_::Stats &stats() const { return m_stats; }
  template <typename Driver>
  StreamTaskQ::Node *streamTaskAdd(ZuRef<Driver> driver) {
    return m_streamTasks.push(StreamTask{ZuMv(driver)});
  }
  void streamTaskDel(StreamTaskQ::Node *task) {
    if (auto node = m_streamTasks.delNode(task)) node->release_();
  }

  template <typename Profile, typename Link_>
  struct Parser :
    public MessageTraits<Profile>::template RequestParser<
      Parser<Profile, Link_>> {
    using Base = MessageTraits<Profile>::template RequestParser<
      Parser>;
    using State = Base::State;

    ServerImpl		*server = nullptr;
    Link_		*link = nullptr;
    ReqParser	appParser;
    bool	active = false;
    bool	notified = false;

    template <typename AppParser,
      typename = decltype(ZuDeclVal<AppParser &>().bodyMax(uint64_t{}))>
    static void bodyMax_(AppParser &parser, uint64_t max, int) {
      parser.bodyMax(max);
    }
    template <typename AppParser>
    static void bodyMax_(AppParser &, uint64_t, long) { }

    void bind(ServerImpl *server_, Link_ *link_) {
      server = server_;
      link = link_;
      Base::bodyAllocator(server->m_nodeAllocator);
      Base::bodyMax(server->config().bodyMax());
      Base::retainedBodyMax(server->config().retainedBodyMax());
      if constexpr (Profile::HTTPVersion == Version::H2)
	Base::extendedConnect(server->config().tlsConfig().extendedConnect());
      appParser.construct(*server->owner(), &link->channel());
    }

    void connectedInfo(const ConnectedInfo &info) {
      appParser.binding.connectedInfo(server->owner()->context(), info);
    }
    const CatalogView &catalog() const { return appParser.catalog(); }

    void begin() {
      appParser.init(*server->impl(), &link->channel());
      bodyMax_(appParser, server->config().bodyMax(), 0);
      appParser.retainedBodyMax(server->config().retainedBodyMax());
      active = true;
      notified = false;
    }

    void reset() {
      Base::reset();
      active = false;
      notified = false;
    }

    bool operation(Method::T method, Target &target) {
      return parser_().operation(method, target);
    }
    void header(FieldSection::T section, int id,
	ZuBSpan key, ZuSpan<uint8_t> value) {
      parser_().header(section, id, key, value);
    }
    bool bodyInfo(BodyType::T type, uint64_t length) {
      bool accepted = parser_().bodyInfo(type, length);
      if constexpr (Profile::HTTPVersion != Version::H1)
	if (accepted && link->channel().frameMode()) Base::stream();
      return accepted;
    }
    void streamRx(Input &input) {
      if (link->channel().frameInput(input) < 0) link->channel().streamTxReset();
    }
    void streamPeerEnd() { link->channel().frameEnd(); }
    void streamError_() { link->channel().frameError(); }
    void status(unsigned) { }
    template <typename Rx>
    bool body(Rx &rx) {
      return parser_().body(rx);
    }
    ZuInline void complete(State::T state) {
      notify(state == State::Complete);
    }
    ZuInline void notify(bool ok) {
      if (!active || notified) return;
      notified = true;
      parser_().complete(link, ok);
      parser_().reset();
    }
    void finish() {
      active = false;
      notified = false;
    }

  private:
    ReqParser &parser_() { return appParser; }
  };

  template <typename Profile, typename Builder>
  struct ResponseOps {
    ServerImpl *server;
    Builder *builder;
    FieldProvider *provider = nullptr;
    uint64_t produced = 0;
    FieldContext context;

    ResponseOps(ServerImpl *server_, Builder &builder_,
	bool rejectContentLength = false) : server{server_}, builder{&builder_} {
      context.altSvc = server->altSvc();
      context.rejectContentLength = rejectContentLength;
      context.reject = [](void *) { (void)Server_::streamContentLength(); };
    }
    unsigned status() const { return builder->status(); }
    unsigned hdrPlan() const { return builder->hdrPlan; }
    bool streamResponse() const { return builder->streamResponse(); }
    void fields(FieldOutput &out) { provider->fields(provider->ctx, out); }
    void headerBase(uint8_t *base) { provider->base(provider->ctx, base); }
    void patch() { provider->patch(provider->ctx); }
    bool validHeaders() const { return !context.invalidHeader; }
    uint64_t contentLength() const { return produced; }
    Builder &appBuilder() { return *builder; }
    template <typename Emit>
    void emitBody(Emit &&emit) {
      Native_::BorrowedEmit<ZuDeref<Emit>> control{emit};
      builder->body(BodyEmitter{&control.record});
    }
  };

  template <typename Profile, typename Builder, bool HasBody, bool Streaming>
  struct ResponseTx :
    public MessageTraits<Profile>::template Response<
      ResponseTx<Profile, Builder, HasBody, Streaming>, HasBody, Streaming>,
    public ResponseOps<Profile, Builder> {
    using Base = MessageTraits<Profile>::template Response<
      ResponseTx, HasBody, Streaming>;
    using Ops = ResponseOps<Profile, Builder>;
    enum { HdrBufSize = Zhttp::Builder::HdrBufSize };

    ResponseTx(ServerImpl *server, Builder &builder,
	bool rejectContentLength = false) : Ops{server, builder, rejectContentLength} { }

    unsigned hdrBufSize() const { return Ops::builder->hdrBufSize; }
    using Ops::contentLength;
    using Ops::emitBody;
    using Ops::fields;
    using Ops::status;
    using Ops::streamResponse;

    template <typename Tx>
    bool begin(Tx &tx) {
      struct Encode {
	ResponseTx *self;
	Tx *tx;
	bool ok = true;
      } encode{this, &tx};
      Ops::builder->encode(Ops::context, &encode,
	[](void *ctx, FieldProvider &provider) {
	  auto &encode = *static_cast<Encode *>(ctx);
	  auto self = encode.self;
	  struct Reset {
	    ResponseTx *self;
	    ~Reset() { self->provider = nullptr; }
	  } reset{self};
	  self->provider = &provider;
	  using R = decltype(self->Base::begin(*encode.tx));
	  if constexpr (ZuIsSame<R, void>{})
	    self->Base::begin(*encode.tx);
	  else
	    encode.ok = self->Base::begin(*encode.tx);
	});
      return encode.ok && this->validHeaders();
    }

    template <typename Tx>
    bool finishHeaders(Tx &tx, bool end = true) {
      if constexpr (Profile::HTTPVersion == Version::H3)
	return tx.flush(end);
      else {
	this->finish(tx);
	return !tx.failed();
      }
    }
  };

  template <typename Profile, typename Link_, typename Builder>
  struct ServerTxOps {
    ServerImpl	*server;
    Link_	*link_;
    uint64_t	*retainedBytes;

    Link_ &link() { return *link_; }

    uint64_t fixedBodyMax() const { return server->fixedBodyMax_(); }
    uint64_t retainedMax() const {
      uint64_t n = server->retainedAvailable();
      if (n > server->config().retainedMessageMax())
	n = server->config().retainedMessageMax();
      return n;
    }
    void headers() { }
    template <bool> void produced(uint64_t) { }
    bool empty(Builder &builder) {
      ResponseTx<Profile, Builder, false, false> empty{
	server, builder};
      auto tx = link_->transmit_(empty);
      if (!empty.begin(tx) || !empty.finishHeaders(tx)) return false;
      link_->finish();
      return true;
    }
    template <bool> bool fail() { return false; }
    bool complete(uint64_t n) {
      return server->retainResponse(*retainedBytes, n);
    }
  };

  template <typename Profile, typename Link_, typename Builder>
  bool sendEmptyResponse(Link_ &link, Builder &builder) {
    ResponseTx<Profile, Builder, true, true> response{
      this, builder, true};
    auto tx = link.transmit_(response);
    if (!response.begin(tx) || !response.finishHeaders(tx)) return false;
    link.finish();
    return true;
  }

  template <typename Profile, typename Link_, typename Builder>
  bool sendResponse_(
      Link_ &link, Builder &builder, uint64_t &retainedBytes) {
    unsigned status = builder.status();
    auto policy = builder.bodyPolicy();
    Method::T method = builder.method();
    if (!BodyPolicy::hasBody(policy) ||
	!Server_::bodyAllowed_(method, status)) {
      ResponseTx<Profile, Builder, false, false> response{
	this, builder, Server_::contentLengthForbidden(method, status)};
      auto tx = link.transmit_(response);
      bool end = status >= 200 && !builder.streamResponse();
      if (!response.begin(tx) || !response.finishHeaders(tx, end)) return false;
      if (end) link.finish();
      return true;
    }
    ZiAssert(!BodyPolicy::streaming(policy), "Zhttp", (),
      "streaming response reached fixed response path", return false);
    ResponseTx<Profile, Builder, true, false> response{this, builder};
    ServerTxOps<Profile, Link_, Builder> ops{
      this, &link, &retainedBytes};
    MessageTx<MessageTraits<Profile>, decltype(ops)> tx{ops};
    return tx.template fixed<Profile::HTTPVersion == Version::H3>(
      response, BodyPolicy::optional(policy));
  }

  template <typename Driver>
  struct BodyEmit : public ZmHeap<BodyEmit<Driver>>, public ZmObject {
  friend inline ZuStringT<"Zhttp.Server.BodyEmit"> ZmHeapID(BodyEmit *);

    BodyEmitRecord record;
    Driver	*driver;
    const int	txThread;

    BodyEmit(Driver *driver_, int txThread_) :
      driver{driver_}, txThread{txThread_} {
      record.bind(this);
      record.emit = [](void *ctx, BodyWrite write) {
	return static_cast<BodyEmit *>(ctx)->emit_(write);
      };
      record.trailers = [](void *ctx,
	  const CatalogView &catalog, FieldProvider &provider) {
	auto self = static_cast<BodyEmit *>(ctx);
	if (!Server_::streamTxThread(self->txThread) || !self->driver)
	  return false;
	return self->driver->trailers_(catalog, provider);
      };
    }

    ~BodyEmit() {
      ZiAssert(!driver, "Zhttp", (),
	"active stream emitter destroyed", return);
    }

    template <typename Write>
    bool emit_(Write &&write) {
      if (!Server_::streamTxThread(txThread)) return false;
      Driver *driver_ = driver;
      if (!driver_) return false;
      return driver_->turn_(ZuFwd<Write>(write));
    }

    void close_(Driver *driver_) {
      if (!Server_::streamTxThread(txThread)) return;
      if (!driver) return;
      ZiAssert(driver == driver_, "Zhttp", (),
	"stream emitter driver mismatch", return);
      driver = nullptr;
    }

  };

  template <typename Profile, typename Link_> struct StreamBody;

  template <typename Profile, typename Link_>
  struct StreamBody : public ZmHeap<StreamBody<Profile, Link_>>, public ZuObject {
  friend inline ZuStringT<"Zhttp.Server.StreamBody"> ZmHeapID(StreamBody *);

    using Self = StreamBody<Profile, Link_>;
    using Emit = BodyEmit<Self>;
    using Tx = ResponseTx<Profile, ResBuilder_, true, true>;

    ServerImpl			*server;
    Link_			*link;
    ResBuilder			*appResponse;
    Tx				response;
    ZmRef<Emit>			emit;
    Native_::FinalCmd		final;
    Native_::FinalFields		finalFields;
    ZmRef<Transport_::TCPHeader> tcpHeader;
    StreamTaskQ::Node	*task = nullptr;
    int8_t			state = StreamState::Initial;

    StreamBody(ServerImpl *server_, Link_ *link_, ResBuilder *appResponse_) :
      server{server_}, link{link_}, appResponse{appResponse_},
      response{server_, appResponse_->data(), true}, finalFields{link_->channel()} {
      final.bind(this);
      final.emit = [](void *ctx) { static_cast<Self *>(ctx)->final_(); };
      final.cancel = [](void *ctx) { static_cast<Self *>(ctx)->stop_(); };
    }

    ~StreamBody() {
      ZiAssert(!emit && !task, "Zhttp", (),
	"active response stream driver destroyed", return);
    }

    bool start_(ZuRef<Self> self, bool optional) {
      constexpr bool handled = true;
      if (!Server_::streamTxThread(int(server->txThread()))) return false;
      task = server->streamTaskAdd(ZuMv(self));
      link->responseCancel_(StreamCancelFn{static_cast<Self *>(this),
	[](Self *self_) {
	self_->stop_();
      }});
      emit = new Emit{static_cast<Self *>(this), int(server->txThread())};
      appResponse->data().body(BodyEmitter{&emit->record});
      switch (state) {
	case StreamState::Initial:
	  if (Server_::streamBodyAbsent(optional)) {
	    closeProducer();
	    finishTask();
	    appResponse->data().close();
	    return server->template sendEmptyResponse<Profile>(
	      *link, appResponse->data());
	  }
	  failed_(server->stats().tx.responseBuildFailures);
	  if (state == StreamState::InitialTerminal)
	    appResponse->data().close();
	  return handled;
	case StreamState::InitialOpen:
	  state = StreamState::Open;
	  return handled;
	case StreamState::InitialFinal:
	  state = StreamState::Final;
	  appResponse->data().close();
	  return handled;
	case StreamState::InitialTerminal:
	  appResponse->data().close();
	  return handled;
	default:
	  ZiAssert(false, "Zhttp", (), "invalid initial stream state", );
	  failed_(server->stats().tx.responseBuildFailures);
	  if (state == StreamState::InitialTerminal)
	    appResponse->data().close();
	  return handled;
      }
    }

    template <typename Write>
    bool turn_(Write &&write) {
      ZuRef<Self> self{static_cast<Self *>(this)};
      bool beginHeaders;
      if (!Server_::streamEnter(state, beginHeaders)) return false;
      auto tx = streamMessageTx(*link, response, tcpHeader, 0);
      if (beginHeaders && !response.begin(tx)) {
	failed_(server->stats().tx.responseBuildFailures);
	return true;
      }
      auto body = response.body(tx);
      WriteOutcome::T outcome = invokeBodyWriter<Profile::HTTPVersion == Version::H3>(
	ZuFwd<Write>(write), body);
      bool txOK = tx.flush() && body.valid();
      if (!txOK) outcome = WriteOutcome::Failed;
	switch (outcome) {
	case WriteOutcome::End:
	  end_(tx);
	  return true;
	case WriteOutcome::Stream:
	  state = state == StreamState::InitialWriting ?
	    StreamState::InitialOpen : StreamState::Open;
	  return true;
	case WriteOutcome::Abort:
	  abort_();
	  return true;
	case WriteOutcome::Failed:
	default:
	  if (txOK)
	    failed_(server->stats().tx.responseBuildFailures);
	  else
	    failed_(server->stats().tx.transportFailures);
	  return true;
      }
    }

    bool trailers_(const CatalogView &catalog, FieldProvider &provider) {
      if constexpr (Profile::HTTPVersion == Version::H1) return false;
      else {
	ZuRef<Self> self{static_cast<Self *>(this)};
	if (state != StreamState::InitialOpen && state != StreamState::Open)
	  return false;
	unsigned limit;
	if constexpr (Profile::HTTPVersion == Version::H2)
	  limit = server->config().tlsConfig().maxHeaderListSize();
	else
	  limit = H3::Params{}.maxHeaderListSize();
	if (!finalFields.render(limit, catalog, provider)) {
	  failed_(server->stats().tx.responseBuildFailures);
	  return false;
	}
	closeProducer(true);
	if (state != StreamState::InitialFinal && state != StreamState::Final)
	  return false;
	if (link->queueFinal(&final)) return true;
	failed_(server->stats().tx.transportFailures);
	return false;
      }
    }

    void final_() {
      if constexpr (Profile::HTTPVersion != Version::H1) {
	ZuRef<Self> self{static_cast<Self *>(this)};
	if (state != StreamState::InitialFinal && state != StreamState::Final)
	  return;
	closeProducer();
	auto tx = [this]() {
	  if constexpr (Profile::HTTPVersion == Version::H2)
	    return link->txStream_();
	  else
	    return link->transmit_(response);
	}();
	bool ok = response.trailers(tx, finalFields);
	finishTask();
	if (ok) {
	  link->finish();
	  link->responseDone(appResponse, true);
	} else {
	  ++server->stats().tx.transportFailures;
	  link->responseAbort(appResponse);
	}
      }
    }

    void stop_() {
      ZuRef<Self> self{static_cast<Self *>(this)};
      if (!closeProducer()) return;
      if (task) finishTask();
      link = nullptr;
      if (state == StreamState::Terminal) appResponse = nullptr;
    }

    void stopTask() {
      task = nullptr;
      stop_();
    }

    template <typename Tx_>
    void end_(Tx_ &tx) {
      if (!closeProducer()) return;
      finishTask();
      response.finish(tx);
      finishTCPStream(tx, 0);
      link->finish();
      link->responseDone(appResponse, true);
    }

    void abort_() {
      if (!closeProducer()) return;
      finishTask();
      link->responseAbort(appResponse);
    }

    void failed_(uint64_t &counter) {
      if (!closeProducer()) return;
      finishTask();
      ++counter;
      link->responseAbort(appResponse);
    }

    bool closeProducer(bool terminal = false) {
      bool deferClose;
      switch (state) {
	case StreamState::Initial:
	case StreamState::InitialWriting:
	case StreamState::InitialOpen:
	  state = terminal ? StreamState::InitialFinal : StreamState::InitialTerminal;
	  deferClose = true;
	  break;
	case StreamState::Writing:
	case StreamState::Open:
	  state = terminal ? StreamState::Final : StreamState::Terminal;
	  deferClose = false;
	  break;
	case StreamState::InitialFinal:
	  if (terminal) return false;
	  state = StreamState::InitialTerminal;
	  deferClose = true;
	  break;
	case StreamState::Final:
	  if (terminal) return false;
	  state = StreamState::Terminal;
	  deferClose = true; // close() ran when the terminal command was admitted
	  break;
	case StreamState::InitialTerminal:
	case StreamState::Terminal:
	  return false;
	default:
	  ZiAssert(false, "Zhttp", (), "invalid terminal stream state", );
	  state = StreamState::Terminal;
	  deferClose = false;
	  break;
      }
      tcpHeader = nullptr;
      if (emit) emit->close_(static_cast<Self *>(this));
      emit = nullptr;
      if (!terminal) link->responseCancel_({});
      if (!deferClose) appResponse->data().close();
      return true;
    }

    void finishTask() {
      if (!task) return;
      auto task_ = task;
      task = nullptr;
      server->streamTaskDel(task_);
    }

  };

  template <typename Profile, typename Link_>
  bool startResponse(
      ZmRef<Link_> link, ResponseRef response,
      BodyPolicy::T policy, uint64_t &retainedBytes) {
    if (BodyPolicy::streaming(policy)) {
      using State = StreamBody<Profile, Link_>;
      ZuRef<State> state = new State{this, link.ptr(), response.ptr()};
      return state->start_(state, BodyPolicy::optional(policy));
    }
    return sendResponse_<Profile>(
      *link, response->data(), retainedBytes);
  }

  template <typename Profile, typename Link_>
  struct Responses : private RouteState<!NativeTraits<Profile>::Multiplexed> {
    auto impl() { return static_cast<Link_ *>(this); }
    auto impl() const { return static_cast<const Link_ *>(this); }

    ~Responses() {
      if constexpr (!NativeTraits<Profile>::Multiplexed) {
	ZmAssert_(!this->responseWorkRunning && !this->responseWorkPosted &&
	  !this->responseDrained);
	ZmAssert_(!m_response && !m_cancel && !m_retainedBytes &&
	  !m_responses.headNode() && !this->routeResponses.headNode());
      }
    }

    void send(ResponseRef response) {
      if (!response) return;
      auto link = ZmRef(impl());
      auto server = link->app()->server;
      ++server->stats().queuedResponses;
      link->app()->txRun([
	link = ZuMv(link), response = ZuMv(response)]() mutable {
	link->responseSend(ZuMv(response));
      });
    }

    ZuInline void routeSend(uint64_t sequence, ResponseRef response) {
      if constexpr (NativeTraits<Profile>::Multiplexed) {
	send(ZuMv(response));
      } else {
	if (!response) return;
	auto link = ZmRef(impl());
	auto server = link->app()->server;
	++server->stats().queuedResponses;
	link->app()->txRun([
	  link = ZuMv(link), response = ZuMv(response), sequence]() mutable {
	  link->responseRoute(sequence, ZuMv(response));
	});
      }
    }

    void responseDisconnected() {
      // H1's native drain callback retains the owner through all Tx work.
      // Multiplexed links still use their independent ownership handoff.
      auto link = [this]() {
	if constexpr (NativeTraits<Profile>::Multiplexed) return ZmRef(impl());
	else return impl();
      }();
      link->app()->txRun([link = ZuMv(link)]() { link->responseCancelAll(); });
    }

    void appDrained(ServerDrainFn done) {
      if constexpr (NativeTraits<Profile>::Multiplexed) {
	done();
      } else {
	auto link = impl();
	link->app()->txRun([link, done = ZuMv(done)]() mutable {
	  ZmAssert_(!link->responseDrained);
	  link->responseDrained = ZuMv(done);
	  link->responseCancelAll();
	});
      }
    }

    void responseCancel(StreamCancelFn fn) {
      auto server = impl()->app()->server;
      server->assertTx();
      if (fn && !impl()->active()) {
	fn();
	return;
      }
      responseCancel_(ZuMv(fn));
    }

  private:
    friend ServerImpl;
    template <typename P, typename L> friend struct StreamBody;

    void responseRoute(uint64_t sequence, ResponseRef response) {
      auto server = impl()->app()->server;
      server->assertTx();
      if (!impl()->active() || this->responseCancelling || sequence < this->routeNext) {
	--server->stats().queuedResponses;
	response->data().completed({ResponseCode::Discarded});
	return;
      }
      response->data().routeSequence(sequence);
      if (sequence == this->routeNext) {
	++this->routeNext;
	responseSend(ZuMv(response));
	return;
      }
      if (this->routeResponses.find(sequence)) {
	--server->stats().queuedResponses;
	response->data().completed({ResponseCode::Discarded});
	return;
      }
      this->routeResponses.pushNode(ZuMv(response));
    }

    void responseSend(ResponseRef response) {
      auto server = impl()->app()->server;
      server->assertTx();
      bool active = impl()->active();
      if constexpr (!NativeTraits<Profile>::Multiplexed)
	active &= !this->responseCancelling;
      if (!active) {
	--server->stats().queuedResponses;
	response->data().completed({ResponseCode::Discarded});
	return;
      }
      m_responses.pushNode(ZuMv(response));
      responseNext();
    }

    void responseNext() {
      if constexpr (NativeTraits<Profile>::Multiplexed) {
	responseOne();
      } else {
	if (this->responseWorkRunning || this->responseWorkPosted) return;
	responseWork_0();
      }
    }

    void responseWork_0() {
      auto server = impl()->app()->server;
      server->assertTx();
      this->responseWorkPosted = false;
      this->responseWorkRunning = true;
      unsigned budget = StreamStopBatch;
      while (budget--) {
	if (this->responseCancelling) {
	  if (auto fn = ZuMv(m_cancel)) {
	    m_cancel = {};
	    fn();
	    continue;
	  }
	  if (m_response) {
	    responseRelease(m_retainedBytes);
	    auto response = ZuMv(m_response);
	    m_response = nullptr;
	    response->data().completed({ResponseCode::Discarded});
	    continue;
	  }
	  auto response = m_responses.shift();
	  if (!response) response = this->routeResponses.shift();
	  if (!response) break;
	  --server->stats().queuedResponses;
	  response->data().completed({ResponseCode::Discarded});
	  continue;
	}
	if (!m_response && impl()->active() && m_responses.headNode()) {
	  responseOne();
	  continue;
	}
	if (auto next = this->routeResponses.headNode(); next &&
	    next->data().routeSequence() == this->routeNext) {
	  ++this->routeNext;
	  m_responses.pushNode(this->routeResponses.shift());
	  continue;
	}
	break;
      }
      this->responseWorkRunning = false;
      bool pending;
      if (this->responseCancelling)
	pending = m_cancel || m_response || m_responses.headNode() ||
	  this->routeResponses.headNode();
      else {
	auto next = this->routeResponses.headNode();
	pending = (next && next->data().routeSequence() == this->routeNext) ||
	  (!m_response && impl()->active() && m_responses.headNode());
      }
      if (pending) {
	this->responseWorkPosted = true;
	impl()->app()->txRun([link = impl()]() { link->responseWork_0(); });
	return;
      }
      if (auto done = ZuMv(this->responseDrained)) {
	this->responseDrained = {};
	impl()->app()->rxRun([done = ZuMv(done)]() mutable { done(); });
      }
    }

    void responseOne() {
      if (m_response || !impl()->active()) return;
      m_response = m_responses.shift();
      if (!m_response) return;
      auto server = impl()->app()->server;
      --server->stats().queuedResponses;
      m_disconnect = m_response->data().disconnect();
      auto response = m_response;
      auto ptr = response.ptr();
      auto policy = response->data().bodyPolicy();
      bool ok = server->template startResponse<Profile>(
	ZmRef(impl()), ZuMv(response), policy, m_retainedBytes);
      // The initial producer callback may synchronously finish or abort.
      if (m_response.ptr() != ptr) return;
      if (!ok)
	responseBuildFailed(ptr);
      else if (!BodyPolicy::streaming(policy))
	responseDone(ptr, true);
    }

    void responseDone(ResBuilder *response, bool ok) {
      if (m_response.ptr() != response) return;
      auto server = impl()->app()->server;
      responseCancel_({});
      responseRelease(m_retainedBytes);
      auto done = ZuMv(m_response);
      m_response = nullptr;
      bool disconnect = m_disconnect;
      ResponseCode::T code = ok ? ResponseCode::Submitted :
	ResponseCode::Failed;
      done->data().completed({code});
      if (!ok) ++server->stats().tx.transportFailures;
      if (!ok)
	ZiLOG(Warning, "Zhttp", "HTTP response transport failed");
      if (!ok || disconnect) {
	responseCancelPending();
	if constexpr (MessageTraits<Profile>::ID == Version::H1) {
	  if (ok) impl()->closeAfterTx();
	  else impl()->disconnect();
	} else impl()->disconnect();
	return;
      }
      responseNext();
    }

    void responseBuildFailed(ResBuilder *response) {
      if (m_response.ptr() != response) return;
      ++impl()->app()->server->stats().tx.responseBuildFailures;
	ZiLOG(Error, "Zhttp", "HTTP response construction failed");
      responseFailed(response);
    }

    void responseAbort(ResBuilder *response) {
      if (m_response.ptr() != response) return;
      responseFailed(response);
    }

    void responseFailed(ResBuilder *response) {
      if (m_response.ptr() != response) return;
      responseCancel_({});
      responseRelease(m_retainedBytes);
      auto failed = ZuMv(m_response);
      m_response = nullptr;
      failed->data().completed({ResponseCode::Failed});
      responseCancelPending();
      impl()->disconnect();
    }

    void responseCancelPending() {
      if constexpr (!NativeTraits<Profile>::Multiplexed) {
	this->responseCancelling = true;
	responseNext();
	return;
      }
      auto server = impl()->app()->server;
      while (auto response = m_responses.shift()) {
	--server->stats().queuedResponses;
	response->data().completed({ResponseCode::Discarded});
      }
      if constexpr (!NativeTraits<Profile>::Multiplexed)
	while (auto response = this->routeResponses.shift()) {
	  --server->stats().queuedResponses;
	  response->data().completed({ResponseCode::Discarded});
	}
    }

    void responseCancelAll() {
      if constexpr (!NativeTraits<Profile>::Multiplexed) {
	this->responseCancelling = true;
	responseNext();
	return;
      }
      auto fn = ZuMv(m_cancel);
      m_cancel = {};
      if (fn) fn();
      responseCancelPending();
      if (m_response) {
	responseRelease(m_retainedBytes);
	auto discarded = ZuMv(m_response);
	m_response = nullptr;
	discarded->data().completed({ResponseCode::Discarded});
      }
    }

    void responseCancel_(StreamCancelFn fn) {
      m_cancel = ZuMv(fn);
    }

    bool responseRetain(uint64_t n) {
      return impl()->app()->server->retainResponse(m_retainedBytes, n);
    }

    void responseRelease(uint64_t n) {
      if (!n) return;
      auto server = impl()->app()->server;
      ZmAssert(m_retainedBytes >= n);
      ZmAssert(server->stats().retainedBytes.load_() >= n);
      m_retainedBytes -= n;
      server->stats().retainedBytes -= n;
    }

    ResQ			m_responses;
    ResponseRef	m_response;
    StreamCancelFn	m_cancel;
    uint64_t		m_retainedBytes = 0;
    bool		m_disconnect = false;
  };

  template <typename Profile, typename Link_>
  class Session :
    public ServerSession<
      Session<Profile, Link_>, Parser<Profile, Link_>, MessageTraits<Profile>> {
  public:
    using Message = MessageTraits<Profile>;
    using Parser_ = Parser<Profile, Link_>;
    using Base = ServerSession<Session, Parser_, Message>;
    using Base::parser;

    uint64_t requestSequence() const { return m_requestSequence; }

    template <typename LinkT>
    void connected(LinkT &) { }

    template <typename LinkT, typename Rx>
    ZuInline int process(LinkT &link, Rx &rx) {
      if (m_terminal) return 0;
      if (this->complete) return 1;
      auto server = link.app()->server;
      if (!parser.active) {
	if constexpr (Message::ID == Version::H1)
	  if (!rx.length()) return 0;
	if (!server->admitRequest_()) return -1;
	++m_requestSequence;
	parser.begin();
      }
      return Base::process(link, rx);
    }

    template <typename LinkT>
    void disconnected(LinkT &, bool peer) {
      if (parser.active) {
	parser.notify(false);
	finish_();
      }
      parser.appParser.binding.disconnected(peer);
    }

    template <typename LinkT>
    int error(LinkT &, Parser_ &parser_) {
      const RequestError &error = parser_.error();
      if (error.code == RequestErrorCode::BodyRejected)
	++parser_.server->stats().rx.bodyFailures;
      else
	++parser_.server->stats().rx.parseFailures;
	ZiLOG(Warning, "Zhttp", ([error](auto &s) {
	  s << "HTTP request rejected code=" << int(error.code)
	    << " scope=" << int(error.scope)
	    << " responsePossible=" << error.responsePossible;
	}));
      parser_.notify(false);
      finish_();
      m_terminal = true;
      return -1;
    }

    template <typename LinkT>
    int request(LinkT &, Parser_ &) {
      finish_();
      return 1;
    }

  private:
    void finish_() {
      if (!parser.active) return;
      --parser.server->stats().activeRequests;
      parser.finish();
    }

    uint64_t	m_requestSequence = 0;
    bool	m_terminal = false;
  };

  template <typename Profile>
  struct Hub : public ZmHeap<Hub<Profile>>, public ProtocolServer<
      Hub<Profile>, Profile,
      typename ServerImpl::template Link<Profile>> {
    friend inline ZuStringT<"Zhttp.Server.Hub"> ZmHeapID(Hub *);

    using HTTP = NativeTraits<Profile>;
    using Link_ = ServerImpl::template Link<Profile>;
    using Link = Link_;
    ServerImpl *server = nullptr;

    Hub(ServerImpl *server_) : server{server_} { }
    ZiIP localIP() const { return server->config().localIP(); }
    unsigned localPort() const { return server->config().port(); }
    unsigned idleTimeout() const { return server->config().idleTimeout(); }
    template <typename Info>
    bool admit(const Info &) { return server->admit(); }
    template <typename LinkT>
    void connected(LinkT &link, const ConnectedInfo &info) {
      link.rxState().parser.connectedInfo(info);
      server->registerTxError(link);
      if constexpr (!HTTP::Multiplexed)
	server->sessionConnected_(&link, HTTP::Transport::ID);
      server->impl()->connected(HTTP::Transport::ID);
    }
    template <typename LinkT>
    void disconnected(LinkT &link, bool) {
      link.responseDisconnected();
      if constexpr (!HTTP::Multiplexed)
	server->sessionDisconnected_(&link, HTTP::Transport::ID);
    }
    void connected(Zhttp::Session session) {
      server->sessionConnected_(session);
    }
    void disconnected(Zhttp::Session session) {
      server->sessionDisconnected_(session);
    }
    void release() {
      server->release(HTTP::Transport::ID);
    }
    template <typename Info>
    void listening(const Info &info) {
      server->impl()->listening(HTTP::Transport::ID, info.port);
    }
    void listening() {
      server->impl()->listening(
	HTTP::Transport::ID, server->config().port());
    }
    void listenFailed(bool transient) {
      server->impl()->listenFailed(HTTP::Transport::ID, transient);
      server->failServer();
    }
  };

  template <typename Profile>
  struct Link :
    public ZmHeap<Link<Profile>>,
    public ServerLink<
      Hub<Profile>, Link<Profile>, Profile, Session<Profile, Link<Profile>>>,
    public Responses<Profile, Link<Profile>> {
    friend inline ZuStringT<"Zhttp.Server.Link"> ZmHeapID(Link *);
    using Base = ServerLink<
      Hub<Profile>, Link, Profile, Session<Profile, Link>>;
    template <typename ...Args>
    Link(Args &&...args) : Base{ZuFwd<Args>(args)...} {
      this->rxState().parser.bind(this->app()->server, this);
    }
    using Responses<Profile, Link>::send;
    using Responses<Profile, Link>::appDrained;
    // Only TCP/TLS native links expose raw-buffer send. A using declaration
    // would also require that member on QUIC's logical stream link.
    template <typename B = Base,
      typename = decltype(ZuDeclVal<B &>().send(ZuDeclVal<ZmRef<ZiIOBuf>>()))>
    decltype(auto) send(ZmRef<ZiIOBuf> buf) { return Base::send(ZuMv(buf)); }
    Channel &channel() { return m_channel; }

  private:
    Channel m_channel = Native_::serverChannel(static_cast<Link *>(this));
  };


public:
  ServerImpl(ServerCore *owner) : m_owner{owner} { }

  ServerCore *owner() const { return m_owner; }
  Zi::IOBufAllocator *appAllocator() const { return m_appAllocator; }
  Zi::IOBufAllocator *nodeAllocator() const { return m_nodeAllocator; }

  void txErrorFn(ZiTxErrorFn fn) { m_txErrorFn = ZuMv(fn); }

  void connected(Zhttp::Session) { }
  void disconnected(Zhttp::Session) { }

  bool init(
    const HubConfig &hub, ServerConfig config) {
    return Engine::lock(ZmEngineState::Stopped, [this, &hub, &config]() {
      return init_(hub, ZuMv(config));
    });
  }

private:
  bool init_(
    const HubConfig &hub, ServerConfig config) {
    if (!hub.mx()) return false;
    // A single TCP listener reports its assigned port via listening().
    if (!config.port() && (!config.tcpEnabled() || config.tlsEnabled() ||
	config.quicEnabled())) return false;
    if (m_hubs.count()) return true;
    m_mx = hub.mx();
    m_appAllocator = BodyRx::registerAppAllocator(m_mx);
    m_nodeAllocator = BodyRx::registerAllocator(m_mx);
    if (!m_appAllocator || !m_nodeAllocator) return false;
    m_rxThread = hub.rxThread() ?
      m_mx->sid(hub.rxThread()) : m_mx->rxThread();
    m_txThread = hub.txThread() ?
      m_mx->sid(hub.txThread()) : m_mx->txThread();
    m_config = ZuMv(config);
    m_hpackSeeds.clear();
    m_qpackSeeds.clear();
    m_failed = false;
    m_altSvc.null();
    if (!m_owner->backends(hub)) return false;
    if (m_config.tlsEnabled() && m_tls.ctx && m_config.quicEnabled() &&
	m_quic.ctx && m_config.altSvcMaxAge())
      m_altSvc << "h3=\":" << m_config.port() << "\"; ma=" <<
	m_config.altSvcMaxAge();
    return m_hubs.count();
  }

  void start_() {
    m_admitRequests = true;
    m_hubs.start([this](bool ok) {
      if (!ok) m_admitRequests = false;
      Engine::started(ok);
    });
  }

  void stop_() {
    m_admitRequests = false;
    rxRun_([this]() {
      txRun_([this]() {
	stop_0();
      });
    });
  }

  void stop_0() {
    unsigned n = StreamStopBatch;
    while (n--) {
      auto task = m_streamTasks.shift();
      if (!task) break;
      task->stop_();
    }
    if (!m_streamTasks.empty_()) {
      txRun_([this]() { stop_0(); });
      return;
    }
    stop_1();
  }

  void stop_1() {
    m_hubs.stop([this](bool ok) {
      txRun_([this, ok]() {
	rxRun_([this, ok]() {
	  ZmAssert(!m_stats.activeRequests.load_());
	  ZmAssert(!m_stats.queuedResponses.load_());
	  ZmAssert(!m_stats.retainedBytes.load_());
	  Engine::stopped(ok);
	});
      });
    });
  }

public:
  void final() {
    ZmAssert(Engine::state() == ZmEngineState::Stopped);
    ZmAssert(!m_stats.activeConnections.load_());
    ZmAssert(!m_stats.activeRequests.load_());
    ZmAssert(!m_stats.queuedResponses.load_());
    ZmAssert(!m_stats.retainedBytes.load_());
    ZmAssert(m_streamTasks.empty_());
    m_hubs.final();
    m_hpackSeeds.final();
    m_qpackSeeds.final();
    m_altSvc.null();
    m_txErrorFn = ZiTxErrorFn{};
    m_mx = nullptr;
    m_rxThread = 0;
    m_txThread = 0;
    m_config = {};
  }

  bool failServer() {
    ++m_stats.rx.serverFaults;
    m_failed = true;
    Engine::stop({});
    return false;
  }
  bool ok() const { return !m_failed.load_(); }
  unsigned activeConnections() const {
    return m_stats.activeConnections.load_();
  }
  unsigned activeRequests() const { return m_stats.activeRequests.load_(); }
  unsigned queuedResponses() const {
    return m_stats.queuedResponses.load_();
  }
  uint64_t retainedBytes() const { return m_stats.retainedBytes.load_(); }
  uint64_t serverFaults() const { return m_stats.rx.serverFaults; }
  uint64_t rejectedRequests() const {
    return m_stats.rx.rejectedRequests;
  }
  uint64_t parseFailures() const { return m_stats.rx.parseFailures; }
  uint64_t bodyFailures() const { return m_stats.rx.bodyFailures; }
  uint64_t responseBuildFailures() const {
    return m_stats.tx.responseBuildFailures;
  }
  uint64_t transportFailures() const {
    return m_stats.tx.transportFailures;
  }
  unsigned hubCount() const { return m_hubs.count(); }
  const HeaderSeeds &qpackSeeds() const { return m_qpackSeeds.entries(); }
  const HPackSeedPlans &hpackSeedPlans() const {
    return m_hpackSeeds.plans();
  }

  void printQUICDiag() { m_quic.printDiag(); }

private:
  template <typename Link_>
  void registerTxError(Link_ &link) {
    link.txErrorFn(ZiTxErrorFn{[this](ZeException &e) {
      if (!m_txErrorFn) return true;
      return m_txErrorFn(e);
    }});
  }

  template <typename L>
  void rxRun_(L &&l) {
    m_mx->run(ZuFwd<L>(l), m_rxThread);
  }
  template <typename L>
  void txRun_(L &&l) {
    m_mx->run(ZuFwd<L>(l), m_txThread);
  }

  void assertTx() const {
    ZmAssert(ZmSelf() && ZmSelf()->sid() == int(m_txThread));
  }

  uint64_t fixedBodyMax_() const {
    uint64_t n = m_config.retainedBodyMax();
    if (n > m_config.retainedMessageMax())
      n = m_config.retainedMessageMax();
    if (n > FixedBodyMax) n = FixedBodyMax;
    return n;
  }

  uint64_t retainedAvailable() const {
    uint64_t max = m_config.retainedBytesMax();
    uint64_t used = m_stats.retainedBytes.load_();
    return used < max ? max - used : 0;
  }

  bool retainResponse(uint64_t &retainedBytes, uint64_t n) {
    if (n > retainedAvailable()) return false;
    m_stats.retainedBytes += n;
    retainedBytes += n;
    return true;
  }

  bool admit() {
    unsigned active = ++m_stats.activeConnections;
    if (!m_config.maxConnections() ||
	active <= m_config.maxConnections())
      return true;
    --m_stats.activeConnections;
    ++m_stats.rx.rejectedRequests;
    return false;
  }

  bool admitRequest_() {
    if (!m_admitRequests.load_()) {
      ++m_stats.rx.rejectedRequests;
      return false;
    }
    unsigned active = ++m_stats.activeRequests;
    if (active <= m_config.maxRequests()) return true;
    --m_stats.activeRequests;
    ++m_stats.rx.rejectedRequests;
    return false;
  }

  void release(Transport::T transport) {
    --m_stats.activeConnections;
    impl()->disconnected(transport);
  }

  void sessionConnected_(const void *id, Transport::T transport) {
    sessionConnected_(Zhttp::Session{uintptr_t(id), transport});
  }

  void sessionConnected_(Zhttp::Session session) {
    impl()->connected(session);
  }

  void sessionDisconnected_(const void *id, Transport::T transport) {
    sessionDisconnected_(Zhttp::Session{uintptr_t(id), transport});
  }

  void sessionDisconnected_(Zhttp::Session session) {
    impl()->disconnected(session);
  }

  ZiMultiplex		*m_mx = nullptr;
  Zi::IOBufAllocator	*m_appAllocator = nullptr;
  Zi::IOBufAllocator	*m_nodeAllocator = nullptr;
  ServerConfig		m_config;
  MessageString		m_altSvc;
  Backend		m_tcp;
  Backend		m_tls;
  Backend		m_quic;
  using QPackSeeds = HeaderSeedCatalog;
  QPackSeeds		m_qpackSeeds;
  HPackSeedCatalog	m_hpackSeeds;
  Hubs			m_hubs;
  ZiTxErrorFn		m_txErrorFn;
  unsigned		m_rxThread = 0;
  unsigned		m_txThread = 0;

  Server_::Stats		m_stats;
  ZmAtomic<unsigned>	m_admitRequests = 0;
  ZmAtomic<unsigned>	m_failed = 0;

  alignas(Zm::CacheLineSize)
  StreamTaskQ		m_streamTasks;
  ServerCore *m_owner;

};

} // namespace Zhttp

#endif /* ZhttpServerImpl_HH */

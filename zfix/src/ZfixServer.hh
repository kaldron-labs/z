//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Thin CRTP FIX acceptor over shared session owners

#ifndef ZfixServer_HH
#define ZfixServer_HH

#ifndef ZfixLib_HH
#include <zof/ZiTx.hh>
#include <zof/ZfixLib.hh>
#endif

#include <zof/ZfixNet.hh>

namespace Zfix {

template <typename App, typename Impl, typename MTList, typename Net = TCP,
  typename RxAlloc = typename Net::template RxBufAlloc<>,
  typename TxAlloc = typename Net::template TxBufAlloc<>,
  template <typename, typename> class Engine = Link>
class SrvLink : public Net::template SrvLink<App, Impl, RxAlloc, TxAlloc>,
    public Engine<Impl, NativeRx>, public LinkHooks<Impl, Net> {
  ZuAssert((ZuIs_<typename TxAlloc::Buf, ZiIOBuf>{}));
  using NetBase = Net::template SrvLink<App, Impl, RxAlloc, TxAlloc>;
  using EngineBase = Engine<Impl, NativeRx>;
  using Hooks = LinkHooks<Impl, Net>;
public:
  using MessageCatalog = MTList;
  using Config = typename EngineBase::Config;
  using NetBase::app;
  using NetBase::impl;
  using EngineBase::send;
  using EngineBase::reply;
  using EngineBase::work;
  using Hooks::fixCloseRx;
  using Hooks::fixTraceField;
  using Hooks::fixTraceSecret;
  using Hooks::fixSharedRx;
  using Hooks::fixAllocSliceRx;
  using typename NetBase::Cxn;
  using typename NetBase::RxBufAlloc;
  using typename NetBase::TxBufAlloc;

  SrvLink(App *app, Config config, uint64_t epoch = 1) :
    SrvLink{app, ZuMv(config), app->fixLinkLimits(), epoch} { }

  SrvLink(App *app, Config config, LinkLimits limits, uint64_t epoch = 1) :
    NetBase{app}, EngineBase{Hooks::role(ZuMv(config), false), limits, epoch} {
    if constexpr (!Net::Encrypted) NetBase::rxCap_(Hooks::fixRxCap(limits));
  }

  bool connectSocket_(bool replacing) {
    if (!NetBase::connectSocket_(replacing)) return false;
    return this->transportBind(replacing);
  }

  bool connectReady_() {
    // A late accept still settles native accounting; terminal stop cannot
    // start another FIX session while its socket awaits the listener barrier.
    return NetBase::connectReady_() && app()->running();
  }

  void connected(typename Net::Connected) { this->transportUp_0(); }

  void down() override {
    // Native hub stop can visit a link retained only for FIX completion drain.
    if (this->cxn()) NetBase::down();
  }

  void disconnected(bool peer) {
    // The following connectSocket_ revokes the old FIX generation on replacement.
    if (!this->cxn()) this->transportDown_0(peer);
  }

  int process(typename Net::RxStream &s) { return this->process_(s); }

  bool sendRecord(ZmRef<ZiIOBuf> b) { return NetBase::send_(ZuMv(b)); }
  bool sendBoundRecord(ZmRef<ZiIOBuf> b, const Cxn *cxn, uint64_t gen) {
    return NetBase::sendBound_(ZuMv(b), cxn, gen);
  }

  void txPacketized(const ZiIOBuf *plain, ZmRef<ZiIOBuf> packet) {
    if constexpr (Net::Encrypted) this->transportPacketized(plain, ZuMv(packet));
  }

  void sent(ZmRef<ZiIOBuf> b, bool ok) {
    this->transportSent(b, ok);
    NetBase::sent(ZuMv(b), ok);
  }
};

// Hubs retain Ztcp/Ztls lifecycle and listener/certificate configuration.
// Applications own their session links and wait for their stopped callback before hub
// stop/final, including cancellation/completion of their deferred hooks.
template <typename App, typename MTList, typename Net = TCP,
  template <typename, typename> class Engine = Link>
class Server : public Net::template Server<App>, public EndpointHub<App> {
public:
  explicit Server(HubLimits limits = {}) : EndpointHub<App>{limits} { }

  using Params = typename Net::ServerParams;
  bool init(Params params) {
    auto mx = params.multiplex();
    if (!Net::template Server<App>::init(ZuMv(params))) return false;
    if (this->registerAllocators(mx)) return true;
    Net::template Server<App>::final();
    return false;
  }
  using MessageCatalog = MTList;
  template <typename Impl> using LinkBase = SrvLink<App, Impl, MTList, Net,
    typename Net::template RxBufAlloc<>, typename Net::template TxBufAlloc<>, Engine>;
};

template <typename App, typename MTList, typename Net = TCP>
using RawServer = Server<App, MTList, Net, Raw>;
template <typename App, typename Impl, typename MTList, typename Net = TCP,
  typename RxAlloc = typename Net::template RxBufAlloc<>,
  typename TxAlloc = typename Net::template TxBufAlloc<>>
using RawSrvLink = SrvLink<App, Impl, MTList, Net, RxAlloc, TxAlloc, Raw>;
} // Zfix

#endif /* ZfixServer_HH */

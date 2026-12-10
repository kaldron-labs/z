//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Thin CRTP FIX initiator over shared session owners

#ifndef ZfixClient_HH
#define ZfixClient_HH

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
class CliLink : public Net::template CliLink<App, Impl, RxAlloc, TxAlloc>,
    public Engine<Impl, NativeRx>, public LinkHooks<Impl, Net> {
  ZuAssert((ZuIs_<typename TxAlloc::Buf, ZiIOBuf>{}));
  using NetBase = Net::template CliLink<App, Impl, RxAlloc, TxAlloc>;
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

  CliLink(App *app, Config config, uint64_t epoch = 1) :
    CliLink{app, ZuMv(config), app->fixLinkLimits(), epoch} { }

  CliLink(App *app, Config config, LinkLimits limits, uint64_t epoch = 1) :
    NetBase{app}, EngineBase{Hooks::role(ZuMv(config), true), limits, epoch} {
    if constexpr (!Net::Encrypted) NetBase::rxCap_(Hooks::fixRxCap(limits));
  }

  CliLink(App *app, ZuID id, Config config, uint64_t epoch = 1) :
    CliLink{app, ZuMv(id), ZuMv(config), app->fixLinkLimits(), epoch} { }

  CliLink(App *app, ZuID id, Config config,
      LinkLimits limits, uint64_t epoch = 1) :
    NetBase{app, ZuMv(id)},
    EngineBase{Hooks::role(ZuMv(config), true), limits, epoch} {
    if constexpr (!Net::Encrypted) NetBase::rxCap_(Hooks::fixRxCap(limits));
  }

  using EngineBase::connectAllowed_;

  void connectRetired_() { this->transportDown_0(false); }

  bool connectSocket_(bool replacing) {
    if (!NetBase::connectSocket_(replacing)) return false;
    return this->transportBind(replacing);
  }

  void connected(typename Net::Connected) { this->transportUp_0(); }

  void disconnected(bool peer) {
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
class Client : public Net::template Client<App>, public EndpointHub<App> {
public:
  explicit Client(HubLimits limits = {}) : EndpointHub<App>{limits} { }

  using Params = typename Net::ClientParams;
  bool init(Params params) {
    auto mx = params.multiplex();
    if (!Net::template Client<App>::init(ZuMv(params))) return false;
    if (this->registerAllocators(mx)) return true;
    Net::template Client<App>::final();
    return false;
  }
  using MessageCatalog = MTList;
  template <typename Impl> using LinkBase = CliLink<App, Impl, MTList, Net,
    typename Net::template RxBufAlloc<>, typename Net::template TxBufAlloc<>, Engine>;
};

template <typename App, typename MTList, typename Net = TCP>
using RawClient = Client<App, MTList, Net, Raw>;
template <typename App, typename Impl, typename MTList, typename Net = TCP,
  typename RxAlloc = typename Net::template RxBufAlloc<>,
  typename TxAlloc = typename Net::template TxBufAlloc<>>
using RawCliLink = CliLink<App, Impl, MTList, Net, RxAlloc, TxAlloc, Raw>;
} // Zfix

#endif /* ZfixClient_HH */

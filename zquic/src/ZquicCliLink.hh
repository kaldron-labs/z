//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z QUIC client connection ownership and peer cache

#ifndef ZquicCliLink_HH
#define ZquicCliLink_HH

#ifndef Zquic_HH
#error "include zof/Zquic.hh before this header"
#endif

namespace Zquic {

template <typename App, typename Cxn_>
class CliLink :
  public ZmHeap<CliLink<App, Cxn_>>,
  public Zquic_::ClientLinks::Node {
friend inline ZuStringT<"Zquic.Client.Link"> ZmHeapID(CliLink *);
template <typename, typename, typename> friend class CliCxn;

public:
  using Cxn = Cxn_;
  using CxnRef = ZmRef<Cxn>;

  explicit CliLink(App *app) : m_app{app} {
    this->abort = [](Zquic_::ClientLinkNode *node) {
      auto link = static_cast<CliLink *>(node);
      link->cancel_();
      if (link->m_cxn) link->m_cxn->abort_();
    };
  }
  ~CliLink() { ZmAssert(!m_cxn); }

  App *app() const { return m_app; }
  Cxn *cxn() const {
    ZmAssert(m_app->rxInvoked());
    return m_cxn.ptr();
  }
  const Host &server() const {
    ZmAssert(m_app->rxInvoked());
    return m_server;
  }
  const ZiIP &peerIP() const {
    ZmAssert(m_app->rxInvoked());
    return m_peer;
  }
  uint16_t port() const {
    ZmAssert(m_app->rxInvoked());
    return m_port;
  }
  bool cachedNewToken() const {
    ZmAssert(m_app->rxInvoked());
    return bool(m_token);
  }

  void connect(Host server, uint16_t port, ZiIP remote = {}) {
    auto link = ZmRef(this);
    m_app->rxInvoke([
      link = ZuMv(link), server = ZuMv(server), port, remote
    ]() mutable {
      link->connect_(ZuMv(server), port, remote);
    });
  }

  void connect_(Host server, uint16_t port, ZiIP remote = {}) {
    connect_(ZuMv(server), port, remote, [app = m_app]() -> CxnRef {
      return new Cxn{app};
    });
  }

  // Construct on Rx after any earlier connection has retired. The factory can
  // supply application context specific to this attempt.
  template <typename Factory>
  void connect_(Host server, uint16_t port, ZiIP remote, Factory factory) {
    ZmAssert(m_app->rxInvoked());
    if (!canConnect_()) {
      connectFailed_(true);
      return;
    }
    m_pending = StartFn{[
      this, request = ++m_request, server = ZuMv(server), port, remote,
      factory = ZuMv(factory)
    ]() mutable {
      if (!canConnect_()) {
	connectFailed_(true);
	return;
      }
      auto cxn = factory();
      if (request != m_request) return;
      if (!canConnect_()) {
	connectFailed_(true);
	return;
      }
      if (!cxn) {
	connectFailed_(false);
	return;
      }
      ZiIP peer = remote ? remote : ZiIP{server};
      if (m_server != server || m_port != port || m_peer != peer)
	m_token = {};
      m_server = ZuMv(server);
      m_port = port;
      m_peer = peer;
      m_cxn = cxn;
      static_cast<Client<App> *>(m_app)->ownLink_(ZmRef{this});
      cxn->start_(this, m_server, m_port, m_peer, m_token);
    }};
    if (m_cxn)
      m_cxn->retire_();
    else
      start_();
  }

  void disconnect() { disconnect(Zquic_::CliCloseFn{}); }

  template <typename Done>
  void disconnect(Done done) {
    auto link = ZmRef(this);
    m_app->rxInvoke([link = ZuMv(link), done = ZuMv(done)]() mutable {
      link->cancel_();
      if (auto cxn = link->m_cxn)
	cxn->disconnect_(ZuMv(done));
      else
	link->m_app->txRun([done = ZuMv(done)]() mutable { done(); });
    });
  }

private:
  // No Cxn exists for these failures. Deliver the optional application hook on Rx.
  void connectFailed_(bool transient) {
    if constexpr (requires { m_app->connectFailed(this, transient); })
      m_app->connectFailed(this, transient);
  }

  bool canConnect_() const {
    auto client = static_cast<const Client<App> *>(m_app);
    return !client->m_stopping && !client->stopping();
  }

  void cancel_() {
    ++m_request;
    m_pending = {};
  }

  void start_() {
    if (auto fn = ZuMv(m_pending)) fn();
  }

  void retired_(Cxn *cxn) {
    ZmAssert(m_app->rxInvoked());
    if (m_cxn.ptr() == cxn) {
      auto owner = static_cast<Client<App> *>(m_app)->retireLink_(this);
      m_cxn = nullptr;
      start_();
    }
  }

  void saveNewToken_(ZuBSpan token) {
    ZmAssert(m_app->rxInvoked());
    m_token = token;
  }

  using StartFn = ZmFn<void(), ZmFnHeapID<"Zquic.Client.StartFn">>;

  App *const	m_app;
  // Protocol Rx owns the attempt and peer cache.
  CxnRef	m_cxn;
  StartFn	m_pending;
  Host		m_server;
  TokenBytes	m_token;
  ZiIP		m_peer;
  uint64_t	m_request = 0;
  uint16_t	m_port = 0;
};

} // namespace Zquic

#endif

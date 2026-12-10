//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// TLS connection integration

#ifndef Ztls_HH
#define Ztls_HH

#ifndef ZtlsLib_HH
#include <zof/ZtlsLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmEngine.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmPLock.hh>
#include <zof/ZmRBTree.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtcHub.hh>

#include <zof/ZiAssert.hh>
#include <zof/ZiEventLoop.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZiResolver.hh>
#include <zof/ZiRx.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZiTx.hh>
#include <zof/ZiTxStream.hh>

#include <zof/ZtlsCredentials.hh>
#include <zof/ZtlsCxn.hh>
#include <zof/ZtlsEngineOpenSSL.hh>
#include <zof/ZtlsError.hh>
#include <zof/ZtlsRandom.hh>

#if ZtlsFusion
#include <zof/ZtlsFusion.hh>

#endif

#include <stdlib.h>
#include <string.h>

#include <zof/ZtlsPK.hh>

#ifndef _WIN32
#include <fcntl.h>

#endif

namespace Ztls_ {

// Plaintext buffers hold one complete TLS application record.
enum {
  TxRecordCapacity = 16 << 10,
  // Includes TLS 1.3 inner type/padding within the TLS record bound.
  RxRecordCapacity = Ztls_RxRecordCapacity,
  // Local packet payload geometry; independent of the peer/outbound MPS.
  RxPacketCapacity = 1460
};

using RxQueue = ZiRxQueue;
using TxQueue = Zi::IOQueue;
using RxStream = ZiRxStream<RxQueue>;

template <
  unsigned Size = Ztls_::RxRecordCapacity, unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = ZiIOBuf_HeapID{}()>
using RxBufAlloc = Zi::IOBufBuiltinAllocator<
  Zi::IOBufType::RxTLS, RxQueue::Node, Size, ZiIOBuf_Align, ZuStringT<HeapID>, MaxSize>;

template <
  unsigned Size = TxRecordCapacity, unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = ZiIOBuf_HeapID{}()>
using TxBufAlloc = Zi::IOBufBuiltinAllocator<
  Zi::IOBufType::TxTLS, ZiIOBuf, Size, ZiIOBuf_Align, ZuStringT<HeapID>, MaxSize>;

} // namespace Ztls_

namespace Ztls {

ZuDerive(
  CertSpansScratch, (ZtArray<ZuBSpan, ZtArrayHeapID<"Ztls.CertSpans", ZtArraySharded<true>>>));

namespace LinkState {
  using namespace Ztc::LinkState;
}

struct Connected {
  ZuCSpan	alpn;
  int		version = 0;
};

// heap-allocated vocabulary types

ZuDerive(LogMsg, ZtString<ZtStringHeapID<"Ztls.Log">>);
ZuDerive(Host, ZtString<ZtStringHeapID<"Ztls.Host">>);
ZuDerive(Ticket, (ZtArray<uint8_t, ZtArrayHeapID<"Ztls.Ticket">>));
ZuDerive(ALPNData, (ZtArray<uint8_t, ZtArrayHeapID<"Ztls.ALPNData">>));
ZuDerive(ALPN, (ZtArray<Ztls_::Bytes, ZtArrayHeapID<"Ztls.ALPN">>));
using ErrorFn = ZmFn<void(ZeException), ZmFnHeapID<"Ztls.ErrorFn">>;
ZuDerive(ParamString, ZtString<ZtStringHeapID<"Ztls.Param">>);
ZuDerive(ParamStrings, (ZtArray<ParamString, ZtArrayHeapID<"Ztls.ParamStrings">>));
ZuDerive(Cert, (ZtArray<uint8_t, ZtArrayHeapID<"Ztls.Cert">>));
ZuDerive(Certs, (ZtArray<Cert, ZtArrayHeapID<"Ztls.Certs">>));

inline ErrorFn defaultErrorFn()
{
  return ErrorFn{[](ZeException e) { ZiLogEvent(ZuMv(e)); }};
}

namespace Alloc_ {
  template <
    Zi::IOBufType::T Type, typename Buf, unsigned Size, unsigned Align, typename HeapID,
    unsigned VHMaxSize, auto Grow>
  Zi::IOBufAllocator *txPktAllocator(
    ZiMultiplex *mx,
    Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow> *)
  {
    ZuAssert(Type == Zi::IOBufType::TxTCP);
    using Builtin = Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>;
    using Pool = Zi::IOBufPoolAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>;
    if (auto allocator = mx->template findAllocator<Builtin>()) return allocator;
    if (auto allocator = mx->template findAllocator<Pool>()) return allocator;
    return mx->template allocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>();
  }
}

// Register a buffer allocation policy.
template <typename Policy> Zi::IOBufAllocator *allocator(ZiMultiplex *mx)
{
  return [mx]<
    Zi::IOBufType::T Type, typename Buf, unsigned Size, unsigned Align, typename HeapID,
    unsigned VHMaxSize, auto Grow>(
    Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow> *)
  {
    return mx->allocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>();
  }(static_cast<Policy *>(nullptr));
}

template <
  typename Plain,
  typename Packet = Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxTCP, TxPacket>>
Zi::IOBufAllocator *rxAllocator(ZiMultiplex *mx)
{
  if (!Alloc_::txPktAllocator(mx, static_cast<Packet *>(nullptr))) return nullptr;
  return allocator<Plain>(mx);
}

struct HubParams {
  HubParams(ZiMultiplex *mx = nullptr, ZuCSpan rxThread = {}, ZuCSpan txThread = {})
  :
    m_mx{mx}, m_rxThread{rxThread}, m_txThread{txThread}, m_errorFn{defaultErrorFn()}
  { }

  HubParams &&rxAllocator(Zi::IOBufAllocator *v)
  {
    m_rxAllocator = v;
    return ZuMv(*this);
  }
  HubParams &&rxPktAllocator(Zi::IOBufAllocator *v)
  {
    m_rxPktAllocator = v;
    return ZuMv(*this);
  }

  HubParams &&caPath(ZuCSpan v)
  {
    m_caPath = v;
    return ZuMv(*this);
  }
  HubParams &&certPath(ZuCSpan v)
  {
    m_certPath = v;
    return ZuMv(*this);
  }
  HubParams &&keyPath(ZuCSpan v)
  {
    m_keyPath = v;
    return ZuMv(*this);
  }
  HubParams &&asyncThread(ZuCSpan v)
  {
    m_asyncThread = v;
    return ZuMv(*this);
  }
  HubParams &&alpn(ZuSpan<ZuCSpan> v)
  {
    m_alpn = {};
    m_alpn.ensure(v.length());
    for (auto &s : v) m_alpn.push(ParamString{s});
    return ZuMv(*this);
  }
  HubParams &&errorFn(ErrorFn v)
  {
    m_errorFn = ZuMv(v);
    return ZuMv(*this);
  }

  ZiMultiplex *multiplex() const { return m_mx; }
  ZiMultiplex *mx() const { return m_mx; }
  Zi::IOBufAllocator *rxAllocator() const { return m_rxAllocator; }
  Zi::IOBufAllocator *rxPktAllocator() const { return m_rxPktAllocator; }
  ZuCSpan rxThread() const { return m_rxThread; }
  ZuCSpan txThread() const { return m_txThread; }
  const ParamStrings &alpn() const { return m_alpn; }
  ZuCSpan caPath() const { return m_caPath; }
  ZuCSpan certPath() const { return m_certPath; }
  ZuCSpan keyPath() const { return m_keyPath; }
  ZuCSpan asyncThread() const { return m_asyncThread; }
  const ErrorFn &errorFn() const { return m_errorFn; }
  ErrorFn &errorFn() { return m_errorFn; }
private:
  using Allocator = Zi::IOBufAllocator;
  ZiMultiplex	*m_mx = nullptr;
  Allocator	*m_rxAllocator = nullptr;
  Allocator	*m_rxPktAllocator = nullptr;
  ParamString	m_rxThread;
  ParamString	m_txThread;
  ParamStrings	m_alpn;
  ParamString	m_caPath;
  ParamString	m_certPath;
  ParamString	m_keyPath;
  ParamString	m_asyncThread;
  ErrorFn	m_errorFn;
};

class ClientParams : public HubParams {
public:
  using HubParams::HubParams;

  HubParams &hub() { return *this; }
  const HubParams &hub() const { return *this; }
  template <typename L> ClientParams &&hub(L &&l)
  {
    ZuFwd<L>(l)(static_cast<HubParams &>(*this));
    return ZuMv(*this);
  }

  ClientParams &&key(ZmRef<PK::AnyPK> v)
  {
    m_key = ZuMv(v);
    return ZuMv(*this);
  }
  ClientParams &&certs(Certs v)
  {
    m_certs = ZuMv(v);
    return ZuMv(*this);
  }
  ClientParams &&caCerts(Certs v)
  {
    m_caCerts = ZuMv(v);
    return ZuMv(*this);
  }

  const ZmRef<PK::AnyPK> &key() const & { return m_key; }
  ZmRef<PK::AnyPK> key() && { return ZuMv(m_key); }
  const Certs &certs() const { return m_certs; }
  const Certs &caCerts() const { return m_caCerts; }
private:
  ZmRef<PK::AnyPK>	m_key;
  Certs			m_certs;
  Certs			m_caCerts;
};

struct ServerParams : public HubParams {
  using HubParams::HubParams;
  using HubParams::caPath;
  using HubParams::certPath;
  using HubParams::keyPath;
  using HubParams::asyncThread;
  using HubParams::alpn;
  using HubParams::errorFn;

  ServerParams &&caPath(ZuCSpan v)
  {
    HubParams::caPath(v);
    return ZuMv(*this);
  }
  ServerParams &&certPath(ZuCSpan v)
  {
    HubParams::certPath(v);
    return ZuMv(*this);
  }
  ServerParams &&keyPath(ZuCSpan v)
  {
    HubParams::keyPath(v);
    return ZuMv(*this);
  }
  ServerParams &&asyncThread(ZuCSpan v)
  {
    HubParams::asyncThread(v);
    return ZuMv(*this);
  }
  ServerParams &&alpn(ZuSpan<ZuCSpan> v)
  {
    HubParams::alpn(v);
    return ZuMv(*this);
  }
  ServerParams &&errorFn(ErrorFn v)
  {
    HubParams::errorFn(ZuMv(v));
    return ZuMv(*this);
  }
  ServerParams &&mTLS(bool v)
  {
    m_mTLS = v;
    return ZuMv(*this);
  }
  ServerParams &&cacheTimeout(int v)
  {
    m_cacheTimeout = v;
    return ZuMv(*this);
  }
  ServerParams &&pendingAccepts(unsigned v)
  {
    m_pendingAccepts = v;
    return ZuMv(*this);
  }
  ServerParams &&pendingTimeout(unsigned seconds)
  {
    m_pendingTimeout = seconds;
    return ZuMv(*this);
  }

  bool mTLS() const { return m_mTLS; }
  int cacheTimeout() const { return m_cacheTimeout; }
  unsigned pendingAccepts() const { return m_pendingAccepts; }
  unsigned pendingTimeout() const { return m_pendingTimeout; }
private:
  unsigned	m_pendingAccepts = 128;
  unsigned	m_pendingTimeout = 5;
  int		m_cacheTimeout = -1;
  bool		m_mTLS = false;
};

struct TlsInfo {
  int		tlsver = 0;
  uint16_t	protocolVersion = 0;
  uint16_t	cipherID = 0;
  const char	*alpn = nullptr;
  bool		psk = false;
};

// The TLS handshake and record receive state is Rx-owned.  Established
// record transmission uses the connection's Tx-owned members.

// API functions: listen, connect, disconnect/disconnect_, txStream/txStream_ (Tx)
// API callbacks: accepted, connected, disconnected, process (Rx)

// Function Category | I/O Threads |        TLS threads         | App threads
// ------------------|-------------|----------------------------|------------
// Server            | accepted()  | connected() disconnected() | listen()
// Client            |             | connect_() connectFailed() | connect()
// Disconnect        |             | disconnect_()              | disconnect()
// Transmission (Tx) |             | txStream_(allocator)       | txStream(allocator)
// Reception    (Rx) |             | process()                  |

// ZiIOBuf buffers transport data between threads (--> arrows below)

// I/O Threads |                   TLS threads                   | App threads
// ------------|-------------------------------------------------|------------
//     I/O Rx --> Rx input  -> Decryption -> Rx output -> App Rx |
// ------------|-------------------------------------------------|
//     I/O Tx <-- Tx output <- Encryption <- Tx input           <-- App Tx
// ------------|-------------------------------------------------|------------

using RxStream = Ztls_::RxStream;
template <typename App> class Client;
template <typename App> class Server;

template <typename App, typename Link_>
class LinkCxn :
  public ZmHeap<LinkCxn<App, Link_>>, public ZiConnection, public Ztls::Cxn,
  private ZiRx<LinkCxn<App, Link_>, Ztls_::RxRecordCapacity>,
  private ZiTx<LinkCxn<App, Link_>> {
  struct SignatureWatch : public ZmHeap<SignatureWatch>, public ZmPolymorph {
  friend inline ZuStringT<"Ztls.AsyncWatch"> ZmHeapID(SignatureWatch *);
    ZmRef<LinkCxn>		cxn;
    Zi::Handle		handle{};
    unsigned		readCount = 0;
    bool		retired = false;
    bool		armed = false;

    explicit SignatureWatch(LinkCxn *cxn_)
    :
      cxn{cxn_}
    { }
    void ready(Zi::Handle handle_) { cxn->asyncHandshake_1(ZmRef(this), handle_); }
  };

  using SignatureWatchRef = ZmRef<SignatureWatch>;
  using Rx = ZiRx<LinkCxn, Ztls_::RxRecordCapacity>;
  using Tx = ZiTx<LinkCxn>;
template <typename, typename, typename> friend class Link;
friend Rx;
friend Tx;
friend inline ZuStringT<"Ztls.Cxn"> ZmHeapID(LinkCxn *);
public:
  using Link = Link_;
  using BindFn = ZmFn<void(bool), ZmFnHeapID<"Ztls.Bind">>;
  friend Client<App>;
  friend Server<App>;

  LinkCxn(
    App *app, const ZiCxnInfo &ci, Link *link = nullptr, uint64_t connectAttempt = 0)
  :
    ZiConnection(app->mx(), ci), m_app{app}, m_initial{link},
    m_maxQueueLen{app->txQueueLimit()}, m_connectAttempt{connectAttempt}
  { }
  LinkCxn(App *app, const ZiCxnInfo &ci, Host server, uint64_t dialID)
  :
    ZiConnection(app->mx(), ci), m_app{app}, m_server{ZuMv(server)}, m_dialID{dialID},
    m_maxQueueLen{app->txQueueLimit()}
  { }
  ~LinkCxn() override
  {
    if (!m_setupPending || (!m_initial && !m_dialID && !m_connectAttempt)) return;
    m_app->rxRun([
      app = m_app, initial = ZuMv(m_initial), id = m_dialID, attempt = m_connectAttempt
    ] {
      if (attempt) app->endDial_();
      if (id) app->dialFailed_(id, true);
      if (initial && initial->app() == app && initial->connectAttempt_(attempt)) {
	initial->bindingRejected_(nullptr);
	if (!initial->cxn()) app->retireLink_(initial.ptr());
      }
    });
  }

  void connected(ZiRxContext &io) override
  {
    io.complete();
    m_setupPending = false;
    m_app->rxInvoke([self = ZmRef(this), initial = ZuMv(m_initial)]() mutable {
      self->start_(ZuMv(initial));
    });
  }
  void disconnected(bool peer) override
  {
    m_app->rxRun([self = ZmRef(this), peer] { self->stopping_(peer); });
  }

  bool bind_(Link *target, BindFn done = {});
  void disconnect_(bool notify = true);
  bool send(ZmRef<ZiIOBuf> buf);
  void disconnect()
  {
    m_app->rxInvoke([self = ZmRef(this)] { self->disconnect_(); });
  }

  void handshakeTicket(const Ticket &ticket)
  {
    m_ticket = ticket;
    if (m_ticket.length())
      handshakeProps.client.sessionTicket = Ztls_::wireBytes(m_ticket.data(), m_ticket.length());
    handshakeProps.client.maxEarlyDataSize = &m_maxEarlyData;
  }
  size_t maxEarlyData() const { return m_maxEarlyData; }
  bool ready() const { return m_handshook; }
  uint64_t bindingGeneration_() const { return m_bindGen; }
  bool peerClosed() const { return m_peerClosed; }

  void recvChunk() { Rx::template recv<&LinkCxn::input_>(this, 0); }
  RxStream &rxStream() { return m_rxStream; }
  unsigned rxChunkCount() const { return m_rxQueued.load_(); }
  void receivePlain(ZmRef<ZiRxBuf> buf)
  {
    if (buf->length) m_rxStream.push(ZuMv(buf));
    m_rxQueued.store_(m_rxStream.count_());
  }
  bool drainRx_()
  {
    ZiAssert(
      m_app->rxInvoked(), "Ztls", (), "TLS plaintext drain outside Rx thread", return false);
    if (m_draining) return true;
    m_draining = true;
    bool ok = true;
    while (m_rxStream && !m_binding && m_receiving) {
      auto link = ZmRef(m_link);
      if (link && (link->disconnecting() || !m_readyNotified)) break;
      if (!link && (!m_pendingReady || !m_app->running())) break;
      uint64_t beforeCall = m_rxStream.length();
      int n = link ? link->process(m_rxStream) : m_app->processPending(this, m_rxStream);
      if (link && m_rxStream.length() < beforeCall)
	link->m_rxTraffic.add(beforeCall - m_rxStream.length());
      if (n < 0) {
	disconnect_(true);
	ok = false;
	break;
      }
      if (!n || link.ptr() != m_link) break;
    }
    m_draining = false;
    m_rxQueued.store_(m_rxStream.count_());
    return ok;
  }

  void sendPacket(ZmRef<ZiIOBuf> buf, Link *origin, uint64_t gen)
  {
    buf->owner = this;
    mx()->txInvoke([self = ZmRef(this), buf = ZuMv(buf), origin = ZmRef(origin), gen]() mutable {
      auto &io = self->txContext();
      auto count = self->Tx::txQueue.count_();
      bool full = count >= self->maxQueueLen();
      if (ZuUnlikely(!self->up() || io.state || full)) {
	if (full && origin) {
	  auto &overflows = origin->m_txFull;
	  overflows.store_(overflows.load_() + 1);
	}
	self->packetDone_(ZuMv(buf), false, ZuMv(origin), gen);
	if (full) self->close();
	return;
      }
      self->addPacketOrigin_(ZuMv(origin), gen);
      self->ZiConnection::send_(ZiTxFn::mvFn(ZuMv(buf), [](ZmRef<ZiIOBuf> buf, ZiTxContext &io) {
	return static_cast<LinkCxn *>(io.cxn)->Tx::send_(ZuMv(buf), io);
      }));
    });
  }
  void clearPackets_()
  {
    txFailed();
    Tx::resetTxQueue();
    m_txQueued.store_(0);
  }
  unsigned txPacketCount() const { return m_txQueued.load_(); }
private:
  void start_(ZmRef<Link> initial);
  void stopping_(bool peer);
  void completeBind_(
    ZmRef<Link> target, ZmRef<Link> source, bool accepted, BindFn done);
  bool finish_(uint64_t gen, Link *origin);
  void updateKey_1(bool request);
  void scheduleTxInstall_();
  void notifyReady_();

  struct PacketTarget : RecordPublisher {
    LinkCxn		*cxn;
    Link			*origin;
    const ZiIOBuf	*plaintext;
    uint64_t		gen;

    PacketTarget(
      LinkCxn *cxn_, Link *origin_ = nullptr, uint64_t gen_ = 0,
      const ZiIOBuf *plaintext_ = nullptr)
    :
      cxn{cxn_}, origin{origin_}, plaintext{plaintext_}, gen{gen_}
    { }

    int publish(ZmRef<ZiIOBuf> buf) override
    {
      if (buf->length) cxn->sendPacket(ZuMv(buf), origin, gen);
      return 0;
    }
    void ready(ZmRef<ZiIOBuf> last) override
    {
      if (plaintext && origin) origin->packetized_(plaintext, ZuMv(last));
    }
  };

  RecordSink packetSink(PacketTarget &target)
  { return RecordSink{m_app->txPktAllocator(), this, info().mps, target}; }

  void saveTicket_(Ztls_::Bytes input)
  {
    auto link = m_link;
    auto host = Ztls_::serverName(this);
    if (link && host && link->server() == ZuCSpan{host} &&
	link->port() == info().remote.port())
      link->saveTicket(input);
  }
  int onClientHello_(Ztls_::CliHelloParams *params)
  {
    if (auto link = m_link) return link->onClientHello(this, params);
    if (params->serverName.data() && params->serverName.length())
      Ztls_::serverName(this, ZuCSpan{params->serverName});
    return m_app->selectALPN(this, params->negotiatedProtocols);
  }

  void input_(ZiConnection *, ZmRef<ZiIOBuf> buf, unsigned)
  {
    m_app->rxRun([cxn = ZmRef(this), buf = ZuMv(buf)]() mutable {
      if (!cxn->m_receiving) return;
      cxn->rxPaused = true;
      cxn->rxInput = ZuMv(buf);
      cxn->processRx_();
    });
  }

  bool processRx_(SignatureWatch *resuming = nullptr)
  {
    ZiAssert(m_app->rxInvoked(), "Ztls", (), "TLS input outside Rx thread", return false);
    if (!m_receiving) return false;
    if (asyncPending()) return true;
    PacketTarget output{this, m_link, m_bindGen};
    auto reservation = packetSink(output);
    unsigned	 records = 0;
    do {
      size_t consumed = this->rxInput ? this->rxInput->length : 0;
      cryptoClearError();
      int n = Ztls_::rxStream(
	this, &reservation, this->rxInput ? this->rxInput->data() : nullptr, &consumed,
	&this->handshakeProps);
      if (this->rxInput) {
	this->rxInput->advance(unsigned(consumed));
	if (!this->rxInput->length) this->rxInput = nullptr;
      }
      if (n != 0 && n != Ztls_ErrorInProgress && n != Ztls_ErrorAsyncOperation) {
	this->plaintext.clear();
	this->rxInput = nullptr;
	if (Ztls_ErrorGetClass(n) == Ztls_ErrorClassPeerAlert &&
	  Ztls_ErrorToAlert(n) == Ztls_AlertCloseNotify) {
	  m_peerClosed = true;
	  disconnect_(true);
	} else {
	  m_handshakeFailed = !m_handshook;
	  m_app->error_(ZeEXCEPT(Error, "Ztls", Ztls::Error("Ztls_::rxStream()", n)));
	  disconnect_(false);
	}
	return false;
      }
      if (n == Ztls_ErrorAsyncOperation) return asyncHandshake_0(resuming);
      if (Ztls_::handshakeComplete(this) && !m_handshook && !m_txPending)
	if (!finishHandshake_0()) return false;
      if (auto buf = this->plaintext.take()) {
	if (buf->length) {
	  if (m_pending && m_rxStream.length() + buf->length > m_app->pendingRxCap()) {
	    disconnect_(false);
	    return false;
	  }
	  if (m_link) m_link->received_(buf->length);
	  this->receivePlain(ZuMv(buf));
	}
      }
      while (Ztls_::takeKeyUpdateReq(this))
	m_app->txRun([self = ZmRef(this)] { self->updateKey_1(false); });
      if (m_handshook && !drainRx_()) return false;
      if (!m_receiving)
	return false;
      if (!this->rxInput) break;
      if (++records == 32) {
	m_app->rxRun([cxn = ZmRef(this)] { cxn->processRx_(); });
	return true;
      }
    } while (true);
    if (this->rxPaused) {
      this->rxPaused = false;
      recvChunk();
    }
    return true;
  }

private:
  bool finishHandshake_0()
  {
    if (m_handshook || m_txPending) return true;
    ZmAssert(!asyncPending());
    auto cipher = Ztls_::cipher(this);
    if (ZuUnlikely(!cipher)) {
      m_app->error_(ZeEXCEPT(Error, "Ztls", "Ztls_::cipher() failed"));
      disconnect_(false);
      return false;
    }
    if (ZuUnlikely(!cipher->aead)) {
      m_app->error_(ZeEXCEPT(Error, "Ztls", "Ztls_::cipher()->aead is null"));
      disconnect_(false);
      return false;
    }
    unsigned recOverhead = Ztls_::recordOverhead(this);
    // Tx buffers are pre-sized; negotiated overhead must fit the budget.
    if (ZuUnlikely(recOverhead > TxMaxOverhead)) {
      m_app->error_(ZeEXCEPT(Error, "Ztls", "TLS record overhead exceeds worst-case limit"));
      disconnect_(false);
      return false;
    }
    cryptoClearError();
    int n = Ztls_::handoffTx(this);
    // A server can finish producing its handshake flight before it has
    // consumed the client's Finished.  Its outbound application keys exist,
    // but Tx handoff becomes valid only after that record is received.
    if (n == Ztls_ErrorNotAvailable && isServer && !m_txDeferred) {
      m_txDeferred = true;
      return true;
    }
    if (ZuUnlikely(n)) {
      m_app->error_(ZeEXCEPT(Error, "Ztls", Ztls::Error("Ztls_::handoffTx()", n)));
      disconnect_(false);
      return false;
    }
    m_txDeferred = false;
    m_txPending = true;
    scheduleTxInstall_();
    return true;
  }

  bool asyncPending() const { return m_asyncJob != nullptr; }

  bool startRx_(bool server)
  {
    this->initialize(m_app->ctx(), server, this);
    this->plaintext.reset(m_app->rxAllocator(), this);
    m_receiving = !Ztls_::rxStreamCheck(this);
    return m_receiving;
  }
  bool stopRx_()
  {
    m_receiving = false;
    return asyncRetireTLS();
  }
  void txInstalled_(bool installed)
  {
    m_txPending = m_txDeferred = false;
    m_handshook = installed;
  }

  void clearAsync() { m_asyncJob = nullptr; }

  bool asyncHandshake_0(SignatureWatch *resuming)
  {
#ifdef _WIN32
    m_app->error_(ZeEXCEPT(Fatal, "Ztls", "TLS async signing is unsupported on Windows"));
    return false;
#else
    ZmAssert(!m_asyncJob);
    SignatureWatchRef async = resuming;
    if (!async) {
      async = new SignatureWatch{this};
      m_app->asyncSignatureStarted();
    }
    m_asyncJob = async.ptr();
    armSignature(async);
    return true;
#endif
  }

  void armSignature(SignatureWatchRef async)
  {
    async->armed = true;
#ifndef _WIN32
    async->handle = async->cxn->signatureFd;
#endif
    async->readCount = 0;
    m_app->asyncAddHandle(
      async->handle, ZiEvent::HandleReadFn{async, ZmFnPtr<&SignatureWatch::ready>{}});
  }

  void asyncHandshake_1(SignatureWatchRef async, Zi::Handle handle_)
  {
    if (ZuUnlikely(handle_ != async->handle)) return;
    if (++async->readCount != 2) return;
    m_app->asyncDelHandle(handle_);
    // Return from the readiness callback before Rx can retire its last watch.
    m_app->asyncRun([async = ZuMv(async)]() mutable
    {
      auto app = async->cxn->m_app;
      app->rxRun([async = ZuMv(async)]() mutable
      {
	auto app = async->cxn->m_app;
	bool finished = async->cxn->asyncHandshake_2(async);
	async = nullptr;
	if (finished) app->asyncSignatureFinished();
      });
    });
  }

  bool asyncHandshake_2(SignatureWatch *async)
  {
    async->armed = false;
    if (m_asyncJob == async) {
      clearAsync();
      processRx_(async);
    } else if (async->retired) {
      if (!async->cxn->retireSignature()) {
	armSignature(ZmRef(async));
	return false;
      }
      async->cxn->retireRx();
    }
    return !async->armed;
  }

  bool asyncRetireTLS()
  {
    if (!asyncPending()) return false;
    m_asyncJob->retired = true;
    clearAsync();
    return true;
  }
  void addPacketOrigin_(ZmRef<Link> origin, uint64_t gen)
  {
    auto tail = m_packetOrigins.tailPtr();
    if (tail && tail->data().link == origin && tail->data().gen == gen) ++tail->data().count;
    else m_packetOrigins.push(PacketOrigin{ZuMv(origin), gen, 1});
  }
  void packetDone_(ZmRef<ZiIOBuf> buf, bool ok, ZmRef<Link> origin, uint64_t gen)
  {
    if (!origin) return;
    if (ok) {
      auto &out = origin->m_txOutCount;
      out.store_(out.load_() + 1);
    }
    origin->sent(ZuMv(buf), ok);
    if (!ok) m_app->rxRun([self = ZmRef(this), origin = ZuMv(origin), gen] {
      if (origin->cxn() == self.ptr() && self->m_bindGen == gen)
	origin->reportNativeError_();
    });
  }
  void txEnqueued(ZiIOBuf *) { m_txQueued.store_(Tx::txQueue.count_()); }
  void sent(ZmRef<ZiIOBuf> buf, bool ok)
  {
    m_txQueued.store_(Tx::txQueue.count_());
    auto head = m_packetOrigins.headPtr();
    ZmAssert(head);
    auto &data = head->data();
    auto origin = data.link;
    auto gen = data.gen;
    if (!--data.count) m_packetOrigins.shift();
    packetDone_(ZuMv(buf), ok, ZuMv(origin), gen);
  }
  void txRejected(ZmRef<ZiIOBuf> buf)
  {
    auto tail = m_packetOrigins.tailPtr();
    ZmAssert(tail);
    auto &data = tail->data();
    auto origin = data.link;
    auto gen = data.gen;
    if (!--data.count) m_packetOrigins.pop();
    packetDone_(ZuMv(buf), false, ZuMv(origin), gen);
  }
  void txFailed()
  {
    while (auto buf = Tx::txQueue.shift()) sent(ZuMv(buf), false);
  }
  unsigned maxQueueLen() const { return m_maxQueueLen; }

  // Multiplexer Rx setup.
  App *const	m_app;
  ZmRef<Link>	m_initial;
  Host		m_server;
  uint64_t	m_dialID = 0;
  unsigned	m_maxQueueLen;
  uint64_t	m_connectAttempt = 0;
  bool		m_setupPending = true;

  // Application Rx.
  enum { TxMaxOverhead = 325 };
  Link		*m_link = nullptr;
  Ticket	m_ticket;
  RxStream	m_rxStream;
  ZmAtomic<unsigned>	m_rxQueued{0};
  SignatureWatch	*m_asyncJob = nullptr;
  size_t	m_maxEarlyData = 0;
  bool		m_draining = false;
  bool		m_receiving = false;
  bool		m_handshook = false;
  bool		m_handshakeFailed = false;
  bool		m_txPending = false;
  bool		m_txDeferred = false;
  bool		m_peerClosed = false;
  bool		m_binding = false;
  bool		m_nativeClosed = false;
  bool		m_readyNotified = false;
  bool		m_everBound = false;
  bool		m_retiring = false;
  bool		m_pending = false;
  bool		m_pendingReady = false;
  ZmScheduler::Timer	m_pendingTimer;
  uint64_t	m_bindGen = 0;

  // Application Tx.
  bool		m_txReady = false;
  bool		m_txInstalled = false;
  ZmAtomic<unsigned>	m_txClosing = 0;
  uint64_t	m_txBindGen = 0;
  Link		*m_txOwner = nullptr;

  // Multiplexer Tx.
  ZmAtomic<unsigned>	m_txQueued{0};
  struct PacketOrigin {
    ZmRef<Link>	link;
    uint64_t	gen;
    unsigned	count;
  };
  ZmList<PacketOrigin, ZmListHeapID<"Ztls.PacketOrigins">> m_packetOrigins;
};

template <
  unsigned Size = Ztls_::RxRecordCapacity, unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = "Ztls.RxBuf">
using RxBufAlloc = Ztls_::RxBufAlloc<Size, MaxSize, HeapID>;

template <
  unsigned Size = Ztls_::TxRecordCapacity, unsigned MaxSize = ZiIOBuf_DefltVHMaxSize,
  ZuString HeapID = "Ztls.TxBuf">
using TxBufAlloc = Ztls_::TxBufAlloc<Size, MaxSize, HeapID>;

template <typename App, typename Impl, typename RxBufAlloc_>
class Link :
  public ZmPolymorph, public Ztc::Link {
  ZuAssert((ZuIs_<typename RxBufAlloc_::Buf, Ztls_::RxQueue::Node>{}));

  class TelQueue final : public Ztc::Queue {
  public:
    TelQueue(const Link *link, Ztc::QueueType::T type) : m_link{link}, m_type{type} { }

    TelKey telKey() const override
    {
      auto linkKey = m_link->telKey();
      return {linkKey.template p<0>(), linkKey.template p<1>(), m_type};
    }
    void telemetry(Ztc::QueueTelemetry &data) const override
    {
      if (m_type == Ztc::QueueType::Rx)
	m_link->rxQueueTelemetry(data);
      else
	m_link->txQueueTelemetry(data);
    }
  private:
    const Link			*m_link;
    const Ztc::QueueType::T	m_type;
  };
public:
  using RxBufAlloc = RxBufAlloc_;
  using RxAllocator = Zi::IOBufAllocator;
  using Cxn = LinkCxn<App, Impl>;
  using Stream = Impl;
  using StreamRef = Impl *;

friend Cxn;
private:
public:
  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }

  Link(App *app)
  :
    Link{app, ZuID{} << "tls:" << ZuBoxPtr(this).hex<false, ZuFmt::Alt<>>()}
  { }
  Link(App *app, ZuID id) : m_app{app}, m_id{ZuMv(id)}
  { app->linkAdded_(this); }
  ~Link()
  {
    ZmAssert(!m_txCxn);
    app()->linkDeleted_(this, state_());
  }

  App *app() const { return m_app; }
  static Zi::IOBufAllocator *rxAllocator(ZiMultiplex *mx)
  { return Ztls::rxAllocator<RxBufAlloc, typename App::TxPktAlloc>(mx); }
  RxAllocator *rxAllocator() const { return app()->rxAllocator(); }
  Cxn *cxn() const { return m_cxn; }
  uint64_t rxBindingGeneration() const {
    ZmAssert(app()->rxInvoked());
    return m_rxGen;
  }
  bool disconnecting() const { return m_disconnecting.load_(); }
  bool bindAllowed_(Cxn *, bool) const { return true; }
  void bindingRejected_(Cxn *) { }
  void bindingLost(Cxn *, bool peer, bool replacing)
  {
    if (!replacing) impl()->disconnected(peer);
  }
  void drainRx_()
  {
    if (auto cxn = m_cxn; cxn && cxn->ready()) cxn->drainRx_();
  }
  StreamRef stream() { return impl(); }
  TelKey telKey() const override {
    return {app()->telKey().template p<1>(), m_id, Ztc::LinkType::TLS};
  }
  void telemetry(Ztc::LinkTelemetry &data) const override
  {
    data.hubID = app()->telKey().template p<1>();
    data.id = m_id;
    m_rxTraffic.read(data.rxCalls, data.rxBytes);
    m_txTraffic.read(data.txCalls, data.txBytes);
    data.trafficMeasured = true;
    data.reconnects = 0;
    data.type = Ztc::LinkType::TLS;
    data.state = state_();
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn fn) const override
  {
    TelQueue rxQueue{this, Ztc::QueueType::Rx};
    fn(&rxQueue);
    TelQueue txQueue{this, Ztc::QueueType::Tx};
    fn(&txQueue);
    return 2;
  }
  void up() override { impl()->up_(); }
  void down() override { disconnect(); }
  TlsInfo tlsInfo() const
  {
    if (!m_cxn || !m_cxn->ready()) return {};
    auto tls = m_cxn.ptr();
    auto cipher = Ztls_::cipher(tls);
    auto version = Ztls_::protocolVersion(tls);
    return TlsInfo{.tlsver = tlsver(version),
      .protocolVersion = version,
      .cipherID = cipher ? cipher->id : uint16_t{0},
      .alpn = Ztls_::negotiatedProtocol(tls),
      .psk = bool(Ztls_::isPskHandshake(tls))};
  }
protected:
  Ztls::Cxn *tls() { return m_cxn; }
  Ztls_::HandshakeProps *handshakeProps() { return &m_cxn->handshakeProps; }
  void resetHandshakeProps()
  {
    if (m_cxn) m_cxn->handshakeProps = {};
  }
private:
  static constexpr unsigned TxRecordCapacity = Ztls_::TxRecordCapacity;
  static constexpr unsigned TxMaxPlaintext = TxRecordCapacity;

  struct Route {
    ZmRef<Cxn>	cxn;
    uint64_t	gen;
  };
  Route route() const
  {
    if (app()->txInvoked()) return {m_txCxn, m_tlsGen.load_()};
    ZmGuard guard{m_routeLock};
    return {m_txCxn, m_tlsGen.load_()};
  }

  void attach_(Cxn *cxn, uint64_t gen)
  {
    m_cxn = cxn;
    m_rxGen = gen;
    m_disconnecting = 0;
    stateChanged_();
  }
  void detach_(Cxn *cxn, bool failed = false)
  {
    if (m_cxn != cxn) return;
    m_cxn = nullptr;
    m_disconnecting = 0;
    state_(failed ? LinkState::Failed : LinkState::Down);
  }
  void lost_(Cxn *origin, bool peer, bool replacing = false)
  {
    if (!replacing && !m_cxn) impl()->connectClosed_();
    impl()->bindingLost(origin, peer, replacing);
    if (!replacing && !m_cxn && !m_binding) app()->retireLink_(impl());
  }
  void retireBinding_(Cxn *origin, bool peer, uint64_t gen)
  {
    lost_(origin, peer, m_rxGen != gen);
  }
  bool binding_() const { return m_binding; }
  void binding_(bool v) { m_binding = v; }

  uint64_t publish_(Cxn *cxn)
  {
    ZmGuard guard{m_routeLock};
    auto gen = m_tlsGen.load_() + 1;
    m_txCxn = cxn;
    m_tlsGen.store_(gen);
    return gen;
  }
  Cxn *txCxn_() const { return m_txCxn.ptr(); }
  void revoke_(Cxn *cxn) { if (m_txCxn == cxn) publish_(nullptr); }

  void closeStarted_()
  {
    m_disconnecting = 1;
    stateChanged_();
  }

  void ready_(Cxn *cxn)
  {
    if (m_cxn != cxn) return;
    if (!impl()->connectReady_()) {
      disconnect_(false);
      return;
    }
    auto alpn = Ztls_::negotiatedProtocol(cxn);
    impl()->connected(Connected{
      .alpn = alpn ? ZuCSpan{alpn, unsigned(strlen(alpn))} : ZuCSpan{},
      .version = tlsver(Ztls_::protocolVersion(cxn))});
  }
  void received_(unsigned length)
  {
    m_rxInCount.store_(m_rxInCount.load_() + 1);
    m_rxInBytes.store_(m_rxInBytes.load_() + length);
  }
protected:
  bool processRx_() { return m_cxn && m_cxn->processRx_(); }
private:
public:
  // Plaintext capacity is independent of packet and TLS framing geometry.
  static constexpr unsigned txMaxSize() { return TxRecordCapacity; }
  template <bool AppThread> unsigned txHeadRoom() const { return 0; }
  template <bool AppThread> unsigned txTailRoom() const { return 0; }
  template <bool AppThread>
  ZmRef<ZiIOBuf> txAllocBuf(Zi::IOBufAllocator *allocator, unsigned skip)
  {
    if (ZuUnlikely(skip > txMaxSize())) return nullptr;
    auto buf = allocator->allocBuf(impl(), TxRecordCapacity);
    if (ZuUnlikely(!buf || skip > buf->size)) return nullptr;
    buf->skip = skip;
    buf->length = 0;
    return buf;
  }
private:
  template <bool AppThread> class TxStream_ : public Zi::TxStream<TxStream_<AppThread>> {
    using Base = Zi::TxStream<TxStream_<AppThread>>;
  public:
    TxStream_(Link &link, Zi::IOBufAllocator *allocator)
    :
      Base(link.txMaxSize(), 0, 0), m_link{link.impl()}, m_allocator{allocator},
      m_route{link.route()}
    { }
    ~TxStream_()
    {
      if (!m_link) return;
      this->flush();
      if (this->failed() && !m_reported)
	m_link->txError(ZeEXCEPT(Error, "Ztls", "TLS plaintext stream failed"));
    }
    TxStream_(TxStream_ &&) = default;
    TxStream_ &operator=(TxStream_ &&) = default;

    ZmRef<ZiIOBuf> allocBuf_(unsigned skip)
    {
      return m_link->template txAllocBuf<AppThread>(m_allocator, skip);
    }

    bool sendBuf_(ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags)
    {
      bool finish = flags & Zi::SendFlags::Finish();
      bool ok;
      if constexpr (AppThread)
	ok = m_link->submitTLS_(ZuMv(buf), m_route, finish);
      else
	ok = m_link->send_(ZuMv(buf), m_route, finish);
      m_reported |= !ok;
      return ok;
    }
  private:
    ZmRef<Impl>		m_link;
    Zi::IOBufAllocator	*m_allocator;
    Route		m_route;
    bool		m_reported = false;
  };
public:
  void txErrorFn(ZiTxErrorFn fn) { m_txErrorFn = ZuMv(fn); }

  auto txStream(Zi::IOBufAllocator *allocator)
  { // App thread(s)
    ZmAssert(!app()->txInvoked());
    return TxStream_<true>{*this, allocator};
  }
  TxStream_<false> txStream_(Zi::IOBufAllocator *allocator)
  { // direct call from within tx thread
    ZmAssert(app()->txInvoked());
    return TxStream_<false>{*this, allocator};
  }
protected:
  bool updateKey_0(bool requestUpdate = false)
  {
    ZiAssert(app()->rxInvoked(), "Ztls", (), "TLS KeyUpdate outside Rx thread", return false);
    if (!m_cxn || Ztls_::protocolVersion(m_cxn) != Ztls_ProtoVerTls13) return false;
    app()->txRun([cxn = m_cxn, gen = m_cxn->m_bindGen, requestUpdate] {
      if (cxn->m_txBindGen == gen && cxn->m_txOwner) cxn->updateKey_1(requestUpdate);
    });
    return true;
  }
public:
  bool send(ZmRef<ZiIOBuf> buf) { return submitTLS_(ZuMv(buf), route(), false); }
  bool finish_() { return send_({}, route(), true); }
protected:
  bool send(ZmRef<ZiIOBuf> buf, uint64_t gen)
  {
    auto snapshot = route();
    if (snapshot.gen != gen) snapshot.cxn = nullptr;
    return submitTLS_(ZuMv(buf), ZuMv(snapshot), false);
  }
  // Optional instrumentation at the application record-protection boundary.
  void txProtected() { }
  bool send_(ZmRef<ZiIOBuf> buf) { return send_(ZuMv(buf), route(), false); }
  bool sendBound_(ZmRef<ZiIOBuf> buf, const Cxn *cxn, uint64_t generation) {
    ZmAssert(app()->txInvoked());
    auto target = route();
    return target.cxn.ptr() == cxn && target.gen == generation &&
      send_(ZuMv(buf), ZuMv(target), false);
  }
private:
  bool submitTLS_(ZmRef<ZiIOBuf> buf, Route target, bool finish)
  {
    auto published = route();
    if (!target.cxn || target.gen != published.gen || target.cxn != published.cxn ||
	(!finish && (!buf || buf->failed() || !buf->length))) {
      txError(ZeEXCEPT(Error, "Ztls", "TLS session is closed for transmission"));
      return false;
    }
    app()->txInvoke([
      link = ZmRef(impl()), buf = ZuMv(buf), target = ZuMv(target), finish
    ]() mutable {
      link->send_(ZuMv(buf), ZuMv(target), finish);
    });
    return true;
  }
  bool send_(ZmRef<ZiIOBuf> buf, Route target, bool finish)
  {
    ZiAssert(app()->txInvoked(), "Ztls", (), "TLS send_ outside Tx thread", return false);
    auto cxn = target.cxn.ptr();
    if (!cxn || cxn != m_txCxn.ptr() || target.gen != m_tlsGen.load_() ||
	cxn->m_txOwner != impl() || cxn->m_txBindGen != target.gen || cxn->m_txClosing.load_() ||
	!cxn->up() || (!finish && !buf) || (buf && (!cxn->m_txReady || buf->failed()))) {
      txError(ZeEXCEPT(Error, "Ztls", "TLS session is closed for transmission"));
      return false;
    }
    if (buf && buf->length) {
      ZiAssert(
	buf->length <= TxMaxPlaintext, "Ztls", (), "TLS Tx plaintext exceeds record limit",
	return false);
      ZiAssert(
	buf->skip <= buf->size && buf->length <= buf->size - buf->skip, "Ztls", (),
	"TLS Tx plaintext bounds exceeded", return false);
      unsigned length = buf->length;
      typename Cxn::PacketTarget output{cxn, impl(), target.gen, buf.ptr()};
      auto reservation = cxn->packetSink(output);
      cryptoClearError();
      int n = Ztls_::txSendChunks(cxn, &reservation, buf->data(), length);
      if (n) {
	cxn->m_txClosing = 1;
	cxn->close();
	txError(ZeEXCEPT(Error, "Ztls", Ztls::Error("Ztls_::txSendChunks()", n)));
	return false;
      }
      m_txTraffic.add(length);
    }
    return !finish || cxn->finish_(target.gen, impl());
  }
public:
  void packetized_(const ZiIOBuf *plaintext, ZmRef<ZiIOBuf> last)
  {
    m_txIngress.add(plaintext->length);
    impl()->txProtected();
    impl()->txPacketized(plaintext, ZuMv(last));
  }
  void txPacketized(const ZiIOBuf *, ZmRef<ZiIOBuf>) { }

  void sent(ZmRef<ZiIOBuf>, bool) { }
private:
  void txError(ZeException e)
  {
    app()->rxRun([impl = ZmRef(impl()), e = ZuMv(e)]() mutable {
      if (impl->m_txErrorFn) impl->m_txErrorFn(e);
    });
  }
private:
  void reportNativeError_()
  {
    if (m_txErrorFn) {
      ZeException e = ZeEXCEPT(Error, "Ztls", "TLS transmit failed");
      m_txErrorFn(e);
    }
  }

public:
  void disconnect()
  {
    app()->rxInvoke([impl = ZmRef(this->impl()), gen = m_tlsGen.load_()] {
      if (!impl->m_cxn || impl->m_cxn->m_bindGen == gen) impl->disconnect_();
    });
  }
  void disconnect_(bool notify = true)
  {
    ZiAssert(app()->rxInvoked(), "Ztls", (), "TLS disconnect outside Rx thread", return);
    impl()->cancelReconn_();
    impl()->stopConnect_();
    if (!m_cxn) {
      state_(LinkState::Down);
      return;
    }
    if (!notify) {
      m_cxn->disconnect_(false);
      return;
    }
    app()->txRun([cxn = m_cxn, gen = m_cxn->m_bindGen, link = ZmRef(impl())] {
      if (cxn->m_txOwner != link.ptr() || cxn->m_txBindGen != gen)
	link->txError(ZeEXCEPT(Error, "Ztls", "TLS binding is closed for transmission"));
      else
	cxn->finish_(gen, link);
    });
  }
protected:
  void up_() { }
  void cancelReconn_() { }
  void stopConnect_() { }
  bool connectSocket_(bool) { return true; }
  bool connectReady_() { return true; }
  void connectClosed_() { }
  bool connectAttempt_(uint64_t) const { return true; }
  void connectBound_() { }

  static int tlsver(uint16_t v)
  {
    switch (v) {
    case 0x0304:
      return 13;
    default:
      return 0;
    }
  }

private:
  LinkState::T state_() const { return LinkState::T(m_state.load_()); }

  void stateChanged_()
  {
    auto newState = m_disconnecting.load_() ? LinkState::Disconnecting :
      !m_cxn ? LinkState::Down : m_cxn->ready() ? LinkState::Up : LinkState::Connecting;
    state_(newState);
  }

protected:
  void state_(LinkState::T state) {
    auto old = LinkState::T(m_state.load_());
    if (old == state) return;
    m_state.store_(unsigned(state));
    app()->linkState_(old, state);
  }

private:

  void rxQueueTelemetry(Ztc::QueueTelemetry &data) const
  {
    data.ownerID = app()->telKey().template p<1>();
    data.id = m_id;
    data.inCount = m_rxInCount.load_();
    data.inBytes = m_rxInBytes.load_();
    uint64_t calls;
    m_rxTraffic.read(calls, data.outBytes);
    data.outCount = 0;
    auto target = route();
    data.count = target.cxn ? target.cxn->rxChunkCount() : 0;
    data.size = 0;
    data.full = 0;
    data.type = Ztc::QueueType::Rx;
    data.occupancyUnit = Ztc::QueueUnit::Buffers;
    data.occupancyNs = 0;
    data.capacityUnit = Ztc::QueueUnit::None;
    data.departureUnit = Ztc::QueueUnit::Bytes;
    data.fullMeasured = false;
    data.ownerKind = Ztc::QueueOwnerKind::Link;
    data.ownerProtocol = Ztc::LinkType::TLS;
    data.ownerEngineID = data.ownerID;
    data.ownerObjectID = data.id;
  }

  void txQueueTelemetry(Ztc::QueueTelemetry &data) const
  {
    data.ownerID = app()->telKey().template p<1>();
    data.id = m_id;
    m_txIngress.read(data.inCount, data.inBytes);
    data.outBytes = 0;
    data.outCount = m_txOutCount.load_();
    auto target = route();
    data.count = target.cxn ? target.cxn->txPacketCount() : 0;
    data.size = target.cxn ? target.cxn->maxQueueLen() : 0;
    data.full = m_txFull.load_();
    data.type = Ztc::QueueType::Tx;
    data.occupancyUnit = Ztc::QueueUnit::Buffers;
    data.occupancyNs = 0;
    data.capacityUnit = Ztc::QueueUnit::Buffers;
    data.departureUnit = Ztc::QueueUnit::Buffers;
    data.fullMeasured = true;
    data.ownerKind = Ztc::QueueOwnerKind::Link;
    data.ownerProtocol = Ztc::LinkType::TLS;
    data.ownerEngineID = data.ownerID;
    data.ownerObjectID = data.id;
  }

  // immutable
  App			*m_app = nullptr;
  const ZuID		m_id;

  // shared
  ZmAtomic<uint64_t>	m_tlsGen = 0;
  ZmAtomic<unsigned>	m_disconnecting = 0;
  ZmAtomic<unsigned>	m_state = unsigned(LinkState::Down);
  mutable ZmPLock	m_routeLock;
  // Configured before the link is used, then stable.
  ZiTxErrorFn		m_txErrorFn;
  // Application Rx.
  alignas(Zm::CacheLineSize)
  ZmRef<Cxn>		m_cxn;
  Ztc::LinkTraffic	m_rxTraffic;
  uint64_t		m_rxGen = 0;
  ZmAtomic<uint64_t>	m_rxInCount{0};
  ZmAtomic<uint64_t>	m_rxInBytes{0};
  bool			m_binding = false;

  // Application Tx publishes the physical route to stream writers.
  alignas(Zm::CacheLineSize)
  ZmRef<Cxn>		m_txCxn;
  Ztc::LinkTraffic	m_txTraffic;
  Ztc::LinkTraffic	m_txIngress;

  // Native Tx owns completion and overflow observations.
  alignas(Zm::CacheLineSize)
  ZmAtomic<uint64_t>	m_txOutCount = 0;
  ZmAtomic<uint32_t>	m_txFull = 0;
};

template <typename App, typename Link>
void LinkCxn<App, Link>::start_(ZmRef<Link> initial)
{
  m_app->addCxn_(this);
  if (initial && initial->app() != m_app) {
    disconnect_(false);
    return;
  }
  if (m_connectAttempt) {
    m_app->endDial_();
    if (!initial || !initial->connectAttempt_(m_connectAttempt)) {
      disconnect_(false);
      return;
    }
  }
  if (!m_app->running()) {
    if (initial) {
      initial->bindingRejected_(this);
      if (!initial->cxn()) m_app->retireLink_(initial.ptr());
    }
    disconnect_(false);
    return;
  }
  if (m_dialID && !m_app->dialStarted_(this, m_dialID)) {
    disconnect_(false);
    return;
  }
  if (!startRx_(m_app->tlsServer())) {
    m_app->error_(ZeEXCEPT(Error, "Ztls", "selected TLS backend lacks serial decryption"));
    if (initial) {
      initial->bindingRejected_(this);
      if (!initial->cxn()) m_app->retireLink_(initial.ptr());
    }
    disconnect_(false);
    return;
  }
  if (initial) {
    auto target = initial.ptr();
    bind_(target, BindFn{[self = ZmRef(this), initial = ZuMv(initial)](bool ok) {
      if (!ok) {
	initial->bindingRejected_(self.ptr());
	if (!initial->cxn()) self->m_app->retireLink_(initial.ptr());
	self->disconnect_(false);
	return;
      }
      if (!self->m_receiving || !self->up()) return;
      initial->connected_();
      if (self->m_receiving) self->recvChunk();
    }});
    return;
  }
  if (!m_app->running() || !m_app->addPending_()) {
    disconnect_(false);
    return;
  }
  m_pending = true;
  if (unsigned timeout = m_app->pendingTimeout())
    mx()->add(&m_pendingTimer, Zm::now(timeout), ZmScheduler::Update,
      [this](auto &&arm) { return arm([this] { disconnect_(false); }); }, m_app->rxThread());
  if (!isServer) {
    Ztls_::serverName(this, m_server);
    handshakeProps.client.negotiatedProtocols = m_app->alpnList();
    processRx_();
  }
  if (m_receiving) recvChunk();
}

template <typename App, typename Link>
bool LinkCxn<App, Link>::bind_(Link *target, BindFn done)
{
  ZiAssert(m_app->rxInvoked(), "Ztls", (), "TLS bind outside Rx thread", return false);
  auto source = m_link;
  if (!target || !m_app->running() || target->app() != m_app ||
      m_retiring || !up() || !m_receiving || m_txClosing.load_() ||
      target->disconnecting() || m_binding || target->binding_() ||
      (source && source->binding_()) ||
      (source != target &&
	(!target->bindAllowed_(this, true) || (source && !source->bindAllowed_(this, false))))) {
    if (done) done(false);
    return false;
  }
  if (target == source) {
    if (done) done(true);
    return true;
  }
  m_binding = true;
  target->binding_(true);
  if (source) source->binding_(true);
  m_app->txRun([
    self = ZmRef(this), source = ZmRef(source), target = ZmRef(target), done = ZuMv(done)
  ]() mutable {
    auto incumbent = target->txCxn_();
    bool accepted = self->up() && !self->m_txClosing.load_() && !target->disconnecting() &&
      (!incumbent || !incumbent->m_txClosing.load_());
    uint64_t gen = 0;
    if (accepted) {
      if (source) source->revoke_(self);
      if (auto displaced = target->txCxn_()) {
	displaced->m_txOwner = nullptr;
	displaced->m_txClosing = 1;
      }
      self->m_txOwner = target;
      gen = self->m_txBindGen = target->publish_(self);
    }
    self->m_app->rxRun([
      self = ZuMv(self), source = ZuMv(source), target = ZuMv(target),
      gen, accepted, done = ZuMv(done)
    ]() mutable {
      if (accepted) self->m_bindGen = gen;
      self->completeBind_(ZuMv(target), ZuMv(source), accepted, ZuMv(done));
    });
  });
  return true;
}

template <typename App, typename Link>
void LinkCxn<App, Link>::completeBind_(
  ZmRef<Link> target, ZmRef<Link> source, bool accepted, BindFn done)
{
  m_binding = false;
  target->binding_(false);
  if (source) source->binding_(false);
  auto displaced = ZmRef(target->cxn());
  if (accepted) {
    if (source) source->detach_(this);
    if (displaced) {
      displaced->m_link = nullptr;
      target->detach_(displaced);
    }
    m_link = target;
    m_everBound = true;
    m_readyNotified = false;
    target->attach_(this, m_bindGen);
    target->connectBound_();
    if (m_pending) {
      mx()->del(&m_pendingTimer);
      m_pending = false;
      m_app->delPending_();
      m_app->pendingRetired_(this);
    }
    if (displaced) {
      displaced->disconnect_(false);
      target->lost_(displaced, false, true);
    }
    if (source) source->lost_(this, false);
    if (!m_binding && !m_nativeClosed && m_link == target.ptr()) {
      if (!target->connectSocket_(bool(displaced))) disconnect_(false);
      else notifyReady_();
    }
  }
  if (done) done(accepted);
  if (displaced && displaced->m_nativeClosed) displaced->stopping_(false);
  if (m_nativeClosed) stopping_(false);
  else if (accepted && m_handshook && m_receiving && !m_binding) drainRx_();
}

template <typename App, typename Link>
void LinkCxn<App, Link>::stopping_(bool peer)
{
  m_nativeClosed = true;
  m_peerClosed |= peer;
  if (m_retiring || m_binding || (m_link && m_link->binding_())) return;
  m_retiring = true;
  auto link = ZmRef(m_link);
  if (link) link->detach_(this, m_handshakeFailed || (peer && !m_handshook && m_receiving));
  m_link = nullptr;
  bool pending = m_pending;
  if (pending) {
    mx()->del(&m_pendingTimer);
    m_pending = false;
    m_app->delPending_();
  }
  m_rxStream.clean();
  m_rxQueued.store_(0);
  if (!stopRx_()) retireRx();
  mx()->rxRun([self = ZmRef(this), link = ZuMv(link), pending, gen = m_bindGen]() mutable {
    self->m_app->txRun([self = ZuMv(self), link = ZuMv(link), pending, gen]() mutable {
      if (link) link->revoke_(self);
      self->m_txOwner = nullptr;
      self->m_txReady = false;
      if (self->m_txInstalled) self->retireTx();
      self->mx()->txRun([self = ZuMv(self), link = ZuMv(link), pending, gen]() mutable {
	self->txContext().close();
	self->clearPackets_();
	self->m_app->rxRun([self = ZuMv(self), link = ZuMv(link), pending, gen]() mutable {
	  auto app = self->m_app;
	  if (link) link->retireBinding_(self, self->m_peerClosed, gen);
	  if (pending) app->disconnectedPending(self.ptr(), self->m_peerClosed);
	  app->pendingRetired_(self);
	  app->delCxn_(self);
	  app->physicalDisconnected(self.ptr());
	  bool wasBound = self->m_everBound;
	  link = nullptr;
	  self = nullptr;
	  app->physicalRetired_(wasBound);
	});
      });
    });
  });
}

template <typename App, typename Link>
void LinkCxn<App, Link>::scheduleTxInstall_()
{
  m_app->txRun([self = ZmRef(this)]() mutable {
    self->m_txInstalled = true;
    bool installed = self->m_txReady = self->up() && !self->m_txClosing.load_();
    self->m_app->rxRun([self = ZuMv(self), installed] {
      if (!self->m_receiving) return;
      auto link = ZmRef(self->m_link);
      self->txInstalled_(installed);
      if (!installed) {
	self->disconnect_(false);
	return;
      }
      if (link) link->stateChanged_();
      self->notifyReady_();
      if (self->m_receiving && !self->m_binding) self->processRx_();
    });
  });
}

template <typename App, typename Link>
void LinkCxn<App, Link>::notifyReady_()
{
  if (!m_handshook || !m_receiving || m_binding || !m_app->running() || !up()) return;
  if (!m_link) {
    if (!m_pendingReady) {
      m_pendingReady = true;
      m_app->connectedPending(this);
    }
    return;
  }
  if (m_readyNotified) return;
  m_readyNotified = true;
  auto link = ZmRef(m_link);
  link->ready_(this);
}

template <typename App, typename Link>
void LinkCxn<App, Link>::disconnect_(bool notify)
{
  ZiAssert(m_app->rxInvoked(), "Ztls", (), "TLS disconnect outside Rx thread", return);
  if (m_retiring) return;
  if (!notify) {
    if (m_link) m_link->closeStarted_();
    m_receiving = false;
    close();
    return;
  }
  m_app->txRun([self = ZmRef(this)] { self->finish_(0, nullptr); });
}

template <typename App, typename Link>
bool LinkCxn<App, Link>::finish_(uint64_t gen, Link *origin)
{
  ZiAssert(m_app->txInvoked(), "Ztls", (), "TLS finish outside Tx thread", return false);
  if ((origin && (origin != m_txOwner || m_txBindGen != gen)) || m_txClosing.load_() || !up())
    return false;
  m_txClosing = 1;
  m_app->rxRun([self = ZmRef(this)] {
    if (auto link = self->m_link) link->closeStarted_();
  });
  if (m_txReady) {
    PacketTarget output{this, m_txOwner, m_txBindGen};
    auto reservation = packetSink(output);
    cryptoClearError();
    int n = Ztls_::txAlertChunks(
      this, &reservation, Ztls_AlertLevelWarning, Ztls_AlertCloseNotify);
    if (ZuUnlikely(n)) {
      m_app->error_(ZeEXCEPT(Error, "Ztls", Ztls::Error("Ztls_::txAlertChunks()", n)));
      close();
      return false;
    }
  }
  mx()->txRun([self = ZmRef(this)] { self->ZiConnection::disconnect(); });
  return true;
}

template <typename App, typename Link>
bool LinkCxn<App, Link>::send(ZmRef<ZiIOBuf> buf)
{
  if (!buf || buf->failed() || !buf->length || buf->length > Ztls_::TxRecordCapacity)
    return false;
  m_app->txInvoke([self = ZmRef(this), buf = ZuMv(buf)] {
    if (self->m_txOwner || !self->m_txReady || self->m_txClosing.load_() || !self->up()) return;
    PacketTarget output{self};
    auto reservation = self->packetSink(output);
    cryptoClearError();
    int n = Ztls_::txSendChunks(self, &reservation, buf->data(), buf->length);
    if (ZuUnlikely(n)) {
      self->m_app->error_(ZeEXCEPT(Error, "Ztls", Ztls::Error("Ztls_::txSendChunks()", n)));
      self->close();
    }
  });
  return true;
}

template <typename App, typename Link>
void LinkCxn<App, Link>::updateKey_1(bool request)
{
  ZiAssert(m_app->txInvoked(), "Ztls", (), "TLS KeyUpdate outside Tx thread", return);
  if (!m_txReady || m_txClosing.load_() || !up()) return;
  PacketTarget output{this, m_txOwner, m_txBindGen};
  auto reservation = packetSink(output);
  cryptoClearError();
  int n = Ztls_::txKeyChunks(this, &reservation, request ? 1 : 0);
  if (ZuUnlikely(n)) {
    m_app->error_(ZeEXCEPT(Error, "Ztls", Ztls::Error("Ztls_::txKeyChunks()", n)));
    close();
  }
}

template <
  typename App, typename Impl, typename RxBufAlloc_ = Ztls::RxBufAlloc<>>
class CliLink : public Link<App, Impl, RxBufAlloc_> {
public:
  using Cxn = LinkCxn<App, Impl>;
  using RxBufAlloc = RxBufAlloc_;
  using Base = Link<App, Impl, RxBufAlloc>;

  using Base::impl;
  using Base::app;
  using Base::handshakeProps;
  using Base::resetHandshakeProps;
  using Base::processRx_;
  using Base::tls;

friend Base;
friend Cxn;
template <typename> friend class Client;

  CliLink(App *app) : Base{app} { }
  CliLink(App *app, ZuID id) : Base{app, ZuMv(id)} { }
  CliLink(App *app, Host server, uint16_t port)
  :
    Base{app}, m_server{ZuMv(server)}, m_port{port}
  { }
  CliLink(App *app, ZuID id, Host server, uint16_t port)
  :
    Base{app, ZuMv(id)}, m_server{ZuMv(server)}, m_port{port}
  { }
  ~CliLink() { }

  void connect()
  { // App thread(s)
    app()->rxInvoke([this]() mutable { connect_(); });
  }
  void connect(Host server, uint16_t port)
  { // App thread(s)
    app()->rxInvoke([this, server = ZuMv(server), port]() mutable
    {
      if (m_connectBusy || !impl()->connectAllowed_()) return;
      if (server != m_server || port != m_port) m_ticket = {};
      m_server = ZuMv(server);
      m_port = port;
      m_remote = ZiIP{};
      connect_();
    });
  }
  void connect(Host server, uint16_t port, ZiIP remote)
  { // App thread(s)
    app()->rxInvoke([this, server = ZuMv(server), port, remote = ZuMv(remote)]() mutable
    {
      if (m_connectBusy || !impl()->connectAllowed_()) return;
      if (server != m_server || port != m_port) m_ticket = {};
      m_server = ZuMv(server);
      m_port = port;
      m_remote = ZuMv(remote);
      connect_();
    });
  }

  const Host &server() const { return m_server; }
  uint16_t port() const { return m_port; }

  void connect_()
  { // direct call from within rx thread
    ZiAssert(app()->rxInvoked(), "Ztls", (), "TLS connect outside Rx thread", return);
    if (!app()->running() || m_connectBusy || this->cxn()) return;
    if (!impl()->connectAllowed_()) {
      retryConnect_0();
      return;
    }
    cancelReconn_();
    m_connectBusy = true;
    m_connectStopping = false;
    this->state_(LinkState::Connecting);
    auto attempt = ++m_connectAttempt;
    app()->beginDial_();
    if (auto ip = m_remote) {
      resolved_(ip, attempt);
      return;
    }
    // Consume the resolver through its terminal continuation, including both
    // address families. Move the retained owner into the application post.
    ZiResolver::resolve(
      m_server,
      ZiResolver_::ResolveFn{[owner = ZmRef(impl()), ip = ZiIP{}, attempt](auto result) mutable
    {
      if (result.template is<ZiIP>()) {
	if (!ip) ip = result.template p<ZiIP>();
	return true;
      }
      auto app = owner->app();
      app->rxRun([owner = ZuMv(owner), ip, attempt] { owner->resolved_(ip, attempt); });
      return false;
    }});
  }

  bool connectAllowed_() const { return true; }
  void connectRetired_() { }
  bool connectSocket_(bool) { return !m_connectStopping; }
  bool connectReady_() { return !m_connectStopping; }
  void bindingRejected_(Cxn *)
  {
    if (this->cxn()) return;
    m_connectBusy = false;
    impl()->connectRetired_();
    if (!m_connectStopping) {
      this->state_(LinkState::Failed);
      impl()->connectFailed(true);
    } else {
      this->state_(LinkState::Down);
    }
  }
  void connectClosed_() { m_connectBusy = false; }
  bool connectAttempt_(uint64_t attempt) const
  { return !attempt || attempt == m_connectAttempt; }
  void connectBound_()
  {
    cancelReconn_();
    ++m_connectAttempt;
    m_connectBusy = true;
  }
  // Shutdown stops new setup work, but submitted DNS/socket operations drain
  // through their ordinary completion. The hub/multiplex must remain alive.
  void stopConnect_() { m_connectStopping = true; }
  void resolved_(ZiIP ip, uint64_t attempt)
  {
    if (!connectAttempt_(attempt)) {
      app()->endDial_();
      return;
    }
    if (!ip) {
      setupFailed_(attempt, true);
      return;
    }
    if (m_connectStopping) {
      m_connectBusy = false;
      this->state_(LinkState::Down);
      app()->endDial_();
      impl()->connectRetired_();
      return;
    }
    impl()->connectIP_(ip);
  }
  void setupFailed_(uint64_t attempt, bool transient)
  {
    app()->endDial_();
    if (!connectAttempt_(attempt)) return;
    m_connectBusy = false;
    impl()->connectRetired_();
    if (!m_connectStopping) {
      this->state_(LinkState::Failed);
      impl()->connectFailed(transient);
    }
  }
  void connectIP_(ZiIP ip)
  {
    auto attempt = m_connectAttempt;
    app()->mx()->connect(
      ZiConnectFn{[link = ZmRef(impl()), attempt](const ZiCxnInfo &ci) -> ZiConnection * {
	return new Cxn(link->app(), ci, link.ptr(), attempt);
      }},
      ZiFailFn{[link = ZmRef(impl()), attempt](bool transient) {
	link->app()->rxRun([link, attempt, transient] {
	  link->setupFailed_(attempt, transient);
	});
      }},
      ZiIP{}, 0, ip, m_port, app()->rxPktAllocator());
  }
private:
  void saveTicket(Ztls_::Bytes input)
  {
    if (!input.length() || !input.data()) {
      m_ticket = {};
      return;
    }
    m_ticket = input;
  }

  // client connected variant - initiate new handshake
  void connected_()
  {
    Ztls_::serverName(tls(), m_server);
    resetHandshakeProps();

    // set up HELO
    auto props = handshakeProps();
    props->client.negotiatedProtocols = app()->alpnList();
    this->cxn()->handshakeTicket(m_ticket);
    props->client.earlyDataAcceptance = Ztls_::EarlyDataAcceptance::Unknown;

    // send HELO
    processRx_();
  }
protected:
  size_t maxEarlyData() const { return this->cxn() ? this->cxn()->maxEarlyData() : 0; }
public:
  void connectFailed(bool transient)
  {
    ZiAssert(app()->rxInvoked(), "Ztls", (), "TLS connect failure outside Rx thread", return);
    if (m_connectStopping) return;
    if (!this->cxn()) this->state_(LinkState::Failed);
    if (!transient || !retryConnect_0())
      app()->error_(ZeEXCEPT(Error, "Ztls", "connect failed"));
  }
protected:
  void up_() { connect(); }
private:
  void retryConnect_1(uint64_t serial)
  {
    if (m_reconnSerial == serial) connect_();
  }
  bool retryConnect_0()
  {
    unsigned freq = app()->reconnFreq();
    if (!freq) return false;
    auto serial = ++m_reconnSerial;
    app()->mx()->del(&m_reconnTimer);
    app()->mx()->add(
      &m_reconnTimer, Zm::now(freq), ZmScheduler::Update, [this, serial](auto &&arm)
    { return arm([this, serial]() { retryConnect_1(serial); }); }, app()->rxThread());
    return true;
  }
  void cancelReconn_()
  {
    ZiAssert(
      app()->rxInvoked(), "Ztls", (), "TLS reconnect cancellation outside Rx thread", return);
    ++m_reconnSerial;
    app()->mx()->del(&m_reconnTimer);
  }

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  ZmScheduler::Timer	m_reconnTimer;
  Ticket		m_ticket;
  uint64_t		m_reconnSerial = 0;
  uint64_t		m_connectAttempt = 0;
  bool			m_connectBusy = false, m_connectStopping = false;
  Host			m_server;
  ZiIP			m_remote;
  uint16_t		m_port;
};

template <
  typename App, typename Impl, typename RxBufAlloc_ = Ztls::RxBufAlloc<>>
class SrvLink : public Link<App, Impl, RxBufAlloc_> {
public:
  using Cxn = LinkCxn<App, Impl>;
  using RxBufAlloc = RxBufAlloc_;
  using Base = Link<App, Impl, RxBufAlloc>;

  using Base::impl;
  using Base::app;

friend Base;
friend Cxn;
template <typename> friend class Server;

  SrvLink(App *app) : Base(app) { }
private:
  // The server waits for the client's initial handshake message.
  void connected_() { }

  int onClientHello(Ztls::Cxn *tls, Ztls_::CliHelloParams *params)
  {
    if (params->serverName.data() && params->serverName.length())
      Ztls_::serverName(tls, ZuCSpan{params->serverName});
    return app()->selectALPN(tls, params->negotiatedProtocols);
  }
};

ZuDerive(ALPNRanks,
  (ZmRBTreeKV<ZuCSpan, unsigned,
    ZmRBTreeUnique<true,
      ZmRBTreeHeapID<"Ztls.ALPNRanks">>>));

ZuDerive(
  FailedSignatureReads,
  (ZtArray<ZiEvent::HandleReadFn, ZtArrayHeapID<"Ztls.FailedSignatureReads">>));

template <typename App_> class Hub : public Random, public ZmEngine<App_>, public Ztc::Hub {
friend ZmEngine<App_>;
template <typename, typename, typename> friend class Link;
template <typename, typename> friend class LinkCxn;
template <typename, typename, typename> friend class CliLink;
template <typename, typename, typename> friend class SrvLink;
public:
  using App = App_;
  using TxPktAlloc = Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxTCP, TxPacket>;
  using HubCtl = ZmEngine<App>;
  using Links = ZmHash<Ztc::Link *, ZmHashLock<ZmPLock, ZmHashHeapID<"Ztls.Hub.Links">>>;
  using OwnedLinks = ZmHashKV<Ztc::Link *, ZmRef<ZmPolymorph>,
    ZmHashLock<ZmPLock, ZmHashHeapID<"Ztls.Hub.OwnedLinks">>>;
  using CloseCxn = ZmFn<void(), ZmFnHeapID<"Ztls.Hub.CloseCxn">>;
  using LiveCxns = ZmHashKV<ZiConnection *, CloseCxn, ZmHashHeapID<"Ztls.Hub.LiveCxns">>;

  using HubCtl::start;
  using HubCtl::stop;
  using HubCtl::state;

  const App *app() const { return static_cast<const App *>(this); }
  App *app() { return static_cast<App *>(this); }

  Hub() : m_id{ZuID{} << "tls:" << ZuBoxPtr(this).hex<false, ZuFmt::Alt<>>()} { }
  ~Hub() { release_(); }
private:
  void release_()
  {
    verifyCertFree(m_verify);
    m_verify = nullptr;
    certStoreFree(m_cacert);
    m_cacert = nullptr;
    m_ctx = {};
    m_alpnRanks.clean();
    m_alpnData.init();
    m_alpn.init();
  }
public:
  bool init(HubParams params)
  {
    return init_(ZuMv(params), [](const HubParams &) { return true; });
  }
  bool start() override { return HubCtl::start(); }
  bool stop() override { return HubCtl::stop(); }

  TelKey telKey() const override { return {Ztc::LinkType::TLS, m_id}; }
  void telemetry(Ztc::HubTelemetry &data) const override
  {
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
    data.nCxns = m_liveCxns.count_();
    data.nPendingCxns = m_pendingCxns.load_();
    data.rxThread = m_rxThread;
    data.txThread = m_txThread;
    data.linkType = Ztc::LinkType::TLS;
    data.state = state();
  }
  unsigned allLinks(Ztc::Hub::AllLinksFn fn) const override {
    return app()->allLinks_(ZuMv(fn));
  }
  unsigned allPools(Ztc::Hub::AllPoolsFn fn) const override {
    return app()->allPools_(ZuMv(fn));
  }
  template <typename Link> Link *ownLink(ZmRef<Link> link)
  {
    auto ptr = link.ptr();
    m_ownedLinks.add(static_cast<Ztc::Link *>(ptr), ZmRef<ZmPolymorph>{ZuMv(link)});
    return ptr;
  }
  void retireLink_(Ztc::Link *link) { m_ownedLinks.del(link); }
  bool tlsServer() const { return false; }
  unsigned pendingAccepts() const { return 128; }
  unsigned pendingTimeout() const { return 5; }
  unsigned pendingRxCap() const { return 64 << 10; }
  unsigned txQueueLimit() const { return 1 << 10; }
  template <typename Cxn> int processPending(Cxn *, RxStream &) { return -1; }
  template <typename Cxn> void connectedPending(Cxn *) { }
  template <typename Cxn> void disconnectedPending(Cxn *, bool) { }
  template <typename Cxn> void physicalConnected(Cxn *) { }
  template <typename Cxn> void physicalDisconnected(Cxn *) { }
  bool dialStarted_(ZiConnection *, uint64_t) { return false; }
  void dialFailed_(uint64_t, bool) { }
  void pendingRetired_(ZiConnection *) { }
protected:
  template <typename Params, typename L> bool init_(Params params, L &&l)
  {
    m_errorFn = ZuMv(params.errorFn());
    if (!m_errorFn) m_errorFn = defaultErrorFn();
    if (!validate_(params)) return false;
    auto mx = params.mx();
    if (params.rxAllocator()->mx != mx) return false;
    auto packet = Alloc_::txPktAllocator(
      mx, static_cast<typename App::TxPktAlloc *>(nullptr));
    if (!packet) {
      error_(ZeEXCEPT(Error, "Ztls", "TLS packet allocator is unavailable"));
      return false;
    }
    auto rxPktAllocator = params.rxPktAllocator();
    if (!rxPktAllocator) {
      rxPktAllocator =
	mx->template allocator<Zi::IOBufType::Rx, ZiRxBuf, Ztls_::RxPacketCapacity>();
      if (!rxPktAllocator) {
	error_(ZeEXCEPT(Error, "Ztls", "TLS Rx packet allocator is unavailable"));
	return false;
      }
    }
    m_mx = mx;
    m_rxAllocator = params.rxAllocator();
    m_rxPktAllocator = rxPktAllocator;
    m_txPktAllocator = packet;
    m_rxThread = thread_(params.rxThread(), m_mx->rxThread());
    m_txThread = thread_(params.txThread(), m_mx->txThread());
    m_asyncThread = params.asyncThread() ? m_mx->sid(params.asyncThread()) : 0;

    if (!initContext(params, l)) return false;
    Ztc::HubMgr::add(this);
    m_registered = true;
    return true;
  }
private:
  unsigned thread_(const ParamString &id, unsigned deflt) const
  { return id ? m_mx->sid(id) : deflt; }

  template <typename Params> bool validate_(const Params &params)
  {
    if (ZuUnlikely(!params.mx())) {
      error_(ZeEXCEPT(Error, "Ztls", "multiplexer is null"));
      return false;
    }
    if (!params.rxAllocator() || params.rxAllocator()->type != Zi::IOBufType::RxTLS) {
      error_(
	ZeEXCEPT(Error, "Ztls", "TLS Rx allocator is required"));
      return false;
    }
    if (auto a = params.rxPktAllocator();
      a && (a->mx != params.mx() || a->type != Zi::IOBufType::Rx)) {
      error_(ZeEXCEPT(Error, "Ztls", "invalid TLS Rx packet allocator"));
      return false;
    }
    if (!params.rxPktAllocator() && params.mx()->state() != ZmEngineState::Stopped) {
      error_(ZeEXCEPT(
	Error, "Ztls", "running multiplexer requires a prepared TLS Rx packet allocator"));
      return false;
    }
    if (params.rxAllocator()->capacity() < Ztls_::RxRecordCapacity) {
      error_(ZeEXCEPT(
	Error, "Ztls", "RxTLS builtin capacity must be at least Ztls_::RxRecordCapacity"));
      return false;
    }
    unsigned rxThread = params.rxThread() ? params.mx()->sid(params.rxThread()) :
					    params.mx()->rxThread();
    unsigned txThread = params.txThread() ? params.mx()->sid(params.txThread()) :
					    params.mx()->txThread();
    if (!rxThread || rxThread > params.mx()->params().nThreads()) {
      error_(ZeEXCEPT(Error, "Ztls", ([thread = LogMsg{params.rxThread()}](auto &s) {
	s << "invalid TLS Rx thread ID \"" << thread << '"';
      })));
      return false;
    }
    if (!txThread || txThread > params.mx()->params().nThreads()) {
      error_(ZeEXCEPT(Error, "Ztls", ([thread = LogMsg{params.txThread()}](auto &s) {
	s << "invalid TLS Tx thread ID \"" << thread << '"';
      })));
      return false;
    }
    if (rxThread == txThread) {
      error_(ZeEXCEPT(Error, "Ztls", "TLS Rx and Tx threads must differ"));
      return false;
    }
    if (params.asyncThread()) {
#ifdef _WIN32
      error_(ZeEXCEPT(
	Error, "Ztls",
	"asyncThread is unsupported on Windows because OpenSSL asynchronous "
	"signing exposes an int fd while HANDLE is pointer-sized"));
      return false;
#else
      unsigned asyncThread = params.mx()->sid(params.asyncThread());
      if (!asyncThread || asyncThread > params.mx()->params().nThreads()) {
	error_(ZeEXCEPT(Error, "Ztls", ([thread = LogMsg{params.asyncThread()}](auto &s) {
	  s << "invalid async thread ID \"" << thread << '"';
	})));
	return false;
      }
      if (asyncThread == rxThread || asyncThread == txThread) {
	error_(ZeEXCEPT(Error, "Ztls", "async thread must differ from TLS Rx and Tx threads"));
	return false;
      }
      if (asyncThread == params.mx()->rxThread() || asyncThread == params.mx()->txThread()) {
	error_(ZeEXCEPT(Error, "Ztls", "async thread must differ from I/O threads"));
	return false;
      }
      if (!params.mx()->params().thread(asyncThread).isolated()) {
	error_(ZeEXCEPT(Error, "Ztls", "async thread must be isolated"));
	return false;
      }
#endif
    }
    return true;
  }

  template <typename Params, typename L> bool initContext(Params &params, L &l)
  {
    if (!cryptoInit()) {
      error_(ZeEXCEPT(Error, "Ztls", "protocol initialization failed"));
      return false;
    }
    m_ctx = {};
    m_ctx.random = &Ztls_::opensslRandom;
    m_ctx.getTime = &Ztls_::getTime;
    m_ctx.keyExchanges = Ztls_::opensslKeyExchangesAll;
    initCipherSuites();
    m_ctx.serverCipherPreference = 1;
    initALPN(params.alpn(), ZuIsSame<ServerParams, Params>{});
    if (!l(params)) return false;
    if (!m_ctx.cipherSuites.serialTx() || !m_ctx.cipherSuites.serialRx()) {
      error_(ZeEXCEPT(Error, "Ztls", "selected AEAD lacks serial record protection"));
      return false;
    }
    return true;
  }
public:
  void final()
  {
    bool ok = HubCtl::lock(
      ZmEngineState::Stopped, [this]()
    {
      if (m_registered) {
	Ztc::HubMgr::del(this);
	m_registered = false;
      }
      final_();
      release_();
      return true;
    });
    ZiAssert(ok, "Ztls", (), "TLS hub finalization while not stopped", return);
  }

  ZiMultiplex *mx() const { return m_mx; }
  unsigned rxThread() const { return m_rxThread; }
  unsigned txThread() const { return m_txThread; }
  unsigned asyncThread() const { return m_asyncThread; }

  template <typename... Args> void rxRun(Args &&...args)
  { m_mx->run(ZuFwd<Args>(args)..., m_rxThread); }
  template <typename... Args> void rxInvoke(Args &&...args)
  { m_mx->invoke(ZuFwd<Args>(args)..., m_rxThread); }
  bool rxInvoked() { return m_mx->invoked(m_rxThread); }
  template <typename... Args> void txRun(Args &&...args)
  { m_mx->run(ZuFwd<Args>(args)..., m_txThread); }
  template <typename... Args> void txInvoke(Args &&...args)
  { m_mx->invoke(ZuFwd<Args>(args)..., m_txThread); }
  bool txInvoked() { return m_mx->invoked(m_txThread); }

  Zi::IOBufAllocator *rxAllocator() const { return m_rxAllocator; }
  Zi::IOBufAllocator *rxPktAllocator() const { return m_rxPktAllocator; }

  void linkConnected_() { }
  void linkDisconnected_() { }
  void physicalRetired_(bool) { app()->linkDisconnected_(); }
private:
  Zi::IOBufAllocator *txPktAllocator() const { return m_txPktAllocator; }

  void linkAdded_(Ztc::Link *link)
  {
    m_links.add(link);
    Ztc::Hub::linkAdded_(link);
  }
  void linkDeleted_(Ztc::Link *link, LinkState::T state)
  {
    if (m_links.del(link)) {
      linkOccupancyAdd_(state, -1);
      Ztc::Hub::linkDeleted_(link);
    }
  }
public:
  void linkState_(LinkState::T oldState, LinkState::T newState)
  {
    if (oldState == newState) return;
    linkOccupancyAdd_(oldState, -1);
    linkOccupancyAdd_(newState, 1);
  }
private:
  bool asyncConfigured() const { return m_asyncThread != 0; }
protected:
  template <typename Cxn> void addCxn_(Cxn *cxn)
  {
    m_liveCxns.add(cxn, CloseCxn{ZmRef(cxn), [](Cxn *cxn) { cxn->disconnect_(); }});
    app()->linkConnected_();
    app()->physicalConnected(cxn);
  }
  void delCxn_(ZiConnection *cxn)
  {
    m_liveCxns.del(cxn);
    cxnStopProgress_();
  }
  void beginDial_() { ++m_dialing; }
  void endDial_()
  {
    ZmAssert(m_dialing);
    --m_dialing;
    cxnStopProgress_();
  }
  void cxnStopProgress_()
  {
    if (!m_stopWaitingForCxns || m_liveCxns.count_() || m_dialing) return;
    m_stopWaitingForCxns = false;
    rxRun([this] { stop_0(); });
  }
  void downCxns()
  {
    auto i = m_liveCxns.citer();
    while (auto entry = i()) entry->val()();
  }
  bool addPending_()
  {
    if (m_pendingCxns.load_() >= app()->pendingAccepts()) return false;
    ++m_pendingCxns;
    return true;
  }
  void delPending_() { --m_pendingCxns; }

  unsigned allLinks_(Ztc::Hub::AllLinksFn fn) const
  {
    unsigned n = 0;
    auto     i = m_links.citer();
    while (Ztc::Link *link = i.key()) {
      ++n;
      fn(link);
    }
    return n;
  }
  template <typename Link> unsigned downLinks()
  {
    using DrainLinks = ZtArray<ZmRef<Link>, ZtArrayHeapID<"Ztls.Hub.Drain">>;
    unsigned capacity = m_links.count_();
    auto     links = ZtScratch(DrainLinks, capacity);
    {
      auto i = m_links.citer();
      while (Ztc::Link *base = i.key()) {
	auto link = static_cast<Link *>(base);
	// Final deref may have started a destructor waiting on this iterator.
	link->template withRef<Link>([&links](ZmRef<Link> ref) { links.push(ZuMv(ref)); });
      }
    }
    for (auto &link : links) link->down();
    return links.length();
  }
  unsigned allPools_(Ztc::Hub::AllPoolsFn) const { return 0; }

  void error_(ZeException e)
  {
    if (m_errorFn)
      m_errorFn(ZuMv(e));
    else
      ZiLogEvent(ZuMv(e));
  }
private:
  void startAsyncLoop()
  {
    if (!asyncConfigured() || m_eventLoopStarted) {
      this->started(true);
      return;
    }
    m_eventLoop.init(
      m_mx, m_asyncThread, ZiEvent::FailFn{[this](ZeException e) { error_(ZuMv(e)); }});
    m_eventLoopInit = true;
    m_eventLoop.start(
      ZiEvent::StartFn{[this](ZiEvent::StartResult result) mutable
    {
      bool ok = !result.is<ZiEvent::Exception>();
      if (!ok) error_(ZuMv(result).p<ZiEvent::Exception>());
      rxRun([this, ok]()
      {
	m_eventLoopStarted = ok;
	if (!ok) {
	  m_eventLoop.final();
	  m_eventLoopInit = false;
	}
	this->started(ok);
      });
    }});
  }

  void stopAsyncLoop()
  {
    if (m_eventLoopStarted) {
      ZmBlock<>{}([this](auto wake) mutable
      {
	m_eventLoop.stop(
	  ZiEvent::StopFn{[this, wake = ZuMv(wake)](ZiEvent::StopResult result) mutable
	{
	  if (result.is<ZiEvent::Exception>()) error_(ZuMv(result).p<ZiEvent::Exception>());
	  wake();
	}});
      });
      m_eventLoopStarted = false;
    }
    if (m_eventLoopInit) {
      m_eventLoop.final();
      m_eventLoopInit = false;
    }
  }

  void final_()
  {
    stopAsyncLoop();
    m_errorFn = ErrorFn{};
  }

  void asyncAddHandle(Zi::Handle handle, ZiEvent::HandleReadFn read)
  {
    if (ZuUnlikely(!m_eventLoopStarted)) {
      m_failedSignatureReads.push(ZuMv(read));
      error_(ZeEXCEPT(Fatal, "Ztls", "async signature registration before event-loop startup"));
      return;
    }
    m_eventLoop.run([this, handle, read = ZuMv(read)]() mutable
    {
      // A returning fatal handler still leaves a provider job outstanding.
      if (m_eventLoop.addHandle(handle, {}, read)) {
	read = {};
	return;
      }
      rxRun([this, read = ZuMv(read)]() mutable { m_failedSignatureReads.push(ZuMv(read)); });
      // addHandle already reported its fatal diagnostic, including the
      // native error where available. A returning handler retains the job.
    });
  }

  template <typename... Args> void asyncRun(Args &&...args)
  {
    if (!m_eventLoopStarted) return;
    m_eventLoop.run(ZuFwd<Args>(args)...);
  }

  void asyncDelHandle(Zi::Handle handle) { m_eventLoop.delHandle(handle); }

  void asyncSignatureStarted() { ++m_asyncSignatures; }

  void asyncSignatureFinished()
  {
    ZmAssert(m_asyncSignatures);
    if (--m_asyncSignatures || !m_stopWaitingForSignatures) return;
    m_stopWaitingForSignatures = false;
    stop_0();
  }
protected:
  void start_() { startAsyncLoop(); }

  // ZmEngine hook; public stop(done) retains done until stop_1() calls
  // stopped(true).  Returning from this function does not complete stop.
  void stop_()
  { // enter Rx thread
    rxRun([this]() { stop_0(); });
  }

  void stop_0()
  { // Rx thread - enter Tx thread
    if (m_liveCxns.count_() || m_dialing) {
      m_stopWaitingForCxns = true;
      downCxns();
      return;
    }
    if (m_asyncSignatures) {
      m_stopWaitingForSignatures = true;
      return;
    }
    txRun([this]() { stop_1(); });
  }

  void stop_1()
  { // Tx thread - complete stop
    this->stopped(true);
  }

  template <typename L> bool spawn(L &&l)
  {
    if (!m_mx || !m_mx->running()) return false;
    rxRun(ZuFwd<L>(l));
    return true;
  }

  void wake()
  {
    if (!m_mx || !m_mx->running()) return;
    rxRun([this]() { this->stopped(); });
  }

  // Ztls Rx thread
  Ztls_::Context *ctx() { return &m_ctx; }
  const Ztls_::Context *ctx() const { return &m_ctx; }

  ZuSpan<const Ztls_::Bytes> alpnList() const { return m_alpn; }

  int selectALPN(Ztls::Cxn *tls, ZuSpan<const Ztls_::Bytes> offers) const
  {
    if (!m_alpn.length()) return 0;
    unsigned best = m_alpn.length();
    for (auto offer : offers) {
      auto rank = m_alpnRanks.find(ZuCSpan{offer});
      if (rank && rank->val() < best) {
	best = rank->val();
	if (!best) break;
      }
    }
    if (best == m_alpn.length()) return Ztls_AlertNoAppProto;
    return Ztls_::negotiatedProtocol(tls, ZuCSpan{m_alpn[best]});
  }

  // Arch/Ubuntu/Debian/SLES - /etc/ssl/certs
  // Fedora/CentOS/RHEL - /etc/pki/tls/certs
  // Android - /system/etc/security/cacerts
  // FreeBSD - /usr/local/share/certs
  // NetBSD - /etc/openssl/certs
  // AIX - /var/ssl/certs
  // Windows - ROOT certificate store (using Cert* API)

  bool loadCA(ZuCSpan path) { return loadCA_(path ? path.data() : nullptr, nullptr); }
  bool loadCA(ZuCSpan path, const Certs &certs)
  { return loadCA_(path ? path.data() : nullptr, &certs); }
  bool loadCA_(const char *path, const Certs *certs)
  {
    if (!m_cacert) m_cacert = certStoreNew();
    if (!m_cacert) {
      error_(ZeEXCEPT(Error, "Ztls", "certStoreNew() failed"));
      return false;
    }
    if (!path) {
#ifndef _WIN32
      if (ZiStat{"/etc/lsb-release"}.exists()) // Arch/Ubuntu/Debian/SLES
	path = "/etc/ssl/certs";
      else if (ZiStat{"/etc/redhat-release"}.exists()) // Fedora/CentOS/RHEL
	path = "/etc/pki/tls/certs";
      else if (ZiStat{"/system/etc/security/cacerts"}.isdir()) // Android
	path = "/system/etc/security/cacerts";
      else if (ZiStat{"/usr/local/share/certs"}.isdir()) // FreeBSD
	path = "/usr/local/share/certs";
      else if (ZiStat{"/etc/openssl/certs"}.isdir()) // NetBSD
	path = "/etc/openssl/certs";
      else if (ZiStat{"/var/ssl/certs"}.isdir()) // AIX
	path = "/var/ssl/certs";
      else // unknown - default to LSB
	path = "/etc/ssl/certs";
#else
      auto result = certStoreLoadWindowsRoots(m_cacert);
      if (result.is<ZeException>()) {
	error_(ZuMv(result).p<ZeException>());
	return false;
      }
#endif
    }
    if (path) {
      bool	  ok;
      const char *function;
      if (ZiStat{path}.isdir()) {
	function = "certStoreLoadPath";
	ok = certStoreLoadPath(m_cacert, path);
      } else {
	function = "certStoreLoadFile";
	ok = certStoreLoadFile(m_cacert, path);
      }
      if (!ok) {
	error_(ZeEXCEPT(Error, "Ztls", ([function, path](auto &s) {
	  s << function << "(\"" << path << "\") failed";
	})));
	return false;
      }
    }
    if (certs) {
      unsigned n = certs->length();
      for (unsigned i = 0; i < n; ++i) {
	const auto &cert = (*certs)[i];
	if (!certStoreAddCA(m_cacert, cert)) {
	  error_(ZeEXCEPT(Error, "Ztls", "certStoreAddCA() failed"));
	  return false;
	}
      }
    }
    if (m_verify) verifyCertFree(m_verify);
    m_verify = verifyCertNew(m_cacert);
    if (!m_verify) {
      error_(ZeEXCEPT(Error, "Ztls", "verifyCertNew() failed"));
      return false;
    }
    m_ctx.verifyCertificate = verifyCertHook(m_verify);
    return true;
  }
protected:
  void initALPN(const ParamStrings &alpn, bool server)
  {
    m_alpnRanks.clean();
    m_alpn = {};
    m_alpnData = {};
    if (!alpn.length()) return;
    unsigned bytes = 0;
    for (auto &s : alpn) bytes += s.length();
    if (bytes) m_alpnData.ensure(bytes);
    m_alpn.ensure(alpn.length());
    for (auto &s : alpn) {
      unsigned offset = m_alpnData.length();
      m_alpnData << ZuBSpan{s};
      m_alpn.push(Ztls_::Bytes{m_alpnData.data() + offset, s.length()});
      if (server) {
	ZuCSpan name{m_alpnData.data() + offset, s.length()};
	if (!m_alpnRanks.find(name)) m_alpnRanks.add(name, m_alpn.length() - 1);
      }
    }
  }
private:
  void initCipherSuites()
  {
#if ZtlsFusion
    if (Ztls_::fusionSupported()) {
      static const Ztls_::CipherSuite fusionAes256gcmsha384 = {.id = Ztls_SuiteAes256gcmSHA384,
	.aead = &Ztls_::fusionAes256gcm,
	.hash = &Ztls_::opensslSha384,
	.name = Ztls_SuiteStrAes256gcm};
      static const Ztls_::CipherSuite fusionAes128gcmsha256 = {.id = Ztls_SuiteAes128gcmSHA256,
	.aead = &Ztls_::fusionAes128gcm,
	.hash = &Ztls_::opensslSha256,
	.name = Ztls_SuiteStrAes128gcm};
      // Non-temporal fusion decrypt is not exact-in-place safe: it overwrites
      // ciphertext before GHASH finishes reading it. Use normal fusion AEADs.
      const Ztls_::CipherSuite *const suites[] = {
	&fusionAes256gcmsha384, &fusionAes128gcmsha256,
#if ZtlsOpenSSLHaveChaCha
	&Ztls_::opensslChachasha256,
#endif
      };
      m_ctx.cipherSuites = Ztls_::SuiteSpan{suites};
      return;
    }
#endif
    m_ctx.cipherSuites = Ztls_::opensslCipherSuites;
  }

  using AllocatorRef = Zi::IOBufAllocator *;

  // stable after init(); m_errorFn is cleared during final()
  const ZuID		m_id;
  AllocatorRef		m_rxAllocator = nullptr;
  AllocatorRef		m_rxPktAllocator = nullptr;
  AllocatorRef		m_txPktAllocator = nullptr;
  ZiMultiplex		*m_mx = nullptr;
  ErrorFn		m_errorFn;
  Ztls_::Context	m_ctx{};
  ALPNData		m_alpnData;
  ALPN			m_alpn;
  ALPNRanks		m_alpnRanks;
  CertStore		*m_cacert = nullptr;
  VerifyCert		*m_verify = nullptr;
  unsigned		m_rxThread = 0;
  unsigned		m_txThread = 0;
  // Rx-owned. Stop keeps readiness delivery active through retirement.
  FailedSignatureReads	m_failedSignatureReads;
  unsigned		m_asyncSignatures = 0;
  bool			m_stopWaitingForSignatures = false;
  unsigned		m_asyncThread = 0;
  bool			m_registered = false;

  // shared
  // Exceptional lock-guarded registry used by lifecycle and telemetry callers.
  Links			m_links;
  OwnedLinks		m_ownedLinks;
  LiveCxns		m_liveCxns;
  ZmAtomic<unsigned>	m_pendingCxns{0};
  unsigned		m_dialing = 0;
  bool			m_stopWaitingForCxns = false;

  // Exceptional lifecycle/async coordinator.  Lifecycle code initializes,
  // starts, stops, and finalizes it; internal I/O runs on m_asyncThread.
  alignas(Zm::CacheLineSize)
  ZiEventLoop		m_eventLoop;
  bool			m_eventLoopInit = false;
  bool			m_eventLoopStarted = false;
};

// CRTP - implementation must conform to the following interface:
#if 0
struct App : public Client<App> {
  using RxBufAlloc = Ztls::RxBufAlloc<>;
  using TxBufAlloc = Ztls::TxBufAlloc<BufSize>;

  void exception(ZmRef<ZeEvent>); // optional

  struct Link : public CliLink<App, Link, RxBufAlloc> {
    // Ztls Rx thread - handshake completed
    void connected(Ztls::Connected);

    void disconnected(bool peer); // Ztls Rx thread
    void connectFailed(bool transient); // I/O Tx thread

    // process() should return:
    // +ve - consumed some data and can continue
    // 0   - more data needed - leave buffers queued
    // -ve - disconnect, abandon any remaining Rx data
    int process(RxStream &); // process received data

    unsigned reconnFreq() const; // optional
  };
};
#endif
template <typename App> class Client : public Hub<App> {
template <typename, typename, typename> friend class CliLink;
friend ZmEngine<App>;
public:
  using Base = Hub<App>;
friend Base;

  using Base::error_;
  using Base::loadCA;

  const App *app() const { return static_cast<const App *>(this); }
  App *app() { return static_cast<App *>(this); }

  Client() { }
  ~Client() { signCertFree(m_sign); }

  // specify certPath and keyPath for mTLS
  bool init(ClientParams params);
  void connectPending(Host server, ZiIP remote, uint16_t port);
  void cancelPending() { this->rxInvoke([this] { cancelPending_(); }); }
  void pendingConnectFailed(bool) { error_(ZeEXCEPT(Error, "Ztls", "pending connect failed")); }
  bool dialStarted_(ZiConnection *cxn, uint64_t gen)
  {
    this->endDial_();
    if (!this->running() || m_dialSerial != gen) return false;
    m_pendingCxn = cxn;
    return true;
  }
  void dialFailed_(uint64_t gen, bool transient)
  {
    this->endDial_();
    if (this->running() && m_dialSerial == gen) app()->pendingConnectFailed(transient);
  }
  void pendingRetired_(ZiConnection *cxn)
  {
    if (m_pendingCxn == cxn) m_pendingCxn = nullptr;
  }

  void final() { Base::final(); }
protected:
  unsigned reconnFreq() const { return 0; } // default
  void stop_()
  {
    this->rxRun([this] {
      cancelPending_();
      this->template downLinks<typename App::Link>();
      this->stop_0();
    });
  }
private:
  void cancelPending_()
  {
    ++m_dialSerial;
    if (auto cxn = ZuMv(m_pendingCxn)) {
      using Cxn = LinkCxn<App, typename App::Link>;
      static_cast<Cxn *>(cxn.ptr())->disconnect_(false);
    }
  }
  // stable after init(); released by the destructor
  PK::Key		m_ownedKey;
  const PK::Key		*m_key = nullptr;
  SignCert		*m_sign = nullptr;
  ZmRef<PK::AnyPK>	m_keyRef;
  ZmRef<ZiConnection>	m_pendingCxn;
  uint64_t		m_dialSerial = 0;
};

template <typename App>
void Client<App>::connectPending(Host server, ZiIP remote, uint16_t port)
{
  auto app = this->app();
  app->rxInvoke([this, app, server = ZuMv(server), remote, port]() mutable {
    if (!this->running()) return;
    cancelPending_();
    auto gen = m_dialSerial;
    this->beginDial_();
    using Cxn = LinkCxn<App, typename App::Link>;
    this->mx()->connect(
      ZiConnectFn{[app, server = ZuMv(server), gen](const ZiCxnInfo &ci) mutable
	-> ZiConnection * { return new Cxn(app, ci, ZuMv(server), gen); }},
      ZiFailFn{[app, gen](bool transient) {
	app->rxRun([app, gen, transient] { app->dialFailed_(gen, transient); });
      }}, ZiIP{}, 0, remote, port, app->rxPktAllocator());
  });
}

template <typename App> bool Client<App>::init(ClientParams params)
{
  using Cxn = LinkCxn<App, typename App::Link>;

  if (bool(params.certPath()) != bool(params.keyPath())) {
    auto errorFn = params.errorFn() ? params.errorFn() : defaultErrorFn();
    errorFn(ZeEXCEPT(Error, "Ztls", "client certPath and keyPath must be configured together"));
    return false;
  }
  if (params.certPath() && params.key()) {
    auto errorFn = params.errorFn() ? params.errorFn() : defaultErrorFn();
    errorFn(
      ZeEXCEPT(Error, "Ztls", "client path and in-memory credentials are mutually exclusive"));
    return false;
  }

  return Base::init_(
    ZuMv(params), [this](ClientParams &params) -> bool
  {
    struct SaveSessionTicket : Ztls_::SaveTicket {
      int call(Ztls::Cxn *tls, Ztls_::Bytes input) override
      {
	auto cxn = static_cast<Cxn *>(*Ztls_::dataPtr(tls));
	if (cxn) cxn->saveTicket_(input);
	return 0;
      }
    };
    static SaveSessionTicket saveTicketHook;
    auto		     ctx = this->ctx();
    ctx->onClientHello = nullptr;
    ctx->saveTicket = &saveTicketHook;
    ctx->signCertificate = nullptr;
    ctx->encryptTicket = nullptr;
    ctx->requireCliAuth = 0;
    if (!loadCA(ZuCSpan{params.caPath()}, params.caCerts())) return false;

    if (params.certPath() && params.keyPath()) {
      if (!loadCerts(ctx, params.certPath().data())) return false;
      if (!PK::loadPEM(m_ownedKey, params.keyPath().data())) return false;
      m_key = &m_ownedKey;
      m_sign = signCertNew(*m_key);
      if (!m_sign) {
	m_ownedKey.reset(nullptr);
	m_key = nullptr;
	return false;
      }
      ctx->signCertificate = signCertHook(m_sign);
    } else if (params.key()) {
      m_keyRef = ZuMv(params).key();
      const auto &certs = params.certs();
      unsigned	  n = certs.length();
      auto	  spans = ZtScratch(CertSpansScratch, n);
      for (unsigned i = 0; i < n; ++i) spans.push(certs[i]);
      m_key = &m_keyRef->key;
      m_sign = signCertNew(*m_key);
      if (!m_sign) {
	m_key = nullptr;
	m_keyRef = {};
	return false;
      }
      if (!loadCertsDER(ctx, spans, *m_key)) {
	signCertFree(m_sign);
	m_sign = nullptr;
	m_key = nullptr;
	m_keyRef = {};
	return false;
      }
      ctx->signCertificate = signCertHook(m_sign);
    }
    return true;
  });
}

// CRTP - implementation must conform to the following interface:
#if 0
struct App : public Server<App> {
  using RxBufAlloc = Ztls::RxBufAlloc<>;
  using TxBufAlloc = Ztls::TxBufAlloc<BufSize>;

  void exception(ZmRef<ZeEvent>); // optional

  struct Link : public SrvLink<App, Link, RxBufAlloc> {
    // Ztls Rx thread - handshake completed
    void connected(Ztls::Connected);

    void disconnected(bool peer); // Ztls Rx thread
    void connectFailed(bool transient); // I/O Tx thread

    // process() should return:
    // +ve - consumed some data and can continue
    // 0   - more data needed - leave buffers queued
    // -ve - disconnect, abandon any remaining Rx data
    int process(RxStream &); // process received data
  };

  Link::Cxn *accepted(const ZiCxnInfo &ci) {
    // ... potentially return nullptr if too many open connections
    return new Link::Cxn(this, ci, ownLink(ZmRef{new Link(this)}));
  }

  ZiIP localIP() const;
  unsigned localPort() const;
  unsigned nAccepts() const; // optional
  unsigned rebindFreq() const; // optional

  void listening(const ZiListenInfo &info); // optional
  void listenFailed(bool transient); // optional - can re-schedule listen()
};
#endif
template <typename App_> class Server : public Hub<App_> {
friend ZmEngine<App_>;
public:
  using App = App_;
  using Base = Hub<App>;
friend Base;

  using Base::loadCA;
  using Base::mx;
  using Base::error_;
  using Base::stop;

  const App *app() const { return static_cast<const App *>(this); }
  App *app() { return static_cast<App *>(this); }

  Server() { }
  ~Server() { release_(); }
private:
  void release_()
  {
    ticketKeyFree(m_ticketKey);
    m_ticketKey = nullptr;
    signCertFree(m_sign);
    m_sign = nullptr;
    m_ownedKey.reset(nullptr);
    m_key = nullptr;
  }
public:
  bool init(ServerParams params);
  bool tlsServer() const { return true; }
  unsigned pendingAccepts() const { return m_pendingAccepts; }
  unsigned pendingTimeout() const { return m_pendingTimeout; }

  void final()
  {
    Base::final();
    release_();
  }

  void listen()
  {
    if (!this->running()) return;
    mx()->listen(
      ZiListenFn{app(),
	[](App *app, const ZiListenInfo &info)
    {
      auto server = static_cast<Server *>(app);
      server->rxRun([server, info = ZiListenInfo{info}]() { server->listening_(info); });
    }},
      ZiFailFn{app(),
	[](App *app, bool transient)
    {
      auto server = static_cast<Server *>(app);
      server->rxRun([server, transient]() { server->listenFailed_(transient); });
    }},
      ZiConnectFn{
	app(), [](App *app, const ZiCxnInfo &ci) -> ZiConnection * { return app->accepted(ci); }},
      app()->localIP(), app()->localPort(), app()->nAccepts(), app()->rxPktAllocator(),
      ZiCxnOptions());
  }

  void stopListening()
  {
    mx()->del(&m_rebindTimer);
    if (m_listening) mx()->stopListening(m_listenIP, m_listenPort);
    m_listening = false;
  }

  void linkConnected_()
  {
    ZiAssert(
      this->rxInvoked(), "Ztls", (), "TLS server link admission outside Rx thread", return);
    ++m_pending;
  }
  void linkDisconnected_()
  {
    ZiAssert(
      this->rxInvoked(), "Ztls", (), "TLS server link completion outside Rx thread", return);
    ZiAssert(m_pending, "Ztls", (), "TLS server disconnect without pending connection", return);
    if (!--m_pending && this->stopping() && m_stopDrained) Base::stop_0();
  }
  void physicalRetired_(bool wasBound)
  {
    if (wasBound) app()->linkDisconnected_();
    else linkDisconnected_();
  }
protected:
  unsigned nAccepts() const { return 8; }   // default
  unsigned rebindFreq() const { return 0; } // default

  void listening_(const ZiListenInfo &info)
  {
    ZiAssert(this->rxInvoked(), "Ztls", (), "TLS listen completion outside Rx thread", return);
    if (!this->running()) {
      m_listenClosing = true;
      mx()->stopListening(info.ip, info.port);
      return;
    }
    m_listenIP = info.ip;
    m_listenPort = info.port;
    m_listening = true;
    app()->listening(info);
  }
  void listenFailed_(bool transient)
  {
    ZiAssert(this->rxInvoked(), "Ztls", (), "TLS listen failure outside Rx thread", return);
    if (!this->running()) return;
    app()->listenFailed(transient);
  }

  void listening(const ZiListenInfo &info)
  { // default
    ZiLOG(Info, "Ztls", ([info](auto &s) {
      s << "listening(" << info.ip << ':' << info.port << ')';
    }));
  }
  void listenFailed(bool transient)
  { // default
    unsigned rebindFreq = app()->rebindFreq();
    if (transient && rebindFreq > 0)
      app()->mx()->add(
	&m_rebindTimer, Zm::now(rebindFreq), ZmScheduler::Update,
	[this](auto &&arm) { return arm([this]() { listen(); }); }, app()->rxThread());
    else
      app()->error_(ZeEXCEPT(Error, "Ztls", ([transient](auto &s) {
	s << "listen() failed " << (transient ? "(transient)" : "");
      })));
  }

  // ZmEngine hook.  Public stop(done) retains done until Base::stop_1()
  // calls stopped(true) after every continuation below has drained.
  void stop_()
  {
    this->rxRun([this]() { stopRx_(); });
  }

  void stopRx_()
  {
    ZiAssert(
      this->rxInvoked(), "Ztls", (), "TLS server stop initialization outside Rx thread", return);
    stopListening();
    m_stopDrained = false;
    // Stop the listener on the I/O Rx shard before draining accepted
    // connections on our Rx shard; down() requires the installed m_cxn.
    mx()->rxRun([this]() { this->rxRun([this]() { stop_0(); }); });
  }

  void stop_0()
  {
    ZiAssert(this->rxInvoked(), "Ztls", (), "TLS server stop drain outside Rx thread", return);
    if (m_listenClosing) {
      m_listenClosing = false;
      // A late bind queued its close after the initial I/O barrier. Drain that
      // close and any accepted-connection notifications before downLinks().
      mx()->rxRun([this]() { this->rxRun([this]() { stop_0(); }); });
      return;
    }
    // Link lifetime can extend beyond disconnect completion. Count accepted
    // connections until their completion, not retained telemetry links.
    this->template downLinks<typename App::Link>();
    this->downCxns();
    this->rxRun([this]() { stop_2(); });
  }

  void stop_2()
  {
    ZiAssert(
      this->rxInvoked(), "Ztls", (), "TLS server stop completion outside Rx thread", return);
    m_stopDrained = true;
    if (!m_pending) Base::stop_0();
  }
private:
  // stable after init(); released by the destructor
  PK::Key		m_ownedKey;
  const PK::Key		*m_key = nullptr;
  SignCert		*m_sign = nullptr;
  TicketKey		*m_ticketKey = nullptr;
  unsigned		m_pendingAccepts = 0;
  unsigned		m_pendingTimeout = 0;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  ZmScheduler::Timer	m_rebindTimer;
  unsigned		m_pending = 0;
  ZiIP			m_listenIP;
  uint16_t		m_listenPort = 0;
  bool			m_listening = false;
  bool			m_listenClosing = false;
  bool			m_stopDrained = false;
};

template <typename App> bool Server<App>::init(ServerParams params)
{
  using Cxn = LinkCxn<App, typename App::Link>;

  m_stopDrained = false;
  m_pendingAccepts = params.pendingAccepts();
  m_pendingTimeout = params.pendingTimeout();

  if (!params.certPath()) {
    auto errorFn = params.errorFn() ? params.errorFn() : defaultErrorFn();
    errorFn(ZeEXCEPT(Error, "Ztls", "server certPath is required"));
    return false;
  }
  if (!params.keyPath()) {
    auto errorFn = params.errorFn() ? params.errorFn() : defaultErrorFn();
    errorFn(ZeEXCEPT(Error, "Ztls", "server keyPath is required"));
    return false;
  }

  return Base::init_(
    ZuMv(params), [this](const ServerParams &params) -> bool
  {
    struct ClientHelloHook : Ztls_::OnClientHello {
      int call(Ztls::Cxn *tls, Ztls_::CliHelloParams *params) override
      {
	auto cxn = static_cast<Cxn *>(*Ztls_::dataPtr(tls));
	return cxn ? cxn->onClientHello_(params) : 0;
      }
    };
    static ClientHelloHook cliHelloHook;
    auto		   ctx = this->ctx();
    ctx->onClientHello = &cliHelloHook;
    ctx->signCertificate = nullptr;
    ctx->encryptTicket = nullptr;
    ctx->saveTicket = nullptr;
    ctx->requireCliAuth = params.mTLS() ? 1 : 0;
    ctx->maxEarlyDataSize = 0;
    ctx->ticketLifetime = params.cacheTimeout() < 0 ? 86400 : params.cacheTimeout();
    if (!loadCA(ZuCSpan{params.caPath()})) return false;

    if (!loadCerts(ctx, params.certPath().data())) return false;
    if (!PK::loadPEM(m_ownedKey, params.keyPath().data())) return false;
    m_key = &m_ownedKey;
    m_sign = signCertNew(*m_key);
    if (!m_sign) {
      m_ownedKey.reset(nullptr);
      m_key = nullptr;
      return false;
    }
    if (params.asyncThread() && !signCertAsync(m_sign, true)) {
      error_(ZeEXCEPT(Error, "Ztls", "async server certificate signing is unsupported"));
      return false;
    }
    ctx->signCertificate = signCertHook(m_sign);
    if (!m_ticketKey) m_ticketKey = ticketKeyNew();
    if (!m_ticketKey) return false;
    ctx->encryptTicket = ticketEncryptHook(m_ticketKey);
    return true;
  });
}

} // namespace Ztls

// Ztls_HH
#endif

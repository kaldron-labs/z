//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// socket I/O multiplexing

#ifndef ZiMultiplex_HH
#define ZiMultiplex_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <stdint.h>
#include <string.h>

#include <zof/ZuArray.hh>
#include <zof/ZuAssert.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuFmt.hh>
#include <zof/ZuHash.hh>
#include <zof/ZuObject.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuString.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmAssert.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmRWLock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmList.hh>
#include <zof/ZmRBTree.hh>

#include <zof/ZtEnum.hh>
#include <zof/ZtArray.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiPlatform.hh>
#include <zof/ZiIP.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZiIOContext.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxParams.hh>
#include <zof/ZtcMx.hh>


#if ZiMultiplex_DEBUG
#include <zof/ZmBackTracer.hh>
#endif

#if ZiMultiplex_DEBUG
#define ZiDEBUG(mx, e) do { if ((mx)->debug()) ZiLOG(Debug, "ZiMultiplex", (e)); } while (0)
#else
#define ZiDEBUG(mx, e) (void())
#endif

class ZiConnection;
class ZiMultiplex;

#if ZiMultiplex_FILTER
using FilterFn = ZmFn<bool(ZiConnection *, uint8_t *, unsigned),
  ZmFnHeapID<"ZiMultiplex.FilterFn">>;
#endif

class ZiCxnOptions;
struct ZiCxnInfo;

// transient
using ZiFailFn = ZmFn<void(bool), ZmFnHeapID<"ZiMultiplex.FailFn">>;

#ifdef _WIN32
using ZiIPv6MReq = IPV6_MREQ;
#else
using ZiIPv6MReq = struct ipv6_mreq;
#endif

// multicast subscription request (IGMP/MLD Report)
class ZiMReq {
public:
  using Req = ZuUnion<void, ip_mreq, ZiIPv6MReq>;
  enum {
    Null = Req::Index<void>{},
    V4 = Req::Index<ip_mreq>{},
    V6 = Req::Index<ZiIPv6MReq>{}
  };
  ZuAssert(Null == ZiIPType::Null);
  ZuAssert(V4 == ZiIPType::V4);
  ZuAssert(V6 == ZiIPType::V6);

  ZiMReq() = default;
  ZiMReq(const ZiIP &addr, const ZiIP &mif) {
    if (addr.type() != ZiIPType::V4 || mif.type() != ZiIPType::V4) {
      m_req.type_(Null);
      return;
    }
    m_req.p<V4>(ip_mreq{});
    m_req.p<V4>().imr_multiaddr = addr.inAddr();
    m_req.p<V4>().imr_interface = mif.inAddr();
  }
  ZiMReq(const ZiIP &addr, unsigned ifIndex) {
    if (addr.type() != ZiIPType::V6) {
      m_req.type_(Null);
      return;
    }
    m_req.p<V6>(ZiIPv6MReq{});
    m_req.p<V6>().ipv6mr_multiaddr = addr.in6Addr();
    m_req.p<V6>().ipv6mr_interface = ifIndex;
  }

  explicit ZiMReq(const struct ip_mreq &m) :
      m_req{m} { }
  ZiMReq &operator =(const struct ip_mreq &m) {
    m_req.p<V4>(m);
    return *this;
  }

  ZiIPType::T type() const { return m_req.type(); }

  bool equals(const ZiMReq &m) const {
    if (type() != m.type()) return false;
    switch (type()) {
      case ZiIPType::V4:
	return addr() == m.addr() && mif() == m.mif();
      case ZiIPType::V6:
	return addr() == m.addr() && ifIndex() == m.ifIndex();
      default:
	return true;
    }
  }
  int cmp(const ZiMReq &m) const {
    int r;
    if (r = ZuCompare(type(), m.type())) return r;
    switch (type()) {
      case ZiIPType::V4:
	if (r = addr().cmp(m.addr())) return r;
	return mif().cmp(m.mif());
      case ZiIPType::V6:
	if (r = addr().cmp(m.addr())) return r;
	return ZuCompare(ifIndex(), m.ifIndex());
      default:
	return 0;
    }
  }
  friend inline bool operator ==(const ZiMReq &l, const ZiMReq &r) {
    return l.equals(r);
  }
  friend inline int operator <=>(const ZiMReq &l, const ZiMReq &r) {
    return l.cmp(r);
  }

  bool operator !() const {
    switch (type()) {
      case ZiIPType::V4:
	return !addr() && !mif();
      case ZiIPType::V6:
	return !addr() && !ifIndex();
      default:
	return true;
    }
  }
  ZuOpBool

  uint32_t hash() const {
    switch (type()) {
      case ZiIPType::V4:
	return ZuHash<uint8_t>::hash(type()) ^ addr().hash() ^ mif().hash();
      case ZiIPType::V6:
	return ZuHash<uint8_t>::hash(type()) ^
	  addr().hash() ^ ZuBoxed(ifIndex()).hash();
      default:
	return ZuHash<uint8_t>::hash(type());
    }
  }

  template <typename S> void print(S &s) const {
    switch (type()) {
      case ZiIPType::V4:
	s << addr() << "->" << mif();
	break;
      case ZiIPType::V6:
	s << addr() << "->" << ZuBoxed(ifIndex());
	break;
      default:
	s << "null";
	break;
    }
  }

  ZiIP addr() const {
    switch (type()) {
      case ZiIPType::V4:
	return ZiIP{m_req.p<V4>().imr_multiaddr};
      case ZiIPType::V6:
	return ZiIP{m_req.p<V6>().ipv6mr_multiaddr};
      default:
	return ZiIP{};
    }
  }
  ZiIP mif() const {
    return type() == ZiIPType::V4 ?
      ZiIP{m_req.p<V4>().imr_interface} : ZiIP{};
  }
  unsigned ifIndex() const {
    return type() == ZiIPType::V6 ? m_req.p<V6>().ipv6mr_interface : 0;
  }

  const ip_mreq &ipMReq() const { return m_req.p<V4>(); }
  ip_mreq &ipMReq() { return m_req.p<V4>(); }
  const ZiIPv6MReq &ip6MReq() const { return m_req.p<V6>(); }
  ZiIPv6MReq &ip6MReq() { return m_req.p<V6>(); }

  struct Traits : public ZuBaseTraits<ZiMReq> { enum { IsPOD = 1 }; };
  friend Traits ZuTraitsType(ZiMReq *);

  friend ZuPrintFn ZuPrintType(ZiMReq *);

private:
  Req			m_req;
};

// Inline multicast memberships per socket; override for applications joining
// multiple groups. The default keeps single-group socket options allocation-free.
#ifndef ZiCxnOptions_NMReq
#define ZiCxnOptions_NMReq 1
#endif

// protocol/socket options
namespace ZiCxnFlags {
  // U - create UDP socket (default TCP)
  // M - combine with U for multicast server socket
  // L - combine with M and U for multicast loopback
  // K - set SO_KEEPALIVE socket option
  // D - enable Nagle algorithm (no TCP_NODELAY)
  // R - add IP Router Alert to outbound raw packets

  ZtFlags_(ZiCxnFlags, uint8_t,
    UDP, Multicast, LoopBack, KeepAlive, Nagle, RouterAlert);
  ZtFlagsMap(ZiAPI, ZiCxnFlags, Map, "U", "M", "L", "K", "D", "R");
}

class ZiCxnOptions {
  using MReqs = ZuArray<ZiMReq, ZiCxnOptions_NMReq>;

public:
  ZiCxnOptions() = default;
  ZiCxnOptions(const ZiCxnOptions &) = default;
  ZiCxnOptions &operator =(const ZiCxnOptions &) = default;
  ZiCxnOptions(ZiCxnOptions &&) = default;
  ZiCxnOptions &operator =(ZiCxnOptions &&) = default;

  uint32_t flags() const { return m_flags; }
  ZiCxnOptions &flags(uint32_t flags) {
    m_flags = flags;
    return *this;
  }
  bool udp() const {
    using namespace ZiCxnFlags;
    return m_flags & UDP();
  }
  ZiCxnOptions &udp(bool b) {
    using namespace ZiCxnFlags;
    b ? (m_flags |= UDP()) : (m_flags &= ~UDP());
    return *this;
  }
  bool multicast() const {
    using namespace ZiCxnFlags;
    return m_flags & Multicast();
  }
  ZiCxnOptions &multicast(bool b) {
    using namespace ZiCxnFlags;
    b ? (m_flags |= Multicast()) : (m_flags &= ~Multicast());
    return *this;
  }
  bool loopBack() const {
    using namespace ZiCxnFlags;
    return m_flags & LoopBack();
  }
  ZiCxnOptions &loopBack(bool b) {
    using namespace ZiCxnFlags;
    b ? (m_flags |= LoopBack()) : (m_flags &= ~LoopBack());
    return *this;
  }
  bool routerAlert() const { return m_flags & ZiCxnFlags::RouterAlert(); }
  ZiCxnOptions &routerAlert(bool b) {
    b ? (m_flags |= ZiCxnFlags::RouterAlert()) : (m_flags &= ~ZiCxnFlags::RouterAlert());
    return *this;
  }
  bool keepAlive() const {
    using namespace ZiCxnFlags;
    return m_flags & KeepAlive();
  }
  ZiCxnOptions &keepAlive(bool b) {
    using namespace ZiCxnFlags;
    b ? (m_flags |= KeepAlive()) : (m_flags &= ~KeepAlive());
    return *this;
  }
  const MReqs &mreqs() const {
    return m_mreqs;
  }
  void mreq(const ZiMReq &mreq) { m_mreqs.push(mreq); }
  const ZiIP &mif() const { return m_mif; }
  ZiCxnOptions &mif(ZiIP ip) {
    m_mif = ip;
    return *this;
  }
  unsigned mifIndex() const { return m_mifIndex; }
  ZiCxnOptions &mifIndex(unsigned i) {
    m_mifIndex = i;
    return *this;
  }
  const unsigned &ttl() const { return m_ttl; }
  ZiCxnOptions &ttl(unsigned i) {
    m_ttl = i;
    return *this;
  }
  bool multicastValid(ZiIPType::T type) const {
    if (type != ZiIPType::V4 && type != ZiIPType::V6) return false;
    if (type == ZiIPType::V4 && !!m_mif && m_mif.type() != ZiIPType::V4)
      return false;
    if (type == ZiIPType::V6 && !!m_mif) return false;
    for (unsigned i = 0, n = m_mreqs.length(); i < n; i++) {
      const auto &req = m_mreqs[i];
      if (req.type() != type || !req.addr().multicast()) return false;
    }
    return true;
  }
  bool nagle() const {
    using namespace ZiCxnFlags;
    return m_flags & Nagle();
  }
  ZiCxnOptions &nagle(bool b) {
    using namespace ZiCxnFlags;
    b ? (m_flags |= Nagle()) : (m_flags &= ~Nagle());
    return *this;
  }

  bool equals(const ZiCxnOptions &o) const {
    using namespace ZiCxnFlags;
    if (m_flags != o.m_flags) return false;
    if (!(m_flags & Multicast())) return true;
    return m_mreqs == o.m_mreqs &&
      m_mif == o.m_mif && m_mifIndex == o.m_mifIndex && m_ttl == o.m_ttl;
  }
  int cmp(const ZiCxnOptions &o) const {
    using namespace ZiCxnFlags;
    int i;
    if (i = ZuCompare(m_flags, o.m_flags)) return i;
    if (!(m_flags & Multicast())) return i;
    if (i = m_mreqs.cmp(o.m_mreqs)) return i;
    if (i = m_mif.cmp(o.m_mif)) return i;
    if (i = ZuCompare(m_mifIndex, o.m_mifIndex)) return i;
    return ZuCompare(m_ttl, o.m_ttl);
  }
  friend inline bool operator ==(const ZiCxnOptions &l, const ZiCxnOptions &r) {
    return l.equals(r);
  }
  friend inline int operator <=>(const ZiCxnOptions &l, const ZiCxnOptions &r) {
    return l.cmp(r);
  }

  uint32_t hash() const {
    using namespace ZiCxnFlags;
    uint32_t code = ZuHash<uint32_t>::hash(m_flags);
    if (!(m_flags & Multicast())) return code;
    return code ^ m_mreqs.hash() ^ m_mif.hash() ^
      ZuBoxed(m_mifIndex).hash() ^ ZuBoxed(m_ttl).hash();
  }

  template <typename S> void print(S &s) const {
    using namespace ZiCxnFlags;
    s << "flags=" << Map::Print{m_flags};
    if (m_flags & Multicast()) {
      s << " mreqs={";
      for (unsigned i = 0, n = m_mreqs.length(); i < n; i++) {
	if (i) s << ',';
	s << m_mreqs[i];
      }
      s << "} mif=" << m_mif <<
	" mifIndex=" << ZuBoxed(m_mifIndex) <<
	" TTL=" << ZuBoxed(m_ttl);
    }
  }

  friend ZuPrintFn ZuPrintType(ZiCxnOptions *);

private:
  MReqs			m_mreqs;
  ZiIP			m_mif;
  unsigned		m_mifIndex = 0;
  unsigned		m_ttl = 0;
  ZiCxnFlags::T		m_flags = 0;
};

// listener info (socket, accept queue size, local IP/port, options)
struct ZiListenInfo {
  Zi::Socket		socket;
  unsigned		nAccepts = 0;
  ZiIP			ip;
  uint16_t		port = 0;
  ZiCxnOptions		options;
  Zi::IOBufAllocator	*rxAllocator = nullptr;

  template <typename S> void print(S &s) const {
    s << "socket=" << ZuBoxed(socket) <<
      " nAccepts=" << nAccepts <<
      " options={" << options <<
      "} localAddr=" << ip << ':' << port;
  }
  friend ZuPrintFn ZuPrintType(ZiListenInfo *);
};

// cxn information (direction, socket, local & remote endpoints, options)
ZtEnumNS(ZiAPI, ZiCxnType, int8_t, TCPIn, TCPOut, UDP, Raw);

struct ZiCxnInfo { // pure aggregate, no ctor
  ZiCxnOptions		options;
  ZiSockAddr		local;
  ZiSockAddr		remote;
  Zi::IOBufAllocator	*rxAllocator = nullptr;
  Zi::Socket		socket = Zi::nullSocket();
  int			type = -1;	// ZiCxnType
  uint32_t		mps = ~uint32_t(0); // payload limit, all ones if unknown
  uint8_t		ipProtocol = 0;

  ZiIPType::T ipType() const {
    if (type == -1) return ZiIPType::Null;
    if (auto family = local.type()) return family;
    if (auto family = remote.type()) return family;
    return ZiIPType::V4;
  }

  bool tcp() const { return type == ZiCxnType::TCPIn || type == ZiCxnType::TCPOut; }
  bool datagram() const { return type == ZiCxnType::UDP || type == ZiCxnType::Raw; }

  bool operator !() const { return type == -1; }
  ZuOpBool

  template <typename S> void print(S &s) const {
    s << "type=" << ZiCxnType::name(type) <<
      " socket=" << ZuBoxed(socket) <<
      " options={" << options << "} ";
    s << "localAddr=" << local.ip() << ':' << local.port() <<
      " remoteAddr=" << remote.ip() << ':' << remote.port();
  }
  friend ZuPrintFn ZuPrintType(ZiCxnInfo *);
};

using ZiListenFn = ZmFn<void(const ZiListenInfo &),
  ZmFnHeapID<"ZiMultiplex.ListenFn">>;
using ZiConnectFn = ZmFn<ZiConnection *(const ZiCxnInfo &),
  ZmFnHeapID<"ZiMultiplex.ConnectFn">>;

// connection class - must be derived from and instantiated by caller
// when listen() or connect() completion is called with an OK status;
// derived class must supply connected() and disconnected() functions
// (and probably a destructor)
class ZiAPI ZiConnection :
  public ZmPolymorph
{
  ZiConnection(const ZiConnection &) = delete;
  ZiConnection &operator =(const ZiConnection &) = delete;

friend class ZiMxEpoll;
friend class ZiMxIOCP;
friend struct ZiTxContext;

public:
  using Socket = Zi::Socket;

  // index on socket
  static Zi::Socket SocketAxor(const ZiConnection *c) {
    return c->info().socket;
  }

protected:
  ZiConnection(ZiMultiplex *mx, const ZiCxnInfo &ci);

public:
  virtual ~ZiConnection();

  // recv
  void recv(ZiRxFn fn);
  void recv_(ZiRxFn fn);	// direct call from within rx thread

  // send
  void send(ZiTxFn fn);
  void send_(ZiTxFn fn);	// direct call from within tx thread

  // Blocking local-Tx drain; call only outside both mx I/O owners.
  void sync();

  // graceful disconnect (socket shutdown); then socket close
  void disconnect();

  // close abruptly without socket shutdown
  void close();

  // low-frequency - vtbl dispatch overhead is fine
  virtual void connected(ZiRxContext &rxContext) = 0;
  virtual void disconnected(bool peer) = 0;

  bool up() const {
    return m_rxUp.load_() && m_txUp.load_();
  }

  ZiMultiplex *mx() const { return m_mx; }
  const ZiCxnInfo &info() const { return m_info; }
  // for ZiMxPlugin use
  // Tx owner: deliver locally accepted bytes and select the next send, if any.
  bool executedSend(unsigned n);
  void *plugin() const { return m_plugin; }
  void plugin(void *plugin) { m_plugin = plugin; }
  ZmAtomic<unsigned> &rxUp() { return m_rxUp; }
  ZmAtomic<unsigned> &txUp() { return m_txUp; }
  ZiRxContext &rxContext() { return m_rxContext; } // Rx thread exclusive
  ZiTxContext &txContext() { return m_txContext; } // Tx thread exclusive

private:
  void errorRecv(const char *op, int status, ZeError e);
  void executedRecv(unsigned n);

  void send();
  bool validateRawSend();
  void errorSend(const char *op, int status, ZeError e);
  void syncDone();

  void disconnect(bool peer);
  void disconnect_1(bool peer);
  void close(bool peer);
  void close_1(bool peer);
  void observeSockBuf_();
  void notifyDisconnected(bool peer);

  ZmPolymorph *backend() const { return m_backend; }
  void backend(ZmRef<ZmPolymorph> state) { m_backend = ZuMv(state); }

  ZiMultiplex		*m_mx;
  ZiCxnInfo		m_info;
  void			*m_plugin = nullptr;
  ZmRef<ZmPolymorph>	m_backend; // published by the transport before connected()

  // mutable shared
  ZmAtomic<unsigned>	m_rxUp;
  ZmAtomic<unsigned>	m_txUp;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  ZiRxContext		m_rxContext;
  uint32_t		m_rxSockBuf = ZuCmp<uint32_t>::null();
  uint32_t		m_txSockBuf = ZuCmp<uint32_t>::null();

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  ZiTxContext		m_txContext;
  using SyncFn = ZmFn<void(), ZmFnHeapID<"Zi.Sync">>;
  SyncFn		m_sync;
};

// ZiMultiplex transport plugin
class ZiAPI ZiMxPlugin : public ZmPolymorph {
friend ZiMultiplex;

public:
  using AllocResult = ZuUnion<void, ZeException>;
  using StartResult = ZuUnion<void, ZeException>;
  using StopResult = ZuUnion<void, ZeException>;

  explicit ZiMxPlugin(ZiMultiplex *mx = nullptr) : m_mx(mx) { }

  ZiMultiplex *mx() const { return m_mx; }

protected:
  // Kernel socket transports use the built-in allocator for I/O buffers.
  virtual bool kernel() const { return false; }

  // The multiplexer alone drives allocator registration and the plugin lifecycle.
  // type will be one of Rx, TxUDP, TxTCP, TxRaw
  virtual Zi::IOBufPool *allocator(
    Zi::IOBufType::T type,
    unsigned size, unsigned align, unsigned count) = 0;

  // Deferred providers publish backing only after this hook succeeds.
  virtual bool deferredBacking() const { return false; }
  virtual AllocResult alloc(Zi::IOBufPool *, const Zi::IOBufPoolList &) { return {}; }

  // Called by the scheduler control thread. Implementations may dispatch to Rx.
  virtual void start() = 0;		// callback: started
  virtual void stop() = 0;		// callback: stopped

  // Release wake resources after scheduler workers have stopped.
  virtual void stopped() { }

  // Called once after the last stop, or at teardown before the first start.
  virtual void final() { }

public:
  // Rx thread functions

  virtual void rx() = 0;		// handle I/O events until woken or rxQuantum processed

  // callbacks: listening, listenFailed, accepted
  virtual void listen(
      ZiListenFn listenFn, ZiFailFn failFn, ZiConnectFn acceptFn,
      ZiIP localIP, uint16_t localPort, unsigned nAccepts,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options) = 0;
  virtual void stopListening(ZiIP localIP, uint16_t localPort) = 0;

  // callbacks: connected, connectFailed
  virtual void connect(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIPType::T ipType,
      ZiIP localIP, uint16_t localPort,
      ZiIP remoteIP, uint16_t remotePort,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options) = 0;

  // callbacks: udp, udpFailed
  virtual void udp(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIPType::T ipType,
      ZiIP localIP, uint16_t localPort,
      ZiIP remoteIP, uint16_t remotePort,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options) = 0;

  virtual void raw(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIPType::T ipType, uint8_t protocol,
      ZiIP localIP, ZiIP remoteIP,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options);

  virtual void recv(ZiConnection *) = 0;	// called from ZiConnection::recv()

  // Tx thread

  virtual void send(ZiConnection *) = 0;	// called from ZiConnection::send()

  virtual void disconnect(ZiConnection *, bool peer) = 0;	// graceful - drains
  virtual void close(ZiConnection *, bool peer) = 0;		// abrupt

  // non-Rx thread functions

  virtual void wake() = 0;		// wake up rx(), cause it to return
  virtual unsigned allQueues(Ztc::QueueMgr::AllFn) const { return 0; }

protected:
  void mx(ZiMultiplex *mx_) { m_mx = mx_; }
  virtual void mxBound() { }

private:
  ZiMultiplex	*m_mx = nullptr;
};

class ZiAPI ZiMultiplex : public ZmScheduler, public Ztc::Mx {
friend ZiConnection;
friend class ZiMxEpoll;
friend class ZiMxIOCP;

public:
  using Socket = Zi::Socket;

  ZiMultiplex(ZiMxParams mxParams = {}, ZmRef<ZiMxPlugin> plugin = {});
  ~ZiMultiplex();

  ZiMultiplex(const ZiMultiplex &) = delete;
  ZiMultiplex &operator =(const ZiMultiplex &) = delete;

  // main API
  // Pass localPort 0 for an OS-assigned port. Use ZiListenInfo::port
  // from listenFn for stopListening().
  void listen(
      ZiListenFn listenFn, ZiFailFn failFn, ZiConnectFn acceptFn,
      ZiIP localIP, uint16_t localPort, unsigned nAccepts,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = ZiCxnOptions());
  void listen_(							// Rx thread
      ZiListenFn listenFn, ZiFailFn failFn, ZiConnectFn acceptFn,
      ZiIP localIP, uint16_t localPort, unsigned nAccepts,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = ZiCxnOptions());
  void stopListening(ZiIP localIP, uint16_t localPort);
  void stopListening_(ZiIP localIP, uint16_t localPort);	// Rx thread

  void connect(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIP localIP, uint16_t localPort,
      ZiIP remoteIP, uint16_t remotePort,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = ZiCxnOptions());
  void connect_(						// Rx thread
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIP localIP, uint16_t localPort,
      ZiIP remoteIP, uint16_t remotePort,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = ZiCxnOptions());

  void udp(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIP localIP, uint16_t localPort,
      ZiIP remoteIP, uint16_t remotePort,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = ZiCxnOptions());
  void udp_(							// Rx thread
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIP localIP, uint16_t localPort,
      ZiIP remoteIP, uint16_t remotePort,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = ZiCxnOptions());

  void raw(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIP localIP, ZiIP remoteIP, uint8_t protocol,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = {});
  void raw_(
      ZiConnectFn fn, ZiFailFn failFn,
      ZiIP localIP, ZiIP remoteIP, uint8_t protocol,
      Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options = {});

  ZuUnion<void, ZeException> alloc();
  bool start();
  template <typename Fn = decltype(nullptr)>
  void start(Fn &&fn) {
    m_registration = AllocatorsClosed;
    ZmScheduler::start(ZuFwd<Fn>(fn));
  }
  bool stop();

  // Register allocators while stopped, before allocation and any I/O use.
  template <
    Zi::IOBufType::T Type = Zi::IOBufType::App,
    typename Buf = Zi::IOBuf,
    unsigned Size = ZiIOBuf_DefltSize,
    unsigned Align = ZiIOBuf_DefltAlign,
    typename HeapID = ZiIOBuf_HeapID,
    unsigned VHMaxSize = ZiIOBuf_DefltVHMaxSize,
    auto Grow = ZmGrow>
  Zi::IOBufAllocator *allocator(unsigned count = ZiIOBuf_DefltCount) {
    if (m_registration == AllocatorsClosed) return nullptr;
    ZmAssert(state() == ZmEngineState::Stopped);
    Zi::IOBufAllocator *a = nullptr;
    if constexpr (Type == Zi::IOBufType::Rx || Zi::IOBufType::transportTx(Type)) {
      if (!m_kernel) {
	auto pool = bufPool(Type, Size, Align, count);
	if (!pool) return nullptr;
	a = new Zi::IOBufPoolAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>(
	  this, pool);
      }
    }
    if (!a)
      a = new Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>(this);
    m_allocators.pushNode(a);
    return a;
  }

  // Look up an existing registration without reopening allocator registration.
  // Callers serialize setup; after alloc(), the registration list is immutable.
  template <typename Allocator> Allocator *findAllocator() {
    auto i = m_allocators.iter();
    while (auto allocator = i())
      if (auto match = dynamic_cast<Allocator *>(allocator)) return match;
    return nullptr;
  }

  ZiMxPlugin *plugin() const { return m_plugin; }

  // threads
  unsigned rxThread() const { return m_rxThread; }
  unsigned txThread() const { return m_txThread; }

  template <typename ...Args> void rxRun(Args &&...args) {
    run(ZuFwd<Args>(args)..., m_rxThread);
  }
  template <typename ...Args> void rxInvoke(Args &&...args) {
    invoke(ZuFwd<Args>(args)..., m_rxThread);
  }
  template <typename ...Args> void txRun(Args &&...args) {
    run(ZuFwd<Args>(args)..., m_txThread);
  }
  template <typename ...Args> void txInvoke(Args &&...args) {
    invoke(ZuFwd<Args>(args)..., m_txThread);
  }

  // plugin callbacks
  void pluginStarted(ZiMxPlugin::StartResult);
  void pluginStopped(ZiMxPlugin::StopResult);

public:
#if ZiMultiplex_DEBUG
  template <typename S> void traceDump(S &s) { m_tracer.dump(s); }
  bool trace() const { return m_trace; }
  void trace(bool b) { m_trace = b; }
  bool debug() const { return m_debug; }
  void debug(bool b) { m_debug = b; }
  bool frag() const { return m_frag; }
  void frag(bool b) { m_frag = b; }
  bool yield() const { return m_yield; }
  void yield(bool b) { m_yield = b; }
#endif
#if ZiMultiplex_FILTER
  void rxFilter(FilterFn fn) { m_rxFilter = ZuMv(fn); }
  void txFilter(FilterFn fn) { m_txFilter = ZuMv(fn); }
#endif

  unsigned rxBufSize() const { return m_rxBufSize; }
  unsigned txBufSize() const { return m_txBufSize; }
  unsigned rxQuantum() const { return m_rxQuantum; }
  unsigned txQuantum() const { return m_txQuantum; }

  TelKey telKey() const override { return {id()}; }
  void telemetry(Ztc::MxTelemetry &data) const override;
  unsigned allQueues(Ztc::QueueMgr::AllFn) const override;

private:

#if ZiMultiplex_FILTER
  bool filterRx(ZiConnection *cxn, uint8_t *buf, unsigned n) {
    return m_rxFilter(cxn, buf, n);
  }
  bool filterTx(ZiConnection *cxn, uint8_t *buf, unsigned n) {
    return m_txFilter(cxn, buf, n);
  }
#endif

  Zi::IOBufPool *bufPool(Zi::IOBufType::T, unsigned size, unsigned align, unsigned count);
  bool start__() override;
  bool stop__() override;

  static ZmRef<ZiMxPlugin> defltPlugin(const ZiMxParams &);
  static ZiIP wildcard(ZiIPType::T);
  static bool cxnType(ZiIP, ZiIP, ZiIPType::T &);

  void rx() { if (m_polling) m_plugin->rx(); }
  void wake();
  void wakeRx();

  class SockBufRange {
  public:
    void add(uint32_t);
    void del(uint32_t);
    uint64_t bounds() const { return m_bounds.load_(); }

  private:
    void publish();

    using Counts = ZmRBTreeKV<uint32_t, unsigned,
      ZmRBTreeUnique<true,
	ZmRBTreeLock<ZmNoLock,
	  ZmRBTreeHeapID<"ZiMultiplex.SockBuf">>>>;
    Counts		m_counts;	// Rx-owned multiplicity by observed size
    // High 32 bits minimum, low 32 bits maximum.
    ZmAtomic<uint64_t>	m_bounds = ZuCmp<uint64_t>::null();
  };

#if ZiMultiplex_DEBUG
  void traceCapture() { m_tracer.capture(1); }
  using DebugBuf = ZtArray<uint8_t, ZtArrayHeapID<"ZiMultiplex.DebugBuf">>;
  static DebugBuf debugBuf(const void *, unsigned);
#endif

  // immutable
  const ZmRef<ZiMxPlugin> m_plugin;
  const bool		m_kernel;
  unsigned		m_rxThread = 0;
  unsigned		m_txThread = 0;
  unsigned		m_rxBufSize = 0; // setsockopt SO_RCVBUF option
  unsigned		m_txBufSize = 0; // setsockopt SO_SNDBUF option
  unsigned		m_rxQuantum = ZiMxParams::RxQuantum;
  unsigned		m_txQuantum = ZiMxParams::TxQuantum;

  // mutable shared
  ZmSemaphore		*m_starting = nullptr;
  ZmSemaphore		*m_stopping = nullptr;
  bool			m_pluginFailed = false;
  ZmAtomic<unsigned>	m_polling = 0;

  enum { Open, AllocatorsClosed };
  ZmAtomic<unsigned>	m_registration = Open;
  bool			m_allocated = false;

#if ZiMultiplex_DEBUG
  bool			m_trace = false;
  bool			m_debug = false;
  bool			m_frag = false;
  bool			m_yield = false;
  ZmBackTracer<64>	m_tracer;
#endif

  // Rx thread exclusive
  // Registration is stopped-only; the app serializes it with lifecycle changes.
  Zi::IOBufAllocatorList m_allocators;
  ZmRef<Zi::IOBufPool>	m_rxPool;
  Zi::IOBufPoolList	m_txPools;
  SockBufRange		m_rxSockBuf;
  SockBufRange		m_txSockBuf;
#if ZiMultiplex_FILTER
  FilterFn		m_rxFilter;
#endif

  // Tx thread exclusive
#if ZiMultiplex_FILTER
  alignas(Zm::CacheLineSize)
  FilterFn		m_txFilter;
#endif
};

#endif /* ZiMultiplex_HH */

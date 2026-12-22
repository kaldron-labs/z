//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#if defined(_WIN32)

#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0a000003 // Windows 10 1703 (SIO_TCP_INFO)
#endif
#include "ZiMxIOCP.hh"

#include <mstcpip.h>

#include <zof/ZmGuard.hh>

#include <zof/ZtHexDump.hh>

#if !defined(IPV6_JOIN_GROUP) && defined(IPV6_ADD_MEMBERSHIP)
#define IPV6_JOIN_GROUP IPV6_ADD_MEMBERSHIP
#endif

static unsigned tcpMPS(Zi::Socket s)
{
  DWORD version = 0, len = 0;
  TCP_INFO_v0 info{};
  if (WSAIoctl(s, SIO_TCP_INFO, &version, sizeof(version),
      &info, sizeof(info), &len, nullptr, nullptr)) return ~uint32_t(0);
  return info.Mss;
}

static unsigned udpMPS(Zi::Socket s, int ipType)
{
  int mtu = 0;
  int len = sizeof(mtu);
  bool v6 = ipType == ZiIPType::V6;
  if (getsockopt(s, v6 ? IPPROTO_IPV6 : IPPROTO_IP,
      v6 ? IPV6_MTU : IP_MTU, (char *)&mtu, &len)) return ~uint32_t(0);
  int overhead = v6 ? 48 : 28;
  return mtu > overhead ? unsigned(mtu - overhead) : ~uint32_t(0);
}

#define Log(severity, op, result, error) \
  ZiLOG(severity, "ZiMxIOCP", \
    ([result_ = result, error_ = error](auto &s) { \
    s << op << ' ' << Zi::ioResult(result_) << ' ' << error_; \
  }))
#define Error(op, result, error) Log(Error, op, result, error)
#define Warning(op, result, error) Log(Warning, op, result, error)

static int family(ZiIPType::T type)
{
  switch (type) {
    case ZiIPType::V6:
      return AF_INET6;
    default:
      return AF_INET;
  }
}

static ZiIPType::T txTOSType(const ZiSockAddr &addr, ZiIP local, ZiIP remote)
{
  ZiIP ip = addr ? addr.ip() : remote;
  if (!ip) ip = local;
  return ip.v4() || ip.mappedV4() ? ZiIPType::V4 : ZiIPType::V6;
}

extern "C" {
  using PConnectEx = BOOL (PASCAL *)(
      SOCKET s, const struct sockaddr *sa, int salen, void *ptr, DWORD len,
      DWORD *count, OVERLAPPED *overlapped);
  using PAcceptEx = BOOL (PASCAL *)(
      SOCKET l, SOCKET s, void *ptr, DWORD len, int localsalen, int remotesalen,
      DWORD *count, OVERLAPPED *overlapped);
  using PGetAcceptExSockaddrs = void (PASCAL *)(
      void *buf, DWORD len, DWORD localaddrlen, DWORD remoteaddrlen,
      struct sockaddr **localsa, int *localsalen,
      struct sockaddr **remotesa, int *remotesalen);
  using PDisconnectEx = BOOL (PASCAL *)(
      SOCKET s, OVERLAPPED *overlapped, DWORD flags, DWORD reserved);
  using PWSARecvMsg = INT (PASCAL *)(
      SOCKET s, LPWSAMSG msg, LPDWORD count, LPWSAOVERLAPPED overlapped,
      LPWSAOVERLAPPED_COMPLETION_ROUTINE completion);
  using PWSASendMsg = INT (PASCAL *)(
      SOCKET s, LPWSAMSG msg, DWORD flags, LPDWORD count,
      LPWSAOVERLAPPED overlapped,
      LPWSAOVERLAPPED_COMPLETION_ROUTINE completion);
}

#ifndef WSAID_CONNECTEX
#define WSAID_CONNECTEX \
  {0x25a207b9,0xddf3,0x4660,{0x8e,0xe9,0x76,0xe5,0x8c,0x74,0x06,0x3e}}
#endif
#ifndef WSAID_ACCEPTEX
#define WSAID_ACCEPTEX \
  {0xb5367df1,0xcbac,0x11cf,{0x95,0xca,0x00,0x80,0x5f,0x48,0xa1,0x92}}
#endif
#ifndef WSAID_GETACCEPTEXSOCKADDRS
#define WSAID_GETACCEPTEXSOCKADDRS \
  {0xb5367df2,0xcbac,0x11cf,{0x95,0xca,0x00,0x80,0x5f,0x48,0xa1,0x92}}
#endif
#ifndef WSAID_DISCONNECTEX
#define WSAID_DISCONNECTEX \
  {0x7fda2e11,0x8630,0x436f,{0xa0,0x31,0xf5,0x36,0xa6,0xee,0xc1,0x57}}
#endif

class ZiMxWSExt {
public:
  ZiMxWSExt();
  ~ZiMxWSExt();

  BOOL connectEx(
      SOCKET s, const struct sockaddr *sa, int salen, void *ptr, DWORD len,
      DWORD *count, OVERLAPPED *overlapped) {
    if (!m_connectEx) { WSASetLastError(WSASYSNOTREADY); return FALSE; }
    return (*m_connectEx)(s, sa, salen, ptr, len, count, overlapped);
  }
  BOOL acceptEx(
      SOCKET l, SOCKET s, void *ptr, DWORD len, int localsalen, int remotesalen,
      DWORD *count, OVERLAPPED *overlapped) {
    if (!m_acceptEx) { WSASetLastError(WSASYSNOTREADY); return FALSE; }
    return (*m_acceptEx)(l, s, ptr, len, localsalen, remotesalen,
			 count, overlapped);
  }
  void getAcceptExSockaddrs(
      void *buf, DWORD len, DWORD localaddrlen, DWORD remoteaddrlen,
      struct sockaddr **localsa, int *localsalen,
      struct sockaddr **remotesa, int *remotesalen) {
    if (!m_getAcceptExSockaddrs) { WSASetLastError(WSASYSNOTREADY); return; }
    (*m_getAcceptExSockaddrs)(buf, len, localaddrlen, remoteaddrlen,
			      localsa, localsalen, remotesa, remotesalen);
  }
  BOOL disconnectEx(
      SOCKET s, OVERLAPPED *overlapped, DWORD flags, DWORD reserved) {
    if (!m_disconnectEx) { WSASetLastError(WSASYSNOTREADY); return FALSE; }
    return (*m_disconnectEx)(s, overlapped, flags, reserved);
  }
  LPFN_TRANSMITPACKETS transmitPackets() const { return m_transmitPackets; }
  INT recvMsg(
      SOCKET s, LPWSAMSG msg, LPDWORD count, LPWSAOVERLAPPED overlapped,
      LPWSAOVERLAPPED_COMPLETION_ROUTINE completion) {
    if (!m_recvMsg) { WSASetLastError(WSASYSNOTREADY); return SOCKET_ERROR; }
    return (*m_recvMsg)(s, msg, count, overlapped, completion);
  }
  INT sendMsg(
      SOCKET s, LPWSAMSG msg, DWORD flags, LPDWORD count,
      LPWSAOVERLAPPED overlapped,
      LPWSAOVERLAPPED_COMPLETION_ROUTINE completion) {
    if (!m_sendMsg) { WSASetLastError(WSASYSNOTREADY); return SOCKET_ERROR; }
    return (*m_sendMsg)(s, msg, flags, count, overlapped, completion);
  }

  static ZiMxWSExt *instance();

private:
  PConnectEx		m_connectEx;
  PAcceptEx		m_acceptEx;
  PGetAcceptExSockaddrs	m_getAcceptExSockaddrs;
  PDisconnectEx		m_disconnectEx;
  LPFN_TRANSMITPACKETS	m_transmitPackets = nullptr;
  PWSARecvMsg		m_recvMsg;
  PWSASendMsg		m_sendMsg;
};

ZiMxWSExt *ZiMxWSExt::instance()
{
  return
    ZmSingleton<ZiMxWSExt,
      ZmSingletonCleanup<ZmCleanup::Platform>>::instance();
}

ZiMxWSExt::ZiMxWSExt()
{
  using Socket = Zi::Socket;
  Socket s = (Socket)::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (Zi::nullSocket(s)) goto error;
  {
    static GUID connectExGUID = WSAID_CONNECTEX;
    static GUID acceptExGUID = WSAID_ACCEPTEX;
    static GUID getAcceptExSockaddrsGUID = WSAID_GETACCEPTEXSOCKADDRS;
    static GUID disconnectExGUID = WSAID_DISCONNECTEX;
    static GUID transmitPacketsGUID = WSAID_TRANSMITPACKETS;
    static GUID recvMsgGUID = WSAID_WSARECVMSG;
    static GUID sendMsgGUID = WSAID_WSASENDMSG;

    DWORD n;
    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &connectExGUID, sizeof(GUID),
		 &m_connectEx, sizeof(PConnectEx), &n, 0, 0) ||
	n != sizeof(PConnectEx))
      goto error;

    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &acceptExGUID, sizeof(GUID),
		 &m_acceptEx, sizeof(PAcceptEx), &n, 0, 0) ||
	n != sizeof(PAcceptEx))
      goto error;

    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &getAcceptExSockaddrsGUID, sizeof(GUID),
		 &m_getAcceptExSockaddrs,
		 sizeof(PGetAcceptExSockaddrs), &n, 0, 0) ||
	n != sizeof(PGetAcceptExSockaddrs))
      goto error;

    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &disconnectExGUID, sizeof(GUID),
		 &m_disconnectEx,
		 sizeof(PDisconnectEx), &n, 0, 0) ||
	n != sizeof(PDisconnectEx))
      goto error;

    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &transmitPacketsGUID, sizeof(GUID),
		 &m_transmitPackets, sizeof(m_transmitPackets), &n, 0, 0) ||
	n != sizeof(m_transmitPackets))
      m_transmitPackets = nullptr;

    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &recvMsgGUID, sizeof(GUID),
		 &m_recvMsg, sizeof(PWSARecvMsg), &n, 0, 0) ||
	n != sizeof(PWSARecvMsg))
      m_recvMsg = nullptr;

    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER,
		 &sendMsgGUID, sizeof(GUID),
		 &m_sendMsg, sizeof(PWSASendMsg), &n, 0, 0) ||
	n != sizeof(PWSASendMsg))
      m_sendMsg = nullptr;
  }
  ::closesocket(s);
  return;

error:
  if (!Zi::nullSocket(s)) ::closesocket(s);
  m_connectEx = nullptr;
  m_acceptEx = nullptr;
  m_getAcceptExSockaddrs = nullptr;
  m_disconnectEx = nullptr;
  m_recvMsg = nullptr;
  m_sendMsg = nullptr;
}

ZiMxWSExt::~ZiMxWSExt()
{
}

#define ConnectEx(s, sa, salen, ptr, len, count, overlapped) \
  (ZiMxWSExt::instance()->connectEx(s, sa, salen, ptr, len, \
					    count, overlapped))
#define AcceptEx(l, s, ptr, len, localsalen, remotesalen, count, overlapped) \
  (ZiMxWSExt::instance()->acceptEx(l, s, ptr, len, localsalen, \
					   remotesalen, count, overlapped))
#define GetAcceptExSockaddrs(buf, len, localaddrlen, remoteaddrlen, \
			     localsa, localsalen, remotesa, remotesalen) \
  (ZiMxWSExt::instance()->getAcceptExSockaddrs(buf, len, \
						       localaddrlen, \
						       remoteaddrlen, \
						       localsa, localsalen, \
						       remotesa, remotesalen))
#define DisconnectEx(s, overlapped, flags, reserved) \
  (ZiMxWSExt::instance()->disconnectEx(s, overlapped, flags, reserved))
#define WSARecvMsg(s, msg, count, overlapped, completion) \
  (ZiMxWSExt::instance()->recvMsg( \
    s, msg, count, overlapped, completion))
#define WSASendMsg(s, msg, flags, count, overlapped, completion) \
  (ZiMxWSExt::instance()->sendMsg( \
    s, msg, flags, count, overlapped, completion))

static bool recvTOS(Zi::Socket s, ZiIPType::T type)
{
  DWORD b = TRUE;
  switch (type) {
    case ZiIPType::V6:
#ifdef IPV6_RECVTCLASS
      if (setsockopt(s,
	IPPROTO_IPV6, IPV6_RECVTCLASS, (const char *)&b, sizeof(b)))
	return false;
#ifdef IP_RECVTOS
      (void)setsockopt(s, IPPROTO_IP, IP_RECVTOS, (const char *)&b, sizeof(b));
#endif
      return true;
#else
      return false;
#endif
    default:
#ifdef IP_RECVTOS
      return !setsockopt(s, IPPROTO_IP, IP_RECVTOS, (const char *)&b, sizeof(b));
#else
      return false;
#endif
  }
}

static void rxAncillary(ZiRxContext &io, WSAMSG &msg, uint16_t port, int &hops)
{
  for (auto cmsg = WSA_CMSG_FIRSTHDR(&msg); cmsg;
      cmsg = WSA_CMSG_NXTHDR(&msg, cmsg)) {
    auto data = WSA_CMSG_DATA(cmsg);
    auto length = cmsg->cmsg_len;
    switch (cmsg->cmsg_level) {
      case IPPROTO_IP:
	switch (cmsg->cmsg_type) {
	  case IP_TOS:
	    if (length >= WSA_CMSG_LEN(sizeof(int)))
	      io.tos = uint8_t(*reinterpret_cast<int *>(data));
	    break;
	  case IP_PKTINFO:
	    if (length >= WSA_CMSG_LEN(sizeof(IN_PKTINFO))) {
	      const auto &info = *reinterpret_cast<IN_PKTINFO *>(data);
	      io.dst.init(ZiIP{info.ipi_addr}, port);
	      io.ifIndex = info.ipi_ifindex;
	    }
	    break;
	}
	break;
      case IPPROTO_IPV6:
	switch (cmsg->cmsg_type) {
	  case IPV6_TCLASS:
	    if (length >= WSA_CMSG_LEN(sizeof(int)))
	      io.tos = uint8_t(*reinterpret_cast<int *>(data));
	    break;
	  case IPV6_HOPLIMIT:
	    if (length >= WSA_CMSG_LEN(sizeof(int))) hops = *reinterpret_cast<int *>(data);
	    break;
	  case IPV6_PKTINFO:
	    if (length >= WSA_CMSG_LEN(sizeof(IN6_PKTINFO))) {
	      const auto &info = *reinterpret_cast<IN6_PKTINFO *>(data);
	      io.dst.init(ZiIP{info.ipi6_addr}, port);
	      io.ifIndex = info.ipi6_ifindex;
	    }
	    break;
	}
	break;
    }
  }
}

static void putECN(WSAMSG &msg, WSABUF &control, ZiTOS tos, int level, int type)
{
  if (!tos.template is<uint8_t>()) return;
  msg.Control = control;
  auto cmsg = WSA_CMSG_FIRSTHDR(&msg);
  cmsg->cmsg_level = level;
  cmsg->cmsg_type = type;
  cmsg->cmsg_len = WSA_CMSG_LEN(sizeof(int));
  *reinterpret_cast<int *>(WSA_CMSG_DATA(cmsg)) = tos.template p<uint8_t>() & 0x03;
  msg.Control.len = WSA_CMSG_SPACE(sizeof(int));
}
ZiMxIOCP::ZiMxIOCP(const ZiMxParams &params) :
  m_listeners(new ListenerHash(ZmHashParams().bits(4).loadFactor(1).cBits(4).
    init(params.listenerHash()))),
  m_cxns(new CxnHash(ZmHashParams().bits(8).loadFactor(1).cBits(4).
    init(params.cxnHash()))),
  m_connects(new ConnectHash(ZmHashParams().bits(5).loadFactor(1).cBits(4).
    init(params.requestHash())))
{
}

void ZiMxIOCP::start()
{
  {
    WSADATA wd;
    DWORD errNo = WSAStartup(MAKEWORD(2, 2), &wd);
    if (errNo) {
      mx()->pluginStarted(ZeEXCEPT(Error, "ZiMultiplex",
        ([e = ZeError(errNo)](auto &s) { s << "WSAStartup" << ' ' << e; })));
      return;
    }
  }

  HANDLE port =
    CreateIoCompletionPort(INVALID_HANDLE_VALUE, 0, 0, mx()->params().nThreads());
  if (!port) {
    ZeError e(GetLastError());
    WSACleanup();
    mx()->pluginStarted(ZeEXCEPT(Error, "ZiMultiplex",
      ([e = e](auto &s) { s << "CreateIoCompletionPort" << ' ' << e; })));
    return;
  }
  {
    ZmGuard guard{m_wakeLock};
    m_completionPort = port;
  }
  mx()->pluginStarted({});
}

void ZiMxIOCP::stopped()
{
  ZmGuard guard{m_wakeLock};
  if (!m_completionPort) return;
  CloseHandle(m_completionPort);
  m_completionPort = nullptr;

  WSACleanup();	// this is reference counted
}

void ZiMxIOCP::stop()
{
  mx()->rxInvoke([this] {
    m_stopping = true;
    stopListeners();
    cancelConnects();
    if (!m_cxns->count_()) { finishStop(); return; }
    auto i = m_cxns->citer();
    while (ZmRef<ZiConnection> cxn = i.val()) cxn->disconnect();
  });
}

void ZiMxIOCP::cancelConnects()
{
  auto iter = m_connects->citer();
  while (auto request = iter()) Zi::closeSocket(request->info().socket);
}

void ZiMxIOCP::stopListeners()
{
  {
    ListenerHash::Iter i(*m_listeners);
    while (ZmRef<Listener> listener = i()) {
      i.del();
      listener->down();
      Zi::closeSocket(listener->info().socket);
    }
  }
}

void ZiMxIOCP::udp(ZiConnectFn fn, ZiFailFn failFn,
  ZiIPType::T ipType, ZiIP localIP, uint16_t localPort,
  ZiIP remoteIP, uint16_t remotePort,
  Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options)
{
  if (!localIP) localIP = ZiMultiplex::wildcard(ipType);
  datagram(ZuMv(fn), ZuMv(failFn), ipType, 0,
    {localIP, localPort}, {remoteIP, remotePort}, rxAllocator, ZuMv(options));
}

void ZiMxIOCP::raw(
  ZiConnectFn fn, ZiFailFn failFn, ZiIPType::T ipType, uint8_t protocol,
  ZiIP localIP, ZiIP remoteIP, Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options)
{
  if (protocol == IPPROTO_RAW) {
    Error("raw", Zi::IOError, ZeError(ZiEOPNOTSUPP));
    failFn(false);
    return;
  }
  if (!localIP) localIP = ZiMultiplex::wildcard(ipType);
  datagram(ZuMv(fn), ZuMv(failFn), ipType, protocol,
    {localIP, 0}, {remoteIP, 0}, rxAllocator, ZuMv(options));
}

void ZiMxIOCP::datagram(
  ZiConnectFn fn, ZiFailFn failFn, ZiIPType::T ipType, uint8_t rawProtocol,
  ZiSockAddr local, ZiSockAddr remote, Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options)
{
  auto s = WSASocket(family(ipType), rawProtocol ? SOCK_RAW : SOCK_DGRAM,
    rawProtocol ? int(rawProtocol) : int(IPPROTO_UDP), nullptr, 0, WSA_FLAG_OVERLAPPED);
  if (Zi::nullSocket(s)) {
    Error("socket", Zi::IOError, ZeLastSockError);
    failFn(false);
    return;
  }

  if (!rawProtocol && ipType == ZiIPType::V6 && local.ip().wildcard()) {
    DWORD ipv6Only = 0;
    if (setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY,
	(const char *)&ipv6Only, sizeof(ipv6Only))) {
      ZeError e(WSAGetLastError());
      ::closesocket(s);
      Error("setsockopt(IPV6_V6ONLY)", Zi::IOError, e);
      failFn(false);
      return;
    }
  }

  if (options.multicast()) {
    BOOL b = TRUE;
    if (setsockopt(
	  s, SOL_SOCKET, SO_REUSEADDR, (const char *)&b, sizeof(BOOL)) < 0) {
      ZeError e(WSAGetLastError());
      ::closesocket(s);
      Error("setsockopt(SO_REUSEADDR)", Zi::IOError, e);
      failFn(false);
      return;
    }
  }

  {
    if (::bind(s, local.sa(), local.len())) {
      ZeError e(WSAGetLastError());
      ::closesocket(s);
      Warning("bind", Zi::IOError, e);
      failFn(true);
      return;
    }
  }

  if (!rawProtocol && remote) {
    if (::connect(s, remote.sa(), remote.len())) {
      ZeError e(WSAGetLastError());
      ::closesocket(s);
      // Warning("connect", Zi::IOError, e);
      failFn(true);
      return;
    }
  }

  if (!rawProtocol) {
    int length = local.len();
    if (getsockname(s, local.sa(), &length)) {
      auto e = ZeLastSockError;
      ::closesocket(s);
      Error("getsockname", Zi::IOError, e);
      failFn(false);
      return;
    }
    local.sync();
  }

  if (!recvTOS(s, ipType))
    Warning("setsockopt(RECVTOS)", Zi::IOError, ZeLastSockError);

  bool v6 = ipType == ZiIPType::V6;
  DWORD enabled = TRUE;
  if (rawProtocol && options.routerAlert()) {
    constexpr char alert[] = {char(0x94), 4, 0, 0};
    int result = v6 ?
      setsockopt(s, IPPROTO_IPV6, IPV6_HDRINCL,
	reinterpret_cast<const char *>(&enabled), sizeof(enabled)) :
      setsockopt(s, IPPROTO_IP, IP_OPTIONS, alert, sizeof(alert));
    if (result) {
      auto e = ZeLastSockError;
      ::closesocket(s);
      Error("setsockopt(Router Alert)", Zi::IOError, e);
      failFn(false);
      return;
    }
  }
  if (setsockopt(s, v6 ? IPPROTO_IPV6 : IPPROTO_IP,
      v6 ? IPV6_PKTINFO : IP_PKTINFO,
      reinterpret_cast<const char *>(&enabled), sizeof(enabled))) {
    auto e = ZeLastSockError;
    if (rawProtocol) {
      ::closesocket(s);
      Error("setsockopt(PKTINFO)", Zi::IOError, e);
      failFn(false);
      return;
    }
    Warning("setsockopt(PKTINFO)", Zi::IOError, e);
  }
  if (!rawProtocol && v6 && local.ip().wildcard())
    (void)setsockopt(s, IPPROTO_IP, IP_PKTINFO,
      reinterpret_cast<const char *>(&enabled), sizeof(enabled));
  if (rawProtocol && v6 && setsockopt(s, IPPROTO_IPV6,
      IPV6_HOPLIMIT, reinterpret_cast<const char *>(&enabled), sizeof(enabled)))
    Warning("setsockopt(IPV6_HOPLIMIT)", Zi::IOError, ZeLastSockError);
  if (rawProtocol && options.ttl()) {
    DWORD hops = options.ttl();
    if (setsockopt(s, v6 ? IPPROTO_IPV6 : IPPROTO_IP,
	v6 ? IPV6_UNICAST_HOPS : IP_TTL,
	reinterpret_cast<const char *>(&hops), sizeof(hops))) {
      auto e = ZeLastSockError;
      ::closesocket(s);
      Error("setsockopt(unicast hop limit)", Zi::IOError, e);
      failFn(false);
      return;
    }
  }

  if (options.multicast()) {
    switch (ipType) {
      case ZiIPType::V4:
	if (!!options.mif()) {
	  if (setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF,
		(const char *)&options.mif().inAddr(), sizeof(struct in_addr))) {
	    ZeError e(WSAGetLastError());
	    ::closesocket(s);
	    Error("setsockopt(IP_MULTICAST_IF)", Zi::IOError, e);
	    failFn(false);
	    return;
	  }
	}
	if (options.ttl() > 0) {
	  DWORD ttl = options.ttl();
	  if (setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL,
		(const char *)&ttl, sizeof(DWORD))) {
	    ZeError e(WSAGetLastError());
	    ::closesocket(s);
	    Error("setsockopt(IP_MULTICAST_TTL)", Zi::IOError, e);
	    failFn(false);
	    return;
	  }
	}
	{
	  BOOL b = options.loopBack();
	  if (setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP,
		(const char *)&b, sizeof(BOOL))) {
	    ZeError e(WSAGetLastError());
	    ::closesocket(s);
	    Error("setsockopt(IP_MULTICAST_LOOP)", Zi::IOError, e);
	    failFn(false);
	    return;
	  }
	}
	if (int n = options.mreqs().length()) {
	  for (int i = 0; i < n; i++) {
	    if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP,
		  (const char *)&(options.mreqs())[i].ipMReq(),
		  sizeof(struct ip_mreq))) {
	      ZeError e(WSAGetLastError());
	      ::closesocket(s);
	      Error("setsockopt(IP_ADD_MEMBERSHIP)", Zi::IOError, e);
	      failFn(false);
	      return;
	    }
	  }
	}
	break;
      case ZiIPType::V6:
	if (options.mifIndex()) {
	  DWORD index = options.mifIndex();
	  if (setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_IF,
		(const char *)&index, sizeof(DWORD))) {
	    ZeError e(WSAGetLastError());
	    ::closesocket(s);
	    Error("setsockopt(IPV6_MULTICAST_IF)", Zi::IOError, e);
	    failFn(false);
	    return;
	  }
	}
	if (options.ttl() > 0) {
	  DWORD hops = options.ttl();
	  if (setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_HOPS,
		(const char *)&hops, sizeof(DWORD))) {
	    ZeError e(WSAGetLastError());
	    ::closesocket(s);
	    Error("setsockopt(IPV6_MULTICAST_HOPS)", Zi::IOError, e);
	    failFn(false);
	    return;
	  }
	}
	{
	  BOOL b = options.loopBack();
	  if (setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_LOOP,
		(const char *)&b, sizeof(BOOL))) {
	    ZeError e(WSAGetLastError());
	    ::closesocket(s);
	    Error("setsockopt(IPV6_MULTICAST_LOOP)", Zi::IOError, e);
	    failFn(false);
	    return;
	  }
	}
	if (int n = options.mreqs().length()) {
	  for (int i = 0; i < n; i++) {
	    if (setsockopt(s, IPPROTO_IPV6, IPV6_JOIN_GROUP,
		  (const char *)&(options.mreqs())[i].ip6MReq(),
		  sizeof(ZiIPv6MReq))) {
	      ZeError e(WSAGetLastError());
	      ::closesocket(s);
	      Error("setsockopt(IPV6_JOIN_GROUP)", Zi::IOError, e);
	      failFn(false);
	      return;
	    }
	  }
	}
	break;
      default:
	::closesocket(s);
	Error("multicast", Zi::IOError, ZeError(ZiEINVAL));
	failFn(false);
	return;
    }
  }

  LPFN_WSARECVMSG recvMsg = nullptr;
  LPFN_WSASENDMSG sendMsg = nullptr;
  if (rawProtocol) {
    GUID recvID = WSAID_WSARECVMSG;
    GUID sendID = WSAID_WSASENDMSG;
    DWORD length;
    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &recvID, sizeof(recvID),
	&recvMsg, sizeof(recvMsg), &length, nullptr, nullptr) ||
	WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &sendID, sizeof(sendID),
	  &sendMsg, sizeof(sendMsg), &length, nullptr, nullptr)) {
      auto e = ZeLastSockError;
      ::closesocket(s);
      Error("raw socket message extensions", Zi::IOError, e);
      failFn(false);
      return;
    }
  }

  if (!CreateIoCompletionPort((HANDLE)s, m_completionPort, 0, 0)) {
    ZeError e(GetLastError());
    ::closesocket(s);
    Error("CreateIoCompletionPort", Zi::IOError, e);
    failFn(false);
    return;
  }

  ZmRef<ZiConnection> cxn = fn(ZiCxnInfo{
    rawProtocol ? ZiCxnType::Raw : ZiCxnType::UDP, s, ZuMv(options), local, remote,
    !rawProtocol && remote ? udpMPS(s, ipType) : ~uint32_t(0), rxAllocator, ipType, rawProtocol});

  if (!cxn) {
    Zi::closeSocket(s);
    return;
  }

  cxnAdd(cxn, recvMsg, sendMsg);
  connected(cxn);

}

void ZiMxIOCP::connect(ZiConnectFn fn, ZiFailFn failFn,
  ZiIPType::T ipType, ZiIP localIP, uint16_t localPort,
  ZiIP remoteIP, uint16_t remotePort,
  Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options)
{
  Socket s = ::socket(family(ipType), SOCK_STREAM, IPPROTO_TCP);
  if (Zi::nullSocket(s)) {
    ZeError e = ZeLastSockError;
    Error("socket", Zi::IOError, e);
    failFn(false);
    return;
  }

  if (!initSocket(s, options)) {
    Zi::closeSocket(s);
    failFn(false);
    return;
  }

  { // ConnectEx requires a bound socket, including for an ephemeral port
    if (!localIP) localIP = ZiMultiplex::wildcard(ipType);
    ZiSockAddr local(localIP, localPort);
    if (::bind(s, local.sa(), local.len())) {
      ZeError e(WSAGetLastError());
      ::closesocket(s);
      Warning("bind", Zi::IOError, e);
      failFn(true);
      return;
    }
  }

  ZiDEBUG(mx(), ([socket = s, ip = remoteIP, port = remotePort](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " CONNECTING to " << ip << ':' << port;
  }));

  ZiSockAddr remote(remoteIP, remotePort);

  ZmRef<Connect> request = new Connect(
      this, fn, failFn,
      ZiCxnType::TCPOut, s, options,
      ZiSockAddr{localIP, localPort}, remote, ~uint32_t(0), rxAllocator);
  m_connects->addNode(request);
  Overlapped &overlapped = request->overlapped();
  ZeError e;
  if (ZuLikely(ConnectEx(s, remote.sa(), remote.len(), 0, 0, 0,
	  &overlapped) ||
	(e = WSAGetLastError()).errNo() == WSA_IO_PENDING))
    return;
  m_connects->del(s);
  ::closesocket(s);
  Error("ConnectEx", Zi::IOError, e);
  failFn(false);
  return;
}

void ZiMxIOCP::listen(ZiListenFn listenFn, ZiFailFn failFn, ZiConnectFn acceptFn,
  ZiIP localIP, uint16_t localPort, unsigned nAccepts,
  Zi::IOBufAllocator *rxAllocator, ZiCxnOptions options)
{
  Socket lsocket;
  ZiIPType::T ipType = !!localIP ? localIP.type() : ZiIPType::V4;
  if (!localIP) localIP = ZiMultiplex::wildcard(ipType);

  lsocket = (Socket)::socket(family(ipType), SOCK_STREAM, IPPROTO_TCP);
  if (Zi::nullSocket(lsocket)) {
    Error("socket", Zi::IOError, ZeLastSockError);
    failFn(false);
    return;
  }

  {
    BOOL b = TRUE;
    if (setsockopt(lsocket,
	  SOL_SOCKET, SO_REUSEADDR, (const char *)&b, sizeof(BOOL))) {
      ZeError e(WSAGetLastError());
      ::closesocket(lsocket);
      Error("setsockopt(SO_REUSEADDR)", Zi::IOError, e);
      failFn(false);
      return;
    }
  }

  if (ipType == ZiIPType::V6) {
    BOOL b = TRUE;
    if (setsockopt(lsocket,
	  IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&b, sizeof(BOOL))) {
      ZeError e(WSAGetLastError());
      ::closesocket(lsocket);
      Error("setsockopt(IPV6_V6ONLY)", Zi::IOError, e);
      failFn(false);
      return;
    }
  }

  {
    ZiSockAddr local(localIP, localPort);
    if (::bind(lsocket, local.sa(), local.len())) {
      ZeError e(WSAGetLastError());
      ::closesocket(lsocket);
      Warning("bind", Zi::IOError, e);
      failFn(true);
      return;
    }
  }

  if (!localPort) {
    ZiSockAddr local;
    local.init(ipType);
    int len = local.len();
    if (getsockname(lsocket, local.sa(), &len)) {
      ZeError e(WSAGetLastError());
      ::closesocket(lsocket);
      Error("getsockname", Zi::IOError, e);
      failFn(false);
      return;
    }
    local.sync();
    localPort = local.port();
  }

  ZmRef<Listener> listener = new Listener(
      this, acceptFn, lsocket, nAccepts, localIP, localPort, options, rxAllocator);

  m_listeners->addNode(listener);

  if (!CreateIoCompletionPort((HANDLE)lsocket, m_completionPort, 0, 0)) {
    ZeError e(GetLastError());
    listenerDel(lsocket);
    ::closesocket(lsocket);
    Error("CreateIoCompletionPort", Zi::IOError, e);
    failFn(false);
    return;
  }

  if (::listen(lsocket, nAccepts)) {
    ZeError e(WSAGetLastError());
    listenerDel(lsocket);
    ::closesocket(lsocket);
    Error("listen", Zi::IOError, e);
    failFn(false);
    return;
  }

  listenFn(listener->info());

  for (unsigned i = 0; i < nAccepts; i++) accept(listener);
}

void ZiMxIOCP::stopListening(ZiIP localIP, uint16_t localPort)
{
  Socket lsocket;

  {
    ListenerHash::CIter i(*m_listeners);
    ZmRef<Listener> listener;

    while (listener = i()) {
      if (localIP == listener->info().ip &&
	  localPort == listener->info().port) {
	lsocket = listener->info().socket;
	goto found;
      }
    }
    return;
  }

found:
  listenerDel(lsocket);

  // Closing the listener cancels its pending accepts.
  Zi::closeSocket(lsocket);
}

void ZiMxIOCP::overlappedConnect(Connect_ *request,
    int status, unsigned, ZeError e)
{
  ZiCxnInfo &ci = request->info();
  auto hold = m_connects->del(ci.socket);
  if (m_stopping) return;

  if (ZuUnlikely(status != Zi::OK)) {
    ::closesocket(ci.socket);
    Error("ConnectEx", status, e);
    request->fail(true);
    return;
  }

  if (setsockopt(ci.socket, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, nullptr, 0)) {
    ZeError e(WSAGetLastError());
    ::closesocket(ci.socket);
    Error("setsockopt(SO_UPDATE_CONNECT_CONTEXT)", Zi::IOError, e);
    request->fail(false);
    return;
  }

  {
    ci.local.init(ci.remote.type());
    int len = ci.local.len();
    if (getsockname(ci.socket, ci.local.sa(), &len)) {
      ZeError e(WSAGetLastError());
      ::closesocket(ci.socket);
      Error("getsockname", Zi::IOError, e);
      request->fail(false);
      return;
    }
    ci.local.sync();
  }

  executedConnect(request->fn(), ci);
}

void ZiMxIOCP::executedConnect(ZiConnectFn fn, ZiCxnInfo &ci)
{
  ci.mps = tcpMPS(ci.socket);
  ZmRef<ZiConnection> cxn = fn(ci);

  if (!cxn) {
    Zi::closeSocket(ci.socket);
    return;
  }

  cxnAdd(cxn);

  connected(cxn);

  ZiDEBUG(mx(), ([
    socket = ci.socket,
    ip = ci.remote.ip(),
    port = ci.remote.port()
  ](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " TCP CONNECTED to " << ip << ':' << port;
  }));
}

void ZiMxIOCP::accept(Listener *listener)
{
  if (!listener->up()) return;
  Socket s = (Socket)::socket(
    family(listener->info().ip.type()), SOCK_STREAM, IPPROTO_TCP);
  if (Zi::nullSocket(s)) {
    Error("socket", Zi::IOError, ZeLastSockError);
    return;
  }

  if (!initSocket(s, listener->info().options)) {
    ::closesocket(s);
    return;
  }

  Accept *request = new Accept(listener);
  request->info().socket = s;
  Overlapped &overlapped = request->overlapped();
  ZeError e;
  if (ZuLikely(AcceptEx(listener->info().socket, s, request->buf(), 0,
	  ZiSockAddr::MaxLen + 16,
	  ZiSockAddr::MaxLen + 16,
	  0, &overlapped) ||
	(e = WSAGetLastError()).errNo() == WSA_IO_PENDING)) {
    ++m_pendingAccepts;
    return;
  }
  delete request;
  ::closesocket(s);
  Error("AcceptEx", Zi::IOError, e);
}

void ZiMxIOCP::overlappedAccept(Accept *request,
    int status, unsigned, ZeError e)
{
  --m_pendingAccepts;
  ZmRef<Listener> listener = request->listener();

  if (ZuUnlikely(!listener->up())) {
    ::closesocket(request->info().socket);
    return;
  }

  accept(listener); // re-invoke

  ZiCxnInfo &ci = request->info();

  if (ZuUnlikely(status != Zi::OK)) {
    ::closesocket(ci.socket);
    Error("AcceptEx", status, e);
    return;
  }

  if (setsockopt(ci.socket, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT,
	(const char *)&listener->info().socket, sizeof(SOCKET))) {
    e = WSAGetLastError();
    ::closesocket(ci.socket);
    Error("setsockopt", Zi::IOError, e);
    return;
  }

  {
    sockaddr *localAddr, *remoteAddr;
    int localLen, remoteLen;
    GetAcceptExSockaddrs(
	request->buf(), 0, ZiSockAddr::MaxLen + 16,
	ZiSockAddr::MaxLen + 16, &localAddr, &localLen, &remoteAddr, &remoteLen);
    memcpy(static_cast<void *>(&ci.local), localAddr, localLen);
    memcpy(static_cast<void *>(&ci.remote), remoteAddr, remoteLen);
    ci.local.sync();
    ci.remote.sync();
  }

  ci.rxAllocator = listener->info().rxAllocator;
  executedConnect(listener->acceptFn(), ci);
}

bool ZiMxIOCP::initSocket(Socket s, const ZiCxnOptions &options)
{
  {
    BOOL b = TRUE;
    unsigned rxBufSize = mx()->rxBufSize();
    unsigned txBufSize = mx()->txBufSize();
    if (rxBufSize && setsockopt(s, SOL_SOCKET, SO_RCVBUF,
	  (const char *)&rxBufSize, sizeof(unsigned))) {
      Error("setsockopt(SO_RCVBUF)", Zi::IOError, ZeLastSockError);
      return false;
    }
    if (txBufSize && setsockopt(s, SOL_SOCKET, SO_SNDBUF,
	  (const char *)&txBufSize, sizeof(unsigned))) {
      Error("setsockopt(SO_SNDBUF)", Zi::IOError, ZeLastSockError);
      return false;
    }
    if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
	  (const char *)&b, sizeof(BOOL))) {
      Error("setsockopt(SO_REUSEADDR)", Zi::IOError, ZeLastSockError);
      return false;
    }
    if (setsockopt(s, SOL_SOCKET, SO_DONTLINGER,
	  (const char *)&b, sizeof(BOOL))) {
      Error("setsockopt(SO_DONTLINGER)", Zi::IOError, ZeLastSockError);
      return false;
    }
    if (options.keepAlive() && setsockopt(s, SOL_SOCKET, SO_KEEPALIVE,
	  (const char *)&b, sizeof(BOOL))) {
      Error("setsockopt(SO_KEEPALIVE)", Zi::IOError, ZeLastSockError);
      return false;
    }
    if (!options.udp() && !options.nagle() &&
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY,
	  (const char *)&b, sizeof(BOOL))) {
      Error("setsockopt(TCP_NODELAY)", Zi::IOError, ZeLastSockError);
      return false;
    }
  }

  if (!CreateIoCompletionPort((HANDLE)s, m_completionPort, 0, 0)) {
    Error("CreateIoCompletionPort", Zi::IOError, ZeLastError);
    return false;
  }

  return true;
}

class ZiMxIOCP::Cxn : public ZmHeap<Cxn>, public ZmPolymorph {
friend ZiMxIOCP;
  friend inline ZuStringT<"ZiMxIOCP.Cxn"> ZmHeapID(Cxn *);

  struct RawTx : public ZmHeap<RawTx>, public ZmPolymorph {
  friend inline ZuStringT<"ZiMxIOCP.RawTx"> ZmHeapID(RawTx *);
    enum { HopOptsLen = 8, HeaderLen = ZiRxContext::IP6HdrLen + HopOptsLen };

    LPFN_WSASENDMSG	sendMsg;
    ZiSockAddr		addr;
    WSABUF		bufs[2]; // optional IPv6 header, then caller payload
    WSAMSG		msg;
    uint8_t		header[HeaderLen];
    alignas(WSACMSGHDR)
    uint8_t		control[WSA_CMSG_SPACE(sizeof(int))];

    explicit RawTx(LPFN_WSASENDMSG sendMsg_) : sendMsg{sendMsg_} { }
    int putIP6Alert(const ZiCxnInfo &, ZiTOS, ZeError *);
  };

  Cxn(
    ZiMxIOCP *backend, ZiConnection *cxn,
    LPFN_WSARECVMSG recvMsg, LPFN_WSASENDMSG sendMsg)
  :
    m_backend{backend}, m_cxn{cxn}, m_rawRecv{recvMsg},
    m_rawTx{sendMsg ? new RawTx{sendMsg} : nullptr}
  { }

  void recv();
  void send();
  void sendRaw();
  void disconnect(bool);
  void disconnect_2(bool);
  void close_1(bool);
  void close_2(bool);
  void notifyDisconnected(bool);
  void overlappedRecv(int, unsigned, ZeError);
  void overlappedSend(int, unsigned, ZeError);
  void overlappedDisconnect(int, unsigned, ZeError);
  void errorDisconnect(int, ZeError, bool);

private:
  ZiMxIOCP		*m_backend;
  ZiConnection		*m_cxn;
  LPFN_WSARECVMSG	m_rawRecv;

  // Rx owner, including receive cancellation and disconnect completions.
  alignas(Zm::CacheLineSize)
  bool			m_discPending = false;
  ZmRef<Zi::IOBuf>	m_rxPending; // actual outstanding kernel receive hold
  Overlapped		m_discOverlapped;
  Overlapped		m_rxOverlapped;
  WSABUF		m_rxWSABuf;
  WSAMSG		m_rxMsg;
  alignas(WSACMSGHDR)
  uint8_t		m_rxControl[WSA_CMSG_SPACE(sizeof(IN6_PKTINFO)) +
    WSA_CMSG_SPACE(sizeof(IN_PKTINFO)) + 3*WSA_CMSG_SPACE(sizeof(int))];
  ZiSockAddr		m_rxAddr;
  DWORD			m_rxFlags;		// flags for WSARecv()
  bool			m_discPeer = false;

  using TxElement = TRANSMIT_PACKETS_ELEMENT;

  // Tx owner, except that Rx dispatches the final send completion to Tx.
  alignas(Zm::CacheLineSize)
  ZmRef<Zi::IOBuf>	m_txPending; // kernel backing until final-send retirement
  Overlapped		m_txOverlapped;
  TxElement		m_txElement;
  const ZmRef<RawTx>	m_rawTx;
  bool			m_txNativeDisconnected = false;
  bool			m_txClosePeer = false;
};

void ZiMxIOCP::cxnAdd(
  ZiConnection *cxn, LPFN_WSARECVMSG recvMsg, LPFN_WSASENDMSG sendMsg)
{
  cxn->backend(new Cxn{this, cxn, recvMsg, sendMsg});
  m_cxns->add(cxn);
  cxn->observeSockBuf_();
}

void ZiMxIOCP::listenerDel(Socket s)
{
  if (ZmRef<Listener> listener = m_listeners->del(s))
    listener->down();
}

void ZiMxIOCP::connected(ZiConnection *cxn)
{
  cxn->connected(cxn->rxContext());
  if (!cxn->rxContext().completed()) recv(cxn);
}

void ZiMxIOCP::recv(ZiConnection *cxn)
{
  static_cast<Cxn *>(cxn->backend())->recv();
}

void ZiMxIOCP::send(ZiConnection *cxn)
{
  static_cast<Cxn *>(cxn->backend())->send();
}

void ZiMxIOCP::disconnect(ZiConnection *cxn, bool peer)
{
  static_cast<Cxn *>(cxn->backend())->disconnect(peer);
}

void ZiMxIOCP::close(ZiConnection *cxn, bool peer)
{
  static_cast<Cxn *>(cxn->backend())->close_1(peer);
}

void ZiMxIOCP::Cxn::recv()
{
#if ZiMultiplex_DEBUG
  if (m_cxn->mx()->trace()) m_cxn->mx()->traceCapture();
#endif

  if (ZuUnlikely(!m_cxn->rxUp().load_())) {
    m_cxn->rxContext().complete();
    return;
  }

  if (ZuUnlikely(m_cxn->rxContext().completed()))
    return;

  if (m_rxPending) return;

  ZmAssert(m_cxn->rxContext().buf);

  auto &io = m_cxn->rxContext();
  bool raw = m_cxn->info().type == ZiCxnType::Raw;
  auto type = m_cxn->info().ipType;
  unsigned hdrLen = raw && type == ZiIPType::V6 ? ZiRxContext::IP6HdrLen : 0;
  if (raw && (io.buf->length || io.buf->avail() < hdrLen)) {
    io.complete();
    return;
  }

  unsigned len = m_cxn->rxContext().buf->avail();

  using Executed = Overlapped::Executed;
  Overlapped &overlapped = m_rxOverlapped;

#if ZiMultiplex_DEBUG
  if (ZuUnlikely(!m_cxn->info().datagram() && m_cxn->mx()->frag())) {
    unsigned l = ((m_cxn->rxContext().buf->length + 8)>>1) + 1;
    if (len > l) len = l;
  }
  if (ZuUnlikely(m_cxn->mx()->debug())) {
    unsigned long n;
    DWORD o;
    if (!WSAIoctl(
	m_cxn->info().socket, FIONREAD, 0, 0, &n, sizeof(unsigned long), &o, 0, 0)) {
      ZiDEBUG(m_cxn->mx(), ([
	socket = m_cxn->info().socket,
	len,
	size = m_cxn->rxContext().buf->size,
	offset = m_cxn->rxContext().buf->length,
	buffered = n,
	overlapped = &overlapped
      ](auto &s) {
	s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
	  << " WSARecv(" << len << ") size: " << size
	  << " offset: " << offset << " buffered: " << buffered
	  << " overlapped: " << ZuBoxPtr(overlapped).hex<false, ZuFmt::Alt<>>();
      }));
    }
  }
#endif

  WSABUF wsaBuf;
  wsaBuf.buf = reinterpret_cast<char *>(io.buf->end() + hdrLen);
  wsaBuf.len = len - hdrLen;

  m_rxFlags = 0;
  overlapped.init(Executed{this, ZmFnPtr<&ZiMxIOCP::Cxn::overlappedRecv>{}});
  m_rxPending = ZuMv(m_cxn->rxContext().buf);
  ZeError e;
  DWORD n;
  if (m_cxn->info().datagram()) {
    io.clearDatagram();
    m_rxAddr.init(type);
    memset(&m_rxMsg, 0, sizeof(m_rxMsg));
    m_rxWSABuf = wsaBuf;
    m_rxMsg.name = m_rxAddr.sa();
    m_rxMsg.namelen = m_rxAddr.len();
    m_rxMsg.lpBuffers = &m_rxWSABuf;
    m_rxMsg.dwBufferCount = 1;
    m_rxMsg.Control.buf = reinterpret_cast<char *>(m_rxControl);
    m_rxMsg.Control.len = sizeof(m_rxControl);
    m_rxMsg.dwFlags = 0;
    auto socket = m_cxn->info().socket;
    int result = raw ? m_rawRecv(socket, &m_rxMsg, nullptr, &overlapped, nullptr) :
      WSARecvMsg(socket, &m_rxMsg, &n, &overlapped, nullptr);
    if (ZuLikely(result != SOCKET_ERROR ||
	  (e = WSAGetLastError()).errNo() == WSA_IO_PENDING)) {
#if ZiMultiplex_DEBUG
      if (m_cxn->mx()->yield()) Zm::yield();
#endif
      return;
    }
  } else {
    if (ZuLikely(WSARecv(m_cxn->info().socket, &wsaBuf, 1, &n, &m_rxFlags,
	    &overlapped, 0) != SOCKET_ERROR ||
	  (e = WSAGetLastError()).errNo() == WSA_IO_PENDING)) {
#if ZiMultiplex_DEBUG
      if (m_cxn->mx()->yield()) Zm::yield();
#endif
      return;
    }
  }
  m_rxPending = nullptr;
  overlapped.clear();
  m_cxn->errorRecv("WSARecv", Zi::IOError, e);
  m_cxn->rxContext().complete();
  return;
}

void ZiMxIOCP::Cxn::overlappedRecv(int status, unsigned n, ZeError e)
{
  auto buf = ZuMv(m_rxPending);
  if (!m_cxn->rxUp().load_() || m_cxn->rxContext().completed()) {
    if (m_discPending) notifyDisconnected(m_discPeer);
    return;
  }
  auto &io = m_cxn->rxContext();
  io.buf = ZuMv(buf);
  bool raw = m_cxn->info().type == ZiCxnType::Raw;
  if (ZuUnlikely(status != Zi::OK)) {
    if (raw && (e.errNo() == WSAEMSGSIZE || e.errNo() == ERROR_MORE_DATA)) recv();
    else if (m_cxn->rxUp().load_()) m_cxn->errorRecv("WSARecv", status, e);
    return;
  }
  if (ZuUnlikely(!n && !m_cxn->info().datagram())) {
    if (m_cxn->rxUp().load_()) m_cxn->disconnect(true);
    return;
  }

  ZiDEBUG(m_cxn->mx(), ([
    socket = m_cxn->info().socket,
    n,
    buf = ZiMultiplex::debugBuf(m_cxn->info().datagram() ?
      m_rxWSABuf.buf : reinterpret_cast<char *>(io.buf->end()), n)
  ](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " WSARecv(" << n << ")\n"
      << ZtHexDump_(buf.cspan());
  }));

  if (m_cxn->info().datagram()) {
    m_rxAddr.sync();
    io.src = m_rxAddr;
    io.flags = m_rxMsg.dwFlags;
    int hops = 0; // neutral when the provider does not expose it
    rxAncillary(io, m_rxMsg, m_cxn->info().local.port(), hops);
    if (raw) {
      if (io.flags & (MSG_TRUNC | MSG_CTRUNC | MSG_PARTIAL) ||
	  !io.src || !io.dst) { recv(); return; }
      io.buf->synthIP(false);
      if (m_cxn->info().ipType == ZiIPType::V6) {
	io.buf->skip += ZiRxContext::IP6HdrLen;
	if (!io.synthIP6(m_cxn->info().ipProtocol, uint8_t(hops), n)) {
	  io.buf->skip -= ZiRxContext::IP6HdrLen;
	  recv();
	  return;
	}
	n = 0;
      }
    }
  }
  m_cxn->executedRecv(n);

  if (ZuUnlikely(m_cxn->rxContext().completed())) {
    if (m_cxn->rxContext().disconnected()) m_cxn->disconnect(false);
    return;
  }

  if (raw && !io.buf) io.buf = m_cxn->info().rxAllocator->allocBuf(m_cxn);
  if (ZuUnlikely(!io.buf || !io.buf->avail())) {
    m_cxn->rxContext().complete();
    return;
  }

  recv();
}
void ZiMxIOCP::Cxn::send()
{
  if (m_txPending) return;
  if (m_rawTx) { sendRaw(); return; }

  unsigned n;

  auto buf = m_cxn->txContext().buf->data() + m_cxn->txContext().offset;
  unsigned len = m_cxn->txContext().buf->length - m_cxn->txContext().offset;
  ZeError e;

  WSABUF wsaBuf;
  wsaBuf.buf = reinterpret_cast<char *>(buf);
  wsaBuf.len = len;

  DWORD n_;

#if ZiMultiplex_FILTER
  if (ZuUnlikely(m_cxn->mx()->filterTx(m_cxn, buf, len))) {
    n = len;
    goto executed;
  }
#endif

retry:
  ZiDEBUG(m_cxn->mx(), ([
    socket = m_cxn->info().socket,
    size = m_cxn->txContext().buf->length,
    offset = m_cxn->txContext().offset,
    buf = ZiMultiplex::debugBuf(wsaBuf.buf, wsaBuf.len)
  ](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
      << " WSASend(" << buf.length() << ") size: " << size
      << " offset: " << offset << '\n'
      << ZtHexDump_(buf.cspan());
  }));

  if (m_cxn->info().datagram()) {
    alignas(WSACMSGHDR) uint8_t controlBuf[WSA_CMSG_SPACE(sizeof(int))];
    WSABUF control;
    control.buf = reinterpret_cast<char *>(controlBuf);
    control.len = sizeof(controlBuf);
    WSAMSG msg;
    memset(&msg, 0, sizeof(msg));
    if (!!m_cxn->txContext().addr) {
      msg.name = m_cxn->txContext().addr.sa();
      msg.namelen = m_cxn->txContext().addr.len();
    }
    msg.lpBuffers = &wsaBuf;
    msg.dwBufferCount = 1;
    msg.dwFlags = 0;
    ZiIPType::T type = txTOSType(
      m_cxn->txContext().addr, m_cxn->info().local.ip(), m_cxn->info().remote.ip());
    // Winsock exposes per-datagram ECN. QoS policy controls DSCP.
    if (type == ZiIPType::V6)
      putECN(msg, control, m_cxn->txContext().tos, IPPROTO_IPV6, IPV6_ECN);
    else
      putECN(msg, control, m_cxn->txContext().tos, IPPROTO_IP, IP_ECN);
    if (ZuUnlikely(WSASendMsg(m_cxn->info().socket, &msg, 0, &n_, 0, 0) ==
	  SOCKET_ERROR)) {
      e = WSAGetLastError();
      m_cxn->errorSend("WSASend", Zi::IOError, e);
      return;
    }
    n = n_;
    ZiDEBUG(m_cxn->mx(), ([
      socket = m_cxn->info().socket,
      len = wsaBuf.len,
      n
    ](auto &s) {
      s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
	<< " WSASendMsg(" << len << "): " << n;
    }));
  } else {
    if (m_cxn->txContext().disconnected() && len) {
      // TransmitPackets accepts at most INT_MAX - 1 bytes per operation.
      // Send any larger prefix normally so TF_DISCONNECT goes on the tail.
      constexpr unsigned maxBytes = 0x7ffffffe;
      if (len > maxBytes)
	wsaBuf.len = maxBytes;
      else if (auto transmit = ZiMxWSExt::instance()->transmitPackets()) {
	m_txElement.dwElFlags = TP_ELEMENT_MEMORY;
	m_txElement.cLength = len;
	m_txElement.pBuffer = buf;
	m_txPending = m_cxn->txContext().buf;
	using Executed = Overlapped::Executed;
	m_txOverlapped.init(Executed{this, ZmFnPtr<&ZiMxIOCP::Cxn::overlappedSend>{}});
	if (transmit(m_cxn->info().socket, &m_txElement, 1, 0,
	      &m_txOverlapped, TF_DISCONNECT) ||
	    (e = WSAGetLastError()).errNo() == WSA_IO_PENDING)
	  return; // immediate success also delivers an IOCP completion
	m_txOverlapped.clear();
	m_txPending = nullptr;
	if (e.errNo() != WSAEOPNOTSUPP) {
	  m_cxn->errorSend("WSASend", Zi::IOError, e);
	  return;
	}
      }
    }
    if (ZuUnlikely(WSASend(m_cxn->info().socket, &wsaBuf, 1, &n_, 0,
	    0, 0) == SOCKET_ERROR)) {
      e = WSAGetLastError();
      m_cxn->errorSend("WSASend", Zi::IOError, e);
      return;
    }
    n = n_;
    ZiDEBUG(m_cxn->mx(), ([
      socket = m_cxn->info().socket,
      len = wsaBuf.len,
      n
    ](auto &s) {
      s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>()
	<< " WSASend(" << len << "): " << n;
    }));
  }

#if ZiMultiplex_FILTER
executed:
#endif
  if (!m_cxn->executedSend(n)) return;

  buf = m_cxn->txContext().buf->data() + m_cxn->txContext().offset;
  len = m_cxn->txContext().buf->length - m_cxn->txContext().offset;

  wsaBuf.buf = reinterpret_cast<char *>(buf);
  wsaBuf.len = len;

  goto retry;
}

int ZiMxIOCP::Cxn::RawTx::putIP6Alert(
  const ZiCxnInfo &info, ZiTOS tos, ZeError *e)
{
  if (bufs[1].len > 0xffff - HopOptsLen) {
    *e = ZeError{WSAEMSGSIZE};
    return Zi::IOError;
  }
  auto source = info.local.sin6();
  if (ZiIP{source.sin6_addr}.wildcard()) {
    DWORD length = 0;
    if (WSAIoctl(info.socket, SIO_ROUTING_INTERFACE_QUERY, addr.sa(), addr.len(),
	&source, sizeof(source), &length, nullptr, nullptr)) {
      *e = ZeLastSockError;
      return Zi::IOError;
    }
    if (length != sizeof(source) || source.sin6_family != AF_INET6 ||
	ZiIP{source.sin6_addr}.wildcard()) {
      *e = ZeError{WSAEADDRNOTAVAIL};
      return Zi::IOError;
    }
  }
  int hops;
  int hopsLength = sizeof(hops);
  bool multicast = addr.ip().multicast();
  int option = multicast ? IPV6_MULTICAST_HOPS : IPV6_UNICAST_HOPS;
  if (getsockopt(info.socket, IPPROTO_IPV6, option,
      reinterpret_cast<char *>(&hops), &hopsLength)) {
    *e = ZeLastSockError;
    return Zi::IOError;
  }
  if (hops < 0) hops = multicast ? 1 : 64;

  unsigned payload = bufs[1].len + HopOptsLen;
  auto ecn = tos.is<uint8_t>() ? tos.p<uint8_t>() & 3 : 0;
  header[0] = 0x60;
  header[1] = uint8_t(ecn << 4);
  header[2] = header[3] = 0;
  header[4] = uint8_t(payload >> 8);
  header[5] = uint8_t(payload);
  header[6] = IPPROTO_HOPOPTS;
  header[7] = uint8_t(hops);
  memcpy(header + 8, source.sin6_addr.s6_addr, 16);
  memcpy(header + 24, addr.sin6().sin6_addr.s6_addr, 16);
  // Match the Router Alert encoding used by the other Zi backends.
  const uint8_t alert[HopOptsLen] = {info.ipProtocol, 0, 5, 2, 0, 0, 1, 0};
  memcpy(header + ZiRxContext::IP6HdrLen, alert, sizeof(alert));
  bufs[0] = {sizeof(header), reinterpret_cast<char *>(header)};
  msg.lpBuffers = bufs;
  msg.dwBufferCount = 2;
  return Zi::OK;
}

void ZiMxIOCP::Cxn::sendRaw()
{
  auto &tx = *m_rawTx;
  auto &io = m_cxn->txContext();
  const auto &info = m_cxn->info();
  tx.addr = io.addr ? io.addr : info.remote;
  if (tx.addr.ip().v6() && tx.addr.ip().multicast() && !tx.addr.sin6().sin6_scope_id)
    tx.addr.sin6().sin6_scope_id = info.options.mifIndex();
  tx.bufs[1] = {io.buf->length - io.offset,
    reinterpret_cast<char *>(io.buf->data() + io.offset)};
  tx.msg = {};
  tx.msg.name = tx.addr.sa();
  tx.msg.namelen = tx.addr.len();
  tx.msg.lpBuffers = &tx.bufs[1];
  tx.msg.dwBufferCount = 1;
  WSABUF control{sizeof(tx.control), reinterpret_cast<char *>(tx.control)};
  bool v6 = info.ipType == ZiIPType::V6;
  if (v6 && info.options.routerAlert()) {
    ZeError e;
    if (int status = tx.putIP6Alert(info, io.tos, &e); status != Zi::OK) {
      m_cxn->errorSend("IPv6 Router Alert", status, e);
      return;
    }
  } else {
    putECN(tx.msg, control, io.tos, v6 ? IPPROTO_IPV6 : IPPROTO_IP, v6 ? IPV6_ECN : IP_ECN);
  }
  using Executed = Overlapped::Executed;
  m_txOverlapped.init(Executed{this, ZmFnPtr<&ZiMxIOCP::Cxn::overlappedSend>{}});
  m_txPending = io.buf;
  if (tx.sendMsg(info.socket, &tx.msg, 0, nullptr, &m_txOverlapped, nullptr) != SOCKET_ERROR)
    return;
  auto e = ZeLastSockError;
  if (e.errNo() == WSA_IO_PENDING) return;
  m_txPending = nullptr;
  m_txOverlapped.clear();
  m_cxn->errorSend("WSASendMsg", Zi::IOError, e);
}

void ZiMxIOCP::Cxn::overlappedSend(int status, unsigned n, ZeError e)
{
  m_cxn->mx()->txRun([this, cxn = ZmRef(m_cxn), status, n, e]() {
    m_txPending = nullptr;
    if (!cxn->txUp().load_()) {
      // close_1 disarmed the callback. Rx can now retire the socket.
      m_cxn->mx()->rxRun([this, cxn, peer = m_txClosePeer]() {
	close_2(peer);
      });
      return;
    }
    if (status != Zi::OK) {
      m_cxn->errorSend("WSASend", status, e);
      return;
    }
    if (m_rawTx) {
      auto length = m_rawTx->bufs[1].len;
      auto header = m_rawTx->msg.dwBufferCount == 2 ? m_rawTx->bufs[0].len : 0;
      if (n != length + header)
	m_cxn->errorSend("WSASendMsg", Zi::IOError, ZeError{WSAEMSGSIZE});
      else if (cxn->executedSend(length))
	cxn->send();
      return;
    }
    m_txNativeDisconnected = true;
    if (!cxn->executedSend(n)) return;
    // Winsock has already disconnected. An unaccepted suffix cannot be retried.
    if (n < m_txElement.cLength)
      m_cxn->errorSend("WSASend", Zi::IOError, ZeError{WSAECONNABORTED});
    else
      close_1(false);
  });
}

void ZiMxIOCP::Cxn::disconnect(bool peer)
{
  // A peer FIN closes its sending half. Our marked suffix can still drain.
  if (m_cxn->txContext().disconnected() && !m_cxn->txContext().completed()) {
    if (peer) m_cxn->send();
    return;
  }
  if (m_txPending) {
    if (m_rawTx) close_1(peer);
    return; // close_1 or the pending TF_DISCONNECT owns retirement
  }
  if (m_txNativeDisconnected) { close_1(peer); return; }
  if (!m_cxn->txUp().load_()) return;
  m_cxn->txUp() = false;
  m_cxn->txContext().complete();
  m_cxn->mx()->rxRun([this, cxn = ZmRef(m_cxn), peer]() { disconnect_2(peer); });
}

void ZiMxIOCP::Cxn::disconnect_2(bool peer)
{
  if (!m_cxn->rxUp().load_()) {
    notifyDisconnected(peer);
    return;
  }

  m_cxn->rxContext().complete();
  m_cxn->rxUp() = 0;

  if (m_cxn->info().datagram()) {
    notifyDisconnected(peer);
    return;
  }

  ZiDEBUG(m_cxn->mx(), ([socket = m_cxn->info().socket](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>() <<
      " disconnect()";
  }));

  using Executed = Overlapped::Executed;
  Overlapped &overlapped = m_discOverlapped;
  ZeError e;
  m_discPeer = peer;
  overlapped.init(Executed{this, ZmFnPtr<&ZiMxIOCP::Cxn::overlappedDisconnect>{}});
  if (ZuLikely(DisconnectEx(m_cxn->info().socket, &overlapped, 0, 0) ||
	(e = WSAGetLastError()).errNo() == WSA_IO_PENDING)) {
    notifyDisconnected(peer); // Cancel receive and wait for both completions.
    return;
  }
  overlapped.clear();
  errorDisconnect(Zi::IOError, e, peer);
}

void ZiMxIOCP::Cxn::overlappedDisconnect(int status, unsigned, ZeError e)
{
  if (ZuUnlikely(status != Zi::OK)) {
    errorDisconnect(status, e, m_discPeer);
    return;
  }
  notifyDisconnected(m_discPeer);
}

void ZiMxIOCP::Cxn::errorDisconnect(int status, ZeError e, bool peer)
{
  notifyDisconnected(peer);
  if (e.errNo() != ZiENOTCONN)
    Error(
      "DisconnectEx",
      status, e);
}

void ZiMxIOCP::Cxn::notifyDisconnected(bool peer)
{
  m_discPending = true;
  m_discPeer = peer;
  m_cxn->rxContext().complete();
  if (m_rxPending) {
    CancelIoEx(reinterpret_cast<HANDLE>(m_cxn->info().socket),
      &m_rxOverlapped);
    return;
  }
  if (m_discOverlapped.pending()) return;
  m_discPending = false;
  m_backend->retired(m_cxn, peer);
}

void ZiMxIOCP::Cxn::close_1(bool peer)
{
  if (m_txPending) {
    if (!m_cxn->txUp().load_()) return;
    m_cxn->txUp() = false;
    m_txClosePeer = peer;
    m_cxn->txContext().complete();
    CancelIoEx(reinterpret_cast<HANDLE>(m_cxn->info().socket),
      &m_txOverlapped);
    return; // the completion is also delivered if cancellation lost the race
  }
  if (!m_cxn->txUp().load_()) return;
  m_cxn->txUp() = false;

  m_cxn->txContext().complete();

  m_cxn->mx()->rxRun([this, cxn = ZmRef(m_cxn), peer]() { close_2(peer); });
}

void ZiMxIOCP::Cxn::close_2(bool peer)
{
  if (!m_cxn->rxUp().load_()) {
    notifyDisconnected(peer);
    return;
  }

  m_cxn->rxContext().complete();
  m_cxn->rxUp() = 0;

  ZiDEBUG(m_cxn->mx(), ([socket = m_cxn->info().socket](auto &s) {
    s << "FD: " << ZuBoxed(socket).fmt<ZuFmt::Right<3>>() << " close()";
  }));

  notifyDisconnected(peer);
}

void ZiMxIOCP::retired(ZiConnection *cxn, bool peer)
{
  Socket s = cxn->info().socket;
  if (Zi::nullSocket(s)) return;
  ZmRef<ZiConnection> hold{cxn};
  m_cxns->del(s);
  cxn->notifyDisconnected(peer);
  finishStop();
}

void ZiMxIOCP::rx()
{
  DWORD len;
  ULONG_PTR key;
  OVERLAPPED *native;
  ZeError e;

  for (;;) {
    ZiDEBUG(mx(), ([
      nThreads = mx()->params().nThreads(),
      nConnections = m_cxns->count_(),
      nListeners = m_listeners->count_()
    ](auto &s) {
      s << "wait() nThreads: " << ZuBoxed(nThreads).fmt<ZuFmt::Right<2>>()
	<< " nConnections: " <<
	  ZuBoxed(nConnections).fmt<ZuFmt::Right<4>>()
	<< " nListeners: " << ZuBoxed(nListeners).fmt<ZuFmt::Right<3>>();
    }));
    native = nullptr;
    BOOL ok = GetQueuedCompletionStatus(m_completionPort, &len, &key, &native, INFINITE);
    auto overlapped = static_cast<Overlapped *>(native);
    if (!ok) {
      e = GetLastError();
      ZiDEBUG(mx(), ([
	overlapped,
	errNo = int(e.errNo())
      ](auto &s) {
	s << "wait() overlapped: " <<
	  ZuBoxPtr(overlapped).hex<false, ZuFmt::Alt<>>() <<
	  " errNo: " << errNo;
      }));
      if (!overlapped) {
	Error("GetQueuedCompletionStatus", Zi::IOError, e);
	return;
      }
      overlapped->complete(Zi::IOError, len, e);
    } else {
      ZiDEBUG(mx(), ([overlapped](auto &s) {
	s << "wait() overlapped: " <<
	  ZuBoxPtr(overlapped).hex<false, ZuFmt::Alt<>>();
      }));
      if (!overlapped) { // PostQueuedCompletionStatus() called
	ZiDEBUG(mx(), "wait() woken by PostQueuedCompletionStatus()");
	return;
      }
      overlapped->complete(Zi::OK, len, ZeOK);
    }
    finishStop();
  }
}

void ZiMxIOCP::wake()
{
  ZmGuard guard{m_wakeLock};
  if (m_completionPort) PostQueuedCompletionStatus(m_completionPort, 0, 0, nullptr);
}

void ZiMxIOCP::finishStop()
{
  if (!m_stopping || m_cxns->count_() || m_connects->count_() || m_pendingAccepts) return;
  m_stopping = false;
  mx()->pluginStopped({});
}

#endif

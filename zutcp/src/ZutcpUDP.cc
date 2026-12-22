//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <linux/rtnetlink.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <zof/ZuArray.hh>

#include <zof/ZutcpUDP.hh>

namespace Zutcp {

static ZiIP udpWildcard(ZiIPType::T family)
{
  return family == ZiIPType::V6 ? ZiIP{in6addr_any} : ZiIP{in_addr{}};
}

static unsigned udpKey(ZiIPType::T family, uint16_t port)
{
  return (unsigned(family)<<16) | port;
}

static unsigned rawKey(ZiIPType::T family, uint8_t protocol)
{
  return (1U<<24) | udpKey(family, protocol);
}

IPPath MxPlugin::multicastPath(ZiIP local, ZiIP group, const ZiCxnOptions &options) const
{
  if (options.multicast() && !options.mif().wildcard()) local = options.mif();
  if (local.type() != group.type() || local.wildcard() || local.multicast()) return {};

  IPPath path{.local = local, .remote = group, .mtu = m_mtu};
  memcpy(path.localMAC, m_xdp->mac().data(), sizeof(path.localMAC));
  multicastMAC(group, path.remoteMAC);
  return path;
}

static ZeException membershipError(int error)
{
  return ZeEXCEPT(Error, "Zutcp", ([error = ZeError{error}](auto &s) {
    s << "UDP multicast membership: " << error;
  }));
}

MxPlugin::DatagramCxn::DatagramCxn(MxPlugin *owner, const ZiCxnInfo &info, IPPath path) :
  m_owner{owner}, m_info{info}
{
  auto family = info.local.ip().type();
  bindKey = info.type == ZiCxnType::Raw ?
    rawKey(family, info.ipProtocol) : udpKey(family, info.local.port());
  if (path.remote && !path.remote.multicast()) {
    m_paths[0] = ZuMv(path);
    m_pathCount = m_nextPath = 1;
  }
}

MxPlugin::DatagramCxn::~DatagramCxn()
{
  if (m_membershipFD >= 0) ::close(m_membershipFD);
}

ZuUnion<void, ZeException> MxPlugin::DatagramCxn::join()
{
  if (!m_info.options.multicast() || !m_info.options.mreqs().length()) return {};
  auto v6 = m_info.local.ip().v6();
  m_membershipFD = ::socket(v6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (m_membershipFD < 0) return membershipError(errno);
  auto ifindex = m_owner->m_params.routingIfindex;
  for (const auto &membership : m_info.options.mreqs()) {
    int result;
    if (v6) {
      if (membership.ifIndex() && membership.ifIndex() != ifindex)
	return membershipError(EINVAL);
      ipv6_mreq req{membership.addr().in6Addr(), ifindex};
      result = ::setsockopt(m_membershipFD, IPPROTO_IPV6, IPV6_JOIN_GROUP, &req, sizeof(req));
    } else {
      auto mif = membership.mif();
      ip_mreqn req{membership.addr().inAddr(), mif ? mif.inAddr() : in_addr{}, int(ifindex)};
      result = ::setsockopt(m_membershipFD, IPPROTO_IP, IP_ADD_MEMBERSHIP, &req, sizeof(req));
    }
    if (result < 0) return membershipError(errno);
  }
  return {};
}

bool MxPlugin::DatagramCxn::accepts(ZiIP local, const ZiSockAddr &peer) const
{
  if (retiring || !mxCxn || !mxCxn->rxUp() ||
      (!m_info.local.ip().wildcard() && m_info.local.ip() != local) ||
      (m_info.type == ZiCxnType::UDP && m_info.remote && m_info.remote != peer)) return false;
  if (!local.multicast()) return true;
  if (!m_info.options.multicast()) return false;
  for (const auto &membership : m_info.options.mreqs())
    if (membership.addr() == local) return true;
  return false;
}

ZiIOBuf *MxPlugin::DatagramCxn::rxBuf() const
{
  auto cxn = mxCxn;
  if (!cxn || !cxn->rxUp()) return nullptr;
  auto &io = cxn->rxContext();
  auto stub = io.buf.ptr();
  if (io.completed() || !stub || stub->allocator() != m_info.rxAllocator ||
      !stub->registered() || stub->data_()) return nullptr;
  return stub;
}

bool MxPlugin::DatagramCxn::receive(
  uint8_t *frame, unsigned offset, unsigned length,
  const ZiSockAddr &src, const ZiSockAddr &dst, uint8_t tos, ZiRxBurst *burst)
{
  auto cxn = mxCxn;
  if (burst) burst->boundary(cxn);
  auto stub = rxBuf();
  if (!stub) return false;
  auto &io = cxn->rxContext();
  auto owner = stub->owner;
  stub->data__ = uintptr_t(frame) | ZiIOBuf::Registered;
  stub->size = offset + length;
  stub->skip = offset;
  stub->length = length;
  io.src = src;
  io.dst = dst;
  io.ifIndex = m_owner->m_xdp->ifindex();
  io.tos = tos;
  io.flags = 0;
  io.burst = burst;
  if (m_info.type == ZiCxnType::Raw) io();
  else while (!io.completed() && !io()) { }
  io.burst = nullptr;
  if (io.completed()) {
    if (burst) burst->flush();
    if (io.disconnected()) cxn->disconnect();
  } else if (!io.buf || io.buf.ptr() == stub) {
    if (burst) burst->flush();
    // Preserve a retained datagram and arm fresh metadata for the next packet.
    io.buf = m_info.rxAllocator->allocBuf(owner, 0, m_info.mps);
    if (!io.buf) io.complete();
  }
  return true;
}

void MxPlugin::DatagramCxn::receiveCopy(
  ZuBSpan frame, ZuBSpan data,
  const ZiSockAddr &src, const ZiSockAddr &dst, uint8_t tos, ZiRxBurst *burst)
{
  if (!rxBuf()) return;
  auto pool = m_owner->m_ingress.ptr();
  auto copy = pool->alloc();
  if (!copy) return;
  memcpy(copy, frame.data(), frame.length());
  if (!receive(copy, unsigned(data.data() - frame.data()), data.length(), src, dst, tos, burst))
    pool->free(copy);
}

ZiSockAddr MxPlugin::DatagramCxn::destination(const ZiTxContext &io) const
{
  return io.addr ? io.addr : m_info.remote;
}

void MxPlugin::DatagramCxn::send(ZiConnection *cxn)
{
  if (cxn->txContext().closed()) { cxn->close(); return; }
  if (sendingTx()) return;
  m_sending = true;
  sendNext(cxn);
}

const IPPath *MxPlugin::DatagramCxn::findPath(const ZiIP &peer, uint64_t generation)
{
  if (m_generation != generation) {
    m_generation = generation;
    m_pathCount = m_nextPath = 0;
  }
  if (!m_pathCount) return nullptr;
  if (m_paths[m_pathIndex].remote == peer) return &m_paths[m_pathIndex];
  for (unsigned i = 0; i < m_pathCount; ++i) {
    if (m_paths[i].remote == peer) {
      m_pathIndex = i;
      return &m_paths[i];
    }
  }
  return nullptr;
}

void MxPlugin::DatagramCxn::sendNext(ZiConnection *cxn)
{
  auto &io = cxn->txContext();
  while (cxn->txUp() && !io.completed()) {
    auto dest = destination(io);
    if (!dest || (m_info.type == ZiCxnType::Raw ? dest.port() : !dest.port()) ||
	dest.ip().wildcard() ||
	dest.ip().type() != m_info.local.ip().type()) {
      sent(cxn, -1);
      continue;
    }
    if (dest.ip().multicast()) {
      auto path = m_owner->multicastPath(m_info.local.ip(), dest.ip(), m_info.options);
      if (path.local) {
	if (!sendPath(cxn, dest, path)) return;
	continue;
      }
      if (m_info.type == ZiCxnType::UDP) { sent(cxn, -1); continue; }
    }
    auto generation = m_owner->udpRouteGeneration();
    if (auto path = findPath(dest.ip(), generation)) {
      if (!sendPath(cxn, dest, *path)) return;
      continue;
    }
    m_owner->rxRun([endpoint = this, cxn, head = io.buf.ptr(), dest, generation] {
      if (endpoint->retiring) return;
      auto owner = endpoint->m_owner;
      auto local = endpoint->m_info.local.ip();
      auto route = owner->resolve(dest.ip(), local.multicast() ? ZiIP{} : local);
      owner->txRun([endpoint, cxn, head, dest, generation, route = ZuMv(route)]() mutable {
	endpoint->routed(cxn, head, dest, generation, ZuMv(route));
      });
    });
    return;
  }
  m_sending = false;
}

void MxPlugin::DatagramCxn::routed(
  ZiConnection *cxn, ZiIOBuf *head, const ZiSockAddr &dest, uint64_t generation,
  ZuUnion<IPPath, ZeException> route)
{
  auto &io = cxn->txContext();
  if (cxn->txUp() && io.closed()) { cxn->close(); return; }
  if (cxn->txUp() && !io.completed() && io.buf == head && destination(io) == dest &&
      (m_owner->m_udpRouteFD < 0 || generation == m_owner->udpRouteGeneration())) {
    if (route.is<IPPath>()) {
      m_pathIndex = m_nextPath;
      m_paths[m_pathIndex] = ZuMv(route.p<IPPath>());
      m_nextPath = (m_nextPath + 1) % NPaths;
      if (m_pathCount < NPaths) ++m_pathCount;
      if (!sendPath(cxn, dest, m_paths[m_pathIndex])) return;
    } else {
      m_owner->reportError(ZuMv(route.p<ZeException>()));
      sent(cxn, -1);
    }
  }
  sendNext(cxn);
}

// Return false while the current head owns a future wakeup.
bool MxPlugin::DatagramCxn::sendPath(
  ZiConnection *cxn, const ZiSockAddr &dest, const IPPath &path)
{
  auto &io = cxn->txContext();
  int result = submit(io, dest, path);
  if (result == Zi::NotReady) {
    m_parked = io.buf.ptr();
    // Admission may have synchronously retired the last submission.
    m_owner->waitTx(this);
    if (!txWaitPrev) backoff(Zm::now() + m_owner->txBackoff());
    return false;
  }
  sent(cxn, result);
  return true;
}

void MxPlugin::DatagramCxn::backoff(ZuTime deadline)
{
  m_owner->mx()->add(&m_retryTimer, deadline, ZmScheduler::Update,
    [this, deadline](auto &&arm) {
      return arm([this, deadline] {
	if (!m_parked) return;
	// The scheduler coalesces near deadlines within its timer quantum.
	if (Zm::now() < deadline) backoff(deadline);
	else retryTx();
      });
    }, m_owner->txThread());
}

bool MxPlugin::DatagramCxn::cancelRetry()
{
  return m_owner->mx()->del(&m_retryTimer);
}

void MxPlugin::DatagramCxn::retryTx()
{
  if (parkedTx()) resumeTx(m_owner->m_xdp->ready() ? Zi::OK : Zi::IOError);
}

void MxPlugin::DatagramCxn::resumeTx(int result)
{
  if (!m_parked) return;
  auto cxn = mxCxn;
  if (!cxn || !cxn->txUp() || cxn->plugin() != this) return;
  auto &io = cxn->txContext();
  if (io.closed()) { cxn->close(); return; }
  if (io.buf.ptr() != m_parked) {
    m_parked = nullptr;
    m_txCopy = nullptr;
  }
  else if (result == Zi::IOError) sent(cxn, result);
  sendNext(cxn);
}

void MxPlugin::DatagramCxn::cancelTx()
{
  m_owner->cancelTxWait(this);
  cancelRetry();
  m_txCopy = nullptr;
  m_parked = nullptr;
}

int MxPlugin::DatagramCxn::submit(
  const ZiTxContext &io, const ZiSockAddr &dest, const IPPath &path)
{
  bool raw = m_info.type == ZiCxnType::Raw;
  if (!io.buf || (!raw && io.offset) || io.offset > io.buf->length ||
      io.buf->skip > io.buf->size || io.buf->length > io.buf->size - io.buf->skip) return -1;
  auto buf = io.buf.ptr();
  auto allocator = buf->allocator();
  auto type = raw ? Zi::IOBufType::TxRaw : Zi::IOBufType::TxUDP;
  if (!buf->registered() || buf->builtin() || !buf->data_() ||
      allocator->mx != m_owner->mx() || allocator->type != type ||
      !allocator->pool || allocator->pool->type != type)
    return -1;
  unsigned length = buf->length - io.offset;
  if (io.offset) {
    // Prepending in the caller's slot would overwrite its retained prefix.
    if (!m_txCopy) {
      m_txCopy = allocator->allocBuf(buf->owner, length);
      if (!m_txCopy) return -1;
      if (length) memcpy(m_txCopy->data(), buf->data() + io.offset, length);
    }
    buf = m_txCopy.ptr();
  }
  bool alert = raw && m_info.options.routerAlert();
  unsigned head = raw ? ipHead(dest.ip().type(), alert) : udpHead(dest.ip().type());
  unsigned offset = buf->skip;
  if (!head || offset < head) return -1;
  auto frame = buf->data_() + offset - head;
  unsigned capacity = buf->size - (offset - head);
  auto writable = m_owner->txReady(frame);
  if (writable == Zi::NotReady) {
    m_owner->reconcileTx();
    writable = m_owner->txReady(frame);
  }
  if (writable != Zi::OK) return writable;
  // Header framing uses provider headroom. Zi still owns the unchanged producer
  // descriptor and caller lease; the backend acquires its independent lease.
  bool multicast = dest.ip().multicast();
  uint8_t hops = m_info.options.ttl() && (raw || multicast) ?
    uint8_t(m_info.options.ttl()) : multicast ? 1 : 64;
  uint8_t tos = io.tos.is<uint8_t>() ? io.tos.p<uint8_t>() : 0;
  bool offload = !raw && m_owner->m_udpChksumOffload;
  unsigned wire = raw ? writeIP(frame, capacity, path, m_info.ipProtocol, length, tos, hops, alert) :
    writeUDP(frame, capacity, path, m_info.local.port(), dest.port(), length, tos, hops, offload);
  if (!wire) return -1;
  uint8_t *loop = nullptr;
  if (multicast && (!m_info.options.multicast() || m_info.options.loopBack()) &&
      wire <= m_owner->m_ingress->size) {
    loop = m_owner->m_ingress->alloc();
    if (loop) {
      memcpy(loop, frame, wire);
      if (offload) finishUDP(loop + ipHead(path.local.type()), length + 8);
    }
  }
  TxRetry retry{.spin = !m_parked};
  auto result = m_owner->submitPacket(frame, wire, false, nullptr, &retry);
  if (result == Zi::OK) m_owner->submittedPackets(1);
  if (loop) {
    if (result == Zi::OK)
      m_owner->rxRun([owner = m_owner, loop, wire] {
	IPView ip;
	if (owner->ready() && readIP({loop, wire}, ip)) {
	  if (ip.protocol == IPPROTO_UDP) {
	    if (owner->m_rawCount) owner->receivedRaw(loop, ip, nullptr);
	    owner->receivedUDP(loop, wire, ip, nullptr);
	    return;
	  }
	  if (owner->receivedRaw(loop, ip, nullptr)) return;
	}
	owner->m_ingress->free(loop);
      });
    else m_owner->m_ingress->free(loop);
  }
  return result == Zi::OK ? int(length) : int(result);
}

void MxPlugin::DatagramCxn::sent(ZiConnection *cxn, int length)
{
  m_txCopy = nullptr;
  m_parked = nullptr;
  auto &io = cxn->txContext();
  auto original = io.buf;
  if (length >= 0) {
    auto offset = io.offset;
    if (cxn->executedSend(unsigned(length)) && io.buf == original && io.offset == offset)
      io.complete(); // A datagram is atomic. Retrying the same cursor would duplicate it.
    return;
  }
  bool finish = io.disconnected();
  io.length = length;
  while (!io.completed() && !io.closed() && !io()) { }
  if (finish || io.closed() || io.disconnected()) cxn->close();
  else if (!io.completed() && io.buf == original.ptr()) io.complete();
}

void MxPlugin::DatagramCxn::close(bool peer)
{
  if (retiring) return;
  m_owner->unbindDatagram(this);
  if (m_membershipFD >= 0) {
    ::close(m_membershipFD);
    m_membershipFD = -1;
  }
  if (mxCxn) mxCxn->rxUp() = 0;
  m_owner->closingCxn(*this);
  m_owner->retireDatagram(this, peer);
}

void MxPlugin::DatagramCxn::releaseCxnRx()
{
  m_owner->releaseCxn(*this);
  m_owner->cxnRetired();
}

void MxPlugin::openUDPRouteMonitor()
{
  // Open before publishing Up so connected UDP setup is covered as well.
  m_udpRouteGeneration = m_udpRouteCheck = 0;
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) return;
  sockaddr_nl addr{};
  addr.nl_family = AF_NETLINK;
  addr.nl_groups = RTMGRP_LINK | RTMGRP_NEIGH | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR |
    RTMGRP_IPV4_ROUTE | RTMGRP_IPV6_ROUTE | RTMGRP_IPV4_RULE |
    (1U << (RTNLGRP_IPV6_RULE - 1));
  int group = RTNLGRP_NEXTHOP;
  if (::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) ||
      setsockopt(fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &group, sizeof(group))) {
    ::close(fd);
    return;
  }
  m_udpRouteFD = fd;
}

uint64_t MxPlugin::udpRouteGeneration()
{
  // One coarse vDSO clock read per send. Service the shared subscription
  // on demand, at most once per 10ms of active UDP output.
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
  uint64_t now = uint64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
  if (now < m_udpRouteCheck) return m_udpRouteGeneration;
  m_udpRouteCheck = now + 10000000;
  bool changed = m_udpRouteFD < 0;
  if (!changed) {
    // Every subscribed message invalidates all paths, including an overrun.
    // Discard whole datagrams without copying or parsing the route payload.
    for (unsigned i = 0; i < ZutcpUDPRouteRxBudget; ++i) {
      char byte;
      if (::recv(m_udpRouteFD, &byte, 1, MSG_DONTWAIT) < 0) {
	if (errno != EAGAIN && errno != EWOULDBLOCK) {
	  changed = true;
	  if (errno != EINTR && errno != ENOBUFS) {
	    ::close(m_udpRouteFD);
	    m_udpRouteFD = -1;
	  }
	}
	break;
      }
      changed = true;
    }
  }
  if (changed) ++m_udpRouteGeneration;
  return m_udpRouteGeneration;
}

void MxPlugin::udp(
  ZiConnectFn connected, ZiFailFn fail, ZiIPType::T family, ZiIP local, uint16_t localPort,
  ZiIP remote, uint16_t remotePort, Zi::IOBufAllocator *allocator, ZiCxnOptions options)
{
  ZmAssert_(rxInvoked());
  if (!ready() || !connected || !options.udp() || !allocator ||
      allocator->pool != m_ingress.ptr() ||
      (family != ZiIPType::V4 && family != ZiIPType::V6) ||
      (local && local.type() != family) ||
      (remote && (remote.type() != family || !remotePort || remote.wildcard())) ||
      (options.multicast() && (!options.multicastValid(family) || options.ttl() > 255 ||
	(options.mifIndex() && options.mifIndex() != m_params.routingIfindex)))) {
    if (fail) fail(false);
    return;
  }

  IPPath path{};
  if (remote) {
    if (remote.multicast()) {
      path = multicastPath(local, remote, options);
      if (!path.local) { if (fail) fail(false); return; }
    } else {
      auto route = resolve(remote, local.multicast() ? ZiIP{} : local);
      if (route.is<ZeException>()) {
        reportError(ZuMv(route.p<ZeException>()));
        if (fail) fail(true);
        return;
      }
      path = ZuMv(route.p<IPPath>());
    }
    if (!local || local.wildcard()) local = path.local;
  } else if (!local) local = udpWildcard(family);

  auto available = [this, family, &local, &options](uint16_t port) {
    auto i = m_datagramBindings.citer(udpKey(family, port));
    while (auto node = i()) {
      auto &info = static_cast<DatagramCxn *>(node)->info();
      auto ip = info.local.ip();
      if ((local == ip || local.wildcard() || ip.wildcard()) &&
	  !(options.multicast() && info.options.multicast())) return false;
    }
    return true;
  };
  if (!localPort) {
    for (unsigned tries = ClientPorts::Count; tries; --tries) {
      auto candidate = uint16_t(m_nextUdpPort++);
      if (m_nextUdpPort == ClientPorts::End) m_nextUdpPort = ClientPorts::First;
      if (available(candidate)) { localPort = candidate; break; }
    }
  }
  if (!localPort || !available(localPort)) { if (fail) fail(true); return; }

  unsigned head = udpHead(family) - 14;
  unsigned mps = remote ? (path.mtu > head ? path.mtu - head : 0) : ~uint32_t(0);
  ZiCxnInfo info{.type = ZiCxnType::UDP, .socket = Zi::nullSocket(), .options = ZuMv(options),
    .local = ZiSockAddr{local, localPort}, .remote = remote ? ZiSockAddr{remote, remotePort} :
      ZiSockAddr{}, .mps = mps, .rxAllocator = allocator};
  openDatagram(ZuMv(connected), ZuMv(fail), ZuMv(info), ZuMv(path));
}

void MxPlugin::raw(
  ZiConnectFn connected, ZiFailFn fail, ZiIPType::T family, uint8_t protocol,
  ZiIP local, ZiIP remote, Zi::IOBufAllocator *allocator, ZiCxnOptions options)
{
  ZmAssert_(rxInvoked());
  if (!ready() || !connected || allocator->pool != m_ingress.ptr() ||
      options.ttl() > 255 || (remote && remote.wildcard()) ||
      (options.mifIndex() && options.mifIndex() != m_params.routingIfindex)) {
    if (fail) fail(false);
    return;
  }
  if (!local) local = udpWildcard(family);
  auto mps = m_mtu - (ipHead(family, options.routerAlert()) - 14);
  ZiCxnInfo info{
    .type = ZiCxnType::Raw, .socket = Zi::nullSocket(), .options = ZuMv(options),
    .local = {local, 0}, .remote = {remote, 0}, .mps = mps,
    .rxAllocator = allocator, .ipType = family, .ipProtocol = protocol};
  openDatagram(ZuMv(connected), ZuMv(fail), ZuMv(info), {});
}

void MxPlugin::openDatagram(ZiConnectFn connected, ZiFailFn fail, ZiCxnInfo info, IPPath path)
{
  ZmRef<DatagramCxn> endpoint = new DatagramCxn{this, info, ZuMv(path)};
  auto joined = endpoint->join();
  if (joined.is<ZeException>()) {
    reportError(ZuMv(joined.p<ZeException>()));
    if (fail) fail(false);
    return;
  }
  if (!reserveCxn()) { if (fail) fail(false); return; }
  if (!publishDatagram(endpoint, connected, ZuMv(info))) endpoint->close(false);
}

bool MxPlugin::receivedRaw(uint8_t *frame, const IPView &ip, ZiRxBurst *burst)
{
  ZiSockAddr src{ip.remote, 0}, dst{ip.local, 0};
  auto key = rawKey(ip.local.type(), uint8_t(ip.protocol));
  ZuBSpan data{frame + 14, ip.ipLength};
  unsigned length = 14 + ip.ipLength;
  // TCP and UDP still need the original backing even when there is a raw observer.
  bool keepFrame = ip.protocol == IPPROTO_TCP || ip.protocol == IPPROTO_UDP;
  if (ip.local.multicast())
    return receivedMulticast(key, frame, length, data, src, dst, ip.tos, burst, keepFrame);
  ZmRef<DatagramCxn> match;
  {
    auto i = m_datagramBindings.citer(key);
    while (auto node = i()) {
      auto endpoint = static_cast<DatagramCxn *>(node);
      if (!endpoint->accepts(ip.local, src) || !endpoint->rxBuf()) continue;
      match = endpoint;
      if (!endpoint->info().local.ip().wildcard()) break;
    }
  }
  if (!match) return false;
  if (!keepFrame) return match->receive(frame, 14, ip.ipLength, src, dst, ip.tos, burst);
  match->receiveCopy({frame, length}, data, src, dst, ip.tos, burst);
  return false;
}

bool MxPlugin::receivedMulticast(
  unsigned key, uint8_t *frame, unsigned length, ZuBSpan data,
  const ZiSockAddr &src, const ZiSockAddr &dst, uint8_t tos,
  ZiRxBurst *burst, bool keepFrame)
{
  ZuArray<ZmRef<DatagramCxn>, ZutcpUDPMcastMatchMax> matches;
  {
    auto i = m_datagramBindings.citer(key);
    auto local = dst.ip();
    while (auto node = i()) {
      auto endpoint = static_cast<DatagramCxn *>(node);
      if (!endpoint->accepts(local, src)) continue;
      new (matches.push()) ZmRef{endpoint};
      if (matches.length() == matches.N) break;
    }
  }
  for (unsigned j = 0, n = matches.length(); j < n; ++j) {
    auto endpoint = matches[j].ptr();
    if (!keepFrame && j + 1 == n)
      return endpoint->receive(
	frame, unsigned(data.data() - frame), data.length(), src, dst, tos, burst);
    endpoint->receiveCopy({frame, length}, data, src, dst, tos, burst);
  }
  return false;
}

void MxPlugin::receivedUDP(uint8_t *frame, unsigned length, const IPView &ip, ZiRxBurst *burst)
{
  UDPView udp;
#if Zutcp_validateChksum
  bool validate = !m_udpChksumOffload;
#else
  constexpr bool validate = false;
#endif
  if (readUDP(ip, udp, validate)) {
    ZiSockAddr peer{ip.remote, udp.srcPort};
    ZiSockAddr dst{ip.local, udp.dstPort};
    auto key = udpKey(ip.local.type(), udp.dstPort);
    if (!ip.local.multicast()) {
      auto offset = unsigned(udp.payload.data() - frame);
      ZmRef<DatagramCxn> match;
      {
	auto i = m_datagramBindings.citer(key);
	while (auto node = i()) {
	  auto endpoint = static_cast<DatagramCxn *>(node);
	  if (!endpoint->accepts(ip.local, peer)) continue;
	  if (!match || endpoint->info().local.ip() == ip.local) match = endpoint;
	  if (endpoint->info().local.ip() == ip.local && endpoint->info().remote) break;
	}
      }
      if (match &&
          match->receive(frame, offset, udp.payload.length(), peer, dst, ip.tos, burst)) return;
    } else if (receivedMulticast(key, frame, length, udp.payload, peer, dst, ip.tos, burst))
      return;
  }
  if (burst) burst->flush();
  if (m_params.packet)
    m_params.packet(new Zi::IOBufStub<ZiIOBuf, ZiIOBuf_HeapID>{
      frame, length, &m_packetRx.p<1>(), this, length, false, true});
  else m_ingress->free(frame);
}

void MxPlugin::sendDatagram(ZiConnection *cxn)
{
  static_cast<DatagramCxn *>(cxn->plugin())->send(cxn);
}

void MxPlugin::closeDatagram(ZiConnection *cxn, bool peer)
{
  if (!cxn->txUp()) return;
  ZmRef<DatagramCxn> endpoint = static_cast<DatagramCxn *>(cxn->plugin());
  if (endpoint) endpoint->cancelTx();
  cxn->txUp() = 0;
  cxn->txContext().complete();
  if (endpoint)
    rxRun([endpoint = ZuMv(endpoint), peer] { endpoint->close(peer); });
}

} // Zutcp

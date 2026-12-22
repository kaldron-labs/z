//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <zof/ZePlatform.hh>

#include <zof/ZutcpChecksum.hh>
#include <zof/ZutcpIP.hh>

namespace Zutcp {

// Operation labels below are static literals; preserve the native error in the event.
static ZeException osError(const char *operation, int code)
{
  return ZeEXCEPT(Error, "Zutcp", ([operation, error = ZeError{code}](auto &out) {
    out << operation << ": " << error;
  }));
}

ZuUnion<unsigned, ZeException> interfaceMTU(unsigned interface)
{
  ifreq request{};
  if (!if_indextoname(interface, request.ifr_name))
    return osError("interface name query", errno);
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return osError("interface query socket", errno);
  auto result = ioctl(fd, SIOCGIFMTU, &request);
  auto saved = errno;
  close(fd);
  if (result < 0) return osError("interface MTU query", saved);
  if (request.ifr_mtu <= 0)
    return ZeEXCEPT(Error, "Zutcp", "interface has no usable MTU");
  return unsigned(request.ifr_mtu);
}

// Targeted request/reply only: no multicast subscription or routing-table copy.
// Called during cold control setup; a missing kernel reply has a bounded wait.
static ZuUnion<int, ZeException> queryRoute(
  int fd, nlmsghdr *request, uint8_t *reply, unsigned size)
{
  sockaddr_nl kernel{};
  kernel.nl_family = AF_NETLINK;
  auto sent = sendto(fd, request, request->nlmsg_len, 0,
    reinterpret_cast<sockaddr *>(&kernel), sizeof(kernel));
  if (sent != int(request->nlmsg_len)) return osError("route request", sent < 0 ? errno : EIO);
  iovec vector{reply, size};
  msghdr message{};
  message.msg_name = &kernel;
  message.msg_namelen = sizeof(kernel);
  message.msg_iov = &vector;
  message.msg_iovlen = 1;
  int n;
  do { n = recvmsg(fd, &message, MSG_TRUNC); } while (n < 0 && errno == EINTR);
  if (n < 0) return osError("route reply", errno);
  auto header = reinterpret_cast<nlmsghdr *>(reply);
  if (unsigned(n) > size || !NLMSG_OK(header, n) || kernel.nl_pid ||
      header->nlmsg_seq != request->nlmsg_seq) {
    return ZeEXCEPT(Error, "Zutcp", "invalid route reply");
  }
  if (header->nlmsg_type == NLMSG_ERROR) {
    if (header->nlmsg_len < NLMSG_LENGTH(sizeof(nlmsgerr))) {
      return ZeEXCEPT(Error, "Zutcp", "truncated route error");
    }
    auto result = reinterpret_cast<nlmsgerr *>(NLMSG_DATA(header));
    return osError("kernel route/neighbor lookup", -result->error);
  }
  return n;
}

static void routeAttr(nlmsghdr *request, unsigned type, const void *data, unsigned size)
{
  auto attr = reinterpret_cast<rtattr *>(
    reinterpret_cast<uint8_t *>(request) + NLMSG_ALIGN(request->nlmsg_len));
  attr->rta_type = type;
  attr->rta_len = RTA_LENGTH(size);
  memcpy(RTA_DATA(attr), data, size);
  request->nlmsg_len = NLMSG_ALIGN(request->nlmsg_len) + RTA_SPACE(size);
}

void multicastMAC(ZiIP group, uint8_t (&mac)[6])
{
  if (group.v6()) {
    mac[0] = mac[1] = 0x33;
    memcpy(mac + 2, group.in6Addr().s6_addr + 12, 4);
  } else {
    uint32_t ip = ZuBE(group.inAddr().s_addr);
    mac[0] = 0x01;
    mac[1] = 0;
    mac[2] = 0x5e;
    mac[3] = (ip >> 16) & 0x7f;
    mac[4] = uint8_t(ip >> 8);
    mac[5] = uint8_t(ip);
  }
}

static ZuUnion<IPPath, ZeException> resolvePath(
  int fd, unsigned interface, IPPath path)
{
  auto family = path.remote.type() == ZiIPType::V4 ? AF_INET : AF_INET6;
  unsigned bytes = family == AF_INET ? sizeof(in_addr) : sizeof(in6_addr);
  const void *destination = family == AF_INET ?
    static_cast<const void *>(&path.remote.inAddr()) : &path.remote.in6Addr();
  // Each request has one protocol address plus one interface attribute at most.
  alignas(nlmsghdr) uint8_t request[NLMSG_SPACE(sizeof(rtmsg)) + RTA_SPACE(16) + RTA_SPACE(4)]{};
  alignas(nlmsghdr) uint8_t reply[ZutcpRouteReplySize];
  auto header = reinterpret_cast<nlmsghdr *>(request);
  header->nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
  header->nlmsg_type = RTM_GETROUTE;
  header->nlmsg_flags = NLM_F_REQUEST;
  header->nlmsg_seq = 1;
  auto route = reinterpret_cast<rtmsg *>(NLMSG_DATA(header));
  route->rtm_family = family;
  route->rtm_dst_len = bytes<<3;
  routeAttr(header, RTA_DST, destination, bytes);
  routeAttr(header, RTA_OIF, &interface, sizeof(interface));
  auto result = queryRoute(fd, header, reply, sizeof(reply));
  if (result.is<ZeException>()) return ZuMv(result.p<ZeException>());
  auto answer = reinterpret_cast<nlmsghdr *>(reply);
  if (answer->nlmsg_type != RTM_NEWROUTE || answer->nlmsg_len < NLMSG_LENGTH(sizeof(rtmsg))) {
    return ZeEXCEPT(Error, "Zutcp", "missing route result");
  }
  route = reinterpret_cast<rtmsg *>(NLMSG_DATA(answer));
  bool multicast = path.remote.multicast();
  if (route->rtm_family != family ||
      (route->rtm_type != RTN_UNICAST && !(multicast && route->rtm_type == RTN_MULTICAST))) {
    return ZeEXCEPT(Error, "Zutcp", "unusable route on configured interface");
  }
  uint8_t nextHop[16];
  memcpy(nextHop, destination, bytes);
  ZiIP source;
  unsigned output = 0;
  int remaining = RTM_PAYLOAD(answer);
  for (auto attr = RTM_RTA(route); RTA_OK(attr, remaining); attr = RTA_NEXT(attr, remaining)) {
    unsigned n = RTA_PAYLOAD(attr);
    auto data = RTA_DATA(attr);
    switch (attr->rta_type) {
      case RTA_OIF:
	if (n == sizeof(output)) memcpy(&output, data, n);
	break;
      case RTA_GATEWAY:
	if (n == bytes) memcpy(nextHop, data, n);
	break;
      case RTA_PREFSRC:
	if (n == bytes) {
	  if (family == AF_INET) {
	    in_addr ip; memcpy(&ip, data, bytes); source = ip;
	  } else {
	    in6_addr ip; memcpy(&ip, data, bytes); source = ip;
	  }
	}
	break;
      case RTA_METRICS: {
	int length = n;
	for (auto metric = static_cast<rtattr *>(data); RTA_OK(metric, length);
	    metric = RTA_NEXT(metric, length)) {
	  if (metric->rta_type != RTAX_MTU || RTA_PAYLOAD(metric) != sizeof(unsigned)) continue;
	  unsigned mtu;
	  memcpy(&mtu, RTA_DATA(metric), sizeof(mtu));
	  if (mtu && mtu < path.mtu) path.mtu = mtu;
	}
      } break;
    }
  }
  if (output != interface)
    return ZeEXCEPT(Error, "Zutcp", "route selected a different interface");
  if (path.local.type() == ZiIPType::Null || path.local.wildcard()) {
    if (!source || source.wildcard()) {
      return ZeEXCEPT(Error, "Zutcp", "route has no usable source address");
    }
    path.local = source;
  }
  if (multicast) {
    multicastMAC(path.remote, path.remoteMAC);
    return path;
  }
  memset(request, 0, sizeof(request));
  header->nlmsg_len = NLMSG_LENGTH(sizeof(ndmsg));
  header->nlmsg_type = RTM_GETNEIGH;
  header->nlmsg_flags = NLM_F_REQUEST;
  header->nlmsg_seq = 2;
  auto neighbor = reinterpret_cast<ndmsg *>(NLMSG_DATA(header));
  neighbor->ndm_family = family;
  neighbor->ndm_ifindex = interface;
  routeAttr(header, NDA_DST, nextHop, bytes);
  result = queryRoute(fd, header, reply, sizeof(reply));
  if (result.is<ZeException>()) return ZuMv(result.p<ZeException>());
  answer = reinterpret_cast<nlmsghdr *>(reply);
  if (answer->nlmsg_type != RTM_NEWNEIGH || answer->nlmsg_len < NLMSG_LENGTH(sizeof(ndmsg))) {
    return ZeEXCEPT(Error, "Zutcp", "missing neighbor result");
  }
  neighbor = reinterpret_cast<ndmsg *>(NLMSG_DATA(answer));
  if (neighbor->ndm_family != family || neighbor->ndm_ifindex != int(interface) ||
      !(neighbor->ndm_state & (NUD_PERMANENT | NUD_NOARP))) {
    return ZeEXCEPT(Error, "Zutcp", "next hop has no static neighbor");
  }
  bool found = false;
  remaining = NLMSG_PAYLOAD(answer, sizeof(ndmsg));
  auto attr = reinterpret_cast<rtattr *>(
    reinterpret_cast<uint8_t *>(neighbor) + NLMSG_ALIGN(sizeof(ndmsg)));
  for (; RTA_OK(attr, remaining); attr = RTA_NEXT(attr, remaining))
    if (attr->rta_type == NDA_LLADDR && RTA_PAYLOAD(attr) == sizeof(path.remoteMAC)) {
      memcpy(path.remoteMAC, RTA_DATA(attr), sizeof(path.remoteMAC));
      found = true;
    }
  if (!found) return ZeEXCEPT(Error, "Zutcp", "static neighbor has no Ethernet address");
  return path;
}

ZuUnion<IPPath, ZeException> resolveIPPath(unsigned interface, IPPath path)
{
  if ((path.remote.type() != ZiIPType::V4 && path.remote.type() != ZiIPType::V6) ||
      path.remote.wildcard() ||
      (path.local.type() != ZiIPType::Null && path.local.type() != path.remote.type()))
    return ZeEXCEPT(Error, "Zutcp", "invalid route address family");
  auto mtu = interfaceMTU(interface);
  if (mtu.is<ZeException>()) return ZuMv(mtu.p<ZeException>());
  path.mtu = mtu.p<unsigned>();
  ifreq link{};
  if (!if_indextoname(interface, link.ifr_name))
    return osError("interface name query", errno);
  int query = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (query < 0) return osError("interface query socket", errno);
  auto hardware = ioctl(query, SIOCGIFHWADDR, &link);
  auto saved = errno;
  close(query);
  if (hardware < 0) return osError("interface MAC query", saved);
  if (link.ifr_hwaddr.sa_family != ARPHRD_ETHER)
    return ZeEXCEPT(Error, "Zutcp", "interface has no Ethernet address");
  memcpy(path.localMAC, link.ifr_hwaddr.sa_data, sizeof(path.localMAC));
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) return osError("route query socket", errno);
  timeval timeout{.tv_usec = 1000}; // 1 ms per netlink receive
  ZuUnion<IPPath, ZeException> result;
  if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)))
    result = osError("route query timeout", errno);
  else
    result = resolvePath(fd, interface, ZuMv(path));
  close(fd);
  return result;
}

static unsigned get16(const uint8_t *p) { return (unsigned(p[0])<<8) | p[1]; }
static void put16(uint8_t *p, unsigned n) { p[0] = n>>8; p[1] = n; }

// Internet checksum accumulation. Byte loads permit arbitrary Rx alignment.
static unsigned sum(const uint8_t *p, unsigned n, unsigned value = 0)
{
  while (n >= 2) { value += get16(p); p += 2; n -= 2; }
  if (n) value += unsigned(*p)<<8;
  return value;
}
static unsigned checksum(unsigned value)
{
  value = (value & 0xffff) + (value>>16);
  value = (value & 0xffff) + (value>>16);
  return value ^ 0xffff;
}

static uint32_t get32(const uint8_t *p) {
  return (uint32_t(get16(p))<<16) | get16(p + 2);
}
static void put32(uint8_t *p, uint32_t n) {
  put16(p, n>>16); put16(p + 2, n);
}

static unsigned transportSum(
  const ZiIP &local, const ZiIP &remote, unsigned length, unsigned protocol)
{
  unsigned value = protocol + length;
  if (local.type() == ZiIPType::V4) {
    value = sum(reinterpret_cast<const uint8_t *>(&local.inAddr()), 4, value);
    return sum(reinterpret_cast<const uint8_t *>(&remote.inAddr()), 4, value);
  }
  value = sum(reinterpret_cast<const uint8_t *>(&local.in6Addr()), 16, value);
  return sum(reinterpret_cast<const uint8_t *>(&remote.in6Addr()), 16, value);
}

unsigned writeTCP(
  uint8_t *frame, unsigned capacity, const IPPath &path, const TCPHeader &header,
  unsigned payload, unsigned ecn)
{
  unsigned head = tcpHead(path.local.type(), header);
  unsigned base = ipHead(path.local.type());
  if (!head || head < base || payload > 65535 - (head - base)) return 0;
  unsigned options = head - base - 20;
  unsigned length = payload + 20 + options;
  unsigned wire = writeIP(frame, capacity, path, IPPROTO_TCP, length, ecn);
  if (!wire) return 0;
  auto tcp = frame + ipHead(path.local.type());
  put16(tcp, header.srcPort);
  put16(tcp + 2, header.dstPort);
  put32(tcp + 4, header.seq);
  put32(tcp + 8, header.ack);
  tcp[12] = uint8_t(((20 + options)>>2)<<4);
  tcp[13] = header.flags;
  put16(tcp + 14, header.window);
  put16(tcp + 16, 0);
  put16(tcp + 18, header.urgent);
  if (header.options.encode(tcp + 20, options, header.flags & 0x02) != int(options)) return 0;
  return wire;
}

bool readTCP(const IPView &ip, TCPView &view)
{
  unsigned length = ip.payload.length();
  auto type = ip.local.type();
  if (ip.protocol != IPPROTO_TCP || length < 20 || length > 65535 ||
      (type != ZiIPType::V4 && type != ZiIPType::V6) || type != ip.remote.type())
    return false;
  auto tcp = ip.payload.data();
  unsigned head = (tcp[12]>>4)<<2;
  if (head < 20 || head > length) return false;
  TCPHeader header{
    uint16_t(get16(tcp)), uint16_t(get16(tcp + 2)), get32(tcp + 4), get32(tcp + 8),
    uint16_t(get16(tcp + 14)), uint16_t(get16(tcp + 18)), tcp[13]};
  if (header.options.decode({tcp + 20, head - 20}, header.flags & 0x02) < 0) return false;
  view.header = header;
  view.options = {tcp + 20, head - 20};
  view.payload = {tcp + head, length - head};
  return true;
}

unsigned writeIP(
  uint8_t *frame, unsigned capacity, const IPPath &path, unsigned protocol,
  unsigned payload, uint8_t tos, uint8_t hops, bool routerAlert)
{
  auto type = path.local.type();
  unsigned head = ipHead(type, routerAlert);
  unsigned ipSize = head - 14;
  if (!frame || !head || type != path.remote.type() || protocol > 255 ||
      payload > 65535 - (type == ZiIPType::V4 ? ipSize : ipSize - 40) ||
      path.mtu < ipSize || payload > path.mtu - ipSize) return 0;
  unsigned length = head + payload, wire = length < 60 ? 60 : length;
  if (wire > capacity) return 0;
  memcpy(frame, path.remoteMAC, 6);
  memcpy(frame + 6, path.localMAC, 6);
  auto ip = frame + 14;
  if (type == ZiIPType::V4) {
    put16(frame + 12, 0x0800);
    memset(ip, 0, ipSize);
    ip[0] = 0x40 | (ipSize >> 2);
    ip[1] = tos;
    put16(ip + 2, ipSize + payload);
    put16(ip + 6, 0x4000); // no fragmentation; producers obey the running MTU
    ip[8] = hops;
    ip[9] = protocol;
    memcpy(ip + 12, &path.local.inAddr(), 4);
    memcpy(ip + 16, &path.remote.inAddr(), 4);
    if (routerAlert) { ip[20] = 0x94; ip[21] = 4; }
    put16(ip + 10, checksum(sum(ip, ipSize)));
  } else {
    put16(frame + 12, 0x86dd);
    memset(ip, 0, ipSize);
    ip[0] = 0x60 | (tos>>4);
    ip[1] = tos<<4;
    put16(ip + 4, ipSize - 40 + payload);
    ip[6] = routerAlert ? unsigned(IPPROTO_HOPOPTS) : protocol;
    ip[7] = hops;
    memcpy(ip + 8, &path.local.in6Addr(), 16);
    memcpy(ip + 24, &path.remote.in6Addr(), 16);
    if (routerAlert) {
      const uint8_t alert[] = {uint8_t(protocol), 0, 5, 2, 0, 0, 1, 0};
      memcpy(ip + 40, alert, sizeof(alert));
    }
  }
  if (wire > length) memset(frame + length, 0, wire - length);
  return wire;
}

unsigned writeIP(
  uint8_t *frame, unsigned capacity, const IPPath &path, unsigned protocol,
  unsigned payload, unsigned ecn)
{
  return writeIP(frame, capacity, path, protocol, payload, uint8_t(ecn & 3), 64);
}

bool readIP(ZuBSpan frame, IPView &view)
{
  auto packet = frame.data();
  if (frame.length() < 14) return false;
  auto ip = packet + 14;
  unsigned length = frame.length() - 14, offset, protocol;
  uint8_t tos;
  ZiIP local, remote;
  switch (get16(packet + 12)) {
    case 0x0800: {
      if (length < 20 || (ip[0]>>4) != 4) return false;
      offset = (ip[0] & 15)<<2;
      unsigned total = get16(ip + 2);
      if (offset < 20 || offset > length || total > length || total < offset ||
          (get16(ip + 6) & 0x3fff) || checksum(sum(ip, offset))) return false;
      length = total;
      in_addr source, destination;
      memcpy(&source, ip + 12, 4);
      memcpy(&destination, ip + 16, 4);
      remote = source; local = destination;
      protocol = ip[9];
      tos = ip[1];
    } break;
    case 0x86dd: {
      if (length < 40 || (ip[0]>>4) != 6) return false;
      unsigned total = 40 + get16(ip + 4);
      if (total > length) return false;
      length = total;
      offset = 40;
      protocol = ip[6];
      while (protocol == IPPROTO_HOPOPTS || protocol == IPPROTO_DSTOPTS ||
          protocol == IPPROTO_ROUTING || protocol == IPPROTO_FRAGMENT) {
        if (offset + 8 > length) return false;
        auto ext = ip + offset;
        unsigned size;
        if (protocol == IPPROTO_FRAGMENT) {
          if (get16(ext + 2) & 0xfff9) return false; // only an atomic fragment
          size = 8;
        } else {
          if (protocol == IPPROTO_ROUTING && ext[3]) return false;
          size = (unsigned(ext[1]) + 1)<<3;
        }
        if (size > length - offset) return false;
        protocol = ext[0];
        offset += size;
      }
      in6_addr source, destination;
      memcpy(&source, ip + 8, 16);
      memcpy(&destination, ip + 24, 16);
      remote = source; local = destination;
      tos = (ip[0]<<4) | (ip[1]>>4);
    } break;
    default: return false;
  }
  view.local = local;
  view.remote = remote;
  view.payload = {ip + offset, length - offset};
  view.protocol = protocol;
  view.ecn = tos & 3;
  view.tos = tos;
  view.ipLength = length;
  return true;
}

unsigned writeUDP(
  uint8_t *frame, unsigned capacity, const IPPath &path, uint16_t srcPort, uint16_t dstPort,
  unsigned payload, uint8_t tos, uint8_t hops, bool offload)
{
  if (!dstPort || payload > 65535 - 8) return 0;
  unsigned length = payload + 8;
  auto wire = writeIP(frame, capacity, path, IPPROTO_UDP, length, tos, hops);
  if (!wire) return 0;
  auto udp = frame + ipHead(path.local.type());
  put16(udp, srcPort);
  put16(udp + 2, dstPort);
  put16(udp + 4, length);
  put16(udp + 6, checksum(transportSum(path.local, path.remote, length, IPPROTO_UDP)) ^ 0xffff);
  if (!offload) finishUDP(udp, length);
  return wire;
}

void finishUDP(uint8_t *udp, unsigned length)
{
  auto check = TCPChecksum::sum(udp, length) ^ 0xffff;
  put16(udp + 6, check ? check : 65535);
}

bool readUDP(const IPView &ip, UDPView &view, bool validate)
{
  auto family = ip.local.type();
  if (ip.protocol != IPPROTO_UDP || ip.payload.length() < 8 ||
      (family != ZiIPType::V4 && family != ZiIPType::V6) || family != ip.remote.type())
    return false;
  auto udp = ip.payload.data();
  unsigned length = get16(udp + 4);
  uint16_t dstPort = get16(udp + 2);
  if (length < 8 || length > ip.payload.length() || !dstPort) return false;
  if (validate) {
    if (!get16(udp + 6)) {
      if (family == ZiIPType::V6) return false;
    } else if (checksum(TCPChecksum::sum(udp, length) +
	transportSum(ip.local, ip.remote, length, IPPROTO_UDP))) return false;
  }
  view = {uint16_t(get16(udp)), dstPort, {udp + 8, length - 8}};
  return true;
}

} // namespace Zutcp

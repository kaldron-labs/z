//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZiIf.hh>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <net/if.h>
#endif

#ifdef __linux__
#include <ifaddrs.h>

#include <zof/ZuArray.hh>
#include <zof/ZuTokenizer.hh>
#include <zof/Zu_aton.hh>

#include <zof/ZiPlatform.hh>
#include <zof/ZiMultiplex.hh>
#endif

unsigned ZiIf::nameToIndex(const char *name)
{
  return name && *name ? if_nametoindex(name) : 0;
}

#ifdef __linux__
namespace ZiIf {

static ZiIP address(const sockaddr *sa)
{
  if (sa->sa_family == AF_INET)
    return ZiIP{reinterpret_cast<const sockaddr_in *>(sa)->sin_addr};
  return ZiIP{reinterpret_cast<const sockaddr_in6 *>(sa)->sin6_addr};
}

static bool networkIP(ZiIP &ip, ZuCSpan text)
{
  if (ZiIP::parse(ip, text)) return true;
  if (!text || text.length() > 15 || text[text.length() - 1] == '.') return false;
  // Expand abbreviated IPv4 networks and wildcard octets.
  ZuArray<char, 16> expanded;
  for (unsigned i = 0; i < 4; ++i) {
    if (i) expanded << '.';
    if (!text) {
      expanded << '0';
      continue;
    }
    auto part = ZuTokenizer::Delimited<'.'>::next(text);
    if (!part || part.length() > 3) return false;
    if (part == "x" || part == "X") expanded << '0';
    else expanded << part;
  }
  return !text && ZiIP::parse(ip, expanded.cspan());
}

static bool matches(const ZiIP &ip, const ifaddrs &iface, unsigned prefix)
{
  auto bytes = [](const ZiIP &addr) {
    return addr.v4() ? reinterpret_cast<const uint8_t *>(&addr.inAddr()) :
      addr.in6Addr().s6_addr;
  };
  if (!prefix && !iface.ifa_netmask) return false;
  auto local = address(iface.ifa_addr);
  auto mask = prefix ? ZiIP{} : address(iface.ifa_netmask);
  for (unsigned i = 0, n = ip.v4() ? 4 : 16; i < n; ++i) {
    if (mask.type() != ZiIPType::Null) {
      if ((bytes(local)[i] & bytes(mask)[i]) != bytes(ip)[i]) return false;
    } else {
      if (!prefix) break;
      unsigned bits = prefix < 8 ? prefix : 8;
      if ((bytes(local)[i] ^ bytes(ip)[i]) >> (8 - bits)) return false;
      prefix -= bits;
    }
  }
  return true;
}

static bool selectLocal(
  ZuCSpan text, ZiIPType::T type, ZiIP &local, unsigned &index)
{
  Zi::Name name{text};
  unsigned device = text ? nameToIndex(name) : 0;
  unsigned scope = 0, prefix = 0;
  ZiIP ip;
  if (text && !device) {
    bool bracketed = text.length() > 2 && text[0] == '[' && text[text.length() - 1] == ']';
    if (bracketed) text = ZuCSpan{text.data() + 1, text.length() - 2};
    auto length = text.length();
    auto host = ZuTokenizer::Delimited<'/'>::next(text);
    bool cidr = host.length() != length;
    length = host.length();
    auto literal = ZuTokenizer::Delimited<'%'>::next(host);
    bool scoped = literal.length() != length;
    if (!networkIP(ip, literal) &&
	(cidr || scoped || bracketed || !literal || ip.resolve(literal) != Zi::OK))
      return false;
    if (ip.multicast() || ((scoped || bracketed) && !ip.v6())) return false;
    if (type != ZiIPType::Null && type != ip.type()) return false;
    type = ip.type();
    if (cidr && (!text || text.length() > 3 ||
	Zu_atou(prefix, text.data(), text.length()) != text.length() ||
	!prefix || prefix > (ip.v4() ? 32U : 128U))) return false;
    if (scoped) {
      if (!host || host.length() >= IF_NAMESIZE) return false;
      if (Zu_atou(scope, host.data(), host.length()) != host.length()) {
	ZuArray<char, IF_NAMESIZE> zone{host};
	scope = nameToIndex(zone.terminate());
      }
      if (!scope) return false;
    }
  }

  ifaddrs *list;
  if (getifaddrs(&list)) return false;
  for (auto i = list; i; i = i->ifa_next) {
    auto addr = i->ifa_addr;
    if (!addr || (addr->sa_family != AF_INET && addr->sa_family != AF_INET6)) continue;
    auto candidate = address(addr);
    if (type != ZiIPType::Null && candidate.type() != type) continue;
    unsigned id = nameToIndex(i->ifa_name);
    if (!id || (scope && scope != id) || (device && device != id)) continue;
    bool exact = !prefix && ip == candidate;
    if (!exact) {
      if (!(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST) ||
	  (i->ifa_flags & IFF_LOOPBACK)) continue;
      if (name && !device && !matches(ip, *i, prefix)) continue;
      if (name && index && id != index) {
	index = 0;
	break;
      }
    }
    local = candidate;
    index = id;
    if (exact || device) break;
    if (!name && !(local.v6() && IN6_IS_ADDR_LINKLOCAL(&local.in6Addr()))) break;
  }
  freeifaddrs(list);
  return index != 0;
}

static bool groupIP(ZuCSpan text, ZiIP &group, bool dns = true)
{
  ZiIP ip;
  if (text.length() > 2 && text[0] == '[' && text[text.length() - 1] == ']') {
    if (!ZiIP::parse(ip, ZuCSpan{text.data() + 1, text.length() - 2})) return false;
  } else if (dns) {
    if (ip.resolve(text) != Zi::OK) return false;
  } else if (!ZiIP::parse(ip, text)) return false;
  if (!ip.multicast()) return false;
  group = ip;
  return true;
}

bool mreq(
  ZuCSpan network, ZiMReq &membership, ZiIP &local, ZiIP &destination,
  ZuCSpan default4, ZuCSpan default6)
{
  for (auto c : network)
    if (c == ',') return false;
  auto iface = ZuTokenizer::Delimited<';'>::next(network);
  auto rx = ZuTokenizer::Delimited<';'>::next(network);
  auto tx = ZuTokenizer::Delimited<';'>::next(network);
  if (network) return false;
  ZiIP group;
  if (iface && groupIP(iface, group, false)) {
    if (tx) return false;
    tx = rx;
    iface = {};
  } else if (rx && !groupIP(rx, group)) return false;

  unsigned index = 0;
  ZiIP source;
  if (!selectLocal(iface, group.type(), source, index)) return false;
  if (!group && (!ZiIP::parse(group, source.v4() ? default4 : default6) ||
      !group.multicast() || group.type() != source.type())) return false;
  ZiIP target = group;
  if (tx && (!groupIP(tx, target) || target.type() != group.type())) return false;
  membership = group.v4() ? ZiMReq{group, source} : ZiMReq{group, index};
  local = source;
  destination = target;
  return true;
}

} // ZiIf
#endif

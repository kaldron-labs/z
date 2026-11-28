//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Private frame layout and kernel-interface discovery.

#ifndef ZpktNif_HH
#define ZpktNif_HH

#ifndef ZpktLib_HH
#include <zlib/ZpktLib.hh>
#endif

#include <linux/if_ether.h>
#include <linux/rtnetlink.h>
#include <netinet/in.h>

#include <zlib/ZtArray.hh>
#include <zlib/Zpkt.hh>

namespace Zpkt {

// VLAN tags extend the Ethernet header outside the L3 MTU.
inline bool frameFitsMTU(const uint8_t *data, unsigned length, unsigned mtu)
{
  unsigned header = ETH_HLEN;
  if (length < header) return false;
  for (;;) {
    unsigned type = (unsigned(data[header - 2]) << 8) | data[header - 1];
    if (type != ETH_P_8021Q && type != ETH_P_8021AD) return length - header <= mtu;
    if (length - header < 4) return false;
    header += 4;
  }
}

struct UdpTx {
  unsigned	wire, ip, udp;
  bool		v6;

  // Ordinary unfragmented UDP with its complete payload in one frame.
  bool init(const uint8_t *data, unsigned length) {
    auto get16 = [](const uint8_t *p) { return (unsigned(p[0])<<8) | p[1]; };
    if (!data || length < ETH_HLEN) return false;
    ip = ETH_HLEN;
    auto type = get16(data + 12);
    for (unsigned i = 0; i < 2 && (type == ETH_P_8021Q || type == ETH_P_8021AD); ++i) {
      if (length - ip < 4) return false;
      type = get16(data + ip + 2);
      ip += 4;
    }
    auto p = data + ip;
    unsigned head, size;
    v6 = type == ETH_P_IPV6;
    if (v6) {
      if (length - ip < 40 || p[0]>>4 != 6 || p[6] != IPPROTO_UDP) return false;
      head = 40;
      size = head + get16(p + 4);
    } else {
      if (type != ETH_P_IP || length - ip < 20 || p[0]>>4 != 4 ||
	  p[9] != IPPROTO_UDP || (get16(p + 6) & 0x3fff)) return false;
      head = unsigned(p[0] & 15)<<2;
      if (head < 20) return false;
      size = get16(p + 2);
    }
    if (size > length - ip || size < head + 8 || get16(p + head + 4) != size - head)
      return false;
    udp = ip + head;
    wire = ip + size;
    return true;
  }
};

using NifReply = ZtArray<uint8_t, ZtArrayHeapID<"Zpkt.Nif.Reply">>;
// Last close of the returned socket retires the netdev ingress guard.
ZpktAPI int nifClaimIngress(unsigned ifindex); // owner fd or negative errno
ZpktAPI ZuUnion<int, ZeException> nifOpen();
ZpktAPI ZuUnion<NifInfo, ZeException> nifQuery(ZuCSpan name);
ZpktAPI ZuUnion<void, ZeException> nifTransact(
  nlmsghdr &request, NifReply *reply = nullptr,
  bool *rejected = nullptr, ZeError *native = nullptr, int fd = -1);

} // namespace Zpkt
#endif /* ZpktNif_HH */

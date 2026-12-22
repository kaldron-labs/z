//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Interface geometry and direct IP carriage over Ethernet.

#ifndef ZutcpIP_HH
#define ZutcpIP_HH

#ifndef ZutcpLib_HH
#include <zof/ZutcpLib.hh>
#endif

#ifndef ZutcpRouteReplySize
#define ZutcpRouteReplySize 4096
#endif

#include <stdint.h>

#include <zof/ZuSpan.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiIP.hh>

#include <zof/ZutcpOptions.hh>

namespace Zutcp {

// Linux owns interface configuration. Query before creating Zi adapters so
// their framing geometry is stable; validate again against the XDP instance.
ZutcpAPI ZuUnion<unsigned, ZeException> interfaceMTU(unsigned interface);

struct IPPath {
  ZiIP		local, remote;
  uint8_t	localMAC[6], remoteMAC[6];
  unsigned	mtu;
};

// Cold setup on the control caller: read the kernel's route constrained to this
// interface and its static next-hop neighbor. Preserve an explicit local IP;
// otherwise use the kernel-selected source. Publish only on success. No ARP/ND.
ZutcpAPI ZuUnion<IPPath, ZeException> resolveIPPath(unsigned interface, IPPath);

ZutcpAPI void multicastMAC(ZiIP, uint8_t (&)[6]);

struct IPView {
  ZiIP		local, remote;
  ZuBSpan	payload;
  unsigned	protocol, ecn;
  uint8_t	tos = 0;
  unsigned	ipLength = 0;
};

// The payload is already at frame + ipHead(type). Write only framing and
// Ethernet padding, without moving payload or allocating backing. Return the
// complete wire length, or zero without changing the frame on invalid geometry.
inline unsigned ipHead(ZiIPType::T type, bool routerAlert = false) {
  switch (type) {
    case ZiIPType::V4: return 14 + 20 + (routerAlert ? 4 : 0);
    case ZiIPType::V6: return 14 + 40 + (routerAlert ? 8 : 0);
    default: return 0;
  }
}
ZutcpAPI unsigned writeIP(
  uint8_t *frame, unsigned capacity, const IPPath &, unsigned protocol,
  unsigned payload, unsigned ecn = 0);
ZutcpAPI unsigned writeIP(
  uint8_t *frame, unsigned capacity, const IPPath &, unsigned protocol,
  unsigned payload, uint8_t tos, uint8_t hops, bool routerAlert = false);

// This layer validates IP framing only; payload integrity belongs to the transport.
// No UDP header, transport shim or payload checksum is added.
// Output borrows the input packet. IPv4 options and common IPv6 extension
// headers are traversed in place; fragmented datagrams need IP reassembly and
// are not admitted as complete transport packets.
ZutcpAPI bool readIP(ZuBSpan frame, IPView &);

struct UDPView {
  uint16_t	srcPort = 0, dstPort = 0;
  ZuBSpan	payload;
};

inline unsigned udpHead(ZiIPType::T type) {
  unsigned head = ipHead(type);
  return head ? head + 8 : 0;
}

// Like writeTCP, the payload is already positioned after the wire headers.
// Offload writes a pseudo-header seed instead of checksumming the payload.
ZutcpAPI unsigned writeUDP(
  uint8_t *frame, unsigned capacity, const IPPath &, uint16_t srcPort, uint16_t dstPort,
  unsigned payload, uint8_t tos = 0, uint8_t hops = 64, bool offload = false);
// Finalize a seeded UDP datagram for local delivery.
ZutcpAPI void finishUDP(uint8_t *udp, unsigned length);
ZutcpAPI bool readUDP(const IPView &, UDPView &, bool validate = true);

struct TCPHeader {
  uint16_t	srcPort = 0, dstPort = 0;
  uint32_t	seq = 0, ack = 0;
  uint16_t	window = 0, urgent = 0;
  uint8_t	flags = 0;
  TCPOptions	options = {};
};

struct TCPView {
  TCPHeader	header;
  ZuBSpan	options, payload;
};

inline unsigned tcpHead(ZiIPType::T type) {
  unsigned head = ipHead(type);
  return head ? head + 20 : 0;
}

inline unsigned tcpHead(ZiIPType::T type, const TCPHeader &header) {
  unsigned head = tcpHead(type);
  int options = header.options.encodedLength(header.flags & 0x02);
  return head && options >= 0 ? head + unsigned(options) : 0;
}

inline unsigned tcpPayload(unsigned mtu, ZiIPType::T type) {
  unsigned head = tcpHead(type);
  return head && mtu > head - 14 ? mtu - (head - 14) : 0;
}

// Construct TCP header/options over payload already at frame + tcpHead(type, header).
// Includes IP framing; MxPlugin::tcpChecksum finalizes the TCP checksum. No payload move
// or allocation; invalid geometry leaves the frame unchanged. Sequence,
// ACK, flags and window semantics belong to the connection, not this codec.
ZutcpAPI unsigned writeTCP(
  uint8_t *frame, unsigned capacity, const IPPath &, const TCPHeader &,
  unsigned payload, unsigned ecn = 0);

// Parse the original IP payload without software TCP checksum validation.
// The returned options/payload borrow that storage. Publish only on success.
ZutcpAPI bool readTCP(const IPView &, TCPView &);

} // namespace Zutcp

#endif /* ZutcpIP_HH */

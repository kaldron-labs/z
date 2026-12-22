//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM packet formats, RFC 3208.
//
// Copyright (c) 2006-2011 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#include <zof/ZuBox.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMIP.hh>
#include <zof/ZmqPGMChecksum.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>

namespace Zmq::PGMImpl {

PacketStatus::T PacketState::parse_raw(ZiSockAddr &dst)
{
  // minimum size should be IPv4 header plus PGM header, check IP version later
  const auto packet = wire();
  if (ZuUnlikely(packet.length() < sizeof(IPv4Header) + sizeof(Header))) {
    return PacketStatus::Bounds;
  }

  // IP packet header: IPv4
  //
  //  0                   1                   2                   3
  //  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |Version|  HL   |      ToS      |            Length             |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |           Fragment ID         |R|D|M|     Fragment Offset     |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |      TTL      |    Protocol   |           Checksum            |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |                       Source IP Address                       |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |                    Destination IP Address                     |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // | IP Options when present ...
  // +-+-+-+-+-+-+-+-+-+-+-+-+ ...
  // | Data ...
  // +-+-+- ...
  //
  // IPv6
  //
  //  0                   1                   2                   3
  //  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |Version| Traffic Class |             Flow Label                |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |           Payload Length      |   Next Header |   Hop Limit   |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |                                                               |
  // |                       Source IP Address                       |
  // |                                                               |
  // |                                                               |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |                                                               |
  // |                     Destination IP Address                    |
  // |                                                               |
  // |                                                               |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // | IP Options when present ...
  // +-+-+-+-+-+-+-+-+-+-+-+-+ ...
  // | Data ...
  // +-+-+- ...
  //

  // decode IP header
  const auto ip = reinterpret_cast<const IPv4Header *>(packet.data());
  switch (ip->version()) {
  case 4: {
    dst.init(ZiIP{ip->dst}, 0);
    break;
  }

  case 6: {
    enum { base = sizeof(IPv6Header) };
    if (packet.length() < base)
      return PacketStatus::Framing;
    const auto bytes = packet.data();
    const auto ip6 = reinterpret_cast<const IPv6Header *>(bytes);
    const unsigned total = base + ip6->payloadLength;
    if (total > packet.length() || total < base + sizeof(Header))
      return PacketStatus::Framing;
    unsigned offset = base;
    unsigned protocol = ip6->nextHeader;
    while (protocol != IPPROTO_PGM) {
      if (total - offset < 8)
	return PacketStatus::Framing;
      const auto ext = bytes + offset;
      unsigned size = 8;
      switch (protocol) {
      case IPPROTO_FRAGMENT:
	if (((unsigned(ext[2]) << 8) | ext[3]) & 0xfff9)
	  return PacketStatus::Framing;
	break;
      case IPPROTO_ROUTING:
	if (ext[3])
	  return PacketStatus::Framing;
	[[fallthrough]];
      case IPPROTO_HOPOPTS:
      case IPPROTO_DSTOPTS:
	size = (unsigned(ext[1]) + 1) * 8;
	break;
      default:
	return PacketStatus::Framing;
      }
      if (size > total - offset)
	return PacketStatus::Framing;
      protocol = ext[0];
      offset += size;
    }
    dst.init(ZiIP{ip6->dst}, 0);
    len = uint16_t(total);
    pull(uint16_t(offset));
    return parse_udp_encap();
  }

  default:
    return PacketStatus::AddressFamily;
  }

  const size_t ip_header_length = ip->headerLength();
  // IP header length in 32bit octets
  if (ZuUnlikely(ip_header_length < sizeof(IPv4Header))) {
    return PacketStatus::Bounds;
  }

  size_t packet_length = ip->length; // total packet length

  // ip_len can equal packet_length - ip_header_length in FreeBSD/NetBSD
  // Stevens/Fenner/Rudolph, Unix Network Programming Vol.1, p.739
  //
  // RFC3828 allows partial packets such that len < packet_length with UDP lite
  if (len == packet_length + ip_header_length) {
    packet_length += ip_header_length;
  }

  if (ZuUnlikely(
	packet.length() < packet_length || packet_length < ip_header_length + sizeof(Header))) {
    return PacketStatus::Bounds;
  }

// packets that fail checksum will generally not be passed upstream except with rfc3828
#ifdef ZmqPGM_CHECK_IN_CKSUM
  const uint16_t sum = in_cksum(data(), packet_length, 0);
  if (ZuUnlikely(0 != sum)) {
    return PacketStatus::Checksum;
  }
#endif

  // fragmentation offset, bit 0: 0, bit 1: do-not-fragment, bit 2: more-fragments
  const uint16_t offset = ip->fragment;

  if (ZuUnlikely((offset & 0x1fff) != 0)) {
    return PacketStatus::Framing;
  }

  // PGM payload, header looks as follows:
  //
  //  0                   1                   2                   3
  //  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |         Source Port           |       Destination Port        |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |      Type     |    Options    |           Checksum            |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // |                        Global Source ID                   ... |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // | ...    Global Source ID       |           TSDU Length         |
  // +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
  // | Type specific data ...
  // +-+-+-+-+-+-+-+-+-+- ...

  len = uint16_t(packet_length);
  pull(uint16_t(ip_header_length));
  return parse_udp_encap();
}

PacketStatus::T PacketState::parse_udp_encap()
{
  if (ZuUnlikely(wire().length() < sizeof(Header))) {
    return PacketStatus::Bounds;
  }

  // DATA payload is PGM packet, no headers
  pgmHeader = static_cast<struct Header *>(data());
  return parse();
}

// will modify packet contents to calculate and check PGM checksum
PacketStatus::T PacketState::parse()
{
  // pgm_checksum == 0 means no transmitted checksum
  if (pgmHeader->checksum) {
    const uint16_t sum = pgmHeader->checksum;
    pgmHeader->checksum = 0;
    const uint16_t reportedSum = csumFold(csumPartial(wire()));
    pgmHeader->checksum = sum;
    if (ZuUnlikely(reportedSum != sum)) {
      return PacketStatus::Checksum;
    }
  } else {
    if (PacketType::ODATA == pgmHeader->type || PacketType::RDATA == pgmHeader->type) {
      return PacketStatus::Framing;
    }
    ZiLOG(Debug, "Zmq.PGM", "No PGM checksum :O");
  }

  // copy packets source transport identifier
  tsi.gsi = pgmHeader->gsi;
  tsi.sport = pgmHeader->sport;
  return PacketStatus::Valid;
}

// 8.1.  Source Path Messages (SPM)
//
//  0                   1                   2                   3
//  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                     SPM's Sequence Number                     |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                 Trailing Edge Sequence Number                 |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                 Leading Edge Sequence Number                  |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |            NLA AFI            |          Reserved             |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                            Path NLA                     ...   |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-...-+-+
// | Option Extensions when present ...                            |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
//
// NLA = Network Layer Address
// NLA AFI = NLA Address Family Indicator: rfc 1700 (ADDRESS FAMILY NUMBERS)
// => Path NLA = IP address of last network element

bool PacketState::verify_spm() const
{
  const auto payload = wire();
  if (payload.length() < sizeof(Spm))
    return false;
  const auto spm = reinterpret_cast<const Spm *>(payload.data());
  switch (spm->spm_nla_afi) {
    // truncated packet
  case AFI_IP6:
    if (ZuUnlikely(len < sizeof(struct Spm6)))
      return false;
    break;
  case AFI_IP:
    if (ZuUnlikely(len < sizeof(struct Spm)))
      return false;
    break;

  default:
    return false;
  }

  return true;
}

// 14.7.1.  Poll Request
//
//  0                   1                   2                   3
//  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                    POLL's Sequence Number                     |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |         POLL's Round          |       POLL's Sub-type         |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |            NLA AFI            |          Reserved             |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                            Path NLA                     ...   |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-...-+-+
// |                  POLL's  Back-off Interval                    |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                        Random String                          |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                      Matching Bit-Mask                        |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// | Option Extensions when present ...                            |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
//
// Sent to ODATA multicast group with IP Router Alert option.

bool PacketState::verify_poll() const
{
  const auto payload = wire();
  if (payload.length() < sizeof(Poll))
    return false;
  const auto poll4 = reinterpret_cast<const Poll *>(payload.data());
  switch (poll4->poll_nla_afi) {
    // truncated packet
  case AFI_IP6:
    if (ZuUnlikely(len < sizeof(struct Poll6)))
      return false;
    break;
  case AFI_IP:
    if (ZuUnlikely(len < sizeof(struct Poll)))
      return false;
    break;

  default:
    return false;
  }

  return true;
}

// 14.7.2.  Poll Response
//
//  0                   1                   2                   3
//  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                    POLR's Sequence Number                     |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |         POLR's Round          |           reserved            |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// | Option Extensions when present ...                            |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+

bool PacketState::verify_polr() const
{
  // truncated packet
  if (ZuUnlikely(len < sizeof(struct Polr)))
    return false;
  return true;
}

// 8.2.  Data Packet
//
//  0                   1                   2                   3
//  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                  Data Packet Sequence Number                  |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                 Trailing Edge Sequence Number                 |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// | Option Extensions when present ...                            |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
// | Data ...
// +-+-+- ...

// no verification api

// 13.6.  SPM Request
//
//  0                   1                   2                   3
//  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// | Option Extensions when present ...
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ...

bool PacketState::verify_spmr() const { return true; }

// PGMCC: ACK
//
//  0                   1                   2                   3
//  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                            RX_MAX                             |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// |                    Received Packet Bitmap                     |
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
// | Option Extensions when present ...
// +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ...

bool PacketState::verify_ack() const { return wire().length() >= sizeof(Ack); }

ZtEnumImplNS(PacketType);
ZtEnumImplNS(Option);
ZtEnumImplNS(PacketFlags);

ZtEnumImplNS(PacketStatus);

} // namespace Zmq::PGMImpl

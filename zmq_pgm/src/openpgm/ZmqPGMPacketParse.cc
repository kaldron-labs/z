/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM packet formats, RFC 3208.
 *
 * Copyright (c) 2006-2011 Miru Limited.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifdef ZmqPGM_HAVE_CONFIG
#	include <ZmqPGMConfig.hh>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define PACKET_DEBUG



/* locals */


/* Parse a raw-IP packet for IP and PGM header and any payload.
 */

#define ZmqPGM_MIN_SIZE	( \
				sizeof(struct Ip) + 	/* IPv4 header */ \
				sizeof(struct Header) 	/* PGM header */ \
			)

PacketStatus::T
PacketBuf::parse_raw(sockaddr *dst)
{
/* pre-conditions */
	ZmAssert(NULL != dst);


/* minimum size should be IPv4 header plus PGM header, check IP version later */
	const auto packet = wire();
	if (ZuUnlikely(packet.length() < ZmqPGM_MIN_SIZE))
	{
		return PacketStatus::Bounds;
	}

/* IP packet header: IPv4
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |Version|  HL   |      ToS      |            Length             |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |           Fragment ID         |R|D|M|     Fragment Offset     |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |      TTL      |    Protocol   |           Checksum            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                       Source IP Address                       |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                    Destination IP Address                     |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | IP Options when present ...
 * +-+-+-+-+-+-+-+-+-+-+-+-+ ...
 * | Data ...
 * +-+-+- ...
 *
 * IPv6
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |Version| Traffic Class |             Flow Label                |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |           Payload Length      |   Next Header |   Hop Limit   |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                                                               |
 * |                       Source IP Address                       |
 * |                                                               |
 * |                                                               |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                                                               |
 * |                     Destination IP Address                    |
 * |                                                               |
 * |                                                               |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | IP Options when present ...
 * +-+-+-+-+-+-+-+-+-+-+-+-+ ...
 * | Data ...
 * +-+-+- ...
 *
 */

/* decode IP header */
	const auto ip = reinterpret_cast<const Ip*>(packet.data());
	switch (ip->ip_v) {
	case 4: {
		struct sockaddr_in* sin = (struct sockaddr_in*)dst;
		sin->sin_family		= AF_INET;
		sin->sin_addr.s_addr	= ip->ip_dst.s_addr;
		break;
	}

	case 6: {
		constexpr unsigned base = sizeof(Ip6Hdr);
		if (packet.length() < base) return PacketStatus::Framing;
		const auto bytes = packet.data();
		const unsigned total = base + (unsigned(bytes[4]) << 8) + bytes[5];
		if (total > packet.length() || total < base + sizeof(
		  Header)) return PacketStatus::Framing;
		unsigned offset = base;
		unsigned protocol = bytes[6];
		while (protocol != IPPROTO_PGM) {
			if (total - offset < 8) return PacketStatus::Framing;
			const auto ext = bytes + offset;
			unsigned size = 8;
			switch (protocol) {
			case IPPROTO_FRAGMENT:
				if (((unsigned(ext[2]) << 8) | ext[3]) & 0xfff9) return
				  PacketStatus::Framing;
				break;
			case IPPROTO_ROUTING:
				if (ext[3]) return PacketStatus::Framing;
				[[fallthrough]];
			case IPPROTO_HOPOPTS:
			case IPPROTO_DSTOPTS:
				size = (unsigned(ext[1]) + 1) * 8;
				break;
			default:
				return PacketStatus::Framing;
			}
			if (size > total - offset) return PacketStatus::Framing;
			protocol = ext[0];
			offset += size;
		}
		len = uint16_t(total);
		tail = static_cast<uint8_t*>(data) + len;
		pull(uint16_t(offset));
		return parse_udp_encap();
	}

	default:
		return PacketStatus::AddressFamily;
	}

	const size_t ip_header_length = ip->ip_hl * 4;
	  /* IP header length in 32bit octets */
	if (ZuUnlikely(ip_header_length < sizeof(struct Ip))) {
		return PacketStatus::Bounds;
	}

#ifndef HAVE_HOST_ORDER_IP_LEN
	size_t packet_length = ZuBE<uint16_t> (ip->ip_len);	/* total packet length */
#else
	size_t packet_length = ip->ip_len;		/* total packet length */
#endif


/* ip_len can equal packet_length - ip_header_length in FreeBSD/NetBSD
 * Stevens/Fenner/Rudolph, Unix Network Programming Vol.1, p.739
 *
 * RFC3828 allows partial packets such that len < packet_length with UDP lite
 */
	if (len == packet_length + ip_header_length) {
		packet_length += ip_header_length;
	}

	if (ZuUnlikely(packet.length() < packet_length ||
	    packet_length < ip_header_length + sizeof(Header))) {
		return PacketStatus::Bounds;
	}

/* packets that fail checksum will generally not be passed upstream except with rfc3828
 */
#ifdef ZmqPGM_CHECK_IN_CKSUM
	const uint16_t sum = in_cksum (data, packet_length, 0);
	if (ZuUnlikely(0 != sum)) {
		return PacketStatus::Checksum;
	}
#endif

/* fragmentation offset, bit 0: 0, bit 1: do-not-fragment, bit 2: more-fragments */
#ifndef HAVE_HOST_ORDER_IP_OFF
	const uint16_t offset = ZuBE<uint16_t> (ip->ip_off);
#else
	const uint16_t offset = ip->ip_off;
#endif
	if (ZuUnlikely((offset & 0x1fff) != 0)) {
		return PacketStatus::Framing;
	}

/* PGM payload, header looks as follows:
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |         Source Port           |       Destination Port        |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |      Type     |    Options    |           Checksum            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                        Global Source ID                   ... |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | ...    Global Source ID       |           TSDU Length         |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Type specific data ...
 * +-+-+-+-+-+-+-+-+-+- ...
 */

	len = uint16_t(packet_length);
	tail = static_cast<uint8_t*>(data) + len;
	pull(uint16_t(ip_header_length));
	return parse_udp_encap();
}

PacketStatus::T
PacketBuf::parse_udp_encap()
{

	if (ZuUnlikely(wire().length() < sizeof(Header))) {
		return PacketStatus::Bounds;
	}

/* DATA payload is PGM packet, no headers */
	pgmHeader = static_cast<struct Header*>(data);
	return parse();
}

/* will modify packet contents to calculate and check PGM checksum
 */
PacketStatus::T
PacketBuf::parse()
{
/* pre-conditions */

/* pgm_checksum == 0 means no transmitted checksum */
	if (pgmHeader->checksum)
	{
		const uint16_t sum = pgmHeader->checksum;
		pgmHeader->checksum = 0;
		const uint16_t reportedSum = csumFold (csumPartial(wire().data(), len, 0));
		pgmHeader->checksum = sum;
		if (ZuUnlikely(reportedSum != sum)) {
			return PacketStatus::Checksum;
		}
	} else {
		if (PacketType::ODATA == pgmHeader->type ||
		    PacketType::RDATA == pgmHeader->type)
		{
			return PacketStatus::Framing;
		}
		ZmqPGM_LOG_DEBUG ("No PGM checksum :O");
	}

/* copy packets source transport identifier */
	memcpy (&tsi.gsi, pgmHeader->gsi, sizeof(GSI));
	tsi.sport = pgmHeader->sport;
	return PacketStatus::Valid;
}

/* 8.1.  Source Path Messages (SPM)
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                     SPM's Sequence Number                     |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                 Trailing Edge Sequence Number                 |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                 Leading Edge Sequence Number                  |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |            NLA AFI            |          Reserved             |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                            Path NLA                     ...   |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-...-+-+
 * | Option Extensions when present ...                            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
 *
 * NLA = Network Layer Address
 * NLA AFI = NLA Address Family Indicator: rfc 1700 (ADDRESS FAMILY NUMBERS)
 * => Path NLA = IP address of last network element
 */

#define ZmqPGM_MIN_SPM_SIZE	( sizeof(struct Spm) )

bool
PacketBuf::verify_spm() const
{
/* pre-conditions */

	const auto payload = wire();
	if (payload.length() < sizeof(Spm)) return false;
	const auto spm = reinterpret_cast<const Spm*>(payload.data());
	switch (spm->spm_nla_afi) {
/* truncated packet */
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

/* 14.7.1.  Poll Request
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                    POLL's Sequence Number                     |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |         POLL's Round          |       POLL's Sub-type         |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |            NLA AFI            |          Reserved             |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                            Path NLA                     ...   |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-...-+-+
 * |                  POLL's  Back-off Interval                    |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                        Random String                          |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                      Matching Bit-Mask                        |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Option Extensions when present ...                            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
 *
 * Sent to ODATA multicast group with IP Router Alert option.
 */

#define ZmqPGM_MIN_POLL_SIZE	( sizeof(struct Poll) )

bool
PacketBuf::verify_poll() const
{
/* pre-conditions */

	const auto payload = wire();
	if (payload.length() < sizeof(Poll)) return false;
	const auto poll4 = reinterpret_cast<const Poll*>(payload.data());
	switch (poll4->poll_nla_afi) {
/* truncated packet */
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

/* 14.7.2.  Poll Response
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                    POLR's Sequence Number                     |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |         POLR's Round          |           reserved            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Option Extensions when present ...                            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
 */

bool
PacketBuf::verify_polr() const
{
/* pre-conditions */

/* truncated packet */
	if (ZuUnlikely(len < sizeof(struct Polr)))
		return false;
	return true;
}

/* 8.2.  Data Packet
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                  Data Packet Sequence Number                  |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                 Trailing Edge Sequence Number                 |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Option Extensions when present ...                            |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ... -+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Data ...
 * +-+-+- ...
 */

/* no verification api */

/* 8.3.  NAK
 *
 * Technically the AFI of the source and multicast group can be different
 * but that would be very wibbly wobbly.  One example is using a local DLR
 * with a IPv4 address to reduce NAK cost for recovery on wide IPv6
 * distribution.
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                   Requested Sequence Number                   |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |            NLA AFI            |          Reserved             |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                           Source NLA                    ...   |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-...-+-+
 * |            NLA AFI            |          Reserved             |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                      Multicast Group NLA                ...   |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-...-+-+
 * | Option Extensions when present ...
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ...
 */

#define ZmqPGM_MIN_NAK_SIZE	( sizeof(struct Nak) )

bool
PacketBuf::verify_nak() const
{
/* pre-conditions */

	ZmqPGM_LOG_DEBUG ("pgm_verify_nak (this:%p)", (const void*)this);

/* truncated packet */
	if (ZuUnlikely(len < ZmqPGM_MIN_NAK_SIZE))
		return false;

	const auto payload = wire();
	const auto nak = reinterpret_cast<const Nak*>(payload.data());
	const uint16_t nak_src_nla_afi = nak->nak_src_nla_afi;
	uint16_t nak_grp_nla_afi = 0;

/* check source NLA: unicast address of the ODATA sender */
	switch (nak_src_nla_afi) {
	case AFI_IP:
		nak_grp_nla_afi = nak->nak_grp_nla_afi;
		break;

	case AFI_IP6:
		if (payload.length() < offsetof(Nak6, nak6_grp_nla) + sizeof(in_addr))
			return false;
		nak_grp_nla_afi = ((const struct Nak6*)nak)->nak6_grp_nla_afi;
		break;

	default:
		return false;
	}

/* check multicast group NLA */
	switch (nak_grp_nla_afi) {
	case AFI_IP6:
		switch (nak_src_nla_afi) {
/* IPv4 + IPv6 NLA */
		case AFI_IP:
			if (ZuUnlikely(len < ( sizeof(struct Nak) + sizeof(struct in6_addr) -
			  sizeof(struct in_addr) )))
				return false;
			break;

/* IPv6 + IPv6 NLA */
		case AFI_IP6:
			if (ZuUnlikely(len < sizeof(struct Nak6)))
				return false;
			break;
		}

	case AFI_IP:
		break;

	default:
		return false;
	}

	return true;
}

bool
PacketBuf::nakList(unsigned offset, SeqSpan& sequences) const
{
	return scanOptions(offset, [&sequences](unsigned type, ZuBSpan body) {
		if (type != Option::NAKList || sequences) return true;
		if (body.length() <= sizeof(uint8_t)) return false;
		body.offset(sizeof(uint8_t));
		if (body.length() % sizeof(uint32_t) || body.length() / sizeof(uint32_t) > 62)
			return false;
		sequences = SeqSpan(reinterpret_cast<const ZuBigEndian<uint32_t>*>(body.data()),
			body.length() / sizeof(uint32_t));
		return true;
	});
}

/* 8.3.  N-NAK
 */

bool
PacketBuf::verify_nnak() const
{
/* pre-conditions */

	return verify_nak();
}

/* 8.3.  NCF
 */

bool
PacketBuf::verify_ncf() const
{
/* pre-conditions */

	return verify_nak();
}

/* 13.6.  SPM Request
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Option Extensions when present ...
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ...
 */

bool
PacketBuf::verify_spmr() const
{
	return true;
}

/* PGMCC: ACK
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                            RX_MAX                             |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * |                    Received Packet Bitmap                     |
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Option Extensions when present ...
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ...
 */

#define ZmqPGM_MIN_ACK_SIZE	( sizeof(struct Ack) )

bool
PacketBuf::verify_ack() const
{
	return wire().length() >= sizeof(Ack);
}

/* eof */

ZtEnumImplNS(PacketType);
ZtEnumImplNS(Option);
ZtEnumImplNS(PacketFlags);

ZtEnumImplNS(PacketStatus);

} // namespace Zmq::PGMImpl

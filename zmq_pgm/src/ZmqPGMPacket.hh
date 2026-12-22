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

#ifndef ZmqPGMPacket_HH
#define ZmqPGMPacket_HH

#ifndef _WIN32
#include <sys/socket.h>
#include <netinet/in.h>
#ifdef _AIX
#define _IP_FIRSTFOUR_ONLY
#endif
#include <netinet/ip.h>
#ifdef _AIX
#undef _IP_FIRSTFOUR_ONLY
#endif
#endif

#include <zof/ZuAssert.hh>
#include <zof/ZuByteSwap.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZiIP.hh>

#include <zof/ZmqPGMGSI.hh>
#include <zof/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

// protocol number assigned by IANA
#ifndef IPPROTO_PGM
#define IPPROTO_PGM 113
#endif

// read from /etc/protocols if available

// address family indicator, rfc 1700 (ADDRESS FAMILY NUMBERS)
#ifndef AFI_IP
#define AFI_IP 1  // IP (IP version 4)
#define AFI_IP6 2 // IP6 (IP version 6)
#endif

inline constexpr unsigned MaxAPDU = UINT16_MAX;
inline constexpr unsigned MaxFragments = 16;

ZtEnumNS(, PacketType, uint8_t, SPM, POLL, POLR, Reserved3, ODATA, RDATA, Reserved6, Reserved7,
	 NAK, NNAK, NCF, Reserved11, SPMR, ACK);
namespace PacketType { enum { MAX = 0xff }; }

ZtEnumNS(, Option, uint8_t, Length, Fragment, NAKList, Join, NAKBoIvl, NAKBoRng, Reserved6,
	 Redirect, ParityPrm, ParityGrp, CurrTgsize, NbrUnreach, PathNLA, SYN, FIN, RST, CR,
	 CRQST, PGMCCData, PGMCCFeedback);
namespace Option { enum { Invalid = 0x7f }; }

ZtFlagsNS(, PacketFlags, uint8_t, Present, Network, Reserved2, Reserved3, Reserved4, Reserved5,
	  VariableLength, Parity);

ZuAssert(PacketType::ODATA == 0x04 && PacketType::RDATA == 0x05);
ZuAssert(Option::Fragment == 0x01 && Option::NAKList == 0x02);
ZuAssert(PacketFlags::Present() == 0x01 && PacketFlags::Parity() == 0x80);

// byte alignment for packet memory maps
// pack broken on GCC pre-3.5: http://gcc.gnu.org/bugzilla/show_bug.cgi?id=7054
#if (defined(__GNUC__) && (__GNUC__ >= 4)) && !defined(__sun) && !defined(__CYGWIN__)
#pragma pack(push)
#endif
#pragma pack(1)

// 8. PGM header
struct Header {
  ZuBigEndian<uint16_t>	sport;
  // source port: tsi::sport or UDP port depending on direction
  ZuBigEndian<uint16_t>	dport;	    // destination port
  uint8_t		type;	    // version / packet type
  uint8_t		options;    // options
  uint16_t		checksum;   // wire bytes from the checksum routine
  GSI			gsi;	    // global source id
  ZuBigEndian<uint16_t>	tsduLength; // tsdu length
				    // tpdu length = th length (header + options) + tsdu length
};

// 8.1.  Source Path Messages (SPM)
struct Spm {
  ZuBigEndian<uint32_t>	spm_sqn;      // spm sequence number
  ZuBigEndian<uint32_t>	spm_trail;    // trailing edge sequence number
  ZuBigEndian<uint32_t>	spm_lead;     // leading edge sequence number
  ZuBigEndian<uint16_t>	spm_nla_afi;  // nla afi
  ZuBigEndian<uint16_t>	spm_reserved; // reserved
  struct in_addr	spm_nla;      // path nla
				      // ... option extensions
};

struct Spm6 {
  ZuBigEndian<uint32_t>	spm6_sqn;      // spm sequence number
  ZuBigEndian<uint32_t>	spm6_trail;    // trailing edge sequence number
  ZuBigEndian<uint32_t>	spm6_lead;     // leading edge sequence number
  ZuBigEndian<uint16_t>	spm6_nla_afi;  // nla afi
  ZuBigEndian<uint16_t>	spm6_reserved; // reserved
  struct in6_addr	spm6_nla;      // path nla
				       // ... option extensions
};

// 8.2.  Data Packet
struct Data {
  ZuBigEndian<uint32_t>	data_sqn;   // data packet sequence number
  ZuBigEndian<uint32_t>	data_trail; // trailing edge sequence number
				    // ... option extensions
				    // ... data
};

// 9.  Option header (max 16 per packet)
struct OptHeader {
  uint8_t	opt_type; // option type
#define ZmqPGM_OPT_MASK 0x7f
#define ZmqPGM_OPT_END 0x80 // end of options flag
  uint8_t	opt_length;	    // option length
  uint8_t	opt_reserved;
#define ZmqPGM_OP_ENCODED 0x8 // F-bit
#define ZmqPGM_OPX_MASK 0x3
#define ZmqPGM_OPX_IGNORE 0x0 // extensibility bits
#define ZmqPGM_OPX_INVALIDATE 0x1
#define ZmqPGM_OPX_DISCARD 0x2
#define ZmqPGM_OP_ENCODED_NULL 0x80 // U-bit
};

// 9.1.  Option extension length - OPT_LENGTH
struct OptLength {
  uint8_t		opt_type;
  // include header as total length overwrites reserved/OPX bits
  uint8_t		opt_length;
  ZuBigEndian<uint16_t>	opt_total_length; // total length of all options
};

// 9.2.  Option fragment - OPT_FRAGMENT
struct OptFragment {
  uint8_t		opt_reserved; // reserved
  ZuBigEndian<uint32_t>	opt_sqn;      // first sequence number
  ZuBigEndian<uint32_t>	opt_frag_off; // offset
  ZuBigEndian<uint32_t>	opt_frag_len; // length
};

// 9.7.4.  Option End Session - OPT_FIN
struct OptFin {
  uint8_t opt_reserved; // reserved
};

// 11.8.1.  Option Parity - OPT_PARITY_PRM
struct OptParityPrm {
  uint8_t		opt_reserved; // reserved
#define ZmqPGM_PARITY_PRM_MASK 0x3
#define ZmqPGM_PARITY_PRM_PRO 0x1	// source provides pro-active parity packets
#define ZmqPGM_PARITY_PRM_OND 0x2	// on-demand parity packets
  ZuBigEndian<uint32_t>	parity_prm_tgs; // transmission group size
};

// 12.7.2.  Option Congestion Report Request - OPT_CRQST
struct OptCrqst {
  uint8_t opt_reserved;		 // reserved
#define ZmqPGM_OPT_CRQST_NEL 0x0 // request OPT_CR_NE_WL report
#define ZmqPGM_OPT_CRQST_NEP 0x1 // request OPT_CR_NE_WP report
#define ZmqPGM_OPT_CRQST_RXP 0x2 // request OPT_CR_RX_WP report
};

// PGMCC.  ACK Packet
struct Ack {
  ZuBigEndian<uint32_t>	ack_rx_max; // RX_MAX
  ZuBigEndian<uint32_t>	ack_bitmap; // received packets
				    // ... option extensions
};

// PGMCC  Options
struct OptPgmccData {
  uint8_t		opt_reserved;  // reserved
  ZuBigEndian<uint32_t>	opt_tstamp;    // timestamp
  ZuBigEndian<uint16_t>	opt_nla_afi;   // nla afi
  ZuBigEndian<uint16_t>	opt_reserved2; // reserved
  struct in_addr	opt_nla;       // ACKER nla
};

struct Opt6PgmccData {
  uint8_t		opt6_reserved;	// reserved
  ZuBigEndian<uint32_t>	opt6_tstamp;	// timestamp
  ZuBigEndian<uint16_t>	opt6_nla_afi;	// nla afi
  ZuBigEndian<uint16_t>	opt6_reserved2; // reserved
  struct in6_addr	opt6_nla;	// ACKER nla
};

struct OptPgmccFeedback {
  uint8_t		opt_reserved;  // reserved
  ZuBigEndian<uint32_t>	opt_tstamp;    // timestamp
  ZuBigEndian<uint16_t>	opt_nla_afi;   // nla afi
  ZuBigEndian<uint16_t>	opt_loss_rate; // loss rate
  struct in_addr	opt_nla;       // ACKER nla
};

struct Opt6PgmccFeedback {
  uint8_t		opt6_reserved;	// reserved
  ZuBigEndian<uint32_t>	opt6_tstamp;	// timestamp
  ZuBigEndian<uint16_t>	opt6_nla_afi;	// nla afi
  ZuBigEndian<uint16_t>	opt6_loss_rate; // loss rate
  struct in6_addr	opt6_nla;	// ACKER nla
};

// Poll Mechanism

// 14.7.1.  Poll Request
struct Poll {
  ZuBigEndian<uint32_t>	poll_sqn;      // poll sequence number
  ZuBigEndian<uint16_t>	poll_round;    // poll round
  ZuBigEndian<uint16_t>	poll_s_type;   // poll sub-type
#define ZmqPGM_POLL_GENERAL 0x0	       // general poll
#define ZmqPGM_POLL_DLR 0x1	       // DLR poll
  ZuBigEndian<uint16_t>	poll_nla_afi;  // nla afi
  ZuBigEndian<uint16_t>	poll_reserved; // reserved
  struct in_addr	poll_nla;      // path nla
  ZuBigEndian<uint32_t>	poll_bo_ivl;   // poll back-off interval
  char			poll_rand[4];  // random string
  ZuBigEndian<uint32_t>	poll_mask;     // matching bit-mask
				       // ... option extensions
};

struct Poll6 {
  ZuBigEndian<uint32_t>	poll6_sqn;	// poll sequence number
  ZuBigEndian<uint16_t>	poll6_round;	// poll round
  ZuBigEndian<uint16_t>	poll6_s_type;	// poll sub-type
  ZuBigEndian<uint16_t>	poll6_nla_afi;	// nla afi
  ZuBigEndian<uint16_t>	poll6_reserved; // reserved
  struct in6_addr	poll6_nla;	// path nla
  ZuBigEndian<uint32_t>	poll6_bo_ivl;	// poll back-off interval
  char			poll6_rand[4];	// random string
  ZuBigEndian<uint32_t>	poll6_mask;	// matching bit-mask
					// ... option extensions
};

// 14.7.2.  Poll Response
struct Polr {
  ZuBigEndian<uint32_t>	polr_sqn;      // polr sequence number
  ZuBigEndian<uint16_t>	polr_round;    // polr round
  ZuBigEndian<uint16_t>	polr_reserved; // reserved
				       // ... option extensions
};

#if ((defined(__GNUC__) && (__GNUC__ >= 4)) && !defined(__sun) && !defined(__CYGWIN__)) || \
  defined(__xlc__) || defined(__xlC__)
#pragma pack(pop)
#else
#pragma pack()
#endif

constexpr bool isPeer(uint8_t type) { return type == PacketType::SPMR; }

constexpr bool isUpstream(uint8_t type)
{
  return type == PacketType::NAK || type == PacketType::NNAK || isPeer(type) ||
    type == PacketType::POLR || type == PacketType::ACK;
}

constexpr bool isDownstream(uint8_t type)
{
  return type == PacketType::SPM || type == PacketType::ODATA || type == PacketType::RDATA ||
    type == PacketType::POLL || type == PacketType::NCF;
}

// A PGM network layer address starts with the AFI and two reserved bytes.
// The address can be unaligned in a packed packet.
inline ZiIP readNla(const ZuBigEndian<uint16_t> *afi)
{
  auto data = reinterpret_cast<const uint8_t *>(afi) + 4;
  if (*afi == AFI_IP) {
    in_addr ip;
    memcpy(&ip, data, sizeof(ip));
    return ZiIP{ip};
  }
  if (*afi == AFI_IP6) {
    in6_addr ip;
    memcpy(&ip, data, sizeof(ip));
    return ZiIP{ip};
  }
  return {};
}

inline void writeNla(const ZiIP &ip, ZuBigEndian<uint16_t> *afi)
{
  auto data = reinterpret_cast<uint8_t *>(afi);
  *afi = ip.v6() ? AFI_IP6 : AFI_IP;
  data[2] = data[3] = 0;
  if (ip.v6())
    memcpy(data + 4, &ip.in6Addr(), sizeof(in6_addr));
  else
    memcpy(data + 4, &ip.inAddr(), sizeof(in_addr));
}

ZuAssert(sizeof(struct Header) == 16);
ZuAssert(sizeof(struct Data) == 8);
ZuAssert(
  sizeof(struct OptLength) + sizeof(struct OptHeader) + sizeof(struct OptFragment) == 20);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMPacket_HH */

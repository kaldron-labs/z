/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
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

#ifndef ZmqPGMPacket_HH
#define ZmqPGMPacket_HH

#ifndef _WIN32
#	include <sys/socket.h>
#	include <netinet/in.h>
#ifdef _AIX
#define	_IP_FIRSTFOUR_ONLY
#endif
#	include <netinet/ip.h>
#ifdef _AIX
#undef	_IP_FIRSTFOUR_ONLY
#endif
#endif
#include <zof/ZuByteSwap.hh>
#include <zof/ZtEnum.hh>

#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

/* protocol number assigned by IANA */
#ifndef IPPROTO_PGM
#	define IPPROTO_PGM 		    	113
#endif

/* read from /etc/protocols if available */


/* address family indicator, rfc 1700 (ADDRESS FAMILY NUMBERS) */
#ifndef AFI_IP
#	define AFI_IP	    1	    /* IP (IP version 4) */
#	define AFI_IP6	    2	    /* IP6 (IP version 6) */
#endif

/* UDP ports for UDP encapsulation, as per IBM WebSphere MQ */
#define DEFAULT_UDP_ENCAP_UCAST_PORT	3055
#define DEFAULT_UDP_ENCAP_MCAST_PORT	3056

/* PGM default ports */
#define DEFAULT_DATA_SOURCE_PORT	0	/* random */

/* DoS limitation to protocol (MS08-036, KB950762) */
#ifndef ZmqPGM_MAX_APDU
#	define ZmqPGM_MAX_APDU			UINT16_MAX
#endif

/* Cisco default: 24 (max 8200), Juniper & H3C default: 16, SmartPGM: 64 */
#ifndef ZmqPGM_MAX_FRAGMENTS
#	define ZmqPGM_MAX_FRAGMENTS		16
#endif


ZtEnumNS(, PacketType, uint8_t,
	SPM, POLL, POLR, Reserved3, ODATA, RDATA,
	Reserved6, Reserved7, NAK, NNAK, NCF, Reserved11,
	SPMR, ACK);
namespace PacketType { enum { MAX = 0xff }; }

ZtEnumNS(, Option, uint8_t,
	Length, Fragment, NAKList, Join, NAKBoIvl, NAKBoRng,
	Reserved6, Redirect, ParityPrm, ParityGrp, CurrTgsize, NbrUnreach,
	PathNLA, SYN, FIN, RST, CR, CRQST,
	PGMCCData, PGMCCFeedback);
namespace Option { enum { Invalid = 0x7f }; }

ZtFlagsNS(, PacketFlags, uint8_t, Present, Network, Reserved2, Reserved3, Reserved4,
	Reserved5, VariableLength, Parity);

static_assert(PacketType::ODATA == 0x04 && PacketType::RDATA == 0x05);
static_assert(Option::Fragment == 0x01 && Option::NAKList == 0x02);
static_assert(PacketFlags::Present() == 0x01 && PacketFlags::Parity() == 0x80);

/* byte alignment for packet memory maps
 * pack broken on GCC pre-3.5: http://gcc.gnu.org/bugzilla/show_bug.cgi?id=7054
 */
#if (defined( __GNUC__ ) && ( __GNUC__ >= 4 )) && !defined( __sun ) && !defined( __CYGWIN__ )
#	pragma pack(push)
#endif
#pragma pack(1)

/* 8. PGM header */
struct Header {
	ZuBigEndian<uint16_t>	sport;
	  /* source port: tsi::sport or UDP port depending on direction */
	ZuBigEndian<uint16_t>	dport;		/* destination port */
	uint8_t			type;		/* version / packet type */
	uint8_t			options;		/* options */
	uint16_t		checksum;		/* wire bytes from the checksum routine */
	uint8_t			gsi[6];		/* global source id */
	ZuBigEndian<uint16_t>	tsduLength;	/* tsdu length */
				/* tpdu length = th length (header + options) + tsdu length */
};

/* 8.1.  Source Path Messages (SPM) */
struct Spm {
	ZuBigEndian<uint32_t>	spm_sqn;		/* spm sequence number */
	ZuBigEndian<uint32_t>	spm_trail;		/* trailing edge sequence number */
	ZuBigEndian<uint32_t>	spm_lead;		/* leading edge sequence number */
	ZuBigEndian<uint16_t>	spm_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	spm_reserved;		/* reserved */
	struct in_addr		spm_nla;		/* path nla */
	/* ... option extensions */
};

struct Spm6 {
	ZuBigEndian<uint32_t>	spm6_sqn;		/* spm sequence number */
	ZuBigEndian<uint32_t>	spm6_trail;		/* trailing edge sequence number */
	ZuBigEndian<uint32_t>	spm6_lead;		/* leading edge sequence number */
	ZuBigEndian<uint16_t>	spm6_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	spm6_reserved;		/* reserved */
	struct in6_addr		spm6_nla;		/* path nla */
	/* ... option extensions */
};

/* 8.2.  Data Packet */
struct Data {
	ZuBigEndian<uint32_t>	data_sqn;		/* data packet sequence number */
	ZuBigEndian<uint32_t>	data_trail;		/* trailing edge sequence number */
	/* ... option extensions */
	/* ... data */
};

/* 8.3.  Negative Acknowledgments and Confirmations (NAK, N-NAK, & NCF) */
struct Nak {
	ZuBigEndian<uint32_t>	nak_sqn;		/* requested sequence number */
	ZuBigEndian<uint16_t>	nak_src_nla_afi;	/* nla afi */
	ZuBigEndian<uint16_t>	nak_reserved;		/* reserved */
	struct in_addr		nak_src_nla;		/* source nla */
	ZuBigEndian<uint16_t>	nak_grp_nla_afi;	/* nla afi */
	ZuBigEndian<uint16_t>	nak_reserved2;		/* reserved */
	struct in_addr		nak_grp_nla;		/* multicast group nla */
	/* ... option extension */
};

struct Nak6 {
	ZuBigEndian<uint32_t>	nak6_sqn;		/* requested sequence number */
	ZuBigEndian<uint16_t>	nak6_src_nla_afi;	/* nla afi */
	ZuBigEndian<uint16_t>	nak6_reserved;		/* reserved */
	struct in6_addr		nak6_src_nla;	/* source nla */
	ZuBigEndian<uint16_t>	nak6_grp_nla_afi;	/* nla afi */
	ZuBigEndian<uint16_t>	nak6_reserved2;		/* reserved */
	struct in6_addr		nak6_grp_nla;	/* multicast group nla */
	/* ... option extension */
};

/* 9.  Option header (max 16 per packet) */
struct OptHeader {
	uint8_t		opt_type;		/* option type */
#define ZmqPGM_OPT_MASK		0x7f
#define ZmqPGM_OPT_END		0x80	/* end of options flag */
	uint8_t		opt_length;		/* option length */
	uint8_t		opt_reserved;
#define ZmqPGM_OP_ENCODED		0x8	/* F-bit */
#define ZmqPGM_OPX_MASK		0x3
#define ZmqPGM_OPX_IGNORE		0x0	/* extensibility bits */
#define ZmqPGM_OPX_INVALIDATE	0x1
#define ZmqPGM_OPX_DISCARD		0x2
#define ZmqPGM_OP_ENCODED_NULL	0x80	/* U-bit */
};

/* 9.1.  Option extension length - OPT_LENGTH */
struct OptLength {
	uint8_t			opt_type;
	  /* include header as total length overwrites reserved/OPX bits */
	uint8_t			opt_length;
	ZuBigEndian<uint16_t>	opt_total_length;	/* total length of all options */
};

/* 9.2.  Option fragment - OPT_FRAGMENT */
struct OptFragment {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt_sqn;		/* first sequence number */
	ZuBigEndian<uint32_t>	opt_frag_off;		/* offset */
	ZuBigEndian<uint32_t>	opt_frag_len;		/* length */
};

/* 9.3.5.  Option NAK List - OPT_NAK_LIST
 *
 * GNU C allows opt_sqn[0], ISO C89 requireqs opt_sqn[1], ISO C99 permits
 * opt_sqn[], but C++11 joins the party with only partial C99 support.
 */
struct OptNakList {
	uint8_t			opt_reserved;		/* reserved */
/* C90 and older */
	ZuBigEndian<uint32_t>	opt_sqn[1];		/* requested sequence number [62] */
};

/* 9.4.2.  Option Join - OPT_JOIN */
struct OptJoin {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt_join_min;		/* minimum sequence number */
};

/* 9.5.5.  Option Redirect - OPT_REDIRECT */
struct OptRedirect {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint16_t>	opt_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt_reserved2;		/* reserved */
	struct in_addr		opt_nla;		/* dlr nla */
};

struct Opt6Redirect {
	uint8_t			opt6_reserved;		/* reserved */
	ZuBigEndian<uint16_t>	opt6_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt6_reserved2;		/* reserved */
	struct in6_addr		opt6_nla;		/* dlr nla */
};

/* 9.6.2.  Option Sources - OPT_SYN */
struct OptSyn {
	uint8_t		opt_reserved;		/* reserved */
};

/* 9.7.4.  Option End Session - OPT_FIN */
struct OptFin {
	uint8_t		opt_reserved;		/* reserved */
};

/* 9.8.4.  Option Reset - OPT_RST */
struct OptRst {
	uint8_t		opt_reserved;		/* reserved */
};


/*
 * Forward Error Correction - FEC
 */

/* 11.8.1.  Option Parity - OPT_PARITY_PRM */
struct OptParityPrm {
	uint8_t			opt_reserved;		/* reserved */
#define ZmqPGM_PARITY_PRM_MASK 0x3
#define ZmqPGM_PARITY_PRM_PRO  0x1		/* source provides pro-active parity packets */
#define ZmqPGM_PARITY_PRM_OND  0x2		/*                 on-demand parity packets */
	ZuBigEndian<uint32_t>	parity_prm_tgs;		/* transmission group size */
};

/* 11.8.2.  Option Parity Group - OPT_PARITY_GRP */
struct OptParityGrp {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	prm_group;		/* parity group number */
};

/* 11.8.3.  Option Current Transmission Group Size - OPT_CURR_TGSIZE */
struct OptCurrTgsize {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	prm_atgsize;		/* actual transmission group size */
};

/*
 * Congestion Control
 */

/* 12.7.1.  Option Congestion Report - OPT_CR */
struct OptCr {
	uint8_t			opt_reserved;		/* reserved */
#define ZmqPGM_OPT_CR_NEL		0x0	/* OPT_CR_NE_WL report */
#define ZmqPGM_OPT_CR_NEP		0x1	/* OPT_CR_NE_WP report */
#define ZmqPGM_OPT_CR_RXP		0x2	/* OPT_CR_RX_WP report */
	ZuBigEndian<uint32_t>	opt_cr_lead;		/* congestion report reference sqn */
	ZuBigEndian<uint16_t>	opt_cr_ne_wl;		/* ne worst link */
	ZuBigEndian<uint16_t>	opt_cr_ne_wp;		/* ne worst path */
	ZuBigEndian<uint16_t>	opt_cr_rx_wp;		/* rcvr worst path */
	ZuBigEndian<uint16_t>	opt_reserved2;		/* reserved */
	ZuBigEndian<uint16_t>	opt_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt_reserved3;		/* reserved */
	ZuBigEndian<uint32_t>	opt_cr_rcvr;		/* worst receivers nla */
};

/* 12.7.2.  Option Congestion Report Request - OPT_CRQST */
struct OptCrqst {
	uint8_t		opt_reserved;		/* reserved */
#define ZmqPGM_OPT_CRQST_NEL	0x0	/* request OPT_CR_NE_WL report */
#define ZmqPGM_OPT_CRQST_NEP	0x1	/* request OPT_CR_NE_WP report */
#define ZmqPGM_OPT_CRQST_RXP	0x2	/* request OPT_CR_RX_WP report */
};

/* PGMCC.  ACK Packet */
struct Ack {
	ZuBigEndian<uint32_t>	ack_rx_max;		/* RX_MAX */
	ZuBigEndian<uint32_t>	ack_bitmap;		/* received packets */
	/* ... option extensions */
};

/* PGMCC  Options */
struct OptPgmccData {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt_tstamp;		/* timestamp */
	ZuBigEndian<uint16_t>	opt_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt_reserved2;		/* reserved */
	struct in_addr		opt_nla;		/* ACKER nla */
};

struct Opt6PgmccData {
	uint8_t			opt6_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt6_tstamp;		/* timestamp */
	ZuBigEndian<uint16_t>	opt6_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt6_reserved2;		/* reserved */
	struct in6_addr		opt6_nla;		/* ACKER nla */
};

struct OptPgmccFeedback {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt_tstamp;		/* timestamp */
	ZuBigEndian<uint16_t>	opt_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt_loss_rate;		/* loss rate */
	struct in_addr		opt_nla;		/* ACKER nla */
};

struct Opt6PgmccFeedback {
	uint8_t			opt6_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt6_tstamp;		/* timestamp */
	ZuBigEndian<uint16_t>	opt6_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	opt6_loss_rate;		/* loss rate */
	struct in6_addr		opt6_nla;		/* ACKER nla */
};


/*
 * SPM Requests
 */

/* 13.6.  SPM Requests */
#if 0
struct Spmr {
    /* ... option extensions */
};
#endif


/*
 * Poll Mechanism
 */

/* 14.7.1.  Poll Request */
struct Poll {
	ZuBigEndian<uint32_t>	poll_sqn;		/* poll sequence number */
	ZuBigEndian<uint16_t>	poll_round;		/* poll round */
	ZuBigEndian<uint16_t>	poll_s_type;		/* poll sub-type */
#define ZmqPGM_POLL_GENERAL	0x0	/* general poll  */
#define ZmqPGM_POLL_DLR		0x1	/* DLR poll */
	ZuBigEndian<uint16_t>	poll_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	poll_reserved;		/* reserved */
	struct in_addr		poll_nla;		/* path nla */
	ZuBigEndian<uint32_t>	poll_bo_ivl;		/* poll back-off interval */
	char			poll_rand[4];		/* random string */
	ZuBigEndian<uint32_t>	poll_mask;		/* matching bit-mask */
    /* ... option extensions */
};

struct Poll6 {
	ZuBigEndian<uint32_t>	poll6_sqn;		/* poll sequence number */
	ZuBigEndian<uint16_t>	poll6_round;		/* poll round */
	ZuBigEndian<uint16_t>	poll6_s_type;		/* poll sub-type */
	ZuBigEndian<uint16_t>	poll6_nla_afi;		/* nla afi */
	ZuBigEndian<uint16_t>	poll6_reserved;		/* reserved */
	struct in6_addr		poll6_nla;		/* path nla */
	ZuBigEndian<uint32_t>	poll6_bo_ivl;		/* poll back-off interval */
	char			poll6_rand[4];		/* random string */
	ZuBigEndian<uint32_t>	poll6_mask;		/* matching bit-mask */
    /* ... option extensions */
};

/* 14.7.2.  Poll Response */
struct Polr {
	ZuBigEndian<uint32_t>	polr_sqn;		/* polr sequence number */
	ZuBigEndian<uint16_t>	polr_round;		/* polr round */
	ZuBigEndian<uint16_t>	polr_reserved;		/* reserved */
    /* ... option extensions */
};


/*
 * Implosion Prevention
 */

/* 15.4.1.  Option NAK Back-Off Interval - OPT_NAK_BO_IVL */
struct OptNakBoIvl {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt_nak_bo_ivl;		/* nak back-off interval */
	ZuBigEndian<uint32_t>	opt_nak_bo_ivl_sqn;	/* nak back-off interval sqn */
};

/* 15.4.2.  Option NAK Back-Off Range - OPT_NAK_BO_RNG */
struct OptNakBoRng {
	uint8_t			opt_reserved;		/* reserved */
	ZuBigEndian<uint32_t>	opt_nak_max_bo_ivl;	/* maximum nak back-off interval */
	ZuBigEndian<uint32_t>	opt_nak_min_bo_ivl;	/* minimum nak back-off interval */
};

/* 15.4.3.  Option Neighbour Unreachable - OPT_NBR_UNREACH */
struct OptNbrUnreach {
	uint8_t		opt_reserved;		/* reserved */
};

/* 15.4.4.  Option Path - OPT_PATH_NLA */
struct OptPathNla {
	uint8_t		opt_reserved;		/* reserved */
	struct in_addr	opt_path_nla;		/* path nla */
};

struct Opt6PathNla {
	uint8_t		opt6_reserved;		/* reserved */
	struct in6_addr	opt6_path_nla;		/* path nla */
};


#if ((defined( __GNUC__ ) && ( __GNUC__ >= 4 )) && !defined( __sun ) && !defined( __CYGWIN__ )) \
  || defined( __xlc__ ) || defined( __xlC__ )
#	pragma pack(pop)
#else
#	pragma pack()
#endif

#define ZmqPGM_IS_UPSTREAM(t) \
	((t) == PacketType::NAK 	/* unicast */			\
	 || (t) == PacketType::NNAK	/* unicast */			\
	 || (t) == PacketType::SPMR	/* multicast + unicast */	\
	 || (t) == PacketType::POLR	/* unicast */			\
	 || (t) == PacketType::ACK)	/* unicast */

#define ZmqPGM_IS_PEER(t) \
	((t) == PacketType::SPMR)	/* multicast */

#define ZmqPGM_IS_DOWNSTREAM(t) \
	((t) == PacketType::SPM		/* all types are multicast */	\
	 || (t) == PacketType::ODATA					\
	 || (t) == PacketType::RDATA					\
	 || (t) == PacketType::POLL					\
	 || (t) == PacketType::NCF)

static_assert(sizeof(struct Header) == 16);
static_assert(sizeof(struct Data) == 8);
static_assert(sizeof(struct OptLength) + sizeof(struct OptHeader) +
	sizeof(struct OptFragment) == 20);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMPacket_HH */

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
#include <ctype.h>
#include <stdio.h>
#ifndef _WIN32
#	include <sys/socket.h>
#	include <netdb.h>
#	include <netinet/in.h>
#	include <arpa/inet.h>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMPacketTest_.hh>

namespace Zmq::PGMImpl {

//#define PACKET_DEBUG


static auto addressText(const in_addr& ip)
{
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_addr = ip;
	char host[NI_MAXHOST];
	if (getnameinfo(reinterpret_cast<const sockaddr*>(&address), sizeof(address),
	    host, sizeof(host), nullptr, 0, 0))
		inetNtop(AF_INET, &address.sin_addr, host, sizeof(host));
	return ZuArray<char, NI_MAXHOST>{host};
}

static auto portText(uint16_t port)
{
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_port = ZuBE<uint16_t>(port);
	char service[NI_MAXSERV];
	if (!getnameinfo(reinterpret_cast<const sockaddr*>(&address), sizeof(address),
	    nullptr, 0, service, sizeof(service), NI_DGRAM))
		return ZuArray<char, NI_MAXSERV>{service};
	ZuArray<char, NI_MAXSERV> text;
	text << ZuBoxed(port);
	return text;
}

static bool printSpm (const struct Header* const, const void*, const size_t);
static bool printPoll (const struct Header* const, const void*, const size_t);
static bool printPolr (const struct Header* const, const void*, const size_t);
static bool printOdata (const struct Header* const, const void*, const size_t);
static bool printRdata (const struct Header* const, const void*, const size_t);
static bool printNak (const struct Header* const, const void*, const size_t);
static bool printNnak (const struct Header* const, const void*, const size_t);
static bool printNcf (const struct Header* const, const void*, const size_t);
static bool printSpmr (const struct Header* const, const void*, const size_t);
static bool printAck (const struct Header* const, const void*, const size_t);
static ssize_t printOptions (const void*, size_t);

bool
printPacket (
	const void*	data,
	size_t		len
	)
{
/* pre-conditions */
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

/* minimum size should be IP header plus PGM header */
	if (len < (sizeof(struct Ip) + sizeof(struct Header)))
	{
		printf ("Packet size too small: %zu bytes, expecting at least %zu bytes.\n",
			len, sizeof(struct Ip) + sizeof(struct Header));
		return false;
	}

/* decode IP header */
	const struct Ip* ip = (const struct Ip*)data;
	if (ip->ip_v != 4) 				/* IP version, 4 or 6 */
	{
		puts ("not IP4 packet :/");		/* v6 not currently handled */
		return false;
	}
	printf ("IP ");

	const size_t ip_header_length = ip->ip_hl * 4;
	  /* IP header length in 32bit octets */
	if (ip_header_length < sizeof(struct Ip))
	{
		puts ("bad IP header length :(");
		return false;
	}

	size_t packet_length = ZuBE<uint16_t>(ip->ip_len);	/* total packet length */

/* ip_len can equal packet_length - ip_header_length in FreeBSD/NetBSD
 * Stevens/Fenner/Rudolph, Unix Network Programming Vol.1, p.739
 *
 * RFC3828 allows partial packets such that len < packet_length with UDP lite
 */
	if (len == packet_length + ip_header_length) {
		packet_length += ip_header_length;
	}

	if (len < packet_length) {
	  /* redundant: often handled in kernel */
		puts ("truncated IP packet");
		return false;
	}

/* TCP Segmentation Offload (TSO) might have zero length here */
	if (packet_length < ip_header_length) {
		puts ("bad length :(");
		return false;
	}

	const uint16_t offset = ZuBE<uint16_t>(ip->ip_off);

/* 3 bits routing priority, 4 bits type of service: delay, throughput, reliability, cost */
	printf ("(tos 0x%x", (int)ip->ip_tos);
	switch (ip->ip_tos & 0x3)
	{
	case 1: printf (",ECT(1)"); break;
	case 2: printf (",ECT(0)"); break;
	case 3: printf (",CE"); break;
	default: break;
	}

/* time to live */
	if (ip->ip_ttl >= 1) printf (", ttl %u", ip->ip_ttl);

/* fragmentation */
#define IP_RDF		0x8000
#define IP_DF		0x4000
#define IP_MF		0x2000
#define IP_OFFMASK	0x1fff

	printf (", id %u, offset %u, flags [%s%s]",
		ZuBE<uint16_t>(ip->ip_id),
		(offset & 0x1fff) * 8,
		((offset & IP_DF) ? "DF" : ""),
		((offset & IP_MF) ? "+" : ""));
	printf (", length %zu", packet_length);

/* IP options */
	if ((ip_header_length - sizeof(struct Ip)) > 0) {
		printf (", options (");
		ipoptPrint((const void*)(ip + 1), ip_header_length - sizeof(struct Ip));
		printf (" )");
	}

/* packets that fail checksum will generally not be passed upstream except with rfc3828
 */
	const uint16_t ip_sum = inetChecksum(data, (uint16_t)packet_length, 0);
	if (ip_sum != 0) {
		const uint16_t encoded_ip_sum = ZuBE<uint16_t>(ip->ip_sum);
		printf (", bad cksum! %i", encoded_ip_sum);
	}

	printf (") ");

/* fragmentation offset, bit 0: 0, bit 1: do-not-fragment, bit 2: more-fragments */
	if ((offset & 0x1fff) != 0) {
		puts ("fragmented packet :/");
		return false;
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
	const struct Header* pgmHeader = (const struct Header*)((const char*)data +
	  ip_header_length);
	const size_t length = packet_length - ip_header_length;

	if (length < sizeof(pgmHeader)) {
		puts ("bad packet size :(");
		return false;
	}

	printf ("%s.%s > ",
		addressText(ip->ip_src).terminate(), portText(pgmHeader->sport).terminate());
	printf ("%s.%s: PGM\n",
		addressText(ip->ip_dst).terminate(), portText(pgmHeader->dport).terminate());

	printf ("type: %s [%i] (version=%i, reserved=%i)\n"
		"options: extensions=%s, network-significant=%s, parity packet=%s (variable "
		  "size=%s)\n"
		"global source id: %i.%i.%i.%i.%i.%i\n"
		"tsdu length: %i\n",

		/* packet type */          /* packet version */                    /* reserved =
		 * 0x0 */
		PacketType::name(pgmHeader->type & 0xf).data(),
		(pgmHeader->type & 0xf),	((pgmHeader->type & 0xc0) >> 6),
		  ((pgmHeader->type & 0x30) >> 4),

/* bit 0 set => one or more option extensions are present */
		((pgmHeader->options & (0x1 << 7)) ? "true" : "false"),
/* bit 1 set => one or more options are network-significant */
			((pgmHeader->options & (0x1 << 6)) ? "true" : "false"),
/* bit 7 set => parity packet (OPT_PARITY) */
			((pgmHeader->options & (0x1 << 0)) ? "true" : "false"),
/* bit 6 set => parity packet for variable packet sizes  (OPT_VAR_PKTLEN) */
			((pgmHeader->options & (0x1 << 1)) ? "true" : "false"),

		pgmHeader->gsi[0], pgmHeader->gsi[1], pgmHeader->gsi[2], pgmHeader->gsi[3],
		  pgmHeader->gsi[4], pgmHeader->gsi[5],
		uint16_t(pgmHeader->tsduLength));

	if (pgmHeader->checksum)
	{
#if 0
		const uint16_t encoded_pgm_sum = pgmHeader->checksum;
/* requires modification of data buffer */
		pgmHeader->checksum = 0;
		const uint16_t reportedSum = csumFold (csumPartial((const char*)pgmHeader, length,
		  0));
		if (reportedSum != encoded_pgm_sum) {
			printf ("PGM checksum incorrect, packet %x calculated %x  :(\n",
			  encoded_pgm_sum, reportedSum);
			return false;
		}
#endif
	} else {
		puts ("No PGM checksum :O");
	}

/* now decode PGM packet types */
	const void* dataHeader = pgmHeader + 1;
	const size_t dataLength = length - sizeof(pgmHeader);
	  /* can equal zero for SPMR's */

	bool err = false;
	switch (pgmHeader->type) {
	case PacketType::SPM:	err = printSpm (pgmHeader, dataHeader, dataLength); break;
	case PacketType::POLL:	err = printPoll (pgmHeader, dataHeader, dataLength); break;
	case PacketType::POLR:	err = printPolr (pgmHeader, dataHeader, dataLength); break;
	case PacketType::ODATA:	err = printOdata (pgmHeader, dataHeader, dataLength); break;
	case PacketType::RDATA:	err = printRdata (pgmHeader, dataHeader, dataLength); break;
	case PacketType::NAK:	err = printNak (pgmHeader, dataHeader, dataLength); break;
	case PacketType::NNAK:	err = printNnak (pgmHeader, dataHeader, dataLength); break;
	case PacketType::NCF:	err = printNcf (pgmHeader, dataHeader, dataLength); break;
	case PacketType::SPMR:	err = printSpmr (pgmHeader, dataHeader, dataLength); break;
	case PacketType::ACK:	err = printAck (pgmHeader, dataHeader, dataLength); break;
	default:	puts ("unknown packet type :("); break;
	}

	return err;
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

static
bool
printSpm (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("SPM: ");

	if (len < ZmqPGM_MIN_SPM_SIZE) {
		puts ("packet truncated :(");
		return false;
	}

	const struct Spm * spm  = (const struct Spm *)data;
	const struct Spm6* spm6 = (const struct Spm6*)data;
	const uint16_t spm_nla_afi = spm->spm_nla_afi;

	printf ("sqn %" PRIu32 " trail %" PRIu32 "lu lead %" PRIu32 "lu nla-afi %u ",
		uint32_t(spm->spm_sqn),
		uint32_t(spm->spm_trail),
		uint32_t(spm->spm_lead),
		spm_nla_afi);	/* address family indicator */

	char s[INET6_ADDRSTRLEN];
	const void* opt;
	size_t optLen;
	switch (spm_nla_afi) {
	case AFI_IP:
		inetNtop (AF_INET, &spm->spm_nla, s, sizeof(s));
		opt = (const uint8_t*)data + sizeof(struct Spm);
		optLen = len - sizeof(struct Spm);
		break;

	case AFI_IP6:
		if (len < sizeof (struct Spm6)) {
			puts ("packet truncated :(");
			return false;
		}

		inetNtop (AF_INET6, &spm6->spm6_nla, s, sizeof(s));
		opt = (const uint8_t*)data + sizeof(struct Spm6);
		optLen = len - sizeof(struct Spm6);
		break;

	default:
		printf ("unsupported afi");
		return false;
	}

	printf ("%s", s);

/* option extensions */
	if (header->options & PacketFlags::Present() &&
	    printOptions (opt, optLen) < 0 )
	{
		return false;
	}

	printf ("\n");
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

static
bool
printPoll (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("POLL: ");

	if (len < ZmqPGM_MIN_POLL_SIZE) {
		puts ("packet truncated :(");
		return false;
	}

	const struct Poll * poll4 = (const struct Poll *)data;
	const struct Poll6* poll6 = (const struct Poll6*)data;
	const uint16_t poll_nla_afi = poll4->poll_nla_afi;

	printf ("sqn %" PRIu32 " round %u sub-type %u nla-afi %u ",
		uint32_t(poll4->poll_sqn),
		uint16_t(poll4->poll_round),
		uint16_t(poll4->poll_s_type),
		poll_nla_afi);	/* address family indicator */

	char s[INET6_ADDRSTRLEN];
	const void* opt;
	size_t optLen;
	switch (poll_nla_afi) {
	case AFI_IP:
		inetNtop (AF_INET, &poll4->poll_nla, s, sizeof(s));
		opt = (const uint8_t*)data + sizeof(struct Poll);
		optLen = len - sizeof(struct Poll);
		printf ("%s", s);

/* back-off interval in microseconds */
		printf (" bo_ivl %u", uint32_t(poll4->poll_bo_ivl));

/* random string */
		printf (" rand [%c%c%c%c]",
			isprint (poll4->poll_rand[0]) ? poll4->poll_rand[0] : '.',
			isprint (poll4->poll_rand[1]) ? poll4->poll_rand[1] : '.',
			isprint (poll4->poll_rand[2]) ? poll4->poll_rand[2] : '.',
			isprint (poll4->poll_rand[3]) ? poll4->poll_rand[3] : '.' );

/* matching bit-mask */
		printf (" mask 0x%x", uint32_t(poll4->poll_mask));
		break;

	case AFI_IP6:
		if (len < sizeof (struct Poll6)) {
			puts ("packet truncated :(");
			return false;
		}

		inetNtop (AF_INET6, &poll6->poll6_nla, s, sizeof (s));
		opt = (const uint8_t*)data + sizeof(struct Poll6);
		optLen = len - sizeof(struct Poll6);
		printf ("%s", s);

/* back-off interval in microseconds */
		printf (" bo_ivl %u", uint32_t(poll6->poll6_bo_ivl));

/* random string */
		printf (" rand [%c%c%c%c]",
			isprint (poll6->poll6_rand[0]) ? poll6->poll6_rand[0] : '.',
			isprint (poll6->poll6_rand[1]) ? poll6->poll6_rand[1] : '.',
			isprint (poll6->poll6_rand[2]) ? poll6->poll6_rand[2] : '.',
			isprint (poll6->poll6_rand[3]) ? poll6->poll6_rand[3] : '.' );

/* matching bit-mask */
		printf (" mask 0x%x", uint32_t(poll6->poll6_mask));
		break;

	default:
		printf ("unsupported afi");
		return false;
	}


/* option extensions */
	if (header->options & PacketFlags::Present() &&
	    printOptions (opt, optLen) < 0 )
	{
		return false;
	}

	printf ("\n");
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

static
bool
printPolr (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("POLR: ");

	if (len < sizeof(struct Polr)) {
		puts ("packet truncated :(");
		return false;
	}

	const struct Polr* polr = (const struct Polr*)data;

	printf("sqn %" PRIu32 " round %u",
		uint32_t(polr->polr_sqn),
		uint16_t(polr->polr_round));

	const void* opt = (const uint8_t*)data + sizeof(struct Polr);
	size_t optLen = len - sizeof(struct Polr);

/* option extensions */
	if (header->options & PacketFlags::Present() &&
	    printOptions (opt, optLen) < 0 )
	{
		return false;
	}

	printf ("\n");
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

static
bool
printOdata (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("ODATA: ");

	if (len < sizeof(struct Data)) {
		puts ("packet truncated :(");
		return false;
	}

	const struct Data* odata = (const struct Data*)data;

	printf ("sqn %" PRIu32 " trail %" PRIu32 " [",
		uint32_t(odata->data_sqn),
		uint32_t(odata->data_trail));

/* option extensions */
	const void* opt = (const uint8_t*)data + sizeof(struct Data);
	size_t optLen = len - sizeof(struct Data);
	const char* payload = static_cast<const char*>(opt);

	if (header->options & PacketFlags::Present()) {
		const ssize_t opt_len = printOptions (opt, optLen);
		if (opt_len < 0)
			return false;
		payload	+= opt_len;
	}

/* data */
	const char* end = payload + header->tsduLength;
	while (payload < end) {
		if (isprint (*payload))
			putchar (*payload);
		else
			putchar ('.');
		payload++;
	}

	printf ("]\n");
	return true;
}

/* 8.2.  Repair Data
 */

static
bool
printRdata (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("RDATA: ");

	if (len < sizeof(struct Data)) {
		puts ("packet truncated :(");
		return false;
	}

	const struct Data* rdata = (const struct Data*)data;

	printf ("sqn %" PRIu32 " trail %" PRIu32 " [",
		uint32_t(rdata->data_sqn),
		uint32_t(rdata->data_trail));

/* option extensions */
	const void* opt = (const uint8_t*)data + sizeof(struct Data);
	size_t optLen = len - sizeof(struct Data);
	const char* payload = static_cast<const char*>(opt);

	if (header->options & PacketFlags::Present()) {
		const ssize_t opt_len = printOptions (opt, optLen);
		if (opt_len < 0)
			return false;
		payload	+= opt_len;
	}

/* data */
	const char* end = payload + header->tsduLength;
	while (payload < end) {
		if (isprint (*payload))
			putchar (*payload);
		else
			putchar ('.');
		payload++;
	}

	printf ("]\n");
	return true;
}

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

static
bool
printNak (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("NAK: ");

	if (len < ZmqPGM_MIN_NAK_SIZE) {
		puts ("packet truncated :(");
		return false;
	}

	const struct Nak * nak  = (const struct Nak *)data;
	const struct Nak6* nak6 = (const struct Nak6*)data;
	const uint16_t nak_src_nla_afi = nak->nak_src_nla_afi;

	printf ("sqn %" PRIu32 " src ",
		uint32_t(nak->nak_sqn));

	char s[INET6_ADDRSTRLEN];
	const void* opt;
	size_t optLen;

/* source nla */
	switch (nak_src_nla_afi) {
	case AFI_IP: {
		const uint16_t nak_grp_nla_afi = nak->nak_grp_nla_afi;
		if (nak_src_nla_afi != nak_grp_nla_afi) {
			puts ("different source & group afi very wibbly wobbly :(");
			return false;
		}

		inetNtop (AF_INET, &nak->nak_src_nla, s, sizeof(s));
		opt = (const uint8_t*)data + sizeof(struct Nak);
		optLen = len - sizeof(struct Nak);
		printf ("%s grp ", s);

		inetNtop (AF_INET, &nak->nak_grp_nla, s, sizeof(s));
		printf ("%s", s);
		break;
	}

	case AFI_IP6: {
		if (len < sizeof (struct Nak6)) {
			puts ("packet truncated :(");
			return false;
		}

		const uint16_t nak_grp_nla_afi = nak6->nak6_grp_nla_afi;
		if (nak_src_nla_afi != nak_grp_nla_afi) {
			puts ("different source & group afi very wibbly wobbly :(");
			return false;
		}

		inetNtop (AF_INET6, &nak6->nak6_src_nla, s, sizeof(s));
		opt = (const uint8_t*)data + sizeof(struct Nak6);
		optLen = len - sizeof(struct Nak6);
		printf ("%s grp ", s);

		inetNtop (AF_INET6, &nak6->nak6_grp_nla, s, sizeof(s));
		printf ("%s", s);
		break;
	}

	default:
		puts ("unsupported afi");
		return false;
	}


/* option extensions */
	if (header->options & PacketFlags::Present() &&
	    printOptions (opt, optLen) < 0 )
	{
		return false;
	}

	printf ("\n");
	return true;
}

/* 8.3.  N-NAK
 */

static
bool
printNnak (
	 const struct Header* const	header,
	 const void*			data,
	const size_t					len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("N-NAK: ");

	if (len < sizeof(struct Nak)) {
		puts ("packet truncated :(");
		return false;
	}

//	struct pgm_nak* nnak = (struct pgm_nak*)data;

	return true;
}

/* 8.3.  NCF
 */

static
bool
printNcf (
	 const struct Header* const	header,
	 const void*			data,
	const size_t					len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("NCF: ");

	if (len < sizeof(struct Nak)) {
		puts ("packet truncated :(");
		return false;
	}

//	struct pgm_nak* ncf = (struct pgm_nak*)data;

	return true;
}

/* 13.6.  SPM Request
 *
 *  0                   1                   2                   3
 *  0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
 * | Option Extensions when present ...
 * +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+- ...
 */

static
bool
printSpmr (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("SPMR: ");

/* option extensions */
	if (header->options & PacketFlags::Present() &&
	    printOptions (data, len) < 0 )
	{
		return false;
	}

	printf ("\n");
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

static
bool
printAck (
	const struct Header* const	header,
	const void*			data,
	const size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != header);
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf ("ACK: ");

	const struct Ack* ack = (const struct Ack*)data;
	char bitmap[33];

	for (unsigned i = 31; i; i--)
		bitmap[i] = (ack->ack_bitmap & (1 << i)) ? '1' : '0';
	bitmap[32] = '\0';

	printf ("rx_max %" PRIu32 " bitmap [%s] ",
		uint32_t(ack->ack_rx_max), bitmap);

/* option extensions */
	if (header->options & PacketFlags::Present() &&
	    printOptions (data, len) < 0 )
	{
		return false;
	}

	printf ("\n");
	return true;
}


/* Parse PGM options fields, alters contents of packet.
 *
 * returns -1 on failure, or total length in octets of the option fields
 */

static
ssize_t
printOptions (
	const void*		data,
	size_t			len
	)
{
/* pre-conditions */
	ZmAssert(NULL != data);
	ZmAssert(len > 0);

	printf (" OPTIONS:");
	if (len < sizeof(struct OptLength)) {
		puts (" packet truncated :(");
		return -1;
	}

	const struct OptLength* opt_len = (const struct OptLength*)data;
	if (opt_len->opt_length != sizeof(struct OptLength)) {
		printf (" bad opt_length length %u\n", (unsigned)opt_len->opt_length);
		return -1;
	}

	uint16_t opt_total_length = opt_len->opt_total_length;
	printf (" total len %u ", opt_total_length);
	if (opt_total_length < (sizeof(struct OptLength) + sizeof(struct OptHeader)) ||
	    opt_total_length > len)
	{
		puts ("bad total length");
		return -1;
	}

/* total length includes opt_length option */
	opt_total_length -= sizeof(struct OptLength);
	const struct OptHeader* opt_header = (const struct OptHeader*)(opt_len + 1);

/* iterate through options (max 16) */
	unsigned count = 16;
	while (opt_total_length && count)
	{
		if (opt_total_length < sizeof(struct OptHeader) ||
		    opt_header->opt_length > opt_total_length)
		{
			puts ("short on option data :o");
			return -1;
		}

		if (opt_header->opt_type & ZmqPGM_OPT_END) {
			printf ("OPT_END+");
		}

		switch (opt_header->opt_type & ZmqPGM_OPT_MASK) {
		case Option::Fragment:
			printf ("OPT_FRAGMENT ");
			break;

		case Option::NAKList:
			printf ("OPT_NAK_LIST ");
			break;

		case Option::Join:
			printf ("OPT_JOIN ");
			break;

		case Option::Redirect:
			printf ("OPT_REDIRECT ");
			break;

		case Option::SYN:
			printf ("OPT_SYN ");
			break;

		case Option::FIN:
			printf ("OPT_FIN ");
			break;

		case Option::RST:
			printf ("OPT_RST ");
			break;

		case Option::ParityPrm:
			printf ("OPT_PARITY_PRM ");
			break;

		case Option::CurrTgsize:
			printf ("OPT_CURR_TGSIZE ");
			break;

		case Option::CR:
			printf ("OPT_CR ");
			break;

		case Option::CRQST:
			printf ("OPT_CRQST ");
			break;

		case Option::PGMCCData:
			printf ("OPT_PGMCC_DATA ");
			break;

		case Option::PGMCCFeedback:
			printf ("OPT_PGMCC_FEEDBACK ");
			break;

		case Option::NAKBoIvl:
			printf ("OPT_NAK_BO_IVL ");
			break;

		case Option::NAKBoRng:
			printf ("OPT_NAK_BO_RNG ");
			break;

		case Option::NbrUnreach:
			printf ("OPT_NBR_UNREACH ");
			break;

		case Option::PathNLA:
			printf ("OPT_PATH_NLA ");
			break;

		default:
			printf ("OPT-%u{%u} ", opt_header->opt_type & ZmqPGM_OPT_MASK,
			  opt_header->opt_length);
			break;
		}

		opt_total_length -= opt_header->opt_length;
		opt_header = (const struct OptHeader*)((const char*)opt_header +
		  opt_header->opt_length);

		count--;
	}

	if (!count) {
		puts ("too many options found");
		return -1;
	}

	return ((const uint8_t*)opt_header - (const uint8_t*)data);
}

void
ipoptPrint (
	const void*		ipopt,
	size_t			length
	)
{
/* pre-conditions */
	ZmAssert(NULL != ipopt);

	const char* op = static_cast<const char*>(ipopt);

	while (length)
	{
		char len = (*op == ZmqPGM_IPOPT_NOP || *op == ZmqPGM_IPOPT_EOL) ? 1 : op[1];
		switch (*op) {
		case ZmqPGM_IPOPT_EOL:		printf(" eol"); break;
		case ZmqPGM_IPOPT_NOP:		printf(" nop"); break;
		case ZmqPGM_IPOPT_RR:		printf(" rr"); break;	/* 1 route */
		case ZmqPGM_IPOPT_TS:		printf(" ts"); break;	/* 1 TS */
#if 0
		case ZmqPGM_IPOPT_SECURITY:	printf(" sec-level"); break;
		case ZmqPGM_IPOPT_LSRR:		printf(" lsrr"); break;	/* 1 route */
		case ZmqPGM_IPOPT_SATID:		printf(" satid"); break;
		case ZmqPGM_IPOPT_SSRR:		printf(" ssrr"); break;	/* 1 route */
#endif
		default:			printf(" %x{%d}", (int)*op, (int)len); break;
		}

		if (!len) {
			puts ("invalid IP opt length");
			return;
		}

		op += len;
		length -= len;
	}
}

/* eof */

} // namespace Zmq::PGMImpl

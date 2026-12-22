/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * network interface handling.
 *
 * Copyright (c) 2006-2012 Miru Limited.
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

#ifndef _GNU_SOURCE
#	define _GNU_SOURCE
#endif

#include <errno.h>
#include <ctype.h>
#include <stdio.h>
#ifndef _WIN32
#ifdef _AIX
#       define IP_MULTICAST
#endif
#	include <arpa/inet.h>
#	include <sys/types.h>
#	include <sys/socket.h>
#	include <netdb.h>		/* _GNU_SOURCE for EAI_NODATA */
#endif
#include <zof/ZuTokenizer.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMInetLnaOf_.hh>
#include <pgm/ZmqPGMIF.hh>

namespace Zmq::PGMImpl {

#define IF_DEBUG

/* temporary structure to contain interface name whilst address family
 * has not been resolved.
 */
struct InterfaceSpec {
	char			ir_name[IF_NAMESIZE];
	unsigned int		ir_flags;		/* from SIOCGIFFLAGS */
	unsigned int		ir_interface;		/* interface index */
	struct sockaddr_storage	ir_addr;		/* interface address */
};

using Interfaces = ZtArray<InterfaceSpec, ZtArrayHeapID<"Zmq.PGM.Interface">>;
using Groups = AddrInfo::Groups;


constexpr unsigned InterfaceTextSize = IF_NAMESIZE + INET6_ADDRSTRLEN +
	sizeof("ir_name: \"\", ir_flags: \"\", ir_interface: , ir_addr: \"\"") - 1 +
	sizeof("4294967295") - 1 + sizeof("UP,LOOPBACK,BROADCAST,MULTICAST") - 1;


/* locals */

#ifndef _WIN32
#	define IF_DEFAULT_GROUP	((in_addr_t)0xefc00001) /* 239.192.0.1 */
#else
#	define IF_DEFAULT_GROUP	((u_long)0xefc00001)
#endif

/* ff08::1 */
#ifdef _AIX
#define IF6_DEFAULT_INIT { { .u6_addr8 = { 0xff,8,0,0,0,0,0,0,0,0,0,0,0,0,0,1 } } }
#else
#define IF6_DEFAULT_INIT { { { 0xff,8,0,0,0,0,0,0,0,0,0,0,0,0,0,1 } } }
#endif
const struct in6_addr if6_default_group_addr = IF6_DEFAULT_INIT;


static inline bool is_in_net (const struct in_addr*__restrict__,
  const struct in_addr*__restrict__, const struct in_addr*__restrict__) ;
static inline bool is_in_net6 (const struct in6_addr*__restrict__,
  const struct in6_addr*__restrict__, const struct in6_addr*__restrict__) ;
static inline bool is_network_char (const int, const char) ;


/* recommended address space for multicast:
 * rfc4607, rfc3180, rfc2365
 *
 * avoid 5 high-order bit overlap.
 *
 * loopback:  ffx1::/16
 * segment:   ffx2::/16
 * glop:      238/8
 * mysterious admin:  239/8,   ffx6::/16
 * site:      239.252-255/16,  ffx5::/16
 * org:       239.192/14,      ffx8::/16
 *
 * internets: 224.0.1.0-238.255.255.255,  ffxe::/16
 */

static
char*
ifa_flags_to_string (
	unsigned int flags,
	char* text
	)
{
	if (0 != (flags & IFF_UP))
		strcpy (text, "UP");
	else
		*text = 0;
	if (0 != (flags & IFF_LOOPBACK)) {
		if (*text)
			strcat (text, ",LOOPBACK");
		else
			strcpy (text, "LOOPBACK");
	}
	if (0 != (flags & IFF_BROADCAST)) {
		if (*text)
			strcat (text, ",BROADCAST");
		else
			strcpy (text, "BROADCAST");
	}
	if (0 != (flags & IFF_MULTICAST)) {
		if (*text)
			strcat (text, ",MULTICAST");
		else
			strcpy (text, "MULTICAST");
	}
	return text;
}

static
char*
interface_req_to_string (
	struct InterfaceSpec* ir,
	char* text,
	size_t len
	)
{
	char flags[1024];
	char addr[INET6_ADDRSTRLEN];

	if (0 != sockaddrNtop ((struct sockaddr*)&ir->ir_addr, addr, sizeof (addr)))
		addr[0] = 0;
	snprintfS (text, len, _TRUNCATE,
	  "if_name: \"%s\", ir_flags: \"%s\", ir_interface: %d, ir_addr: \"%s\"",
		ir->ir_name,
		ifa_flags_to_string (ir->ir_flags, flags),
		ir->ir_interface,
		addr);
	return text;
}

char*
gsrToString (
	const struct GroupSourceReq* gsr,
	char* text,
	size_t len	/* capacity of text buffer */
	)
{
	char group[1024], source[1024], addr[1024];
	if (0 != sockaddrNtop ((const struct sockaddr*)&gsr->gsr_group, group, sizeof (group)))
		group[0] = 0;
	if (0 != sockaddrNtop ((const struct sockaddr*)&gsr->gsr_source, source, sizeof (source)))
		source[0] = 0;
	if (0 != sockaddrNtop ((const struct sockaddr*)&gsr->gsr_addr, addr, sizeof (addr)))
		addr[0] = 0;
	snprintfS (text, len, _TRUNCATE,
	  "gsr_interface = %u, gsr_group = \"%s\", gsr_source = \"%s\", gsr_addr = \"%s\"",
		gsr->gsr_interface, group, source, addr);
	return text;
}

char*
addrinfoToString (
	const struct AddrInfo* addr,
	char* text,
	size_t len
	)
{
	char gsr[1024], recv_addrs[1024], send_addrs[1024];
	recv_addrs[0] = send_addrs[0] = 0;
	for (unsigned i = 0; i < addr->recvGroups.length(); i++) {
		if (i == 0) strcat (recv_addrs, "{ ");
		else strcat (recv_addrs, ", { ");
		strcat (recv_addrs, gsrToString (&addr->recvGroups[i], gsr, sizeof (gsr)));
		strcat (recv_addrs, " }");
	}
	for (unsigned i = 0; i < addr->sendGroups.length(); i++) {
		if (i == 0) strcat (send_addrs, "{ ");
		else strcat (send_addrs, ", { ");
		strcat (send_addrs, gsrToString (&addr->sendGroups[i], gsr, sizeof (gsr)));
		strcat (send_addrs, " }");
	}
	snprintfS (text, len, _TRUNCATE,
	  "ai_family = \"%s\", recvGroups = [%s], sendGroups = [%s]",
		familyString (addr->ai_family), recv_addrs, send_addrs);
	return text;
}

/* dump all interfaces to console.
 *
 * note that interface indexes are only in regard to the link layer and hence
 * no 1-1 mapping between adapter name to index back to address.
 */

void
printInterfaces (void)
{
	struct IfAddrs *ifap, *ifa;
	struct AddrInfo* res = NULL;

	if (!getIfAddrs (&ifap, NULL))
		return;

	ZmqPGM_INFO (ZmqPGM_TR("IP Configuration"));

	for (ifa = ifap; ifa; ifa = ifa->ifa_next)
	{
/* no address */
		if (NULL == ifa->ifa_addr ||
		     (ifa->ifa_addr->sa_family != AF_INET &&
		      ifa->ifa_addr->sa_family != AF_INET6) )
		{
			continue;
		}

/* interface index */
		const unsigned int idx = NULL == ifa->ifa_addr ? 0 :
		  ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);

/* decode flags */
		char flags[1024];
		ZmqPGM_INFO (ZmqPGM_TR("%s: index=%u flags=%u<%s>"),
			ifa->ifa_name ? ifa->ifa_name : "(null)",
			idx,
			ifa->ifa_flags, ifa_flags_to_string (ifa->ifa_flags, flags));

		char addr[INET6_ADDRSTRLEN];
		getnameinfo (ifa->ifa_addr, sockaddrLen (ifa->ifa_addr),
			     addr, sizeof (addr),
			     NULL, 0,
			     NI_NUMERICHOST);

		if (AF_INET6 == ifa->ifa_addr->sa_family) {
			ZmqPGM_INFO (ZmqPGM_TR("\tinet6 %s prefixlen %u scopeid 0x%x"),
				addr,
				(unsigned)sockaddrPrefixlen (ifa->ifa_netmask),
				(unsigned)sockaddrScopeId (ifa->ifa_addr));
		} else {
			char netmask[INET_ADDRSTRLEN];
			getnameinfo (ifa->ifa_netmask, sockaddrLen (ifa->ifa_netmask),
				     netmask, sizeof (netmask),
				     NULL, 0,
				     NI_NUMERICHOST);
			ZmqPGM_INFO (ZmqPGM_TR("\tinet %s netmask %s"),
				addr,
				netmask);
		}
	}

	freeifaddrs (ifap);

/* discover default network parameter */
	if (getAddrInfo ("", NULL, &res, NULL))
	{
		char network[INET6_ADDRSTRLEN], group[INET6_ADDRSTRLEN];
		struct sockaddr_storage ifaddr;
		struct sockaddr* addr = (struct sockaddr*)&res->recvGroups[0].gsr_group;
		getMulticastEnabledNodeAddr (addr->sa_family, (struct sockaddr*)&ifaddr,
		  sizeof (ifaddr), NULL);
		sockaddrNtop ((struct sockaddr*)&ifaddr, network, sizeof (network));
		if (AF_INET == addr->sa_family) {
			struct sockaddr_in sin;
			memset (&sin, 0, sizeof (sin));
			sin.sin_family = AF_INET;
			sin.sin_addr.s_addr = ZuBE<uint32_t> (IF_DEFAULT_GROUP);
			memcpy (&ifaddr, &sin, sizeof (sin));
		} else if (AF_INET6 == addr->sa_family) {
			struct sockaddr_in6 sin6;
			memset (&sin6, 0, sizeof (sin6));
			sin6.sin6_family = AF_INET6;
			memcpy (&sin6.sin6_addr, &if6_default_group_addr,
			  sizeof(if6_default_group_addr));
			memcpy (&ifaddr, &sin6, sizeof (sin6));
		} else
			memset (&ifaddr, 0, sizeof (ifaddr));
		sockaddrNtop ((struct sockaddr*)&ifaddr, group, sizeof (group));
		ZmqPGM_INFO (ZmqPGM_TR("Default network: \"%s;%s\""), network, group);
		freeAddrInfo (res);
	}
	else
		ZmqPGM_WARN (ZmqPGM_TR(
		  "Failed to discover default network parameters, verify hostname "
		  "configuration."));
}

static inline
bool
is_in_net (
	const struct in_addr* __restrict__	addr,		/* host byte order */
	const struct in_addr* __restrict__	netaddr,
	const struct in_addr* __restrict__	netmask
	)
{
	ZmAssert(NULL != addr);
	ZmAssert(NULL != netaddr);
	ZmAssert(NULL != netmask);

#if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
	const struct in_addr taddr    = { .s_addr = ZuBE<uint32_t> (addr->s_addr) };
	const struct in_addr tnetaddr = { .s_addr = ZuBE<uint32_t> (netaddr->s_addr) };
	const struct in_addr tnetmask = { .s_addr = ZuBE<uint32_t> (netmask->s_addr) };
	char saddr[INET_ADDRSTRLEN], snetaddr[INET_ADDRSTRLEN], snetmask[INET_ADDRSTRLEN];
	ZmqPGM_LOG_DEBUG ("is_in_net (addr:%s netaddr:%s netmask:%s)",
		 inetNtop (AF_INET, &taddr,    saddr,    sizeof(saddr)),
		 inetNtop (AF_INET, &tnetaddr, snetaddr, sizeof(snetaddr)),
		 inetNtop (AF_INET, &tnetmask, snetmask, sizeof(snetmask)));
#endif

	if ((addr->s_addr & netmask->s_addr) == (netaddr->s_addr & netmask->s_addr))
		return true;
	return false;
}

static
bool
is_in_net6 (
	const struct in6_addr* __restrict__	addr,
	const struct in6_addr* __restrict__	netaddr,
	const struct in6_addr* __restrict__	netmask
	)
{
	ZmAssert(NULL != addr);
	ZmAssert(NULL != netaddr);
	ZmAssert(NULL != netmask);

#if defined(IF_DEBUG) && defined(ZmqPGM_DEBUG)
	char saddr[INET6_ADDRSTRLEN], snetaddr[INET6_ADDRSTRLEN], snetmask[INET6_ADDRSTRLEN];
	ZmqPGM_LOG_DEBUG ("is_in_net6 (addr:%s netaddr:%s netmask:%s)",
		 inetNtop (AF_INET6, addr, saddr, sizeof(saddr)),
		 inetNtop (AF_INET6, netaddr, snetaddr, sizeof(snetaddr)),
		 inetNtop (AF_INET6, netmask, snetmask, sizeof(snetmask)));
#endif

	for (unsigned i = 0; i < 16; i++)
		if ((addr->s6_addr[i] & netmask->s6_addr[i]) != (netaddr->s6_addr[i] &
		  netmask->s6_addr[i]))
			return false;
	return true;
}

/* parse interface entity into an interface-request structure.
 *
 * e.g.  eth0
 *       1.2.3.4
 *       1.2
 *       abcd::
 *       [abcd::]
 *       <hostname>
 *       <nss network name>
 *
 * special addresses should be ignored:
 *
 * local physical link: 169.254.0.0/16, fe80::/64
 * broadcast: 255.255.255.255
 * multicast: 224.0.0.0/4 (224.0.0.0 to 239.255.255.255), ff00::/8
 *
 * We could use if_nametoindex() but we might as well check that the interface is
 * actually UP and capable of multicast traffic.
 *
 * returns TRUE on success, FALSE on error and sets error appropriately.
 */

static
bool
parse_interface (
	int				family,
	  /* AF_UNSPEC | AF_INET | AF_INET6 */
	const char*	      __restrict__	ifname,			/* NULL terminated */
	struct InterfaceSpec* __restrict__	ir,
	  /* location to write interface details to */
	Error**	      __restrict__	error
	)
{
	ZtArray<sockaddr_storage, ZtArrayHeapID<"Zmq.PGM.IfAddr">> addresses;
	bool check_inet_network = false, check_inet6_network = false;
	bool check_addr = false;
	bool check_ifname = false;
	char literal[1024];
	struct in_addr in_addr;
	struct sockaddr_in6 sa6_addr;
	struct IfAddrs *ifap, *ifa;
	struct sockaddr_storage addr_storage, *addr = &addr_storage;
	unsigned addr_cnt = 1, interface_matches = 0;

/* pre-conditions */
	ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
	ZmAssert(NULL != ifname);
	ZmAssert(NULL != ir);

	ZmqPGM_LOG_DEBUG ("parse_interface (family:%s ifname:%s%s%s ir:%p error:%p)",
		familyString (family),
		ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\"" : "",
		(const void*)ir,
		(const void*)error);

/* Strip any square brackets for IPv6 early evaluation.  RFC 2732 defines the
 * term "ipv6reference" for a IPv6 literal address enclosed in square brackets.
 */
	if (AF_INET != family &&
	    '[' == ifname[0])
	{
		const size_t ifnamelen = strlen (ifname);
		if (']' == ifname[ ifnamelen - 1 ]) {
			strncpyS (literal, sizeof (literal), ifname + 1, ifnamelen - 2);
			ZmqPGM_LOG_DEBUG
			  ("Attempting to parse interface as IPv6 literal address \"%s\".",
			  literal);
			family = AF_INET6;		/* force IPv6 evaluation */
			check_inet6_network = true;	/* may be a network IP or CIDR block */
			check_addr = true;		/* cannot be not a name */
			ifname = literal;
		}
	}

/* Network address: e.g. 172.16.0.0, fc00::, or even fec0::%qe0 for scope.
 * For IPv4 use compatibiltiy API with in_addr in host byte order.
 */
	if (AF_INET6 != family && 0 == inetNetwork (ifname, &in_addr))
	{
#ifdef IF_DEBUG
		[[maybe_unused]] struct in_addr t = { .s_addr = ZuBE<uint32_t> (in_addr.s_addr) };
		ZmqPGM_LOG_DEBUG ("IPv4 network address: %s", inet_ntoa (t));
#endif
		if (IN_MULTICAST(in_addr.s_addr)) {
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     ZmqPGM_ERROR_XDEV,
				     ZmqPGM_TR("Expecting network interface address, found IPv4 "
				       "multicast network %s%s%s"),
				     ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\""
				       : "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
				  (*error)->message.ndata());
			return false;
		}
/* promote to sockaddr and avoid type punning */
		struct sockaddr_in s4;
		memset (&s4, 0, sizeof(s4));
		s4.sin_family = AF_INET;
		s4.sin_addr.s_addr = ZuBE<uint32_t> (in_addr.s_addr);
		memcpy (addr, &s4, sizeof(s4));

		check_inet_network = true;
		check_addr = true;
	}
/* For IPv6 use an internal API that mimicks inet_network but works with sockaddr
 * instead of in6_addr, the promotion is required to save the scope identifier.
 */
	if (AF_INET != family && 0 == sa6Network (ifname, &sa6_addr))
	{
		if (IN6_IS_ADDR_MULTICAST(&sa6_addr.sin6_addr)) {
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     ZmqPGM_ERROR_XDEV,
				     ZmqPGM_TR("Expecting network interface address, found IPv6 "
				       "multicast network %s%s%s"),
				     ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\""
				       : "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
				  (*error)->message.ndata());
			return false;
		}
		memcpy (addr, &sa6_addr, sizeof (sa6_addr));

		check_inet6_network = true;
		check_addr = true;
	}

/* numeric host with scope id, e.g. abcd::1%eth0 */
	if (!check_addr)
	{
		char errbuf[1024];
		struct addrinfo hints = {
			.ai_flags	= AI_ADDRCONFIG | AI_NUMERICHOST,
			  /* AI_V4MAPPED is unhelpful */
			.ai_family	= family,
			.ai_socktype	= SOCK_STREAM,
			  /* not really, SOCK_RAW */
			.ai_protocol	= IPPROTO_TCP,
			  /* not really, IPPROTO_PGM */
		}, *res;
		const int eai = getaddrinfo (ifname, NULL, &hints, &res);
		switch (eai) {
		case 0:
			if (AF_INET == res->ai_family &&
			    IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)(
			      res->ai_addr))->sin_addr.s_addr)))
			{
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_XDEV,
					     ZmqPGM_TR("Expecting interface address, found IPv4 "
					       "multicast address %s%s%s"),
					     ifname ? "\"" : "", ifname ? ifname :
					       "(null)", ifname ? "\"" : "");
				freeaddrinfo (res);
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
			else if (AF_INET6 == res->ai_family &&
				 IN6_IS_ADDR_MULTICAST(&((struct
				   sockaddr_in6*)res->ai_addr)->sin6_addr))
			{
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_XDEV,
					     ZmqPGM_TR("Expecting interface address, found IPv6 "
					       "multicast address %s%s%s"),
					     ifname ? "\"" : "", ifname ? ifname :
					       "(null)", ifname ? "\"" : "");
				freeaddrinfo (res);
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
			}

			memcpy (addr, res->ai_addr, sockaddrLen (res->ai_addr));
			freeaddrinfo (res);
			check_addr = true;
			break;

#if defined(EAI_NODATA) && EAI_NODATA != EAI_NONAME
		case EAI_NODATA:
#endif
		case EAI_NONAME:
			break;

		default:
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     errorFromEaiErrno (eai, errno),
				     ZmqPGM_TR("Numeric host resolution: %s(%d)"),
				     gaiStrerrorS (errbuf, sizeof (errbuf), eai),
				     eai);
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
				  (*error)->message.ndata());
			return false;
		}
	}

/* Network name into network address, can be expensive with NSS network lookup.
 * Limitation as per the man page NETWORKS(5):
 *
 * Only Class A, B or C networks are supported, partitioned networks
 * (i.e. network/26 or network/28) are not supported by this facility.
 */
	if (!(check_inet_network || check_inet6_network))
	{
		const struct NetEntry* ne = getnetbyname (ifname);
/* ne::n_net in host byte order */

		if (ne) {
			switch (ne->n_net.ss_family) {
			case AF_INET: {
				struct sockaddr_in sa;
				if (AF_INET6 == family) {
					setError (error,
						     ZmqPGM_ERROR_DOMAIN_IF,
						     ZmqPGM_ERROR_NODEV,
						     ZmqPGM_TR("IP address family conflict when "
						       "resolving network name %s%s%s, found "
						       "AF_INET when AF_INET6 expected."),
						     ifname ? "\"" : "", ifname ? ifname :
						       "(null)", ifname ? "\"" : "");
					if (NULL != error)
						ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
						  (*error)->message.ndata());
					return false;
				}
				memcpy (&sa, &ne->n_net, sizeof (sa));
/* ne->n_net in network order */
				in_addr.s_addr = sa.sin_addr.s_addr;
				if (IN_MULTICAST(in_addr.s_addr)) {
					setError (error,
						     ZmqPGM_ERROR_DOMAIN_IF,
						     ZmqPGM_ERROR_XDEV,
						     ZmqPGM_TR("Network name %s%s%s resolves to "
						       "IPv4 mulicast address."),
						     ifname ? "\"" : "", ifname ? ifname :
						       "(null)", ifname ? "\"" : "");
					if (NULL != error)
						ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
						  (*error)->message.ndata());
					return false;
				}
				check_inet_network = true;
				check_addr = true;
				break;
			}
			case AF_INET6: {
#ifdef HAVE_GETNETENT
				setError (error,
					       ZmqPGM_ERROR_DOMAIN_IF,
					       ZmqPGM_ERROR_NODEV,
					       ZmqPGM_TR("Not configured for IPv6 network name "
						 "support, %s%s%s is an IPv6 network name."),
					       ifname ? "\"" : "", ifname ? ifname :
						 "(null)", ifname ? "\"" : "");
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
#else
				if (AF_INET == family) {
					setError (error,
						     ZmqPGM_ERROR_DOMAIN_IF,
						     ZmqPGM_ERROR_NODEV,
						     ZmqPGM_TR("IP address family conflict when "
						       "resolving network name %s%s%s, found "
						       "AF_INET6 when AF_INET expected."),
						     ifname ? "\"" : "", ifname ? ifname :
						       "(null)", ifname ? "\"" : "");
					if (NULL != error)
						ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
						  (*error)->message.ndata());
					return false;
				}
				memcpy (&sa6_addr, &ne->n_net, sizeof (sa6_addr));
				if (IN6_IS_ADDR_MULTICAST(&sa6_addr.sin6_addr)) {
					setError (error,
						     ZmqPGM_ERROR_DOMAIN_IF,
						     ZmqPGM_ERROR_XDEV,
						     ZmqPGM_TR("Network name resolves to IPv6 "
						       "mulicast address %s%s%s"),
						     ifname ? "\"" : "", ifname ? ifname :
						       "(null)", ifname ? "\"" : "");
					if (NULL != error)
						ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
						  (*error)->message.ndata());
					return false;
				}
				check_inet6_network = true;
				check_addr = true;
				break;
#endif /* HAVE_GETNETENT */
			}
			default:
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_NODEV,
					     ZmqPGM_TR("Network name resolves to non-internet "
					       "protocol address family %s%s%s"),
					     ifname ? "\"" : "", ifname ? ifname :
					       "(null)", ifname ? "\"" : "");
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
		}
	}

/* hostname lookup with potential DNS delay or error */
	if (!check_addr)
	{
		char errbuf[1024];
		struct addrinfo hints = {
			.ai_flags	= AI_ADDRCONFIG,	/* AI_V4MAPPED is unhelpful */
			.ai_family	= family,
			.ai_socktype	= SOCK_STREAM,		/* not really, SOCK_RAW */
			.ai_protocol	= IPPROTO_TCP,		/* not really, IPPROTO_PGM */
		}, *result, *res;
		const int eai = getaddrinfo (ifname, NULL, &hints, &result);
		switch (eai) {
		case 0:
/* NB: getaddrinfo may return multiple addresses, one per interface & family.
 * The sorting order of the list defined by RFC 3484 and /etc/gai.conf.
 *
 * Ex.  hinano 127.0.1.1        // default Linux DHCP address due to lack of IPv4 link-local
 * addressing
 *      hinano 10.6.15.88       // IPv4 address provided by DHCP
 *
 * Address 127.0.1.1 should be ignored as it is not multicast capable.
 */
			if (NULL != result->ai_next) /* more than one result */
			{
				addr_cnt = 0;
				for (res = result; NULL != res; res = res->ai_next)
				{
					if ((AF_INET == res->ai_family &&
					  IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)(
					  res->ai_addr))->sin_addr.s_addr))) ||
					    (AF_INET6 == res->ai_family &&
					      IN6_IS_ADDR_MULTICAST(&((struct
					      sockaddr_in6*)res->ai_addr)->sin6_addr)))
						continue;
					addr_cnt++;
				}
				ZmqPGM_LOG_DEBUG ("getaddrinfo() returned %d addresses.",
				  addr_cnt);
				if (addr_cnt > 1) /* copy all valid entries onto the stack */
				{
					unsigned i = 0;
					addresses.length(addr_cnt, true);
					addr = addresses.data();
					for (res = result; NULL != res; res = res->ai_next)
					{
						if ((AF_INET == res->ai_family &&
						  IN_MULTICAST(ZuBE<uint32_t> (((struct
						  sockaddr_in*)(res->ai_addr))->sin_addr.s_addr)))
						  ||
						    (AF_INET6 == res->ai_family &&
						      IN6_IS_ADDR_MULTICAST(&((struct
						      sockaddr_in6*)res->ai_addr)->sin6_addr)))
							continue;
						memcpy (&addr[i++], res->ai_addr,
						  sockaddrLen (res->ai_addr));
					}
					freeaddrinfo (result);
/* address list complete */
					check_addr = true;
					break;
				}
				else if (1 == addr_cnt) /* find matching entry */
				{
					for (res = result; NULL != res; res = res->ai_next)
					{
						if ((AF_INET == res->ai_family &&
						  IN_MULTICAST(ZuBE<uint32_t> (((struct
						  sockaddr_in*)(res->ai_addr))->sin_addr.s_addr)))
						  ||
						    (AF_INET6 == res->ai_family &&
						      IN6_IS_ADDR_MULTICAST(&((struct
						      sockaddr_in6*)res->ai_addr)->sin6_addr)))
							continue;
						break;
					}
/* verify entry was found */
					ZmAssert(NULL != res);
				}
				else /* addr_cnt == 0 ∴  use last entry */
				{
					for (res = result; NULL != res->ai_next; res =
					  res->ai_next);
					addr_cnt++;
/* verify entry is valid */
					ZmAssert(NULL != res);
				}
			}
			else
			{
				ZmqPGM_LOG_DEBUG ("getaddrinfo() returned 1 address.");
				res = result;	/* only one result */
			}

			if (AF_INET == res->ai_family &&
			    IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)(
			      res->ai_addr))->sin_addr.s_addr)))
			{
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_XDEV,
					     ZmqPGM_TR("Expecting interface address, found IPv4 "
					       "multicast name %s%s%s"),
					     ifname ? "\"" : "", ifname ? ifname :
					       "(null)", ifname ? "\"" : "");
				freeaddrinfo (result);
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
			else if (AF_INET6 == res->ai_family &&
				 IN6_IS_ADDR_MULTICAST(&((struct
				   sockaddr_in6*)res->ai_addr)->sin6_addr))
			{
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_XDEV,
					     ZmqPGM_TR("Expecting interface address, found IPv6 "
					       "multicast name %s%s%s"),
					     ifname ? "\"" : "", ifname ? ifname :
					       "(null)", ifname ? "\"" : "");
				freeaddrinfo (result);
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
			memcpy (addr, res->ai_addr, sockaddrLen (res->ai_addr));
			freeaddrinfo (result);
			check_addr = true;
			break;

#if defined(EAI_NODATA) && EAI_NODATA != EAI_NONAME
		case EAI_NODATA:
#endif
		case EAI_NONAME:
			check_ifname = true;
			break;

#ifndef _WIN32
/* Windows does not implement EAI_SYSTEM, everything is in the WSA domain.
 * Ubuntu 13.04 returns EAI_SYSTEM+ENOENT on IPv4 whilst IPv6 on a non-
 * capable network returns EAI_SYSTEM+ETIMEDOUT for dual-stack "wlan0".
 */
		case EAI_SYSTEM:
			if (ENOENT == errno || ETIMEDOUT == errno) {
				check_ifname = true;
			} else {
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     errorFromEaiErrno (eai, errno),
					     ZmqPGM_TR("Internet host resolution system error: "
					       "%s(%d)"),
					     strerrorS (errbuf, sizeof (errbuf), errno),
					     errno);
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
			break;
#endif

		default:
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     errorFromEaiErrno (eai, errno),
				     ZmqPGM_TR("Internet host resolution: %s(%d)"),
				     gaiStrerrorS (errbuf, sizeof (errbuf), eai),
				     eai);
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
				  (*error)->message.ndata());
			return false;
		}
	}

/* iterate through interface list and match device name, ip or net address */
	if (!getIfAddrs (&ifap, error)) {
		prefixError (error,
				ZmqPGM_TR("Enumerating network interfaces: "));
		if (NULL != error)
			ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
			  (*error)->message.ndata());
		return false;
	}

	for (ifa = ifap; ifa; ifa = ifa->ifa_next)
	{
		if (NULL == ifa->ifa_addr)
			continue;

		switch (ifa->ifa_addr->sa_family) {
/* ignore raw entries on Linux */
#ifdef AF_PACKET
		case AF_PACKET:
			continue;
#endif
		case AF_INET:
			if (AF_INET6 == family)
				continue;
			break;
		case AF_INET6:
			if (AF_INET == family)
				continue;
			break;
		default:
			continue;
		}

		const unsigned ifindex = ifNametoindex (ifa->ifa_addr->sa_family, ifa->ifa_name);
/* Some faulty systems may fail, handle this situation without raising an assertion. */
		const bool has_valid_if_name = (ifindex > 0);

/* check numeric host */
		if (check_addr)
		{
			for (unsigned i = 0; i < addr_cnt; i++)
			{
				if (0 == sockaddrCmp (ifa->ifa_addr,
				  (const struct sockaddr*)&addr[i]))
				{
					if (!has_valid_if_name)
						ZmqPGM_WARN (ZmqPGM_TR(
						  "Interface %s does not resolve to an interface "
						  "index, multicast traffic will follow the "
						  "systems routing table and may appear on a "
						  "different network than specified."),
						  ir->ir_name);
					strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name,
					  _TRUNCATE);
					ir->ir_flags = ifa->ifa_flags;
					if (ir->ir_flags & IFF_LOOPBACK)
						ZmqPGM_WARN (ZmqPGM_TR(
						  "Interface %s reports as a loopback device."),
						  ir->ir_name);
					if (!(ir->ir_flags & IFF_MULTICAST))
						ZmqPGM_WARN (ZmqPGM_TR(
						  "Interface %s reports as a non-multicast "
						  "capable device."), ir->ir_name);
					ir->ir_interface = ifindex;
					memcpy (&ir->ir_addr, ifa->ifa_addr,
					  sockaddrLen (ifa->ifa_addr));
					freeifaddrs (ifap);
#ifdef IF_DEBUG
					{
						[[maybe_unused]] char s[InterfaceTextSize];
						ZmqPGM_LOG_DEBUG
						  ("parse_interface (\"%s\") evaluated as { %s "
						  "}.",
							ifname, interface_req_to_string (ir, s,
							  sizeof (s)));
					}
#endif
					return true;
				}
			}
		}

/* check network address */
		if (check_inet_network &&
		    AF_INET == ifa->ifa_addr->sa_family)
		{
			const struct in_addr ifaddr  = { .s_addr =
			  ZuBE<uint32_t> (((struct sockaddr_in*)ifa->ifa_addr)->sin_addr.s_addr)
			  };
			const struct in_addr netmask = { .s_addr =
			  ZuBE<uint32_t> (((struct
			  sockaddr_in*)ifa->ifa_netmask)->sin_addr.s_addr) };
			struct in_addr lna;

/* local network address must be null, otherwise should match an address is previous check */
			if (!inetLnaof (&lna, &in_addr, &netmask) &&
				is_in_net (&ifaddr, &in_addr, &netmask))
			{
				if (!has_valid_if_name) {
					ZmqPGM_WARN (ZmqPGM_TR(
					  "Skipping matching network device %s that fails "
					  "reverse interface name lookup."), ir->ir_name);
					goto skip_inet_network;
				}
				strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
				ir->ir_flags = ifa->ifa_flags;
				if (ir->ir_flags & IFF_LOOPBACK) {
					ZmqPGM_WARN (ZmqPGM_TR(
					  "Skipping matching loopback network device %s."),
					  ir->ir_name);
					goto skip_inet_network;
				}
				if (!(ir->ir_flags & IFF_MULTICAST)) {
					ZmqPGM_WARN (ZmqPGM_TR(
					  "Skipping matching non-multicast capable network "
					  "device %s."), ir->ir_name);
					goto skip_inet_network;
				}

/* check for multiple interfaces on same network */
				if (interface_matches++) {
					char saddr[INET_ADDRSTRLEN];
					setError (error,
						     ZmqPGM_ERROR_DOMAIN_IF,
						     ZmqPGM_ERROR_NOTUNIQ,
						     ZmqPGM_TR("Multiple interfaces found with "
						       "network address %s."),
						     inetNtop (AF_INET, &in_addr, saddr,
						       sizeof(saddr)));
					freeifaddrs (ifap);
					if (NULL != error)
						ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
						  (*error)->message.ndata());
					return false;
				}

				ir->ir_interface = ifindex;
				memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
				continue;
			}
		}
		if (check_inet6_network &&
		    AF_INET6 == ifa->ifa_addr->sa_family &&
/* no specified scope or matching scope */
		    (	0 == sa6_addr.sin6_scope_id ||
			((struct sockaddr_in6*)ifa->ifa_addr)->sin6_scope_id ==
			  sa6_addr.sin6_scope_id)	)
		{
			const struct in6_addr ifaddr =
			  ((struct sockaddr_in6*)ifa->ifa_addr)->sin6_addr;
			const struct in6_addr netmask = ((struct
			  sockaddr_in6*)ifa->ifa_netmask)->sin6_addr;
			struct in6_addr lna;

			if (!inet6Lnaof (&lna, &sa6_addr.sin6_addr, &netmask) &&
				is_in_net6 (&ifaddr, &sa6_addr.sin6_addr, &netmask))
			{
				if (!has_valid_if_name) {
					ZmqPGM_WARN (ZmqPGM_TR(
					  "Skipping matching network device %s that fails "
					  "reverse interface name lookup."), ir->ir_name);
					goto skip_inet_network;
				}
				strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
				ir->ir_flags = ifa->ifa_flags;
				if (ir->ir_flags & IFF_LOOPBACK) {
					ZmqPGM_WARN (ZmqPGM_TR(
					  "Skipping matching loopback network device %s."),
					  ir->ir_name);
					goto skip_inet_network;
				}
				if (!(ir->ir_flags & IFF_MULTICAST)) {
					ZmqPGM_WARN (ZmqPGM_TR(
					  "Skipping matching non-multicast capable network "
					  "device %s."), ir->ir_name);
					goto skip_inet_network;
				}

/* check for multiple interfaces on same network */
				if (interface_matches++) {
					char saddr[INET6_ADDRSTRLEN];
					sockaddrNtop ((struct sockaddr*)&sa6_addr, saddr,
					  sizeof (saddr));
					setError (error,
						       ZmqPGM_ERROR_DOMAIN_IF,
						       ZmqPGM_ERROR_NOTUNIQ,
						       ZmqPGM_TR("Multiple interfaces found with "
							 "network address %s."),
						       saddr);
					freeifaddrs (ifap);
					if (NULL != error)
						ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
						  (*error)->message.ndata());
					return false;
				}

				ir->ir_interface = ifindex;
				memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
				continue;
			}
		}
skip_inet_network:

/* check interface name */
		if (check_ifname)
		{
			if (0 != strcmp (ifname, ifa->ifa_name))
				continue;

/* skip devices that fail reverse name lookup */
			if (!has_valid_if_name)
				continue;
			ir->ir_flags = ifa->ifa_flags;
/* skip loopback and non-multicast capable devices */
			if ((ir->ir_flags & IFF_LOOPBACK) || !(ir->ir_flags & IFF_MULTICAST))
				continue;

			interface_matches++;
			ir->ir_interface = ifindex;
			strncpyS (ir->ir_name, IF_NAMESIZE, ifa->ifa_name, _TRUNCATE);
			if (1 == interface_matches) {
				memcpy (&ir->ir_addr, ifa->ifa_addr, sockaddrLen (ifa->ifa_addr));
			} else {
/* one of many addresses, leave address undetermined. */
				memset (&ir->ir_addr, 0, sizeof (struct sockaddr_storage));
			}
			continue;
		}
	}

	if (0 == interface_matches) {
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     ZmqPGM_ERROR_NODEV,
			     ZmqPGM_TR("No matching non-loopback and multicast capable network "
			       "interface %s%s%s"),
			     ifname ? "\"" : "", ifname ? ifname : "(null)", ifname ? "\"" : "");
		freeifaddrs (ifap);
		if (NULL != error)
			ZmqPGM_LOG_DEBUG ("parse_interface() failed: %s",
			  (*error)->message.ndata());
		return false;
	}

#ifdef IF_DEBUG
	{
		[[maybe_unused]] char s[InterfaceTextSize];
		ZmqPGM_LOG_DEBUG ("parse_interface (\"%s\") evaluted as { %s }.",
			ifname, interface_req_to_string (ir, s, sizeof (s)));
	}
#endif
	freeifaddrs (ifap);
	return true;
}

/* parse one multicast address, conflict resolution of multiple address families of DNS multicast
 * names is
 * deferred to libc.
 *
 * Zone indices are ignored as interface specification is already available.
 *
 * reserved addresses may flag warnings:
 *
 * 224.0.0.0/24 for local network control
 * 224.0.1/24 for internetwork control
 * 169.254.255.255, ff02::1 all local nodes on segment
 * ff02::2 all routers
 * ff05::1 all nodes
 * ff0x::fb multicast DNS
 * ff0x::108 NIS
 * ff05::1:3 DHCP
 *
 * returns TRUE on success, FALSE on error and sets error appropriately.
 */

static
bool
parse_group (
	const int		  family,	/* AF_UNSPEC | AF_INET | AF_INET6 */
	const char*	 __restrict__ group,	/* NULL terminated */
	struct sockaddr* __restrict__ addr,
	  /* pointer to sockaddr_storage for writing */
	Error**	 __restrict__ error
	)
{
/* pre-conditions */
	ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);
	ZmAssert(NULL != group);
	ZmAssert(NULL != addr);

	ZmqPGM_LOG_DEBUG ("parse_group (family:%s group:%s%s%s addr:%p error:%p)",
		familyString (family),
		group ? "\"" : "", group ? group : "(null)", group ? "\"" : "",
		(const void*)addr,
		(const void*)error);

/* strip any square brackets for early IPv6 literal evaluation */
	if (AF_INET != family &&
	    '[' == group[0])
	{
		const size_t grouplen = strlen(group);
		if (']' == group[ grouplen - 1 ]) {
			char literal[1024];
			strncpyS (literal, sizeof (literal), group + 1, grouplen - 2);
			if (inetPton (AF_INET6, literal, &((struct sockaddr_in6*)addr)->sin6_addr)
			  &&
			    IN6_IS_ADDR_MULTICAST(&((struct sockaddr_in6*)addr)->sin6_addr))
			{
				addr->sa_family = AF_INET6;
				((struct sockaddr_in6*)addr)->sin6_port = 0;
				((struct sockaddr_in6*)addr)->sin6_flowinfo = 0;
				((struct sockaddr_in6*)addr)->sin6_scope_id = 0;
#ifdef IF_DEBUG
				{
					char multicast_group[1024];
					if (0 != sockaddrNtop (addr, multicast_group,
					  sizeof (multicast_group)))
						multicast_group[0] = 0;
					ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".",
					  multicast_group);
				}
#endif
				return true;
			}
		}
	}

/* IPv4 address */
	if (AF_INET6 != family &&
	    inetPton (AF_INET, group, &((struct sockaddr_in*)addr)->sin_addr) &&
	    IN_MULTICAST(ZuBE<uint32_t> (((struct sockaddr_in*)addr)->sin_addr.s_addr)))
	{
		addr->sa_family = AF_INET;
#ifdef IF_DEBUG
		{
			char multicast_group[1024];
			if (0 != sockaddrNtop (addr, multicast_group, sizeof (multicast_group)))
				multicast_group[0] = 0;
			ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".", multicast_group);
		}
#endif
		return true;
	}
	if (AF_INET  != family &&
	    inetPton (AF_INET6, group, &((struct sockaddr_in6*)addr)->sin6_addr) &&
	    IN6_IS_ADDR_MULTICAST(&((struct sockaddr_in6*)addr)->sin6_addr))
	{
		addr->sa_family = AF_INET6;
		((struct sockaddr_in6*)addr)->sin6_port = 0;
		((struct sockaddr_in6*)addr)->sin6_flowinfo = 0;
		((struct sockaddr_in6*)addr)->sin6_scope_id = 0;
#ifdef IF_DEBUG
		{
			char multicast_group[1024];
			if (0 != sockaddrNtop (addr, multicast_group, sizeof (multicast_group)))
				multicast_group[0] = 0;
			ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".", multicast_group);
		}
#endif
		return true;
	}

/* NSS network */
	const struct NetEntry* ne = getnetbyname (group);
/* ne::n_net in host byte order */
	if (ne) {
		switch (ne->n_net.ss_family) {
		case AF_INET: {
			struct sockaddr_in sa;
			if (AF_INET6 == family) {
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_NODEV,
					     ZmqPGM_TR("IP address family conflict when "
					       "resolving network name %s%s%s, found IPv4 when "
					       "IPv6 expected."),
					     group ? "\"" : "", group ? group : "(null)", group ?
					       "\"" : "");
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
			memcpy (&sa, &ne->n_net, sizeof (sa));
			if (IN_MULTICAST(sa.sin_addr.s_addr)) {
				addr->sa_family = ne->n_net.ss_family;
				((struct sockaddr_in*)addr)->sin_addr.s_addr =
				  ZuBE<uint32_t> (sa.sin_addr.s_addr);
#ifdef IF_DEBUG
				{
					char multicast_group[1024];
					if (0 != sockaddrNtop (addr, multicast_group,
					  sizeof (multicast_group)))
						multicast_group[0] = 0;
					ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".",
					  multicast_group);
				}
#endif
				return true;
			}
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     ZmqPGM_ERROR_NODEV,
				     ZmqPGM_TR("IP address class conflict when resolving network "
				       "name %s%s%s, expected IPv4 multicast."),
				     group ? "\"" : "", group ? group : "(null)", group ? "\"" :
				       "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
				  (*error)->message.ndata());
			return false;
		}
		case AF_INET6: {
#ifdef HAVE_GETNETENT
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     ZmqPGM_ERROR_NODEV,
				     ZmqPGM_TR("Not configured for IPv6 network name support, "
				       "%s%s%s is an IPv6 network name."),
				     group ? "\"" : "", group ? group : "(null)", group ? "\"" :
				       "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
				  (*error)->message.ndata());
			return false;
#else
			struct sockaddr_in6 sa6;
			if (AF_INET == family) {
				setError (error,
					     ZmqPGM_ERROR_DOMAIN_IF,
					     ZmqPGM_ERROR_NODEV,
					     ZmqPGM_TR("IP address family conflict when "
					       "resolving network name %s%s%s, found IPv6 when "
					       "IPv4 expected."),
					     group ? "\"" : "", group ? group : "(null)", group ?
					       "\"" : "");
				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
					  (*error)->message.ndata());
				return false;
			}
			memcpy (&sa6, &ne->n_net, sizeof (sa6));
			if (IN6_IS_ADDR_MULTICAST(&sa6.sin6_addr)) {
				memcpy (addr, &sa6, sizeof (sa6));
#ifdef IF_DEBUG
				{
					char multicast_group[1024];
					if (0 != sockaddrNtop (addr, multicast_group,
					  sizeof (multicast_group)))
						multicast_group[0] = 0;
					ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".",
					  multicast_group);
				}
#endif
				return true;
			}
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     ZmqPGM_ERROR_NODEV,
				     ZmqPGM_TR("IP address class conflict when resolving network "
				       "name %s%s%s, expected IPv6 multicast."),
				     group ? "\"" : "", group ? group : "(null)", group ? "\"" :
				       "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
				  (*error)->message.ndata());
			return false;
#endif /* HAVE_GETNETENT */
		}
		default:
			setError (error,
				     ZmqPGM_ERROR_DOMAIN_IF,
				     ZmqPGM_ERROR_NODEV,
				     ZmqPGM_TR("Network name resolves to non-internet protocol "
				       "address family %s%s%s"),
				     group ? "\"" : "", group ? group : "(null)", group ? "\"" :
				       "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("parse_group() failed: %s",
				  (*error)->message.ndata());
			return false;
		}
	}

/* lookup group through name service */
	struct addrinfo hints = {
		.ai_flags	= AI_ADDRCONFIG,	/* AI_V4MAPPED is unhelpful */
		.ai_family	= family,
		.ai_socktype	= SOCK_STREAM,		/* not really, SOCK_RAW */
		.ai_protocol	= IPPROTO_TCP,		/* not really, IPPROTO_PGM */
	}, *result, *res;

	const int eai = getaddrinfo (group, NULL, &hints, &result);
	if (0 != eai) {
		char errbuf[1024];
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromEaiErrno (eai, errno),
			     ZmqPGM_TR("Resolving receive group: %s(%d)"),
			     gaiStrerrorS (errbuf, sizeof (errbuf), eai),
			     eai);
		if (NULL != error)
			ZmqPGM_LOG_DEBUG ("parse_group() failed: %s", (*error)->message.ndata());
		return false;
	}

/* NB: getaddrinfo may return multiple addresses, one per interface & family, only the first
 * return result is used.  The sorting order of the list defined by RFC 3484 and /etc/gai.conf
 */
	for (res = result; NULL != res; res = res->ai_next)
	{
		if ((AF_INET6 != family && IN_MULTICAST(ZuBE<uint32_t> (((const struct
		  sockaddr_in*)res->ai_addr)->sin_addr.s_addr))) ||
		    (AF_INET  != family && IN6_IS_ADDR_MULTICAST(&((struct
		      sockaddr_in6*)res->ai_addr)->sin6_addr)))
		{
/* return first multicast result */
			memcpy (addr, res->ai_addr, res->ai_addrlen);
			freeaddrinfo (result);
#ifdef IF_DEBUG
			{
				char multicast_group[1024];
				if (0 != sockaddrNtop (addr, multicast_group,
				  sizeof (multicast_group)))
					multicast_group[0] = 0;
				ZmqPGM_LOG_DEBUG ("parse_group() evaluated as \"%s\".",
				  multicast_group);
			}
#endif
			return true;
		}
	}

	setError (error,
		     ZmqPGM_ERROR_DOMAIN_IF,
		     ZmqPGM_ERROR_INVAL,
		     ZmqPGM_TR("Unresolvable receive group %s%s%s"),
		     group ? "\"" : "", group ? group : "(null)", group ? "\"" : "");
	freeaddrinfo (result);
	if (NULL != error)
		ZmqPGM_LOG_DEBUG ("parse_group() failed: %s", (*error)->message.ndata());
	return false;
}

/* parse an interface entity from a network parameter.
 *
 * family can be unspecified - AF_UNSPEC, can return interfaces with the unspecified
 * address family
 *
 * examples:  "eth0"
 * 	      "hme0,hme1"
 * 	      "qe0,qe1,qe2"
 * 	      "qe0,qe2,qe2"	=> valid even though duplicate interface name
 *
 * returns TRUE on success with device_list containing double linked list of devices as
 * sockaddr/idx pairs.  returns FALSE on error, including multiple matching adapters.
 *
 * memory ownership of linked list is passed to caller and must be freed with pgm_free
 * and the pgm_list_free* api.
 */

// Preserve empty comma-delimited fields and the legacy ten-field limit.
static ZuArray<ZuCSpan, 10> groupTokens(ZuCSpan rest)
{
	ZuArray<ZuCSpan, 10> tokens;
	if (!rest) return tokens;
	while (tokens.length() < 9) {
		auto size = rest.length();
		auto field = ZuTokenizer::Delimited<','>::next(rest);
		tokens.push(field);
		if (field.length() == size) return tokens;
		if (!rest) break;
	}
	tokens.push(rest);
	return tokens;
}

static bool
parse_interface_entity(int family, const char* entity, Interfaces& interfaces, Error** error)
{
	ZmAssert(!interfaces);
	if (!entity) {
		InterfaceSpec ir{};
		ir.ir_addr.ss_family = family;
		interfaces.push(ir);
		return true;
	}

	for (auto field : groupTokens(ZuCSpan{entity, strlen(entity)})) {
		ZtString<> token = field;
		InterfaceSpec ir{};
		Error* parseError = nullptr;
		if (!parse_interface(family, token, &ir, &parseError)) {
			if (!parseError || parseError->code != ZmqPGM_ERROR_NOTUNIQ) {
				propagateError(error, parseError);
				interfaces.clear();
				return false;
			}
			ir.ir_addr.ss_family = AF_UNSPEC;
			errorFree(parseError);
		}
		interfaces.push(ir);
	}
	return true;
}

/* With type-punning safe code copy the default multicast group into the provided
 * sockaddr pointer.  The compiler will clean up the redundancy.
 */
static
bool
set_default_multicast_group (
	int family,
	struct sockaddr* sa
	)
{
	switch (family) {
	case AF_INET6: {
		struct sockaddr_in6 s6;
		memset (&s6, 0, sizeof (s6));
		memcpy (&s6.sin6_addr, &if6_default_group_addr, sizeof (if6_default_group_addr));
		memcpy (sa, &s6, sizeof (s6));
		break;
	}

	case AF_INET: {
		struct sockaddr_in s4;
		memset (&s4, 0, sizeof (s4));
		s4.sin_addr.s_addr = ZuBE<uint32_t> (IF_DEFAULT_GROUP);
		memcpy (sa, &s4, sizeof (s4));
		break;
	}

	default:
		return false;
	}

	sa->sa_family = family;
	return true;
}

/* Given an entity parameter, attempt to resolve into a list of multicast groups.  Resolution
 * may fail without knowing a preferred address family.
 */

static
bool
resolve_af_from_entity (
	const char* __restrict__ entity,
	int* address_family
	)
{
	struct sockaddr_storage ss;
	for (auto field : groupTokens(ZuCSpan{entity, entity ? strlen(entity) : 0})) {
		ZtString<> token = field;
		if (parse_group (AF_UNSPEC, token, (struct sockaddr*)&ss,
		  NULL /* ignore error */))
		{

			*address_family = ss.ss_family;
			return true;
		}
	}

	return false;
}

/* Resolve an entity parameter into a list of gsr entries by the specified
 * address family and interface.
 */

static bool
resolve_gsr_from_entity(int family, const char* entity, Groups& groups, Error** error)
{
	for (auto field : groupTokens(ZuCSpan{entity, entity ? strlen(entity) : 0})) {
		ZtString<> token = field;
		GroupSourceReq group{};
		auto address = reinterpret_cast<sockaddr*>(&group.gsr_group);
		if (!parse_group(family, token, address, error)) return false;
		memcpy(&group.gsr_source, &group.gsr_group, sockaddrLen(address));
		groups.push(group);
	}
	return true;
}

static void
bind_gsr_to_interface(Groups& groups, const InterfaceSpec& ir)
{
	for (auto& group : groups) {
		group.gsr_interface = ir.ir_interface;
		memcpy(&group.gsr_addr, &ir.ir_addr,
			sockaddrLen(reinterpret_cast<const sockaddr*>(&ir.ir_addr)));
	}
}

static auto describeGroups(const Groups& groups)
{
	ZtString<ZtStringHeapID<"Zmq.PGM.GroupText">> result;
	for (const auto& group : groups) {
		char text[1024];
		gsrToString(&group, text, sizeof(text));
		if (result) result << ", ";
		result << "{ " << text << " }";
	}
	return result;
}

/* given an interface resolve the intended address family.
 */

static
bool
resolve_af_from_interface (
	const struct InterfaceSpec* ir,
	int* address_family
	)
{
	if (AF_UNSPEC == ir->ir_addr.ss_family)
	{
		return false;
	}
	else
	{
		*address_family = ir->ir_addr.ss_family;
		return true;
	}
}

/* determine preferred address family from the primary node address, likely to be IPv6 unless
 * disabled.
 */

static
bool
resolve_af_from_node (
	int* address_family,
	Error** __restrict__	error
	)
{
	struct sockaddr_storage addr;
	if (!getMulticastEnabledNodeAddr (AF_UNSPEC, (struct sockaddr*)&addr, sizeof(addr),
	  error))
	{
		prefixError (error,
				ZmqPGM_TR("Node primary node address family cannot be "
				  "determined: "));
		if (NULL != error)
			ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
			  (*error)->message.ndata());
		return false;
	}
	else
	{
		ZmqPGM_LOG_DEBUG ("Node primary node address family detected as %s.",
		  familyString (addr.ss_family));
		*address_family = addr.ss_family;
		return true;
	}
}

/* resolve a non-unique interface decl using an address family, an empty decl
 * defaults to the node primary multicast-capable address.
 */

static
bool
resolve_interface (
	const int		address_family,
	struct InterfaceSpec*	ir,
	Error** __restrict__	error
	)
{
	if (0 == ir->ir_name[0])
	{
		ZmqPGM_LOG_DEBUG ("Interface is not specified, defaulting to node address.");
		struct sockaddr_storage addr;
		if (!getMulticastEnabledNodeAddr (address_family, (struct sockaddr*)&addr,
		  sizeof(addr), error))
		{
			prefixError (error,
					ZmqPGM_TR("Node primary node address cannot be "
					  "determined: "));
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
				  (*error)->message.ndata());
		}
		else
		{
			{
				char s[INET6_ADDRSTRLEN];
				if (0 != sockaddrNtop ((struct sockaddr*)&addr, s, sizeof(s)))
					s[0] = 0;
				ZmqPGM_LOG_DEBUG ("Node primary node address detected as \"%s\".",
				  s);
			}
			ir->ir_interface = sockaddrScopeId ((struct sockaddr*)&addr);
			memcpy (&ir->ir_addr, &addr, sockaddrLen ((struct sockaddr*)&addr));
			return true;
		}
	}
	else
	{
		ZmqPGM_LOG_DEBUG
		  ("Resolving interface \"%s\" with node address multicast group family %s.",
			ir->ir_name,
			familyString (address_family));
		struct InterfaceSpec resolved_interface;
		if (!parse_interface (address_family, ir->ir_name, &resolved_interface, error))
		{
			prefixError (error,
					ZmqPGM_TR("Unique address cannot be determined for "
					  "interface %s%s%s: "),
					ir->ir_name[0] ? "\"" : "", ir->ir_name[0] ? ir->ir_name :
					  "(null)", ir->ir_name[0] ? "\"" : "");
			if (NULL != error)
				ZmqPGM_LOG_DEBUG ("resolve_interface() failed: %s",
				  (*error)->message.ndata());
		}
		else
		{
			{
				char s[INET6_ADDRSTRLEN];
				if (0 != sockaddrNtop ((struct
				  sockaddr*)&resolved_interface.ir_addr, s, sizeof(s)))
					s[0] = 0;
				ZmqPGM_LOG_DEBUG ("Interface \"%s\" detected as \"%s\".",
				  ir->ir_name[0] ? ir->ir_name : "", s);
			}
			ir->ir_interface = resolved_interface.ir_interface;
			memcpy (&ir->ir_addr, &resolved_interface.ir_addr,
			  sockaddrLen ((struct sockaddr*)&resolved_interface.ir_addr));
			return true;
		}
	}

	return false;
}

/* parse a receive multicast group entity.  can contain more than one multicast group to
 * support asymmetric fan-out.
 *
 * if group is ambiguous, i.e. empty or a name mapping then the address family of the matching
 * interface is queried.  if the interface is also ambiguous, i.e. empty interface and receive
 * group
 * then the hostname will be used to determine the default node address family.  if the hosts
 * node name resolves both IPv4 and IPv6 address families then the first matching value is taken.
 *
 * e.g. "239.192.0.1"
 * 	"239.192.0.100,239.192.0.101"
 *
 * unspecified address family interfaces are forced to AF_INET or AF_INET6.
 *
 * returns TRUE on success, returns FALSE on error and sets error appropriately.
 */

static
bool
parse_receive_entity (
	int			family,		/* AF_UNSPEC | AF_INET | AF_INET6 */
	const char*   __restrict__	entity,		/* NULL terminated */
	Interfaces&		interface_list,
	Groups&			recv_list,
	Error** __restrict__	error
	)
{
/* pre-conditions */
	ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);

	ZmAssert(!recv_list);

	ZmqPGM_LOG_DEBUG
	  ("parse_receive_entity (family:%s entity:%s%s%s interface_list:%p recv_list:%p "
	  "error:%p)",
		familyString (family),
		entity ? "\"":"", entity ? entity : "(null)", entity ? "\"":"",
		(const void*)&interface_list,
		(const void*)&recv_list,
		(const void*)error);

/* resolve address family from given parameters. */
	if (AF_UNSPEC == family) {
		if (!resolve_af_from_entity (entity, &family)) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Cannot resolve address family from entity parameter \"%s\".", entity ?
			  entity : "");
		} else {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Resolved entity parameter \"%s\" as %s.",
				entity ? entity : "",
				familyString (family));
		}
	}
	if (AF_UNSPEC == family) {
		auto ir = &interface_list[0];
		if (!resolve_af_from_interface (ir, &family)) {
			[[maybe_unused]] char s[InterfaceTextSize];
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Cannot resolve address family from interface parameter { %s }.",
				interface_req_to_string (ir, s, sizeof (s)));
		} else {
			[[maybe_unused]] char s[InterfaceTextSize];
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Resolved interface parameter as { %s }.",
				interface_req_to_string (ir, s, sizeof (s)));
		}
	}
/* final attempt defaulting to the primary node address. */
	if (AF_UNSPEC == family) {
		if (!resolve_af_from_node (&family, error)) {
			prefixError (error,
					ZmqPGM_TR("Node primary address family cannot be "
					  "determined: "));
			return false;
		} else {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Resolved primary node as %s.",
				familyString (family));
		}
	}

/* if the interface in the network parameter is non-unique */
	if (AF_UNSPEC == interface_list[0].ir_addr.ss_family) {
		if (!resolve_interface (family, &interface_list[0], error)) {
			prefixError (error,
					ZmqPGM_TR("Cannot resolve interface: "));
			return false;
		} else {
			[[maybe_unused]] char s[InterfaceTextSize];
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Resolved interface as { %s }.",
				interface_req_to_string (&interface_list[0], s, sizeof (s)));
		}
	}

	if (NULL == entity) {
		GroupSourceReq group{};
		auto* gsr = &group;
		gsr->gsr_interface = interface_list[0].ir_interface;
		if (!set_default_multicast_group (family, (struct sockaddr*)&gsr->gsr_group)) {
			setError (error,
					ZmqPGM_ERROR_DOMAIN_IF,
					ZmqPGM_ERROR_INVAL,
					ZmqPGM_TR("Invalid address family %d"),
					family);
			return false;
		} else {
			char s[INET6_ADDRSTRLEN];
			if (0 != sockaddrNtop ((struct sockaddr*)&gsr->gsr_group, s, sizeof (s)))
				s[0] = 0;
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION,
			  "Setting default multicast group \"%s\".", s);
		}
/* ASM: source = group */
		memcpy (&gsr->gsr_source, &gsr->gsr_group, sockaddrLen ((struct
		  sockaddr*)&gsr->gsr_group));
		recv_list.push(group);
	} else {
		if (!resolve_gsr_from_entity (family, entity, recv_list, error)) {
			prefixError (error,
					ZmqPGM_TR("Cannot resolve entity: "));
			return false;
		}
		ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_CONFIGURATION, "Resolved entity \"%s\" to [%s].",
			entity, static_cast<const char*>(describeGroups(recv_list)));
	}

	bind_gsr_to_interface(recv_list, interface_list[0]);

	return true;
}

static
bool
parse_send_entity (
	int			family,		/* AF_UNSPEC | AF_INET | AF_INET6 */
	const char*   __restrict__	entity,		/* null = empty entity */
	Interfaces&		interface_list,
	Groups&			recv_list,
	Groups&			send_list,
	Error** __restrict__	error
	)
{
/* pre-conditions */
	ZmAssert(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family);

	ZmAssert(recv_list);

	ZmAssert(!send_list);

	ZmqPGM_LOG_DEBUG
	  ("parse_send_entity (family:%s entity:%s%s%s interface_list:%p recv_list:%p "
	  "send_list:%p error:%p)",
		familyString (family),
		entity ? "\"":"", entity ? entity : "(null)", entity ? "\"":"",
		(const void*)&interface_list,
		(const void*)&recv_list,
		(const void*)&send_list,
		(const void*)error);

	GroupSourceReq group{};
	auto* send_gsr = &group;
	const struct InterfaceSpec* primary_interface = &interface_list[0];

	if (!entity) {
		send_list.push(recv_list[0]);
		return true;
	}

/* default send object */
	send_gsr->gsr_interface = primary_interface->ir_interface;
	memcpy (&send_gsr->gsr_addr, &primary_interface->ir_addr,
	  sockaddrLen ((const struct sockaddr*)&primary_interface->ir_addr));
	if (!parse_group (family, entity, (struct sockaddr*)&send_gsr->gsr_group, error))
	{
		prefixError (error,
				ZmqPGM_TR("Unresolvable send entity %s%s%s: "),
				entity ? "\"":"", entity ? entity : "(null)", entity ? "\"":"");

		if (NULL != error)
			ZmqPGM_LOG_DEBUG ("parse_send_entity() failed: %s",
			  (*error)->message.ndata());
		return false;
	}

/* check if we can now resolve the source interface by address family of the send group */
	if (AF_UNSPEC == primary_interface->ir_addr.ss_family)
	{
		if (primary_interface->ir_name[0] != '\0')
		{
			struct InterfaceSpec ir;
			if (!parse_interface (send_gsr->gsr_group.ss_family,
			  primary_interface->ir_name, &ir, error))
			{
				prefixError (error,
						ZmqPGM_TR("Unique address cannot be determined "
						  "for interface %s%s%s: "),
						primary_interface->ir_name[0] ? "\"":
						  "", primary_interface->ir_name[0] ?
						  primary_interface->ir_name :
						  "(null)",
						primary_interface->ir_name[0] ? "\"" : "");

				if (NULL != error)
					ZmqPGM_LOG_DEBUG ("parse_send_entity() failed: %s",
					  (*error)->message.ndata());
				return false;
			}

			send_gsr->gsr_interface = ir.ir_interface;
			((struct sockaddr_in6*)&send_gsr->gsr_group)->sin6_scope_id =
			  sockaddrScopeId ((struct sockaddr*)&ir.ir_addr);
			memcpy (&send_gsr->gsr_addr, &ir.ir_addr,
			  sockaddrLen ((struct sockaddr*)&ir.ir_addr));
		}
	}

/* ASM: source = group */
	memcpy (&send_gsr->gsr_source, &send_gsr->gsr_group, sockaddrLen ((struct
	  sockaddr*)&send_gsr->gsr_group));

/* scoped multicast groups are invalid on Windows */
#ifdef _WIN32
	if (AF_INET6 == send_gsr->gsr_group.ss_family) {
		((struct sockaddr_in6*)&send_gsr->gsr_group)->sin6_scope_id = 0;
	}
#endif

	send_list.push(group);
	ZmqPGM_LOG_DEBUG("parse_send_entity() evaluated as [%s].",
		static_cast<const char*>(describeGroups(send_list)));
	return true;
}

/* parse network parameter
 *
 * interface list; receive multicast group list; send multicast group
 */

#define IS_HOSTNAME(x) ( 				/* RFC 952 */ \
				isalnum(x) || \
				((x) == '-') || \
				((x) == '.') \
			)
#define IS_IP(x) ( \
				isdigit(x) || \
				((x) == '.') || \
				((x) == '/') \
			)
#define IS_IP6(x) ( \
				isxdigit(x) || \
				((x) == ':') || \
				((x) == '/') || \
				((x) == '.') || \
				((x) == '[') || \
				((x) == ']') \
			)
/* e.g. fe80::1%eth0.620    vlan tag,
 *      fe80::1%eth0:0      IP alias
 *      fe80::1%qe0_0       Solaris link name
 *
 * The Linux kernel generally doesn't care too much, but everything else falls apart with
 * random characters in interface names.  Hyphen is a popular problematic character.
 */
#define IS_IP6_WITH_ZONE(x) ( \
				IS_IP6(x) || \
				((x) == '%') || \
				isalpha(x) || \
				((x) == '_') \
			    )
#define IS_NETPARAM(x) ( \
				((x) == ',') || \
				((x) == ';') \
			)

static inline
bool
is_network_char (
	const int		family,
	const char		c
	)
{
	if (IS_HOSTNAME(c) ||
	    (AF_INET == family && IS_IP(c)) ||
	    ((AF_INET6 == family || AF_UNSPEC == family) && IS_IP6_WITH_ZONE(c)) ||
	    IS_NETPARAM(c))
		return true;
	else
		return false;
}

static
bool
network_parse (
	const char*   __restrict__	network,		/* NULL terminated */
	int			family,			/* AF_UNSPEC | AF_INET | AF_INET6 */
	Groups&			recv_list,
	Groups&			send_list,
	Error** __restrict__	error
	)
{
	enum { ENTITY_INTERFACE, ENTITY_RECEIVE, ENTITY_SEND, ENTITY_ERROR };
	int ec = ENTITY_INTERFACE;
	Interfaces source_list;
	Error* sub_error = NULL;

/* pre-conditions */
	ZmAssert(NULL != network);
	ZmAssert(AF_UNSPEC == family || AF_INET == family || AF_INET6 == family);



	ZmqPGM_LOG_DEBUG
	  ("network_parse (network:%s%s%s family:%s recv_list:%p send_list:%p error:%p)",
		network ? "\"" : "", network ? network : "(null)", network ? "\"" : "",
		familyString (family),
		(const void*) &recv_list,
		(const void*) &send_list,
		(const void*)error);

	ZuCSpan remaining{network, strlen(network)};
	while (remaining) {
		auto field = ZuTokenizer::Delimited<';'>::next(remaining);
		for (unsigned char byte : field) {
			if (is_network_char(family, byte)) continue;
			setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
				ZmqPGM_TR("'%c' is not a valid character."), byte);
			goto free_lists;
		}
		ZtString<> token = field;
		const char* entity = field ? static_cast<const char*>(token) : nullptr;
		switch (ec++) {
		case ENTITY_INTERFACE:
			if (parse_interface_entity (family, entity, source_list, &sub_error))
				break;
			if (!(sub_error && ZmqPGM_ERROR_XDEV == sub_error->code))
			{
/* fall through on multicast */
				if (!(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
				{
					propagateError (error, sub_error);
					goto free_lists;
				}
				clearError (&sub_error);

/* FIXME: too many interfaces */
				if (source_list.length() > 1) {
					setError (error,
						     ZmqPGM_ERROR_DOMAIN_IF,
						     ZmqPGM_ERROR_INVAL,
						     ZmqPGM_TR("Send group list contains more "
						       "than one entity."));
					goto free_lists;
				}
				break;
			}
			clearError (&sub_error);
			source_list.clear();
			if (!parse_interface_entity (family, NULL, source_list, &sub_error) &&
			    !(sub_error && ZmqPGM_ERROR_NOTUNIQ == sub_error->code))
			{
				propagateError (error, sub_error);
				goto free_lists;
			}
			ec++;
			/* fallthrough */

		case ENTITY_RECEIVE:
			if (!parse_receive_entity (family, entity, source_list, recv_list, error))
				goto free_lists;
			break;

		case ENTITY_SEND:
			if (!parse_send_entity (family, entity, source_list, recv_list, send_list,
			  error))
				goto free_lists;
			break;

		default:
			setError(error, ZmqPGM_ERROR_DOMAIN_IF, ZmqPGM_ERROR_INVAL,
				ZmqPGM_TR("Network contains more than three entities."));
			goto free_lists;
		}
	}

	while (ec <= ENTITY_SEND)
	{
		switch (ec++) {
		case ENTITY_INTERFACE:
			if (!parse_interface_entity (family, NULL, source_list, error))
				goto free_lists;
			break;

		case ENTITY_RECEIVE:
			if (!parse_receive_entity (family, NULL, source_list, recv_list, error))
				goto free_lists;
			break;

		case ENTITY_SEND:
			if (!parse_send_entity (family, NULL, source_list, recv_list, send_list,
			  error))
				goto free_lists;
			break;

		default:
			ZmAssert(false);
			break;
		}
	}

	if (source_list.length() > 1)
		goto free_lists;

/* cleanup source interface list */
	source_list.clear();

	return true;

free_lists:
	source_list.clear();
	recv_list.clear();
	send_list.clear();
	return false;
}

/* create pgm_group_source_req as used by pgm_transport_create which specify port, address &
 * interface.
 * gsr_source is copied from gsr_group for ASM, caller needs to populate gsr_source for SSM.
 *
 * returns TRUE on success, returns FALSE on error and sets error appropriately.
 */

bool
getAddrInfo (
	const char*			   __restrict__ network,
	const struct AddrInfo* const __restrict__ hints,
	struct AddrInfo**		   __restrict__ res,
	Error**			   __restrict__ error
	)
{
	struct AddrInfo* ai;
	const int family = hints ? hints->ai_family : AF_UNSPEC;
	Groups recv_list;
	Groups send_list;

	if (!(NULL != network)) return false;
	if (!(AF_UNSPEC == family || AF_INET == family || AF_INET6 == family)) return false;
	if (!(NULL != res)) return false;

	if (hints) {
		ZmqPGM_LOG_DEBUG
		  ("pgm_getaddrinfo (network:%s%s%s hints: {family:%s} res:%p error:%p)",
			network ? "\"" : "", network ? network : "(null)", network ? "\"" : "",
			familyString (family),
			(const void*)res,
			(const void*)error);
	} else {
		ZmqPGM_LOG_DEBUG ("pgm_getaddrinfo (network:%s%s%s hints:%p res:%p error:%p)",
			network ? "\"" : "", network ? network : "(null)", network ? "\"" : "",
			(const void*)hints,
			(const void*)res,
			(const void*)error);
	}

	if (!network_parse (network, family, recv_list, send_list, error))
		return false;
	ai = new AddrInfo{};
	ai->recvGroups = ZuMv(recv_list);
	ai->sendGroups = ZuMv(send_list);
	*res = ai;
	return true;
}

void
freeAddrInfo (
	struct AddrInfo*	res
	)
{
	delete res;
}

/* eof */

} // namespace Zmq::PGMImpl

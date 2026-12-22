/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Portable function to return the nodes IP address.  IPv6 addressing
 * is often complicated on dual-stack machines that are configured to
 * only resolve an IPv4 address against the node name.  In such
 * circumstances the primary IPv6 for the interface with that IPv4
 * address is taken as the node address.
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
#include <errno.h>
#ifndef _WIN32
#ifdef _AIX
#   define IP_MULTICAST
#   define _USE_IRS
#endif
#	include <netdb.h>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define GETNODEADDR_DEBUG


/* globals */


/* return node addresses, similar to getaddrinfo('..localmachine") on Win2003.
 *
 * returns TRUE on success, returns FALSE on failure.
 */

bool
getnodeaddr (
	const sa_family_t	   family,
	  /* requested address family, AF_INET, AF_INET6, or AF_UNSPEC */
	struct addrinfo** __restrict__ res,		/* return list of addresses */
	Error**	  __restrict__ error
	)
{
	struct addrinfo* na;
	size_t na_len = 0;

	if (!(AF_INET == family || AF_INET6 == family || AF_UNSPEC == family)) return false;
	if (!(NULL != res)) return false;
	ZmqPGM_LOG_DEBUG ("pgm_getnodeaddr (family:%s res:%p error:%p)",
		familyString (family), (const void*)res, (const void*)error);

	char hostname[NI_MAXHOST];
	struct hostent* he;

	if (0 != gethostname (hostname, sizeof (hostname))) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		char errbuf[1024];
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromSocketErrno (save_errno),
			     ZmqPGM_TR("Resolving hostname: %s"),
			     sockStrerrorS (errbuf, sizeof (errbuf), save_errno)
				);
		return false;
	}
	hostname[NI_MAXHOST - 1] = '\0';
#ifdef GETNODEADDR_DEBUG
	ZmqPGM_LOG_DEBUG("Hostname discovered as \"%s\"", hostname);
#endif

	struct addrinfo hints = {
		.ai_flags	= AI_ADDRCONFIG,
		.ai_family	= family,
		.ai_socktype	= SOCK_STREAM,		/* not really */
		.ai_protocol	= IPPROTO_TCP,		/* not really */
	}, *result, *ai;

	int e = getaddrinfo (hostname, NULL, &hints, &result);
	if (0 == e) {
/* NB: getaddrinfo may return multiple addresses, the sorting order of the
 * list defined by RFC 3484 and /etc/gai.conf
 */
		for (ai = result; NULL != ai; ai = ai->ai_next)
		{
			if (!(AF_INET == ai->ai_family || AF_INET6 == ai->ai_family))
				continue;
			if (NULL == ai->ai_addr || 0 == ai->ai_addrlen)
				continue;
			na_len += sizeof (struct addrinfo) + ai->ai_addrlen;
		}

		na = static_cast<struct addrinfo*>(memAllocZero (na_len));
		char* p = (char*)na;	/* point to start of block */

		for (ai = result; NULL != ai; ai = ai->ai_next)
		{
			if (!(AF_INET == ai->ai_family || AF_INET6 == ai->ai_family))
				continue;
			if (NULL == ai->ai_addr || 0 == ai->ai_addrlen)
				continue;
			struct addrinfo* t = (struct addrinfo*)(p);
			p += sizeof (struct addrinfo);
			memcpy (p, ai->ai_addr, ai->ai_addrlen);
			t->ai_family	= ai->ai_family;
			t->ai_addrlen	= ai->ai_addrlen;
			t->ai_addr	= (struct sockaddr*)p;
			p += ai->ai_addrlen;
			t->ai_next	= (NULL == ai->ai_next) ? NULL : (struct addrinfo*)p;
		}
		freeaddrinfo (result);
		*res = na;
#ifdef GETNODEADDR_DEBUG
		{
			char list[1024], s[INET6_ADDRSTRLEN];
			list[0] = 0;
			for (ai = na; NULL != ai; ai = ai->ai_next) {
				if (0 == sockaddrNtop (ai->ai_addr, s, sizeof (s))) {
					if (ai != na) strcat (list, ", ");
					strcat (list, s);
				}
			}
			ZmqPGM_LOG_DEBUG("Hostname resolved as %s", list);
		}
#endif
		return true;
	} else if (EAI_NONAME != e) {
		char errbuf[1024];
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromEaiErrno (e, errno),
			     ZmqPGM_TR("Resolving hostname address: %s"),
			     gaiStrerrorS (errbuf, sizeof (errbuf), e));
#ifdef GETNODEADDR_DEBUG
		if (NULL != error)
			ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
			  (*error)->message.ndata());
#endif
		return false;
	} else if (AF_UNSPEC == family) {
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     ZmqPGM_ERROR_NONAME,
			     ZmqPGM_TR("Resolving hostname address family."));
#ifdef GETNODEADDR_DEBUG
		if (NULL != error)
			ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
			  (*error)->message.ndata());
#endif
		return false;
	}

/* Common case a dual stack host has incorrect IPv6 configuration, i.e.
 * hostname is only IPv4 and despite one or more IPv6 addresses.  Workaround
 * for this case is to resolve the IPv4 hostname, find the matching interface
 * and from that interface find an active IPv6 address taking global scope as
 * preference over link scoped addresses.
 */
	he = gethostbyname (hostname);
	if (NULL == he) {
		setError (error,
			     ZmqPGM_ERROR_DOMAIN_IF,
			     errorFromHErrno (h_errno),
#ifndef _WIN32
			     ZmqPGM_TR("Resolving IPv4 hostname address: %s"),
			     hstrerror (h_errno)
#else
			     ZmqPGM_TR("Resolving IPv4 hostname address: %s"),
			     wsastrerror (WSAGetLastError())
#endif
				);
#ifdef GETNODEADDR_DEBUG
		if (NULL != error)
			ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
			  (*error)->message.ndata());
#endif
		return false;
	}

	struct IfAddrs *ifap, *ifa, *ifa6;
	if (!getIfAddrs (&ifap, error)) {
		prefixError (error,
			     ZmqPGM_TR("Enumerating network interfaces: "));
#ifdef GETNODEADDR_DEBUG
		if (NULL != error)
			ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s",
			  (*error)->message.ndata());
#endif
		return false;
	}

/* hunt for IPv4 interface */
	for (ifa = ifap; ifa; ifa = ifa->ifa_next)
	{
		if (NULL == ifa->ifa_addr ||
		    AF_INET != ifa->ifa_addr->sa_family)
			continue;
		if (((struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr == ((struct in_addr*)(
		  he->h_addr_list[0]))->s_addr)
		{
			goto ipv4_found;
		}
	}
	freeifaddrs (ifap);
	setError (error,
		     ZmqPGM_ERROR_DOMAIN_IF,
		     ZmqPGM_ERROR_NONET,
		     ZmqPGM_TR("Discovering primary IPv4 network interface."));
#ifdef GETNODEADDR_DEBUG
	if (NULL != error)
		ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
#endif
	return false;
ipv4_found:

/* hunt for IPv6 interface */
	for (ifa6 = ifap; ifa6; ifa6 = ifa6->ifa_next)
	{
		if (AF_INET6 != ifa6->ifa_addr->sa_family)
			continue;
		if (0 == strcmp (ifa->ifa_name, ifa6->ifa_name))
		{
			goto ipv6_found;
		}
	}
	freeifaddrs (ifap);
	setError (error,
		     ZmqPGM_ERROR_DOMAIN_IF,
		     ZmqPGM_ERROR_NONET,
		     ZmqPGM_TR("Discovering primary IPv6 network interface."));
#ifdef GETNODEADDR_DEBUG
	if (NULL != error)
		ZmqPGM_LOG_DEBUG("pgm_getnodeaddr() failed: %s", (*error)->message.ndata());
#endif
	return false;
ipv6_found:

	na_len = sizeof (struct addrinfo) + sockaddrLen (ifa6->ifa_addr);
	na = static_cast<struct addrinfo*>(memAllocZero (na_len));
	na->ai_family	= AF_INET6;
	na->ai_addrlen	= sockaddrLen (ifa6->ifa_addr);
	na->ai_addr	= (struct sockaddr*)((char*)na + sizeof (struct addrinfo));
	memcpy (na->ai_addr, ifa6->ifa_addr, na->ai_addrlen);
	freeifaddrs (ifap);
	*res = na;
	return true;
}

void
freenodeaddr (
	struct addrinfo*	res
	)
{
	memFree (res);
}

/* pick a node address that supports mulitcast traffic iff more than one
 * address exists.
 */

bool
getMulticastEnabledNodeAddr (
	const sa_family_t	   family,
	  /* requested address family, AF_INET, AF_INET6, or AF_UNSPEC */
	struct sockaddr*  __restrict__ addr,
	const socklen_t		   cnt,		/* size of address pointed to by addr */
	Error**	  __restrict__ error
	)
{
	struct addrinfo *result, *res;
	struct IfAddrs *ifap, *ifa;

	if (!getnodeaddr (family, &result, error)) {
		prefixError (error,
				ZmqPGM_TR("Enumerating node address: "));
		return false;
	}
/* iff one address return that independent of multicast support */
	if (NULL == result->ai_next) {
		if (!(cnt >= (socklen_t)result->ai_addrlen)) return false;
		memcpy (addr, result->ai_addr, result->ai_addrlen);
		freenodeaddr (result);
		return true;
	}
	if (!getIfAddrs (&ifap, error)) {
		prefixError (error,
				ZmqPGM_TR("Enumerating network interfaces: "));
		return false;
	}

	for (res = result; NULL != res; res = res->ai_next)
	{
/* for each node address find matching interface and test flags */
		for (ifa = ifap; ifa; ifa = ifa->ifa_next)
		{
			if (NULL == ifa->ifa_addr ||
			    0 != sockaddrCmp (ifa->ifa_addr, res->ai_addr))
				continue;
			if (ifa->ifa_flags & IFF_MULTICAST) {
				if (!(cnt >= (socklen_t)res->ai_addrlen)) return false;
				memcpy (addr, res->ai_addr, res->ai_addrlen);
				freenodeaddr (result);
				return true;
			} else
				break;
		}

/* use last address as fallback */
		if (NULL == res->ai_next) {
			if (!(cnt >= (socklen_t)res->ai_addrlen)) return false;
			memcpy (addr, res->ai_addr, res->ai_addrlen);
			freenodeaddr (result);
			return true;
		}
	}

	freeifaddrs (ifap);
	freenodeaddr (result);
	return false;
}

/* eof */

} // namespace Zmq::PGMImpl

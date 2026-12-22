/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * portable implementations of inet_network and inet_network6.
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
#include <zof/Zu_aton.hh>

#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define INET_NETWORK_DEBUG

/* locals */

static bool
scanPrefix(const char* text, unsigned max, unsigned& value)
{
	while (*text == '0') ++text;
	const auto span = ZuCSpan(text, strlen(text));
	if (!span || span.length() > 3 || span[0] < '1' || span[0] > '9') return false;
	return Zu_nscan<>::atou(value, span.data(), span.length()) == span.length() &&
		value && value <= max;
}

static uint32_t cidr_to_netmask (const unsigned) ;


/* calculate IPv4 netmask from network size, returns address in
 * host byte order.
 */

static
uint32_t
cidr_to_netmask (
	const unsigned	cidr
	)
{
	return cidr ? UINT32_MAX << (32 - cidr) : 0;
}


/* Converts a numbers-and-dots notation string into a network number in
 * host order.
 * Note parameters and return value differs from inet_network().  This
 * function will not interpret octal numbers, preceeded with a 0, or
 * hexadecimal numbers, preceeded by 0x.
 *
 * 127		=> 127.0.0.0
 * 127.1/8	=> 127.0.0.0	-- 127.1.0.0
 *                                 inet_addr() would be 127.0.0.1
 *                                 inet_network() would be 0.0.127.1
 *
 * returns 0 on success, returns -1 on invalid address.
 */

int					/* return type to match inet_network() */
inetNetwork (
	const char*	__restrict__ s,
	struct in_addr*	__restrict__ in
	)
{
	const char	*p = s;
	unsigned	 val = 0;
	int		 shift = 24;

	if (!(NULL != s)) return -1;
	if (!(NULL != in)) return -1;

	ZmqPGM_LOG_DEBUG ("pgm_inet_network (s:\"%s\" in:%p)",
		 s, (const void*)in);

	in->s_addr = INADDR_ANY;

	while (*p)
	{
		if (isdigit (*p)) {
			val = 10 * val + (*p - '0');
		} else if (*p == '.' || *p == 0) {
			if (val > 0xff)
				goto default_none;

//g_trace ("elem %i", val);

			in->s_addr |= val << shift;
			val = 0;
			shift -= 8;
			if (shift < 0 && *p != 0)
				goto default_none;

		} else if (*p == '/') {
			if (val > 0xff)
				goto default_none;
//g_trace ("elem %i", val);
			in->s_addr |= val << shift;
			if (!scanPrefix(p + 1, 32, val)) goto default_none;
//g_trace ("bit mask %i", val);

/* zero out host bits */
			const struct in_addr netaddr = { .s_addr = cidr_to_netmask (val) };
#ifdef INET_NETWORK_DEBUG
{
g_debug ("netaddr %s", inet_ntoa (netaddr));
}
#endif
			in->s_addr &= netaddr.s_addr;
			return 0;

		} else if (*p == 'x' || *p == 'X') {	/* skip number, e.g. 1.x.x.x */
			if (val > 0)
				goto default_none;

		} else {
			goto default_none;
		}
		p++;
	}

	in->s_addr |= val << shift;
	return 0;

default_none:
	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION, "pgm_inet_network (\"%s\") failed.", s);
	in->s_addr = INADDR_NONE;
	return -1;
}

/* Converts a numbers-and-dots notation string into an IPv6 network number.
 *
 * ::1/128	=> 0:0:0:0:0:0:0:1
 * ::1          => 0:0:0:0:0:0:0:1
 * ::1.2.3.4	=> 0:0:0:0:1.2.3.4
 *
 * returns 0 on success, returns -1 on invalid address.
 */

int
inet6Network (
	const char*	 __restrict__ s,		/* NULL terminated */
	struct in6_addr* __restrict__ in6
	)
{
	const char	*p = s;
	char		 s2[INET6_ADDRSTRLEN];
	char		*p2 = s2;
	unsigned	 val = 0;

	if (!(NULL != s)) return -1;
	if (!(NULL != in6)) return -1;

	ZmqPGM_LOG_DEBUG ("pgm_inet6_network (s:\"%s\" in6:%p)",
		 s, (const void*)in6);

/* inet_pton cannot parse IPv6 addresses with subnet declarations, so
 * chop them off.
 *
 * as we are dealing with network addresses IPv6 zone indices are not important
 * so we can use the inet_xtoy functions.
 */
/* first check for scope identifier and return failure */
	while (*p) {
		if (*p == '%') {
			ZmqPGM_LOG_DEBUG
			  ("pgm_inet_pton(AF_INET6) failed due to presence of scope identifier.");
			goto default_none;
		}
		p++;
	}

	p = s;
	while (*p) {
		if (*p == '/') break;
		*p2++ = *p++;
	}
	if (*p == 0) {
		if (inetPton (AF_INET6, s, in6)) return 0;
		ZmqPGM_LOG_DEBUG ("pgm_inet_pton(AF_INET6, \"%s\") failed.", s);
		goto default_none;
	}

	*p2 = 0;
	ZmqPGM_LOG_DEBUG ("net part %s", s2);
	if (!inetPton (AF_INET6, s2, in6)) {
		ZmqPGM_LOG_DEBUG ("pgm_inet_pton(AF_INET) failed parsing network part '%s'", s2);
		memcpy (in6, &in6addr_any, sizeof(in6addr_any));
		goto default_none;
	}

#ifdef INET_NETWORK_DEBUG
	char sdebug[INET6_ADDRSTRLEN];
	ZmqPGM_LOG_DEBUG ("IPv6 network address: %s", inetNtop(AF_INET6, in6, sdebug,
	  sizeof(sdebug)));
#endif

	if (!scanPrefix(p + 1, 128, val)) {
		ZmqPGM_LOG_DEBUG("Invalid IPv6 prefix length.");
		goto default_none;
	}
	ZmqPGM_LOG_DEBUG ("subnet size %i", val);

/* zero out host bits */
	for (int i = 128 - val, j = 15; i > 0; i -= 8, --j)
	{
		in6->s6_addr[ j ] &= i >= 8 ? 0x00 : (unsigned)(( 0xffU << i ) & 0xffU );
	}

	ZmqPGM_LOG_DEBUG ("effective IPv6 network address after subnet mask: %s",
		inetNtop(AF_INET6, in6, s2, sizeof(s2)));
	return 0;

default_none:
	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION, "pgm_inet6_network (\"%s\") failed.", s);
	memset (in6, 0xff, sizeof(*in6));	/* equivalent to IN6ADDR_NONE */
	return -1;
}

/* sockaddr_in6 version of pgm_inet6_network, we use sockaddr in order to
 * resolve and keep the scope identifier.
 */

int
sa6Network (
	const char*	     __restrict__ s,		/* NULL terminated */
	struct sockaddr_in6* __restrict__ sa6
	)
{
	const char	*p = s;
	char		 s2[INET6_ADDRSTRLEN];
	char		*p2 = s2;
	unsigned	 val = 0;
	struct addrinfo	 hints = {
		.ai_flags	= AI_NUMERICHOST,
		.ai_family	= AF_INET6,
		.ai_socktype	= SOCK_STREAM,		/* not really */
		.ai_protocol	= IPPROTO_TCP,		/* not really */
	}, *result = NULL;

	if (!(NULL != s)) return -1;
	if (!(NULL != sa6)) return -1;

	ZmqPGM_LOG_DEBUG ("pgm_sa6_network (s:\"%s\" sa6:%p)",
		 s, (const void*)sa6);

/* getaddrinfo cannot parse IPv6 addresses with subnet declarations, so
 * chop them off.
 */
	p = s;
	while (*p) {
		if (*p == '/') break;
		*p2++ = *p++;
	}
	if (*p == 0) {
		if (0 == getaddrinfo (s, NULL, &hints, &result)) {
			memcpy (sa6, result->ai_addr, result->ai_addrlen);
			freeaddrinfo (result);
			return 0;
		}
		ZmqPGM_LOG_DEBUG ("getaddrinfo(AF_INET6, \"%s\") failed.", s);
		goto default_none;
	}

	*p2 = 0;
	ZmqPGM_LOG_DEBUG ("net part %s", s2);
	if (0 != getaddrinfo (s2, NULL, &hints, &result)) {
		ZmqPGM_LOG_DEBUG ("getaddrinfo(AF_INET) failed parsing network part '%s'", s2);
		goto default_none;
	}

	memcpy (sa6, result->ai_addr, result->ai_addrlen);
	freeaddrinfo (result);

#ifdef INET_NETWORK_DEBUG
	char sdebug[INET6_ADDRSTRLEN];
	sockaddrNtop ((const struct sockaddr*)sa6, sdebug, sizeof(sdebug));
	ZmqPGM_LOG_DEBUG ("IPv6 network address: %s", sdebug);
#endif

	if (!scanPrefix(p + 1, 128, val)) {
		ZmqPGM_LOG_DEBUG("Invalid IPv6 prefix length.");
		goto default_none;
	}
	ZmqPGM_LOG_DEBUG ("subnet size %i", val);

/* zero out host bits */
	for (int i = 128 - val, j = 15; i > 0; i -= 8, --j)
	{
		sa6->sin6_addr.s6_addr[ j ] &= i >= 8 ? 0x00 : (unsigned)(( 0xffU <<
		  i ) & 0xffU );
	}

#ifdef INET_NETWORK_DEBUG
	sockaddrNtop ((const struct sockaddr*)sa6, sdebug, sizeof(sdebug));
	ZmqPGM_LOG_DEBUG ("effective IPv6 network address after subnet mask: %s", sdebug);
#endif
	return 0;

default_none:
	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONFIGURATION, "pgm_sa6_network (\"%s\") failed.", s);
	memset (sa6, 0, sizeof(*sa6));
	sa6->sin6_family = AF_INET6;
	memset (&sa6->sin6_addr, 0xff, sizeof(struct in6_addr));
	  /* equivalent to IN6ADDR_NONE */
	return -1;
}

/* create an internet address from network & host.
 *
 * expect compiler warnings on return type due to compatibility with inet_makeaddr.
 */

struct in_addr
inetMakeaddr (
	uint32_t	net,
	uint32_t	host
	)
{
	uint32_t addr;

	if (net < 128)
		addr = (net << IN_CLASSA_NSHIFT) | (host & IN_CLASSA_HOST);
	else if (net < 65536)
		addr = (net << IN_CLASSB_NSHIFT) | (host & IN_CLASSB_HOST);
	else if (net < 16777216UL)
		addr = (net << IN_CLASSC_NSHIFT) | (host & IN_CLASSC_HOST);
	else
		addr = net | host;
	addr = ZuBE<uint32_t> (addr);
	return (*(struct in_addr*)&addr);
}

/* eof */

} // namespace Zmq::PGMImpl

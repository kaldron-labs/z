/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * struct sockaddr functions independent of in or in6.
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
#	include <sys/socket.h>
#	include <netdb.h>
#endif
#include <impl/ZmqPGMFramework_.hh>


/* FreeBSD */
#if !defined( IPV6_ADD_MEMBERSHIP )
#	if defined( IPV6_JOIN_GROUP )
#		define IPV6_ADD_MEMBERSHIP	IPV6_JOIN_GROUP
#		define IPV6_DROP_MEMBERSHIP	IPV6_LEAVE_GROUP
#	else
#		error "Neither IPV6_ADD_MEMBERSHIP or IPV6_JOIN_GROUP defined."
#	endif
#endif
/* OpenSolaris differences */
#if !defined( _WIN32 ) && !defined( MCAST_MSFILTER )
#	include <sys/ioctl.h>
#endif

namespace Zmq::PGMImpl {

#if !defined( SOL_IP )
/* IPPROTO_IP is often an enum value whilst SOL_IP is a pre-processor definition */
#	define SOL_IP			IPPROTO_IP
#endif
#if !defined( SOL_IPV6 )
#	define SOL_IPV6			IPPROTO_IPV6
#endif
#ifndef IP_MAX_MEMBERSHIPS
/* NB: New platforms may have very high membership limit but not exported for evaluation. */
#	define IP_MAX_MEMBERSHIPS	20
#endif

static uint8_t inMask2len (const struct in_addr*);
static uint8_t in6Mask2len (const struct in6_addr*);
static void inLen2mask (const uint8_t, struct in_addr*);

sa_family_t
sockaddrFamily (
	const struct sockaddr*	sa
	)
{
	return sa->sa_family;
}

in_port_t
sockaddrPort (
	const struct sockaddr*	sa
	)
{
	in_port_t sa_port;
	switch (sa->sa_family) {
	case AF_INET: {
		struct sockaddr_in s4;
		memcpy (&s4, sa, sizeof(s4));
		sa_port = s4.sin_port;
		break;
	}

	case AF_INET6: {
		struct sockaddr_in6 s6;
		memcpy (&s6, sa, sizeof(s6));
		sa_port = s6.sin6_port;
		break;
	}

	default:
		sa_port = 0;
		break;
	}
	return sa_port;
}

socklen_t
sockaddrLen (
	const struct sockaddr*	sa
	)
{
#ifdef HAVE_SOCKADDR_SA_LEN
	return std::max<size_t>(sa->sa_len, sizeof(struct sockaddr));
#else
	socklen_t sa_len;
	switch (sa->sa_family) {
	case AF_INET:	sa_len = sizeof(struct sockaddr_in); break;
	case AF_INET6:	sa_len = sizeof(struct sockaddr_in6); break;
	default:	sa_len = 0; break;
	}
	return sa_len;
#endif /* HAVE_SOCKADDR_SA_LEN */
}

socklen_t
sockaddrStorageLen (
	const struct sockaddr_storage*	ss
	)
{
	socklen_t ss_len;
	switch (ss->ss_family) {
	case AF_INET:	ss_len = sizeof(struct sockaddr_in); break;
	case AF_INET6:	ss_len = sizeof(struct sockaddr_in6); break;
	default:	ss_len = 0; break;
	}
	return ss_len;
}

static
uint8_t
inMask2len (
	const struct in_addr*	mask
	)
{
	unsigned x, y;
	const uint8_t* p;

	p = (const uint8_t*)mask;
	for (x = 0; x < sizeof (*mask); x++) {
		if (p[x] != 0xff)
			break;
	}
	y = 0;
	if (x < sizeof (*mask)) {
		for (y = 0; y < 8; y++) {
			if ((p[x] & (0x80 >> y)) == 0)
				break;
		}
	}
	return x * 8 + y;
}

static
uint8_t
in6Mask2len (
	const struct in6_addr*	mask
	)
{
	unsigned x, y;
	const uint8_t* p;

	p = (const uint8_t*)mask;
	for (x = 0; x < sizeof (*mask); x++) {
		if (p[x] != 0xff)
			break;
	}
	y = 0;
	if (x < sizeof (*mask)) {
		for (y = 0; y < 8; y++) {
			if ((p[x] & (0x80 >> y)) == 0)
				break;
		}
	}
	return x * 8 + y;
}

uint8_t
sockaddrPrefixlen (
	const struct sockaddr*	sa
	)
{
	if (AF_INET6 == sa->sa_family) {
		struct sockaddr_in6 s6;
		memcpy (&s6, sa, sizeof(s6));
		return in6Mask2len (&s6.sin6_addr);
	} else {
		struct sockaddr_in s4;
		memcpy (&s4, sa, sizeof(s4));
		return inMask2len (&s4.sin_addr);
	}
}

static
void
inLen2mask (
	const uint8_t		prefixlen,
	struct in_addr*		mask
	)
{
	unsigned i;
	uint8_t* p;

	p = (uint8_t*)mask;
	memset (mask, 0, sizeof (*mask));
	for (i = 0; i < prefixlen / 8; i++)
		p[i] = 0xff;
	if (prefixlen % 8)
		p[i] = (0xff00 >> (prefixlen % 8)) & 0xff;
}

uint32_t
sockaddrScopeId (
	const struct sockaddr*	sa
	)
{
	uint32_t scope_id;
	if (AF_INET6 == sa->sa_family) {
		struct sockaddr_in6 s6;
		memcpy (&s6, sa, sizeof(s6));
		scope_id = s6.sin6_scope_id;
	} else
		scope_id = 0;
	return scope_id;
}

int
sockaddrNtop (
	const struct sockaddr* __restrict__ sa,
	char*		       __restrict__	host,
	size_t			        hostlen
	)
{
	return getnameinfo (sa, sockaddrLen (sa),
			    host, hostlen,
			    NULL, 0,
			    NI_NUMERICHOST);
}

int
sockaddrPton (
	const char*	 __restrict__ src,
	struct sockaddr* __restrict__ dst		/* will error on wrong size */
	)
{
	struct addrinfo hints = {
		.ai_flags	= AI_NUMERICHOST,
		.ai_family	= AF_UNSPEC,
		.ai_socktype	= SOCK_STREAM,		/* not really */
		.ai_protocol	= IPPROTO_TCP,		/* not really */
	}, *result = NULL;
	const int status = getaddrinfo (src, NULL, &hints, &result);
	if (ZuLikely(0 == status)) {
		memcpy (dst, result->ai_addr, result->ai_addrlen);
		freeaddrinfo (result);
		return 1;
	}
	return 0;
}

/* returns tri-state value: 1 if sa is multicast, 0 if sa is not multicast, -1 on error
 */

int
sockaddrIsAddrMulticast (
	const struct sockaddr*	sa
	)
{
	int retval;

	switch (sa->sa_family) {
	case AF_INET: {
		struct sockaddr_in s4;
		memcpy (&s4, sa, sizeof(s4));
		retval = IN_MULTICAST(ZuBE<uint32_t>( s4.sin_addr.s_addr ));
		break;
	}

	case AF_INET6: {
		struct sockaddr_in6 s6;
		memcpy (&s6, sa, sizeof(s6));
		retval = IN6_IS_ADDR_MULTICAST( &s6.sin6_addr );
		break;
	}

	default:
		retval = -1;
		break;
	}
	return retval;
}

/* returns 1 if sa is unspecified, 0 if specified.
 */

int
sockaddrIsAddrUnspecified (
	const struct sockaddr*	sa
	)
{
	int retval;

	switch (sa->sa_family) {
	case AF_INET: {
		struct sockaddr_in s4;
		memcpy (&s4, sa, sizeof(s4));
		retval = (INADDR_ANY == s4.sin_addr.s_addr);
		break;
	}

	case AF_INET6: {
		struct sockaddr_in6 s6;
		memcpy (&s6, sa, sizeof(s6));
		retval = IN6_IS_ADDR_UNSPECIFIED( &s6.sin6_addr );
		break;
	}

	default:
		retval = -1;
		break;
	}
	return retval;
}

int
sockaddrCmp (
	const struct sockaddr* __restrict__ sa1,
	const struct sockaddr* __restrict__ sa2
	)
{
	int retval = 0;

	if (sa1->sa_family != sa2->sa_family)
		retval = sa1->sa_family < sa2->sa_family ? -1 : 1;
	else {
		switch (sa1->sa_family) {
		case AF_INET: {
			struct sockaddr_in sa1_in, sa2_in;
			memcpy (&sa1_in, sa1, sizeof(sa1_in));
			memcpy (&sa2_in, sa2, sizeof(sa2_in));
			if (sa1_in.sin_addr.s_addr != sa2_in.sin_addr.s_addr)
				retval = sa1_in.sin_addr.s_addr < sa2_in.sin_addr.s_addr ? -1 : 1;
			break;
		}

/* IN6_ARE_ADDR_EQUAL(a,b) only returns true or false, i.e. insufficient for sorting.
 */
		case AF_INET6: {
			struct sockaddr_in6 sa1_in6, sa2_in6;
			memcpy (&sa1_in6, sa1, sizeof(sa1_in6));
			memcpy (&sa2_in6, sa2, sizeof(sa2_in6));
			retval = memcmp (&sa1_in6.sin6_addr, &sa2_in6.sin6_addr,
			  sizeof(struct in6_addr));
			if (0 == retval && sa1_in6.sin6_scope_id != sa2_in6.sin6_scope_id)
				retval = sa1_in6.sin6_scope_id < sa2_in6.sin6_scope_id ? -1 : 1;
			break;
		}

		default:
			break;
		}
	}
	return retval;
}

/* Note that are sockaddr structure is not passed these functions inherently
 * cannot support IPv6 Zone Indices and hence are rather limited for the
 * link-local scope.
 */

const char*
inetNtop (
	int		     af,
	const void* __restrict__ src,
	char*	    __restrict__ dst,
	socklen_t	     size
	)
{
	ZmAssert(AF_INET == af || AF_INET6 == af);
	ZmAssert(NULL != src);
	ZmAssert(NULL != dst);
	ZmAssert(size > 0);

	switch (af) {
	case AF_INET:
	{
		struct sockaddr_in sin;
		memset (&sin, 0, sizeof (sin));
		sin.sin_family = AF_INET;
		sin.sin_addr   = *(const struct in_addr*)src;
		getnameinfo ((struct sockaddr*)&sin, sizeof (sin),
			     dst, size,
			     NULL, 0,
			     NI_NUMERICHOST);
		return dst;
	}
	case AF_INET6:
	{
		struct sockaddr_in6 sin6;
		memset (&sin6, 0, sizeof (sin6));
		sin6.sin6_family = AF_INET6;
		sin6.sin6_addr   = *(const struct in6_addr*)src;
		getnameinfo ((struct sockaddr*)&sin6, sizeof (sin6),
			     dst, size,
			     NULL, 0,
			     NI_NUMERICHOST);
		return dst;
	}
	}

#ifndef _WIN32
	errno = EAFNOSUPPORT;
#else
	WSASetLastError (WSAEAFNOSUPPORT);
#endif
	return NULL;
}

int
inetPton (
	int		     af,
	const char* __restrict__ src,
	void*	    __restrict__ dst
	)
{
	ZmAssert(AF_INET == af || AF_INET6 == af);
	ZmAssert(NULL != src);
	ZmAssert(NULL != dst);

	struct addrinfo hints = {
		.ai_flags	= AI_NUMERICHOST,
		.ai_family	= af,
		.ai_socktype	= SOCK_STREAM,		/* not really */
		.ai_protocol	= IPPROTO_TCP,		/* not really */
	}, *result = NULL;

	const int e = getaddrinfo (src, NULL, &hints, &result);
	if (0 != e) {
		return 0;	/* error */
	}

	ZmAssert(NULL != result->ai_addr);
	ZmAssert(0 != result->ai_addrlen);

	switch (result->ai_addr->sa_family) {
	case AF_INET: {
		struct sockaddr_in s4;
		memcpy (&s4, result->ai_addr, sizeof(s4));
		memcpy (dst, &s4.sin_addr.s_addr, sizeof(struct in_addr));
		break;
	}

	case AF_INET6: {
		struct sockaddr_in6 s6;
		memcpy (&s6, result->ai_addr, sizeof(s6));
		memcpy (dst, &s6.sin6_addr, sizeof(struct in6_addr));
		break;
	}

	default:
		ZmAssert(false);
		break;
	}

	freeaddrinfo (result);
	return 1;	/* success */
}

int
nlaToSockAddr (
	const void*	 __restrict__ nla,
	struct sockaddr* __restrict__ sa
	)
{
	uint16_t nla_family;
	int retval = 0;

	memcpy (&nla_family, nla, sizeof(nla_family));
	sa->sa_family = ZuBE<uint16_t> (nla_family);
	switch (sa->sa_family) {
	case AFI_IP:
		sa->sa_family = AF_INET;
		((struct sockaddr_in*)sa)->sin_addr.s_addr = ((const struct in_addr*)((const
		  char*)nla + sizeof(uint32_t)))->s_addr;
		break;

	case AFI_IP6:
		sa->sa_family = AF_INET6;
		memcpy (&((struct sockaddr_in6*)sa)->sin6_addr, (const struct in6_addr*)((const
		  char*)nla + sizeof(uint32_t)), sizeof(struct in6_addr));
		break;

	default:
		retval = -EINVAL;
		break;
	}

	return retval;
}

int
sockaddrToNla (
	const struct sockaddr* __restrict__ sa,
	void*		       __restrict__	nla
	)
{
	int retval = 0;

	*(uint16_t*)nla = sa->sa_family;
	*(uint16_t*)((char*)nla + sizeof(uint16_t)) = 0;	/* reserved 16bit space */
	switch (sa->sa_family) {
	case AF_INET:
		*(uint16_t*)nla = ZuBE<uint16_t> (AFI_IP);
		((struct in_addr*)((char*)nla + sizeof(uint32_t)))->s_addr =
		  ((const struct sockaddr_in*)sa)->sin_addr.s_addr;
		break;

	case AF_INET6:
		*(uint16_t*)nla = ZuBE<uint16_t> (AFI_IP6);
		memcpy ((struct in6_addr*)((char*)nla + sizeof(uint32_t)),
		  &((const struct sockaddr_in6*)sa)->sin6_addr, sizeof(struct in6_addr));
		break;

	default:
		retval = -EINVAL;
		break;
	}

	return retval;
}

/* eof */

} // namespace Zmq::PGMImpl

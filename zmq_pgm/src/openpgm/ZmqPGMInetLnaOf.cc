/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Portable implementation of inet_lnaof.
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

#ifndef _WIN32
#	include <sys/types.h>
#	include <sys/socket.h>
#endif
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMInetLnaOf_.hh>

namespace Zmq::PGMImpl {

//#define INET_LNAOF_DEBUG

/* Equivalent to the description of inet_lnaof(), extract the host
 * address out of an IP address.
 * 	hostaddr = inet_lnaof(addr)
 *
 * nb: lnaof = local network address of
 *
 * returns TRUE if host address is defined, FALSE if only network address.
 */
bool
inetLnaof (
	struct in_addr* __restrict__	dst,	/* host byte order */
	const struct in_addr* __restrict__	src,
	const struct in_addr* __restrict__	netmask
	)
{
	bool has_lna = false;

	ZmAssert(NULL != dst);
	ZmAssert(NULL != src);
	ZmAssert(NULL != netmask);

	dst->s_addr = src->s_addr & netmask->s_addr;
	has_lna = (0 != (src->s_addr & ~netmask->s_addr));

	return has_lna;
}

bool
inet6Lnaof (
	struct in6_addr* __restrict__	dst,
	const struct in6_addr* __restrict__	src,
	const struct in6_addr* __restrict__	netmask
	)
{
	bool has_lna = false;

	ZmAssert(NULL != dst);
	ZmAssert(NULL != src);
	ZmAssert(NULL != netmask);

	for (unsigned i = 0; i < 16; i++) {
		dst->s6_addr[i] = src->s6_addr[i] & netmask->s6_addr[i];
		has_lna |= (0 != (src->s6_addr[i] & !netmask->s6_addr[i]));
	}

	return has_lna;
}

/* eof */

} // namespace Zmq::PGMImpl

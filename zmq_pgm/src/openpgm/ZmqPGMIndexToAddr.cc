/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Portable interface index to socket address function.  The underlying
 * socket implementation may manage separate numerical spaces for each
 * address family.
 *
 * DEPRECATED:  This API is invalid on modern Linux and AIX systems due to
 * implementation of IP aliasing which permits multiple addresses assigned
 * to a single interface index.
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

//#define INDEXTOADDR_DEBUG


/* interfaces indexes refer to the link layer, we want to find the internet layer address.
 * the big problem is that multiple IPv6 addresses can be bound to one link - called scopes.
 * we can just pick the first scope and let IP routing handle the rest.
 */

bool
ifIndextoaddr (
	const unsigned		  ifindex,
	const sa_family_t	  iffamily,
	const uint32_t		  ifscope,
	struct sockaddr* __restrict__ ifsa,
	Error**	 __restrict__ error
	)
{
	if (!(NULL != ifsa)) return false;

	if (0 == ifindex)		/* any interface or address */
	{
		ifsa->sa_family = iffamily;
		switch (iffamily) {
		case AF_INET:
			((struct sockaddr_in*)ifsa)->sin_addr.s_addr = INADDR_ANY;
			break;

		case AF_INET6:
			((struct sockaddr_in6*)ifsa)->sin6_addr = in6addr_any;
			break;

		default:
			return false;
			break;
		}
		return true;
	}

	struct IfAddrs *ifap, *ifa;
	if (!getIfAddrs (&ifap, error)) {
		prefixError (error,
			     ZmqPGM_TR("Enumerating network interfaces: "));
		return false;
	}

	for (ifa = ifap; ifa; ifa = ifa->ifa_next)
	{
		if (NULL == ifa->ifa_addr ||
		    ifa->ifa_addr->sa_family != iffamily)
			continue;

		const unsigned i = ifNametoindex (iffamily, ifa->ifa_name);
		ZmAssert(0 != i);
		if (i == ifindex)
		{
			if (ifscope && ifscope != sockaddrScopeId (ifa->ifa_addr))
				continue;
			memcpy (ifsa, ifa->ifa_addr, sockaddrLen(ifa->ifa_addr));
			freeifaddrs (ifap);
			return true;
		}
	}

	setError (error,
		     ZmqPGM_ERROR_DOMAIN_IF,
		     ZmqPGM_ERROR_NODEV,
		     ZmqPGM_TR("No matching network interface index: %i"),
		     ifindex);
	freeifaddrs (ifap);
	return false;
}

/* eof */

} // namespace Zmq::PGMImpl

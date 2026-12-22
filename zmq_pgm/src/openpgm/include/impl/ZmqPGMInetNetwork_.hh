/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * portable implementations of inet_network and inet_network6.
 *
 * Copyright (c) 2006-2010 Miru Limited.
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

#ifndef ZmqPGMInetNetwork__HH
#define ZmqPGMInetNetwork__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#       error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#ifndef _WIN32
#	include <netinet/in.h>
#endif
#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

 int inetNetwork (const char*__restrict__, struct in_addr*__restrict__);
 int inet6Network (const char*__restrict__, struct in6_addr*__restrict__);
 int sa6Network (const char*__restrict__, struct sockaddr_in6*__restrict__);
 struct in_addr inetMakeaddr (uint32_t, uint32_t);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMInetNetwork__HH */

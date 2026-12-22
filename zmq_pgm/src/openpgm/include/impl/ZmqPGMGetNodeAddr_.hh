/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * portable function to return node IP address.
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

#ifndef ZmqPGMGetNodeAddr__HH
#define ZmqPGMGetNodeAddr__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#ifndef _WIN32
#	include <sys/types.h>
#	include <sys/socket.h>
#	include <netdb.h>
#endif
#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMError.hh>

namespace Zmq::PGMImpl {

 bool getnodeaddr (const sa_family_t, struct addrinfo**__restrict__, Error**__restrict__);
 void freenodeaddr (struct addrinfo*);
 bool getMulticastEnabledNodeAddr (const sa_family_t, struct sockaddr*__restrict__,
   const socklen_t, Error**__restrict__);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMGetNodeAddr__HH */

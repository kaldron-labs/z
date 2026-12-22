/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * PGM packet formats, RFC 3208.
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

#ifndef ZmqPGMPacketTest__HH
#define ZmqPGMPacketTest__HH

#ifndef _WIN32
#	include <netinet/in.h>
#endif
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

 bool printPacket (const void*, size_t);
 void ipoptPrint (const void*, size_t);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMPacketTest__HH */

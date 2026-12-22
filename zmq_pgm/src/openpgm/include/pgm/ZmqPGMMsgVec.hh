/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Vector message container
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

#ifndef ZmqPGMMsgVec_HH
#define ZmqPGMMsgVec_HH

namespace Zmq::PGMImpl { struct IOVec; }
namespace Zmq::PGMImpl { struct MsgVec; }

#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMPacket.hh>
#include <pgm/ZmqPGMPacketBuf.hh>

namespace Zmq::PGMImpl {

struct MsgVec {
	uint64_t		source;
	ZmRef<ZiIOBuf>		backing;
	uint32_t		msgv_len;			/* number of elements in skb */
	struct PacketBuf	*msgv_skb[ZmqPGM_MAX_FRAGMENTS];
	  /* PGM socket buffer array */
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMMsgVec_HH */

/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * PGM socket.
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

#ifndef ZmqPGMSocket_HH
#define ZmqPGMSocket_HH

namespace Zmq::PGMImpl { struct Socket; }
namespace Zmq::PGMImpl { struct SockAddr; }
namespace Zmq::PGMImpl { struct AddrInfo; }

#ifndef _WIN32
#ifdef _AIX
#   define IP_MULTICAST
#endif
#	include <sys/select.h>
#	include <sys/socket.h>
#endif
#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>

#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMError.hh>
#include <pgm/ZmqPGMMsgVec.hh>
#include <pgm/ZmqPGMTSI.hh>

namespace Zmq::PGMImpl {

struct SockAddr {
	uint16_t				sa_port;	/* data-destination port */
	TSI					sa_addr;
};


/* Extends RFC 3678 struct group_req, but not always binary compatible due to forced packing, e.g.
 * OSX. */
struct GroupSourceReq
{
	uint32_t		gsr_interface;	/* interface index */
	struct sockaddr_storage	gsr_group;	/* group address */
	struct sockaddr_storage	gsr_source;	/* group source */
	struct sockaddr_storage	gsr_addr;	/* interface address */
};

struct AddrInfo : ZmHeap<AddrInfo> {
	friend ZuStringT<"Zmq.PGM.AddrInfo"> ZmHeapID(AddrInfo*);
	sa_family_t	ai_family = {};
	using Groups = ZtArray<GroupSourceReq, ZtArrayHeapID<"Zmq.PGM.Group">>;
	Groups		recvGroups;
	Groups		sendGroups;
};

struct InterfaceReq {
	uint32_t				ir_interface;
	uint32_t				ir_scope_id;
	struct sockaddr_storage			ir_address;
};

#define	ZmqPGM_HAS_IR_ADDRESS	1

ZtEnumNS(, IOStatus, uint8_t,
	Error, Normal, Reset, Fin, EndOfStream, WouldBlock, RateLimited, TimerPending,
	  Congestion);

/* Socket count for event handlers */

bool getAddrInfo (const char*__restrict__, const struct AddrInfo*const __restrict__,
  struct AddrInfo**__restrict__, Error**__restrict__);
void freeAddrInfo (struct AddrInfo*);

#if defined( POLLIN ) && defined( POLLOUT )
#endif
#if defined( _WIN32 ) && ( _WIN32_WINNT >= 0x0600 )
#endif
#if defined( EPOLLIN ) && defined( EPOLLOUT )
#endif

static
const char*
familyString (
	const int       family
	)
{
	const char* c;

	switch (family) {
	case AF_UNSPEC:         c = "AF_UNSPEC"; break;
	case AF_INET:           c = "AF_INET"; break;
	case AF_INET6:          c = "AF_INET6"; break;
	default: c = "(unknown)"; break;
	}

	return c;
}

char* gsrToString (const struct GroupSourceReq* gsr, char* text, size_t len);
char* addrinfoToString (const struct AddrInfo* addr, char* text, size_t len);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSocket_HH */

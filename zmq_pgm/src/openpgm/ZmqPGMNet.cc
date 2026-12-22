/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * network send wrapper.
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
#	include <netinet/in.h>
#	include <arpa/inet.h>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMNet_.hh>
#include <impl/ZmqPGMSocket_.hh>

namespace Zmq::PGMImpl {

//#define NET_DEBUG


unsigned Socket::routerAlertBytes() const
{
	return udp_encap_ucast_port ? 0 : family == AF_INET6 ? 8 : 4;
}

ZmRef<ZiIOBuf> Socket::wireBuffer(unsigned length, bool alert)
{
	auto buf = wireAllocator->allocBuf();
	if (!buf) return {};
	if (buf->registered()) {
		const unsigned head = 14 + iphdr_len + (alert ? routerAlertBytes() : 0);
		if (head > buf->size) return {};
		buf->skip = head;
	}
	if (buf->avail() < length) return {};
	return buf;
}

PacketBuf* Socket::allocateOriginal()
{
	auto capacity = max_tpdu - iphdr_len - routerAlertBytes();
	auto backing = wireBuffer(capacity, false);
	if (!backing) return nullptr;
	auto packet = PacketBuf::alloc(0);
	packet->adopt(ZuMv(backing), capacity);
	return packet;
}

/* Rate-regulated submission to the selected Zi endpoint.
 *
 * on success, returns number of bytes sent.  on error, -1 is returned, and
 * errno set appropriately.
 */

ssize_t
Socket::send_packet(
	bool				use_rate_limit,
	Rate*	       __restrict__	minor_rate_control,
	bool				use_router_alert,
	size_t				len,
	const struct sockaddr* __restrict__	to,
	socklen_t			tolen,
	ZmRef<ZiIOBuf>		backing
	)
{
	ZmAssert(NULL != this);
	ZmAssert(backing);
	ZmAssert(len > 0);
	ZmAssert(NULL != to);
	ZmAssert(tolen > 0);

#ifdef NET_DEBUG
	char saddr[INET_ADDRSTRLEN];
	sockaddrNtop (to, saddr, sizeof(saddr));
	ZmqPGM_LOG_DEBUG
	  ("pgm_sendto (sock:%p use_rate_limit:%s minor_rate_control:%p use_router_alert:%s "
	  "len:%zu to:%s [toport:%d] tolen:%d)",
		(const void*)this,
		use_rate_limit ? "TRUE" : "FALSE",
		(const void*)minor_rate_control,
		use_router_alert ? "TRUE" : "FALSE",
		len,
		saddr,
		ZuBE<uint16_t> (((const struct sockaddr_in*)to)->sin_port),
		(int)tolen);
#endif

	const auto header = reinterpret_cast<const Header*>(backing->data());
	bool original = header->type == PacketType::ODATA;
	if (original && awaitingOriginal) {
		auto result = output(nullptr, 0, false, ZmRef<ZiIOBuf>{});
		awaitingOriginal = result < 0 && errno == EAGAIN;
		return result;
	}
	if (use_rate_limit)
	{
		if (NULL == minor_rate_control)
		{
			if (!rate_control.check(len, is_nonblocking))
			{
				ZmqPGM_SET_LAST_SOCK_ERROR (ZmqPGM_SOCK_ENOBUFS);
				return (const ssize_t)-1;
			}
		}
		else
		{
			if (!rateCheck2 (&rate_control, minor_rate_control, len, is_nonblocking))
			{
				ZmqPGM_SET_LAST_SOCK_ERROR (ZmqPGM_SOCK_ENOBUFS);
				return (const ssize_t)-1;
			}
		}
	}

	backing->length = len;
	auto result = output(to, tolen, use_router_alert, ZuMv(backing));
	if (original) awaitingOriginal = result < 0 && errno == EAGAIN;
	return result;
}

} // namespace Zmq::PGMImpl

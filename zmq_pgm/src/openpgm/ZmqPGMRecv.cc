/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Transport recv API.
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

#ifndef _GNU_SOURCE
#	define _GNU_SOURCE
#endif

#include <errno.h>
#ifndef _WIN32
#	include <sys/types.h>
#	include <sys/socket.h>
#	include <netinet/in.h>		/* _GNU_SOURCE for in6_pktinfo */
#else
#	include <ws2tcpip.h>
#	include <mswsock.h>
#endif
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMSource_.hh>
#include <impl/ZmqPGMSocket_.hh>

namespace Zmq::PGMImpl {

//#define RECV_DEBUG


void Socket::enqueue(InputDatagram&& packet)
{
	if (incoming.count_() < IngressLimit) incoming.push(ZuMv(packet));
}

bool Socket::dequeue(sockaddr_storage &src, sockaddr_storage &dst)
{
	auto packet = incoming.shift();
	if (!packet) return false;
	auto &input = packet->data();
	memcpy(&src, input.src.sa(), input.src.len());
	memcpy(&dst, input.dst.sa(), input.dst.len());
	rx_buffer->adopt(ZuMv(input.buf), max_tpdu);
	rx_buffer->sock = this;
	rx_buffer->tstamp = monotonicUS();
	return true;
}

/* upstream = receiver to source, peer-to-peer = receive to receiver
 *
 * NB: SPMRs can be upstream or peer-to-peer, if the packet is multicast then its
 *     a peer-to-peer message, if its unicast its an upstream message.
 *
 * returns TRUE on valid processed packet, returns FALSE on discarded packet.
 */

bool
Socket::on_upstream(
	struct PacketBuf* const __restrict__ skb
	)
{
/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(uint64_t(skb->pgmHeader->dport) == uint64_t(tsi.sport));

	ZmqPGM_LOG_DEBUG ("on_upstream (sock:%p skb:%p)",
		(const void*)this, (const void*)skb);

	if (ZuUnlikely(!can_send_data)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet for muted source."));
		goto out_discarded;
	}

/* unicast upstream message, note that dport & sport are reversed */
	if (ZuUnlikely(skb->pgmHeader->sport != dport)) {
/* its upstream/peer-to-peer for another session */
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet on data-destination port mismatch."));
		goto out_discarded;
	}

	if (ZuUnlikely(!skb->tsi.gsi.equals(tsi.gsi))) {
/* its upstream/peer-to-peer for another session */
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet on data-destination port mismatch."));
		goto out_discarded;
	}

/* advance SKB pointer to PGM type header */
	skb->data	= (char*)skb->data + sizeof(struct Header);
	skb->len       -= sizeof(struct Header);

	switch (skb->pgmHeader->type) {
	case PacketType::NAK:
		if (ZuUnlikely(!on_nak(skb)))
			goto out_discarded;
		break;

	case PacketType::NNAK:
		if (ZuUnlikely(!on_nnak(skb)))
			goto out_discarded;
		break;

	case PacketType::SPMR:
		if (ZuUnlikely(!on_spmr(NULL, skb)))
			goto out_discarded;
		break;

	case PacketType::ACK:
		if (ZuUnlikely(!on_ack(skb)))
			goto out_discarded;
		break;

	case PacketType::POLR:
	default:
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded unsupported PGM type packet."));
		goto out_discarded;
	}

	return true;
out_discarded:
	cumulative_stats[TxCounter::PacketsDiscarded]++;
	return false;
}

/* peer to peer message, either multicast NAK or multicast SPMR.
 *
 * returns TRUE on valid processed packet, returns FALSE on discarded packet.
 */

bool
Socket::on_peer(
	struct PacketBuf* const __restrict__ skb,
	Peer**		    __restrict__ source
	)
{
	TSI upstream_tsi{};

/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(uint64_t(skb->pgmHeader->dport) != uint64_t(tsi.sport));
	ZmAssert(NULL != source);

	ZmqPGM_LOG_DEBUG ("on_peer (sock:%p skb:%p source:%p)",
		(const void*)this, (const void*)skb, (const void*)source);

/* we are not the source */
	if (ZuUnlikely(!can_recv_data)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet for muted receiver."));
		goto out_discarded;
	}

/* unicast upstream message, note that dport & sport are reversed */
	if (ZuUnlikely(skb->pgmHeader->sport != dport)) {
/* its upstream/peer-to-peer for another session */
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet on data-destination port mismatch."));
		goto out_discarded;
	}

/* check to see the source this peer-to-peer message is about is in our peer list */
	memcpy (&upstream_tsi.gsi, &skb->tsi.gsi, sizeof(GSI));
	upstream_tsi.sport = skb->pgmHeader->dport;

	peers_lock.readlock();
	*source = peerIndex->findPtr(upstream_tsi);
	peers_lock.readunlock();
	if (ZuUnlikely(NULL == *source)) {
/* this source is unknown, we don't care about messages about it */
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded peer packet about new source."));
		goto out_discarded;
	}

/* advance SKB pointer to PGM type header */
	skb->data	= (char*)skb->data + sizeof(struct Header);
	skb->len       -= sizeof(struct Header);

	switch (skb->pgmHeader->type) {
	case PacketType::NAK:
		if (ZuUnlikely(!on_peer_nak(*source, skb)))
			goto out_discarded;
		break;

	case PacketType::SPMR:
		if (ZuUnlikely(!on_spmr(*source, skb)))
			goto out_discarded;
		break;

	case PacketType::NNAK:
	case PacketType::POLR:
	default:
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded unsupported PGM type packet."));
		goto out_discarded;
	}

	return true;
out_discarded:
	if (*source)
		(*source)->cumulative_stats[RxCounter::PacketsDiscarded]++;
	else if (can_send_data)
		cumulative_stats[TxCounter::PacketsDiscarded]++;
	return false;
}

/* source to receiver message
 *
 * returns TRUE on valid processed packet, returns FALSE on discarded packet.
 */

bool
Socket::on_downstream(
	struct PacketBuf* const __restrict__ skb,
	struct sockaddr*      const __restrict__ src_addr,
	struct sockaddr*      const __restrict__ dst_addr,
	Peer**	  	    __restrict__ source
	)
{
/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(NULL != src_addr);
	ZmAssert(NULL != dst_addr);
	ZmAssert(NULL != source);

#ifdef RECV_DEBUG
	char saddr[INET6_ADDRSTRLEN], daddr[INET6_ADDRSTRLEN];
	sockaddrNtop (src_addr, saddr, sizeof(saddr));
	sockaddrNtop (dst_addr, daddr, sizeof(daddr));
	ZmqPGM_LOG_DEBUG ("on_downstream (sock:%p skb:%p src-addr:%s dst-addr:%s source:%p)",
		(const void*)this, (const void*)skb, saddr, daddr, (const void*)source);
#endif

	if (ZuUnlikely(!can_recv_data)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet for muted receiver."));
		goto out_discarded;
	}

/* pgm packet DPORT contains our sock DPORT */
	if (ZuUnlikely(skb->pgmHeader->dport != dport)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded packet on data-destination port mismatch."));
		goto out_discarded;
	}

/* search for TSI peer context or create a new one */
	if (ZuLikely(lastPeer && skb->tsi.equals(lastPeer->tsi)))
	{
		*source = lastPeer;
	}
	else
	{
		peers_lock.readlock();
		*source = peerIndex->findPtr(skb->tsi);
		peers_lock.readunlock();
		if (ZuUnlikely(NULL == *source)) {
			*source = new_peer(
					       &skb->tsi,
					       (struct sockaddr*)src_addr, sockaddrLen(src_addr),
					       (struct sockaddr*)dst_addr, sockaddrLen(dst_addr),
						skb->tstamp);
		}
		lastPeer = *source;
	}

	(*source)->cumulative_stats[RxCounter::BytesReceived] += skb->len;
	(*source)->last_packet = skb->tstamp;

	skb->data       = (void*)( skb->pgmHeader + 1 );
	skb->len       -= sizeof(struct Header);

/* handle PGM packet type */
	switch (skb->pgmHeader->type) {
	case PacketType::ODATA:
	case PacketType::RDATA:
		if (ZuUnlikely(!on_data(*source, skb)))
			goto out_discarded;
		rx_buffer = PacketBuf::alloc(0);
		break;

	case PacketType::NCF:
		if (ZuUnlikely(!on_ncf(*source, skb)))
			goto out_discarded;
		break;

	case PacketType::SPM:
		if (ZuUnlikely(!on_spm(*source, skb)))
			goto out_discarded;

/* update group NLA if appropriate */
		if (ZuLikely(sockaddrIsAddrMulticast ((struct sockaddr*)dst_addr)))
			memcpy (&(*source)->group_nla, dst_addr, sockaddrLen(dst_addr));
		break;

#ifdef USE_PGM_PROTOCOL_POLL
	case PacketType::POLL:
		if (ZuUnlikely(!on_poll(*source, skb)))
			goto out_discarded;
		break;
#endif

	default:
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded unsupported PGM type packet."));
		goto out_discarded;
	}

	return true;
out_discarded:
	if (*source)
		(*source)->cumulative_stats[RxCounter::PacketsDiscarded]++;
	else if (can_send_data)
		cumulative_stats[TxCounter::PacketsDiscarded]++;
	return false;
}

/* process a pgm packet
 *
 * returns TRUE on valid processed packet, returns FALSE on discarded packet.
 */
bool
Socket::on_pgm(
	struct PacketBuf* const __restrict__ skb,
	struct sockaddr*      const __restrict__ src_addr,
	struct sockaddr*      const __restrict__ dst_addr,
	Peer**		    __restrict__ source
	)
{
/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(NULL != src_addr);
	ZmAssert(NULL != dst_addr);
	ZmAssert(NULL != source);

#ifdef RECV_DEBUG
	char saddr[INET6_ADDRSTRLEN], daddr[INET6_ADDRSTRLEN];
	sockaddrNtop (src_addr, saddr, sizeof(saddr));
	sockaddrNtop (dst_addr, daddr, sizeof(daddr));
	ZmqPGM_LOG_DEBUG ("on_pgm (sock:%p skb:%p src-addr:%s dst-addr:%s source:%p)",
		(const void*)this, (const void*)skb, saddr, daddr, (const void*)source);
#endif

	if (ZmqPGM_IS_DOWNSTREAM (skb->pgmHeader->type))
		return on_downstream(skb, src_addr, dst_addr, source);
	if (skb->pgmHeader->dport == tsi.sport)
	{
		if (ZmqPGM_IS_UPSTREAM (skb->pgmHeader->type) ||
		    ZmqPGM_IS_PEER (skb->pgmHeader->type))
		{
			return on_upstream(skb);
		}
	}
	else if (ZmqPGM_IS_PEER (skb->pgmHeader->type))
		return on_peer(skb, source);

	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Discarded unknown PGM packet."));
	if (can_send_data)
		cumulative_stats[TxCounter::PacketsDiscarded]++;
	return false;
}

/* data incoming on receive sockets, can be from a sender or receiver, or simply bogus.
 * The provider supplies the IP header for raw packets.
 *
 * recvmsgv reads a vector of apdus each contained in a IO scatter/gather array.
 *
 * can be called due to event from incoming socket(s) or timer induced data loss.
 *
 * On success, returns PGM_IO_STATUS_NORMAL and saves the count of bytes read
 * into _bytes_read.  With non-blocking sockets a block returns
 * PGM_IO_STATUS_WOULD_BLOCK.  When rate limited sending repair data, returns
 * PGM_IO_STATUS_RATE_LIMITED and caller should wait.  During recovery state,
 * returns PGM_IO_STATUS_TIMER_PENDING and caller should also wait.  On
 * unrecoverable dataloss, returns PGM_IO_STATUS_CONN_RESET.  If connection is
 * closed, returns PGM_IO_STATUS_EOF.  On error, returns PGM_IO_STATUS_ERROR.
 */

int
Socket::receiveMessage(MsgVec &message, size_t &bytes)
{
	int status = IOStatus::WouldBlock;

/* shutdown */
	if (ZuUnlikely(lock.readtrylock()))
		return IOStatus::Error;

/* state */
	if (ZuUnlikely(!is_bound || is_destroyed))
	{
		lock.readunlock();
		return IOStatus::Error;
	}

/* pre-conditions */
	ZmAssert(NULL != rx_buffer);
	ZmAssert(max_tpdu > 0);
	if (can_recv_data) {
		ZmAssert(peerIndex);
		ZmAssert(uint64_t(nak_bo_ivl) > uint64_t(1));
	}

/* receiver */
	receiver_mutex.lock();

	if (ZuUnlikely(is_reset)) {
		ZmAssert(pendingPeers.headPtr());
		Peer* peer = pendingPeers.headPtr();
		memcpy(&message.source, &peer->tsi, sizeof(message.source));
		if (!is_abort_on_reset)
			is_reset = !is_reset;
		receiver_mutex.unlock();
		lock.readunlock();
		return IOStatus::Reset;
	}

/* timer status */
	rxBlockedBytes = 0;
	rxRepairBlocked = false;
	if (timer_check() &&
	    !timer_dispatch())
	{
/* block on send-in-recv */
		status = IOStatus::RateLimited;
	}
/* NAK status */
	else if (can_send_data && !on_deferred_nak())
		status = IOStatus::RateLimited;

	size_t bytes_read = 0;
	unsigned data_read = 0;
	auto pmsg = &message;
	const auto msg_end = &message;

	sockaddr_storage src{}, dst{};

	if (ZuUnlikely(0 == ++(last_commit)))
		++(last_commit);

	/* second, flush any remaining contiguous messages from previous call(s) */
	if (pendingPeers.headPtr()) {
		if (0 != flush_peers_pending(&pmsg, msg_end, &bytes_read, &data_read))
			goto out;
/* returns on: reset or full buffer */
	}

recv_again:
	if (!dequeue(src, dst)) goto out;

	{
	const auto parsed = udp_encap_ucast_port ?
		rx_buffer->parse_udp_encap() :
		rx_buffer->parse_raw(reinterpret_cast<sockaddr*>(&dst));
	if (ZuUnlikely(parsed != PacketStatus::Valid)) {
		ZiLOG(Debug, "Zmq.PGM", PacketStatus::name(parsed));
		if (can_send_data) {
			if (parsed == PacketStatus::Checksum)
			  ++cumulative_stats[TxCounter::CksumErrors];
			++cumulative_stats[TxCounter::PacketsDiscarded];
		}
		goto recv_again;
	}

	Peer* source = NULL;
	if (ZuUnlikely(!on_pgm(rx_buffer, (struct sockaddr*)&src, (struct sockaddr*)&dst,
	  &source)))
		goto recv_again;

/* check whether this source has waiting data */
	if (source && source->has_pending()) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR("New pending data."));
		peer_set_pending(source);
	}

	}

/* flush any congtiguous packets generated by the receipt of this packet */
	if (pendingPeers.headPtr())
	{
		if (0 != flush_peers_pending(&pmsg, msg_end, &bytes_read, &data_read))
		{
/* recv vector is now full */
			goto out;
		}
	}

	if (pmsg <= msg_end) goto recv_again;

out:
	if (0 == data_read)
	{
/* report data loss */
		if (ZuUnlikely(is_reset)) {
			ZmAssert(pendingPeers.headPtr());
			Peer* peer = pendingPeers.headPtr();
			memcpy(&message.source, &peer->tsi, sizeof(message.source));
			if (!is_abort_on_reset)
				is_reset = !is_reset;
			receiver_mutex.unlock();
			lock.readunlock();
			return IOStatus::Reset;
		}
		receiver_mutex.unlock();
		lock.readunlock();
		if (IOStatus::WouldBlock == status &&
		    ( can_send_data ||
		      ( can_recv_data && peers.headPtr() )))
		{
			status = IOStatus::TimerPending;
		}
		return status;
	}

	bytes = bytes_read;
	receiver_mutex.unlock();
	lock.readunlock();
	return IOStatus::Normal;
}

/* eof */

} // namespace Zmq::PGMImpl

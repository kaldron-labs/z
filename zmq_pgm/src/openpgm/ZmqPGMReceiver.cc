/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM receiver socket.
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
#include <zof/ZuSpan.hh>
#include <impl/ZmqPGMI18n_.hh>
#include <new>

#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMReceiver_.hh>
#include <impl/ZmqPGMSocket_.hh>
#include <impl/ZmqPGMSeqList_.hh>
#include <impl/ZmqPGMNet_.hh>

namespace Zmq::PGMImpl {

//#define RECEIVER_DEBUG
//#define SPM_DEBUG



static bool on_dlr_poll (Socket*const __restrict__, Peer*const __restrict__,
  struct PacketBuf*const __restrict__);


/* helpers for pgm_peer_t */


static inline
Time
next_nak_rb_expiry (
	const RxWindow*	window
	)
{
	const struct PacketBuf* skb;
	const RxWindowState* state;

	ZmAssert(NULL != window);
	ZmAssert(NULL != window->nak_backoff_queue.tailPtr());

	skb = PacketBuf::fromRepair(window->nak_backoff_queue.tailPtr());
	state = &skb->rxState;
	return state->timer_expiry;
}

static inline
Time
next_nak_rpt_expiry (
	const RxWindow*	window
	)
{
	const struct PacketBuf* skb;
	const RxWindowState* state;

	ZmAssert(NULL != window);
	ZmAssert(NULL != window->wait_ncf_queue.tailPtr());

	skb = PacketBuf::fromRepair(window->wait_ncf_queue.tailPtr());
	state = &skb->rxState;
	return state->timer_expiry;
}

static inline
Time
next_nak_rdata_expiry (
	const RxWindow*	window
	)
{
	const struct PacketBuf* skb;
	const RxWindowState* state;

	ZmAssert(NULL != window);
	ZmAssert(NULL != window->wait_data_queue.tailPtr());

	skb = PacketBuf::fromRepair(window->wait_data_queue.tailPtr());
	state = &skb->rxState;
	return state->timer_expiry;
}

/* calculate ACK_RB_IVL.
 */
uint32_t
Socket::ack_rb_ivl()
{
/* pre-conditions */
	ZmAssert(use_pgmcc);
	ZmAssert(uint64_t(ack_bo_ivl) > uint64_t(1));

	return 1 + (ack_bo_ivl > 1 ? rand_.randInt(ack_bo_ivl - 2) : 0);
}

/* calculate NAK_RB_IVL as random time interval 1 - NAK_BO_IVL.
 */
uint32_t
Socket::nak_rb_ivl()
{
/* pre-conditions */
	ZmAssert(uint64_t(nak_bo_ivl) > uint64_t(1));

	return 1 + (nak_bo_ivl > 1 ? rand_.randInt(nak_bo_ivl - 2) : 0);
}

/* mark sequence as recovery failed.
 */

void
Socket::cancel_skb(
	Peer*		    __restrict__ peer,
	const struct PacketBuf* __restrict__ skb,
	const Time		     now
	)
{
	ZmAssert(NULL != peer);
	ZmAssert(NULL != skb);
	ZmAssert(uint64_t(now) >= uint64_t(skb->tstamp));

	ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW, ZmqPGM_TR("Lost data #%u due to cancellation."),
	  skb->sequence);

	const uint32_t fail_time = (uint32_t)(now - skb->tstamp);
	if (!peer->max_fail_time)
		peer->max_fail_time = peer->min_fail_time = fail_time;
	else if (fail_time > peer->max_fail_time)
		peer->max_fail_time = fail_time;
	else if (fail_time < peer->min_fail_time)
		peer->min_fail_time = fail_time;

	peer->window->lost(skb->sequence);
	ZmqPGM_HISTOGRAM_TIMES("Rx.FailTime", fail_time);

/* mark receiver window for flushing on next recv() */
	peer_set_pending(peer);
}

/* check whether this receiver is the designated acker for the source
 */

bool
Socket::is_acker(
	const Peer*	    __restrict__ peer,
	const struct PacketBuf* __restrict__ skb
	) const
{
	struct sockaddr_storage acker_nla;

/* pre-conditions */
	ZmAssert(NULL != peer);
	ZmAssert(NULL != skb);
	ZmAssert(NULL != skb->pgmccDataOpt);

	nlaToSockAddr (&skb->pgmccDataOpt->opt_nla_afi, (struct sockaddr*)&acker_nla);
	return (0 == sockaddrCmp ((struct sockaddr*)&acker_nla, (const struct
	  sockaddr*)&send_addr));
}

/* is the source holding an acker election
 */

bool
PacketBuf::is_acker_election() const
{
	ZmAssert(NULL != pgmccDataOpt);

	const unsigned acker_afi = pgmccDataOpt->opt_nla_afi;
	switch (acker_afi) {
	case AFI_IP:
		if (INADDR_ANY == pgmccDataOpt->opt_nla.s_addr)
			return true;
		break;

	case AFI_IP6:
		if (0 == memcmp (&pgmccDataOpt->opt_nla, &in6addr_any, sizeof(in6addr_any)))
			return true;
		break;

	default: break;
	}

	return false;
}

void
Socket::addAck(Peer* peer, Time expiry)
{
	ZmAssert(!peer->ack_rb_expiry);
	peer->ack_rb_expiry = expiry;
	pendingAcks.unshiftNode(static_cast<PeerNode*>(peer));
}

void
Socket::removeAck(Peer* peer)
{
	ZmAssert(peer->ack_rb_expiry);
	pendingAcks.delNode(static_cast<PeerNode*>(peer));
	peer->ack_rb_expiry = 0;
}

Peer::~Peer()
{
	if (window) window->destroy();
}

bool
PacketBuf::parseData()
{
	if (wire().length() < sizeof(Data)) return false;

	dataHeader = static_cast<Data*>(data);
	fragmentOpt = nullptr;
	pgmccDataOpt = nullptr;
	unsigned optionBytes = 0;
	if (pgmHeader->options & PacketFlags::Present()) {
		const bool valid = scanOptions(sizeof(Data), [this](unsigned type,
		  ZuBSpan bytes) {
			auto body = const_cast<uint8_t*>(bytes.data());
			switch (type) {
			case Option::Fragment:
				if (bytes.length() < sizeof(OptFragment)) return false;
				fragmentOpt = reinterpret_cast<OptFragment*>(body);
				break;
			case Option::PGMCCData:
				if (bytes.length() < sizeof(OptPgmccData)) return false;
				pgmccDataOpt = reinterpret_cast<OptPgmccData*>(body);
				break;
			}
			return true;
		}, &optionBytes);
		if (!valid) return false;
	}
	pull(sizeof(Data) + optionBytes);
	return true;
}

/* a peer in the context of the sock is another party on the network sending PGM
 * packets.  for each peer we need a receive window and network layer address (nla) to
 * which nak requests can be forwarded to.
 *
 * on success, returns new peer object.
 */

Peer*
Socket::new_peer(
	const TSI*       const __restrict__ tsi,
	const struct sockaddr* const __restrict__ src_addr,
	const socklen_t			      src_addrlen,
	const struct sockaddr* const __restrict__ dst_addr,
	const socklen_t			      dst_addrlen,
	const Time		      now
	)
{
/* pre-conditions */
	ZmAssert(NULL != src_addr);
	ZmAssert(src_addrlen > 0);
	ZmAssert(NULL != dst_addr);
	ZmAssert(dst_addrlen > 0);

#ifdef ZmqPGM_DEBUG
	char saddr[INET6_ADDRSTRLEN], daddr[INET6_ADDRSTRLEN];
	sockaddrNtop (src_addr, saddr, sizeof(saddr));
	sockaddrNtop (dst_addr, daddr, sizeof(daddr));
	ZmqPGM_LOG_DEBUG
	  ("pgm_new_peer (sock:%p tsi:%s src-addr:%s src-addrlen:%u dst-addr:%s dst-addrlen:%u)",
		(void*)this, tsi->text().terminate(), saddr, (unsigned)src_addrlen, daddr,
		  (unsigned)dst_addrlen);
#endif

	ZmRef<PeerNode> owner = new PeerNode{};
	auto* peer = owner.ptr();
	peer->expiry = now + peer_expiry;
	peer->tsi = *tsi;
	memcpy (&peer->group_nla, dst_addr, dst_addrlen);
	memcpy (&peer->local_nla, src_addr, src_addrlen);
/* port at same location for sin/sin6 */
	((struct sockaddr_in*)&peer->local_nla)->sin_port = ZuBE<uint16_t> (udp_encap_ucast_port);
	((struct sockaddr_in*)&peer->nla)->sin_port       = ZuBE<uint16_t> (udp_encap_ucast_port);

/* lock on rx window */
	peer->window = RxWindow::create(&peer->tsi,
					max_tpdu,
					rxw_sqns,
					rxw_secs,
					rxw_max_rte,
					ack_c_p);
	peer->spmr_expiry = now + spmr_expiry;

	peers_lock.lock();
	peerIndex->addNode(peer);
	peers.unshiftNode(peer);
	peers_lock.unlock();

	timer_lock();
	if (timeAfter( next_poll, peer->spmr_expiry ))
		next_poll = peer->spmr_expiry;
	timer_unlock();
	return peer;
}

/* copy any contiguous buffers in the peer list to the provided
 * message vector.
 * returns -PGM_SOCK_ENOBUFS if the vector is full, returns -PGM_SOCK_ECONNRESET if
 * data loss is detected, returns 0 when all peers flushed.
 */

int
Socket::flush_peers_pending(
	struct MsgVec**    	       __restrict__	pmsg,
	const struct MsgVec* const		msg_end,
	  /* at least pmsg + 1, same object */
	size_t*		 	 const __restrict__	bytes_read,	/* added to, not set */
	unsigned*	 	 const __restrict__	data_read
	)
{
	int retval = 0;

/* pre-conditions */
	ZmAssert(NULL != pmsg);
	ZmAssert(NULL != *pmsg);
	ZmAssert(NULL != msg_end);
	ZmAssert(NULL != bytes_read);
	ZmAssert(NULL != data_read);

	ZmqPGM_LOG_DEBUG
	  ("pgm_flush_peers_pending (sock:%p pmsg:%p msg-end:%p bytes-read:%p data-read:%p)",
		(const void*)this, (const void*)pmsg, (const void*)msg_end,
		  (const void*)bytes_read, (const void*)data_read);

	while (pendingPeers.headPtr())
	{
		Peer* peer = pendingPeers.headPtr();
		if (peer->last_commit && peer->last_commit < last_commit)
			peer->window->remove_commit();
		auto message = *pmsg;
		const ssize_t peer_bytes = peer->window->readv(pmsg,
		  (unsigned)(msg_end - *pmsg + 1));

		if (peer->last_cumulative_losses != ((RxWindow*)peer->window)->cumulative_losses)
		{
			is_reset = true;
			peer->lost_count = ((RxWindow*)peer->window)->cumulative_losses -
			  peer->last_cumulative_losses;
			peer->last_cumulative_losses =
			  ((RxWindow*)peer->window)->cumulative_losses;
		}

		if (peer_bytes >= 0)
		{
			for (auto out = message; out != *pmsg; ++out)
				memcpy(&out->source, &peer->tsi, sizeof(out->source));
			if (*pmsg == message + 1 && !peer->window->is_fec_available &&
			    message->msgv_len == 1 && message->msgv_skb[0]->backing) {
				auto packet = message->msgv_skb[0];
				auto offset = static_cast<uint8_t*>(packet->data) -
				  packet->backing->data();
				auto length = packet->len;
				message->backing = packet->backing;
				peer->window->remove_commit();
				message->backing->skip += offset;
				message->backing->length = length;
				message->msgv_len = 0;
			}
			(*bytes_read) += peer_bytes;
			(*data_read)  ++;
			peer->last_commit = last_commit;
			if (*pmsg > msg_end) {			/* commit full */
				retval = -ZmqPGM_SOCK_ENOBUFS;
				break;
			}
		} else
			peer->last_commit = 0;
		if (ZuUnlikely(is_reset)) {
			retval = -ZmqPGM_SOCK_ECONNRESET;
			break;
		}
/* clear this reference and move to next */
		pendingPeers.shift();
		peer->pending = false;
	}

	return retval;
}

/* edge trigerred has receiver pending events
 */

bool
Peer::has_pending()
{
/* pre-conditions */

	if (!pending && ((RxWindow*)window)->has_event) {
		((RxWindow*)window)->has_event = 0;
		return true;
	}
	return false;
}

/* set receiver in pending event queue
 */

void
Socket::peer_set_pending(
	Peer* const __restrict__ peer
	)
{
/* pre-conditions */
	ZmAssert(NULL != peer);

	if (peer->pending) return;
	peer->pending = true;
	pendingPeers.unshiftNode(static_cast<PeerNode*>(peer));
}

/* SPM indicate start of a session, continued presence of a session, or flushing final packets
 * of a session.
 *
 * returns TRUE on valid packet, FALSE on invalid packet or duplicate SPM sequence number.
 */

bool
Socket::on_spm(
	Peer*	      const __restrict__ source,
	struct PacketBuf* const __restrict__ skb
	)
{
	const struct Spm	*spm;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG("pgm_on_spm (sock:%p source:%p skb:%p)",
		(const void*)this, (const void*)source, (const void*)skb);

	if (ZuUnlikely(!skb->verify_spm())) {
		ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Discarded invalid SPM."));
		source->cumulative_stats[RxCounter::MalformedSpms]++;
		return false;
	}

	spm  = (struct Spm *)skb->data;
	const uint32_t spm_sqn = spm->spm_sqn;

/* check for advancing sequence number, or first SPM */
	if (ZuLikely(uint32Gte (spm_sqn, source->spm_sqn)))
	{
/* copy NLA for replies */
		nlaToSockAddr (&spm->spm_nla_afi, (struct sockaddr*)&source->nla);

/* save sequence number */
		source->spm_sqn = spm_sqn;

/* update receive window */
		const Time nak_rb_expiry = skb->tstamp + nak_rb_ivl();
		const unsigned naks = source->window->update(
						      spm->spm_lead,
						      spm->spm_trail,
						      skb->tstamp,
						      nak_rb_expiry);
		if (naks) {
			timer_lock();
			if (timeAfter (next_poll, nak_rb_expiry))
				next_poll = nak_rb_expiry;
			timer_unlock();
		}

/* mark receiver window for flushing on next recv() */
		if (source->window->cumulative_losses != source->last_cumulative_losses &&
		    !source->pending)
		{
			is_reset = true;
			source->lost_count = source->window->cumulative_losses -
			  source->last_cumulative_losses;
			source->last_cumulative_losses = source->window->cumulative_losses;
			peer_set_pending(source);
		}
	}
	else
	{	/* does not advance SPM sequence number */
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Discarded duplicate SPM."));
		source->cumulative_stats[RxCounter::DupSpms]++;
		return false;
	}

/* Check whether the peer can generate parity packets. */
	if (skb->pgmHeader->options & PacketFlags::Present()) {
		const unsigned offset = source->nla.ss_family == AF_INET6 ?
			sizeof(Spm6) : sizeof(Spm);
		const OptParityPrm* parity = nullptr;
		const bool valid = skb->scanOptions(offset, [&parity](unsigned type,
		  ZuBSpan body) {
			if (type != Option::ParityPrm) return true;
			if (body.length() < sizeof(OptParityPrm)) return false;
			parity = reinterpret_cast<const OptParityPrm*>(body.data());
			const uint32_t groupSize = parity->parity_prm_tgs;
			return (parity->opt_reserved & ZmqPGM_PARITY_PRM_MASK) &&
				groupSize >= 2 && groupSize <= 128 &&
				  !(groupSize & (groupSize - 1));
		});
		if (!valid) {
			ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_NETWORK, ZmqPGM_TR(
			  "Discarded malformed SPM."));
			source->cumulative_stats[RxCounter::MalformedSpms]++;
			return false;
		}
		if (parity) {
			source->has_proactive_parity = parity->opt_reserved &
			  ZmqPGM_PARITY_PRM_PRO;
			source->has_ondemand_parity = parity->opt_reserved &
			  ZmqPGM_PARITY_PRM_OND;
			source->is_fec_enabled = 1;
			source->window->update_fec(parity->parity_prm_tgs);
		}
	}

/* either way bump expiration timer */
	source->expiry = skb->tstamp + peer_expiry;
	source->spmr_expiry = 0;
	if (source->spmr_tstamp > 0) {
		ZmqPGM_HISTOGRAM_TIMES("Rx.SpmRequestResponseTime",
		  skb->tstamp - source->spmr_tstamp);
		source->spmr_tstamp = 0;
	}
	return true;
}

/* Multicast peer-to-peer NAK handling, pretty much the same as a NCF but different direction
 *
 * if NAK is valid, returns TRUE.  on error, FALSE is returned.
 */

bool
Socket::on_peer_nak(
	Peer*	      const __restrict__ peer,
	struct PacketBuf* const __restrict__ skb
	)
{
	const struct Nak   *nak;
	const struct Nak6  *nak6;
	struct sockaddr_storage nak_src_nla, nak_grp_nla;
	bool			found_nak_grp = false;
	int			ncf_status;

/* pre-conditions */
	ZmAssert(NULL != peer);
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_peer_nak (sock:%p peer:%p skb:%p)",
		(const void*)this, (const void*)peer, (const void*)skb);

	if (ZuUnlikely(!skb->verify_nak()))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded invalid multicast NAK."));
		peer->cumulative_stats[RxCounter::NakErrors]++;
		return false;
	}

	nak  = (struct Nak *)skb->data;
	nak6 = (struct Nak6*)skb->data;

/* NAK_SRC_NLA must not contain our sock unicast NLA */
	nlaToSockAddr (&nak->nak_src_nla_afi, (struct sockaddr*)&nak_src_nla);
	if (ZuUnlikely(sockaddrCmp ((struct sockaddr*)&nak_src_nla,
	  (struct sockaddr*)&send_addr) == 0))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded multicast NAK on NLA mismatch."));
		return false;
	}

/* NAK_GRP_NLA contains one of our sock receive multicast groups: the sources send multicast group
 * */
	nlaToSockAddr ((AF_INET6 == nak_src_nla.ss_family) ? &nak6->nak6_grp_nla_afi :
	  &nak->nak_grp_nla_afi, (struct sockaddr*)&nak_grp_nla);
	for (unsigned i = 0; i < recv_gsr_len; i++)
	{
		if (sockaddrCmp ((struct sockaddr*)&nak_grp_nla,
		  (struct sockaddr*)&recv_gsr[i].gsr_group) == 0)
		{
			found_nak_grp = true;
			break;
		}
	}

	if (ZuUnlikely(!found_nak_grp)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded multicast NAK on multicast group mismatch."));
		return false;
	}

/* handle as NCF */
	ncf_status = peer->window->confirm(
				      nak->nak_sqn,
				      skb->tstamp,
				      skb->tstamp + nak_rdata_ivl,
				      skb->tstamp + nak_rb_ivl());
	if (RxResult::Updated == ncf_status || RxResult::Appended == ncf_status)
		peer->cumulative_stats[RxCounter::SelectiveNaksSuppressed]++;

	if (skb->pgmHeader->options & PacketFlags::Present()) {
		PacketBuf::SeqSpan sequences;
		const unsigned offset = nak_src_nla.ss_family == AF_INET6 ?
			sizeof(Nak6) : sizeof(Nak);
		if (!skb->nakList(offset, sequences)) {
			ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_NETWORK, ZmqPGM_TR(
			  "Discarded malformed multicast NAK."));
			peer->cumulative_stats[RxCounter::MalformedNcfs]++;
			return false;
		}
		for (uint32_t sequence : sequences) {
			ncf_status = peer->window->confirm(
						      sequence,
						      skb->tstamp,
						      skb->tstamp + nak_rdata_ivl,
						      skb->tstamp + nak_rb_ivl());
			if (RxResult::Updated == ncf_status || RxResult::Appended == ncf_status)
				peer->cumulative_stats[RxCounter::SelectiveNaksSuppressed]++;
		}
	}

/* mark receiver window for flushing on next recv() */
	if (peer->window->cumulative_losses != peer->last_cumulative_losses &&
	    !peer->pending)
	{
		is_reset = true;
		peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
		peer->last_cumulative_losses = peer->window->cumulative_losses;
		peer_set_pending(peer);
	}
	return true;
}

/* NCF confirming receipt of a NAK from this sock or another on the LAN segment.
 *
 * Packet contents will match exactly the sent NAK, although not really that helpful.
 *
 * if NCF is valid, returns TRUE.  on error, FALSE is returned.
 */

bool
Socket::on_ncf(
	Peer*	      const __restrict__ source,
	struct PacketBuf* const __restrict__ skb
	)
{
	const struct Nak   *ncf;
	const struct Nak6  *ncf6;
	struct sockaddr_storage ncf_src_nla, ncf_grp_nla;
	int			ncf_status;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_ncf (sock:%p source:%p skb:%p)",
		(const void*)this, (const void*)source, (const void*)skb);

	if (ZuUnlikely(!skb->verify_ncf()))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Discarded invalid NCF."));
		source->cumulative_stats[RxCounter::MalformedNcfs]++;
		return false;
	}

	ncf  = (struct Nak *)skb->data;
	ncf6 = (struct Nak6*)skb->data;

/* NCF_SRC_NLA may contain our sock unicast NLA, we don't really care */
	nlaToSockAddr (&ncf->nak_src_nla_afi, (struct sockaddr*)&ncf_src_nla);

#if 0
	if (PGM(sockaddrCmp ((struct sockaddr*)&ncf_src_nla, (struct sockaddr*)&send_addr) != 0))
	  {
		g_trace ("INFO", "Discarded NCF on NLA mismatch.");
		peer->cumulative_stats[RxCounter::PacketsDiscarded]++;
		return false;
	}
#endif

/* NCF_GRP_NLA contains our sock multicast group */
	nlaToSockAddr ((AF_INET6 == ncf_src_nla.ss_family) ? &ncf6->nak6_grp_nla_afi :
	  &ncf->nak_grp_nla_afi, (struct sockaddr*)&ncf_grp_nla);

/* copy scope id from multicast socket */
	if (AF_INET6 == family)
	{
		((struct sockaddr_in6*)&ncf_grp_nla)->sin6_scope_id =
		  ((struct sockaddr_in6*)&send_gsr.gsr_group)->sin6_scope_id;
	}

	if (ZuUnlikely(sockaddrCmp ((struct sockaddr*)&ncf_grp_nla,
	  (struct sockaddr*)&send_gsr.gsr_group) != 0))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Discarded NCF on multicast group mismatch."));
		return false;
	}

	const Time ncf_rdata_ivl = skb->tstamp + nak_rdata_ivl;
	const Time ncf_rb_ivl    = skb->tstamp + nak_rb_ivl();
	ncf_status = source->window->confirm(
				      ncf->nak_sqn,
				      skb->tstamp,
				      ncf_rdata_ivl,
				      ncf_rb_ivl);
	if (RxResult::Updated == ncf_status || RxResult::Appended == ncf_status)
	{
		const Time ncf_ivl = (RxResult::Appended == ncf_status) ? ncf_rb_ivl :
		  ncf_rdata_ivl;
		timer_lock();
		if (timeAfter (next_poll, ncf_ivl)) {
			next_poll = ncf_ivl;
		}
		timer_unlock();
		source->cumulative_stats[RxCounter::SelectiveNaksSuppressed]++;
	}

	if (skb->pgmHeader->options & PacketFlags::Present()) {
		PacketBuf::SeqSpan sequences;
		const unsigned offset = ncf_src_nla.ss_family == AF_INET6 ?
			sizeof(Nak6) : sizeof(Nak);
		if (!skb->nakList(offset, sequences)) {
			ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_NETWORK, ZmqPGM_TR(
			  "Discarded malformed NCF."));
			source->cumulative_stats[RxCounter::MalformedNcfs]++;
			return false;
		}
		for (uint32_t sequence : sequences) {
			ncf_status = source->window->confirm(
						      sequence,
						      skb->tstamp,
						      ncf_rdata_ivl,
						      ncf_rb_ivl);
			if (RxResult::Updated == ncf_status || RxResult::Appended == ncf_status)
				source->cumulative_stats[RxCounter::SelectiveNaksSuppressed]++;
		}
	}

/* mark receiver window for flushing on next recv() */
	if (source->window->cumulative_losses != source->last_cumulative_losses &&
	    !source->pending)
	{
		is_reset = true;
		source->lost_count = source->window->cumulative_losses -
		  source->last_cumulative_losses;
		source->last_cumulative_losses = source->window->cumulative_losses;
		peer_set_pending(source);
	}
	return true;
}

/* send SPM-request to a new peer, this packet type has no contents
 *
 * on success, TRUE is returned, if operation would block FALSE is
 * returned.
 */

bool
Socket::send_spmr(
	Peer* const __restrict__ source
	)
{
	char		  *buf;
	struct Header *header;
	ssize_t		   sent;

/* pre-conditions */
	ZmAssert(NULL != source);

	ZmqPGM_LOG_DEBUG ("send_spmr (sock:%p source:%p)",
		(const void*)this, (const void*)source);

	const size_t tpdu_length = sizeof(struct Header);
	auto backing = wireBuffer(tpdu_length, false);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	header = (struct Header*)buf;
	memcpy (header->gsi, &source->tsi.gsi, sizeof(GSI));
/* dport & sport reversed communicating upstream */
	header->sport	= dport;
	header->dport	= source->tsi.sport;
	header->type	= PacketType::SPMR;
	header->options	= 0;
	header->tsduLength	= 0;
	header->checksum	= 0;
	header->checksum	= csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

// Each submission has its own link and IP headroom.
	for (unsigned i = 0; i < recv_gsr_len; i++) {
		auto multicast = wireBuffer(tpdu_length, false);
		if (!multicast) break;
		memcpy(multicast->data(), buf, tpdu_length);
		auto group = reinterpret_cast<sockaddr*>(&recv_gsr[i].gsr_group);
		send_packet(false, nullptr, false, tpdu_length,
			group, sockaddrLen(group), ZuMv(multicast));
	}

/* send unicast SPMR with regular TTL */
	sent = send_packet(
			   false,
			   NULL,
			   false,
			   tpdu_length,
			   (struct sockaddr*)&source->local_nla,
			   sockaddrLen ((struct sockaddr*)&source->local_nla), ZuMv(backing));
	if (sent < 0) return false;

	cumulative_stats[TxCounter::BytesSent] += tpdu_length * 2;
	return true;
}

/* send selective NAK for one sequence number.
 *
 * on success, TRUE is returned, returns FALSE if would block on operation.
 */

bool
Socket::send_nak(
	Peer* const __restrict__ source,
	const uint32_t		   sequence
	)
{
	size_t		   tpdu_length;
	char		  *buf;
	struct Header *header;
	struct Nak	  *nak;
	struct Nak6   *nak6;
	ssize_t		   sent;

/* pre-conditions */
	ZmAssert(NULL != source);

	ZmqPGM_LOG_DEBUG ("send_nak (sock:%p peer:%p sequence:%" PRIu32 ")",
		(void*)this, (void*)source, sequence);

	tpdu_length = sizeof(struct Header) + sizeof(struct Nak);
	if (AF_INET6 == source->nla.ss_family)
		tpdu_length += sizeof(struct Nak6) - sizeof(struct Nak);
	auto backing = wireBuffer(tpdu_length, true);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	header = (struct Header*)buf;
	nak  = (struct Nak *)(header + 1);
	nak6 = (struct Nak6*)(header + 1);
	memcpy (header->gsi, &source->tsi.gsi, sizeof(GSI));

/* dport & sport swap over for a nak */
	header->sport	= dport;
	header->dport	= source->tsi.sport;
	header->type        = PacketType::NAK;
	header->options     = 0;
	header->tsduLength = 0;

/* NAK */
	nak->nak_sqn		= sequence;

/* source nla */
	sockaddrToNla ((struct sockaddr*)&source->nla, (char*)&nak->nak_src_nla_afi);

/* group nla: we match the NAK NLA to the same as advertised by the source, we might
 * be listening to multiple multicast groups
 */
	sockaddrToNla ((struct sockaddr*)&source->group_nla,
				(AF_INET6 == source->nla.ss_family) ?
				  (char*)&nak6->nak6_grp_nla_afi : (char*)&nak->nak_grp_nla_afi);

	header->checksum    = 0;
	header->checksum	= csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   false,			/* not rate limited */
			   NULL,
			   true,			/* with router alert */
			   tpdu_length,
			   (struct sockaddr*)&source->nla,
			   sockaddrLen((struct sockaddr*)&source->nla), ZuMv(backing));
	if (sent < 0) return false;

	source->cumulative_stats[RxCounter::SelectiveNakPacketsSent]++;
	source->cumulative_stats[RxCounter::SelectiveNaksSent]++;
	return true;
}

/* Send a parity NAK requesting on-demand parity packet generation.
 *
 * on success, TRUE is returned, returns FALSE if operation would block.
 */

bool
Socket::send_parity_nak(
	Peer* const __restrict__ source,
	const uint32_t		   nak_tg_sqn,	/* transmission group (shifted) */
	const uint32_t		   nak_pkt_cnt	/* count of parity packets to request */
	)
{
	size_t		   tpdu_length;
	char		  *buf;
	struct Header *header;
	struct Nak	  *nak;
	struct Nak6   *nak6;
	ssize_t		   sent;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(nak_pkt_cnt > 0);

	ZmqPGM_LOG_DEBUG ("send_parity_nak (sock:%p source:%p nak-tg-sqn:%" PRIu32
	  " nak-pkt-cnt:%" PRIu32 ")",
		(void*)this, (void*)source, nak_tg_sqn, nak_pkt_cnt);

	tpdu_length = sizeof(struct Header) + sizeof(struct Nak);
	if (AF_INET6 == source->nla.ss_family)
		tpdu_length += sizeof(struct Nak6) - sizeof(struct Nak);
	auto backing = wireBuffer(tpdu_length, true);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	header = (struct Header*)buf;
	nak  = (struct Nak *)(header + 1);
	nak6 = (struct Nak6*)(header + 1);
	memcpy (header->gsi, &source->tsi.gsi, sizeof(GSI));

/* dport & sport swap over for a nak */
	header->sport	= dport;
	header->dport	= source->tsi.sport;
	header->type        = PacketType::NAK;
	header->options     = PacketFlags::Parity();	/* this is a parity packet */
	header->tsduLength = 0;

/* NAK */
	nak->nak_sqn		= nak_tg_sqn | (nak_pkt_cnt - 1);

/* source nla */
	sockaddrToNla ((struct sockaddr*)&source->nla, (char*)&nak->nak_src_nla_afi);

/* group nla: we match the NAK NLA to the same as advertised by the source, we might
 * be listening to multiple multicast groups
 */
	sockaddrToNla ((struct sockaddr*)&source->group_nla,
				(AF_INET6 == source->nla.ss_family) ?
				  (char*)&nak6->nak6_grp_nla_afi : (char*)&nak->nak_grp_nla_afi );
	header->checksum    = 0;
	header->checksum	= csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   false,		/* not rate limited */
			   NULL,
			   true,		/* with router alert */
			   tpdu_length,
			   (struct sockaddr*)&source->nla,
			   sockaddrLen((struct sockaddr*)&source->nla), ZuMv(backing));
	if (sent < 0) return false;

	source->cumulative_stats[RxCounter::ParityNakPacketsSent]++;
	source->cumulative_stats[RxCounter::ParityNaksSent]++;
	return true;
}

/* A NAK packet with a OPT_NAK_LIST option extension
 *
 * on success, TRUE is returned.  on error, FALSE is returned.
 */

bool
Socket::send_nak_list(
	Peer*		     const __restrict__ source,
	const struct SeqList* const __restrict__ sqn_list
	)
{
	size_t			 tpdu_length;
	char			*buf;
	struct Header	*header;
	struct Nak		*nak;
	struct Nak6		*nak6;
	struct OptHeader	*opt_header;
	struct OptLength	*opt_len;
	struct OptNakList *opt_nak_list;
	ssize_t			 sent;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(NULL != sqn_list);
	ZmAssert(uint64_t(sqn_list->len) > uint64_t(1));
	ZmAssert(uint64_t(sqn_list->len) <= uint64_t(63));

#ifdef RECEIVER_DEBUG
	char list[1024];
	sprintf (list, "%" PRIu32, sqn_list->sqn[0]);
	for (unsigned i = 1; i < sqn_list->len; i++) {
		char sequence[2 + strlen("4294967295")];
		sprintf (sequence, " %" PRIu32, sqn_list->sqn[i]);
		strcat (list, sequence);
	}
	ZmqPGM_LOG_DEBUG("send_nak_list (sock:%p source:%p sqn-list:[%s])",
		(const void*)this, (const void*)source, list);
#endif

	tpdu_length = sizeof(struct Header) +
			    sizeof(struct Nak) +
			    sizeof(struct OptLength) +		/* includes header */
			    sizeof(struct OptHeader) +
			    sizeof(uint8_t) +
			    ( (sqn_list->len-1) * sizeof(uint32_t) );
	if (AF_INET6 == source->nla.ss_family)
		tpdu_length += sizeof(struct Nak6) - sizeof(struct Nak);
	auto backing = wireBuffer(tpdu_length, false);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	if (ZuUnlikely(memGcFriendly))
		memset (buf, 0, tpdu_length);
	header = (struct Header*)buf;
	nak  = (struct Nak *)(header + 1);
	nak6 = (struct Nak6*)(header + 1);
	memcpy (header->gsi, &source->tsi.gsi, sizeof(GSI));

/* dport & sport swap over for a nak */
	header->sport	= dport;
	header->dport	= source->tsi.sport;
	header->type        = PacketType::NAK;
	header->options     = PacketFlags::Present() | PacketFlags::Network();
	header->tsduLength = 0;

/* NAK */
	nak->nak_sqn		= sqn_list->sqn[0];

/* source nla */
	sockaddrToNla ((struct sockaddr*)&source->nla, (char*)&nak->nak_src_nla_afi);

/* group nla */
	sockaddrToNla ((struct sockaddr*)&source->group_nla,
				(AF_INET6 == source->nla.ss_family) ?
					(char*)&nak6->nak6_grp_nla_afi :
					(char*)&nak->nak_grp_nla_afi);
/* OPT_NAK_LIST */
	opt_len = (AF_INET6 == source->nla.ss_family) ?
			(struct OptLength*)(nak6 + 1) :
			(struct OptLength*)(nak  + 1);
	opt_len->opt_type	= Option::Length;
	opt_len->opt_length	= sizeof(struct OptLength);
	opt_len->opt_total_length = sizeof(struct OptLength) +
						sizeof(struct OptHeader) +
						sizeof(uint8_t) +
						( (sqn_list->len-1) * sizeof(uint32_t) );
	opt_header = (struct OptHeader*)(opt_len + 1);
	opt_header->opt_reserved = 0;
	opt_header->opt_type	= Option::NAKList | ZmqPGM_OPT_END;
	opt_header->opt_length	= sizeof(struct OptHeader) + sizeof(uint8_t)
				+ ( (sqn_list->len-1) * sizeof(uint32_t) );
	opt_nak_list = (struct OptNakList*)(opt_header + 1);
	opt_nak_list->opt_reserved = 0;

	for (unsigned i = 1; i < sqn_list->len; i++)
		opt_nak_list->opt_sqn[i-1] = sqn_list->sqn[i];

	header->checksum    = 0;
	header->checksum	= csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   false,			/* not rate limited */
			   NULL,
			   false,			/* regular socket */
			   tpdu_length,
			   (struct sockaddr*)&source->nla,
			   sockaddrLen((struct sockaddr*)&source->nla), ZuMv(backing));
	if (sent < 0) return false;

	source->cumulative_stats[RxCounter::SelectiveNakPacketsSent]++;
	source->cumulative_stats[RxCounter::SelectiveNaksSent] += 1 + sqn_list->len;
	return true;
}

/* send ACK upstream to source
 *
 * on success, TRUE is returned.  on error, FALSE is returned.
 */

bool
Socket::send_ack(
	Peer*const __restrict__	source,
	const Time		now
	)
{
	size_t			       tpdu_length;
	char			      *buf;
	struct Header	      *header;
	struct Ack		      *ack;
	struct OptHeader	      *opt_header;
	struct OptLength	      *opt_len;
	struct OptPgmccFeedback *opt_pgmcc_feedback;
	ssize_t			       sent;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(use_pgmcc);

	ZmqPGM_LOG_DEBUG ("send_ack (sock:%p source:%p now:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, (void*)source, now);

	tpdu_length = sizeof(struct Header) +
			     sizeof(struct Ack) +
			     sizeof(struct OptLength) +		/* includes header */
			     sizeof(struct OptHeader) +
			     sizeof(struct OptPgmccFeedback);
	if (AF_INET6 == send_addr.ss_family)
		tpdu_length += sizeof(struct Opt6PgmccFeedback) - sizeof(struct OptPgmccFeedback);
	auto backing = wireBuffer(tpdu_length, false);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	if (ZuUnlikely(memGcFriendly))
		memset (buf, 0, tpdu_length);
	header = (struct Header*)buf;
	ack = (struct Ack*)(header + 1);
	memcpy (header->gsi, &source->tsi.gsi, sizeof(GSI));

/* dport & sport swap over for an ack */
	header->sport	= dport;
	header->dport	= source->tsi.sport;
	header->type	= PacketType::ACK;
	header->options	= PacketFlags::Present();
	header->tsduLength = 0;

/* ACK */
	ack->ack_rx_max		= source->window->lead();
	ack->ack_bitmap		= source->window->bitmap;

/* OPT_PGMCC_FEEDBACK */
	opt_len = (struct OptLength*)(ack + 1);
	opt_len->opt_type	= Option::Length;
	opt_len->opt_length	= sizeof(struct OptLength);
	opt_len->opt_total_length = sizeof(struct OptLength) +
						sizeof(struct OptHeader) +
						( (AF_INET6 == send_addr.ss_family) ?
							sizeof(struct Opt6PgmccFeedback) :
							sizeof(struct OptPgmccFeedback) );
	opt_header = (struct OptHeader*)(opt_len + 1);
	opt_header->opt_reserved = 0;
	opt_header->opt_type	= Option::PGMCCFeedback | ZmqPGM_OPT_END;
	opt_header->opt_length	= sizeof(struct OptHeader) +
				  ( (AF_INET6 == send_addr.ss_family) ?
					sizeof(struct Opt6PgmccFeedback) :
					sizeof(struct OptPgmccFeedback) );
	opt_pgmcc_feedback = (struct OptPgmccFeedback*)(opt_header + 1);
	opt_pgmcc_feedback->opt_reserved = 0;

	const uint32_t t = (uint32_t)(source->ack_last_tstamp + ZmqPGM_TO_MSECS( now -
	  source->last_data_tstamp ));
	opt_pgmcc_feedback->opt_tstamp = t;
	sockaddrToNla ((struct sockaddr*)&send_addr, (char*)&opt_pgmcc_feedback->opt_nla_afi);
	opt_pgmcc_feedback->opt_loss_rate = (uint16_t)source->window->data_loss;

	header->checksum	= 0;
	header->checksum	= csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   false,			/* not rate limited */
			   NULL,
			   false,			/* regular socket */
			   tpdu_length,
			   (struct sockaddr*)&source->nla,
			   sockaddrLen((struct sockaddr*)&source->nla), ZuMv(backing));
	if (sent < 0) return false;

	source->cumulative_stats[RxCounter::AcksSent]++;
	return true;
}

/* check all receiver windows for ACKer elections, on expiration send an ACK.
 *
 * returns TRUE on success, returns FALSE if operation would block.
 */

bool
Socket::ack_rb_state(
	Peer*__restrict__	peer,
	const Time	now
	)
{
	ZmAssert(peer && peer->window && use_pgmcc);
	if (!peer->ack_rb_expiry || now < peer->ack_rb_expiry) return true;
	removeAck(peer);
	if (!peer->nla.ss_family) return true;
	ZmAssert(!sockaddrIsAddrUnspecified(reinterpret_cast<sockaddr*>(&peer->nla)));
	return send_ack(peer, now);
}

/* check all receiver windows for packets in BACK-OFF_STATE, on expiration send a NAK.
 * update sock::next_nak_rb_timestamp for next expiration time.
 *
 * peer object is locked before entry.
 *
 * returns TRUE on success, returns FALSE if operation would block.
 */

bool
Socket::nak_rb_state(
	Peer*__restrict__	peer,
	const Time	now
	)
{
	RepairQueue*		nak_backoff_queue;
	unsigned		dropped_invalid = 0;

/* pre-conditions */
	ZmAssert(NULL != peer);
	ZmAssert(NULL != peer->window);

	ZmqPGM_LOG_DEBUG ("nak_rb_state (sock:%p peer:%p now:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, (void*)peer, now);

/* send all NAKs first, lack of data is blocking contiguous processing and its
 * better to get the notification out a.s.a.p. even though it might be waiting
 * in a kernel queue.
 *
 * alternative: after each packet check for incoming data and return to the
 * event loop.  bias for shorter loops as retry count increases.
 */
	nak_backoff_queue = &peer->window->nak_backoff_queue;
	if (NULL == nak_backoff_queue->tailPtr()) {
		ZmAssert(NULL == nak_backoff_queue->headPtr());
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Backoff queue is empty in nak_rb_state."));
		return true;
	} else {
		ZmAssert(NULL != nak_backoff_queue->headPtr());
	}

/* have not learned this peers NLA */
	const bool is_valid_nla = 0 != peer->nla.ss_family;

/* TODO: process BOTH selective and parity NAKs? */

/* calculate current transmission group for parity enabled peers */
	if (peer->has_ondemand_parity)
	{
		const uint32_t tg_sqn_mask = 0xffffffff << peer->window->tg_sqn_shift;

/* NAKs only generated previous to current transmission group */
		const uint32_t current_tg_sqn = peer->window->lead() & tg_sqn_mask;

		uint32_t nak_tg_sqn = 0;
		uint32_t nak_pkt_cnt = 0;

/* parity NAK generation */

		for (RepairQueue::Node *it = nak_backoff_queue->tailPtr(), *prev = it->prev;
		     NULL != it;
		     it = prev)
		{
			struct PacketBuf* skb	= PacketBuf::fromRepair(it);
			RxWindowState* state		= &skb->rxState;

			prev = it->prev;

/* check this packet for state expiration */
			if (timeAfterEq (now, state->timer_expiry))
			{
				if (ZuUnlikely(!is_valid_nla)) {
					dropped_invalid++;
					peer->window->lost(skb->sequence);
/* mark receiver window for flushing on next recv() */
					peer_set_pending(peer);
					continue;
				}

/* TODO: parity nak lists */
				const uint32_t tg_sqn = skb->sequence & tg_sqn_mask;
				if (	(  nak_pkt_cnt && tg_sqn == nak_tg_sqn ) ||
					( !nak_pkt_cnt && tg_sqn != current_tg_sqn )	)
				{
					peer->window->set_state(skb, PktState::WaitNCF);

					if (!nak_pkt_cnt++)
						nak_tg_sqn = tg_sqn;
					state->nak_transmit_count++;

#ifdef ZmqPGM_ABSOLUTE_EXPIRY
					state->timer_expiry += nak_rpt_ivl;
					while (timeAfterEq (now, state->timer_expiry)) {
						state->timer_expiry += nak_rpt_ivl;
						state->ncf_retry_count++;
					}
#else
					state->timer_expiry = now + nak_rpt_ivl;
#endif
					timer_lock();
					if (timeAfter (next_poll, state->timer_expiry))
						next_poll = state->timer_expiry;
					timer_unlock();
				}
				else
				{	/* different transmission group */
					break;
				}
			}
			else
			{	/* packet expires some time later */
				break;
			}
		}

		if (nak_pkt_cnt && !send_parity_nak(peer, nak_tg_sqn, nak_pkt_cnt))
			return false;
	}
	else
	{
		struct SeqList nak_list = { .len = 0 };

/* select NAK generation */

		for (RepairQueue::Node *it = nak_backoff_queue->tailPtr(), *prev = it->prev;
		     NULL != it;
		     it = prev)
		{
			struct PacketBuf* skb	= PacketBuf::fromRepair(it);
			RxWindowState* state		= &skb->rxState;

			prev = it->prev;

/* check this packet for state expiration */
			if (timeAfterEq(now, state->timer_expiry))
			{
				if (ZuUnlikely(!is_valid_nla)) {
					dropped_invalid++;
					peer->window->lost(skb->sequence);
/* mark receiver window for flushing on next recv() */
					peer_set_pending(peer);
					continue;
				}

				peer->window->set_state(skb, PktState::WaitNCF);
				nak_list.sqn[nak_list.len++] = skb->sequence;
				state->nak_transmit_count++;

/* we have two options here, calculate the expiry time in the new state relative to the current
 * state execution time, skipping missed expirations due to delay in state processing, or base
 * from the actual current time.
 */
#ifdef ZmqPGM_ABSOLUTE_EXPIRY
				state->timer_expiry += nak_rpt_ivl;
				while (timeAfterEq(now, state->timer_expiry)){
					state->timer_expiry += nak_rpt_ivl;
					state->ncf_retry_count++;
				}
#else
				state->timer_expiry = now + nak_rpt_ivl;
ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("nak_rpt_expiry in %f seconds."),
		ZmqPGM_TO_SECSF( state->timer_expiry - now ) );
#endif
				timer_lock();
				if (timeAfter (next_poll, state->timer_expiry))
					next_poll = state->timer_expiry;
				timer_unlock();

				if (nak_list.len == std::size(nak_list.sqn)) {
					if (can_send_nak && !send_nak_list(peer, &nak_list))
						return false;
					nak_list.len = 0;
				}
			}
			else
			{	/* packet expires some time later */
				break;
			}
		}

		if (can_send_nak && nak_list.len)
		{
			if (nak_list.len > 1 && !send_nak_list(peer, &nak_list))
				return false;
			else if (!send_nak(peer, nak_list.sqn[0]))
				return false;
		}

	}

	if (ZuUnlikely(dropped_invalid))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Dropped %u messages due to invalid NLA."), dropped_invalid);

/* mark receiver window for flushing on next recv() */
		if (peer->window->cumulative_losses != peer->last_cumulative_losses &&
		    !peer->pending)
		{
			is_reset = true;
			peer->lost_count = peer->window->cumulative_losses -
			  peer->last_cumulative_losses;
			peer->last_cumulative_losses = peer->window->cumulative_losses;
			peer_set_pending(peer);
		}
	}

	if (nak_backoff_queue->count_() == 0)
	{
		ZmAssert((struct rxw_packet*)nak_backoff_queue->headPtr() == NULL);
		ZmAssert((struct rxw_packet*)nak_backoff_queue->tailPtr() == NULL);
	}
	else
	{
		ZmAssert((struct rxw_packet*)nak_backoff_queue->headPtr() != NULL);
		ZmAssert((struct rxw_packet*)nak_backoff_queue->tailPtr() != NULL);
	}

	if (nak_backoff_queue->tailPtr())
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Next expiry set in %f seconds."),
			ZmqPGM_TO_SECSF(next_nak_rb_expiry(peer->window) - now));
	}
	else
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR("NAK backoff queue empty."));
	}
	return true;
}

/* check this peer for NAK state timers, uses the tail of each queue for the nearest
 * timer execution.
 *
 * returns TRUE on complete sweep, returns FALSE if operation would block.
 */

bool
Socket::check_peer_state(
	const Time	now
	)
{
/* pre-conditions */

	ZmqPGM_LOG_DEBUG ("pgm_check_peer_state (sock:%p now:%" ZmqPGM_TIME_FORMAT ")",
		(const void*)this, now);

	for (auto* node = peers.headPtr(); node;) {
		auto* peer = static_cast<Peer*>(node);
		node = static_cast<PeerOrder::Node::Ext*>(node)->next;

		if (peer->spmr_expiry)
		{
			if (timeAfterEq (now, peer->spmr_expiry))
			{
				if (can_send_nak) {
					if (!send_spmr(peer)) {
						return false;
					}
					peer->spmr_tstamp = now;
				}
				peer->spmr_expiry = 0;
			}
		}

		if (peer->ack_rb_expiry)
		{
			ZmAssert(use_pgmcc);

			if (timeAfterEq (now, peer->ack_rb_expiry))
				if (!ack_rb_state(peer, now)) {
					return false;
				}
		}

		if (peer->window->nak_backoff_queue.tailPtr())
		{
			if (timeAfterEq (now, next_nak_rb_expiry (peer->window)))
				if (!nak_rb_state(peer, now)) {
					return false;
				}
		}

		if (peer->window->wait_ncf_queue.tailPtr())
		{
			if (timeAfterEq (now, next_nak_rpt_expiry (peer->window)))
				nak_rpt_state(peer, now);
		}

		if (peer->window->wait_data_queue.tailPtr())
		{
			if (timeAfterEq (now, next_nak_rdata_expiry (peer->window)))
				nak_rdata_state(peer, now);
		}

/* expired, remove from hash table and linked list */
		if (timeAfterEq (now, peer->expiry))
		{
			if (peer->pending)
			{
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_SESSION,
				  ZmqPGM_TR("Peer expiration postponed due to committing data, "
				  "tsi %s"), peer->tsi.text().terminate());
				peer->expiry += peer_expiry;
			}
			else if (peer->window->committed_count)
			{
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_SESSION,
				  ZmqPGM_TR("Peer expiration postponed due to committed data, "
				  "tsi %s"), peer->tsi.text().terminate());
				peer->expiry += peer_expiry;
			}
			else
			{
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_SESSION,
				  ZmqPGM_TR("Peer expired, tsi %s"),
				  peer->tsi.text().terminate());
				unlinkPeer(peer);
			}
		}

	}

	return true;
}

void
Socket::unlinkPeer(Peer* peer)
{
	auto* node = static_cast<PeerNode*>(peer);
	if (peer->pending) {
		pendingPeers.delNode(node);
		peer->pending = false;
	}
	if (peer->ack_rb_expiry) removeAck(peer);
	peers.delNode(node);
	if (lastPeer == peer) lastPeer = nullptr;
	peers_lock.lock();
	peerIndex->delNode(node);
	peers_lock.unlock();
}

/* find the next state expiration time among the socks peers.
 *
 * on success, returns the earliest of the expiration parameter or next
 * peer expiration time.
 */

Time
Socket::min_receiver_expiry(
	Time	expiration		/* absolute time */
	)
{
/* pre-conditions */

	ZmqPGM_LOG_DEBUG ("pgm_min_receiver_expiry (sock:%p expiration:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, expiration);

	for (auto* node = peers.headPtr(); node;) {
		auto* peer = static_cast<Peer*>(node);
		node = static_cast<PeerOrder::Node::Ext*>(node)->next;

		if (peer->spmr_expiry)
		{
			if (timeAfterEq (expiration, peer->spmr_expiry))
				expiration = peer->spmr_expiry;
		}

		if (peer->ack_rb_expiry)
		{
			ZmAssert(use_pgmcc);
			if (timeAfterEq (expiration, peer->ack_rb_expiry))
				expiration = peer->ack_rb_expiry;
		}

		if (peer->window->nak_backoff_queue.tailPtr())
		{
			if (timeAfterEq (expiration, next_nak_rb_expiry (peer->window)))
				expiration = next_nak_rb_expiry (peer->window);
		}

		if (peer->window->wait_ncf_queue.tailPtr())
		{
			if (timeAfterEq (expiration, next_nak_rpt_expiry (peer->window)))
				expiration = next_nak_rpt_expiry (peer->window);
		}

		if (peer->window->wait_data_queue.tailPtr())
		{
			if (timeAfterEq (expiration, next_nak_rdata_expiry (peer->window)))
				expiration = next_nak_rdata_expiry (peer->window);
		}

	}

	return expiration;
}

/* check WAIT_NCF_STATE, on expiration move back to BACK-OFF_STATE, on exceeding NAK_NCF_RETRIES
 * cancel the sequence number.
 */

void
Socket::nak_rpt_state(
	Peer*__restrict__	peer,
	const Time	now
	)
{
	RepairQueue*	wait_ncf_queue;
	unsigned	dropped_invalid = 0;
	unsigned	dropped = 0;

/* pre-conditions */
	ZmAssert(NULL != peer);
	ZmAssert(NULL != peer->window);

	ZmqPGM_LOG_DEBUG ("nak_rpt_state (sock:%p peer:%p now:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, (void*)peer, now);

	wait_ncf_queue = &peer->window->wait_ncf_queue;

/* have not learned this peers NLA */
	const bool is_valid_nla = 0 != peer->nla.ss_family;

	for (RepairQueue::Node *it = wait_ncf_queue->tailPtr(), *prev = it->prev;
	     NULL != it;
	     it = prev)
	{
		struct PacketBuf* skb	= PacketBuf::fromRepair(it);
		ZmAssert(NULL != skb);
		RxWindowState* state		= &skb->rxState;

		prev = it->prev;

/* check this packet for state expiration */
		if (timeAfterEq (now, state->timer_expiry))
		{
			if (ZuUnlikely(!is_valid_nla)) {
				dropped_invalid++;
				peer->window->lost(skb->sequence);
/* mark receiver window for flushing on next recv() */
				peer_set_pending(peer);
				continue;
			}

			if (++state->ncf_retry_count >= nak_ncf_retries)
			{
				dropped++;
				cancel_skb(peer, skb, now);
				peer->cumulative_stats[RxCounter::NaksFailedNcfRetriesExceeded]++;
			}
			else
			{
/* retry */
//				state->timer_expiry += nak_rb_ivl(sock);
				state->timer_expiry = now + nak_rb_ivl();
				peer->window->set_state(skb, PktState::BackOff);
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
				  ZmqPGM_TR("NCF retry #%u attempt %u/%u."), skb->sequence,
				  state->ncf_retry_count, nak_ncf_retries);
			}
		}
		else
		{
/* packet expires some time later */
			ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
			  "NCF retry #%u is delayed %f seconds."),
				skb->sequence, ZmqPGM_TO_SECSF (state->timer_expiry - now));
			break;
		}
	}

	if (wait_ncf_queue->count_() == 0)
	{
		ZmAssert(wait_ncf_queue->headPtr() == NULL);
		ZmAssert(wait_ncf_queue->tailPtr() == NULL);
	}
	else
	{
		ZmAssert(wait_ncf_queue->headPtr() != NULL);
		ZmAssert(wait_ncf_queue->tailPtr() != NULL);
	}

	if (ZuUnlikely(dropped_invalid)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Dropped %u messages due to invalid NLA."), dropped_invalid);
	}

	if (ZuUnlikely(dropped)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Dropped %u messages due to ncf cancellation, "
				"rxw_sqns %" PRIu32
				" bo %" PRIu32
				" ncf %" PRIu32
				" wd %" PRIu32
				" lost %" PRIu32
				" frag %" PRIu32),
				dropped,
				peer->window->length(),
				peer->window->nak_backoff_queue.count_(),
				peer->window->wait_ncf_queue.count_(),
				peer->window->wait_data_queue.count_(),
				peer->window->lost_count,
				peer->window->fragment_count);
	}

/* mark receiver window for flushing on next recv() */
	if (ZuUnlikely(peer->window->cumulative_losses != peer->last_cumulative_losses &&
	    !peer->pending))
	{
		is_reset = true;
		peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
		peer->last_cumulative_losses = peer->window->cumulative_losses;
		peer_set_pending(peer);
	}

	if (wait_ncf_queue->tailPtr())
	{
		if (next_nak_rpt_expiry (peer->window) > now)
		{
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
			  "Next expiry set in %f seconds."),
				ZmqPGM_TO_SECSF (next_nak_rpt_expiry (peer->window) - now));
		} else {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
			  "Next expiry set in -%f seconds."),
				ZmqPGM_TO_SECSF (now - next_nak_rpt_expiry (peer->window)));
		}
	}
	else
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR("Wait ncf queue empty."));
	}
}

/* check WAIT_DATA_STATE, on expiration move back to BACK-OFF_STATE, on exceeding NAK_DATA_RETRIES
 * canel the sequence number.
 */

void
Socket::nak_rdata_state(
	Peer*__restrict__	peer,
	const Time	now
	)
{
	RepairQueue*	wait_data_queue;
	unsigned	dropped_invalid = 0;
	unsigned	dropped = 0;

/* pre-conditions */
	ZmAssert(NULL != peer);
	ZmAssert(NULL != peer->window);

	ZmqPGM_LOG_DEBUG ("nak_rdata_state (sock:%p peer:%p now:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, (void*)peer, now);

	wait_data_queue = &peer->window->wait_data_queue;

/* have not learned this peers NLA */
	const bool is_valid_nla = 0 != peer->nla.ss_family;

	for (RepairQueue::Node *it = wait_data_queue->tailPtr(), *prev = it->prev;
	     NULL != it;
	     it = prev)
	{
		struct PacketBuf* rdata_skb	= PacketBuf::fromRepair(it);
		ZmAssert(NULL != rdata_skb);
		RxWindowState* rdata_state	= &rdata_skb->rxState;

		prev = it->prev;

/* check this packet for state expiration */
		if (timeAfterEq (now, rdata_state->timer_expiry))
		{
			if (ZuUnlikely(!is_valid_nla)) {
				dropped_invalid++;
				peer->window->lost(rdata_skb->sequence);
/* mark receiver window for flushing on next recv() */
				peer_set_pending(peer);
				continue;
			}

			if (++rdata_state->data_retry_count >= nak_data_retries)
			{
				dropped++;
				cancel_skb(peer, rdata_skb, now);
				++peer->cumulative_stats[
				  RxCounter::NaksFailedDataRetriesExceeded];
				continue;
			}

//			rdata_state->timer_expiry += nak_rb_ivl(sock);
			rdata_state->timer_expiry = now + nak_rb_ivl();
			peer->window->set_state(rdata_skb, PktState::BackOff);

/* retry back to back-off state */
			ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
			  "Data retry #%u attempt %u/%u."), rdata_skb->sequence,
			  rdata_state->data_retry_count, nak_data_retries);
		}
		else
		{	/* packet expires some time later */
			break;
		}

	}

	if (wait_data_queue->count_() == 0)
	{
		ZmAssert(NULL == wait_data_queue->headPtr());
		ZmAssert(NULL == wait_data_queue->tailPtr());
	}
	else
	{
		ZmAssert(NULL != wait_data_queue->headPtr());
		ZmAssert(NULL != wait_data_queue->tailPtr());
	}

	if (ZuUnlikely(dropped_invalid)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Dropped %u messages due to invalid NLA."), dropped_invalid);
	}

	if (ZuUnlikely(dropped)) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Dropped %u messages due to data cancellation."), dropped);
	}

/* mark receiver window for flushing on next recv() */
	if (ZuUnlikely(peer->window->cumulative_losses != peer->last_cumulative_losses &&
	    !peer->pending))
	{
		is_reset = true;
		peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
		peer->last_cumulative_losses = peer->window->cumulative_losses;
		peer_set_pending(peer);
	}

	if (peer->window->wait_data_queue.tailPtr()) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Next expiry set in %f seconds."),
			ZmqPGM_TO_SECSF (next_nak_rdata_expiry (peer->window) - now));
	} else {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR("Wait data queue empty."));
	}
}

/* ODATA or RDATA packet with any of the following options:
 *
 * OPT_FRAGMENT - this TPDU part of a larger APDU.
 *
 * Ownership of skb is taken and must be passed to the receive window or destroyed.
 *
 * returns TRUE is skb has been replaced, FALSE is remains unchanged and can be recycled.
 */

bool
Socket::on_data(
	Peer*	      const __restrict__ source,
	struct PacketBuf* const __restrict__ skb
	)
{
	unsigned	msg_count = 0;
	Time	ack_rb_expiry = 0;
	bool		flush_naks = false;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_data (sock:%p source:%p skb:%p)",
		(void*)this, (void*)source, (void*)skb);

	const Time nak_rb_expiry = skb->tstamp + nak_rb_ivl();
	const uint_fast16_t tsdu_length = skb->pgmHeader->tsduLength;

	if (!skb->parseData()) {
		source->cumulative_stats[RxCounter::MalformedOdata]++;
		return false;
	}

	if (use_pgmcc && skb->pgmccDataOpt && !source->ack_rb_expiry)
		ack_rb_expiry = skb->tstamp + ack_rb_ivl();

	const int add_status = source->window->add(skb, skb->tstamp, nak_rb_expiry);

/* skb reference is now invalid */
	switch (add_status) {
	case RxResult::Missing:
		flush_naks = true;
/* fall through */
	case RxResult::Inserted:
	case RxResult::Appended:
		msg_count++;
		break;

	case RxResult::Duplicate:
		source->cumulative_stats[RxCounter::DupDatas]++;
		goto discarded;

	case RxResult::Malformed:
		source->cumulative_stats[RxCounter::MalformedOdata]++;
/* fall through */
	case RxResult::Bounds:
discarded:
		return false;

	default: ZmAssert(false); break;
	}

/* valid data */
	ZmqPGM_HISTOGRAM_COUNTS("Rx.DataBytesReceived", tsdu_length);
	source->cumulative_stats[RxCounter::DataBytesReceived] += tsdu_length;
	source->cumulative_stats[RxCounter::DataMsgsReceived]  += msg_count;

/* congestion control */
	if (0 != ack_rb_expiry)
	{
/* save source timestamp and local timestamp for RTT calculation */
		source->ack_last_tstamp = skb->pgmccDataOpt->opt_tstamp;
		source->last_data_tstamp = skb->tstamp;
		if (is_acker(source, skb))
		{
			if (ZuUnlikely(sockaddrIsAddrUnspecified ((struct
			  sockaddr*)&source->nla)))
			{
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,
				  ZmqPGM_TR("Unable to send ACK due to unknown NLA."));
			}
			else if (ZuUnlikely(!send_ack(source, skb->tstamp)))
			{
				ZmqPGM_LOG_DEBUG ("send_ack failed");
			}
			ack_rb_expiry = 0;
		}
		else if (skb->is_acker_election())
		{
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,
			  ZmqPGM_TR("ACKer election."));
			addAck(source, ack_rb_expiry);
		}
		else if (source->ack_rb_expiry)
		{
/* purge ACK backoff queue as host is not elected ACKer */
			removeAck(source);
			ack_rb_expiry = 0;
		}
		else
		{
/* no election, not the elected ACKer, no outstanding ACKs */
			ack_rb_expiry = 0;
		}
	}

	if (flush_naks || 0 != ack_rb_expiry) {
/* flush out 1st time nak packets */
		timer_lock();
		if (flush_naks && timeAfter (next_poll, nak_rb_expiry))
			next_poll = nak_rb_expiry;
		if (0 != ack_rb_expiry && timeAfter (next_poll, ack_rb_expiry))
			next_poll = ack_rb_expiry;
		timer_unlock();
	}
	return true;
}

/* POLLs are generated by PGM Parents (Sources or Network Elements).
 *
 * returns TRUE on valid packet, FALSE on invalid packet.
 */

bool
Socket::on_poll(
	Peer*	      const __restrict__ source,
	struct PacketBuf* const __restrict__ skb
	)
{
	struct Poll		*poll4;
	struct Poll6	*poll6;
	uint32_t		 poll_rand;

/* pre-conditions */
	ZmAssert(NULL != source);
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_poll (sock:%p source:%p skb:%p)",
		(void*)this, (void*)source, (void*)skb);

	if (ZuUnlikely(!skb->verify_poll())) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Discarded invalid POLL."));
		return false;
	}

	poll4 = (struct Poll *)skb->data;
	poll6 = (struct Poll6*)skb->data;
	memcpy (&poll_rand, (AFI_IP6 == poll4->poll_nla_afi) ?
		poll6->poll6_rand :
		poll4->poll_rand, sizeof(poll_rand));
	const uint32_t poll_mask = (AFI_IP6 == poll4->poll_nla_afi) ?
		poll6->poll6_mask :
		poll4->poll_mask;

/* Check for probability match */
	if (poll_mask &&
	    (rand_node_id & poll_mask) != poll_rand)
	{
/* discard early */
		return false;
	}

/* scoped per path nla
 * TODO: manage list of pollers per peer
 */
	const uint32_t poll_sqn   = poll4->poll_sqn;
	const uint16_t poll_round = poll4->poll_round;

/* Check for new poll round */
	if (poll_round &&
	    poll_sqn != source->last_poll_sqn)
	{
		return false;
	}

/* save sequence and round of valid poll */
	source->last_poll_sqn   = poll_sqn;
	source->last_poll_round = poll_round;

	const uint16_t poll_s_type = poll4->poll_s_type;

/* Check poll type */
	switch (poll_s_type) {
	case ZmqPGM_POLL_GENERAL:
		return on_general_poll(source, skb);

	case ZmqPGM_POLL_DLR:
		return on_dlr_poll (this, source, skb);

	default:
/* unknown sub-type, discard */
		break;
	}

	return false;
}

/* Used to count PGM children */

bool
Socket::on_general_poll(
	Peer*	      const __restrict__ source,
	struct PacketBuf* const __restrict__ skb
	)
{
	struct Poll*  poll4 = (struct Poll *)skb->data;
	struct Poll6* poll6 = (struct Poll6*)skb->data;

/* TODO: cancel any pending poll-response */

/* defer response based on provided back-off interval */
	const uint32_t poll_bo_ivl = (AFI_IP6 == poll4->poll_nla_afi) ?
		poll6->poll6_bo_ivl :
		poll4->poll_bo_ivl;
	source->polr_expiry = skb->tstamp + (poll_bo_ivl ? rand_.randInt(poll_bo_ivl - 1) : 0);
	nlaToSockAddr (&poll4->poll_nla_afi, (struct sockaddr*)&source->poll_nla);
/* TODO: schedule poll-response */

	return true;
}

/* Used to count off-tree DLRs */

static
bool
on_dlr_poll (
	 Socket*	      const __restrict__ sock,
	 Peer*	      const __restrict__ source,
	 struct PacketBuf* const __restrict__ skb
	)
{
/* we are not a DLR */
	return false;
}

/* eof */

ZtEnumImplNS(RxCounter);

} // namespace Zmq::PGMImpl

/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM source socket.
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
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMSocket_.hh>
#include <impl/ZmqPGMSource_.hh>
#include <impl/ZmqPGMSeqList_.hh>
#include <impl/ZmqPGMNet_.hh>

namespace Zmq::PGMImpl {

//#define SOURCE_DEBUG



/* locals */
static inline bool peer_is_source (const Peer*) ;
static inline bool peer_is_peer (const Peer*) ;


static inline
bool
peer_is_source (
	const Peer*	peer
	)
{
	return (NULL == peer);
}

static inline
bool
peer_is_peer (
	const Peer*	peer
	)
{
	return (NULL != peer);
}

static inline
void
reset_spmr_timer (
	Peer* const	peer
	)
{
	peer->spmr_expiry = 0;
}

size_t
Socket::source_max_tsdu(
	const bool		can_fragment
	) const
{
	size_t max_tsdu = can_fragment ? max_tsdu_fragment : this->max_tsdu;
	if (use_var_pktlen /* OPT_VAR_PKT_LEN */)
		max_tsdu -= sizeof (uint16_t);
	return max_tsdu;
}

/* prototype of function to send pro-active parity NAKs.
 */

bool
Socket::schedule_proactive_nak(
	uint32_t		nak_tg_sqn	/* transmission group (shifted) */
	)
{
	ZmGuard<ZmSpinLock> guard(txw_spinlock);
	const bool status = window->retransmit_push(
						     nak_tg_sqn | rs_proactive_h,
						     true /* is_parity */,
						     tg_sqn_shift);
	return status;
}

// Keep the request alive across submission. Tx can evict it while Rx sends.
bool Socket::on_deferred_nak()
{
	PacketBuf *request;
	txw_spinlock.lock();
	auto packet = window->retransmit_try_peek(request);
	if (!packet) {
		txw_spinlock.unlock();
		return true;
	}
	request->retain();
	if (packet != request) packet->retain();
	txw_spinlock.unlock();

	bool sent = send_rdata(packet);
	if (sent) {
		ZmGuard<ZmSpinLock> guard(txw_spinlock);
		packet->inc_retransmit_count();
		window->retransmit_complete(request);
	}
	if (packet != request) packet->release();
	request->release();
	return sent;
}

/* SPMR indicates if multicast to cancel own SPMR, or unicast to send SPM.
 *
 * rate limited to 1/IHB_MIN per TSI (13.4).
 *
 * if SPMR was valid, returns TRUE, if invalid returns FALSE.
 */

bool
Socket::on_spmr(
	Peer*	      const __restrict__ peer,	/* maybe NULL if socket is source */
	struct PacketBuf* const __restrict__ skb
	)
{
/* pre-conditions */
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_spmr (sock:%p peer:%p skb:%p)",
		(void*)this, (void*)peer, (void*)skb);

	if (ZuUnlikely(!skb->verify_spmr())) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR("Malformed SPMR rejected."));
		return false;
	}

	if (peer_is_source (peer)) {
		const bool send_status = send_spm(0);
		if (ZuUnlikely(!send_status)) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
			  "Failed to send SPM on SPM-Request."));
		}
	} else {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Suppressing SPMR due to peer multicast SPMR."));
		reset_spmr_timer (peer);
	}
	return true;
}

/* Process opt_pgmcc_feedback PGM option that ships attached to ACK or NAK.
 * Contents use to elect best ACKer.
 *
 * returns TRUE if peer is the elected ACKer.
 */

bool
Socket::on_opt_pgmcc_feedback(
	const struct PacketBuf*    const __restrict__ skb,
	const struct OptPgmccFeedback* __restrict__ opt_pgmcc_feedback
	)
{
	struct sockaddr_storage peer_nla;

/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(NULL != opt_pgmcc_feedback);

	const uint32_t opt_tstamp = opt_pgmcc_feedback->opt_tstamp;
	const uint16_t opt_loss_rate = opt_pgmcc_feedback->opt_loss_rate;

	const uint32_t rtt = (uint32_t)(ZmqPGM_TO_MSECS (skb->tstamp) - opt_tstamp);
	const uint64_t peer_loss = rtt * rtt * opt_loss_rate;

	nlaToSockAddr (&opt_pgmcc_feedback->opt_nla_afi, (struct sockaddr*)&peer_nla);

/* ACKer elections */
	if (ZuUnlikely(sockaddrIsAddrUnspecified ((const struct sockaddr*)&acker_nla)))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,
		  ZmqPGM_TR("Elected first ACKer"));
		memcpy (&acker_nla, &peer_nla, sockaddrStorageLen (&peer_nla));
	}
	else if (peer_loss > acker_loss &&
		 0 != sockaddrCmp ((const struct sockaddr*)&peer_nla,
		   (const struct sockaddr*)&acker_nla))
	{
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,ZmqPGM_TR("Elected new ACKer"));
		memcpy (&acker_nla, &peer_nla, sockaddrStorageLen (&peer_nla));
	}

/* update ACKer state */
	if (0 == sockaddrCmp ((const struct sockaddr*)&peer_nla,
	  (const struct sockaddr*)&acker_nla))
	{
		acker_loss = peer_loss;
		return true;
	}

	return false;
}

/* NAK requesting RDATA transmission for a sending sock, only valid if
 * sequence number(s) still in transmission window.
 *
 * we can potentially have different IP versions for the NAK packet to the send group.
 *
 * TODO: fix IPv6 AFIs
 *
 * take in a NAK and pass off to an asynchronous queue for another thread to process
 *
 * if NAK is valid, returns TRUE.  on error, FALSE is returned.
 */

bool
Socket::on_nak(
	struct PacketBuf* const __restrict__ skb
	)
{
	const struct Nak	*nak;
	const struct Nak6	*nak6;
	struct sockaddr_storage	 nak_src_nla, nak_grp_nla;
	uint_fast8_t		 nak_list_len = 0;
	struct SeqList	 sqn_list;

/* pre-conditions */
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_nak (sock:%p skb:%p)",
		(const void*)this, (const void*)skb);

	const bool is_parity = skb->pgmHeader->options & PacketFlags::Parity();
	if (is_parity) {
		cumulative_stats[TxCounter::ParityNaksReceived]++;
		if (!use_ondemand_parity) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
			  "Parity NAK rejected as on-demand parity is not enabled."));
			cumulative_stats[TxCounter::MalformedNaks]++;
			return false;
		}
	} else
		cumulative_stats[TxCounter::SelectiveNaksReceived]++;

	if (ZuUnlikely(!skb->verify_nak())) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "Malformed NAK rejected on verification."));
		cumulative_stats[TxCounter::MalformedNaks]++;
		return false;
	}

	nak  = (struct Nak *)skb->data;
	nak6 = (struct Nak6*)skb->data;

/* NAK_SRC_NLA contains our sock unicast NLA */
	nlaToSockAddr (&nak->nak_src_nla_afi, (struct sockaddr*)&nak_src_nla);

/* copy scope id from socket */
	if (AF_INET6 == family)
	{
		((struct sockaddr_in6*)&nak_src_nla)->sin6_scope_id =
		  ((struct sockaddr_in6*)&send_addr)->sin6_scope_id;
	}

	if (ZuUnlikely(sockaddrCmp ((struct sockaddr*)&nak_src_nla,
	  (struct sockaddr*)&send_addr) != 0))
	{
		char saddr[INET6_ADDRSTRLEN];
		sockaddrNtop ((struct sockaddr*)&nak_src_nla, saddr, sizeof(saddr));
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "NAK rejected for unmatched NLA: %s"), saddr);
		cumulative_stats[TxCounter::MalformedNaks]++;
		return false;
	}

/* NAK_GRP_NLA containers our sock multicast group */
	nlaToSockAddr ((AF_INET6 == nak_src_nla.ss_family) ? &nak6->nak6_grp_nla_afi :
	  &nak->nak_grp_nla_afi, (struct sockaddr*)&nak_grp_nla);

/* copy scope id from multicast socket */
	if (AF_INET6 == family)
	{
		((struct sockaddr_in6*)&nak_grp_nla)->sin6_scope_id =
		  ((struct sockaddr_in6*)&send_gsr.gsr_group)->sin6_scope_id;
	}

	if (ZuUnlikely(sockaddrCmp ((struct sockaddr*)&nak_grp_nla,
	  (struct sockaddr*)&send_gsr.gsr_group) != 0))
	{
		char sgroup[INET6_ADDRSTRLEN];
		sockaddrNtop ((struct sockaddr*)&nak_src_nla, sgroup, sizeof(sgroup));
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
		  "NAK rejected as targeted for different multicast group: %s"), sgroup);
		cumulative_stats[TxCounter::MalformedNaks]++;
		return false;
	}

/* create queue object */
	sqn_list.sqn[0] = nak->nak_sqn;
	sqn_list.len = 1;

	ZmqPGM_LOG_DEBUG ("nak_sqn %" PRIu32, sqn_list.sqn[0]);

	if (skb->pgmHeader->options & PacketFlags::Present()) {
		PacketBuf::SeqSpan sequences;
		const unsigned offset = nak_src_nla.ss_family == AF_INET6 ?
			sizeof(Nak6) : sizeof(Nak);
		if (!skb->nakList(offset, sequences)) {
			ZmqPGM_TRACE(ZmqPGM_LOG_ROLE_NETWORK, ZmqPGM_TR("Malformed NAK list."));
			cumulative_stats[TxCounter::MalformedNaks]++;
			return false;
		}
		for (uint32_t sequence : sequences)
			sqn_list.sqn[sqn_list.len++] = sequence;
	}

/* send NAK confirm packet immediately, then defer to timer thread for a.s.a.p
 * delivery of the actual RDATA packets.  blocking send for NCF is ignored as RDATA
 * broadcast will be sent later.
 */
	if (nak_list_len)
		send_ncf_list((struct sockaddr*)&nak_src_nla, (struct sockaddr*)&nak_grp_nla,
		  &sqn_list, is_parity);
	else
		send_ncf((struct sockaddr*)&nak_src_nla, (struct sockaddr*)&nak_grp_nla,
		  sqn_list.sqn[0], is_parity);

/* queue retransmit requests */
	for (uint_fast8_t i = 0; i < sqn_list.len; i++) {
		txw_spinlock.lock();
		const bool push_status = window->retransmit_push(
			sqn_list.sqn[i], is_parity, tg_sqn_shift);
		txw_spinlock.unlock();
		if (ZuUnlikely(!push_status)) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_TX_WINDOW,
			  ZmqPGM_TR("Failed to push retransmit request for #%" PRIu32),
			  sqn_list.sqn[i]);
		}
	}
	return true;
}

/* Null-NAK, or N-NAK propogated by a DLR for hand waving excitement
 *
 * if NNAK is valid, returns TRUE.  on error, FALSE is returned.
 */

bool
Socket::on_nnak(
	struct PacketBuf* const __restrict__ skb
	)
{
	const struct Nak	*nnak;
	const struct Nak6	*nnak6;
	struct sockaddr_storage	 nnak_src_nla, nnak_grp_nla;
	uint_fast8_t		 nnak_list_len = 0;

/* pre-conditions */
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_nnak (sock:%p skb:%p)",
		(void*)this, (void*)skb);

	cumulative_stats[TxCounter::SelectiveNnakPacketsReceived]++;

	if (ZuUnlikely(!skb->verify_nnak())) {
		cumulative_stats[TxCounter::NnakErrors]++;
		return false;
	}

	nnak  = (struct Nak *)skb->data;
	nnak6 = (struct Nak6*)skb->data;

/* NAK_SRC_NLA contains our sock unicast NLA */
	nlaToSockAddr (&nnak->nak_src_nla_afi, (struct sockaddr*)&nnak_src_nla);

	if (ZuUnlikely(sockaddrCmp ((struct sockaddr*)&nnak_src_nla,
	  (struct sockaddr*)&send_addr) != 0))
	{
		cumulative_stats[TxCounter::NnakErrors]++;
		return false;
	}

/* NAK_GRP_NLA containers our sock multicast group */
	nlaToSockAddr ((AF_INET6 == nnak_src_nla.ss_family) ? &nnak6->nak6_grp_nla_afi :
	  &nnak->nak_grp_nla_afi, (struct sockaddr*)&nnak_grp_nla);
	if (ZuUnlikely(sockaddrCmp ((struct sockaddr*)&nnak_grp_nla,
	  (struct sockaddr*)&send_gsr.gsr_group) != 0))
	{
		cumulative_stats[TxCounter::NnakErrors]++;
		return false;
	}

/* check NNAK list */
	if (skb->pgmHeader->options & PacketFlags::Present())
	{
		const struct OptLength* opt_len = (AF_INET6 == nnak_src_nla.ss_family) ?
							(const struct OptLength*)(nnak6 + 1) :
							(const struct OptLength*)(nnak + 1);
		if (ZuUnlikely(opt_len->opt_type != Option::Length)) {
			cumulative_stats[TxCounter::NnakErrors]++;
			return false;
		}
		if (ZuUnlikely(opt_len->opt_length != sizeof(struct OptLength))) {
			cumulative_stats[TxCounter::NnakErrors]++;
			return false;
		}
/* TODO: check for > 16 options & past packet end */
		const struct OptHeader* opt_header = (const struct OptHeader*)opt_len;
		do {
			opt_header = (const struct OptHeader*)((const char*)opt_header +
			  opt_header->opt_length);
			if ((opt_header->opt_type & ZmqPGM_OPT_MASK) == Option::NAKList) {
				nnak_list_len = ( opt_header->opt_length -
				  sizeof(struct OptHeader) - sizeof(uint8_t) ) / sizeof(uint32_t);
				break;
			}
		} while (!(opt_header->opt_type & ZmqPGM_OPT_END));
	}

	cumulative_stats[TxCounter::SelectiveNnaksReceived] += 1 + nnak_list_len;
	return true;
}

/* ACK, sent upstream by one selected ACKER for congestion control feedback.
 *
 * if ACK is valid, returns TRUE.  on error, FALSE is returned.
 */

bool
Socket::on_ack(
	struct PacketBuf* const __restrict__ skb
	)
{
	const struct Ack	*ack;
	bool			 is_acker = false;
	uint32_t		 ack_bitmap;
	unsigned		 new_acks;

/* pre-conditions */
	ZmAssert(NULL != skb);

	ZmqPGM_LOG_DEBUG ("pgm_on_ack (sock:%p skb:%p)",
		(const void*)this, (const void*)skb);

	cumulative_stats[TxCounter::AckPacketsReceived]++;

	if (ZuUnlikely(!skb->verify_ack())) {
		cumulative_stats[TxCounter::AckErrors]++;
		return false;
	}

	if (!use_pgmcc)
		return false;

	ack = (struct Ack*)skb->data;

/* check PGMCC feedback option for new elections */
	if (skb->pgmHeader->options & PacketFlags::Present())
	{
		const struct OptHeader *opt_header;
		const struct OptLength *opt_len;

		opt_len = (const struct OptLength*)(ack + 1);
		if (ZuUnlikely(opt_len->opt_type != Option::Length)) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
			  "Malformed ACK rejected."));
			return false;
		}
		if (ZuUnlikely(opt_len->opt_length != sizeof(struct OptLength))) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_NETWORK,ZmqPGM_TR(
			  "Malformed ACK rejected."));
			return false;
		}
		opt_header = (const struct OptHeader*)opt_len;
		do {
			opt_header = (const struct OptHeader*)((const char*)opt_header +
			  opt_header->opt_length);
			if ((opt_header->opt_type & ZmqPGM_OPT_MASK) == Option::PGMCCFeedback) {
				const struct OptPgmccFeedback* opt_pgmcc_feedback =
				  (const struct OptPgmccFeedback*)(opt_header + 1);
				is_acker = on_opt_pgmcc_feedback(skb, opt_pgmcc_feedback);
				break;	/* ignore other options */
			}
		} while (!(opt_header->opt_type & ZmqPGM_OPT_END));
	}

/* ignore ACKs from other receivers or sessions */
	if (!is_acker)
		return true;

/* reset ACK expiration */
	next_crqst = 0;

/* count new ACK sequences */
	const uint32_t ack_rx_max = ack->ack_rx_max;
	const int32_t delta = ack_rx_max - this->ack_rx_max;
/* ignore older ACKs when multiple active ACKers */
	if (uint32Gt (ack_rx_max, this->ack_rx_max))
		this->ack_rx_max = ack_rx_max;
	ack_bitmap = ack->ack_bitmap;
	if (delta > 32)		this->ack_bitmap = 0;
	  /* sequence jump ahead beyond past bitmap */
	else if (delta > 0)	this->ack_bitmap <<= delta;	/* immediate sequence */
	else if (delta > -32)	ack_bitmap <<= -delta;
	  /* repair sequence scoped by bitmap */
	else			ack_bitmap = 0;			/* old sequence */
	new_acks = Zu_popcnt32(ack_bitmap & ~this->ack_bitmap);
	this->ack_bitmap |= ack_bitmap;

	if (0 == new_acks)
		return true;

/* after loss detection cancel any further manipulation of the window
 * until feedback is received for the next transmitted packet.
 */
	if (is_congested)
	{
		if (uint32Lte (ack_rx_max, suspended_sqn))
		{
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,
			  ZmqPGM_TR("PGMCC window token manipulation suspended due to congestion "
			  "(T:%u W:%u)"),
				   fp8tou (tokens), fp8tou (cwnd_size));
			const uint_fast32_t token_inc = fp8mul (fp8 (new_acks),
			  fp8 (1) + fp8div (fp8 (1), cwnd_size));
			tokens = std::min<uint_fast32_t>(tokens + token_inc, cwnd_size);
			return true;
		}
		is_congested = false;
	}

	{
/* count outstanding lost sequences */
	const unsigned total_lost = Zu_popcnt32(~this->ack_bitmap);

/* no detected data loss at ACKer, increase congestion window size */
	if (0 == total_lost)
	{
		uint_fast32_t n, token_inc;

		new_acks += acks_after_loss;
		acks_after_loss = 0;
		n = fp8 (new_acks);
		token_inc = 0;

/* slow-start phase, exponential increase to SSTHRESH */
		if (cwnd_size < ssthresh) {
			const uint_fast32_t d = std::min<uint_fast32_t>(n, ssthresh - cwnd_size);
			n -= d;
			token_inc	 = d + d;
			cwnd_size += d;
		}

		const uint_fast32_t iw = fp8div (fp8 (1), cwnd_size);

/* linear window increase */
		token_inc	+= fp8mul (n, fp8 (1) + iw);
		cwnd_size += fp8mul (n, iw);
		tokens	 = std::min<uint_fast32_t>(tokens + token_inc, cwnd_size);
//		pgm_trace (PGM_LOG_ROLE_CONGESTION_CONTROL,ZmqPGM_TR("PGMCC++ (T:%u W:%u)"),
//			   pgm_fp8tou (sock->tokens), pgm_fp8tou (sock->cwnd_size));
	}
	else
	{
/* Look for an unacknowledged data packet which is followed by at least three
 * acknowledged data packets, then the packet is assumed to be lost and PGMCC
 * reacts by halving the window.
 *
 * Common value will be 0xfffffff7.
 */
		acks_after_loss += new_acks;
		if (acks_after_loss >= 3)
		{
			acks_after_loss = 0;
			suspended_sqn = ack_rx_max;
			is_congested = true;
			cwnd_size = fp8div (cwnd_size, fp8 (2));
			if (cwnd_size > tokens)
				tokens = 0;
			else
				tokens -= cwnd_size;
			this->ack_bitmap = 0xffffffff;
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,
			  ZmqPGM_TR("PGMCC congestion, half window size (T:%u W:%u)"),
				   fp8tou (tokens), fp8tou (cwnd_size));
		}
	}

	}
	return true;
}

/* ambient/heartbeat SPM's
 *
 * heartbeat: ihb_tmr decaying between ihb_min and ihb_max 2x after last packet
 *
 * on success, TRUE is returned, if operation would block, FALSE is returned.
 */

bool
Socket::send_spm(
	const int		flags
	)
{
	size_t		   tpdu_length;
	char		  *buf;
	struct Header *header;
	struct Spm	  *spm;
	struct Spm6	  *spm6;
	ssize_t		   sent;

/* pre-conditions */
	ZmAssert(NULL != window);

	ZmqPGM_LOG_DEBUG ("pgm_send_spm (sock:%p flags:%d)",
		(const void*)this, flags);

	tpdu_length = sizeof(struct Header);
	if (AF_INET == send_gsr.gsr_group.ss_family)
		tpdu_length += sizeof(struct Spm);
	else
		tpdu_length += sizeof(struct Spm6);
	if (use_proactive_parity ||
	    use_ondemand_parity ||
	    is_pending_crqst ||
	    Option::FIN == flags)
	{
		tpdu_length += sizeof(struct OptLength);
/* forward error correction */
		if (use_proactive_parity ||
		    use_ondemand_parity)
			tpdu_length += sizeof(struct OptHeader) +
				       sizeof(struct OptParityPrm);
/* congestion report request */
		if (is_pending_crqst)
			tpdu_length += sizeof(struct OptHeader) +
				       sizeof(struct OptCrqst);
/* end of session */
		if (Option::FIN == flags)
			tpdu_length += sizeof(struct OptHeader) +
				       sizeof(struct OptFin);
	}
	auto backing = wireBuffer(tpdu_length, true);
	if (!backing) {
		rxBlockedBytes = 0;
		rxRepairBlocked = false;
		return false;
	}
	buf = reinterpret_cast<char*>(backing->data());
	header = (struct Header*)buf;
	spm  = (struct Spm *)(header + 1);
	spm6 = (struct Spm6*)(header + 1);
	memcpy (header->gsi, &tsi.gsi, sizeof(GSI));
	header->sport       = tsi.sport;
	header->dport       = dport;
	header->type        = PacketType::SPM;
	header->options     = 0;
	header->tsduLength = 0;

/* SPM */
	spm->spm_sqn		= spm_sqn;
	spm->spm_trail		= window->trail_atomic();
	spm->spm_lead		= window->lead_atomic();
	spm->spm_reserved	= 0;
/* our nla */
	sockaddrToNla ((struct sockaddr*)&send_addr, (char*)&spm->spm_nla_afi);

/* PGM options */
	if (use_proactive_parity ||
	    use_ondemand_parity ||
	    is_pending_crqst ||
	    Option::FIN == flags)
	{
		struct OptHeader *opt_header, *last_opt_header;
		struct OptLength* opt_len;
		uint16_t opt_total_length;

		if (AF_INET == send_gsr.gsr_group.ss_family)
			opt_header = (struct OptHeader*)(spm + 1);
		else
			opt_header = (struct OptHeader*)(spm6 + 1);
		header->options |= PacketFlags::Present();
		opt_len			= (struct OptLength*)opt_header;
		opt_len->opt_type	= Option::Length;
		opt_len->opt_length	= sizeof(struct OptLength);
		opt_total_length	= sizeof(struct OptLength);
		last_opt_header = opt_header = (struct OptHeader*)(opt_len + 1);

/* OPT_PARITY_PRM */
		if (use_proactive_parity ||
		    use_ondemand_parity)
		{
			struct OptParityPrm *opt_parity_prm;

			header->options |= PacketFlags::Network();
			opt_total_length += sizeof(struct OptHeader) +
					    sizeof(struct OptParityPrm);
			opt_header->opt_type	= Option::ParityPrm;
			opt_header->opt_length	= sizeof(struct OptHeader) +
			  sizeof(struct OptParityPrm);
			opt_parity_prm = (struct OptParityPrm*)(opt_header + 1);
			opt_parity_prm->opt_reserved = (use_proactive_parity ?
			  ZmqPGM_PARITY_PRM_PRO : 0) |
						       (use_ondemand_parity ?
							 ZmqPGM_PARITY_PRM_OND : 0);
			opt_parity_prm->parity_prm_tgs = rs_k;
			last_opt_header = opt_header;
			opt_header = (struct OptHeader*)(opt_parity_prm + 1);
		}

/* OPT_CRQST */
		if (is_pending_crqst)
		{
			struct OptCrqst *opt_crqst;

			header->options |= PacketFlags::Network();
			opt_total_length += sizeof(struct OptHeader) +
					    sizeof(struct OptCrqst);
			opt_header->opt_type	= Option::CRQST;
			opt_header->opt_length	= sizeof(struct OptHeader) +
			  sizeof(struct OptCrqst);
			opt_crqst = (struct OptCrqst*)(opt_header + 1);
/* request receiver worst path report, OPT_CR_RX_WP */
			opt_crqst->opt_reserved = ZmqPGM_OPT_CRQST_RXP;
			is_pending_crqst = false;
			last_opt_header = opt_header;
			opt_header = (struct OptHeader*)(opt_crqst + 1);
		}

/* OPT_FIN */
		if (Option::FIN == flags)
		{
			struct OptFin *opt_fin;

			opt_total_length += sizeof(struct OptHeader) +
					    sizeof(struct OptFin);
			opt_header->opt_type	= Option::FIN;
			opt_header->opt_length	= sizeof(struct OptHeader) +
			  sizeof(struct OptFin);
			opt_fin = (struct OptFin*)(opt_header + 1);
			opt_fin->opt_reserved = 0;
			last_opt_header = opt_header;
			opt_header = (struct OptHeader*)(opt_fin + 1);
		}

		last_opt_header->opt_type |= ZmqPGM_OPT_END;
		opt_len->opt_total_length = opt_total_length;
	}

/* checksum optional for SPMs */
	header->checksum = 0;
	header->checksum = csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   flags != Option::SYN && is_controlled_spm,	/* rate limited */
			   NULL,
			   true,		/* with router alert */
			   tpdu_length,
			   (struct sockaddr*)&send_gsr.gsr_group,
			   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group), ZuMv(backing));
	if (sent < 0) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		if (ZuLikely(ZmqPGM_SOCK_EAGAIN == save_errno ||
		  ZmqPGM_SOCK_ENOBUFS == save_errno))
		{
			rxBlockedBytes = tpdu_length + iphdr_len;
			rxRepairBlocked = false;
			return false;
		}
/* fall through silently on other errors */
	}

/* advance SPM sequence only on successful transmission */
	spm_sqn++;
	cumulative_stats[TxCounter::BytesSent] += (uint32_t)tpdu_length;
	return true;
}

/* send a NAK confirm (NCF) message with provided sequence number list.
 *
 * on success, TRUE is returned, returns FALSE if operation would block.
 */

bool
Socket::send_ncf(
	const struct sockaddr* const __restrict__ nak_src_nla,
	const struct sockaddr* const __restrict__ nak_grp_nla,
	const uint32_t			      sequence,
	const bool			      is_parity		/* send parity NCF */
	)
{
	size_t		   tpdu_length;
	char		  *buf;
	struct Header *header;
	struct Nak	  *ncf;
	struct Nak6	  *ncf6;
	ssize_t		   sent;

/* pre-conditions */
	ZmAssert(NULL != nak_src_nla);
	ZmAssert(NULL != nak_grp_nla);
	ZmAssert(nak_src_nla->sa_family == nak_grp_nla->sa_family);

#ifdef SOURCE_DEBUG
	char saddr[INET6_ADDRSTRLEN], gaddr[INET6_ADDRSTRLEN];
	sockaddrNtop (nak_src_nla, saddr, sizeof(saddr));
	sockaddrNtop (nak_grp_nla, gaddr, sizeof(gaddr));
	ZmqPGM_LOG_DEBUG ("send_ncf (sock:%p nak-src-nla:%s nak-grp-nla:%s sequence:%"
	  PRIu32" is-parity:%s)",
		(void*)this,
		saddr,
		gaddr,
		sequence,
		is_parity ? "TRUE": "FALSE"
		);
#endif

	tpdu_length = sizeof(struct Header);
	tpdu_length += (AF_INET == nak_src_nla->sa_family) ?
				sizeof(struct Nak) :
				sizeof(struct Nak6);
	auto backing = wireBuffer(tpdu_length, true);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	header = (struct Header*)buf;
	ncf  = (struct Nak *)(header + 1);
	ncf6 = (struct Nak6*)(header + 1);
	memcpy (header->gsi, &tsi.gsi, sizeof(GSI));
	header->sport	= tsi.sport;
	header->dport	= dport;
	header->type        = PacketType::NCF;
	header->options     = is_parity ? PacketFlags::Parity() : 0;
	header->tsduLength = 0;

/* NCF */
	ncf->nak_sqn		= sequence;

/* source nla */
	sockaddrToNla (nak_src_nla, (char*)&ncf->nak_src_nla_afi);

/* group nla */
	sockaddrToNla (nak_grp_nla, (AF_INET6 == nak_src_nla->sa_family) ?
						(char*)&ncf6->nak6_grp_nla_afi :
						(char*)&ncf->nak_grp_nla_afi );
	header->checksum = 0;
	header->checksum = csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   false,			/* not rate limited */
			   NULL,
			   true,			/* with router alert */
			   tpdu_length,
			   (struct sockaddr*)&send_gsr.gsr_group,
			   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group), ZuMv(backing));
	if (sent < 0) return false;

	cumulative_stats[TxCounter::BytesSent] += (uint32_t)tpdu_length;
	return true;
}

/* A NCF packet with a OPT_NAK_LIST option extension
 *
 * on success, TRUE is returned.  on error, FALSE is returned.
 */

bool
Socket::send_ncf_list(
	const struct sockaddr* const __restrict__ nak_src_nla,
	const struct sockaddr* const __restrict__ nak_grp_nla,
	struct SeqList* const __restrict__ sqn_list,		/* will change to network-order */
	const bool			      is_parity		/* send parity NCF */
	)
{
	size_t			 tpdu_length;
	char			*buf;
	struct Header	*header;
	struct Nak		*ncf;
	struct Nak6		*ncf6;
	struct OptHeader	*opt_header;
	struct OptLength	*opt_len;
	struct OptNakList	*opt_nak_list;
	ssize_t			 sent;

/* pre-conditions */
	ZmAssert(NULL != nak_src_nla);
	ZmAssert(NULL != nak_grp_nla);
	ZmAssert(sqn_list->len > 1);
	ZmAssert(sqn_list->len <= 63);
	ZmAssert(nak_src_nla->sa_family == nak_grp_nla->sa_family);

#ifdef SOURCE_DEBUG
	char saddr[INET6_ADDRSTRLEN], gaddr[INET6_ADDRSTRLEN];
	char list[1024];
	sockaddrNtop (nak_src_nla, saddr, sizeof(saddr));
	sockaddrNtop (nak_grp_nla, gaddr, sizeof(gaddr));
	sprintf (list, "%" PRIu32, sqn_list->sqn[0]);
	for (uint_fast8_t i = 1; i < sqn_list->len; i++) {
		char sequence[ 2 + strlen("4294967295") ];
		sprintf (sequence, " %" PRIu32, sqn_list->sqn[i]);
		strcat (list, sequence);
	}
	ZmqPGM_LOG_DEBUG
	  ("send_ncf_list (sock:%p nak-src-nla:%s nak-grp-nla:%s sqn-list:[%s] is-parity:%s)",
		(void*)this,
		saddr,
		gaddr,
		list,
		is_parity ? "TRUE": "FALSE"
		);
#endif

	tpdu_length = sizeof(struct Header) +
			     sizeof(struct OptLength) +		/* includes header */
			     sizeof(struct OptHeader) + sizeof(uint8_t) +
			     ( (sqn_list->len-1) * sizeof(uint32_t) );
	tpdu_length += (AF_INET == nak_src_nla->sa_family) ? sizeof(struct Nak) :
	  sizeof(struct Nak6);
	auto backing = wireBuffer(tpdu_length, true);
	if (!backing) return false;
	buf = reinterpret_cast<char*>(backing->data());
	header = (struct Header*)buf;
	ncf  = (struct Nak *)(header + 1);
	ncf6 = (struct Nak6*)(header + 1);
	memcpy (header->gsi, &tsi.gsi, sizeof(GSI));
	header->sport	= tsi.sport;
	header->dport	= dport;
	header->type        = PacketType::NCF;
	header->options     = is_parity ? (PacketFlags::Present() | PacketFlags::Network() |
	  PacketFlags::Parity()) : (PacketFlags::Present() | PacketFlags::Network());
	header->tsduLength = 0;
/* NCF */
	ncf->nak_sqn		= sqn_list->sqn[0];

/* source nla */
	sockaddrToNla (nak_src_nla, (char*)&ncf->nak_src_nla_afi);

/* group nla */
	sockaddrToNla (nak_grp_nla, (AF_INET6 == nak_src_nla->sa_family) ?
	  (char*)&ncf6->nak6_grp_nla_afi : (char*)&ncf->nak_grp_nla_afi );

/* OPT_NAK_LIST */
	opt_len = (AF_INET6 == nak_src_nla->sa_family) ? (struct OptLength*)(ncf6 + 1) :
	  (struct OptLength*)(ncf + 1);
	opt_len->opt_type	= Option::Length;
	opt_len->opt_length	= sizeof(struct OptLength);
	opt_len->opt_total_length = (uint16_t)(sizeof(struct OptLength) +
						sizeof(struct OptHeader) +
						sizeof(uint8_t) +
						( (sqn_list->len-1) * sizeof(uint32_t) ));
	opt_header = (struct OptHeader*)(opt_len + 1);
	opt_header->opt_reserved = 0;
	opt_header->opt_type	= Option::NAKList | ZmqPGM_OPT_END;
	opt_header->opt_length	= sizeof(struct OptHeader) +
				  sizeof(uint8_t) +
				  ( (sqn_list->len-1) * sizeof(uint32_t) );
	opt_nak_list = (struct OptNakList*)(opt_header + 1);
	opt_nak_list->opt_reserved = 0;
/* to network-order */
	for (uint_fast8_t i = 1; i < sqn_list->len; i++)
		opt_nak_list->opt_sqn[i-1] = sqn_list->sqn[i];

	header->checksum    = 0;
	header->checksum	= csumFold (csumPartial (buf, (uint16_t)tpdu_length, 0));

	sent = send_packet(
			   false,			/* not rate limited */
			   NULL,
			   true,			/* with router alert */
			   tpdu_length,
			   (struct sockaddr*)&send_gsr.gsr_group,
			   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group), ZuMv(backing));
	if (sent < 0) return false;

	cumulative_stats[TxCounter::BytesSent] += (uint32_t)tpdu_length;
	return true;
}

/* cancel any pending heartbeat SPM and schedule a new one
 */

void
Socket::reset_heartbeat_spm(
	const Time	now
	)
{
	timer_mutex.lock();
	const Time next_poll = this->next_poll;
	spm_heartbeat_state = 1;
	next_heartbeat_spm = now + heartbeat[0];
	if (timeAfter( next_poll, next_heartbeat_spm ))
	{
		this->next_poll = next_heartbeat_spm;
		if (wakeRx) wakeRx();
	}
	timer_mutex.unlock();
}


/* send one PGM original data packet, callee owned memory.
 *
 * on success, returns PGM_IO_STATUS_NORMAL, on block for non-blocking sockets
 * returns PGM_IO_STATUS_WOULD_BLOCK, returns PGM_IO_STATUS_RATE_LIMITED if
 * packet size exceeds the current rate limit.
 */

int
Socket::send_odata_copy(
	const void*	       __restrict__	tsdu,
	const uint16_t			tsdu_length,
	size_t*		       __restrict__	bytes_written
	)
{
	auto &pending = pkt_dontwait_state;
	void	*data;
	ssize_t	 sent;

/* pre-conditions */
	ZmAssert(tsdu_length <= max_tsdu);
	if (ZuLikely(tsdu_length)) ZmAssert(NULL != tsdu);

	ZmqPGM_LOG_DEBUG ("send_odata_copy (sock:%p tsdu:%p tsdu_length:%u bytes-written:%p)",
		(void*)this, tsdu, tsdu_length, (void*)bytes_written);

	const sa_family_t pgmcc_family = use_pgmcc ? family : 0;
	const size_t      tpdu_length  = tsdu_length + pktOffset (false, pgmcc_family);

/* continue if blocked mid-apdu, updating timestamp */
	if (is_apdu_eagain) {
		pending.skb->tstamp = monotonicUS();
		goto retry_send;
	}

	pending.skb = allocateOriginal();
	if (!pending.skb) {
		txBlockedBytes = 0;
		return IOStatus::RateLimited;
	}
	pending.skb->sock = this;
	pending.skb->tstamp = monotonicUS();
	pending.skb->reserve((uint16_t)pktOffset (false, pgmcc_family));
	pending.skb->put((uint16_t)tsdu_length);

	pending.skb->pgmHeader	= (struct Header*)pending.skb->head;
	pending.skb->dataHeader	= (struct Data*)(pending.skb->pgmHeader + 1);
	memcpy (pending.skb->pgmHeader->gsi, &tsi.gsi, sizeof(GSI));
	pending.skb->pgmHeader->sport	= tsi.sport;
	pending.skb->pgmHeader->dport	= dport;
	pending.skb->pgmHeader->type	= PacketType::ODATA;
	pending.skb->pgmHeader->options	= use_pgmcc ? PacketFlags::Present() : 0;
	pending.skb->pgmHeader->tsduLength = tsdu_length;

/* ODATA */
	pending.skb->dataHeader->data_sqn		= window->next_lead();
	pending.skb->dataHeader->data_trail	= window->trail();

	pending.skb->pgmHeader->checksum	= 0;
	data = pending.skb->dataHeader + 1;
/* congestion control option header indicating elected peer for ACKs. */
	if (use_pgmcc) {
		struct OptHeader		*opt_header;
		struct OptLength		*opt_len;
		struct OptPgmccData	*pgmcc_data;
		const size_t opt_pgmcc_data_len = ((AF_INET6 == acker_nla.ss_family) ?
							sizeof (struct Opt6PgmccData) :
							sizeof (struct OptPgmccData));
		opt_len = static_cast<struct OptLength*>(data);
		opt_len->opt_type	= Option::Length;
		opt_len->opt_length	= sizeof (struct OptLength);
		opt_len->opt_total_length = (uint16_t)(sizeof (struct OptLength) +
							sizeof (struct OptHeader) +
							opt_pgmcc_data_len);
		opt_header = (struct OptHeader*)(opt_len + 1);
		opt_header->opt_type	= Option::PGMCCData | ZmqPGM_OPT_END;
		opt_header->opt_length	= sizeof (struct OptHeader) +
						opt_pgmcc_data_len;
		pgmcc_data  = (struct OptPgmccData *)(opt_header + 1);
		pgmcc_data->opt_reserved = 0;
		pgmcc_data->opt_tstamp = (uint32_t)ZmqPGM_TO_MSECS (pending.skb->tstamp);
/* acker nla */
		sockaddrToNla ((struct sockaddr*)&acker_nla, (char*)&pgmcc_data->opt_nla_afi);
		data = (char*)opt_header + opt_header->opt_length;
	}
	{
	const size_t   headerLen		= (char*)data - (char*)pending.skb->pgmHeader;
	const uint32_t unfolded_header = csumPartial (
		pending.skb->pgmHeader, (uint16_t)headerLen, 0);
	pending.unfolded_odata = csumPartialCopy (
		tsdu, data, (uint16_t)tsdu_length, 0);
	pending.skb->pgmHeader->checksum = csumFold (csumBlockAdd (
		unfolded_header, pending.unfolded_odata, (uint16_t)headerLen));
	}

/* add to transmit window, skb::data set to payload */
	txw_spinlock.lock();
	pending.skb->set_unfolded_checksum(pending.unfolded_odata);
	window->add(pending.skb);
	txw_spinlock.unlock();

/* check rate limit at last moment */
	pending.is_rate_limited = false;
	if (is_nonblocking && is_controlled_odata)
	{
		if (!rateCheck2 (&rate_control,		/* total rate limit */
				      &odata_rate_control,	/* original data limit */
				      tpdu_length,	/* excludes IP header len */
				      is_nonblocking))
		{
			is_apdu_eagain = true;
			txBlockedBytes = tpdu_length + iphdr_len;
			return IOStatus::RateLimited;
		}
		pending.is_rate_limited = true;
	}
retry_send:

/* congestion control: early exit on empty token bucket */
	if (use_pgmcc &&
	    tokens < fp8 (1))
	{
//		pgm_trace (PGM_LOG_ROLE_CONGESTION_CONTROL,ZmqPGM_TR("Token limit reached."));
		is_apdu_eagain = true;
		txBlockedBytes = tpdu_length + iphdr_len;
		return IOStatus::Congestion;
	}

	sent = send_packet(
			   !pending.is_rate_limited,	/* rate limit on blocking */
			   &odata_rate_control,
			   false,			/* regular socket */
			   tpdu_length,
			   (struct sockaddr*)&send_gsr.gsr_group,
			   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group),
			     pending.skb->backing);
	if (sent < 0) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		if (ZuLikely(ZmqPGM_SOCK_EAGAIN == save_errno ||
		  ZmqPGM_SOCK_ENOBUFS == save_errno))
		{
			is_apdu_eagain = true;
			txBlockedBytes = tpdu_length + iphdr_len;
			if (ZmqPGM_SOCK_ENOBUFS == save_errno)
				return IOStatus::RateLimited;
			return IOStatus::WouldBlock;
		}
/* fall through silently on other errors */
	}

/* success */
	is_apdu_eagain = false;
/* SPM heartbeats decay from last sent data packet */
	reset_heartbeat_spm(pending.skb->tstamp);
/* congestion control: remove token from bucket */
	if (use_pgmcc) {
		tokens -= fp8 (1);
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_CONGESTION_CONTROL,
		  ZmqPGM_TR("PGMCC tokens-- (T:%u W:%u)"),
			   fp8tou (tokens), fp8tou (cwnd_size));
		ack_expiry = pending.skb->tstamp + ack_expiry_ivl;
	}
/* increment socket statistics */
	if (ZuLikely((size_t)sent == tpdu_length)) {
		cumulative_stats[TxCounter::DataBytesSent] += tsdu_length;
		cumulative_stats[TxCounter::DataMsgsSent]  ++;
		cumulative_stats[TxCounter::BytesSent] += (uint32_t)(tpdu_length + iphdr_len);
	}
/* check for end of transmission group for pro-active packets */
	if (use_proactive_parity) {
		const uint32_t odata_sqn = pending.skb->dataHeader->data_sqn;
		const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
		if (!((odata_sqn + 1) & ~tg_sqn_mask))
			schedule_proactive_nak(odata_sqn & tg_sqn_mask);
	}

/* return data payload length sent */
	if (bytes_written)
		*bytes_written = tsdu_length;
	return IOStatus::Normal;
}

/* send one PGM original data packet, callee owned scatter/gather io vector
 *
 *    ⎢ DATA₀ ⎢
 *    ⎢ DATA₁ ⎢ → send_odatav() →  ⎢ TSDU₀ ⎢ → libc
 *    ⎢   ⋮   ⎢
 *
 * on success, returns PGM_IO_STATUS_NORMAL, on block for non-blocking sockets
 * returns PGM_IO_STATUS_WOULD_BLOCK, returns PGM_IO_STATUS_RATE_LIMITED if
 * packet size exceeds the current rate limit.
 */

int
Socket::sendSmall(Zi::IOQueue &buffers, unsigned length, size_t *bytes_written)
{
	auto &pending = pkt_dontwait_state;
	char		*dst;
	size_t		 tpdu_length;
	ssize_t		 sent;

/* continue if blocked on send */
	if (is_apdu_eagain) {
		ZmAssert((char*)pending.skb->tail > (char*)pending.skb->head);
		tpdu_length = (char*)pending.skb->tail - (char*)pending.skb->head;
		goto retry_send;
	}

	pending.tsdu_length = length;
	if (length > max_tsdu) return IOStatus::Error;

	pending.skb = allocateOriginal();
	if (!pending.skb) {
		txBlockedBytes = 0;
		return IOStatus::RateLimited;
	}
	pending.skb->sock = this;
	pending.skb->tstamp = monotonicUS();
	{
		const sa_family_t pgmcc_family = use_pgmcc ? family : 0;
		pending.skb->reserve((uint16_t)pktOffset (false, pgmcc_family));
		pending.skb->put((uint16_t)pending.tsdu_length);

		pending.skb->pgmHeader  = (struct Header*)pending.skb->head;
		pending.skb->dataHeader    = (struct Data*)(pending.skb->pgmHeader + 1);
		memcpy (pending.skb->pgmHeader->gsi, &tsi.gsi, sizeof(GSI));
		pending.skb->pgmHeader->sport	= tsi.sport;
		pending.skb->pgmHeader->dport	= dport;
		pending.skb->pgmHeader->type	= PacketType::ODATA;
		pending.skb->pgmHeader->options	= 0;
		pending.skb->pgmHeader->tsduLength =
			(uint16_t)pending.tsdu_length;

/* ODATA */
		pending.skb->dataHeader->data_sqn =
			window->next_lead();
		pending.skb->dataHeader->data_trail	= window->trail();

		pending.skb->pgmHeader->checksum	= 0;
		const size_t   headerLen =
			(char*)(pending.skb->dataHeader + 1) - (char*)pending.skb->pgmHeader;
		const uint32_t unfolded_header = csumPartial (
			pending.skb->pgmHeader, (uint16_t)headerLen, 0);

		dst = reinterpret_cast<char*>(pending.skb->dataHeader + 1);
		pending.unfolded_odata = copyPublication(buffers, dst, length);

		pending.skb->pgmHeader->checksum = csumFold (csumBlockAdd (
			unfolded_header, pending.unfolded_odata, (uint16_t)headerLen));
	}

/* add to transmit window, skb::data set to payload */
	txw_spinlock.lock();
	pending.skb->set_unfolded_checksum(pending.unfolded_odata);
	window->add(pending.skb);
	txw_spinlock.unlock();

	ZmAssert((char*)pending.skb->tail > (char*)pending.skb->head);
	tpdu_length = (char*)pending.skb->tail - (char*)pending.skb->head;

/* check rate limit at last moment */
	pending.is_rate_limited = false;
	if (is_nonblocking && is_controlled_odata)
	{
		if (!rateCheck2 (&rate_control,		/* total rate limit */
				      &odata_rate_control,	/* original data limit */
				      tpdu_length,	/* excludes IP header len */
				      is_nonblocking))
		{
			is_apdu_eagain = true;
			txBlockedBytes = tpdu_length + iphdr_len;
			return IOStatus::RateLimited;
		}
		pending.is_rate_limited = true;
	}

retry_send:
	sent = send_packet(
			   !pending.is_rate_limited,	/* rate limit on blocking */
			   &odata_rate_control,
			   false,			/* regular socket */
			   tpdu_length,
			   (struct sockaddr*)&send_gsr.gsr_group,
			   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group),
			     pending.skb->backing);
	if (sent < 0) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		if (ZuLikely(ZmqPGM_SOCK_EAGAIN == save_errno ||
		  ZmqPGM_SOCK_ENOBUFS == save_errno))
		{
			is_apdu_eagain = true;
			txBlockedBytes = tpdu_length + iphdr_len;
			if (ZmqPGM_SOCK_ENOBUFS == save_errno)
				return IOStatus::RateLimited;
			return IOStatus::WouldBlock;
		}
/* fall through silently on other errors */
	}

/* success */
	is_apdu_eagain = false;
/* SPM heartbeats decay from last sent data packet */
	reset_heartbeat_spm(pending.skb->tstamp);
/* increment socket statistics */
	if (ZuLikely((size_t)sent == tpdu_length)) {
		cumulative_stats[TxCounter::DataBytesSent] += pending.tsdu_length;
		cumulative_stats[TxCounter::DataMsgsSent]  ++;
		cumulative_stats[TxCounter::BytesSent] += (uint32_t)(tpdu_length + iphdr_len);
	}
/* check for end of transmission group */
	if (use_proactive_parity) {
		const uint32_t odata_sqn   = pending.skb->dataHeader->data_sqn;
		const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
		if (!((odata_sqn + 1) & ~tg_sqn_mask))
			schedule_proactive_nak(odata_sqn & tg_sqn_mask);
	}

/* return data payload length sent */
	if (bytes_written)
		*bytes_written = pending.tsdu_length;
	return IOStatus::Normal;
}

/* Send a publication with fragmentation disabled.
 *
 * on success, returns PGM_IO_STATUS_NORMAL, on block for non-blocking sockets
 * returns PGM_IO_STATUS_WOULD_BLOCK, returns PGM_IO_STATUS_RATE_LIMITED if
 * packet size exceeds the current rate limit.
 */

int
Socket::send(
	const void*	       __restrict__	apdu,
	const size_t			apdu_length,
	size_t*	       	       __restrict__	bytes_written
	)
{
	ZmqPGM_LOG_DEBUG ("pgm_send (sock:%p apdu:%p apdu-length:%zu bytes-written:%p)",
		(void*)this, apdu, apdu_length, (void*)bytes_written);

/* parameters */
	if (ZuLikely(apdu_length)) if (!(NULL != apdu)) return IOStatus::Error;

/* shutdown */
	if (ZuUnlikely(lock.readtrylock()))
		return IOStatus::Error;

/* state */
	if (ZuUnlikely(!is_bound ||
	    is_destroyed ||
	    apdu_length > max_tsdu))
	{
		lock.readunlock();
		return IOStatus::Error;
	}

	source_mutex.lock();
	const int status = send_odata_copy(apdu, uint16_t(apdu_length), bytes_written);
	source_mutex.unlock();
	lock.readunlock();
	return status;
}

// Consume only the spans used to construct the next retained packet.
uint32_t Socket::copyPublication(Zi::IOQueue &buffers, void *dst_, unsigned length)
{
	auto dst = static_cast<uint8_t*>(dst_);
	unsigned offset = 0;
	uint32_t sum = 0;
	while (offset < length) {
		auto buf = buffers.headPtr();
		ZmAssert(buf);
		unsigned bytes = std::min(length - offset, buf->length);
		auto part = csumPartialCopy(buf->cspan().data(), dst + offset, uint16_t(bytes),
		  0);
		sum = offset ? csumBlockAdd(sum, part, uint16_t(offset)) : part;
		offset += bytes;
		if (bytes == buf->length) buffers.shift();
		else buf->advance(bytes);
	}
	return sum;
}

int
Socket::sendPublication(Zi::IOQueue &buffers, unsigned length, size_t *bytes_written)
{
	auto &pending = pkt_dontwait_state;
	unsigned packets_sent = 0;
	size_t bytes_sent = 0, data_bytes_sent = 0;
	Time lastSent = 0;
	int save_errno;

	if (ZuUnlikely(lock.readtrylock())) return IOStatus::Error;
	if (ZuUnlikely(!is_bound || is_destroyed || length > max_apdu)) {
		lock.readunlock();
		return IOStatus::Error;
	}

	source_mutex.lock();
	const sa_family_t pgmcc_family = use_pgmcc ? family : 0;
	if (length <= max_tsdu) {
		int status = sendSmall(buffers, length, bytes_written);
		source_mutex.unlock();
		lock.readunlock();
		return status;
	}
	if (is_apdu_eagain) {
		if (pending.skb) goto retry_one_apdu_send;
		goto allocate_fragment;
	}
	pending.apdu_length = length;

/* if non-blocking calculate total wire size and check rate limit */
	pending.is_rate_limited = false;
	if (is_nonblocking && is_controlled_odata)
	{
		size_t payload = source_max_tsdu(true);
		size_t packets = 1 + (pending.apdu_length - 1) / payload;
		size_t tpdu_length = pending.apdu_length +
			packets * (iphdr_len + pktOffset(true, pgmcc_family));

		if (!rateCheck2 (&rate_control,
				      &odata_rate_control,
				      tpdu_length - iphdr_len,	/* includes 1 × IP header len */
				      is_nonblocking))
		{
			txBlockedBytes = tpdu_length;
			source_mutex.unlock();
			lock.readunlock();
			return IOStatus::RateLimited;
		}
		pending.is_rate_limited = true;
	}

	pending.data_bytes_offset	= 0;

	pending.first_sqn		= window->next_lead();

	do {
		size_t			 tpdu_length, header_length;
		struct OptHeader	*opt_header;
		struct OptLength	*opt_len;
		ssize_t			 sent;

/* retrieve packet storage from transmit window */
allocate_fragment:
		header_length = pktOffset (true, pgmcc_family);
		pending.tsdu_length = std::min<size_t>(source_max_tsdu(true),
		  pending.apdu_length - pending.data_bytes_offset );
		pending.skb = allocateOriginal();
		if (!pending.skb) {
			is_apdu_eagain = true;
			txBlockedBytes = 0;
			save_errno = ZmqPGM_SOCK_ENOBUFS;
			goto blocked;
		}
		pending.skb->sock = this;
		pending.skb->tstamp = monotonicUS();
		pending.skb->reserve((uint16_t)header_length);
		pending.skb->put((uint16_t)pending.tsdu_length);

		pending.skb->pgmHeader  = (struct Header*)pending.skb->head;
		pending.skb->dataHeader    = (struct Data*)(pending.skb->pgmHeader + 1);
		memcpy (pending.skb->pgmHeader->gsi, &tsi.gsi, sizeof(GSI));
		pending.skb->pgmHeader->sport	= tsi.sport;
		pending.skb->pgmHeader->dport	= dport;
		pending.skb->pgmHeader->type	= PacketType::ODATA;
		pending.skb->pgmHeader->options	= PacketFlags::Present();
		pending.skb->pgmHeader->tsduLength =
			(uint16_t)pending.tsdu_length;

/* ODATA */
		pending.skb->dataHeader->data_sqn =
			window->next_lead();
		pending.skb->dataHeader->data_trail	= window->trail();

/* OPT_LENGTH */
		opt_len					= (struct OptLength*)(
		  pending.skb->dataHeader + 1);
		opt_len->opt_type			= Option::Length;
		opt_len->opt_length			= sizeof(struct OptLength);
		opt_len->opt_total_length = (uint16_t)(sizeof(struct OptLength) +
		  sizeof(struct OptHeader) + sizeof(struct OptFragment));
/* OPT_FRAGMENT */
		opt_header				= (struct OptHeader*)(opt_len + 1);
		opt_header->opt_reserved = 0;
		opt_header->opt_type			= Option::Fragment | ZmqPGM_OPT_END;
		opt_header->opt_length			= sizeof(struct OptHeader) +
							  sizeof(struct OptFragment);
		pending.skb->fragmentOpt			= (struct OptFragment*)(opt_header
		  + 1);
		pending.skb->fragmentOpt->opt_reserved	= 0;
		pending.skb->fragmentOpt->opt_sqn		= pending.first_sqn;
		pending.skb->fragmentOpt->opt_frag_off	= (uint32_t)pending.data_bytes_offset;
		pending.skb->fragmentOpt->opt_frag_len	= (uint32_t)pending.apdu_length;

	{
/* checksum & copy */
		pending.skb->pgmHeader->checksum	= 0;
		const size_t   headerLen =
			(char*)(pending.skb->fragmentOpt + 1) - (char*)pending.skb->pgmHeader;
		const uint32_t unfolded_header = csumPartial (
			pending.skb->pgmHeader, (uint16_t)headerLen, 0);

		pending.unfolded_odata =
			copyPublication(buffers, pending.skb->fragmentOpt + 1,
			  pending.tsdu_length);

		pending.skb->pgmHeader->checksum = csumFold (csumBlockAdd (
			unfolded_header, pending.unfolded_odata, (uint16_t)headerLen));
	}

/* add to transmit window, skb::data set to payload */
		txw_spinlock.lock();
		pending.skb->set_unfolded_checksum(pending.unfolded_odata);
		window->add(pending.skb);
		txw_spinlock.unlock();

retry_one_apdu_send:
		tpdu_length = (char*)pending.skb->tail - (char*)pending.skb->head;
		sent = send_packet(
				   !pending.is_rate_limited,	/* rate limited on blocking */
				   &odata_rate_control,
				   false,			/* regular socket */
				   tpdu_length,
				   (struct sockaddr*)&send_gsr.gsr_group,
				   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group),
				     pending.skb->backing);
		if (sent < 0) {
			save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
			if (ZuLikely(ZmqPGM_SOCK_EAGAIN == save_errno ||
			  ZmqPGM_SOCK_ENOBUFS == save_errno))
			{
				is_apdu_eagain = true;
				txBlockedBytes = tpdu_length + iphdr_len;
				goto blocked;
			}
/* fall through silently on other errors */
		}


		if (ZuLikely((size_t)sent == tpdu_length)) {
			bytes_sent += tpdu_length + iphdr_len;	/* as counted at IP layer */
			packets_sent++;					/* IP packets */
			data_bytes_sent += pending.tsdu_length;
			lastSent = pending.skb->tstamp;
		}

		pending.data_bytes_offset += pending.tsdu_length;

/* check for end of transmission group */
		if (use_proactive_parity) {
			const uint32_t odata_sqn = pending.skb->dataHeader->data_sqn;
			const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
			if (!((odata_sqn + 1) & ~tg_sqn_mask))
				schedule_proactive_nak(odata_sqn & tg_sqn_mask);
		}

	} while ( pending.data_bytes_offset  < pending.apdu_length );
	ZmAssert(pending.data_bytes_offset == pending.apdu_length);

/* success */
	is_apdu_eagain = false;
/* SPM heartbeats decay from last sent data packet */
	reset_heartbeat_spm(pending.skb->tstamp);
/* increment socket statistics */
	cumulative_stats[TxCounter::BytesSent] += (uint32_t)bytes_sent;
	cumulative_stats[TxCounter::DataMsgsSent]  += packets_sent;
	cumulative_stats[TxCounter::DataBytesSent] += data_bytes_sent;
	if (bytes_written)
		*bytes_written = pending.apdu_length;
	source_mutex.unlock();
	lock.readunlock();
	return IOStatus::Normal;

blocked:
	if (bytes_sent) {
		reset_heartbeat_spm(lastSent);
		cumulative_stats[TxCounter::BytesSent] += (uint32_t)bytes_sent;
		cumulative_stats[TxCounter::DataMsgsSent]  += packets_sent;
		cumulative_stats[TxCounter::DataBytesSent] += data_bytes_sent;
	}
	source_mutex.unlock();
	lock.readunlock();
	if (ZmqPGM_SOCK_ENOBUFS == save_errno)
		return IOStatus::RateLimited;
	return IOStatus::WouldBlock;
}

/* send repair packet.
 *
 * on success, TRUE is returned.  on error, FALSE is returned.
 */

bool
Socket::send_rdata(
	struct PacketBuf* __restrict__ skb
	)
{
	size_t			 tpdu_length;
	struct Header	*header;
	struct Data		*rdata;
	ssize_t			 sent;

/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert((char*)skb->tail > (char*)skb->head);

	tpdu_length = (char*)skb->tail - (char*)skb->head;
	rxRepairBlocked = true;

/* Repairs use their own backing while the original is retained or in flight. */
	auto backing = wireBuffer(tpdu_length, true);
	if (!backing) {
		rxBlockedBytes = tpdu_length + iphdr_len;
		return false;
	}
/* rate check including rdata specific limits */
	if (is_controlled_rdata &&
	    !rateCheck2 (&rate_control,		/* total rate limit */
			      &rdata_rate_control,	/* repair data limit */
			      tpdu_length,	/* excludes IP header len */
			      is_nonblocking))
	{
		rxBlockedBytes = tpdu_length + iphdr_len;
		return false;
	}

	backing->append(ZuBSpan{static_cast<const uint8_t*>(skb->head), unsigned(tpdu_length)});
	header = reinterpret_cast<Header*>(backing->data());
	rdata = reinterpret_cast<Data*>(header + 1);
	header->type		= PacketType::RDATA;
/* RDATA */
	rdata->data_trail		= window->trail();

	header->checksum		= 0;
	const size_t header_length	= tpdu_length - header->tsduLength;
	const uint32_t unfolded_header	= csumPartial (header, (uint16_t)header_length, 0);
	const uint32_t unfolded_odata	= skb->unfolded_checksum();
	header->checksum		= csumFold (csumBlockAdd (unfolded_header, unfolded_odata,
	  (uint16_t)header_length));

/* congestion control */
	if (use_pgmcc &&
	    tokens < fp8 (1))
	{
//		pgm_trace (PGM_LOG_ROLE_CONGESTION_CONTROL,ZmqPGM_TR("Token limit reached."));
		rxBlockedBytes = tpdu_length + iphdr_len;
		return false;
	}

	sent = send_packet(
			   false,			/* already rate limited */
			   &rdata_rate_control,
			   true,			/* with router alert */
			   tpdu_length,
			   (struct sockaddr*)&send_gsr.gsr_group,
			   sockaddrLen((struct sockaddr*)&send_gsr.gsr_group), backing);
	if (sent < 0) {
		const int save_errno = ZmqPGM_GET_LAST_SOCK_ERROR();
		if (ZuLikely(ZmqPGM_SOCK_EAGAIN == save_errno ||
		  ZmqPGM_SOCK_ENOBUFS == save_errno))
		{
			rxBlockedBytes = tpdu_length + iphdr_len;
			return false;
		}
/* fall through silently on other errors */
	}

	const Time now = monotonicUS();

	if (use_pgmcc) {
		tokens -= fp8 (1);
		ack_expiry = now + ack_expiry_ivl;
	}

/* re-set spm timer: we are already in the timer thread, no need to prod timers
 */
	timer_mutex.lock();
	spm_heartbeat_state = 1;
	next_heartbeat_spm = now + heartbeat[0];
	timer_mutex.unlock();

	cumulative_stats[TxCounter::SelectiveBytesRetransmitted] += header->tsduLength;
	cumulative_stats[TxCounter::SelectiveMsgsRetransmitted]++;
	  /* impossible to determine APDU count */
	cumulative_stats[TxCounter::BytesSent] += (uint32_t)(tpdu_length + iphdr_len);
	return true;
}

/* eof */

ZtEnumImplNS(TxCounter);

} // namespace Zmq::PGMImpl

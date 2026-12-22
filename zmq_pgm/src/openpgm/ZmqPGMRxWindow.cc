/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * A basic receive window: pointer array implementation.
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
#include <new>

#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMRxWindow_.hh>

namespace Zmq::PGMImpl {


//#define RXW_DEBUG





/* returns the pointer at the given index of the window.
 */

PacketBuf*
RxWindow::peek_slot(
	const uint32_t		sequence
	) const
{
/* pre-conditions */

	if (is_empty())
		return NULL;

	if (uint32Gte (sequence, trail_sequence) && uint32Lte (sequence, lead_sequence))
	{
		const uint_fast32_t index_ = slotIndex(sequence);
		struct PacketBuf* skb = slots[index_].packet;
		if (skb && skb->sequence != sequence) return nullptr;
/* availability only guaranteed inside commit window */
		if (uint32Lt (sequence, commit_lead)) {
			ZmAssert(NULL != skb);
			ZmAssert(skb->is_valid());
			ZmAssert(!skb->tsi.is_null());
		}
		return skb;
	}

	return NULL;
}

/* sections of the receive window:
 *
 *  |     Commit       |   Incoming   |
 *  |<---------------->|<------------>|
 *  |                  |              |
 * trail         commit-lead        lead
 *
 * commit buffers are currently held by the application, the window trail
 * cannot be advanced if packets remain in the commit buffer.
 *
 * incoming buffers are waiting to be passed to the application.
 */

uint32_t
RxWindow::commit_length() const
{
	return commit_lead - trail_sequence;
}

bool
RxWindow::commit_is_empty() const
{
	return (commit_length() == 0);
}

uint32_t
RxWindow::incoming_length() const
{
	return ( 1 + lead_sequence ) - commit_lead;
}

bool
RxWindow::incoming_is_empty() const
{
	return (incoming_length() == 0);
}

/* constructor for receive window.  zero-length windows are not permitted.
 *
 * returns pointer to window.
 */

RxWindow*
RxWindow::create(
	const TSI*const	tsi,
	const uint16_t		tpdu_size,
	const unsigned		sqns,		/* receive window size in sequence numbers */
	const unsigned		secs,		/* size in seconds */
	const ssize_t		max_rte,	/* max bandwidth */
	const uint32_t		ack_c_p
	)
{
	RxWindow* window;

/* pre-conditions */
	ZmAssert(NULL != tsi);
	ZmAssert(uint64_t(tpdu_size) > uint64_t(0));
	if (sqns) {
		ZmAssert(uint64_t(sqns) > uint64_t(0));
		ZmAssert(uint64_t(sqns & ZmqPGM_UINT32_SIGN_BIT) == uint64_t(0));
		ZmAssert(uint64_t(secs) == uint64_t(0));
		ZmAssert(uint64_t(max_rte) == uint64_t(0));
	} else {
		ZmAssert(uint64_t(secs) > uint64_t(0));
		ZmAssert(uint64_t(max_rte) > uint64_t(0));
	}

	ZmqPGM_LOG_DEBUG ("create (tsi:%s max-tpdu:%" PRIu16 " sqns:%" PRIu32
	  " secs %u max-rte %zd ack-c_p %" PRIu32 ")",
		tsi->text().terminate(), tpdu_size, sqns, secs, max_rte, ack_c_p);

/* calculate receive window parameters */
	ZmAssert(sqns || (secs && max_rte));
	const unsigned alloc_sqns = sqns ? sqns : (unsigned)( (secs * max_rte) / tpdu_size );
	window = new RxWindow{};
	window->slots.length(alloc_sqns, true);

	window->tsi		= tsi;
	window->max_tpdu	= tpdu_size;

/* empty state:
 *
 * trail = 0, lead = -1
 * commit_trail = commit_lead = rxw_trail = rxw_trail_init = 0
 */
	window->lead_sequence = -1;
	window->trail_sequence = window->lead_sequence + 1;

/* limit retransmit requests on late session joining */
	window->is_constrained = true;

/* minimum value of RS::k = 1 */
	window->tg_size = 1;

/* PGMCC filter weight */
	window->ack_c_p = fp16 (ack_c_p);
	window->bitmap = 0xffffffff;

/* post-conditions */
	ZmAssert(uint64_t(window->max_length()) == uint64_t(alloc_sqns));
	ZmAssert(uint64_t(window->length()) == uint64_t(0));
	ZmAssert(uint64_t(window->size()) == uint64_t(0));
	ZmAssert(window->is_empty());
	ZmAssert(!window->is_full());

	return window;
}

/* destructor for receive window.  must not be called more than once for same window.
 */

void
RxWindow::destroy()
{
	delete this;
}

RxWindow::~RxWindow()
{
/* pre-conditions */
	ZmAssert(uint64_t(max_length()) > uint64_t(0));

	ZmqPGM_LOG_DEBUG ("destroy (window:%p)", (const void*)this);

/* contents of window */
	while (!is_empty()) {
		remove_first();
	}

/* window must now be empty */
	ZmAssert(uint64_t(length()) == uint64_t(0));
	ZmAssert(uint64_t(size()) == uint64_t(0));
	ZmAssert(is_empty());
	ZmAssert(!is_full());

}

/* add skb to receive window.  window has fixed size and will not grow.
 * PGM skbuff data/tail pointers must point to the PGM payload, and hence skb->len
 * is allowed to be zero.
 *
 * if the skb sequence number indicates lost packets placeholders will be defined
 * for each missing entry in the window.
 *
 * side effects:
 *
 * 1) sequence number is set in skb from PGM header value.
 * 2) window may be updated with new skb.
 * 3) placeholders may be created for detected lost packets.
 * 4) parity skbs may be shuffled to accomodate original data.
 *
 * returns:
 * PGM_RXW_INSERTED - packet filled a waiting placeholder, skb consumed.
 * PGM_RXW_APPENDED - packet advanced window lead, skb consumed.
 * PGM_RXW_MISSING - missing packets detected whilst window lead was adanced, skb consumed.
 * PGM_RXW_DUPLICATE - re-transmission of previously seen packet.
 * PGM_RXW_MALFORMED - corrupted or invalid packet.
 * PGM_RXW_BOUNDS - packet out of window.
 *
 * it is an error to try to free the skb after adding to the window.
 */

int
RxWindow::add(
	struct PacketBuf* const __restrict__ skb,
	const Time		     now,
	const Time		     nak_rb_expiry
	  /* calculated expiry time for window skb */
	)
{
	RxWindowState* const state = &skb->rxState;
	int status;

/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(uint64_t(nak_rb_expiry) > uint64_t(0));
	ZmAssert(uint64_t(max_length()) > uint64_t(0));
	ZmAssert(skb->is_valid());
	ZmAssert(skb->repairLink.next == NULL);
	ZmAssert(skb->repairLink.prev == NULL);
	ZmAssert(!skb->tsi.is_null());
	ZmAssert((char*)skb->data > (char*)skb->head);
	ZmAssert(sizeof(struct Header) + sizeof(struct Data) <= (size_t)((char*)skb->data -
	  (char*)skb->head));
	ZmAssert(skb->len == ((char*)skb->tail - (char*)skb->data));

	ZmqPGM_LOG_DEBUG ("add (window:%p skb:%p nak_rb_expiry:%" ZmqPGM_TIME_FORMAT ")",
		(const void*)this, (const void*)skb, nak_rb_expiry);

	skb->sequence = skb->dataHeader->data_sqn;

/* protocol sanity check: tsdu size */
	if (ZuUnlikely(skb->len != skb->pgmHeader->tsduLength))
		return RxResult::Malformed;

/* protocol sanity check: valid trail pointer wrt. sequence */
	if (ZuUnlikely(skb->sequence - skb->dataHeader->data_trail >= ((UINT32_MAX/2)-1)))
		return RxResult::Bounds;

/* verify fragment header for original data, parity packets include a
 * parity fragment header
 */
	if (!(skb->pgmHeader->options & PacketFlags::Parity()) &&
	    skb->fragmentOpt)
	{
/* protocol sanity check: minimum APDU length */
		if (ZuUnlikely(skb->of_apdu_len() < skb->len))
			return RxResult::Malformed;

/* protocol sanity check: sequential ordering */
		if (ZuUnlikely(uint32Gt (skb->of_apdu_first_sqn(), skb->sequence)))
			return RxResult::Malformed;

/* protocol sanity check: maximum APDU length */
		if (ZuUnlikely(skb->of_apdu_len() > ZmqPGM_MAX_APDU))
			return RxResult::Malformed;

/* protocol sanity check: single fragment APDU */
		if (ZuUnlikely(skb->of_apdu_len() == skb->len))
			skb->fragmentOpt = NULL;
	}

/* first packet of a session defines the window */
	if (ZuUnlikely(!is_defined))
		define(skb->sequence - 1);	/* previous_lead needed for append to occur */
	else
		update_trail(skb->dataHeader->data_trail);

/* bounds checking for parity data occurs at the transmission group sequence number */
	if (skb->pgmHeader->options & PacketFlags::Parity())
	{
		if (uint32Lt (tg_sequence(skb->sequence), tg_sequence(commit_lead)))
			return RxResult::Duplicate;

		if (uint32Lt (tg_sequence(skb->sequence), tg_sequence(lead_sequence))) {
			has_event = 1;
			return insert(skb);
		}

		const struct PacketBuf* const first_skb = peek_slot(tg_sequence(skb->sequence));
		const RxWindowState* const first_state = &first_skb->rxState;

		if (tg_sequence(skb->sequence) == tg_sequence(lead_sequence)) {
			has_event = 1;
			if (NULL == first_state || first_state->is_contiguous) {
				state->is_contiguous = 1;
				return append(skb, now);
			} else
				return insert(skb);
		}

		ZmAssert(NULL != first_state);
		status = add_placeholder_range(tg_sequence(skb->sequence), now, nak_rb_expiry);
	}
	else
	{
		if (uint32Lt (skb->sequence, commit_lead)) {
			if (uint32Gte (skb->sequence, trail_sequence))
				return RxResult::Duplicate;
			else
				return RxResult::Bounds;
		}

		if (uint32Lte (skb->sequence, lead_sequence)) {
			has_event = 1;
			return insert(skb);
		}

		if (skb->sequence == next_lead()) {
			has_event = 1;
			if (is_first_of_tg_sqn(skb->sequence))
				state->is_contiguous = 1;
			return append(skb, now);
		}

		status = add_placeholder_range(skb->sequence, now, nak_rb_expiry);
	}

	if (RxResult::Appended == status) {
		status = append(skb, now);
		if (RxResult::Appended == status)
			status = RxResult::Missing;
	}
	return status;
}

/* trail is the next packet to commit upstream, lead is the leading edge
 * of the receive window with possible gaps inside, rxw_trail is the transmit
 * window trail for retransmit requests.
 */

/* define window by parameters of first data packet.
 */

void
RxWindow::define(
	const uint32_t		lead
	)
{
/* pre-conditions */
	ZmAssert(is_empty());
	ZmAssert(commit_is_empty());
	ZmAssert(incoming_is_empty());
	ZmAssert(!is_defined);

	lead_sequence = lead;
	trailIndex = 0;
	commit_lead = rxw_trail = rxw_trail_init = trail_sequence = lead_sequence + 1;
	is_constrained = is_defined = true;

/* post-conditions */
	ZmAssert(is_empty());
	ZmAssert(commit_is_empty());
	ZmAssert(incoming_is_empty());
	ZmAssert(is_defined);
	ZmAssert(is_constrained);
}

/* update window with latest transmitted parameters.
 *
 * returns count of placeholders added into window, used to start sending naks.
 */

unsigned
RxWindow::update(
	const uint32_t		txw_lead,
	const uint32_t		txw_trail,
	const Time	now,
	const Time	nak_rb_expiry		/* packet expiration time */
	)
{
/* pre-conditions */
	ZmAssert(uint64_t(nak_rb_expiry) > uint64_t(0));

	ZmqPGM_LOG_DEBUG ("pgm_rxw_update (window:%p txw-lead:%" PRIu32 " txw-trail:%" PRIu32
	  " nak-rb-expiry:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, txw_lead, txw_trail, nak_rb_expiry);

	if (ZuUnlikely(!is_defined)) {
		define(txw_lead);
		return 0;
	}

	update_trail(txw_trail);
	return update_lead(txw_lead, now, nak_rb_expiry);
}

/* update trailing edge of receive window
 */

void
RxWindow::update_trail(
	const uint32_t		txw_trail
	)
{
/* pre-conditions */

/* advertised trail is less than the current value */
	if (ZuUnlikely(uint32Lte (txw_trail, rxw_trail)))
		return;

/* protocol sanity check: advertised trail jumps too far ahead */
	if (ZuUnlikely(txw_trail - rxw_trail > ((UINT32_MAX/2)-1)))
		return;

/* retransmissions requests are constrained on startup until the advertised trail advances
 * beyond the first data sequence number.
 */
	if (ZuUnlikely(is_constrained))
	{
		if (uint32Gt (txw_trail, rxw_trail_init))
			is_constrained = false;
		else
			return;
	}

	rxw_trail = txw_trail;

/* new value doesn't affect window */
	if (ZuUnlikely(uint32Lte (rxw_trail, trail_sequence)))
		return;

/* jump remaining sequence numbers if window is empty */
	if (is_empty())
	{
		const uint32_t distance = (int32_t)(rxw_trail) - (int32_t)(trail_sequence);
		trailIndex = slotIndex(trail_sequence + distance);
		commit_lead = trail_sequence += distance;
		lead_sequence += distance;

/* add loss to bitmap */
		if (distance > 32)	bitmap = 0;
		else			bitmap <<= distance;

/* update the Exponential Moving Average (EMA) data loss with long jump:
 *  s_t = α × (p₁ + (1 - α) × p₂ + (1 - α)² × p₃ + ⋯)
 * omitting the weight by stopping after k terms,
 *      = α × ((1 - α)^^k + (1 - α)^^{k+1} +(1 - α)^^{k+1} + ⋯)
 *      = α × (1 - α)^^k × (1 + (1 - α) + (1 - α)² + ⋯)
 *      = (1 - α)^^k
 */
		data_loss = fp16mul (data_loss, fp16pow (fp16 (1) - ack_c_p, distance));

		cumulative_losses += distance;
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Data loss due to trailing edge update, fragment count %" PRIu32 "."),
		  fragment_count);
		ZmAssert(is_empty());
		ZmAssert(commit_is_empty());
		ZmAssert(incoming_is_empty());
		return;
	}

/* remove all buffers between commit lead and advertised rxw_trail */
	for (uint32_t sequence = commit_lead;
	     uint32Gt (rxw_trail, sequence) && uint32Gte (lead_sequence, sequence);
	     sequence++)
	{
		struct PacketBuf* skb;
		RxWindowState* state;

		skb = peek_slot(sequence);
		ZmAssert(NULL != skb);
		state = &skb->rxState;

		switch (state->pkt_state) {
		case PktState::HaveData:
		case PktState::HaveParity:
		case PktState::LostData:
			break;

		case PktState::Error:
			ZmAssert(false);

		default:
			lost(sequence);
			break;
		}
	}

/* post-conditions: only after flush */
//	pgm_assert (!pgm_rxw_is_full (this));
}

/* update FEC parameters
 */

void
RxWindow::update_fec(
	const uint8_t		rs_k
	)
{
/* pre-conditions */
	ZmAssert(uint64_t(rs_k) > uint64_t(1));

	ZmqPGM_LOG_DEBUG ("pgm_rxw_update_fec (window:%p rs(k):%u)",
		(void*)this, rs_k);

	if (is_fec_available) {
		if (rs_k == rs.k) return;
		rs.destroy();
	} else
		is_fec_available = 1;
	rs.create(ZmqPGM_RS_DEFAULT_N, rs_k);
	tg_sqn_shift = ZuIntrin::ctz(rs_k);
	tg_size = rs.k;
}

/* add one placeholder to leading edge due to detected lost packet.
 */

void
RxWindow::add_placeholder(
	const Time	now,
	const Time	nak_rb_expiry
	)
{
	struct PacketBuf* skb;
	RxWindowState* state;

/* pre-conditions */
	ZmAssert(!is_full());

/* advance lead */
	lead_sequence++;

/* add loss to bitmap */
	bitmap <<= 1;

/* update the Exponential Moving Average (EMA) data loss with loss:
 *     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
 * x_{t-1} = 1
 *   ∴ s_t = α + (1 - α) × s_{t-1}
 */
	data_loss = ack_c_p + fp16mul ((fp16 (1) - ack_c_p), data_loss);

	skb			= PacketBuf::alloc(max_tpdu);
	state			= &skb->rxState;
	skb->tstamp		= now;
	skb->sequence		= lead_sequence;
	state->timer_expiry	= nak_rb_expiry;

	if (!is_first_of_tg_sqn(skb->sequence))
	{
		struct PacketBuf* first_skb = peek_slot(tg_sequence(skb->sequence));
		if (first_skb) {
			RxWindowState* first_state = &first_skb->rxState;
			first_state->is_contiguous = 0;
		}
	}

/* add skb to window */
	const uint_fast32_t index_	= slotIndex(skb->sequence);
	slots[index_].packet		= skb;

	set_state(skb, PktState::BackOff);

/* post-conditions */
	ZmAssert(uint64_t(length()) > uint64_t(0));
	ZmAssert(uint64_t(length()) <= uint64_t(max_length()));
	ZmAssert(uint64_t(incoming_length()) > uint64_t(0));
}

/* add a range of placeholders to the window.
 */

int
RxWindow::add_placeholder_range(
	const uint32_t		sequence,
	const Time	now,
	const Time	nak_rb_expiry
	)
{
/* pre-conditions */
	ZmAssert(uint32Gt (sequence, lead()));

/* check bounds of commit window */
	const uint32_t new_commit_sqns = ( 1 + sequence ) - trail_sequence;
	if ( !commit_is_empty() &&
	     (new_commit_sqns >= max_length()) )
	{
		update_lead(sequence, now, nak_rb_expiry);
		return RxResult::Bounds;		/* effectively a slow consumer */
	}

	if (is_full()) {
		ZmAssert(commit_is_empty());
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Receive this full on placeholder sequence."));
		remove_first();
	}

/* if packet is non-contiguous to current leading edge add place holders
 * TODO: can be rather inefficient on packet loss looping through dropped sequence numbers
 */
	while (next_lead() != sequence)
	{
		add_placeholder(now, nak_rb_expiry);
		if (is_full()) {
			ZmAssert(commit_is_empty());
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
			  ZmqPGM_TR("Receive this full on placeholder sequence."));
			remove_first();
		}
	}

/* post-conditions */
	ZmAssert(!is_full());

	return RxResult::Appended;
}

/* update leading edge of receive window.
 *
 * returns number of place holders added.
 */

unsigned
RxWindow::update_lead(
	const uint32_t		txw_lead,
	const Time	now,
	const Time	nak_rb_expiry
	)
{
	uint32_t lead;
	unsigned lost = 0;

/* pre-conditions */

/* advertised lead is less than the current value */
	if (ZuUnlikely(uint32Lte (txw_lead, lead_sequence)))
		return 0;

/* committed packets limit constrain the lead until they are released */
	if (!commit_is_empty() &&
	    (txw_lead - trail_sequence) >= max_length())
	{
		lead = trail_sequence + max_length() - 1;
		if (lead == lead_sequence)
			return 0;
	}
	else
		lead = txw_lead;

/* count lost sequences */
	while (lead_sequence != lead)
	{
/* slow consumer or fast producer */
		if (is_full()) {
			ZmAssert(commit_is_empty());
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
			  ZmqPGM_TR("Receive this full on this lead advancement."));
			remove_first();
		}
		add_placeholder(now, nak_rb_expiry);
		lost++;
	}

	return lost;
}

/* checks whether an APDU is unrecoverable due to lost TPDUs.
 */

bool
RxWindow::is_apdu_lost(
	struct PacketBuf* const __restrict__ skb
	)
{
	const RxWindowState* state = &skb->rxState;

/* pre-conditions */
	ZmAssert(NULL != skb);

/* lost is lost */
	if (PktState::LostData == state->pkt_state)
		return true;

/* by definition, a single-TPDU APDU is complete */
	if (!skb->fragmentOpt)
		return false;

	const uint32_t apdu_first_sqn = skb->of_apdu_first_sqn();

/* by definition, first fragment indicates APDU is available */
	if (apdu_first_sqn == skb->sequence)
		return false;

	const struct PacketBuf* const first_skb = peek_slot(apdu_first_sqn);
/* first fragment out-of-bounds */
	if (NULL == first_skb)
		return true;

	const RxWindowState* first_state = &first_skb->rxState;
	if (PktState::LostData == first_state->pkt_state)
		return true;

	return false;
}

/* return the first missing packet sequence in the specified transmission
 * group or NULL if not required.
 */

PacketBuf*
RxWindow::find_missing(
	const uint32_t			tg_sqn		/* tg_sqn | pkt_sqn */
	)
{
	struct PacketBuf* skb;
	RxWindowState* state;

/* pre-conditions */

	for (uint32_t i = tg_sqn, j = 0; j < tg_size; i++, j++)
	{
		skb = peek_slot(i);
		ZmAssert(NULL != skb);
		state = &skb->rxState;
		switch (state->pkt_state) {
		case PktState::BackOff:
		case PktState::WaitNCF:
		case PktState::WaitData:
		case PktState::LostData:
			return skb;

		case PktState::HaveData:
		case PktState::HaveParity:
			break;

		default: ZmAssert(false); break;
		}
	}

	return NULL;
}

/* returns TRUE if skb is a parity packet with packet length not
 * matching the transmission group length without the variable-packet-length
 * flag set.
 */

bool
RxWindow::is_invalid_var_pktlen(
	const struct PacketBuf* const __restrict__ skb
	)
{
	const struct PacketBuf* first_skb;

/* pre-conditions */

	if (!is_fec_available)
		return false;

	if (skb->pgmHeader->options & PacketFlags::VariableLength())
		return false;

	const uint32_t tg_sqn = tg_sequence(skb->sequence);
	if (tg_sqn == skb->sequence)
		return false;

	first_skb = peek_slot(tg_sqn);
	if (NULL == first_skb)
		return true;	/* transmission group unrecoverable */

	if (first_skb->len == skb->len)
		return false;

	return true;
}

bool
PacketBuf::has_payload_op() const
{
/* pre-conditions */
	ZmAssert(NULL != pgmHeader);

	return fragmentOpt || pgmHeader->options & ZmqPGM_OP_ENCODED;
}

/* returns TRUE is skb options are invalid when compared to the transmission group
 */

bool
RxWindow::is_invalid_payload_op(
	const struct PacketBuf* const __restrict__ skb
	)
{
	const struct PacketBuf* first_skb;

/* pre-conditions */
	ZmAssert(NULL != skb);

	if (!is_fec_available)
		return false;

	const uint32_t tg_sqn = tg_sequence(skb->sequence);
	if (tg_sqn == skb->sequence)
		return false;

	first_skb = peek_slot(tg_sqn);
	if (NULL == first_skb)
		return true;	/* transmission group unrecoverable */

	if (first_skb->has_payload_op() == skb->has_payload_op())
		return false;

	return true;
}

/* insert skb into window range, discard if duplicate.  window will have placeholder,
 * parity, or data packet already matching sequence.
 *
 * returns:
 * PGM_RXW_INSERTED - packet filled a waiting placeholder, skb consumed.
 * PGM_RXW_DUPLICATE - re-transmission of previously seen packet.
 * PGM_RXW_MALFORMED - corrupted or invalid packet.
 * PGM_RXW_BOUNDS - packet out of window.
 */

int
RxWindow::insert(
	struct PacketBuf* const __restrict__ new_skb
	)
{
	struct PacketBuf* skb;
	RxWindowState* state;

/* pre-conditions */
	ZmAssert(NULL != new_skb);
	ZmAssert(!incoming_is_empty());

	if (ZuUnlikely(is_invalid_var_pktlen(new_skb) ||
	    is_invalid_payload_op(new_skb)))
		return RxResult::Malformed;

	if (new_skb->pgmHeader->options & PacketFlags::Parity())
	{
		skb = find_missing(new_skb->sequence);
		if (NULL == skb)
			return RxResult::Duplicate;
		state = &skb->rxState;
	}
	else
	{
		skb = peek_slot(new_skb->sequence);
		ZmAssert(NULL != skb);
		state = &skb->rxState;

		if (state->pkt_state == PktState::HaveData)
			return RxResult::Duplicate;
	}

/* APDU fragments are already declared lost */
	if (new_skb->fragmentOpt &&
	    is_apdu_lost(new_skb))
	{
		lost(skb->sequence);
		return RxResult::Bounds;
	}

/* verify placeholder state */
	switch (state->pkt_state) {
	case PktState::BackOff:
	case PktState::WaitNCF:
	case PktState::WaitData:
	case PktState::LostData:
		break;

	case PktState::HaveParity:
		shuffle_parity(skb);
		break;

	default: ZmAssert(false); break;
	}

/* statistics */
	const uint32_t fill_time = (uint32_t)(new_skb->tstamp - skb->tstamp);
	ZmqPGM_HISTOGRAM_TIMES("Rx.RepairTime", fill_time);
	ZmqPGM_HISTOGRAM_COUNTS("Rx.NakTransmits", state->nak_transmit_count);
	ZmqPGM_HISTOGRAM_COUNTS("Rx.NcfRetries", state->ncf_retry_count);
	ZmqPGM_HISTOGRAM_COUNTS("Rx.DataRetries", state->data_retry_count);
	if (!max_fill_time) {
		max_fill_time = min_fill_time = fill_time;
	}
	else
	{
		if (fill_time > max_fill_time)
			max_fill_time = fill_time;
		else if (fill_time < min_fill_time)
			min_fill_time = fill_time;

		if (!max_nak_transmit_count) {
			max_nak_transmit_count = min_nak_transmit_count =
			  state->nak_transmit_count;
		} else {
			if (state->nak_transmit_count > max_nak_transmit_count)
				max_nak_transmit_count = state->nak_transmit_count;
			else if (state->nak_transmit_count < min_nak_transmit_count)
				min_nak_transmit_count = state->nak_transmit_count;
		}
	}

/* add packet to bitmap */
	const uint_fast32_t pos = lead_sequence - new_skb->sequence;
	if (pos < 32) {
		bitmap |= 1 << pos;
	}

/* update the Exponential Moving Average (EMA) data loss with repair data.
 *     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
 * x_{t-1} = 0
 *   ∴ s_t = (1 - α) × s_{t-1}
 */
	const uint_fast32_t s = fp16pow (fp16 (1) - ack_c_p, pos);
	if (s > data_loss)	data_loss = 0;
	else				data_loss -= s;

/* replace place holder skb with incoming skb */
	new_skb->rxState = skb->rxState;
	state = &new_skb->rxState;
	state->pkt_state = PktState::Error;
	unlink(skb);
	skb->release();
	const uint_fast32_t index_ = slotIndex(new_skb->sequence);
	slots[index_].packet = new_skb;
	if (new_skb->pgmHeader->options & PacketFlags::Parity())
		transition(new_skb, PktState::HaveParity);
	else
		transition(new_skb, PktState::HaveData);
	byte_size += new_skb->len;

	return RxResult::Inserted;
}

/* shuffle parity packet at skb->sequence to any other needed spot.
 */

void
RxWindow::shuffle_parity(
	struct PacketBuf* const __restrict__ skb
	)
{
	struct PacketBuf* __restrict__ missing;

/* pre-conditions */
	ZmAssert(NULL != skb);

	missing = find_missing(skb->sequence);
	if (NULL == missing)
		return;

/* replace place holder skb with parity skb */
	unlink(missing);
	std::swap(skb->rxState, missing->rxState);
	const uint32_t parity_index = slotIndex(skb->sequence);
	slots[parity_index].packet = skb;
	const uint32_t missing_index = slotIndex(missing->sequence);
	slots[missing_index].packet = missing;
}

/* skb advances the window lead.
 *
 * returns:
 * PGM_RXW_APPENDED - packet advanced window lead, skb consumed.
 * PGM_RXW_MALFORMED - corrupted or invalid packet.
 * PGM_RXW_BOUNDS - packet out of window.
 */

int
RxWindow::append(
	struct PacketBuf* const __restrict__ skb,
	const Time		     now
	)
{
/* pre-conditions */
	ZmAssert(NULL != skb);
	if (skb->pgmHeader->options & PacketFlags::Parity()) {
		ZmAssert(tg_sequence(skb->sequence) == tg_sequence(lead()));
	} else {
		ZmAssert(skb->sequence == next_lead());
	}

	if (ZuUnlikely(is_invalid_var_pktlen(skb) ||
	    is_invalid_payload_op(skb)))
		return RxResult::Malformed;

	if (is_full()) {
		if (commit_is_empty()) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
			  ZmqPGM_TR("Receive this full on new data."));
			remove_first();
		} else {
			return RxResult::Bounds;		/* constrained by commit window */
		}
	}

/* advance leading edge */
	lead_sequence++;

/* add packet to bitmap */
	bitmap = (bitmap << 1) | 1;

/* update the Exponential Moving Average (EMA) data loss with data:
 *     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
 * x_{t-1} = 0
 *   ∴ s_t = (1 - α) × s_{t-1}
 */
	data_loss = fp16mul (data_loss, fp16 (1) - ack_c_p);

/* APDU fragments are already declared lost */
	if (ZuUnlikely(skb->fragmentOpt &&
	    is_apdu_lost(skb)))
	{
		struct PacketBuf* lost_skb	= PacketBuf::alloc(max_tpdu);
		lost_skb->tstamp		= now;
		lost_skb->sequence		= skb->sequence;

/* add lost-placeholder skb to window */
		const uint_fast32_t index_	= slotIndex(lost_skb->sequence);
		slots[index_].packet		= lost_skb;

		transition(lost_skb, PktState::LostData);
		return RxResult::Bounds;
	}

/* add skb to window */
	if (skb->pgmHeader->options & PacketFlags::Parity())
	{
		const uint_fast32_t index_	= slotIndex(skb->sequence);
		slots[index_].packet		= skb;
		transition(skb, PktState::HaveParity);
	}
	else
	{
		const uint_fast32_t index_	= slotIndex(skb->sequence);
		slots[index_].packet		= skb;
		transition(skb, PktState::HaveData);
	}

/* statistics */
	byte_size += skb->len;

	return RxResult::Appended;
}

/* remove references to all commit packets not in the same transmission group
 * as the commit-lead
 */

void
RxWindow::remove_commit()
{
/* pre-conditions */

	const uint32_t tg_sqn_of_commit_lead = tg_sequence(commit_lead);

	while (!commit_is_empty() &&
	       tg_sqn_of_commit_lead != tg_sequence(trail_sequence))
	{
		remove_first();
	}
}

/* flush packets but instead of calling on_data append the contiguous data packets
 * to the provided scatter/gather vector.
 *
 * when transmission groups are enabled, packets remain in the windows tagged committed
 * until the transmission group has been completely committed.  this allows the packet
 * data to be used in parity calculations to recover the missing packets.
 *
 * returns -1 on nothing read, returns length of bytes read, 0 is a valid read length.
 *
 * PGM skbuffs will have an increased reference count and must be unreferenced by the
 * calling application.
 */

ssize_t
RxWindow::readv(
	struct MsgVec** __restrict__ pmsg,
	  /* message array, updated as messages appended */
	const unsigned		     pmsglen		/* number of items in pmsg */
	)
{
	const struct MsgVec* msg_end;
	struct PacketBuf* skb;
	RxWindowState* state;
	ssize_t bytes_read;

/* pre-conditions */
	ZmAssert(NULL != pmsg);
	ZmAssert(uint64_t(pmsglen) > uint64_t(0));

	ZmqPGM_LOG_DEBUG ("readv (window:%p pmsg:%p pmsglen:%u)",
		(void*)this, (void*)pmsg, pmsglen);

	msg_end = *pmsg + pmsglen - 1;

	if (incoming_is_empty())
		return -1;

	skb = peek_slot(commit_lead);
	ZmAssert(NULL != skb);

	state = &skb->rxState;
	switch (state->pkt_state) {
	case PktState::HaveData:
		bytes_read = incoming_read(pmsg, (unsigned)(msg_end - *pmsg + 1));
		break;

	case PktState::LostData:
/* do not purge in situ sequence */
		if (commit_is_empty()) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
			  ZmqPGM_TR("Removing lost trail from this"));
			remove_first();
		} else {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
			  ZmqPGM_TR("Locking trail at commit this"));
		}
		/* fallthrough */

	case PktState::BackOff:
	case PktState::WaitNCF:
	case PktState::WaitData:
	case PktState::HaveParity:
		bytes_read = -1;
		break;

	case PktState::CommitData:
	case PktState::Error:
	default:
		ZmAssert(false);
		break;
	}

	return bytes_read;
}

/* remove lost sequences from the trailing edge of the window.  lost sequence
 * at lead of commit window invalidates all parity-data packets as any
 * transmission group is now unrecoverable.
 *
 * returns number of sequences purged.
 */

unsigned
RxWindow::remove_first()
{
	struct PacketBuf* skb;

/* pre-conditions */
	ZmAssert(!is_empty());

	skb = peek_slot(trail_sequence);
	ZmAssert(NULL != skb);
	unlink(skb);
	byte_size -= skb->len;
/* remove reference to skb */
	if (ZuUnlikely(memGcFriendly)) {
		const uint_fast32_t index_ = slotIndex(skb->sequence);
		slots[index_].packet = NULL;
	}
	skb->release();
	trailIndex = slotIndex(trail_sequence + 1);
	if (trail_sequence++ == commit_lead) {
/* data-loss */
		commit_lead++;
		cumulative_losses++;
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,ZmqPGM_TR(
		  "Data loss due to pulled trailing edge, fragment count %" PRIu32 "."),
		  fragment_count);
		return 1;
	}
	return 0;
}

unsigned
RxWindow::remove_trail()
{
	ZmqPGM_LOG_DEBUG ("remove_trail (window:%p)", (const void*)this);
	return remove_first();
}

/* read contiguous APDU-grouped sequences from the incoming window.
 *
 * side effects:
 *
 * 1) increments statics for window messages and bytes read.
 *
 * returns count of bytes read.
 */

ssize_t
RxWindow::incoming_read(
	struct MsgVec** __restrict__ pmsg,
	  /* message array, updated as messages appended */
	unsigned		     pmsglen		/* number of items in pmsg */
	)
{
	const struct MsgVec* msg_end;
	struct PacketBuf* skb;
	ssize_t bytes_read = 0;
	size_t  data_read  = 0;

/* pre-conditions */
	ZmAssert(NULL != pmsg);
	ZmAssert(uint64_t(pmsglen) > uint64_t(0));
	ZmAssert(!incoming_is_empty());

	ZmqPGM_LOG_DEBUG ("_pgm_rxw_incoming_read (window:%p pmsg:%p pmsglen:%u)",
		 (void*)this, (void*)pmsg, pmsglen);

	msg_end = *pmsg + pmsglen - 1;
	do {
		skb = peek_slot(commit_lead);
		ZmAssert(NULL != skb);
		if (is_apdu_complete(
					      skb->fragmentOpt ? skb->of_apdu_first_sqn() :
						skb->sequence))
		{
			bytes_read += incoming_read_apdu(pmsg);
			data_read  ++;
		}
		else
		{
			break;
		}
	} while (*pmsg <= msg_end && !incoming_is_empty());

	bytes_delivered += bytes_read;
	msgs_delivered  += data_read;
	return data_read > 0 ? bytes_read : -1;
}

/* returns TRUE if transmission group is lost.
 *
 * checking is lightly limited to bounds.
 */

bool
RxWindow::is_tg_sqn_lost(
	const uint32_t		tg_sqn		/* transmission group sequence */
	)
{
/* pre-conditions */
	ZmAssert(uint64_t(pkt_sqn(tg_sqn)) == uint64_t(0));

	if (is_empty())
		return true;

	if (uint32Lt (tg_sqn, trail_sequence))
		return true;

	return false;
}

/* reconstruct missing sequences in a transmission group using embedded parity data.
 */

void
RxWindow::reconstruct(
	const uint32_t		tg_sqn		/* transmission group sequence */
	)
{
	struct PacketBuf	*skb;
	RxWindowState		*state;
	struct PacketBuf   **tg_skbs;
	GF8	       **tg_data, **tg_opts;
	uint8_t			*offsets;
	uint8_t			 rs_h = 0;

/* pre-conditions */
	ZmAssert(1 == is_fec_available);
	ZmAssert(uint64_t(pkt_sqn(tg_sqn)) == uint64_t(0));

/* use stack memory */
	auto tg_skbsStorage = ZmScratch(struct PacketBuf*, rs.n);
	tg_skbs = tg_skbsStorage.data();
	auto tg_dataStorage = ZmScratch(GF8*, rs.n);
	tg_data = tg_dataStorage.data();
	auto tg_optsStorage = ZmScratch(GF8*, rs.n);
	tg_opts = tg_optsStorage.data();
	auto offsetsStorage = ZmScratch(uint8_t, rs.k);
	offsets = offsetsStorage.data();

	skb = peek_slot(tg_sqn);
	ZmAssert(NULL != skb);

	const bool is_var_pktlen = skb->pgmHeader->options & PacketFlags::VariableLength();
	const bool is_op_encoded = skb->pgmHeader->options & PacketFlags::Present();
	const uint16_t parity_length = skb->pgmHeader->tsduLength;

	for (uint32_t i = tg_sqn, j = 0; i != (tg_sqn + rs.k); i++, j++)
	{
		skb = peek_slot(i);
		ZmAssert(NULL != skb);
		state = &skb->rxState;
		switch (state->pkt_state) {
		case PktState::HaveData:
			tg_skbs[ j ] = skb;
			tg_data[ j ] = static_cast<GF8*>(skb->data);
			tg_opts[ j ] = (GF8*)skb->fragmentOpt;
			offsets[ j ] = j;
			break;

		case PktState::HaveParity:
			tg_skbs[ rs.k + rs_h ] = skb;
			tg_data[ rs.k + rs_h ] = static_cast<GF8*>(skb->data);
			tg_opts[ rs.k + rs_h ] = (GF8*)skb->fragmentOpt;
			offsets[ j ] = rs.k + rs_h;
			++rs_h;
			/* fallthrough */

/* fall through and max_length() new skb for reconstructed data */
		case PktState::BackOff:
		case PktState::WaitNCF:
		case PktState::WaitData:
		case PktState::LostData:
			skb = PacketBuf::alloc(max_tpdu);
			skb->reserve(sizeof(struct Header) + sizeof(struct Data));
			skb->pgmHeader = static_cast<struct Header*>(skb->head);
			skb->dataHeader = reinterpret_cast<struct Data*>(skb->pgmHeader + 1);
			if (is_op_encoded) {
				const uint16_t opt_total_length = sizeof(struct OptLength) +
								 sizeof(struct OptHeader) +
								 sizeof(struct OptFragment);
				skb->reserve(opt_total_length);
				skb->fragmentOpt =
					reinterpret_cast<struct OptFragment*>(skb->dataHeader +
					  1);
				skb->put(parity_length);
				memset (static_cast<void*>(skb->fragmentOpt), 0,
				  opt_total_length + parity_length);
			} else {
				skb->put(parity_length);
				memset (skb->data, 0, parity_length);
			}
			tg_skbs[ j ] = skb;
			tg_data[ j ] = static_cast<GF8*>(skb->data);
			tg_opts[ j ] = reinterpret_cast<GF8*>(skb->fragmentOpt);
			break;

		default: ZmAssert(false); break;
		}

		if (!skb->zero_padded) {
			memset (skb->tail, 0, parity_length - skb->len);
			skb->zero_padded = 1;
		}

	}

/* reconstruct payload */
	rs.decode_parity_appended(
				       tg_data,
				       offsets,
				       parity_length);

/* reconstruct opt_fragment option */
	if (is_op_encoded)
		rs.decode_parity_appended(
					       tg_opts,
					       offsets,
					       sizeof(struct OptFragment));

/* swap parity skbs with reconstructed skbs */
	for (uint_fast8_t i = 0; i < rs.k; i++)
	{
		struct PacketBuf* repair_skb;

		if (offsets[i] < rs.k)
			continue;

		repair_skb = tg_skbs[i];

		if (is_var_pktlen)
		{
			const uint16_t pktlen = *(uint16_t*)( (char*)repair_skb->tail - sizeof(
			  uint16_t));
			if (pktlen > parity_length) {
				ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
				  ZmqPGM_TR("Invalid encoded variable packet length in "
				  "reconstructed packet, dropping entire transmission group."));
				repair_skb->release();
				for (uint_fast8_t j = i; j < rs.k; j++)
				{
					if (offsets[j] < rs.k)
						continue;
					lost(tg_skbs[offsets[j]]->sequence);
				}
				break;
			}
			const uint16_t padding = parity_length - pktlen;
			repair_skb->len -= padding;
			repair_skb->tail = (char*)repair_skb->tail - padding;
		}

		[[maybe_unused]] const auto result = insert(repair_skb);
		ZmAssert(result == RxResult::Inserted);
	}
}

/* check every TPDU in an APDU and verify that the data has arrived
 * and is available to commit to the application.
 *
 * if APDU sits in a transmission group that can be reconstructed use parity
 * data then the entire group will be decoded and any missing data packets
 * replaced by the recovery calculation.
 *
 * packets with single fragment fragment headers must be normalised as regular
 * packets before calling.
 *
 * APDUs exceeding PGM_MAX_FRAGMENTS or PGM_MAX_APDU length will be discarded.
 *
 * returns FALSE if APDU is incomplete or longer than max_len sequences.
 */

bool
RxWindow::is_apdu_complete(
	const uint32_t		first_sequence
	)
{
	struct PacketBuf	*skb;
	unsigned		 contiguous_tpdus = 0;
	size_t			 contiguous_size = 0;
	bool			 check_parity = false;

/* pre-conditions */

	ZmqPGM_LOG_DEBUG ("_pgm_rxw_is_apdu_complete (window:%p first-sequence:%" PRIu32 ")",
		(const void*)this, first_sequence);

	skb = peek_slot(first_sequence);
	if (ZuUnlikely(NULL == skb)) {
		return false;
	}

	const size_t apdu_size = skb->fragmentOpt ? skb->of_apdu_len() : skb->len;
	const uint32_t  tg_sqn = tg_sequence(first_sequence);

	ZmAssert(uint64_t(apdu_size) >= uint64_t(skb->len));

/* protocol sanity check: maximum length */
	if (ZuUnlikely(apdu_size > ZmqPGM_MAX_APDU)) {
		lost(first_sequence);
		return false;
	}

	for (uint32_t sequence = first_sequence;
	     skb;
	     skb = peek_slot(++sequence))
	{
		RxWindowState* state = &skb->rxState;

		if (!check_parity &&
		    PktState::HaveData != state->pkt_state)
		{
			if (is_fec_available &&
			    !is_tg_sqn_lost(tg_sqn) )
			{
				check_parity = true;
/* pre-seed committed sequence count */
				if (uint32Lte (tg_sqn, commit_lead))
					contiguous_tpdus += commit_lead - tg_sqn;
			}
			else
			{
				return false;
			}
		}

		if (check_parity)
		{
			if (PktState::HaveData == state->pkt_state ||
			    PktState::HaveParity == state->pkt_state)
				++contiguous_tpdus;

/* have sufficient been received for reconstruction */
			if (contiguous_tpdus >= tg_size) {
				reconstruct(tg_sqn);
				return is_apdu_complete(first_sequence);
			}
		}
		else
		{
/* single packet APDU, already complete */
			if (PktState::HaveData == state->pkt_state &&
			    !skb->fragmentOpt)
				return true;

/* protocol sanity check: matching first sequence reference */
			if (ZuUnlikely(skb->of_apdu_first_sqn() != first_sequence)) {
				lost(first_sequence);
				return false;
			}

/* protocol sanity check: matching apdu length */
			if (ZuUnlikely(skb->of_apdu_len() != apdu_size)) {
				lost(first_sequence);
				return false;
			}

/* protocol sanity check: maximum number of fragments per apdu */
			if (ZuUnlikely(++contiguous_tpdus > ZmqPGM_MAX_FRAGMENTS)) {
				lost(first_sequence);
				return false;
			}

			contiguous_size += skb->len;
			if (apdu_size == contiguous_size)
				return true;
			else if (ZuUnlikely(apdu_size < contiguous_size)) {
				lost(first_sequence);
				return false;
			}
		}
	}

/* pending */
	return false;
}

/* read one APDU consisting of one or more TPDUs.  target array is guaranteed
 * to be big enough to store complete APDU.
 */

ssize_t
RxWindow::incoming_read_apdu(
	struct MsgVec** __restrict__ pmsg
	  /* message array, updated as messages appended */
	)
{
	struct PacketBuf *skb;
	size_t		      contiguous_len = 0;
	unsigned	      count = 0;

/* pre-conditions */
	ZmAssert(NULL != pmsg);

	ZmqPGM_LOG_DEBUG ("_pgm_rxw_incoming_read_apdu (window:%p pmsg:%p)",
		(const void*)this, (const void*)pmsg);

	skb = peek_slot(commit_lead);
	ZmAssert(NULL != skb);

	const size_t apdu_len = skb->fragmentOpt ? skb->of_apdu_len() : skb->len;
	ZmAssert(uint64_t(apdu_len) >= uint64_t(skb->len));

	do {
		transition(skb, PktState::CommitData);
		(*pmsg)->msgv_skb[ count++ ] = skb;
		contiguous_len += skb->len;
		commit_lead++;
		if (apdu_len == contiguous_len)
			break;
		skb = peek_slot(commit_lead);
	} while (apdu_len > contiguous_len);

	(*pmsg)->msgv_len = count;
	(*pmsg)++;

/* post-conditions */
	ZmAssert(!commit_is_empty());

	return contiguous_len;
}

/* returns transmission group sequence (TG_SQN) from sequence (SQN).
 */

uint32_t
RxWindow::tg_sequence(
	const uint32_t		sequence
	)
{
/* pre-conditions */

	const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
	return sequence & tg_sqn_mask;
}

/* returns packet number (PKT_SQN) from sequence (SQN).
 */

uint32_t
RxWindow::pkt_sqn(
	const uint32_t		sequence
	)
{
/* pre-conditions */

	const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
	return sequence & ~tg_sqn_mask;
}

/* returns TRUE when the sequence is the first of a transmission group.
 */

bool
RxWindow::is_first_of_tg_sqn(
	const uint32_t		sequence
	)
{
/* pre-conditions */

	return pkt_sqn(sequence) == 0;
}

/* returns TRUE when the sequence is the last of a transmission group
 */

bool
RxWindow::is_last_of_tg_sqn(
	const uint32_t		sequence
	)
{
/* pre-conditions */

	return pkt_sqn(sequence) == tg_size - 1;
}

/* set PGM skbuff to new FSM state.
 */

void
RxWindow::transition(
	struct PacketBuf* const __restrict__ skb,
	const int			     new_pkt_state
	)
{
	RxWindowState* state;

/* pre-conditions */
	ZmAssert(NULL != skb);

	state = &skb->rxState;

/* remove current state */
	if (PktState::Error != state->pkt_state)
		unlink(skb);

	switch (new_pkt_state) {
	case PktState::BackOff:
		nak_backoff_queue.unshiftNode(&skb->repairLink);
		break;

	case PktState::WaitNCF:
		wait_ncf_queue.unshiftNode(&skb->repairLink);
		break;

	case PktState::WaitData:
		wait_data_queue.unshiftNode(&skb->repairLink);
		break;

	case PktState::HaveData:
		fragment_count++;
		ZmAssert(uint64_t(fragment_count) <= uint64_t(length()));
		break;

	case PktState::HaveParity:
		parity_count++;
		ZmAssert(uint64_t(parity_count) <= uint64_t(length()));
		break;

	case PktState::CommitData:
		committed_count++;
		ZmAssert(uint64_t(committed_count) <= uint64_t(length()));
		break;

	case PktState::LostData:
		lost_count++;
		cumulative_losses++;
		has_event = 1;
		ZmAssert(uint64_t(lost_count) <= uint64_t(length()));
		break;

	case PktState::Error:
		break;

	default: ZmAssert(false); break;
	}

	state->pkt_state = new_pkt_state;
}

void
RxWindow::set_state(
	struct PacketBuf* const __restrict__ skb,
	const int			     new_pkt_state
	)
{
	ZmqPGM_LOG_DEBUG ("state (window:%p skb:%p new_pkt_state:%s)",
		(const void*)this, (const void*)skb, PktState::name(new_pkt_state).data());
	transition(skb, new_pkt_state);
}

/* remove current state from sequence.
 */

void
RxWindow::unlink(
	struct PacketBuf* const __restrict__ skb
	)
{
	RxWindowState* state;
	RepairQueue* queue;

/* pre-conditions */
	ZmAssert(NULL != skb);

	state = &skb->rxState;

	switch (state->pkt_state) {
	case PktState::BackOff:
		ZmAssert(!nak_backoff_queue.empty());
		queue = &nak_backoff_queue;
		goto unlink_queue;

	case PktState::WaitNCF:
		ZmAssert(!wait_ncf_queue.empty());
		queue = &wait_ncf_queue;
		goto unlink_queue;

	case PktState::WaitData:
		ZmAssert(!wait_data_queue.empty());
		queue = &wait_data_queue;
unlink_queue:
		queue->delNode(&skb->repairLink);
		break;

	case PktState::HaveData:
		ZmAssert(uint64_t(fragment_count) > uint64_t(0));
		fragment_count--;
		break;

	case PktState::HaveParity:
		ZmAssert(uint64_t(parity_count) > uint64_t(0));
		parity_count--;
		break;

	case PktState::CommitData:
		ZmAssert(uint64_t(committed_count) > uint64_t(0));
		committed_count--;
		break;

	case PktState::LostData:
		ZmAssert(uint64_t(lost_count) > uint64_t(0));
		lost_count--;
		break;

	case PktState::Error:
		break;

	default: ZmAssert(false); break;
	}

	state->pkt_state = PktState::Error;
	ZmAssert(skb->repairLink.next == NULL);
	ZmAssert(skb->repairLink.prev == NULL);
}

/* returns the pointer at the given index of the window.
 */

PacketBuf*
RxWindow::peek(
	const uint32_t		sequence
	)
{
	ZmqPGM_LOG_DEBUG ("peek (window:%p sequence:%" PRIu32 ")", (void*)this, sequence);
	return peek_slot(sequence);
}

/* mark an existing sequence lost due to failed recovery.
 */

void
RxWindow::lost(
	const uint32_t		sequence
	)
{
	struct PacketBuf* skb;
	RxWindowState* state;

/* pre-conditions */
	ZmAssert(!is_empty());

	ZmqPGM_LOG_DEBUG ("lost (window:%p sequence:%" PRIu32 ")",
		 (const void*)this, sequence);

	skb = peek_slot(sequence);
	ZmAssert(NULL != skb);

	state = &skb->rxState;

	if (ZuUnlikely(!(state->pkt_state == PktState::BackOff  ||
			 state->pkt_state == PktState::WaitNCF  ||
			 state->pkt_state == PktState::WaitData ||
			 state->pkt_state == PktState::HaveData ||	/* fragments */
			 state->pkt_state == PktState::HaveParity)))
	{
		ZmqPGM_FATAL (ZmqPGM_TR("Unexpected state %s(%u)"),
		  PktState::name(state->pkt_state).data(), state->pkt_state);
		ZmAssert(false);
	}

	transition(skb, PktState::LostData);
}

/* received a uni/multicast ncf, search for a matching nak & tag or extend window if
 * beyond lead
 *
 * returns:
 * PGM_RXW_BOUNDS - sequence is outside of window, or window is undefined.
 * PGM_RXW_UPDATED - receiver state updated, waiting for data.
 * PGM_RXW_DUPLICATE - data already exists at sequence.
 * PGM_RXW_APPENDED - lead is extended with state set waiting for data.
 */

int
RxWindow::confirm(
	const uint32_t		sequence,
	const Time	now,
	const Time	nak_rdata_expiry,		/* pre-calculated expiry times */
	const Time	nak_rb_expiry
	)
{
/* pre-conditions */

	ZmqPGM_LOG_DEBUG ("confirm (window:%p sequence:%" PRIu32
	  " nak_rdata_expiry:%" ZmqPGM_TIME_FORMAT " nak_rb_expiry:%" ZmqPGM_TIME_FORMAT ")",
		(void*)this, sequence, nak_rdata_expiry, nak_rb_expiry);

/* NCFs do not define the transmit window */
	if (ZuUnlikely(!is_defined))
		return RxResult::Bounds;

/* sequence already committed */
	if (uint32Lt (sequence, commit_lead)) {
		if (uint32Gte (sequence, trail_sequence))
			return RxResult::Duplicate;
		else
			return RxResult::Bounds;
	}

	if (uint32Lte (sequence, lead_sequence))
		return recovery_update(sequence, nak_rdata_expiry);

	if (sequence == lead_sequence)
		return recovery_append(now, nak_rdata_expiry);
	else {
		add_placeholder_range(sequence, now, nak_rb_expiry);
		return recovery_append(now, nak_rdata_expiry);
	}
}

/* update an incoming sequence with state transition to WAIT-DATA.
 *
 * returns:
 * PGM_RXW_UPDATED - receiver state updated, waiting for data.
 * PGM_RXW_DUPLICATE - data already exists at sequence.
 */

int
RxWindow::recovery_update(
	const uint32_t		sequence,
	const Time	nak_rdata_expiry		/* pre-calculated expiry times */
	)
{
	RxWindowState* state;
	struct PacketBuf* skb;

/* pre-conditions */

/* fetch skb from window and bump expiration times */
	skb = peek_slot(sequence);
	ZmAssert(NULL != skb);
	state = &skb->rxState;
	switch (state->pkt_state) {
	case PktState::BackOff:
	case PktState::WaitNCF:
		set_state(skb, PktState::WaitData);
		/* fallthrough */

	case PktState::WaitData:
		state->timer_expiry = nak_rdata_expiry;
		return RxResult::Updated;

	case PktState::HaveData:
	case PktState::HaveParity:
	case PktState::CommitData:
	case PktState::LostData:
		break;

	default: ZmAssert(false); break;
	}

	return RxResult::Duplicate;
}

/* append an skb to the incoming window with WAIT-DATA state.
 *
 * returns:
 * PGM_RXW_APPENDED - lead is extended with state set waiting for data.
 * PGM_RXW_BOUNDS   - constrained by commit window
 */

int
RxWindow::recovery_append(
	const Time	now,
	const Time	nak_rdata_expiry		/* pre-calculated expiry times */
	)
{
	struct PacketBuf* skb;
	RxWindowState* state;

/* pre-conditions */

	if (is_full()) {
		if (commit_is_empty()) {
			ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_RX_WINDOW,
			  ZmqPGM_TR("Receive this full on confirmed sequence."));
			remove_first();
		} else {
			return RxResult::Bounds;		/* constrained by commit window */
		}
	}

/* advance leading edge */
	lead_sequence++;

/* add loss to bitmap */
	bitmap <<= 1;

/* update the Exponential Moving Average (EMA) data loss with loss:
 *     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
 * x_{t-1} = 1
 *   ∴ s_t = α + (1 - α) × s_{t-1}
 */
	data_loss = ack_c_p + fp16mul (fp16 (1) - ack_c_p, data_loss);

	skb			= PacketBuf::alloc(max_tpdu);
	state			= &skb->rxState;
	skb->tstamp		= now;
	skb->sequence		= lead_sequence;
	state->timer_expiry	= nak_rdata_expiry;

	const uint_fast32_t index_	= slotIndex(lead());
	slots[index_].packet		= skb;
	transition(skb, PktState::WaitData);

	return RxResult::Appended;
}

/* dumps window state to stdout
 */

void
RxWindow::dump() const
{
	ZmqPGM_INFO ("this = {"
		"tsi = {gsi = {identifier = %i.%i.%i.%i.%i.%i}, sport = %" PRIu16 "}, "
		"nak_backoff_queue = {head = %p, tail = %p, length = %u}, "
		"wait_ncf_queue = {head = %p, tail = %p, length = %u}, "
		"wait_data_queue = {head = %p, tail = %p, length = %u}, "
		"lost_count = %" PRIu32 ", "
		"fragment_count = %" PRIu32 ", "
		"parity_count = %" PRIu32 ", "
		"committed_count = %" PRIu32 ", "
		"max_tpdu = %" PRIu16 ", "
		"tg_size = %" PRIu32 ", "
		"tg_sqn_shift = %u, "
		"lead = %" PRIu32 ", "
		"trail = %" PRIu32 ", "
		"rxw_trail = %" PRIu32 ", "
		"rxw_trail_init = %" PRIu32 ", "
		"commit_lead = %" PRIu32 ", "
		"is_constrained = %u, "
		"is_defined = %u, "
		"has_event = %u, "
		"is_fec_available = %u, "
		"min_fill_time = %" PRIu32 ", "
		"max_fill_time = %" PRIu32 ", "
		"min_nak_transmit_count = %" PRIu32 ", "
		"max_nak_transmit_count = %" PRIu32 ", "
		"cumulative_losses = %" PRIu32 ", "
		"bytes_delivered = %" PRIu32 ", "
		"msgs_delivered = %" PRIu32 ", "
		"size = %zu, "
		"max_length() = %" PRIu32 ", "
		"pdata = []"
		"}",
		tsi->gsi.identifier[0],
			tsi->gsi.identifier[1],
			tsi->gsi.identifier[2],
			tsi->gsi.identifier[3],
			tsi->gsi.identifier[4],
			tsi->gsi.identifier[5],
			uint16_t(tsi->sport),
		(void*)nak_backoff_queue.headPtr(),
			(void*)nak_backoff_queue.tailPtr(),
			nak_backoff_queue.count_(),
		(void*)wait_ncf_queue.headPtr(),
			(void*)wait_ncf_queue.tailPtr(),
			wait_ncf_queue.count_(),
		(void*)wait_data_queue.headPtr(),
			(void*)wait_data_queue.tailPtr(),
			wait_data_queue.count_(),
		lost_count,
		fragment_count,
		parity_count,
		committed_count,
		max_tpdu,
		tg_size,
		tg_sqn_shift,
		lead_sequence,
		trail_sequence,
		rxw_trail,
		rxw_trail_init,
		commit_lead,
		is_constrained,
		is_defined,
		has_event,
		is_fec_available,
		min_fill_time,
		max_fill_time,
		min_nak_transmit_count,
		max_nak_transmit_count,
		cumulative_losses,
		bytes_delivered,
		msgs_delivered,
		byte_size,
		max_length()
	);
}

ZtEnumImplNS(PktState);
ZtEnumImplNS(RxResult);

} // namespace Zmq::PGMImpl

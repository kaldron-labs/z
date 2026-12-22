/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * A basic transmit window: pointer array implementation.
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
#include <impl/ZmqPGMTxWindow_.hh>

namespace Zmq::PGMImpl {


//#define TXW_DEBUG



/* returns the pointer at the given index of the window.  responsibility
 * is with the caller to verify a single user ownership.
 */

PacketBuf*
TxWindow::peek_slot(
	const uint32_t		sequence
	) const
{
	struct PacketBuf* skb;

/* pre-conditions */

	if (is_empty())
		return NULL;

	if (uint32Gte (sequence, trail_sequence) && uint32Lte (sequence, lead_sequence))
	{
		const uint_fast32_t index_ = slotIndex(sequence);
		skb = slots[index_].packet;
		if (skb && skb->sequence != sequence) return nullptr;
		ZmAssert(NULL != skb);
		ZmAssert(skb->is_valid());
		ZmAssert(skb->tsi.is_null());
	}
	else
		skb = NULL;

	return skb;
}

uint32_t
PacketBuf::unfolded_checksum() const
{
	const TxWindowState*const state = &txState;
	return state->unfolded_checksum;
}

void
PacketBuf::set_unfolded_checksum(
	const uint32_t		csum
	)
{
	TxWindowState* state = &txState;
	state->unfolded_checksum = csum;
}

void
PacketBuf::inc_retransmit_count()
{
	TxWindowState*const state = &txState;
	state->retransmit_count++;
}

/* constructor for transmit window.  zero-length windows are not permitted.
 *
 * returns pointer to window.
 */

TxWindow*
TxWindow::create(
	const TSI*const	tsi,
	const uint16_t		tpdu_size,
	const uint32_t		sqns,		/* transmit window size in sequence numbers */
	const unsigned		secs,		/* size in seconds */
	const ssize_t		max_rte,	/* max bandwidth */
	const bool		use_fec,
	const uint8_t		rs_n,
	const uint8_t		rs_k
	)
{
	TxWindow* window;

/* pre-conditions */
	ZmAssert(NULL != tsi);
	if (sqns) {
		ZmAssert(uint64_t(tpdu_size) == uint64_t(0));
		ZmAssert(uint64_t(sqns) > uint64_t(0));
		ZmAssert(uint64_t(sqns & ZmqPGM_UINT32_SIGN_BIT) == uint64_t(0));
		ZmAssert(uint64_t(secs) == uint64_t(0));
		ZmAssert(uint64_t(max_rte) == uint64_t(0));
	} else {
		ZmAssert(uint64_t(tpdu_size) > uint64_t(0));
		ZmAssert(uint64_t(secs) > uint64_t(0));
		ZmAssert(uint64_t(max_rte) > uint64_t(0));
	}
	if (use_fec) {
		ZmAssert(uint64_t(rs_n) > uint64_t(0));
		ZmAssert(uint64_t(rs_k) > uint64_t(0));
	}

	ZmqPGM_LOG_DEBUG ("create (tsi:%s max-tpdu:%" PRIu16 " sqns:%" PRIu32
	  " secs %u max-rte %zd use-fec:%s rs(n):%u rs(k):%u)",
		tsi->text().terminate(),
		tpdu_size, sqns, secs, max_rte,
		use_fec ? "YES" : "NO",
		rs_n, rs_k);

/* calculate transmit window parameters */
	ZmAssert(sqns || (tpdu_size && secs && max_rte));
	const unsigned alloc_sqns = sqns ? sqns : (unsigned)( (secs * max_rte) / tpdu_size );
	window = new TxWindow{};
	window->slots.length(alloc_sqns, true);
	window->tsi = tsi;

/* empty state for transmission group boundaries to align.
 *
 * trail = 0, lead = -1
 */
	window->lead_sequence = -1;
	window->trail_sequence = window->lead_sequence + 1;

/* reed-solomon forward error correction */
	if (use_fec) {
		window->parity_buffer = PacketBuf::alloc(tpdu_size);
		window->tg_sqn_shift = ZuIntrin::ctz(rs_k);
		window->rs.create(rs_n, rs_k);
		window->is_fec_enabled = 1;
	}

/* post-conditions */
	ZmAssert(uint64_t(window->max_length()) == uint64_t(alloc_sqns));
	ZmAssert(uint64_t(window->length()) == uint64_t(0));
	ZmAssert(uint64_t(window->size()) == uint64_t(0));
	ZmAssert(window->is_empty());
	ZmAssert(!window->is_full());
	ZmAssert(window->retransmit_queue.empty());

	return window;
}

/* destructor for transmit window.  must not be called more than once for same window.
 */

void
TxWindow::shutdown()
{
	delete this;
}

TxWindow::~TxWindow()
{
/* pre-conditions */
	ZmAssert(uint64_t(max_length()) > uint64_t(0));

	ZmqPGM_LOG_DEBUG ("shutdown (window:%p)", (const void*)this);

/* contents of window */
	while (!is_empty()) {
		remove_tail();
	}

/* window must now be empty */
	ZmAssert(uint64_t(length()) == uint64_t(0));
	ZmAssert(uint64_t(size()) == uint64_t(0));
	ZmAssert(is_empty());
	ZmAssert(!is_full());

/* retransmit queue must be empty */
	ZmAssert(retransmit_queue.empty());

/* free reed-solomon state */
	if (is_fec_enabled) {
		parity_buffer->release();
		rs.destroy();
	}

}

/* add skb to transmit window, taking ownership.  window does not grow.
 * PGM skbuff data/tail pointers must point to the PGM payload, and hence skb->len
 * is allowed to be zero.
 *
 * side effects:
 *
 * 1) sequence number is set in skb.
 * 2) window is updated with new skb.
 *
 * no return value.  fatal error raised on invalid parameters.  if window is full then
 * an entry is dropped to fulfil the request.
 *
 * it is an error to try to free the skb after adding to the window.
 */

void
TxWindow::add(
	struct PacketBuf* const __restrict__ skb		/* cannot be NULL */
	)
{
/* pre-conditions */
	ZmAssert(NULL != skb);
	ZmAssert(uint64_t(max_length()) > uint64_t(0));
	ZmAssert(skb->is_valid());
	ZmAssert(skb->repairLink.next == NULL);
	ZmAssert(skb->repairLink.prev == NULL);
	ZmAssert(skb->tsi.is_null());
	ZmAssert((char*)skb->data > (char*)skb->head);
	ZmAssert((sizeof(struct Header) + sizeof(struct Data)) <= (size_t)((char*)skb->data -
	  (char*)skb->head));

	ZmqPGM_LOG_DEBUG ("add (window:%p skb:%p)", (const void*)this, (const void*)skb);

	if (is_full())
	{
/* transmit window advancement scheme dependent action here */
		remove_tail();
	}

/* generate new sequence number */
	++lead_sequence;
	skb->sequence = lead_sequence;

/* add skb to window */
	const uint_fast32_t index_ = slotIndex(skb->sequence);
	slots[index_].packet = skb;

/* statistics */
	byte_size += skb->len;

/* post-conditions */
	ZmAssert(uint64_t(length()) > uint64_t(0));
	ZmAssert(uint64_t(length()) <= uint64_t(max_length()));
}

/* peek an entry from the window for retransmission.
 *
 * returns pointer to skbuff on success, returns NULL on invalid parameters.
 */

PacketBuf*
TxWindow::peek(
	const uint32_t		sequence
	) const
{
	ZmqPGM_LOG_DEBUG ("peek (window:%p sequence:%" PRIu32 ")",
		(const void*)this, sequence);
	return peek_slot(sequence);
}

/* remove an entry from the trailing edge of the transmit window.
 */

void
TxWindow::remove_tail()
{
	struct PacketBuf	*skb;
	TxWindowState		*state;

	ZmqPGM_LOG_DEBUG ("pgm_txw_remove_tail (window:%p)", (const void*)this);

/* pre-conditions */
	ZmAssert(!is_empty());

	skb = peek_slot(trail());
	ZmAssert(NULL != skb);
	ZmAssert(skb->is_valid());
	ZmAssert(skb->tsi.is_null());

	state = &skb->txState;
	if (state->waiting_retransmit) {
		retransmit_queue.delNode(&skb->repairLink);
		state->waiting_retransmit = 0;
	}

/* statistics */
	byte_size -= skb->len;
	if (state->retransmit_count > 0) {
		ZmqPGM_HISTOGRAM_COUNTS("Tx.RetransmitCount", state->retransmit_count);
	}
	if (state->nak_elimination_count > 0) {
		ZmqPGM_HISTOGRAM_COUNTS("Tx.NakEliminationCount", state->nak_elimination_count);
	}

/* remove reference to skb */
	if (ZuUnlikely(memGcFriendly)) {
		const uint_fast32_t index_ = slotIndex(skb->sequence);
		slots[index_].packet = NULL;
	}
	skb->release();

/* advance trailing pointer */
	trailIndex = slotIndex(trail_sequence + 1);
	++trail_sequence;

/* post-conditions */
	ZmAssert(!is_full());
}

/* Try to add a sequence number to the retransmit queue, ignore if
 * already there or no longer in the transmit window.
 *
 * For parity NAKs, we deal on the transmission group sequence number
 * rather than the packet sequence number.  To simplify managment we
 * use the leading window packet to store the details of the entire
 * transmisison group.  Parity NAKs are ignored if the packet count is
 * less than or equal to the count already queued for retransmission.
 *
 * returns FALSE if request was eliminated, returns TRUE if request was
 * added to queue.
 */

bool
TxWindow::retransmit_push(
	const uint32_t		sequence,
	const bool		is_parity,
	  /* parity NAK ⇒ sequence_number = transmission group | packet count */
	const uint8_t		tg_sqn_shift
	)
{
/* pre-conditions */
	ZmAssert(uint64_t(tg_sqn_shift) < uint64_t(8 * sizeof(uint32_t)));

	ZmqPGM_LOG_DEBUG ("retransmit_push (window:%p sequence:%" PRIu32
	  " is_parity:%s tg_sqn_shift:%u)",
		(const void*)this, sequence, is_parity ? "TRUE" : "FALSE", tg_sqn_shift);

/* early elimination */
	if (is_empty())
		return false;

	if (is_parity)
	{
		return retransmit_push_parity(sequence, tg_sqn_shift);
	}
	else
	{
		return retransmit_push_selective(sequence);
	}
}

bool
TxWindow::retransmit_push_parity(
	const uint32_t		sequence,
	const uint8_t		tg_sqn_shift
	)
{
	struct PacketBuf	*skb;
	TxWindowState		*state;

/* pre-conditions */
	ZmAssert(uint64_t(tg_sqn_shift) < uint64_t(8 * sizeof(uint32_t)));

	const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
	const uint32_t nak_tg_sqn  = sequence &  tg_sqn_mask;	/* left unshifted */
	const uint32_t nak_pkt_cnt = sequence & ~tg_sqn_mask;
	skb = peek_slot(nak_tg_sqn);

	if (NULL == skb) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_TX_WINDOW,ZmqPGM_TR(
		  "Transmission group lead #%" PRIu32 " not in this."), nak_tg_sqn);
		return false;
	}

	ZmAssert(skb->is_valid());
	ZmAssert(skb->tsi.is_null());
	state = &skb->txState;

/* check if request can be eliminated */
	if (state->waiting_retransmit)
	{
		ZmAssert(NULL != skb->repairLink.next);
		ZmAssert(NULL != skb->repairLink.prev);
		if (state->pkt_cnt_requested < nak_pkt_cnt) {
/* more parity packets requested than currently scheduled, simply bump up the count */
			state->pkt_cnt_requested = nak_pkt_cnt;
		}
		state->nak_elimination_count++;
		return false;
	}
	else
	{
		ZmAssert(skb->repairLink.next == NULL);
		ZmAssert(skb->repairLink.prev == NULL);
	}

/* new request */
	state->pkt_cnt_requested++;
	retransmit_queue.unshiftNode(&skb->repairLink);
	ZmAssert(!retransmit_queue.empty());
	state->waiting_retransmit = 1;
	return true;
}

bool
TxWindow::retransmit_push_selective(
	const uint32_t		sequence
	)
{
	struct PacketBuf	*skb;
	TxWindowState		*state;

/* pre-conditions */

	skb = peek_slot(sequence);
	if (NULL == skb) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_TX_WINDOW,ZmqPGM_TR("Requested packet #%" PRIu32
		  " not in this."), sequence);
		return false;
	}

	ZmAssert(skb->is_valid());
	ZmAssert(skb->tsi.is_null());
	state = &skb->txState;

/* check if request can be eliminated */
	if (state->waiting_retransmit) {
		ZmAssert(!retransmit_queue.empty());
		state->nak_elimination_count++;
		return false;
	}

	ZmAssert(skb->repairLink.next == NULL);
	ZmAssert(skb->repairLink.prev == NULL);

/* new request */
	retransmit_queue.unshiftNode(&skb->repairLink);
	ZmAssert(!retransmit_queue.empty());
	state->waiting_retransmit = 1;
	return true;
}

/* try to peek a request from the retransmit queue
 *
 * return pointer of first skb in queue, or return NULL if the queue is empty.
 */

PacketBuf*
TxWindow::retransmit_try_peek(PacketBuf *&request)
{
	struct PacketBuf	 *skb;
	TxWindowState		 *state;
	bool			  is_var_pktlen = false;
	bool			  is_op_encoded = false;
	uint16_t		  parity_length = 0;
	const GF8		**src;
	void			 *data;

/* pre-conditions */

	request = skb = PacketBuf::fromRepair(retransmit_queue.tailPtr());
	if (!skb) return nullptr;

	ZmAssert(skb->is_valid());
	state = &skb->txState;

	if (!state->waiting_retransmit) {
		ZmAssert(skb->repairLink.next == NULL);
		ZmAssert(skb->repairLink.prev == NULL);
	}
/* packet payload still in transit */
	if (ZuUnlikely(1 != skb->refCount())) {
		ZmqPGM_TRACE (ZmqPGM_LOG_ROLE_TX_WINDOW,ZmqPGM_TR("Retransmit sqn #%" PRIu32
		  " is still in transit in transmit thread."), skb->sequence);
		return NULL;
	}
	if (!state->pkt_cnt_requested) {
		return skb;
	}

/* generate parity packet to satisfy request */
	auto srcStorage = ZmScratch(const GF8*, rs.k);
	src = srcStorage.data();
	const uint8_t rs_h = state->pkt_cnt_sent % (rs.n - rs.k);
	const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
	const uint32_t tg_sqn = skb->sequence & tg_sqn_mask;
	for (uint_fast8_t i = 0; i < rs.k; i++)
	{
		const struct PacketBuf* odata_skb = peek(tg_sqn + i);
		const uint16_t odata_tsdu_length = odata_skb->pgmHeader->tsduLength;
		if (!parity_length)
		{
			parity_length = odata_tsdu_length;
		}
		else if (odata_tsdu_length != parity_length)
		{
			is_var_pktlen = true;
			if (odata_tsdu_length > parity_length)
				parity_length = odata_tsdu_length;
		}

		src[i] = static_cast<const GF8*>(odata_skb->data);
		if (odata_skb->pgmHeader->options & PacketFlags::Present()) {
			is_op_encoded = true;
		}
	}

/* construct basic PGM header to be completed by send_rdata() */
	skb = parity_buffer;
	skb->data = skb->tail = skb->head = skb + 1;

/* space for PGM header */
	skb->put(sizeof(struct Header));

	skb->pgmHeader		= static_cast<struct Header*>(skb->data);
	skb->dataHeader		= reinterpret_cast<struct Data*>(skb->pgmHeader + 1);
	memcpy (skb->pgmHeader->gsi, &tsi->gsi, sizeof(GSI));
	skb->pgmHeader->options = PacketFlags::Parity();

/* append actual TSDU length if variable length packets, zero pad as necessary.
 */
	if (is_var_pktlen)
	{
		skb->pgmHeader->options |= PacketFlags::VariableLength();

		for (uint_fast8_t i = 0; i < rs.k; i++)
		{
			struct PacketBuf* odata_skb = peek(tg_sqn + i);
			const uint16_t odata_tsdu_length = odata_skb->pgmHeader->tsduLength;

			ZmAssert(odata_tsdu_length == odata_skb->len);
			ZmAssert(parity_length >= odata_tsdu_length);

			if (!odata_skb->zero_padded) {
				memset (odata_skb->tail, 0, parity_length - odata_tsdu_length);
				*(uint16_t*)((char*)odata_skb->data + parity_length) =
				  odata_tsdu_length;
				odata_skb->zero_padded = 1;
			}
		}
		parity_length += 2;
	}

	skb->pgmHeader->tsduLength = parity_length;

/* space for DATA */
	skb->put(sizeof(struct Data) + parity_length);

	skb->dataHeader->data_sqn	= tg_sqn | rs_h;

	data = skb->dataHeader + 1;

/* encode every option separately, currently only one applies: opt_fragment
 */
	if (is_op_encoded)
	{
		struct OptHeader	*opt_header;
		struct OptLength	*opt_len;
		struct OptFragment *opt_fragment, null_opt_fragment{};
		auto opt_srcStorage = ZmScratch(const GF8*, rs.k);
		auto opt_src = opt_srcStorage.data();

		skb->pgmHeader->options |= PacketFlags::Present();

		*(uint8_t*)&null_opt_fragment |= ZmqPGM_OP_ENCODED_NULL;

		for (uint_fast8_t i = 0; i < rs.k; i++)
		{
			const struct PacketBuf* odata_skb = peek(tg_sqn + i);

			if (odata_skb->fragmentOpt)
			{
				ZmAssert(odata_skb->pgmHeader->options & PacketFlags::Present());
/* skip three bytes of header */
				opt_src[i] = (GF8*)((char*)odata_skb->fragmentOpt +
				  sizeof (struct OptHeader));
			}
			else
			{
				opt_src[i] = (GF8*)&null_opt_fragment;
			}
		}

/* add options to window rdata packet */
		const uint16_t opt_total_length = sizeof(struct OptLength) +
						 sizeof(struct OptHeader) +
						 sizeof(struct OptFragment);

/* add space for PGM options */
		skb->put(opt_total_length);

		opt_len = static_cast<struct OptLength*>(data);
		opt_len->opt_type			= Option::Length;
		opt_len->opt_length			= sizeof(struct OptLength);
		opt_len->opt_total_length		= opt_total_length;
		opt_header			 	= (struct OptHeader*)(opt_len + 1);
		opt_header->opt_type			= Option::Fragment | ZmqPGM_OPT_END;
		opt_header->opt_length			= sizeof(struct OptHeader) +
		  sizeof(struct OptFragment);
		opt_header->opt_reserved 		= ZmqPGM_OP_ENCODED;
		opt_fragment				= (struct OptFragment*)(opt_header + 1);

/* The cast below is the correct way to handle the problem.
 * The (void *) cast is to avoid a GCC warning like:
 *
 *   "warning: dereferencing type-punned pointer will break strict-aliasing rules"
 */
		rs.encode(
				opt_src,
				rs.k + rs_h,
				(GF8*)((char*)opt_fragment + sizeof(struct OptHeader)),
				sizeof(struct OptFragment) - sizeof(struct OptHeader));

		data = opt_fragment + 1;
	}

/* encode payload */
	rs.encode(
			src,
			rs.k + rs_h,
			static_cast<GF8*>(data),
			parity_length);

/* calculate partial checksum */
	const uint16_t tsdu_length = skb->pgmHeader->tsduLength;
	state->unfolded_checksum = csumPartial ((char*)skb->tail - tsdu_length, tsdu_length, 0);
	return skb;
}

// The in-flight request may have been evicted while the repair was sent.
void TxWindow::retransmit_complete(PacketBuf *request)
{
	if (PacketBuf::fromRepair(retransmit_queue.tailPtr()) != request) return;
	auto state = &request->txState;
	ZmAssert(state->waiting_retransmit);
	if (state->pkt_cnt_requested)
	{
		state->pkt_cnt_sent++;

/* remove if all requested parity packets have been sent */
		if (state->pkt_cnt_sent == state->pkt_cnt_requested) {
			retransmit_queue.pop();
			state->waiting_retransmit = 0;
		}
	}
	else	/* selective request */
	{
		retransmit_queue.pop();
		state->waiting_retransmit = 0;
	}
}

/* eof */

} // namespace Zmq::PGMImpl

/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * basic receive window.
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

#ifndef ZmqPGMRxWindow__HH
#define ZmqPGMRxWindow__HH

namespace Zmq::PGMImpl { struct RxWindow; }

#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

ZtEnumNS(, RxResult, uint8_t,
	OK, Inserted, Appended, Updated, Missing, Duplicate, Malformed, Bounds, SlowConsumer,
	  Unknown);

struct RxWindow : ZmHeap<RxWindow> {
	friend ZuStringT<"Zmq.PGM.RxWindow"> ZmHeapID(RxWindow*);
	using Slots =
	  ZtArray<WindowSlot, ZtArrayHeapID<"Zmq.PGM.RxSlots", ZtArrayHeapMax<1U << 20>>>;

	const TSI		*tsi;

	RepairQueue		nak_backoff_queue;
	RepairQueue		wait_ncf_queue;
	RepairQueue		wait_data_queue;
/* window context counters */
	uint32_t		lost_count;		/* failed to repair */
	uint32_t		fragment_count;		/* incomplete apdu */
	uint32_t		parity_count;		/* parity for repairs */
	uint32_t		committed_count;	/* but still in window */

	uint16_t		max_tpdu;               /* maximum packet size */
	uint32_t		lead_sequence, trail_sequence;
	uint32_t		rxw_trail, rxw_trail_init;
	uint32_t		commit_lead;
	unsigned		is_constrained:1;
	unsigned		is_defined:1;
	unsigned		has_event:1;		/* edge triggered */
	unsigned		is_fec_available:1;
	ReedSolomon		rs;
	uint32_t		tg_size;
	  /* transmission group size for parity recovery */
	uint8_t			tg_sqn_shift;

	uint32_t		bitmap;			/* receive status of last 32 packets */
	uint32_t		data_loss;		/* p */
	uint32_t		ack_c_p;		/* constant Cᵨ */

/* counters all guint32 */
	uint32_t		min_fill_time;		/* restricted from pgm_time_t */
	uint32_t		max_fill_time;
	uint32_t		min_nak_transmit_count;
	uint32_t		max_nak_transmit_count;
	uint32_t		cumulative_losses;
	uint32_t		bytes_delivered;
	uint32_t		msgs_delivered;

	size_t			byte_size;			/* in bytes */

	Slots			slots;
	unsigned		trailIndex = 0;
	unsigned slotIndex(uint32_t sequence) const {
		return WindowSlot::index(trailIndex, max_length(), trail_sequence, sequence);
	}


	PacketBuf* peek_slot(const uint32_t sequence) const;
	uint32_t commit_length() const;
	bool commit_is_empty() const;
	uint32_t incoming_length() const;
	bool incoming_is_empty() const;
	static RxWindow* create(
		const TSI*const tsi,
		const uint16_t tpdu_size,
		const unsigned sqns,
		const unsigned secs,
		const ssize_t max_rte,
		const uint32_t ack_c_p);
	~RxWindow();
	void destroy();
	int add(
		struct PacketBuf* const __restrict__ skb,
		const Time now,
		const Time nak_rb_expiry);
	void define(const uint32_t lead);
	unsigned update(
		const uint32_t txw_lead,
		const uint32_t txw_trail,
		const Time now,
		const Time nak_rb_expiry);
	void update_trail(const uint32_t txw_trail);
	void update_fec(const uint8_t rs_k);
	void add_placeholder(const Time now, const Time nak_rb_expiry);
	int add_placeholder_range(
		const uint32_t sequence,
		const Time now,
		const Time nak_rb_expiry);
	unsigned update_lead(
		const uint32_t txw_lead,
		const Time now,
		const Time nak_rb_expiry);
	bool is_apdu_lost(struct PacketBuf* const __restrict__ skb);
	PacketBuf* find_missing(const uint32_t tg_sqn);
	bool is_invalid_var_pktlen(const struct PacketBuf* const __restrict__ skb);
	bool is_invalid_payload_op(const struct PacketBuf* const __restrict__ skb);
	int insert(struct PacketBuf* const __restrict__ new_skb);
	void shuffle_parity(struct PacketBuf* const __restrict__ skb);
	int append(struct PacketBuf* const __restrict__ skb, const Time now);
	void remove_commit();
	ssize_t readv(struct MsgVec** __restrict__ pmsg, const unsigned pmsglen);
	unsigned remove_first();
	unsigned remove_trail();
	ssize_t incoming_read(struct MsgVec** __restrict__ pmsg, unsigned pmsglen);
	bool is_tg_sqn_lost(const uint32_t tg_sqn);
	void reconstruct(const uint32_t tg_sqn);
	bool is_apdu_complete(const uint32_t first_sequence);
	ssize_t incoming_read_apdu(struct MsgVec** __restrict__ pmsg);
	uint32_t tg_sequence(const uint32_t sequence);
	uint32_t pkt_sqn(const uint32_t sequence);
	bool is_first_of_tg_sqn(const uint32_t sequence);
	bool is_last_of_tg_sqn(const uint32_t sequence);
	void transition(struct PacketBuf* const __restrict__ skb, const int new_pkt_state);
	void set_state(struct PacketBuf* const __restrict__ skb, const int new_pkt_state);
	void unlink(struct PacketBuf* const __restrict__ skb);
	PacketBuf* peek(const uint32_t sequence);
	void lost(const uint32_t sequence);
	int confirm(
		const uint32_t sequence,
		const Time now,
		const Time nak_rdata_expiry,
		const Time nak_rb_expiry);
	int recovery_update(const uint32_t sequence, const Time nak_rdata_expiry);
	int recovery_append(const Time now, const Time nak_rdata_expiry);
	void dump() const;
	unsigned max_length() const {
		return slots.length();
	}

	uint32_t length() const {
		return ( 1 + lead_sequence ) - trail_sequence;
	}

	size_t size() const {
		return byte_size;
	}

	bool is_empty() const {
		return length() == 0;
	}

	bool is_full() const {
		return length() == max_length();
	}

	uint32_t lead() const {
		return lead_sequence;
	}

	uint32_t next_lead() const {
		return (uint32_t)(lead() + 1);
	}

};
 void rxwAddAck (RxWindow*const __restrict__, struct PacketBuf*const __restrict__, const Time);
 void rxwRemoveAck (RxWindow*const __restrict__, struct PacketBuf*const __restrict__);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMRxWindow__HH */

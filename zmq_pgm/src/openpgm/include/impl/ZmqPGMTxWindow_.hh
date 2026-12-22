/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * basic transmit window.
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

#ifndef ZmqPGMTxWindow__HH
#define ZmqPGMTxWindow__HH

namespace Zmq::PGMImpl { struct TxWindow; }

#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

struct TxWindow : ZmHeap<TxWindow> {
	friend ZuStringT<"Zmq.PGM.TxWindow"> ZmHeapID(TxWindow*);
	using Slots =
	  ZtArray<WindowSlot, ZtArrayHeapID<"Zmq.PGM.TxSlots", ZtArrayHeapMax<1U << 20>>>;

	const TSI		* __restrict__ tsi;

/* option: lockless atomics */
	ZmAtomic<uint32_t>	lead_sequence;
	ZmAtomic<uint32_t>	trail_sequence;

	RepairQueue		retransmit_queue;

	ReedSolomon		rs;
	uint8_t			tg_sqn_shift;
	struct PacketBuf	* __restrict__ parity_buffer;

/* Advance with data */
	Time			adv_ivl_expiry;
	unsigned		increment_window_naks;
	unsigned		adv_secs;		/* TXW_ADV_SECS */
	unsigned		adv_sqns;		/* TXW_ADV_SECS in sequences */

	unsigned		is_fec_enabled:1;
	unsigned		adv_mode:
	  1;		/* 0 = advance by time, 1 = advance by data */

	size_t			byte_size;			/* window content size in bytes */

	Slots			slots;
	unsigned		trailIndex = 0;
	unsigned slotIndex(uint32_t sequence) const {
		return WindowSlot::index(trailIndex, max_length(), trail_sequence, sequence);
	}


	PacketBuf* peek_slot(const uint32_t sequence) const;
	static TxWindow* create(
		const TSI*const tsi,
		const uint16_t tpdu_size,
		const uint32_t sqns,
		const unsigned secs,
		const ssize_t max_rte,
		const bool use_fec,
		const uint8_t rs_n,
		const uint8_t rs_k);
	~TxWindow();
	void shutdown();
	void add(struct PacketBuf* const __restrict__ skb);
	PacketBuf* peek(const uint32_t sequence) const;
	void remove_tail();
	bool retransmit_push(
		const uint32_t sequence,
		const bool is_parity,
		const uint8_t tg_sqn_shift);
	bool retransmit_push_parity(const uint32_t sequence, const uint8_t tg_sqn_shift);
	bool retransmit_push_selective(const uint32_t sequence);
	PacketBuf *retransmit_try_peek(PacketBuf *&request);
	void retransmit_complete(PacketBuf *request);
	size_t max_length() const {
		return slots.length();
	}

	uint32_t length() const {
		return ( 1 + lead_sequence ) - trail_sequence;
	}

	size_t size() const {
		return byte_size;
	}

	bool is_empty() const {
		return (0 == length());
	}

	bool is_full() const {
		return (length() == max_length());
	}

	uint32_t lead() const {
		return lead_sequence;
	}

	uint32_t lead_atomic() const {
		return uint32_t(lead_sequence);
	}

	uint32_t next_lead() const {
		return (uint32_t)(lead() + 1);
	}

	uint32_t trail() const {
		return trail_sequence;
	}

	uint32_t trail_atomic() const {
		return uint32_t(trail_sequence);
	}

};

/* atomics may rely on global variables and so cannot be defined __pure__ */

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMTxWindow__HH */

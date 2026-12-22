/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM socket buffers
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

#ifndef ZmqPGMPacketBuf_HH
#define ZmqPGMPacketBuf_HH

#include <string.h>
#include <new>

#include <zof/ZuSpan.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZiIOBuf.hh>

#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmVHeap.hh>

namespace Zmq::PGMImpl { struct PacketBuf; }

#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMError.hh>
#include <pgm/ZmqPGMMem.hh>
#include <pgm/ZmqPGMTime.hh>
#include <pgm/ZmqPGMPacket.hh>
#include <pgm/ZmqPGMTSI.hh>
#include <pgm/ZmqPGMSocket.hh>

namespace Zmq::PGMImpl {

struct WindowSlot {
	PacketBuf* packet = nullptr;

	static constexpr unsigned index(unsigned first, unsigned count, uint32_t trail,
	  uint32_t seq) {
		return unsigned((uint64_t(first) + uint32_t(seq - trail)) % count);
	}
};

static_assert(WindowSlot::index(4, 7, UINT32_MAX, UINT32_MAX) == 4);
static_assert(WindowSlot::index(4, 7, UINT32_MAX, 0) == 5);
static_assert(WindowSlot::index(4, 7, UINT32_MAX, 2) == 0);

struct RepairLink { PacketBuf* packet = nullptr; };
using RepairQueue = ZmList<RepairLink, ZmListNode<RepairLink, ZmListShadow<>>>;

ZtEnumNS(, PktState, uint8_t, Error, BackOff, WaitNCF, WaitData, HaveData, HaveParity, CommitData,
  LostData);

struct RxWindowState {
	Time		timer_expiry;
	PktState::T	pkt_state;

	uint8_t		nak_transmit_count;	/* 8-bit for size constraints */
	uint8_t		ncf_retry_count;
	uint8_t		data_retry_count;

/* only valid on tg_sqn::pkt_sqn = 0 */
	unsigned	is_contiguous:1;	/* transmission group */
};

struct TxWindowState {
	uint32_t	unfolded_checksum;	/* cached payload checksum */

	unsigned	waiting_retransmit:1;	/* in retransmit queue */
	unsigned	retransmit_count:15;
	unsigned	nak_elimination_count:16;

	uint8_t		pkt_cnt_requested;	/* # parity packets to send */
	uint8_t		pkt_cnt_sent;		/* # parity packets already sent */
};

ZtEnumNS(, PacketStatus, uint8_t, Valid, Bounds, Checksum, AddressFamily, Framing);

struct PacketBuf : ZmObject {
	ZmRef<ZiIOBuf>		backing;
	RepairQueue::Node	repairLink;

	Socket			* __restrict__ sock;
	Time			tstamp;
	TSI			tsi;

	uint32_t		sequence;


	RxWindowState		rxState;
	TxWindowState		txState;

	uint16_t		len;		/* actual data */
	unsigned		zero_padded:1;
	unsigned		__padding2:31;	/* fix bit field */

	struct Header		*pgmHeader;
	struct OptFragment	*fragmentOpt;
	struct OptPgmccData	*pgmccDataOpt;
	struct Data		*dataHeader;

	void			*head,		/* all may-alias */
				       *data,
				       *tail,
				       *end;
	uint32_t		truesize;

	void adopt(ZmRef<ZiIOBuf>&& buf, unsigned packetLimit) {
		backing = ZuMv(buf);
		head = data = backing->data();
		len = uint16_t(backing->length);
		tail = static_cast<char*>(data) + len;
		auto capacity = std::min(packetLimit, len + backing->avail());
		end = static_cast<char*>(head) + capacity;
		truesize = sizeof(PacketBuf) + capacity;
		zero_padded = 0;
	}

	static PacketBuf *alloc(uint16_t size) ;
	static PacketBuf *fromRepair(const RepairQueue::Node* node) {
		return node ? node->packet : nullptr;
	}
	uint32_t of_apdu_first_sqn() const { return fragmentOpt->opt_sqn; }
	uint32_t of_frag_offset() const { return fragmentOpt->opt_frag_off; }
	uint32_t of_apdu_len() const { return fragmentOpt->opt_frag_len; }
	PacketBuf *retain() {
		ref();
		return this;
	}
	void release() {
		if (deref()) delete this;
	}
	static void operator delete(void*);

	void *put(uint16_t length) {
		auto previous = tail;
		tail = static_cast<char*>(tail) + length;
		len += length;
		if (ZuUnlikely(tail > end)) over_panic(length);
		return previous;
	}
	void *pull(uint16_t length) {
		if (ZuUnlikely(length > len)) return nullptr;
		len -= length;
		return data = static_cast<char*>(data) + length;
	}
	uint16_t headroom() const {
		return uint16_t(static_cast<char*>(data) - static_cast<char*>(head));
	}
	uint16_t tailroom() const {
		return uint16_t(static_cast<char*>(end) - static_cast<char*>(tail));
	}
	void reserve(uint16_t length) {
		data = static_cast<char*>(data) + length;
		tail = static_cast<char*>(tail) + length;
		if (ZuUnlikely(tail > end)) over_panic(length);
		if (ZuUnlikely(data < head)) under_panic(length);
	}
	PacketBuf *copy() const ;
	void zero_pad(uint16_t length) {
		if (zero_padded) return;
		auto available = tailroom();
		if (available) memset(tail, 0, std::min(available, length));
		zero_padded = 1;
	}
	bool is_valid() const ;

	ZuBSpan wire() const { return {static_cast<const uint8_t*>(data), len}; }
	PacketStatus::T parse_raw(sockaddr *dst);
	PacketStatus::T parse_udp_encap();
	bool verify_spm() const;
	bool verify_poll() const;
	bool verify_polr() const;
	bool verify_nak() const;
	bool verify_nnak() const;
	bool verify_ncf() const;
	bool verify_spmr() const;
	bool verify_ack() const;

	template <typename Fn>
	bool scanOptions(unsigned offset, Fn&& fn, unsigned* bytes = nullptr) const {
		auto options = wire();
		options.offset(offset);
		if (options.length() < sizeof(OptLength)) return false;
		auto length = reinterpret_cast<const OptLength*>(options.data());
		const unsigned size = length->opt_total_length;
		if (length->opt_type != Option::Length ||
		    length->opt_length != sizeof(OptLength) ||
		    size < sizeof(OptLength) || size > options.length())
			return false;
		options.trunc(size).offset(sizeof(OptLength));
		constexpr unsigned MaxOptions = 16;
		for (unsigned i = 1; options && i < MaxOptions; ++i) {
			if (options.length() < sizeof(OptHeader)) return false;
			auto option = reinterpret_cast<const OptHeader*>(options.data());
			const unsigned optionSize = option->opt_length;
			if (optionSize < sizeof(OptHeader) || optionSize > options.length())
				return false;
			ZuBSpan body{options.data() + sizeof(OptHeader),
			  optionSize - sizeof(OptHeader)};
			if (!fn(option->opt_type & ZmqPGM_OPT_MASK, body)) return false;
			if (option->opt_type & ZmqPGM_OPT_END) {
				if (bytes) *bytes = size;
				return true;
			}
			options.offset(optionSize);
		}
		return false;
	}

	using SeqSpan = ZuSpan<const ZuBigEndian<uint32_t>>;
	bool nakList(unsigned offset, SeqSpan& sequences) const;

	bool parseData();
	bool has_payload_op() const;
	uint32_t unfolded_checksum() const;
	void set_unfolded_checksum(const uint32_t csum);
	void inc_retransmit_count();

	bool is_acker_election() const;

private:
	[[noreturn]] void over_panic(uint16_t) const;
	[[noreturn]] void under_panic(uint16_t) const;
	PacketStatus::T parse();



};

using PacketHeap = ZmVHeap<"Zmq.PGM.Packet", ZmVHeap_DefltMin,
	ZmVHeap_DefltMax, alignof(PacketBuf)>;

inline void PacketBuf::operator delete(void* storage)
{
	PacketHeap::vfree(storage);
}

inline PacketBuf *PacketBuf::alloc(uint16_t size)
{
	auto storage = PacketHeap::valloc(size + sizeof(PacketBuf));
	auto skb = ::new (storage) PacketBuf{};
	skb->repairLink.packet = skb;
	skb->truesize = size + sizeof(PacketBuf);
	skb->ref();
	skb->head = skb->data = skb->tail = skb + 1;
	skb->end = static_cast<char*>(skb->data) + size;
	if (ZuUnlikely(memGcFriendly)) {
		memset(skb->head, 0, size);
		skb->zero_padded = 1;
	}
	return skb;
}

inline PacketBuf *PacketBuf::copy() const
{
	auto buf = alloc(uint16_t(truesize - sizeof(PacketBuf)));
	buf->sock = sock;
	buf->tstamp = tstamp;
	buf->tsi = tsi;
	buf->sequence = sequence;
	buf->rxState = rxState;
	buf->txState = txState;
	buf->len = len;
	buf->zero_padded = 0;
	auto rebase = [this, buf](auto ptr) -> decltype(ptr) {
		if (!ptr) return nullptr;
		auto offset = reinterpret_cast<const char*>(ptr) - static_cast<const char*>(head);
		return reinterpret_cast<decltype(ptr)>(static_cast<char*>(buf->head) + offset);
	};
	buf->end = rebase(end);
	buf->data = rebase(data);
	buf->tail = rebase(tail);
	buf->pgmHeader = rebase(pgmHeader);
	buf->fragmentOpt = rebase(fragmentOpt);
	buf->pgmccDataOpt = rebase(pgmccDataOpt);
	buf->dataHeader = rebase(dataHeader);
	memcpy(buf->head, head, static_cast<char*>(end) - static_cast<char*>(head));
	return buf;
}

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMPacketBuf_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// basic receive window.
//
// Copyright (c) 2006-2010 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef ZmqPGMRxWindow_HH
#define ZmqPGMRxWindow_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZuDerive.hh>

#include <zof/ZmHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>

#include <zof/ZiIOBuf.hh>

#include <zof/ZmqPGMMsgVec.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMReedSolomon.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMTSI.hh>

namespace Zmq::PGMImpl {

ZtEnumNS(, RxResult, uint8_t,
  OK, Inserted, Appended, Updated, Missing, Duplicate, Malformed,
  Bounds, SlowConsumer, Unknown);

struct RxWindow : ZmHeap<RxWindow> {
friend ZuStringT<"Zmq.PGM.RxWindow"> ZmHeapID(RxWindow *);

  ZuDerive(Slots,
    (ZtArray<PacketState, ZtArrayHeapID<"Zmq.PGM.RxSlots", ZtArrayHeapMax<1U << 20>>>));

  const TSI		*tsi;
  Zi::IOBufAllocator	*appAllocator = nullptr;

  // Repair queues and packet counts
  RepairQueue		nak_backoff_queue;
  RepairQueue		wait_ncf_queue;
  RepairQueue		wait_data_queue;
  uint32_t		lost_count;
  uint32_t		fragment_count;
  uint32_t		parity_count;
  uint32_t		committed_count;

  // Receive and commit boundaries
  uint16_t		max_tpdu;
  uint32_t		lead_sequence, trail_sequence;
  uint32_t		rxw_trail, rxw_trail_init;
  uint32_t		commit_lead;
  unsigned		is_constrained:1;
  unsigned		is_defined:1;
  unsigned		has_event:1;
  unsigned		is_fec_available:1;

  // Transmission groups for parity recovery
  ReedSolomon		rs;
  uint32_t		tg_size;
  uint8_t		tg_sqn_shift;

  // Congestion feedback
  uint32_t		bitmap; // receive status of the last 32 packets
  uint32_t		data_loss;
  uint32_t		ack_c_p;

  // Delivery and repair statistics
  uint32_t		min_fill_time;
  uint32_t		max_fill_time;
  uint32_t		min_nak_transmit_count;
  uint32_t		max_nak_transmit_count;
  uint32_t		cumulative_losses;
  uint32_t		bytes_delivered;
  uint32_t		msgs_delivered;

  size_t		byte_size;
  mutable Slots		slots;
  unsigned		trailIndex = 0;

private:
  RxWindow() = default;

public:
  RxWindow(
    const TSI &id, uint16_t tpdu, unsigned sqns, unsigned secs,
    ssize_t rate, uint32_t weight);
  ~RxWindow();

  unsigned max_length() const { return slots.length(); }
  uint32_t length() const { return 1 + lead_sequence - trail_sequence; }
  size_t size() const { return byte_size; }
  bool is_empty() const { return !length(); }
  bool is_full() const { return length() == max_length(); }
  uint32_t lead() const { return lead_sequence; }
  uint32_t next_lead() const { return lead() + 1; }

  unsigned slotIndex(uint32_t sequence) const {
    return windowIndex(trailIndex, max_length(), trail_sequence, sequence);
  }
  PacketState *peek_slot(uint32_t sequence) const;
  PacketState *peek(uint32_t sequence);
  void dump() const;

  // Track the advertised transmit window and gaps in the packet sequence.
  void define(uint32_t lead);
  unsigned update(uint32_t txw_lead, uint32_t txw_trail, Time now, Time nak_rb_expiry);
  unsigned update_lead(uint32_t txw_lead, Time now, Time nak_rb_expiry);
  void update_trail(uint32_t txw_trail);
  void add_placeholder(Time now, Time nak_rb_expiry);
  int add_placeholder_range(uint32_t sequence, Time now, Time nak_rb_expiry);

  // Packet insertion and state transitions
  int add(PacketState *skb, Time now, Time nak_rb_expiry);
  int insert(PacketState *new_skb);
  int append(PacketState *skb, Time now);
  unsigned remove_first();
  unsigned remove_trail();
  void transition(PacketState *skb, int new_pkt_state);
  void set_state(PacketState *skb, int new_pkt_state);
  void unlink(PacketState *skb);

  // Reassembly, delivery and commit
  uint32_t incoming_length() const;
  bool incoming_is_empty() const;
  uint32_t commit_length() const;
  bool commit_is_empty() const;
  bool is_apdu_lost(PacketState *skb);
  bool is_apdu_complete(uint32_t first_sequence);
  ssize_t readv(MsgVec **pmsg, unsigned pmsglen);
  ssize_t incoming_read(MsgVec **pmsg, unsigned pmsglen);
  ssize_t incoming_read_apdu(MsgVec **pmsg);
  void remove_commit();

  // Loss confirmation and retransmission
  void lost(uint32_t sequence);
  int confirm(uint32_t sequence, Time now, Time nak_rdata_expiry, Time nak_rb_expiry);
  int recovery_update(uint32_t sequence, Time nak_rdata_expiry);
  int recovery_append(Time now, Time nak_rdata_expiry);

  // Parity recovery
  void update_fec(uint8_t rs_k);
  uint32_t tg_sequence(uint32_t sequence);
  uint32_t pkt_sqn(uint32_t sequence);
  bool is_first_of_tg_sqn(uint32_t sequence);
  bool is_last_of_tg_sqn(uint32_t sequence);
  bool is_tg_sqn_lost(uint32_t tg_sqn);
  bool is_invalid_var_pktlen(const PacketState *skb);
  bool is_invalid_payload_op(const PacketState *skb);
  PacketState *find_missing(uint32_t tg_sqn);
  void shuffle_parity(PacketState *skb);
  bool reconstruct(uint32_t tg_sqn);
};

} // Zmq::PGMImpl

#endif /* ZmqPGMRxWindow_HH */

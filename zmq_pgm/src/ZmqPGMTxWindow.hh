//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// basic transmit window.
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

#ifndef ZmqPGMTxWindow_HH
#define ZmqPGMTxWindow_HH

#include <zof/ZuDerive.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmSpinLock.hh>

#include <zof/ZtArray.hh>

#include <zof/ZiIOBuf.hh>

#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMReedSolomon.hh>
#include <zof/ZmqPGMGSI.hh>

namespace Zmq::PGMImpl {

class TxWindow {
  ZuDerive(Slots,
    (ZtArray<PacketState, ZtArrayHeapID<"Zmq.PGM.TxSlots", ZtArrayHeapMax<1U << 20>>>));

public:
  TxWindow() = default;
  TxWindow(const TxWindow &) = delete;
  TxWindow &operator =(const TxWindow &) = delete;
  ~TxWindow();
  void init(
    const GSI &gsi, Zi::IOBufAllocator *allocator, unsigned count,
    bool fec, uint8_t n, uint8_t k);

  uint32_t lead() const { return m_lead; }
  uint32_t trail() const { return m_trail; }
  uint32_t nextLead() const { return lead() + 1; }
  uint32_t groupMask() const { return UINT32_MAX << m_shift; }

  PacketState *add(PacketState *packet, uint32_t checksum);
  bool requestRepair(uint32_t sequence, bool parity);

  // Retain the bytes while Rx sends without the lock. Tx may reuse the slot
  // before completion, so check the sequence and slot together on return.
  template <typename Send> bool repair(Send send) {
    ZmGuard guard{m_lock};
    auto request = PacketState::fromRepair(m_repairs.tailPtr());
    if (!request) return true;
    PacketState parity;
    auto packet = request;
    if (request->txState.pkt_cnt_requested) {
      generateParity(request, parity);
      packet = &parity;
    }
    const auto sequence = request->sequence;
    auto backing = packet->backing;
    ZuBSpan bytes{backing->data_() + packet->start, packet->offset + packet->len};
    const auto checksum = packet->txState.unfolded_checksum;
    guard.unlock();

    if (!send(bytes, checksum)) return false;

    ZmGuard complete{m_lock};
    if (peek(sequence) == request) {
      ++request->txState.retransmit_count;
      completeRepair(request);
    }
    return true;
  }

private:
  unsigned maxLength() const { return m_slots.length(); }
  uint32_t length() const { return nextLead() - trail(); }
  bool empty() const { return !length(); }
  bool full() const { return length() == maxLength(); }
  unsigned slotIndex(uint32_t sequence) const {
    return windowIndex(m_trailIndex, maxLength(), trail(), sequence);
  }
  PacketState *peek(uint32_t sequence);
  void removeTail();
  bool requestParity(uint32_t sequence);
  bool requestSelective(uint32_t sequence);
  void generateParity(PacketState *request, PacketState &parity);
  void completeRepair(PacketState *request);

  // The queue links point into the slots. Eviction unlinks a pending repair.
  ZmSpinLock		m_lock;
    Slots		  m_slots;
    RepairQueue		  m_repairs;
    unsigned		  m_trailIndex = 0;

  // Sequence boundaries are also read outside the lock for SPMs.
  ZmAtomic<uint32_t>	m_lead{UINT32_MAX};
  ZmAtomic<uint32_t>	m_trail{0};

  // Rx parity generation
  ReedSolomon		m_rs{};
  Zi::IOBufAllocator	*m_allocator = nullptr;
  GSI			m_gsi{};
  uint8_t		m_shift = 0;
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMTxWindow_HH */

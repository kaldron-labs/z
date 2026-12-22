//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Transmit window and repair queue.
//
// Copyright (c) 2006-2011 Miru Limited.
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

#include <new>

#include <zof/ZuBox.hh>
#include <zof/ZuIntrin.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmScratch.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMChecksum.hh>
#include <zof/ZmqPGMHistogram.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMReedSolomon.hh>
#include <zof/ZmqPGMTxWindow.hh>

namespace Zmq::PGMImpl {

void TxWindow::init(
  const GSI &gsi, Zi::IOBufAllocator *allocator, unsigned count,
  bool fec, uint8_t n, uint8_t k)
{
  ZmAssert(count && count < HalfRange);
  m_slots.length(count, true);
  m_gsi = gsi;
  m_allocator = allocator;
  if (fec) {
    m_rs = ReedSolomon{n, k};
    m_shift = ZuIntrin::ctz(k);
  }
}

TxWindow::~TxWindow()
{
  while (!empty()) removeTail();
  ZmAssert(m_repairs.empty());
}

PacketState *TxWindow::peek(uint32_t sequence)
{
  if (empty() || seqDelta(sequence, trail()) < 0 || seqDelta(sequence, lead()) > 0)
    return nullptr;
  auto &slot = m_slots[slotIndex(sequence)];
  return slot.sequence == sequence ? &slot : nullptr;
}

// Only Tx advances the window. Its pending send can retry from the same slot.
PacketState *TxWindow::add(PacketState *packet, uint32_t checksum)
{
  ZmAssert(packet && packet->is_valid() && !*packet->tsi);
  ZmAssert(!packet->repairLink.next && !packet->repairLink.prev);
  ZmAssert(packet->offset >= sizeof(Header) + sizeof(Data));
  packet->txState.unfolded_checksum = checksum;
  ZmGuard guard{m_lock};
  if (full()) removeTail();
  const auto sequence = nextLead();
  auto &slot = m_slots[slotIndex(sequence)];
  slot = ZuMv(*packet);
  slot.sequence = sequence;
  m_lead = sequence;
  return &slot;
}

void TxWindow::removeTail()
{
  auto packet = peek(trail());
  ZmAssert(packet);
  auto &state = packet->txState;
  if (state.waiting_retransmit) m_repairs.delNode(&packet->repairLink);
  if (state.retransmit_count)
    histogramCount<"Tx.RetransmitCount">(state.retransmit_count);
  if (state.nak_elimination_count)
    histogramCount<"Tx.NakEliminationCount">(state.nak_elimination_count);
  *packet = PacketState{};
  m_trailIndex = slotIndex(trail() + 1);
  ++m_trail;
}

bool TxWindow::requestRepair(uint32_t sequence, bool parity)
{
  ZmGuard guard{m_lock};
  if (empty()) return false;
  return parity ? requestParity(sequence) : requestSelective(sequence);
}

bool TxWindow::requestParity(uint32_t sequence)
{
  const auto tg_sqn_mask = groupMask();
  const uint32_t nak_tg_sqn = sequence & tg_sqn_mask; // left unshifted
  const uint32_t nak_pkt_cnt = sequence & ~tg_sqn_mask;
  auto skb = peek(nak_tg_sqn);

  if (NULL == skb) {
    ZiLOG(Debug, "Zmq.PGM", ([nak_tg_sqn](auto &s) {
      s << "Transmission group lead #" << nak_tg_sqn << " is outside the transmit window.";
    }));
    return false;
  }

  ZmAssert(skb->is_valid());
  ZmAssert(!*skb->tsi);
  auto state = &skb->txState;

  // check if request can be eliminated
  if (state->waiting_retransmit) {
    ZmAssert(NULL != skb->repairLink.next);
    ZmAssert(NULL != skb->repairLink.prev);
    if (state->pkt_cnt_requested < nak_pkt_cnt) {
      // more parity packets requested than currently scheduled, simply bump up the count
      state->pkt_cnt_requested = nak_pkt_cnt;
    }
    state->nak_elimination_count++;
    return false;
  } else {
    ZmAssert(skb->repairLink.next == NULL);
    ZmAssert(skb->repairLink.prev == NULL);
  }

  // new request
  state->pkt_cnt_requested++;
  skb->repairLink.packet = skb;
  m_repairs.unshiftNode(&skb->repairLink);
  ZmAssert(!m_repairs.empty());
  state->waiting_retransmit = 1;
  return true;
}

bool TxWindow::requestSelective(uint32_t sequence)
{
  struct PacketState *skb;

  skb = peek(sequence);
  if (NULL == skb) {
    ZiLOG(Debug, "Zmq.PGM", ([sequence](auto &s) {
      s << "Requested packet #" << sequence << " is outside the transmit window.";
    }));
    return false;
  }

  ZmAssert(skb->is_valid());
  ZmAssert(!*skb->tsi);
  auto state = &skb->txState;

  // check if request can be eliminated
  if (state->waiting_retransmit) {
    ZmAssert(!m_repairs.empty());
    state->nak_elimination_count++;
    return false;
  }

  ZmAssert(skb->repairLink.next == NULL);
  ZmAssert(skb->repairLink.prev == NULL);

  // new request
  skb->repairLink.packet = skb;
  m_repairs.unshiftNode(&skb->repairLink);
  ZmAssert(!m_repairs.empty());
  state->waiting_retransmit = 1;
  return true;
}

void TxWindow::generateParity(PacketState *skb, PacketState &parity)
{
  bool is_var_pktlen = false;
  bool is_op_encoded = false;
  uint16_t parity_length = 0;
  const GF8 **src;
  void *data;

  ZmAssert(skb->is_valid());
  auto state = &skb->txState;

  ZmAssert(state->waiting_retransmit && state->pkt_cnt_requested);
  auto srcStorage = ZmScratch(const GF8 *, m_rs.k);
  src = srcStorage.data();
  const uint8_t rs_h = state->pkt_cnt_sent % (m_rs.n - m_rs.k);
  const uint32_t tg_sqn_mask = groupMask();
  const uint32_t tg_sqn = skb->sequence & tg_sqn_mask;
  for (uint_fast8_t i = 0; i < m_rs.k; i++) {
    const struct PacketState *odata_skb = peek(tg_sqn + i);
    const uint16_t odata_tsdu_length = odata_skb->pgmHeader->tsduLength;
    if (!parity_length) {
      parity_length = odata_tsdu_length;
    } else if (odata_tsdu_length != parity_length) {
      is_var_pktlen = true;
      if (odata_tsdu_length > parity_length)
	parity_length = odata_tsdu_length;
    }

    src[i] = static_cast<const GF8 *>(odata_skb->data());
    if (odata_skb->pgmHeader->options & PacketFlags::Present()) {
      is_op_encoded = true;
    }
  }

  // construct basic PGM header to be completed by send_rdata()
  parity.bind(m_allocator->allocBuf());
  parity.backing->alloc(2048);
  skb = &parity;
  skb->len = sizeof(Header);
  skb->pgmHeader = static_cast<struct Header *>(skb->data());
  skb->dataHeader = reinterpret_cast<struct Data *>(skb->pgmHeader + 1);
  skb->pgmHeader->gsi = m_gsi;
  skb->pgmHeader->options = PacketFlags::Parity();

  // append actual TSDU length if variable length packets, zero pad as necessary.
  if (is_var_pktlen) {
    skb->pgmHeader->options |= PacketFlags::VariableLength();

    for (uint_fast8_t i = 0; i < m_rs.k; i++) {
      struct PacketState *odata_skb = peek(tg_sqn + i);
      const uint16_t odata_tsdu_length = odata_skb->pgmHeader->tsduLength;

      ZmAssert(odata_tsdu_length == odata_skb->len);
      ZmAssert(parity_length >= odata_tsdu_length);

      if (!odata_skb->zero_padded) {
	memset(odata_skb->tail(), 0, parity_length - odata_tsdu_length);
	memcpy(odata_skb->payload().data() + parity_length,
	       &odata_tsdu_length, sizeof(odata_tsdu_length));
	odata_skb->zero_padded = 1;
      }
    }
    parity_length += 2;
  }

  skb->pgmHeader->tsduLength = parity_length;

  // space for DATA
  skb->len += sizeof(Data) + parity_length;

  skb->dataHeader->data_sqn = tg_sqn | rs_h;

  data = skb->dataHeader + 1;

  // encode every option separately, currently only one applies: opt_fragment
  if (is_op_encoded) {
    struct OptHeader *opt_header;
    struct OptLength *opt_len;
    struct OptFragment *opt_fragment, null_opt_fragment{};
    auto opt_srcStorage = ZmScratch(const GF8 *, m_rs.k);
    auto opt_src = opt_srcStorage.data();

    skb->pgmHeader->options |= PacketFlags::Present();

    null_opt_fragment.opt_reserved = ZmqPGM_OP_ENCODED_NULL;

    for (uint_fast8_t i = 0; i < m_rs.k; i++) {
      const struct PacketState *odata_skb = peek(tg_sqn + i);

      if (odata_skb->fragmentOpt) {
	ZmAssert(odata_skb->pgmHeader->options & PacketFlags::Present());
	// skip three bytes of header
	opt_src[i] = reinterpret_cast<const GF8 *>(odata_skb->fragmentOpt) + sizeof(OptHeader);
      } else {
	opt_src[i] = reinterpret_cast<const GF8 *>(&null_opt_fragment);
      }
    }

    // add options to window rdata packet
    const uint16_t opt_total_length =
      sizeof(struct OptLength) + sizeof(struct OptHeader) + sizeof(struct OptFragment);

    // add space for PGM options
    skb->len += opt_total_length;

    opt_len = static_cast<struct OptLength *>(data);
    opt_len->opt_type = Option::Length;
    opt_len->opt_length = sizeof(struct OptLength);
    opt_len->opt_total_length = opt_total_length;
    opt_header = reinterpret_cast<OptHeader *>(opt_len + 1);
    opt_header->opt_type = Option::Fragment | ZmqPGM_OPT_END;
    opt_header->opt_length = sizeof(struct OptHeader) + sizeof(struct OptFragment);
    opt_header->opt_reserved = ZmqPGM_OP_ENCODED;
    opt_fragment = reinterpret_cast<OptFragment *>(opt_header + 1);

    m_rs.encode(opt_src, m_rs.k + rs_h,
      reinterpret_cast<GF8 *>(opt_fragment) + sizeof(OptHeader),
      sizeof(OptFragment) - sizeof(OptHeader));

    data = opt_fragment + 1;
  }

  // encode payload
  m_rs.encode(src, m_rs.k + rs_h, static_cast<GF8 *>(data), parity_length);

  // calculate partial checksum
  skb->txState.unfolded_checksum = csumPartial({static_cast<GF8 *>(data), parity_length});
}

// The in-flight request may have been evicted while the repair was sent.
void TxWindow::completeRepair(PacketState *request)
{
  if (PacketState::fromRepair(m_repairs.tailPtr()) != request)
    return;
  auto state = &request->txState;
  ZmAssert(state->waiting_retransmit);
  if (state->pkt_cnt_requested) {
    state->pkt_cnt_sent++;

    // remove if all requested parity packets have been sent
    if (state->pkt_cnt_sent == state->pkt_cnt_requested) {
      m_repairs.pop();
      state->waiting_retransmit = 0;
    }
  } else { // selective request
    m_repairs.pop();
    state->waiting_retransmit = 0;
  }
}

} // namespace Zmq::PGMImpl

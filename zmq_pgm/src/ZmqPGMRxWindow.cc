//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// A basic receive window: pointer array implementation.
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

#include <zof/ZmqPGMHistogram.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMReedSolomon.hh>
#include <zof/ZmqPGMFixed.hh>
#include <zof/ZmqPGMRxWindow.hh>

namespace Zmq::PGMImpl {

//#define RXW_DEBUG

// returns the pointer at the given index of the window.

PacketState *RxWindow::peek_slot(const uint32_t sequence) const
{
  if (is_empty())
    return NULL;

  if (seqDelta(trail_sequence, sequence) <= 0 && seqDelta(sequence, lead_sequence) <= 0) {
    const unsigned index_ = slotIndex(sequence);
    struct PacketState *skb = &slots[index_];
    if (skb->sequence != sequence)
      return nullptr;
    // availability only guaranteed inside commit window
    if (seqDelta(sequence, commit_lead) < 0) {
      ZmAssert(NULL != skb);
      ZmAssert(skb->is_valid());
      ZmAssert(*skb->tsi);
    }
    return skb;
  }

  return NULL;
}

// sections of the receive window:
//
//  |     Commit       |   Incoming   |
//  |<---------------->|<------------>|
//  |                  |              |
// trail         commit-lead        lead
//
// commit buffers are currently held by the application, the window trail
// cannot be advanced if packets remain in the commit buffer.
//
// incoming buffers are waiting to be passed to the application.

uint32_t RxWindow::commit_length() const { return commit_lead - trail_sequence; }

bool RxWindow::commit_is_empty() const { return (commit_length() == 0); }

uint32_t RxWindow::incoming_length() const { return (1 + lead_sequence) - commit_lead; }

bool RxWindow::incoming_is_empty() const { return (incoming_length() == 0); }

RxWindow::RxWindow(
  const TSI &id, uint16_t tpdu, unsigned sqns, unsigned secs,
  ssize_t rate, uint32_t weight) : RxWindow{}
{
  ZmAssert(sqns ? sqns < HalfRange : tpdu && secs && rate > 0);
  const auto count = sqns ? sqns : unsigned(secs * rate / tpdu);
  ZmAssert(count && count < HalfRange);
  slots.length(count, true);
  tsi = &id;
  lead_sequence = UINT32_MAX;
  trail_sequence = 0;
  max_tpdu = tpdu;
  is_constrained = true;
  tg_size = 1;
  ack_c_p = fp16(weight);
  bitmap = UINT32_MAX;

  ZiLOG(Debug, "Zmq.PGM", ([id, count](auto &s) {
    s << "RxWindow tsi=" << id << " slots=" << count;
  }));
  ZmAssert(is_empty() && !is_full());
}

RxWindow::~RxWindow()
{
  ZmAssert(max_length() > 0);

  ZiLOG(Debug, "Zmq.PGM", ([window = reinterpret_cast<uintptr_t>(this)](auto &s) {
    s << "destroy (window:" << ZuBoxed(window).hex() << ")";
  }));

  // contents of window
  while (!is_empty()) {
    remove_first();
  }

  // window must now be empty
  ZmAssert(length() == 0);
  ZmAssert(size() == 0);
  ZmAssert(is_empty());
  ZmAssert(!is_full());
}

// Move accepted datagrams into the window. Missing sequences retain only
// protocol state until a repair or a reconstructed packet arrives.
int RxWindow::add(
  struct PacketState *const skb, const Time now, const Time nak_rb_expiry
  // calculated expiry time for window skb
)
{
  RxWindowState *const state = &skb->rxState;
  int status;

  ZmAssert(NULL != skb);
  ZmAssert(nak_rb_expiry > 0);
  ZmAssert(max_length() > 0);
  ZmAssert(skb->is_valid());
  ZmAssert(skb->repairLink.next == NULL);
  ZmAssert(skb->repairLink.prev == NULL);
  ZmAssert(*skb->tsi);
  ZmAssert(skb->offset >= sizeof(Header) + sizeof(Data));

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb),
    nak_rb_expiry
  ](auto &s) {
    s << "add (window:" << ZuBoxed(window).hex() << " skb:" << ZuBoxed(skb).hex()
      << " nak_rb_expiry:" << nak_rb_expiry << ")";
  }));

  skb->sequence = skb->dataHeader->data_sqn;

  // protocol sanity check: tsdu size
  if (ZuUnlikely(skb->len != skb->pgmHeader->tsduLength))
    return RxResult::Malformed;

  // protocol sanity check: valid trail pointer wrt. sequence
  if (ZuUnlikely(skb->sequence - skb->dataHeader->data_trail >= ((UINT32_MAX / 2) - 1)))
    return RxResult::Bounds;

  // verify fragment header for original data, parity packets include a
  // parity fragment header
  if (!(skb->pgmHeader->options & PacketFlags::Parity()) && skb->fragmentOpt) {
    // protocol sanity check: minimum APDU length
    if (ZuUnlikely(skb->of_apdu_len() < skb->len))
      return RxResult::Malformed;

    // protocol sanity check: sequential ordering
    if (ZuUnlikely(seqDelta(skb->sequence, skb->of_apdu_first_sqn()) < 0))
      return RxResult::Malformed;

    // protocol sanity check: maximum APDU length
    if (ZuUnlikely(skb->of_apdu_len() > MaxAPDU))
      return RxResult::Malformed;

    // protocol sanity check: single fragment APDU
    if (ZuUnlikely(skb->of_apdu_len() == skb->len))
      skb->fragmentOpt = NULL;
  }

  // first packet of a session defines the window
  if (ZuUnlikely(!is_defined))
    define(skb->sequence - 1); // previous_lead needed for append to occur
  else
    update_trail(skb->dataHeader->data_trail);

  // bounds checking for parity data occurs at the transmission group sequence number
  if (skb->pgmHeader->options & PacketFlags::Parity()) {
    if (seqDelta(tg_sequence(skb->sequence), tg_sequence(commit_lead)) < 0)
      return RxResult::Duplicate;

    if (seqDelta(tg_sequence(skb->sequence), tg_sequence(lead_sequence)) < 0) {
      has_event = 1;
      return insert(skb);
    }

    const struct PacketState *const first_skb = peek_slot(tg_sequence(skb->sequence));
    const RxWindowState *const first_state = &first_skb->rxState;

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
  } else {
    if (seqDelta(skb->sequence, commit_lead) < 0) {
      if (seqDelta(trail_sequence, skb->sequence) <= 0)
	return RxResult::Duplicate;
      else
	return RxResult::Bounds;
    }

    if (seqDelta(skb->sequence, lead_sequence) <= 0) {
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

// trail is the next packet to commit upstream, lead is the leading edge
// of the receive window with possible gaps inside, rxw_trail is the transmit
// window trail for retransmit requests.

// define window by parameters of first data packet.

void RxWindow::define(const uint32_t lead)
{
  ZmAssert(is_empty());
  ZmAssert(commit_is_empty());
  ZmAssert(incoming_is_empty());
  ZmAssert(!is_defined);

  lead_sequence = lead;
  trailIndex = 0;
  commit_lead = rxw_trail = rxw_trail_init = trail_sequence = lead_sequence + 1;
  is_constrained = is_defined = true;

  // post-conditions
  ZmAssert(is_empty());
  ZmAssert(commit_is_empty());
  ZmAssert(incoming_is_empty());
  ZmAssert(is_defined);
  ZmAssert(is_constrained);
}

// update window with latest transmitted parameters.
//
// returns count of placeholders added into window, used to start sending naks.

unsigned RxWindow::update(const uint32_t txw_lead, const uint32_t txw_trail, const Time now,
			  const Time nak_rb_expiry // packet expiration time
)
{
  ZmAssert(nak_rb_expiry > 0);

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), txw_lead, txw_trail, nak_rb_expiry
  ](auto &s) {
    s << "rxw_update (window:" << ZuBoxed(window).hex() << " txw-lead:" << txw_lead
      << " txw-trail:" << txw_trail << " nak-rb-expiry:" << nak_rb_expiry << ")";
  }));

  if (ZuUnlikely(!is_defined)) {
    define(txw_lead);
    return 0;
  }

  update_trail(txw_trail);
  return update_lead(txw_lead, now, nak_rb_expiry);
}

// update trailing edge of receive window

void RxWindow::update_trail(const uint32_t txw_trail)
{
  // advertised trail is less than the current value
  if (ZuUnlikely(seqDelta(txw_trail, rxw_trail) <= 0))
    return;

  // protocol sanity check: advertised trail jumps too far ahead
  if (ZuUnlikely(txw_trail - rxw_trail > ((UINT32_MAX / 2) - 1)))
    return;

  // retransmissions requests are constrained on startup until the advertised trail advances
  // beyond the first data sequence number.
  if (ZuUnlikely(is_constrained)) {
    if (seqDelta(rxw_trail_init, txw_trail) < 0)
      is_constrained = false;
    else
      return;
  }

  rxw_trail = txw_trail;

  // new value doesn't affect window
  if (ZuUnlikely(seqDelta(rxw_trail, trail_sequence) <= 0))
    return;

  // jump remaining sequence numbers if window is empty
  if (is_empty()) {
    const uint32_t distance = rxw_trail - trail_sequence;
    trailIndex = slotIndex(trail_sequence + distance);
    commit_lead = trail_sequence += distance;
    lead_sequence += distance;

    // add loss to bitmap
    if (distance > 32)
      bitmap = 0;
    else
      bitmap <<= distance;

    // update the Exponential Moving Average (EMA) data loss with long jump:
    //  s_t = α × (p₁ + (1 - α) × p₂ + (1 - α)² × p₃ + ⋯)
    // omitting the weight by stopping after k terms,
    //      = α × ((1 - α)^^k + (1 - α)^^{k+1} +(1 - α)^^{k+1} + ⋯)
    //      = α × (1 - α)^^k × (1 + (1 - α) + (1 - α)² + ⋯)
    //      = (1 - α)^^k
    data_loss = fp16mul(data_loss, fp16pow(fp16(1) - ack_c_p, distance));

    cumulative_losses += distance;
    ZiLOG(Debug, "Zmq.PGM", ([fragment_count = fragment_count](auto &s) {
      s << "Data loss due to trailing edge update, fragment count " << fragment_count << ".";
    }));
    ZmAssert(is_empty());
    ZmAssert(commit_is_empty());
    ZmAssert(incoming_is_empty());
    return;
  }

  // remove all buffers between commit lead and advertised rxw_trail
  for (uint32_t sequence = commit_lead;
       seqDelta(sequence, rxw_trail) < 0 && seqDelta(sequence, lead_sequence) <= 0; sequence++) {
    struct PacketState *skb;
    RxWindowState *state;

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

  // post-conditions: only after flush

}

// update FEC parameters

void RxWindow::update_fec(const uint8_t rs_k)
{
  ZmAssert(rs_k > 1);

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), rs_k = unsigned(rs_k)
  ](auto &s) {
    s << "rxw_update_fec (window:" << ZuBoxed(window).hex() << " rs(k):" << rs_k << ")";
  }));

  if (is_fec_available && rs_k == rs.k) return;
  rs = ReedSolomon{DefaultRSSize, rs_k};
  is_fec_available = true;
  tg_sqn_shift = ZuIntrin::ctz(rs_k);
  tg_size = rs.k;
}

// add one placeholder to leading edge due to detected lost packet.

void RxWindow::add_placeholder(const Time now, const Time nak_rb_expiry)
{
  struct PacketState *skb;
  RxWindowState *state;

  ZmAssert(!is_full());

  // advance lead
  lead_sequence++;

  // add loss to bitmap
  bitmap <<= 1;

  // update the Exponential Moving Average (EMA) data loss with loss:
  //     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
  // x_{t-1} = 1
  //   ∴ s_t = α + (1 - α) × s_{t-1}
  data_loss = ack_c_p + fp16mul((fp16(1) - ack_c_p), data_loss);

  skb = &slots[slotIndex(lead_sequence)];
  state = &skb->rxState;
  skb->tstamp = now;
  skb->sequence = lead_sequence;
  state->timer_expiry = nak_rb_expiry;

  if (!is_first_of_tg_sqn(skb->sequence)) {
    struct PacketState *first_skb = peek_slot(tg_sequence(skb->sequence));
    if (first_skb) {
      RxWindowState *first_state = &first_skb->rxState;
      first_state->is_contiguous = 0;
    }
  }

  // add skb to window

  set_state(skb, PktState::BackOff);

  // post-conditions
  ZmAssert(length() > 0);
  ZmAssert(length() <= max_length());
  ZmAssert(incoming_length() > 0);
}

// add a range of placeholders to the window.

int RxWindow::add_placeholder_range(const uint32_t sequence, const Time now,
				    const Time nak_rb_expiry)
{
  ZmAssert(seqDelta(lead(), sequence) < 0);

  // check bounds of commit window
  const uint32_t new_commit_sqns = (1 + sequence) - trail_sequence;
  if (!commit_is_empty() && (new_commit_sqns >= max_length())) {
    update_lead(sequence, now, nak_rb_expiry);
    return RxResult::Bounds; // effectively a slow consumer
  }

  if (is_full()) {
    ZmAssert(commit_is_empty());
    ZiLOG(Debug, "Zmq.PGM", "Receive window full on placeholder sequence.");
    remove_first();
  }

  // if packet is non-contiguous to current leading edge add place holders
  // TODO: can be rather inefficient on packet loss looping through dropped sequence numbers
  while (next_lead() != sequence) {
    add_placeholder(now, nak_rb_expiry);
    if (is_full()) {
      ZmAssert(commit_is_empty());
      ZiLOG(Debug, "Zmq.PGM", "Receive window full on placeholder sequence.");
      remove_first();
    }
  }

  // post-conditions
  ZmAssert(!is_full());

  return RxResult::Appended;
}

// update leading edge of receive window.
//
// returns number of place holders added.

unsigned RxWindow::update_lead(const uint32_t txw_lead, const Time now, const Time nak_rb_expiry)
{
  uint32_t lead;
  unsigned lost = 0;

  // advertised lead is less than the current value
  if (ZuUnlikely(seqDelta(txw_lead, lead_sequence) <= 0))
    return 0;

  // committed packets limit constrain the lead until they are released
  if (!commit_is_empty() && (txw_lead - trail_sequence) >= max_length()) {
    lead = trail_sequence + max_length() - 1;
    if (lead == lead_sequence)
      return 0;
  } else
    lead = txw_lead;

  // count lost sequences
  while (lead_sequence != lead) {
    // slow consumer or fast producer
    if (is_full()) {
      ZmAssert(commit_is_empty());
      ZiLOG(Debug, "Zmq.PGM", "Receive window full while advancing the lead.");
      remove_first();
    }
    add_placeholder(now, nak_rb_expiry);
    lost++;
  }

  return lost;
}

// checks whether an APDU is unrecoverable due to lost TPDUs.

bool RxWindow::is_apdu_lost(struct PacketState *const skb)
{
  const RxWindowState *state = &skb->rxState;

  ZmAssert(NULL != skb);

  // lost is lost
  if (PktState::LostData == state->pkt_state)
    return true;

  // by definition, a single-TPDU APDU is complete
  if (!skb->fragmentOpt)
    return false;

  const uint32_t apdu_first_sqn = skb->of_apdu_first_sqn();

  // by definition, first fragment indicates APDU is available
  if (apdu_first_sqn == skb->sequence)
    return false;

  const struct PacketState *const first_skb = peek_slot(apdu_first_sqn);
  // first fragment out-of-bounds
  if (NULL == first_skb)
    return true;

  const RxWindowState *first_state = &first_skb->rxState;
  if (PktState::LostData == first_state->pkt_state)
    return true;

  return false;
}

// return the first missing packet sequence in the specified transmission
// group or NULL if not required.

PacketState *RxWindow::find_missing(const uint32_t tg_sqn // tg_sqn | pkt_sqn
)
{
  struct PacketState *skb;
  RxWindowState *state;

  for (uint32_t i = tg_sqn, j = 0; j < tg_size; i++, j++) {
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

    default:
      ZmAssert(false);
      break;
    }
  }

  return NULL;
}

// returns TRUE if skb is a parity packet with packet length not
// matching the transmission group length without the variable-packet-length
// flag set.

bool RxWindow::is_invalid_var_pktlen(const struct PacketState *const skb)
{
  const struct PacketState *first_skb;

  if (!is_fec_available)
    return false;

  if (skb->pgmHeader->options & PacketFlags::VariableLength())
    return false;

  const uint32_t tg_sqn = tg_sequence(skb->sequence);
  if (tg_sqn == skb->sequence)
    return false;

  first_skb = peek_slot(tg_sqn);
  if (NULL == first_skb)
    return true; // transmission group unrecoverable

  if (first_skb->len == skb->len)
    return false;

  return true;
}

bool PacketState::has_payload_op() const
{
  ZmAssert(NULL != pgmHeader);

  return fragmentOpt || pgmHeader->options & ZmqPGM_OP_ENCODED;
}

// returns TRUE is skb options are invalid when compared to the transmission group

bool RxWindow::is_invalid_payload_op(const struct PacketState *const skb)
{
  const struct PacketState *first_skb;

  ZmAssert(NULL != skb);

  if (!is_fec_available)
    return false;

  const uint32_t tg_sqn = tg_sequence(skb->sequence);
  if (tg_sqn == skb->sequence)
    return false;

  first_skb = peek_slot(tg_sqn);
  if (NULL == first_skb)
    return true; // transmission group unrecoverable

  if (first_skb->has_payload_op() == skb->has_payload_op())
    return false;

  return true;
}

// insert skb into window range, discard if duplicate.  window will have placeholder,
// parity, or data packet already matching sequence.
//
// returns:
// PGM_RXW_INSERTED - packet filled a waiting placeholder, skb consumed.
// PGM_RXW_DUPLICATE - re-transmission of previously seen packet.
// PGM_RXW_MALFORMED - corrupted or invalid packet.
// PGM_RXW_BOUNDS - packet out of window.

int RxWindow::insert(struct PacketState *const new_skb)
{
  struct PacketState *skb;
  RxWindowState *state;

  ZmAssert(NULL != new_skb);
  ZmAssert(!incoming_is_empty());

  if (ZuUnlikely(is_invalid_var_pktlen(new_skb) || is_invalid_payload_op(new_skb)))
    return RxResult::Malformed;

  if (new_skb->pgmHeader->options & PacketFlags::Parity()) {
    skb = find_missing(new_skb->sequence);
    if (NULL == skb)
      return RxResult::Duplicate;
    state = &skb->rxState;
  } else {
    skb = peek_slot(new_skb->sequence);
    ZmAssert(NULL != skb);
    state = &skb->rxState;

    if (state->pkt_state == PktState::HaveData)
      return RxResult::Duplicate;
  }

  // APDU fragments are already declared lost
  if (new_skb->fragmentOpt && is_apdu_lost(new_skb)) {
    lost(skb->sequence);
    return RxResult::Bounds;
  }

  // verify placeholder state
  switch (state->pkt_state) {
  case PktState::BackOff:
  case PktState::WaitNCF:
  case PktState::WaitData:
  case PktState::LostData:
    break;

  case PktState::HaveParity:
    shuffle_parity(skb);
    break;

  default:
    ZmAssert(false);
    break;
  }

  // statistics
  const uint32_t fill_time = uint32_t(new_skb->tstamp - skb->tstamp);
  histogramTime<"Rx.RepairTime">(fill_time);
  histogramCount<"Rx.NakTransmits">(state->nak_transmit_count);
  histogramCount<"Rx.NcfRetries">(state->ncf_retry_count);
  histogramCount<"Rx.DataRetries">(state->data_retry_count);
  if (!max_fill_time) {
    max_fill_time = min_fill_time = fill_time;
  } else {
    if (fill_time > max_fill_time)
      max_fill_time = fill_time;
    else if (fill_time < min_fill_time)
      min_fill_time = fill_time;

    if (!max_nak_transmit_count) {
      max_nak_transmit_count = min_nak_transmit_count = state->nak_transmit_count;
    } else {
      if (state->nak_transmit_count > max_nak_transmit_count)
	max_nak_transmit_count = state->nak_transmit_count;
      else if (state->nak_transmit_count < min_nak_transmit_count)
	min_nak_transmit_count = state->nak_transmit_count;
    }
  }

  // add packet to bitmap
  const unsigned pos = lead_sequence - new_skb->sequence;
  if (pos < 32) {
    bitmap |= uint32_t(1) << pos;
  }

  // update the Exponential Moving Average (EMA) data loss with repair data.
  //     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
  // x_{t-1} = 0
  //   ∴ s_t = (1 - α) × s_{t-1}
  const Fixed32 s = fp16pow(fp16(1) - ack_c_p, pos);
  if (s > data_loss)
    data_loss = 0;
  else
    data_loss -= s;

  // replace place holder skb with incoming skb
  new_skb->sequence = skb->sequence;
  new_skb->rxState = skb->rxState;
  state = &new_skb->rxState;
  state->pkt_state = PktState::Error;
  unlink(skb);
  *skb = ZuMv(*new_skb);
  transition(
    skb,
    skb->pgmHeader->options & PacketFlags::Parity() ? PktState::HaveParity : PktState::HaveData);
  byte_size += skb->len;

  return RxResult::Inserted;
}

// shuffle parity packet at skb->sequence to any other needed spot.

void RxWindow::shuffle_parity(struct PacketState *const skb)
{
  struct PacketState *missing;

  ZmAssert(NULL != skb);

  missing = find_missing(skb->sequence);
  if (NULL == missing)
    return;

  // replace place holder skb with parity skb
  const auto sequence = missing->sequence;
  unlink(missing);
  *missing = ZuMv(*skb);
  missing->sequence = sequence;
  skb->rxState.pkt_state = PktState::Error;
}

// skb advances the window lead.
//
// returns:
// PGM_RXW_APPENDED - packet advanced window lead, skb consumed.
// PGM_RXW_MALFORMED - corrupted or invalid packet.
// PGM_RXW_BOUNDS - packet out of window.

int RxWindow::append(struct PacketState *const skb, const Time now)
{
  ZmAssert(NULL != skb);
  if (skb->pgmHeader->options & PacketFlags::Parity()) {
    ZmAssert(tg_sequence(skb->sequence) == tg_sequence(lead()));
  } else {
    ZmAssert(skb->sequence == next_lead());
  }

  if (ZuUnlikely(is_invalid_var_pktlen(skb) || is_invalid_payload_op(skb)))
    return RxResult::Malformed;

  if (is_full()) {
    if (commit_is_empty()) {
      ZiLOG(Debug, "Zmq.PGM", "Receive window full on new data.");
      remove_first();
    } else {
      return RxResult::Bounds; // constrained by commit window
    }
  }

  // advance leading edge
  lead_sequence++;

  // add packet to bitmap
  bitmap = (bitmap << 1) | 1;

  // update the Exponential Moving Average (EMA) data loss with data:
  //     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
  // x_{t-1} = 0
  //   ∴ s_t = (1 - α) × s_{t-1}
  data_loss = fp16mul(data_loss, fp16(1) - ack_c_p);

  // APDU fragments are already declared lost
  if (ZuUnlikely(skb->fragmentOpt && is_apdu_lost(skb))) {
    auto lost_skb = &slots[slotIndex(skb->sequence)];
    lost_skb->tstamp = now;
    lost_skb->sequence = skb->sequence;

    transition(lost_skb, PktState::LostData);
    return RxResult::Bounds;
  }

  auto &entry = slots[slotIndex(skb->sequence)];
  entry = ZuMv(*skb);
  transition(
    &entry,
    entry.pgmHeader->options & PacketFlags::Parity() ? PktState::HaveParity : PktState::HaveData);

  // statistics
  byte_size += entry.len;

  return RxResult::Appended;
}

// remove references to all commit packets not in the same transmission group
// as the commit-lead

void RxWindow::remove_commit()
{
  const uint32_t tg_sqn_of_commit_lead = tg_sequence(commit_lead);

  while (!commit_is_empty() && tg_sqn_of_commit_lead != tg_sequence(trail_sequence)) {
    remove_first();
  }
}

// flush packets but instead of calling on_data append the contiguous data packets
// to the provided scatter/gather vector.
//
// when transmission groups are enabled, packets remain in the windows tagged committed
// until the transmission group has been completely committed.  this allows the packet
// data to be used in parity calculations to recover the missing packets.
//
// returns -1 on nothing read, returns length of bytes read, 0 is a valid read length.
//
// PGM skbuffs will have an increased reference count and must be unreferenced by the
// calling application.

ssize_t RxWindow::readv(struct MsgVec **pmsg,
			// message array, updated as messages appended
			const unsigned pmsglen // number of items in pmsg
)
{
  const struct MsgVec *msg_end;
  struct PacketState *skb;
  RxWindowState *state;
  ssize_t bytes_read;

  ZmAssert(NULL != pmsg);
  ZmAssert(pmsglen > 0);

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), pmsg = reinterpret_cast<uintptr_t>(pmsg),
    pmsglen
  ](auto &s) {
    s << "readv (window:" << ZuBoxed(window).hex() << " pmsg:" << ZuBoxed(pmsg).hex()
      << " pmsglen:" << pmsglen << ")";
  }));

  msg_end = *pmsg + pmsglen - 1;

  if (incoming_is_empty())
    return -1;

  skb = peek_slot(commit_lead);
  ZmAssert(NULL != skb);

  state = &skb->rxState;
  switch (state->pkt_state) {
  case PktState::HaveData:
    bytes_read = incoming_read(pmsg, unsigned(msg_end - *pmsg + 1));
    break;

  case PktState::LostData:
    // do not purge in situ sequence
    if (commit_is_empty()) {
      ZiLOG(Debug, "Zmq.PGM", "Removing lost packet from the receive window trail");
      remove_first();
    } else {
      ZiLOG(Debug, "Zmq.PGM", "Holding the trail until delivery completes");
    }
    // fallthrough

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

// remove lost sequences from the trailing edge of the window.  lost sequence
// at lead of commit window invalidates all parity-data packets as any
// transmission group is now unrecoverable.
//
// returns number of sequences purged.

unsigned RxWindow::remove_first()
{
  struct PacketState *skb;

  ZmAssert(!is_empty());

  skb = peek_slot(trail_sequence);
  ZmAssert(NULL != skb);
  unlink(skb);
  byte_size -= skb->len;
  // remove reference to skb
  *skb = PacketState{};
  trailIndex = slotIndex(trail_sequence + 1);
  if (trail_sequence++ == commit_lead) {
    // data-loss
    commit_lead++;
    cumulative_losses++;
    ZiLOG(Debug, "Zmq.PGM", ([fragment_count = fragment_count](auto &s) {
      s << "Data loss due to pulled trailing edge, fragment count " << fragment_count << ".";
    }));
    return 1;
  }
  return 0;
}

unsigned RxWindow::remove_trail()
{
  ZiLOG(Debug, "Zmq.PGM", ([window = reinterpret_cast<uintptr_t>(this)](auto &s) {
    s << "remove_trail (window:" << ZuBoxed(window).hex() << ")";
  }));
  return remove_first();
}

// read contiguous APDU-grouped sequences from the incoming window.
//
// side effects:
//
// 1) increments statics for window messages and bytes read.
//
// returns count of bytes read.

ssize_t RxWindow::incoming_read(struct MsgVec **pmsg,
				// message array, updated as messages appended
				unsigned pmsglen // number of items in pmsg
)
{
  const struct MsgVec *msg_end;
  struct PacketState *skb;
  ssize_t bytes_read = 0;
  size_t data_read = 0;

  ZmAssert(NULL != pmsg);
  ZmAssert(pmsglen > 0);
  ZmAssert(!incoming_is_empty());

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), pmsg = reinterpret_cast<uintptr_t>(pmsg),
    pmsglen
  ](auto &s) {
    s << "_rxw_incoming_read (window:" << ZuBoxed(window).hex() << " pmsg:"
      << ZuBoxed(pmsg).hex() << " pmsglen:" << pmsglen << ")";
  }));

  msg_end = *pmsg + pmsglen - 1;
  do {
    skb = peek_slot(commit_lead);
    ZmAssert(NULL != skb);
    if (is_apdu_complete(skb->fragmentOpt ? skb->of_apdu_first_sqn() : skb->sequence)) {
      bytes_read += incoming_read_apdu(pmsg);
      data_read++;
    } else {
      break;
    }
  } while (*pmsg <= msg_end && !incoming_is_empty());

  bytes_delivered += bytes_read;
  msgs_delivered += data_read;
  return data_read > 0 ? bytes_read : -1;
}

// returns TRUE if transmission group is lost.
//
// checking is lightly limited to bounds.

bool RxWindow::is_tg_sqn_lost(const uint32_t tg_sqn // transmission group sequence
)
{
  ZmAssert(pkt_sqn(tg_sqn) == 0);

  if (is_empty())
    return true;

  if (seqDelta(tg_sqn, trail_sequence) < 0)
    return true;

  return false;
}

// reconstruct missing sequences in a transmission group using embedded parity data.

bool RxWindow::reconstruct(const uint32_t tg_sqn // transmission group sequence
)
{
  struct PacketState *skb;
  RxWindowState *state;
  struct PacketState **tg_skbs;
  GF8 **tg_data, **tg_opts;
  uint8_t *offsets;
  uint8_t rs_h = 0;

  ZmAssert(1 == is_fec_available);
  ZmAssert(pkt_sqn(tg_sqn) == 0);

  // use stack memory
  ZtArray<PacketState, ZtArrayHeapID<"Zmq.PGM.Recovery">> recovered;
  recovered.length(rs.k);
  auto tg_skbsStorage = ZmScratch(struct PacketState *, rs.n);
  tg_skbs = tg_skbsStorage.data();
  auto tg_dataStorage = ZmScratch(GF8 *, rs.n);
  tg_data = tg_dataStorage.data();
  auto tg_optsStorage = ZmScratch(GF8 *, rs.n);
  tg_opts = tg_optsStorage.data();
  auto offsetsStorage = ZmScratch(uint8_t, rs.k);
  offsets = offsetsStorage.data();

  skb = peek_slot(tg_sqn);
  ZmAssert(NULL != skb);

  const bool is_var_pktlen = skb->pgmHeader->options & PacketFlags::VariableLength();
  const bool is_op_encoded = skb->pgmHeader->options & PacketFlags::Present();
  const uint16_t parity_length = skb->pgmHeader->tsduLength;

  for (uint32_t i = tg_sqn, j = 0; i != (tg_sqn + rs.k); i++, j++) {
    skb = peek_slot(i);
    ZmAssert(NULL != skb);
    state = &skb->rxState;
    switch (state->pkt_state) {
    case PktState::HaveData:
      tg_skbs[j] = skb;
      tg_data[j] = static_cast<GF8 *>(skb->data());
      tg_opts[j] = reinterpret_cast<GF8 *>(skb->fragmentOpt);
      offsets[j] = j;
      break;

    case PktState::HaveParity:
      tg_skbs[rs.k + rs_h] = skb;
      tg_data[rs.k + rs_h] = static_cast<GF8 *>(skb->data());
      tg_opts[rs.k + rs_h] = reinterpret_cast<GF8 *>(skb->fragmentOpt);
      offsets[j] = rs.k + rs_h;
      ++rs_h;
      // fallthrough

      // Reconstructed bytes use the Hub application allocator.
    case PktState::BackOff:
    case PktState::WaitNCF:
    case PktState::WaitData:
    case PktState::LostData:
      skb = &recovered[j];
      skb->sequence = i;
      skb->tsi = *tsi;
      skb->bind(appAllocator->allocBuf());
      skb->backing->alloc(max_tpdu);
      skb->len = parity_length;
      skb->offset = sizeof(Header) + sizeof(Data);
      if (is_op_encoded)
	skb->offset += sizeof(OptLength) + sizeof(OptHeader) + sizeof(OptFragment);
      if (skb->offset + skb->len > max_tpdu)
	return false;
      memset(skb->head(), 0, skb->offset + skb->len);
      skb->pgmHeader = static_cast<Header *>(skb->head());
      skb->dataHeader = reinterpret_cast<Data *>(skb->pgmHeader + 1);
      skb->dataHeader->data_sqn = i;
      if (is_op_encoded)
	skb->fragmentOpt = reinterpret_cast<OptFragment *>(skb->dataHeader + 1);
      tg_skbs[j] = skb;
      tg_data[j] = static_cast<GF8 *>(skb->data());
      tg_opts[j] = reinterpret_cast<GF8 *>(skb->fragmentOpt);
      break;

    default:
      ZmAssert(false);
      break;
    }

    if (skb->len > parity_length || skb->start + skb->offset + parity_length > skb->backing->size)
      return false;
    if (!skb->zero_padded) {
      memset(skb->tail(), 0, parity_length - skb->len);
      skb->zero_padded = 1;
    }
  }

  // reconstruct payload
  rs.decode_parity_appended(tg_data, offsets, parity_length);

  // reconstruct opt_fragment option
  if (is_op_encoded)
    rs.decode_parity_appended(tg_opts, offsets, sizeof(struct OptFragment));

  // swap parity skbs with reconstructed skbs
  for (uint_fast8_t i = 0; i < rs.k; i++) {
    struct PacketState *repair_skb;

    if (offsets[i] < rs.k)
      continue;

    repair_skb = tg_skbs[i];

    if (is_var_pktlen) {
      if (parity_length < sizeof(uint16_t))
	return false;
      uint16_t pktlen;
      memcpy(&pktlen, static_cast<const uint8_t *>(repair_skb->tail()) - sizeof(pktlen),
	     sizeof(pktlen));
      if (pktlen > parity_length) {
	ZiLOG(Debug, "Zmq.PGM",
	  "Invalid repair length, dropping transmission group.");

	for (uint_fast8_t j = i; j < rs.k; j++) {
	  if (offsets[j] < rs.k)
	    continue;
	  lost(tg_skbs[offsets[j]]->sequence);
	}
	return false;
      }
      const uint16_t padding = parity_length - pktlen;
      repair_skb->len -= padding;
    }
    repair_skb->pgmHeader->tsduLength = repair_skb->len;
    const auto result = insert(repair_skb);
    if (result != RxResult::Inserted)
      return false;
  }
  return true;
}

// check every TPDU in an APDU and verify that the data has arrived
// and is available to commit to the application.
//
// if APDU sits in a transmission group that can be reconstructed use parity
// data then the entire group will be decoded and any missing data packets
// replaced by the recovery calculation.
//
// packets with single fragment fragment headers must be normalised as regular
// packets before calling.
//
// APDUs exceeding PGM_MAX_FRAGMENTS or PGM_MAX_APDU length will be discarded.
//
// returns FALSE if APDU is incomplete or longer than max_len sequences.

bool RxWindow::is_apdu_complete(const uint32_t first_sequence)
{
  struct PacketState *skb;
  unsigned contiguous_tpdus = 0;
  size_t contiguous_size = 0;
  bool check_parity = false;

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), first_sequence
  ](auto &s) {
    s << "_rxw_is_apdu_complete (window:" << ZuBoxed(window).hex() << " first-sequence:"
      << first_sequence << ")";
  }));

  skb = peek_slot(first_sequence);
  if (ZuUnlikely(NULL == skb)) {
    return false;
  }

  const size_t apdu_size = skb->fragmentOpt ? skb->of_apdu_len() : skb->len;
  const uint32_t tg_sqn = tg_sequence(first_sequence);

  ZmAssert(apdu_size >= skb->len);

  // protocol sanity check: maximum length
  if (ZuUnlikely(apdu_size > MaxAPDU)) {
    lost(first_sequence);
    return false;
  }

  for (uint32_t sequence = first_sequence; skb; skb = peek_slot(++sequence)) {
    RxWindowState *state = &skb->rxState;

    if (!check_parity && PktState::HaveData != state->pkt_state) {
      if (is_fec_available && !is_tg_sqn_lost(tg_sqn)) {
	check_parity = true;
	// pre-seed committed sequence count
	if (seqDelta(tg_sqn, commit_lead) <= 0)
	  contiguous_tpdus += commit_lead - tg_sqn;
      } else {
	return false;
      }
    }

    if (check_parity) {
      if (PktState::HaveData == state->pkt_state || PktState::HaveParity == state->pkt_state)
	++contiguous_tpdus;

      // have sufficient been received for reconstruction
      if (contiguous_tpdus >= tg_size) {
	return reconstruct(tg_sqn) && is_apdu_complete(first_sequence);
      }
    } else {
      // single packet APDU, already complete
      if (PktState::HaveData == state->pkt_state && !skb->fragmentOpt)
	return true;

      // protocol sanity check: matching first sequence reference
      if (ZuUnlikely(skb->of_apdu_first_sqn() != first_sequence)) {
	lost(first_sequence);
	return false;
      }

      // protocol sanity check: matching apdu length
      if (ZuUnlikely(skb->of_apdu_len() != apdu_size)) {
	lost(first_sequence);
	return false;
      }

      // protocol sanity check: maximum number of fragments per apdu
      if (ZuUnlikely(++contiguous_tpdus > MaxFragments)) {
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

  // pending
  return false;
}

// read one APDU consisting of one or more TPDUs.  target array is guaranteed
// to be big enough to store complete APDU.

ssize_t RxWindow::incoming_read_apdu(struct MsgVec **pmsg
				     // message array, updated as messages appended
)
{
  struct PacketState *skb;
  size_t contiguous_len = 0;
  unsigned count = 0;

  ZmAssert(NULL != pmsg);

  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), pmsg = reinterpret_cast<uintptr_t>(pmsg)
  ](auto &s) {
    s << "_rxw_incoming_read_apdu (window:" << ZuBoxed(window).hex() << " pmsg:"
      << ZuBoxed(pmsg).hex() << ")";
  }));

  skb = peek_slot(commit_lead);
  ZmAssert(NULL != skb);

  const size_t apdu_len = skb->fragmentOpt ? skb->of_apdu_len() : skb->len;
  ZmAssert(apdu_len >= skb->len);

  do {
    transition(skb, PktState::CommitData);
    (*pmsg)->msgv_skb[count++] = skb;
    contiguous_len += skb->len;
    commit_lead++;
    if (apdu_len == contiguous_len)
      break;
    skb = peek_slot(commit_lead);
  } while (apdu_len > contiguous_len);

  (*pmsg)->msgv_len = count;
  (*pmsg)++;

  // post-conditions
  ZmAssert(!commit_is_empty());

  return contiguous_len;
}

// returns transmission group sequence (TG_SQN) from sequence (SQN).

uint32_t RxWindow::tg_sequence(const uint32_t sequence)
{
  const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
  return sequence & tg_sqn_mask;
}

// returns packet number (PKT_SQN) from sequence (SQN).

uint32_t RxWindow::pkt_sqn(const uint32_t sequence)
{
  const uint32_t tg_sqn_mask = 0xffffffff << tg_sqn_shift;
  return sequence & ~tg_sqn_mask;
}

// returns TRUE when the sequence is the first of a transmission group.

bool RxWindow::is_first_of_tg_sqn(const uint32_t sequence)
{
  return pkt_sqn(sequence) == 0;
}

// returns TRUE when the sequence is the last of a transmission group

bool RxWindow::is_last_of_tg_sqn(const uint32_t sequence)
{
  return pkt_sqn(sequence) == tg_size - 1;
}

// set PGM skbuff to new FSM state.

void RxWindow::transition(struct PacketState *const skb, const int new_pkt_state)
{
  RxWindowState *state;

  ZmAssert(NULL != skb);

  state = &skb->rxState;

  // remove current state
  if (PktState::Error != state->pkt_state)
    unlink(skb);

  switch (new_pkt_state) {
  case PktState::BackOff:
    skb->repairLink.packet = skb;
    nak_backoff_queue.unshiftNode(&skb->repairLink);
    break;

  case PktState::WaitNCF:
    skb->repairLink.packet = skb;
    wait_ncf_queue.unshiftNode(&skb->repairLink);
    break;

  case PktState::WaitData:
    skb->repairLink.packet = skb;
    wait_data_queue.unshiftNode(&skb->repairLink);
    break;

  case PktState::HaveData:
    fragment_count++;
    ZmAssert(fragment_count <= length());
    break;

  case PktState::HaveParity:
    parity_count++;
    ZmAssert(parity_count <= length());
    break;

  case PktState::CommitData:
    committed_count++;
    ZmAssert(committed_count <= length());
    break;

  case PktState::LostData:
    lost_count++;
    cumulative_losses++;
    has_event = 1;
    ZmAssert(lost_count <= length());
    break;

  case PktState::Error:
    break;

  default:
    ZmAssert(false);
    break;
  }

  state->pkt_state = new_pkt_state;
}

void RxWindow::set_state(struct PacketState *const skb, const int new_pkt_state)
{
  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb),
    stateName = PktState::name(new_pkt_state)
  ](auto &s) {
    s << "state (window:" << ZuBoxed(window).hex() << " skb:" << ZuBoxed(skb).hex()
      << " new_pkt_state:" << stateName << ")";
  }));
  transition(skb, new_pkt_state);
}

// remove current state from sequence.

void RxWindow::unlink(struct PacketState *const skb)
{
  RxWindowState *state;
  RepairQueue *queue;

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
    ZmAssert(fragment_count > 0);
    fragment_count--;
    break;

  case PktState::HaveParity:
    ZmAssert(parity_count > 0);
    parity_count--;
    break;

  case PktState::CommitData:
    ZmAssert(committed_count > 0);
    committed_count--;
    break;

  case PktState::LostData:
    ZmAssert(lost_count > 0);
    lost_count--;
    break;

  case PktState::Error:
    break;

  default:
    ZmAssert(false);
    break;
  }

  state->pkt_state = PktState::Error;
  ZmAssert(skb->repairLink.next == NULL);
  ZmAssert(skb->repairLink.prev == NULL);
}

// returns the pointer at the given index of the window.

PacketState *RxWindow::peek(const uint32_t sequence)
{
  ZiLOG(Debug, "Zmq.PGM", ([window = reinterpret_cast<uintptr_t>(this), sequence](auto &s) {
    s << "peek (window:" << ZuBoxed(window).hex() << " sequence:" << sequence << ")";
  }));
  return peek_slot(sequence);
}

// mark an existing sequence lost due to failed recovery.

void RxWindow::lost(const uint32_t sequence)
{
  struct PacketState *skb;
  RxWindowState *state;

  ZmAssert(!is_empty());

  ZiLOG(Debug, "Zmq.PGM", ([window = reinterpret_cast<uintptr_t>(this), sequence](auto &s) {
    s << "lost (window:" << ZuBoxed(window).hex() << " sequence:" << sequence << ")";
  }));

  skb = peek_slot(sequence);
  ZmAssert(NULL != skb);

  state = &skb->rxState;

  if (
    ZuUnlikely(!(state->pkt_state == PktState::BackOff || state->pkt_state == PktState::WaitNCF ||
		 state->pkt_state == PktState::WaitData ||
		 state->pkt_state == PktState::HaveData || // fragments
		 state->pkt_state == PktState::HaveParity))) {
    ZiLOG(Fatal, "Zmq.PGM", ([
      stateName = PktState::name(state->pkt_state), pkt_state = unsigned(state->pkt_state)
    ](auto &s) {
      s << "Unexpected state " << stateName << "(" << pkt_state << ")";
    }));
    ZmAssert(false);
  }

  transition(skb, PktState::LostData);
}

// received a uni/multicast ncf, search for a matching nak & tag or extend window if
// beyond lead
//
// returns:
// PGM_RXW_BOUNDS - sequence is outside of window, or window is undefined.
// PGM_RXW_UPDATED - receiver state updated, waiting for data.
// PGM_RXW_DUPLICATE - data already exists at sequence.
// PGM_RXW_APPENDED - lead is extended with state set waiting for data.

int RxWindow::confirm(const uint32_t sequence, const Time now,
		      const Time nak_rdata_expiry, // pre-calculated expiry times
		      const Time nak_rb_expiry)
{
  ZiLOG(Debug, "Zmq.PGM", ([
    window = reinterpret_cast<uintptr_t>(this), sequence, nak_rdata_expiry, nak_rb_expiry
  ](auto &s) {
    s << "confirm (window:" << ZuBoxed(window).hex() << " sequence:" << sequence
      << " nak_rdata_expiry:" << nak_rdata_expiry << " nak_rb_expiry:" << nak_rb_expiry << ")";
  }));

  // NCFs do not define the transmit window
  if (ZuUnlikely(!is_defined))
    return RxResult::Bounds;

  // sequence already committed
  if (seqDelta(sequence, commit_lead) < 0) {
    if (seqDelta(trail_sequence, sequence) <= 0)
      return RxResult::Duplicate;
    else
      return RxResult::Bounds;
  }

  if (seqDelta(sequence, lead_sequence) <= 0)
    return recovery_update(sequence, nak_rdata_expiry);

  if (sequence == lead_sequence)
    return recovery_append(now, nak_rdata_expiry);
  else {
    add_placeholder_range(sequence, now, nak_rb_expiry);
    return recovery_append(now, nak_rdata_expiry);
  }
}

// update an incoming sequence with state transition to WAIT-DATA.
//
// returns:
// PGM_RXW_UPDATED - receiver state updated, waiting for data.
// PGM_RXW_DUPLICATE - data already exists at sequence.

int RxWindow::recovery_update(
  const uint32_t sequence, const Time nak_rdata_expiry // pre-calculated expiry times
)
{
  RxWindowState *state;
  struct PacketState *skb;

  // fetch skb from window and bump expiration times
  skb = peek_slot(sequence);
  ZmAssert(NULL != skb);
  state = &skb->rxState;
  switch (state->pkt_state) {
  case PktState::BackOff:
  case PktState::WaitNCF:
    set_state(skb, PktState::WaitData);
    // fallthrough

  case PktState::WaitData:
    state->timer_expiry = nak_rdata_expiry;
    return RxResult::Updated;

  case PktState::HaveData:
  case PktState::HaveParity:
  case PktState::CommitData:
  case PktState::LostData:
    break;

  default:
    ZmAssert(false);
    break;
  }

  return RxResult::Duplicate;
}

// append an skb to the incoming window with WAIT-DATA state.
//
// returns:
// PGM_RXW_APPENDED - lead is extended with state set waiting for data.
// PGM_RXW_BOUNDS   - constrained by commit window

int RxWindow::recovery_append(
  const Time now, const Time nak_rdata_expiry // pre-calculated expiry times
)
{
  struct PacketState *skb;
  RxWindowState *state;

  if (is_full()) {
    if (commit_is_empty()) {
      ZiLOG(Debug, "Zmq.PGM", "Receive window full on confirmed sequence.");
      remove_first();
    } else {
      return RxResult::Bounds; // constrained by commit window
    }
  }

  // advance leading edge
  lead_sequence++;

  // add loss to bitmap
  bitmap <<= 1;

  // update the Exponential Moving Average (EMA) data loss with loss:
  //     s_t = α × x_{t-1} + (1 - α) × s_{t-1}
  // x_{t-1} = 1
  //   ∴ s_t = α + (1 - α) × s_{t-1}
  data_loss = ack_c_p + fp16mul(fp16(1) - ack_c_p, data_loss);

  skb = &slots[slotIndex(lead_sequence)];
  state = &skb->rxState;
  skb->tstamp = now;
  skb->sequence = lead_sequence;
  state->timer_expiry = nak_rdata_expiry;

  transition(skb, PktState::WaitData);

  return RxResult::Appended;
}

// dumps window state to stdout

void RxWindow::dump() const
{
  ZiLOG(Info, "Zmq.PGM", ([
    id = *tsi, lead = lead_sequence, trail = trail_sequence, commit = commit_lead,
    backoff = nak_backoff_queue.count_(), ncf = wait_ncf_queue.count_(),
    data = wait_data_queue.count_(), lost = lost_count, fragments = fragment_count,
    parity = parity_count, committed = committed_count, bytes = byte_size,
    capacity = max_length(), delivered = msgs_delivered, losses = cumulative_losses
  ](auto &s) {
    s << "Rx window tsi=" << id << " lead=" << lead << " trail=" << trail
      << " commit=" << commit << " backoff=" << backoff << " waitingNCF=" << ncf
      << " waitingData=" << data << " lost=" << lost << " fragments=" << fragments
      << " parity=" << parity << " committed=" << committed << " bytes=" << bytes
      << " capacity=" << capacity << " delivered=" << delivered << " losses=" << losses;
  }));
}

ZtEnumImplNS(PktState);
ZtEnumImplNS(RxResult);

} // namespace Zmq::PGMImpl

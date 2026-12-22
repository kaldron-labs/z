//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM receiver cxn.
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

#include <errno.h>
#include <new>

#include <zof/ZuSpan.hh>
#include <zof/ZuBox.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmRandom.hh>
#include <zof/ZmRef.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMChecksum.hh>
#include <zof/ZmqPGMHistogram.hh>
#include <zof/ZmqPGMMsgVec.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMRxWindow.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMTSI.hh>
#include <zof/ZmqPGMRx.hh>
#include <zof/ZmqPGMCxn.hh>

namespace Zmq::PGMImpl {

//#define RECEIVER_DEBUG
//#define SPM_DEBUG

static bool on_dlr_poll(Cxn *const, Peer *const,
			struct PacketState *const);

// helpers for pgm_peer_t

static inline Time next_nak_rb_expiry(const RxWindow *window)
{
  const struct PacketState *skb;
  const RxWindowState *state;

  ZmAssert(NULL != window);
  ZmAssert(NULL != window->nak_backoff_queue.tailPtr());

  skb = PacketState::fromRepair(window->nak_backoff_queue.tailPtr());
  state = &skb->rxState;
  return state->timer_expiry;
}

static inline Time next_nak_rpt_expiry(const RxWindow *window)
{
  const struct PacketState *skb;
  const RxWindowState *state;

  ZmAssert(NULL != window);
  ZmAssert(NULL != window->wait_ncf_queue.tailPtr());

  skb = PacketState::fromRepair(window->wait_ncf_queue.tailPtr());
  state = &skb->rxState;
  return state->timer_expiry;
}

static inline Time next_nak_rdata_expiry(const RxWindow *window)
{
  const struct PacketState *skb;
  const RxWindowState *state;

  ZmAssert(NULL != window);
  ZmAssert(NULL != window->wait_data_queue.tailPtr());

  skb = PacketState::fromRepair(window->wait_data_queue.tailPtr());
  state = &skb->rxState;
  return state->timer_expiry;
}

// calculate ACK_RB_IVL.
uint32_t Cxn::ack_rb_ivl()
{
  ZmAssert(m_usePgmcc);
  ZmAssert(m_ackBoIvl > 1);

  return 1 + (m_ackBoIvl > 1 ? ZmRand::randInt(m_ackBoIvl - 2) : 0);
}

// calculate NAK_RB_IVL as random time interval 1 - NAK_BO_IVL.
uint32_t Cxn::nak_rb_ivl()
{
  return 1 + ZmRand::randInt(NakBackoff - 2);
}

// mark sequence as recovery failed.

void Cxn::cancel_skb(Peer *peer, const struct PacketState *skb,
		     const Time now)
{
  ZmAssert(NULL != peer);
  ZmAssert(NULL != skb);
  ZmAssert(now >= skb->tstamp);

  ZiLOG(Debug, "Zmq.PGM", ([sequence = skb->sequence](auto &s) {
    s << "Lost data #" << sequence << " due to cancellation.";
  }));

  const uint32_t fail_time = uint32_t(now - skb->tstamp);
  if (!peer->max_fail_time)
    peer->max_fail_time = peer->min_fail_time = fail_time;
  else if (fail_time > peer->max_fail_time)
    peer->max_fail_time = fail_time;
  else if (fail_time < peer->min_fail_time)
    peer->min_fail_time = fail_time;

  peer->window->lost(skb->sequence);
  histogramTime<"Rx.FailTime">(fail_time);

  // mark receiver window for flushing on next recv()
  peer_set_pending(peer);
}

// check whether this receiver is the designated acker for the source

bool Cxn::is_acker(const Peer *peer,
		   const struct PacketState *skb) const
{
  ZiIP acker_nla;

  ZmAssert(NULL != peer);
  ZmAssert(NULL != skb);
  ZmAssert(NULL != skb->pgmccDataOpt);

  acker_nla = readNla(&skb->pgmccDataOpt->opt_nla_afi);
  return (acker_nla == m_localAddr.ip());
}

// is the source holding an acker election

bool PacketState::is_acker_election() const
{
  ZmAssert(NULL != pgmccDataOpt);

  auto ip = readNla(&pgmccDataOpt->opt_nla_afi);
  return ip && ip.wildcard();
}

void Cxn::addAck(Peer *peer, Time expiry)
{
  ZmAssert(!peer->ack_rb_expiry);
  peer->ack_rb_expiry = expiry;
  m_pendingAcks.unshiftNode(static_cast<PeerNode *>(peer));
}

void Cxn::removeAck(Peer *peer)
{
  ZmAssert(peer->ack_rb_expiry);
  m_pendingAcks.delNode(static_cast<PeerNode *>(peer));
  peer->ack_rb_expiry = 0;
}

Peer::~Peer()
{
  delete window;
}

bool PacketState::parseData()
{
  if (wire().length() < sizeof(Data))
    return false;

  dataHeader = static_cast<Data *>(data());
  fragmentOpt = nullptr;
  pgmccDataOpt = nullptr;
  unsigned optionBytes = 0;
  if (pgmHeader->options & PacketFlags::Present()) {
    const bool valid = scanOptions(sizeof(Data), [this](unsigned type, ZuBSpan bytes)
    {
      auto body = const_cast<uint8_t *>(bytes.data());
      switch (type) {
      case Option::Fragment:
	if (bytes.length() < sizeof(OptFragment))
	  return false;
	fragmentOpt = reinterpret_cast<OptFragment *>(body);
	break;
      case Option::PGMCCData:
	if (bytes.length() < sizeof(OptPgmccData))
	  return false;
	pgmccDataOpt = reinterpret_cast<OptPgmccData *>(body);
	break;
      }
      return true;
    }, &optionBytes);
    if (!valid)
      return false;
  }
  pull(sizeof(Data) + optionBytes);
  return true;
}

// Register the receive window and schedule the first SPM request.
Peer *Cxn::addPeer(
  const TSI &id, const ZiSockAddr &src, const ZiSockAddr &dst, Time now)
{
  ZiLOG(Debug, "Zmq.PGM", ([id, src = src.ip(), dst = dst.ip()](auto &s) {
    s << "Adding peer tsi=" << id << " src=" << src << " dst=" << dst;
  }));

  ZmRef<PeerNode> owner = new PeerNode{};
  auto *peer = owner.ptr();
  peer->expiry = now + PeerExpiry;
  peer->tsi = id;
  peer->group_nla = dst.ip();
  peer->local_nla.init(src.ip(), udpPort());
  if (src.type() == ZiIPType::V6)
    peer->local_nla.sin6().sin6_scope_id = src.sin6().sin6_scope_id;

  peer->window = new RxWindow{
    peer->tsi, MaxTPDU, m_windowSize, 0, 0, m_ackCP};
  peer->window->appAllocator = m_appAllocator;
  peer->spmr_expiry = now + SpmrExpiry;

  m_peerIndex->addNode(peer);
  m_peers.unshiftNode(peer);

  m_nextPoll = std::min(m_nextPoll, peer->spmr_expiry);
  return peer;
}

// copy any contiguous buffers in the peer list to the provided
// message vector.
// returns -PGM_SOCK_ENOBUFS if the vector is full, returns -PGM_SOCK_ECONNRESET if
// data loss is detected, returns 0 when all peers flushed.

int Cxn::flush_peers_pending(struct MsgVec **pmsg,
			     const struct MsgVec *const msg_end,
			     // at least pmsg + 1, same object
			     size_t *const bytes_read, // added to, not set
			     unsigned *const data_read)
{
  int retval = 0;

  ZmAssert(NULL != pmsg);
  ZmAssert(NULL != *pmsg);
  ZmAssert(NULL != msg_end);
  ZmAssert(NULL != bytes_read);
  ZmAssert(NULL != data_read);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), pmsg = reinterpret_cast<uintptr_t>(pmsg),
    msg_end = reinterpret_cast<uintptr_t>(msg_end),
    bytes_read = reinterpret_cast<uintptr_t>(bytes_read),
    data_read = reinterpret_cast<uintptr_t>(data_read)
  ](auto &s) {
    s << "flush_peers_pending (cxn:" << ZuBoxed(cxn).hex() << " pmsg:" << ZuBoxed(pmsg).hex()
      << " msg-end:" << ZuBoxed(msg_end).hex() << " bytes-read:" << ZuBoxed(bytes_read).hex()
      << " data-read:" << ZuBoxed(data_read).hex() << ")";
  }));

  while (m_pendingPeers.headPtr()) {
    Peer *peer = m_pendingPeers.headPtr();
    if (peer->last_commit && peer->last_commit < m_lastCommit)
      peer->window->remove_commit();
    auto message = *pmsg;
    const ssize_t peer_bytes = peer->window->readv(pmsg, unsigned(msg_end - *pmsg + 1));

    if (peer->last_cumulative_losses != peer->window->cumulative_losses) {
      m_isReset = true;
      peer->lost_count =
	peer->window->cumulative_losses - peer->last_cumulative_losses;
      peer->last_cumulative_losses = peer->window->cumulative_losses;
    }

    if (peer_bytes >= 0) {
      for (auto out = message; out != *pmsg; ++out)
	out->source = peer->tsi.source();
      if (*pmsg == message + 1 && !peer->window->is_fec_available && message->msgv_len == 1 &&
	  message->msgv_skb[0]->backing) {
	auto packet = message->msgv_skb[0];
	auto offset = static_cast<uint8_t *>(packet->data()) - packet->backing->data();
	auto length = packet->len;
	message->backing = packet->backing;
	peer->window->remove_commit();
	message->backing->skip += offset;
	message->backing->length = length;
	message->msgv_len = 0;
      }
      (*bytes_read) += peer_bytes;
      (*data_read)++;
      peer->last_commit = m_lastCommit;
      if (*pmsg > msg_end) { // commit full
	retval = -ENOBUFS;
	break;
      }
    } else
      peer->last_commit = 0;
    if (ZuUnlikely(m_isReset)) {
      retval = -ECONNRESET;
      break;
    }
    // clear this reference and move to next
    m_pendingPeers.shift();
    peer->pending = false;
  }

  return retval;
}

// edge trigerred has receiver pending events

bool Peer::has_pending()
{
  if (!pending && window->has_event) {
    window->has_event = 0;
    return true;
  }
  return false;
}

// set receiver in pending event queue

void Cxn::peer_set_pending(Peer *const peer)
{
  ZmAssert(NULL != peer);

  if (peer->pending)
    return;
  peer->pending = true;
  m_pendingPeers.unshiftNode(static_cast<PeerNode *>(peer));
}

// SPM indicate start of a session, continued presence of a session, or flushing final packets
// of a session.
//
// returns TRUE on valid packet, FALSE on invalid packet or duplicate SPM sequence number.

bool Cxn::on_spm(Peer *const source, struct PacketState *const skb)
{
  const struct Spm *spm;

  ZmAssert(NULL != source);
  ZmAssert(NULL != skb);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), source = reinterpret_cast<uintptr_t>(source),
    skb = reinterpret_cast<uintptr_t>(skb)
  ](auto &s) {
    s << "on_spm (cxn:" << ZuBoxed(cxn).hex() << " source:" << ZuBoxed(source).hex() << " skb:"
      << ZuBoxed(skb).hex() << ")";
  }));

  if (ZuUnlikely(!skb->verify_spm())) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded invalid SPM.");
    source->cumulative_stats[RxCounter::MalformedSpms]++;
    return false;
  }

  spm = static_cast<Spm *>(skb->data());
  const uint32_t spm_sqn = spm->spm_sqn;

  // check for advancing sequence number, or first SPM
  if (ZuLikely(seqDelta(source->spm_sqn, spm_sqn) <= 0)) {
    // copy NLA for replies
    source->nla.init(readNla(&spm->spm_nla_afi), udpPort());

    // save sequence number
    source->spm_sqn = spm_sqn;

    // update receive window
    const Time nak_rb_expiry = skb->tstamp + nak_rb_ivl();
    const unsigned naks =
      source->window->update(spm->spm_lead, spm->spm_trail, skb->tstamp, nak_rb_expiry);
    if (naks) m_nextPoll = std::min(m_nextPoll, nak_rb_expiry);

    // mark receiver window for flushing on next recv()
    if (source->window->cumulative_losses != source->last_cumulative_losses && !source->pending) {
      m_isReset = true;
      source->lost_count = source->window->cumulative_losses - source->last_cumulative_losses;
      source->last_cumulative_losses = source->window->cumulative_losses;
      peer_set_pending(source);
    }
  } else { // does not advance SPM sequence number
    ZiLOG(Debug, "Zmq.PGM", "Discarded duplicate SPM.");
    source->cumulative_stats[RxCounter::DupSpms]++;
    return false;
  }

  // Check whether the peer can generate parity packets.
  if (skb->pgmHeader->options & PacketFlags::Present()) {
    const unsigned offset = source->nla.type() == ZiIPType::V6 ? sizeof(Spm6) : sizeof(Spm);
    const OptParityPrm *parity = nullptr;
    const bool valid = skb->scanOptions(offset, [&parity](unsigned type, ZuBSpan body)
    {
      if (type != Option::ParityPrm)
	return true;
      if (body.length() < sizeof(OptParityPrm))
	return false;
      parity = reinterpret_cast<const OptParityPrm *>(body.data());
      const uint32_t groupSize = parity->parity_prm_tgs;
      return (parity->opt_reserved & ZmqPGM_PARITY_PRM_MASK) && groupSize >= 2 &&
	groupSize <= 128 && !(groupSize & (groupSize - 1));
    });
    if (!valid) {
      ZiLOG(Debug, "Zmq.PGM", "Discarded malformed SPM.");
      source->cumulative_stats[RxCounter::MalformedSpms]++;
      return false;
    }
    if (parity) {
      source->has_proactive_parity = parity->opt_reserved & ZmqPGM_PARITY_PRM_PRO;
      source->has_ondemand_parity = parity->opt_reserved & ZmqPGM_PARITY_PRM_OND;
      source->is_fec_enabled = 1;
      source->window->update_fec(parity->parity_prm_tgs);
    }
  }

  // either way bump expiration timer
  source->expiry = skb->tstamp + PeerExpiry;
  source->spmr_expiry = 0;
  if (source->spmr_tstamp > 0) {
    histogramTime<"Rx.SpmRequestResponseTime">(skb->tstamp - source->spmr_tstamp);
    source->spmr_tstamp = 0;
  }
  return true;
}

// A peer's multicast NAK suppresses our own request for the same data.
bool Cxn::on_peer_nak(Peer *peer, PacketState *packet)
{
  Nak nak;
  if (!nak.parse(*packet)) {
    ++peer->cumulative_stats[RxCounter::NakErrors];
    return false;
  }
  if (nak.source == m_localAddr.ip() || nak.group != m_membership.addr())
    return false;

  for (unsigned i = 0; i < nak.sequences.len; ++i) {
    auto status = peer->window->confirm(nak.sequences.sqn[i], packet->tstamp,
      packet->tstamp + NakRdata, packet->tstamp + nak_rb_ivl());
    if (status == RxResult::Updated || status == RxResult::Appended)
      ++peer->cumulative_stats[RxCounter::SelectiveNaksSuppressed];
  }

  // mark receiver window for flushing on next recv()
  if (peer->window->cumulative_losses != peer->last_cumulative_losses && !peer->pending) {
    m_isReset = true;
    peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
    peer->last_cumulative_losses = peer->window->cumulative_losses;
    peer_set_pending(peer);
  }
  return true;
}

bool Cxn::on_ncf(Peer *source, PacketState *packet)
{
  Nak nak;
  if (!nak.parse(*packet)) {
    ++source->cumulative_stats[RxCounter::MalformedNcfs];
    return false;
  }
  if (nak.group != m_txGroup.ip()) return false;

  const auto rdata = packet->tstamp + NakRdata;
  const auto backoff = packet->tstamp + nak_rb_ivl();
  for (unsigned i = 0; i < nak.sequences.len; ++i) {
    auto status = source->window->confirm(nak.sequences.sqn[i], packet->tstamp, rdata, backoff);
    if (status == RxResult::Updated || status == RxResult::Appended) {
      m_nextPoll = std::min(m_nextPoll, status == RxResult::Appended ? backoff : rdata);
      ++source->cumulative_stats[RxCounter::SelectiveNaksSuppressed];
    }
  }

  // mark receiver window for flushing on next recv()
  if (source->window->cumulative_losses != source->last_cumulative_losses && !source->pending) {
    m_isReset = true;
    source->lost_count = source->window->cumulative_losses - source->last_cumulative_losses;
    source->last_cumulative_losses = source->window->cumulative_losses;
    peer_set_pending(source);
  }
  return true;
}

// send SPM-request to a new peer, this packet type has no contents
//
// on success, TRUE is returned, if operation would block FALSE is
// returned.

bool Cxn::send_spmr(Peer *const source)
{
  struct Header *header;
  ssize_t sent;

  ZmAssert(NULL != source);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), source = reinterpret_cast<uintptr_t>(source)
  ](auto &s) {
    s << "send_spmr (cxn:" << ZuBoxed(cxn).hex() << " source:" << ZuBoxed(source).hex() << ")";
  }));

  const size_t tpdu_length = sizeof(struct Header);
  auto backing = wireBuffer(tpdu_length);
  if (!backing)
    return false;
  backing->length = tpdu_length;
  header = backing->ptr<Header>();
  header->gsi = source->tsi.gsi;
  // dport & sport reversed communicating upstream
  header->sport = m_dport;
  header->dport = source->tsi.sport;
  header->type = PacketType::SPMR;
  header->options = 0;
  header->tsduLength = 0;
  header->checksum = 0;
  header->checksum = csumFold(csumPartial(backing->cspan()));

  // Each submission has its own link and IP headroom.
  if (auto multicast = wireBuffer(tpdu_length)) {
    multicast->append(backing->cspan());
    ZiSockAddr group{m_membership.addr(), udpPort()};
    send_packet(false, nullptr, false, tpdu_length, group, ZuMv(multicast));
  }

  // send unicast SPMR with regular TTL
  sent = send_packet(false, NULL, false, tpdu_length, source->local_nla, ZuMv(backing));
  if (sent < 0)
    return false;

  m_cumulativeStats[TxCounter::BytesSent] += tpdu_length * 2;
  return true;
}

bool Cxn::send_nak(Peer *source, const Nak &nak, bool parity)
{
  const auto length = nak.length();
  auto backing = wireBuffer(length);
  if (!backing) return false;
  backing->length = length;
  auto header = backing->ptr<Header>();
  header->gsi = source->tsi.gsi;
  header->sport = m_dport;
  header->dport = source->tsi.sport;
  header->type = PacketType::NAK;
  header->tsduLength = 0;
  nak.write(header, parity);
  header->checksum = 0;
  header->checksum = csumFold(csumPartial(backing->cspan()));

  const bool alert = nak.sequences.len == 1;
  if (send_packet(false, nullptr, alert, length, source->nla, ZuMv(backing)) < 0)
    return false;
  if (parity) {
    ++source->cumulative_stats[RxCounter::ParityNakPacketsSent];
    ++source->cumulative_stats[RxCounter::ParityNaksSent];
  } else {
    ++source->cumulative_stats[RxCounter::SelectiveNakPacketsSent];
    source->cumulative_stats[RxCounter::SelectiveNaksSent] += nak.sequences.len;
  }
  return true;
}

// send ACK upstream to source
//
// on success, TRUE is returned.  on error, FALSE is returned.

bool Cxn::send_ack(Peer *const source, const Time now)
{
  size_t tpdu_length;
  struct Header *header;
  struct Ack *ack;
  struct OptHeader *opt_header;
  struct OptLength *opt_len;
  struct OptPgmccFeedback *opt_pgmcc_feedback;
  ssize_t sent;

  ZmAssert(NULL != source);
  ZmAssert(m_usePgmcc);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), source = reinterpret_cast<uintptr_t>(source), now
  ](auto &s) {
    s << "send_ack (cxn:" << ZuBoxed(cxn).hex() << " source:" << ZuBoxed(source).hex()
      << " now:" << now << ")";
  }));

  tpdu_length = sizeof(struct Header) + sizeof(struct Ack) +
    sizeof(struct OptLength) + // includes header
    sizeof(struct OptHeader) + sizeof(struct OptPgmccFeedback);
  if (AF_INET6 == m_family)
    tpdu_length += sizeof(struct Opt6PgmccFeedback) - sizeof(struct OptPgmccFeedback);
  auto backing = wireBuffer(tpdu_length);
  if (!backing)
    return false;
  backing->length = tpdu_length;
  header = backing->ptr<Header>();
  ack = reinterpret_cast<Ack *>(header + 1);
  header->gsi = source->tsi.gsi;

  // dport & sport swap over for an ack
  header->sport = m_dport;
  header->dport = source->tsi.sport;
  header->type = PacketType::ACK;
  header->options = PacketFlags::Present();
  header->tsduLength = 0;

  // ACK
  ack->ack_rx_max = source->window->lead();
  ack->ack_bitmap = source->window->bitmap;

  // OPT_PGMCC_FEEDBACK
  opt_len = reinterpret_cast<OptLength *>(ack + 1);
  opt_len->opt_type = Option::Length;
  opt_len->opt_length = sizeof(struct OptLength);
  opt_len->opt_total_length = sizeof(struct OptLength) + sizeof(struct OptHeader) +
    ((AF_INET6 == m_family) ? sizeof(struct Opt6PgmccFeedback) : sizeof(struct OptPgmccFeedback));
  opt_header = reinterpret_cast<OptHeader *>(opt_len + 1);
  opt_header->opt_reserved = 0;
  opt_header->opt_type = Option::PGMCCFeedback | ZmqPGM_OPT_END;
  opt_header->opt_length = sizeof(struct OptHeader) +
    ((AF_INET6 == m_family) ? sizeof(struct Opt6PgmccFeedback) : sizeof(struct OptPgmccFeedback));
  opt_pgmcc_feedback = reinterpret_cast<OptPgmccFeedback *>(opt_header + 1);
  opt_pgmcc_feedback->opt_reserved = 0;

  const uint32_t t =
    uint32_t(source->ack_last_tstamp + toMS(now - source->last_data_tstamp));
  opt_pgmcc_feedback->opt_tstamp = t;
  writeNla(m_localAddr.ip(), &opt_pgmcc_feedback->opt_nla_afi);
  opt_pgmcc_feedback->opt_loss_rate = uint16_t(source->window->data_loss);

  header->checksum = 0;
  header->checksum = csumFold(csumPartial(backing->cspan()));

  sent = send_packet(false,	  // not rate limited
		     NULL, false, // regular cxn
		     tpdu_length, source->nla, ZuMv(backing));
  if (sent < 0)
    return false;

  source->cumulative_stats[RxCounter::AcksSent]++;
  return true;
}

// check all receiver windows for ACKer elections, on expiration send an ACK.
//
// returns TRUE on success, returns FALSE if operation would block.

bool Cxn::ack_rb_state(Peer *peer, const Time now)
{
  ZmAssert(peer && peer->window && m_usePgmcc);
  if (!peer->ack_rb_expiry || now < peer->ack_rb_expiry)
    return true;
  removeAck(peer);
  if (!peer->nla)
    return true;
  ZmAssert(!peer->nla.ip().wildcard());
  return send_ack(peer, now);
}

// check all receiver windows for packets in BACK-OFF_STATE, on expiration send a NAK.
// update cxn::next_nak_rb_timestamp for next expiration time.
//
// peer object is locked before entry.
//
// returns TRUE on success, returns FALSE if operation would block.

bool Cxn::nak_rb_state(Peer *peer, const Time now)
{
  RepairQueue *nak_backoff_queue;
  unsigned dropped_invalid = 0;

  ZmAssert(NULL != peer);
  ZmAssert(NULL != peer->window);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), peer = reinterpret_cast<uintptr_t>(peer), now
  ](auto &s) {
    s << "nak_rb_state (cxn:" << ZuBoxed(cxn).hex() << " peer:" << ZuBoxed(peer).hex()
      << " now:" << now << ")";
  }));

  // send all NAKs first, lack of data is blocking contiguous processing and its
  // better to get the notification out a.s.a.p. even though it might be waiting
  // in a kernel queue.
  //
  // alternative: after each packet check for incoming data and return to the
  // event loop.  bias for shorter loops as retry count increases.
  nak_backoff_queue = &peer->window->nak_backoff_queue;
  if (NULL == nak_backoff_queue->tailPtr()) {
    ZmAssert(NULL == nak_backoff_queue->headPtr());
    ZiLOG(Debug, "Zmq.PGM", "Backoff queue is empty in nak_rb_state.");
    return true;
  } else {
    ZmAssert(NULL != nak_backoff_queue->headPtr());
  }

  // have not learned this peers NLA
  const bool is_valid_nla = bool(peer->nla);

  // TODO: process BOTH selective and parity NAKs?

  // calculate current transmission group for parity enabled peers
  if (peer->has_ondemand_parity) {
    const uint32_t tg_sqn_mask = 0xffffffff << peer->window->tg_sqn_shift;

    // NAKs only generated previous to current transmission group
    const uint32_t current_tg_sqn = peer->window->lead() & tg_sqn_mask;

    uint32_t nak_tg_sqn = 0;
    uint32_t nak_pkt_cnt = 0;

    // parity NAK generation

    for (RepairQueue::Node *it = nak_backoff_queue->tailPtr(), *prev = it->prev; NULL != it;
	 it = prev) {
      struct PacketState *skb = PacketState::fromRepair(it);
      RxWindowState *state = &skb->rxState;

      prev = it->prev;

      // check this packet for state expiration
      if (now >= state->timer_expiry) {
	if (ZuUnlikely(!is_valid_nla)) {
	  dropped_invalid++;
	  peer->window->lost(skb->sequence);
	  // mark receiver window for flushing on next recv()
	  peer_set_pending(peer);
	  continue;
	}

	// TODO: parity nak lists
	const uint32_t tg_sqn = skb->sequence & tg_sqn_mask;
	if ((nak_pkt_cnt && tg_sqn == nak_tg_sqn) || (!nak_pkt_cnt && tg_sqn != current_tg_sqn)) {
	  peer->window->set_state(skb, PktState::WaitNCF);

	  if (!nak_pkt_cnt++)
	    nak_tg_sqn = tg_sqn;
	  state->nak_transmit_count++;

#ifdef ZmqPGM_ABSOLUTE_EXPIRY
	  state->timer_expiry += NakRepeat;
	  while (now >= state->timer_expiry) {
	    state->timer_expiry += NakRepeat;
	    state->ncf_retry_count++;
	  }
#else
	  state->timer_expiry = now + NakRepeat;
#endif
	  m_nextPoll = std::min(m_nextPoll, state->timer_expiry);
	} else { // different transmission group
	  break;
	}
      } else { // packet expires some time later
	break;
      }
    }

    if (nak_pkt_cnt) {
      Nak nak{peer->nla.ip(), peer->group_nla, {1, {nak_tg_sqn | (nak_pkt_cnt - 1)}}};
      if (!send_nak(peer, nak, true)) return false;
    }
  } else {
    Nak nak{peer->nla.ip(), peer->group_nla, {}};
    auto &nak_list = nak.sequences;

    // select NAK generation

    for (RepairQueue::Node *it = nak_backoff_queue->tailPtr(), *prev = it->prev; NULL != it;
	 it = prev) {
      struct PacketState *skb = PacketState::fromRepair(it);
      RxWindowState *state = &skb->rxState;

      prev = it->prev;

      // check this packet for state expiration
      if (now >= state->timer_expiry) {
	if (ZuUnlikely(!is_valid_nla)) {
	  dropped_invalid++;
	  peer->window->lost(skb->sequence);
	  // mark receiver window for flushing on next recv()
	  peer_set_pending(peer);
	  continue;
	}

	peer->window->set_state(skb, PktState::WaitNCF);
	nak_list.sqn[nak_list.len++] = skb->sequence;
	state->nak_transmit_count++;

// we have two options here, calculate the expiry time in the new state relative to the current
// state execution time, skipping missed expirations due to delay in state processing, or base
// from the actual current time.
#ifdef ZmqPGM_ABSOLUTE_EXPIRY
	state->timer_expiry += NakRepeat;
	while (now >= state->timer_expiry) {
	  state->timer_expiry += NakRepeat;
	  state->ncf_retry_count++;
	}
#else
	state->timer_expiry = now + NakRepeat;
	ZiLOG(Debug, "Zmq.PGM", ([
	  seconds = toSecsF(state->timer_expiry - now)
	](auto &s) {
	  s << "nak_rpt_expiry in " << seconds << " seconds.";
	}));
#endif
	m_nextPoll = std::min(m_nextPoll, state->timer_expiry);
	if (nak_list.len == std::size(nak_list.sqn)) {
	  if (m_canSendNak && !send_nak(peer, nak))
	    return false;
	  nak_list.len = 0;
	}
      } else { // packet expires some time later
	break;
      }
    }

    if (m_canSendNak && nak_list.len && !send_nak(peer, nak))
      return false;
  }

  if (ZuUnlikely(dropped_invalid)) {
    ZiLOG(Debug, "Zmq.PGM", ([dropped_invalid](auto &s) {
      s << "Dropped " << dropped_invalid << " messages due to invalid NLA.";
    }));

    // mark receiver window for flushing on next recv()
    if (peer->window->cumulative_losses != peer->last_cumulative_losses && !peer->pending) {
      m_isReset = true;
      peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
      peer->last_cumulative_losses = peer->window->cumulative_losses;
      peer_set_pending(peer);
    }
  }

  if (nak_backoff_queue->count_() == 0) {
    ZmAssert(nak_backoff_queue->headPtr() == NULL);
    ZmAssert(nak_backoff_queue->tailPtr() == NULL);
  } else {
    ZmAssert(nak_backoff_queue->headPtr() != NULL);
    ZmAssert(nak_backoff_queue->tailPtr() != NULL);
  }

  if (nak_backoff_queue->tailPtr()) {
    ZiLOG(Debug, "Zmq.PGM", ([
      seconds = toSecsF(next_nak_rb_expiry(peer->window) - now)
    ](auto &s) {
      s << "Next expiry set in " << seconds << " seconds.";
    }));
  } else {
    ZiLOG(Debug, "Zmq.PGM", "NAK backoff queue empty.");
  }
  return true;
}

// check this peer for NAK state timers, uses the tail of each queue for the nearest
// timer execution.
//
// returns TRUE on complete sweep, returns FALSE if operation would block.

bool Cxn::check_peer_state(const Time now)
{
  ZiLOG(Debug, "Zmq.PGM", ([cxn = reinterpret_cast<uintptr_t>(this), now](auto &s) {
    s << "check_peer_state (cxn:" << ZuBoxed(cxn).hex() << " now:" << now << ")";
  }));

  for (auto *node = m_peers.headPtr(); node;) {
    auto *peer = static_cast<Peer *>(node);
    node = static_cast<PeerOrder::Node::Ext *>(node)->next;

    if (peer->spmr_expiry) {
      if (now >= peer->spmr_expiry) {
	if (m_canSendNak) {
	  if (!send_spmr(peer)) {
	    return false;
	  }
	  peer->spmr_tstamp = now;
	}
	peer->spmr_expiry = 0;
      }
    }

    if (peer->ack_rb_expiry) {
      ZmAssert(m_usePgmcc);

      if (now >= peer->ack_rb_expiry)
	if (!ack_rb_state(peer, now)) {
	  return false;
	}
    }

    if (peer->window->nak_backoff_queue.tailPtr()) {
      if (now >= next_nak_rb_expiry(peer->window))
	if (!nak_rb_state(peer, now)) {
	  return false;
	}
    }

    if (peer->window->wait_ncf_queue.tailPtr()) {
      if (now >= next_nak_rpt_expiry(peer->window))
	nak_rpt_state(peer, now);
    }

    if (peer->window->wait_data_queue.tailPtr()) {
      if (now >= next_nak_rdata_expiry(peer->window))
	nak_rdata_state(peer, now);
    }

    // expired, remove from hash table and linked list
    if (now >= peer->expiry) {
      if (peer->pending) {
	ZiLOG(Debug, "Zmq.PGM", ([id = peer->tsi](auto &s) {
	  s << "Peer expiration postponed due to committing data, tsi " << id;
	}));
	peer->expiry += PeerExpiry;
      } else if (peer->window->committed_count) {
	ZiLOG(Debug, "Zmq.PGM", ([id = peer->tsi](auto &s) {
	  s << "Peer expiration postponed due to committed data, tsi " << id;
	}));
	peer->expiry += PeerExpiry;
      } else {
	ZiLOG(Debug, "Zmq.PGM", ([id = peer->tsi](auto &s) {
	  s << "Peer expired, tsi " << id;
	}));
	unlinkPeer(peer);
      }
    }
  }

  return true;
}

void Cxn::unlinkPeer(Peer *peer)
{
  auto *node = static_cast<PeerNode *>(peer);
  if (peer->pending) {
    m_pendingPeers.delNode(node);
    peer->pending = false;
  }
  if (peer->ack_rb_expiry)
    removeAck(peer);
  m_peers.delNode(node);
  if (m_lastPeer == peer)
    m_lastPeer = nullptr;

  m_peerIndex->delNode(node);

}

Time Cxn::min_receiver_expiry(Time expiration)
{
  for (auto *node = m_peers.headPtr(); node;) {
    auto *peer = static_cast<Peer *>(node);
    node = static_cast<PeerOrder::Node::Ext *>(node)->next;

    expiration = std::min(expiration, peer->expiry);
    if (peer->spmr_expiry) {
      if (expiration >= peer->spmr_expiry)
	expiration = peer->spmr_expiry;
    }

    if (peer->ack_rb_expiry) {
      ZmAssert(m_usePgmcc);
      if (expiration >= peer->ack_rb_expiry)
	expiration = peer->ack_rb_expiry;
    }

    if (peer->window->nak_backoff_queue.tailPtr()) {
      if (expiration >= next_nak_rb_expiry(peer->window))
	expiration = next_nak_rb_expiry(peer->window);
    }

    if (peer->window->wait_ncf_queue.tailPtr()) {
      if (expiration >= next_nak_rpt_expiry(peer->window))
	expiration = next_nak_rpt_expiry(peer->window);
    }

    if (peer->window->wait_data_queue.tailPtr()) {
      if (expiration >= next_nak_rdata_expiry(peer->window))
	expiration = next_nak_rdata_expiry(peer->window);
    }
  }

  return expiration;
}

// check WAIT_NCF_STATE, on expiration move back to BACK-OFF_STATE, on exceeding NAK_NCF_RETRIES
// cancel the sequence number.

void Cxn::nak_rpt_state(Peer *peer, const Time now)
{
  RepairQueue *wait_ncf_queue;
  unsigned dropped_invalid = 0;
  unsigned dropped = 0;

  ZmAssert(NULL != peer);
  ZmAssert(NULL != peer->window);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), peer = reinterpret_cast<uintptr_t>(peer), now
  ](auto &s) {
    s << "nak_rpt_state (cxn:" << ZuBoxed(cxn).hex() << " peer:" << ZuBoxed(peer).hex()
      << " now:" << now << ")";
  }));

  wait_ncf_queue = &peer->window->wait_ncf_queue;

  // have not learned this peers NLA
  const bool is_valid_nla = bool(peer->nla);

  for (RepairQueue::Node *it = wait_ncf_queue->tailPtr(), *prev = it->prev; NULL != it;
       it = prev) {
    struct PacketState *skb = PacketState::fromRepair(it);
    ZmAssert(NULL != skb);
    RxWindowState *state = &skb->rxState;

    prev = it->prev;

    // check this packet for state expiration
    if (now >= state->timer_expiry) {
      if (ZuUnlikely(!is_valid_nla)) {
	dropped_invalid++;
	peer->window->lost(skb->sequence);
	// mark receiver window for flushing on next recv()
	peer_set_pending(peer);
	continue;
      }

      if (++state->ncf_retry_count >= NakNcfRetries) {
	dropped++;
	cancel_skb(peer, skb, now);
	peer->cumulative_stats[RxCounter::NaksFailedNcfRetriesExceeded]++;
      } else {
	// retry
	//				state->timer_expiry += nak_rb_ivl(cxn);
	state->timer_expiry = now + nak_rb_ivl();
	peer->window->set_state(skb, PktState::BackOff);
	ZiLOG(Debug, "Zmq.PGM", ([
	  sequence = skb->sequence, ncf_retry_count = unsigned(state->ncf_retry_count),
	  nak_ncf_retries = unsigned(NakNcfRetries)
	](auto &s) {
	  s << "NCF retry #" << sequence << " attempt " << ncf_retry_count << "/"
	    << nak_ncf_retries << ".";
	}));
      }
    } else {
      // packet expires some time later
      ZiLOG(Debug, "Zmq.PGM", ([
	sequence = skb->sequence, seconds = toSecsF(state->timer_expiry - now)
      ](auto &s) {
	s << "NCF retry #" << sequence << " is delayed " << seconds << " seconds.";
      }));
      break;
    }
  }

  if (wait_ncf_queue->count_() == 0) {
    ZmAssert(wait_ncf_queue->headPtr() == NULL);
    ZmAssert(wait_ncf_queue->tailPtr() == NULL);
  } else {
    ZmAssert(wait_ncf_queue->headPtr() != NULL);
    ZmAssert(wait_ncf_queue->tailPtr() != NULL);
  }

  if (ZuUnlikely(dropped_invalid)) {
    ZiLOG(Debug, "Zmq.PGM", ([dropped_invalid](auto &s) {
      s << "Dropped " << dropped_invalid << " messages due to invalid NLA.";
    }));
  }

  if (ZuUnlikely(dropped)) {
    ZiLOG(Debug, "Zmq.PGM", ([
      dropped, windowLength = peer->window->length(),
      backoff = peer->window->nak_backoff_queue.count_(),
      ncf = peer->window->wait_ncf_queue.count_(),
      data = peer->window->wait_data_queue.count_(), lost_count = peer->window->lost_count,
      fragment_count = peer->window->fragment_count
    ](auto &s) {
      s << "Dropped " << dropped << " messages due to ncf cancellation, rxw_sqns "
	<< windowLength << " bo " << backoff << " ncf " << ncf << " wd " << data
	<< " lost " << lost_count << " frag " << fragment_count;
    }));
  }

  // mark receiver window for flushing on next recv()
  if (ZuUnlikely(
	peer->window->cumulative_losses != peer->last_cumulative_losses && !peer->pending)) {
    m_isReset = true;
    peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
    peer->last_cumulative_losses = peer->window->cumulative_losses;
    peer_set_pending(peer);
  }

  if (wait_ncf_queue->tailPtr()) {
    if (next_nak_rpt_expiry(peer->window) > now) {
      ZiLOG(Debug, "Zmq.PGM", ([
	seconds = toSecsF(next_nak_rpt_expiry(peer->window) - now)
      ](auto &s) {
	s << "Next expiry set in " << seconds << " seconds.";
      }));
    } else {
      ZiLOG(Debug, "Zmq.PGM", ([
	seconds = toSecsF(now - next_nak_rpt_expiry(peer->window))
      ](auto &s) {
	s << "Next expiry set in -" << seconds << " seconds.";
      }));
    }
  } else {
    ZiLOG(Debug, "Zmq.PGM", "Wait ncf queue empty.");
  }
}

// check WAIT_DATA_STATE, on expiration move back to BACK-OFF_STATE, on exceeding NAK_DATA_RETRIES
// canel the sequence number.

void Cxn::nak_rdata_state(Peer *peer, const Time now)
{
  RepairQueue *wait_data_queue;
  unsigned dropped_invalid = 0;
  unsigned dropped = 0;

  ZmAssert(NULL != peer);
  ZmAssert(NULL != peer->window);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), peer = reinterpret_cast<uintptr_t>(peer), now
  ](auto &s) {
    s << "nak_rdata_state (cxn:" << ZuBoxed(cxn).hex() << " peer:" << ZuBoxed(peer).hex()
      << " now:" << now << ")";
  }));

  wait_data_queue = &peer->window->wait_data_queue;

  // have not learned this peers NLA
  const bool is_valid_nla = bool(peer->nla);

  for (RepairQueue::Node *it = wait_data_queue->tailPtr(), *prev = it->prev; NULL != it;
       it = prev) {
    struct PacketState *rdata_skb = PacketState::fromRepair(it);
    ZmAssert(NULL != rdata_skb);
    RxWindowState *rdata_state = &rdata_skb->rxState;

    prev = it->prev;

    // check this packet for state expiration
    if (now >= rdata_state->timer_expiry) {
      if (ZuUnlikely(!is_valid_nla)) {
	dropped_invalid++;
	peer->window->lost(rdata_skb->sequence);
	// mark receiver window for flushing on next recv()
	peer_set_pending(peer);
	continue;
      }

      if (++rdata_state->data_retry_count >= NakDataRetries) {
	dropped++;
	cancel_skb(peer, rdata_skb, now);
	++peer->cumulative_stats[RxCounter::NaksFailedDataRetriesExceeded];
	continue;
      }

      //			rdata_state->timer_expiry += nak_rb_ivl(cxn);
      rdata_state->timer_expiry = now + nak_rb_ivl();
      peer->window->set_state(rdata_skb, PktState::BackOff);

      // retry back to back-off state
      ZiLOG(Debug, "Zmq.PGM", ([
	sequence = rdata_skb->sequence,
	data_retry_count = unsigned(rdata_state->data_retry_count),
	nak_data_retries = unsigned(NakDataRetries)
      ](auto &s) {
	s << "Data retry #" << sequence << " attempt " << data_retry_count << "/"
	  << nak_data_retries << ".";
      }));
    } else { // packet expires some time later
      break;
    }
  }

  if (wait_data_queue->count_() == 0) {
    ZmAssert(NULL == wait_data_queue->headPtr());
    ZmAssert(NULL == wait_data_queue->tailPtr());
  } else {
    ZmAssert(NULL != wait_data_queue->headPtr());
    ZmAssert(NULL != wait_data_queue->tailPtr());
  }

  if (ZuUnlikely(dropped_invalid)) {
    ZiLOG(Debug, "Zmq.PGM", ([dropped_invalid](auto &s) {
      s << "Dropped " << dropped_invalid << " messages due to invalid NLA.";
    }));
  }

  if (ZuUnlikely(dropped)) {
    ZiLOG(Debug, "Zmq.PGM", ([dropped](auto &s) {
      s << "Dropped " << dropped << " messages due to data cancellation.";
    }));
  }

  // mark receiver window for flushing on next recv()
  if (ZuUnlikely(
	peer->window->cumulative_losses != peer->last_cumulative_losses && !peer->pending)) {
    m_isReset = true;
    peer->lost_count = peer->window->cumulative_losses - peer->last_cumulative_losses;
    peer->last_cumulative_losses = peer->window->cumulative_losses;
    peer_set_pending(peer);
  }

  if (peer->window->wait_data_queue.tailPtr()) {
    ZiLOG(Debug, "Zmq.PGM", ([
      seconds = toSecsF(next_nak_rdata_expiry(peer->window) - now)
    ](auto &s) {
      s << "Next expiry set in " << seconds << " seconds.";
    }));
  } else {
    ZiLOG(Debug, "Zmq.PGM", "Wait data queue empty.");
  }
}

// ODATA or RDATA packet with any of the following options:
//
// OPT_FRAGMENT - this TPDU part of a larger APDU.
//
// Ownership of skb is taken and must be passed to the receive window or destroyed.
//
// returns TRUE is skb has been replaced, FALSE is remains unchanged and can be recycled.

bool Cxn::on_data(Peer *const source, struct PacketState *const skb)
{
  unsigned msg_count = 0;
  Time ack_rb_expiry = 0;
  bool flush_naks = false;

  ZmAssert(NULL != source);
  ZmAssert(NULL != skb);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), source = reinterpret_cast<uintptr_t>(source),
    skb = reinterpret_cast<uintptr_t>(skb)
  ](auto &s) {
    s << "on_data (cxn:" << ZuBoxed(cxn).hex() << " source:" << ZuBoxed(source).hex()
      << " skb:" << ZuBoxed(skb).hex() << ")";
  }));

  const Time nak_rb_expiry = skb->tstamp + nak_rb_ivl();
  const uint_fast16_t tsdu_length = skb->pgmHeader->tsduLength;

  if (!skb->parseData()) {
    source->cumulative_stats[RxCounter::MalformedOdata]++;
    return false;
  }

  if (m_usePgmcc && skb->pgmccDataOpt && !source->ack_rb_expiry)
    ack_rb_expiry = skb->tstamp + ack_rb_ivl();

  const int add_status = source->window->add(skb, skb->tstamp, nak_rb_expiry);

  // skb reference is now invalid
  switch (add_status) {
  case RxResult::Missing:
    flush_naks = true;
    // fall through
  case RxResult::Inserted:
  case RxResult::Appended:
    msg_count++;
    break;

  case RxResult::Duplicate:
    source->cumulative_stats[RxCounter::DupDatas]++;
    goto discarded;

  case RxResult::Malformed:
    source->cumulative_stats[RxCounter::MalformedOdata]++;
    // fall through
  case RxResult::Bounds:
discarded:
    return false;

  default:
    ZmAssert(false);
    break;
  }

  // valid data
  histogramCount<"Rx.DataBytesReceived">(tsdu_length);
  source->cumulative_stats[RxCounter::DataBytesReceived] += tsdu_length;
  source->cumulative_stats[RxCounter::DataMsgsReceived] += msg_count;

  // congestion control
  if (0 != ack_rb_expiry) {
    // save source timestamp and local timestamp for RTT calculation
    source->ack_last_tstamp = skb->pgmccDataOpt->opt_tstamp;
    source->last_data_tstamp = skb->tstamp;
    if (is_acker(source, skb)) {
      if (ZuUnlikely(source->nla.ip().wildcard())) {
	ZiLOG(Debug, "Zmq.PGM", "Unable to send ACK due to unknown NLA.");
      } else if (ZuUnlikely(!send_ack(source, skb->tstamp))) {
	ZiLOG(Debug, "Zmq.PGM", "send_ack failed");
      }
      ack_rb_expiry = 0;
    } else if (skb->is_acker_election()) {
      ZiLOG(Debug, "Zmq.PGM", "ACKer election.");
      addAck(source, ack_rb_expiry);
    } else if (source->ack_rb_expiry) {
      // purge ACK backoff queue as host is not elected ACKer
      removeAck(source);
      ack_rb_expiry = 0;
    } else {
      // no election, not the elected ACKer, no outstanding ACKs
      ack_rb_expiry = 0;
    }
  }

  if (flush_naks || 0 != ack_rb_expiry) {
    if (flush_naks && m_nextPoll > nak_rb_expiry)
      m_nextPoll = nak_rb_expiry;
    if (0 != ack_rb_expiry && m_nextPoll > ack_rb_expiry)
      m_nextPoll = ack_rb_expiry;
  }
  return true;
}

// POLLs are generated by PGM Parents (Sources or Network Elements).
//
// returns TRUE on valid packet, FALSE on invalid packet.

bool Cxn::on_poll(Peer *const source, struct PacketState *const skb)
{
  struct Poll *poll4;
  struct Poll6 *poll6;
  uint32_t poll_rand;

  ZmAssert(NULL != source);
  ZmAssert(NULL != skb);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), source = reinterpret_cast<uintptr_t>(source),
    skb = reinterpret_cast<uintptr_t>(skb)
  ](auto &s) {
    s << "on_poll (cxn:" << ZuBoxed(cxn).hex() << " source:" << ZuBoxed(source).hex()
      << " skb:" << ZuBoxed(skb).hex() << ")";
  }));

  if (ZuUnlikely(!skb->verify_poll())) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded invalid POLL.");
    return false;
  }

  poll4 = static_cast<Poll *>(skb->data());
  poll6 = static_cast<Poll6 *>(skb->data());
  memcpy(&poll_rand, (AFI_IP6 == poll4->poll_nla_afi) ? poll6->poll6_rand : poll4->poll_rand,
	 sizeof(poll_rand));
  const uint32_t poll_mask = (AFI_IP6 == poll4->poll_nla_afi) ? poll6->poll6_mask :
								poll4->poll_mask;

  // Check for probability match
  if (poll_mask && (m_randNodeId & poll_mask) != poll_rand) {
    // discard early
    return false;
  }

  // scoped per path nla
  // TODO: manage list of pollers per peer
  const uint32_t poll_sqn = poll4->poll_sqn;
  const uint16_t poll_round = poll4->poll_round;

  // Check for new poll round
  if (poll_round && poll_sqn != source->last_poll_sqn) {
    return false;
  }

  // save sequence and round of valid poll
  source->last_poll_sqn = poll_sqn;
  source->last_poll_round = poll_round;

  const uint16_t poll_s_type = poll4->poll_s_type;

  // Check poll type
  switch (poll_s_type) {
  case ZmqPGM_POLL_GENERAL:
    return on_general_poll(source, skb);

  case ZmqPGM_POLL_DLR:
    return on_dlr_poll(this, source, skb);

  default:
    // unknown sub-type, discard
    break;
  }

  return false;
}

// Used to count PGM children

bool Cxn::on_general_poll(Peer *const source,
			  struct PacketState *const skb)
{
  struct Poll *poll4 = static_cast<Poll *>(skb->data());
  struct Poll6 *poll6 = static_cast<Poll6 *>(skb->data());

  // TODO: cancel any pending poll-response

  // defer response based on provided back-off interval
  const uint32_t poll_bo_ivl = (AFI_IP6 == poll4->poll_nla_afi) ? poll6->poll6_bo_ivl :
								  poll4->poll_bo_ivl;
  source->polr_expiry = skb->tstamp + (poll_bo_ivl ? ZmRand::randInt(poll_bo_ivl - 1) : 0);
  source->poll_nla = readNla(&poll4->poll_nla_afi);
  // TODO: schedule poll-response

  return true;
}

// Used to count off-tree DLRs

static bool on_dlr_poll(Cxn *const cxn, Peer *const source,
			struct PacketState *const skb)
{
  // we are not a DLR
  return false;
}

ZtEnumImplNS(RxCounter);

} // namespace Zmq::PGMImpl

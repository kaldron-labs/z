//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM source cxn.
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

#include <zof/ZuBox.hh>

#include <zof/ZmAssert.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMChecksum.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMRx.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMFixed.hh>
#include <zof/ZmqPGMCxn.hh>

namespace Zmq::PGMImpl {

size_t Cxn::source_max_tsdu(const bool can_fragment) const
{
  size_t max_tsdu = can_fragment ? m_maxFragment : m_maxTSDU;
  if (m_useVarPktlen) // OPT_VAR_PKT_LEN
    max_tsdu -= sizeof(uint16_t);
  return max_tsdu;
}

bool Cxn::schedule_proactive_nak(uint32_t group)
{
  return m_window.requestRepair(group | m_rsProactiveH, true);
}

bool Cxn::on_deferred_nak()
{
  return m_window.repair([this](ZuBSpan bytes, uint32_t checksum) {
    return send_rdata(bytes, checksum);
  });
}

// SPMR indicates if multicast to cancel own SPMR, or unicast to send SPM.
//
// rate limited to 1/IHB_MIN per TSI (13.4).
//
// if SPMR was valid, returns TRUE, if invalid returns FALSE.

bool Cxn::on_spmr(Peer *const peer, // maybe NULL if cxn is source
		  struct PacketState *const skb)
{
  ZmAssert(NULL != skb);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), peer = reinterpret_cast<uintptr_t>(peer),
    skb = reinterpret_cast<uintptr_t>(skb)
  ](auto &s) {
    s << "on_spmr (cxn:" << ZuBoxed(cxn).hex() << " peer:" << ZuBoxed(peer).hex() << " skb:"
      << ZuBoxed(skb).hex() << ")";
  }));

  if (ZuUnlikely(!skb->verify_spmr())) {
    ZiLOG(Debug, "Zmq.PGM", "Malformed SPMR rejected.");
    return false;
  }

  if (!peer) {
    const bool send_status = send_spm(0);
    if (ZuUnlikely(!send_status)) {
      ZiLOG(Debug, "Zmq.PGM", "Failed to send SPM on SPM-Request.");
    }
  } else {
    ZiLOG(Debug, "Zmq.PGM", "Suppressing SPMR due to peer multicast SPMR.");
    peer->spmr_expiry = 0;
  }
  return true;
}

// Process opt_pgmcc_feedback PGM option that ships attached to ACK or NAK.
// Contents use to elect best ACKer.
//
// returns TRUE if peer is the elected ACKer.

bool Cxn::on_opt_pgmcc_feedback(const struct PacketState *const skb,
				const struct OptPgmccFeedback *opt_pgmcc_feedback)
{
  ZiIP peer_nla;

  ZmAssert(NULL != skb);
  ZmAssert(NULL != opt_pgmcc_feedback);

  const uint32_t opt_tstamp = opt_pgmcc_feedback->opt_tstamp;
  const uint16_t opt_loss_rate = opt_pgmcc_feedback->opt_loss_rate;

  const uint32_t rtt = uint32_t(toMS(skb->tstamp) - opt_tstamp);
  const uint64_t peer_loss = rtt * rtt * opt_loss_rate;

  peer_nla = readNla(&opt_pgmcc_feedback->opt_nla_afi);

  // ACKer elections
  if (ZuUnlikely(m_ackerNla.wildcard())) {
    ZiLOG(Debug, "Zmq.PGM", "Elected first ACKer");
    m_ackerNla = peer_nla;
  } else if (
    peer_loss > m_ackerLoss &&
    peer_nla != m_ackerNla) {
    ZiLOG(Debug, "Zmq.PGM", "Elected new ACKer");
    m_ackerNla = peer_nla;
  }

  // update ACKer state
  if (peer_nla == m_ackerNla) {
    m_ackerLoss = peer_loss;
    return true;
  }

  return false;
}

// Confirm the entire request now and defer repairs to the receive loop.
bool Cxn::on_nak(PacketState *packet)
{
  const bool parity = packet->pgmHeader->options & PacketFlags::Parity();
  if (parity) {
    ++m_cumulativeStats[TxCounter::ParityNaksReceived];
    if (!m_useOndemandParity) {
      ZiLOG(Debug, "Zmq.PGM", "On-demand parity is disabled");
      ++m_cumulativeStats[TxCounter::MalformedNaks];
      return false;
    }
  } else {
    ++m_cumulativeStats[TxCounter::SelectiveNaksReceived];
  }

  Nak nak;
  if (!nak.parse(*packet) || nak.source != m_localAddr.ip() || nak.group != m_txGroup.ip()) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded invalid or misdirected NAK");
    ++m_cumulativeStats[TxCounter::MalformedNaks];
    return false;
  }

  send_ncf(nak, parity);
  for (unsigned i = 0; i < nak.sequences.len; ++i)
    m_window.requestRepair(nak.sequences.sqn[i], parity);
  return true;
}

bool Cxn::on_nnak(PacketState *packet)
{
  ++m_cumulativeStats[TxCounter::SelectiveNnakPacketsReceived];
  Nak nak;
  if (!nak.parse(*packet) || nak.source != m_localAddr.ip() || nak.group != m_txGroup.ip()) {
    ++m_cumulativeStats[TxCounter::NnakErrors];
    return false;
  }
  m_cumulativeStats[TxCounter::SelectiveNnaksReceived] += nak.sequences.len;
  return true;
}

// ACK, sent upstream by one selected ACKER for congestion control feedback.
//
// if ACK is valid, returns TRUE.  on error, FALSE is returned.

bool Cxn::on_ack(struct PacketState *const skb)
{
  const struct Ack *ack;
  bool is_acker = false;
  uint32_t ack_bitmap;
  unsigned new_acks;

  ZmAssert(NULL != skb);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb)
  ](auto &s) {
    s << "on_ack (cxn:" << ZuBoxed(cxn).hex() << " skb:" << ZuBoxed(skb).hex() << ")";
  }));

  m_cumulativeStats[TxCounter::AckPacketsReceived]++;

  if (ZuUnlikely(!skb->verify_ack())) {
    m_cumulativeStats[TxCounter::AckErrors]++;
    return false;
  }

  if (!m_usePgmcc)
    return false;

  ack = static_cast<Ack *>(skb->data());

  // check PGMCC feedback option for new elections
  if (skb->pgmHeader->options & PacketFlags::Present()) {
    const struct OptHeader *opt_header;
    const struct OptLength *opt_len;

    opt_len = reinterpret_cast<const OptLength *>(ack + 1);
    if (ZuUnlikely(opt_len->opt_type != Option::Length)) {
      ZiLOG(Debug, "Zmq.PGM", "Malformed ACK rejected.");
      return false;
    }
    if (ZuUnlikely(opt_len->opt_length != sizeof(struct OptLength))) {
      ZiLOG(Debug, "Zmq.PGM", "Malformed ACK rejected.");
      return false;
    }
    opt_header = reinterpret_cast<const OptHeader *>(opt_len);
    do {
      opt_header = reinterpret_cast<const OptHeader *>(
	reinterpret_cast<const uint8_t *>(opt_header) + opt_header->opt_length);
      if ((opt_header->opt_type & ZmqPGM_OPT_MASK) == Option::PGMCCFeedback) {
	const struct OptPgmccFeedback *opt_pgmcc_feedback =
	  reinterpret_cast<const OptPgmccFeedback *>(opt_header + 1);
	is_acker = on_opt_pgmcc_feedback(skb, opt_pgmcc_feedback);
	break; // ignore other options
      }
    } while (!(opt_header->opt_type & ZmqPGM_OPT_END));
  }

  // ignore ACKs from other receivers or sessions
  if (!is_acker)
    return true;

  // count new ACK sequences
  const uint32_t ack_rx_max = ack->ack_rx_max;
  const int32_t delta = ack_rx_max - m_ackRxMax;
  // ignore older ACKs when multiple active ACKers
  if (seqDelta(m_ackRxMax, ack_rx_max) < 0)
    m_ackRxMax = ack_rx_max;
  ack_bitmap = ack->ack_bitmap;
  if (delta > 32)
    m_ackBitmap = 0;
  // sequence jump ahead beyond past bitmap
  else if (delta > 0)
    m_ackBitmap <<= delta; // immediate sequence
  else if (delta > -32)
    ack_bitmap <<= -delta;
  // repair sequence scoped by bitmap
  else
    ack_bitmap = 0; // old sequence
  new_acks = Zu_popcnt32(ack_bitmap & ~m_ackBitmap);
  m_ackBitmap |= ack_bitmap;

  if (!new_acks)
    return true;

  // after loss detection cancel any further manipulation of the window
  // until feedback is received for the next transmitted packet.
  if (m_isCongested) {
    if (seqDelta(ack_rx_max, m_suspendedSqn) <= 0) {
      ZiLOG(Debug, "Zmq.PGM", ([tokens = fp8tou(m_tokens), window = fp8tou(m_cwndSize)](auto &s) {
	s << "PGMCC window token manipulation suspended due to congestion (T:" << tokens
	  << " W:" << window << ")";
      }));
      const Fixed32 token_inc = fp8mul(fp8(new_acks), fp8(1) + fp8div(fp8(1), m_cwndSize));
      m_tokens = std::min<Fixed32>(m_tokens + token_inc, m_cwndSize);
      return true;
    }
    m_isCongested = false;
  }

  {
    // count outstanding lost sequences
    const unsigned total_lost = Zu_popcnt32(~m_ackBitmap);

    // no detected data loss at ACKer, increase congestion window size
    if (!total_lost) {
      Fixed32 n, token_inc;

      new_acks += m_acksAfterLoss;
      m_acksAfterLoss = 0;
      n = fp8(new_acks);
      token_inc = 0;

      // slow-start phase, exponential increase to SSTHRESH
      if (m_cwndSize < m_ssthresh) {
	const Fixed32 d = std::min<Fixed32>(n, m_ssthresh - m_cwndSize);
	n -= d;
	token_inc = d + d;
	m_cwndSize += d;
      }

      const Fixed32 iw = fp8div(fp8(1), m_cwndSize);

      // linear window increase
      token_inc += fp8mul(n, fp8(1) + iw);
      m_cwndSize += fp8mul(n, iw);
      m_tokens = std::min<Fixed32>(m_tokens + token_inc, m_cwndSize);

    } else {
      // Look for an unacknowledged data packet which is followed by at least three
      // acknowledged data packets, then the packet is assumed to be lost and PGMCC
      // reacts by halving the window.
      //
      // Common value will be 0xfffffff7.
      m_acksAfterLoss += new_acks;
      if (m_acksAfterLoss >= 3) {
	m_acksAfterLoss = 0;
	m_suspendedSqn = ack_rx_max;
	m_isCongested = true;
	m_cwndSize = fp8div(m_cwndSize, fp8(2));
	if (m_cwndSize > m_tokens)
	  m_tokens = 0;
	else
	  m_tokens -= m_cwndSize;
	m_ackBitmap = 0xffffffff;
	ZiLOG(Debug, "Zmq.PGM", ([
	  tokens = fp8tou(m_tokens), window = fp8tou(m_cwndSize)
	](auto &s) {
	  s << "PGMCC congestion, half window size (T:" << tokens << " W:" << window << ")";
	}));
      }
    }
  }
  return true;
}

// ambient/heartbeat SPM's
//
// heartbeat: ihb_tmr decaying between ihb_min and ihb_max 2x after last packet
//
// on success, TRUE is returned, if operation would block, FALSE is returned.

bool Cxn::send_spm(const int flags)
{
  size_t tpdu_length;
  struct Header *header;
  struct Spm *spm;
  struct Spm6 *spm6;
  ssize_t sent;

  ZiLOG(Debug, "Zmq.PGM", ([cxn = reinterpret_cast<uintptr_t>(this), flags](auto &s) {
    s << "send_spm (cxn:" << ZuBoxed(cxn).hex() << " flags:" << flags << ")";
  }));

  tpdu_length = sizeof(struct Header);
  if (AF_INET == m_family)
    tpdu_length += sizeof(struct Spm);
  else
    tpdu_length += sizeof(struct Spm6);
  if (m_useProactiveParity || m_useOndemandParity || m_isPendingCrqst || Option::FIN == flags) {
    tpdu_length += sizeof(struct OptLength);
    // forward error correction
    if (m_useProactiveParity || m_useOndemandParity)
      tpdu_length += sizeof(struct OptHeader) + sizeof(struct OptParityPrm);
    // congestion report request
    if (m_isPendingCrqst)
      tpdu_length += sizeof(struct OptHeader) + sizeof(struct OptCrqst);
    // end of session
    if (Option::FIN == flags)
      tpdu_length += sizeof(struct OptHeader) + sizeof(struct OptFin);
  }
  auto backing = wireBuffer(tpdu_length);
  if (!backing) {
    m_rxBlockedBytes = 0;
    m_rxRepairBlocked = false;
    return false;
  }
  backing->length = tpdu_length;
  header = backing->ptr<Header>();
  spm = reinterpret_cast<Spm *>(header + 1);
  spm6 = reinterpret_cast<Spm6 *>(header + 1);
  header->gsi = m_tsi.gsi;
  header->sport = m_tsi.sport;
  header->dport = m_dport;
  header->type = PacketType::SPM;
  header->options = 0;
  header->tsduLength = 0;

  // SPM
  spm->spm_sqn = m_spmSqn;
  spm->spm_trail = m_window.trail();
  spm->spm_lead = m_window.lead();
  spm->spm_reserved = 0;
  // our nla
  writeNla(m_localAddr.ip(), &spm->spm_nla_afi);

  // PGM options
  if (m_useProactiveParity || m_useOndemandParity || m_isPendingCrqst || Option::FIN == flags) {
    struct OptHeader *opt_header, *last_opt_header;
    struct OptLength *opt_len;
    uint16_t opt_total_length;

    if (AF_INET == m_family)
      opt_header = reinterpret_cast<OptHeader *>(spm + 1);
    else
      opt_header = reinterpret_cast<OptHeader *>(spm6 + 1);
    header->options |= PacketFlags::Present();
    opt_len = reinterpret_cast<OptLength *>(opt_header);
    opt_len->opt_type = Option::Length;
    opt_len->opt_length = sizeof(struct OptLength);
    opt_total_length = sizeof(struct OptLength);
    last_opt_header = opt_header = reinterpret_cast<OptHeader *>(opt_len + 1);

    // OPT_PARITY_PRM
    if (m_useProactiveParity || m_useOndemandParity) {
      struct OptParityPrm *opt_parity_prm;

      header->options |= PacketFlags::Network();
      opt_total_length += sizeof(struct OptHeader) + sizeof(struct OptParityPrm);
      opt_header->opt_type = Option::ParityPrm;
      opt_header->opt_length = sizeof(struct OptHeader) + sizeof(struct OptParityPrm);
      opt_parity_prm = reinterpret_cast<OptParityPrm *>(opt_header + 1);
      opt_parity_prm->opt_reserved = (m_useProactiveParity ? ZmqPGM_PARITY_PRM_PRO : 0) |
	(m_useOndemandParity ? ZmqPGM_PARITY_PRM_OND : 0);
      opt_parity_prm->parity_prm_tgs = m_rsK;
      last_opt_header = opt_header;
      opt_header = reinterpret_cast<OptHeader *>(opt_parity_prm + 1);
    }

    // OPT_CRQST
    if (m_isPendingCrqst) {
      struct OptCrqst *opt_crqst;

      header->options |= PacketFlags::Network();
      opt_total_length += sizeof(struct OptHeader) + sizeof(struct OptCrqst);
      opt_header->opt_type = Option::CRQST;
      opt_header->opt_length = sizeof(struct OptHeader) + sizeof(struct OptCrqst);
      opt_crqst = reinterpret_cast<OptCrqst *>(opt_header + 1);
      // request receiver worst path report, OPT_CR_RX_WP
      opt_crqst->opt_reserved = ZmqPGM_OPT_CRQST_RXP;
      m_isPendingCrqst = false;
      last_opt_header = opt_header;
      opt_header = reinterpret_cast<OptHeader *>(opt_crqst + 1);
    }

    // OPT_FIN
    if (Option::FIN == flags) {
      struct OptFin *opt_fin;

      opt_total_length += sizeof(struct OptHeader) + sizeof(struct OptFin);
      opt_header->opt_type = Option::FIN;
      opt_header->opt_length = sizeof(struct OptHeader) + sizeof(struct OptFin);
      opt_fin = reinterpret_cast<OptFin *>(opt_header + 1);
      opt_fin->opt_reserved = 0;
      last_opt_header = opt_header;
      opt_header = reinterpret_cast<OptHeader *>(opt_fin + 1);
    }

    last_opt_header->opt_type |= ZmqPGM_OPT_END;
    opt_len->opt_total_length = opt_total_length;
  }

  // checksum optional for SPMs
  header->checksum = 0;
  header->checksum = csumFold(csumPartial(backing->cspan()));

  sent = send_packet(flags != Option::SYN && m_isControlledSpm, // rate limited
		     NULL, true,				// with router alert
		     tpdu_length, m_txGroup, ZuMv(backing));
  if (sent < 0) {
    const int save_errno = errno;
    if (ZuLikely(EAGAIN == save_errno || ENOBUFS == save_errno)) {
      m_rxBlockedBytes = tpdu_length + m_ipHeaderLen;
      m_rxRepairBlocked = false;
      return false;
    }
    // fall through silently on other errors
  }

  // advance SPM sequence only on successful transmission
  m_spmSqn++;
  m_cumulativeStats[TxCounter::BytesSent] += uint32_t(tpdu_length);
  return true;
}

bool Cxn::send_ncf(const Nak &nak, bool parity)
{
  const auto length = nak.length();
  auto backing = wireBuffer(length);
  if (!backing) return false;
  backing->length = length;
  auto header = backing->ptr<Header>();
  header->gsi = m_tsi.gsi;
  header->sport = m_tsi.sport;
  header->dport = m_dport;
  header->type = PacketType::NCF;
  header->tsduLength = 0;
  nak.write(header, parity);
  header->checksum = 0;
  header->checksum = csumFold(csumPartial(backing->cspan()));

  if (send_packet(false, nullptr, true, length, m_txGroup, ZuMv(backing)) < 0)
    return false;
  m_cumulativeStats[TxCounter::BytesSent] += length;
  return true;
}

// send one PGM original data packet, callee owned memory.
//
// on success, returns PGM_IO_STATUS_NORMAL, on block for non-blocking sockets
// returns PGM_IO_STATUS_WOULD_BLOCK, returns PGM_IO_STATUS_RATE_LIMITED if
// packet size exceeds the current rate limit.

int Cxn::send_odata_copy(ZuBSpan tsdu, size_t *bytes_written)
{
  const auto tsdu_length = uint16_t(tsdu.length());
  auto &pending = m_pendingSend;
  ssize_t sent;

  ZmAssert(tsdu_length <= m_maxTSDU);
  if (ZuLikely(tsdu_length))
    ZmAssert(tsdu);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), tsdu = reinterpret_cast<uintptr_t>(tsdu.data()),
    tsdu_length, bytes_written = reinterpret_cast<uintptr_t>(bytes_written)
  ](auto &s) {
    s << "send_odata_copy (cxn:" << ZuBoxed(cxn).hex() << " tsdu:" << ZuBoxed(tsdu).hex()
      << " tsdu_length:" << tsdu_length << " bytes-written:" << ZuBoxed(bytes_written).hex()
      << ")";
  }));

  const auto offset = pktOffset(false);
  const size_t tpdu_length = tsdu_length + offset;

  // continue if blocked mid-apdu, updating timestamp
  if (m_apduBlocked) {
    pending.skb->tstamp = monotonicUS();
    goto retry_send;
  }

  pending.skb = allocateOriginal();
  if (!pending.skb) {
    m_txBlockedBytes = 0;
    return IOStatus::RateLimited;
  }
  pending.skb->tstamp = monotonicUS();
  pending.skb->offset = offset;
  pending.skb->len = uint16_t(tsdu_length);

  pending.skb->pgmHeader = static_cast<Header *>(pending.skb->head());
  pending.skb->dataHeader = reinterpret_cast<Data *>(pending.skb->pgmHeader + 1);
  pending.skb->pgmHeader->gsi = m_tsi.gsi;
  pending.skb->pgmHeader->sport = m_tsi.sport;
  pending.skb->pgmHeader->dport = m_dport;
  pending.skb->pgmHeader->type = PacketType::ODATA;
  pending.skb->pgmHeader->options = m_usePgmcc ? PacketFlags::Present() : 0;
  pending.skb->pgmHeader->tsduLength = tsdu_length;

  // ODATA
  pending.skb->dataHeader->data_sqn = m_window.nextLead();
  pending.skb->dataHeader->data_trail = m_window.trail();

  pending.skb->pgmHeader->checksum = 0;
  // congestion control option header indicating elected peer for ACKs.
  if (m_usePgmcc) {
    struct OptHeader *opt_header;
    struct OptLength *opt_len;
    struct OptPgmccData *pgmcc_data;
    const size_t opt_pgmcc_data_len =
      ((m_ackerNla.v6()) ? sizeof(struct Opt6PgmccData) :
					   sizeof(struct OptPgmccData));
    opt_len = reinterpret_cast<OptLength *>(pending.skb->dataHeader + 1);
    opt_len->opt_type = Option::Length;
    opt_len->opt_length = sizeof(struct OptLength);
    opt_len->opt_total_length =
      uint16_t(sizeof(struct OptLength) + sizeof(struct OptHeader) + opt_pgmcc_data_len);
    opt_header = reinterpret_cast<OptHeader *>(opt_len + 1);
    opt_header->opt_type = Option::PGMCCData | ZmqPGM_OPT_END;
    opt_header->opt_length = sizeof(struct OptHeader) + opt_pgmcc_data_len;
    pgmcc_data = reinterpret_cast<OptPgmccData *>(opt_header + 1);
    pgmcc_data->opt_reserved = 0;
    pgmcc_data->opt_tstamp = uint32_t(toMS(pending.skb->tstamp));
    // acker nla
    writeNla(m_ackerNla, &pgmcc_data->opt_nla_afi);
  }
  {
    const auto headerLen = pending.skb->offset;
    const uint32_t unfolded_header = csumPartial(pending.skb->headers());
    pending.checksum = csumPartialCopy(tsdu, pending.skb->payload());
    pending.skb->pgmHeader->checksum =
      csumFold(csumBlockAdd(unfolded_header, pending.checksum, uint16_t(headerLen)));
  }

  pending.skb = m_window.add(pending.skb, pending.checksum);

  // check rate limit at last moment
  pending.rateLimited = false;
  if (m_isNonblocking && m_isControlledOdata) {
    if (!m_rateControl.check(m_odataRateControl, tpdu_length, m_isNonblocking)) {
      m_apduBlocked = true;
      m_txBlockedBytes = tpdu_length + m_ipHeaderLen;
      return IOStatus::RateLimited;
    }
    pending.rateLimited = true;
  }
retry_send:

  // congestion control: early exit on empty token bucket
  if (m_usePgmcc && m_tokens < fp8(1)) {
    m_apduBlocked = true;
    m_txBlockedBytes = tpdu_length + m_ipHeaderLen;
    return IOStatus::Congestion;
  }

  sent = send_packet(!pending.rateLimited,	 // rate limit on blocking
		     &m_odataRateControl, false, // regular cxn
		     tpdu_length, m_txGroup, pending.skb->backing);
  if (sent < 0) {
    const int save_errno = errno;
    if (ZuLikely(EAGAIN == save_errno || ENOBUFS == save_errno)) {
      m_apduBlocked = true;
      m_txBlockedBytes = tpdu_length + m_ipHeaderLen;
      if (ENOBUFS == save_errno)
	return IOStatus::RateLimited;
      return IOStatus::WouldBlock;
    }
    // fall through silently on other errors
  }

  // success
  m_apduBlocked = false;
  // congestion control: remove token from bucket
  if (m_usePgmcc) {
    m_tokens -= fp8(1);
    ZiLOG(Debug, "Zmq.PGM", ([tokens = fp8tou(m_tokens), window = fp8tou(m_cwndSize)](auto &s) {
      s << "PGMCC tokens-- (T:" << tokens << " W:" << window << ")";
    }));
  }
  // increment cxn statistics
  if (ZuLikely(size_t(sent) == tpdu_length)) {
    m_cumulativeStats[TxCounter::DataBytesSent] += tsdu_length;
    m_cumulativeStats[TxCounter::DataMsgsSent]++;
    m_cumulativeStats[TxCounter::BytesSent] += uint32_t(tpdu_length + m_ipHeaderLen);
  }
  // check for end of transmission group for pro-active packets
  if (m_useProactiveParity) {
    const uint32_t odata_sqn = pending.skb->dataHeader->data_sqn;
    const uint32_t tg_sqn_mask = m_window.groupMask();
    if (!((odata_sqn + 1) & ~tg_sqn_mask))
      schedule_proactive_nak(odata_sqn & tg_sqn_mask);
  }

  // return data payload length sent
  if (bytes_written)
    *bytes_written = tsdu_length;
  return IOStatus::Normal;
}

// send one PGM original data packet, callee owned scatter/gather io vector
//
//    ⎢ DATA₀ ⎢
//    ⎢ DATA₁ ⎢ → send_odatav() →  ⎢ TSDU₀ ⎢ → libc
//    ⎢   ⋮   ⎢
//
// on success, returns PGM_IO_STATUS_NORMAL, on block for non-blocking sockets
// returns PGM_IO_STATUS_WOULD_BLOCK, returns PGM_IO_STATUS_RATE_LIMITED if
// packet size exceeds the current rate limit.

int Cxn::sendSmall(Zi::IOQueue &buffers, unsigned length, size_t *bytes_written)
{
  auto &pending = m_pendingSend;
  size_t tpdu_length;
  ssize_t sent;

  // continue if blocked on send
  if (m_apduBlocked) {
    ZmAssert(pending.skb->offset || pending.skb->len);
    tpdu_length = pending.skb->offset + pending.skb->len;
    goto retry_send;
  }

  pending.tsduLength = length;
  if (length > m_maxTSDU)
    return IOStatus::Error;

  pending.skb = allocateOriginal();
  if (!pending.skb) {
    m_txBlockedBytes = 0;
    return IOStatus::RateLimited;
  }
  pending.skb->tstamp = monotonicUS();
  {
    pending.skb->offset = pktOffset(false);
    pending.skb->len = uint16_t(pending.tsduLength);

    pending.skb->pgmHeader = static_cast<Header *>(pending.skb->head());
    pending.skb->dataHeader = reinterpret_cast<Data *>(pending.skb->pgmHeader + 1);
    pending.skb->pgmHeader->gsi = m_tsi.gsi;
    pending.skb->pgmHeader->sport = m_tsi.sport;
    pending.skb->pgmHeader->dport = m_dport;
    pending.skb->pgmHeader->type = PacketType::ODATA;
    pending.skb->pgmHeader->options = 0;
    pending.skb->pgmHeader->tsduLength = uint16_t(pending.tsduLength);

    // ODATA
    pending.skb->dataHeader->data_sqn = m_window.nextLead();
    pending.skb->dataHeader->data_trail = m_window.trail();

    pending.skb->pgmHeader->checksum = 0;
    const auto headerLen = pending.skb->offset;
    const uint32_t unfolded_header = csumPartial(pending.skb->headers());

    pending.checksum = copyPublication(buffers, pending.skb->payload());

    pending.skb->pgmHeader->checksum =
      csumFold(csumBlockAdd(unfolded_header, pending.checksum, uint16_t(headerLen)));
  }

  pending.skb = m_window.add(pending.skb, pending.checksum);

  ZmAssert(pending.skb->offset || pending.skb->len);
  tpdu_length = pending.skb->offset + pending.skb->len;

  // check rate limit at last moment
  pending.rateLimited = false;
  if (m_isNonblocking && m_isControlledOdata) {
    if (!m_rateControl.check(m_odataRateControl, tpdu_length, m_isNonblocking)) {
      m_apduBlocked = true;
      m_txBlockedBytes = tpdu_length + m_ipHeaderLen;
      return IOStatus::RateLimited;
    }
    pending.rateLimited = true;
  }

retry_send:
  sent = send_packet(!pending.rateLimited,	 // rate limit on blocking
		     &m_odataRateControl, false, // regular cxn
		     tpdu_length, m_txGroup, pending.skb->backing);
  if (sent < 0) {
    const int save_errno = errno;
    if (ZuLikely(EAGAIN == save_errno || ENOBUFS == save_errno)) {
      m_apduBlocked = true;
      m_txBlockedBytes = tpdu_length + m_ipHeaderLen;
      if (ENOBUFS == save_errno)
	return IOStatus::RateLimited;
      return IOStatus::WouldBlock;
    }
    // fall through silently on other errors
  }

  // success
  m_apduBlocked = false;
  // increment cxn statistics
  if (ZuLikely(size_t(sent) == tpdu_length)) {
    m_cumulativeStats[TxCounter::DataBytesSent] += pending.tsduLength;
    m_cumulativeStats[TxCounter::DataMsgsSent]++;
    m_cumulativeStats[TxCounter::BytesSent] += uint32_t(tpdu_length + m_ipHeaderLen);
  }
  // check for end of transmission group
  if (m_useProactiveParity) {
    const uint32_t odata_sqn = pending.skb->dataHeader->data_sqn;
    const uint32_t tg_sqn_mask = m_window.groupMask();
    if (!((odata_sqn + 1) & ~tg_sqn_mask))
      schedule_proactive_nak(odata_sqn & tg_sqn_mask);
  }

  // return data payload length sent
  if (bytes_written)
    *bytes_written = pending.tsduLength;
  return IOStatus::Normal;
}

// Send a publication with fragmentation disabled.
//
// on success, returns PGM_IO_STATUS_NORMAL, on block for non-blocking sockets
// returns PGM_IO_STATUS_WOULD_BLOCK, returns PGM_IO_STATUS_RATE_LIMITED if
// packet size exceeds the current rate limit.

int Cxn::send(ZuBSpan apdu, size_t *bytes_written)
{
  if (ZuUnlikely(!m_isBound || apdu.length() > m_maxTSDU)) return IOStatus::Error;
  return send_odata_copy(apdu, bytes_written);
}

// Consume only the spans used to construct the next retained packet.
uint32_t Cxn::copyPublication(Zi::IOQueue &buffers, ZuSpan<uint8_t> dst)
{
  unsigned offset = 0;
  uint32_t sum = 0;
  while (dst) {
    auto buf = buffers.headPtr();
    ZmAssert(buf);
    auto src = buf->cspan();
    src.trunc(dst.length());
    auto part = csumPartialCopy(src, dst);
    sum = offset ? csumBlockAdd(sum, part, offset) : part;
    offset += src.length();
    dst.offset(src.length());
    if (src.length() == buf->length)
      buffers.shift();
    else
      buf->advance(src.length());
  }
  return sum;
}

int Cxn::sendPublication(Zi::IOQueue &buffers, unsigned length, size_t *bytes_written)
{
  auto &pending = m_pendingSend;
  unsigned packets_sent = 0;
  size_t bytes_sent = 0, data_bytes_sent = 0;
  int save_errno;

  if (ZuUnlikely(!m_isBound || length > m_maxAPDU)) return IOStatus::Error;

  if (length <= m_maxTSDU) {
    int status = sendSmall(buffers, length, bytes_written);
    return status;
  }
  if (m_apduBlocked) {
    if (pending.skb)
      goto retry_one_apdu_send;
    goto allocate_fragment;
  }
  pending.apduLength = length;

  // if non-blocking calculate total wire size and check rate limit
  pending.rateLimited = false;
  if (m_isNonblocking && m_isControlledOdata) {
    size_t payload = source_max_tsdu(true);
    size_t packets = 1 + (pending.apduLength - 1) / payload;
    size_t tpdu_length =
      pending.apduLength + packets * (m_ipHeaderLen + pktOffset(true));

    if (!m_rateControl.check(m_odataRateControl, tpdu_length - m_ipHeaderLen, m_isNonblocking)) {
      m_txBlockedBytes = tpdu_length;
      return IOStatus::RateLimited;
    }
    pending.rateLimited = true;
  }

  pending.dataOffset = 0;

  pending.firstSqn = m_window.nextLead();

  do {
    size_t tpdu_length, header_length;
    struct OptHeader *opt_header;
    struct OptLength *opt_len;
    ssize_t sent;

// retrieve packet storage from transmit window
allocate_fragment:
    header_length = pktOffset(true);
    pending.tsduLength =
      std::min<size_t>(source_max_tsdu(true), pending.apduLength - pending.dataOffset);
    pending.skb = allocateOriginal();
    if (!pending.skb) {
      m_apduBlocked = true;
      m_txBlockedBytes = 0;
      save_errno = ENOBUFS;
      goto blocked;
    }
    pending.skb->tstamp = monotonicUS();
    pending.skb->offset = header_length;
    pending.skb->len = uint16_t(pending.tsduLength);

    pending.skb->pgmHeader = static_cast<Header *>(pending.skb->head());
    pending.skb->dataHeader = reinterpret_cast<Data *>(pending.skb->pgmHeader + 1);
    pending.skb->pgmHeader->gsi = m_tsi.gsi;
    pending.skb->pgmHeader->sport = m_tsi.sport;
    pending.skb->pgmHeader->dport = m_dport;
    pending.skb->pgmHeader->type = PacketType::ODATA;
    pending.skb->pgmHeader->options = PacketFlags::Present();
    pending.skb->pgmHeader->tsduLength = uint16_t(pending.tsduLength);

    // ODATA
    pending.skb->dataHeader->data_sqn = m_window.nextLead();
    pending.skb->dataHeader->data_trail = m_window.trail();

    // OPT_LENGTH
    opt_len = reinterpret_cast<OptLength *>(pending.skb->dataHeader + 1);
    opt_len->opt_type = Option::Length;
    opt_len->opt_length = sizeof(struct OptLength);
    opt_len->opt_total_length = uint16_t(sizeof(struct OptLength) + sizeof(struct OptHeader) +
					   sizeof(struct OptFragment));
    // OPT_FRAGMENT
    opt_header = reinterpret_cast<OptHeader *>(opt_len + 1);
    opt_header->opt_reserved = 0;
    opt_header->opt_type = Option::Fragment | ZmqPGM_OPT_END;
    opt_header->opt_length = sizeof(struct OptHeader) + sizeof(struct OptFragment);
    pending.skb->fragmentOpt = reinterpret_cast<OptFragment *>(opt_header + 1);
    pending.skb->fragmentOpt->opt_reserved = 0;
    pending.skb->fragmentOpt->opt_sqn = pending.firstSqn;
    pending.skb->fragmentOpt->opt_frag_off = uint32_t(pending.dataOffset);
    pending.skb->fragmentOpt->opt_frag_len = uint32_t(pending.apduLength);

    {
      // checksum & copy
      pending.skb->pgmHeader->checksum = 0;
      const auto headerLen = pending.skb->offset;
      const uint32_t unfolded_header =
	csumPartial(pending.skb->headers());

      pending.checksum =
	copyPublication(buffers, pending.skb->payload());

      pending.skb->pgmHeader->checksum =
	csumFold(csumBlockAdd(unfolded_header, pending.checksum, uint16_t(headerLen)));
    }

    pending.skb = m_window.add(pending.skb, pending.checksum);

retry_one_apdu_send:
    tpdu_length = pending.skb->offset + pending.skb->len;
    sent = send_packet(!pending.rateLimited,   // rate limited on blocking
		       &m_odataRateControl, false, // regular cxn
		       tpdu_length, m_txGroup, pending.skb->backing);
    if (sent < 0) {
      save_errno = errno;
      if (ZuLikely(EAGAIN == save_errno || ENOBUFS == save_errno)) {
	m_apduBlocked = true;
	m_txBlockedBytes = tpdu_length + m_ipHeaderLen;
	goto blocked;
      }
      // fall through silently on other errors
    }

    if (ZuLikely(size_t(sent) == tpdu_length)) {
      bytes_sent += tpdu_length + m_ipHeaderLen; // as counted at IP layer
      packets_sent++;			     // IP packets
      data_bytes_sent += pending.tsduLength;
    }

    pending.dataOffset += pending.tsduLength;

    // check for end of transmission group
    if (m_useProactiveParity) {
      const uint32_t odata_sqn = pending.skb->dataHeader->data_sqn;
      const uint32_t tg_sqn_mask = m_window.groupMask();
      if (!((odata_sqn + 1) & ~tg_sqn_mask))
	schedule_proactive_nak(odata_sqn & tg_sqn_mask);
    }

  } while (pending.dataOffset < pending.apduLength);
  ZmAssert(pending.dataOffset == pending.apduLength);

  // success
  m_apduBlocked = false;
  // increment cxn statistics
  m_cumulativeStats[TxCounter::BytesSent] += uint32_t(bytes_sent);
  m_cumulativeStats[TxCounter::DataMsgsSent] += packets_sent;
  m_cumulativeStats[TxCounter::DataBytesSent] += data_bytes_sent;
  if (bytes_written)
    *bytes_written = pending.apduLength;
  return IOStatus::Normal;

blocked:
  if (bytes_sent) {
    m_cumulativeStats[TxCounter::BytesSent] += uint32_t(bytes_sent);
    m_cumulativeStats[TxCounter::DataMsgsSent] += packets_sent;
    m_cumulativeStats[TxCounter::DataBytesSent] += data_bytes_sent;
  }
  if (ENOBUFS == save_errno)
    return IOStatus::RateLimited;
  return IOStatus::WouldBlock;
}

// send repair packet.
//
// on success, TRUE is returned.  on error, FALSE is returned.

bool Cxn::send_rdata(ZuBSpan original, uint32_t checksum)
{
  const size_t tpdu_length = original.length();
  struct Header *header;
  struct Data *rdata;
  ssize_t sent;

  m_rxRepairBlocked = true;

  // Repairs use their own backing while the original is retained or in flight.
  auto backing = wireBuffer(tpdu_length);
  if (!backing) {
    m_rxBlockedBytes = tpdu_length + m_ipHeaderLen;
    return false;
  }
  // rate check including rdata specific limits
  if (m_isControlledRdata &&
      !m_rateControl.check(m_rdataRateControl, tpdu_length, m_isNonblocking)) {
    m_rxBlockedBytes = tpdu_length + m_ipHeaderLen;
    return false;
  }

  backing->append(original);
  header = backing->ptr<Header>();
  rdata = reinterpret_cast<Data *>(header + 1);
  header->type = PacketType::RDATA;
  // RDATA
  rdata->data_trail = m_window.trail();

  header->checksum = 0;
  const size_t header_length = tpdu_length - header->tsduLength;
  const uint32_t unfolded_header = csumPartial(backing->cspan().trunc(header_length));
  const uint32_t unfolded_odata = checksum;
  header->checksum =
    csumFold(csumBlockAdd(unfolded_header, unfolded_odata, uint16_t(header_length)));

  // congestion control
  if (m_usePgmcc && m_tokens < fp8(1)) {
    m_rxBlockedBytes = tpdu_length + m_ipHeaderLen;
    return false;
  }

  sent = send_packet(false,			// already rate limited
		     &m_rdataRateControl, true, // with router alert
		     tpdu_length, m_txGroup, backing);
  if (sent < 0) {
    const int save_errno = errno;
    if (ZuLikely(EAGAIN == save_errno || ENOBUFS == save_errno)) {
      m_rxBlockedBytes = tpdu_length + m_ipHeaderLen;
      return false;
    }
    // fall through silently on other errors
  }

  if (m_usePgmcc) m_tokens -= fp8(1);
  resetHeartbeat(monotonicUS());

  m_cumulativeStats[TxCounter::SelectiveBytesRetransmitted] += header->tsduLength;
  m_cumulativeStats[TxCounter::SelectiveMsgsRetransmitted]++;
  // impossible to determine APDU count
  m_cumulativeStats[TxCounter::BytesSent] += uint32_t(tpdu_length + m_ipHeaderLen);
  return true;
}

} // namespace Zmq::PGMImpl

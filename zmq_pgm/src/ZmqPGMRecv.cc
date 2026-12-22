//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Transport recv API.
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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#ifndef _WIN32
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h> // _GNU_SOURCE for in6_pktinfo
#else
#include <ws2tcpip.h>
#include <mswsock.h>
#endif

#include <zof/ZuBox.hh>

#include <zof/ZmAssert.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMMsgVec.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMRx.hh>
#include <zof/ZmqPGMTSI.hh>
#include <zof/ZmqPGMCxn.hh>

namespace Zmq::PGMImpl {

//#define RECV_DEBUG

void Cxn::enqueue(InputDatagram &&packet)
{
  if (m_incoming.count_() < IngressLimit)
    m_incoming.push(ZuMv(packet));
}

bool Cxn::dequeue(PacketState &rx, ZiSockAddr &src, ZiSockAddr &dst)
{
  auto packet = m_incoming.shift();
  if (!packet)
    return false;
  auto &input = packet->data();
  src = input.src;
  dst = input.dst;
  rx = PacketState{};
  rx.bind(ZuMv(input.buf));
  rx.tstamp = monotonicUS();
  return true;
}

// upstream = receiver to source, peer-to-peer = receive to receiver
//
// NB: SPMRs can be upstream or peer-to-peer, if the packet is multicast then its
//     a peer-to-peer message, if its unicast its an upstream message.
//
// returns TRUE on valid processed packet, returns FALSE on discarded packet.

bool Cxn::on_upstream(struct PacketState *const skb)
{
  ZmAssert(NULL != skb);
  ZmAssert(skb->pgmHeader->dport == m_tsi.sport);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb)
  ](auto &s) {
    s << "on_upstream (cxn:" << ZuBoxed(cxn).hex() << " skb:" << ZuBoxed(skb).hex() << ")";
  }));

  if (ZuUnlikely(!m_canSendData)) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet for muted source.");
    goto out_discarded;
  }

  // unicast upstream message, note that dport & sport are reversed
  if (ZuUnlikely(skb->pgmHeader->sport != m_dport)) {
    // its upstream/peer-to-peer for another session
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet on data-destination port mismatch.");
    goto out_discarded;
  }

  if (ZuUnlikely(skb->tsi.gsi != m_tsi.gsi)) {
    // its upstream/peer-to-peer for another session
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet on data-destination port mismatch.");
    goto out_discarded;
  }

  // advance SKB pointer to PGM type header
  skb->pull(sizeof(Header));

  switch (skb->pgmHeader->type) {
  case PacketType::NAK:
    if (ZuUnlikely(!on_nak(skb)))
      goto out_discarded;
    break;

  case PacketType::NNAK:
    if (ZuUnlikely(!on_nnak(skb)))
      goto out_discarded;
    break;

  case PacketType::SPMR:
    if (ZuUnlikely(!on_spmr(NULL, skb)))
      goto out_discarded;
    break;

  case PacketType::ACK:
    if (ZuUnlikely(!on_ack(skb)))
      goto out_discarded;
    break;

  case PacketType::POLR:
  default:
    ZiLOG(Debug, "Zmq.PGM", "Discarded unsupported PGM type packet.");
    goto out_discarded;
  }

  return true;
out_discarded:
  m_cumulativeStats[TxCounter::PacketsDiscarded]++;
  return false;
}

// peer to peer message, either multicast NAK or multicast SPMR.
//
// returns TRUE on valid processed packet, returns FALSE on discarded packet.

bool Cxn::on_peer(struct PacketState *const skb, Peer **source)
{
  TSI upstream_tsi{};

  ZmAssert(NULL != skb);
  ZmAssert(skb->pgmHeader->dport != m_tsi.sport);
  ZmAssert(NULL != source);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb),
    source = reinterpret_cast<uintptr_t>(source)
  ](auto &s) {
    s << "on_peer (cxn:" << ZuBoxed(cxn).hex() << " skb:" << ZuBoxed(skb).hex() << " source:"
      << ZuBoxed(source).hex() << ")";
  }));

  // we are not the source
  if (ZuUnlikely(!m_canRecvData)) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet for muted receiver.");
    goto out_discarded;
  }

  // unicast upstream message, note that dport & sport are reversed
  if (ZuUnlikely(skb->pgmHeader->sport != m_dport)) {
    // its upstream/peer-to-peer for another session
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet on data-destination port mismatch.");
    goto out_discarded;
  }

  // check to see the source this peer-to-peer message is about is in our peer list
  upstream_tsi.gsi = skb->tsi.gsi;
  upstream_tsi.sport = skb->pgmHeader->dport;

  *source = m_peerIndex->findPtr(upstream_tsi);

  if (ZuUnlikely(NULL == *source)) {
    // this source is unknown, we don't care about messages about it
    ZiLOG(Debug, "Zmq.PGM", "Discarded peer packet about new source.");
    goto out_discarded;
  }

  // advance SKB pointer to PGM type header
  skb->pull(sizeof(Header));

  switch (skb->pgmHeader->type) {
  case PacketType::NAK:
    if (ZuUnlikely(!on_peer_nak(*source, skb)))
      goto out_discarded;
    break;

  case PacketType::SPMR:
    if (ZuUnlikely(!on_spmr(*source, skb)))
      goto out_discarded;
    break;

  case PacketType::NNAK:
  case PacketType::POLR:
  default:
    ZiLOG(Debug, "Zmq.PGM", "Discarded unsupported PGM type packet.");
    goto out_discarded;
  }

  return true;
out_discarded:
  if (*source)
    (*source)->cumulative_stats[RxCounter::PacketsDiscarded]++;
  else if (m_canSendData)
    m_cumulativeStats[TxCounter::PacketsDiscarded]++;
  return false;
}

// source to receiver message
//
// returns TRUE on valid processed packet, returns FALSE on discarded packet.

bool Cxn::on_downstream(struct PacketState *const skb,
			const ZiSockAddr &src_addr,
			const ZiSockAddr &dst_addr, Peer **source)
{
  ZmAssert(NULL != skb);
  ZmAssert(NULL != source);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb),
    saddr = src_addr.ip(),
    daddr = dst_addr.ip(),
    source = reinterpret_cast<uintptr_t>(source)
  ](auto &s) {
    s << "on_downstream (cxn:" << ZuBoxed(cxn).hex() << " skb:" << ZuBoxed(skb).hex()
      << " src-addr:" << saddr << " dst-addr:" << daddr << " source:" << ZuBoxed(source).hex()
      << ")";
  }));

  if (ZuUnlikely(!m_canRecvData)) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet for muted receiver.");
    goto out_discarded;
  }

  // pgm packet DPORT contains our cxn DPORT
  if (ZuUnlikely(skb->pgmHeader->dport != m_dport)) {
    ZiLOG(Debug, "Zmq.PGM", "Discarded packet on data-destination port mismatch.");
    goto out_discarded;
  }

  // search for TSI peer context or create a new one
  if (ZuLikely(m_lastPeer && skb->tsi == m_lastPeer->tsi)) {
    *source = m_lastPeer;
  } else {
    *source = m_peerIndex->findPtr(skb->tsi);

    if (ZuUnlikely(NULL == *source)) {
      *source = addPeer(skb->tsi, src_addr, dst_addr, skb->tstamp);
    }
    m_lastPeer = *source;
  }

  (*source)->cumulative_stats[RxCounter::BytesReceived] += skb->len;
  (*source)->last_packet = skb->tstamp;

  skb->pull(sizeof(Header));

  // handle PGM packet type
  switch (skb->pgmHeader->type) {
  case PacketType::ODATA:
  case PacketType::RDATA:
    if (ZuUnlikely(!on_data(*source, skb)))
      goto out_discarded;
    break;

  case PacketType::NCF:
    if (ZuUnlikely(!on_ncf(*source, skb)))
      goto out_discarded;
    break;

  case PacketType::SPM:
    if (ZuUnlikely(!on_spm(*source, skb)))
      goto out_discarded;

    // update group NLA if appropriate
    if (ZuLikely(dst_addr.ip().multicast()))
      (*source)->group_nla = dst_addr.ip();
    break;

#ifdef USE_PGM_PROTOCOL_POLL
  case PacketType::POLL:
    if (ZuUnlikely(!on_poll(*source, skb)))
      goto out_discarded;
    break;
#endif

  default:
    ZiLOG(Debug, "Zmq.PGM", "Discarded unsupported PGM type packet.");
    goto out_discarded;
  }

  return true;
out_discarded:
  if (*source)
    (*source)->cumulative_stats[RxCounter::PacketsDiscarded]++;
  else if (m_canSendData)
    m_cumulativeStats[TxCounter::PacketsDiscarded]++;
  return false;
}

// process a pgm packet
//
// returns TRUE on valid processed packet, returns FALSE on discarded packet.
bool Cxn::on_pgm(struct PacketState *const skb,
		 const ZiSockAddr &src_addr,
		 const ZiSockAddr &dst_addr, Peer **source)
{
  ZmAssert(NULL != skb);
  ZmAssert(NULL != source);

  ZiLOG(Debug, "Zmq.PGM", ([
    cxn = reinterpret_cast<uintptr_t>(this), skb = reinterpret_cast<uintptr_t>(skb),
    saddr = src_addr.ip(),
    daddr = dst_addr.ip(),
    source = reinterpret_cast<uintptr_t>(source)
  ](auto &s) {
    s << "on_pgm (cxn:" << ZuBoxed(cxn).hex() << " skb:" << ZuBoxed(skb).hex() << " src-addr:"
      << saddr << " dst-addr:" << daddr << " source:" << ZuBoxed(source).hex() << ")";
  }));

  if (isDownstream(skb->pgmHeader->type))
    return on_downstream(skb, src_addr, dst_addr, source);
  if (skb->pgmHeader->dport == m_tsi.sport) {
    if (isUpstream(skb->pgmHeader->type) || isPeer(skb->pgmHeader->type)) {
      return on_upstream(skb);
    }
  } else if (isPeer(skb->pgmHeader->type))
    return on_peer(skb, source);

  ZiLOG(Debug, "Zmq.PGM", "Discarded unknown PGM packet.");
  if (m_canSendData)
    m_cumulativeStats[TxCounter::PacketsDiscarded]++;
  return false;
}

// data incoming on receive sockets, can be from a sender or receiver, or simply bogus.
// The provider supplies the IP header for raw packets.
//
// recvmsgv reads a vector of apdus each contained in a IO scatter/gather array.
//
// can be called due to event from incoming cxn(s) or timer induced data loss.
//
// On success, returns PGM_IO_STATUS_NORMAL and saves the count of bytes read
// into _bytes_read.  With non-blocking sockets a block returns
// PGM_IO_STATUS_WOULD_BLOCK.  When rate limited sending repair data, returns
// PGM_IO_STATUS_RATE_LIMITED and caller should wait.  During recovery state,
// returns PGM_IO_STATUS_TIMER_PENDING and caller should also wait.  On
// unrecoverable dataloss, returns PGM_IO_STATUS_CONN_RESET.  If connection is
// closed, returns PGM_IO_STATUS_EOF.  On error, returns PGM_IO_STATUS_ERROR.

int Cxn::receiveMessage(MsgVec &message, size_t &bytes)
{
  int status = IOStatus::WouldBlock;

  if (ZuUnlikely(!m_isBound)) return IOStatus::Error;

  PacketState rx;
  if (m_canRecvData) {
    ZmAssert(m_peerIndex);
  }

  if (ZuUnlikely(m_isReset)) {
    ZmAssert(m_pendingPeers.headPtr());
    Peer *peer = m_pendingPeers.headPtr();
    message.source = peer->tsi.source();
    if (!m_isAbortOnReset)
      m_isReset = !m_isReset;
    return IOStatus::Reset;
  }

  // timer status
  m_rxBlockedBytes = 0;
  m_rxRepairBlocked = false;
  if (!dispatchTimers()) {
    // block on send-in-recv
    status = IOStatus::RateLimited;
  }
  // NAK status
  else if (m_canSendData && !on_deferred_nak())
    status = IOStatus::RateLimited;

  size_t bytes_read = 0;
  unsigned data_read = 0;
  auto pmsg = &message;
  const auto msg_end = &message;

  ZiSockAddr src{}, dst{};

  if (ZuUnlikely(!++m_lastCommit))
    ++m_lastCommit;

  // second, flush any remaining contiguous messages from previous call(s)
  if (m_pendingPeers.headPtr()) {
    if (0 != flush_peers_pending(&pmsg, msg_end, &bytes_read, &data_read))
      goto out;
    // returns on: reset or full buffer
  }

recv_again:
  if (!dequeue(rx, src, dst))
    goto out;

  {
    const auto parsed = udpPort() ? rx.parse_udp_encap() :
				    rx.parse_raw(dst);
    if (ZuUnlikely(parsed != PacketStatus::Valid)) {
      ZiLOG(Debug, "Zmq.PGM", PacketStatus::name(parsed));
      if (m_canSendData) {
	if (parsed == PacketStatus::Checksum)
	  ++m_cumulativeStats[TxCounter::CksumErrors];
	++m_cumulativeStats[TxCounter::PacketsDiscarded];
      }
      goto recv_again;
    }

    Peer *source = NULL;
    if (ZuUnlikely(!on_pgm(&rx, src, dst, &source)))
      goto recv_again;

    // check whether this source has waiting data
    if (source && source->has_pending()) {
      ZiLOG(Debug, "Zmq.PGM", "New pending data.");
      peer_set_pending(source);
    }
  }

  // flush any congtiguous packets generated by the receipt of this packet
  if (m_pendingPeers.headPtr()) {
    if (0 != flush_peers_pending(&pmsg, msg_end, &bytes_read, &data_read)) {
      // recv vector is now full
      goto out;
    }
  }

  if (pmsg <= msg_end)
    goto recv_again;

out:
  if (!data_read) {
    // report data loss
    if (ZuUnlikely(m_isReset)) {
      ZmAssert(m_pendingPeers.headPtr());
      Peer *peer = m_pendingPeers.headPtr();
      message.source = peer->tsi.source();
      if (!m_isAbortOnReset)
	m_isReset = !m_isReset;
      return IOStatus::Reset;
    }
    if (status == IOStatus::WouldBlock &&
	(m_canSendData || (m_canRecvData && m_peers.headPtr()))) {
      status = IOStatus::TimerPending;
    }
    return status;
  }

  bytes = bytes_read;
  return IOStatus::Normal;
}

} // namespace Zmq::PGMImpl

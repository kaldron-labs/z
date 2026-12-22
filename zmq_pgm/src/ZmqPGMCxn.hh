//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM cxn.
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

#ifndef ZmqPGMCxn_HH
#define ZmqPGMCxn_HH

#include <zof/ZuByteSwap.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>

#include <zof/ZiIOBuf.hh>
#include <zof/ZiIP.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/ZmqPGMError.hh>
#include <zof/ZmqPGMMsgVec.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMRateControl.hh>
#include <zof/ZmqPGMRx.hh>
#include <zof/ZmqPGMTSI.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMTxWindow.hh>

namespace Zmq {

struct PGMCf {
  ZuDerive(Network, (ZtArray<char, ZtArrayHeapID<"Zmq.PGM.Network">>));
  Network	network;
  int		port = 0;
  int		udp = 0;
  int		window = 1024;
  int		rate = 0;
  bool		fragment = true;
};

namespace PGMImpl {

ZtEnumNS(, IOStatus, uint8_t,
  Error, Normal, Reset, Fin, EndOfStream, WouldBlock, RateLimited, TimerPending, Congestion);

ZtEnumNS(, TxCounter, uint8_t,
  DataBytesSent, DataMsgsSent, BytesSent, CksumErrors, MalformedNaks,
  PacketsDiscarded, ParityBytesRetransmitted, SelectiveBytesRetransmitted,
  ParityMsgsRetransmitted, SelectiveMsgsRetransmitted, ParityNakPacketsReceived,
  SelectiveNakPacketsReceived, ParityNaksReceived, SelectiveNaksReceived,
  ParityNaksIgnored, SelectiveNaksIgnored, AckErrors, TransmissionCurrentRate,
  AckPacketsReceived, ParityNnakPacketsReceived, SelectiveNnakPacketsReceived,
  ParityNnaksReceived, SelectiveNnaksReceived, NnakErrors);

struct InputDatagram {
  ZmRef<ZiIOBuf>	buf;
  ZiSockAddr		src;
  ZiSockAddr		dst;
};

class Cxn : public ZmHeap<Cxn> {
friend ZuStringT<"Zmq.PGM.Cxn"> ZmHeapID(Cxn *);

public:
  ZuDerive(Output, (ZmFn<ssize_t(const ZiSockAddr &, bool, ZmRef<ZiIOBuf>)>));
  static constexpr unsigned IngressLimit = 1024;
  static constexpr uint16_t MaxTPDU = 1500;

  ~Cxn();
  InitResult init(const PGMCf &, Zi::IOBufAllocator *app, Zi::IOBufAllocator *wire);
  StartResult start(Output);

  const ZiMReq &membership() const { return m_membership; }
  uint16_t udpPort() const { return m_txGroup.port(); }
  unsigned limit() const { return m_maxAPDU; }
  unsigned mps() const { return m_maxTSDU; }

  // Rx worker
  void enqueue(InputDatagram &&);
  int receiveMessage(MsgVec &, size_t &bytes);
  Time pollDelay() const;
  bool resetHeartbeat(Time sent);

  // Tx worker
  int send(ZuBSpan apdu, size_t *written);
  int sendPublication(Zi::IOQueue &, unsigned length, size_t *written);

  // Each worker reads its own blocked byte count.
  Time sendDelay(bool receive);

private:
  ZmListDerive(Ingress, InputDatagram, ZmListHeapID<"Zmq.PGM.Ingress">);

  // Fast initial loss discovery followed by ambient source announcements.
  static constexpr unsigned Heartbeat[] = {
    fromMS(100), fromMS(100), fromMS(200), fromMS(400), fromMS(800), fromMS(1600)
  };
  static constexpr unsigned SpmAmbient = fromSecs(10);
  static constexpr unsigned PeerExpiry = fromSecs(300);
  static constexpr unsigned SpmrExpiry = fromMS(250);
  static constexpr Time NakBackoff = fromMS(20);
  static constexpr Time NakRepeat = fromMS(100);
  static constexpr Time NakRdata = fromMS(100);
  static constexpr unsigned NakDataRetries = 5;
  static constexpr unsigned NakNcfRetries = 5;

  struct PendingSend {
    PacketState		  *skb;
    size_t		  apduLength;
    size_t		  dataOffset;
    size_t		  tsduLength;
    uint32_t		  firstSqn;
    uint32_t		  checksum;
    bool		  rateLimited;
  };

  // Datagram allocation and transport
  unsigned pktOffset(bool fragment) const;
  unsigned routerAlertBytes() const;
  unsigned wireCapacity() const;
  ZmRef<ZiIOBuf> wireBuffer(unsigned length);
  PacketState *allocateOriginal();
  bool dequeue(PacketState &, ZiSockAddr &src, ZiSockAddr &dst);
  ssize_t send_packet(
    bool limit, Rate *minor, bool alert, size_t length,
    const ZiSockAddr &to, ZmRef<ZiIOBuf> backing);

  // Publications
  size_t source_max_tsdu(bool fragment) const;
  int send_odata_copy(ZuBSpan tsdu, size_t *written);
  int sendSmall(Zi::IOQueue &, unsigned length, size_t *written);
  uint32_t copyPublication(Zi::IOQueue &, ZuSpan<uint8_t> dst);

  // Packet dispatch
  bool on_pgm(PacketState *, const ZiSockAddr &src, const ZiSockAddr &dst, Peer **);
  bool on_upstream(PacketState *);
  bool on_downstream(PacketState *, const ZiSockAddr &src, const ZiSockAddr &dst, Peer **);
  bool on_peer(PacketState *, Peer **);
  bool on_data(Peer *, PacketState *);
  bool on_poll(Peer *, PacketState *);
  bool on_general_poll(Peer *, PacketState *);

  // Peer lifetime and delivery
  Peer *addPeer(const TSI &id, const ZiSockAddr &src, const ZiSockAddr &dst, Time now);
  void unlinkPeer(Peer *);
  void peer_set_pending(Peer *);
  int flush_peers_pending(MsgVec **, const MsgVec *end, size_t *bytes, unsigned *count);
  void cancel_skb(Peer *, const PacketState *, Time now);

  // Source path messages
  bool on_spm(Peer *, PacketState *);
  bool on_spmr(Peer *, PacketState *);
  bool send_spm(int flags);
  bool send_spmr(Peer *);

  // Repair requests, confirmations and retransmission
  bool on_nak(PacketState *);
  bool on_nnak(PacketState *);
  bool on_peer_nak(Peer *, PacketState *);
  bool on_ncf(Peer *, PacketState *);
  bool send_nak(Peer *, const Nak &, bool parity = false);
  bool send_ncf(const Nak &, bool parity);
  bool schedule_proactive_nak(uint32_t group);
  bool on_deferred_nak();
  bool send_rdata(ZuBSpan original, uint32_t checksum);

  // Congestion feedback
  bool is_acker(const Peer *, const PacketState *) const;
  bool on_opt_pgmcc_feedback(const PacketState *, const OptPgmccFeedback *);
  bool on_ack(PacketState *);
  void addAck(Peer *, Time expiry);
  void removeAck(Peer *);
  bool send_ack(Peer *, Time now);

  // Deadlines and retry state
  bool dispatchTimers();
  Time min_receiver_expiry(Time expiration);
  bool check_peer_state(Time now);
  uint32_t ack_rb_ivl();
  uint32_t nak_rb_ivl();
  bool ack_rb_state(Peer *, Time now);
  bool nak_rb_state(Peer *, Time now);
  void nak_rpt_state(Peer *, Time now);
  void nak_rdata_state(Peer *, Time now);

private:
  // Session and multicast endpoints
  ZiSockAddr		m_localAddr;
  ZiSockAddr		m_txGroup;
  ZiMReq		m_membership;
  TSI			m_tsi{};
  uint32_t		m_randNodeId = 0;
  sa_family_t		m_family = 0;
  ZuBigEndian<uint16_t>	m_dport{};

  // Lifecycle and transport capabilities
  bool			m_isBound = false;
  bool			m_isConnected = false;
  bool			m_isNonblocking = false;
  bool			m_canSendData = false;
  bool			m_canSendNak = false;
  bool			m_canRecvData = false;

  // Zi buffers and datagram submission
  Output		m_output;
  Zi::IOBufAllocator	*m_appAllocator = nullptr;
  Zi::IOBufAllocator	*m_wireAllocator = nullptr;

  // Message and packet limits in bytes
  size_t		m_ipHeaderLen = 0;
  unsigned		m_maxAPDU = 0;
  uint16_t		m_maxTSDU = 0;
  uint16_t		m_maxFragment = 0;

  // Rx and Tx use the same packet count.
  unsigned		m_windowSize = 0;

  // Aggregate, original data and repair rate limits
  Rate			m_rateControl;
  Rate			m_odataRateControl;
  Rate			m_rdataRateControl;
  ssize_t		m_odataMaxRte = 0;
  ssize_t		m_rdataMaxRte = 0;
  bool			m_isControlledSpm = false;
  bool			m_isControlledOdata = false;
  bool			m_isControlledRdata = false;

  // Forward error correction
  uint8_t		m_rsN = 0, m_rsK = 0;
  uint8_t		m_rsProactiveH = 0;
  bool			m_useProactiveParity = false;
  bool			m_useOndemandParity = false;
  bool			m_useVarPktlen = false;

  // Tx retains the original while a publication is in flight.
  alignas(Zm::CacheLineSize)
  PacketState		m_original;
  PendingSend		m_pendingSend{};
  size_t		m_txBlockedBytes = 0;
  bool			m_awaitingOriginal = false;
  bool			m_apduBlocked = false;

  // Shared by Tx publication and Rx repair processing.
  alignas(Zm::CacheLineSize)
  TxWindow		m_window;

  // Rx delivery and peer tracking
  alignas(Zm::CacheLineSize)
  Ingress		m_incoming;
  PeerOrder		m_peers;
  PendingPeers		m_pendingPeers;
  PeerAcks		m_pendingAcks;
  ZmRef<PeerIndex>	m_peerIndex;
  Peer			*m_lastPeer = nullptr;
  size_t		m_rxBlockedBytes = 0;
  unsigned		m_lastCommit = 0;
  bool			m_rxRepairBlocked = false;
  bool			m_isReset = false;
  bool			m_isAbortOnReset = false;

  // Rx deadlines and source path messages, in microseconds
  Time			m_nextPoll = 0;
  Time			m_nextAmbientSpm = 0;
  Time			m_nextHeartbeatSpm = 0;
  unsigned		m_spmHeartbeatState = 0; // Next interval index, zero when idle
  uint32_t		m_spmSqn = 0;

  // Congestion control and ACK tracking
  ZiIP			m_ackerNla;
  uint64_t		m_ackerLoss = 0;
  Time			m_ackExpiry = 0, m_ackExpiryIvl = 0, m_ackBoIvl = 0;
  uint32_t		m_cwndSize = 0, m_ssthresh = 0, m_tokens = 0;
  uint32_t		m_ackRxMax = 0, m_ackBitmap = 0;
  uint32_t		m_acksAfterLoss = 0, m_suspendedSqn = 0;
  unsigned		m_ackCP = 0;
  bool			m_usePgmcc = false;
  bool			m_isCongested = false;
  bool			m_isPendingCrqst = false;

  // Rx control traffic and Tx publications both contribute to BytesSent.
  ZmAtomic<uint32_t>	m_cumulativeStats[TxCounter::N];
};

} // PGMImpl
} // Zmq

#endif /* ZmqPGMCxn_HH */

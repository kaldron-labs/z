//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Common TCP connection implementation

#ifndef ZutcpCxn_HH
#define ZutcpCxn_HH

#ifndef ZutcpLib_HH
#include <zof/ZutcpLib.hh>
#endif

#include <zof/ZuObject.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmList.hh>
#include <zof/ZmScratch.hh>
#include <zof/ZtString.hh>
#include <zof/ZiLog.hh>
#include <zof/ZutcpTypes.hh>
#include <zof/ZutcpBuf.hh>
#include <zof/ZutcpPQueue.hh>
#include <zof/ZutcpConnectionUtil.hh>
#include <zof/ZutcpSched.hh>
#include <zof/ZutcpRecovery.hh>
#include <zof/ZutcpPath.hh>
#include <zof/ZutcpSock.hh>
#include <zof/ZutcpDiag.hh>
#include <zof/Zutcp_.hh>

#include <zof/ZuSpan.hh>

#include <zof/ZmAtomic.hh>

#include <zof/ZutcpTFO.hh>

namespace Zutcp {

ZtEnumStruct(ZutcpAPI, CxnTimer, int8_t,
  Connect,
  User,
  CloseDrain,
  FinWait,
  AckDelay,
  Loss,
  PTO,
  RTO,
  Persist,
  Pace,
  Idle,
  HeartBeat,
  PMTUD,
  TxRetry);

ZtEnumStruct(ZutcpAPI, TcpCloseState, int8_t,
  Open, CloseWait, FinWait1, FinWait2, Closing, LastAck, TimeWait, Closed);

struct LinkCloseState {
  uint64_t		error = 0;
  bool			closed = false;
  bool			application = false;
};
struct LinkStateSnapshot {
  uint64_t		error = 0;
  LinkState::T		state = LinkState::Closed;
  bool			closed = false;
  bool			application = false;
};

namespace TxQueueState {
  inline constexpr uint64_t Closed = uint64_t(1)<<63;
  inline constexpr uint64_t CountMask = Closed - 1;
}

struct TCPOrigins {
  uint32_t local = 0, peer = 0;
  bool localKnown = false, peerKnown = false, server = false;
};

struct AckSnapshot {
  uint64_t byteNext = 0;
  TCPOptions options;
};
struct TxAckWork {
  AckSnapshot ack;
  uint64_t gen = 0, previousByteAck = 0;
  AckGrowth growth;
  PktAckBatch byteBatch, fallbackBatch;
  PktSACKBatch sackBatch;
  PktSACKLossBatch sackLossBatch;
  RackLossBatch rackBatch;
  ZuTime ackTime, rtoDeadline;
  RxSpan sacks[TCPOptions::MaxSACKBlocks] = {};
  unsigned sackCount = 0;
  uint64_t sackAckFence = 0;
  bool bytePhase = false, byteProgress = false, ecnValidated = false;
  bool congestionOpened = false, retransmit = false, tcpECE = false;
  bool windowUpdate = false, tcpAck = true, duplicateAck = false;
  bool sackMarked = false, sackPhase = false, fallbackLoss = false;
};

struct TimerState {
  ZmScheduler::Timer *timer;
  ZuTime *deadline;
};

// Tx publishes the monotonic sent ACK; Rx reads without scheduling mirror updates.
// Reset invalidates the epoch before publishing any replacement values.
struct alignas(Zm::CacheLineSize) TxReadView {
  ZmAtomic<uint64_t> gen{U64Null}, sentAck{0}, synEnd{U64Null};

  void reset(uint64_t generation) {
    gen = U64Null;
    sentAck = 0; synEnd = U64Null;
    gen = generation;
  }
  bool read(uint64_t generation, uint64_t &sent_) const {
    if (uint64_t(gen) != generation) return false;
    sent_ = sentAck;
    return uint64_t(gen) == generation;
  }
};

// Rx publishes one coherent ordinary peer ACK; Tx never mutates its payload.
// Atomic payload stores/loads also release/acquire: observing a new payload
// orders the preceding odd version before the reader's final version check.
struct alignas(Zm::CacheLineSize) PeerAckView {
  ZmAtomic<uint64_t> gen{U64Null}, version{0}, seqAck{0}, detail{0};

  void reset(uint64_t generation) {
    gen = U64Null;
    version = 0; seqAck = 0; detail = 0;
    gen = generation;
  }
  void publish(const TCPHeader &header) {
    auto serial = version.load_() + 2;
    version = serial - 1;
    seqAck = (uint64_t(header.seq) << 32) | header.ack;
    detail = uint64_t(header.window) | (uint64_t(header.flags) << 16) |
      (uint64_t(header.options.flags & TCPOptions::TS) << 24) |
      (uint64_t(header.options.tsecr) << 32);
    version = serial;
  }
  bool read(uint64_t generation, uint64_t &serial, TCPHeader &header) const {
    if (uint64_t(gen) != generation) return false;
    serial = version;
    if (!serial || (serial & 1)) return false;
    uint64_t pair = seqAck, fields = detail;
    if (uint64_t(version) != serial || uint64_t(gen) != generation) return false;
    header = TCPHeader{.seq = uint32_t(pair >> 32), .ack = uint32_t(pair),
      .window = uint16_t(fields), .flags = uint8_t(fields >> 16),
      .options = TCPOptions{.flags = unsigned(fields >> 24) & TCPOptions::TS,
        .tsecr = uint32_t(fields >> 32)}};
    return true;
  }
};

// Rx appends ordinary peer ACKs while their Tx callback is still queued.
struct TCPAckBatch {
  struct Entry {
    uint32_t seq, ack, tsecr;
    uint16_t window;
    uint8_t flags;
    bool timestamp : 1, data : 1;
  };
  enum { Capacity = 8, CountBits = 4, CountMask = (1U << CountBits) - 1 };
  static constexpr unsigned PeerActivity = 1U << 31, Reading = ~0U;
  // The count, delayed ACK byte threshold and peer timer refresh are claimed
  // together when Tx seals the published entries.
  ZmAtomic<unsigned> state{0};
  Entry entries[Capacity];
};

// Rx publishes monotonic acceptance/credit. A stale limit only narrows the
// advertised window; it cannot grant credit beyond Rx's current limit.
struct alignas(Zm::CacheLineSize) RxReadView {
  ZmAtomic<uint64_t> gen{U64Null}, next{0}, limit{0}, stamp{0}, sack{0};

  void reset(uint64_t generation) {
    gen = U64Null;
    next = 0; limit = 0; stamp = 0; sack = 0;
    gen = generation;
  }
};

// Only nonempty SACK reports need a coherent, immutable full option snapshot.
struct RxSACKView {
  uint64_t gen = U64Null, serial = 0, next = 0, limit = 0;
  TCPOptions options;
  bool ece = false;
};

// Bound owner turns while keeping retained recovery work on its existing queues.
enum { TxFlushBatch = 64 };
enum { RecoveryScanBatch = 256 };
enum { SuspiciousDataThreshold = 8 };
enum { DefaultTxQueueMax = 4096 };

template <typename App, typename Impl, typename TxBufAlloc_>
class Cxn_ :
  public Zutcp_::ServerLinks::Node,
  public ZmPQRx<Cxn_<App, Impl, TxBufAlloc_>,
    DataRxPQueue, ZmPQRxGapIgnore<>> {
friend struct TCPStateTest;

public:
  using Cxn::mxCxn;

  using Self = Cxn_<App, Impl, TxBufAlloc_>;
  using TxBufAlloc = TxBufAlloc_;
  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }
  unsigned txQueueMax() const { return m_txQueueMax; }
  unsigned dataMPS() const { return unsigned(m_writeMPS); }

  Cxn_(App *app, bool isServer = false) :
    m_app{app}, m_isServer{isServer} {
    m_txRead.reset(m_txDataGen);
    m_rxRead.reset(m_rxDataGen);
    m_peerAckView.reset(m_rxDataGen);
    initLinkState(LinkState::Starting);
  }
  ~Cxn_() {
    clearCallbacks();
    assert(!timersActive());
  }

  void clearCallbacks() { }
  void closedRx(bool) { }
  void retireLinkRoutes() { }
  enum { BatchTx = false };
  bool earlyData() const { return false; }
  uint32_t maxEarlyData() const { return 0; }
  bool allowEarlyStream(uint64_t, bool) const { return false; }
  void earlyDataAccepted() { }
  void earlyDataRejected() { }

  App *app() const { return m_app; }

  bool isServer() const { return m_isServer; }
  bool closed() const {
    switch (publicLinkState()) {
      case LinkState::Closing:
      case LinkState::Draining:
      case LinkState::Closed:
	return true;
      default:
	return false;
    }
  }
  void abortRx() override { disconnect(false); }
  bool established() const override {
    return publicLinkState() == LinkState::Established;
  }
  uint64_t closeError() const { return m_publicCloseError.load_(); }
  uint64_t rxDataCreditUsed() const { return m_rxDataCredit.used(); }
  uint64_t rxDataCreditLimit() const { return m_rxDataCredit.limit(); }
  uint64_t rxDataCreditAvailable() const { return m_rxDataCredit.available(); }
  uint64_t rxDataRetired() const { return m_rxRetired; }

public:
  void rxReset(uint64_t, uint64_t) { }
  void txReset(uint64_t, uint64_t) { }
  void txStopped(uint64_t) { }
  void rxDequeued() { if (rxQueued()) processRx(); }

protected:
  void dataWritable() {
    m_txReady = true;
    updatePersist();
    updateUserTimeout_();
  }
  bool takeTxReady() {
    bool ready = m_txReady;
    m_txReady = false;
    return ready;
  }
  void scheduleData() {
    app()->txRun([link = impl(), gen = dataGen()] {
      if (gen != link->dataGen() || link->disconnecting()) return;
      link->dataWritable();
      link->flushTx();
    });
  }
  void clearWritableData() { m_txReady = false; }

protected:
public:

protected:

  void closeState(uint64_t errorCode = 0, bool application = false) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP close initiation outside Rx thread", return);
    closingCxnRx();
    m_rxAppClose = LinkCloseState{
      .error = errorCode,
      .closed = true,
      .application = application};
    m_publicCloseError = errorCode;
    closeLinkStateRx();
    publishLinkSnapshotTx();
    cancelTimers();
  }
  void closeStateTx(uint64_t errorCode = 0, bool application = false) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx close initiation outside Tx thread", return);
    m_txAppClose = LinkCloseState{
      .error = errorCode,
      .closed = true,
      .application = application};
    m_txLinkState = LinkState::Closing;
    LinkStateSnapshot snapshot = linkSnapshotTx();
    cancelTimers_();
    app()->rxRun([link = impl(), snapshot]() mutable {
      if (link->disconnecting()) return;
      link->applyCloseSnapshotRx(snapshot);
    });
  }
  void applyCloseSnapshotRx(LinkStateSnapshot snapshot) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP close snapshot apply outside Rx thread", return);
    if (snapshot.state < m_rxLinkState ||
	(snapshot.state == m_rxLinkState && m_rxAppClose.closed))
      return;
    closeDataRx();
    m_rxAppClose = LinkCloseState{
      .error = snapshot.error,
      .closed = snapshot.closed,
      .application = snapshot.application};
    m_publicCloseError = snapshot.error;
    switch (snapshot.state) {
      case LinkState::Draining:
	drainLinkStateRx();
	break;
      case LinkState::Closed:
	closedLinkStateRx();
	break;
      default:
	closeLinkStateRx();
	break;
    }
  }

public:
  bool disconnect(bool peer = false) {
    if (m_disconnecting.xch(1)) return false;
    disconnect_(peer, []() { });
    return true;
  }
  template <typename L>
  void disconnect_(bool peer, L &&l) {
    closeTxAdmission();
    m_disconnecting = 1;
    app()->txRun([link = impl(), peer, l = ZuFwd<L>(l)]() mutable {
      link->delTimers();
      link->Self::disconnected(peer, ZuMv(l));
    });
  }
  void disconnecting(bool disconnecting) {
    m_disconnecting = unsigned(disconnecting);
  }
  bool disconnecting() const { return m_disconnecting.load_(); }
  void closeForInvalidData(TransportError::T error) {
    ++m_rxDiag.suspectDataCloses;
    m_suspiciousDataClosed = true;
    if (!m_rxAppClose.closed) {
      abortLocalRx(error, [link = impl()] { link->tcpResetAbort(false); });
    }
  }
  void noteInvalidData(
    TransportError::T error, bool closedData = false, bool immediate = false) {
    ++m_rxDiag.failures;
    (void)closedData;
    if (m_suspiciousDataClosed) return;
    if (immediate || ++m_suspiciousDataFrames >= SuspiciousDataThreshold)
      closeForInvalidData(error);
  }
  Zutcp::LinkInfo linkInfo() const { return linkInfo_(); }

protected:
  bool stageReuseISNRx(uint32_t localISN, uint64_t evidenceID) {
    ZiAssert(rxInvoked(), "Zutcp", (), "TCP reuse staging outside Rx", return false);
    if (!evidenceID || (m_rxOrigins.localKnown && m_rxOrigins.local != localISN) ||
	(m_reuseEvidenceRx && m_reuseISNRx != localISN)) return false;
    m_reuseISNRx = localISN;
    m_reuseEvidenceRx = evidenceID;
    return true;
  }
  bool reusePendingRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (), "TCP reuse state outside Rx", return false);
    return m_reuseEvidenceRx;
  }
  void discardUnadoptedRx() {
    ZiAssert(rxInvoked(), "Zutcp", (), "unadopted owner release outside Rx", return);
    ZmAssert_(!admission);
    app()->txRun([link = ZmRef{impl()}]() mutable {
      link->app()->rxRun([link = ZuMv(link)]() mutable { link = nullptr; });
    });
  }
  bool setTCPOriginsRx(TCPOrigins origins) {
    ZiAssert(rxInvoked(), "Zutcp", (), "TCP origin selection outside Rx", return false);
    if ((m_rxOrigins.localKnown || m_rxOrigins.peerKnown) &&
	m_rxOrigins.server != origins.server) return false;
    if ((m_rxOrigins.localKnown && origins.localKnown && m_rxOrigins.local != origins.local) ||
	(m_rxOrigins.peerKnown && origins.peerKnown && m_rxOrigins.peer != origins.peer))
      return false;
    if (m_rxOrigins.localKnown) {
      origins.local = m_rxOrigins.local;
      origins.localKnown = true;
    }
    if (m_rxOrigins.peerKnown) {
      origins.peer = m_rxOrigins.peer;
      origins.peerKnown = true;
    }
    m_rxOrigins = origins;
    app()->txRun([link = impl(), origins, gen = dataGen()] {
      link->installTCPOriginsTx(origins, gen);
    });
    return true;
  }
  void installTCPOriginsTx(TCPOrigins origins, uint64_t gen) {
    ZiAssert(txInvoked(), "Zutcp", (), "TCP origin installation outside Tx", return);
    if (gen != dataGen() || gen != m_txDataGen || disconnecting()) return;
    if ((m_txOrigins.localKnown || m_txOrigins.peerKnown) &&
	m_txOrigins.server != origins.server) return;
    if ((m_txOrigins.localKnown && (!origins.localKnown || m_txOrigins.local != origins.local)) ||
	(m_txOrigins.peerKnown && (!origins.peerKnown || m_txOrigins.peer != origins.peer)))
      return;
    m_txOrigins = origins;
  }
  bool initTCPOriginsRx(bool server, const ZiSockAddr &local, const ZiSockAddr &remote) {

    TCPOrigins origins = m_rxOrigins;
    origins.server = server;
    if (!origins.localKnown) {
      auto stack = app();
      if (!stack || !stack->chooseISN(local, remote, origins.local)) return false;
      origins.localKnown = true;
    }
    return setTCPOriginsRx(origins);
  }
  bool initialTCPHeader(TCPHeader &header, bool syn, bool sampled = false) const {
    if (!m_txOrigins.localKnown || (m_txOrigins.server && !m_txOrigins.peerKnown)) return false;
    if (!sampled && !refreshTCPRx(syn)) return false;
    header = tcpHeader(nullptr, true);
    if (!syn) {
      header.seq = uint32_t(m_txOrigins.local + 1 +
	(m_txTFOEnd && !m_txTFOFinalAckSent ? m_txAckd : m_txNext));
      return m_txOrigins.peerKnown && m_tcpSynSent;
    }
    uint64_t window = m_txRxLimit > m_txRxNext ? m_txRxLimit - m_txRxNext : 0;
    header.window = uint16_t(window > 65535 ? 65535 : window);
    header.options = m_tcpSynSent ? m_txSYNOptions : m_txLocalTCPOptions;
    if (header.options.flags & TCPOptions::TS) {
      auto stack = app();
      if (!stack || !stack->tcpTimestamp(transportNow(), header.options.tsval)) return false;
      header.options.tsecr = m_txOrigins.server ? m_txRxOptions.tsecr : 0;
    }
    header.seq = m_txOrigins.local;
    header.flags = m_txOrigins.server ? 0x12 : 0x02;
    if (m_txOrigins.server ? m_txECN : app()->ecn())
      header.flags |= m_txOrigins.server ? 0x40 : 0xc0;
    header.ack = m_txOrigins.server ? uint32_t(m_txOrigins.peer + 1 + m_txRxNext) : 0;
    return true;
  }
  static unsigned tcpScale(uint64_t window) {
    unsigned scale = 0;
    while (scale < TCPOptions::MaxScale && window > (uint64_t(65535)<<scale)) ++scale;
    return scale;
  }
  uint64_t tcpReceiveWindow() const {
    uint64_t next = rxByteNext();
    uint64_t window = m_rxDataCredit.limit() > next ? m_rxDataCredit.limit() - next : 0;
    uint64_t maximum = uint64_t(65535)<<m_rxTCPState.localScale;
    return window < maximum ? window : maximum;
  }
  TCPOptions rxTCPOptions() {
    TCPOptions options;
    if ((m_rxTCPState.flags & TCPOptions::TS) && m_rxTSKnown) {
      options.flags = TCPOptions::TS;
      options.tsecr = m_rxTSRecent;
    }
    if (m_rxTCPState.flags & TCPOptionState::SACKSend)
      m_rxSACK.fill(m_rxQueue, rxByteNext(), options);
    return options;
  }
  bool tcpRecentValid(ZuTime now) const {
    return m_rxTSKnown && (now < m_rxTSRecentTime ||
      now - m_rxTSRecentTime <= ZuTime{24*24*60*60});
  }
  bool receiveECN(const TCPHeader &header, EcnMark::T mark, uint64_t data) {
    if (!m_rxECN || (header.flags & 0x06)) return false;
    bool previous = m_rxECE;
    if (header.flags & 0x80) m_rxECE = false;
    if (data && mark == EcnMark::CE) m_rxECE = true;
    return previous != m_rxECE;
  }
  void receiveECE(uint64_t ack, ZuTime now) {
    if (!m_txECN || !*m_txECTSent) return;
    if (m_congestion.cwnd() <= m_congestion.maxDatagram()) {
      m_txECNHold = now + m_dataRto.timeout(m_rtt, app()->rtoParams());
      m_dataRto.sent(now, m_rtt, app()->rtoParams(), true);
      scheduleDataRto();
    }
    if (m_txECNResponse && ack <= m_txECNEnd) return;
    m_txECNResponse = true;
    m_txECNEnd = m_txNext;
    m_txCWR = true;
    m_congestion.ecnEventAt(uint64_t(m_txECTSent.microsecs()), uint64_t(now.microsecs()));
    noteCongestionReduction();
  }
  void noteCongestionReduction() {
    if (ZuUnlikely(app()->congestionControl())) {
      auto epoch = m_congestion.epoch();
      if (m_txECNEpoch == epoch) return;
      m_txECNEpoch = epoch;
      if (!m_txECN) return;
      m_txCWR = m_txECNResponse = true;
      m_txECNEnd = m_txNext;
    }
  }
  bool pacingReady() {
    if (ZuUnlikely(app()->congestionControl())) {
      if (*m_txECNHold && transportNow() < m_txECNHold) { scheduleDataRto(); return false; }
      if (!establishedTx() || m_pacer.canSend(nowUS())) return true;
      scheduleCxnTimer("pacing", CxnTimer::Pace, intervalUS(m_pacer.nextSendTime()),
	ZmScheduler::Advance, &m_paceTimer);
      return false;
    }
    return true;
  }
  void cancelPace() { cancelTimer(CxnTimer::Pace, &m_paceTimer); }
  bool timestampAllowed(const TCPHeader &header, ZuTime now) {
    if (!(m_rxTCPState.flags & TCPOptions::TS) || (header.flags & 0x04)) return true;
    if (!(header.options.flags & TCPOptions::TS)) return false;
    uint32_t distance = header.options.tsval - m_rxTSRecent;
    if (ZuUnlikely(distance >= uint32_t(0x80000000) && tcpRecentValid(now))) {
      replyTCPWindow();
      return false;
    }
    return true;
  }
  bool timestampReceived(const TCPHeader &header, ZuTime now) {
    if (!(m_rxTCPState.flags & TCPOptions::TS) ||
	!(header.options.flags & TCPOptions::TS) || (header.flags & 0x04)) return false;
    // The receive path has already accepted this timestamp on the Rx owner.
    uint64_t sent;
    if (!readSentAck(sent)) return false;
    if (int32_t(header.seq - uint32_t(sent)) <= 0 || !tcpRecentValid(now)) {
      bool changed = !m_rxTSKnown || header.options.tsval != m_rxTSRecent;
      m_rxTSRecent = header.options.tsval;
      m_rxTSRecentTime = now;
      m_rxTSKnown = true;
      return changed;
    }
    return false;
  }
  bool readSentAck(uint64_t &sent) const {
    auto gen = m_rxDataGen;
    return gen == dataGen() && m_txRead.read(gen, sent) && gen == dataGen();
  }
  void installTCPOptionsRx(const TCPHeader &header) {
    if (m_rxOptionsSet) return;
    TCPOptions local = m_localTCPOptions;
    if (m_rxOrigins.server) {
      if (!(header.options.flags & TCPOptions::WS)) local.flags &= ~TCPOptions::WS;
      if (!(header.options.flags & TCPOptions::TS)) local.flags &= ~TCPOptions::TS;
    }
    m_rxECN = app()->ecn() && (m_rxOrigins.server ?
      (header.flags & 0xc0) == 0xc0 : (header.flags & 0xc0) == 0x40);
    m_rxTCPState = local.negotiate(header.options);
    m_rxOptionsSet = true;
    if (m_rxTCPState.flags & TCPOptions::TS) {
      m_rxTSKnown = true;
      m_rxTSRecent = header.options.tsval;
      m_rxTSRecentTime = transportNow();
    }
    app()->txRun([link = impl(), local, state = m_rxTCPState, ecn = m_rxECN, gen = m_rxDataGen] {
      if (gen != link->dataGen() || gen != link->m_txDataGen || link->disconnecting()) return;
      link->m_txTCPState = state;
      link->m_txECN = ecn;
      link->m_txOptionsSet = true;
      link->m_txLocalTCPOptions = local;
    });
  }
  void sentTCPTx(const TCPHeader &header, uint64_t next = U64Null,
      uint64_t sentSerial = U64Null) {

    if ((header.flags & 0x02) && !m_tcpSynSent) {
      m_txSYNOptions = header.options;
      m_txSYNOptions.tsval = m_txSYNOptions.tsecr = 0;
    }
    if (header.options.flags & TCPOptions::TS) {
      if (m_txTSKnown && m_txLastTS == header.options.tsval) {
	m_txAmbiguousTS = header.options.tsval;
	m_txAmbiguousTSKnown = true;
      }
      m_txLastTS = header.options.tsval;
      m_txTSKnown = true;
    }
    if (ZuNull(next)) return;
    auto serial = sentSerial != U64Null ? sentSerial : m_txRxSerial;
    bool dsack = header.options.dsack(header.ack);
    if (!(header.flags & 0x04) && next > m_txPeerFinAck) m_txPeerFinAck = next;
    if (!dsack) return;
    app()->rxRun([link = impl(), serial, gen = m_txDataGen] {
      if (gen != link->dataGen() || gen != link->m_rxDataGen || link->disconnecting()) return;
      link->m_rxSACK.sent(serial, true);
    });
  }

  bool normalizeTCPRx(const TCPHeader &wire, TCPHeader &header) const {
    ZiAssert(rxInvoked(), "Zutcp", (), "TCP normalization outside Rx", return false);
    header = wire;

    if (!m_rxOrigins.localKnown || !m_rxOrigins.peerKnown || (wire.flags & 0x02)) return false;
    header.seq -= uint32_t(m_rxOrigins.peer + 1);
    if (wire.flags & 0x10) header.ack -= uint32_t(m_rxOrigins.local + 1);
    if (header.options.sackCount > TCPOptions::MaxSACKBlocks) header.options.sackCount = 0;
    for (unsigned i = 0; i < header.options.sackCount; ++i) {
      header.options.sack[i].left -= uint32_t(m_rxOrigins.local + 1);
      header.options.sack[i].right -= uint32_t(m_rxOrigins.local + 1);
    }
    return true;
  }
  TCPHeader tcpHeader(const SentFrameRef *ref = nullptr, bool sampled = false) const {
    if (!sampled && !refreshTCPRx()) return {};
    uint64_t window = m_txRxLimit > m_txRxNext ? m_txRxLimit - m_txRxNext : 0;
    window >>= m_txTCPState.localScale;
    TCPHeader header{.seq = uint32_t(m_txOrigins.local + 1 + m_txNext),
      .ack = uint32_t(m_txOrigins.peer + 1 + m_txRxNext),
      .window = uint16_t(window > 65535 ? 65535 : window), .flags = 0x10};
    if (ref) {
      header.seq = uint32_t(m_txOrigins.local + 1 + ref->offset);
      if (ref->length) header.flags |= 0x08;
      if (ref->fin) header.flags |= 0x01;
    }
    if (m_txECN && m_txEchoECE) header.flags |= 0x40;
    if (ref && ref->offset >= m_txNext && m_txECN && m_txCWR) header.flags |= 0x80;
    header.options = m_txRxOptions;
    if (header.options.flags & TCPOptions::TS) {
      auto stack = app();
      if (!stack || !stack->tcpTimestamp(transportNow(), header.options.tsval))
	header.options.flags &= ~TCPOptions::TS;
    }
    for (unsigned i = 0; i < header.options.sackCount; ++i) {
      header.options.sack[i].left += uint32_t(m_txOrigins.peer + 1);
      header.options.sack[i].right += uint32_t(m_txOrigins.peer + 1);
    }
    return header;
  }
  uint64_t rxTCPNextTx() const {
    uint64_t gen = m_txDataGen;
    if (ZuUnlikely(gen != dataGen() || uint64_t(m_rxRead.gen) != gen)) return 0;
    uint64_t next = m_rxRead.next;
    return gen == dataGen() && uint64_t(m_rxRead.gen) == gen ? next : 0;
  }
  bool refreshTCPRx(bool syn = false) const {
    uint64_t gen = m_txDataGen;
    if (ZuUnlikely(gen != dataGen() || uint64_t(m_rxRead.gen) != gen)) return false;
    // SYN options carry the negotiated SACK-permitted bit. Waiting for a
    // queued SACK-block report can discard the response to a duplicate TFO SYN.
    uint64_t sack = syn ? 0 : uint64_t(m_rxRead.sack);
    if (ZuUnlikely(sack)) {
      if (m_txSACK.gen != gen || m_txSACK.serial != sack) return false;
      m_txRxNext = m_txSACK.next;
      m_txRxLimit = m_txSACK.limit;
      m_txRxSerial = m_txSACK.serial;
      m_txRxOptions = m_txSACK.options;
      m_txEchoECE = m_txSACK.ece;
    } else {
      uint64_t next = m_rxRead.next;
      uint64_t limit = m_rxRead.limit;
      uint64_t stamp = m_rxRead.stamp;
      m_txRxNext = next;
      m_txRxLimit = limit;
      m_txRxSerial = 0;
      m_txRxOptions = TCPOptions{.flags = unsigned(stamp >> 32) & TCPOptions::TS,
        .tsecr = uint32_t(stamp)};
      m_txEchoECE = bool(stamp & (uint64_t(1) << 40));
    }
    return (syn || sack == uint64_t(m_rxRead.sack)) && gen == dataGen() &&
      uint64_t(m_rxRead.gen) == gen;
  }
  bool tcpWindowDirty() const {
    if (m_windowDirty) return true;
    if (m_txDataGen != dataGen() || uint64_t(m_rxRead.gen) != m_txDataGen)
      return false;
    return uint64_t(m_rxRead.next) > m_txLastAckSentNext ||
      uint64_t(m_rxRead.limit) > m_txLastAckSentLimit;
  }
  void publishTCPEcho() {
    auto options = rxTCPOptions();
    bool ece = m_rxECE;
    auto next = rxByteNext(), limit = m_rxDataCredit.limit();
    uint64_t gen = m_rxDataGen;
    uint64_t stamp = uint64_t(options.tsecr) | (uint64_t(options.flags) << 32) |
      (uint64_t(ece) << 40);
    if (ZuUnlikely(options.sackCount) &&
	(m_rxRead.sack.load_() != m_rxWindowSerial || !m_rxWindowSerial ||
	 next != m_rxRead.next.load_() || limit != m_rxRead.limit.load_() ||
	 stamp != m_rxRead.stamp.load_() || options.sackCount != m_rxSACKCount ||
	 memcmp(options.sack, m_rxSACKBlocks, options.sackCount * sizeof(SACKBlock)))) {
      m_rxBatchOpen = false;
      m_rxSACKCount = options.sackCount;
      memcpy(m_rxSACKBlocks, options.sack, options.sackCount * sizeof(SACKBlock));
      uint64_t serial = ++m_rxWindowSerial;
      // A Tx reader cannot combine SACK edges from one report with another
      // report's cumulative ACK. The uncommon report remains one value event.
      m_rxRead.sack = serial;
      app()->txRun([link = impl(), snapshot = RxSACKView{
        gen, serial, next, limit, options, ece}] {
        if (snapshot.gen != link->dataGen() || snapshot.gen != link->m_txDataGen ||
            link->disconnecting()) return;
        link->m_txSACK = snapshot;
        if (link->txRangeCount() || link->m_ackPending || link->m_windowDirty)
          link->flushTx();
      });
    }
    if (m_rxRead.stamp.load_() != stamp) m_rxRead.stamp = stamp;
    if (m_rxRead.limit.load_() != limit) m_rxRead.limit = limit;
    if (m_rxRead.next.load_() != next) m_rxRead.next = next;
    if (!options.sackCount && m_rxRead.sack.load_()) m_rxRead.sack = 0;
  }
  void receiveTCP(const TCPHeader &header, bool incomingData = false) {
    if (!(header.flags & 0x10)) return;
    if (!app()->congestionControl() && publishPeerAck(header)) {
      m_rxBatchOpen = false;
      return;
    }
    // Repeats and window changes retain one ordered entry per wire ACK,
    // including when ordinary advancing ACKs use the cumulative view.
    if (!(header.flags & ~0x18U) && !header.options.sackCount &&
	!(header.options.flags & ~TCPOptions::TS) && establishedRx() &&
	batchPeerAck(header, incomingData)) return;
    // A full-header callback is an ordering boundary for later peer ACKs.
    m_rxBatchOpen = false;
    app()->txRun([link = impl(), header, incomingData, gen = m_rxDataGen] {
      if (gen != link->dataGen() || gen != link->m_txDataGen || link->disconnecting()) return;
      link->applyTCP(header, incomingData);
    });
  }
  ZuInline bool batchPeerAck(const TCPHeader &header, bool data) {
    unsigned state = m_ackBatch.state, n = state & TCPAckBatch::CountMask;
    if (n >= TCPAckBatch::Capacity || (n && !m_rxBatchOpen)) return false;
    m_ackBatch.entries[n] = {header.seq, header.ack, header.options.tsecr,
      header.window, header.flags, bool(header.options.flags & TCPOptions::TS), data};
    // If Tx sealed the prefix, it cannot read the unpublished slot. Order
    // this event after that callback using the ordinary full-header post.
    if (n) return m_ackBatch.state.cmpXch(state + 1, state) == state;
    m_ackBatch.state = 1;
    m_rxBatchOpen = true;
    app()->txRun([link = impl(), gen = m_rxDataGen] {
      link->consumeAckBatch(gen);
    });
    return true;
  }
  void consumeAckBatch(uint64_t gen) {
    unsigned state = m_ackBatch.state.xch(TCPAckBatch::Reading);
    unsigned n = state & TCPAckBatch::CountMask;
    for (unsigned i = 0; i < n; ++i) {
      if (gen != m_txDataGen || gen != dataGen() || disconnecting()) break;
      const auto &e = m_ackBatch.entries[i];
      applyTCP({.seq = e.seq, .ack = e.ack, .window = e.window, .flags = e.flags,
	.options = {.flags = e.timestamp ? unsigned(TCPOptions::TS) : 0U, .tsecr = e.tsecr}},
	e.data);
    }
    m_ackBatch.state = 0;
    if ((state & TCPAckBatch::PeerActivity) && gen == dataGen() && !disconnecting())
      notePeerPktTx();
    unsigned threshold = (state & ~TCPAckBatch::PeerActivity) >> TCPAckBatch::CountBits;
    if (threshold && gen == m_txDataGen && gen == dataGen() && !disconnecting())
      serviceTCPAck(true, false, threshold);
  }
  bool publishPeerAck(const TCPHeader &header) {
    auto next = tcpPosition(header.ack, m_rxPeerAck);
    bool advancing = !ZuNull(next) && next > m_rxPeerAck;
    bool ordered = !m_rxPeerKnown || int32_t(header.seq - m_rxPeerSeq) >= 0;
    bool ordinary = m_rxPeerKnown && header.window &&
      header.window == m_rxPeerWindow && ordered && advancing &&
      establishedRx() && !m_rxECN && !(header.flags & ~unsigned(0x18)) &&
      !header.options.sackCount;
    // Exceptions also advance the classification frontier. Repeated actual
    // ACKs must retain their individual duplicate/loss evidence on the full path.
    if (advancing) m_rxPeerAck = next;
    if (ordered) {
      m_rxPeerKnown = true;
      m_rxPeerSeq = header.seq;
      m_rxPeerWindow = header.window;
    }
    if (ZuUnlikely(!ordinary)) return false;
    m_peerAckView.publish(header);
    notifyPeerAck(m_rxDataGen);
    return true;
  }
  // Rx alone enrolls work and resets this generation-tagged gate.
  void notifyPeerAck(uint64_t gen) {
    auto tag = (gen << 1) | 1;
    ZmAtomic_release();
    if (m_peerAckRequest.xch(tag) == tag) return;
    app()->txRun([link = impl(), gen] { link->consumePeerAck(gen); });
  }
  void consumePeerAck(uint64_t gen) {
    if (gen != dataGen() || gen != m_txDataGen || disconnecting()) return;
    if (m_peerAckRequest.cmpXch(gen << 1, (gen << 1) | 1) != ((gen << 1) | 1))
      return;
    TCPHeader header;
    uint64_t serial;
    // A publication notified before the clear is complete and acquired above.
    // Any overlapping writer must finish and notify after the clear. It owns
    // the next wake, so a failed single read needs neither spin nor retry post.
    if (!m_peerAckView.read(gen, serial, header)) return;
    if (serial <= m_txPeerVersion) return;
    m_txPeerVersion = serial;
    // This publication represented fresh progress on Rx. Another event may
    // already have covered it; never manufacture a duplicate ACK from a retry.
    applyTCP(header, true, true);
  }
  void applyTCP(const TCPHeader &header, bool incomingData = false,
      bool summarized = false) {
    uint64_t next = tcpPosition(header.ack, m_txAckd);
    if (next > m_txNext) return;
    bool current = next >= m_txAckd && (!m_txWindowSet ||
      int32_t(header.seq - m_txWindowSeq) > 0 ||
      (header.seq == m_txWindowSeq && int32_t(header.ack - m_txWindowAck) >= 0));
    bool changed = false;
    if (current) {
      uint64_t window = uint64_t(header.window) <<
	((header.flags & 0x02) ? 0 : m_txTCPState.peerScale);
      uint64_t limit = next + window;
      changed = limit != m_txDataCredit.limit() || m_peerWindowZero != !header.window;
      bool reopened = m_peerWindowZero && header.window;
      m_txWindowSet = true;
      m_txWindowSeq = header.seq;
      m_txWindowAck = header.ack;
      m_peerWindowZero = !header.window;
      m_txDataCredit.advertise(limit);
      if (changed) dataWritable();
      if (reopened && m_txAckd < m_txNext)
	m_dataRto.sent(transportNow(), m_rtt, app()->rtoParams(), true);
      scheduleDataRto();
    }
    // Keep qualified window precedence even when a later exceptional ACK has
    // covered this snapshot, without resetting duplicate/loss evidence again.
    if (summarized && next <= m_txAckd && !changed) return;
    bool duplicate = current && !changed && !incomingData && header.window &&
      (header.flags & 0x1f) == 0x10 && next == m_txAckd;
    if ((establishedTx() || m_txTFOEnd) && (next > m_txAckd || changed || duplicate ||
	(m_txTCPState.flags & TCPOptionState::SACKReceive) ||
	(m_txECN && next >= m_txAckd && (header.flags & 0x40)))) {
      TxAckWork work;
	work.ack.byteNext = next;
      work.ack.options = header.options;
      work.tcpAck = true;
      work.duplicateAck = duplicate;
      work.tcpECE = m_txECN && next >= m_txAckd && (header.flags & 0x40);
      work.gen = m_txRuntimeGen;
      work.windowUpdate = changed;
      processAckTx(ZuMv(work));
    } else if (changed) {
      impl()->flowCredit();
      impl()->flushTx();
    }
  }

  bool txReady() const { return m_txReady; }

  bool establishedRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx lifecycle access outside Rx thread", return false);
    return m_rxLinkState == LinkState::Established;
  }
  bool establishedTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx lifecycle access outside Tx thread", return false);
    return m_txLinkState == LinkState::Established;
  }
  bool closingRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx lifecycle access outside Rx thread", return false);
    return m_rxLinkState == LinkState::Closing;
  }
  bool closingTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx lifecycle access outside Tx thread", return false);
    return m_txLinkState == LinkState::Closing;
  }
  bool debugLog() const {
#if defined(Zutcp_DEBUG) && ZiMultiplex_DEBUG
    return app()->mx()->debug();
#else
    return false;
#endif
  }
  bool drainingRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx lifecycle access outside Rx thread", return false);
    return m_rxLinkState == LinkState::Draining;
  }
  bool drainingTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx lifecycle access outside Tx thread", return false);
    return m_txLinkState == LinkState::Draining;
  }
  bool handshakeStartedRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx lifecycle access outside Rx thread", return false);
    return m_rxLinkState == LinkState::Handshaking ||
      m_rxLinkState == LinkState::Established;
  }
  bool handshakeStartedTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx lifecycle access outside Tx thread", return false);
    return m_txLinkState == LinkState::Handshaking ||
      m_txLinkState == LinkState::Established;
  }
  bool linkClosedRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx close access outside Rx thread", return true);
    return m_rxAppClose.closed;
  }
  bool linkClosedTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx close access outside Tx thread", return true);
    return m_txAppClose.closed;
  }
  uint64_t closeErrorTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx close error access outside Tx thread", return 0);
    return m_txAppClose.error;
  }
  uint64_t closeErrorRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx close error access outside Rx thread", return 0);
    return m_rxAppClose.error;
  }
  LinkRxDiag rxDiagSnap() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx diagnostic snapshot outside Rx thread", return {});
    return m_rxDiag;
  }
  LinkTxDiag txDiagSnap() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx diagnostic snapshot outside Tx thread", return {});
    return txDiag();
  }
  template <typename L>
  void diag(L &&l) const {
    auto link = const_cast<Cxn_ *>(this)->impl();
    if (rxInvoked()) {
      diagRx(ZuFwd<L>(l));
      return;
    }
    app()->rxRun([link, l = ZuFwd<L>(l)]() mutable {
      link->diagRx(ZuMv(l));
    });
  }
  template <typename L>
  void diagRx(L &&l) const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP Rx diagnostic snapshot outside Rx thread", return);
    auto link = const_cast<Cxn_ *>(this)->impl();
    LinkRxDiag rx = m_rxDiag;
    app()->txRun([link, rx, l = ZuFwd<L>(l)]() mutable {
      LinkDiag diag{rx, link->txDiagSnap()};
      l(diag);
    });
  }
  LinkDiag diag_() const {
    return {m_rxDiag, txDiag()};
  }
  template <typename L>
  void pathDiag(L &&l) const {
    if (txInvoked()) {
      PathDiag diag = pathDiag_();
      l(diag);
      return;
    }
    auto link = const_cast<Cxn_ *>(this)->impl();
    app()->txRun([link, l = ZuFwd<L>(l)]() mutable {
      PathDiag diag = link->pathDiag_();
      l(diag);
    });
  }
  PathDiag pathDiag_() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP path diagnostic snapshot outside Tx thread", return {});
    auto diag = m_path.diag();
    // The public snapshot reads this Rx-owned counter without synchronization.
    diag.bytesRx = m_pathBytesRx;
    return diag;
  }
  bool pathValidated() const { return m_path.validated(); }
  unsigned activePathMaxPayload_() const { return m_path.activeMaxPayload(); }
  const ZiSockAddr &activePathRemote() const { return m_path.remote(); }

  bool requeueDataRef(const SentFrameRef &ref) {
    if (ref.kind != SentFrameKind::Data ||
	(ref.range.storage && ref.range.storage->native && !ref.range.storage->data))
      return false;
    if (!txStillUnackd(ref.offset, ref.length, ref.fin) &&
	!recordTxUnackd(ref.offset, ref.length, ref.fin)) return false;
    return requeueRetransmit(ref);
  }
  bool frameStillUnackd(const SentFrameRef &ref) const {
    return ref.kind == SentFrameKind::Data && txStillUnackd(ref.offset, ref.length, ref.fin);
  }
  bool ackTxFrame(const SentFrameRef &ref) {
    return ackTxUnackd(ref.offset, ref.length, ref.fin, &ref.range);
  }

  static bool clipDataRef(
    SentFrameRef &ref, uint64_t first, uint64_t end) {
    constexpr uint64_t maxTxRangeField = UINT32_MAX;
    uint64_t dataEnd = ref.offset + ref.length;
    if (dataEnd < ref.offset) return false;
    uint64_t oldOffset = ref.offset;
    uint64_t oldLength = ref.length;
    uint64_t oldRangeOffset = ref.range.offset;
    if (first < oldOffset) first = oldOffset;
    if (first > dataEnd) first = dataEnd;
    uint64_t dataFirst = first;
    uint64_t dataLimit = end < dataEnd ? end : dataEnd;
    uint64_t newLength = dataLimit > dataFirst ? dataLimit - dataFirst : 0;
    if (newLength > maxTxRangeField) return false;
    bool newFin = ref.fin && end > dataEnd && dataLimit == dataEnd;
    ref.offset = dataFirst;
    ref.length = newLength;
    ref.fin = newFin;
    ref.range.dataOffset = dataFirst;
    ref.range.length = uint32_t(newLength);
    if (dataFirst >= oldOffset && dataFirst <= oldOffset + oldLength) {
      uint64_t advance = dataFirst - oldOffset;
      if (oldRangeOffset + advance <= maxTxRangeField)
	ref.range.offset = uint32_t(oldRangeOffset + advance);
    }
    return newLength || newFin;
  }
  bool clipDataRetx(SentFrameRef &ref, SentFrameRef &tail) {
    tail = {};
    if (ref.kind != SentFrameKind::Data) return false;
    if (ref.range.storage && ref.range.storage->pool)
      return txStillUnackd(ref.offset, ref.length, ref.fin);
    uint64_t n = ref.length + (ref.fin ? 1 : 0);
    if (!n || n < ref.length) return false;
    uint64_t first = 0;
    uint64_t end = 0;
    bool found = false;
    m_txUnackd.spans(
      ref.offset, n, [&found, &first, &end](const auto &span) {
	first = span.key();
	end = span.key() + span.length();
	found = end >= first;
	return false;
      });
    if (!found) return false;
    uint64_t oldEnd = ref.offset + n;
    if (oldEnd < ref.offset) return false;
    if (end < oldEnd) {
      tail = ref;
      if (!clipDataRef(tail, end, oldEnd)) tail = {};
    }
    return clipDataRef(ref, first, end);
  }

  void resetDiag() {
    m_rxDiag = {};
    m_txDiag = {};
  }
  LinkTxDiag txDiag() const {
    LinkTxDiag diag{m_txDiag};
    diag.sentPackets = m_txPkts.count();
    diag.pktBytesInFlight = m_txPkts.bytesInFlight();
    diag.retransmitPending = m_txPkts.retransmitPending();
    diag.retransmittable = m_txPkts.retransmittable();
    diag.bytesInFlight = diag.pktBytesInFlight;
    if (ZuUnlikely(app()->congestionControl()))
      diag.bytesInFlight = m_congestion.bytesInFlight();
    return diag;
  }
  void updateCongestionDiag() {
    if (ZuUnlikely(app()->congestionControl())) {
      m_txDiag.congestionWindow = m_congestion.cwnd();
      m_txDiag.congestionSSThresh = m_congestion.ssthresh();
      m_txDiag.bytesInFlight = m_congestion.bytesInFlight();
    } else {
      m_txDiag.congestionWindow = m_txDiag.congestionSSThresh = uint64_t(0);
      m_txDiag.bytesInFlight = m_txPkts.bytesInFlight();
    }
  }
  unsigned congestionAllowance() const {
    if (ZuUnlikely(app()->congestionControl())) {
      uint64_t cwnd = m_congestion.cwnd();
      uint64_t inFlight = m_congestion.bytesInFlight();
      {
	uint64_t sacked = m_txPkts.sackedFlightBytes();
	inFlight = sacked < inFlight ? inFlight - sacked : 0;
      }
      if (inFlight >= cwnd) return 0;
      uint64_t allowance = cwnd - inFlight;
      return allowance > uint64_t(unsigned(-1)) ?
	unsigned(-1) : unsigned(allowance);
    }
    return unsigned(-1);
  }
  unsigned localMSSOfferRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (), "local MSS selection outside Rx", return 0);
    unsigned configured = app()->maxPayload();
    return m_rxRoutePayload < configured ? m_rxRoutePayload : configured;
  }
  unsigned defaultPeerMSS() const {
    return m_path.local().type() == ZiIP::V6 ? 1220 : 536;
  }
  unsigned tcpPayloadLimit(unsigned options, bool syn = false, bool probe = false) const {
    unsigned limit = probe ? m_path.ceiling() : m_path.activeMaxPayload();

    unsigned peer = limit;
    if (m_txOptionsSet)
      peer = m_txTCPState.flags & TCPOptions::MSS ? m_txTCPState.peerMSS : defaultPeerMSS();
    else if (syn) peer = defaultPeerMSS();
    if (peer < limit) limit = peer;
    return options < limit ? limit - options : 0;
  }
  unsigned tcpRuntimeOptions() const {
    if (!m_txOptionsSet) return 0;
    if (m_txTCPState.flags & TCPOptionState::SACKSend) return 36;
    return m_txTCPState.flags & TCPOptions::TS ? 12 : 0;
  }
  unsigned tcpAppPayload() const { return tcpPayloadLimit(tcpRuntimeOptions()); }
  void tcpBudgetFailedRx() {
    if (disconnecting() || m_rxAborting) return;
    abortLocalRx(0, [link = impl()] { link->tcpResetAbort(false); });
  }
  void failTCPBudget() {
    ZiAssert(txInvoked(), "Zutcp", (), "MSS failure outside Tx", return);
    if (m_tcpBudgetFailed || disconnecting()) return;
    m_tcpBudgetFailed = true;
    m_writeMPS = 0;
    closeTxAdmission();
    ++m_txDiag.failures;
    app()->rxRun([link = impl(), gen = m_txDataGen] {
      if (gen != link->m_rxDataGen || link->disconnecting()) return;
      link->tcpBudgetFailedRx();
    });
  }
  bool tcpOriginalsFit(unsigned limit) {
    auto queued = m_txRanges.citer();
    while (auto node = queued())
      if (node->data().native && node->data().payloadLength > limit) return false;
    auto packets = m_txPkts.txQueue()->citer();
    while (auto node = packets()) {
      const auto &packet = node->data();
      for (unsigned i = 0, n = packet.framesUsed(); i < n; ++i) {
	const auto &frame = packet.frame(i);
	const auto &source = frame.range.storage;
	if (frame.kind == SentFrameKind::Data && source && source->native &&
	    source->data && source->payloadLength > limit) return false;
      }
    }
    return true;
  }
  bool publishWriteMPS() {
    ZiAssert(txInvoked(), "Zutcp", (), "MPS publication outside Tx", return false);
    unsigned limit = tcpAppPayload();
    if ((m_tcpBudgetFailed || !limit || limit == unsigned(-1) ||
	(m_txPublishedMPS && limit < m_txPublishedMPS) ||
	(limit < unsigned(m_writeMPS) && !tcpOriginalsFit(limit)))) {
      failTCPBudget();
      return false;
    }
    m_writeMPS = limit;
    if (establishedTx() && limit > m_txPublishedMPS)
      m_txPublishedMPS = limit;
    return true;
  }
  bool prepareMPSRx(bool early = false) {
    ZiAssert(rxInvoked(), "Zutcp", (), "MSS establishment check outside Rx", return false);
    if (m_mpsReadyRx) return true;
    if (m_mpsPendingRx) return false;
    m_mpsPendingRx = true;
    app()->txRun([link = impl(), gen = m_rxDataGen, early] {
      if (gen != link->m_txDataGen || gen != link->dataGen() || link->disconnecting()) return;
      bool ready = link->m_txOptionsSet && link->publishWriteMPS();
      if (!ready) link->failTCPBudget();
      else link->m_txPublishedMPS = link->dataMPS();
      link->app()->rxRun([link, gen, ready, early] {
	if (gen != link->m_rxDataGen || gen != link->dataGen() ||
	    link->disconnecting() || link->m_rxAborting) return;
	link->m_mpsPendingRx = false;
	if (!ready || !link->dataMPS()) return;
	link->m_mpsReadyRx = true;
	if (early && !link->m_rx.empty()) {
	  int result = link->processRx(true);
	  if (gen != link->m_rxDataGen || gen != link->dataGen() ||
	      link->disconnecting() || link->m_rxAborting) return;
	  if (result < 0) {
	    link->noteInvalidData(TransportError::FinalSize, false, true);
	    return;
	  }
	}
	link->markEstablished();
      });
    });
    return false;
  }
  bool tcpPacketFits(const TCPHeader &header, unsigned bytes, bool probe = false) {

    int options = header.options.encodedLength(header.flags & 0x02);
    if (options >= 0 && bytes <= tcpPayloadLimit(unsigned(options), header.flags & 0x02, probe) &&
	(!m_tcpBudgetFailed || (header.flags & 0x04))) return true;
    if (!probe && !(header.flags & 0x04)) failTCPBudget();
    return false;
  }
  static bool reserveTCPOptions(PacketBuf *buf) {
    int n = buf->tcp.options.encodedLength(buf->tcp.flags & 0x02);
    if (n < 0 || unsigned(n) > txPktCapacity(buf)) return false;
    buf->skip += unsigned(n);
    return true;
  }
  PktBudget sendBudget() const {
    PktBudget budget;
    budget.pmtu = tcpAppPayload();
    budget.congestion = congestionAllowance();
    if (m_tlpSending && m_tlpAllowance && !m_tlpReserved && !budget.congestion)
      budget.congestion = budget.pmtu;
    budget.flow = m_txDataCredit.available();
    return budget;
  }
  void resetPath() {
    ZiAssert(txInvoked(), "Zutcp", (), "path reset outside Tx", return);
    m_path = m_isServer ?
      Path::server(ZiSockAddr{}, ZiSockAddr{}) :
      Path::client(ZiSockAddr{}, ZiSockAddr{});
    m_path.configuredMaxPayload(app()->maxPayload());
    m_path.peerMaxPayload(app()->maxPayload());
    publishWriteMPS();
    if (!m_isServer) m_path.validated();
  }
  bool initClientPath(ZiSockAddr local, ZiSockAddr remote, unsigned limit = BufSize) {
    m_closedKeyRx = {local, remote};
    m_rxRoutePayload = limit;
    if (!initTCPOriginsRx(false, local, remote)) return false;
    app()->txRun([
      link = impl(),
      local = ZuMv(local),
      remote = ZuMv(remote), limit, gen = dataGen()
    ]() mutable {
      if (link->disconnecting() || gen != link->dataGen() || gen != link->m_txDataGen) return;
      link->initClientPathTx(ZuMv(local), ZuMv(remote), limit);
    });
    return true;
  }
  void initServerPath(ZiSockAddr local, ZiSockAddr remote, unsigned limit = BufSize) {
    m_closedKeyRx = {local, remote};
    m_rxRoutePayload = limit;
    m_rxOrigins.server = true;
    app()->txRun([
      link = impl(),
      local = ZuMv(local),
      remote = ZuMv(remote), limit, gen = dataGen()
    ]() mutable {
      if (link->disconnecting() || gen != link->dataGen() || gen != link->m_txDataGen) return;
      link->initServerPathTx(ZuMv(local), ZuMv(remote), limit);
    });
  }
  void initClientPathTx(ZiSockAddr local, ZiSockAddr remote, unsigned limit = BufSize) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP client path initialization outside Tx thread", return);
    m_path = Path::client(ZuMv(local), ZuMv(remote));
    m_path.configuredMaxPayload(app()->maxPayload());
    m_path.routePayload(limit);
    m_path.peerMaxPayload(app()->maxPayload());
    m_path.useRoutePayload();
    publishWriteMPS();
    m_path.validated();

  }
  void initServerPathTx(ZiSockAddr local, ZiSockAddr remote, unsigned limit = BufSize) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP server path initialization outside Tx thread", return);
    m_path = Path::server(ZuMv(local), ZuMv(remote));
    m_path.configuredMaxPayload(app()->maxPayload());
    m_path.routePayload(limit);
    m_path.peerMaxPayload(app()->maxPayload());
    m_path.useRoutePayload();
    publishWriteMPS();

  }
  void validatePath() {
    app()->txRun([link = impl()]() mutable {
      if (link->disconnecting()) return;
      link->validatePathTx();
    });
  }
  void validatePathTx() {
    m_path.validated();

  }
  void recordPathRx(ZiSockAddr remote, unsigned bytes) {
    if (remote && remote != m_closedKeyRx.template p<1>()) return;
    m_pathBytesRx += bytes;
  }
#ifdef Zutcp_DEBUG
  void forceActivePathMTU(unsigned size) {
    m_path.startProbe(size);
    m_path.probeAckd();
    publishWriteMPS();
  }
  bool startPMTUDProbe(unsigned size) {
    return m_path.startProbeChecked(size);
  }
  void ackPMTUDProbe(unsigned size) {
    onPMTUDProbeAckd(size);
  }
  void losePMTUDProbe(unsigned size) {
    onPMTUDProbeLost(size);
  }
  void expirePMTUDProbe() { pmtudExpired(); }
  unsigned pathProbeSize() const { return m_path.probeSize(); }
  bool pathProbeRetryPending() const { return m_path.probeRetryPending(); }

#endif

  void resetLink() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP runtime reset outside Rx thread", return);
    ZmAssert_(!admission);
    disconnecting(false);
    uint64_t gen = ++m_dataGen;
    ++m_rxDataGen;
    m_rxRead.reset(m_rxDataGen);
    m_peerAckView.reset(m_rxDataGen);
    closeDataRx();
    Rx::rxReset(0);
    m_rxState = {};
    m_rxOrigins = {};
    m_localTCPOptions = {};
    m_rxTCPState = {};
    m_rxSACK.reset();
    m_rxOptionsSet = m_rxTSKnown = false;
    m_rxTFOEnd = 0;
    m_rxTFOAllow = m_rxTFONotified = m_rxTFOValidated = false;
    m_rxECN = m_rxECE = false;
    m_rxTSRecent = 0;
    m_rxTSRecentTime = ZuTime{};
    m_rxRoutePayload = BufSize;
    m_mpsPendingRx = m_mpsReadyRx = false;
    m_reuseISNRx = 0;
    m_reuseEvidenceRx = 0;
    m_rxSynAckd = false;
    m_ackRequest = gen<<1;
    m_peerAckRequest = gen<<1;
    m_rxPeerAck = 0;
    m_rxPeerSeq = 0;
    m_rxPeerWindow = 0;
    m_rxPeerKnown = false;
    m_rxAckHoldEligible = false;
    m_closedKeyRx = {};
    m_closedSavedRx = false;
    m_mxEOF = false;
    m_mxRxClosing = false;
    m_rxAborting = false;
    m_rxDelivered = m_rxAdmitted = 0;
    m_pathBytesRx = 0;
    m_resetReceived = m_stopReceived = false;
    m_rxAppError = 0;
    m_rxError = DataError::None;
    cancelTimers();
    resetLinkStateRx();
    m_writeCredit = 0;
    m_rxDataCredit = {};
    m_rxRetired = 0;
    m_rxWindowSerial = 0;
    m_rxBatchOpen = false;
    app()->txInvoke(impl(), [link = impl(), gen]() mutable {
      if (link->disconnecting()) return link;
      link->resetTx_(gen);
      return link;
    });
  }
  void resetTx_() { resetTx_(++m_dataGen); }
  void resetTx_(uint64_t gen) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP Tx runtime reset outside Tx thread", return);
    if (gen != dataGen()) return;
    app()->cancelTxWait(this);
    ++m_txRuntimeGen;
    m_txPublishing = false;
    cancelPersist();
    m_txDataGen = gen;
    m_txOrigins = {};
    m_txLocalTCPOptions = m_txSYNOptions = {};
    m_txTCPState = {};
    m_txOptionsSet = false;
    m_txECN = m_txEchoECE = m_txCWR = m_txECNResponse = false;
    m_txECNEnd = 0;
    m_txECTSent = m_txECNHold = ZuTime{};
    m_txECNEpoch = 0;
    m_pacer.reset();
    cancelPace();
    m_txRxOptions = {};
    m_txSACK = {};
    m_txTSKnown = m_txAmbiguousTSKnown = false;
    m_txLastTS = m_txAmbiguousTS = 0;
    m_tcpSynSent = false;
    m_txTFOEnd = 0;
    m_txTFOFallback = m_txTFOAccepted = m_txTFOFinalAckSent = false;
    unsigned queued = txRangeCount();
    m_txRanges.reset(0);
    m_txQueueCount -= queued;
    // New generation; old handoffs still retire their count.
    m_txQueueCount &= TxQueueState::CountMask;
    m_txUnackd.clean();
    m_txBytes = m_txBufferedBytes = m_txFrameMax = 0;
    m_txNext = m_txAckd = m_txRttFence = m_txRtoEnd = 0;
    m_txRead.reset(gen);
    m_txPeerVersion = 0;
    m_txPeerFinEnd = U64Null;
    m_txPeerFinAck = 0;
    m_txRxNext = m_txRxLimit = m_txRxSerial = m_txLastAckSentNext = 0;
    m_txLastAckSentLimit = 0;
    m_windowDirty = m_txWindowSet = m_peerWindowZero = false;
    m_txWindowSeq = m_txWindowAck = 0;
    m_dataRto.reset();
    m_fin = m_finDequeued = m_finAckd = m_txCompleted = false;
    m_tcpCloseState = TcpCloseState::Open;
    m_mxPeerFinished = m_mxFinishing = m_mxClosePeer = false;
    m_tcpResetSent = m_tcpResetPeer = false;
    m_resetSent = m_resetAckd = m_stopSent = m_stopAckd = false;
    m_txAppError = 0;
    m_txError = DataError::None;
    m_tcpBudgetFailed = false;
    m_txPublishedMPS = 0;
    m_txReady = false;
    m_txDataCredit = {};
    m_txAppClose = {};
    m_txLinkState = LinkState::Starting;
    m_lossTimerOut = ZuTime{};
    m_ptoTimerOut = ZuTime{};
    m_idleTimeout = ZuTime{};
    m_idleTimerOut = ZuTime{};
    m_idleBase = ZuTime{};
    m_idleAckElicitingSent = false;
    m_heartBeatTimerOut = ZuTime{};
    m_heartBeatBase = ZuTime{};
    resetPkts();
    m_congestion = NewReno{app()->maxPayload()};
    resetPath();
    updateCongestionDiag();
  }

  void closeLink(uint64_t = 0) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP link close outside Rx thread", return);
    closeDataRx();
    cancelTimers();
    closeLinkStateRx();
    publishLinkSnapshotTx();
  }

  void endpointReady() { ++m_rxDiag.endpointReady; }
  void endpointFailure() { ++m_rxDiag.failures; }
  void packetParseFailure() { ++m_rxDiag.failures; }

  void dataFrame(uint64_t, ZuBSpan, bool) { }

  void flowCredit() { }
  void flowBlocked(uint64_t) { }
  void queueTxFlush() { }

  void disconnected(bool peer) {
    disconnected(peer, []() { });
  }
  template <typename L>
  void disconnected(bool peer, L &&l) {
    app()->rxRun([link = impl(), peer, l = ZuFwd<L>(l)]() mutable {
      link->Self::disconnected_0(peer, ZuMv(l));
    });
  }
  template <typename L>
  void disconnected_0(bool peer, L &&l) {
    auto mx = app()->mx();
    if (mx && app()->ioActive() && app()->txThread()) {
      ZiAssert(rxInvoked(), "Zutcp", (),
	"TCP link disconnect completion outside Rx thread", return);
      closingCxnRx();
      auto stack = app();
      ClosedTupleKey key = impl()->closedKeyRx();
      bool remember = stack && !m_closedSavedRx && !reusePendingRx() &&
	key.p<0>().ip() && key.p<0>().port() &&
	key.p<1>().ip() && key.p<1>().port();
      ClosedTuple record;
      if (remember) {
	record = closedSnapshotRx(key);
	m_closedSavedRx = true;
      }
      closeDataRx();
      closedLinkStateRx();
      LinkStateSnapshot snapshot = linkSnapshotRx();
      app()->txRun([
	link = impl(), peer, snapshot, stack, record, remember, l = ZuFwd<L>(l)
      ]() mutable {
	if (remember) link->closedSnapshotTx(record);
	link->applyLinkSnapshotTx(snapshot);
	link->app()->mx()->txRun([
	  link, peer, stack, record, remember, l = ZuMv(l)
	]() mutable {
	  link->app()->rxRun([
	    link, peer, stack, record, remember, l = ZuMv(l)
	  ]() mutable {
	    if (remember) stack->rememberClosed(record);
	    // Keep late packets routed until closed history can absorb them.
	    link->retireLinkRoutes();
	    link->Self::disconnected_(peer);
	    l();
	  });
	});
      });
      return;
    }
    // No shard remains after multiplexer finalization.
    m_rxLinkState = LinkState::Closed;
    m_txLinkState = LinkState::Closed;
    m_publicLinkState = unsigned(LinkState::Closed);
    l();
  }
  void disconnected_(bool peer) {
    impl()->closedRx(peer);
  }

  Zutcp::LinkInfo linkInfo_() const {
    LinkInfo info;
    info.vantage = m_isServer ? Vantage::Server : Vantage::Client;
    if (app()->rxInvoked()) {
      info.local = m_closedKeyRx.template p<0>();
      info.remote = m_closedKeyRx.template p<1>();
    } else if (app()->txInvoked()) {
      info.local = m_path.local();
      info.remote = m_path.remote();
    }
    return info;
  }

  template <typename AppLike>
  void configLocalParams(AppLike *app) {
    m_rxDataCredit.set(app->maxData());
    m_rxRead.limit = app->maxData();
    m_writeCredit = app->maxPayload();
    m_localTCPOptions.flags = TCPOptions::MSS |
      (app->sackPermitted() ? TCPOptions::SACKPermitted : 0) |
      (app->windowScale() ? TCPOptions::WS : 0) | (app->timestamps() ? TCPOptions::TS : 0);
    m_localTCPOptions.mss = localMSSOfferRx();
    m_localTCPOptions.scale = uint8_t(tcpScale(app->maxData()));
    app->txRun([link = impl(), options = m_localTCPOptions, gen = dataGen()] {
      if (gen != link->m_txDataGen || link->disconnecting()) return;
      link->m_txLocalTCPOptions = options;
      link->m_txFrameMax = link->app()->maxPayload();
    });
  }

  bool readyToEstablish() const {
    return m_rxLinkState == LinkState::Handshaking && m_rxSynAckd;
  }

  void establish() {
    if (!establishState()) return;
    if (auto stack = app()) stack->establishedCxn(*this);
    startIdleTimer();
    startHeartBeatTimer();
    ++m_rxDiag.handshakeComplete;
  }

  void resetPkts() {
    cancelTimers();
    m_txID = 0;
    m_txPkts.clear();
    resetSACKRecovery();
    m_txDSACKReports = 0;
    m_rack = {};
    m_rtt = {};
    m_tlp.reset();
    m_tlpSending = m_tlpReserved = m_tlpTimerSelected = false;
    m_tlpAllowance = 0;
    m_rtoSending = m_rtoReserved = false;
    m_rtoAllowance = 0;
    m_fastPendingEpoch = m_fastAcceptedEpoch = U64Null;
    m_fastSending = m_fastReserved = false;
    m_ackPending = m_ackHoldPending = false;
    m_txSynAckd = false;
    m_synRetries = 0;
    m_synSent = m_synDeadline = ZuTime{};
  }

  void closeDataRx() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection data Rx close outside Rx thread", return);
    closeRx();
  }

  bool txPending() const { return !resetSent() && (txRangeCount() || finReady()); }

  uint64_t nowUS() const {
    return uint64_t(transportNow().microsecs());
  }

  uint64_t rxByteNext() const {
    uint64_t next = m_rxState.delivered();
    return next + unsigned(m_rxState.finSeen() && m_rxState.finalSize() == next);
  }

  bool clipTCPData(ByteData &frame, uint32_t seq) const {
    uint64_t next = rxByteNext();
    int64_t first = int32_t(seq - uint32_t(next));
    int64_t end = first + frame.length;
    uint64_t window = tcpReceiveWindow();
    if (!window || first >= int64_t(window) || end + unsigned(frame.fin) <= 0)
      return false;
    unsigned head = first < 0 ? unsigned(-first) : 0;
    unsigned tail = end > int64_t(window) ? unsigned(end - window) : 0;
    frame.fin = frame.fin && end >= 0 && end < int64_t(window);
    frame.offset = first < 0 ? next : next + first;
    frame.length -= head + tail;
    frame.payload = {head ? frame.payload.data() + head : frame.payload.data(),
      unsigned(frame.length)};
    return frame.length || frame.fin;
  }

  bool tcpSequenceAllowed(uint32_t seq, uint64_t length) const {
    uint64_t next = rxByteNext();
    uint64_t window = tcpReceiveWindow();
    int64_t first = int32_t(seq - uint32_t(next));
    if (!length) return window ? first >= 0 && uint64_t(first) < window : !first;
    return window && first < int64_t(window) && first + int64_t(length) > 0;
  }

  RxSpan duplicateTCP(const TCPHeader &header, uint64_t length) const {
    RxSpan duplicate;
    if (!length || !(m_rxTCPState.flags & TCPOptionState::SACKSend)) return duplicate;
    uint64_t first = tcpPosition(header.seq, rxByteNext());
    if (ZuNull(first) || length > U64Null - first) return duplicate;
    uint64_t last = first + length;
    uint64_t next = m_rxState.delivered();
    if (first < next) return {first, last < next ? last : next};
    m_rxQueue.spans(first, length, [&duplicate](const auto &span) {
      duplicate = {span.key(), span.key() + span.length()};
      return false;
    });
    return duplicate;
  }
  void noteDuplicateTCP(const RxSpan &duplicate) {
    if (duplicate.last > duplicate.first)
      m_rxSACK.duplicate(duplicate.first, duplicate.last, ++m_rxWindowSerial);
  }

  void receiveTCPReset() {
    if (m_rxAborting || disconnecting()) return;
    bool established = establishedRx();
    closeTxAdmission();
    closingCxnRx();
    m_rxAborting = true;
    closeDataRx();
    cancelTimers();
    app()->txRun([link = impl(), gen = m_rxDataGen, established] {
      if (gen != link->dataGen() || gen != link->m_txDataGen || link->disconnecting()) return;
      link->m_tcpResetPeer = true;
      link->closeStateTx();
      link->tcpResetAbort(true, established);
    });
  }

  void replyTCPWindow() {
    publishTCPEcho();
    app()->txRun([link = impl(), gen = m_rxDataGen] {
      if (gen != link->dataGen() || gen != link->m_txDataGen || link->disconnecting()) return;
      // A rejected persist probe needs a reply even when the edge is unchanged.
      link->m_windowDirty = true;
      link->m_ackHoldPending = false;
      link->flushTx();
    });
  }

  void scheduleAckDelayTimer(ZuTime out) {
    scheduleCxnTimer(
      "ACK delay", CxnTimer::AckDelay,
      out, ZmScheduler::Advance, &m_ackDelayTimer);
  }
  void cancelAckDelayTimer() { cancelTimer(CxnTimer::AckDelay, &m_ackDelayTimer); }

  void scheduleLossTimer() {
    ZuTime out = nextLossTime();
    if (!*out || linkClosedTx()) { cancelLossTimer(); return; }
    if (establishedTx()) disarmPTO_();
    else cancelPTO_();
    scheduleCxnTimer("RACK", CxnTimer::Loss, out, ZmScheduler::Update, &m_lossTimer);
  }
  ZuTime nextLossTime() const {
    return (m_txTCPState.flags & TCPOptionState::SACKReceive) && !m_peerWindowZero ?
      m_rack.deadline : ZuTime{};
  }
  bool lossPending() const { return *nextLossTime(); }
  void cancelLossTimer() {
    m_lossTimerOut = ZuTime{};
    cancelTimer(CxnTimer::Loss, &m_lossTimer);
  }

  void schedulePTO() {
    ZiAssert(app() && app()->mx(), "Zutcp", (),
      "TCP PTO schedule before app initialization", return);
    app()->txInvoke([link = impl()]() mutable {
      if (link->disconnecting()) return;
      link->schedulePTO_();
    });
  }

  void schedulePMTUD() {
    ZiAssert(app() && app()->mx(), "Zutcp", (),
      "TCP PMTUD schedule before app initialization", return);
    app()->txInvoke([link = impl()]() mutable {
      if (link->disconnecting()) return;
      link->schedulePMTUD_();
    });
  }

  void schedulePTO_() {
    if (linkClosedTx()) return;
    if (!m_txSynAckd && *m_synDeadline) {
      schedulePTOTimer(m_synDeadline);
      return;
    }
    if (*m_rack.deadline || !selectTLPDeadline()) {
      if (establishedTx()) disarmPTO_();
      else cancelPTO_();
    }
  }

  void schedulePTOTimer(ZuTime out) {
    scheduleCxnTimer(
      "PTO", CxnTimer::PTO,
      out, ZmScheduler::Update, &m_ptoTimer,
      establishedTx() ? &m_ptoTimerRes : nullptr);
  }

  void cancelPTO() {
    ZiAssert(app() && app()->mx(), "Zutcp", (),
      "TCP PTO cancel before app initialization", return);
    cancelPTO_();
  }

  void cancelPTO_() {
    disarmPTO_();
    m_ptoTimerRes = ZuTime{};
    app()->mx()->cancel(&m_ptoTimer);
  }

  void disarmPTO_() {
    m_tlp.cancel();
    m_tlpTimerSelected = false;
    m_ptoTimerOut = ZuTime{};
  }

  void startIdleTimer() {
    ZuTime timeout = intervalMS(app()->maxIdleTimeout());
    app()->txRun([link = impl(), timeout]() mutable {
      if (link->disconnecting()) return;
      link->startIdleTimerTx(timeout);
    });
  }
  void startIdleTimerTx(ZuTime timeout) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP idle timer start outside Tx thread", return);
    m_idleTimeout = timeout;
    m_idleBase = transportNow();
    m_idleAckElicitingSent = false;
    scheduleIdleTimer();
  }
  ZuTime effectiveIdleTimeout() const { return m_idleTimeout; }
  ZuTime idleDeadline() const {
    ZuTime timeout = effectiveIdleTimeout();
    if (!timeout) return {};
    return m_idleBase + timeout;
  }
  void scheduleIdleTimer() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP idle timer schedule outside Tx thread", return);
    if (linkClosedTx() || !establishedTx() || !m_idleTimeout) {
      cancelIdleTimer();
      return;
    }
    ZuTime out = idleDeadline();
    if (!out) {
      cancelIdleTimer();
      return;
    }
    ZuTime now = transportNow();
    if (out <= now) out = now + app()->rtoParams().granularity;
    if (m_idleTimer && m_idleTimerOut == out) return;
    m_idleTimerOut = out;
    scheduleCxnTimer(
      "idle", CxnTimer::Idle,
      out, ZmScheduler::Update, &m_idleTimer);
  }
  void scheduleIdleTimer(ZuTime out) {
    scheduleCxnTimer(
      "idle", CxnTimer::Idle,
      out, ZmScheduler::Update, &m_idleTimer);
  }
  void cancelIdleTimer() {
    m_idleTimerOut = ZuTime{};
    cancelTimer(CxnTimer::Idle, &m_idleTimer);
  }
  void startHeartBeatTimer() {
    ZuTime interval = app()->heartBeat();
    app()->txRun([link = impl(), interval]() mutable {
      if (link->disconnecting()) return;
      link->startHeartBeatTimerTx(interval);
    });
  }
  void startHeartBeatTimerTx(ZuTime interval) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP heartbeat timer start outside Tx thread", return);
    if (!*interval) {
      cancelHBTimer();
      return;
    }
    m_heartBeatBase = transportNow();
    scheduleHBTimer();
  }
  ZuTime heartBeatDeadline() const {
    ZuTime interval = app()->heartBeat();
    if (!*interval) return {};
    return m_heartBeatBase + interval;
  }
  void scheduleHBTimer() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP heartbeat timer schedule outside Tx thread", return);
    ZuTime interval = app()->heartBeat();
    if (linkClosedTx() || !establishedTx() || !*interval) {
      cancelHBTimer();
      return;
    }
    if (!*m_heartBeatBase) m_heartBeatBase = transportNow();
    ZuTime out = heartBeatDeadline();
    if (!*out) {
      cancelHBTimer();
      return;
    }
    ZuTime now = transportNow();
    if (out <= now) out = now + app()->rtoParams().granularity;
    if (m_heartBeatTimer && m_heartBeatTimerOut == out) return;
    m_heartBeatTimerOut = out;
    scheduleCxnTimer(
      "heartbeat", CxnTimer::HeartBeat,
      out, ZmScheduler::Update, &m_heartBeatTimer);
  }
  void scheduleHBTimer(ZuTime out) {
    scheduleCxnTimer(
      "heartbeat", CxnTimer::HeartBeat,
      out, ZmScheduler::Update, &m_heartBeatTimer);
  }
  void cancelHBTimer() {
    m_heartBeatTimerOut = ZuTime{};
    cancelTimer(CxnTimer::HeartBeat, &m_heartBeatTimer);
  }
  void noteHBTx() {
    if (!*app()->heartBeat()) return;
    m_heartBeatBase = transportNow();
    scheduleHBTimer();
  }
  void notePeerPktTx() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP peer activity outside Tx thread", return);
    if (linkClosedTx() || !establishedTx()) return;
    if (m_idleTimeout) {
      m_idleBase = transportNow();
      m_idleAckElicitingSent = false;
      scheduleIdleTimer();
    }
    noteHBTx();
  }
  void noteAckElicitTx() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP ack-eliciting send activity outside Tx thread", return);
    if (linkClosedTx() || !establishedTx()) return;
    if (m_idleTimeout) {
      if (!m_idleAckElicitingSent) {
	m_idleBase = transportNow();
	m_idleAckElicitingSent = true;
      }
      scheduleIdleTimer();
    }
    noteHBTx();
  }

  void schedulePMTUDTimer(ZuTime out) {
    scheduleCxnTimer(
      "PMTUD", CxnTimer::PMTUD,
      out, ZmScheduler::Advance, &m_pmtudTimer);
  }
  void cancelPMTUDTimer() { cancelTimer(CxnTimer::PMTUD, &m_pmtudTimer); }

  void schedulePMTUD_() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP PMTUD schedule outside Tx thread", return);
    if (linkClosedTx() || !establishedTx() ||
	m_path.probePending() || m_pmtudTimer)
      return;
    if (!m_path.nextProbeSize()) return;
    impl()->queueTxFlush();
  }

  void cancelTimers() {
    ZiAssert(app() && app()->mx(), "Zutcp", (),
      "TCP timer cancel before app initialization", return);
    app()->txInvoke(impl(), [link = impl()]() mutable {
      link->cancelTimers_();
      return link;
    });
  }
  void cancelTimers_() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP timer cancel outside Tx thread", return);
    // Live-state cleanup only; disconnect/final teardown uses delTimers_().
    cancelTimer(CxnTimer::Connect, &m_connectTimer);
    m_userTimerRes = ZuTime{};
    cancelTimer(CxnTimer::User, &m_userTimer);
    cancelTimer(CxnTimer::CloseDrain, &m_closeDrainTimer);
    cancelTimer(CxnTimer::FinWait, &m_finWaitTimer);
    cancelAckDelayTimer();
    m_ackHoldPending = false;
    cancelLossTimer();
    cancelPTO_();
    cancelDataRto();
    cancelPersist();
    cancelIdleTimer();
    cancelHBTimer();
    cancelPMTUDTimer();
    cancelTimer(CxnTimer::TxRetry, &m_txRetryTimer);
  }
  void delTimers() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP timer teardown outside Tx thread", return);
    app()->cancelTxWait(this);
    m_connectTimerOut = ZuTime{};
    m_userTimerOut = ZuTime{};
    m_userTimerRes = ZuTime{};
    m_closeDrainTimerOut = m_finWaitTimerOut = ZuTime{};
    m_ackDelayTimerOut = ZuTime{};
    m_ackHoldPending = false;
    m_pmtudTimerOut = m_txRetryOut = ZuTime{};
    m_lossTimerOut = ZuTime{};
    m_ptoTimerOut = ZuTime{};
    m_ptoTimerRes = ZuTime{};
    m_rtoTimerOut = ZuTime{};
    m_rtoTimerRes = ZuTime{};
    m_persistTimerOut = ZuTime{};
    m_paceTimerOut = ZuTime{};
    m_persistInterval = ZuTime{};
    m_idleTimerOut = ZuTime{};
    m_heartBeatTimerOut = ZuTime{};
    m_heartBeatBase = ZuTime{};
    app()->mx()->del(&m_connectTimer);
    app()->mx()->del(&m_userTimer);
    app()->mx()->del(&m_closeDrainTimer);
    app()->mx()->del(&m_finWaitTimer);
    app()->mx()->del(&m_ackDelayTimer);
    app()->mx()->del(&m_lossTimer);
    app()->mx()->del(&m_ptoTimer);
    app()->mx()->del(&m_rtoTimer);
    app()->mx()->del(&m_persistTimer);
    app()->mx()->del(&m_paceTimer);
    app()->mx()->del(&m_idleTimer);
    app()->mx()->del(&m_heartBeatTimer);
    app()->mx()->del(&m_pmtudTimer);
    app()->mx()->del(&m_txRetryTimer);
  }
  bool timersActive() const {
    return m_connectTimer || m_userTimer || m_closeDrainTimer || m_finWaitTimer ||
      m_ackDelayTimer || m_lossTimer || m_ptoTimer ||
      m_rtoTimer || m_persistTimer || m_paceTimer ||
      m_idleTimer || m_heartBeatTimer || m_pmtudTimer || m_txRetryTimer;
  }

  void lossTime() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP loss timer outside Tx thread", return);
    if (disconnecting()) return;
    if (!linkClosedTx()) impl()->lossTimeExpired();
  }
  void idleTimeout() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP idle timer outside Tx thread", return);
    if (disconnecting()) return;
    if (linkClosedTx() || !establishedTx() || !m_idleTimeout) return;
    ZuTime out = idleDeadline();
    ZuTime now = transportNow();
    if (*out && out > now) {
      scheduleIdleTimer();
      return;
    }
    impl()->idleExpired();
  }
  void heartBeatTick() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP heartbeat timer outside Tx thread", return);
    if (disconnecting()) return;
    if (linkClosedTx() || !establishedTx() || !*app()->heartBeat()) return;
    ZuTime out = heartBeatDeadline();
    ZuTime now = transportNow();
    if (*out && out > now) {
      scheduleHBTimer();
      return;
    }
    dispatchHBExpired(0);
    if (!m_heartBeatTimer) scheduleHBTimer();
  }

  void pmtudTimeout() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP PMTUD timer outside Tx thread", return);
    if (disconnecting()) return;
    if (!linkClosedTx()) impl()->pmtudExpired();
  }

  void ackDelay() { impl()->ackDelayExpired(); }
  void ackDelayExpired() {
    if (!m_ackHoldPending) return;
    m_ackHoldPending = false;
    m_ackPending = true;
    impl()->flushTx();
  }
  void lossTimeExpired() { rackExpired(m_txRuntimeGen, {}); }
  void rackExpired(uint64_t gen, RackLossBatch batch) {
    if (gen != m_txRuntimeGen || linkClosedTx() || m_peerWindowZero) return;
    PktTxUpdate update;
    bool done = m_txPkts.rackLossBatch(m_rack, transportNow(), batch, RecoveryScanBatch, update);
    applyLossUpdateTx(update);
    if (update.lostBytes) {
      m_rack.recovery(true);
      m_tlp.recovery();
      m_txSACKEnd = m_txNext;
      if (update.normalLostBytes) markFastRecovery();
      impl()->queueRetransmit();
    }
    if (!done) {
      app()->txRun([link = impl(), gen, batch] { link->rackExpired(gen, batch); });
      return;
    }
    scheduleLossTimer();
    scheduleDataRto();
  }
  void connectExpired() { }
  void policyExpired(CxnTimer::T) { }
  void closeExpired() { }
  void idleExpired() { impl()->closeExpired(); }
  void heartBeatExpired() { }
  template <typename U = Impl,
    decltype(ZuDeclVal<U *>()->heartBeatExpired(), int()) = 0>
  void dispatchHBExpired(int) {
    impl()->heartBeatExpired();
  }
  void dispatchHBExpired(...) { heartBeatExpired(); }

  void pmtudExpired() {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP PMTUD expiry outside Tx thread", return);
    if (!m_path.probeExpired()) return;

    schedulePMTUD_();
  }
  void applyPathHint(PathHint hint) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP path hint outside Tx thread", return);
    if (!hint) return;
    m_path.applyHint(hint);
    publishWriteMPS();

    if (!m_path.probePending()) cancelPMTUDTimer();
    schedulePMTUD_();
  }
  void onPMTUDProbeAckd(unsigned size) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP PMTUD ACK outside Tx thread", return);
    if (!size || !m_path.probePending()) return;
    m_path.probeAckd();
    publishWriteMPS();

    cancelPMTUDTimer();
    schedulePMTUD_();
  }
  void onPMTUDProbeLost(unsigned size) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP PMTUD loss outside Tx thread", return);
    if (!size || !m_path.probePending()) return;
    m_path.probeLost();
    publishWriteMPS();

    cancelPMTUDTimer();
    schedulePMTUD_();
  }
  bool tlpEligible() const {
    return establishedTx() && !linkClosedTx() && !m_resetSent &&
      (m_txTCPState.flags & TCPOptionState::SACKReceive) && !m_peerWindowZero &&
      !m_rack.recovering && !*m_rack.deadline && !*m_txECNHold && m_txAckd < m_txNext &&
      !m_txPkts.sackedFlightBytes();
  }
  void armTLP() {
    m_tlp.arm(transportNow(), m_rtt.smoothed(), app()->rtoParams().initial,
      app()->tlpPeerAckDelay(), m_tlp.singleOriginal(m_txAckd),
      m_dataRto.deadline(), tlpEligible());
  }
  bool selectTLPDeadline() {
    if (!establishedTx()) return false;
    if (!tlpEligible()) m_tlp.cancel();
    auto out = m_tlp.deadline();
    if (!*out) return false;
    m_tlpTimerSelected = true;
    disarmDataRto();
    scheduleCxnTimer("TLP", CxnTimer::PTO, out, ZmScheduler::Update,
      &m_ptoTimer, &m_ptoTimerRes);
    return true;
  }
  void finishTLPAttempt() {
    m_tlpSending = m_tlpReserved = false;
    m_tlpAllowance = 0;
    m_tlp.cancel();
    if (m_txAckd < m_txNext && !linkClosedTx()) {
      m_dataRto.rearm(transportNow(), m_rtt, app()->rtoParams());
      scheduleDataRto();
    }
  }
  void markFastRecovery() {
    if (ZuUnlikely(app()->congestionControl())) {
      uint64_t epoch = m_congestion.epoch();
      if (m_txAckd >= m_txRtoEnd && m_fastAcceptedEpoch != epoch)
	m_fastPendingEpoch = epoch;
    }
  }
  bool fastRecoveryReady() const {
    if (ZuUnlikely(app()->congestionControl())) {
      uint64_t epoch = m_congestion.epoch();
      return m_fastPendingEpoch == epoch && m_fastAcceptedEpoch != epoch &&
	m_txAckd < m_txSACKEnd && m_txAckd >= m_txRtoEnd &&
	!m_rtoSending && !m_tlpSending;
    }
    return false;
  }
  template <typename Send>
  bool sendRecovery(const SentFrameRef &ref, Send send) {
    if (m_fastSending) return false;
    uint64_t end = ref.offset + ref.length + unsigned(ref.fin);
    bool first = fastRecoveryReady() && ref.kind == SentFrameKind::Data &&
      end > ref.offset && end <= m_txNext && ref.offset < m_txSACKEnd &&
      frameStillUnackd(ref);
    if (!first) return send();
    uint64_t gen = m_txRuntimeGen;
    m_fastSending = true;
    m_fastReserved = false;
    bool sent = send();
    if (gen == m_txRuntimeGen) m_fastSending = m_fastReserved = false;
    return sent;
  }
  template <typename Send>
  void attemptRTO(Send send) {
    uint64_t gen = m_txRuntimeGen;
    m_rtoSending = true;
    m_rtoReserved = false;
    m_rtoAllowance = 1;
    send();
    if (gen == m_txRuntimeGen) {
      m_rtoSending = m_rtoReserved = false;
      m_rtoAllowance = 0;
    }
  }
  template <typename Send>
  void attemptTLP(Send send) {
    m_tlpSending = true;
    m_tlpReserved = false;
    m_tlpAllowance = 1;
    send();
    finishTLPAttempt();
  }
  void highestTLP(uint64_t gen, uint64_t runtime, uint64_t next, uint64_t ack,
      PktTailBatch batch) {
    if (runtime != m_txRuntimeGen || gen != m_tlp.generation() ||
	next != m_txNext || ack != m_txAckd || !tlpEligible()) return;
    SentFrameRef ref;
    if (!m_txPkts.highestOriginal(
	ack, batch, RecoveryScanBatch, ref)) {
      app()->txRun([link = impl(), gen, runtime, next, ack, batch] {
	link->highestTLP(gen, runtime, next, ack, batch);
      });
      return;
    }
    if (ref) attemptTLP([link = impl(), &ref] { return link->sendTLPRetx(ref); });
    else finishTLPAttempt();
  }
  void tlpRecovery() {
    m_tlpTimerSelected = false;
    bool probe = m_tlp.expire(transportNow());
    // RTO remains the fallback even if the sample, window or transport precludes a probe.
    m_dataRto.rearm(transportNow(), m_rtt, app()->rtoParams());
    scheduleDataRto();
    if (!probe || !tlpEligible()) return;
    TxRange range;
    if (txRange(0, range) && range.dataOffset == m_txNext && range.length &&
	range.length <= m_txDataCredit.available() && range.length <= txCreditAvailable()) {
      attemptTLP([link = impl()] { return link->sendTLPNew(); });
      return; // A refusal of an eligible new original does not send another packet.
    }
    highestTLP(m_tlp.generation(), m_txRuntimeGen, m_txNext, m_txAckd, {});
  }

  bool persistNeeded() const {
    return establishedTx() && !linkClosedTx() && !m_resetSent &&
      m_peerWindowZero &&
      (txRangeCount() || m_txAckd < m_txNext || (m_fin && !m_finDequeued));
  }
  void cancelPersist() {
    m_persistInterval = ZuTime{};
    cancelTimer(CxnTimer::Persist, &m_persistTimer);
  }
  void updatePersist() {
    if (!persistNeeded()) {
      if (*m_persistTimerOut || *m_persistInterval) cancelPersist();
      return;
    }
    if (*m_persistTimerOut) return;
    impl()->flowBlocked(m_txDataCredit.limit());
    m_persistInterval = m_dataRto.timeout(m_rtt, app()->rtoParams());
    if (m_persistInterval < ZuTime{1}) m_persistInterval = ZuTime{1};
    if (m_persistInterval > ZuTime{60}) m_persistInterval = ZuTime{60};
    m_persistTimerOut = transportNow() + m_persistInterval;
    scheduleCxnTimer("persist", CxnTimer::Persist,
      m_persistTimerOut, ZmScheduler::Update, &m_persistTimer);
  }
  void persistExpired() {
    if (!persistNeeded()) { cancelPersist(); return; }
    impl()->sendPersistProbe();
    if (!persistNeeded()) { cancelPersist(); return; }
    m_persistInterval += m_persistInterval;
    if (m_persistInterval > ZuTime{60}) m_persistInterval = ZuTime{60};
    scheduleCxnTimer("persist", CxnTimer::Persist, transportNow() + m_persistInterval,
      ZmScheduler::Update, &m_persistTimer);
  }

  bool userPending() const {
    return establishedTx() && !linkClosedTx() && !m_resetSent &&
      (m_txAckd < m_txNext || m_txAckd < m_txBytes || (m_fin && m_txAckd == m_txBytes));
  }
  void updateUserTimeout_(ZuTime progress = {}) {
    auto timeout = app()->userTimeout();
    if (timeout == ZuTime{0} || !userPending()) {
      m_userTimerOut = ZuTime{};
      return;
    }
    if (*m_userTimerOut && !*progress) return;
    auto out = (*progress ? progress : transportNow()) + timeout;
    scheduleCxnTimer("user", CxnTimer::User, out, ZmScheduler::Update,
      &m_userTimer, &m_userTimerRes);
  }
  void userExpired() {
    if (app()->userTimeout() == ZuTime{0} || !userPending()) return;
    expirePolicy(CxnTimer::User);
  }

  void expirePolicy(CxnTimer::T action) {
    {
      closeTxAdmission();
      impl()->sendTCPReset();
    }
    closeStateTx();
    impl()->policyExpired(action);
  }
  void updateCloseTimers() {
    if (!establishedTx() || linkClosedTx()) return;
    if (m_fin && m_tcpCloseState == TcpCloseState::Open)
      m_tcpCloseState = TcpCloseState::FinWait1;
    else if (m_fin && m_tcpCloseState == TcpCloseState::CloseWait)
      m_tcpCloseState = TcpCloseState::LastAck;
    if (m_finAckd) {
      if (m_tcpCloseState == TcpCloseState::FinWait1)
	m_tcpCloseState = TcpCloseState::FinWait2;
      else if (m_tcpCloseState == TcpCloseState::Closing)
	m_tcpCloseState = TcpCloseState::TimeWait;
      else if (m_tcpCloseState == TcpCloseState::LastAck)
	m_tcpCloseState = TcpCloseState::Closed;
    }
    bool drain = m_tcpCloseState == TcpCloseState::FinWait1 ||
      m_tcpCloseState == TcpCloseState::Closing || m_tcpCloseState == TcpCloseState::LastAck;
    if (drain) {
      if (!*m_closeDrainTimerOut)
	scheduleCxnTimer("close drain", CxnTimer::CloseDrain,
	  transportNow() + app()->closeDrainTimeout(), ZmScheduler::Update, &m_closeDrainTimer);
    } else if (*m_closeDrainTimerOut)
      cancelTimer(CxnTimer::CloseDrain, &m_closeDrainTimer);
    if (m_tcpCloseState == TcpCloseState::FinWait2) {
      if (!*m_finWaitTimerOut)
	scheduleCxnTimer("FIN wait", CxnTimer::FinWait,
	  transportNow() + app()->finWaitTimeout(), ZmScheduler::Update, &m_finWaitTimer);
    } else if (*m_finWaitTimerOut)
      cancelTimer(CxnTimer::FinWait, &m_finWaitTimer);
  }
  void peerFinTx(uint64_t gen, uint64_t end) {
    if (gen != m_txDataGen || disconnecting() || linkClosedTx()) return;
    m_txPeerFinEnd = end;
    switch (m_tcpCloseState) {
      case TcpCloseState::Open: m_tcpCloseState = TcpCloseState::CloseWait; break;
      case TcpCloseState::FinWait1: m_tcpCloseState = TcpCloseState::Closing; break;
      case TcpCloseState::FinWait2: m_tcpCloseState = TcpCloseState::TimeWait; break;
      default: break;
    }
    updateCloseTimers();
    finishMxTx();
  }

  void cancelDataRto() {
    m_rtoTimerRes = ZuTime{};
    cancelTimer(CxnTimer::RTO, &m_rtoTimer);
  }
  void disarmDataRto() { m_rtoTimerOut = ZuTime{}; }

  void scheduleDataRto() {
    if (linkClosedTx()) return;
    ZuTime out = m_dataRto.deadline();
    if (*m_txECNHold && transportNow() < m_txECNHold) out = m_txECNHold;
    else {
      if (*m_rack.deadline && *out && m_rack.deadline < out) {
	disarmDataRto();
	return;
      }
      if (*m_tlp.deadline() && *out && m_tlp.deadline() <= out && tlpEligible()) {
	disarmDataRto();
	return;
      }
      if (!*out || m_txAckd == m_txNext || (m_peerWindowZero)) {
	disarmDataRto();
	return;
      }
    }
    if (!establishedTx()) return;
    scheduleCxnTimer("DATA RTO", CxnTimer::RTO,
      out, ZmScheduler::Update, &m_rtoTimer, &m_rtoTimerRes);
  }

  void dataRtoExpired() {
    if (*m_txECNHold && transportNow() >= m_txECNHold) {
      m_txECNHold = ZuTime{};
      if (m_txAckd == m_txNext) { impl()->flushTx(); return; }
    }
    if (linkClosedTx() || m_txAckd == m_txNext ||
	(m_peerWindowZero)) return;
    if (!m_dataRto.expire(transportNow(), m_rtt, app()->rtoParams())) {
      scheduleDataRto();
      return;
    }
    m_fastPendingEpoch = U64Null;
    m_txPkts.forgetSACK();
    resetSACKRecovery();
    m_rack.recovery(true);
    m_tlp.recovery();
    m_txSACKEnd = m_txNext;
    if (!*m_rack.rtt) m_rack.rtt = app()->rtoParams().initial;
    if (ZuUnlikely(app()->congestionControl())) {
      m_congestion.timeout(uint64_t(transportNow().microsecs()), m_txAckd < m_txRtoEnd);
      noteCongestionReduction();
    }
    dataRtoRecovery(m_txAckd, m_txRuntimeGen, {});
  }

  void dataRtoRecovery(
    uint64_t next, uint64_t gen, PktAckBatch batch,
    PktRetxBatch priority = {}, RackLossBatch rack = {}) {
    if (gen != m_txRuntimeGen || next != m_txAckd || disconnecting()) return;
    {
      uint64_t epoch = m_txPkts.sackEpoch();
      if (!priority.epoch) priority.epoch = epoch;
      if (priority.epoch != epoch) { scheduleDataRto(); return; }
    }
    bool done;
    if ((m_txTCPState.flags & TCPOptionState::SACKReceive)) {
      PktTxUpdate update;
      done = m_txPkts.rackLossBatch(
        m_rack, transportNow(), rack, RecoveryScanBatch, update, true, next);
      for (unsigned i = 0, n = update.lostFrames.length(); i < n; ++i) {
        const auto &ref = update.lostFrames[i].ref;
        if (ref.kind != SentFrameKind::Data) continue;
        uint64_t end = ref.offset + ref.length + unsigned(ref.fin);
        if (end > m_txRtoEnd) m_txRtoEnd = end;
      }
      applyLossUpdateTx(update);
    } else done = reclaimDataRtoBatch(next, batch);
    if (gen != m_txRuntimeGen || disconnecting()) return;
    if (!done) {
      app()->txRun([link = impl(), next, gen, batch, priority, rack]() mutable {
	link->dataRtoRecovery(next, gen, batch, priority, rack);
      });
      return;
    }
    {
      auto &space = m_txPkts;
      bool ready = space.prioritizeRetransmit(next, priority, RecoveryScanBatch,
	[this, next](const SentFrameRef &ref) {
	  bool fin = ref.fin && next == ref.offset + ref.length;
	  return frameStillUnackd(ref) &&
	    txStillUnackd(next, fin ? 0 : 1, fin);
	});
      if (priority.epoch != space.sackEpoch()) { scheduleDataRto(); return; }
      if (!ready) {
	app()->txRun([link = impl(), next, gen, batch, priority, rack]() mutable {
	  link->dataRtoRecovery(next, gen, batch, priority, rack);
	});
	return;
      }
    }
    updateCongestionDiag();
    if (priority.found)
      attemptRTO([link = impl()] { return link->retransmit(true, 1); });
    scheduleLossTimer();
    scheduleDataRto();
  }

  bool reclaimDataRtoBatch(uint64_t next, PktAckBatch &batch) {
    PktTxUpdate update;
    bool done = m_txPkts.reclaimBytesBatch(
      next, batch, RecoveryScanBatch, update);
    for (unsigned i = 0, n = update.lostFrames.length(); i < n; ++i) {
      const auto &ref = update.lostFrames[i].ref;
      if (ref.kind != SentFrameKind::Data) continue;
      uint64_t end = ref.offset + ref.length + unsigned(ref.fin);
      if (end > m_txRtoEnd) m_txRtoEnd = end;
    }
    applyLossUpdateTx(update);
    return done;
  }

  uint64_t txPackets() const { return m_txDiag.packetsTx; }

  bool nextRetransmit(SentFrameRef &ref) {
    while (m_txPkts.nextRetransmit(ref)) {
      SentFrameRef tail;
      if (!clipDataRetx(ref, tail)) continue;
      if (tail) requeueRetransmit(tail);
      ++m_txDiag.retransmittedRanges;
      return true;
    }
    return false;
  }

  bool requeueRetransmit(const SentFrameRef &ref) {
    return frameStillUnackd(ref) && m_txPkts.requeueRetransmit(ref);
  }

  bool recordTxPkt(uint64_t id, unsigned bytes, const SentFrameRef &ref,
      const TCPHeader &header, EcnMark::T ecn) {
    SentPkt packet;
    packet.pn = id;
    packet.bytes = bytes;
    packet.ecn = ecn;
    packet.sentTime = transportNow();
    packet.tsKnown = header.options.flags & TCPOptions::TS;
    packet.tsval = header.options.tsval;
    packet.ackEliciting = packet.inFlight = true;
    packet.addFrame(ref);
    if (!m_txPkts.add(packet)) return false;
    if (!txStillUnackd(ref.offset, ref.length, ref.fin))
      recordTxUnackd(ref.offset, ref.length, ref.fin);
    if (ZuUnlikely(app()->congestionControl())) m_congestion.sent(bytes);
    return true;
  }

  uint64_t txNext() const { return m_txNext; }
  uint64_t txAckd() const { return m_txAckd; }

  void applyAckUpdateTx(const PktTxUpdate &update, TxAckWork &work) {
    bool enabled = app()->congestionControl();
    uint64_t epoch = 0;
    if (ZuUnlikely(enabled)) epoch = m_congestion.epoch();
    for (unsigned i = 0, n = update.ackdFrames.length(); i < n; ++i) {
      if (work.gen != m_txRuntimeGen) return;
      ackTxFrame(update.ackdFrames[i].ref);
    }
    if (work.gen != m_txRuntimeGen) return;
    if (ZuUnlikely(enabled)) {
      if (!work.tcpECE) work.growth.stage(m_congestion, epoch, update.eligibleAckdBytes);
      if (update.normalAckdBytes) {
	m_congestion.release(update.normalAckdBytes);
	work.congestionOpened = true;
      }
    }
  }
  void applyLossUpdateTx(const PktTxUpdate &update) {
    if (ZuUnlikely(app()->congestionControl()) && update.normalLostBytes) {
      m_congestion.lostAt(
	update.normalLostBytes,
	uint64_t(update.normalLostSentTime.microsecs()),
	uint64_t(transportNow().microsecs()));
      noteCongestionReduction();

    }
    if (update.pmtudLostBytes) {
      if (ZuUnlikely(app()->congestionControl()))
	m_congestion.lostAt(
	  update.pmtudLostBytes,
	  uint64_t(update.pmtudLostSentTime.microsecs()),
	  uint64_t(transportNow().microsecs()), true);
      onPMTUDProbeLost(update.pmtudLostSize);

    }
  }

  void resetSACKRecovery() {
    m_txSACKEpoch = m_txPkts.sackEpoch();
    m_txSACKHigh = m_txSACKEnd = 0;
    m_txSACKBeforePN = U64Null;
    m_txSACKDup = 0;
  }
  void prepareSACK(TxAckWork &work) {
    if (!work.tcpAck) return;
    if (!(m_txTCPState.flags & TCPOptionState::SACKReceive)) {
      if (m_txSACKEnd && m_txAckd >= m_txSACKEnd) m_txSACKEnd = 0;
      if (work.duplicateAck) { if (m_txSACKDup < 3) ++m_txSACKDup; }
      else m_txSACKDup = 0;
      if (!m_txSACKEnd && m_txSACKDup == 3 && m_txAckd < m_txNext) {
        m_txSACKEnd = m_txNext;
        work.fallbackLoss = true;
      }
      return;
    }
    auto &space = m_txPkts;
    if (m_txSACKEpoch != space.sackEpoch()) resetSACKRecovery();
    work.sackBatch.epoch = work.sackLossBatch.epoch = space.sackEpoch();
    work.sackAckFence = m_txAckd;
    const auto &options = work.ack.options;
    unsigned n = options.sackCount;
    if (n > TCPOptions::MaxSACKBlocks) return;
    bool duplicate = options.dsack(uint32_t(work.ack.byteNext));
    uint64_t maximum = m_txNext;
    if (m_finDequeued && maximum > m_txBytes) maximum = m_txBytes;
    for (unsigned i = 0; i < n; ++i) {
      const auto &block = options.sack[i];
      if (!block.valid()) continue;
      uint64_t first = tcpPosition(block.left, work.ack.byteNext);
      if (ZuNull(first)) continue;
      uint64_t last = tcpPosition(block.right, first);
      if (last <= first || last > maximum) continue;
      if (!i && duplicate) {
	++m_txDSACKReports;
	m_rack.ack(m_txAckd, m_txNext, true);
	continue;
      }
      if (first <= m_txAckd || first <= work.ack.byteNext) continue;
      unsigned at = 0;
      while (at < work.sackCount && work.sacks[at].first < first) ++at;
      for (unsigned j = work.sackCount; j > at; --j) work.sacks[j] = work.sacks[j - 1];
      work.sacks[at] = {first, last};
      ++work.sackCount;
    }
    unsigned count = 0;
    for (unsigned i = 0; i < work.sackCount; ++i) {
      const auto span = work.sacks[i];
      if (count && span.first <= work.sacks[count - 1].last) {
	if (span.last > work.sacks[count - 1].last) work.sacks[count - 1].last = span.last;
      } else work.sacks[count++] = span;
    }
    work.sackCount = count;
    m_rack.ack(m_txAckd, m_txNext, false);
    if (m_txSACKEnd && m_txAckd >= m_txSACKEnd) {
      m_rack.recovery(false);
      m_txSACKEnd = 0;
      m_txSACKBeforePN = U64Null;
      m_txSACKDup = 0;
    }
    if (m_txSACKHigh <= m_txAckd) m_txSACKHigh = 0;
    if (count && work.sacks[count - 1].last > m_txSACKHigh)
      m_txSACKHigh = work.sacks[count - 1].last;
    if (work.duplicateAck && count && work.ack.byteNext == m_txAckd) {
      if (m_txSACKDup < 3) ++m_txSACKDup;
    } else m_txSACKDup = 0;

  }
  bool serviceSACK(TxAckWork &work) {
    if (work.fallbackLoss) {
      if (m_peerWindowZero || work.ack.byteNext != m_txAckd) return true;
      PktTxUpdate update;
      bool done = m_txPkts.reclaimBytesBatch(
        m_txAckd, work.fallbackBatch, RecoveryScanBatch, update);
      applyLossUpdateTx(update);
      if (update.lostBytes) {
        if (update.normalLostBytes) markFastRecovery();
        work.retransmit = true;
      }
      return done;
    }
    if (!work.sackBatch.epoch) return true;
    auto &space = m_txPkts;
    if (work.sackBatch.epoch != space.sackEpoch() || work.sackAckFence != m_txAckd)
      return true;
    if (!work.sackMarked) {
      bool done = space.sackBytesBatch(work.sacks, work.sackCount, work.sackBatch,
        RecoveryScanBatch, &m_rack, work.ackTime,
        bool(work.ack.options.flags & TCPOptions::TS), work.ack.options.tsecr);
      // The first accepted SACK makes a selected TLP ineligible, even when
      // this bounded ACK still has more records to visit on a later turn.
      if (space.sackedFlightBytes() && m_tlpTimerSelected) {
	disarmPTO_();
        schedulePTO_();
        scheduleDataRto();
      }
      if (!done) return false;
      work.sackMarked = true;
    }
    if (m_peerWindowZero) { m_rack.deadline = ZuTime{}; return true; }
    PktTxUpdate update;
    bool done = space.rackLossBatch(
      m_rack, transportNow(), work.rackBatch, RecoveryScanBatch, update);
    if (update.lostBytes) {
      m_rack.recovery(true);
      m_tlp.recovery();
      m_txSACKEnd = m_txNext;
    }
    applyLossUpdateTx(update);
    if (update.lostBytes) {
      if (update.normalLostBytes) markFastRecovery();
      work.retransmit = true;
    }
    return done;
  }

  void processAckTx(TxAckWork work) {
    if (work.gen != m_txRuntimeGen || work.ack.byteNext > m_txNext) return;
    auto &ack = work.ack;
    if (!work.ecnValidated) {
      work.ackTime = transportNow();
      if (m_txTCPState.flags & TCPOptionState::SACKReceive) {
        ZuTime minimum = m_rtt.min();
	if (*minimum && (!*m_rack.minRTT || minimum < m_rack.minRTT)) m_rack.minRTT = minimum;
        if (*m_rtt.smoothed()) m_rack.srtt = m_rtt.smoothed();
        m_rack.beginAck(work.ackTime);
      }
      if (work.tcpECE) receiveECE(ack.byteNext, work.ackTime);
      work.previousByteAck = m_txAckd;
      bool dsack = ack.options.dsack(uint32_t(ack.byteNext)) &&
	ack.options.sack[0].right == uint32_t(m_tlp.end());
      bool repaired = m_tlp.ack(ack.byteNext, work.duplicateAck, ack.options.sackCount, dsack);
      if (ZuUnlikely(app()->congestionControl()) && repaired)
	m_congestion.congestionEventAt(uint64_t(m_tlp.sentTime().microsecs()),
	  uint64_t(work.ackTime.microsecs()));
      work.byteProgress = ack.byteNext > m_txAckd;
      if (work.byteProgress) {
	m_txAckd = ack.byteNext;
	updateUserTimeout_(work.ackTime);
	m_dataRto.ack(work.ackTime, m_txAckd < m_txNext, m_rtt, app()->rtoParams());
	work.rtoDeadline = m_dataRto.deadline();
	scheduleDataRto();
      }
      prepareSACK(work);
      work.ecnValidated = true;
    }
    if (!work.bytePhase) {
      PktTxUpdate update;
      uint64_t boundary = U64Null;
      if (ZuUnlikely(app()->congestionControl())) boundary = m_congestion.recoveryStartTime();
      bool done = !work.byteProgress || m_txPkts.ackBytesBatch(ack.byteNext, work.byteBatch,
	RecoveryScanBatch, &update, boundary,
	bool((m_txTCPState.flags & TCPOptions::TS) && (ack.options.flags & TCPOptions::TS)),
	ack.options.tsecr, (m_txTCPState.flags & TCPOptionState::SACKReceive) ? &m_rack : nullptr,
	work.ackTime);
      applyAckUpdateTx(update, work);
      if (work.gen != m_txRuntimeGen || disconnecting()) return;
      if (!done) {
	app()->txRun([link = impl(), work = ZuMv(work)]() mutable {
	  link->processAckTx(ZuMv(work));
	});
	return;
      }
      work.bytePhase = true;
    }
    if (!work.sackPhase) {
      if (!serviceSACK(work)) {
	app()->txRun([link = impl(), work = ZuMv(work)]() mutable {
	  link->processAckTx(ZuMv(work));
	});
	return;
      }
      work.sackPhase = true;
    }
    if (work.gen != m_txRuntimeGen || disconnecting()) return;
    if (work.byteProgress) {
      auto &sample = work.byteBatch;
      uint32_t distance = ack.options.tsecr - m_txAmbiguousTS;
      bool timestamp = sample.tsMatch && !sample.tsAmbiguous &&
	(!m_txAmbiguousTSKnown || (distance && distance < uint32_t(0x80000000)));
      ZuTime sent = timestamp ? sample.tsSentTime : sample.latestSentTime;
      if ((timestamp || work.previousByteAck >= m_txRttFence) && *sent && sent < work.ackTime) {
	m_rtt.sample(work.ackTime - sent);
	m_tlp.sampledRTT();
      }
    }
    if (ZuUnlikely(app()->congestionControl())) work.growth.commit(m_congestion);
    if (work.byteProgress && ack.byteNext == m_txAckd &&
	m_dataRto.deadline() == work.rtoDeadline)
      m_dataRto.ack(work.ackTime, m_txAckd < m_txNext, m_rtt, app()->rtoParams());
    updateCongestionDiag();
    if (work.byteProgress) armTLP();
    schedulePTO_();
    scheduleLossTimer();
    updatePersist();
    scheduleDataRto();
    updateUserTimeout_();
    if (m_txAckd >= m_txSACKEnd) m_fastPendingEpoch = U64Null;
    bool retransmitted = false;
    if ((congestionAllowance() || fastRecoveryReady()) &&
	!m_peerWindowZero && m_txPkts.retransmitPending())
      retransmitted = impl()->retransmit(true, 2);
    if (work.retransmit && !retransmitted && !m_peerWindowZero) impl()->queueRetransmit();
    if (work.windowUpdate && m_txDataCredit.available()) impl()->flowCredit();
    impl()->flushTx();
    finishMxTx();
  }

  ZuTime transportNow() const { return app()->transportNow(); }
  static constexpr ZuTime intervalUS(uint64_t usec) {
    return ZuTime{
      int64_t(usec / TimeUSPerSec),
      int64_t((usec % TimeUSPerSec) * TimeNSPerUS)};
  }
  static constexpr ZuTime intervalMS(uint64_t ms) {
    return ZuTime{
      int64_t(ms / TimeMSPerSec),
      int64_t((ms % TimeMSPerSec) * TimeNSPerMS)};
  }

  // Only one whole original can occupy the native SYN. Its retained byte-index
  // record owns early delivery independently of scalar SYN setup.
  void rejectTFOTx() {
    if (!m_txTFOEnd || m_txAckd >= m_txTFOEnd) return;
    // One early original exists. Retain its byte-index identity for a late
    // accepted SYNACK, and queue the existing ordinary retransmission path.
    // Handshake fallback releases flight accounting without congestion loss.
    PktAckBatch batch;
    PktTxUpdate update;
    m_txPkts.reclaimBytesBatch(0, batch, 1, update);
    if (ZuUnlikely(app()->congestionControl()) && update.normalLostBytes) {
      m_congestion.release(update.normalLostBytes);
      updateCongestionDiag();
    }
  }
  void fallbackTFO() {
    if (establishedTx() || m_txTFOFallback)
      return;
    m_txTFOFallback = true;
    m_txLocalTCPOptions.flags &= ~TCPOptions::TFO;
    m_txLocalTCPOptions.tfoLength = 0;
    m_txSYNOptions.flags &= ~TCPOptions::TFO;
    m_txSYNOptions.tfoLength = 0;
    if (!m_txOrigins.server) rejectTFOTx();
  }

  bool sendTCPReset() { return false; }
  uint8_t tcpResetFlags() const { return m_txOrigins.peerKnown ? 0x14 : 0x04; }
  bool sendPersistProbe() { return false; }
  void tcpResetAbort(bool peer, bool = true) { disconnect(peer); }

private:

  void maybeExtendMaxData() {
    uint64_t window = app()->maxData();
    uint64_t maximum = m_rxRetired + window;
    if (maximum < m_rxRetired || maximum <= m_rxDataCredit.limit()) return;
    bool reopened = m_rxDataCredit.limit() <= rxByteNext();
    m_rxDataCredit.extend(maximum);
    publishTCPEcho();
    // The current TCP receive will request its cumulative ACK after app delivery.
    if (reopened || !m_rxAckHoldEligible) requestTCPAck(!reopened);
  }
  bool rxInvoked() const {
    ZiAssert(m_app && m_app->mx(), "Zutcp", (),
      "TCP link Rx access before app initialization", return false);
    return m_app->rxInvoked();
  }
  bool txInvoked() const {
    ZiAssert(m_app && m_app->mx(), "Zutcp", (),
      "TCP link Tx access before app initialization", return false);
    return m_app->txInvoked();
  }

  void scheduleCxnTimer(
    const char *name, CxnTimer::T action,
    ZuTime out, int mode, ZmScheduler::Timer *timer,
    ZuTime *reservation = nullptr) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP timer schedule outside Tx thread", return);
    ZiAssert(app() && app()->mx(), "Zutcp", (),
      "TCP timer schedule before app initialization", return);
    if (disconnecting()) return;
    if (debugLog()) ZiLOG(Debug, "Zutcp", ([name](auto &s) {
      s << "TCP timer armed name=" << name;
    }));
    auto target = timerState(action).deadline;
    if (reservation) {
      ZmAssert_(mode == ZmScheduler::Update);
      if (**reservation && *reservation <= out) { *target = out; return; }
      // A node or an already queued callback will service this owner by then.
      *reservation = out;
    } else if (*timer && **target &&
	((mode == ZmScheduler::Advance && *target <= out) ||
	 (mode == ZmScheduler::Defer && *target >= out))) return;
    *target = out;
    app()->mx()->add(timer, out, ZmScheduler::Update,
      [link = impl(), action](auto &&arm) {
	return arm([link, action]() mutable {
	  if (link->disconnecting()) return;
	  link->cxnTimer(action);
	});
      }, app()->txThread());
  }

  TimerState timerState(CxnTimer::T action) {
    switch (action) {
      case CxnTimer::Connect: return {&m_connectTimer, &m_connectTimerOut};
      case CxnTimer::User: return {&m_userTimer, &m_userTimerOut};
      case CxnTimer::CloseDrain: return {&m_closeDrainTimer, &m_closeDrainTimerOut};
      case CxnTimer::FinWait: return {&m_finWaitTimer, &m_finWaitTimerOut};
      case CxnTimer::AckDelay: return {&m_ackDelayTimer, &m_ackDelayTimerOut};
      case CxnTimer::Loss: return {&m_lossTimer, &m_lossTimerOut};
      case CxnTimer::PTO: return {&m_ptoTimer, &m_ptoTimerOut};
      case CxnTimer::RTO: return {&m_rtoTimer, &m_rtoTimerOut};
      case CxnTimer::Persist: return {&m_persistTimer, &m_persistTimerOut};
      case CxnTimer::Pace: return {&m_paceTimer, &m_paceTimerOut};
      case CxnTimer::Idle: return {&m_idleTimer, &m_idleTimerOut};
      case CxnTimer::HeartBeat: return {&m_heartBeatTimer, &m_heartBeatTimerOut};
      case CxnTimer::TxRetry: return {&m_txRetryTimer, &m_txRetryOut};
      default: return {&m_pmtudTimer, &m_pmtudTimerOut};
    }
  }
  ZuTime *timerReservation(CxnTimer::T action) {
    switch (action) {
      case CxnTimer::User: return &m_userTimerRes;
      case CxnTimer::PTO: return establishedTx() ? &m_ptoTimerRes : nullptr;
      case CxnTimer::RTO: return &m_rtoTimerRes;
      default: return nullptr;
    }
  }
  void cancelTimer(CxnTimer::T action, ZmScheduler::Timer *timer) {
    *timerState(action).deadline = ZuTime{};
    app()->mx()->cancel(timer);
  }

protected:
  void cxnTimer(CxnTimer::T action) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "connection timer dispatch outside Tx thread", return);
    auto state = timerState(action);
    auto reservation = timerReservation(action);
    if (reservation) *reservation = ZuTime{};
    ZuTime out = *state.deadline;
    if (!*out) return;
    if (out > transportNow()) {
      scheduleCxnTimer("deadline recheck", action, out, ZmScheduler::Update,
	state.timer, reservation);
      return;
    }
    *state.deadline = ZuTime{};
    switch (action) {
      case CxnTimer::Connect:
	if (m_txLinkState == LinkState::Handshaking) impl()->connectExpired();
	break;
      case CxnTimer::User:
	userExpired();
	break;
      case CxnTimer::CloseDrain:
      case CxnTimer::FinWait:
	if (!linkClosedTx()) expirePolicy(action);
	break;
      case CxnTimer::AckDelay:
	ackDelay();
	break;
      case CxnTimer::Loss:
	m_lossTimerOut = ZuTime{};
	lossTime();
	break;
      case CxnTimer::PTO:
	m_ptoTimerOut = ZuTime{};
	impl()->pto();
	break;
      case CxnTimer::RTO:
	m_rtoTimerOut = ZuTime{};
	dataRtoExpired();
	break;
      case CxnTimer::Persist:
	persistExpired();
	break;
      case CxnTimer::Pace:
	if (m_txDataGen == dataGen()) {
	  impl()->retransmit();
	  impl()->flushTx();
	}
	break;
      case CxnTimer::Idle:
	m_idleTimerOut = ZuTime{};
	idleTimeout();
	break;
      case CxnTimer::HeartBeat:
	m_heartBeatTimerOut = ZuTime{};
	heartBeatTick();
	break;
      case CxnTimer::TxRetry:
	if (m_txDataGen == dataGen() && !linkClosedTx()) {
	  app()->waitTx(this);
	  if (!txWaitPrev) impl()->flushTx();
	}
	break;
      case CxnTimer::PMTUD:
	pmtudTimeout();
	break;
    }
  }

private:

  // Fallback probes restart pre-establishment recovery when no ack-eliciting
  // packet remains in flight to clock Initial PTO progress.
  enum { PTOFallbackProbeDelayNS = 100000000 };

  LinkState::T publicLinkState() const {
    return LinkState::T(m_publicLinkState.load_());
  }
  void initLinkState(LinkState::T state) {
    m_rxLinkState = state;
    m_txLinkState = state;
    m_publicLinkState = unsigned(state);
  }
  void linkStateRx(LinkState::T state) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP lifecycle transition outside Rx thread", return);
    m_rxLinkState = state;
    m_publicLinkState = unsigned(state);
  }
  LinkStateSnapshot linkSnapshotRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP lifecycle snapshot outside Rx thread", return {});
    return LinkStateSnapshot{
      .error = m_rxAppClose.error,
      .state = m_rxLinkState,
      .closed = m_rxAppClose.closed,
      .application = m_rxAppClose.application};
  }
  LinkStateSnapshot linkSnapshotTx() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP lifecycle snapshot outside Tx thread", return {});
    return LinkStateSnapshot{
      .error = m_txAppClose.error,
      .state = m_txLinkState,
      .closed = m_txAppClose.closed,
      .application = m_txAppClose.application};
  }
  void applyLinkSnapshotTx(LinkStateSnapshot snapshot) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP lifecycle snapshot apply outside Tx thread", return);
    if (snapshot.state < m_txLinkState) return;
    bool opening = m_txLinkState == LinkState::Starting &&
      snapshot.state == LinkState::Handshaking;
    m_txAppClose = LinkCloseState{
      .error = snapshot.error,
      .closed = snapshot.closed,
      .application = snapshot.application};
    m_txLinkState = snapshot.state;
    if (opening)
      scheduleCxnTimer("connect", CxnTimer::Connect, transportNow() + app()->connectTimeout(),
	ZmScheduler::Update, &m_connectTimer);
    else if (snapshot.state >= LinkState::Established)
      cancelTimer(CxnTimer::Connect, &m_connectTimer);
    updateUserTimeout_();
    updateCloseTimers();
  }
  void publishLinkSnapshotTx() {
    LinkStateSnapshot snapshot = linkSnapshotRx();
    app()->txRun([link = impl(), snapshot]() mutable {
      if (link->disconnecting()) return;
      link->applyLinkSnapshotTx(snapshot);
    });
  }
  void resetLinkStateRx() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP lifecycle reset outside Rx thread", return);
    m_rxAppClose = {};
    m_publicCloseError = 0;
    linkStateRx(LinkState::Starting);
    m_suspiciousDataFrames = 0;
    m_suspiciousDataClosed = false;
  }

protected:
  bool startHandshake() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP handshake transition outside Rx thread", return false);
    if (m_rxLinkState != LinkState::Starting) return false;
    linkStateRx(LinkState::Handshaking);
    publishLinkSnapshotTx();
    return true;
  }

private:
  bool establishState() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP establish transition outside Rx thread", return false);
    if (m_rxLinkState != LinkState::Handshaking) return false;
    linkStateRx(LinkState::Established);
    publishLinkSnapshotTx();
    return true;
  }

  bool closeLinkStateRx() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP close transition outside Rx thread", return false);
    if (m_rxLinkState >= LinkState::Closing) return false;
    linkStateRx(LinkState::Closing);
    return true;
  }
  bool drainLinkStateRx() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP drain transition outside Rx thread", return false);
    if (m_rxLinkState >= LinkState::Draining) return false;
    linkStateRx(LinkState::Draining);
    return true;
  }
  void closedLinkStateRx() {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP closed transition outside Rx thread", return);
    if (m_rxLinkState == LinkState::Closed) return;
    linkStateRx(LinkState::Closed);
  }

protected:
  uint64_t sentPktCount() const { return m_txPkts.count(); }

public:

  using Rx = ZmPQRx<Self, DataRxPQueue, ZmPQRxGapIgnore<>>;
  using RxMsg = DataRxPQueue::Node;
  using RxQueueSpan = DataRxPQueue::Span;
  using TxUnackdQueue = DataTxPQueue;

  uint64_t txBytes() const { return m_txBytes; }
  uint64_t txBufferedBytes() const { return m_txBufferedBytes; }
  uint64_t txCreditLimit() const { return m_txDataCredit.limit(); }
  uint64_t txCreditAvailable() const { return m_txDataCredit.available(); }
  // Initial peer connection window; upper framed protocols use it to avoid
  // declaring a frame which cannot cross a batched-credit boundary.
  uint64_t txFrameMax() const { return m_txFrameMax; }
  uint64_t rxCreditUsed() const { return m_rxDataCredit.used(); }
  uint64_t rxCreditLimit() const { return m_rxDataCredit.limit(); }
  uint64_t rxCreditAvailable() const { return m_rxDataCredit.available(); }
  uint64_t rxAdmitted() const { return m_rxAdmitted; }
  uint64_t rxRetired() const { return m_rxRetired; }
  uint64_t rxRetirable() const {
    uint64_t limit = m_resetReceived ? finalSize() : m_rxDelivered;
    return m_rxRetired < limit ? limit - m_rxRetired : 0;
  }
  unsigned txRangeCount() const { return m_txRanges.count_(); }
  unsigned txQueueCount() const {
    return unsigned(m_txQueueCount.load_() & TxQueueState::CountMask);
  }
  bool txAdmissionClosed() const { return m_txQueueCount.load_() & TxQueueState::Closed; }
  void closeTxAdmission() { m_txQueueCount |= TxQueueState::Closed; }
  uint64_t dataGen() const { return m_dataGen.load_(); }
  void txQueueMax(unsigned v) { m_txQueueMax = v; }
  void txErrorFn(ZiTxErrorFn fn) { m_txErrorFn = ZuMv(fn); }
  unsigned txUnackdCount() const { return m_txUnackd.count_(); }
  uint64_t txUnackdBytes() const { return m_txUnackd.length_(); }
  uint64_t rxBytes() const { return m_rxDelivered; }
  uint64_t finalSize() const { return m_rxState.finalSize(); }
  unsigned rxPending() const { return m_rxQueue.count_(); }
  uint64_t rxAppError() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection Rx error access outside Rx thread", return 0);
    return m_rxAppError;
  }
  DataError::T rxError() const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection Rx error access outside Rx thread",
      return DataError::None);
    return m_rxError;
  }
  uint64_t txAppError() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP connection Tx error access outside Tx thread", return 0);
    return m_txAppError;
  }
  DataError::T txError() const {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP connection Tx error access outside Tx thread",
      return DataError::None);
    return m_txError;
  }
  TcpCloseState::T tcpCloseState() const { return m_tcpCloseState; }
  void releaseCxnRx() {
    ZiAssert(rxInvoked(), "Zutcp", (), "connection admission release outside Rx", return);
    if (auto stack = app()) stack->releaseCxn(*this);
  }
  bool admittedRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (), "admission inspection outside Rx", return false);
    return admission & Cxn::Admitted;
  }
  bool deferCxnRelease() const { return false; }
  void closingCxnRx() {
    ZiAssert(rxInvoked(), "Zutcp", (), "connection close admission outside Rx", return);
    if (auto stack = app()) stack->closingCxn(*this);
  }
  ClosedTupleKey closedKeyRx() const override {
    ZiAssert(rxInvoked(), "Zutcp", (), "closed tuple outside Rx", return {});
    return m_closedKeyRx;
  }
  ClosedTuple closedSnapshotRx(const ClosedTupleKey &key) const {
    ZiAssert(rxInvoked(), "Zutcp", (), "closed snapshot outside Rx", return {});
    uint32_t next = uint32_t(rxByteNext());
    if (m_rxOrigins.peerKnown) next += uint32_t(m_rxOrigins.peer + 1);
    return {.key = key, .tsRecentTime = m_rxTSRecentTime, .rxNext = next,
      .tsRecent = m_rxTSRecent, .timestamps = bool(m_rxTCPState.flags & TCPOptions::TS) &&
	m_rxTSKnown,
      .fin = m_rxState.finSeen() && m_rxState.complete()};
  }
  void closedSnapshotTx(ClosedTuple &record) const {
    ZiAssert(txInvoked(), "Zutcp", (), "closed snapshot outside Tx", return);
    record.timestamps &= m_txTSKnown;
    record.lastSentTS = m_txLastTS;
    record.txNext = uint32_t(m_txNext);
    if (m_txOrigins.localKnown)
      record.txNext += uint32_t(m_txOrigins.local + 1);

  }
  bool finSent() const { return m_fin; }
  bool finDequeued() const { return m_finDequeued; }
  bool txCompleted() const { return m_txCompleted; }
  bool txDrained() const {
    return !txQueueCount() && !m_txUnackd.count_();
  }
  bool finCredit() const {
    return m_txBytes < m_txDataCredit.limit();
  }
  bool finReady() const {
    return !m_resetSent && m_fin && !m_finDequeued && !txQueueCount() && finCredit();
  }
  bool finReceived() const { return m_rxState.finSeen(); }
  bool resetSent() const { return m_resetSent; }
  bool resetReceived() const { return m_resetReceived; }
  bool stopSent() const { return m_stopSent; }
  bool resetAckd() const { return m_resetAckd; }
  bool stopAckd() const { return m_stopAckd; }
  bool stopReceived() const { return m_stopReceived; }
  bool readOpen() const { return !m_resetReceived && !rxComplete(); }

  bool rxComplete() const {
    return m_rxState.complete() && m_rxDelivered == m_rxState.finalSize();
  }
  unsigned rxQueued() const { return m_rx.count_(); }

  Reader &reader() { return m_rx; }

  bool retireRx(uint64_t n) {
    if (!impl() || !retireRxData(n)) return false;
    if (!mxCxn && !m_mxRxActive) finishNativeRx();
    return true;
  }
  bool retireRxData(uint64_t n) {
    if (n > rxRetirable()) return false;
    m_rxRetired += n;
    maybeExtendMaxData();
    return true;
  }

  DataRxPQueue *rxQueue() { return &m_rxQueue; }
  void closeRx() {
    if (impl() && this->app() && this->app()->mx())
      ZiAssert(rxInvoked(), "Zutcp", (),
	"TCP connection Rx close outside Rx thread", return);
    while (m_rxQueue.shift());
    m_rx.clean();
    m_rxRetained.clean();
  }
  TxUnackdQueue *txUnackdQueue() { return &m_txUnackd; }

  void txCredit(uint64_t limit) {
    m_txDataCredit.set(limit);
    if (!m_txFrameMax) {
      m_txFrameMax = limit;
      if (!uint64_t(m_writeCredit)) m_writeCredit = limit;
    }
  }
  void extendTxCredit(uint64_t limit) {
    m_txDataCredit.extend(limit);
    if (!m_txFrameMax) {
      m_txFrameMax = limit;
      if (!uint64_t(m_writeCredit)) m_writeCredit = limit;
    }
  }
  bool consumeTxCredit(uint64_t n, bool wholePacket = false) {
    bool consumed = wholePacket ?
      m_txDataCredit.consumePacket(n) : m_txDataCredit.consume(n);
    if (!consumed) return false;
    updatePersist();
    return true;
  }
  void rxCredit(uint64_t limit) { m_rxDataCredit.set(limit); }
  void extendRxCredit(uint64_t limit) { m_rxDataCredit.extend(limit); }
  bool consumeRxCreditTo(uint64_t n) { return m_rxDataCredit.consumeTo(n); }

  void process(RxMsg *msg) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection process outside Rx thread", return);
    if (!msg) return;
    DataRx &data = msg->data();
    if (!data.length) return;
    ZiAssert(data.skip + data.length <= data.size, "Zutcp", (),
      "connection Rx queued slice exceeds packet-backed range", return);
    m_rxDelivered += data.length;
    m_rxState.delivered(m_rxDelivered);
    ZmRef<ZiRxQueue::Node> buf =
      static_cast<ZiRxQueue::Node *>(msg);
    m_rx.push(ZuMv(buf));
  }
  void request(const RxQueueSpan &, const RxQueueSpan &) { }
  void scheduleDequeue() { rxRun([cxn = ZmRef<Self>{impl()}, gen = m_rxDataGen]() {
    if (gen == cxn->m_rxDataGen) cxn->dequeueRx();
  }); }
  void rescheduleDequeue() { scheduleDequeue(); }
  void idleDequeue() { }
  void dequeueRx() {
    Rx::dequeue();
    if (impl() && !m_rx.empty())
      this->rxDequeued();
  }

  bool txRange(unsigned i, TxRange &range) const {
    auto iter = m_txRanges.citer();
    while (auto node = iter()) {
      if (i--) continue;
      const auto &data = node->data();
      range = TxRange{node, data.offset, data.bytes, data.dataOffset};
      return true;
    }
    return false;
  }
  bool finalTxRange(const TxRange &range) const {
    // A reserved off-shard write can still extend the tail. FIN consumes
    // one additional sequence number in both the peer and congestion windows.
    return m_fin && !m_finDequeued && txQueueCount() == 1 &&
      range.dataOffset + range.length == m_txBytes && finCredit() &&
      range.length < congestionAllowance();
  }
  bool nextTxRange(PktBudget &, TxRange &range, bool &fin) const {
    if (txRange(0, range)) { fin = finalTxRange(range); return true; }
    fin = false;
    if (!finReady()) return false;
    range = {};
    range.dataOffset = m_txBytes;
    fin = true;
    return true;
  }
  bool dequeueTxRange(TxRange &range) {
    TxRange selected;
    if (!txRange(0, selected)) return false;
    return consumeTxRange(range, selected, selected.length);
  }
  bool commitTxRange(TxRange &range, uint32_t length) {
    return consumeTxRange(range, length);
  }
  bool consumeTxRange(TxRange &range, uint32_t length) {
    TxRange selected;
    return txRange(0, selected) && consumeTxRange(range, selected, length);
  }
  bool commitTxRange(
    TxRange &range, const TxRange &selected, uint32_t length) {
    return consumeTxRange(range, selected, length);
  }
  bool consumeTxRange(
    TxRange &range, const TxRange &selected, uint32_t length) {
    if (!length) return false;
    if (!selected.storage) return false;
    uint64_t key = selected.dataOffset;
    auto part = m_txRanges.find(key);
    if (!part) return false;
    const auto &stored = part->data();
    if (part.ptr() != selected.storage.ptr() || stored.offset != selected.offset ||
	stored.bytes != selected.length || length > stored.length()) return false;
    auto node = m_txRanges.del(key);
    range = selected;
    range.length = length;
    if (range.storage->native) {
      unsigned prepared = range.offset + length - range.storage->payloadOffset;
      if (range.storage->preparedLength < prepared) range.storage->preparedLength = prepared;
    }
    m_txBufferedBytes -= length;
    if (length < node->data().length()) {
      node->data().clipHead(length);
      m_txRanges.add(ZuMv(node));
    } else {
      --m_txQueueCount;
      // Return producer credit after this packetizer turn has committed flow
      // credit, FIN and recovery metadata. Recovery retains the plaintext until
      // ACK independently of the now-empty application queue.
      if constexpr (!ZuIsSame<decltype(&Impl::txDequeued), void (Self::*)()>{}) {
	if (impl()) this->app()->txPost([
	  cxn = impl(), gen = dataGen()
	]() mutable {
	  if (gen == cxn->dataGen() && !cxn->disconnecting() && !cxn->resetSent() &&
	      cxn->txError() == DataError::None)
	    cxn->txDequeued();
	});
      }
    }
    updatePersist();
    return true;
  }

  bool dequeueFin(uint64_t &offset) {
    if (!finReady()) return false;
    offset = m_txBytes;
    m_finDequeued = true;
    return true;
  }
  bool recordTxUnackd(uint64_t offset, uint64_t length, bool fin) {
    if (!length && !fin) return false;
    return m_txUnackd.add(TxUnackdRange{offset, length, fin}) != ZmPQResult::Invalid;
  }
  bool discardTxUnackd(uint64_t offset, uint64_t length, bool fin = false) {
    uint64_t n = length + (fin ? 1 : 0);
    return n && m_txUnackd.clear(offset, n);
  }
  bool ackTxUnackd(
    uint64_t offset, uint64_t length, bool fin = false, const TxRange *range = nullptr) {
    uint64_t n = length + (fin ? 1 : 0);
    if (!n || !m_txUnackd.clear(offset, n)) return false;
    if (range && range->storage && range->storage->native) {
      auto source = range->storage.ptr();
      uint64_t base = range->dataOffset - (range->offset - source->payloadOffset);
      if (*source->backing && source->preparedLength == source->payloadLength &&
	  !txStillUnackd(base, source->payloadLength, source->fin)) {
	// Historical packet records keep identity for late ACKs, not live data.
	// Publish capacity before producer callbacks; kernel use still gates reuse.
	source->data = nullptr;
	source->backing.reset();
      }
    }
    if (fin) {
      m_finAckd = true;
      updateCloseTimers();
    }
    if (txDrained()) impl()->onTxDrained();
    if (m_finAckd && !m_txUnackd.count_() && !m_txCompleted) {
      m_txCompleted = true;
      impl()->txComplete(true);
    }
    return true;
  }
  bool txStillUnackd(uint64_t offset, uint64_t length, bool fin = false) const {
    uint64_t n = length + (fin ? 1 : 0);
    if (!n) return false;
    bool found = false;
    (void)m_txUnackd.spans(offset, n, [&found](const auto &) {
      found = true;
      return false;
    });
    return found;
  }

  template <bool AppThread>
  class Writer : public Zi::TxStream<Writer<AppThread>> {
    using Base = Zi::TxStream<Writer<AppThread>>;

  public:
    Writer(Cxn_ &cxn) : Writer{cxn, cxn.app()->txAllocator()} { }

    uint64_t frameMax() const { return m_cxn->txFrameMax(); }
    uint64_t gen() const { return m_gen; }

    ~Writer() { this->flush(); }
    Writer(Writer &&) = default;
    Writer &operator =(Writer &&) = default;

    ZmRef<ZiIOBuf> allocBuf_(unsigned skip) {
      if (!m_allocator || skip < m_allocator->headRoom || skip > this->maxSize() ||
	  m_gen != m_cxn->dataGen() || m_cxn->txAdmissionClosed()) return nullptr;
      unsigned mps = this->maxSize() - this->headRoom() - this->tailRoom();
      auto buf = m_allocator->allocBuf(m_cxn, 0, mps);
      if (buf) { buf->skip = skip; buf->length = 0; }
      return buf;
    }

    bool appendBuf(ZmRef<ZiIOBuf> buf) {
      if (!Base::flush()) return false;
      if (buf && !buf->failed() && !buf->length) return true;
      bool ok = sendBuf_(ZuMv(buf), 0);
      if (!ok) this->fail();
      return ok;
    }
    using Base::operator <<;
    Writer &operator <<(ZmRef<ZiIOBuf> buf) {
      appendBuf(ZuMv(buf));
      return *this;
    }

    bool sendBuf_(ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
      if (m_gen != m_cxn->dataGen()) return false;
      bool finish = flags & Zi::SendFlags::Finish();
      if constexpr (AppThread)
	return m_cxn->enqueue(ZuMv(buf), m_gen, finish);
      else
	return m_cxn->enqueue_(ZuMv(buf), 0, finish);
    }

  private:
    static unsigned capacity(Cxn_ &cxn, Zi::IOBufAllocator *a) {
      if (!a) return 0;
      if (a->type != Zi::IOBufType::TxTCP) return a->size;
      unsigned mps = unsigned(cxn.m_writeMPS);
      uint64_t credit = cxn.m_writeCredit;
      if (uint64_t(mps) > credit) mps = unsigned(credit);
      if (mps > a->capacity()) mps = a->capacity();
      return mps ? a->headRoom + mps + a->tailRoom : 0;
    }
    Writer(Cxn_ &cxn, Zi::IOBufAllocator *a) :
      Base(capacity(cxn, a), a ? a->headRoom : 0, a ? a->tailRoom : 0),
      m_cxn{&cxn}, m_gen{cxn.dataGen()}, m_allocator{a}
    {
      if (!a || this->maxSize() <= this->headRoom() + this->tailRoom()) this->fail();
    }
    // immutable
    Cxn_		*m_cxn;
    uint64_t	m_gen;
    Zi::IOBufAllocator *m_allocator;
  };

  auto writer() {
    ZmAssert(!txInvoked());
    return Writer<true>{*this};
  }
  Writer<false> writer_() { // direct call from within tx thread
    ZmAssert(txInvoked());
    return Writer<false>{*this};
  }

  void fin() {
    if (m_fin || m_resetSent) return;
    closeTxAdmission();
    m_fin = true;
    if (app())
      app()->rxRun([link = impl(), gen = m_txDataGen] {
	if (gen == link->m_rxDataGen && !link->disconnecting()) link->closingCxnRx();
      });
    updatePersist();
    updateCloseTimers();
    notifyTx();
  }
  void reset(uint64_t appError) {
    m_resetSent = true;
    m_txAppError = appError;
    impl()->sendTCPReset();
    closeStateTx(appError, true);
    impl()->tcpResetAbort(false);
  }
  void stop(uint64_t appError) { reset(appError); }

  bool receiveDataFrame(
    const ByteData &frame, ZmRef<ZiIOBuf> packet) {
    return receiveDataFrame_(frame, ZuMv(packet));
  }
  int processFrame(
    const ByteData &frame, ZmRef<ZiIOBuf> packet) {
    uint64_t delivered = m_rxState.delivered();
    bool finSeen = m_rxState.finSeen();
    unsigned pending = m_rxQueue.count_();
    if (!receiveDataFrame_(frame, ZuMv(packet))) return -1;
    // Publish accepted bytes before application delivery can queue a response.
    if ((m_rxState.delivered() != delivered || m_rxState.finSeen() != finSeen))
      publishTCPEcho();
    if (m_rxState.delivered() == delivered && m_rxState.finSeen() == finSeen &&
	m_rxQueue.count_() == pending)
      return 0;
    return processRx();
  }
  bool applicationReadyRx(bool = false) const { return true; }
  void resumeApplicationRx(uint64_t gen) {
    if (mxCxn || gen != m_rxDataGen ||
	disconnecting() || m_rxAborting || (m_rx.empty() && !finReceived())) return;
    if (processRx() < 0 && gen == m_rxDataGen && !m_rxAborting)
      noteInvalidData(TransportError::FinalSize, false, true);
  }
  int processRx(bool early = false) {
    early |= m_rxTFOAllow;
    // Native handshake owners gate early delivery on writer readiness; bare
    // Cxn_ users retain their existing application-readiness policy.
    if (!impl()->applicationReadyRx(early)) return 0;
    if (mxCxn) return recvMx();
    uint64_t gen = m_rxDataGen;
    m_mxRxActive = true;
    int result = impl()->process(m_rx);
    m_mxRxActive = false;
    if (result >= 0 && gen == m_rxDataGen) finishNativeRx();
    return result;
  }

  void abortTCPMx() {
    ZiAssert(txInvoked(), "Zutcp", (), "TCP abrupt close outside Tx", return);
    if (m_mxFinishing) return;
    impl()->sendTCPReset();
    closeStateTx();
  }

  bool abortingRx() const {
    ZiAssert(rxInvoked(), "Zutcp", (), "native abort state outside Rx", return false);
    return m_rxAborting;
  }
  template <typename L> void abortLocalRx(
    uint64_t error, L &&drain, bool application = false)
  {
    ZiAssert(rxInvoked(), "Zutcp", (), "local native abort outside Rx", return);
    if (!m_rxAborting) {
      closingCxnRx();
      m_rxAborting = true;
      closeDataRx();
      cancelTimers();
    }
    // Preserve completion callbacks from repeated explicit abort requests. All
    // output decisions remain ordered on Tx before the existing Rx owner drain.
    app()->txRun([link = ZmRef<Impl>{impl()}, error, application, gen = m_rxDataGen,
      drain = ZuFwd<L>(drain)]() mutable {
      if (gen != link->m_txDataGen) return;
      link->closeTxAdmission();
      if (!link->disconnecting()) {
	link->sendTCPReset();
	if (!link->linkClosedTx()) link->closeStateTx(error, application);
      }
      link->app()->rxRun([link = ZuMv(link), gen, drain = ZuMv(drain)]() mutable {
	if (gen == link->m_rxDataGen) drain();
      });
    });
  }

  void closeMxRx() {
    ZiAssert(rxInvoked(), "Zutcp", (), "mx receive close intent outside Rx", return);
    if (!mxCxn || disconnecting()) return;
    m_mxRxClosing = true;
    recvMx();
  }

  void shutdownMx(bool peer = false) {
    ZiAssert(txInvoked(), "Zutcp", (), "mx FIN initiation outside Tx", return);
    if (!mxCxn || disconnecting()) return;
    auto &io = mxCxn->txContext();
    if (peer && mxCxn->txUp() && !m_fin && !io.completed() && io.buf) {
      if (!io.disconnected()) m_mxClosePeer = true;
      io.disconnect();
      sendMx();
      return;
    }
    mxCxn->txUp() = 0;
    io.complete();
    if (!m_fin) {
      m_mxClosePeer |= peer;
      fin();
    }
    finishMxTx();
  }

private:
  // Shared native/plugin graceful retirement checkpoints.
  void finishNativeRx() {
    if (m_mxEOF || disconnecting() || m_rxAborting ||
	!finReceived() || !rxComplete() || !m_rx.empty()) return;
    m_mxEOF = true;
    finishMxRx();
  }
  void finishMxRx(bool shutdown = false) {
    app()->txRun([cxn = impl(), gen = m_rxDataGen, shutdown] {
      if (gen != cxn->m_txDataGen || gen != cxn->dataGen() || cxn->disconnecting()) return;
      cxn->m_mxPeerFinished = true;
      if (shutdown) cxn->shutdownMx(true);
      else cxn->finishMxTx();
    });
  }
  void finishMxTx() {
    if (!m_mxPeerFinished || disconnecting() || m_mxFinishing || !m_finAckd ||
	m_txDataGen != dataGen() ||
	m_txPeerFinEnd == U64Null || m_txPeerFinAck != m_txPeerFinEnd ||
	m_txUnackd.count_()) return;
    m_mxFinishing = true;
    // Both byte directions are complete; the last peer-FIN ACK was accepted.
    // Role-specific close uses the existing owner drain and common closed history.
    if (mxCxn) app()->mx()->plugin()->close(mxCxn, m_mxClosePeer);
    else impl()->nativeFinished();
  }

public:
  void nativeFinished() { }

  int recvMx() {
    ZiAssert(rxInvoked(), "Zutcp", (), "mx receive outside Rx thread", return -1);
    if (m_mxRxActive) { m_mxRxPending = true; return 0; }
    m_mxRxActive = true;
    int result = 0;
    while (auto cxn = mxCxn) {
      auto &context = cxn->rxContext();
      if (m_mxRxClosing && context.completed()) {
	// Explicit local disconnect abandons a completed application's reader.
	// Preserve pending reassembly until contiguous DATA/FIN reaches it.
	m_rx.clean();
	if (!retireRx(rxRetirable())) result = -1;
	break;
      }
      if (context.completed() || !context.buf || m_rx.empty()) break;
      unsigned length;
      if (!context.buf->data_()) {
	auto node = m_rx.shift();
	length = node->length;
	auto data = static_cast<DataRx *>(node.ptr());
	if (!data->attach(context.buf, &m_rxRetained)) {
	  result = -1;
	  break;
	}
      } else {
	auto span = m_rx.span();
	length = span.length();
	auto buf = context.buf.ptr();
	if (length > UINT32_MAX - buf->length) { result = -1; break; }
	auto ptr = buf->ensure(buf->length + length);
	if (!ptr) { result = -1; break; }
	memcpy(ptr + buf->length, span.data(), length);
	buf->length += length;
	m_rx.advance(length);
      }
      if (!retireRx(length)) { result = -1; break; }
      result = 1;
      bool stop = context();
      if (mxCxn != cxn) break;
      if (context.disconnected()) { cxn->disconnect(); break; }
      if (stop) break;
    }
    m_mxRxActive = false;
    if (mxCxn && rxComplete() && m_rx.empty() && !m_mxEOF) {
      m_mxEOF = true;
      auto cxn = mxCxn;
      auto &context = cxn->rxContext();
      bool handled = false;
      if (!context.completed() && context.buf && !context.buf->length) {
	// The existing generic receive context can observe EOF without a new
	// plugin API. An application that completes it keeps Tx open to reply.
	context();
	if (mxCxn != cxn) return result;
	if (context.disconnected()) cxn->disconnect();
	else handled = context.completed();
      }
      context.complete();
      if (!handled) cxn->rxUp() = 0;
      finishMxRx(!handled);
    }
    bool pending = m_mxRxPending;
    m_mxRxPending = false;
    if (result >= 0 && mxCxn && !disconnecting() && !m_rxAborting) {
      const auto &context = mxCxn->rxContext();
      if ((pending || !m_rx.empty()) && !context.completed() && context.buf &&
	  !context.disconnected()) {
	// A true callback ends this turn; an armed context still needs queued bytes.
	// run also interrupts the native wait before this owner parks again.
	app()->mx()->rxRun([cxn = ZmRef<Impl>{impl()}, gen = dataGen()] {
	  if (gen == cxn->dataGen() && !cxn->disconnecting() &&
	      !cxn->m_rxAborting && cxn->mxCxn) cxn->recvMx();
	});
      }
    }
    return result;
  }

  void sendMx() {
    ZiAssert(txInvoked(), "Zutcp", (), "mx send outside Tx thread", return);
    if (!mxCxn || !mxCxn->txUp() || disconnecting()) return;
    auto &context = mxCxn->txContext();
    if (context.closed()) { mxCxn->close(); return; }
    if (m_mxTxActive) { m_mxTxPending = true; return; }
    if (m_fin) { context.complete(); return; }
    m_mxTxActive = true;
    while (!context.completed() && context.buf && !disconnecting()) {
      auto buf = context.buf;
      unsigned length = buf->length;
      if (buf->failed() || context.offset > length) {
	context.length = -1;
	context();
	mxCxn->close();
	break;
      }
      unsigned n = length - context.offset;
      if (n) {
	if (txQueueCount() >= txQueueMax()) break;
	if (!enqueue_(buf, context.offset, context.disconnected())) {
	  context.length = -1;
	  context();
	  mxCxn->close();
	  break;
	}
      }
      if (!mxCxn->executedSend(n)) break;
    }
    m_mxTxActive = false;
    if (m_mxTxPending) {
      m_mxTxPending = false;
      app()->txPost([cxn = ZmRef<Impl>{impl()}, gen = dataGen()] {
	if (gen == cxn->dataGen() && cxn->mxCxn && !cxn->disconnecting()) cxn->sendMx();
      });
    }
  }

  void txComplete(bool) { }
  void onTxDrained() { }
  // AppTx, once per fully packetized source buffer, on a later dispatch turn.
  // This returns producer queue credit; it does not indicate peer ACK receipt.
  void txDequeued() { }

private:
  static void setError(uint64_t &appError, DataError::T &error,
      DataError::T next, uint64_t nextAppError) {
    if (error == DataError::Reset ||
	(error == DataError::Stop && next != DataError::Reset))
      return;
    error = next;
    appError = nextAppError;
  }
  void setRxError(DataError::T error, uint64_t appError) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection Rx error update outside Rx thread", return);
    setError(m_rxAppError, m_rxError, error, appError);
  }
  void setTxError(DataError::T error, uint64_t appError) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP connection Tx error update outside Tx thread", return);
    setError(m_txAppError, m_txError, error, appError);
  }
  void applyStopRx(uint64_t appError) { m_rxAppError = appError; }

  bool receiveDataFrame_(
    const ByteData &frame, ZmRef<ZiIOBuf> packet) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection receive outside Rx thread", return false);
    if (frame.length != frame.payload.length() ||
	frame.length > BufSize)
      return false;
    uint64_t end = frame.offset + frame.length;
    if (end < frame.offset) return false;

    if (!m_rxState.validate(frame.offset, frame.length, frame.fin))
      return false;
    if (frame.fin && rxPendingBeyond(end)) return false;

    auto accept = [this, &frame, &packet, end](
      const auto &spans, uint64_t newBytes) {
      if (end > m_rxDataCredit.limit()) return false;
      if (spans && !packet) return false;
      if (spans) app()->retainRx(packet, m_rxRetained);
      if (!m_rxDataCredit.consumeTo(end)) return false;

      bool complete = m_rxState.complete();
      if (spans)
	if (!queueRxSlices(frame, spans, ZuMv(packet))) return false;

      if (!m_rxState.receive(frame.offset, frame.length, frame.fin)) return false;
      uint64_t next = m_rxState.delivered();
      // Rx::rcvd can deliver synchronously; inspect the current queue here.
      if (m_rxQueue.count_()) {
	auto contiguous = m_rxQueue.citer(next);
	while (auto node = contiguous()) {
	  const auto &data = node->data();
	  if (data.offset > next) break;
	  uint64_t end = data.offset + data.length;
	  if (end > next) next = end;
	}
      }
      m_rxState.delivered(next);
      if (newBytes && frame.offset > next) m_rxSACK.accepted(frame.offset);
      if (!complete && m_rxState.complete()) {
	closingCxnRx();
	app()->txRun([cxn = impl(), gen = m_rxDataGen, end = m_rxState.finalSize() + 1] {
	  cxn->peerFinTx(gen, end);
	});
      }
      m_rxAdmitted += newBytes;
      return true;
    };
    if (ZuLikely(frame.length && !frame.fin && !m_rxState.finalSizeKnown() &&
	frame.offset == m_rxDelivered && frame.offset == m_rxState.delivered() &&
	!m_rxQueue.count_())) {
      RxSpan span{frame.offset, end};
      return accept(ZuSpan<const RxSpan>{&span, 1}, frame.length);
    }
    if (!frame.length || (!frame.fin && end <= m_rxDelivered))
      return accept(ZuSpan<const RxSpan>{}, 0);
    auto spans = ZmScratch(
      RxSpan, m_rxQueue.count_() + 1, RxSpans::VHeap);
    auto bytes = newRxSpans(frame, spans);
    if (bytes < 0) return false;
    return accept(spans, uint64_t(bytes));
  }

  template <typename Spans>
  int64_t newRxSpans(const ByteData &frame, Spans &spans) const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection Rx span check outside Rx thread", return -1);
    uint64_t end = frame.offset + frame.length;
    if (end < frame.offset) return -1;
    if (end <= m_rxDelivered) return 0;

    uint64_t first = frame.offset < m_rxDelivered ? m_rxDelivered : frame.offset;
    return rxNovelSpans(m_rxQueue, first, end, spans);
  }

  template <typename Spans>
  bool queueRxSlices(
    const ByteData &frame, const Spans &spans,
    ZmRef<ZiIOBuf> packet) {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection Rx queue outside Rx thread", return false);
    if (!packet) return false;
    for (unsigned i = 0, n = spans.length(); i < n; ++i) {
      uint64_t payloadOffset = spans[i].first - frame.offset;
      uint64_t length64 = spans[i].length();
      if (payloadOffset > frame.payload.length() ||
	  length64 > frame.payload.length() - payloadOffset)
	return false;
      auto data = frame.payload.data() + payloadOffset;
      // Each disjoint slice needs its own pooled receive queue node.
      ZmRef<RxMsg> node = new RxMsg{ // @z{suppress: allocation_in_loop}
	packet, data, unsigned(length64), inlineAllocator(),
	this, spans[i].first};
      Rx::rcvd(ZuMv(node));
    }
    return true;
  }

  bool rxPendingBeyond(uint64_t finalSize) const {
    ZiAssert(rxInvoked(), "Zutcp", (),
      "TCP connection Rx pending check outside Rx thread", return false);
    auto iter = m_rxQueue.citer();
    while (auto node = iter()) {
      const DataRx &data = node->data();
      if (data.offset > finalSize || data.length > finalSize - data.offset)
	return true;
    }
    return false;
  }

public:
  bool enqueue(ZmRef<ZiIOBuf> buf) {
    return enqueue(ZuMv(buf), dataGen());
  }

protected:
  bool enqueue(ZmRef<ZiIOBuf> buf, uint64_t gen, bool finish = false) {
    if (buf ? buf->failed() || !buf->length : !finish) return false;
    if (gen != dataGen() || !admitTx(finish, bool(buf))) return false;
    // Pending admissions keep their reserved credit through reset and retire
    // it once on Tx, even when their generation no longer matches.
    txInvoke([cxn = ZmRef<Impl>{impl()}, buf = ZuMv(buf), gen, finish]() mutable {
      cxn->sendAdmitted(ZuMv(buf), gen, 0, finish);
    });
    return true;
  }
public:
  bool enqueue_(ZmRef<ZiIOBuf> buf, unsigned offset = 0, bool finish = false) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP connection send outside Tx thread", return false);
    if ((!buf && !finish) || !admitTx(finish, bool(buf))) return false;
    return sendAdmitted(ZuMv(buf), dataGen(), offset, finish);
  }

private:
  bool admitTx(bool finish, bool data) {
    uint64_t state = m_txQueueCount.load_();
    for (;;) {
      if (state & TxQueueState::Closed) return false;
      if (data && state >= m_txQueueMax) {
	return sendError("TCP connection transmit queue limit exceeded");
      }
      uint64_t next = (state + unsigned(data)) | (finish ? TxQueueState::Closed : 0);
      uint64_t previous = m_txQueueCount.cmpXch(next, state);
      if (previous == state) return true;
      state = previous;
    }
  }
  void retireTxAdmission() {
    ZiAssert(txInvoked(), "Zutcp", (), "Tx admission retirement outside Tx", return);
    ZmAssert_(txQueueCount());
    uint64_t remaining = --m_txQueueCount;
    // A late handoff can be the last work blocking the current generation's FIN.
    if (!(remaining & TxQueueState::CountMask) && m_fin && !disconnecting()) {
      dataWritable();
      impl()->queueTxFlush();
    }
  }
  bool sendAdmitted(ZmRef<ZiIOBuf> buf, uint64_t gen, unsigned offset, bool finish) {
    ZiAssert(txInvoked(), "Zutcp", (),
      "TCP connection send_ outside Tx thread",
      if (buf) --m_txQueueCount; return false);
    if (disconnecting() || gen != m_txDataGen || gen != dataGen()) {
      if (buf) retireTxAdmission();
      return false;
    }
    if (!buf) { fin(); return true; }
    if (ZuUnlikely(buf->failed() || m_resetSent || offset >= buf->length)) {
      retireTxAdmission();
      return sendError("TCP connection is closed for transmission");
    }
    ZiAssert(buf->skip + buf->length <= buf->size, "Zutcp", (),
      "connection Tx buffer range violation",
      retireTxAdmission(); return false);
    uint32_t length = buf->length - offset;
    auto allocator = buf->allocator();
    auto native = buf->registered() && allocator->mx == app()->mx() &&
      allocator->type == Zi::IOBufType::TxTCP ? allocator : nullptr;
    auto pool = app()->txPool(native);
    if (!pool) {
      retireTxAdmission();
      return sendError("native transport requires registered Tx backing from this mx");
    }
    unsigned mps = dataMPS();
    if ((!mps || mps == unsigned(-1) || length > mps)) {
      retireTxAdmission();
      failTCPBudget();
      return false;
    }
    ZmRef<TxRanges::Node> node = new TxRanges::Node{ZuMv(buf), m_txBytes, offset};
    node->native = native;
    node->pool = pool;
    m_txRanges.add(ZuMv(node));
    m_txBytes += length;
    m_txBufferedBytes += length;
    if (finish)
      fin();
    else
      notifyTx();
    return true;
  }

  bool sendError(ZuCSpan message) {
    auto gen = dataGen(); // The error callback may replace this incarnation.
    auto e = ZeEXCEPT(Error, "Zutcp", message);
    if (m_txErrorFn && !m_txErrorFn(e) && impl()) {
      rxRun([link = ZmRef<Impl>{impl()}, gen] {
	  if (gen != link->dataGen() || link->disconnecting()) return;
	  link->abortLocalRx(0, [link = link.ptr()] { link->tcpResetAbort(false); });
	});
    }
    return false;
  }

public:

  template <typename L>
  void txInvoke(L &&l) {
    ZiAssert(impl() && this->app() && this->app()->mx(),
      "Zutcp", (), "TCP connection Tx invoke before app initialization",
      return);
    this->app()->txInvoke(ZuFwd<L>(l));
  }
  template <typename L>
  void rxRun(L &&l) {
    ZiAssert(impl() && this->app() && this->app()->mx(),
      "Zutcp", (), "TCP connection Rx run before app initialization",
      return);
    this->app()->rxRun(ZuFwd<L>(l));
  }

  void notifyTx() { dataWritable(); impl()->flushTx(); }

  bool acceptsLiveTCP(const Datagram &d) const {
    if (!m_rxOrigins.peerKnown) return (d.tcp.flags & 0x02) || !m_rxOrigins.server;
    if (d.tcp.flags & 0x02) return d.tcp.seq == m_rxOrigins.peer;
    if (!(d.tcp.flags & 0x04) && (m_rxTCPState.flags & TCPOptions::TS) &&
	m_rxTSKnown && (!(d.tcp.options.flags & TCPOptions::TS) ||
	  int32_t(d.tcp.options.tsval - m_rxTSRecent) < 0) &&
	tcpRecentValid(transportNow())) return false;
    return tcpSequenceAllowed(uint32_t(d.tcp.seq - m_rxOrigins.peer - 1),
      (d.buf ? d.buf->length : 0) + unsigned(bool(d.tcp.flags & 0x01)));
  }
  bool receiveSegment(Datagram d) {
    if (disconnecting() || m_rxAborting) return true;
    ZuBSpan payload = d.buf ? d.buf->cspan() : ZuBSpan{};
    ++m_rxDiag.datagramsRx;
    m_rxDiag.bytesRx += payload.length();
    recordPathRx(d.addr, payload.length());
    uint64_t gen = m_rxDataGen;
    unsigned flags = d.tcp.flags;
    bool syn = flags & 0x02;
    if (flags & 0x04) {
      if (m_rxOrigins.peerKnown) {
	uint32_t seq = d.tcp.seq - m_rxOrigins.peer - 1;
	if (tcpSequenceAllowed(seq, 0)) receiveTCPReset();
      } else if (!m_rxOrigins.server && m_rxOrigins.localKnown && (flags & 0x10)) {
	if (qualifyHandshake(d.tcp.ack, true)) receiveTCPReset();
      }
      return true;
    }
    if (!handshakeStartedRx() && m_rxOrigins.server) {
      if (!syn || (flags & 0x10)) return true;
      TCPOrigins origins = m_rxOrigins;
      origins.server = true;
      origins.peer = d.tcp.seq;
      origins.peerKnown = true;
      if (!origins.localKnown) {
	if (m_reuseEvidenceRx) origins.local = m_reuseISNRx;
	else {
	  auto stack = app();
	  if (!stack || !stack->chooseISN(d.local, d.addr, origins.local)) return false;
	}
	origins.localKnown = true;
      }
      if (!setTCPOriginsRx(origins)) return false;
      configLocalParams(app());
      if (!startHandshake()) return false;
      m_reuseEvidenceRx = 0;
    }
    TCPHeader tcp = d.tcp;
    tcp.seq = syn ? 0 : uint32_t(tcp.seq - m_rxOrigins.peer - 1);
    ZuTime now;
    if (ZuUnlikely(syn)) {
      if (m_rxOrigins.peerKnown && d.tcp.seq != m_rxOrigins.peer) return true;
      if (m_rxOrigins.server && (flags & 0x10)) return true;
      if (!m_rxOrigins.server && !(flags & 0x10)) return true;
    } else {
      if (!m_rxOrigins.peerKnown || !(flags & 0x10)) return true;
      if ((m_rxTCPState.flags & TCPOptions::TS) && (tcp.options.flags & TCPOptions::TS))
	now = transportNow();
      if (!timestampAllowed(tcp, now)) return true;
      if (!tcpSequenceAllowed(tcp.seq, payload.length() + unsigned(bool(flags & 0x01)))) {
	noteDuplicateTCP(duplicateTCP(tcp, payload.length()));
	publishTCPEcho();
	requestTCPAck();
	return true;
      }
    }
    if (!m_rxSynAckd && (flags & 0x10)) {
      if (!qualifyHandshake(d.tcp.ack, false)) return true;
    } else if ((flags & 0x10) &&
	(gen != dataGen() || uint64_t(m_txRead.gen) != gen)) {
      return true;
    }
    if (syn && !m_rxOrigins.peerKnown) {
      auto origins = m_rxOrigins;
      origins.peer = d.tcp.seq;
      origins.peerKnown = true;
      if (!setTCPOriginsRx(origins)) return false;
    }
    if (ZuUnlikely(syn)) {
      if (!m_rxOptionsSet) installTCPOptionsRx(d.tcp);
      if ((m_rxTCPState.flags & TCPOptions::TS) && (tcp.options.flags & TCPOptions::TS))
	now = transportNow();
      if (!timestampAllowed(tcp, now)) return true;
    }
    if (flags & 0x10) tcp.ack -= uint32_t(m_rxOrigins.local + 1);
    for (unsigned i = 0; i < tcp.options.sackCount; ++i) {
      tcp.options.sack[i].left -= uint32_t(m_rxOrigins.local + 1);
      tcp.options.sack[i].right -= uint32_t(m_rxOrigins.local + 1);
    }
    // No Rx mutation occurs between validation and here for ordinary input.
    timestampReceived(tcp, now);
    if (syn && !receiveFastOpen(d)) return false;
    auto ackBefore = rxByteNext();
    bool holdCandidate = !syn && !(flags & 0x01) && payload.length() &&
	tcp.seq == uint32_t(ackBefore) &&
	payload.length() <= tcpReceiveWindow() && d.ecn != EcnMark::CE &&
	!(flags & 0x80);
    publishTCPEcho();
    receiveTCP(tcp, bool(payload.length()));
    bool early = syn && m_rxOrigins.server && m_rxTFOAllow;
    bool data = payload.length() || (flags & 0x01);
    bool holdAck = false;
    if (data && (!syn || early)) {
      ByteData frame{.offset = tcp.seq, .length = payload.length(),
	.payload = payload, .fin = bool(flags & 0x01)};
      RxSpan duplicate = duplicateTCP(tcp, frame.length);
      noteDuplicateTCP(duplicate);
      if (clipTCPData(frame, tcp.seq)) {
	// Transfer the last ingress reference before synchronous application
	// delivery so a unique registered packet can attach without copying.
	m_rxAckHoldEligible = holdCandidate;
	int result = processFrame(frame, ZuMv(d.buf));
	m_rxAckHoldEligible = false;
	if (gen != m_rxDataGen || disconnecting() || m_rxAborting) return true;
	m_rxTFOAllow = false;
	if (result < 0) {
	  noteInvalidData(TransportError::FinalSize, false, true);
	  return false;
	}
	holdAck = holdCandidate && duplicate.last <= duplicate.first &&
	  rxByteNext() > ackBefore;
      }
    }
    m_rxTFOAllow = false;
    bool echoChanged = !syn && receiveECN(tcp, d.ecn, payload.length());
    ++m_rxDiag.packetsRx;
    m_rxDiag.dataBytesRx += payload.length();
    if (data || echoChanged) publishTCPEcho();
    bool activity = app()->maxIdleTimeout() || *app()->heartBeat();
    if (syn && m_rxOrigins.server) {
      app()->txRun([link = impl(), gen = m_rxDataGen, activity] {
	if (activity && gen == link->dataGen() && !link->disconnecting()) link->notePeerPktTx();
	if (gen == link->m_txDataGen && !link->disconnecting()) link->sendSyn();
      });
    } else if (syn || data) {
      // A first contiguous FIN still requires an immediate ACK, but existing
      // Tx work may already have sent its newly published final frontier.
      // Duplicate/gap and exceptional option requests must force a fresh reply.
      bool covered = (flags & 0x01) && tcp.seq == uint32_t(ackBefore) &&
	rxByteNext() > ackBefore && m_rxState.complete() &&
	d.ecn != EcnMark::CE && !(flags & 0x80) && !m_rxRead.sack.load_();
      requestTCPAck(holdAck, covered, activity);
    } else if (activity && !joinAckBatch(0, true)) {
      app()->txRun([link = impl(), gen] {
	if (gen == link->dataGen() && !link->disconnecting()) link->notePeerPktTx();
      });
    }
    return true;
  }
protected:
  bool qualifyHandshake(uint32_t wireAck, bool reset) {
    uint64_t gen = m_rxDataGen;
    if (gen != dataGen() || uint64_t(m_txRead.gen) != gen) return false;
    uint32_t ack = wireAck - m_rxOrigins.local - 1;
    if (reset) {
      // A pre-establishment reset must match an actually submitted SYN.
      uint64_t end = m_txRead.synEnd;
      return !ZuNull(end) && ack == end &&
	uint64_t(m_txRead.gen) == gen && gen == dataGen();
    }
    if (uint64_t(m_txRead.gen) != gen || gen != dataGen()) return false;
    m_rxSynAckd = true;
    // This scalar event precedes peer ACK and application Tx work. The sending
    // owner finishes its committed SYN recovery before processing the event.
    app()->txRun([link = impl(), gen, ack] {
      if (gen != link->m_txDataGen || gen != link->dataGen() ||
	  link->disconnecting()) return;
      auto now = link->transportNow();
      if (!link->m_txSynAckd && !link->m_synRetries &&
	  *link->m_synSent && link->m_synSent < now) {
	link->m_rtt.sample(now - link->m_synSent);
	link->m_tlp.sampledRTT();
      }
      link->m_txSynAckd = true;
      link->m_synDeadline = ZuTime{};
      link->cancelPTO_();
      link->m_txTFOAccepted = ack == link->m_txTFOEnd;
      if (ack < link->m_txTFOEnd) link->rejectTFOTx();
    });
    return true;
  }
  bool receiveFastOpen(const Datagram &d) {
    unsigned payload = d.buf ? d.buf->length : 0;
    m_rxTFOAllow = false;
    uint64_t gen = m_rxDataGen;
    auto stack = app();
    if (!stack) return false;
    TFOCookie cookie;
    if (d.tcp.options.flags & TCPOptions::TFO)
      cookie.assign({d.tcp.options.tfoCookie, d.tcp.options.tfoLength});
    if (!m_rxOrigins.server) {
      uint32_t ack = d.tcp.ack - m_rxOrigins.local - 1;
      if (cookie.length || (m_rxTFOEnd && ack < m_rxTFOEnd))
	stack->saveTFOCookie(d.local.ip(), d.addr, cookie);
      if (m_rxTFOEnd && !m_rxTFONotified) {
	m_rxTFONotified = true;
	if (ack == m_rxTFOEnd) impl()->earlyDataAccepted();
	else impl()->earlyDataRejected();
      }
      return gen == m_rxDataGen && !disconnecting() && !m_rxAborting;
    }
    uint32_t cap = payload || (d.tcp.options.flags & TCPOptions::TFO) ?
      impl()->maxEarlyData() : 0;
    if (gen != m_rxDataGen || disconnecting() || m_rxAborting) return false;
    bool allowed = payload && cookie.length && !(d.tcp.flags & 0x01) &&
      stack->validTFO(d.local, d.addr.ip(), cookie) && payload <= cap &&
      payload <= m_rxDataCredit.limit() && impl()->allowEarlyStream(0, false);
    if (gen != m_rxDataGen || disconnecting() || m_rxAborting) return false;
    m_rxTFOAllow = allowed;
    if ((d.tcp.options.flags & TCPOptions::TFO) && cap) {
      TFOCookie issued;
      if (!stack->issueTFO(d.local, d.addr.ip(), issued)) return false;
      app()->txRun([link = impl(), issued, gen] {
	if (gen != link->m_txDataGen || link->disconnecting()) return;
	link->m_txLocalTCPOptions.flags |= TCPOptions::TFO;
	link->m_txLocalTCPOptions.tfoLength = issued.length;
	memcpy(link->m_txLocalTCPOptions.tfoCookie, issued.bytes, issued.length);
      });
    }
    return true;
  }
  bool joinAckBatch(unsigned threshold, bool activity) {
    if (!m_rxBatchOpen) return false;
    unsigned state = m_ackBatch.state;
    if (!state || state == TCPAckBatch::Reading) return false;
    unsigned requested = state;
    if (threshold)
      requested = (state & (TCPAckBatch::PeerActivity | TCPAckBatch::CountMask)) |
	(threshold << TCPAckBatch::CountBits);
    if (activity) requested |= TCPAckBatch::PeerActivity;
    return m_ackBatch.state.cmpXch(requested, state) == state;
  }
  void requestTCPAck(bool hold = false, bool covered = false, bool activity = false) {
    // Join an outstanding peer-ACK callback only after the receive frontier
    // is published. An urgent reply always retains its own wire opportunity.
    auto ackThreshold = hold ? 2 * localMSSOfferRx() : 0;
    if (ackThreshold && joinAckBatch(ackThreshold, activity)) return;
    m_rxBatchOpen = false;
    auto tag = (m_rxDataGen<<1) | 1;
    ZmAtomic_release();
    if (m_ackRequest.xch(tag) == tag && hold && !activity) return;
    app()->txRun([link = impl(), gen = m_rxDataGen, hold, covered, activity, ackThreshold] {
      if (activity && gen == link->dataGen() && !link->disconnecting()) link->notePeerPktTx();
      if (gen != link->dataGen() || gen != link->m_txDataGen || link->disconnecting()) return;
      // An old incarnation must never clear a new incarnation's notification.
      link->m_ackRequest.cmpXch(gen<<1, (gen<<1) | 1);
      link->serviceTCPAck(hold, covered, ackThreshold);
    });
  }
  void serviceTCPAck(bool hold, bool covered, unsigned ackThreshold) {
    refreshTCPRx();
    auto ackTarget = rxTCPNextTx();
    if ((hold || (covered && ackTarget <= m_txPeerFinAck)) &&
	ackTarget && ackTarget <= m_txLastAckSentNext &&
	!m_ackPending && !tcpWindowDirty()) return;
    auto timeout = app()->ackHoldTimeout();
    bool dueBytes = hold && ackThreshold && ackTarget >= m_txLastAckSentNext &&
      ackTarget - m_txLastAckSentNext >= ackThreshold;
    bool delayed = hold && !dueBytes && timeout > ZuTime{0} && establishedTx() &&
      (!m_ackPending || m_ackHoldPending);
    m_ackPending = true;
    m_ackHoldPending = delayed;
    if (delayed) scheduleAckDelayTimer(transportNow() + timeout);
    impl()->flushTx();
  }
  bool earlyRange(TxRange &range) const {
    if (m_tcpSynSent || m_txTFOFallback || m_txOrigins.server ||
	!(m_txLocalTCPOptions.flags & TCPOptions::TFO) ||
	!m_txLocalTCPOptions.tfoLength || !txRange(0, range) || !range.length ||
	range.dataOffset || !range.storage->native) return false;
    TCPHeader header;
    if (!initialTCPHeader(header, true)) return false;
    int options = header.options.encodedLength(true);
    unsigned head = tcpHead(m_path.local().type(), header);
    return options >= 0 && head && range.storage->payloadOffset >= head &&
      range.length <= tcpPayloadLimit(unsigned(options), true);
  }
  void acceptTxData(const SentFrameRef &ref) {
    if (ref.kind != SentFrameKind::Data || (!ref.length && !ref.fin)) return;
    uint64_t end = ref.offset + ref.length + unsigned(ref.fin);
    bool retransmission = ref.offset < m_txNext;
    if (retransmission && end > m_txRttFence) m_txRttFence = end;
    if (end > m_txNext) m_txNext = end;
    if (ref.length && !retransmission) m_tlp.original(ref.offset);
    if (m_tlpSending) m_tlp.accepted(m_txNext, retransmission, transportNow());
    if (m_txAckd < m_txNext) {
      m_dataRto.sent(transportNow(), m_rtt, app()->rtoParams(), retransmission);
      scheduleDataRto();
      if (!retransmission && !m_tlpSending) { armTLP(); schedulePTO_(); }
    }
    updateUserTimeout_();
  }
  static void detachTxOriginal(TxBacking &source) {
    auto pending = source.pending.ptr();
    pending->data__ = 0;
    pending->size = pending->skip = pending->length = 0;
    source.pending = nullptr;
  }

  void backoffTx(TxBacking &source) {
    source.inBackoff = true;
    scheduleCxnTimer("idle Tx retry", CxnTimer::TxRetry, transportNow() + app()->txBackoff(),
      ZmScheduler::Update, &m_txRetryTimer);
  }

  void waitForTx(bool syn = false) {
    m_txWaitGen = m_txRuntimeGen;
    app()->waitTx(this);
    if (syn) {
      m_synDeadline = transportNow() + app()->rtoParams().initial;
      schedulePTO_();
    }
  }
  template <typename Alloc, typename Send>
  bool sendTCP(const SentFrameRef &ref, bool syn, uint8_t control,
      Alloc alloc, Send send, bool persist = false) {
    // A synchronous transport callback cannot admit another DATA transmission
    // before the current original has committed its recovery accounting.
    if (ZuUnlikely(m_txPublishing && ref.kind == SentFrameKind::Data)) return false;
    if ((control & 0x04) && (m_mxFinishing || m_tcpResetPeer || m_tcpResetSent ||
	m_tcpCloseState == TcpCloseState::TimeWait ||
	m_tcpCloseState == TcpCloseState::Closed)) return false;
    if (!m_txOrigins.localKnown || ((control & 0x10) && !m_txOrigins.peerKnown)) return false;
    bool data = ref.kind == SentFrameKind::Data;
    bool positive = data && ref.length;
    bool tlp = m_tlpSending && positive;
    bool rto = m_rtoSending && data;
    bool fast = m_fastSending && data;
    uint64_t end = ref.offset + ref.length + unsigned(ref.fin);
    if (fast && (!fastRecoveryReady() || m_fastReserved || end <= ref.offset ||
	end > m_txNext || ref.offset >= m_txSACKEnd || !frameStillUnackd(ref))) return false;
    if (disconnecting() || (tlp && (!m_tlpAllowance || m_tlpReserved)) ||
	(rto && (!m_rtoAllowance || m_rtoReserved || ref.offset > m_txAckd ||
	  ref.offset + ref.length + unsigned(ref.fin) <= m_txAckd))) return false;
    if (!syn && positive && (!establishedTx() || !pacingReady() || m_peerWindowZero))
      return false;
    if (!syn && data && !(control & 0x04) &&
	(ref.offset >= m_txDataCredit.limit() || (!tlp && !rto && !fast &&
	  ref.length + unsigned(ref.fin) > congestionAllowance()))) return false;
    if (!refreshTCPRx(syn)) return false;
    TCPHeader header;
    if (syn) {
      if (!initialTCPHeader(header, true, true)) return false;
    } else {
      if (!data && !control && !persist && !m_txOrigins.server && !m_txTFOFinalAckSent) {
        if (!initialTCPHeader(header, false, true)) return false;
      } else header = tcpHeader(data ? &ref : nullptr, true);
      if (control) header.flags = control;
      if (persist) header.seq = uint32_t(m_txOrigins.local + m_txNext);
    }
    const uint64_t sentRxNext = m_txRxNext, sentRxSerial = m_txRxSerial,
      sentRxLimit = m_txRxLimit;
    // Old sequence space can be rejected before the peer processes its ACK.
    // Keep that piggyback header, but retain the current-sequence ACK obligation.
    const bool ackCurrent = (header.flags & 0x10) && !persist &&
      (!data || ref.offset >= m_txNext);
    const uint64_t sentAck = ackCurrent &&
      m_txOrigins.peerKnown ?
      tcpPosition(uint32_t(header.ack - m_txOrigins.peer - 1), sentRxNext) : U64Null;
    int options = header.options.encodedLength(syn);
    if (options < 0 || ref.length > tcpPayloadLimit(unsigned(options), syn)) return false;
    ZmRef<PacketBuf> buf;
    TxBacking *source = positive ? ref.range.storage.ptr() : nullptr;
    unsigned head = tcpHead(m_path.local().type(), header), shift = 0;
    if (!head) return false;
    if (positive) {
      if (!source || !source->native || !source->data ||
	  (!source->pending && !*source->backing) ||
	  ref.range.offset != source->payloadOffset ||
	  ref.range.length != source->payloadLength || source->payloadOffset < head) return false;
      buf = static_cast<PacketBuf *>(source);
      buf->allocator_ = source->native;
      buf->data__ = reinterpret_cast<uintptr_t>(source->data) |
	ZiIOBuf::Builtin | ZiIOBuf::Registered;
      buf->size = source->size;
      buf->skip = source->payloadOffset;
      buf->length = source->payloadLength;
      shift = source->payloadOffset - head;
    } else {
      buf = alloc();
      // Internal control backing can still be held by a counted device lease.
      // Application source exhaustion is handled at admission, before this path.
      if (!buf) { waitForTx(syn); return false; }
      if (head > buf->size) return false;
      buf->skip = head;
    }
    TxPacketView view{source ? buf.ptr() : nullptr, shift, head};
    header.srcPort = m_path.local().port();
    header.dstPort = m_path.remote().port();
    buf->tcp = header;
    buf->length = unsigned(ref.length);
    uint64_t id = m_txID++;
    unsigned charged = unsigned(ref.length) + unsigned(ref.fin);
    auto ecn = !syn && positive && m_txECN && ref.offset >= m_txNext ?
      EcnMark::ECT0 : EcnMark::NotECT;
    bool original = data && (positive || ref.fin) && !syn &&
      !control && !persist && !tlp && !rto && !fast && ref.offset == m_txNext;
    if (ZuLikely(original)) {
      if (ZuUnlikely(*m_txRetryOut)) return false;
      // The held source and its lease retain recovery bytes across submission.
      // Packet IDs are reserved before publishing; no nested DATA can use one.
      if (ZuUnlikely(m_txPkts.txQueue()->has(id))) return false;
      m_txPublishing = true;
    } else if (data && !recordTxPkt(id, charged, ref, header, ecn)) return false;
    bindPacketLease(buf.ptr(), source ? &source->backing : nullptr);
    uint64_t runtime = m_txRuntimeGen;
    uint64_t fastEpoch = fast ? m_congestion.epoch() : 0;
    if (fast) m_fastReserved = true;
    if (tlp) m_tlpReserved = true;
    if (rto) m_rtoReserved = true;
    uint64_t gen = m_txDataGen;
    buf->retry = {.spin = original && source && !source->inBackoff};
    bool sent = send(buf, ecn);
    if (sent && runtime == m_txRuntimeGen && gen == m_txDataGen &&
	gen == dataGen() && !disconnecting()) {
      if (!ZuNull(sentAck) && sentAck > m_txRead.sentAck.load_()) m_txRead.sentAck = sentAck;
      if (syn) {
	uint64_t end = m_txRead.synEnd.load_();
	if (ZuNull(end) || ref.length > end) m_txRead.synEnd = ref.length;
      }
    }
    if (runtime == m_txRuntimeGen) {
      if (fast) {
        m_fastReserved = false;
        if (sent) {
          m_fastAcceptedEpoch = fastEpoch;
          if (m_fastPendingEpoch == fastEpoch) m_fastPendingEpoch = U64Null;
        }
      }
      if (tlp) { m_tlpReserved = false; if (sent) --m_tlpAllowance; }
      if (rto) { m_rtoReserved = false; if (sent) --m_rtoAllowance; }
    }
    bindPacketLease(buf.ptr(), nullptr);
    if (source && source->pending && !buf->data_()) detachTxOriginal(*source);
    if (runtime != m_txRuntimeGen) return sent;
    if (ZuUnlikely(!sent)) {
      if (buf->retry.refused && original && source &&
	  gen == m_txDataGen && gen == dataGen() && !disconnecting())
	backoffTx(*source);
      waitForTx(syn);
      if (original) m_txPublishing = false;
      else if (data) {
	m_txPkts.discard(id);
	if (ZuUnlikely(app()->congestionControl())) m_congestion.release(charged);
      }
      return false;
    }
    if (ZuLikely(original)) {
      // The transport accepted this original. Complete recovery bookkeeping on
      // this owner before any queued ACK work or application callback.
      bool recorded = recordTxPkt(id, charged, ref, header, ecn);
      ZmAssert_(recorded);
      m_txPublishing = false;
    }
    sentTCPTx(header, sentAck, sentRxSerial);
    m_path.sent(unsigned(ref.length) + unsigned(options));
    if (data && establishedTx()) noteAckElicitTx();
    if (persist) noteHBTx();
    ++m_txDiag.packetsTx;
    m_txDiag.bytesTx += ref.length;
    if (syn) {
      m_synSent = m_tcpSynSent ? ZuTime{} : transportNow();
      m_tcpSynSent = true;
      auto delay = app()->rtoParams().initial;
      const auto limit = app()->rtoParams().max;
      for (unsigned i = 0; i < m_synRetries && delay < limit; ++i)
	delay += delay;
      if (delay > limit) delay = limit;
      m_synDeadline = transportNow() + delay;
      schedulePTO_();
    } else if (ackCurrent) m_txTFOFinalAckSent = true;
    if (data && !commitTCPData(id, ref, source, header, head, ecn, syn)) return false;
    if (header.flags & 0x04) m_tcpResetSent = true;
    if (ackCurrent) commitTCPAck(sentRxNext, sentRxLimit);
    updateCongestionDiag();
    if (ZuUnlikely(m_mxPeerFinished)) finishMxTx();
    return true;
  }
  bool commitTCPData(uint64_t id, const SentFrameRef &ref, TxBacking *source,
    const TCPHeader &header, unsigned head, EcnMark::T ecn, bool syn) {
    if (source && ref.fin) source->fin = true;
    m_txPkts.acceptedData(id, transportNow());
    if (syn) m_txTFOEnd = ref.length;
    acceptTxData(ref);
    if (ZuUnlikely(app()->congestionControl()) && ref.length && !syn) {
      auto srtt = m_rtt.smoothed();
      m_pacer.sent(nowUS(), head + unsigned(ref.length), m_congestion.cwnd(),
	*srtt ? uint64_t(srtt.microsecs()) : 0);
      if (ecn == EcnMark::ECT0) m_txECTSent = transportNow();
      if (header.flags & 0x80) m_txCWR = false;
    }
    if (ref.offset + ref.length > m_txDataCredit.used()) {
      if (syn) m_txDataCredit.advertise(ref.length);
      consumeTxCredit(ref.length, true);
    }
    if (source && source->preparedLength < source->payloadLength) {
      TxRange consumed;
      if (!commitTxRange(consumed, ref.range, ref.length)) { failTCPBudget(); return false; }
    }
    if (ref.fin && !m_finDequeued) m_finDequeued = true;
    m_txDiag.dataBytesTx += ref.length;
    return true;
  }

  void commitTCPAck(uint64_t next, uint64_t limit) {
    if (next > m_txLastAckSentNext) m_txLastAckSentNext = next;
    if (limit > m_txLastAckSentLimit) m_txLastAckSentLimit = limit;
    m_ackPending = m_windowDirty = m_ackHoldPending = false;
  }

public:
  void resumeTx(int result) override {
    if (result != Zi::OK) return; // provider teardown owns terminal TCP shutdown
    ZiAssert(txInvoked(), "Zutcp", (), "TCP retry outside Tx thread", return);
    if (m_txWaitGen != m_txRuntimeGen || m_txDataGen != dataGen() ||
	disconnecting() || linkClosedTx()) return;
    if ((congestionAllowance() || fastRecoveryReady()) && !m_peerWindowZero &&
	m_txPkts.retransmitPending())
      impl()->retransmit(true, 2);
    impl()->flushTx();
    finishMxTx();
  }
protected:
  TxBatchResult sendTCPBatch(const IPPath &path) {
    if (m_txPublishing || m_fin || m_mxPeerFinished || m_txCWR ||
	m_peerWindowZero || !m_txOrigins.localKnown || !m_txOrigins.peerKnown ||
	m_tlpSending || m_rtoSending || m_fastSending || *m_txRetryOut || !establishedTx() ||
	disconnecting() || !app()->ready() ||
	(!m_txOrigins.server && !m_txTFOFinalAckSent)) return {};
    // When pacing charges a positive interval, the next packet must wait
    // for the scalar send's newly established deadline.
    if (app()->congestionControl()) {
      auto srtt = m_rtt.smoothed();
      if ((*srtt && srtt.microsecs() > 0) || !pacingReady()) return {};
    }
    unsigned slots = app()->txDataSlots();
    if (slots < 2 || !refreshTCPRx()) return {};
    uint64_t gen = m_txDataGen;
    auto header = tcpHeader(nullptr, true);
    header.flags |= 0x08; // PSH, as for an original sent by sendTCP
    header.srcPort = m_path.local().port();
    header.dstPort = m_path.remote().port();
    if (header.options.dsack(header.ack)) return {};
    auto head = tcpHead(path.local.type(), header);
    if (!head) return {};
    unsigned options = head - tcpHead(path.local.type());
    unsigned payloadLimit = tcpPayloadLimit(options, false);
    auto ecn = m_txECN ? EcnMark::ECT0 : EcnMark::NotECT;
    unsigned limit = slots < TxFlushBatch ? slots : TxFlushBatch;
    auto allowance = congestionAllowance();
    uint64_t next = m_txNext, right = m_txDataCredit.limit();
    uint64_t firstID = m_txID;
    uint64_t rxNext = m_txRxNext, rxLimit = m_txRxLimit, rxSerial = m_txRxSerial;
    uint64_t sentAck = tcpPosition(uint32_t(header.ack - m_txOrigins.peer - 1), rxNext);

    ZmAssert_(unsigned(TxFlushBatch) <= unsigned(Zpkt::MaxTxBatch));
    Zpkt::TxPacket packets[TxFlushBatch];
    SentFrameRef originals[TxFlushBatch];
    unsigned count = 0;
    m_txPublishing = true;
    {
      auto iter = m_txRanges.citer();
      while (count < limit && next < right) {
	auto node = iter();
	if (!node) break;
	const auto &stored = node->data();
	auto bytes = stored.bytes;
	auto source = static_cast<TxBacking *>(node);
	if (!bytes || stored.dataOffset != next || bytes > allowance ||
	    bytes > payloadLimit || !source->native || !source->data || !source->pending ||
	    *source->backing || source->preparedLength || source->inBackoff ||
	    stored.offset != source->payloadOffset || bytes != source->payloadLength ||
	    source->payloadOffset < head || m_txPkts.txQueue()->has(firstID + count)) break;
	// Stop before two candidates can overwrite the same backing's header.
	bool duplicate = false;
	for (unsigned j = 0; j < count; ++j)
	  if (originals[j].range.storage->data == source->data) { duplicate = true; break; }
	if (duplicate) break;
	originals[count++] = SentFrameRef::data(TxRange{node, stored.offset, bytes, next}, false);
	next += bytes;
	allowance -= bytes;
      }
    }
    if (count < 2) {
      m_txPublishing = false;
      return {};
    }
    unsigned prepared = 0;
    for (; prepared < count; ++prepared) {
      const auto &ref = originals[prepared];
      auto source = ref.range.storage.ptr();
      unsigned shift = source->payloadOffset - head;
      auto wire = source->data + shift;
      header.seq = uint32_t(m_txOrigins.local + 1 + ref.offset);
      unsigned length = writeTCP(
        wire, source->size - shift, path, header, ref.length, ecnBits(ecn));
      if (!length) break;
      packets[prepared] = {wire, length};
    }
    // A single eligible original uses the direct scalar path.
    if (prepared < 2 || gen != dataGen() || disconnecting()) {
      m_txPublishing = false;
      return {};
    }
    count = prepared;
    TCPLayout layout{14, uint16_t(ipHead(path.local.type()))};
    TxRetry retry{.spin = true};
    unsigned accepted = app()->submitPackets({packets, count}, layout, retry);
    TxBatchResult result{.offered = count, .accepted = accepted, .blocked = accepted < count};
    if (!accepted) {
      if (retry.refused && gen == dataGen() && !disconnecting())
	backoffTx(*originals[0].range.storage);
      waitForTx();
      m_txPublishing = false;
      return result;
    }
    if (!ZuNull(sentAck) && gen == dataGen() && !disconnecting() &&
	sentAck > m_txRead.sentAck.load_()) m_txRead.sentAck = sentAck;

    m_txID += accepted;
    for (unsigned i = 0; i < accepted; ++i) {
      const auto &ref = originals[i];
      auto source = ref.range.storage.ptr();
      source->backing.adopt(source->native, source->data, source->size);
      detachTxOriginal(*source);
      uint64_t id = firstID + i;
      bool recorded = recordTxPkt(id, unsigned(ref.length), ref, header, ecn);
      ZmAssert_(recorded);
      sentTCPTx(header, sentAck, rxSerial);
      m_path.sent(unsigned(ref.length) + options);
      noteAckElicitTx();
      ++m_txDiag.packetsTx;
      m_txDiag.bytesTx += ref.length;
      if (!commitTCPData(id, ref, source, header, head, ecn, false)) result.blocked = true;
      result.bytes += unsigned(ref.length);
    }
    m_txTFOFinalAckSent = true;
    commitTCPAck(rxNext, rxLimit);
    updateCongestionDiag();
    if (result.blocked) m_txWaitGen = m_txRuntimeGen;
    // Enroll a refused suffix before a synchronous poll can retire the prefix.
    app()->submittedPackets(accepted, result.blocked ? this : nullptr);
    m_txPublishing = false;
    return result;
  }

  template <typename Send>
  bool flushTCP(Send send) {
    bool sent = false;
    if (establishedTx()) {
      unsigned i = 0;
      if constexpr (Impl::BatchTx) {
	if (txRangeCount() > 1 && app()->txBatch()) {
	  auto result = impl()->txBatch();
	  sent = result.accepted;
	  i = result.accepted;
	  if (i == TxFlushBatch && txRangeCount()) impl()->queueTxFlush();
	  if (result.blocked) i = TxFlushBatch;
	}
      }
      for (; i < TxFlushBatch; ++i) {
	TxRange range;
	if (txRange(0, range)) {
	  if (!m_txDataCredit.available()) { updatePersist(); break; }
	  auto ref = SentFrameRef::data(range, finalTxRange(range));
	  if (!send(ref, false, 0, false)) break;
	  sent = true;
	} else if (finReady()) {
	  SentFrameRef ref;
	  ref.kind = SentFrameKind::Data;
	  ref.offset = m_txBytes;
	  ref.fin = true;
	  if (send(ref, false, 0, false)) sent = true;
	  break;
	} else break;
	if (i + 1 == TxFlushBatch && txRangeCount()) impl()->queueTxFlush();
      }
    }
    // Accepted data/FIN already carried the pending ACK and window update.
    // If data could not send, retain the original immediate ACK fallback.
    if (!m_ackHoldPending && (m_ackPending || m_windowDirty))
      if (send(SentFrameRef{}, false, 0, false)) sent = true;
    return sent;
  }
  void synTimeout() {
    if (m_tlpTimerSelected && establishedTx()) { tlpRecovery(); return; }
    if (m_txSynAckd || linkClosedTx()) return;
    ++m_synRetries;
    ++m_txDiag.synRetries;
    fallbackTFO();
    impl()->sendSyn();
    schedulePTO_();
  }

  template <typename Send>
  void prepareClientInitial(Send send) {
    // Configuration and route jobs precede this Tx checkpoint. The callback
    // may allocate native originals; its enqueue jobs precede SYN selection.
    app()->txRun([link = impl(), gen = m_rxDataGen, send = ZuMv(send)]() mutable {
      if (gen != link->m_txDataGen || link->disconnecting()) return;
      if (!link->publishWriteMPS()) return;
      link->m_writeCredit = link->app()->maxPayload();
      link->m_txFrameMax = link->app()->maxPayload();
      link->app()->rxRun([link, gen, send = ZuMv(send)]() mutable {
	if (gen != link->m_rxDataGen || link->disconnecting() || link->m_rxAborting) return;
	bool enabled = link->earlyData();
	if (gen != link->m_rxDataGen || link->disconnecting() || link->m_rxAborting) return;
	enabled &= link->allowEarlyStream(0, true);
	if (gen != link->m_rxDataGen || link->disconnecting() || link->m_rxAborting) return;
	TFOCookie cookie;
	if (enabled)
	  if (auto stack = link->app())
	    stack->tfoCookie(link->m_closedKeyRx.template p<0>().ip(),
	      link->m_closedKeyRx.template p<1>(), cookie);
	link->app()->txRun([link, gen, enabled, cookie, send = ZuMv(send)]() mutable {
	  if (gen != link->m_txDataGen || link->disconnecting()) return;
	  if (enabled) {
	    link->m_txLocalTCPOptions.flags |= TCPOptions::TFO;
	    link->m_txLocalTCPOptions.tfoLength = cookie.length;
	    memcpy(link->m_txLocalTCPOptions.tfoCookie, cookie.bytes, cookie.length);
	  }
	  TxRange range;
	  uint64_t end = enabled && cookie.length && link->earlyRange(range) ?
	    range.length : 0;
	  // Publish precisely the candidate end before a SYNACK can race back.
	  link->app()->rxRun([link, gen, end, send = ZuMv(send)]() mutable {
	    if (gen != link->m_rxDataGen || link->disconnecting() || link->m_rxAborting) return;
	    link->m_rxTFOEnd = end;
	    link->app()->txRun([link, gen, send = ZuMv(send)]() mutable {
	      if (gen != link->m_txDataGen || link->disconnecting()) return;
	      send();
	    });
	  });
	});
      });
    });
  }

  void finishTFO() {
    app()->txRun([link = impl(), gen = m_rxDataGen] {
      if (gen != link->m_txDataGen || link->disconnecting()) return;
      link->flushTx();
      if (link->m_txTFOEnd && !link->m_txTFOAccepted) link->retransmit();
      link->scheduleDataRto();
    });
  }

  // Immutable configuration, separate from inherited Rx queue state.
  alignas(Zm::CacheLineSize)
  App			*m_app = nullptr;
  bool			m_isServer = false;

  unsigned		m_txQueueMax = DefaultTxQueueMax;
  ZiTxErrorFn		m_txErrorFn;

  // Shared producer admission; do not invalidate read-mostly publication state.
  alignas(Zm::CacheLineSize)
  ZmAtomic<uint64_t>	m_txQueueCount{0};

  // Shared publication, read by application producers and both I/O owners.
  // Reset invalidates posted byte work before either owner clears its state.
  alignas(Zm::CacheLineSize)
  ZmAtomic<uint64_t>	m_dataGen = 0;
  ZmAtomic<unsigned>	m_writeMPS{0};
  ZmAtomic<uint64_t>	m_writeCredit{0};
  ZmAtomic<unsigned>	m_disconnecting = 0;
  // Public state snapshot. Protocol code uses owner-local state.
  ZmAtomic<unsigned>	m_publicLinkState = unsigned(LinkState::Closed);
  ZmAtomic<uint64_t>	m_publicCloseError = 0;

  TxReadView		m_txRead;
  RxReadView		m_rxRead;
  PeerAckView		m_peerAckView;
  alignas(Zm::CacheLineSize)
  TCPAckBatch		m_ackBatch;

  // Contended notification gates, isolated from the publication views.
  alignas(Zm::CacheLineSize)
  ZmAtomic<uint64_t>	m_ackRequest = 0;
  alignas(Zm::CacheLineSize)
  ZmAtomic<uint64_t>	m_peerAckRequest = 0;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  uint64_t		m_rxDelivered = 0;
  uint64_t		m_pathBytesRx = 0;
  uint64_t		m_rxDataGen = 0;
  uint64_t		m_rxPeerAck = 0;
  uint32_t		m_rxPeerSeq = 0;
  uint16_t		m_rxPeerWindow = 0;
  bool			m_rxPeerKnown = false;
  TCPOrigins		m_rxOrigins;
  TCPOptions		m_localTCPOptions;
  TCPOptionState	m_rxTCPState;
  RxSACK		m_rxSACK;
  ZuTime		m_rxTSRecentTime;
  uint32_t		m_rxTSRecent = 0;
  bool			m_rxOptionsSet = false, m_rxTSKnown = false;
  bool			m_rxECN = false, m_rxECE = false;
  unsigned		m_rxRoutePayload = BufSize;
  bool			m_mpsPendingRx = false, m_mpsReadyRx = false;
  uint64_t		m_reuseEvidenceRx = 0;
  uint32_t		m_reuseISNRx = 0;
  bool			m_rxSynAckd = false;
  bool			m_rxAckHoldEligible = false;
  uint64_t		m_rxTFOEnd = 0;
  bool			m_rxTFOAllow = false, m_rxTFONotified = false;
  bool			m_rxTFOValidated = false;
  uint64_t		m_rxAdmitted = 0;
  uint64_t		m_rxRetired = 0;
  uint64_t		m_rxWindowSerial = 0;
  SACKBlock		m_rxSACKBlocks[TCPOptions::MaxSACKBlocks];
  unsigned		m_rxSACKCount = 0;
  bool			m_rxBatchOpen = false;
  bool			m_mxRxActive = false, m_mxRxPending = false;
  bool			m_mxEOF = false;
  bool			m_mxRxClosing = false;
  ClosedTupleKey	m_closedKeyRx;
  bool			m_closedSavedRx = false;
  bool			m_rxAborting = false;
  bool			m_resetReceived = false;
  bool			m_stopReceived = false;
  RxState		m_rxState;
  Reader		m_rx;
  DataRxPQueue	m_rxQueue{0};
  Zi::IOQueue		m_rxRetained;
  uint64_t		m_rxAppError = 0;
  DataError::T	m_rxError = DataError::None;

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  bool			m_mxTxActive = false, m_mxTxPending = false;
  bool			m_txPublishing = false;
  bool			m_tcpResetSent = false, m_tcpResetPeer = false;
  bool			m_mxPeerFinished = false, m_mxFinishing = false, m_mxClosePeer = false;
  TxRanges	m_txRanges{0};
  uint64_t		m_txDataGen = 0;
  uint64_t		m_txPeerVersion = 0;
  TCPOrigins		m_txOrigins;
  TCPOptions		m_txLocalTCPOptions, m_txSYNOptions;
  // Header-build scratch, sampled on Tx; never installed by ordinary Rx jobs.
  mutable TCPOptions	m_txRxOptions;
  RxSACKView		m_txSACK;
  TCPOptionState	m_txTCPState;
  uint32_t		m_txLastTS = 0, m_txAmbiguousTS = 0;
  bool			m_txTSKnown = false, m_txAmbiguousTSKnown = false, m_txOptionsSet = false;
  bool			m_tcpSynSent = false;
  uint64_t		m_txTFOEnd = 0;
  bool			m_txTFOFallback = false, m_txTFOAccepted = false;
  bool			m_txTFOFinalAckSent = false;
  uint64_t		m_txBytes = 0;
  uint64_t		m_txNext = 0, m_txAckd = 0, m_txRttFence = 0;
  uint64_t		m_txPeerFinEnd = U64Null;
  uint64_t		m_txPeerFinAck = 0;
  bool			m_txECN = false;
  mutable bool		m_txEchoECE = false;
  bool			m_txCWR = false, m_txECNResponse = false;
  uint64_t		m_txECNEnd = 0;
  ZuTime		m_txECTSent, m_txECNHold;
  uint64_t		m_txECNEpoch = 0;
  Pacer			m_pacer;
  uint64_t		m_txRtoEnd = 0;
  RackState		m_rack;
  uint64_t		m_txSACKEpoch = 0, m_txSACKHigh = 0, m_txSACKEnd = 0;
  uint64_t		m_txSACKBeforePN = U64Null, m_txDSACKReports = 0;
  unsigned		m_txSACKDup = 0;
  uint64_t		m_txBufferedBytes = 0;
  uint64_t		m_txFrameMax = 0;
  unsigned		m_txPublishedMPS = 0;
  bool			m_tcpBudgetFailed = false;
  TcpCloseState::T	m_tcpCloseState = TcpCloseState::Open;
  bool			m_fin = false;
  bool			m_finDequeued = false;
  bool			m_finAckd = false;
  bool			m_txCompleted = false;
  bool			m_resetSent = false;
  bool			m_resetAckd = false;
  bool			m_stopSent = false;
  bool			m_stopAckd = false;
  uint64_t		m_txAppError = 0;
  DataError::T	m_txError = DataError::None;
  DataTxPQueue	m_txUnackd{0};
  bool			m_txReady = false;

  // Rx thread exclusive
  alignas(Zm::CacheLineSize)
  LinkCloseState	m_rxAppClose;
  FlowCredit		m_rxDataCredit;
  LinkRxDiag		m_rxDiag;
  LinkState::T		m_rxLinkState = LinkState::Closed;
  unsigned		m_suspiciousDataFrames = 0;
  bool			m_suspiciousDataClosed = false;

  // Tx thread exclusive
  alignas(Zm::CacheLineSize)
  FlowCredit		m_txDataCredit;
  mutable uint64_t	m_txRxNext = 0, m_txRxLimit = 0, m_txRxSerial = 0;
  uint64_t		m_txLastAckSentNext = 0, m_txLastAckSentLimit = 0;
  uint32_t		m_txWindowSeq = 0, m_txWindowAck = 0;
  bool			m_windowDirty = false, m_txWindowSet = false, m_peerWindowZero = false;
  LinkCloseState	m_txAppClose;
  LinkState::T		m_txLinkState = LinkState::Closed;
  RttEstimator		m_rtt;
  DataRto		m_dataRto;
  TailLossProbe		m_tlp;
  uint64_t		m_fastPendingEpoch = U64Null, m_fastAcceptedEpoch = U64Null;
  bool			m_fastSending = false, m_fastReserved = false;
  unsigned		m_rtoAllowance = 0;
  bool			m_rtoSending = false, m_rtoReserved = false;
  unsigned		m_tlpAllowance = 0;
  bool			m_tlpSending = false, m_tlpReserved = false, m_tlpTimerSelected = false;
  // Nodes are shared with the scheduler control thread; callbacks run on Tx.
  alignas(Zm::CacheLineSize)
  ZmScheduler::Timer	m_connectTimer;
  ZmScheduler::Timer	m_userTimer;
  ZmScheduler::Timer	m_closeDrainTimer, m_finWaitTimer;
  ZmScheduler::Timer	m_ackDelayTimer;
  ZmScheduler::Timer	m_lossTimer;
  ZmScheduler::Timer	m_ptoTimer;
  ZmScheduler::Timer	m_rtoTimer;
  ZmScheduler::Timer	m_persistTimer;
  ZmScheduler::Timer	m_paceTimer;
  ZmScheduler::Timer	m_idleTimer;
  ZmScheduler::Timer	m_heartBeatTimer;
  // Active-path timers owned by this Cxn_; callbacks run on Tx.
  ZmScheduler::Timer	m_pmtudTimer, m_txRetryTimer;

  // Tx-owned logical deadlines and packet state, separate from timer nodes.
  alignas(Zm::CacheLineSize)
  ZuTime		m_paceTimerOut;
  ZuTime		m_connectTimerOut;
  ZuTime		m_userTimerOut;
  ZuTime		m_userTimerRes;
  ZuTime		m_closeDrainTimerOut, m_finWaitTimerOut;
  ZuTime		m_ackDelayTimerOut;
  ZuTime		m_lossTimerOut;
  ZuTime		m_ptoTimerOut;
  ZuTime		m_ptoTimerRes;
  ZuTime		m_rtoTimerOut;
  ZuTime		m_rtoTimerRes;
  ZuTime		m_persistTimerOut;
  ZuTime		m_persistInterval;
  ZuTime		m_idleTimeout;
  ZuTime		m_idleTimerOut;
  ZuTime		m_idleBase;
  ZuTime		m_heartBeatTimerOut;
  ZuTime		m_heartBeatBase;
  ZuTime		m_pmtudTimerOut, m_txRetryOut;
  LinkTxDiag		m_txDiag;
  NewReno		m_congestion;
  uint64_t		m_txRuntimeGen = 0, m_txWaitGen = 0;
  uint64_t m_txID = 0;
  PktTxSpace m_txPkts;
  Path m_path;
  bool m_ackPending = false, m_ackHoldPending = false;
  bool m_idleAckElicitingSent = false;
  bool m_txSynAckd = false;
  unsigned m_synRetries = 0;
  ZuTime m_synSent, m_synDeadline;
};

} // namespace Zutcp

#endif /* ZutcpCxn_HH */

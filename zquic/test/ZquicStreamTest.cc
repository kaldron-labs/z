//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZquicTestBuffers.hh"

#include <string.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZtArray.hh>
#include <zof/ZfJSON.hh>
#include <zof/ZiFile.hh>
#include <zof/Zquic.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

#include <zof/ZtlsEngineOpenSSL.hh>

using namespace ZuTestUtil;

#define Zquic_CheckRT_1(x, ...) ZuCheckRT(x, log_(__VA_ARGS__))

using StreamTxBufAlloc = Zquic::StreamTxBufAlloc<>;

#if Zquic_DEBUG
static Zi::Path qlogDir;

static void closeQLog(ZquicLogger::Trace &trace)
{
  ZmBlock<>{}([&trace](auto wake) {
    ZquicLogger::close(trace, ZuMv(wake));
  });
}
#endif

struct App : public Zquic::Hub<App> {
  using Base = Zquic::Hub<App>;

  bool		earlyStreamAllowed = false;
  bool		deferredTx = false;
  bool		deferredInvoke = false;
  bool		txOwner = true;
  ZmFn<void()> pendingInvoke;
  Zi::IOBufAllocator *testTxAllocator = nullptr;
  ZmFn<void()> earlyStreamHook;
  unsigned	earlyStreamChecks = 0;
  uint64_t	lastEarlyStreamID = 0;
  bool		lastEarlyStreamFin = false;

  ZiMultiplex	mxStorage;

  App(unsigned maxUDP = Zquic::MinUDPPayload, uint64_t rxWindow = 0) :
    mxStorage{mxParams()} {
    auto params = Zquic::HubParams(&mxStorage, "3", "4");
    params.maxUDP(maxUDP);
    if (rxWindow) params.maxData(rxWindow).maxStreamData(rxWindow);
    bool ok = Base::init(params);
    ZiAssert(ok, "Zquic", (), "stream test app init failed", return);
    ZiAssert(mxStorage.start(), "Zquic", (),
      "stream test multiplexer start failed", return);
  }
  ~App() {
    Base::final();
    mxStorage.stop();
  }

  bool rxInvoked() const { return true; }
  bool txInvoked() const { return txOwner; }
  template <typename L> void rxRun(L l) { l(); }
  template <typename L> void rxInvoke(L l) { l(); }
  template <typename L> void txRun(L l) {
    if (deferredTx) mxStorage.run(ZuMv(l), Base::txThread());
    else l();
  }
  template <typename L> void txInvoke(L l) {
    if (deferredInvoke) pendingInvoke = ZmFn<void()>{ZuMv(l)};
    else l();
  }
  Zi::IOBufAllocator *streamTxAllocator() const {
    return testTxAllocator ? testTxAllocator : Base::streamTxAllocator();
  }
  template <typename O, typename L> void txInvoke(O *, L l) { l(); }
  void drainTx() {
    ZmBlock<>{}([this](auto wake) {
	mxStorage.invoke([wake = ZuMv(wake)]() mutable { wake(); },
	  Base::txThread());
    });
    // Link disconnect also fences the physical I/O owner, which differs
    // from this fixture's protocol Tx owner. Keep links and their callbacks
    // alive until that final handoff has completed.
    ZmBlock<>{}([this](auto wake) {
      mxStorage.txRun([wake = ZuMv(wake)]() mutable { wake(); });
    });
  }
  template <typename L> void onTx(L l) {
    ZmBlock<>{}([this, l = ZuMv(l)](auto wake) mutable {
      mxStorage.run([l = ZuMv(l), wake = ZuMv(wake)]() mutable {
        l();
        wake();
      }, Base::txThread());
    });
  }
  template <typename Link>
  bool allowEarlyStream(Link *, uint64_t streamID, bool fin) {
    ++earlyStreamChecks;
    lastEarlyStreamID = streamID;
    lastEarlyStreamFin = fin;
    if (earlyStreamHook) earlyStreamHook();
    return earlyStreamAllowed;
  }

  static ZiMxParams mxParams() {
    return ZiMxParams()
      .scheduler([](auto &s) {
	s.nThreads(4);
      })
      .rxThread(1).txThread(2);
  }
};
struct TestLink;
struct TestStream :
  public Zquic::Stream<TestLink, TestStream>
{
  using Base = Zquic::Stream<TestLink, TestStream>;
  using Base::Base;
  unsigned processed = 0;
  ZmFn<void()> dequeued;

  int process(Zquic::RxStream &) { ++processed; return 0; }
  void txDequeued_() { if (dequeued) dequeued(); }
  template <bool Fast>
  bool receiveSelected(
    const Zquic::Frame &frame, Zquic::ReceiveFlow *flow,
    Zquic::FlowCredit *connection, ZmRef<ZiIOBuf> packet) {
    return this->template receiveFrame_<Fast>(
      frame, flow, connection, nullptr, ZuMv(packet));
  }
};
struct TestCIDRoutes {
  unsigned	adds = 0;
  unsigned	retires = 0;
  unsigned	tombstones = 0;

  bool add(
    const Zquic::CxnID &, uint64_t, TestLink *,
    const Zquic::ResetToken & = {}) {
    ++adds;
    return true;
  }
  bool retire(const Zquic::CxnID &) {
    ++retires;
    return true;
  }
  bool tombstone(const Zquic::CxnID &) {
    ++tombstones;
    return true;
  }
};
// The real ACK/loss/controller path calls these CRTP producer hooks on owner4.
// Recovery notification really posts to that owner; ordinary bulk output can
// consume every byte of newly opened congestion credit before it executes.
struct RecoveryService {
  enum { MaxEvents = 16 };
  unsigned events = 0, recovered = 0, blocked = 0, queued = 0;
  char order[MaxEvents] = {};
  uint64_t recoveredPN = 0;
  ZiIOBuf *origin = nullptr;
  bool valid = true;

  void note(char kind) {
    if (events < MaxEvents) order[events++] = kind;
    else valid = false;
  }
};

struct TestLink :
  public ZmHeap<TestLink>,
  public Zquic::Cxn<App, TestLink, TestStream>
{
friend inline ZuStringT<"Zquic.StreamTest.Link"> ZmHeapID(TestLink *);

  using Base = Zquic::Cxn<App, TestLink, TestStream>;
  using ZmHeap<TestLink>::operator new;
  using ZmHeap<TestLink>::operator delete;
  using Base::send;
  using Base::send_;
  using Base::txRuntime;

  RecoveryService *service = nullptr;
  unsigned *probeSpaces = nullptr;
  bool rejectProbe = false;
  Zquic::PktNumSpace::T rejectProbeSpace = Zquic::PktNumSpace::N;
  bool recordRejectedProbe = false;
  unsigned rejectedProbeRecords = 0;

  ZmRef<TestStream>	lastStream;
  unsigned		streamedCount = 0;
  uint64_t		sentPkts = 0;
  unsigned		txFlushQueued = 0;
  unsigned		ptos = 0;
  unsigned		retransmits = 0;
  unsigned		retransmitCalls = 0;
  bool			directPassive = false;
  unsigned		passiveSends = 0;
  ZiSockAddr		passiveRemote;
  Zquic::PathData	passiveData;

  ZmFn<ZmRef<ZiIOBuf>()> coalesceAlloc;
  ZmFn<bool(ZmRef<ZiIOBuf>, ZiSockAddr)> coalesceOutput;
  unsigned coalesceInitialSize = 0;
  bool coalesceMarkAck = false;
  bool coalesceRecover = false;

  TestLink(App *app, bool isServer = false) : Base{app, isServer} {
    configRuntimeForTest();
  }
  void configRuntimeForTest() {
    Base::configLocalParams(app());
    // This synchronous fixture acts as both owners and bypasses TLS setup.
    // Install the same local-parameter snapshot that setup publishes to Tx.
    Base::TxCryptoSnapshot snapshot;
    Base::snapshotTxCrypto(snapshot);
    bool ok = Base::installTxCrypto(snapshot);
    ZiAssert(ok, "Zquic", (), "stream test Tx snapshot install failed", return);
  }
  void resetRuntimeForTest() {
    Base::resetLink([this] { configRuntimeForTest(); });
  }
  void closeForTest(uint64_t errorCode = 0) {
    Base::closeState(errorCode);
    teardown();
  }
  void streamed(ZmRef<TestStream> stream) {
    lastStream = ZuMv(stream);
    ++streamedCount;
  }
  bool queuePathResponse() {
    return Base::queuePathResponse_(ZuBSpan{"response"});
  }
  bool queuePathResponse(unsigned seed) {
    uint8_t data[8]{};
    data[0] = uint8_t(seed);
    return Base::queuePathResponse_(ZuBSpan{data, sizeof(data)});
  }
  bool queueDataBlocked(uint64_t value) {
    return Base::queueBlocked(Zquic::FrameType::DataBlocked, 0, value);
  }
  bool queueMaxData(uint64_t value) {
    return Base::txQueueControl(Zquic::ControlFrame::flowUpdate(
      Zquic::FlowUpdate{
	Zquic::FrameType::MaxData, 0, value, Zquic::StreamType::Duplex}));
  }
  bool queueMaxStreamData(uint64_t streamID, uint64_t value) {
    return Base::txQueueControl(Zquic::ControlFrame::flowUpdate(
      Zquic::FlowUpdate{
	Zquic::FrameType::MaxStreamData, streamID, value,
	Zquic::StreamType::Duplex}));
  }
  bool queueDataBlocked(uint64_t streamID, uint64_t value) {
    return Base::queueBlocked(
      Zquic::FrameType::StreamDataBlocked, streamID, value);
  }
  bool queueStreamsBlocked(Zquic::StreamType::T type, uint64_t value) {
    return Base::queueBlocked(
      Zquic::FrameType::StreamsBlocked, 0, value, type);
  }
  void scheduleStream(const ZmRef<TestStream> &stream) {
    Base::streamWritable(stream);
  }
  unsigned scheduledStreams() const { return Base::scheduledStreamCount(); }
  void grantDataCredit(uint64_t value) { Base::txApplyMaxData(value); }
  void grantStreamCredit(const ZmRef<TestStream> &stream, uint64_t value) {
    Base::txApplyMaxStreamData(stream, value);
  }
  bool applyMaxStreams(const Zquic::Frame &frame) {
    return frame.type == Zquic::FrameType::MaxStreams &&
      Base::applyMaxStreamsRx(frame.streamType, frame.value);
  }
  bool flushControlSendFails() {
    return Base::flushCtlStreams(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [](Zquic::PktBuild &, ZiSockAddr, const Base::TxPktRefs &) {
	return false;
      });
  }
  bool flushControlSends() {
    return Base::flushCtlStreams(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [](Zquic::PktBuild &, ZiSockAddr, const Base::TxPktRefs &) {
	return true;
      });
  }
  bool flushStreamBatch() {
    return Base::flushCtlStreamsBatch(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [this](Zquic::PktBuild &build, ZiSockAddr, const Base::TxPktRefs &refs) {
	bool ok = Base::recordProtPktTx(
	  Zquic::PktNumSpace::AppData, sentPkts, build.bytes(), {}, &refs, true);
	if (ok) ++sentPkts;
	return ok;
      });
  }
  unsigned flushFrameRefs(
    Zquic::SentFrameKind::T *kinds, uint64_t *streamIDs,
    unsigned capacity) {
    unsigned refs = 0;
    bool ok = Base::flushCtlStreams(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [&refs, &kinds, &streamIDs, capacity](
	  Zquic::PktBuild &, ZiSockAddr, const Base::TxPktRefs &r) {
	refs = r.count();
	for (unsigned i = 0; i < refs && i < capacity; ++i) {
	  kinds[i] = r[i].kind;
	  streamIDs[i] = r[i].streamID;
	}
	return true;
      });
    return ok ? refs : 0;
  }
  unsigned flushSentRefs(Zquic::SentFrameRef *refs, unsigned capacity) {
    unsigned n = 0;
    bool ok = Base::flushCtlStreams(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [&n, refs, capacity](
	  Zquic::PktBuild &, ZiSockAddr, const Base::TxPktRefs &r) {
	n = r.count();
	for (unsigned i = 0; i < n && i < capacity; ++i) refs[i] = r[i];
	return true;
      });
    return ok ? n : 0;
  }
  void recordSentPkt(
    Zquic::PktNumSpace::T level, uint64_t pn, unsigned bytes,
    const Zquic::SentFrameRef &ref, bool ackEliciting,
    Zquic::PktType::T packetType = Zquic::PktType::N,
    Zquic::EcnMark::T ecn = Zquic::EcnMark::NotECT) {
    Base::recordTxPkt(
      level, pn, bytes, ref, ackEliciting, false, 0,
      Zquic::PktNumSpace::N, 0, packetType, ecn);
    Base::setTxPN(level, pn + 1);
  }
  void recordSentPkt(
    Zquic::PktNumSpace::T level, uint64_t pn, unsigned bytes,
    const Base::TxPktRefs &refs, bool ackEliciting,
    Zquic::PktType::T packetType = Zquic::PktType::N) {
    Base::recordTxPkt(
      level, pn, bytes, refs, ackEliciting, false, 0,
      Zquic::PktNumSpace::N, 0, packetType);
    Base::setTxPN(level, pn + 1);
  }
  unsigned flushRecordedRefs(Zquic::SentFrameRef *refs, unsigned capacity) {
    unsigned n = 0;
    bool ok = Base::flushCtlStreams(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [this, &n, refs, capacity](Zquic::PktBuild &build, ZiSockAddr,
	  const Base::TxPktRefs &r) {
	n = r.count();
	for (unsigned i = 0; i < n && i < capacity; ++i) refs[i] = r[i];
	recordSentPkt(
	  Zquic::PktNumSpace::AppData, sentPkts, build.bytes(), r, true);
	++sentPkts;
	return true;
      });
    return ok ? n : 0;
  }
  bool rebuildControl(
    const Zquic::SentFrameRef &ref, Zquic::Frame &frame,
    Zquic::PathData *payload = nullptr) {
    Zquic::PktBuild build;
    if (!Base::buildRetxCtl(build, ref) || !build.count())
      return false;
    unsigned used = 0;
    bool parsed = !Zquic::FrameCodec::parse(
      build.data()[0],
      frame, used) && used == build.data()[0].length();
    if (parsed && payload) *payload = frame.payload;
    return parsed;
  }
  bool flushCongestedStream(ZmRef<TestStream> stream) {
    Base::streamWritable(stream);
    return Base::flushCtlStreamsTx(
      ZiSockAddr{},
      [](Zquic::PktBuild &) { return true; },
      [this](
	  Zquic::PktBuild &build, ZiSockAddr,
	  const Base::TxPktRefs &refs) {
	recordSentPkt(
	  Zquic::PktNumSpace::AppData, sentPkts, build.bytes(), refs, true);
	++sentPkts;
	return true;
      });
  }
  void fillCwnd() {
    while (Base::txBytesInFlight() < Base::congestionWindow()) {
      uint64_t remaining = Base::congestionWindow() - Base::txBytesInFlight();
      unsigned bytes = remaining > app()->maxUDP() ?
	app()->maxUDP() : unsigned(remaining);
      recordSentPkt(
	Zquic::PktNumSpace::AppData, sentPkts, bytes,
	Zquic::SentFrameRef::control(), true);
      ++sentPkts;
    }
  }
  void ackThrough(uint64_t pn) {
    Base::AckSnapshot ack;
    ack.level = Zquic::PktNumSpace::AppData;
    new (ack.ranges.push()) Zquic::AckRange{pn, 0};
    Base::processAckFrameTx(ack);
  }
  void ackRange(uint64_t first, uint64_t largest) {
    Base::AckSnapshot ack;
    ack.level = Zquic::PktNumSpace::AppData;
    new (ack.ranges.push()) Zquic::AckRange{largest, first};
    Base::processAckFrameTx(ack);
  }
  void ackOnly(
    uint64_t pn, Zquic::PktNumSpace::T level = Zquic::PktNumSpace::AppData) {
    Base::AckSnapshot ack;
    ack.level = level;
    new (ack.ranges.push()) Zquic::AckRange{pn, pn};
    Base::processAckFrameTx(ack);
  }
	  bool nextRetransmitRef(
	    Zquic::PktNumSpace::T &level, Zquic::SentFrameRef &ref,
	    Zquic::PktNumSpace::T onlySpace = Zquic::PktNumSpace::N) {
	    return Base::nextRetransmit_(level, ref, onlySpace);
	  }
	  bool forcePTOReclaimQLog(
	    Zquic::PktNumSpace::T &level, unsigned &probes) {
	    Base::notePTOExpired();
	    return Base::reclaimPTO(level, probes);
	  }
	  void forcePTOProbeQLog(Zquic::PktNumSpace::T level, unsigned probes) {
	    Base::notePTOProbe(level, probes);
	  }
  bool sendCryptoBytes(
    ZuBSpan data, Zquic::PktNumSpace::T level = Zquic::PktNumSpace::AppData) {
    size_t offsets[5] = {0, 0, 0, 0, data.length()};
    if (level == Zquic::PktNumSpace::Initial)
      for (unsigned i = 1; i < 4; ++i) offsets[i] = data.length();
    if (level == Zquic::PktNumSpace::Handshake) offsets[3] = data.length();
    ZmRef<ZiIOBuf> backing = app()->cryptoTxAllocator()->allocBuf();
    backing->append(data);
    Zquic::CryptoOffsets positions(Zquic::TLSEpochCount + 1, false);
    for (unsigned i = 0; i <= Zquic::TLSEpochCount; ++i) positions[i] = offsets[i];
    return Base::sendCryptoFlights_(
      ZuMv(backing), positions, 900, ZiSockAddr{},
      [this](
	  Zquic::PktNumSpace::T level, ZuBSpan prefix, ZuBSpan payload,
	  const Zquic::SentFrameRef &ref, ZiSockAddr) {
	recordSentPkt(
	  level, sentPkts, prefix.length() + payload.length(), ref, true);
	++sentPkts;
	return true;
      });
  }
  bool installHandshake(const Zquic::TrafficSecret &secret) {
    return Base::txInstallSecret(Zquic::PktNumSpace::Handshake, secret);
  }
  bool installAppTx(const Zquic::TrafficSecret &secret) {
    return Base::txInstallSecret(Zquic::PktNumSpace::AppData, secret);
  }
  void confirmHandshake() {
    Base::discardPktNumSpace_1(Zquic::PktNumSpace::Handshake);
  }
  bool recordProbePkt(
    Zquic::PktNumSpace::T level, unsigned bytes,
    const Zquic::SentFrameRef &ref) {
    Base::TxPktRefs refs;
    refs.add(ref);
    uint64_t pn = sentPkts++;
    Base::setTxPN(level, pn);
    return Base::recordProtPktTx(level, pn, bytes, {}, &refs, true);
  }
  void probePTO(
    unsigned *spaces, bool reject = false,
    Zquic::PktNumSpace::T rejectSpace = Zquic::PktNumSpace::N,
    bool recordRejected = false) {
    probeSpaces = spaces;
    rejectProbe = reject;
    rejectProbeSpace = rejectSpace;
    recordRejectedProbe = recordRejected;
    rejectedProbeRecords = 0;
    Base::ptoRecovery(
      [this, spaces, reject, rejectSpace](Zquic::PktNumSpace::T level,
	  Zquic::PktBuild &build, const Zquic::SentFrameRef &ref) {
	if (reject || level == rejectSpace) return false;
	if (!recordProbePkt(level, build.bytes(), ref)) return false;
	++spaces[level];
	return true;
      },
      []() { return false; },
      [this, spaces, reject, rejectSpace](Zquic::PktNumSpace::T level) {
	if (reject || level == rejectSpace) return false;
	Zquic::PktBuild build;
	if (!Base::buildPingProbe(level, build)) return false;
	if (!recordProbePkt(level, build.bytes(),
	    Zquic::SentFrameRef::control()))
	  return false;
	++spaces[level];
	return true;
      });
    probeSpaces = nullptr;
  }
  bool nextCryptoPTO(
    Zquic::PktNumSpace::T &level, Zquic::SentFrameRef &ref) {
    return Base::nextCryptoPTO_(level, ref);
  }
  bool sendRetxCrypto(
    Zquic::PktNumSpace::T level, Zquic::SentFrameRef &ref,
    unsigned &bytes, uint64_t &pn, bool reject = false) {
    Zquic::PktBuild build;
    if (!Base::buildRetxCrypto(level, build, ref)) return false;
    Base::TxPktRefs refs;
    refs.add(ref);
    pn = sentPkts++;
    Base::setTxPN(level, pn);
    auto alloc = []() { return ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleTxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr); };
    auto send = [this, &bytes, reject](auto buf, ZiSockAddr addr) {
      bytes = buf->length;
      if (reject) return false;
      return Base::template submitPathPkt<Base::PathTx::Direct>(
	ZuMv(buf), ZuMv(addr),
	[](ZmRef<ZiIOBuf>, ZiSockAddr, Zquic::EcnMark::T) { return true; });
    };
    return Base::template sendProtLongPkt<Zquic::PktType::Handshake>(
      Base::CIDSel::Peer, Base::CIDSel::Local, Base::txPNLength(level),
      build, ZiSockAddr{}, {}, &refs, true, alloc, send);
  }

  void sendCryptoRef(
    uint64_t pn, Zquic::PktNumSpace::T level,
    uint64_t offset, uint64_t length) {
    recordSentPkt(
      level, pn, 100, Zquic::SentFrameRef::crypto(offset, length), true);
  }
  void sendControlRef(uint64_t pn, const Zquic::SentFrameRef &ref) {
    recordSentPkt(
      Zquic::PktNumSpace::AppData, pn, 100, ref, true);
  }
  bool rebuildCrypto(
    Zquic::PktNumSpace::T level, Zquic::SentFrameRef ref,
    Zquic::Frame &frame, uint8_t *b, unsigned size) {
    Zquic::PktBuild build;
    if (!Base::buildRetxCrypto(level, build, ref)) return false;
    unsigned n = 0;
    for (unsigned i = 0, l = build.count(); i < l; ++i) {
      if (build.data()[i].length() > size - n) return false;
      memcpy(b + n, build.data()[i].data(), build.data()[i].length());
      n += build.data()[i].length();
    }
    unsigned used = 0;
    return !Zquic::FrameCodec::parse(
      ZuBSpan{b, n}, frame, used) &&
      used == n;
  }
  void teardown() {
    ZmBlock<>{}([this](auto wake) {
      Base::disconnect_(false, ZuMv(wake));
    });
    app()->drainTx();
  }
  void sendStreamRef(
    uint64_t pn, const ZmRef<TestStream> &stream,
    uint64_t offset, uint64_t length, bool fin = false) {
    Zquic::TxRange range{nullptr, 0, uint32_t(length), offset};
    Zquic::SentFrameRef ref =
      Zquic::SentFrameRef::stream(uint64_t(stream->id()), range, fin);
    if (!length) {
      ref.offset = offset;
      ref.length = 0;
    }
    recordSentPkt(
      Zquic::PktNumSpace::AppData, pn, 100, ref, true);
  }
  void advancePN(unsigned n) {
    for (unsigned i = 0; i < n; ++i)
      Base::recordProtPktTx(
	Zquic::PktNumSpace::AppData, i, 1, {}, nullptr, false);
  }
#if Zquic_DEBUG
  void forcePN(uint64_t pn) {
    Base::setTxPN(Zquic::PktNumSpace::AppData, pn);
  }
  bool addLocalCID(
    const Zquic::CxnID &id, uint64_t sequence,
    const Zquic::ResetToken &token = {}) {
    return Base::addLocalCID_(id, sequence, token);
  }
  bool rxNewCxnID(const Zquic::Frame &frame) {
    return Base::receiveNewCxnID_(frame);
  }
  bool rxRetireCxnID(const Zquic::Frame &frame) {
    return Base::receiveRetireCxnID_(frame);
  }
  void installLocalCIDRoutes(TestCIDRoutes &routes) {
    Base::bindLocalCIDRoutes_(routes);
  }
  void retireLocalCIDRoutes(TestCIDRoutes &routes) {
    Base::retireLocalCIDRoutes_(routes);
  }
  void tombstoneLocalCIDRoutes(TestCIDRoutes &routes) {
    Base::tombstoneLocalCIDRoutes_(routes);
  }
#endif
  unsigned pnLength() const {
    return Base::txPNLength(Zquic::PktNumSpace::AppData);
  }
  bool coalesceProbe(unsigned &sends, unsigned &bytes) {
    sends = bytes = 0;
    ZmRef<ZiIOBuf> initial = ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleTxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr);
    if (ZuUnlikely(!initial)) return false;
    auto identity = initial.ptr();
    initial->length = 100;
    memset(initial->data(), 0x11, initial->length);
    Base::beginLongCoalesce();
    Zquic_::PktAllocTarget target{.physical = this, .generation = 1};
    bool ok = Base::holdInitialForCoalesce(
      target, ZuMv(initial), ZiSockAddr{},
      [&sends, &bytes](const auto &, auto buf, ZiSockAddr) {
	++sends;
	bytes += buf->length;
	return true;
      });
    unsigned offset = 0, allocations = 0;
    auto replacement = target;
    ++replacement.generation;
    auto separate = Base::allocLongPkt(40, ZiSockAddr{}, offset, replacement,
      [&allocations]() -> ZmRef<ZiIOBuf> { ++allocations; return nullptr; });
    if (separate || offset || allocations != 1) return false;
    auto handshake = Base::allocLongPkt(40, ZiSockAddr{}, offset, target,
      [&allocations]() -> ZmRef<ZiIOBuf> { ++allocations; return nullptr; });
    if (!handshake || handshake.ptr() != identity || allocations != 1 || offset != 100)
      return false;
    memset(handshake->data() + offset, 0x22, 40);
    handshake->length = offset + 40;
    ok = Base::sendHandshakeCoalesced(
      target, ZuMv(handshake), ZiSockAddr{},
      [&sends, &bytes, target](const auto &selected, auto buf, ZiSockAddr) {
	++sends;
	bytes += buf->length;
	return selected == target && buf->length == 140 &&
	  buf->data_()[99] == 0x11 &&
	  buf->data_()[100] == 0x22 &&
	  buf->data_()[139] == 0x22;
      }) && ok;
    Base::endLongCoalesce();
    return ok;
  }
  bool sendPathBuf(const Zquic_::PktAllocTarget &, ZmRef<ZiIOBuf> buf, ZiSockAddr addr) {
    return Base::template submitPathPkt<Base::PathTx::Direct>(
      ZuMv(buf), ZuMv(addr),
      [this](auto packet, auto remote, Zquic::EcnMark::T) {
	return coalesceOutput && coalesceOutput(ZuMv(packet), ZuMv(remote));
      });
  }
  bool sendInitialPkt(
    Zquic::PktBuild &payload, ZiSockAddr addr, ZuBSpan frame,
    const Zquic::SentFrameRef *ref = nullptr, bool ackEliciting = false) {
    Base::TxPktRefs refs;
    if (ref) refs.add(*ref);
    if (coalesceMarkAck && (!payload.ack(Zquic::PktNumSpace::Initial) ||
	  payload.ackGen() != 1)) return false;
    return Base::sendProtInitialPkt(Base::CIDSel::Peer, Base::CIDSel::Local,
      Base::txPNLength(Zquic::PktNumSpace::Initial), {}, false,
      payload, ZuMv(addr), frame, ref ? &refs : nullptr,
      ackEliciting, [this] { return coalesceAlloc(); },
      [this](auto buf, ZiSockAddr remote) {
	coalesceInitialSize = buf->length;
	return Base::holdInitialForCoalesce({}, ZuMv(buf), ZuMv(remote),
	  [this](const auto &target, auto packet, auto address) {
	    return sendPathBuf(target, ZuMv(packet), ZuMv(address));
	  });
      });
  }
  bool sendHandshakePkt(
    Zquic::PktBuild &payload, ZiSockAddr addr, ZuBSpan frame,
    const Zquic::SentFrameRef *ref = nullptr, bool ackEliciting = false) {
    Base::TxPktRefs refs;
    if (ref) refs.add(*ref);
    return Base::template sendProtLongPkt<Zquic::PktType::Handshake>(
      Base::CIDSel::Peer, Base::CIDSel::Local,
      Base::txPNLength(Zquic::PktNumSpace::Handshake),
      payload, ZuMv(addr), frame, ref ? &refs : nullptr, ackEliciting,
      [this] { return coalesceAlloc(); },
      [this](auto buf, ZiSockAddr remote) {
	return Base::sendHandshakeCoalesced({}, ZuMv(buf), ZuMv(remote),
	  [this](const auto &target, auto packet, auto address) {
	    return sendPathBuf(target, ZuMv(packet), ZuMv(address));
	  });
      });
  }
  bool sendShortPkt(
    Zquic::PktBuild &, ZiSockAddr, ZuBSpan,
    const Zquic::SentFrameRef * = nullptr, bool = false) { return false; }

  bool protectedCoalesceProbe(unsigned mode) {
    // Combined, capacity/PMTU fallback, refusal, reset, standalone, short
    // provider, and anti-amplification exhaustion all use the real flight path.
    uint8_t key[32] = {}, ping[4] = {1, 0, 0, 0};
    Zquic::TrafficSecret secret;
    if (!Base::deriveInitial_() ||
	!Zquic::PktProt::deriveSecret(secret, &Ztls_::opensslAes128gcmsha256,
	  Zquic::byteSpan(key, sizeof(key))) || !installHandshake(secret))
      return false;
    Base::updateAckTx(Zquic::PktNumSpace::Initial, {0, 0}, true, true,
      Zquic::EcnMark::NotECT, true, 0, 0);
    unsigned initialLength = mode == 1 || mode == 2 ? 900 : sizeof(ping);
    unsigned handshakeLength = mode == 1 || mode == 2 ? 400 :
      mode == 5 ? 0 : sizeof(ping);
    unsigned allocations = 0, sends = 0, decodedInitial = 0, decodedHandshake = 0;
    unsigned decodedAck = 0;
    ZiIOBuf *first = nullptr;
    bool valid = true;
    Zquic::InitialKeyMaterial initialKeys;
    if (!Zquic::InitialCrypto::derive(initialKeys, {})) return false;
    coalesceAlloc = [&mode, &allocations, &first]() -> ZmRef<ZiIOBuf> {
      static auto *normal = ZquicTest::sampleTxAllocator<>();
      static auto *limited = ZquicTest::sampleTxAllocator<1200, 1200, "Zquic.Test.LimitedPkt">();
      static auto *shortBuf = ZquicTest::sampleTxAllocator<1199, 1199, "Zquic.Test.ShortPkt">();
      auto allocator = mode == 1 ? limited : mode == 6 ? shortBuf : normal;
      auto buf = allocator->allocBuf(nullptr, 0,
	mode == 6 ? 1199U : mode == 1 ? 1200U : unsigned(-1));
      if (!allocations++) first = buf.ptr();
      return buf;
    };
    coalesceOutput = [
      this, &sends, &valid, &mode, &first, &initialKeys, &initialLength,
      &decodedInitial, &decodedHandshake, &secret, &handshakeLength, &decodedAck
    ](auto buf, ZiSockAddr) {
      ++sends;
      valid &= buf->length <= Zquic::txPktCapacity(buf);
      if (sends == 1) valid &= Base::pendingAck(Zquic::PktNumSpace::Initial);
      if (mode == 0 || mode == 3 || mode == 4)
	valid &= buf.ptr() == first && buf->length == Zquic::MinUDPPayload &&
	  coalesceInitialSize < buf->length;
      unsigned at = 0;
      while (at < buf->length) {
	Zquic::LongHdr h;
	auto packet = buf->data() + at;
	if (Zquic::Pkt::parseLong(
	    Zquic::byteSpan(packet, buf->length - at), h) < 0) return false;
	if (!h.length || h.length > buf->length - at - h.pnOffset) return false;
	unsigned packetBytes = h.pnOffset + unsigned(h.length);
	uint64_t pn = 0;
	unsigned offset = 0;
	int plain = -1;
	unsigned cryptoLength = 0;
	if (h.type == Zquic::PktType::Initial) {
	  valid &= sends == 1 && !at && packetBytes == coalesceInitialSize &&
	    buf->length >= Zquic::MinUDPPayload;
	  plain = Zquic::InitialPktProt::unprotectLong(packet, packetBytes,
	    initialKeys.server, 0, h.pnOffset, pn, offset);
	  cryptoLength = initialLength;
	  ++decodedInitial;
	} else if (h.type == Zquic::PktType::Handshake) {
	  valid &= decodedInitial == 1 &&
	    (mode == 1 || mode == 2 ? sends == 2 && !at : at == coalesceInitialSize);
	  plain = Zquic::PktProt::unprotectLong(packet, packetBytes, secret,
	    0, h.pnOffset, pn, offset);
	  cryptoLength = handshakeLength;
	  ++decodedHandshake;
	}
	if (plain < 0 || pn != 0) return false;
	Zquic::Frame frame;
	unsigned cryptoFrames = 0;
	for (unsigned position = 0; position < unsigned(plain);) {
	  unsigned used = 0;
	  if (Zquic::FrameCodec::parse(Zquic::byteSpan(
	      packet + offset + position, unsigned(plain) - position),
	      frame, used) < 0 || !used)
	    return false;
	  if (frame.type == Zquic::FrameType::Ack) {
	    valid &= h.type == Zquic::PktType::Initial;
	    ++decodedAck;
	  } else if (frame.type == Zquic::FrameType::Crypto) {
	    ++cryptoFrames;
	    valid &= !frame.offset && frame.payload.length() == cryptoLength;
	    for (auto byte : frame.payload) valid &= byte == 0x42;
	  }
	  position += used;
	}
	valid &= cryptoFrames == 1;
	at += packetBytes;
      }
      if (mode == 4) resetRuntimeForTest();
      return mode != 3;
    };
    coalesceMarkAck = true;
    if (mode == 7) { initServerPath(); pathReceived(399); }
    else validatePath();
    auto backing = app()->streamTxAllocator()->allocBuf();
    memset(backing->data(), 0x42, initialLength + handshakeLength);
    backing->length = initialLength + handshakeLength;
    Zquic::CryptoOffsets offsets{
      0, initialLength, initialLength, backing->length, backing->length};
    Base::beginLongCoalesce();
    bool completed = Base::sendCryptoFlights_(ZuMv(backing), offsets, 900, {},
      [this](Zquic::PktNumSpace::T level, ZuBSpan prefix, ZuBSpan data,
	  const Zquic::SentFrameRef &ref, ZiSockAddr addr) {
	return Base::sendCryptoPkt_(level, prefix, data, ref, ZuMv(addr));
      });
    if (mode != 4)
      completed = Base::flushCoalescedInitial(
	[this](const auto &target, auto packet, auto address) {
	  return sendPathBuf(target, ZuMv(packet), ZuMv(address));
	}) && completed;
    Base::endLongCoalesce();
    coalesceAlloc = {};
    coalesceOutput = {};
    bool retained = mode < 3 || mode == 5;
    bool ackPending = Base::pendingAck(Zquic::PktNumSpace::Initial);
    valid &= ackPending == (!retained && mode != 4);
    valid &= decodedAck == (mode >= 6 ? 0U : 1U);
    if (mode == 3 || mode == 6 || mode == 7)
      valid &= pendingRetx(Zquic::PktNumSpace::Initial) == 1 &&
	pendingRetx(Zquic::PktNumSpace::Handshake) == 1;
    unsigned expectedSends = mode >= 6 ? 0 : mode == 1 || mode == 2 ? 2 : 1;
    valid &= decodedInitial == (mode >= 6 ? 0U : 1U) &&
      decodedHandshake == (mode >= 6 || mode == 5 ? 0U : 1U);
    bool ok = valid && completed == retained &&
      allocations == ((mode == 1 || mode == 2) ? 2U : 1U) && sends == expectedSends &&
      sentPacketCount(Zquic::PktNumSpace::Initial) == unsigned(retained) &&
      sentPacketCount(Zquic::PktNumSpace::Handshake) == unsigned(retained && mode != 5);
    if (!ok) log_("coalesce mode=", mode, " valid=", valid, " completed=", completed,
      " allocations=", allocations, " sends=", sends,
      " decoded=", decodedInitial, '/', decodedHandshake,
      " ACK pending=", ackPending,
      " decoded ACKs=", decodedAck,
      " retained=", sentPacketCount(Zquic::PktNumSpace::Initial), '/',
      sentPacketCount(Zquic::PktNumSpace::Handshake),
      " recovery=", pendingRetx(Zquic::PktNumSpace::Initial), '/',
      pendingRetx(Zquic::PktNumSpace::Handshake));
    return ok;
  }
  bool shortHandshakeProbe() {
    uint8_t key[32] = {}, ping = uint8_t(Zquic::FrameType::Ping);
    Zquic::TrafficSecret secret;
    if (!Zquic::PktProt::deriveSecret(secret, &Ztls_::opensslAes128gcmsha256,
	  Zquic::byteSpan(key, sizeof(key))) || !installHandshake(secret)) return false;
    Zquic::PktBuild payload;
    if (!payload.add(Zquic::byteSpan(&ping, 1))) return false;
    bool sent = false;
    bool accepted = Base::template sendProtLongPkt<Zquic::PktType::Handshake>(
      Base::CIDSel::Peer, Base::CIDSel::Local,
      Base::txPNLength(Zquic::PktNumSpace::Handshake),
      payload, {}, {}, nullptr, true,
      [] {
	auto allocator = ZquicTest::sampleTxAllocator<>();
	return allocator->allocBuf(nullptr, 0, 7);
      },
      [&sent](auto, ZiSockAddr) {
	sent = true;
	return true;
      });
    return !accepted && !sent && !sentPacketCount(Zquic::PktNumSpace::Handshake);
  }
  bool initialPaddingProbe(bool server) {
    if (!Base::deriveInitial_()) return false;
    validatePath();
    coalesceAlloc = [] {
      static auto *allocator = ZquicTest::sampleTxAllocator<>();
      return allocator->allocBuf(nullptr, 0);
    };
    bool valid = false;
    coalesceOutput = [&valid, &server](auto buf, ZiSockAddr) {
      Zquic::LongHdr h;
      Zquic::InitialKeyMaterial keys;
      uint64_t pn = 0;
      unsigned offset = 0;
      valid = (server ? buf->length < Zquic::MinUDPPayload :
	  buf->length == Zquic::MinUDPPayload) &&
	Zquic::InitialCrypto::derive(keys, {}) &&
	Zquic::Pkt::parseLong(Zquic::byteSpan(buf->data(), buf->length), h) >= 0 &&
	Zquic::InitialPktProt::unprotectLong(buf->data(), buf->length,
	  server ? keys.server : keys.client, 0, h.pnOffset, pn, offset) >= 0;
      return valid;
    };
    uint8_t ack[] = {2, 0, 0, 0, 0};
    Zquic::PktBuild payload;
    payload.add(Zquic::byteSpan(ack, sizeof(ack)));
    bool sent = sendInitialPkt(payload, {}, Zquic::byteSpan(ack, sizeof(ack)));
    coalesceAlloc = {};
    coalesceOutput = {};
    return sent && valid;
  }
  bool handshakeValidationProbe() {
    uint8_t key[32] = {};
    Zquic::TrafficSecret secret;
    if (!Base::deriveInitial_() ||
	!Zquic::PktProt::deriveSecret(secret, &Ztls_::opensslAes128gcmsha256,
	  Zquic::byteSpan(key, sizeof(key))) || !installHandshake(secret) ||
	!Base::rxInstallKeySecret(Zquic::PktKeyLevel::Handshake, secret)) return false;
    initServerPath();
    pathReceived(32); // A retained 900-byte flight cannot fit the 96-byte budget.
    recordSentPkt(Zquic::PktNumSpace::Initial, 0, 60,
      Zquic::SentFrameRef::control(), false);
    recordSentPkt(Zquic::PktNumSpace::Handshake, 0, 60,
      Zquic::SentFrameRef::control(), false);
    coalesceAlloc = [] {
      static auto *allocator = ZquicTest::sampleTxAllocator<>();
      return allocator->allocBuf(nullptr, 0);
    };
    unsigned sent = 0;
    bool coherent = true;
    coalesceOutput = [this, &sent, &coherent, &secret](auto buf, ZiSockAddr) {
      ++sent;
      coherent &= app()->mx()->invoked(app()->txThread()) &&
	!Base::establishedTx() && pathValidated();
      Zquic::LongHdr h;
      uint64_t pn = 0;
      unsigned offset = 0, used = 0;
      if (Zquic::Pkt::parseLong(buf->cspan(), h) < 0) return false;
      int n = Zquic::PktProt::unprotectLong(buf->data(), buf->length,
	secret, 0, h.pnOffset, pn, offset);
      Zquic::Frame frame;
      coherent &= n > 0 && !Zquic::FrameCodec::parse(
	Zquic::byteSpan(buf->data() + offset, unsigned(n)), frame, used) &&
	frame.type == Zquic::FrameType::Crypto && frame.offset == 0 &&
	frame.payload.length() == 900;
      return coherent;
    };
    auto backing = app()->streamTxAllocator()->allocBuf();
    memset(backing->data(), 0x42, 900);
    backing->length = 900;
    Zquic::CryptoOffsets offsets{0, 0, 0, 900, 900};
    bool blocked = !Base::sendCryptoFlights_(ZuMv(backing), offsets, 900, {},
      [this](auto level, auto prefix, auto data, const auto &ref, auto addr) {
	return Base::sendCryptoPkt_(level, prefix, data, ref, ZuMv(addr));
      }) && !sent && pendingRetx(Zquic::PktNumSpace::Handshake) == 1;
    auto ackPacket = [this, &secret](bool initial, bool tamper) -> ZmRef<ZiIOBuf> {
      static auto *allocator = ZquicTest::sampleRxAllocator<>();
      auto packet = allocator->allocBuf();
      uint8_t ack[] = {2, 0, 0, 0, 0};
      unsigned pnLength = 4;
      int header = Zquic::Pkt::writeLong(packet->data(), packet->size,
	initial ? Zquic::PktType::Initial : Zquic::PktType::Handshake,
	{}, {}, sizeof(ack) + secret.tagLen, pnLength);
      if (header < 0) return nullptr;
      Zquic::PktNumber::encode(packet->data() + header,
	packet->size - unsigned(header), 0, pnLength);
      int n = initial ? Zquic::InitialPktProt::protectLong(
	packet->data(), packet->size, Base::crypto_().initialKeys().server, 0,
	Zquic::byteSpan(packet->data(), unsigned(header) + pnLength),
	Zquic::byteSpan(ack, sizeof(ack)), unsigned(header), pnLength) :
	Zquic::PktProt::protectLong(packet->data(), packet->size, secret, 0,
	  Zquic::byteSpan(packet->data(), unsigned(header) + pnLength),
	  Zquic::byteSpan(ack, sizeof(ack)), unsigned(header), pnLength);
      if (n < 0) return nullptr;
      packet->length = unsigned(n);
      if (tamper) packet->data()[n - 1] ^= 1;
      return packet;
    };
    bool rejected = receiveLong(ackPacket(false, true)) &&
      receiveLong(ackPacket(true, false)) && !pathValidated() && !sent &&
      pendingRetx(Zquic::PktNumSpace::Handshake) == 1;
    coalesceRecover = true;
    app()->deferredTx = true;
    bool accepted = receiveLong(ackPacket(false, false));
    for (unsigned i = 0; i < 3; ++i) app()->drainTx();
    app()->deferredTx = false;
    coalesceRecover = false;
    coalesceAlloc = {};
    coalesceOutput = {};
    return blocked && rejected && accepted && coherent && sent == 1 &&
      pathValidated() && !Base::establishedTx() &&
      !pendingRetx(Zquic::PktNumSpace::Handshake);
  }
  void sendAckEliciting(uint64_t pn, unsigned bytes = 1200) {
    recordSentPkt(
      Zquic::PktNumSpace::AppData, pn, bytes,
      Zquic::SentFrameRef::control(), true);
  }
  void sendECN(
    uint64_t pn, Zquic::EcnMark::T ecn, unsigned bytes = 1200) {
    recordSentPkt(
      Zquic::PktNumSpace::AppData, pn, bytes,
      Zquic::SentFrameRef::control(), true, Zquic::PktType::N, ecn);
  }
#if Zquic_DEBUG
  void ackECN(uint64_t largest, uint64_t ect0, uint64_t ect1, uint64_t ce) {
    Base::setTxPN(Zquic::PktNumSpace::AppData, largest + 1);
    Base::AckSnapshot ack;
    ack.level = Zquic::PktNumSpace::AppData;
    new (ack.ranges.push()) Zquic::AckRange{largest, 0};
    ack.ecn.ect0 = ect0;
    ack.ecn.ect1 = ect1;
    ack.ecn.ce = ce;
    Base::processAckFrameTx(ack);
  }
  void ackNoECN(uint64_t largest) {
    Base::setTxPN(Zquic::PktNumSpace::AppData, largest + 1);
    Base::AckSnapshot ack;
    ack.level = Zquic::PktNumSpace::AppData;
    new (ack.ranges.push()) Zquic::AckRange{largest, 0};
    Base::processAckFrameTx(ack);
  }
#endif
  bool receiveMarked(
    uint64_t pn, Zquic::EcnMark::T ecn, bool ackEliciting = true,
    Zquic::PktNumSpace::T level = Zquic::PktNumSpace::AppData) {
    if (Base::rxPktSeen(level, pn)) return false;
    Base::noteAck(level, pn, ackEliciting, ZiSockAddr{}, false, ecn);
    return true;
  }
  bool writePendingAck(Zquic::PktBuild &build) {
    return Base::appendPendingAck(Zquic::PktNumSpace::AppData, build);
  }
  Zquic::PktBudget sendBudget() { return Base::sendBudget_(); }
  void initServerPath() {
    Base::initServerPathTx(ZiSockAddr{}, ZiSockAddr{});
  }
  void initServerPath(ZiSockAddr local, ZiSockAddr remote) {
    Base::initServerPathTx(ZuMv(local), ZuMv(remote));
  }
#if Zquic_DEBUG
  void observePath(ZiSockAddr local, ZiSockAddr remote) {
    Base::startPathValidation(ZuMv(local), ZuMv(remote));
  }
  void observeCandidate(ZiSockAddr local, ZiSockAddr remote, unsigned bytes) {
    Base::observePathRxTx(ZuMv(local), ZuMv(remote), bytes, false);
  }
  bool candidateValidated() {
    const auto &path = Base::txPath(Base::validatingRemote());
    return path.validated();
  }
  uint64_t candidateAntiAmp() {
    return Base::txPath(Base::validatingRemote()).antiAmpRemaining();
  }
  void recoverPTO() {
    Base::ptoRecovery(
      [](auto &&...) { return false; },
      []() { return false; },
      [](Zquic::PktNumSpace::T) { return false; });
  }
  bool validatingPath() const { return Base::validatingPath_(); }
  ZuBSpan validatingChallenge() const {
    return Base::validatingChallenge_();
  }
#endif
  bool pathResponse(ZuBSpan data) { return Base::onPathResponse(data); }
  void pathTimeout() { Base::pathExpired(); }
  const ZiSockAddr &activePathRemote() const {
    return Base::activePathRemote_();
  }
  void pathReceived(unsigned bytes) { Base::recordPathRxTx(ZiSockAddr{}, bytes); }
  bool pathSend(unsigned bytes) {
    ZmRef<ZiIOBuf> buf = ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleTxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr);
    if (ZuUnlikely(!buf)) return false;
    buf->skip = 0;
    buf->length = bytes;
    return Base::template submitPathPkt<Base::PathTx::Direct>(
      ZuMv(buf), ZiSockAddr{},
      [](ZmRef<ZiIOBuf>, ZiSockAddr, Zquic::EcnMark::T) { return true; });
  }
  void validatePath() { Base::validatePathTx(); }
  void sparseAck() {
    enum { Ranges = 16 };
    for (unsigned i = 0; i < Ranges; ++i) {
      uint64_t pn = uint64_t(i + 1) << 20;
      Base::updateAckTx(Zquic::PktNumSpace::AppData, {pn, pn}, true, true,
	Zquic::EcnMark::NotECT, true, Base::nowUS(), 0);
    }
  }
  bool ackPending() { return Base::pendingAck(Zquic::PktNumSpace::AppData); }
  bool requeueStream(const Zquic::SentFrameRef &ref) {
    return Base::requeueStreamRef(Zquic::PktNumSpace::AppData, ref);
  }
  bool protectedStreamRetx(
    Zquic::SentFrameRef &ref, ZmRef<ZiIOBuf> &wire,
    bool fail, bool &withAck) {
    Zquic::PktBuild build;
    if (!Base::buildRetxStream(build, ref)) return false;
    withAck = build.ack(Zquic::PktNumSpace::AppData);
    uint8_t plain[Zquic::BufSize];
    unsigned bytes = 0;
    bool retained = !ref.length;
    for (unsigned i = 0; i < build.count(); ++i) {
      const auto &part = build.data()[i];
      if (part.length() > sizeof(plain) - bytes) return false;
      memcpy(plain + bytes, part.data(), part.length());
      bytes += part.length();
      if (ref.range().buf && part.data() == ref.range().buf->data_() + ref.range().offset &&
	  part.length() == ref.length) retained = true;
    }
    bool framed = false;
    for (unsigned offset = 0; offset < bytes;) {
      Zquic::Frame frame;
      unsigned used = 0;
      if (Zquic::FrameCodec::parse(
	    Zquic::byteSpan(plain + offset, bytes - offset), frame, used) ||
	  !used) return false;
      offset += used;
      if (frame.type != Zquic::FrameType::Stream) continue;
      if (frame.streamID != ref.streamID || frame.offset != ref.offset ||
	  frame.length != ref.length || frame.fin != ref.fin ||
	  frame.payload != Zquic::byteSpan(ref.range().buf->data_() + ref.range().offset,
	    unsigned(ref.length))) return false;
      framed = true;
    }
    if (!framed || !retained) return false;
    Base::TxPktRefs refs;
    if (!refs.add(ref)) return false;
    return Base::sendProtShortPkt(
      CIDSel::Peer, Base::txPNLength(Zquic::PktNumSpace::AppData),
      build, ZiSockAddr{}, {}, &refs, true,
      []() {
	static Zi::IOBufAllocator *allocator =
	  ZquicTest::sampleTxAllocator<>();
	return allocator->allocBuf(nullptr, 0);
      },
      [this, &wire, fail](auto buf, ZiSockAddr addr, Zquic::EcnMark::T ecn) {
	return Base::template submitPathPkt<Base::PathTx::Direct>(ZuMv(buf), ZuMv(addr),
	  [&wire, fail](auto packet, ZiSockAddr, Zquic::EcnMark::T) {
	    wire = ZuMv(packet);
	    return !fail;
	  }, ecn);
      });
  }
  bool protectedPathResponse(unsigned &wireBytes) {
    Zquic::PktBuild build;
    Base::TxPktRefs refs;
    if (!Base::buildPathResponse(ZuBSpan{"response"}, build, refs))
      return false;
    return Base::sendProtShortPkt(
      CIDSel::Peer, 1, build, ZiSockAddr{}, {}, &refs, true,
      []() {
	static Zi::IOBufAllocator *allocator =
	  ZquicTest::sampleTxAllocator<>();
	return allocator->allocBuf(nullptr, 0);
      },
      [this, &wireBytes](auto buf, ZiSockAddr addr, Zquic::EcnMark::T ecn) {
	return Base::template submitPathPkt<Base::PathTx::Validation>(ZuMv(buf), ZuMv(addr),
	  [&wireBytes](auto sentBuf, ZiSockAddr, Zquic::EcnMark::T, bool &sent) {
	    wireBytes = sentBuf->length;
	    sent = true;
	    return true;
	  }, ecn);
      });
  }
#if Zquic_DEBUG
  void growActivePath(unsigned size) { Base::forceActivePathMTU(size); }
  bool startPMTUDProbe(unsigned size) {
    return Base::startPMTUDProbe_(size);
  }
  void ackPMTUDProbe(unsigned size) {
    Base::ackPMTUDProbe_(size);
  }
  void losePMTUDProbe(unsigned size) {
    Base::losePMTUDProbe_(size);
  }
#endif
  Zquic::PathDiag pathDiag() const { return Base::pathDiag_(); }
  bool pathValidated() const { return Base::pathValidated_(); }
  uint64_t pathAntiAmp() const {
    return Base::pathAntiAmp_();
  }
  unsigned activePathMaxUDP() const { return Base::activePathMaxUDP_(); }
  Zquic::LinkDiag diag() const { return Base::diag_(); }
  static constexpr unsigned suspiciousStreamThreshold() {
    return Base::SuspiciousStreamThreshold;
  }
  unsigned congestionAllowance() const { return Base::congestionAllowance_(); }
  uint64_t pendingRetx(Zquic::PktNumSpace::T space) const {
    return Base::txPackets_(space).retransmitPending();
  }
  uint64_t sentPacketCount(Zquic::PktNumSpace::T space) const {
    return Base::txPackets_(space).count();
  }
  uint64_t packetBytes(Zquic::PktNumSpace::T space) const {
    return Base::txPackets_(space).bytesInFlight();
  }
  bool ecnDisabled() const { return Base::ecnDisabled_(); }
  void enableECN() { Base::setEcnDisabled_(false); }
  bool ackValid(
    Zquic::PktNumSpace::T level, uint64_t first, uint64_t largest) const {
    Base::AckSnapshot ack;
    ack.level = level;
    new (ack.ranges.push()) Zquic::AckRange{largest, first};
    return Base::ackFrameValidTx(ack);
  }
  bool installOneRTT(
    const Zquic::TrafficSecret &rx, const Zquic::TrafficSecret &tx,
    const Zquic::CxnID &localCID) {
    return Base::installAppDataKeys_(rx, tx, localCID);
  }
#if Zquic_DEBUG
  void discardPeerKeys() { Base::discardPeerKeys_(); }
#endif
	  bool installZeroRTTTx(const Zquic::TrafficSecret &tx) {
	    return Base::txInstallKeySecret(Zquic::PktKeyLevel::ZeroRTT, tx);
	  }
	  bool installZeroRTTRx(const Zquic::TrafficSecret &rx) {
	    return Base::rxInstallKeySecret(Zquic::PktKeyLevel::ZeroRTT, rx);
	  }
	  Zquic::LinkEarlyState::T rxEarlyState() const {
	    return Base::rxEarlyDataState();
	  }
	  Zquic::LinkEarlyState::T txEarlyState() const {
	    return Base::txEarlyDataState();
	  }
	  bool acceptZeroRTTRx() { return Base::acceptEarlyDataRx(); }
	  bool acceptZeroRTTTx() { return Base::acceptEarlyDataTx(); }
	  bool rxOneRTTSeen() const { return Base::rxOneRTTSeen_(); }
	  bool flushEarlyStreamRefs(Zquic::SentFrameRef *refs, unsigned capacity) {
    unsigned n = 0;
    bool ok = Base::flushEarlyStreams(
      ZiSockAddr{},
      [this, &n, refs, capacity](Zquic::PktBuild &build, ZiSockAddr,
	  const Base::TxPktRefs &r) {
	n = r.count();
	for (unsigned i = 0; i < n && i < capacity; ++i) refs[i] = r[i];
	bool sent = Base::recordProtPktTx(
	  Zquic::PktNumSpace::AppData, sentPkts, build.bytes(), {}, &r, true,
	  false, 0, Zquic::PktNumSpace::N, 0, Zquic::PktType::ZeroRTT);
	if (sent) ++sentPkts;
	return sent;
      });
    return ok ? n : 0;
  }
  unsigned rejectZeroRTT() {
    return Base::rejectZeroRTTTx(Zquic::ZeroRTTReason::TLSRejected);
  }
  bool canTxZeroRTT() const { return Base::canTxZeroRTT_(); }
  bool tryRecovery() {
    return Base::template retransmitFrames<false>(false, 2, Zquic::PktNumSpace::N,
      [](Zquic::PktNumSpace::T, Zquic::PktBuild &, const Zquic::SentFrameRef &) {
	return true;
      }, [] { return false; });
  }
  bool establishAfterEarlyData(const Zquic::TrafficSecret &secret) {
    if (!Base::startHandshake() || !Base::txInstallSecret(Zquic::PktNumSpace::AppData, secret))
      return false;
    Base::establish_();
    return Base::establishedTx();
  }
  bool sendZeroRTTProbe(ZmRef<ZiIOBuf> &sent, bool includeAck = false) {
    uint8_t ping[1];
    int n = Zquic::FrameCodec::writePing(ping, sizeof(ping));
    if (n != 1) return false;
    Zquic::PktBuild payload;
    if (includeAck && (!writePendingAck(payload) || !payload.ack(Zquic::PktNumSpace::AppData)))
      return false;
    if (!payload.add(Zquic::byteSpan(ping, unsigned(n)))) return false;
    return Base::template sendProtLongPkt<Zquic::PktType::ZeroRTT>(
      Base::CIDSel::Peer, Base::CIDSel::Local,
      Base::txPNLength(Zquic::PktNumSpace::AppData),
      payload, ZiSockAddr{}, Zquic::byteSpan(ping, unsigned(n)), nullptr, true,
      []() { return ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleTxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr); },
      [&sent](auto buf, ZiSockAddr) {
	// Model the wire boundary with the receiver's concrete packet metadata.
	static Zi::IOBufAllocator *allocator =
	  ZquicTest::sampleRxAllocator<>();
	sent = allocator->allocBuf();
	sent->append(buf->cspan());
	return true;
      });
  }
	  bool receiveShort(ZmRef<ZiIOBuf> buf, bool *qlogSeen = nullptr) {
    if (!buf) return false;
    ZmRef<Zquic::RxPkt> d{ZuMv(buf)};
    return Base::rxProtShortPkt(
      d, 0, d->length,
      [this, qlogSeen](
	  Zquic::PktNumSpace::T level, uint64_t pn, ZuBSpan frames,
		  ZiSockAddr addr, const ZmRef<Zquic::RxPkt> &packetBuf,
		  Base::RxAckMeta &ack, auto *qlog) {
	if (qlogSeen) *qlogSeen = qlog != nullptr;
	return Base::consumeProtFrames(
	  level, pn, frames, ZuMv(addr), packetBuf, ack, qlog,
	  [](size_t, ZuBSpan, ZiSockAddr) { return true; },
	  [](Zquic::PktNumSpace::T, const Zquic::Frame &, ZiSockAddr) {
	    return true;
	  });
	      });
	  }
  bool receiveLong(ZmRef<ZiIOBuf> buf) {
	    if (!buf) return false;
	    ZmRef<Zquic::RxPkt> d{ZuMv(buf)};
	    Zquic::LongHdr h;
	    if (Zquic::Pkt::parseLong(d->cspan(), h) < 0) return false;
	    return Base::receiveProtLongPkt(
	      Base::InitialKeyDir::Server, d, 0, d->length, h,
	      [](const Zquic::LongHdr &, const ZmRef<Zquic::RxPkt> &) { return true; },
	      [this](
		  Zquic::PktNumSpace::T level, uint64_t pn, ZuBSpan frames,
		  ZiSockAddr addr, const ZmRef<Zquic::RxPkt> &packetBuf,
		  Base::RxAckMeta &ack, auto *qlog, bool earlyData) {
		return Base::consumeProtFrames(
		  level, pn, frames, ZuMv(addr), packetBuf, ack, qlog,
		  [](size_t, ZuBSpan, ZiSockAddr) { return true; },
		  [](Zquic::PktNumSpace::T, const Zquic::Frame &, ZiSockAddr) {
		    return true;
		  },
		  earlyData);
	      });
	  }
  void flushTx_() {
    ++txFlushQueued;
    if (service) {
      service->valid &= app()->mx()->invoked(app()->txThread());
      service->note('N');
      fillCwnd(); // continuously writable ordinary producer consumes credit
    }
  }
  void flushTx_(ZiSockAddr) { ++txFlushQueued; }
  void queueTxFlush() { ++txFlushQueued; }
  void queueTxFlush(ZiSockAddr) { ++txFlushQueued; }
  void ptoTimer() { ++ptos; }
  void queueRetransmit() {
    ++retransmits;
    if (service) {
      ++service->queued;
      app()->txRun([this]() { retransmit_(); });
    }
  }
  bool retransmit_(
    bool pto = false, unsigned maxPackets = 2,
    Zquic::PktNumSpace::T onlySpace = Zquic::PktNumSpace::N) {
    ++retransmits;
    ++retransmitCalls;
    if (coalesceRecover)
      return Base::template retransmitFrames<false>(pto, maxPackets, onlySpace,
	[this](Zquic::PktNumSpace::T level, Zquic::PktBuild &build,
	    const Zquic::SentFrameRef &ref) {
	  return level == Zquic::PktNumSpace::Handshake &&
	    sendHandshakePkt(build, {}, {}, &ref, true);
	}, [] { return false; });
    if (pto && probeSpaces) {
      Zquic::PktNumSpace::T level;
      Zquic::SentFrameRef ref;
      unsigned sent = 0;
      while (sent < maxPackets &&
	  Base::nextRetransmit_(level, ref, onlySpace)) {
	Zquic::PktBuild build;
	if (ref.kind == Zquic::SentFrameKind::Crypto &&
	    !Base::buildRetxCrypto(level, build, ref))
	  continue;
	if (rejectProbe || level == rejectProbeSpace) {
	  if (recordRejectedProbe && !rejectedProbeRecords) {
	    uint64_t pn = sentPkts;
	    if (recordProbePkt(level, build.bytes(), ref)) {
	      Base::discardProtPktTx(level, pn, build.bytes(), true);
	      ++rejectedProbeRecords;
	    }
	  }
	  Base::requeueRetransmit_(level, ref);
	  break;
	}
	if (!recordProbePkt(level, build.bytes(), ref)) {
	  Base::requeueRetransmit_(level, ref);
	  break;
	}
	++probeSpaces[level];
	++sent;
      }
      return sent;
    }
    if (!service) return false;
    service->valid &= app()->mx()->invoked(app()->txThread());
    Zquic::PktNumSpace::T level;
    Zquic::SentFrameRef ref;
    if (!Base::nextRetransmit_(level, ref)) return false;
    if (!pto && !Base::congestionAllowance_()) {
      ++service->blocked;
      Base::requeueRetransmit_(level, ref);
      return false;
    }
    service->valid &= ref.kind == Zquic::SentFrameKind::Stream &&
      ref.range().buf.ptr() == service->origin && ref.length == 8 &&
      !memcmp(ref.range().buf->data_() + ref.range().offset, "retained", 8);
    service->note('R');
    service->recoveredPN = sentPkts;
    recordSentPkt(level, sentPkts++, 100, ref, true);
    ++service->recovered;
    return true;
  }
  ZiSockAddr outputLocal() const {
    return directPassive ? Base::validatingLocal() : ZiSockAddr{};
  }
  bool sendPassiveMigChal() {
    if (!directPassive) return false;
    Zquic::PktBuild build;
    Base::TxPktRefs refs;
    Zquic::ControlFrame frame;
    if (!Base::buildPassiveMigChal(build, refs, frame)) return false;
    passiveRemote = Base::validatingRemote();
    if (!Base::txPath(passiveRemote).reserveSend(44)) return false;
    passiveData = frame.payload;
    recordSentPkt(Zquic::PktNumSpace::AppData, sentPkts++, 44, refs, true);
    Base::passiveMigChalSent(frame);
    ++passiveSends;
    return true;
  }
};

static ZmRef<TestLink> testLink(App *app, bool isServer = false)
{
  ZmRef<TestLink> link = new TestLink{app, isServer};
  link->resetRuntimeForTest();
  return link;
}

static bool trafficSecret(
  Zquic::TrafficSecret &secret, uint8_t seed)
{
  uint8_t bytes[32];
  for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = seed + i;
  return Zquic::PktProt::deriveSecret(
    secret, &Ztls_::opensslAes128gcmsha256, Zquic::byteSpan(bytes, sizeof(bytes)));
}

#if Zquic_DEBUG
static ZmRef<ZiIOBuf> shortPing(
  const Zquic::CxnID &dcid, const Zquic::TrafficSecret &secret,
  uint64_t pn, bool keyPhase)
{
  Zquic::PktProtState tx;
  if (!tx.init(secret, Zquic::PktNumSpace::AppData, true)) return {};
  ZmRef<ZiIOBuf> buf = ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleRxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr);
  if (ZuUnlikely(!buf)) return {};
  enum { PNLength = 2 };
  int h = Zquic::Pkt::writeShort(
    buf->data_(), buf->size, dcid, pn, PNLength, keyPhase);
  if (h < 0) return {};
  unsigned pnOffset = unsigned(h) - PNLength;
  uint8_t payload[32] = {};
  if (Zquic::FrameCodec::writePing(payload, sizeof(payload)) != 1)
    return {};
  int n = Zquic::PktProt::protectShort(
    buf->data_(), buf->size, tx, pn,
    Zquic::byteSpan(buf->data_(), unsigned(h)), Zquic::byteSpan(payload, sizeof(payload)),
    pnOffset, PNLength);
  if (n < 0) return {};
  buf->skip = 0;
  buf->length = unsigned(n);
  return buf;
}

static ZmRef<ZiIOBuf> zeroRTTLongHdr(uint64_t pn)
{
  ZmRef<ZiIOBuf> buf = ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleRxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr);
  if (ZuUnlikely(!buf)) return {};
  Zquic::CxnID dcid{"server01"};
  Zquic::CxnID scid{"client01"};
  enum { PNLength = 2 };
  int h = Zquic::Pkt::writeLong(
    buf->data_(), buf->size, Zquic::PktType::ZeroRTT, dcid, scid, 8, PNLength);
  if (h < 0 ||
      Zquic::PktNumber::encode(
	buf->data_() + h, buf->size - unsigned(h), pn, PNLength) != PNLength)
    return {};
  buf->skip = 0;
  buf->length = unsigned(h + PNLength);
  return buf;
}
#endif

static bool parseFrame(const uint8_t *b, int n, Zquic::Frame &frame)
{
  unsigned used = 0;
  return n > 0 && !Zquic::FrameCodec::parse(
    ZuBSpan{b, unsigned(n)}, frame, used) &&
    used == unsigned(n);
}

static ZmRef<ZiIOBuf> streamPkt(
  uint64_t id, uint64_t offset, ZuBSpan payload, bool fin,
  Zquic::Frame &frame, unsigned &used)
{
  ZmRef<ZiIOBuf> packet = ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleRxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr);
  if (ZuUnlikely(!packet)) return nullptr;
  int n = Zquic::FrameCodec::writeStream(
    packet->data_(), packet->size, id, offset, payload, fin);
  if (n <= 0) return nullptr;
  packet->skip = 0;
  packet->length = unsigned(n);
  if (Zquic::FrameCodec::parse(
      ZuBSpan{packet->data(), packet->length}, frame, used) ||
      used != packet->length)
    return nullptr;
  return packet;
}

static bool consumeExact(Zquic::RxStream &rx, unsigned n, ZuBSpan expected)
{
  unsigned remaining = n;
  bool called = false;
  bool ok = false;
  int64_t consumed = rx.consume(
    [&remaining](ZuSpan<uint8_t> span) -> int64_t {
      if (remaining > span.length()) {
	remaining -= span.length();
	return 0;
      }
      return remaining;
    },
    [&called, &ok, &expected](ZuSpan<uint8_t> span) {
      called = true;
      ok = span.length() == expected.length() &&
	!memcmp(span.data(), expected.data(), expected.length());
    });
  return consumed == n && called && ok;
}

#if Zquic_DEBUG
static ZiIP testIPv4(uint32_t n)
{
  in_addr addr;
  addr.s_addr = htonl(n);
  return ZiIP{addr};
}

static Zi::Path testPath(ZuCSpan name)
{
  return ZiFile::append(qlogDir, name);
}

static ZtString<> readFile(const Zi::Path &path)
{
  ZtString<> data;
  ZiFile file{path, ZiFile::ReadOnly | ZiFile::GC};
  if (!file) return data;
  auto size = file.size();
  if (size <= 0 || size > (1<<20)) return data;
  data.length(unsigned(size));
  int n = file.read(data.data(), data.length());
  if (n <= 0)
    data.length(0);
  else
    data.length(unsigned(n));
  return data;
}

static unsigned parseJSONSeq(ZuCSpan data)
{
  unsigned n = 0;
  unsigned i = 0, l = data.length();
  while (i < l) {
    ZuCSpan rest{data.data() + i, l - i};
    if (!rest.match<"\x1e">()) return 0;
    ++i;
    unsigned start = i;
    while (i < l && data[i] != '\n') ++i;
    if (i >= l) return 0;
    ZtString<> json;
    json << ZuCSpan{data.data() + start, i - start};
    auto scan = ZfJSON::scan(json);
    if (scan.p<0>() != json.length()) return 0;
    ++n;
    ++i;
  }
  return n;
}
#endif

void testStreamIDs()
{
  ZuTestScope(testStreamIDs);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  auto c0 = client->stream(Zquic::StreamType::Duplex);
  auto c1 = client->stream(Zquic::StreamType::Simplex);
  ZuCHECK(c0->id() == 0 && c1->id() == 2, "client stream IDs mismatch");

  ZmRef<TestLink> server = testLink(&app, true);
  auto s0 = server->stream(Zquic::StreamType::Duplex);
  auto s1 = server->stream(Zquic::StreamType::Simplex);
  ZuCHECK(s0->id() == 1 && s1->id() == 3, "server stream IDs mismatch");
  ZuCHECK(server->findStream(1) == s0, "stream table lookup failed");
}

void testStreamFrameDelivery()
{
  ZuTestScope(testStreamFrameDelivery);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  auto stream = client->stream(Zquic::StreamType::Duplex);

  Zquic::Frame frame;
  unsigned used = 0;
  auto packet = streamPkt(stream->id(), 0, "hello", false, frame, used);
  ZuCHECK(packet, "STREAM frame setup failed");

  Zquic::BufDiag diag;
  ZuCHECK(stream->processFrame(frame, packet, &diag) == 0 &&
      stream->processed == 1 &&
      stream->rxBytes() == 5,
    "STREAM frame delivery mismatch");

  auto &rx = stream->rxStream();
  ZuCHECK(consumeExact(rx, 5, "hello"),
    "STREAM payload was not queued for receive");
  ZuCHECK(rx.empty(), "STREAM receive queue consume failed");

  packet = streamPkt(stream->id(), 5, {}, true, frame, used);
  ZuCHECK(packet, "STREAM FIN frame setup failed");
  ZuCHECK(stream->processFrame(frame, packet, &diag) == 0 &&
      stream->finReceived() && stream->rxComplete() &&
      stream->finalSize() == 5,
    "STREAM FIN delivery mismatch");

  packet = streamPkt(stream->id(), 5, "!", true, frame, used);
  ZuCHECK(packet,
    "conflicting STREAM FIN setup failed");
  ZuCHECK(!stream->receiveFrame(frame, packet, &diag),
    "conflicting final-size STREAM was accepted");

  packet = streamPkt(stream->id() + 4, 0, "x", false, frame, used);
  ZuCHECK(packet,
    "wrong-ID STREAM setup failed");
  ZuCHECK(!stream->receiveFrame(frame, packet, &diag),
    "wrong-ID STREAM was accepted");
}

void contiguousRxDifferential()
{
  ZuTestScope(contiguousRxDifferential);
  App app;
  auto fastLink = testLink(&app);
  auto generalLink = testLink(&app);
  auto fast = fastLink->stream(Zquic::StreamType::Duplex);
  auto general = generalLink->stream(Zquic::StreamType::Duplex);
  Zquic::ReceiveFlow fastFlow{32, 32}, generalFlow{32, 32};
  Zquic::FlowCredit fastCredit{32}, generalCredit{32};
  struct Input {
    uint64_t offset;
    ZuBSpan payload;
    bool fin;
    bool accepted;
  };
  Input inputs[] = {
    {0, "abc", false, true}, {3, "def", false, true},
    {9, "jkl", false, true}, {6, "ghi", false, true},
    {4, "efghi", false, true}, {0, "abc", false, true},
    {12, {}, false, true}, {12, "mn", true, true},
    {14, {}, true, true}, {14, "o", false, false}
  };
  for (const auto &input : inputs) {
    Zquic::Frame frame;
    unsigned used = 0;
    auto packet = streamPkt(
      fast->id(), input.offset, input.payload, input.fin, frame, used);
    ZuCheck(bool(packet));
    bool a = fast->receiveSelected<true>(frame, &fastFlow, &fastCredit, packet);
    bool b = general->receiveSelected<false>(frame, &generalFlow, &generalCredit, packet);
    ZuCheck(a == input.accepted && b == a);
    ZuCheck(fast->rxAdmitted() == general->rxAdmitted());
    ZuCheck(fast->rxBytes() == general->rxBytes());
    ZuCheck(fast->rxRetired() == general->rxRetired());
    ZuCheck(fast->rxPending() == general->rxPending());
    ZuCheck(fast->rxQueued() == general->rxQueued());
    ZuCheck(fast->rxCreditUsed() == general->rxCreditUsed());
    ZuCheck(fastFlow.dataUsed() == generalFlow.dataUsed());
    ZuCheck(fastFlow.streamUsed() == generalFlow.streamUsed());
    ZuCheck(fastCredit.used() == generalCredit.used());
    ZuCheck(fastFlow.error() == generalFlow.error());
    ZuCheck(fast->finReceived() == general->finReceived());
  }
  // Input remained held by both application queues throughout the fast cases.
  // Original packet references have gone out of scope before consuming slices.
  for (auto stream : {fast, general}) {
    ZuCheck(stream->rxAdmitted() == 14 && stream->rxComplete());
    for (auto payload : {"abc", "def", "ghi", "jkl", "mn"})
      ZuCheck(consumeExact(stream->rxStream(), strlen(payload), payload));
    ZuCheck(stream->rxStream().empty());
  }
  for (unsigned limit : {0U, 2U, 3U}) {
    auto a = fastLink->stream(Zquic::StreamType::Duplex);
    auto b = generalLink->stream(Zquic::StreamType::Duplex);
    Zquic::ReceiveFlow af{limit, limit}, bf{limit, limit};
    Zquic::Frame frame;
    unsigned used = 0;
    auto packet = streamPkt(a->id(), 0, "abc", false, frame, used);
    bool ar = a->receiveSelected<true>(frame, &af, nullptr, packet);
    bool br = b->receiveSelected<false>(frame, &bf, nullptr, packet);
    ZuCheck(ar == br && ar == (limit == 3));
    ZuCheck(af.dataUsed() == bf.dataUsed() && af.error() == bf.error());
    ZuCheck(a->rxAdmitted() == b->rxAdmitted());
  }

  // Both streams retain slices of one packet while receive delivery is queued.
  // The first frame is fast-path eligible even with ZmPQRx's queuing flag set.
  struct Pair {
    ZmRef<TestStream> fast;
    ZmRef<TestStream> general;
  };
  Pair pairs[] = {
    {fastLink->stream(Zquic::StreamType::Duplex),
      generalLink->stream(Zquic::StreamType::Duplex)},
    {fastLink->stream(Zquic::StreamType::Duplex),
      generalLink->stream(Zquic::StreamType::Duplex)}
  };
  for (auto &pair : pairs) {
    pair.fast->startQueuing();
    pair.general->startQueuing();
  }
  Zquic::Frame frame;
  unsigned used = 0;
  auto packet = streamPkt(pairs[0].fast->id(), 0, "abc", false, frame, used);
  ZuCheck(bool(packet));
  if (!packet) return;
  int n = Zquic::FrameCodec::writeStream(
    packet->data_() + packet->length, packet->size - packet->length,
    pairs[1].fast->id(), 0, "def", false);
  ZuCheck(n > 0);
  if (n <= 0) return;
  packet->length += unsigned(n);
  Zquic::ReceiveFlow af{8, 8}, bf{8, 8};
  Zquic::FlowCredit ac{8}, bc{8};
  unsigned offset = 0;
  for (auto &pair : pairs) {
    int result = Zquic::FrameCodec::parse(
      ZuBSpan{packet->data() + offset, packet->length - offset}, frame, used);
    ZuCheck(!result && used && frame.streamID == uint64_t(pair.fast->id()));
    if (result || !used) return;
    offset += used;
    ZuCheck(pair.fast->receiveSelected<true>(frame, &af, &ac, packet));
    ZuCheck(pair.general->receiveSelected<false>(frame, &bf, &bc, packet));
    ZuCheck(pair.fast->rxPending() == 1 && pair.general->rxPending() == 1);
    ZuCheck(!pair.fast->rxBytes() && !pair.general->rxBytes());
    ZuCheck(pair.fast->rxAdmitted() == pair.general->rxAdmitted());
    ZuCheck(ac.used() == bc.used() && af.dataUsed() == bf.dataUsed());
  }
  ZuCheck(offset == packet->length && ac.used() == 6);
  packet = nullptr;
  for (unsigned i = 0; i < 2; ++i) {
    auto &pair = pairs[i];
    for (auto stream : {pair.fast, pair.general}) {
      stream->stopQueuing(0);
      ZuCheck(!stream->rxPending() && stream->rxBytes() == 3);
      ZuCheck(consumeExact(stream->rxStream(), 3, i ? "def" : "abc"));
      ZuCheck(stream->retireRx_(3) && stream->rxRetired() == 3);
      Zquic::Frame reset;
      reset.type = Zquic::FrameType::ResetStream;
      reset.streamID = stream->id();
      reset.length = 3;
      reset.errorCode = 42;
      ZuCheck(stream->receiveReset(reset) && stream->resetReceived());
      stream->closeRx();
      ZuCheck(!stream->rxPending() && !stream->rxQueued());
    }
    packet = streamPkt(pair.fast->id(), 3, "x", false, frame, used);
    ZuCheck(!pair.fast->receiveSelected<true>(frame, &af, &ac, packet));
    ZuCheck(!pair.general->receiveSelected<false>(frame, &bf, &bc, packet));
    ZuCheck(pair.fast->rxError() == pair.general->rxError());
    ZuCheck(pair.fast->rxAppError() == 42 && pair.general->rxAppError() == 42);
    ZuCheck(ac.used() == bc.used() && pair.fast->rxAdmitted() == 3 &&
      pair.general->rxAdmitted() == 3);
  }
}

void testStreamRxSliceDelivery()
{
  ZuTestScope(testStreamRxSliceDelivery);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  auto stream = client->stream(Zquic::StreamType::Duplex);

  ZmRef<ZiIOBuf> packet = ([](void *owner) {
      static Zi::IOBufAllocator *allocator =
	ZquicTest::sampleRxAllocator<>();
      return allocator->allocBuf(owner, 0);
    })(nullptr);
  ZuCHECK(bool(packet), "packet buffer allocation failed");
  if (!packet) return;
  int n = Zquic::FrameCodec::writeStream(
    packet->data_(), packet->size, stream->id(), 0, "slice", false);
  ZuCHECK(n > 0, "packet-backed STREAM frame write failed");
  packet->skip = 0;
  packet->length = unsigned(n);

  Zquic::Frame frame;
  unsigned used = 0;
  ZuCHECK(!Zquic::FrameCodec::parse(
      ZuBSpan{packet->data(), packet->length}, frame, used) &&
      used == packet->length,
    "packet-backed STREAM frame parse failed");

  Zquic::BufDiag diag;
  ZuCHECK(stream->processFrame(frame, packet, &diag) == 0 &&
      stream->processed == 1 &&
      stream->rxBytes() == 5,
    "packet-backed STREAM slice mismatch");
  packet = nullptr;

  auto &rx = stream->rxStream();
  ZuCHECK(consumeExact(rx, 5, "slice"),
    "packet-backed STREAM slice payload mismatch");
  ZuCHECK(rx.empty(), "packet-backed STREAM slice consume failed");
}

void testOutOfOrderStreamDelivery()
{
  ZuTestScope(testOutOfOrderStreamDelivery);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  auto stream = client->stream(Zquic::StreamType::Duplex);

  Zquic::Frame frame;
  unsigned used = 0;
  Zquic::BufDiag diag;

  auto packet = streamPkt(stream->id(), 5, "world", false, frame, used);
  ZuCHECK(packet,
    "out-of-order STREAM setup failed");
  ZuCHECK(stream->processFrame(frame, packet, &diag) == 0 &&
      stream->processed == 1 &&
      !stream->rxBytes() &&
      stream->rxPending() == 1 &&
      !stream->rxQueued(),
    "out-of-order STREAM pending state mismatch");
  ZuCHECK(stream->processFrame(frame, packet, &diag) == 0 &&
      stream->rxPending() == 1,
    "duplicate pending STREAM copied or queued again");

  packet = streamPkt(stream->id(), 0, "hello", false, frame, used);
  ZuCHECK(packet,
    "gap-filling STREAM setup failed");
  ZuCHECK(stream->processFrame(frame, packet, &diag) == 0 &&
      stream->rxBytes() == 10 &&
      !stream->rxPending() &&
      stream->rxQueued() == 2,
    "gap-filling STREAM did not drain pending data");

  auto &rx = stream->rxStream();
  ZuCHECK(consumeExact(rx, 5, "hello"),
    "first reordered STREAM payload mismatch");
  ZuCHECK(consumeExact(rx, 5, "world"),
    "second reordered STREAM payload mismatch");
  ZuCHECK(rx.empty(), "second reordered STREAM consume failed");

  auto split = client->stream(Zquic::StreamType::Duplex);
  diag = {};
  packet = streamPkt(split->id(), 5, "world", false, frame, used);
  ZuCHECK(packet,
    "split pending STREAM setup failed");
  ZuCHECK(split->processFrame(frame, packet, &diag) == 0 &&
      split->rxPending() == 1 &&
      !split->rxQueued(),
    "split pending STREAM state mismatch");

  packet = streamPkt(split->id(), 0, "helloworldtails", false, frame, used);
  ZuCHECK(packet,
    "interior-overlap STREAM setup failed");
  ZuCHECK(split->processFrame(frame, packet, &diag) == 0 &&
      split->rxBytes() == 15 &&
      !split->rxPending() &&
      split->rxQueued() == 3,
    "interior-overlap STREAM did not copy only novel spans");

  auto &splitRx = split->rxStream();
  ZuCHECK(consumeExact(splitRx, 5, "hello"),
    "split first STREAM payload mismatch");
  ZuCHECK(consumeExact(splitRx, 5, "world"),
    "split second STREAM payload mismatch");
  ZuCHECK(consumeExact(splitRx, 5, "tails"),
    "split third STREAM payload mismatch");
  ZuCHECK(splitRx.empty(), "split STREAM consume failed");
}

void testRxRetirement()
{
  ZuTestScope(testRxRetirement);

  App app;
  Zquic::Frame frame;
  unsigned used = 0;

  ZmRef<TestLink> stalled = testLink(&app, true);
  stalled->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  auto packet = streamPkt(0, 0, "abc", false, frame, used);
  ZuCHECK(packet && stalled->receiveFrame(frame, packet) == 0,
    "stalled receive retirement setup failed");
  auto stream = stalled->findStream(0);
  ZuCHECK(stream && stream->rxStream().length() == 3 &&
      stream->rxRetirable() == 3 && !stream->rxRetired() &&
      stalled->rxDataCreditUsed() == 3 && !stalled->rxDataRetired(),
    "native delivery returned QUIC receive credit prematurely");

  stream->rxStream().advance(3);
  ZuCHECK(!stream->rxStream() && stream->rxRetirable() == 3 &&
      !stream->rxRetired() && !stalled->rxDataRetired(),
    "native queue removal returned QUIC receive credit implicitly");
  ZuCHECK(stream->retireRx(2) && stream->rxRetired() == 2 &&
      stalled->rxDataRetired() == 2 &&
      !stream->retireRx(2) && stream->retireRx(1) &&
      stream->rxRetired() == 3 && stalled->rxDataRetired() == 3,
    "explicit QUIC receive retirement was not exact");

  {
    App small{Zquic::MinUDPPayload, 8};
    auto credit = testLink(&small, true);
    credit->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
    packet = streamPkt(0, 0, "abcdef", false, frame, used);
    ZuCHECK(packet && credit->receiveFrame(frame, packet) == 0,
      "small-window receive retirement setup failed");
    auto receiver = credit->findStream(0);
    unsigned queued = credit->txFlushQueued;
    ZuCHECK(receiver && receiver->retireRx(6) &&
	credit->rxDataCreditLimit() == 14 && receiver->rxCreditLimit() == 14 &&
	credit->txFlushQueued == queued + 2,
      "retired bytes schedule connection and stream credit flushes without application writes");
  }

  ZmRef<TestLink> reset = testLink(&app, true);
  reset->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  packet = streamPkt(0, 3, "de", false, frame, used);
  ZuCHECK(packet && reset->receiveFrame(frame, packet) == 0,
    "out-of-order receive retirement setup failed");
  stream = reset->findStream(0);
  ZuCHECK(stream && stream->rxAdmitted() == 2 && !stream->rxBytes() &&
      !stream->rxRetirable() && !stream->retireRx(1) &&
      reset->rxDataCreditUsed() == 2 && !reset->rxDataRetired(),
    "out-of-order QUIC bytes became retirable across a gap");

  uint8_t b[32];
  int n = Zquic::FrameCodec::writeResetStream(
    b, sizeof(b), 0, 7, 5);
  ZuCHECK(n > 0 && !Zquic::FrameCodec::parse(
      ZuBSpan{b, unsigned(n)}, frame, used) &&
      reset->receiveFrame(frame) == 0 &&
      stream->resetReceived() && stream->finalSize() == 5 &&
      stream->rxRetired() == 5 && reset->rxDataCreditUsed() == 5 &&
      reset->rxDataRetired() == 5,
    "RESET_STREAM did not admit and retire its exact final-size gap");
}

void testStreamTxRetention()
{
  ZuTestScope(testStreamTxRetention);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  auto stream = client->stream(Zquic::StreamType::Duplex);

  {
    auto tx = stream->txStream_();
    tx << "abc" << Zi::flush();
    tx << "def" << Zi::flush();
  }
  stream->fin();

  ZuCHECK(stream->txBytes() == 6 &&
      stream->txBufferedBytes() == 6 &&
      stream->txRangeCount() == 2 &&
      stream->finSent() &&
      !stream->finReady() &&
      !stream->finDequeued(),
    "stream Tx retention counters mismatch");

  uint64_t finOffset = ~uint64_t{0};
  ZuCHECK(!stream->dequeueFin(finOffset),
    "FIN dequeued before retained data drained");

  Zquic::TxRange range;
  ZuCHECK(stream->txRange(0, range) &&
      range.buf && !range.offset && range.length == 3 &&
      !range.streamOffset &&
      !memcmp(range.buf->data_() + range.offset, "abc", 3),
    "first retained Tx range mismatch");
  ZuCHECK(stream->dequeueTxRange(range) &&
      range.length == 3 &&
      !range.streamOffset &&
      !memcmp(range.buf->data_() + range.offset, "abc", 3) &&
      stream->txBufferedBytes() == 3 &&
      stream->txRangeCount() == 1,
    "first Tx range dequeue mismatch");
  ZuCHECK(stream->dequeueTxRange(range) &&
      range.length == 3 &&
      range.streamOffset == 3 &&
      !memcmp(range.buf->data_() + range.offset, "def", 3) &&
      !stream->txBufferedBytes() &&
      !stream->txRangeCount() &&
      stream->finReady(),
    "second Tx range dequeue mismatch");
  ZuCHECK(stream->dequeueFin(finOffset) &&
      finOffset == 6 &&
      stream->finDequeued() &&
      !stream->finReady(),
    "FIN dequeue state mismatch");
  ZuCHECK(!stream->dequeueFin(finOffset),
    "FIN dequeued more than once");
  ZuCHECK(!stream->dequeueTxRange(range),
    "empty Tx range dequeue succeeded");
}

void testStreamTxRetainedBuffers()
{
  ZuTestScope(testStreamTxRetainedBuffers);

  App app;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  auto tx = stream->txStream_();
  auto backing = tx.allocBuf(7);
  backing->append(ZuBSpan{"A-gap-BC"});
  auto original = backing->data();
  ZmRef<ZiIOBuf> first = new Zquic::StreamRxPQueue::Node{
    backing, original, 1, app.streamRxAllocator(), nullptr, 0};
  ZmRef<ZiIOBuf> second = new Zquic::StreamRxPQueue::Node{
    backing, original + 6, 2, app.streamRxAllocator(), nullptr, 0};
  auto firstView = first.ptr(), secondView = second.ptr();
  ZuCHECK(tx.appendBuf(ZuMv(first)) && tx.appendBuf(ZuMv(second)) &&
      !first && !second,
    "QUIC narrowed buffer ownership transfer failed");
  tx << "D" << Zi::Flush{};
  ZuCHECK(stream->txBytes() == 4 && stream->txRangeCount() == 3,
    "QUIC owned buffer and ordinary node stream offsets mismatch");
  Zquic::TxRange selected;
  Zquic::TxRange consumed;
  ZuCHECK(stream->txRange(0, selected) && selected.buf.ptr() == firstView &&
      selected.buf->data_() + selected.offset == original && selected.length == 1 &&
      stream->commitTxRange(consumed, selected, 1),
    "QUIC first narrowed buffer lost original backing");
  ZuCHECK(stream->txRange(0, selected) && selected.buf.ptr() == secondView &&
      selected.buf->data_() + selected.offset == original + 6 && selected.streamOffset == 1 &&
      stream->commitTxRange(consumed, selected, 1) &&
      stream->txRange(0, selected) && selected.buf->data_() + selected.offset == original + 7 &&
      selected.length == 1 && selected.streamOffset == 2,
    "QUIC partial buffer consumption copied or lost positions");
  ZuCHECK(backing->length == 8 && backing->skip == 7 &&
      !memcmp(backing->data(), "A-gap-BC", 8),
    "QUIC narrowed descriptors must retain original plaintext bytes");
  stream->reset(0);
  ZuCHECK(!stream->txRangeCount() && !stream->txQueueCount(),
    "QUIC reset failed to release mixed range metadata and plaintext nodes");
}

void testStreamTxRegisteredWriter()
{
  ZuTestScopeRT(testStreamTxRegisteredWriter);

  using SmallAlloc = Zquic::StreamTxBufAlloc<32, 128, "Zquic.Test.SmallTx">;
  struct Allocator : public SmallAlloc {
    unsigned calls = 0;
    ZmRef<ZiIOBuf> allocBuf(
      void *owner = nullptr, uint32_t length = 0, uint32_t mps = ~uint32_t(0)) override {
      ++calls;
      return SmallAlloc::allocBuf(owner, length, mps);
    }
  } allocator;
  App app;
  app.testTxAllocator = &allocator;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  {
    auto writer = stream->txStream_();
    writer << "registered" << Zi::Flush{};
    Zquic_CheckRT_1(!writer.failed(), "registered writer flush failed");
  }
  Zquic::TxRange selected, consumed;
  Zquic_CheckRT_1(allocator.calls == 1 && stream->txRangeCount() == 1 &&
      stream->txRange(0, selected) && selected.buf->allocator() == &allocator &&
      !static_cast<Zquic::StreamTxData *>(selected.buf.ptr())->backing &&
      stream->commitTxRange(consumed, selected, 3) &&
      stream->txRange(0, selected) && selected.offset == 3 &&
      selected.length == 7 && selected.buf == consumed.buf && allocator.calls == 1,
    "writer bypassed registered allocator or allocated a separate range owner");
  stream->reset(0);
  auto split = link->stream(Zquic::StreamType::Duplex);
  ZtArray<uint8_t> payload;
  payload.length(allocator.capacity() + 1);
  memset(payload.data(), 'x', payload.length());
  {
    auto writer = split->txStream_();
    writer << ZuBSpan{payload.data(), payload.length()} << Zi::Flush{};
    Zquic_CheckRT_1(!writer.failed() && writer.maxSize() == allocator.size &&
	writer.headRoom() == allocator.headRoom && writer.tailRoom() == allocator.tailRoom,
      "writer did not adopt registered allocation geometry");
  }
  Zquic_CheckRT_1(allocator.calls == 3 && split->txRangeCount() == 2 &&
      split->txBufferedBytes() == payload.length(),
    "small registered allocator did not split writer output at its capacity");
  split->reset(0);
  auto rejectedLink = testLink(&app);
  auto rejected = rejectedLink->stream(Zquic::StreamType::Duplex);
  rejected->txQueueMax(1);
  unsigned calls = allocator.calls;
  Zquic_CheckRT_1(!rejectedLink->send_(rejected,
	ZuBSpan{payload.data(), payload.length()}, true) && allocator.calls == calls &&
      !rejected->finSent() && !rejected->txQueueCount() && !rejected->txRangeCount(),
    "impossible borrowed operation allocated/copied or leaked FIN/admission state");
  app.drainTx();
  rejectedLink->teardown();
  link->teardown();
}

void testStreamTxPendingOperation()
{
  ZuTestScopeRT(testStreamTxPendingOperation);

  App app;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  app.deferredInvoke = true;
  app.txOwner = false;
  uint8_t data[] = {'a', 'b', 'c'};
  Zquic_CheckRT_1(link->send(stream, ZuBSpan{data, sizeof(data)}, true) &&
      stream->txQueueCount() == 1 && !stream->txRangeCount() && !stream->finSent(),
    "pending operation did not reserve exactly one admission");
  memset(data, 'x', sizeof(data));
  auto dispatch = ZuMv(app.pendingInvoke);
  app.txOwner = true;
  dispatch();
  Zquic::TxRange range;
  Zquic_CheckRT_1(stream->txRange(0, range) && stream->finSent() &&
      !memcmp(range.buf->data_() + range.offset, "abc", 3),
    "off-owner borrowed operation did not synchronously acquire ownership");
  stream->reset(0);
  auto reset = link->stream(Zquic::StreamType::Duplex);
  app.txOwner = false;
  Zquic_CheckRT_1(link->send(reset, ZuBSpan{"late"}, true) &&
      reset->txQueueCount() == 1, "pending reset fixture failed admission");
  app.txOwner = true;
  reset->reset(0);
  auto late = ZuMv(app.pendingInvoke);
  late();
  Zquic_CheckRT_1(!reset->txQueueCount() && !reset->txRangeCount() && !reset->finSent(),
    "reset between dispatches installed FIN or retired admission twice");
  auto retiring = testLink(&app);
  auto old = retiring->stream(Zquic::StreamType::Duplex);
  app.txOwner = false;
  Zquic_CheckRT_1(retiring->send(old, ZuBSpan{"retire"}, true) &&
      old->txQueueCount() == 1, "pending retirement fixture failed admission");
  auto oldOperation = ZuMv(app.pendingInvoke);
  app.txOwner = true;
  retiring->teardown();
  auto successor = testLink(&app);
  auto replacement = successor->stream(Zquic::StreamType::Duplex);
  retiring = nullptr;
  oldOperation();
  old->notifyTx();
  Zquic::Frame obsolete;
  unsigned obsoleteLen = 0;
  auto obsoletePkt = streamPkt(old->id(), 0, "old", false, obsolete, obsoleteLen);
  Zquic_CheckRT_1(obsoletePkt && !old->receiveFrame(obsolete, obsoletePkt) &&
      !old->rxPending() && !old->retireRx(1) && old->processRx() < 0,
    "retired stream accepted ingress, credit or delivery after releasing its connection");
  Zquic_CheckRT_1(!old->cxn() && !old->txQueueCount() && !old->txRangeCount() &&
      !old->finSent() && replacement && replacement->id() == old->id() &&
      !replacement->txQueueCount() && !replacement->txRangeCount() &&
      !replacement->finSent(),
    "late retired operation leaked credit or reached a successor stream");
  successor->teardown();
  app.deferredInvoke = false;
}

void testStreamTxSharedViews()
{
  ZuTestScopeRT(testStreamTxSharedViews);

  App app;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  auto backing = app.streamTxAllocator()->allocBuf();
  backing->skip = 7;
  backing->append(ZuBSpan{"abcdef"});
  Zquic_CheckRT_1(link->send_(stream, backing, false) && link->send_(stream, backing, false),
    "shared external backing admission failed");
  Zquic::TxRange selected, consumed;
  Zquic_CheckRT_1(stream->txRange(0, selected) && selected.buf == backing &&
      selected.offset == 7 && selected.length == 6 &&
      stream->commitTxRange(consumed, selected, 2) && consumed.offset == 7 &&
      consumed.length == 2 && stream->txRange(0, selected) &&
      selected.offset == 9 && selected.length == 4 && selected.streamOffset == 2 &&
      stream->commitTxRange(consumed, selected, 4) &&
      stream->txRange(0, selected) && selected.offset == 7 && selected.length == 6 &&
      selected.streamOffset == 6 && backing->skip == 7 && backing->length == 6,
    "independent external admissions shared a mutable cursor");
  stream->reset(0);
  Zquic_CheckRT_1(!stream->txQueueCount() && !stream->txRangeCount() &&
      !memcmp(consumed.buf->data_() + consumed.offset, "cdef", 4),
    "reset changed retained recovery coordinates or leaked admission credit");
}

void testStreamTxOperation()
{
  ZuTestScopeRT(testStreamTxOperation);

  App app;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  ZtArray<uint8_t> bytes;
  bytes.length(app.streamTxAllocator()->capacity() + 17);
  memset(bytes.data(), 0x5a, bytes.length());
  Zquic_CheckRT_1(link->send_(stream, ZuBSpan{bytes.data(), bytes.length()}, true) &&
      stream->finSent() && stream->txRangeCount() == 2 &&
      stream->txQueueCount() == 2 && stream->txBufferedBytes() == bytes.length(),
    "producer operation did not admit all direct buffers and FIN together");
  Zquic::TxRange range;
  unsigned copied = 0;
  while (stream->dequeueTxRange(range)) {
    Zquic_CheckRT_1(range.buf->allocator() == app.streamTxAllocator() &&
	!memcmp(range.buf->data_() + range.offset, bytes.data() + copied, range.length),
      "producer operation bypassed registered plaintext storage");
    copied += range.length;
  }
  Zquic_CheckRT_1(copied == bytes.length() && !stream->txQueueCount() &&
      stream->finReady(), "producer operation lost data or admission credit");
  auto empty = link->stream(Zquic::StreamType::Duplex);
  Zquic_CheckRT_1(link->send_(empty, ZmRef<ZiIOBuf>{}, true) && empty->finReady() &&
      !empty->txQueueCount(), "FIN-only producer operation was not admitted");
  auto emptyOwned = link->stream(Zquic::StreamType::Duplex);
  auto emptyBuf = app.streamTxAllocator()->allocBuf();
  Zquic_CheckRT_1(link->send_(emptyOwned, ZuMv(emptyBuf), true) && emptyOwned->finReady() &&
      !emptyOwned->txQueueCount(), "empty owned buffer did not admit FIN-only operation");
  auto reset = link->stream(Zquic::StreamType::Duplex);
  reset->reset(0);
  Zquic_CheckRT_1(!link->send_(reset, ZuBSpan{"late"}, true) && !reset->finSent() &&
      !reset->txQueueCount() && !reset->txRangeCount(),
    "rejected operation installed FIN or leaked queue credit");
}

void testStreamEmptyVisitBound()
{
  ZuTestScopeRT(testStreamEmptyVisitBound);

  App app;
  auto link = testLink(&app);
  for (unsigned i = 0; i < 70; ++i) {
    // Each scheduled ID needs a distinct intrusive queue node.
    ZmRef<TestStream> stream =
      new TestLink::Streams::Node{ // @z{suppress: allocation_in_loop}
	link.ptr(), int64_t(i) << 2};
    link->scheduleStream(stream);
  }
  unsigned before = link->txFlushQueued;
  Zquic_CheckRT_1(link->scheduledStreams() == 70 && !link->flushControlSends() &&
      link->scheduledStreams() == 6 && link->txFlushQueued == before + 1,
    "empty scheduled streams exceeded the turn bound or lost their continuation");
  Zquic_CheckRT_1(!link->flushControlSends() && !link->scheduledStreams() &&
      link->txFlushQueued == before + 1,
    "empty scheduled continuation failed to drain or reposted indefinitely");
}

void testStreamTxQueueLimit()
{
  ZuTestScope(testStreamTxQueueLimit);

  enum { NoCallback, KeepOpen, Close };
  for (int policy : {NoCallback, KeepOpen, Close}) {
    App app;
    ZmRef<TestLink> link = testLink(&app);
    auto stream = link->stream(Zquic::StreamType::Duplex);
    stream->txQueueMax(1);
    unsigned errors = 0;
    if (policy != NoCallback)
      stream->txErrorFn(ZiTxErrorFn{
	[&errors, policy](ZeException &) {
	  ++errors;
	  return policy == KeepOpen;
	}});

    auto tx1 = stream->txStream_();
    tx1 << "one" << Zi::flush();
    ZuCHECK(!tx1.failed() && stream->txQueueCount() == 1,
      "first QUIC stream Tx buffer was not admitted");

    auto tx2 = stream->txStream_();
    tx2 << "two" << Zi::flush();
    ZuCHECK(tx2.failed() && errors == unsigned(policy != NoCallback) &&
	link->disconnecting_(),
      "QUIC stream Tx queue overflow did not close the connection");

    // Overflow already queued disconnect completion on the multiplexer Tx thread.
    ZmBlock<>{}([&app](auto wake) {
      app.mx()->txRun([wake = ZuMv(wake)]() mutable { wake(); });
    });
    ZuCHECK(!stream->txQueueCount() && !stream->txRangeCount(),
      "QUIC stream Tx queue overflow did not retire retained output");

    auto tx3 = stream->txStream_();
    tx3 << "three" << Zi::flush();
    ZuCHECK(tx3.failed() && !stream->txQueueCount(),
      "QUIC stream Tx queue reopened after terminal overflow");
  }
}

void testStreamTxUnackd()
{
  ZuTestScope(testStreamTxUnackd);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  ZuCHECK(stream &&
      stream->recordTxUnackd(10, 10, false) &&
      stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 10,
    "stream unackd range setup failed");

  ZuCHECK(stream->ackTxUnackd(13, 4) &&
      stream->txStillUnackd(10, 3, false) &&
      !stream->txStillUnackd(13, 4, false) &&
      stream->txStillUnackd(17, 3, false) &&
      stream->txUnackdCount() == 2 &&
      stream->txUnackdBytes() == 6,
    "stream unackd partial ACK did not split state");

  ZuCHECK(stream->ackTxUnackd(10, 3, false) &&
      !stream->txStillUnackd(10, 3, false) &&
      stream->txStillUnackd(17, 3, false) &&
      stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 3,
    "stream unackd exact ACK did not remove range");
}

void testStreamTxUnackdFin()
{
  ZuTestScope(testStreamTxUnackdFin);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  ZuCHECK(stream &&
      stream->recordTxUnackd(20, 5, true) &&
      stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 6,
    "stream unackd data+FIN setup failed");

  ZuCHECK(stream->ackTxUnackd(20, 5, false) &&
      !stream->txStillUnackd(20, 5, false) &&
      stream->txStillUnackd(25, 0, true) &&
      stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 1,
    "stream unackd data ACK did not retain FIN");

  ZuCHECK(stream->ackTxUnackd(25, 0, true) &&
      !stream->txStillUnackd(25, 0, true) &&
      !stream->txUnackdCount() &&
      !stream->txUnackdBytes(),
    "stream unackd FIN ACK did not clear sentinel");
}

void testLinkStreamTxUnackdAck()
{
  ZuTestScope(testLinkStreamTxUnackdAck);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);

  link->sendStreamRef(7, stream, 40, 5);
  ZuCHECK(stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 5 &&
      stream->txStillUnackd(40, 5),
    "sent STREAM ref did not populate unackd state");

  link->ackThrough(7);
  ZuCHECK(!stream->txUnackdCount() &&
      !stream->txUnackdBytes() &&
      !stream->txStillUnackd(40, 5),
    "ACKd STREAM ref did not clear unackd state");
  link->teardown();
}

void streamRetxUnackdIdempotent()
{
  ZuTestScope(streamRetxUnackdIdempotent);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);

  link->sendStreamRef(0, stream, 40, 5);
  ZuCHECK(stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 5 &&
      stream->txStillUnackd(40, 5),
    "sent STREAM ref did not populate unackd state");

  link->sendAckEliciting(4);
  link->ackOnly(4);

  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  Zquic::SentFrameRef ref;
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Stream &&
      ref.streamID == uint64_t(stream->id()) &&
      ref.offset == 40 &&
      ref.length == 5 &&
      !ref.fin,
    "lost STREAM ref was not queued for retransmit");

  link->sendStreamRef(5, stream, ref.offset, ref.length, ref.fin);
  ZuCHECK(stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 5 &&
      stream->txStillUnackd(40, 5),
    "retransmitted STREAM ref duplicated unackd owner state");

  link->sendAckEliciting(9);
  link->ackOnly(9);
  ZuCHECK(stream->txUnackdCount() == 1 &&
      stream->txUnackdBytes() == 5 &&
      stream->txStillUnackd(40, 5),
    "lost retransmitted STREAM ref changed owner state");

  link->ackOnly(5);
  ZuCHECK(!stream->txUnackdCount() &&
      !stream->txUnackdBytes() &&
      !stream->txStillUnackd(40, 5),
    "late ACK of retained lost retransmit did not clear owner state");

  link->ackOnly(0);
  ZuCHECK(!stream->txUnackdCount() &&
      !stream->txUnackdBytes(),
    "late ACK of retained lost STREAM ref changed owner state");
  link->teardown();
}

void testStreamRetxPacketBudget()
{
  ZuTestScope(testStreamRetxPacketBudget);

#if Zquic_DEBUG
  App app{Zquic::BufSize};
  auto link = testLink(&app, true);
  link->initServerPath();
  link->validatePath();
  link->growActivePath(1472);
  Zquic::TrafficSecret secret;
  ZuCHECK(trafficSecret(secret, 0x81) &&
      link->installOneRTT(secret, secret, {}),
    "retransmit packet budget secret setup failed");
  enum { Size = 1300 };
  uint8_t expected[Size], decoded[Size]{};
  unsigned coverage[Size]{};
  for (unsigned i = 0; i < Size; ++i) expected[i] = uint8_t(i * 13 + 7);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  stream->txCredit(Size);
  link->grantDataCredit(Size);
  {
    auto tx = stream->txStream_();
    tx << Zquic::byteSpan(expected, Size) << Zi::flush();
  }
  stream->fin();
  Zquic::SentFrameRef original;
  unsigned n = link->flushRecordedRefs(&original, 1);
  bool ready = n == 1 && original.kind == Zquic::SentFrameKind::Stream &&
    original.range().buf && original.length == Size && original.fin;
  ZuCHECK(ready, "old MTU packet did not retain the complete STREAM plus FIN");
  if (!ready) { link->teardown(); return; }
  auto backing = original.range().buf;
  link->sendAckEliciting(4);
  link->ackOnly(4);
  Zquic::PktNumSpace::T lostLevel;
  Zquic::SentFrameRef lost;
  bool reclaimed = link->nextRetransmitRef(lostLevel, lost) &&
    lostLevel == Zquic::PktNumSpace::AppData && lost.range().buf == backing &&
    lost.offset == original.offset && lost.length == original.length && lost.fin;
  ZuCHECK(reclaimed, "old packet loss did not yield its actual retained recovery reference");
  if (!reclaimed) { link->teardown(); return; }
  original = ZuMv(lost);
  uint64_t credit = stream->txCreditAvailable();
  link->initServerPath(); // A promoted path starts at the 1200-byte minimum.
  link->validatePath();
  link->sparseAck();
  Zquic::SentFrameRef head = original;
  ZmRef<ZiIOBuf> wire;
  bool withAck = false;
  bool sent = link->protectedStreamRetx(head, wire, true, withAck);
  bool split = !sent && wire && wire->length <= 1200 && withAck &&
    head.length && head.length < original.length && !head.fin &&
    head.range().buf == backing && link->ackPending();
  ZuCHECK(split,
    "failed first retransmission must fit the new MTU with sparse ACKs, keep "
    "the original backing, and retain the pending ACK");
  if (!split) { link->teardown(); return; }
  ZuCHECK(link->requeueStream(head),
    "failed retransmission head was not retained with its queued tail");

  unsigned packets = 0, fins = 0, total = 0;
  bool valid = true;
  Zquic::PktNumSpace::T level;
  Zquic::SentFrameRef ref;
  while (packets < 8 && link->nextRetransmitRef(level, ref)) {
    wire = nullptr;
    bool ok = level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Stream &&
      link->protectedStreamRetx(ref, wire, false, withAck);
    valid &= ok && wire && wire->length <= 1200 && ref.range().buf == backing &&
      ref.offset <= Size && ref.length <= Size - ref.offset &&
      (!ref.fin || ref.offset + ref.length == Size);
    if (!ok || ref.offset > Size || ref.length > Size - ref.offset) break;
    memcpy(decoded + ref.offset, backing->data_() + ref.range().offset,
      unsigned(ref.length));
    for (unsigned i = unsigned(ref.offset); i < ref.offset + ref.length; ++i)
      ++coverage[i];
    total += unsigned(ref.length);
    fins += ref.fin;
    ++packets;
  }
  bool exact = total == Size && !memcmp(decoded, expected, Size);
  for (unsigned count : coverage) exact &= count == 1;
  ZuCHECK(valid && exact && packets >= 2 && packets < 8 && fins == 1 &&
      !link->ackPending() && stream->txCreditAvailable() == credit &&
      stream->txUnackdBytes() == Size + 1,
    "MTU/ACK repacketization must retain every byte exactly once, preserve "
    "flow credit, and carry FIN only at the original tail");
  ZuCHECK(stream->ackTxUnackd(0, Size, true) && !stream->txUnackdBytes(),
    "repacketized STREAM and FIN did not retire after ACK");
  link->teardown();
#endif
}

void protectedPathResponseSize()
{
  ZuTestScope(protectedPathResponseSize);

  App app;
  Zquic::TrafficSecret secret;
  ZuCHECK(trafficSecret(secret, 0x79), "path response secret failed");
  for (unsigned received : {0U, 400U, 32U}) {
    auto link = testLink(&app, true);
    link->initServerPath();
    if (!received) link->validatePath();
    else link->pathReceived(received);
    unsigned wireBytes = 0;
    ZuCHECK(link->installOneRTT(secret, secret, {}) &&
	link->protectedPathResponse(wireBytes),
      "protected PATH_RESPONSE could not be sent within its path budget");
    ZuCHECK(received == 32 ? wireBytes > 0 && wireBytes < 1200 &&
	link->pathAntiAmp() == received * 3 - wireBytes : wireBytes == 1200,
      "protected PATH_RESPONSE must reach 1200 bytes unless anti-amplification "
      "limits the response");
    ZuCHECK(received != 400 || !link->pathAntiAmp(),
      "padded response did not consume its exact anti-amplification budget");
    link->teardown();
  }
}

void testStreamProducerCredit()
{
  ZuTestScope(testStreamProducerCredit);

  App app;
  app.deferredTx = true;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  unsigned callbacks = 0;
  bool stable = true;
  ZmRef<ZiIOBuf> next = app.streamTxAllocator()->allocBuf();
  next->append(ZuBSpan{"def"});
  Zquic::StreamFrameInfo retained;
  auto packetize = [&stream](unsigned credit, Zquic::StreamFrameInfo &info) {
    uint8_t out[64];
    Zquic::PktBudget budget;
    budget.flow = credit;
    return Zquic::StreamPktizer::writeNext(
      out, sizeof(out), budget, *stream, &info);
  };
  app.onTx([&app, &stream, &callbacks, &stable, &next, &retained, &packetize]() {
    stream->txCredit(6);
    stream->dequeued = [&app, &stream, &callbacks, &stable, &next]() {
      ++callbacks;
      stable &= app.mx()->invoked(app.txThread()) &&
	!stream->txBufferedBytes() && !stream->txQueueCount() &&
	stream->txCreditAvailable() == (callbacks == 1 ? 3 : 0) &&
	stream->txUnackdBytes() == (callbacks == 1 ? 3 : 7) &&
	stream->finDequeued() == (callbacks == 2);
      if (callbacks == 1) {
	auto tx = stream->txStream_();
	stable &= tx.appendBuf(ZuMv(next)) && tx.flush(true);
      }
    };
    auto tx = stream->txStream_();
    tx << "abc" << Zi::flush();
    stable &= packetize(0, retained) < 0 && !callbacks &&
      stream->txBufferedBytes() == 3;
    stable &= packetize(2, retained) > 0 && retained.length == 2 &&
      !callbacks && stream->txBufferedBytes() == 1;
    stable &= stream->recordTxUnackd(retained.offset, retained.length, false);
    stable &= packetize(1, retained) > 0 && retained.length == 1 &&
      !callbacks && !stream->txBufferedBytes();
    stable &= stream->recordTxUnackd(retained.offset, retained.length, false);
  });
  app.onTx([&stream, &callbacks, &stable, &retained, &packetize]() {
    stable &= callbacks == 1 && stream->txBufferedBytes() == 3 &&
      stream->txUnackdBytes() == 3;
    stable &= packetize(3, retained) > 0 && retained.fin &&
      retained.length == 3 && callbacks == 1;
    stable &= stream->recordTxUnackd(retained.offset, retained.length, true);
  });
  app.onTx([&stream, &callbacks, &stable, &retained, &packetize]() {
    stable &= callbacks == 2 && retained.range.buf &&
      !memcmp(retained.range.buf->data_() + retained.range.offset, "def", 3);
    stable &= stream->ackTxUnackd(0, 6, true) &&
      !stream->ackTxUnackd(0, 6, true) && callbacks == 2;
    Zquic::StreamFrameInfo empty;
    stable &= packetize(3, empty) == 0;
    stream->dequeued = {};
  });
  link->teardown();
  ZuCHECK(stable && callbacks == 2,
    "producer credit must follow full packetization on AppTx, retain recovery "
    "bytes, allow bounded refill, and leave ACK/FIN idempotent");

  auto canceled = testLink(&app);
  auto pending = canceled->stream(Zquic::StreamType::Duplex);
  app.onTx([&pending, &callbacks, &stable]() {
    pending->txCredit(3);
    pending->dequeued = [&callbacks]() { ++callbacks; };
    auto tx = pending->txStream_();
    tx << "abc" << Zi::flush();
    Zquic::TxRange range;
    stable &= pending->dequeueTxRange(range);
    pending->reset(1);
  });
  app.onTx([&pending]() {
    pending->dequeued = {};
  });
  canceled->teardown();
  ZuCHECK(stable && callbacks == 2,
    "a canceled stream must suppress already queued producer credit");

  auto active = testLink(&app);
  auto terminal = active->stream(Zquic::StreamType::Simplex);
  app.onTx([&active, &terminal, &callbacks, &stable] {
    active->grantDataCredit(32);
    terminal->txCredit(32);
    terminal->dequeued = [&callbacks] { ++callbacks; };
    {
      auto tx = terminal->txStream_();
      tx << "abc" << Zi::flush();
    }
    Zquic::SentFrameRef refs[4];
    stable &= active->flushRecordedRefs(refs, 4) == 1;
    terminal->fin();
    active->scheduleStream(terminal);
    stable &= active->flushRecordedRefs(refs, 4) == 1;
    active->ackOnly(1);
    active->ackOnly(0);
    stable &= terminal->retiredTx() && terminal->refCount() > 1;
    terminal = nullptr; // last caller reference, with producer credit still queued
  });
  app.drainTx();
  ZuCHECK(stable && callbacks == 2,
    "reaping a stream must drain queued producer credit before releasing the stream");
  active->teardown();
}

void testStreamPktizer()
{
  ZuTestScope(testStreamPktizer);

  uint8_t prefix[32];
  uint8_t assembled[64];
  ZuBSpan prefixPayload{"prefix-payload"};
  int prefixLen = Zquic::FrameCodec::writeStreamPrefix(
    prefix, sizeof(prefix), 5, 9, prefixPayload.length(), true);
  ZuCHECK(prefixLen > 0 &&
      unsigned(prefixLen) + prefixPayload.length() <= sizeof(assembled),
    "STREAM prefix writer failed");
  memcpy(assembled, prefix, unsigned(prefixLen));
  memcpy(assembled + prefixLen, prefixPayload.data(), prefixPayload.length());
  Zquic::Frame prefixFrame;
  unsigned prefixUsed = 0;
  ZuCHECK(!Zquic::FrameCodec::parse(
      ZuBSpan{assembled, unsigned(prefixLen) + prefixPayload.length()},
      prefixFrame, prefixUsed) &&
      prefixUsed == unsigned(prefixLen) + prefixPayload.length() &&
      prefixFrame.type == Zquic::FrameType::Stream &&
      prefixFrame.streamID == 5 &&
      prefixFrame.offset == 9 &&
      prefixFrame.length == prefixPayload.length() &&
      prefixFrame.payload == prefixPayload &&
      prefixFrame.fin,
    "STREAM prefix-only assembly parse mismatch");

  App app;
  ZmRef<TestLink> client = testLink(&app);
  auto stream = client->stream(Zquic::StreamType::Duplex);
  stream->txCredit(6);
  {
    auto tx = stream->txStream_();
    tx << "abc" << Zi::flush();
    tx << "def" << Zi::flush();
  }
  stream->fin();

  uint8_t b[128];
  Zquic::PktBudget budget;
  Zquic::StreamFrameInfo info;
  int n = Zquic::StreamPktizer::writeNext(
    b, sizeof(b), budget, *stream, &info);
  ZuCHECK(n > 0 &&
      budget.used == info.bytes &&
      info.streamID == 0 &&
      info.offset == 0 &&
      info.length == 3 &&
      info.bytes == unsigned(n) + info.length &&
      info.range.length == 3 &&
      !memcmp(info.range.buf->data_() + info.range.offset, "abc", 3) &&
	  !info.fin &&
	  stream->txRangeCount() == 1,
	"first packetized STREAM accounting mismatch");
  unsigned usedAfterFirst = budget.used;

  Zquic::Frame frame;
  unsigned used = 0;
  memcpy(assembled, b, unsigned(n));
  memcpy(assembled + n, info.range.buf->data_() + info.range.offset,
    info.range.length);
  ZuCHECK(!Zquic::FrameCodec::parse(
      ZuBSpan{assembled, info.bytes},
      frame, used) &&
      used == info.bytes &&
      frame.type == Zquic::FrameType::Stream &&
      frame.streamID == 0 &&
      frame.offset == 0 &&
      frame.length == 3 &&
      frame.payload == "abc" &&
      !frame.fin,
    "first packetized STREAM parse mismatch");
  n = Zquic::StreamPktizer::writeNext(
    b, sizeof(b), budget, *stream, &info);
  ZuCHECK(n > 0 &&
      budget.used == usedAfterFirst + info.bytes &&
      info.offset == 3 &&
      info.length == 3 &&
	      info.bytes == unsigned(n) + info.length &&
	      info.range.length == 3 &&
	      !memcmp(info.range.buf->data_() + info.range.offset, "def", 3) &&
	      info.fin &&
	      !stream->txRangeCount() &&
	      stream->finDequeued() &&
	      !stream->finReady(),
	    "second packetized STREAM accounting mismatch");
  memcpy(assembled, b, unsigned(n));
  memcpy(assembled + n, info.range.buf->data_() + info.range.offset,
    info.range.length);
  ZuCHECK(!Zquic::FrameCodec::parse(
      ZuBSpan{assembled, info.bytes},
      frame, used) &&
      used == info.bytes &&
	      frame.offset == 3 &&
	      frame.length == 3 &&
	      frame.payload == "def" &&
      frame.fin,
    "second packetized STREAM parse mismatch");

  budget = {};
	  ZuCHECK(!Zquic::StreamPktizer::writeNext(
	      b, sizeof(b), budget, *stream, &info),
	    "packetizer wrote a frame for an empty stream");

  auto blocked = client->stream(Zquic::StreamType::Duplex);
  blocked->txCredit(7);
  {
    auto tx = blocked->txStream_();
    tx << "blocked" << Zi::flush();
  }
  budget = {};
  budget.pmtu = budget.congestion = budget.antiAmplification = 2;
  ZuCHECK(Zquic::StreamPktizer::writeNext(
      b, sizeof(b), budget, *blocked, &info) < 0 &&
      blocked->txRangeCount() == 1 &&
      blocked->txBufferedBytes() == 7 &&
      budget.used == 0,
    "packetizer consumed data without packet budget");

  auto split = client->stream(Zquic::StreamType::Duplex);
  split->txCredit(10);
  {
    auto tx = split->txStream_();
    tx << "abcdefghij" << Zi::flush();
  }
  budget = {};
  budget.pmtu = budget.congestion = budget.antiAmplification = 8;
  n = Zquic::StreamPktizer::writeNext(
    b, sizeof(b), budget, *split, &info);
  ZuCHECK(n > 0 &&
      unsigned(n) < info.bytes &&
      info.streamID == uint64_t(split->id()) &&
      info.offset == 0 &&
      info.length == 5 &&
      info.bytes == 8 &&
      info.range.length == 5 &&
      !memcmp(info.range.buf->data_() + info.range.offset, "abcde", 5) &&
      split->txRangeCount() == 1 &&
      split->txBufferedBytes() == 5,
    "packetizer did not split oversized stream range");
  memcpy(assembled, b, unsigned(n));
  memcpy(assembled + n, info.range.buf->data_() + info.range.offset,
    info.range.length);
  ZuCHECK(!Zquic::FrameCodec::parse(
      ZuBSpan{assembled, info.bytes},
      frame, used) &&
      used == info.bytes &&
      frame.streamID == uint64_t(split->id()) &&
      frame.offset == 0 &&
      frame.length == 5 &&
      frame.payload == "abcde",
    "split packetized STREAM parse mismatch");
  Zquic::TxRange tail;
  ZuCHECK(split->txRange(0, tail) &&
      tail.length == 5 &&
      tail.streamOffset == 5 &&
      !memcmp(tail.buf->data_() + tail.offset, "fghij", 5),
	    "split packetizer retained tail mismatch");
}

void testCtlSendFailRetainsFrame()
{
  ZuTestScope(testCtlSendFailRetainsFrame);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  ZuCHECK(client->queuePathResponse() &&
      client->queuedControlFrames() == 1,
    "queued control setup failed");
  ZuCHECK(!client->flushControlSendFails() &&
      client->queuedControlFrames() == 1,
    "failed control send dropped queued frame");
  ZuCHECK(client->flushControlSends() &&
      !client->queuedControlFrames(),
    "successful control send did not dequeue frame");
}

void testMultiFrameAssembly()
{
  ZuTestScope(testMultiFrameAssembly);

  App app;
  ZmRef<TestLink> controls = testLink(&app);
  ZuCHECK(
      controls->queuePathResponse(1) &&
      controls->queuePathResponse(2) &&
      controls->queuePathResponse(3),
    "multi-control setup failed");
  Zquic::SentFrameKind::T kinds[8]{};
  uint64_t streamIDs[8]{};
  unsigned refs = controls->flushFrameRefs(kinds, streamIDs, 8);
  ZuCHECK(refs == 3 &&
      kinds[0] == Zquic::SentFrameKind::Control &&
      kinds[1] == Zquic::SentFrameKind::Control &&
      kinds[2] == Zquic::SentFrameKind::Control &&
      !controls->queuedControlFrames(),
    "runtime did not assemble multiple control frames into one packet");

  ZmRef<TestLink> streams = testLink(&app);
  auto s0 = streams->stream(Zquic::StreamType::Duplex);
  auto s1 = streams->stream(Zquic::StreamType::Duplex);
  streams->grantDataCredit(20000);
  s0->txCredit(20000);
  s1->txCredit(20000);
  {
    auto tx = s0->txStream_();
    tx << "alpha" << Zi::flush();
  }
  {
    auto tx = s1->txStream_();
    tx << "bravo" << Zi::flush();
  }
  if (!streams->scheduledStreams()) {
    streams->scheduleStream(s0);
    streams->scheduleStream(s1);
  }
  refs = streams->flushFrameRefs(kinds, streamIDs, 8);
  ZuCHECK(refs == 2 &&
      kinds[0] == Zquic::SentFrameKind::Stream &&
      kinds[1] == Zquic::SentFrameKind::Stream &&
      streamIDs[0] == uint64_t(s0->id()) &&
      streamIDs[1] == uint64_t(s1->id()),
    "runtime did not assemble multiple stream frames into one packet");

  ZmRef<TestLink> finOnly = testLink(&app);
  auto finStream = finOnly->stream(Zquic::StreamType::Duplex);
  finOnly->grantDataCredit(20000);
  finStream->txCredit(20000);
  {
    auto tx = finStream->txStream_();
    tx << "payload" << Zi::flush();
  }
  Zquic::SentFrameRef sentRefs[8];
  refs = finOnly->flushSentRefs(sentRefs, 8);
  ZuCHECK(refs == 1 && sentRefs[0].kind == Zquic::SentFrameKind::Stream &&
      sentRefs[0].length == 7 && !sentRefs[0].fin,
    "runtime did not send first stream data frame");
  finStream->fin();
  refs = finOnly->flushSentRefs(sentRefs, 8);
  ZuCHECK(refs == 1 && sentRefs[0].kind == Zquic::SentFrameKind::Stream &&
      sentRefs[0].streamID == uint64_t(finStream->id()) &&
      sentRefs[0].offset == 7 && !sentRefs[0].length &&
      sentRefs[0].fin,
    "runtime lost FIN-only stream offset");
}

void streamRetxClipsUnackd()
{
  ZuTestScope(streamRetxClipsUnackd);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  link->sendStreamRef(0, stream, 0, 10);
  link->sendStreamRef(1, stream, 2, 5);
  link->sendAckEliciting(4);
  link->ackOnly(1);
  link->ackOnly(4);

  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  Zquic::SentFrameRef ref;
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Stream &&
      ref.offset == 0 &&
      ref.length == 2 &&
      !ref.fin,
    "stream retransmit did not clip before ACKd hole");
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Stream &&
      ref.offset == 7 &&
      ref.length == 3 &&
      !ref.fin,
    "stream retransmit did not requeue after ACKd hole");
  ZuCHECK(!link->nextRetransmitRef(level, ref),
    "stream retransmit clipping left extra work");
  link->teardown();
}

void testStreamRetxClipsUnackdFin()
{
  ZuTestScope(testStreamRetxClipsUnackdFin);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  link->sendStreamRef(0, stream, 0, 10, true);
  ZuCHECK(stream->ackTxUnackd(0, 10, false) &&
      stream->txStillUnackd(10, 0, true),
    "stream unackd data ACK did not retain FIN before retransmit");

  link->sendAckEliciting(4);
  link->ackOnly(4);

  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  Zquic::SentFrameRef ref;
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Stream &&
      ref.streamID == uint64_t(stream->id()) &&
      ref.offset == 10 &&
      !ref.length &&
      ref.fin,
    "stream retransmit did not clip ACKd data before retained FIN");
  ZuCHECK(!link->nextRetransmitRef(level, ref),
    "stream FIN clipping left extra retransmit work");
  link->teardown();
}

void cryptoRetxClipsUnackd()
{
  ZuTestScope(cryptoRetxClipsUnackd);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  Zquic::TrafficSecret secret;
  ZuCHECK(trafficSecret(secret, 0x42) &&
      link->installOneRTT(secret, secret, {}),
    "crypto retransmit key setup failed");
  link->initServerPath();
  link->validatePath();
  ZuCHECK(link->sendCryptoBytes("0123456789"),
    "crypto send setup failed");
  link->sendCryptoRef(1, Zquic::PktNumSpace::AppData, 2, 5);
  link->sendAckEliciting(4);
  link->ackOnly(1);
  link->ackOnly(4);

  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  Zquic::SentFrameRef ref;
  Zquic::Frame frame;
  uint8_t frameBuf[Zquic::BufSize];
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Crypto &&
      ref.offset == 0 &&
      ref.length == 2 &&
      link->rebuildCrypto(level, ref, frame, frameBuf, sizeof(frameBuf)) &&
      frame.type == Zquic::FrameType::Crypto &&
      frame.offset == 0 &&
      frame.length == 2 &&
      frame.payload == "01",
    "crypto retransmit did not clip before ACKd hole");
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      ref.kind == Zquic::SentFrameKind::Crypto &&
      ref.offset == 7 &&
      ref.length == 3 &&
      link->rebuildCrypto(level, ref, frame, frameBuf, sizeof(frameBuf)) &&
      frame.type == Zquic::FrameType::Crypto &&
      frame.offset == 7 &&
      frame.length == 3 &&
      frame.payload == "789",
    "crypto retransmit did not requeue after ACKd hole");
  ZuCHECK(!link->nextRetransmitRef(level, ref),
    "crypto retransmit clipping left extra work");
  link->teardown();
}

void testCryptoRetxBudget()
{
  ZuTestScopeRT(testCryptoRetxBudget);

  App app;
  Zquic::TrafficSecret secret;
  Zquic_CheckRT_1(trafficSecret(secret, 0x42), "crypto retransmit secret failed");
  using Data = ZtArray<uint8_t, ZtArrayHeapID<"Zquic.Test.CryptoRetx">>;
  Data data;
  data.length(Zquic::MinUDPPayload<<1);
  memset(data.data(), 0x42, data.length());
  for (bool ack : {false, true}) {
    auto space = Zquic::PktNumSpace::Handshake;
    ZmRef<TestLink> link = testLink(&app);
    Zquic_CheckRT_1(link->installHandshake(secret),
      "crypto retransmit key setup failed");
    link->initServerPath();
    link->validatePath();
    Zquic_CheckRT_1(link->sendCryptoBytes(data, space), "crypto flight setup failed");
    if (ack) link->receiveMarked(1, Zquic::EcnMark::NotECT, true, space);

    Zquic::PktNumSpace::T level;
    Zquic::SentFrameRef ref;
    unsigned bytes = 0;
    uint64_t pn = 0;
    // A rejected retransmission must preserve data from the original flight.
    Zquic_CheckRT_1(link->nextCryptoPTO(level, ref), "missing crypto PTO range");
    ref.length = 32;
    Zquic_CheckRT_1(!link->sendRetxCrypto(level, ref, bytes, pn, true),
      "crypto retransmit rejection did not fail");
    uint64_t offset = 0;
    unsigned packets = 0;
    while (offset < data.length()) {
      bool pending = link->nextCryptoPTO(level, ref);
      Zquic_CheckRT_1(pending && level == space && ref.offset == offset,
	"crypto retransmit lost an unacknowledged prefix");
      if (!pending || ref.offset != offset) break;
      bool sent = link->sendRetxCrypto(level, ref, bytes, pn);
      Zquic_CheckRT_1(sent && bytes <= link->activePathMaxUDP(),
	"crypto retransmit exceeded path budget");
      if (!sent) break;
      offset += ref.length;
      ++packets;
      link->ackOnly(pn, level);
    }
    Zquic_CheckRT_1(offset == data.length() && packets > 1 &&
	!link->nextCryptoPTO(level, ref),
      "crypto retransmit did not deliver and ACK the complete flight");
    link->teardown();
  }
}

void testPTOMultipleSpaces()
{
  ZuTestScopeRT(testPTOMultipleSpaces);

  App app;
  Zquic::TrafficSecret secret;
  Zquic_CheckRT_1(trafficSecret(secret, 0x71), "PTO secret setup failed");
  for (bool inFlight : {false, true})
    for (bool appKeys : {false, true})
      for (bool reject : {false, true}) {
	auto link = testLink(&app);
	Zquic_CheckRT_1(link->installHandshake(secret) &&
	    (!appKeys || link->installAppTx(secret)), "PTO key install failed");
	Zquic_CheckRT_1(link->sendCryptoBytes(
	    "finished", Zquic::PktNumSpace::Handshake), "PTO flight setup failed");
	if (inFlight)
	  link->recordSentPkt(Zquic::PktNumSpace::AppData, link->sentPkts++, 100,
	    Zquic::SentFrameRef::control(), true);
	for (unsigned i = 0; i < 3; ++i) {
	  unsigned spaces[Zquic::PktNumSpace::N] = {};
	  uint64_t before = link->diag().tx.packetsTx;
	  link->probePTO(spaces, reject);
	  Zquic_CheckRT_1(spaces[Zquic::PktNumSpace::Handshake] == !reject &&
	      spaces[Zquic::PktNumSpace::AppData] ==
		unsigned(!reject && inFlight && appKeys) &&
	      !spaces[Zquic::PktNumSpace::Initial] &&
	      link->diag().tx.packetsTx - before <= 2,
	    "PTO omitted outstanding space or sent an unsolicited/excess probe");
	}
	link->teardown();
      }

  // A failed primary Handshake probe must not turn into an unsolicited
  // 1-RTT probe, even when that other encryption level can send.
  for (bool inFlight : {false, true}) {
    auto rejected = testLink(&app);
    Zquic_CheckRT_1(rejected->installHandshake(secret) &&
	rejected->installAppTx(secret) && rejected->sendCryptoBytes(
	  "finished", Zquic::PktNumSpace::Handshake),
      "rejected primary PTO setup failed");
    if (inFlight)
      rejected->recordSentPkt(
	Zquic::PktNumSpace::AppData, rejected->sentPkts++, 100,
	Zquic::SentFrameRef::control(), true);
    unsigned spaces[Zquic::PktNumSpace::N] = {};
    rejected->probePTO(spaces, false, Zquic::PktNumSpace::Handshake);
    Zquic_CheckRT_1(!spaces[Zquic::PktNumSpace::Initial] &&
	!spaces[Zquic::PktNumSpace::Handshake] &&
	!spaces[Zquic::PktNumSpace::AppData],
      "failed primary PTO substituted an unrelated packet-number space");
    rejected->teardown();
  }

  // Local rejection happens after packet protection/recording. Consuming a
  // packet number and incrementing packetsTx does not prove primary admission.
  auto recorded = testLink(&app);
  Zquic_CheckRT_1(recorded->installHandshake(secret) &&
      recorded->installAppTx(secret) && recorded->sendCryptoBytes(
	"finished", Zquic::PktNumSpace::Handshake),
    "recorded rejection PTO setup failed");
  Zquic::PktNumSpace::T recordedLevel;
  unsigned recordedProbes = 0;
  Zquic_CheckRT_1(recorded->forcePTOReclaimQLog(recordedLevel, recordedProbes) &&
      recordedLevel == Zquic::PktNumSpace::Handshake &&
      recorded->pendingRetx(Zquic::PktNumSpace::Handshake),
    "recorded rejection did not retain a Handshake retransmission");
  recorded->recordSentPkt(Zquic::PktNumSpace::AppData, recorded->sentPkts++, 100,
    Zquic::SentFrameRef::control(), true);
  unsigned recordedSpaces[Zquic::PktNumSpace::N] = {};
  uint64_t recordedPN = recorded->sentPkts;
  uint64_t recordedPackets = recorded->diag().tx.packetsTx;
  recorded->probePTO(
    recordedSpaces, false, Zquic::PktNumSpace::Handshake, true);
  Zquic_CheckRT_1(recorded->sentPkts == recordedPN + 1 &&
      recorded->diag().tx.packetsTx == recordedPackets + 1 &&
      recorded->rejectedProbeRecords == 1 &&
      !recordedSpaces[Zquic::PktNumSpace::Initial] &&
      !recordedSpaces[Zquic::PktNumSpace::Handshake] &&
      !recordedSpaces[Zquic::PktNumSpace::AppData],
    "recorded local rejection was mistaken for primary PTO admission");
  recorded->teardown();

  // Generic retransmission scans Initial first. Pending Initial loss work
  // must not consume the selected Handshake probe's single-packet budget.
  auto mixed = testLink(&app);
  Zquic_CheckRT_1(mixed->installHandshake(secret) && mixed->installAppTx(secret) &&
      mixed->sendCryptoBytes("finished", Zquic::PktNumSpace::Handshake),
    "mixed-space retained PTO setup failed");
  uint64_t initialPN = mixed->sentPkts;
  Zquic_CheckRT_1(mixed->sendCryptoBytes("initial", Zquic::PktNumSpace::Initial),
    "mixed-space retained Initial flight setup failed");
  uint64_t ackPN = initialPN + 3;
  mixed->recordSentPkt(Zquic::PktNumSpace::Initial, ackPN, 100,
    Zquic::SentFrameRef::control(), true);
  mixed->sentPkts = ackPN + 1;
  mixed->ackOnly(ackPN, Zquic::PktNumSpace::Initial);
  mixed->recordSentPkt(Zquic::PktNumSpace::AppData, mixed->sentPkts++, 100,
    Zquic::SentFrameRef::control(), true);
  Zquic_CheckRT_1(mixed->pendingRetx(Zquic::PktNumSpace::Initial) == 1,
    "mixed-space setup did not retain pending Initial loss work");
  unsigned rejectedSpaces[Zquic::PktNumSpace::N] = {};
  mixed->probePTO(rejectedSpaces, false, Zquic::PktNumSpace::Handshake);
  Zquic_CheckRT_1(!rejectedSpaces[Zquic::PktNumSpace::Initial] &&
      !rejectedSpaces[Zquic::PktNumSpace::Handshake] &&
      !rejectedSpaces[Zquic::PktNumSpace::AppData] &&
      mixed->pendingRetx(Zquic::PktNumSpace::Initial) == 1,
    "failed primary PTO emitted another space's retained CRYPTO flight");
  unsigned mixedSpaces[Zquic::PktNumSpace::N] = {};
  mixed->probePTO(mixedSpaces);
  Zquic_CheckRT_1(!mixedSpaces[Zquic::PktNumSpace::Initial] &&
      mixedSpaces[Zquic::PktNumSpace::Handshake] == 1 &&
      mixedSpaces[Zquic::PktNumSpace::AppData] == 1 &&
      mixed->pendingRetx(Zquic::PktNumSpace::Initial) == 1,
    "other-space recovery consumed the primary/companion PTO budget");
  Zquic::PktNumSpace::T pendingLevel;
  Zquic::SentFrameRef pendingRef;
  Zquic_CheckRT_1(mixed->nextRetransmitRef(
      pendingLevel, pendingRef, Zquic::PktNumSpace::Initial) &&
      pendingLevel == Zquic::PktNumSpace::Initial &&
      pendingRef.kind == Zquic::SentFrameKind::Crypto &&
      pendingRef.offset == 0 && pendingRef.length == 7,
    "PTO lost another space's retained recovery reference");
  mixed->teardown();

  // Confirmation retires the selected Handshake space. It must immediately
  // move the live PTO timer to outstanding AppData without another send/ACK.
  auto transition = testLink(&app);
  Zquic_CheckRT_1(transition->installHandshake(secret) &&
      transition->installAppTx(secret) && transition->sendCryptoBytes(
	"finished", Zquic::PktNumSpace::Handshake),
    "confirmation PTO transition setup failed");
  transition->recordSentPkt(
    Zquic::PktNumSpace::AppData, transition->sentPkts++, 100,
    Zquic::SentFrameRef::control(), true);
  auto beforeConfirm = transition->diag().tx;
  Zquic_CheckRT_1(beforeConfirm.ptoTimerActive &&
      transition->sentPacketCount(Zquic::PktNumSpace::Handshake) &&
      transition->packetBytes(Zquic::PktNumSpace::AppData) == 100,
    "confirmation transition did not start with both packet spaces in flight");
  transition->confirmHandshake();
  auto afterConfirm = transition->diag().tx;
  Zquic_CheckRT_1(afterConfirm.ptoTimerActive &&
      !transition->sentPacketCount(Zquic::PktNumSpace::Handshake) &&
      transition->packetBytes(Zquic::PktNumSpace::AppData) == 100,
    "Handshake retirement did not immediately rearm PTO for AppData");
  unsigned transitionSpaces[Zquic::PktNumSpace::N] = {};
  transition->probePTO(transitionSpaces);
  Zquic_CheckRT_1(transitionSpaces[Zquic::PktNumSpace::AppData] == 1 &&
      !transitionSpaces[Zquic::PktNumSpace::Handshake],
    "confirmed PTO still selected the retired Handshake space");
  transition->teardown();

  // 1-RTT keys and outstanding output alone must not arm an AppData PTO.
  auto client = testLink(&app);
  Zquic_CheckRT_1(client->installAppTx(secret), "App-only PTO key setup failed");
  client->recordSentPkt(Zquic::PktNumSpace::AppData, client->sentPkts++, 100,
    Zquic::SentFrameRef::control(), true);
  unsigned spaces[Zquic::PktNumSpace::N] = {};
  client->probePTO(spaces);
  Zquic_CheckRT_1(!spaces[Zquic::PktNumSpace::AppData] &&
      !client->diag().tx.ptoTimerActive,
    "unconfirmed client independently probed AppData");
  client->confirmHandshake();
  Zquic_CheckRT_1(client->diag().tx.ptoTimerActive,
    "confirmation did not immediately arm previously blocked AppData PTO");
  client->probePTO(spaces);
  Zquic_CheckRT_1(spaces[Zquic::PktNumSpace::AppData] == 1,
    "confirmed client did not resume AppData PTO");
  client->teardown();
}

void testPktNumLength()
{
  ZuTestScope(testPktNumLength);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  ZuCHECK(link->pnLength() == 2,
    "runtime PN length default before ACK changed");
  link->advancePN(10);
  link->ackThrough(9);
  ZuCHECK(link->pnLength() == 1,
    "runtime PN length did not shrink after near ACK");
  link->advancePN(200);
  ZuCHECK(link->pnLength() == 2,
    "runtime PN length did not grow to two bytes");
#if Zquic_DEBUG
  link->forcePN(40000);
  ZuCHECK(link->pnLength() == 3,
    "runtime PN length did not grow to three bytes");
  link->forcePN(9000000);
  ZuCHECK(link->pnLength() == 4,
    "runtime PN length did not grow to four bytes");
#endif
  link->closeForTest();
}

void testLongHeaderCoalescing()
{
  ZuTestScope(testLongHeaderCoalescing);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  unsigned sends = 0;
  unsigned bytes = 0;
  ZuCHECK(link->coalesceProbe(sends, bytes) &&
      sends == 1 &&
      bytes == 140,
    "Initial/Handshake coalescing did not emit one combined datagram");
  ZuCHECK(link->shortHandshakeProbe(),
    "Handshake header did not refuse a short output buffer");
  link->closeForTest();
  for (unsigned mode = 0; mode < 8; ++mode) {
    App protectedApp{mode == 1 ? 1400U : 1200U};
    auto protectedLink = testLink(&protectedApp, true);
    ZuCHECK(protectedLink->protectedCoalesceProbe(mode),
      "protected coalescing backing, fallback, refusal or reset failed");
    protectedLink->closeForTest();
  }
  for (bool server : {false, true}) {
    auto ackLink = testLink(&app, server);
    ZuCHECK(ackLink->initialPaddingProbe(server),
      "Initial ACK-only padding did not follow endpoint role");
    ackLink->closeForTest();
  }
}

void testHandshakeAddrValidation()
{
  ZuTestScope(testHandshakeAddrValidation);

  App app;
  auto server = testLink(&app, true);
  ZuCHECK(server->handshakeValidationProbe(),
    "authenticated Handshake ACK-only did not release retained CRYPTO before Finished");
  server->closeForTest();
}

static void ackCreditServicesRetx(bool pending)
{
  ZuTestScopeRT(ackCreditServicesRetx);

  App app;
  app.deferredTx = true;
  auto link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  auto retained = app.streamTxAllocator()->allocBuf();
  retained->append(ZuBSpan{"retained"});
  RecoveryService service;
  service.origin = retained;
  bool setup = false, kept = false, released = false;
  app.onTx([&link, &stream, &retained, &service, &setup, pending]() {
    link->grantDataCredit(8);
    stream->txCredit(8);
    {
      auto out = stream->txStream_();
      out.appendBuf(retained);
      out.flush();
    }
    // Record real retained STREAM references, then declare only that packet
    // lost through the real ACK packet-threshold path. No synthetic lost queue.
    bool sent = link->flushCongestedStream(stream);
    if (pending) {
      link->sendAckEliciting(4, 100);
      link->ackOnly(4);
      link->sentPkts = 5;
    }
    link->fillCwnd();
    setup = sent && stream->txStillUnackd(0, 8) &&
      link->pendingRetx(Zquic::PktNumSpace::AppData) ==
        unsigned(pending) && !link->congestionAllowance();
    if (!setup) log_("retained setup: sent=", sent,
      " retained=", stream->txStillUnackd(0, 8),
      " pending=", link->pendingRetx(Zquic::PktNumSpace::AppData),
      " allowance=", link->congestionAllowance());
    link->service = &service;
    if (pending) {
      // Open credit without newly detecting loss: pre-existing pending
      // recovery must still be serviced on the ACK owner.
      link->ackOnly(5);
    } else {
      // Also exercise the newly-lost notification. Its real deferred owner
      // task must not lose all credit to a synchronous ordinary flush.
      link->ackRange(3, link->sentPkts - 1);
    }
  });
  app.drainTx(); // includes any genuinely deferred recovery notification
  app.onTx([&link, &stream, &service, &kept, &released]() {
    kept = stream->txStillUnackd(0, 8) && service.valid;
    link->service = nullptr;
    if (service.recovered) link->ackOnly(service.recoveredPN);
    released = service.recovered && !stream->txStillUnackd(0, 8);
  });
  link->teardown();
  Zquic_CheckRT_1(setup, "retained STREAM and closed congestion setup failed");
  Zquic_CheckRT_1(service.recovered == 1 && service.events >= 2 &&
      service.order[0] == 'R' && service.order[1] == 'N',
    "ACK-reopened credit went to bulk before already-pending recovery");
  Zquic_CheckRT_1(!service.blocked && !service.queued,
    "recovery was deferred behind the synchronous bulk flush");
  Zquic_CheckRT_1(kept && released,
    "retained STREAM backing/ACK ownership changed while servicing recovery");
}

void congestionBudgetGatesSends()
{
  ZuTestScope(congestionBudgetGatesSends);

#if Zquic_DEBUG
  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  link->grantDataCredit(20000);
  stream->txCredit(20000);
  {
    auto tx = stream->txStream_();
    tx << "0123456789abcdef0123456789abcdef" << Zi::flush();
  }
  stream->fin();

  link->fillCwnd();
  Zquic::LinkDiag diag = link->diag();
  ZuCHECK(diag.tx.bytesInFlight >= diag.tx.congestionWindow &&
      !link->flushCongestedStream(stream) &&
      stream->txBufferedBytes(),
    "runtime stream send bypassed closed congestion window");

  ZuCHECK(!link->congestionAllowance(),
    "runtime congestion allowance remained open after cwnd fill");
  ZuCHECK(link->queuePathResponse(), "runtime control frame queue failed");
  ZuCHECK(!link->flushControlSends(),
    "runtime control send bypassed closed congestion window");
  ZuCHECK(link->queuedControlFrames() == 1,
    "runtime blocked control frame was not retained");

  unsigned queued = link->txFlushQueued;
  link->ackThrough(link->sentPkts - 1);
  diag = link->diag();
  ZuCHECK(diag.tx.bytesInFlight < diag.tx.congestionWindow &&
      link->txFlushQueued == queued + 1,
    "runtime ACK did not reopen congestion window and queue Tx flush");
  bool flushed = link->flushControlSends();
  ZuCHECK(flushed, "runtime control send did not resume after ACK opened cwnd");
  ZuCHECK(!link->queuedControlFrames(),
    "runtime control queue did not drain after ACK opened cwnd");
  link->closeForTest();
#endif
}

static void testStreamBatchContinuation()
{
  ZuTestScope(testStreamBatchContinuation);

#if Zquic_DEBUG
  App app;
  ZmRef<TestLink> link = testLink(&app);
  using Data = ZtArray<uint8_t, ZtArrayHeapID<"Zquic.Test.StreamBatch">>;
  Data data;
  data.length((TestLink::StreamFlushBatch + 1) * Zquic::BufSize);
  memset(data.data(), 'x', data.length());
  // Grow the real controller through ACKs until a complete flush batch fits
  // without waiting for more network input. Each round doubles slow start.
  while (link->diag().tx.congestionWindow < (data.length()<<1)) {
    uint64_t before = link->diag().tx.congestionWindow;
    link->fillCwnd();
    link->ackThrough(link->sentPkts - 1);
    if (link->diag().tx.congestionWindow <= before) break;
  }
  bool allowance = link->congestionAllowance() >= data.length();
  ZuCHECK(allowance, "batch continuation setup did not open enough congestion credit");
  if (!allowance) {
    link->teardown();
    return;
  }
  auto stream = link->stream(Zquic::StreamType::Duplex);
  link->grantDataCredit(data.length());
  stream->txCredit(data.length());
  {
    auto tx = stream->txStream_();
    tx << data;
    tx.flush();
  }
  stream->fin();
  unsigned queued = link->txFlushQueued;
  uint64_t before = link->sentPkts;
  ZuCHECK(link->flushStreamBatch() &&
      link->sentPkts == before + TestLink::StreamFlushBatch &&
      link->scheduledStreams() && stream->txBufferedBytes() &&
      link->txFlushQueued == queued + 1,
    "productive full batch must yield and schedule only its own remaining output");
  queued = link->txFlushQueued;
  ZuCHECK(link->flushStreamBatch() && !link->scheduledStreams() &&
      !stream->txBufferedBytes() && link->txFlushQueued == queued,
    "final partial batch must drain without another continuation");
  link->teardown();

  for (bool congestion : {false, true}) {
    ZmRef<TestLink> blocked = testLink(&app);
    auto pending = blocked->stream(Zquic::StreamType::Duplex);
    blocked->grantDataCredit(100);
    pending->txCredit(congestion ? 100 : 0);
    {
      auto tx = pending->txStream_();
      tx << "blocked";
      tx.flush();
    }
    if (congestion) blocked->fillCwnd();
    // A flow-blocked producer may emit its one STREAM_DATA_BLOCKED notice.
    // Once that notice is sent, only new credit can make further progress.
    else (void)blocked->flushStreamBatch();
    queued = blocked->txFlushQueued;
    before = blocked->sentPkts;
    (void)blocked->flushStreamBatch();
    ZuCHECK(blocked->sentPkts == before && pending->txBufferedBytes() &&
        blocked->txFlushQueued == queued,
      "credit-blocked batch must await its producer instead of scheduling a spin");
    blocked->teardown();
  }
#endif
}

void testActivePathBudget()
{
  ZuTestScope(testActivePathBudget);

#if Zquic_DEBUG
  {
    App app{1360};
    ZmRef<TestLink> client = testLink(&app);
    client->growActivePath(1360);
    Zquic::PktBudget budget = client->sendBudget();
    ZuCHECK(client->pathValidated() &&
	client->activePathMaxUDP() == 1360 &&
	budget.pmtu == 1360 - Zquic::TxStreamPktReserve &&
	budget.limit() == 1360 - Zquic::TxStreamPktReserve,
      "active path max UDP did not drive runtime packet budget");
    client->closeForTest();
  }
  Zi::Path path = testPath("ZquicStreamPathBudgetQLog.sqlog");
  ZiFile::remove(path);
	ZquicLogParams params;
	params.enabled(true).path(path).
	  ringSize(1<<15);
#endif

	App app;
#if Zquic_DEBUG
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "path-budget qlog init failed");
	ZquicLogger::start();
#endif
	ZmRef<TestLink> server = testLink(&app, true);
  server->initServerPath();
  ZuCHECK(!server->pathValidated() &&
      !server->pathAntiAmp() &&
      !server->pathSend(1),
    "unvalidated server path sent without received bytes");

  server->pathReceived(400);
  ZuCHECK(server->pathAntiAmp() == 1200 &&
      server->pathSend(1000) &&
      !server->pathSend(201) &&
      server->pathSend(200) &&
      !server->pathAntiAmp(),
    "unvalidated server path did not enforce 3x send budget");

  Zquic::PathDiag diag = server->pathDiag();
  ZuCHECK(diag.bytesRx == 400 && diag.bytesTx == 1200,
    "active path byte accounting mismatch after budget exhaustion");

  server->pathReceived(100);
  ZuCHECK(server->pathAntiAmp() == 300 &&
      server->pathSend(300),
    "received bytes did not expand server anti-amplification budget");

  server->validatePath();
  ZuCHECK(server->pathValidated() &&
      ZuCmp<uint64_t>::null(server->pathAntiAmp()) &&
      server->pathSend(Zquic::MinUDPPayload),
    "address validation did not unlock active path send allowance");
  server->closeForTest();

#if Zquic_DEBUG
	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag qdiag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());
  ZuCHECK(qdiag.recordsEnqueued >= 4, "path-budget qlog enqueue mismatch");
  ZuCHECK(qdiag.recordsWritten >= 5, "path-budget qlog write mismatch");
  ZuCHECK(qdiag.writerFailures == 0, "path-budget qlog writer failure");

  ZtString<> data = readFile(path);
  ZuCHECK(data, "path-budget qlog output was not written");
  ZuCHECK(parseJSONSeq(data) >= 5,
    "path-budget qlog JSON-SEQ parse failed");
	  ZuCHECK(data.find<"quic:packet_dropped">() >= 0,
	    "path-budget qlog missing packet_dropped");
	  ZuCHECK(data.find<"\"trigger\":\"rejected\"">() >= 0,
	    "path-budget qlog missing rejected trigger");
  ZiFile::remove(path);
#endif
}

void passivePathChallengeRecovery()
{
  ZuTestScope(passivePathChallengeRecovery);

#if Zquic_DEBUG
  App app;
  auto link = testLink(&app, true);
  ZiSockAddr local{testIPv4(0x0a000001), 4433};
  ZiSockAddr oldRemote{testIPv4(0x0a000002), 50000};
  ZiSockAddr newRemote{testIPv4(0x0a000002), 50001};
  {
    auto blocked = testLink(&app, true);
    blocked->confirmHandshake();
    blocked->initServerPath(local, oldRemote);
    blocked->validatePath();
    auto older = blocked->stream(Zquic::StreamType::Duplex);
    auto tx = older->txStream_();
    tx << "older-a" << Zi::flush();
    tx << "older-b" << Zi::flush();
    for (unsigned pn = 0; pn < 2; ++pn) {
      Zquic::TxRange range;
      bool dequeued = older->dequeueTxRange(range);
      ZuCHECK(dequeued && range.buf,
	"old-path PTO setup did not retain its actual STREAM backing");
      if (!dequeued) break;
      blocked->recordSentPkt(Zquic::PktNumSpace::AppData, pn,
	range.length + 32, Zquic::SentFrameRef::stream(
	  uint64_t(older->id()), range, false), true);
    }
    // Existing old-path loss work stays ahead of the new validation probe in
    // the retransmit queue, even when PTO reclaims newer packet references.
    blocked->sendAckEliciting(4);
    blocked->ackOnly(4);
    blocked->sentPkts = 5;
    blocked->fillCwnd();
    blocked->directPassive = true;
    blocked->observeCandidate(local, newRemote, 48);
    Zquic::PathData token{blocked->validatingChallenge()};
    unsigned oldCalls = blocked->retransmitCalls;
    uint64_t ptoCount = blocked->diag().tx.ptoCount;
    ZuCHECK(!blocked->congestionAllowance() && blocked->passiveSends == 1,
      "old-path congestion must be full before the lost candidate proof");
    blocked->recoverPTO();
    ZuCHECK(blocked->passiveSends == 2 && blocked->passiveRemote == newRemote &&
	blocked->passiveData == token && blocked->retransmitCalls == oldCalls &&
	blocked->validatingPath() && !blocked->candidateValidated() &&
	blocked->candidateAntiAmp() == 48 * 3 - 2 * 44 &&
	blocked->diag().tx.ptoCount == ptoCount + 1 &&
	older->txUnackdBytes() == 14,
      "PTO must retry candidate proof before old STREAMs while retaining bytes "
      "and respecting the candidate amplification budget");
    Zquic::PktNumSpace::T level;
    Zquic::SentFrameRef ref;
    ZuCHECK(blocked->nextRetransmitRef(level, ref) &&
	ref.kind == Zquic::SentFrameKind::Stream && ref.range().buf,
      "PTO did not retain its older STREAM recovery work");
    ZuCHECK(blocked->pathResponse(token.cspan()) &&
	blocked->activePathRemote() == newRemote,
      "retried candidate proof did not permit authenticated path promotion");
    blocked->teardown();
  }
  link->initServerPath(local, oldRemote);
  link->validatePath();
  link->directPassive = true;
  link->observeCandidate(local, newRemote, 48);
  Zquic::PathData challenge{link->validatingChallenge()};
  ZuCHECK(link->validatingPath() && !link->candidateValidated() &&
      link->passiveSends == 1 && link->passiveRemote == newRemote &&
      !link->queuedControlFrames(),
    "direct passive challenge must retain its validation proof after send");

  link->observeCandidate(local, newRemote, 48);
  ZuCHECK(link->validatingPath() && !link->candidateValidated() &&
      link->validatingChallenge() == challenge.cspan() &&
      link->activePathRemote() == oldRemote && link->passiveSends == 1,
    "another packet from a candidate must not validate it or retire its challenge");

  // Drop the first challenge. A later acknowledged packet makes recovery
  // declare its packet lost; its exact token must remain retryable.
  link->sendAckEliciting(4);
  link->ackOnly(4);
  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  Zquic::SentFrameRef ref;
  Zquic::Frame frame;
  Zquic::PathData retry;
  ZuCHECK(link->nextRetransmitRef(level, ref) &&
      level == Zquic::PktNumSpace::AppData &&
      link->rebuildControl(ref, frame, &retry) &&
      frame.type == Zquic::FrameType::PathChallenge &&
      retry.cspan() == challenge.cspan(),
    "lost direct passive challenge must remain tracked by actual packet recovery");
  link->sentPkts = 5;
  ZuCHECK(link->sendPassiveMigChal() && link->passiveSends == 2 &&
      link->passiveRemote == newRemote && link->validatingPath() &&
      !link->candidateValidated(),
    "challenge retry must preserve the candidate tuple and pending proof");
  ZuCHECK(link->pathResponse(challenge.cspan()) &&
      !link->validatingPath() && link->pathValidated() &&
      link->activePathRemote() == newRemote,
    "only the matching response may promote and validate the candidate");

  link->sendAckEliciting(9);
  link->ackOnly(9);
  ZuCHECK(!link->nextRetransmitRef(level, ref),
    "validated challenge must not remain eligible for recovery");
  link->teardown();
#endif
}

void pathValidationStateMachine()
{
  ZuTestScope(pathValidationStateMachine);

  Zquic::PathChallenge challenge;
  ZuCHECK(challenge.generate() &&
      challenge.valid() &&
      challenge.length() == Zquic::PathChallenge::Length &&
      challenge.equals(challenge.bspan()),
    "PATH_CHALLENGE value generation failed");

#if Zquic_DEBUG
  Zi::Path path = testPath("ZquicStreamPathValidationQLog.sqlog");
  ZiFile::remove(path);
	ZquicLogParams params;
	params.enabled(true).path(path).
	  ringSize(1<<15);

	App app;
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "path-validation qlog init failed");
	ZquicLogger::start();
	ZmRef<TestLink> link = testLink(&app, true);
  ZiSockAddr local{testIPv4(0x0a000001), 4433};
  ZiSockAddr oldRemote{testIPv4(0x0a000002), 50000};
  ZiSockAddr newRemote{testIPv4(0x0a000002), 50001};
  ZiSockAddr otherRemote{testIPv4(0x0a000002), 50002};

  link->initServerPath(local, oldRemote);
  link->validatePath();
  ZuCHECK(link->activePathRemote() == oldRemote,
    "active path remote setup failed");

  link->observePath(local, newRemote);
  ZuBSpan data = link->validatingChallenge();
  uint8_t response[Zquic::PathChallenge::Length]{};
  memcpy(response, data.data(), data.length());
  ZuCHECK(link->validatingPath() &&
      data.length() == Zquic::PathChallenge::Length &&
      link->queuedControlFrames() == 1 &&
      link->activePathRemote() == oldRemote,
    "new path replaced active remote before validation");

  uint8_t bad[Zquic::PathChallenge::Length]{};
  bad[0] = response[0] ^ 0xffU;
  ZuCHECK(!link->pathResponse(ZuBSpan{bad, sizeof(bad)}) &&
      link->validatingPath() &&
      link->activePathRemote() == oldRemote,
    "unmatched PATH_RESPONSE changed path-validation state");

  link->observePath(local, newRemote);
  ZuCHECK(link->queuedControlFrames() == 1,
    "repeated packet from validating path queued duplicate challenge");

  ZuCHECK(link->pathResponse(ZuBSpan{response, sizeof(response)}) &&
      !link->validatingPath() &&
      link->pathValidated() &&
      link->activePathRemote() == newRemote,
    "matching PATH_RESPONSE did not promote candidate path");

  link->observePath(local, otherRemote);
  ZuCHECK(link->validatingPath() &&
      link->activePathRemote() == newRemote,
    "second candidate setup failed");
  link->pathTimeout();
  ZuCHECK(!link->validatingPath() &&
      link->activePathRemote() == newRemote,
    "path-validation timeout did not retain active path");

  link->closeForTest();

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag diag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());
  ZuCHECK(diag.recordsEnqueued >= 6,
    "path-validation qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 7,
    "path-validation qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0,
    "path-validation qlog writer failure");

  ZtString<> qlog = readFile(path);
  ZuCHECK(qlog, "path-validation qlog output missing");
  ZuCHECK(parseJSONSeq(qlog) >= 7,
    "path-validation qlog JSON-SEQ parse failed");
  ZuCHECK(qlog.find<"quic:path_validated">() >= 0,
    "path-validation qlog event missing");
  ZuCHECK(qlog.find<"\"success\":true">() >= 0,
    "path-validation qlog success missing");
  ZuCHECK(qlog.find<"\"success\":false">() >= 0,
    "path-validation qlog failure missing");
  ZuCHECK(qlog.find<"\"vantage\":\"unknown\"">() >= 0,
    "path-validation qlog vantage point missing");
#endif
}

void testPMTUDQLog()
{
  ZuTestScope(testPMTUDQLog);

#if Zquic_DEBUG
  Zi::Path path = testPath("ZquicStreamPMTUDQLog.sqlog");
	ZiFile::remove(path);
	ZquicLogParams params;
	params.enabled(true).path(path).ringSize(1<<15);

	App app{Zquic::BufSize};
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "PMTUD qlog init failed");
	ZquicLogger::start();
	ZmRef<TestLink> link = testLink(&app, true);
  link->initServerPath(
    ZiSockAddr{testIPv4(0x0a000001), 4433},
    ZiSockAddr{testIPv4(0x0a000002), 50000});
  link->validatePath();
  ZuCHECK(link->pathValidated(), "PMTUD qlog path validation setup failed");

  ZuCHECK(link->startPMTUDProbe(1400),
    "PMTUD qlog ACK probe setup failed");
  link->ackPMTUDProbe(1400);
  ZuCHECK(link->activePathMaxUDP() == 1400,
    "PMTUD qlog ACK did not grow active path");

  ZuCHECK(link->startPMTUDProbe(1500),
    "PMTUD qlog loss probe setup failed");
  link->losePMTUDProbe(1500);
  link->closeForTest();

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag diag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());
  ZuCHECK(diag.recordsEnqueued >= 2, "PMTUD qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 3, "PMTUD qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "PMTUD qlog writer failure");

  ZtString<> qlog = readFile(path);
  ZuCHECK(qlog, "PMTUD qlog output missing");
  ZuCHECK(parseJSONSeq(qlog) >= 3, "PMTUD qlog JSON-SEQ parse failed");
  ZuCHECK(qlog.find<"quic:mtu_updated">() >= 0,
    "PMTUD qlog missing mtu_updated");
  ZuCHECK(qlog.find<"\"new\":1400">() >= 0,
    "PMTUD qlog missing ACKed MTU");
  ZuCHECK(qlog.find<"\"new\":1500">() >= 0,
    "PMTUD qlog missing lost probe MTU");
  ZuCHECK(qlog.find<"\"done\":true">() >= 0,
    "PMTUD qlog missing completion flag");
#endif
}

#if Zquic_DEBUG
void testCIDQLog()
{
  ZuTestScope(testCIDQLog);

  Zi::Path path = testPath("ZquicStreamCIDQLog.sqlog");
  ZiFile::remove(path);

	ZquicLogParams params;
	params.enabled(true).path(path).ringSize(1<<15);

	App app;
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "CID qlog init failed");
	ZquicLogger::start();
	ZmRef<TestLink> link = testLink(&app);
  Zquic::ResetToken token{"0123456789abcdef"};
  Zquic::CxnID localCID{"localcid"};
  ZuCHECK(link->addLocalCID(localCID, 1, token),
    "CID qlog local issue setup failed");

  TestCIDRoutes routes;
  link->installLocalCIDRoutes(routes);
  ZuCHECK(routes.adds >= 1, "CID qlog route install did not bind route");

  Zquic::Frame retire;
  retire.type = Zquic::FrameType::RetireCxnID;
  retire.value = 1;
  ZuCHECK(link->rxRetireCxnID(retire),
    "CID qlog retire setup failed");

  Zquic::CxnID peerCID0{"peercid0"};
  Zquic::CxnID peerCID1{"peercid1"};
  Zquic::ResetToken token1{"123456789abcdef0"};
  Zquic::Frame peer;
  peer.type = Zquic::FrameType::NewCxnID;
  peer.value = 0;
  peer.length = peerCID0.length();
  peer.payload = peerCID0;
  peer.resetToken = token;
  ZuCHECK(link->rxNewCxnID(peer),
    "CID qlog peer CID 0 setup failed");
  peer.value = 1;
  peer.offset = 1;
  peer.length = peerCID1.length();
  peer.payload = peerCID1;
  peer.resetToken = token1;
  ZuCHECK(link->rxNewCxnID(peer),
    "CID qlog peer CID retire-prior-to setup failed");

  link->closeForTest();

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag diag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());

  ZuCHECK(diag.recordsEnqueued >= 5, "CID qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 6, "CID qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "CID qlog writer failure");

  ZtString<> qlog = readFile(path);
  ZuCHECK(qlog, "CID qlog output missing");
  ZuCHECK(parseJSONSeq(qlog) >= 6, "CID qlog JSON-SEQ parse failed");
  ZuCHECK(qlog.find<"quic:connection_id_updated">() >= 0,
    "CID qlog event missing");
  ZuCHECK(qlog.find<"\"initiator\":\"local\"">() >= 0,
    "CID qlog missing local initiator");
  ZuCHECK(qlog.find<"\"initiator\":\"remote\"">() >= 0,
    "CID qlog missing remote initiator");
  ZuCHECK(qlog.find<"\"new\":\"6C6F63616C636964\"">() >= 0,
    "CID qlog missing issued local CID");
  ZuCHECK(qlog.find<"\"old\":\"6C6F63616C636964\"">() >= 0,
    "CID qlog missing retired local CID");
  ZuCHECK(qlog.find<"\"new\":\"7065657263696430\"">() >= 0 &&
      qlog.find<"\"old\":\"7065657263696430\"">() >= 0 &&
      qlog.find<"\"new\":\"7065657263696431\"">() >= 0,
    "CID qlog missing peer issue/retire sequence");
}

void testAckECNValidateDisable()
{
  ZuTestScope(testAckECNValidateDisable);

  Zi::Path path = testPath("ZquicStreamECNQLog.sqlog");
	ZiFile::remove(path);
	ZquicLogParams params;
	params.enabled(true).path(path).ringSize(1<<15);

	App app;
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "ECN qlog init failed");
	ZquicLogger::start();
	ZmRef<TestLink> link = testLink(&app);
  link->enableECN();
  ZuCHECK(!link->ecnDisabled(), "ECN did not enable for validation test");
  ZuCHECK(link->receiveMarked(1, Zquic::EcnMark::ECT0) &&
      link->receiveMarked(2, Zquic::EcnMark::CE),
    "runtime ECN receive marking failed");
  Zquic::LinkDiag diag = link->diag();
  ZuCHECK(diag.rx.ecnRx[Zquic::PktNumSpace::AppData].ect0 == 1 &&
      diag.rx.ecnRx[Zquic::PktNumSpace::AppData].ce == 1,
    "runtime ECN receive diagnostics mismatch");
  Zquic::PktBuild build;
  ZuCHECK(link->writePendingAck(build) &&
      build.count() == 1 &&
      build.data()[0].length() > 0,
    "runtime pending ACK_ECN build failed");
  Zquic::Frame frame;
  unsigned used = 0;
  ZuCHECK(!Zquic::FrameCodec::parse(
      build.data()[0],
      frame, used) &&
      frame.type == Zquic::FrameType::Ack &&
      frame.ackECN.ect0 == 1 &&
      frame.ackECN.ce == 1,
    "runtime received ECN marks were not emitted in ACK_ECN");

  link->sendECN(0, Zquic::EcnMark::ECT0);
  link->sendECN(1, Zquic::EcnMark::ECT0);
  link->sendECN(2, Zquic::EcnMark::ECT1);
  link->ackECN(2, 2, 1, 0);
  diag = link->diag();
  ZuCHECK(!link->ecnDisabled() &&
      diag.tx.peerAckECN[Zquic::PktNumSpace::AppData].ect0 == 2 &&
      diag.tx.peerAckECN[Zquic::PktNumSpace::AppData].ect1 == 1,
    "valid ACK_ECN did not update runtime diagnostics");
  link->ackECN(2, 1, 1, 0);
  diag = link->diag();
  ZuCHECK(link->ecnDisabled() && diag.tx.ecnValidationFailures == 1,
    "regressing ACK_ECN did not disable ECN");
  link->closeForTest();

  ZmRef<TestLink> missing = testLink(&app);
  missing->enableECN();
  for (unsigned i = 0; i < Zquic::Path::ECNProbeThreshold - 1; ++i) {
    missing->sendECN(i, Zquic::EcnMark::ECT0);
    missing->ackNoECN(i);
  }
  diag = missing->diag();
  ZuCHECK(!missing->ecnDisabled() && diag.tx.ecnValidationFailures == 0,
    "missing ACK_ECN failed before probe budget expired");
  missing->sendECN(
    Zquic::Path::ECNProbeThreshold - 1, Zquic::EcnMark::ECT0);
  missing->ackNoECN(Zquic::Path::ECNProbeThreshold - 1);
  diag = missing->diag();
  ZuCHECK(missing->ecnDisabled() && diag.tx.ecnValidationFailures == 1,
    "missing ACK_ECN did not fail after probe budget expired");
  missing->closeForTest();

  // Feedback cannot validate our ECN path before any locally marked packet.
  // ACK retirement must still proceed when such counters are ignored.
  ZmRef<TestLink> unmarked = testLink(&app);
  unmarked->enableECN();
  unmarked->sendAckEliciting(0);
  unmarked->ackECN(0, 2, 0, 0);
  diag = unmarked->diag();
  ZuCHECK(!unmarked->ecnDisabled() && !diag.tx.ecnValidationFailures &&
      !diag.tx.bytesInFlight,
    "ACK_ECN without locally marked packets changed ECN state or lost ACK retirement");
  unmarked->closeForTest();

  ZmRef<TestLink> impossible = testLink(&app);
  impossible->enableECN();
  impossible->sendECN(0, Zquic::EcnMark::ECT0);
  diag = impossible->diag();
  uint64_t inFlight = diag.tx.bytesInFlight;
  unsigned queued = impossible->txFlushQueued;
  impossible->ackECN(0, 2, 0, 0);
  diag = impossible->diag();
  ZuCHECK(impossible->ecnDisabled() &&
      diag.tx.ecnValidationFailures == 1 &&
      diag.tx.bytesInFlight < inFlight &&
      impossible->txFlushQueued == queued + 1,
    "impossible ACK_ECN did not disable ECN while preserving ACK processing");
  impossible->closeForTest();

  ZmRef<TestLink> ce = testLink(&app);
  ce->enableECN();
  ce->sendECN(0, Zquic::EcnMark::ECT0);
  ce->sendECN(1, Zquic::EcnMark::ECT0);
  diag = ce->diag();
  uint64_t cwnd = diag.tx.congestionWindow;
  ce->ackECN(1, 1, 0, 1);
  diag = ce->diag();
  Zquic::PathDiag pathDiag = ce->pathDiag();
  ZuCHECK(!ce->ecnDisabled() &&
      diag.tx.peerAckECN[Zquic::PktNumSpace::AppData].ce == 1 &&
      diag.tx.congestionWindow < cwnd &&
      pathDiag.ecnCEEvents == 1 &&
      pathDiag.ecnCEBytes == 2400,
    "CE ACK_ECN did not drive congestion response and path diagnostics");
  ce->closeForTest();

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag qdiag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());

  ZuCHECK(qdiag.recordsEnqueued >= 3, "ECN qlog enqueue mismatch");
  ZuCHECK(qdiag.recordsWritten >= 4, "ECN qlog write mismatch");
  ZuCHECK(qdiag.writerFailures == 0, "ECN qlog writer failure");

  ZtString<> qlog = readFile(path);
  ZuCHECK(qlog, "ECN qlog output missing");
  ZuCHECK(parseJSONSeq(qlog) >= 4, "ECN qlog JSON-SEQ parse failed");
  ZuCHECK(qlog.find<"quic:ecn_state_updated">() >= 0,
    "ECN qlog event missing");
  ZuCHECK(qlog.find<"\"old\":\"unknown\"">() >= 0 &&
      qlog.find<"\"new\":\"testing\"">() >= 0,
    "ECN qlog missing testing state");
  ZuCHECK(qlog.find<"\"old\":\"testing\"">() >= 0 &&
      qlog.find<"\"new\":\"capable\"">() >= 0,
    "ECN qlog missing capable state");
  ZuCHECK(qlog.find<"\"old\":\"testing\"">() >= 0 &&
      qlog.find<"\"new\":\"failed\"">() >= 0,
    "ECN qlog missing failed state");
  ZuCHECK(qlog.find<"counter_exceeds_ack">() < 0,
    "ECN qlog leaked private validation reason");
}
#endif

void testBlockedFrameDedup()
{
  ZuTestScope(testBlockedFrameDedup);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  ZuCHECK(client->queueDataBlocked(1024) &&
      !client->queueDataBlocked(1024) &&
      client->queuedControlFrames() == 1,
    "pending DATA_BLOCKED duplicate was queued");
  (void)client->flushControlSends();
  ZuCHECK(
      !client->queuedControlFrames() &&
      !client->queueDataBlocked(1024) &&
      client->queueDataBlocked(2048) &&
      client->queuedControlFrames() == 1,
    "sent DATA_BLOCKED duplicate suppression mismatch");

  ZmRef<TestLink> streamLink = testLink(&app);
  auto stream = streamLink->stream(Zquic::StreamType::Duplex);
  ZuCHECK(stream &&
      streamLink->queueDataBlocked(uint64_t(stream->id()), 4096) &&
      !streamLink->queueDataBlocked(uint64_t(stream->id()), 4096) &&
      streamLink->queuedControlFrames() == 1,
    "pending STREAM_DATA_BLOCKED duplicate was queued");
  (void)streamLink->flushControlSends();
  ZuCHECK(
      !streamLink->queuedControlFrames() &&
      !streamLink->queueDataBlocked(uint64_t(stream->id()), 4096) &&
      streamLink->queueDataBlocked(uint64_t(stream->id()), 8192) &&
      streamLink->queuedControlFrames() == 1,
    "sent STREAM_DATA_BLOCKED duplicate suppression mismatch");

  ZmRef<TestLink> limitLink = testLink(&app);
  limitLink->setPeerStreamLimit(Zquic::StreamType::Duplex, 0);
  (void)limitLink->stream(Zquic::StreamType::Duplex);
  ZuCHECK(limitLink->queuedControlFrames() == 1 &&
      !limitLink->queueStreamsBlocked(Zquic::StreamType::Duplex, 0) &&
      limitLink->queuedControlFrames() == 1,
    "pending STREAMS_BLOCKED duplicate was queued");
  (void)limitLink->flushControlSends();
  ZuCHECK(
      !limitLink->queuedControlFrames() &&
      limitLink->queueStreamsBlocked(Zquic::StreamType::Duplex, 0) &&
      limitLink->queuedControlFrames() == 1,
    "sent STREAMS_BLOCKED was not requeued");
  (void)limitLink->flushControlSends();
  ZuCHECK(
      !limitLink->queuedControlFrames() &&
      limitLink->queueStreamsBlocked(Zquic::StreamType::Duplex, 8) &&
      limitLink->queuedControlFrames() == 1,
    "sent STREAMS_BLOCKED duplicate suppression mismatch");
}

void testKeyedControlReplacement()
{
  ZuTestScopeRT(testKeyedControlReplacement);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  Zquic_CheckRT_1(link->queueMaxData(1024) &&
      !link->queueMaxData(1024) &&
      link->queueMaxData(2048) &&
      link->queuedControlFrames() == 1,
    "MAX_DATA keyed replacement mismatch");

  ZmRef<TestLink> streams = testLink(&app);
  Zquic_CheckRT_1(streams->queueStreamsBlocked(Zquic::StreamType::Duplex, 7) &&
      !streams->queueStreamsBlocked(Zquic::StreamType::Duplex, 7) &&
      streams->queueStreamsBlocked(Zquic::StreamType::Duplex, 8) &&
      streams->queuedControlFrames() == 1,
    "STREAMS_BLOCKED keyed replacement mismatch");

  ZmRef<TestLink> path = testLink(&app);
  for (unsigned i = 0; i < TestLink::PathResponseMax + 4; ++i)
    Zquic_CheckRT_1(path->queuePathResponse(i + 1), "PATH_RESPONSE queue failed");
  Zquic_CheckRT_1(path->queuedControlFrames() ==
      TestLink::PathResponseMax,
    "PATH_RESPONSE FIFO exceeded retention cap");
}

void testControlInvalidation()
{
  ZuTestScope(testControlInvalidation);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  ZuCHECK(stream &&
      link->queueMaxStreamData(
	uint64_t(stream->id()), stream->rxCreditLimit()) &&
      link->queuedControlFrames() == 1,
    "MAX_STREAM_DATA control setup failed");
  uint8_t b[128];
  Zquic::Frame frame;
  int n = Zquic::FrameCodec::writeResetStream(
    b, sizeof(b), uint64_t(stream->id()), 7, 0);
  ZuCHECK(parseFrame(b, n, frame) && link->receiveFrame(frame) == 0,
    "stream-control invalidation setup failed");
  Zquic::SentFrameRef refs[4];
  ZuCHECK(!link->flushRecordedRefs(refs, 4) &&
      !link->queuedControlFrames(),
    "stale stream control was not cleared at invalidation");

  ZmRef<TestLink> blocked = testLink(&app);
  ZuCHECK(blocked->queueDataBlocked(1024) &&
      blocked->queuedControlFrames() == 1,
    "DATA_BLOCKED setup failed");
  blocked->grantDataCredit(2048);
  ZuCHECK(!blocked->queuedControlFrames(),
    "DATA_BLOCKED was not cleared when peer credit arrived");
}

void testPeerStreamAcceptance()
{
  ZuTestScope(testPeerStreamAcceptance);

  App app;
  ZmRef<TestLink> server = testLink(&app, true);

  Zquic::Frame frame;
  unsigned used = 0;
  auto packet = streamPkt(0, 0, "req", true, frame, used);
  ZuCHECK(packet, "client STREAM frame setup failed");

  Zquic::BufDiag diag;
  ZuCHECK(server->receiveFrame(frame, packet, &diag) == 0,
    "server failed to receive peer STREAM frame");
  auto accepted = server->findStream(0);
  ZuCHECK(accepted && server->streamedCount == 1 &&
      server->lastStream == accepted &&
      accepted->processed == 1 &&
      accepted->rxComplete() &&
      accepted->finalSize() == 3,
    "peer stream acceptance state mismatch");

  ZmRef<TestLink> client = testLink(&app);
  auto local = client->stream(Zquic::StreamType::Duplex);
  packet = streamPkt(local->id(), 0, "rsp", true, frame, used);
  ZuCHECK(packet,
    "response STREAM frame setup failed");
  ZuCHECK(client->receiveFrame(frame, packet, &diag) == 0 &&
      !client->streamedCount &&
      local->processed == 1 &&
      local->rxComplete(),
    "existing local bidi stream receive mismatch");

  packet = streamPkt(1, 0, "bad", false, frame, used);
  ZuCHECK(packet,
    "local-origin STREAM setup failed");
  ZuCHECK(server->receiveFrame(frame, packet, &diag) < 0 && !server->findStream(1),
    "server accepted local-origin peer stream ID");

  ZmRef<TestLink> gap = testLink(&app, true);
  gap->setLocalStreamLimit(Zquic::StreamType::Duplex, 3);
  packet = streamPkt(8, 0, "hi", true, frame, used);
  ZuCHECK(packet && gap->receiveFrame(frame, packet) == 0 &&
      gap->peerStreamsOpened(Zquic::StreamType::Duplex) == 3 &&
      gap->findStream(8),
    "higher peer stream was not accepted");
  packet = streamPkt(4, 0, "lo", true, frame, used);
  ZuCHECK(packet && gap->receiveFrame(frame, packet) == 0,
    "implicit lower peer stream was rejected after higher stream");
  auto lower = gap->findStream(4);
  ZuCHECK(lower && lower->processed == 1 && lower->rxComplete() &&
      !gap->diag().rx.closedStreamFrames &&
      !gap->diag().rx.invalidStreamFrames,
    "implicit lower peer stream was treated as closed or invalid");
}

void testStreamCountLimits()
{
  ZuTestScope(testStreamCountLimits);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  client->setPeerStreamLimit(Zquic::StreamType::Duplex, 1);

  auto first = client->stream(Zquic::StreamType::Duplex);
  ZuCHECK(first && first->id() == 0 &&
      client->localStreamsOpened(Zquic::StreamType::Duplex) == 1 &&
      client->streamCount() == 1,
    "first stream under peer limit did not open");
  auto blocked = client->stream(Zquic::StreamType::Duplex);
  ZuCHECK(!blocked &&
      client->localStreamsBlocked(Zquic::StreamType::Duplex) &&
      client->queuedLocalStreams(Zquic::StreamType::Duplex) == 1 &&
      client->streamCount() == 1,
    "stream over peer limit was not queued");

  uint8_t b[32];
  int n = Zquic::FrameCodec::writeMaxStreams(
    b, sizeof(b), Zquic::StreamType::Duplex, 2);
  Zquic::Frame frame;
  unsigned used = 0;
  ZuCHECK(n > 0 && !Zquic::FrameCodec::parse(
      ZuBSpan{b, unsigned(n)}, frame, used),
    "MAX_STREAMS setup failed");
  ZuCHECK(client->applyMaxStreams(frame) &&
      !client->queuedLocalStreams(Zquic::StreamType::Duplex) &&
      client->localStreamsOpened(Zquic::StreamType::Duplex) == 2 &&
      client->streamCount() == 2 &&
      client->streamedCount == 1 &&
      client->lastStream &&
      client->lastStream->id() == 4,
    "MAX_STREAMS did not open queued local stream");

  ZmRef<TestLink> server = testLink(&app, true);
  server->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  auto packet = streamPkt(0, 0, "a", false, frame, used);
  ZuCHECK(packet,
    "first peer STREAM setup failed");
  ZuCHECK(server->receiveFrame(frame, packet) == 0 &&
      server->peerStreamsOpened(Zquic::StreamType::Duplex) == 1 &&
      server->findStream(0),
    "first peer stream under local limit did not open");

  packet = streamPkt(4, 0, "b", true, frame, used);
  ZuCHECK(packet,
    "second peer STREAM setup failed");
  ZuCHECK(server->receiveFrame(frame, packet) < 0 &&
      server->peerStreamsOpened(Zquic::StreamType::Duplex) == 1 &&
      !server->findStream(4),
    "peer stream count limit was not enforced");

  server->setLocalStreamLimit(Zquic::StreamType::Duplex, 2);
  ZuCHECK(server->receiveFrame(frame, packet) == 0 &&
      server->peerStreamsOpened(Zquic::StreamType::Duplex) == 2 &&
      server->findStream(4),
    "extended local stream count did not admit peer stream");

  server->setLocalStreamLimit(Zquic::StreamType::Simplex, 1);
  packet = streamPkt(2, 0, "u", true, frame, used);
  ZuCHECK(packet,
    "first peer uni STREAM setup failed");
  ZuCHECK(server->receiveFrame(frame, packet) == 0 &&
      server->peerStreamsOpened(Zquic::StreamType::Simplex) == 1 &&
      server->findStream(2),
    "first peer uni stream under local limit did not open");

  packet = streamPkt(6, 0, "v", true, frame, used);
  ZuCHECK(packet,
    "second peer uni STREAM setup failed");
  ZuCHECK(server->receiveFrame(frame, packet) == 0 &&
      server->peerStreamsOpened(Zquic::StreamType::Simplex) == 2 &&
      server->localStreamLimit(Zquic::StreamType::Simplex) == 3 &&
      server->findStream(6),
    "completed peer uni stream did not return stream-count credit");

  ZmRef<TestLink> duplexServer = testLink(&app, true);
  duplexServer->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  unsigned queuedControls = duplexServer->queuedControlFrames();
  unsigned queuedFlushes = duplexServer->txFlushQueued;
  packet = streamPkt(0, 0, "req", true, frame, used);
  ZuCHECK(packet && duplexServer->receiveFrame(frame, packet) == 0,
    "peer bidi stream receive setup failed");
  auto peerDuplex = duplexServer->findStream(0);
  ZuCHECK(peerDuplex && duplexServer->localStreamLimit(Zquic::StreamType::Duplex) == 2 &&
      duplexServer->queuedControlFrames() == queuedControls + 1 &&
      duplexServer->txFlushQueued == queuedFlushes + 1,
    "request FIN did not queue MAX_STREAMS before the response");
  packet = streamPkt(4, 0, "next", false, frame, used);
  ZuCHECK(packet && duplexServer->receiveFrame(frame, packet) == 0 &&
      duplexServer->findStream(4),
    "next request was blocked by the outstanding response");
  duplexServer->initServerPath();
  duplexServer->pathReceived(1200);
  duplexServer->grantDataCredit(20000);
  peerDuplex->txCredit(20000);
  {
    auto tx = peerDuplex->txStream_();
    tx << "rsp" << Zi::flush();
  }
  peerDuplex->fin();
  ZuCHECK(peerDuplex->txRangeCount() == 1 &&
      peerDuplex->txBufferedBytes() == 3 &&
      peerDuplex->txCreditAvailable() >= 3 &&
      peerDuplex->finSent(),
    "peer bidi response was not queued for transmit");
  ZuCHECK(duplexServer->flushCongestedStream(peerDuplex),
    "peer bidi response flush failed");
  ZuCHECK(peerDuplex->finDequeued(),
    "peer bidi response FIN was not dequeued");
  ZuCHECK(duplexServer->localStreamLimit(Zquic::StreamType::Duplex) == 2,
    "response FIN returned stream-count credit twice");
  duplexServer->teardown();

  ZmRef<TestLink> txFirstServer = testLink(&app, true);
  txFirstServer->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  packet = streamPkt(0, 0, "req", false, frame, used);
  ZuCHECK(packet && txFirstServer->receiveFrame(frame, packet) == 0,
    "Tx-first peer bidi stream receive setup failed");
  auto txFirst = txFirstServer->findStream(0);
  txFirstServer->initServerPath();
  txFirstServer->pathReceived(1200);
  txFirstServer->grantDataCredit(20000);
  txFirst->txCredit(20000);
  {
    auto tx = txFirst->txStream_();
    tx << "rsp" << Zi::flush();
  }
  txFirst->fin();
  ZuCHECK(txFirstServer->flushCongestedStream(txFirst) &&
      txFirst->finDequeued() &&
      txFirstServer->localStreamLimit(Zquic::StreamType::Duplex) == 1,
    "Tx-first peer bidi stream returned credit before Rx close");
  queuedControls = txFirstServer->queuedControlFrames();
  packet = streamPkt(0, 3, {}, true, frame, used);
  ZuCHECK(packet && txFirstServer->receiveFrame(frame, packet) == 0 &&
      txFirstServer->localStreamLimit(Zquic::StreamType::Duplex) == 2 &&
      txFirstServer->queuedControlFrames() == queuedControls + 1,
    "Tx-first peer bidi stream did not return one credit on Rx close");
  ZuCHECK(txFirstServer->receiveFrame(frame, packet) == 0 &&
      txFirstServer->localStreamLimit(Zquic::StreamType::Duplex) == 2 &&
      txFirstServer->queuedControlFrames() == queuedControls + 1,
    "duplicate peer FIN returned stream-count credit twice");
  txFirstServer->teardown();

  ZmRef<TestLink> resetServer = testLink(&app, true);
  resetServer->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  n = Zquic::FrameCodec::writeResetStream(b, sizeof(b), 0, 1, 0);
  ZuCHECK(n > 0 && !Zquic::FrameCodec::parse(ZuBSpan{b, unsigned(n)}, frame, used) &&
      resetServer->receiveFrame(frame) == 0,
    "peer bidi reset stream receive setup failed");
  auto peerReset = resetServer->lastStream;
  ZuCHECK(peerReset &&
      resetServer->localStreamLimit(Zquic::StreamType::Duplex) == 2,
    "peer reset did not return stream-count credit before local reset");
  resetServer->initServerPath();
  resetServer->pathReceived(1200);
  peerReset->reset(1);
  ZuCHECK(resetServer->flushControlSends() && peerReset->resetSent() &&
      resetServer->localStreamLimit(Zquic::StreamType::Duplex) == 2,
    "local reset changed the credit returned on peer reset");
  unsigned resetControls = resetServer->queuedControlFrames();
  peerReset->reset(1);
  ZuCHECK(resetServer->localStreamLimit(Zquic::StreamType::Duplex) == 2 &&
      resetServer->queuedControlFrames() == resetControls,
    "duplicate local reset returned stream-count credit twice");
  resetServer->teardown();
}

void testStreamCreditBatches()
{
  ZuTestScope(testStreamCreditBatches);

  App app;
  auto server = testLink(&app, true);
  auto type = Zquic::StreamType::Duplex;
  server->setLocalStreamLimit(type, 8);
  const unsigned flushes = server->txFlushQueued;
  Zquic::Frame frame;
  unsigned used = 0;
  for (unsigned id : {0U, 4U, 8U}) {
    auto packet = streamPkt(id, 0, "a", true, frame, used);
    ZuCHECK(packet && server->receiveFrame(frame, packet) == 0 &&
	server->lastStream->creditReturned(),
      "request FIN did not earn stream credit on Rx");
  }
  ZuCHECK(server->localStreamLimit(type) == 8 && server->txFlushQueued == flushes,
    "ample advertised stream allowance still woke Tx");

  auto packet = streamPkt(12, 0, "a", false, frame, used);
  ZuCHECK(packet && server->receiveFrame(frame, packet) == 0 &&
      server->localStreamLimit(type) == 11 && server->txFlushQueued == flushes + 1,
    "opening a stream at low water did not publish the three earned credits");

  Zquic::Frame blocked;
  blocked.type = Zquic::FrameType::StreamsBlocked;
  blocked.streamType = type;
  blocked.value = 11;
  ZuCHECK(server->receiveStreamsBlocked(blocked) && server->txFlushQueued == flushes + 1,
    "blocked peer without earned credit triggered an empty update");
  packet = streamPkt(12, 1, {}, true, frame, used);
  ZuCHECK(packet && server->receiveFrame(frame, packet) == 0 &&
      server->localStreamLimit(type) == 12 && server->txFlushQueued == flushes + 2,
    "blocked peer did not get the next earned credit immediately");

  packet = streamPkt(16, 0, "a", true, frame, used);
  ZuCHECK(packet && server->receiveFrame(frame, packet) == 0 &&
      server->receiveStreamsBlocked(blocked) && server->txFlushQueued == flushes + 2,
    "stale STREAMS_BLOCKED bypassed the low-water mark");
  blocked.value = 12;
  ZuCHECK(server->receiveStreamsBlocked(blocked) && server->localStreamLimit(type) == 13 &&
      server->txFlushQueued == flushes + 3,
    "current STREAMS_BLOCKED did not publish already earned credit");
  server->teardown();
}

void testResetStopFrames()
{
  ZuTestScope(testResetStopFrames);

  App app;
  uint8_t b[128];
  Zquic::Frame frame;
  unsigned used = 0;

  ZmRef<TestLink> server = testLink(&app, true);
  int n = Zquic::FrameCodec::writeResetStream(b, sizeof(b), 0, 7, 0);
  ZuCHECK(n > 0 && !Zquic::FrameCodec::parse(
      ZuBSpan{b, unsigned(n)}, frame, used),
    "RESET_STREAM setup failed");
  ZuCHECK(server->receiveFrame(frame) == 0, "server rejected peer RESET_STREAM");
  auto reset = server->lastStream;
  ZuCHECK(reset &&
      server->streamedCount == 1 &&
      reset->resetReceived() &&
      reset->rxError() == Zquic::StreamError::Reset &&
      reset->rxAppError() == 7 &&
      reset->rxComplete() &&
      !reset->finalSize(),
    "RESET_STREAM state mismatch");

  ZmRef<TestLink> client = testLink(&app);
  auto local = client->stream(Zquic::StreamType::Duplex);
  n = Zquic::FrameCodec::writeStopSending(b, sizeof(b), local->id(), 9);
  ZuCHECK(n > 0 && !Zquic::FrameCodec::parse(
      ZuBSpan{b, unsigned(n)}, frame, used),
    "STOP_SENDING setup failed");
  ZuCHECK(client->receiveFrame(frame) == 0 &&
      local->stopReceived() &&
      local->txError() == Zquic::StreamError::Stop &&
      local->txAppError() == 9,
    "STOP_SENDING state mismatch");

  auto delivered = client->stream(Zquic::StreamType::Duplex);
  auto packet = streamPkt(delivered->id(), 0, "hello", false, frame, used);
  ZuCHECK(packet &&
      delivered->receiveFrame(frame, packet),
    "delivered STREAM setup failed");
  n = Zquic::FrameCodec::writeResetStream(b, sizeof(b), delivered->id(), 1, 3);
  ZuCHECK(n > 0 && !Zquic::FrameCodec::parse(
      ZuBSpan{b, unsigned(n)}, frame, used),
    "final-size violating RESET_STREAM setup failed");
  ZuCHECK(!delivered->receiveReset(frame),
    "RESET_STREAM final-size violation was accepted");
}

void testLocalResetStopSend()
{
  ZuTestScope(testLocalResetStopSend);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  Zquic::SentFrameRef refs[2];

  auto reset = link->stream(Zquic::StreamType::Duplex);
  {
    auto tx = reset->txStream_();
    tx << "abc" << Zi::flush();
  }
  reset->reset(42);
  ZuCHECK(reset->resetSent() &&
      reset->txError() == Zquic::StreamError::Reset &&
      reset->txAppError() == 42 &&
      !reset->txRangeCount() && !reset->txBufferedBytes() && !reset->txQueueCount() &&
      link->queuedControlFrames() == 1,
    "local RESET_STREAM did not queue control state");
  unsigned n = link->flushSentRefs(refs, 2);
  ZuCHECK(n == 1 &&
      refs[0].kind == Zquic::SentFrameKind::Control &&
      refs[0].controlType() == Zquic::FrameType::ResetStream &&
      refs[0].streamID == uint64_t(reset->id()) &&
      refs[0].value() == 42 &&
      !refs[0].length &&
      !link->queuedControlFrames(),
    "unsent application bytes entered RESET_STREAM final size");
  Zquic::Frame rebuilt;
  ZuCHECK(link->rebuildControl(refs[0], rebuilt) &&
      rebuilt.type == Zquic::FrameType::ResetStream &&
      rebuilt.streamID == uint64_t(reset->id()) &&
      rebuilt.errorCode == 42 &&
      !rebuilt.length,
    "local RESET_STREAM retransmit rebuild failed");
  ZuCHECK(!reset->ackReset(42, 3) && reset->ackReset(42, 0),
    "RESET_STREAM acknowledgement used queued application extent");

  auto partial = link->stream(Zquic::StreamType::Duplex);
  partial->txCredit(2);
  link->grantDataCredit(6);
  {
    auto tx = partial->txStream_();
    tx << "abcdef" << Zi::flush();
  }
  n = link->flushSentRefs(refs, 2);
  ZuCHECK(n == 1 && refs[0].kind == Zquic::SentFrameKind::Stream &&
      refs[0].length == 2 && partial->txBufferedBytes() == 4,
    "partial STREAM transmission did not stop at peer credit");
  ZuCHECK(partial->recordTxUnackd(0, 2, false),
    "partial STREAM recovery range setup failed");
  partial->reset(43);
  ZuCHECK(!partial->txRangeCount() && !partial->txBufferedBytes() &&
      !partial->txQueueCount() && !partial->txUnackdCount(),
    "RESET_STREAM retained unsent or recovery ranges");
  n = link->flushSentRefs(refs, 2);
  ZuCHECK(n == 1 && refs[0].controlType() == Zquic::FrameType::ResetStream &&
      refs[0].streamID == uint64_t(partial->id()) && refs[0].length == 2 &&
      link->rebuildControl(refs[0], rebuilt) && rebuilt.length == 2 &&
      !partial->ackReset(43, 6) && partial->ackReset(43, 2),
    "flow-stalled RESET_STREAM included unsent bytes in final size");

  auto stop = link->stream(Zquic::StreamType::Duplex);
  stop->stop(9);
  ZuCHECK(stop->stopSent() &&
      stop->rxError() == Zquic::StreamError::Stop &&
      stop->rxAppError() == 9 &&
      link->queuedControlFrames() == 1,
    "local STOP_SENDING did not queue control state");
  n = link->flushSentRefs(refs, 2);
  ZuCHECK(n == 1 &&
      refs[0].kind == Zquic::SentFrameKind::Control &&
      refs[0].controlType() == Zquic::FrameType::StopSending &&
      refs[0].streamID == uint64_t(stop->id()) &&
      refs[0].value() == 9,
    "local STOP_SENDING sent ref mismatch");
  ZuCHECK(link->rebuildControl(refs[0], rebuilt) &&
      rebuilt.type == Zquic::FrameType::StopSending &&
      rebuilt.streamID == uint64_t(stop->id()) &&
      rebuilt.errorCode == 9,
    "local STOP_SENDING retransmit rebuild failed");

  link->sendControlRef(1, refs[0]);
  link->sendControlRef(2, refs[0]);
  link->sendAckEliciting(5);
  link->ackOnly(1);
  link->ackOnly(5);
  Zquic::SentFrameRef ref;
  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  ZuCHECK(!link->nextRetransmitRef(level, ref),
    "ACKd STOP_SENDING was retransmitted after later loss");
  link->teardown();

  ZmRef<TestLink> lost = testLink(&app);
  auto lostStop = lost->stream(Zquic::StreamType::Duplex);
  lostStop->stop(11);
  n = lost->flushSentRefs(refs, 2);
  ZuCHECK(n == 1 &&
      refs[0].kind == Zquic::SentFrameKind::Control &&
      refs[0].controlType() == Zquic::FrameType::StopSending,
    "lost STOP_SENDING sent ref setup failed");
  lost->sendControlRef(2, refs[0]);
  lost->sendAckEliciting(5);
  lost->ackOnly(5);
  ZuCHECK(lost->nextRetransmitRef(level, ref) &&
      ref.kind == Zquic::SentFrameKind::Control &&
      ref.controlType() == Zquic::FrameType::StopSending &&
      ref.streamID == uint64_t(lostStop->id()) &&
      !lost->nextRetransmitRef(level, ref),
    "lost STOP_SENDING did not queue one retransmit");
  lost->teardown();
}

void testMaxBlockedValidate()
{
  ZuTestScope(testMaxBlockedValidate);

  App app;
  uint8_t b[128];
  Zquic::Frame frame;

  ZmRef<TestLink> client = testLink(&app);
  auto localDuplex = client->stream(Zquic::StreamType::Duplex);
  auto localUni = client->stream(Zquic::StreamType::Simplex);
  int n = Zquic::FrameCodec::writeMaxStreamData(
    b, sizeof(b), localDuplex->id(), 4096);
  ZuCHECK(parseFrame(b, n, frame) && client->applyMaxStreamData(frame) &&
      localDuplex->txCreditLimit() == 4096,
    "MAX_STREAM_DATA did not extend local bidirectional stream credit");

  n = Zquic::FrameCodec::writeMaxStreamData(b, sizeof(b), 8, 4096);
#if Zquic_DEBUG
  uint64_t invalidMax = client->diag().rx.streamMaxInvalidRx;
#endif
  ZuCHECK(parseFrame(b, n, frame) && client->applyMaxStreamData(frame) &&
      !client->findStream(8),
    "MAX_STREAM_DATA for uninitiated local stream was not diagnosed");
#if Zquic_DEBUG
  ZuCHECK(client->diag().rx.streamMaxInvalidRx == invalidMax + 1,
    "uninitiated local MAX_STREAM_DATA diagnostics mismatch");
#endif

  n = Zquic::FrameCodec::writeMaxStreamData(
    b, sizeof(b), localUni->id(), 4096);
  ZuCHECK(parseFrame(b, n, frame) && client->applyMaxStreamData(frame),
    "MAX_STREAM_DATA for local unidirectional sender was rejected");

  n = Zquic::FrameCodec::writeMaxStreamData(b, sizeof(b), 3, 4096);
#if Zquic_DEBUG
  invalidMax = client->diag().rx.streamMaxInvalidRx;
#endif
  ZuCHECK(parseFrame(b, n, frame) && client->applyMaxStreamData(frame) &&
      !client->findStream(3),
    "MAX_STREAM_DATA for peer unidirectional stream was not diagnosed");
#if Zquic_DEBUG
  ZuCHECK(client->diag().rx.streamMaxInvalidRx == invalidMax + 1,
    "peer unidirectional MAX_STREAM_DATA diagnostics mismatch");
#endif

  ZmRef<TestLink> server = testLink(&app, true);
  server->setLocalStreamLimit(Zquic::StreamType::Duplex, 2);
  n = Zquic::FrameCodec::writeMaxStreamData(b, sizeof(b), 0, 2048);
  ZuCHECK(parseFrame(b, n, frame) && server->applyMaxStreamData(frame) &&
      server->findStream(0) &&
      server->peerStreamsOpened(Zquic::StreamType::Duplex) == 1,
    "MAX_STREAM_DATA did not create valid peer bidirectional stream");

  ZmRef<TestLink> limited = testLink(&app, true);
  limited->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  n = Zquic::FrameCodec::writeMaxStreamData(b, sizeof(b), 4, 2048);
#if Zquic_DEBUG
  invalidMax = limited->diag().rx.streamMaxInvalidRx;
#endif
  ZuCHECK(parseFrame(b, n, frame) && limited->applyMaxStreamData(frame) &&
      !limited->findStream(4),
    "MAX_STREAM_DATA beyond local stream limit was not diagnosed");
#if Zquic_DEBUG
  ZuCHECK(limited->diag().rx.streamMaxInvalidRx == invalidMax + 1,
    "over-limit MAX_STREAM_DATA diagnostics mismatch");
#endif

  n = Zquic::FrameCodec::writeDataBlocked(
    b, sizeof(b), server->rxDataCreditLimit());
  ZuCHECK(parseFrame(b, n, frame) && server->receiveDataBlocked(frame),
    "DATA_BLOCKED at local receive limit was rejected");
  n = Zquic::FrameCodec::writeDataBlocked(
    b, sizeof(b), server->rxDataCreditLimit() + 1);
  ZuCHECK(parseFrame(b, n, frame) && !server->receiveDataBlocked(frame),
    "DATA_BLOCKED above local receive limit was accepted");

  n = Zquic::FrameCodec::writeStreamsBlocked(
    b, sizeof(b), Zquic::StreamType::Duplex,
    server->localStreamLimit(Zquic::StreamType::Duplex));
  ZuCHECK(parseFrame(b, n, frame) && server->receiveStreamsBlocked(frame),
    "STREAMS_BLOCKED at local advertised peer limit was rejected");
  n = Zquic::FrameCodec::writeStreamsBlocked(
    b, sizeof(b), Zquic::StreamType::Duplex,
    server->localStreamLimit(Zquic::StreamType::Duplex) + 1);
  ZuCHECK(parseFrame(b, n, frame) && !server->receiveStreamsBlocked(frame),
    "STREAMS_BLOCKED above local advertised peer limit was accepted");
}

void testStreamBlockedValidate()
{
  ZuTestScope(testStreamBlockedValidate);

  App app;
  uint8_t b[128];
  Zquic::Frame frame;

  ZmRef<TestLink> server = testLink(&app, true);
  server->setLocalStreamLimit(Zquic::StreamType::Duplex, 2);
  int n = Zquic::FrameCodec::writeStreamDataBlocked(b, sizeof(b), 0, 128);
  ZuCHECK(parseFrame(b, n, frame) &&
      server->rxStreamBlocked(frame) &&
      server->findStream(0) &&
      server->findStream(0)->rxCreditUsed() == 0 &&
      server->rxDataCreditUsed() == 0,
    "valid STREAM_DATA_BLOCKED mutated receive credit");

  n = Zquic::FrameCodec::writeStreamDataBlocked(b, sizeof(b), 0, 64);
  ZuCHECK(parseFrame(b, n, frame) &&
      server->rxStreamBlocked(frame) &&
      server->findStream(0)->rxCreditUsed() == 0 &&
      server->rxDataCreditUsed() == 0,
    "decreasing STREAM_DATA_BLOCKED mutated receive credit");

  n = Zquic::FrameCodec::writeStreamDataBlocked(
    b, sizeof(b), 0, server->findStream(0)->rxCreditLimit() + 1);
  ZuCHECK(parseFrame(b, n, frame) &&
      !server->rxStreamBlocked(frame),
    "STREAM_DATA_BLOCKED beyond stream receive limit was accepted");

  n = Zquic::FrameCodec::writeStreamDataBlocked(b, sizeof(b), 4, 128);
  ZuCHECK(parseFrame(b, n, frame) &&
      server->rxStreamBlocked(frame) &&
      server->findStream(4) &&
      server->peerStreamsOpened(Zquic::StreamType::Duplex) == 2,
    "valid unopened peer STREAM_DATA_BLOCKED did not create stream");

  n = Zquic::FrameCodec::writeStreamDataBlocked(b, sizeof(b), 8, 128);
  ZuCHECK(parseFrame(b, n, frame) &&
      !server->rxStreamBlocked(frame) &&
      !server->findStream(8),
    "STREAM_DATA_BLOCKED opened stream beyond stream-count limit");

  ZmRef<TestLink> client = testLink(&app);
  n = Zquic::FrameCodec::writeStreamDataBlocked(b, sizeof(b), 2, 128);
  ZuCHECK(parseFrame(b, n, frame) &&
      !client->rxStreamBlocked(frame),
    "STREAM_DATA_BLOCKED for local unidirectional stream was accepted");

  ZmRef<TestLink> small = testLink(&app, true);
  small->setLocalStreamLimit(Zquic::StreamType::Duplex, 1);
  n = Zquic::FrameCodec::writeStreamDataBlocked(
    b, sizeof(b), 0, small->rxDataCreditLimit() + 1);
  ZuCHECK(parseFrame(b, n, frame) &&
      !small->rxStreamBlocked(frame),
    "STREAM_DATA_BLOCKED beyond connection receive limit was accepted");
}

void invalidClosedStreamActivity()
{
  ZuTestScopeRT(invalidClosedStreamActivity);

  App app;
  uint8_t b[128];
  Zquic::Frame frame;
  unsigned used = 0;

  ZmRef<TestLink> maxLink = testLink(&app);
  auto local = maxLink->stream(Zquic::StreamType::Duplex);
  local->reset(1);
  Zquic::SentFrameRef sent;
  Zquic_CheckRT_1(maxLink->flushRecordedRefs(&sent, 1) == 1 &&
      sent.kind == Zquic::SentFrameKind::Control &&
      sent.controlType() == Zquic::FrameType::ResetStream,
    "closed-stream fixture did not commit RESET_STREAM");
  int n = Zquic::FrameCodec::writeMaxStreamData(
    b, sizeof(b), uint64_t(local->id()), 4096);
  Zquic_CheckRT_1(parseFrame(b, n, frame) &&
      maxLink->applyMaxStreamData(frame) &&
      !maxLink->closeError(),
    "closed-stream MAX_STREAM_DATA was not ignored");
#if Zquic_DEBUG
  Zquic::LinkDiag diag = maxLink->diag();
  Zquic_CheckRT_1(!diag.rx.invalidStreamFrames &&
      !diag.rx.closedStreamFrames &&
      diag.tx.streamMaxClosedTx == 1 &&
      !diag.rx.suspectStreamCloses,
    "closed-stream MAX_STREAM_DATA diagnostics mismatch");
#endif

  ZmRef<TestLink> resetLink = testLink(&app, true);
  n = Zquic::FrameCodec::writeResetStream(b, sizeof(b), 0, 7, 0);
  Zquic_CheckRT_1(parseFrame(b, n, frame) &&
      resetLink->receiveFrame(frame) == 0 &&
      resetLink->receiveFrame(frame) == 0,
    "duplicate RESET_STREAM final size was not ignored");
#if Zquic_DEBUG
  diag = resetLink->diag();
  Zquic_CheckRT_1(!diag.rx.invalidStreamFrames &&
      !diag.rx.closedStreamFrames &&
      !resetLink->closeError(),
    "duplicate RESET_STREAM diagnostics mismatch");
#endif
  n = Zquic::FrameCodec::writeResetStream(b, sizeof(b), 0, 7, 1);
  Zquic_CheckRT_1(parseFrame(b, n, frame) &&
      resetLink->receiveFrame(frame) == 0 && !resetLink->closeError(),
    "late reset reopened a retired receive direction");

  ZmRef<TestLink> blockedLink = testLink(&app, true);
  n = Zquic::FrameCodec::writeResetStream(b, sizeof(b), 0, 7, 0);
  Zquic_CheckRT_1(parseFrame(b, n, frame) &&
      blockedLink->receiveFrame(frame) == 0,
    "closed STREAM_DATA_BLOCKED reset setup failed");
  n = Zquic::FrameCodec::writeStreamDataBlocked(b, sizeof(b), 0, 0);
  Zquic_CheckRT_1(parseFrame(b, n, frame) &&
      blockedLink->rxStreamBlocked(frame) &&
      !blockedLink->closeError(),
    "closed-stream STREAM_DATA_BLOCKED was not ignored");
#if Zquic_DEBUG
  diag = blockedLink->diag();
  Zquic_CheckRT_1(diag.rx.invalidStreamFrames == 1 &&
      diag.rx.closedStreamFrames == 1,
    "closed-stream STREAM_DATA_BLOCKED diagnostics mismatch");
#endif

  ZmRef<TestLink> dupLink = testLink(&app);
  auto dup = dupLink->stream(Zquic::StreamType::Duplex);
  auto packet = streamPkt(dup->id(), 0, "dup", false, frame, used);
  Zquic_CheckRT_1(packet &&
      dupLink->receiveFrame(frame, packet) == 0,
    "duplicate STREAM setup failed");
  packet = streamPkt(dup->id(), 0, "dup", false, frame, used);
  Zquic_CheckRT_1(packet &&
      dupLink->receiveFrame(frame, packet) == 0 &&
      !dupLink->diag().rx.invalidStreamFrames,
    "ordinary duplicate STREAM was treated as invalid");

  ZmRef<TestLink> threshold = testLink(&app);
  auto noisy = threshold->stream(Zquic::StreamType::Duplex);
  noisy->reset(3);
  Zquic_CheckRT_1(threshold->flushRecordedRefs(&sent, 1) == 1 &&
      sent.kind == Zquic::SentFrameKind::Control &&
      sent.controlType() == Zquic::FrameType::ResetStream,
    "closed-stream threshold fixture did not commit RESET_STREAM");
  n = Zquic::FrameCodec::writeMaxStreamData(
    b, sizeof(b), uint64_t(noisy->id()), 4096);
  Zquic_CheckRT_1(parseFrame(b, n, frame), "threshold frame setup failed");
  for (unsigned i = 0, n = TestLink::suspiciousStreamThreshold(); i < n; ++i)
    Zquic_CheckRT_1(threshold->applyMaxStreamData(frame),
      "closed-stream threshold frame was rejected");
#if Zquic_DEBUG
  diag = threshold->diag();
  Zquic_CheckRT_1(!threshold->closeError() &&
      diag.tx.streamMaxClosedTx == TestLink::suspiciousStreamThreshold() &&
      !diag.rx.suspectStreamCloses,
    "closed-stream MAX_STREAM_DATA was not tracked as benign");
  Zquic_CheckRT_1(threshold->applyMaxStreamData(frame) &&
      threshold->diag().tx.streamMaxClosedTx ==
	TestLink::suspiciousStreamThreshold() + 1 &&
      !threshold->diag().rx.suspectStreamCloses,
    "closed-stream MAX_STREAM_DATA produced suspicious close diagnostics");
#else
  Zquic_CheckRT_1(!threshold->closeError() &&
      threshold->applyMaxStreamData(frame),
    "closed-stream MAX_STREAM_DATA was not handled as benign");
#endif
}

void testStreamGC()
{
  ZuTestScope(testStreamGC);

  App app;

  ZmRef<TestLink> held = testLink(&app);
  auto live = held->stream(Zquic::StreamType::Simplex);
  held->grantDataCredit(32);
  live->txCredit(32);
  Zquic::SentFrameRef refs[4];
  {
    auto tx = live->txStream_();
    tx << "abc" << Zi::flush();
  }
  ZuCHECK(held->flushRecordedRefs(refs, 4) == 1,
    "first stream packet was not recorded");
  live->fin();
  held->scheduleStream(live);
  ZuCHECK(held->flushRecordedRefs(refs, 4) == 1 && live->finDequeued(),
    "final stream packet was not recorded");
  held->ackOnly(1);
  ZuCHECK(live->retiredRx() && !live->retiredTx() && live->txUnackdCount(),
    "FIN ACK retired an earlier outstanding data range");
  held->ackOnly(0);
  ZuCHECK(live->retiredTx() && !live->txUnackdCount(),
    "last data ACK did not retire the send direction");
  held->teardown();

  ZmRef<TestLink> maxLink = testLink(&app);
  auto local = maxLink->stream(Zquic::StreamType::Simplex);
  uint64_t localID = uint64_t(local->id());
  local->fin();
  maxLink->scheduleStream(local);
  ZuCHECK(maxLink->flushRecordedRefs(refs, 4) == 1 && local->finDequeued() &&
      local->txUnackdCount(),
    "closed MAX_STREAM_DATA setup failed");
  local = nullptr;
  maxLink->ackOnly(0);
  ZuCHECK(!maxLink->findStream(int64_t(localID)),
    "closed MAX_STREAM_DATA stream was not reaped");
  // Late frames belong to this live runtime; final teardown retires its tombstones.
  uint8_t b[128];
  Zquic::Frame frame;
  int n = Zquic::FrameCodec::writeMaxStreamData(
    b, sizeof(b), localID, 4096);
  ZuCHECK(parseFrame(b, n, frame) &&
      maxLink->applyMaxStreamData(frame),
    "closed MAX_STREAM_DATA after stream GC was not compact-handled");
#if Zquic_DEBUG
  ZuCHECK(maxLink->diag().tx.streamMaxClosedTx == 1,
    "closed MAX_STREAM_DATA after stream GC diagnostics mismatch");
#endif
  maxLink->teardown();

  ZmRef<TestLink> ackLink = testLink(&app);
  auto ackd = ackLink->stream(Zquic::StreamType::Simplex);
  uint64_t ackdID = uint64_t(ackd->id());
  ackd->fin();
  ackLink->scheduleStream(ackd);
  ZuCHECK(ackLink->flushRecordedRefs(refs, 4) == 1 && ackd->finDequeued() &&
      ackd->txUnackdCount(),
    "ACK-driven stream GC setup failed");
  ackd = nullptr;
  ZuCHECK(!ackLink->findStream(int64_t(ackdID)),
    "send-only stream occupied the receive index");
  ackLink->ackOnly(0);
  ZuCHECK(!ackLink->findStream(int64_t(ackdID)),
    "ACK processing did not reap terminal local stream");
  ackLink->teardown();

  ZmRef<TestLink> rxLink = testLink(&app, true);
  unsigned used = 0;
  auto packet = streamPkt(2, 0, "", true, frame, used);
  ZuCHECK(packet && rxLink->receiveFrame(frame, packet) == 0,
    "peer unidirectional stream GC setup failed");
  ZmRef<TestStream> rx = rxLink->lastStream;
  ZuCHECK(rx && rx->rxComplete(),
    "peer unidirectional stream did not reach terminal receive state");
  ZuCHECK(!rxLink->findStream(2),
    "terminal FIN did not remove peer stream from active index");
  rxLink->lastStream = nullptr;
  rx = nullptr;
  packet = streamPkt(2, 0, "", true, frame, used);
  ZuCHECK(packet && rxLink->receiveFrame(frame, packet) == 0 &&
      !rxLink->diag().rx.closedStreamFrames,
    "duplicate STREAM after stream GC was not compact-handled");
  packet = streamPkt(2, 0, "long", true, frame, used);
  ZuCHECK(packet && rxLink->receiveFrame(frame, packet) == 0 &&
      !rxLink->closeError(),
    "late STREAM after stream GC was not classified as closed");
}

void frameRoleAndSpaceLegality()
{
  ZuTestScope(frameRoleAndSpaceLegality);

  App app;
  ZmRef<TestLink> client = testLink(&app);
  ZmRef<TestLink> server = testLink(&app, true);
  Zquic::Frame frame;

  frame.type = Zquic::FrameType::Ping;
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::Initial, frame) &&
      client->frameLegal(Zquic::PktNumSpace::Handshake, frame) &&
      client->frameLegal(Zquic::PktNumSpace::AppData, frame),
    "PING frame-space legality mismatch");

  frame.reset();
  frame.type = Zquic::FrameType::Stream;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::Initial, frame) &&
      !client->frameLegal(Zquic::PktNumSpace::Handshake, frame) &&
      client->frameLegal(Zquic::PktNumSpace::AppData, frame),
    "STREAM frame-space legality mismatch");

  frame.reset();
  frame.type = Zquic::FrameType::Crypto;
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::Initial, frame) &&
      client->frameLegal(Zquic::PktNumSpace::Handshake, frame) &&
      !client->frameLegal(Zquic::PktNumSpace::AppData, frame),
    "CRYPTO frame-space legality mismatch");

  frame.reset();
  frame.type = Zquic::FrameType::Ack;
  frame.ackRanges.push(Zquic::AckRange{0, 0});
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::Initial, frame),
    "ACK frame-space legality mismatch");
  ZuCHECK(!client->ackValid(Zquic::PktNumSpace::Initial, 0, 0),
    "ACK for unsent packet number was accepted by Tx validation");

  frame.reset();
  frame.type = Zquic::FrameType::NewToken;
  frame.payload = ZuBSpan{"token"};
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::AppData, frame) &&
      !server->frameLegal(Zquic::PktNumSpace::AppData, frame) &&
      !client->frameLegal(Zquic::PktNumSpace::Handshake, frame),
    "NEW_TOKEN role/space legality mismatch");
  frame.payload = {};
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::AppData, frame),
    "empty NEW_TOKEN was accepted");

  frame.reset();
  frame.type = Zquic::FrameType::HandshakeDone;
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::AppData, frame) &&
      !server->frameLegal(Zquic::PktNumSpace::AppData, frame) &&
      !client->frameLegal(Zquic::PktNumSpace::Handshake, frame),
    "HANDSHAKE_DONE role/space legality mismatch");

  frame.reset();
  frame.type = Zquic::FrameType::ApplicationClose;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::Initial, frame) &&
      client->frameLegal(Zquic::PktNumSpace::AppData, frame),
    "APPLICATION_CLOSE frame-space legality mismatch");

  frame.reset();
  frame.type = Zquic::FrameType::Ping;
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::AppData, frame, true) &&
      !client->frameLegal(Zquic::PktNumSpace::Initial, frame, true),
    "0-RTT PING legality mismatch");

  frame.reset();
  frame.type = Zquic::FrameType::Stream;
  ZuCHECK(client->frameLegal(Zquic::PktNumSpace::AppData, frame, true),
    "0-RTT STREAM was rejected");

  frame.reset();
  frame.type = Zquic::FrameType::Ack;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::AppData, frame, true),
    "0-RTT ACK was accepted");

  frame.reset();
  frame.type = Zquic::FrameType::Crypto;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::AppData, frame, true),
    "0-RTT CRYPTO was accepted");

  frame.reset();
  frame.type = Zquic::FrameType::ResetStream;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::AppData, frame, true),
    "0-RTT RESET_STREAM was accepted before cleanup support");

  frame.reset();
  frame.type = Zquic::FrameType::HandshakeDone;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::AppData, frame, true),
    "0-RTT HANDSHAKE_DONE was accepted");

  frame.reset();
  frame.type = Zquic::FrameType::Unknown;
  ZuCHECK(!client->frameLegal(Zquic::PktNumSpace::AppData, frame),
    "unknown extension frame was accepted");
}

void testZeroRTTProtectedSend()
{
  ZuTestScope(testZeroRTTProtectedSend);

  uint8_t secretBytes[32];
  for (unsigned i = 0; i < sizeof(secretBytes); ++i)
    secretBytes[i] = uint8_t(0x80 + i);
  Zquic::TrafficSecret secret;
  ZuCHECK(Zquic::PktProt::deriveSecret(
      secret, &Ztls_::opensslAes128gcmsha256,
      Zquic::byteSpan(secretBytes, sizeof(secretBytes))),
    "0-RTT traffic secret derivation failed");

  App app;
  ZmRef<TestLink> link = testLink(&app);
  ZmRef<ZiIOBuf> sent;
  ZuCHECK(!link->sendZeroRTTProbe(sent) && !sent,
    "0-RTT send succeeded without early keys");
  ZuCHECK(link->installZeroRTTTx(secret),
    "0-RTT Tx key install failed");
  ZuCHECK(link->receiveMarked(0, Zquic::EcnMark::NotECT) &&
      !link->sendZeroRTTProbe(sent, true) && !sent,
    "0-RTT packetization accepted an AppData ACK");
  ZuCHECK(link->sendZeroRTTProbe(sent) && sent && sent->length,
    "0-RTT protected send failed");

  Zquic::LongHdr h;
  ZuCHECK(Zquic::Pkt::parseLong(
      ZuBSpan{sent->data(), sent->length}, h) > 0 &&
      h.type == Zquic::PktType::ZeroRTT && h.pnOffset + h.length == sent->length,
    "0-RTT datagram did not contain exactly one complete long packet");

  Zquic::PktProtState rx;
  ZuCHECK(rx.init(secret, Zquic::PktNumSpace::AppData, false),
    "0-RTT Rx protection state init failed");
  uint64_t pn = 0;
  unsigned payloadOffset = 0;
  int plainLen = Zquic::PktProt::unprotectLong(
    sent->data_(), sent->length, rx, 0, h.pnOffset, pn, payloadOffset);
  ZuCHECK(plainLen >= 1 && pn == 0 && payloadOffset < sent->length &&
      sent->data_()[payloadOffset] == uint8_t(Zquic::FrameType::Ping),
    "0-RTT protected packet did not decrypt to PING");
#if Zquic_DEBUG
  ZuCHECK(link->diag().tx.packetsTx == 1,
    "0-RTT send did not record AppData packet accounting");
#endif
  link->teardown();
}

void testEarlyStreamVisitBound()
{
  ZuTestScopeRT(testEarlyStreamVisitBound);

  App app;
  auto link = testLink(&app);
  Zquic::TrafficSecret secret;
  Zquic_CheckRT_1(trafficSecret(secret, 0xa0) && link->installZeroRTTTx(secret),
    "early stream turn fixture failed key installation");
  for (unsigned i = 0; i < 65; ++i) {
    // Hold enough distinct queue nodes to force a second scheduler turn.
    ZmRef<TestStream> stale =
      new TestLink::Streams::Node{ // @z{suppress: allocation_in_loop}
	link.ptr(), 1000 + int64_t(i) * 4};
    link->scheduleStream(stale);
  }
  auto ready = link->stream(Zquic::StreamType::Duplex);
  ready->fin();
  app.earlyStreamAllowed = true;
  unsigned before = link->txFlushQueued;
  Zquic::SentFrameRef refs[Zquic::SentPkt::MaxFrames];
  Zquic_CheckRT_1(!link->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      link->scheduledStreams() == 2 && link->txFlushQueued == before + 1,
    "early stale cleanup exceeded64 visits or failed to request continuation");
  Zquic_CheckRT_1(link->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      !link->scheduledStreams() && ready->finDequeued(),
    "runnable early stream beyond stale prefix was stranded");

  auto denied = testLink(&app);
  Zquic_CheckRT_1(denied->installZeroRTTTx(secret), "denied early fixture key failure");
  app.earlyStreamAllowed = false;
  ZmRef<TestStream> wake;
  // Production Tx registries retain frame owners through packet recording.
  // These synthetic streams deliberately bypass registry admission limits.
  ZuArray<ZmRef<TestStream>, 70> held;
  for (unsigned i = 0; i < 70; ++i) {
    ZmRef<TestStream> stream =
      new TestLink::Streams::Node{ // @z{suppress: allocation_in_loop}
	denied.ptr(), int64_t(i) * 4};
    stream->fin();
    held.push(stream);
    wake = ZuMv(stream);
  }
  before = denied->txFlushQueued;
  unsigned checks = app.earlyStreamChecks;
  Zquic_CheckRT_1(!denied->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      app.earlyStreamChecks == checks + 64 && denied->scheduledStreams() == 70 &&
      denied->txFlushQueued == before + 1,
    "early denial sweep was not bounded or lost remaining work");
  Zquic_CheckRT_1(!denied->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      app.earlyStreamChecks == checks + 70 && denied->txFlushQueued == before + 1 &&
      !denied->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      app.earlyStreamChecks == checks + 70 && denied->txFlushQueued == before + 1,
    "fully ineligible early streams caused an unbounded/busy sweep");
  ZmRef<TestStream> fresh = new TestLink::Streams::Node{denied.ptr(), 280};
  fresh->fin(); // a new producer notification reopens the completed denial sweep
  checks = app.earlyStreamChecks;
  Zquic_CheckRT_1(!denied->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      app.earlyStreamChecks == checks + 64 &&
      !denied->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      app.earlyStreamChecks == checks + 71,
    "new producer notification did not reopen one bounded early sweep");
  app.earlyStreamAllowed = true;
  denied->scheduleStream(wake);
  Zquic_CheckRT_1(denied->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      denied->scheduledStreams() < 71 && app.earlyStreamChecks > checks + 71,
    "new eligibility notification did not reopen the early sweep");
  denied->teardown();
  link->teardown();
}

static void testEarlyStreamBatch()
{
  ZuTestScope(testEarlyStreamBatch);

  App app;
  Zquic::TrafficSecret secret;
  ZuCHECK(trafficSecret(secret, 0xa0), "early stream batch key derivation failed");
  constexpr unsigned size = 6000;
  ZtArray<uint8_t, ZtArrayHeapID<"Zquic.Test.EarlyBatch">> data;
  data.length(size);
  memset(data.data(), 'x', size);
  for (unsigned credit : {size / 2, size}) {
    auto link = testLink(&app);
    ZuCHECK(link->installZeroRTTTx(secret), "early stream batch key install failed");
    auto stream = link->stream(Zquic::StreamType::Duplex);
    auto denied = link->stream(Zquic::StreamType::Duplex);
    app.earlyStreamHook = [&app, id = uint64_t(stream->id())] {
      app.earlyStreamAllowed = app.lastEarlyStreamID == id;
    };
    link->grantDataCredit(size);
    stream->txCredit(credit);
    {
      auto tx = stream->txStream_();
      tx << data;
      tx.flush();
    }
    denied->fin();

    unsigned queued = link->txFlushQueued;
    Zquic::SentFrameRef refs[Zquic::SentPkt::MaxFrames];
    ZuCHECK(link->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
	link->sentPkts > 1 && stream->txBufferedBytes() == size - credit,
      "0-RTT turn did not drain eligible bytes up to stream credit");
    ZuCHECK(!denied->finDequeued() && link->txFlushQueued == queued,
      "0-RTT turn reposted for a blocked or policy-denied stream");
    app.earlyStreamHook = {};
    link->teardown();
  }
}

void testEarlyStreamCallbackReset()
{
  ZuTestScopeRT(testEarlyStreamCallbackReset);

  App app;
  auto link = testLink(&app);
  Zquic::TrafficSecret secret;
  Zquic_CheckRT_1(trafficSecret(secret, 0x91) && link->installZeroRTTTx(secret),
    "early callback reset fixture key installation failed");
  auto stream = link->stream(Zquic::StreamType::Duplex);
  stream->fin();
  uint64_t runtime = link->txRuntime();
  app.earlyStreamAllowed = true;
  app.earlyStreamHook = [link] { link->resetRuntimeForTest(); };
  Zquic::SentFrameRef refs[Zquic::SentPkt::MaxFrames];
  Zquic_CheckRT_1(!link->flushEarlyStreamRefs(refs, Zquic::SentPkt::MaxFrames) &&
      link->txRuntime() != runtime && !link->scheduledStreams() && !link->sentPkts &&
      !stream->finDequeued(),
    "early eligibility callback reset continued old-epoch packetization");
  app.earlyStreamHook = {};
}

void testZeroRTTEarlyStreamPolicy()
{
  ZuTestScope(testZeroRTTEarlyStreamPolicy);

  uint8_t secretBytes[32];
  for (unsigned i = 0; i < sizeof(secretBytes); ++i)
    secretBytes[i] = uint8_t(0xa0 + i);
  Zquic::TrafficSecret secret;
  ZuCHECK(Zquic::PktProt::deriveSecret(
      secret, &Ztls_::opensslAes128gcmsha256,
      Zquic::byteSpan(secretBytes, sizeof(secretBytes))),
    "0-RTT traffic secret derivation failed");

  App app;
  ZmRef<TestLink> link = testLink(&app);
  ZuCHECK(link->installZeroRTTTx(secret),
    "0-RTT Tx key install failed");
  link->grantDataCredit(20000);
  auto stream = link->stream(Zquic::StreamType::Duplex);
  stream->txCredit(20000);
  {
    auto tx = stream->txStream_();
    tx << "early" << Zi::flush();
  }
  link->scheduleStream(stream);
  ZuCHECK(link->queueMaxData(1234) && link->queuedControlFrames() == 1,
    "0-RTT stream policy control setup failed");

  Zquic::SentFrameRef refs[4];
  ZuCHECK(!link->flushEarlyStreamRefs(refs, 4) &&
      stream->txRangeCount() == 1 &&
      link->scheduledStreams() == 1 &&
      app.earlyStreamChecks == 1,
    "default 0-RTT stream denial consumed or unscheduled data");

  app.earlyStreamAllowed = true;
  link->scheduleStream(stream); // publish changed application eligibility
  unsigned n = link->flushEarlyStreamRefs(refs, 4);
  ZuCHECK(n == 1 &&
      refs[0].kind == Zquic::SentFrameKind::Stream &&
      refs[0].streamID == uint64_t(stream->id()) &&
      refs[0].length == 5 &&
      !refs[0].fin &&
      !stream->txRangeCount() &&
      link->queuedControlFrames() == 1,
    "0-RTT stream flush did not send only eligible STREAM data");
  ZuCHECK(app.lastEarlyStreamID == uint64_t(stream->id()) &&
      !app.lastEarlyStreamFin,
    "0-RTT stream policy hook saw wrong stream metadata");

  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::N;
  Zquic::SentFrameRef retx;
  ZuCHECK(link->canTxZeroRTT(), "0-RTT Tx key missing before rejection");
  ZuCHECK(link->rejectZeroRTT() == 1 &&
      !link->canTxZeroRTT() &&
      link->retransmits == 1,
    "0-RTT rejection did not queue STREAM recovery");
  ZuCHECK(!link->tryRecovery() &&
      link->establishAfterEarlyData(secret) &&
      link->retransmits == 2,
    "early STREAM recovery did not wait for and resume at 1-RTT");
  ZuCHECK(link->nextRetransmitRef(level, retx) &&
      level == Zquic::PktNumSpace::AppData &&
      retx.kind == Zquic::SentFrameKind::Stream &&
      retx.streamID == uint64_t(stream->id()) &&
      retx.offset == 0 &&
      retx.length == 5 &&
      !retx.fin,
    "0-RTT rejection did not retire packet and preserve stream retransmit");
  link->teardown();
}

#if Zquic_DEBUG
void testZeroRTTAcceptQLog()
{
  ZuTestScope(testZeroRTTAcceptQLog);

  Zi::Path path = testPath("ZquicStreamZeroRTTAcceptQLog.sqlog");
  ZiFile::remove(path);

  ZquicLogParams params;
  params.enabled(true).path(path).ringSize(1<<15);

  App app;
  ZuCHECK(ZquicLogger::init(
      app.qlogTrace(), params, Zquic::Vantage::Unknown),
    "0-RTT accept qlog init failed");
  ZquicLogger::start();

  Zquic::TrafficSecret secret;
  ZuCHECK(trafficSecret(secret, 0xd0),
    "0-RTT accept traffic secret derivation failed");

  ZmRef<TestLink> client = testLink(&app);
  ZmRef<TestLink> server = testLink(&app, true);
  ZuCHECK(client->installZeroRTTTx(secret),
    "0-RTT accept client Tx key install failed");
  ZuCHECK(server->installZeroRTTRx(secret),
    "0-RTT accept server Rx key install failed");

  ZmRef<ZiIOBuf> sent;
  ZuCHECK(client->sendZeroRTTProbe(sent) && sent && sent->length,
    "0-RTT accept probe send failed");
  ZuCHECK(client->txEarlyState() == Zquic::LinkEarlyState::Offered,
    "0-RTT accept client did not enter offered state");
  ZuCHECK(server->receiveLong(ZuMv(sent)) &&
      server->rxEarlyState() == Zquic::LinkEarlyState::Recv,
    "0-RTT accept server did not record received early data");

  ZuCHECK(server->acceptZeroRTTRx() &&
      server->rxEarlyState() == Zquic::LinkEarlyState::Accepted,
    "0-RTT accept server Rx transition failed");
  ZuCHECK(client->acceptZeroRTTTx() &&
      client->txEarlyState() == Zquic::LinkEarlyState::Accepted,
    "0-RTT accept client Tx transition failed");

  closeQLog(app.qlogTrace());
  ZquicLogger::stop();
  ZquicLogDiag diag = ZquicLogger::diag();
  ZquicLogger::final(app.qlogTrace());
  client->teardown();
  server->teardown();

  ZuCHECK(diag.recordsEnqueued >= 3, "0-RTT accept qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 4, "0-RTT accept qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "0-RTT accept qlog writer failure");

  ZtString<> qlog = readFile(path);
  ZuCHECK(qlog, "0-RTT accept qlog output missing");
  ZuCHECK(parseJSONSeq(qlog) >= 4,
    "0-RTT accept qlog JSON-SEQ parse failed");
  ZuCHECK(qlog.find<"zquic:zero_rtt_accepted">() >= 0 &&
      qlog.find<"\"reason\":\"0rtt\"">() >= 0 &&
      qlog.find<"\"success\":true">() >= 0,
    "0-RTT accept qlog event missing");
}

void zeroRTTAfterOneRTTRejected()
{
  ZuTestScope(zeroRTTAfterOneRTTRejected);

  Zi::Path path = testPath("ZquicStreamZeroRTTRejectQLog.sqlog");
  ZiFile::remove(path);

  ZquicLogParams params;
  params.enabled(true).path(path).ringSize(1<<15);

  App app;
  ZuCHECK(ZquicLogger::init(
      app.qlogTrace(), params, Zquic::Vantage::Unknown),
    "0-RTT reject qlog init failed");
  ZquicLogger::start();

  Zquic::TrafficSecret rx;
  Zquic::TrafficSecret tx;
  ZuCHECK(trafficSecret(rx, 0xb0) && trafficSecret(tx, 0xc0),
    "1-RTT traffic secret derivation failed");

  ZmRef<TestLink> link = testLink(&app);
  Zquic::CxnID dcid{"server01"};
  ZuCHECK(link->installOneRTT(rx, tx, dcid),
    "1-RTT key install failed");
  ZuCHECK(link->receiveShort(shortPing(dcid, rx, 0, false)) &&
      link->rxOneRTTSeen(),
    "1-RTT receive did not advance AppData receive state");
  uint64_t packets = link->diag().rx.packetsRx;

  ZuCHECK(link->receiveLong(zeroRTTLongHdr(1)),
    "late 0-RTT packet was treated as a receive failure");
  ZuCHECK(link->rxEarlyState() == Zquic::LinkEarlyState::Rejected &&
      link->txEarlyState() == Zquic::LinkEarlyState::Rejected &&
      link->diag().rx.packetsRx == packets,
    "late 0-RTT was not rejected before decrypt/accounting");

  closeQLog(app.qlogTrace());
  ZquicLogger::stop();
  ZquicLogDiag diag = ZquicLogger::diag();
  ZquicLogger::final(app.qlogTrace());
  link->teardown();

  ZuCHECK(diag.recordsEnqueued >= 3, "0-RTT reject qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 4, "0-RTT reject qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "0-RTT reject qlog writer failure");

  ZtString<> qlog = readFile(path);
  ZuCHECK(qlog, "0-RTT reject qlog output missing");
  ZuCHECK(parseJSONSeq(qlog) >= 4,
    "0-RTT reject qlog JSON-SEQ parse failed");
  ZuCHECK(qlog.find<"zquic:zero_rtt_rejected">() >= 0 &&
      qlog.find<"\"reason\":\"0rtt_after_1rtt\"">() >= 0 &&
      qlog.find<"\"success\":false">() >= 0,
    "0-RTT reject qlog event missing");
  ZuCHECK(qlog.find<"quic:packet_dropped">() >= 0 &&
      qlog.find<"0rtt_after_1rtt">() >= 0,
    "late 0-RTT packet drop qlog event missing");
}

void testRxQLog()
{
  ZuTestScope(testRxQLog);

  Zi::Path path = testPath("ZquicStreamRuntimeQLog.sqlog");
  ZiFile::remove(path);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  Zquic::CxnID cid{"qlogcid1"};
  Zquic::TrafficSecret secret;
  ZuCHECK(trafficSecret(secret, 11), "1-RTT secret derivation failed");
  ZuCHECK(link->installOneRTT(secret, secret, cid),
    "test 1-RTT secret install failed");

  bool disabledSeen = true;
  ZuCHECK(link->receiveShort(shortPing(cid, secret, 1, false), &disabledSeen),
    "disabled-qlog receive packet was rejected");
  ZuCHECK(!disabledSeen, "disabled qlog constructed receive accumulator");

	ZquicLogParams params;
	params.enabled(true).path(path).ringSize(1<<15);
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "runtime qlog init failed");
	ZquicLogger::start();
  ZuCHECK(ZquicLogger::enabled(), "runtime qlog did not enable");

  bool enabledSeen = false;
  ZuCHECK(link->receiveShort(shortPing(cid, secret, 2, false), &enabledSeen),
    "enabled-qlog receive packet was rejected");
  ZuCHECK(enabledSeen, "enabled qlog did not construct receive accumulator");

  ZmRef<ZiIOBuf> bad = shortPing(cid, secret, 3, false);
  ZuCHECK(bad && bad->length, "runtime qlog corrupt packet setup failed");
  bad->data_()[bad->length - 1] ^= 0x01;
  ZuCHECK(!link->receiveShort(ZuMv(bad)),
    "runtime qlog corrupt packet was accepted");

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag diag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());
  link->teardown();

  ZuCHECK(diag.recordsEnqueued >= 2, "runtime qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 4, "runtime qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "runtime qlog writer failure");

  ZtString<> data = readFile(path);
  ZuCHECK(data, "runtime qlog output was not written");
  ZuCHECK(parseJSONSeq(data) >= 2, "runtime qlog JSON-SEQ parse failed");
  ZuCHECK(data.find<"quic:packet_received">() >= 0,
    "runtime packet_received qlog missing");
  ZuCHECK(data.find<"\"packet_number\":2">() >= 0,
    "runtime packet number qlog missing");
  ZuCHECK(data.find<"\"frame_type\":\"ping\"">() >= 0,
    "runtime PING frame qlog missing");
  ZuCHECK(data.find<"\"frame_count\":">() >= 0,
    "runtime frame count qlog missing");
  ZuCHECK(data.find<"\"frames_truncated\":">() >= 0,
    "runtime frame truncation qlog missing");
  ZuCHECK(data.find<"quic:packet_dropped">() >= 0,
    "runtime packet_dropped qlog missing");
  ZuCHECK(data.find<"zquic:packet_protection_failed">() >= 0,
    "runtime packet protection failure qlog missing");
  ZuCHECK(data.find<"protection">() >= 0,
    "runtime packet protection failure reason missing");

  ZiFile::remove(path);
}

void testFlowControlQLog()
{
  ZuTestScope(testFlowControlQLog);

  Zi::Path path = testPath("ZquicStreamFlowControlQLog.sqlog");
  ZiFile::remove(path);

	ZquicLogParams params;
	params.enabled(true).path(path).ringSize(1<<15);

	App app;
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "flow-control qlog init failed");
	ZquicLogger::start();
	ZuCHECK(ZquicLogger::enabled(), "flow-control qlog did not enable");
	ZmRef<TestLink> link = testLink(&app);
  ZmRef<TestStream> stream = link->stream(Zquic::StreamType::Duplex);
  ZuCHECK(stream, "flow-control qlog stream open failed");
  stream->txCredit(32);
  {
    auto tx = stream->txStream_();
    tx << "connection-blocked" << Zi::flush();
  }
  ZuCHECK(link->flushCongestedStream(stream) && !link->sentPkts &&
      stream->txRangeCount() && link->queuedControlFrames() == 1,
    "flow-control qlog connection data-credit block not reached");
  link->grantDataCredit(32);
  ZuCHECK(!link->queuedControlFrames(),
    "flow-control qlog MAX_DATA did not clear DATA_BLOCKED");
  ZuCHECK(link->flushCongestedStream(stream),
    "flow-control qlog stream did not send after MAX_DATA");

  ZmRef<TestStream> streamBlocked = link->stream(Zquic::StreamType::Duplex);
  ZuCHECK(streamBlocked, "flow-control qlog blocked stream open failed");
  streamBlocked->txCredit(0);
  {
    auto tx = streamBlocked->txStream_();
    tx << "blocked" << Zi::flush();
  }
  ZuCHECK(link->flushCongestedStream(streamBlocked) && link->sentPkts == 1 &&
      streamBlocked->txRangeCount() && link->queuedControlFrames() == 1,
    "flow-control qlog stream data-credit block not reached");
  link->grantStreamCredit(streamBlocked, 7);
  ZuCHECK(!link->queuedControlFrames(),
    "flow-control qlog MAX_STREAM_DATA did not clear STREAM_DATA_BLOCKED");

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag diag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());
  link->teardown();

  ZuCHECK(diag.recordsEnqueued >= 4, "flow-control qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 5, "flow-control qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "flow-control qlog writer failure");

  ZtString<> data = readFile(path);
  ZuCHECK(data, "flow-control qlog output was not written");
  ZuCHECK(parseJSONSeq(data) >= 5, "flow-control qlog JSON-SEQ parse failed");
  ZuCHECK(data.find<"quic:connection_data_blocked_updated">() >= 0,
    "flow-control qlog missing connection_data_blocked_updated");
  ZuCHECK(data.find<"quic:stream_data_blocked_updated">() >= 0,
    "flow-control qlog missing stream_data_blocked_updated");
  ZuCHECK(data.find<"connection_flow_control">() >= 0,
    "flow-control qlog missing connection blocked reason");
  ZuCHECK(data.find<"stream_flow_control">() >= 0,
    "flow-control qlog missing stream flow reason");
  ZuCHECK(data.find<"\"new\":\"blocked\"">() >= 0,
    "flow-control qlog missing blocked state");
  ZuCHECK(data.find<"\"old\":\"blocked\"">() >= 0 &&
      data.find<"\"new\":\"unblocked\"">() >= 0,
    "flow-control qlog missing unblocked state");

  ZiFile::remove(path);
}

void testPTOQLog()
{
  ZuTestScope(testPTOQLog);

  Zi::Path path = testPath("ZquicStreamPTOQLog.sqlog");
  ZiFile::remove(path);

	ZquicLogParams params;
	params.enabled(true).path(path).ringSize(1<<15);

	App app;
	ZuCHECK(ZquicLogger::init(
	    app.qlogTrace(), params, Zquic::Vantage::Unknown),
	  "PTO qlog init failed");
	ZquicLogger::start();
	ZmRef<TestLink> link = testLink(&app);
  link->confirmHandshake();
  link->recordSentPkt(
    Zquic::PktNumSpace::AppData, 7, Zquic::MinUDPPayload,
    Zquic::SentFrameRef::control(), true);
  link->sendAckEliciting(10);
  link->ackOnly(10);

  link->recordSentPkt(
    Zquic::PktNumSpace::AppData, 20, Zquic::MinUDPPayload,
    Zquic::SentFrameRef::control(), true);
  Zquic::PktNumSpace::T level = Zquic::PktNumSpace::Initial;
  unsigned probes = 0;
  ZuCHECK(link->forcePTOReclaimQLog(level, probes) && probes,
    "PTO qlog reclaim did not fire");
  link->forcePTOProbeQLog(level, probes);
  link->teardown();

	closeQLog(app.qlogTrace());
	ZquicLogger::stop();
	ZquicLogDiag diag = ZquicLogger::diag();
	ZquicLogger::final(app.qlogTrace());

  ZuCHECK(diag.recordsEnqueued >= 3, "PTO qlog enqueue mismatch");
  ZuCHECK(diag.recordsWritten >= 4, "PTO qlog write mismatch");
  ZuCHECK(diag.writerFailures == 0, "PTO qlog writer failure");

  ZtString<> data = readFile(path);
  ZuCHECK(data, "PTO qlog output was not written");
  ZuCHECK(parseJSONSeq(data) >= 4, "PTO qlog JSON-SEQ parse failed");
  ZuCHECK(data.find<"quic:packet_lost">() >= 0,
    "PTO qlog missing packet_lost");
  ZuCHECK(data.find<"quic:marked_for_retransmit">() >= 0,
    "PTO qlog missing marked_for_retransmit");
  ZuCHECK(data.find<"quic:timer_updated">() >= 0,
    "PTO qlog missing loss_timer_updated");
  ZuCHECK(data.find<"\"trigger\":\"reordering_threshold\"">() >= 0,
    "PTO qlog missing reordering-threshold loss trigger");
  ZuCHECK(data.find<"\"timer_type\":\"pto\"">() >= 0,
    "PTO qlog missing timer type");
  ZuCHECK(data.find<"\"event_type\":\"expired\"">() >= 0,
    "PTO qlog missing expired event type");
}

void testPeerKeyUpdateState()
{
  ZuTestScope(testPeerKeyUpdateState);

  App app;
  ZmRef<TestLink> link = testLink(&app);
  Zquic::CxnID cid{"keycid01"};
  Zquic::TrafficSecret initial;
  Zquic::TrafficSecret next;
  Zquic::TrafficSecret third;
  ZuCHECK(trafficSecret(initial, 7), "initial 1-RTT secret derivation failed");
  ZuCHECK(Zquic::PktProt::deriveNextSecret(next, initial),
    "next 1-RTT secret derivation failed");
  ZuCHECK(Zquic::PktProt::deriveNextSecret(third, next),
    "third 1-RTT secret derivation failed");
  ZuCHECK(link->installOneRTT(initial, initial, cid),
    "test 1-RTT secret install failed");

  bool currentOK = link->receiveShort(shortPing(cid, initial, 1, false));
  bool updateOK = link->receiveShort(shortPing(cid, next, 2, true));
  Zquic::LinkDiag updateDiag = link->diag();
  bool oldOK = link->receiveShort(shortPing(cid, initial, 0, false));
  Zquic::LinkDiag oldDiag = link->diag();
  bool rapidOK = link->receiveShort(shortPing(cid, third, 3, false));
  Zquic::LinkDiag rapidDiag = link->diag();
  link->discardPeerKeys();
  Zquic::LinkDiag discardDiag = link->diag();
  bool discardedOK = link->receiveShort(shortPing(cid, initial, 4, false));
  link->teardown();

  ZuCHECK(currentOK, "current key packet was rejected");
  ZuCHECK(updateOK, "peer key update packet was rejected");
  ZuCHECK(updateDiag.rx.peerKeyUpdates == 1 && updateDiag.rx.packetsRx == 2 &&
      !updateDiag.rx.invalidKeyPhases,
    "peer key update diagnostics mismatch");
  ZuCHECK(oldOK, "old key reorder packet was rejected");
  ZuCHECK(oldDiag.rx.oldKeysAccepted == 1 && oldDiag.rx.peerKeyUpdates == 1,
    "old key retention diagnostics mismatch");
  ZuCHECK(rapidOK, "retaining previous keys blocked the next key update");
  ZuCHECK(!rapidDiag.rx.invalidKeyPhases &&
      rapidDiag.rx.peerKeyUpdates == 2,
    "successive key update diagnostics mismatch");
  ZuCHECK(discardDiag.rx.keyDiscards == 1, "key discard diagnostic mismatch");
  ZuCHECK(!discardedOK, "discarded old key packet was accepted");
}
#endif

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTest::init("ZquicStreamTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZquicStreamTest-qlog") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
#if Zquic_DEBUG
  qlogDir = fixture.path();
#endif
  ZuTestCall(testStreamIDs);
  ZuTestCall(testStreamFrameDelivery);
  ZuTestCall(contiguousRxDifferential);
  ZuTestCall(testStreamRxSliceDelivery);
  ZuTestCall(testOutOfOrderStreamDelivery);
  ZuTestCall(testRxRetirement);
  ZuTestCall(testStreamTxRetention);
  ZuTestCall(testStreamTxRetainedBuffers);
  ZuTestCall(testStreamTxRegisteredWriter);
  ZuTestCall(testStreamTxPendingOperation);
  ZuTestCall(testStreamTxSharedViews);
  ZuTestCall(testStreamTxOperation);
  ZuTestCall(testStreamEmptyVisitBound);
  ZuTestCall(testStreamTxQueueLimit);
  ZuTestCall(testStreamTxUnackd);
  ZuTestCall(testStreamTxUnackdFin);
  ZuTestCall(testLinkStreamTxUnackdAck);
  ZuTestCall(streamRetxUnackdIdempotent);
  ZuTestCall(testStreamPktizer);
  ZuTestCall(testStreamProducerCredit);
  ZuTestCall(protectedPathResponseSize);
  ZuTestCall(testStreamRetxPacketBudget);
  ZuTestCall(testCtlSendFailRetainsFrame);
  ZuTestCall(testMultiFrameAssembly);
  ZuTestCall(streamRetxClipsUnackd);
  ZuTestCall(testStreamRetxClipsUnackdFin);
  ZuTestCall(cryptoRetxClipsUnackd);
  ZuTestCall(testCryptoRetxBudget);
  ZuTestCall(testPTOMultipleSpaces);
  ZuTestCall(testPktNumLength);
  ZuTestCall(testLongHeaderCoalescing);
  ZuTestCall(testHandshakeAddrValidation);
  ZuTestCall(congestionBudgetGatesSends);
  ZuTestCall(ackCreditServicesRetx, true);
  ZuTestCall(ackCreditServicesRetx, false);
  ZuTestCall(testStreamBatchContinuation);
  ZuTestCall(testActivePathBudget);
  ZuTestCall(pathValidationStateMachine);
  ZuTestCall(passivePathChallengeRecovery);
#if Zquic_DEBUG
  ZuTestCall(testPMTUDQLog);
  ZuTestCall(testCIDQLog);
  ZuTestCall(testAckECNValidateDisable);
  ZuTestCall(testRxQLog);
  ZuTestCall(testFlowControlQLog);
  ZuTestCall(testPTOQLog);
#endif
  ZuTestCall(testBlockedFrameDedup);
  ZuTestCall(testKeyedControlReplacement);
  ZuTestCall(testControlInvalidation);
  ZuTestCall(testPeerStreamAcceptance);
  ZuTestCall(testStreamCountLimits);
  ZuTestCall(testStreamCreditBatches);
  ZuTestCall(testResetStopFrames);
  ZuTestCall(testLocalResetStopSend);
  ZuTestCall(testMaxBlockedValidate);
  ZuTestCall(testStreamBlockedValidate);
  ZuTestCall(invalidClosedStreamActivity);
  ZuTestCall(testStreamGC);
  ZuTestCall(frameRoleAndSpaceLegality);
  ZuTestCall(testZeroRTTProtectedSend);
  ZuTestCall(testEarlyStreamVisitBound);
  ZuTestCall(testEarlyStreamBatch);
  ZuTestCall(testEarlyStreamCallbackReset);
  ZuTestCall(testZeroRTTEarlyStreamPolicy);
#if Zquic_DEBUG
  ZuTestCall(testZeroRTTAcceptQLog);
  ZuTestCall(zeroRTTAfterOneRTTRejected);
  ZuTestCall(testPeerKeyUpdateState);
#endif
  ZuCheck(fixture.close() == Zi::OK);
}

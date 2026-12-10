//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPLink_HH
#define ZfixFIXPLink_HH

#include <zof/ZfixClient.hh>
#include <zof/ZfixServer.hh>
#include <zof/ZfixFIXPContext.hh>
#include <zof/ZfixFIXPRx.hh>
#include <zof/ZfixFIXPState.hh>
#include <zof/ZmScratch.hh>

namespace Zfix::FIXP {

template <typename Impl, typename Native, typename Framing> class Link {
friend Rx<Link>;
  using FrameInfo = ZfixSBE::FrameInfo;
  using Body = ZmRef<ZiIOBuf>;
  using SequencedMessages = ZfixSBE::MTList<Entry<Applied>, Entry<NotApplied>>;

  struct HistoricalFrame {
    uint64_t	sequence;
    uint64_t	memory;
    Body	frame;

    uint64_t key() const { return sequence; }
    uint64_t length() const { return 1; }
  };
  using History = ZmPQueue<HistoricalFrame, ZmPQueueHeapID<"Zfix.FIXP.History",
    ZmPQueueNode<ZmObject, ZmPQueueOverlap<false, ZmPQueueOverwrite<false>>>>>;

  struct WorkBinding {
    uint64_t	generation;
    unsigned	count = 0;
    bool	stopped = false;
    bool	peer = false;
  };
  using WorkBindings = ZtArray<WorkBinding, ZtArrayHeapID<"Zfix.FIXP.WorkBindings">>;

  struct Tx : WireTx<Tx, Body> {
    using Wire = WireTx<Tx, Body>;

    Link		*link;
    ZmRef<ZiConnection>	cxn;
    History		history;
    const uint64_t	historyLimit;
    uint64_t		historyBytes = 0;
    uint64_t		servingStamp = 0;
    const ZiIOBuf	*replayTail = nullptr;
    const ZiIOBuf	*closeAfter = nullptr;
    uint64_t		nativeGeneration = 0;
    const unsigned	replayBatch;
    bool		ready = false;
    bool		finishing = false;

    Tx(Link *parent, WireLimits wire, const TxLimits &tx) :
      Wire{wire}, link{parent}, historyLimit{tx.queuedOutputBytes}, replayBatch{tx.replayBatch}
    { }

    void bind(
      uint64_t generation, ZmRef<ZiConnection> connection, uint64_t nativeGeneration_,
      bool finishing_)
    {
      cxn = ZuMv(connection);
      nativeGeneration = nativeGeneration_;
      ready = false;
      finishing = finishing_;
      this->open_(generation, link->impl()->fixGeometryTx());
    }

    void stop(uint64_t generation, bool final) {
      if (this->connection_() != generation) return;
      this->close_(generation);
      ready = false;
      cxn = nullptr;
      if (final) { history.clean(); historyBytes = 0; }
    }

    bool recordSend(Body frame, TxContext context) {
      auto impl = link->impl();
      using Cxn = Impl::Cxn;
      return this->connection_() == context.connection &&
	impl->sendBoundRecord(ZuMv(frame), static_cast<const Cxn *>(cxn.ptr()), nativeGeneration);
    }

    Body recordAlloc(unsigned head) { return link->impl()->fixAllocTx(head); }

    void outputDone(Body frame, TxContext context, bool ok) {
      if (frame.ptr() == closeAfter) {
	closeAfter = nullptr;
	link->closeTx(context.connection, ok);
      }
      if (frame.ptr() == replayTail) {
	replayTail = nullptr;
	link->replayDoneTx(context.connection, servingStamp, ok);
      }
      link->app()->txRun([
	owner = ZmRef{link->impl()}, frame = ZuMv(frame), context, ok
      ]() mutable {
	owner->fixCompleteTx(ZuMv(frame), context, ok);
      });
    }

    bool submit(Body frame, uint64_t generation, bool control,
      bool final = false, bool sessionApplication = false)
    {
      TxContext context{.connection = generation};
      if (generation != this->connection_() || (!control && !ready && !sessionApplication))
	return false;
      if (sessionApplication && !link->m_sequenced) return false;
      if (!control && link->m_sequenced) context.seqNo = link->m_nextLocal.load_();
      if (context.seqNo == NullSeqNo) return false;
      if (!this->admit_(frame, context, frame,
	WireFlags{.administrative = control || sessionApplication}))
	return false;
      if (context.seqNo) {
	link->m_nextLocal.store_(context.seqNo + 1);
	if (link->m_recoverable) remember(context.seqNo, frame);
      }
      if (final) closeAfter = frame.ptr();
      this->flush_();
      if (!this->failed_()) return true;
      link->failTx();
      return false;
    }

    void remember(uint64_t sequence, const Body &frame) {
      uint64_t charge = link->retained(*frame) + sizeof(typename History::Node);
      if (charge > historyLimit) {
	link->impl()->fixArchiveTx(link->sessionID(), sequence, frame->cspan());
	return;
      }
      while (charge > historyLimit - historyBytes) {
	auto retired = history.shift();
	const auto &item = retired->data();
	historyBytes -= item.memory;
	link->impl()->fixArchiveTx(link->sessionID(), item.sequence, item.frame->cspan());
      }
      history.add(new typename History::Node{HistoricalFrame{sequence, charge, frame}});
      historyBytes += charge;
    }

    Body retrieve(uint64_t sequence) {
      if (auto node = history.find(sequence)) return node->data().frame;
      return link->impl()->fixHistoryTx(link->sessionID(), sequence);
    }

    bool replayFrame(Body frame, TxContext context, WireFlags flags = {}) {
      if (!this->admit_(frame, context, frame, flags)) return false;
      this->flush_();
      return !this->failed_();
    }

    void serve(uint64_t gen, uint64_t stamp, uint64_t from, uint32_t count) {
      if (gen != this->connection_() || !cxn) return;
      auto next = link->m_nextLocal.load_();
      if (!from || !count || from >= next || count > next - from) {
	rejectReplay(gen, stamp, RetransmitRejectCode::OutOfRange, "invalid replay range");
	return;
      }
      unsigned cap = count < replayBatch ? count : replayBatch;
      auto frames = ZmScratch(Body, cap);
      auto id = link->sessionID();
      auto begin = link->template encode<Entry<Retransmission>>(Retransmission{
	id, stamp, from, 1});
      auto resume = finishing ? Body{} : link->template encode<Entry<Sequence>>(Sequence{next});
      if (!begin || (!finishing && !resume)) { link->failTx(); return; }
      uint64_t budget = this->available_(false);
      auto overhead = this->charge_(*begin) + (resume ? this->charge_(*resume) : 0);
      if (overhead >= budget) {
	rejectReplay(gen, stamp, RetransmitRejectCode::RequestLimitExceeded,
	  "replay output busy");
	return;
      }
      budget -= overhead;
      for (unsigned i = 0; i < cap; ++i) {
	auto original = retrieve(from + i);
	if (!original) break;
	auto copy = link->copyHistory(original->cspan());
	if (!copy) break;
	auto charge = this->charge_(*copy);
	if (!charge || charge > budget) break;
	frames.push(ZuMv(copy));
	budget -= charge;
      }
      unsigned size = frames.length();
      if (!size) {
	rejectReplay(gen, stamp, RetransmitRejectCode::OutOfRange, "replay history unavailable");
	return;
      }
      auto header = Framing::template save<Entry<Retransmission>>(
	{begin->data(), begin->length}, Retransmission{id, stamp, from, size});
      if (!header || !replayFrame(ZuMv(begin), {.connection = gen},
	WireFlags{.administrative = true})) { link->failTx(); return; }
      servingStamp = stamp;
      replayTail = resume ? resume.ptr() : frames[size - 1].ptr();
      for (unsigned i = 0; i < size; ++i) {
	TxContext context{.connection = gen, .seqNo = from + i, .replay = true};
	if (!replayFrame(ZuMv(frames[i]), context)) {
	  replayTail = nullptr;
	  link->failTx(); return;
	}
      }
      if (resume &&
	!replayFrame(ZuMv(resume), {.connection = gen}, WireFlags{.administrative = true})) {
	replayTail = nullptr;
	link->failTx();
      }
    }

    void rejectReplay(uint64_t gen, uint64_t stamp, uint8_t code, ZuCSpan reason) {
      auto frame = link->template encode<Entry<RetransmitReject>>(RetransmitReject{
	link->sessionID(), stamp, code, reason});
      if (!frame) { link->failTx(); return; }
      servingStamp = stamp;
      replayTail = frame.ptr();
      if (!replayFrame(ZuMv(frame), {.connection = gen},
	WireFlags{.administrative = true, .reject = true})) {
	replayTail = nullptr;
	link->failTx();
      }
    }
  };

public:
  using Config = SessionConfig;
  using WireFraming = Framing;

  Link(Config config, LinkLimits limits, uint64_t epoch) :
    m_initiator{config.initiator},
    m_sequenced{config.localFlow == Flow::Recoverable || config.localFlow == Flow::Idempotent},
    m_recoverable{config.localFlow == Flow::Recoverable},
    m_txFrameCap{limits.tx.codec.frameBytes}, m_session{ZuMv(config)},
    m_rx{this, SeqLimits{RxSeqLimits.sequenceLimit, limits.rx.readAheadBytes,
      limits.rx.readAheadCount}}, m_native{limits},
    m_admin{{limits.postedAdminBytes}},
    m_framer{limits.rx.codec}, m_generation{epoch ? epoch - 1 : 0},
    m_tx{this, limits.wire, limits.tx}
  { }

  const SessionID &sessionID() const { return m_session.sessionID(); }
  Native &nativeRx() { ZmAssert(app()->rxInvoked()); return m_native; }
  bool connectAllowed_() const { return !m_session.finalized(); }

  bool transportBind(bool) {
    ZmAssert(app()->rxInvoked());
    static_assert(Framing::template compatibleCatalog<Catalog>(),
      "FIXP requires explicit frame length compatible with the session catalog");
    static_assert(Framing::template compatibleCatalog<typename Impl::MessageCatalog>(),
      "incompatible FIXP application framing");
    uint64_t gen = m_prepared.generation;
    if (!m_initiator) {
      if (!gen || m_pendingCxn != impl()->cxn()) return false;
      auto action = m_session.commit(gen, clock());
      if (action.event != Event::Established) return false;
      m_prepared.event = Event::Established;
      m_prepared.retired = action.retired;
      m_prepared.peerSequence = action.peerSequence;
      m_pendingCxn = nullptr;
    } else {
      gen = ++m_generation;
      if (m_connection) m_session.lost(m_connection);
    }
    m_connection = gen;
    m_recoveryRefused = false;
    cancelTimer();
    m_framer.reset_();
    app()->txRun([
      owner = ZmRef{impl()}, gen, cxn = ZmRef<ZiConnection>{impl()->cxn()},
      native = impl()->rxBindingGeneration(), finishing = m_session.sendFinishing()
    ]() mutable {
      static_cast<Link *>(owner.ptr())->m_tx.bind(gen, ZuMv(cxn), native, finishing);
    });
    return true;
  }

  void transportUp_0() {
    ZmAssert(app()->rxInvoked());
    if (!m_connection) return;
    if (m_initiator) apply(m_session.start(m_connection, clock(), m_nextLocal.load_()));
    else apply(ZuMv(m_prepared));
  }

  void transportDown_0(bool peer) {
    ZmAssert(app()->rxInvoked());
    auto gen = m_connection;
    if (!gen) return;
    m_connection = 0;
    m_session.lost(gen);
    m_rx.unbind(gen);
    if (m_session.finalized()) m_rx.reset();
    m_framer.reset_();
    cancelTimer();
    app()->txRun([owner = ZmRef{impl()}, gen, peer, final = m_session.finalized()] {
      auto link = static_cast<Link *>(owner.ptr());
      link->m_tx.stop(gen, final);
      link->app()->rxRun([owner, gen, peer] {
	static_cast<Link *>(owner.ptr())->wireStopped(gen, peer);
      });
    });
  }

  void transportPacketized(const ZiIOBuf *plain, Body packet) {
    ZmAssert(app()->txInvoked());
    m_tx.packetized_(plain, ZuMv(packet));
  }

  void transportSent(Body buf, bool ok) {
    app()->txRun([owner = ZmRef{impl()}, buf = ZuMv(buf), ok] {
      auto link = static_cast<Link *>(owner.ptr());
      if (link->m_tx.record_(buf.ptr(), ok) && !ok) link->failTx();
    });
  }

  template <typename Stream> int process_(Stream &stream) {
    ZmAssert(app()->rxInvoked());
    if (!m_connection) return -1;
    if (m_session.peerFlow() == Flow::Unsequenced && m_rx.paused()) return 0;
    Body frame;
    FrameInfo info;
    auto alloc = [this] { return impl()->fixAllocRx(); };
    int status = impl()->fixSharedRx() ?
      m_framer.nextShared_(stream, alloc,
	[this](auto *source, uint8_t *data, unsigned length) {
	  return impl()->fixAllocSliceRx(source, data, length);
	}, frame, &info) : m_framer.next_(stream, alloc, frame, &info);
    if (status <= 0) return status;
    auto bytes = Framing::bare(frame->cspan());
    if (info.header.schemaID == SchemaID && !sequencedApplication(info.header.templateID))
      return control(frame->cspan(), info) ? 1 : -1;
    if (!m_session.admitsBusiness(m_connection, true)) return -1;
    auto flow = m_session.peerFlow();
    bool sequenced = flow <= Flow::Idempotent;
    if (info.header.schemaID == SchemaID && !sequenced) return -1;
    if (!verifyBusiness(frame->cspan(), info)) return -1;
    auto replay = m_session.receiveReplay(m_connection);
    if (replay.seqNo == NullSeqNo && !m_session.admitsBusiness(m_connection)) return -1;
    auto sequence = m_rx.number(m_connection, replay.seqNo);
    if (!sequence) return -1;
    auto offset = unsigned(bytes.data() - frame->data());
    auto memory = retained(*frame);
    FIXPRxIdentity identity{.sessionID = sessionID(), .binding = m_connection,
      .seqNo = sequence,
      .schemaID = uint16_t(info.header.schemaID), .templateID = uint16_t(info.header.templateID),
      .flow = uint8_t(flow), .fromInitiator = !m_initiator,
      .retransmitted = replay.seqNo != NullSeqNo};
    auto input = FIXPRequestContext{
      ZuMv(frame), offset, unsigned(bytes.length()), identity, clock().now, memory};
    auto statusRx = m_rx.receive(ZuMv(input));
    if (statusRx == SeqResult::Overload || statusRx == SeqResult::Invalid || m_rx.failed())
      return -1;
    m_session.received(m_connection, clock().now);
    requestRecovery();
    confirmReceived();
    syncTimer();
    return flow == Flow::Unsequenced && m_rx.paused() ? 0 : 1;
  }

  void resumeFIXP(uint64_t gen) {
    app()->rxRun([owner = ZmRef{impl()}, gen] {
      auto link = static_cast<Link *>(owner.ptr());
      if (gen != link->m_connection || !link->m_rx.paused()) return;
      int n = link->m_rx.resume(gen);
      link->requestRecovery();
      link->confirmReceived();
      if (n > 0) owner->resumeRx();
      else if (n < 0) owner->fixCloseRx(false);
    });
  }

  void finishFIXP() {
    app()->rxRun([owner = ZmRef{impl()}] {
      auto link = static_cast<Link *>(owner.ptr());
      auto gen = link->m_connection;
      if (!link->m_session.sendsBusiness(gen)) return;
      link->app()->txRun([owner, gen] {
	auto link = static_cast<Link *>(owner.ptr());
	if (link->m_tx.connection_() != gen) return;
	link->m_tx.ready = false;
	auto last = link->m_nextLocal.load_() - 1;
	link->app()->rxRun([owner, gen, last] {
	  auto link = static_cast<Link *>(owner.ptr());
	  if (link->m_connection == gen)
	    link->apply(link->m_session.finishSending(gen, clock(), last));
	});
      });
    });
  }

  template <typename Entry>
  [[nodiscard]] bool send(const typename Entry::Object &object, uint64_t, Fmt::Error &error) {
    using Dictionary = Impl::MessageCatalog;
    static_assert(typename Dictionary::template Contains<Entry>{});
    bool rx = app()->rxInvoked();
    if ((rx && !m_session.sendsBusiness(m_connection)) ||
      (!rx && (!app()->txInvoked() || !m_tx.ready))) {
      error = {Fmt::ErrorCode::Output}; return false;
    }
    auto frame = encode<Entry>(object);
    if (!frame) { error = {Fmt::ErrorCode::Output}; return false; }
    bool queued = rx ? post(ZuMv(frame), m_connection, false) :
      m_tx.submit(ZuMv(frame), m_tx.connection_(), false);
    error = queued ? Fmt::Error{} : Fmt::Error{Fmt::ErrorCode::Output};
    return queued;
  }

  template <typename Request, typename Response>
  [[nodiscard]] bool reply(const FIXPRequestContext &context,
    const typename Response::Object &object, uint64_t id, Fmt::Error &error)
  {
    using Dictionary = Impl::MessageCatalog;
    static_assert(typename Dictionary::template Contains<Request>{} &&
      typename Dictionary::template Contains<Response>{});
    if (!app()->rxInvoked() || !m_session.sendsBusiness(m_connection) ||
      !(context.context().sessionID == sessionID()) ||
      !context.template is<Request>()) {
      error = {Fmt::ErrorCode::Unresolved}; return false;
    }
    error = Context_::Reply<Impl, Request, Response, FIXPRequestContext>::call(impl(), context);
    return !error && send<Response>(object, id, error);
  }

  template <typename Entry>
  auto work(const FIXPRequestContext &context, Fmt::Error &error, uint64_t extra = 0) {
    using Work = Zfix::Work<FIXPRequestContext, Impl>;
    if (!app()->rxInvoked() || context.context().binding != m_connection ||
      !(context.context().sessionID == sessionID()) ||
      !m_session.established(m_connection) || !context.template is<Entry>()) {
      error = {Fmt::ErrorCode::Unresolved}; return typename Work::Ref{};
    }
    auto work = impl()->workRx(context, context.memory(), extra, error);
    if (work) {
      if (!m_workRef) m_workRef = impl();
      auto i = workBinding(m_connection);
      if (i == m_workBindings.length()) m_workBindings.push(WorkBinding{m_connection, 1});
      else ++m_workBindings[i].count;
    }
    return work;
  }

  uint64_t fixWorkTicketRx(const FIXPRequestContext &context) const {
    return context.context().binding;
  }

  void workDrainedRx(uint64_t gen) {
    ZmAssert(app()->rxInvoked());
    auto i = workBinding(gen);
    ZmAssert(i < m_workBindings.length() && m_workBindings[i].count);
    auto &binding = m_workBindings[i];
    if (--binding.count) return;
    bool stopped = binding.stopped, peer = binding.peer;
    m_workBindings.splice(i, 1);
    ZmRef<Impl> owner;
    if (!m_workBindings.length()) owner = ZuMv(m_workRef);
    if (stopped) impl()->fixStoppedRx(gen, peer);
  }

  bool fixAdmitRx(const FIXPRequestContext &) { return true; }
  void fixEventRx(const Action &) { }
  void fixCompleteTx(Body, TxContext, bool) { }
  void fixArchiveTx(const SessionID &, uint64_t, ZuBSpan) { }
  Body fixHistoryTx(const SessionID &, uint64_t) { return {}; }
  void fixAppliedRx(const Applied &, const FIXPRequestContext &) { }
  void fixNotAppliedRx(const NotApplied &, const FIXPRequestContext &) { }
  void fixStoppedRx(uint64_t, bool) { }

  template <typename Cxn> uint64_t pending(Cxn *cxn, Clock now) {
    ZmAssert(app()->rxInvoked());
    if (m_pendingCxn) return 0;
    auto gen = ++m_generation;
    auto started = m_session.start(gen, now);
    if (started.event != Event::Progress) return 0;
    m_pendingCxn = static_cast<typename Impl::Cxn *>(cxn);
    syncTimer();
    return gen;
  }

  Action pendingNegotiate(uint64_t gen, Clock now, const Negotiate &message) {
    ZmAssert(app()->rxInvoked());
    auto action = m_session.receive(gen, now, message);
    syncTimer();
    return action;
  }

  Action pendingEstablish(uint64_t gen, Clock now, const Establish &message) {
    ZmAssert(app()->rxInvoked());
    auto action = m_session.prepare(gen, now, message, m_nextLocal.load_());
    if (action.event == Event::Prepared) m_prepared = action;
    syncTimer();
    return action;
  }

  template <typename Cxn> void pendingLost(Cxn *cxn, uint64_t gen) {
    ZmAssert(app()->rxInvoked());
    if (static_cast<typename Impl::Cxn *>(cxn) != m_pendingCxn) return;
    m_session.lost(gen);
    m_pendingCxn = nullptr;
    m_prepared = {};
    syncTimer();
  }

private:
  auto impl() { return static_cast<Impl *>(this); }
  auto app() { return impl()->app(); }

  uint64_t workBinding(uint64_t generation) const {
    uint64_t i = 0;
    while (i < m_workBindings.length() && m_workBindings[i].generation != generation) ++i;
    return i;
  }

  void wireStopped(uint64_t gen, bool peer) {
    auto i = workBinding(gen);
    if (i == m_workBindings.length()) impl()->fixStoppedRx(gen, peer);
    else {
      m_workBindings[i].stopped = true;
      m_workBindings[i].peer = peer;
    }
  }

  static Clock clock() {
    auto now = Zm::now();
    return {now, uint64_t(now.sec())*1000000000 + uint64_t(now.nsec())};
  }

  static uint64_t retained(const ZiIOBuf &frame) {
    if (auto slice = dynamic_cast<const Zi::RxSlice<ZiRxQueue::Node> *>(&frame))
      if (slice->slice.source) return sizeof(*slice) + sizeof(frame) + slice->slice.source->size;
    return sizeof(frame) + frame.size;
  }

  template <typename Entry> Body encode(const typename Entry::Object &message) {
    auto sized = Framing::template size<Entry>(message);
    if (!sized || sized.extent > m_txFrameCap) return {};
    auto frame = app()->fixFrameAllocator()->allocBuf(impl(), unsigned(sized.extent));
    if (!frame) return {};
    auto saved = Framing::template save<Entry>({frame->data(), sized.extent}, message);
    if (!saved) return {};
    frame->length = unsigned(saved.extent);
    return frame;
  }

  Body copyHistory(ZuBSpan bytes) {
    FrameInfo info;
    if (!Framing::inspect(bytes, m_txFrameCap, info) || info.length != bytes.length() ||
      !verifyBusiness(bytes, info)) return {};
    auto frame = app()->fixFrameAllocator()->allocBuf(impl(), unsigned(bytes.length()));
    if (!frame) return {};
    memcpy(frame->data(), bytes.data(), bytes.length());
    return frame;
  }

  bool control(ZuBSpan frame, const FrameInfo &info) {
    bool handled = true;
    auto result = Framing::template dispatch<Catalog>(frame, info,
      [this, &handled]<typename E>(const ZfixSBE::View<E> &view) {
	using M = E::Object;
	using Controls = ZuTypeList<
	  NegotiationResponse, NegotiationReject, EstablishmentAck, EstablishmentReject,
	  Sequence, UnsequencedHeartbeat, RetransmitRequest, Retransmission, RetransmitReject,
	  FinishedSending, FinishedReceiving, Terminate>;
	if constexpr (ZuTypeIn<M, Controls>{}) {
	  using Layout = typename ZfixSBE::Handler<E>::Layout;
	  auto value = Layout::construct(view);
	  if (!value.template is<M>()) { handled = false; return; }
	  auto action = m_session.receive(m_connection, clock(), value.template p<M>());
	  if constexpr (ZuIsSame<M, Sequence>{})
	    if (action.event == Event::Progress)
	      handled = m_rx.sequence(m_connection, action.peerSequence);
	  if (action.event == Event::ReplayStarted)
	    handled = m_rx.beginReplay(m_connection);
	  if (action.event == Event::RecoveryRejected) m_recoveryRefused = true;
	  if (action.event == Event::PeerFinishedSending) {
	    m_waitPeerFinish = true;
	    m_finishPeer = action.peerSequence;
	    if (m_finishPeer != NullSeqNo && m_finishPeer >= m_rx.nextAdmitted())
	      handled = m_rx.sequence(m_connection, m_finishPeer + 1);
	  }
	  apply(ZuMv(action));
	} else {
	  handled = false;
	}
      });
    if (!result || !handled) return false;
    requestRecovery();
    confirmReceived();
    return true;
  }

  bool verifyBusiness(ZuBSpan frame, const FrameInfo &info) {
    using Dictionary = Impl::MessageCatalog;
    auto verify = []<typename E>(const ZfixSBE::View<E> &) { };
    auto result = info.header.schemaID == SchemaID ?
      Framing::template dispatch<SequencedMessages>(frame, info, verify) :
      Framing::template dispatch<Dictionary>(frame, info, verify);
    return bool(result);
  }

  int fixpDeliverRx(const FIXPRequestContext &context) {
    if (!m_session.admitsBusiness(m_connection, true)) return -1;
    if (!impl()->fixAdmitRx(context)) return 0;
    Fmt::Error error;
    using Dictionary = Impl::MessageCatalog;
    auto received = [this, &context, &error]<typename E>() {
      auto view = context.template view<E>();
      using M = E::Object;
      if constexpr (ZuIsSame<M, Applied>{} || ZuIsSame<M, NotApplied>{}) {
	using Layout = typename ZfixSBE::Handler<E>::Layout;
	auto native = Layout::construct(view);
	if (!native.template is<M>()) { error = {Fmt::ErrorCode::Value}; return; }
	if constexpr (ZuIsSame<M, Applied>{})
	  impl()->fixAppliedRx(native.template p<M>(), context);
	else impl()->fixNotAppliedRx(native.template p<M>(), context);
      } else {
	error = Context_::receiveFIXP(impl(), static_cast<E *>(nullptr), view, context);
      }
    };
    const auto &id = context.context();
    bool found = id.schemaID == SchemaID ?
      SequencedMessages::dispatch(id.schemaID, id.templateID, received) :
      Dictionary::dispatch(id.schemaID, id.templateID, received);
    return found && !error ? 1 : -1;
  }

  void fixpPostDrainRx(uint64_t gen, uint64_t ticket) {
    app()->rxRun([owner = ZmRef{impl()}, gen, ticket] {
      auto link = static_cast<Link *>(owner.ptr());
      if (link->m_connection != gen) return;
      link->m_rx.drain(gen, ticket);
      if (link->m_rx.failed()) { owner->fixCloseRx(false); return; }
      link->requestRecovery();
      link->confirmReceived();
    });
  }

  bool fixpNotAppliedRx(uint64_t gen, typename Rx<Link>::Span gap) {
    if (!m_sequenced) return true;
    if (gap.length() >= UINT32_MAX) return false;
    return apply(Action{.event = Event::Progress, .generation = gen,
      .outbound = Outbound{NotApplied{gap.key(), uint32_t(gap.length())}}});
  }

  void requestRecovery() {
    if (m_recoveryRefused) return;
    auto gap = m_rx.gap();
    if (!gap.length()) return;
    auto count = gap.length() < UINT32_MAX ? uint32_t(gap.length()) : UINT32_MAX - 1;
    apply(m_session.requestRecovery(m_connection, clock(), gap.key(), count));
  }

  void confirmReceived() {
    if (!m_waitPeerFinish || m_rx.paused() ||
      (m_finishPeer != NullSeqNo && m_rx.nextAdmitted() <= m_finishPeer)) return;
    auto action = m_session.confirmReceived(m_connection, clock());
    if (action.event != Event::Ignored) {
      m_waitPeerFinish = false;
      apply(ZuMv(action));
    }
  }

  bool post(
    Body frame, uint64_t gen, bool control, bool closeAfter = false, bool sequence = false,
    bool sessionApplication = false, bool finishFlow = false)
  {
    auto bytes = retained(*frame);
    bool administrative = control || sessionApplication;
    if (administrative) {
      auto &hub = app()->fixAdminRx();
      if (!m_admin.fits_(bytes) || !hub.acquire_(bytes)) return false;
      [[maybe_unused]] bool acquired = m_admin.acquire_(bytes);
      ZmAssert(acquired);
    } else if (!impl()->txPost_(bytes)) {
      return false;
    }
    app()->txRun([
      owner = ZmRef{impl()}, frame = ZuMv(frame), gen, bytes, control, closeAfter, sequence,
      sessionApplication, administrative, finishFlow
    ]() mutable {
      auto link = static_cast<Link *>(owner.ptr());
      if (finishFlow && link->m_tx.connection_() == gen) link->m_tx.finishing = true;
      bool written = !sequence || bool(Framing::template save<Entry<Sequence>>(
	{frame->data(), frame->length}, Sequence{link->m_nextLocal.load_()}));
      bool sent = written && link->m_tx.submit(ZuMv(frame), gen, control, closeAfter,
	sessionApplication);
      link->app()->rxRun([owner, gen, bytes, administrative, sent] {
	auto link = static_cast<Link *>(owner.ptr());
	if (administrative) {
	  link->m_admin.release_(bytes);
	  link->app()->fixAdminRx().release_(bytes);
	} else {
	  owner->txUnpost(bytes);
	}
	if (gen != link->m_connection) return;
	if (!sent) owner->fixCloseRx(false);
	else {
	  link->m_session.sent(gen, clock().now);
	  link->syncTimer();
	}
      });
    });
    return true;
  }

  bool apply(Action action) {
    if (action.event == Event::Ignored) return true;
    auto gen = action.generation;
    bool retiring = action.retired == gen;
    if (action.event == Event::ReplayRequested) {
      app()->txRun([owner = ZmRef{impl()}, gen, stamp = action.requestTimestamp,
        from = action.peerSequence, count = action.count] {
	static_cast<Link *>(owner.ptr())->m_tx.serve(gen, stamp, from, count);
      });
    }
    if (action.hasOutput()) {
      auto frame = action.message([this]<typename M>(const M &native) {
	return this->template encode<Entry<M>>(native);
      });
      bool application = action.outbound.is<Applied>() || action.outbound.is<NotApplied>();
      if (!frame ||
	!post(ZuMv(frame), gen, !application, retiring, action.outbound.is<Sequence>(),
	  application, action.outbound.is<FinishedSending>())) {
	impl()->fixCloseRx(false);
	return false;
      }
    } else if (retiring) {
      impl()->fixCloseRx(false);
    }
    if (action.event == Event::Established) {
      if (!m_rx.bind(gen, m_session.peerFlow()) ||
	(action.peerSequence != NullSeqNo && !m_rx.sequence(gen, action.peerSequence))) {
	impl()->fixCloseRx(false);
	return false;
      }
      if (m_sequenced && !m_session.sendFinishing()) {
	auto frame = encode<Entry<Sequence>>(Sequence{m_nextLocal.load_()});
	if (!frame || !post(ZuMv(frame), gen, true, false, true)) {
	  impl()->fixCloseRx(false); return false;
	}
      }
      bool send = m_session.sendsBusiness(gen);
      app()->txRun([owner = ZmRef{impl()}, gen, send] {
	auto &tx = static_cast<Link *>(owner.ptr())->m_tx;
	if (tx.connection_() == gen) tx.ready = send;
      });
    }
    if (action.event == Event::LocalFinishedSending || action.event == Event::Closing ||
      action.event == Event::Violation || action.outbound.is<FinishedReceiving>() || retiring) {
      app()->txRun([owner = ZmRef{impl()}, gen] {
	auto &tx = static_cast<Link *>(owner.ptr())->m_tx;
	if (tx.connection_() == gen) tx.ready = false;
      });
    }
    impl()->fixEventRx(action);
    if (action.event == Event::Established) requestRecovery();
    syncTimer();
    return true;
  }

  void closeTx(uint64_t gen, bool notify) {
    app()->rxRun([owner = ZmRef{impl()}, gen, notify] {
      auto link = static_cast<Link *>(owner.ptr());
      if (gen == link->m_connection) owner->fixCloseRx(notify);
    });
  }

  void failTx() { closeTx(m_tx.connection_(), false); }

  void replayDoneTx(uint64_t gen, uint64_t stamp, bool ok) {
    app()->rxRun([owner = ZmRef{impl()}, gen, stamp, ok] {
      auto link = static_cast<Link *>(owner.ptr());
      if (gen != link->m_connection) return;
      if (!ok) owner->fixCloseRx(false);
      else link->m_session.replayServed(gen, stamp);
    });
  }

  void cancelTimer() {
    app()->mx()->del(&m_timer);
    m_timerAt.null();
    ++m_timerSerial;
  }

  void syncTimer() {
    auto deadlines = m_session.deadlines();
    uint64_t gen = 0;
    ZuTime at;
    if (deadlines.pending && *deadlines.handshake) {
      at = deadlines.handshake;
      gen = deadlines.pending;
    }
    if (deadlines.active == m_connection && m_connection) {
      auto due = deadlines.receive;
      if (*deadlines.send && deadlines.send < due) due = deadlines.send;
      if (!*at || due < at) { at = due; gen = m_connection; }
    }
    if (!*at) { cancelTimer(); return; }
    if (*m_timerAt && m_timerAt <= at) return;
    m_timerAt = at;
    auto serial = ++m_timerSerial;
    app()->mx()->del(&m_timer);
    app()->mx()->add(&m_timer, at, ZmScheduler::Update,
      [owner = ZmRef{impl()}, serial, gen](auto &&arm) {
	return arm([owner, serial, gen] {
	  auto link = static_cast<Link *>(owner.ptr());
	  if (link->m_timerSerial != serial) return;
	  link->m_timerAt.null();
	  auto action = link->m_session.expired(gen, clock(), link->m_nextLocal.load_());
	  if (gen == link->m_connection) link->apply(ZuMv(action));
	  else if (action.event == Event::TimedOut) {
	    auto candidate = static_cast<typename Impl::Cxn *>(link->m_pendingCxn);
	    link->m_pendingCxn = nullptr;
	    link->m_prepared = {};
	    if (candidate) candidate->disconnect_(false);
	  }
	  link->syncTimer();
	});
      }, app()->rxThread());
  }

  const bool		m_initiator;
  const bool		m_sequenced;
  const bool		m_recoverable;
  const unsigned	m_txFrameCap;

  // App Rx owns both the active logical binding and the pre-bind admission.
  SessionState		m_session;
  Rx<Link>		m_rx;
  Native		m_native;
  PostedIngress		m_admin;
  SBERxFramer<Framing>	m_framer;
  Action		m_prepared;
  ZmScheduler::Timer	m_timer;
  ZuTime		m_timerAt;
  void			*m_pendingCxn = nullptr;
  WorkBindings		m_workBindings;
  ZmRef<Impl>		m_workRef;
  uint64_t		m_generation;
  uint64_t		m_connection = 0;
  uint64_t		m_finishPeer = NullSeqNo;
  uint64_t		m_timerSerial = 0;
  bool			m_recoveryRefused = false;
  bool			m_waitPeerFinish = false;

  // App Tx owns assignment. Rx reads this publication for FIXP controls.
  alignas(Zm::CacheLineSize) Tx	m_tx;
  ZmAtomic<uint64_t>		m_nextLocal{1};
};

using SOFH = ZfixSBE::StreamFrame<ZfixSBE::SOFH>;

// Stored on the pending native connection. Lookup runs on App Rx and supplies
// the persistent link selected by the application's UUID registry.
template <typename Link> class Pending {
  using Framing = Link::WireFraming;
  using Handshake = ZfixSBE::MTList<Entry<Negotiate>, Entry<Establish>>;

public:
  explicit Pending(Fmt::Limits rx, unsigned txCap = Fmt::Limits::FrameBytes) :
    m_framer{rx}, m_cap{txCap} { }

  template <typename App, typename Cxn, typename Stream, typename Lookup>
  int process(App *app, Cxn *cxn, Stream &stream, Lookup &&lookup) {
    ZmAssert(app->rxInvoked());
    if (m_selecting) return 0;
    ZmRef<ZiIOBuf> frame;
    ZfixSBE::FrameInfo info;
    auto alloc = [app] { return app->fixFrameAllocator()->allocBuf(); };
    int status = m_framer.next_(stream, alloc, frame, &info);
    if (status <= 0) return status;
    int consumed = -1;
    auto checked = Framing::template dispatch<Handshake>(frame->cspan(), info,
      [this, app, cxn, &lookup, &consumed]<typename E>(const ZfixSBE::View<E> &view) {
	using M = E::Object;
	using Layout = typename ZfixSBE::Handler<E>::Layout;
	auto decoded = Layout::construct(view);
	if (decoded.template is<M>())
	  consumed = this->accept(app, cxn, decoded.template p<M>(), lookup);
      });
    return checked ? consumed : -1;
  }

  template <typename Cxn> void closed(Cxn *cxn) {
    if (m_link) m_link->pendingLost(cxn, m_generation);
    m_link = nullptr;
  }

private:
  template <typename App, typename Cxn, typename M, typename Lookup>
  int accept(App *app, Cxn *cxn, const M &message, Lookup &lookup) {
    auto time = Zm::now();
    Clock now{time};
    bool known = true;
    if (!m_link) {
      m_link = lookup(message.sessionID);
      if (m_link) m_generation = m_link->pending(cxn, now);
      known = m_link && m_generation;
    }
    if (!known || !(m_link->sessionID() == message.sessionID)) {
      Action reject{.reason = "session ID unavailable"};
      if constexpr (ZuIsSame<M, Negotiate>{})
	reject.outbound = Outbound{NegotiationReject{message.sessionID, message.timestamp,
	  NegotiationRejectCode::Credentials}};
      else
	reject.outbound = Outbound{EstablishmentReject{message.sessionID, message.timestamp,
	  EstablishmentRejectCode::Unnegotiated}};
      closed(cxn);
      return respond(app, cxn, reject, true);
    }
    Action action;
    if constexpr (ZuIsSame<M, Negotiate>{}) {
      action = m_link->pendingNegotiate(m_generation, now, message);
    } else {
      action = m_link->pendingEstablish(m_generation, now, message);
      if (action.event == Event::Prepared) {
	m_selecting = true;
	cxn->bind_(m_link.ptr(), [this, owner = ZmRef{cxn}](bool bound) {
	  if (!bound || !m_link || m_link->cxn() != owner.ptr()) owner->disconnect_(false);
	  closed(owner.ptr());
	});
	return 0;
      }
    }
    if (!action.hasOutput()) return -1;
    bool final = action.event == Event::Rejected;
    if (final) closed(cxn);
    return respond(app, cxn, action, final);
  }

  template <typename App, typename Cxn>
  int respond(App *app, Cxn *cxn, const Action &action, bool final) {
    auto allocator = app->fixFrameAllocator();
    auto frame = action.message([this, allocator]<typename M>(const M &native) -> ZmRef<ZiIOBuf> {
      auto sized = Framing::template size<Entry<M>>(native);
      if (!sized || sized.extent > m_cap) return {};
      auto frame = allocator->allocBuf(nullptr, unsigned(sized.extent));
      if (!frame) return {};
      auto saved = Framing::template save<Entry<M>>({frame->data(), sized.extent}, native);
      if (!saved) return {};
      frame->length = unsigned(saved.extent);
      return frame;
    });
    if (!frame) return -1;
    m_selecting = final;
    if constexpr (Link::fixSharedRx()) {
      if (!cxn->send(ZuMv(frame), final)) return -1;
    } else {
      constexpr unsigned capacity = Ztls_::TxRecordCapacity;
      while (frame->length > capacity) {
	auto chunk = allocator->allocBuf(nullptr, capacity);
	if (!chunk) return -1;
	memcpy(chunk->data(), frame->data(), capacity);
	if (!cxn->send(ZuMv(chunk))) return -1;
	frame->advance(capacity);
      }
      if (!cxn->send(ZuMv(frame))) return -1;
      if (final) cxn->disconnect_(true);
    }
    return final ? 0 : 1;
  }

  SBERxFramer<Framing>	m_framer;
  const unsigned	m_cap;
  ZmRef<Link>		m_link;
  uint64_t		m_generation = 0;
  bool			m_selecting = false;
};

template <typename Framing> struct Engine {
  template <typename Impl, typename Native>
  using Link = FIXP::Link<Impl, Native, Framing>;
};

template <typename App, typename Messages, typename Net = TCP, typename Framing = SOFH>
using Client = Zfix::Client<App, Messages, Net, Engine<Framing>::template Link>;
template <typename App, typename Messages, typename Net = TCP, typename Framing = SOFH>
using Server = Zfix::Server<App, Messages, Net, Engine<Framing>::template Link>;

} // Zfix::FIXP

#endif /* ZfixFIXPLink_HH */

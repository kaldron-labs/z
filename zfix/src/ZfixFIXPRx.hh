//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPRx_HH
#define ZfixFIXPRx_HH

#include <zof/ZfixFIXPContext.hh>
#include <zof/ZfixSeq.hh>

namespace Zfix::FIXP {

inline constexpr SeqLimits RxSeqLimits{.sequenceLimit = NullSeqNo - 1};

namespace Rx_ {

struct Input {
  FIXPRequestContext	context;

  uint64_t key() const { return context.seqNo(); }
  uint64_t length() const { return 1; }
  uint64_t retainedBytes() const { return context.memory(); }
};

ZmPQueueDerive(Queue, Input,
  ZmPQueueHeapID<"Zfix.FIXP.Rx",
    ZmPQueueNode<ZuObject,
      ZmPQueueOverlap<false, ZmPQueueOverwrite<false>>>>);

} // Rx_

// Application Rx owns this helper. The protocol state supplies the sequence
// for each correlated retransmission, and owns its request/retry schedule.
// Impl hooks: fixpPostDrainRx(binding, ticket) posts drain(binding, ticket);
// fixpNotAppliedRx(binding, span) must admit an idempotent gap notice before skipping it;
// fixpDeliverRx(context) returns 1 for delivery, 0 to pause, or -1 to fail.
// All hooks run on application Rx. A frame's retained context is assigned
// its wire identity before admission and survives an eligible reconnect.
template <typename Impl>
class Rx : private SeqRx<Rx<Impl>, Rx_::Queue> {
  using Base = SeqRx<Rx<Impl>, Rx_::Queue>;
friend Base;
public:
  using Span = Base::Span;

  explicit Rx(Impl *owner, SeqLimits limits = RxSeqLimits, uint64_t initialNext = 1) :
      Base{limits}, m_owner{owner}, m_limit{limits.sequenceLimit}, m_initial{initialNext},
      m_admitted{initialNext}
  {
    Base::clear_(initialNext);
  }

  bool bind(uint64_t generation, unsigned flow) {
    if (!generation || generation <= m_lastBinding || flow > Flow::None ||
	(m_lastBinding && m_flow != flow)) return false;
    Base::hold_();
    m_binding = m_lastBinding = generation;
    m_flow = flow;
    m_live = 0;
    m_failed = false;
    if (!m_pending) Base::resume_();
    return true;
  }

  bool unbind(uint64_t generation) {
    if (!generation || m_binding != generation) return false;
    m_binding = 0;
    m_live = 0;
    Base::hold_();
    return true;
  }

  void reset() {
    m_binding = m_live = 0;
    m_admitted = m_initial;
    m_pending = {};
    m_failed = false;
    Base::clear_(m_initial);
  }

  bool sequence(uint64_t generation, uint64_t next) {
    if (!current(generation) || !sequenced() || !validNumber(next)) return false;
    m_live = next;
    return observe(next);
  }

  bool beginReplay(uint64_t generation) {
    if (!current(generation) || m_flow != Flow::Recoverable) return false;
    m_live = 0;
    return true;
  }

  // Zero indicates a missing live sequence or stale/disallowed generation.
  // NullSeqNo indicates unsequenced delivery. Explicit replay numbering
  // advances only the state's replay cursor, leaving this live cursor alone.
  uint64_t number(uint64_t generation, uint64_t replay = NullSeqNo) {
    if (!current(generation) || m_flow == Flow::None) return 0;
    if (replay != NullSeqNo)
      return m_flow == Flow::Recoverable && validNumber(replay) ? replay : 0;
    if (m_flow == Flow::Unsequenced) return NullSeqNo;
    if (!validNumber(m_live)) return 0;
    return m_live++;
  }

  unsigned receive(FIXPRequestContext context) {
    const auto &identity = context.context();
    if (!context || !context.memory() || !current(identity.binding) ||
	identity.flow != m_flow || m_flow == Flow::None) return SeqResult::Invalid;
    if (m_flow == Flow::Unsequenced) {
      if (identity.seqNo != NullSeqNo || identity.retransmitted) return SeqResult::Invalid;
      if (m_pending) return SeqResult::Overload;
      m_pending = ZuMv(context);
      deliver();
      return SeqResult::Accepted;
    }
    const auto seqNo = identity.seqNo;
    if (!validNumber(seqNo) || (identity.retransmitted && m_flow != Flow::Recoverable))
      return SeqResult::Invalid;
    if (m_flow == Flow::Idempotent) {
      // Below the observed frontier a value is already received or already
      // reported as unapplied. Keep accepting later values on this binding.
      if (seqNo < Base::received_()) return SeqResult::Duplicate;
      if (!observe(seqNo) || !current(identity.binding)) return SeqResult::Invalid;
    }
    return Base::receive_(new typename Base::Msg{Rx_::Input{ZuMv(context)}},
      m_pending.memory(), bool(m_pending));
  }

  // Resume uses the current binding ticket, while delivery keeps the pending
  // message's original binding and sequence in its immutable context.
  int resume(uint64_t generation) {
    if (!current(generation)) return 0;
    if (m_delivering) return 0;
    if (!m_pending) return 1;
    return deliver();
  }

  void drain(uint64_t generation, uint64_t ticket) {
    if (!current(generation) || m_pending) return;
    Base::drain_(ticket);
    if (m_flow == Flow::Idempotent) skipIdempotent();
  }

  uint64_t binding() const { return m_binding; }
  uint64_t liveNext() const { return m_live; }
  uint64_t nextAdmitted() const { return m_admitted; }
  uint64_t retainedBytes() const { return Base::retainedBytes_() + m_pending.memory(); }
  uint64_t retainedCount() const { return uint64_t(Base::retained_()) + bool(m_pending); }
  bool paused() const { return bool(m_pending); }
  bool failed() const { return m_failed; }
  const FIXPRequestContext &pending() const { return m_pending; }
  Span gap() const { return m_flow == Flow::Recoverable ? Base::gap_() : Span{}; }

private:
  bool current(uint64_t generation) const {
    return generation && generation == m_binding && !m_failed;
  }
  bool sequenced() const {
    return m_flow == Flow::Recoverable || m_flow == Flow::Idempotent;
  }
  bool validNumber(uint64_t next) const { return next && next <= m_limit; }

  bool observe(uint64_t next) {
    auto before = Base::received_();
    if (next <= before) return true;
    if (m_flow == Flow::Idempotent) {
      auto gen = m_binding;
      if (!m_owner->fixpNotAppliedRx(gen, Span{before, next - before}) || !current(gen))
	return false;
      Base::observe_(next);
      skipIdempotent();
    } else {
      Base::observe_(next);
    }
    return true;
  }

  void skipIdempotent() {
    auto missing = Base::gap_();
    if (!missing.length() || missing.key() != Base::expected_()) return;
    bool idle = !Base::held_() && !Base::retained_();
    if (idle) Base::hold_();
    Base::advance_(missing.key() + missing.length());
    if (idle) Base::resume_();
    if (!m_pending) m_admitted = Base::expected_();
  }

  void processRx(typename Base::Msg *message) {
    m_pending = ZuMv(message->data().context);
    deliver();
  }

  int deliver() {
    ZmAssert(m_pending && !m_delivering);
    auto seqNo = m_pending.seqNo();
    m_delivering = true;
    int status = m_owner->fixpDeliverRx(m_pending);
    m_delivering = false;
    if (status <= 0) {
      m_failed = status < 0;
      Base::hold_();
      return status;
    }
    m_pending = {};
    if (seqNo != NullSeqNo) m_admitted = seqNo + 1;
    if (m_flow == Flow::Idempotent) {
      skipIdempotent();
      if (Base::expected_() > m_admitted) m_admitted = Base::expected_();
    }
    if (m_binding && Base::held_()) Base::resume_();
    return 1;
  }

  void postRx(uint64_t ticket) {
    if (m_binding) m_owner->fixpPostDrainRx(m_binding, ticket);
  }

  // SeqRx does queue accounting and drain scheduling. The FIXP state owns
  // re-request correlation and lets Link pull the next gap after a batch.
  void requestRx(const Span &, const Span &) { }
  void reRequestRx(const Span &) { }
  void armGap(uint64_t) { }
  void cancelGap() { }

  Impl			*const m_owner;
  const uint64_t	m_limit;
  const uint64_t	m_initial;

  FIXPRequestContext	m_pending;
  uint64_t		m_binding = 0;
  uint64_t		m_lastBinding = 0;
  uint64_t		m_live = 0;
  uint64_t		m_admitted;
  unsigned		m_flow = Flow::None;
  bool			m_failed = false;
  bool			m_delivering = false;
};

} // Zfix::FIXP

#endif /* ZfixFIXPRx_HH */

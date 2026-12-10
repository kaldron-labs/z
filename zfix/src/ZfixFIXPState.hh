//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPState_HH
#define ZfixFIXPState_HH

#include <zof/ZfixFIXP.hh>

namespace Zfix::FIXP {

// The scheduler and its deadline checks share one clock. Stamp is the wire timestamp.
struct Clock {
  ZuTime	now{0};
  uint64_t	stamp = 0;
};
namespace Event {
  enum { Ignored, Progress, Prepared, Established, Rejected, TimedOut, Retired, Violation,
    PeerFinishedSending, LocalFinishedSending, Closing, Finalized,
    ReplayStarted, RecoveryRejected, ReplayRequested };
}
using Outbound = ZuUnion<
  void, Negotiate, NegotiationResponse, NegotiationReject, Establish, EstablishmentAck,
  EstablishmentReject, Sequence, UnsequencedHeartbeat, Terminate, FinishedSending,
  FinishedReceiving, RetransmitRequest, Retransmission, RetransmitReject, Applied, NotApplied>;
struct Action {
  unsigned	event = Event::Ignored;
  uint8_t	code = 0;
  uint64_t	generation = 0;
  uint64_t	retired = 0;
  uint64_t	peerSequence = NullSeqNo;
  uint64_t	requestTimestamp = 0;
  uint32_t	count = 0;
  Reason	reason;
  Outbound	outbound;

  bool hasOutput() const { return outbound.type() != 0; }

  template <typename Fn> decltype(auto) message(Fn &&fn) const {
    return outbound.cdispatch([this, &fn](auto, const auto &native) -> decltype(auto) {
      using M = ZuDecay<decltype(native)>;
      if constexpr (ZuIsSame<M, NegotiationReject>{} || ZuIsSame<M, EstablishmentReject>{} ||
        ZuIsSame<M, RetransmitReject>{} || ZuIsSame<M, Terminate>{}) {
	auto message = native;
	message.reason = reason;
	return fn(message);
      } else {
	return fn(native);
      }
    });
  }

  // Encode before handing the output buffer to Tx. Credentials borrow the session config.
  ZfixAPI ZfixSBE::Result save(ZuSpan<uint8_t> output) const;
};
struct Deadlines {
  uint64_t	pending = 0;
  uint64_t	active = 0;
  ZuTime	handshake;
  ZuTime	receive;
  ZuTime	send;
};

struct ReplaySequence {
  uint64_t	seqNo = NullSeqNo;
  bool		last = false;
};

// Mutations belong to the Rx owner. Tx supplies its next sequence at synchronization points.
class SessionState {
public:
  explicit SessionState(SessionConfig config) : m_config{ZuMv(config)} { }

  const SessionID &sessionID() const { return m_config.sessionID; }
  unsigned localFlow() const { return m_config.localFlow; }
  unsigned peerFlow() const { return m_peerFlow; }
  uint64_t generation() const { return m_active.generation; }
  bool finalized() const { return m_logical == Final; }
  bool sendFinishing() const { return m_sent != Open; }
  bool established(uint64_t generation) const {
    return generation && m_active.generation == generation && !m_active.closing;
  }
  bool admitsBusiness(uint64_t generation, bool draining = false) const {
    return established(generation) && m_peerFlow != Flow::None &&
      (m_received == Open || (draining && m_received == Finishing));
  }
  bool sendsBusiness(uint64_t generation) const {
    return established(generation) && m_config.localFlow != Flow::None &&
      m_sent == Open && m_received != Finished;
  }
  Deadlines deadlines() const {
    return {m_pending.generation, m_active.generation,
      m_pending.deadline, m_active.receive, m_active.send};
  }

  ZfixAPI Action start(uint64_t generation, Clock, uint64_t nextLocal = 1);
  ZfixAPI Action receive(uint64_t generation, Clock, const Negotiate &);
  ZfixAPI Action receive(uint64_t generation, Clock, const NegotiationResponse &);
  ZfixAPI Action receive(uint64_t generation, Clock, const NegotiationReject &);
  ZfixAPI Action receive(
    uint64_t generation, Clock, const Establish &, uint64_t nextLocal = 1);
  ZfixAPI Action prepare(
    uint64_t generation, Clock, const Establish &, uint64_t nextLocal = 1);
  ZfixAPI Action commit(uint64_t generation, Clock);
  ZfixAPI Action receive(uint64_t generation, Clock, const EstablishmentAck &);
  ZfixAPI Action receive(uint64_t generation, Clock, const EstablishmentReject &);
  ZfixAPI Action receive(uint64_t generation, Clock, const Sequence &);
  ZfixAPI Action receive(uint64_t generation, Clock, const UnsequencedHeartbeat &);
  ZfixAPI Action receive(uint64_t generation, Clock, const FinishedSending &);
  ZfixAPI Action receive(uint64_t generation, Clock, const FinishedReceiving &);
  ZfixAPI Action receive(uint64_t generation, Clock, const Terminate &);
  ZfixAPI Action receive(uint64_t generation, Clock, const RetransmitRequest &);
  ZfixAPI Action receive(uint64_t generation, Clock, const Retransmission &);
  ZfixAPI Action receive(uint64_t generation, Clock, const RetransmitReject &);

  ZfixAPI Action requestRecovery(uint64_t generation, Clock, uint64_t from, uint32_t count);
  ZfixAPI ReplaySequence receiveReplay(uint64_t generation);
  ZfixAPI bool replayServed(uint64_t generation, uint64_t requestTimestamp);
  ZfixAPI Action finishSending(uint64_t generation, Clock, uint64_t lastLocal);
  ZfixAPI Action confirmReceived(uint64_t generation, Clock);
  ZfixAPI Action terminate(uint64_t generation, Clock, uint8_t code, ZuCSpan reason = {});
  ZfixAPI Action lost(uint64_t generation);
  ZfixAPI Action expired(uint64_t generation, Clock, uint64_t nextLocal = 1);
  ZfixAPI bool received(uint64_t generation, ZuTime now);
  ZfixAPI void sent(uint64_t generation, ZuTime now);

private:
  enum { Unnegotiated, Negotiated, Final };
  enum { AcceptRequest, NegotiateResponse, EstablishResponse, Prepared };
  enum { Open, Finishing, Finished };

  struct Pending {
    uint64_t	generation = 0;
    uint64_t	request = 0;
    uint64_t	nextLocal = 1;
    ZuTime	deadline;
    unsigned	phase = AcceptRequest;
    uint32_t	peerInterval = 0;
    uint64_t	peerSequence = NullSeqNo;
  };
  struct Recovery {
    uint64_t	stamp = 0;
    uint64_t	first = 0;
    uint64_t	next = 0;
    uint32_t	count = 0;
    uint32_t	remaining = 0;
  };
  struct Active {
    uint64_t	generation = 0;
    ZuTime	receive;
    ZuTime	send;
    uint32_t	peerInterval = 0;
    bool	closing = false;
    Recovery	recovery;
    uint64_t	serving = NullSeqNo;
  };

  bool awaiting(uint64_t generation, unsigned phase) const {
    return generation && m_pending.generation == generation && m_pending.phase == phase;
  }
  bool correlate(uint64_t generation, unsigned phase, const SessionID &id, uint64_t stamp) const {
    return awaiting(generation, phase) && m_config.sessionID == id && m_pending.request == stamp;
  }
  bool peerFlowAllowed(unsigned flow) const {
    return flow <= Flow::None && (m_config.peerFlows & (1U<<flow)) &&
      (flow != Flow::None || m_config.localFlow != Flow::None);
  }
  bool peerIntervalAllowed(uint32_t interval) const {
    return interval >= m_config.minPeerKeepalive && interval <= m_config.maxPeerKeepalive;
  }
  CredentialDecision authenticate(unsigned what, const SessionID &id, ZuBSpan bytes) const {
    return m_config.authenticate ? m_config.authenticate(what, id, bytes) : CredentialDecision{};
  }

  Action establish_(Clock, bool resume);
  Action bind(uint64_t generation, Clock, uint32_t peerInterval, uint64_t peerSequence);
  Action reject(uint64_t generation, uint8_t code, ZuCSpan reason);
  Action violation(uint64_t generation, Clock, ZuCSpan reason,
    uint8_t code = TerminationCode::UnspecifiedError);

  SessionConfig	m_config; // immutable after construction
  Pending	m_pending;
  Active	m_active;
  uint64_t	m_lastGeneration = 0;
  uint64_t	m_lastEstablish = NullSeqNo;
  uint64_t	m_lastRecoveryStamp = NullSeqNo;
  uint64_t	m_lastSent = NullSeqNo;
  uint64_t	m_lastReceived = NullSeqNo;
  unsigned	m_logical = Unnegotiated;
  uint8_t	m_peerFlow = Flow::None;
  uint8_t	m_sent = Open;
  uint8_t	m_received = Open;
};

} // Zfix::FIXP

#endif /* ZfixFIXPState_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZfixFIXPState.hh>

namespace Zfix::FIXP {

ZtEnumImplNS(Flow);
ZtEnumImplNS(NegotiationRejectCode);
ZtEnumImplNS(EstablishmentRejectCode);
ZtEnumImplNS(RetransmitRejectCode);
ZtEnumImplNS(TerminationCode);

static ZuTime interval(uint32_t millis) {
  return {int64_t(millis/1000), int64_t(millis%1000)*1000000};
}

static bool sequenced(unsigned flow) {
  return flow == Flow::Recoverable || flow == Flow::Idempotent;
}

static bool validNext(uint64_t seqNo) { return seqNo && seqNo != NullSeqNo; }

static bool validRange(uint64_t from, uint32_t count) {
  return validNext(from) && count && count != UINT32_MAX && count <= NullSeqNo - from;
}

ZfixSBE::Result Action::save(ZuSpan<uint8_t> output) const
{
  if (!hasOutput()) return {};
  return message([output]<typename M>(const M &native) {
    return ZfixSBE::save<Entry<M>>(output, native);
  });
}

Action SessionState::start(uint64_t gen, Clock clock, uint64_t nextLocal)
{
  if (gen <= m_lastGeneration) return {};
  if (m_config.initiator && finalized())
    return {.event = Event::Rejected, .code = EstablishmentRejectCode::Unnegotiated,
      .generation = gen, .retired = gen, .reason = "finalized"};
  uint64_t old = m_pending.generation;
  m_lastGeneration = gen;
  m_pending = {gen, clock.stamp, nextLocal, clock.now + m_config.handshakeTimeout,
    m_config.initiator ? NegotiateResponse : AcceptRequest};
  Action action{.event = Event::Progress, .generation = gen, .retired = old};
  if (!m_config.initiator) return action;
  if (m_logical == Negotiated) {
    action = establish_(clock, true);
    action.retired = old;
  } else {
    action.outbound = Outbound{Negotiate{m_config.sessionID, clock.stamp, m_config.localFlow,
      ZuBSpan(m_config.credentials)}};
  }
  return action;
}

Action SessionState::establish_(Clock clock, bool resume)
{
  m_pending.phase = EstablishResponse;
  m_pending.request = clock.stamp;
  m_pending.deadline = clock.now + m_config.handshakeTimeout;
  auto seqNo = resume && m_config.localFlow == Flow::Recoverable ?
    m_pending.nextLocal : NullSeqNo;
  return {.event = Event::Progress, .generation = m_pending.generation,
    .outbound = Outbound{Establish{m_config.sessionID, clock.stamp,
      m_config.keepaliveInterval, seqNo, ZuBSpan(m_config.credentials)}}};
}

Action SessionState::bind(uint64_t gen, Clock clock, uint32_t peerInterval, uint64_t peerSequence)
{
  Action action{.event = Event::Established, .generation = gen,
    .retired = m_active.generation, .peerSequence = peerSequence};
  m_pending = {};
  m_active = {gen, clock.now + interval(peerInterval) + m_config.keepaliveGrace,
    clock.now + interval(m_config.keepaliveInterval), peerInterval};
  return action;
}

Action SessionState::reject(uint64_t gen, uint8_t code, ZuCSpan reason)
{
  m_pending = {};
  return {.event = Event::Rejected, .code = code, .generation = gen,
    .retired = gen, .reason = reason};
}

Action SessionState::receive(uint64_t gen, Clock clock, const Negotiate &msg)
{
  if (!awaiting(gen, AcceptRequest)) return {};
  if (clock.now >= m_pending.deadline) return expired(gen, clock);
  if (!(msg.sessionID == m_config.sessionID) || m_logical != Unnegotiated) {
    auto action = reject(gen, NegotiationRejectCode::DuplicateId, "session ID unavailable");
    action.outbound = Outbound{NegotiationReject{msg.sessionID, msg.timestamp, action.code}};
    return action;
  }
  if (!peerFlowAllowed(msg.clientFlow)) {
    auto action = reject(gen, NegotiationRejectCode::FlowTypeNotSupported, "client flow");
    action.outbound = Outbound{NegotiationReject{msg.sessionID, msg.timestamp, action.code}};
    return action;
  }
  auto decision = authenticate(CredentialRequest::Negotiate, msg.sessionID, msg.credentials);
  if (!decision.accepted) {
    auto action = reject(gen, NegotiationRejectCode::Credentials, decision.reason);
    action.outbound = Outbound{NegotiationReject{msg.sessionID, msg.timestamp, action.code}};
    return action;
  }
  m_logical = Negotiated;
  m_peerFlow = msg.clientFlow;
  m_pending.deadline = clock.now + m_config.handshakeTimeout;
  return {.event = Event::Progress, .generation = gen,
    .outbound = Outbound{NegotiationResponse{m_config.sessionID, msg.timestamp,
      m_config.localFlow, ZuBSpan(m_config.credentials)}}};
}

Action SessionState::receive(uint64_t gen, Clock clock, const NegotiationResponse &msg)
{
  if (!correlate(gen, NegotiateResponse, msg.sessionID, msg.requestTimestamp)) return {};
  if (clock.now >= m_pending.deadline) return expired(gen, clock);
  if (!peerFlowAllowed(msg.serverFlow))
    return reject(gen, NegotiationRejectCode::FlowTypeNotSupported, "server flow");
  auto decision =
    authenticate(CredentialRequest::NegotiationResponse, msg.sessionID, msg.credentials);
  if (!decision.accepted) return reject(gen, NegotiationRejectCode::Credentials, decision.reason);
  m_logical = Negotiated;
  m_peerFlow = msg.serverFlow;
  return establish_(clock, false);
}

Action SessionState::receive(uint64_t gen, Clock clock, const NegotiationReject &msg)
{
  if (!correlate(gen, NegotiateResponse, msg.sessionID, msg.requestTimestamp)) return {};
  if (clock.now >= m_pending.deadline) return expired(gen, clock);
  return reject(gen, msg.code, msg.reason);
}

Action SessionState::receive(uint64_t gen, Clock clock, const Establish &msg, uint64_t nextLocal)
{
  auto action = prepare(gen, clock, msg, nextLocal);
  if (action.event != Event::Prepared) return action;
  auto established = commit(gen, clock);
  established.outbound = ZuMv(action.outbound);
  return established;
}

Action SessionState::prepare(uint64_t gen, Clock clock, const Establish &msg, uint64_t nextLocal)
{
  if (established(gen) && !m_config.initiator) {
    return {.event = Event::Rejected, .code = EstablishmentRejectCode::AlreadyEstablished,
      .generation = gen, .reason = "already established",
      .outbound = Outbound{EstablishmentReject{msg.sessionID, msg.timestamp,
        EstablishmentRejectCode::AlreadyEstablished}}};
  }
  if (!awaiting(gen, AcceptRequest)) return {};
  if (clock.now >= m_pending.deadline) return expired(gen, clock);
  auto deny = [this, gen, &msg](uint8_t code, ZuCSpan reason) {
    auto action = reject(gen, code, reason);
    action.outbound = Outbound{EstablishmentReject{msg.sessionID, msg.timestamp, code}};
    return action;
  };
  if (!(msg.sessionID == m_config.sessionID))
    return deny(EstablishmentRejectCode::Unnegotiated, "unknown session ID");
  if (m_active.generation && msg.timestamp == m_lastEstablish)
    return deny(EstablishmentRejectCode::AlreadyEstablished, "already established");
  if (m_logical != Negotiated)
    return deny(EstablishmentRejectCode::Unnegotiated,
      finalized() ? "finalized" : "negotiate first");
  if (!peerIntervalAllowed(msg.keepaliveInterval))
    return deny(EstablishmentRejectCode::KeepaliveInterval, "client keepalive interval");
  if (msg.nextSeqNo != NullSeqNo &&
    (m_peerFlow != Flow::Recoverable || !validNext(msg.nextSeqNo)))
    return deny(EstablishmentRejectCode::Unspecified, "invalid client next sequence");
  auto decision = authenticate(CredentialRequest::Establish, msg.sessionID, msg.credentials);
  if (!decision.accepted) return deny(EstablishmentRejectCode::Credentials, decision.reason);
  m_pending.phase = Prepared;
  m_pending.deadline.null();
  m_pending.request = msg.timestamp;
  m_pending.peerInterval = msg.keepaliveInterval;
  m_pending.peerSequence = msg.nextSeqNo;
  auto next = m_config.localFlow == Flow::Recoverable ? nextLocal : NullSeqNo;
  return {.event = Event::Prepared, .generation = gen,
    .outbound = Outbound{EstablishmentAck{m_config.sessionID, msg.timestamp,
      m_config.keepaliveInterval, next}}};
}

Action SessionState::commit(uint64_t gen, Clock clock)
{
  if (!awaiting(gen, Prepared)) return {};
  if (m_logical != Negotiated)
    return reject(gen, EstablishmentRejectCode::Unnegotiated, "finalized");
  m_lastEstablish = m_pending.request;
  return bind(gen, clock, m_pending.peerInterval, m_pending.peerSequence);
}

Action SessionState::receive(uint64_t gen, Clock clock, const EstablishmentAck &msg)
{
  if (!correlate(gen, EstablishResponse, msg.sessionID, msg.requestTimestamp)) return {};
  if (clock.now >= m_pending.deadline) return expired(gen, clock);
  if (!peerIntervalAllowed(msg.keepaliveInterval))
    return reject(gen, EstablishmentRejectCode::KeepaliveInterval, "server keepalive interval");
  if (msg.nextSeqNo != NullSeqNo &&
    (m_peerFlow != Flow::Recoverable || !validNext(msg.nextSeqNo)))
    return reject(gen, EstablishmentRejectCode::Unspecified, "invalid server next sequence");
  return bind(gen, clock, msg.keepaliveInterval, msg.nextSeqNo);
}

Action SessionState::receive(uint64_t gen, Clock clock, const EstablishmentReject &msg)
{
  if (!correlate(gen, EstablishResponse, msg.sessionID, msg.requestTimestamp)) return {};
  if (clock.now >= m_pending.deadline) return expired(gen, clock);
  return reject(gen, msg.code, msg.reason);
}

bool SessionState::received(uint64_t gen, ZuTime now)
{
  if (!established(gen)) return false;
  m_active.receive = now + interval(m_active.peerInterval) + m_config.keepaliveGrace;
  return true;
}

void SessionState::sent(uint64_t gen, ZuTime now)
{
  if (established(gen)) m_active.send = now + interval(m_config.keepaliveInterval);
}

Action SessionState::receive(uint64_t gen, Clock clock, const Sequence &msg)
{
  if (!established(gen)) return {};
  if (!sequenced(m_peerFlow) || !validNext(msg.nextSeqNo))
    return violation(gen, clock, "invalid Sequence for peer flow");
  if (m_active.recovery.remaining)
    return violation(gen, clock, "Sequence before retransmission batch completed");
  received(gen, clock.now);
  return {.event = Event::Progress, .generation = gen, .peerSequence = msg.nextSeqNo};
}

Action SessionState::receive(uint64_t gen, Clock clock, const UnsequencedHeartbeat &)
{
  if (!established(gen)) return {};
  if (sequenced(m_peerFlow)) return violation(gen, clock, "invalid heartbeat for peer flow");
  received(gen, clock.now);
  return {.event = Event::Progress, .generation = gen};
}

Action SessionState::requestRecovery(uint64_t gen, Clock clock, uint64_t from, uint32_t count)
{
  auto &request = m_active.recovery;
  if (!admitsBusiness(gen, true) || m_peerFlow != Flow::Recoverable ||
    request.count || !validRange(from, count)) return {};
  if (m_received == Finishing && from + count - 1 > m_lastReceived) return {};
  uint64_t stamp = clock.stamp;
  // The clock can repeat between a partial batch and its remainder request.
  if (m_lastRecoveryStamp != NullSeqNo && stamp <= m_lastRecoveryStamp)
    stamp = m_lastRecoveryStamp + 1;
  if (stamp == NullSeqNo) return {};
  m_lastRecoveryStamp = stamp;
  request = {.stamp = stamp, .first = from, .count = count};
  return {.event = Event::Progress, .generation = gen, .peerSequence = from,
    .requestTimestamp = stamp, .count = count,
    .outbound = Outbound{RetransmitRequest{m_config.sessionID, stamp, from, count}}};
}

Action SessionState::receive(uint64_t gen, Clock clock, const Retransmission &msg)
{
  if (!established(gen) || msg.sessionID != m_config.sessionID) return {};
  if (m_peerFlow != Flow::Recoverable)
    return violation(gen, clock, "Retransmission for non-recoverable flow");
  auto &request = m_active.recovery;
  if (!request.count || msg.requestTimestamp != request.stamp) return {};
  if (request.remaining)
    return violation(gen, clock, "overlapping retransmission batch",
      TerminationCode::ReRequestInProgress);
  if (!validRange(msg.nextSeqNo, msg.count) ||
    msg.nextSeqNo != request.first || msg.count > request.count)
    return violation(gen, clock, "retransmission range outside outstanding request",
      TerminationCode::ReRequestOutOfBounds);
  request.next = msg.nextSeqNo;
  request.remaining = msg.count;
  received(gen, clock.now);
  return {.event = Event::ReplayStarted, .generation = gen, .peerSequence = msg.nextSeqNo,
    .requestTimestamp = msg.requestTimestamp, .count = msg.count};
}

ReplaySequence SessionState::receiveReplay(uint64_t gen)
{
  auto &request = m_active.recovery;
  if (!established(gen) || !request.remaining) return {};
  --request.remaining;
  ReplaySequence result{request.next++, !request.remaining};
  // The link can now request the lowest missing remainder.
  if (result.last) request = {};
  return result;
}

Action SessionState::receive(uint64_t gen, Clock clock, const RetransmitReject &msg)
{
  if (!established(gen) || msg.sessionID != m_config.sessionID) return {};
  auto &request = m_active.recovery;
  if (!request.count || request.remaining || msg.requestTimestamp != request.stamp) return {};
  Action action{.event = Event::RecoveryRejected, .code = msg.code, .generation = gen,
    .peerSequence = request.first, .requestTimestamp = request.stamp, .count = request.count,
    .reason = msg.reason};
  request = {};
  received(gen, clock.now);
  return action;
}

Action SessionState::receive(uint64_t gen, Clock clock, const RetransmitRequest &msg)
{
  if (!established(gen)) return {};
  if (m_config.localFlow != Flow::Recoverable)
    return violation(gen, clock, "RetransmitRequest for non-recoverable flow");
  if (msg.sessionID != m_config.sessionID)
    return {.event = Event::Progress, .generation = gen, .reason = "unknown session ID",
      .outbound = Outbound{RetransmitReject{
	msg.sessionID, msg.timestamp, RetransmitRejectCode::InvalidSession}}};
  if (m_active.serving != NullSeqNo)
    return violation(gen, clock, "overlapping RetransmitRequest",
      TerminationCode::ReRequestInProgress);
  if (!validRange(msg.fromSeqNo, msg.count) || msg.timestamp == NullSeqNo)
    return violation(gen, clock, "invalid retransmission request range",
      TerminationCode::ReRequestOutOfBounds);
  m_active.serving = msg.timestamp;
  received(gen, clock.now);
  return {.event = Event::ReplayRequested, .generation = gen, .peerSequence = msg.fromSeqNo,
    .requestTimestamp = msg.timestamp, .count = msg.count};
}

bool SessionState::replayServed(uint64_t gen, uint64_t stamp)
{
  if (!established(gen) || stamp == NullSeqNo || stamp != m_active.serving) return false;
  m_active.serving = NullSeqNo;
  return true;
}

Action SessionState::finishSending(uint64_t gen, Clock clock, uint64_t lastLocal)
{
  if (!sendsBusiness(gen)) return {};
  m_lastSent = sequenced(m_config.localFlow) ? lastLocal : NullSeqNo;
  if (sequenced(m_config.localFlow) && m_lastSent == NullSeqNo)
    return violation(gen, clock, "missing final local sequence");
  m_sent = Finishing;
  sent(gen, clock.now);
  return {.event = Event::Progress, .generation = gen,
    .outbound = Outbound{FinishedSending{m_config.sessionID, m_lastSent}}};
}

Action SessionState::receive(uint64_t gen, Clock clock, const FinishedSending &msg)
{
  if (!established(gen)) return {};
  if (!(msg.sessionID == m_config.sessionID) || m_peerFlow == Flow::None ||
    sequenced(m_peerFlow) == (msg.lastSeqNo == NullSeqNo) ||
    (m_received != Open && m_lastReceived != msg.lastSeqNo))
    return violation(gen, clock, "invalid FinishedSending");
  received(gen, clock.now);
  if (m_received == Finished)
    return {.event = Event::Progress, .generation = gen,
      .outbound = Outbound{FinishedReceiving{m_config.sessionID}}};
  m_received = Finishing;
  m_lastReceived = msg.lastSeqNo;
  return {.event = Event::PeerFinishedSending, .generation = gen, .peerSequence = msg.lastSeqNo};
}

Action SessionState::confirmReceived(uint64_t gen, Clock clock)
{
  if (!established(gen) || m_received != Finishing || m_active.recovery.count) return {};
  m_received = Finished;
  sent(gen, clock.now);
  return {.event = Event::Progress, .generation = gen,
    .outbound = Outbound{FinishedReceiving{m_config.sessionID}}};
}

Action SessionState::receive(uint64_t gen, Clock clock, const FinishedReceiving &msg)
{
  if (!established(gen)) return {};
  if (!(msg.sessionID == m_config.sessionID) || m_sent == Open)
    return violation(gen, clock, "unexpected FinishedReceiving");
  received(gen, clock.now);
  m_sent = Finished;
  auto action = terminate(gen, clock, TerminationCode::Finished);
  action.event = Event::LocalFinishedSending;
  return action;
}

Action SessionState::terminate(uint64_t gen, Clock clock, uint8_t code, ZuCSpan reason)
{
  if (!established(gen)) return {};
  if (code == TerminationCode::Finished) {
    if (m_sent != Finished && m_received != Finished) return {};
    m_logical = Final;
  }
  m_active.closing = true;
  m_active.send = {};
  m_active.receive = clock.now + interval(m_config.keepaliveInterval);
  return {.event = Event::Closing, .code = code, .generation = gen, .reason = reason,
    .outbound = Outbound{Terminate{m_config.sessionID, code}}};
}

Action SessionState::violation(uint64_t gen, Clock clock, ZuCSpan reason, uint8_t code)
{
  auto action = terminate(gen, clock, code, reason);
  action.event = Event::Violation;
  return action;
}

Action SessionState::receive(uint64_t gen, Clock clock, const Terminate &msg)
{
  if (!gen || gen != m_active.generation) return {};
  if (!(msg.sessionID == m_config.sessionID)) {
    if (m_active.closing) return {};
    return violation(gen, clock, "wrong session ID in Terminate");
  }
  bool echo = !m_active.closing;
  uint8_t code = msg.code;
  if (code == TerminationCode::Finished) {
    if (m_sent == Finished || m_received == Finished) m_logical = Final;
    else code = TerminationCode::UnspecifiedError;
  }
  auto action = lost(gen);
  action.code = code;
  action.reason = msg.reason;
  if (echo) action.outbound = Outbound{Terminate{m_config.sessionID, code}};
  return action;
}

Action SessionState::lost(uint64_t gen)
{
  if (!gen) return {};
  bool wasActive = gen == m_active.generation;
  if (wasActive) m_active = {};
  else if (gen == m_pending.generation) m_pending = {};
  else return {};
  return {.event = wasActive && finalized() ? Event::Finalized : Event::Retired,
    .generation = gen, .retired = gen};
}

Action SessionState::expired(uint64_t gen, Clock clock, uint64_t nextLocal)
{
  if (!gen) return {};
  if (gen == m_pending.generation) {
    if (!*m_pending.deadline || clock.now < m_pending.deadline) return {};
    auto action = lost(gen);
    action.event = Event::TimedOut;
    action.reason = "FIXP handshake timeout";
    return action;
  }
  if (gen != m_active.generation) return {};
  if (clock.now >= m_active.receive) {
    auto action = lost(gen);
    if (action.event != Event::Finalized) action.event = Event::TimedOut;
    action.reason = "FIXP peer keepalive timeout";
    return action;
  }
  if (m_active.closing || clock.now < m_active.send) return {};
  sent(gen, clock.now);
  Action action{.event = Event::Progress, .generation = gen};
  if (m_sent == Finishing) {
    action.outbound = Outbound{FinishedSending{m_config.sessionID, m_lastSent}};
  } else if (m_received == Finished) {
    action.outbound = Outbound{FinishedReceiving{m_config.sessionID}};
  } else if (sequenced(m_config.localFlow)) {
    if (!validNext(nextLocal)) return violation(gen, clock, "invalid heartbeat sequence");
    action.outbound = Outbound{Sequence{nextLocal}};
  } else {
    action.outbound = Outbound{UnsequencedHeartbeat{}};
  }
  return action;
}

} // Zfix::FIXP

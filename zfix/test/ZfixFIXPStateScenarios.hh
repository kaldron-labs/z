//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPStateScenarios_HH
#define ZfixFIXPStateScenarios_HH

#include <zof/ZfixFIXPState.hh>

namespace FIXPTest {

using namespace Zfix::FIXP;

constexpr uint8_t ID[] = {
  0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x46, 0x77,
  0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
};
constexpr uint8_t CredentialBytes[] = {0, 0xff, 0x80, 0, 'A'};
constexpr Clock NegotiateTime{ZuTime{1}, 0x0102030405060708};
constexpr Clock EstablishTime{ZuTime{2}, 0x0102030405154948};
constexpr Clock ReconnectTime{ZuTime{4}, 0x0102030405248b88};

static SessionConfig config(bool initiator)
{
  SessionConfig result;
  result.sessionID = ZuBSpan(ID);
  result.initiator = initiator;
  result.localFlow = initiator ? Flow::Idempotent : Flow::Recoverable;
  result.credentials = ZuBSpan(CredentialBytes);
  result.keepaliveGrace = ZuTime{0, 100000000};
  return result;
}

template <typename Message> struct Wire {
  uint8_t	bytes[128];
  Message	message;
  bool		valid = false;

  explicit Wire(ZuCSpan name) {
    auto input = fixtureFrame(name, bytes);
    auto result = SBE::load<Entry<Message>>(input, message);
    valid = result && result.extent == input.length();
  }
};

static bool matches(const Action &action, ZuCSpan name)
{
  uint8_t expected[128], actual[128];
  auto gold = fixtureFrame(name, expected);
  auto written = action.save(actual);
  return gold && written && gold == ZuBSpan(actual, written.extent);
}

static void advance(
  SessionState &client, SessionState &server, uint64_t gen, uint64_t nextServer = 1)
{
  auto negotiate = client.start(gen, NegotiateTime);
  server.start(gen, NegotiateTime);
  auto response = server.receive(gen, NegotiateTime, negotiate.outbound.p<Negotiate>());
  auto establish = client.receive(gen, EstablishTime, response.outbound.p<NegotiationResponse>());
  auto ack = server.receive(gen, EstablishTime, establish.outbound.p<Establish>(), nextServer);
  client.receive(gen, EstablishTime, ack.outbound.p<EstablishmentAck>());
}

static void handshake()
{
  ZuTestScope(handshake);
  unsigned authorizations = 0;
  auto acceptor = config(false);
  acceptor.authenticate = SessionConfig::Authenticate{&authorizations,
    [](unsigned *n, unsigned what, const SessionID &id, ZuBSpan bytes) -> CredentialDecision {
      ++*n;
      return {.accepted = id.bytes() == ZuBSpan(ID) && bytes == ZuBSpan(CredentialBytes) &&
        what != CredentialRequest::NegotiationResponse};
    }};
  SessionState client{config(true)}, server{ZuMv(acceptor)};
  unsigned delivered = 0;
  auto application = [&delivered](const SessionState &state, uint64_t gen, ZuBSpan frame) {
    if (frame && state.admitsBusiness(gen)) ++delivered;
  };
  uint8_t storage[32];
  auto business = fixtureFrame("session.application-71", storage);
  auto initiate = client.start(1, NegotiateTime);
  server.start(1, NegotiateTime);
  application(server, 1, business);
  application(client, 1, business);
  ZuCheck(delivered == 0 && !client.established(1) && !server.established(1));
  ZuCheck(matches(initiate, "session.negotiate"));
  Wire<Negotiate> negotiate{"session.negotiate"};
  Wire<NegotiationResponse> response{"session.negotiation-response"};
  Wire<Establish> establish{"session.establish"};
  Wire<EstablishmentAck> ack{"session.establishment-ack"};
  ZuCheck(negotiate.valid && response.valid && establish.valid && ack.valid);
  ZuCheck(matches(server.receive(1, NegotiateTime, negotiate.message),
    "session.negotiation-response"));
  ZuCheck(matches(client.receive(1, EstablishTime, response.message), "session.establish"));
  application(server, 1, business);
  ZuCheck(delivered == 0);
  auto accepted = server.receive(1, EstablishTime, establish.message);
  ZuCheck(accepted.event == Event::Established && matches(accepted, "session.establishment-ack"));
  auto connected = client.receive(1, EstablishTime, ack.message);
  ZuCheck(connected.event == Event::Established && !connected.hasOutput() &&
    connected.peerSequence == 1 &&
    server.peerFlow() == Flow::Idempotent && client.peerFlow() == Flow::Recoverable &&
    authorizations == 2);
  application(client, 1, business);
  ZuCheck(delivered == 1);
  auto duplicate = server.receive(1, EstablishTime, establish.message);
  ZuCheck(duplicate.event == Event::Rejected &&
    duplicate.code == EstablishmentRejectCode::AlreadyEstablished && server.established(1));

  server.start(2, ReconnectTime);
  Wire<Establish> foreign{"session.foreign-reestablish"};
  auto rejected = server.receive(2, ReconnectTime, foreign.message);
  ZuCheck(foreign.valid && rejected.event == Event::Rejected && rejected.retired == 2 &&
    server.established(1) && authorizations == 2);
  server.start(3, ReconnectTime);
  auto replay = server.prepare(3, ReconnectTime, establish.message);
  ZuCheck(replay.event == Event::Rejected &&
    replay.code == EstablishmentRejectCode::AlreadyEstablished &&
    server.established(1) && !server.established(3));
  auto replacement = establish.message;
  replacement.timestamp = ReconnectTime.stamp;
  server.start(4, ReconnectTime);
  auto prepared = server.prepare(4, ReconnectTime, replacement);
  ZuCheck(prepared.event == Event::Prepared && server.established(1) && !server.established(4));
  ZuCheck(server.lost(4).retired == 4 && server.established(1));
  server.start(5, ReconnectTime);
  auto retry = server.prepare(5, ReconnectTime, replacement);
  ZuCheck(retry.event == Event::Prepared && server.established(1));
  auto replaced = server.commit(5, ReconnectTime);
  ZuCheck(replaced.event == Event::Established && replaced.retired == 1 && server.established(5));
}

static void rejection()
{
  ZuTestScope(rejection);
  auto denied = config(false);
  denied.authenticate = SessionConfig::Authenticate{
    [](unsigned, const SessionID &, ZuBSpan) -> CredentialDecision {
      return {.accepted = false, .reason = "denied"};
    }};
  SessionState client{config(true)}, server{ZuMv(denied)};
  Wire<NegotiationReject> refused{"session.negotiation-reject"};
  Wire<Negotiate> negotiate{"session.negotiate"};
  client.start(1, NegotiateTime);
  server.start(1, NegotiateTime);
  auto response = server.receive(1, NegotiateTime, negotiate.message);
  ZuCheck(refused.valid && response.event == Event::Rejected && response.retired == 1 &&
    response.reason == "denied" && matches(response, "session.negotiation-reject"));
  auto failure = client.receive(1, NegotiateTime, refused.message);
  ZuCheck(failure.event == Event::Rejected && failure.retired == 1 &&
    failure.reason == "denied" && !client.admitsBusiness(1));
  ZuCheck(!server.deadlines().pending && !client.deadlines().pending);

  auto establishDenied = config(false);
  establishDenied.authenticate = SessionConfig::Authenticate{
    [](unsigned what, const SessionID &, ZuBSpan) -> CredentialDecision {
      if (what == CredentialRequest::Establish) return {.accepted = false, .reason = "denied"};
      return {};
    }};
  SessionState otherClient{config(true)}, otherServer{ZuMv(establishDenied)};
  otherClient.start(2, NegotiateTime);
  otherServer.start(2, NegotiateTime);
  auto negotiated = otherServer.receive(2, NegotiateTime, negotiate.message);
  otherClient.receive(2, EstablishTime, negotiated.outbound.p<NegotiationResponse>());
  Wire<Establish> establish{"session.establish"};
  Wire<EstablishmentReject> noEstablish{"session.establishment-reject"};
  auto rejected = otherServer.receive(2, EstablishTime, establish.message);
  ZuCheck(matches(rejected, "session.establishment-reject") && noEstablish.valid);
  auto deniedClient = otherClient.receive(2, EstablishTime, noEstablish.message);
  ZuCheck(deniedClient.event == Event::Rejected && deniedClient.reason == "denied" &&
    !otherClient.established(2) && !otherServer.established(2));
}

static void resumeAndFinish()
{
  ZuTestScope(resumeAndFinish);
  SessionState client{config(true)}, server{config(false)};
  advance(client, server, 1);
  ZuCheck(client.established(1) && server.established(1));
  auto heartbeat = server.expired(1, Clock{ZuTime{3}}, 73);
  ZuCheck(matches(heartbeat, "session.heartbeat"));
  auto timeout = client.expired(1, Clock{ZuTime{3, 100000000}});
  ZuCheck(timeout.event == Event::TimedOut && timeout.retired == 1 && !client.established(1) &&
    !*client.deadlines().receive);
  ZuCheck(server.lost(1).event == Event::Retired);

  auto reestablish = client.start(2, ReconnectTime);
  ZuCheck(matches(reestablish, "session.reestablish"));
  Wire<EstablishmentAck> oldAck{"session.establishment-ack"};
  ZuCheck(client.receive(1, ReconnectTime, oldAck.message).event == Event::Ignored &&
    client.receive(2, ReconnectTime, oldAck.message).event == Event::Ignored &&
    client.expired(1, ReconnectTime).event == Event::Ignored &&
    client.deadlines().pending == 2 && !client.established(2));
  server.start(2, ReconnectTime);
  auto ack = server.receive(2, ReconnectTime, reestablish.outbound.p<Establish>(), 73);
  ZuCheck(matches(ack, "session.reestablishment-ack"));
  auto resumed = client.receive(2, ReconnectTime, ack.outbound.p<EstablishmentAck>());
  ZuCheck(resumed.event == Event::Established && resumed.peerSequence == 73 &&
    client.established(2) && server.established(2));

  auto finish = server.finishSending(2, ReconnectTime, 73);
  ZuCheck(matches(finish, "session.finished-sending") && !server.sendsBusiness(2));
  auto pending = client.receive(2, ReconnectTime, finish.outbound.p<FinishedSending>());
  ZuCheck(pending.event == Event::PeerFinishedSending && pending.peerSequence == 73 &&
    !client.admitsBusiness(2) && !client.finalized());
  auto repeated = server.expired(2, Clock{ZuTime{5}}, 74);
  ZuCheck(matches(repeated, "session.finished-sending"));
  auto drained = client.confirmReceived(2, Clock{ZuTime{5}});
  ZuCheck(matches(drained, "session.finished-receiving"));
  auto sent = server.receive(2, Clock{ZuTime{5}}, drained.outbound.p<FinishedReceiving>());
  ZuCheck(sent.event == Event::LocalFinishedSending && server.finalized() &&
    !server.established(2));
  auto closed = client.receive(2, Clock{ZuTime{5}}, sent.outbound.p<Terminate>());
  ZuCheck(closed.event == Event::Finalized && closed.retired == 2 && client.finalized());
  ZuCheck(server.receive(2, Clock{ZuTime{5}}, closed.outbound.p<Terminate>()).event ==
    Event::Finalized);
  server.start(3, Clock{ZuTime{6}});
  Wire<Establish> retry{"session.reestablish"};
  auto terminal = server.receive(3, Clock{ZuTime{6}}, retry.message);
  ZuCheck(matches(terminal, "session.finalized-reject") && !server.established(3));
}

static void pendingTimeout()
{
  ZuTestScope(pendingTimeout);
  SessionState client{config(true)};
  client.start(1, NegotiateTime);
  auto timed = client.expired(1, Clock{ZuTime{6}});
  Wire<NegotiationResponse> old{"session.negotiation-response"};
  ZuCheck(timed.event == Event::TimedOut && timed.retired == 1 && !client.deadlines().pending);
  ZuCheck(client.receive(1, EstablishTime, old.message).event == Event::Ignored);
}

static void recovery()
{
  ZuTestScope(recovery);
  SessionState client{config(true)}, server{config(false)};
  advance(client, server, 1, 73);
  Wire<RetransmitRequest> request{"session.start-replay"};
  Wire<Retransmission> batch{"session.replay-71"}, remainder{"session.replay-72"};
  ZuCheck(request.valid && batch.valid && remainder.valid);
  Clock time{ZuTime{2, 100000000}, request.message.timestamp};
  auto recovery = client.requestRecovery(1, time, 71, 2);
  ZuCheck(matches(recovery, "session.start-replay") && recovery.count == 2 &&
    recovery.peerSequence == 71 && recovery.requestTimestamp == request.message.timestamp);
  ZuCheck(!client.requestRecovery(1, time, 72, 1).hasOutput());
  ZuCheck(!server.requestRecovery(1, time, 71, 2).hasOutput());

  auto oldDeadline = client.deadlines().receive;
  auto stale = batch.message;
  --stale.requestTimestamp;
  ZuCheck(client.receive(1, time, stale).event == Event::Ignored);
  stale = batch.message;
  stale.sessionID.octets[0] ^= 0x80;
  ZuCheck(client.receive(1, time, stale).event == Event::Ignored);
  ZuCheck(client.receive(2, time, batch.message).event == Event::Ignored &&
    client.deadlines().receive == oldDeadline && client.receiveReplay(1).seqNo == NullSeqNo);

  auto provider = server.receive(1, time, request.message);
  ZuCheck(provider.event == Event::ReplayRequested && provider.peerSequence == 71 &&
    provider.requestTimestamp == request.message.timestamp && provider.count == 2);
  ZuCheck(!server.replayServed(2, provider.requestTimestamp) &&
    !server.replayServed(1, provider.requestTimestamp + 1));
  ZuCheck(server.replayServed(1, provider.requestTimestamp) &&
    !server.replayServed(1, provider.requestTimestamp));

  auto replay = client.receive(1, time, batch.message);
  ZuCheck(replay.event == Event::ReplayStarted && replay.peerSequence == 71 &&
    replay.count == 1 && client.deadlines().receive > oldDeadline);
  ZuCheck(client.receiveReplay(2).seqNo == NullSeqNo &&
    !client.requestRecovery(1, time, 72, 1).hasOutput());
  auto slot = client.receiveReplay(1);
  ZuCheck(slot.last && slot.seqNo == 71 && client.receiveReplay(1).seqNo == NullSeqNo);
  ZuCheck(client.receive(1, time, batch.message).event == Event::Ignored);

  // The next request receives a distinct stamp even in the same clock tick.
  auto next = client.requestRecovery(1, time, 72, 1);
  ZuCheck(matches(next, "session.request-remainder") &&
    next.requestTimestamp == recovery.requestTimestamp + 1);
  auto serveNext = server.receive(1, time, next.outbound.p<RetransmitRequest>());
  ZuCheck(serveNext.event == Event::ReplayRequested && serveNext.peerSequence == 72 &&
    serveNext.count == 1 && server.replayServed(1, serveNext.requestTimestamp));
  ZuCheck(client.receive(1, time, batch.message).event == Event::Ignored);
  auto replay2 = client.receive(1, time, remainder.message);
  slot = client.receiveReplay(1);
  ZuCheck(replay2.event == Event::ReplayStarted && replay2.peerSequence == 72 &&
    slot.last && slot.seqNo == 72 && client.receiveReplay(1).seqNo == NullSeqNo);
}

static void recoveryFailures()
{
  ZuTestScope(recoveryFailures);
  SessionState client{config(true)}, server{config(false)};
  advance(client, server, 1);
  Wire<RetransmitRequest> request{"session.start-replay"};
  Wire<RetransmitReject> unavailable{"session.replay-unavailable"};
  Clock time{ZuTime{2}, request.message.timestamp};
  ZuCheck(request.valid && unavailable.valid);
  ZuCheck(!client.requestRecovery(1, time, 0, 1).hasOutput() &&
    !client.requestRecovery(1, time, 71, 0).hasOutput() &&
    !client.requestRecovery(1, time, NullSeqNo - 1, 2).hasOutput() &&
    !client.requestRecovery(1, time, 71, UINT32_MAX).hasOutput());
  ZuCheck(client.requestRecovery(1, time, 71, 2).hasOutput());
  ZuCheck(client.receive(2, time, unavailable.message).event == Event::Ignored);
  auto rejected = client.receive(1, time, unavailable.message);
  unavailable.bytes[35] = 'x';
  ZuCheck(rejected.event == Event::RecoveryRejected &&
    rejected.code == RetransmitRejectCode::OutOfRange && rejected.reason == "unavailable" &&
    rejected.requestTimestamp == time.stamp && rejected.peerSequence == 71 &&
    rejected.count == 2 && client.established(1) && client.receiveReplay(1).seqNo == NullSeqNo);
  ZuCheck(client.requestRecovery(1, time, 71, 2).hasOutput());
  ZuCheck(client.receive(1, time, unavailable.message).event == Event::Ignored);

  auto foreign = request.message;
  foreign.sessionID.octets[0] ^= 0x80;
  auto denied = server.receive(1, time, foreign);
  ZuCheck(denied.outbound.is<RetransmitReject>() &&
    denied.outbound.p<RetransmitReject>().code == RetransmitRejectCode::InvalidSession);
  ZuCheck(server.receive(2, time, request.message).event == Event::Ignored);
  auto serve = server.receive(1, time, request.message);
  ZuCheck(serve.event == Event::ReplayRequested);
  auto concurrent = server.receive(1, time, request.message);
  ZuCheck(concurrent.event == Event::Violation &&
    concurrent.code == TerminationCode::ReRequestInProgress &&
    !server.replayServed(1, request.message.timestamp));

  Retransmission wrong{client.sessionID(), time.stamp + 1, 72, 1};
  auto bounds = client.receive(1, time, wrong);
  ZuCheck(bounds.event == Event::Violation &&
    bounds.code == TerminationCode::ReRequestOutOfBounds);
  ZuCheck(client.receiveReplay(1).seqNo == NullSeqNo);
}

static void recoveryAcrossBindings()
{
  ZuTestScope(recoveryAcrossBindings);
  SessionState client{config(true)}, server{config(false)};
  advance(client, server, 1, 73);
  Wire<RetransmitRequest> request{"session.start-replay"};
  Clock time{ZuTime{2}, request.message.timestamp};
  ZuCheck(request.valid);
  ZuCheck(client.requestRecovery(1, time, 71, 2).hasOutput());
  ZuCheck(server.receive(1, time, request.message).event == Event::ReplayRequested);
  Retransmission batch{client.sessionID(), time.stamp, 71, 2};
  ZuCheck(client.receive(1, time, batch).event == Event::ReplayStarted);
  auto first = client.receiveReplay(1);
  ZuCheck(first.seqNo == 71 && !first.last);
  auto reconnect = client.start(2, ReconnectTime);
  server.start(2, ReconnectTime);
  auto ack = server.receive(2, ReconnectTime, reconnect.outbound.p<Establish>(), 73);
  ZuCheck(client.receive(2, ReconnectTime, ack.outbound.p<EstablishmentAck>()).event ==
    Event::Established);
  ZuCheck(!server.replayServed(1, time.stamp) &&
    client.receiveReplay(1).seqNo == NullSeqNo && client.receiveReplay(2).seqNo == NullSeqNo);
  Clock after{ReconnectTime.now, time.stamp};
  auto next = client.requestRecovery(2, after, 72, 1);
  ZuCheck(next.hasOutput() && next.requestTimestamp != time.stamp);
  ZuCheck(client.receive(1, after, batch).event == Event::Ignored &&
    client.receive(2, after, batch).event == Event::Ignored);
  auto finish = client.receive(2, after, FinishedSending{client.sessionID(), 72});
  ZuCheck(finish.event == Event::PeerFinishedSending && !client.admitsBusiness(2) &&
    client.admitsBusiness(2, true) && !client.confirmReceived(2, after).hasOutput());
  batch = {client.sessionID(), next.requestTimestamp, 72, 1};
  ZuCheck(client.receive(2, after, batch).event == Event::ReplayStarted);
  auto last = client.receiveReplay(2);
  ZuCheck(last.last && last.seqNo == 72);
  ZuCheck(matches(client.confirmReceived(2, after), "session.finished-receiving") &&
    !client.admitsBusiness(2, true));
}

static void recoveryBothDirections()
{
  ZuTestScope(recoveryBothDirections);
  auto initiator = config(true);
  initiator.localFlow = Flow::Recoverable;
  SessionState client{ZuMv(initiator)}, server{config(false)};
  advance(client, server, 1);
  Clock time{ZuTime{2}, 10};
  auto fromServerRequest = client.requestRecovery(1, time, 2, 1);
  auto fromClientRequest = server.requestRecovery(1, time, 9, 1);
  ZuCheck(fromServerRequest.hasOutput() && fromClientRequest.hasOutput());
  ZuCheck(client.receive(1, time, fromClientRequest.outbound.p<RetransmitRequest>()).event ==
    Event::ReplayRequested);
  ZuCheck(server.receive(1, time, fromServerRequest.outbound.p<RetransmitRequest>()).event ==
    Event::ReplayRequested);
  ZuCheck(client.replayServed(1, fromClientRequest.requestTimestamp) &&
    server.replayServed(1, fromServerRequest.requestTimestamp));
  auto id = client.sessionID();
  ZuCheck(client.receive(1, time, Retransmission{id, time.stamp, 2, 1}).event ==
    Event::ReplayStarted);
  ZuCheck(server.receive(1, time, Retransmission{id, time.stamp, 9, 1}).event ==
    Event::ReplayStarted);
  auto fromServer = client.receiveReplay(1), fromClient = server.receiveReplay(1);
  ZuCheck(fromServer.last && fromClient.last && fromServer.seqNo == 2 && fromClient.seqNo == 9);
}

} // FIXPTest

static void stateScenarios()
{
  ZuTestScope(stateScenarios);
  ZuTestCall(FIXPTest::handshake);
  ZuTestCall(FIXPTest::rejection);
  ZuTestCall(FIXPTest::resumeAndFinish);
  ZuTestCall(FIXPTest::pendingTimeout);
  ZuTestCall(FIXPTest::recovery);
  ZuTestCall(FIXPTest::recoveryFailures);
  ZuTestCall(FIXPTest::recoveryAcrossBindings);
  ZuTestCall(FIXPTest::recoveryBothDirections);
}

#endif /* ZfixFIXPStateScenarios_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed under the MIT license (see LICENSE for details)

// FIXP 1.0 SBE wire catalog, schema 2748 version 0

#ifndef ZfixFIXP_HH
#define ZfixFIXP_HH

#include <zof/ZfixLib.hh>

#include <stdint.h>
#include <string.h>

#include <zof/ZuTime.hh>
#include <zof/ZmFn.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>

#include <zof/ZfixSBE.hh>

namespace Zfix::FIXP {

enum { SchemaID = 2748 };
using Schema = ZfixSBE::Schema<>;
inline constexpr uint64_t NullSeqNo = UINT64_MAX;

struct SessionID {
  enum { Length = 16 };

  uint8_t	octets[Length]{};

  SessionID() = default;
  explicit SessionID(ZuBSpan bytes) { *this = bytes; }

  ZuBSpan bytes() const { return {octets, Length}; }

  SessionID &operator =(ZuBSpan bytes) {
    if (bytes.length() == Length) memmove(octets, bytes.data(), Length);
    return *this;
  }

  bool operator ==(const SessionID &other) const { return bytes() == other.bytes(); }

  struct Traits : public ZuBaseTraits<SessionID> {
    using Elem = uint8_t;
    enum { IsArray = 1 };
    static const Elem *data(const SessionID &id) { return id.octets; }
    static unsigned length(const SessionID &) { return Length; }
  };
  friend Traits ZuTraitsType(SessionID *);
};

ZtEnumNS(ZfixAPI, Flow, uint8_t, Recoverable, Idempotent, Unsequenced, None);
ZtEnumNS(ZfixAPI, NegotiationRejectCode, uint8_t,
  Credentials, FlowTypeNotSupported, DuplicateId, Unspecified);
ZtEnumNS(ZfixAPI, EstablishmentRejectCode, uint8_t,
  Unnegotiated, AlreadyEstablished, SessionBlocked, KeepaliveInterval, Credentials, Unspecified);
ZtEnumNS(ZfixAPI, RetransmitRejectCode, uint8_t,
  OutOfRange, InvalidSession, RequestLimitExceeded);
ZtEnumNS(ZfixAPI, TerminationCode, uint8_t,
  Finished, UnspecifiedError, ReRequestOutOfBounds, ReRequestInProgress);

namespace CredentialRequest {
  enum { Negotiate, NegotiationResponse, Establish };
}

using Reason = ZtString<ZtStringHeapID<"Zfix.FIXP.Reason">>;
struct CredentialDecision {
  bool		accepted = true;
  Reason	reason;
};
struct SessionConfig {
  SessionID	sessionID;
  uint8_t	localFlow = Flow::Idempotent;
  uint8_t	peerFlows = 0x0f;
  bool		initiator = true;
  uint32_t	keepaliveInterval = 1000;
  uint32_t	minPeerKeepalive = 1;
  uint32_t	maxPeerKeepalive = UINT32_MAX - 1;
  ZuTime	handshakeTimeout{5};
  ZuTime	keepaliveGrace{0};

  using Credentials = ZtArray<uint8_t, ZtArrayHeapID<"Zfix.FIXP.Credentials">>;
  using Authenticate = ZmFn<CredentialDecision(unsigned, const SessionID &, ZuBSpan)>;
  Credentials	credentials;
  Authenticate	authenticate;
};

struct Negotiate {
  enum { TemplateID = 1 };

  SessionID	sessionID;
  uint64_t	timestamp = 0;
  Flow::T	clientFlow = Flow::None;
  ZuBSpan	credentials;
};

ZfStruct(, (Negotiate, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (timestamp, (SBE::ID<2>),					UInt64),
  (clientFlow, (SBE::ID<3>, Enum<Flow::Map>),			UInt8),
  (credentials, (SBE::ID<4>, SBE::VarData<uint16_t>),		Bytes));

struct NegotiationResponse {
  enum { TemplateID = 2 };

  SessionID	sessionID;
  uint64_t	requestTimestamp = 0;
  Flow::T	serverFlow = Flow::None;
  ZuBSpan	credentials;
};

ZfStruct(, (NegotiationResponse, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (requestTimestamp, (SBE::ID<5>),				UInt64),
  (serverFlow, (SBE::ID<6>, Enum<Flow::Map>),			UInt8),
  (credentials, (SBE::ID<4>, SBE::VarData<uint16_t>),		Bytes));

struct NegotiationReject {
  enum { TemplateID = 3 };
  using Code = NegotiationRejectCode::T;

  SessionID	sessionID;
  uint64_t	requestTimestamp = 0;
  Code		code = NegotiationRejectCode::Unspecified;
  ZuCSpan	reason;
};

ZfStruct(, (NegotiationReject, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (requestTimestamp, (SBE::ID<5>),				UInt64),
  (code, (SBE::ID<7>, Enum<NegotiationRejectCode::Map>),	UInt8),
  (reason, (SBE::ID<8>, SBE::VarData<uint16_t>),		String));

struct Topic {
  enum { TemplateID = 4 };

  SessionID	sessionID;
  Flow::T	flow = Flow::None;
  uint32_t	keepaliveInterval = 0;
  ZuBSpan	classification;
};

ZfStruct(, (Topic, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (flow, (SBE::ID<8>, Enum<Flow::Map>),				UInt8),
  (keepaliveInterval, (SBE::ID<9>),				UInt32),
  (classification, (SBE::ID<10>, SBE::VarData<uint16_t>),	Bytes));

struct Establish {
  enum { TemplateID = 5 };

  SessionID	sessionID;
  uint64_t	timestamp = 0;
  uint32_t	keepaliveInterval = 0;
  uint64_t	nextSeqNo = NullSeqNo;
  ZuBSpan	credentials;
};

ZfStruct(, (Establish, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (timestamp, (SBE::ID<2>),					UInt64),
  (keepaliveInterval, (SBE::ID<9>),				UInt32),
  (nextSeqNo, (SBE::ID<11>, SBE::Opt),				UInt64),
  (credentials, (SBE::ID<4>, SBE::VarData<uint16_t>),		Bytes));

struct EstablishmentAck {
  enum { TemplateID = 6 };

  SessionID	sessionID;
  uint64_t	requestTimestamp = 0;
  uint32_t	keepaliveInterval = 0;
  uint64_t	nextSeqNo = NullSeqNo;
};

ZfStruct(, (EstablishmentAck, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (requestTimestamp, (SBE::ID<5>),				UInt64),
  (keepaliveInterval, (SBE::ID<9>),				UInt32),
  (nextSeqNo, (SBE::ID<11>, SBE::Opt),				UInt64));

struct EstablishmentReject {
  enum { TemplateID = 7 };
  using Code = EstablishmentRejectCode::T;

  SessionID	sessionID;
  uint64_t	requestTimestamp = 0;
  Code		code = EstablishmentRejectCode::Unspecified;
  ZuCSpan	reason;
};

ZfStruct(, (EstablishmentReject, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (requestTimestamp, (SBE::ID<5>),				UInt64),
  (code, (SBE::ID<12>, Enum<EstablishmentRejectCode::Map>),	UInt8),
  (reason, (SBE::ID<8>, SBE::VarData<uint16_t>),		String));

struct Sequence {
  enum { TemplateID = 8 };

  uint64_t	nextSeqNo = 0;
};

ZfStruct(, (Sequence, SBE),
  (nextSeqNo, (SBE::ID<11>),	UInt64));

struct Context {
  enum { TemplateID = 9 };

  SessionID	sessionID;
  uint64_t	nextSeqNo = 0;
};

ZfStruct(, (Context, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (nextSeqNo, (SBE::ID<11>),					UInt64));

struct UnsequencedHeartbeat {
  enum { TemplateID = 10 };
};

ZfStruct(, (UnsequencedHeartbeat, SBE));

struct RetransmitRequest {
  enum { TemplateID = 11 };

  SessionID	sessionID;
  uint64_t	timestamp = 0;
  uint64_t	fromSeqNo = 0;
  uint32_t	count = 0;
};

ZfStruct(, (RetransmitRequest, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (timestamp, (SBE::ID<2>),					UInt64),
  (fromSeqNo, (SBE::ID<13>),					UInt64),
  (count, (SBE::ID<14>),					UInt32));

struct Retransmission {
  enum { TemplateID = 12 };

  SessionID	sessionID;
  uint64_t	requestTimestamp = 0;
  uint64_t	nextSeqNo = 0;
  uint32_t	count = 0;
};

ZfStruct(, (Retransmission, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (requestTimestamp, (SBE::ID<5>),				UInt64),
  (nextSeqNo, (SBE::ID<11>),					UInt64),
  (count, (SBE::ID<14>),					UInt32));

struct RetransmitReject {
  enum { TemplateID = 13 };
  using Code = RetransmitRejectCode::T;

  SessionID	sessionID;
  uint64_t	requestTimestamp = 0;
  Code		code = RetransmitRejectCode::OutOfRange;
  ZuCSpan	reason;
};

ZfStruct(, (RetransmitReject, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (requestTimestamp, (SBE::ID<5>),				UInt64),
  (code, (SBE::ID<15>, Enum<RetransmitRejectCode::Map>),	UInt8),
  (reason, (SBE::ID<8>, SBE::VarData<uint16_t>),		String));

struct Terminate {
  enum { TemplateID = 14 };
  using Code = TerminationCode::T;

  SessionID	sessionID;
  Code		code = TerminationCode::Finished;
  ZuCSpan	reason;
};

ZfStruct(, (Terminate, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (code, (SBE::ID<16>, Enum<TerminationCode::Map>),		UInt8),
  (reason, (SBE::ID<8>, SBE::VarData<uint16_t>),		String));

struct FinishedSending {
  enum { TemplateID = 15 };

  SessionID	sessionID;
  uint64_t	lastSeqNo = NullSeqNo;
};

ZfStruct(, (FinishedSending, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes),
  (lastSeqNo, (SBE::ID<17>, SBE::Opt),				UInt64));

struct FinishedReceiving {
  enum { TemplateID = 16 };

  SessionID	sessionID;
};

ZfStruct(, (FinishedReceiving, SBE),
  (sessionID, (SBE::ID<1>, SBE::Count<SessionID::Length>),	Bytes));

struct Applied {
  enum { TemplateID = 17 };

  uint64_t	fromSeqNo = 0;
  uint32_t	count = 0;
};

ZfStruct(, (Applied, SBE),
  (fromSeqNo, (SBE::ID<13>),	UInt64),
  (count, (SBE::ID<14>),	UInt32));

struct NotApplied {
  enum { TemplateID = 18 };

  uint64_t	fromSeqNo = 0;
  uint32_t	count = 0;
};

ZfStruct(, (NotApplied, SBE),
  (fromSeqNo, (SBE::ID<13>),	UInt64),
  (count, (SBE::ID<14>),	UInt32));

// These two session-schema templates consume an application sequence number.
constexpr bool sequencedApplication(uint64_t templateID) {
  return templateID == Applied::TemplateID || templateID == NotApplied::TemplateID;
}

template <typename Object>
struct Entry : public ZfixSBE::MT<Object, SchemaID, Object::TemplateID, Schema> {
  enum { SequencedApplication = sequencedApplication(Object::TemplateID) };
};

using Catalog = ZfixSBE::MTList<
  Entry<Negotiate>, Entry<NegotiationResponse>, Entry<NegotiationReject>, Entry<Topic>,
  Entry<Establish>, Entry<EstablishmentAck>, Entry<EstablishmentReject>, Entry<Sequence>,
  Entry<Context>, Entry<UnsequencedHeartbeat>, Entry<RetransmitRequest>,
  Entry<Retransmission>, Entry<RetransmitReject>, Entry<Terminate>,
  Entry<FinishedSending>, Entry<FinishedReceiving>, Entry<Applied>, Entry<NotApplied>>;

} // Zfix::FIXP

#endif /* ZfixFIXP_HH */

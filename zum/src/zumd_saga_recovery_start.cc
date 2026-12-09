//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_recovery_start.hh"

namespace Zum {

ZfStruct(, (RecoveryStartSaga, FB),
  (capabilityID,	(Ctor<0>),			Bytes),
  (digest,		(Ctor<1>),			Bytes),
  (issuer,		(Ctor<2>),			String),
  (userID,		(Ctor<3>),			UInt64),
  (userVersion,		(Ctor<4>),			UInt64),
  (created,		(Ctor<5>),			Int64),
  (expires,		(Ctor<6>),			Int64),
  (actor,		(Ctor<7>),			String),
  (version,		(Ctor<8>),			UInt64),
  (oldState,		(Ctor<9>, Enum<State::Map>),	Int8),
  (oldUpdated,		(Ctor<10>),			Int64),
  (request,		(Ctor<11>),			UDT));

RecoveryStartSaga::RecoveryStartSaga(
    Bytes capabilityID_, Bytes digest_,
    String issuer_, UserID userID_,
    uint64_t userVersion_, int64_t created_,
    int64_t expires_, String actor_,
    uint64_t version_, State::T oldState_,
    int64_t oldUpdated_, IdemRequest request_) :
  capabilityID{ZuMv(capabilityID_)},
  digest{ZuMv(digest_)},
  issuer{ZuMv(issuer_)},
  userID{ZuMv(userID_)},
  userVersion{ZuMv(userVersion_)},
  created{ZuMv(created_)},
  expires{ZuMv(expires_)},
  actor{ZuMv(actor_)},
  version{ZuMv(version_)},
  oldState{ZuMv(oldState_)},
  oldUpdated{ZuMv(oldUpdated_)},
  request{ZuMv(request_)} { }

RecoveryStartSaga::RecoveryStartSaga(RecoveryStartArgs args) :
  RecoveryStartSaga{
    ZuMv(args.capabilityID), ZuMv(args.digest), ZuMv(args.issuer),
    ZuMv(args.userID), ZuMv(args.userVersion), ZuMv(args.created),
    ZuMv(args.expires), ZuMv(args.actor), ZuMv(args.version),
    ZuMv(args.oldState), ZuMv(args.oldUpdated), ZuMv(args.request)} { }

RecoveryStartSaga::~RecoveryStartSaga() = default;

SagaRef recoveryStart(ZuBSpan data) {
  return RecoveryStartSaga::load(data);
}

Zdb_::SagaDef recoveryStartDef() {
  return RecoveryStartSaga::def();
}

SagaRef recoveryStart(RecoveryStartArgs args) {
  return new RecoveryStartSaga{ZuMv(args)};
}

} // namespace Zum

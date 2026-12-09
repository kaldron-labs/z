//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_recovery_enroll.hh"

namespace Zum {

ZfStruct(, (RecoveryEnrollSaga, FB),
  (ceremonyID,		(Ctor<0>),	Bytes),
  (issuer,		(Ctor<1>),	String),
  (actor,		(Ctor<2>),	String),
  (userID,		(Ctor<3>),	UInt64),
  (userVersion,		(Ctor<4>),	UInt64),
  (oldHandle,		(Ctor<5>),	Bytes),
  (newHandle,		(Ctor<6>),	Bytes),
  (credentialID,	(Ctor<7>),	Bytes),
  (publicKey,		(Ctor<8>),	Bytes),
  (signCount,		(Ctor<9>),	UInt32),
  (created,		(Ctor<10>),	Int64),
  (backupEligible,	(Ctor<11>),	Bool),
  (backedUp,		(Ctor<12>),	Bool),
  (label,		(Ctor<13>),	String),
  (beforeGrant,		(Ctor<14>),	UDT),
  (beforeUser,		(Ctor<15>),	UDT));

RecoveryEnrollSaga::RecoveryEnrollSaga(
    Bytes ceremonyID_, String issuer_,
    String actor_, UserID userID_,
    uint64_t userVersion_, Bytes oldHandle_,
    Bytes newHandle_, Bytes credentialID_,
    Bytes publicKey_, uint32_t signCount_,
    int64_t created_, bool backupEligible_,
    bool backedUp_, String label_,
    Grant beforeGrant_, User beforeUser_) :
  ceremonyID{ZuMv(ceremonyID_)},
  issuer{ZuMv(issuer_)},
  actor{ZuMv(actor_)},
  userID{ZuMv(userID_)},
  userVersion{ZuMv(userVersion_)},
  oldHandle{ZuMv(oldHandle_)},
  newHandle{ZuMv(newHandle_)},
  credentialID{ZuMv(credentialID_)},
  publicKey{ZuMv(publicKey_)},
  signCount{ZuMv(signCount_)},
  created{ZuMv(created_)},
  backupEligible{ZuMv(backupEligible_)},
  backedUp{ZuMv(backedUp_)},
  label{ZuMv(label_)},
  beforeGrant{ZuMv(beforeGrant_)},
  beforeUser{ZuMv(beforeUser_)} { }

RecoveryEnrollSaga::RecoveryEnrollSaga(RecoveryEnrollArgs args) :
  RecoveryEnrollSaga{
    ZuMv(args.ceremonyID), ZuMv(args.issuer), ZuMv(args.actor),
    ZuMv(args.userID), ZuMv(args.userVersion), ZuMv(args.oldHandle),
    ZuMv(args.newHandle), ZuMv(args.credentialID), ZuMv(args.publicKey),
    ZuMv(args.signCount), ZuMv(args.created), ZuMv(args.backupEligible),
    ZuMv(args.backedUp), ZuMv(args.label), ZuMv(args.beforeGrant),
    ZuMv(args.beforeUser)} { }

RecoveryEnrollSaga::~RecoveryEnrollSaga() = default;

SagaRef recoveryEnroll(ZuBSpan data) {
  return RecoveryEnrollSaga::load(data);
}

Zdb_::SagaDef recoveryEnrollDef() {
  return RecoveryEnrollSaga::def();
}

SagaRef recoveryEnroll(RecoveryEnrollArgs args) {
  return new RecoveryEnrollSaga{ZuMv(args)};
}

} // namespace Zum

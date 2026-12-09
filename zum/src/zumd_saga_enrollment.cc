//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_enrollment.hh"

namespace Zum {

ZfStruct(, (EnrollmentSaga, FB),
  (ceremonyID,		(Ctor<0>),			Bytes),
  (userID,		(Ctor<1>),			UInt64),
  (name,		(Ctor<2>),			String),
  (handle,		(Ctor<3>),			Bytes),
  (credentialID,	(Ctor<4>),			Bytes),
  (publicKey,		(Ctor<5>),			Bytes),
  (signCount,		(Ctor<6>),			UInt32),
  (created,		(Ctor<7>),			Int64),
  (backupEligible,	(Ctor<8>),			Bool),
  (backedUp,		(Ctor<9>),			Bool),
  (label,		(Ctor<10>),			String),
  (precreated,		(Ctor<11>, Deflt<false>),	Bool),
  (beforeGrant,		(Ctor<12>),			UDT),
  (beforeUser,		(Ctor<13>),			UDT));

EnrollmentSaga::EnrollmentSaga(
    Bytes ceremonyID_, UserID userID_,
    String name_, Bytes handle_,
    Bytes credentialID_, Bytes publicKey_,
    uint32_t signCount_, int64_t created_,
    bool backupEligible_, bool backedUp_,
    String label_, bool precreated_,
    Grant beforeGrant_, User beforeUser_) :
  ceremonyID{ZuMv(ceremonyID_)},
  userID{ZuMv(userID_)},
  name{ZuMv(name_)},
  handle{ZuMv(handle_)},
  credentialID{ZuMv(credentialID_)},
  publicKey{ZuMv(publicKey_)},
  signCount{ZuMv(signCount_)},
  created{ZuMv(created_)},
  backupEligible{ZuMv(backupEligible_)},
  backedUp{ZuMv(backedUp_)},
  label{ZuMv(label_)},
  precreated{ZuMv(precreated_)},
  beforeGrant{ZuMv(beforeGrant_)},
  beforeUser{ZuMv(beforeUser_)} { }

EnrollmentSaga::EnrollmentSaga(EnrollmentArgs args) :
  EnrollmentSaga{
    ZuMv(args.ceremonyID), ZuMv(args.userID), ZuMv(args.name),
    ZuMv(args.handle), ZuMv(args.credentialID), ZuMv(args.publicKey),
    ZuMv(args.signCount), ZuMv(args.created), ZuMv(args.backupEligible),
    ZuMv(args.backedUp), ZuMv(args.label), ZuMv(args.precreated),
    ZuMv(args.beforeGrant), ZuMv(args.beforeUser)} { }

EnrollmentSaga::~EnrollmentSaga() = default;

SagaRef enrollment(ZuBSpan data) {
  return EnrollmentSaga::load(data);
}

Zdb_::SagaDef enrollmentDef() {
  return EnrollmentSaga::def();
}

SagaRef enrollment(EnrollmentArgs args) {
  return new EnrollmentSaga{ZuMv(args)};
}

} // namespace Zum

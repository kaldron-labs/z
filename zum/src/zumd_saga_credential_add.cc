//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_credential_add.hh"

namespace Zum {

ZfStruct(, (CredentialAddSaga, FB),
  (ceremonyID,		(Ctor<0>),		Bytes),
  (issuer,		(Ctor<1>),		String),
  (userID,		(Ctor<2>),		UInt64),
  (userHandle,		(Ctor<3>),		Bytes),
  (credentialID,	(Ctor<4>),		Bytes),
  (publicKey,		(Ctor<5>),		Bytes),
  (signCount,		(Ctor<6>),		UInt32),
  (created,		(Ctor<7>),		Int64),
  (backupEligible,	(Ctor<8>),		Bool),
  (backedUp,		(Ctor<9>),		Bool),
  (label,		(Ctor<10>),		String),
  (userVersion,		(Ctor<11>, Deflt<1>),	UInt64),
  (beforeGrant,		(Ctor<12>),		UDT));

CredentialAddSaga::CredentialAddSaga(
    Bytes ceremonyID_, String issuer_,
    UserID userID_, Bytes userHandle_,
    Bytes credentialID_, Bytes publicKey_,
    uint32_t signCount_, int64_t created_,
    bool backupEligible_, bool backedUp_,
    String label_, uint64_t userVersion_,
    Grant beforeGrant_) :
  ceremonyID{ZuMv(ceremonyID_)},
  issuer{ZuMv(issuer_)},
  userID{ZuMv(userID_)},
  userHandle{ZuMv(userHandle_)},
  credentialID{ZuMv(credentialID_)},
  publicKey{ZuMv(publicKey_)},
  signCount{ZuMv(signCount_)},
  created{ZuMv(created_)},
  backupEligible{ZuMv(backupEligible_)},
  backedUp{ZuMv(backedUp_)},
  label{ZuMv(label_)},
  userVersion{ZuMv(userVersion_)},
  beforeGrant{ZuMv(beforeGrant_)} { }

CredentialAddSaga::CredentialAddSaga(CredentialAddArgs args) :
  CredentialAddSaga{
    ZuMv(args.ceremonyID), ZuMv(args.issuer), ZuMv(args.userID),
    ZuMv(args.userHandle), ZuMv(args.credentialID), ZuMv(args.publicKey),
    ZuMv(args.signCount), ZuMv(args.created), ZuMv(args.backupEligible),
    ZuMv(args.backedUp), ZuMv(args.label), ZuMv(args.userVersion),
    ZuMv(args.beforeGrant)} { }

CredentialAddSaga::~CredentialAddSaga() = default;

SagaRef credentialAdd(ZuBSpan data) {
  return CredentialAddSaga::load(data);
}

Zdb_::SagaDef credentialAddDef() {
  return CredentialAddSaga::def();
}

SagaRef credentialAdd(CredentialAddArgs args) {
  return new CredentialAddSaga{ZuMv(args)};
}

} // namespace Zum

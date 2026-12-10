//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_code_family.hh"

namespace Zum {

ZfStruct(, (CodeFamilySaga, FB),
  (codeID,		(Ctor<0>),				Bytes),
  (codeDigest,		(Ctor<1>),				Bytes),
  (familyID,		(Ctor<2>),				Bytes),
  (issuer,		(Ctor<3>),				String),
  (appID,		(Ctor<4>),				UInt64),
  (userID,		(Ctor<5>),				UInt64),
  (clientID,		(Ctor<6>),				String),
  (credentialID,	(Ctor<7>),				Bytes),
  (audience,		(Ctor<8>),				String),
  (requestedRoleIDs,	(Ctor<9>),				UInt64Vec),
  (roleIDs,		(Ctor<10>),				UInt64Vec),
  (actions,		(Ctor<11>),				UDT),
  (digest,		(Ctor<12>),				Bytes),
  (authVersion,		(Ctor<13>),				UInt64),
  (userVersion,		(Ctor<14>, Deflt<1>),			UInt64),
  (authTime,		(Ctor<15>),				Int64),
  (created,		(Ctor<16>),				Int64),
  (expires,		(Ctor<17>),				Int64),
  (scope,		(Ctor<18>),				String),
  (nonce,		(Ctor<19>),				String),
  (authorityProviderID,	(Ctor<20>),				UInt64),
  (policyVersion,	(Ctor<21>),				UInt64),
  (evidenceVersion,	(Ctor<22>),				UInt64),
  (authoritySource,	(Ctor<23>, Enum<UserSource::Map>),	Int8),
  (beforeGrant,		(Ctor<24>),				UDT),
  (clientVersion,	(Ctor<25>),				UInt64),
  (assignmentVersion,	(Ctor<26>),				UInt64));

CodeFamilySaga::CodeFamilySaga(
    Bytes codeID_, Bytes codeDigest_,
    Bytes familyID_, String issuer_,
    AppID appID_, UserID userID_,
    String clientID_, Bytes credentialID_,
    String audience_, IDVec requestedRoleIDs_,
    IDVec roleIDs_, ActionBitmap actions_,
    Bytes digest_, uint64_t authVersion_,
    uint64_t userVersion_, int64_t authTime_,
    int64_t created_, int64_t expires_,
    String scope_, String nonce_,
    ProviderID authorityProviderID_, uint64_t policyVersion_,
    uint64_t evidenceVersion_, UserSource::T authoritySource_,
    Grant beforeGrant_, uint64_t clientVersion_,
    uint64_t assignmentVersion_) :
  codeID{ZuMv(codeID_)},
  codeDigest{ZuMv(codeDigest_)},
  familyID{ZuMv(familyID_)},
  issuer{ZuMv(issuer_)},
  appID{ZuMv(appID_)},
  userID{ZuMv(userID_)},
  clientID{ZuMv(clientID_)},
  credentialID{ZuMv(credentialID_)},
  audience{ZuMv(audience_)},
  requestedRoleIDs{ZuMv(requestedRoleIDs_)},
  roleIDs{ZuMv(roleIDs_)},
  actions{ZuMv(actions_)},
  digest{ZuMv(digest_)},
  authVersion{ZuMv(authVersion_)},
  userVersion{ZuMv(userVersion_)},
  authTime{ZuMv(authTime_)},
  created{ZuMv(created_)},
  expires{ZuMv(expires_)},
  scope{ZuMv(scope_)},
  nonce{ZuMv(nonce_)},
  authorityProviderID{ZuMv(authorityProviderID_)},
  policyVersion{ZuMv(policyVersion_)},
  evidenceVersion{ZuMv(evidenceVersion_)},
  authoritySource{ZuMv(authoritySource_)},
  beforeGrant{ZuMv(beforeGrant_)},
  clientVersion{ZuMv(clientVersion_)},
  assignmentVersion{ZuMv(assignmentVersion_)} { }

CodeFamilySaga::CodeFamilySaga(CodeFamilyArgs args) :
  CodeFamilySaga{
    ZuMv(args.codeID), ZuMv(args.codeDigest), ZuMv(args.familyID),
    ZuMv(args.issuer), ZuMv(args.appID), ZuMv(args.userID),
    ZuMv(args.clientID), ZuMv(args.credentialID), ZuMv(args.audience),
    ZuMv(args.requestedRoleIDs), ZuMv(args.roleIDs), ZuMv(args.actions),
    ZuMv(args.digest), ZuMv(args.authVersion), ZuMv(args.userVersion),
    ZuMv(args.authTime), ZuMv(args.created), ZuMv(args.expires),
    ZuMv(args.scope), ZuMv(args.nonce), ZuMv(args.authorityProviderID),
    ZuMv(args.policyVersion), ZuMv(args.evidenceVersion), ZuMv(args.authoritySource),
    ZuMv(args.beforeGrant), ZuMv(args.clientVersion), ZuMv(args.assignmentVersion)} { }

CodeFamilySaga::~CodeFamilySaga() = default;

SagaRef codeFamily(ZuBSpan data) {
  return CodeFamilySaga::load(data);
}

Zdb_::SagaDef codeFamilyDef() {
  return CodeFamilySaga::def();
}

SagaRef codeFamily(CodeFamilyArgs args) {
  return new CodeFamilySaga{ZuMv(args)};
}

} // namespace Zum

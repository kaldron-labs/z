//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_code_family_HH
#define zumd_code_family_HH

#include <zof/zumd_saga_code_family.hh>

namespace Zum {

struct CodeFamilySaga : public ZmHeap<CodeFamilySaga>,
    public ZdbSaga<CodeFamilySaga, DB> {
friend inline ZuStringT<"Zum.CodeFamilySaga"> ZmHeapID(CodeFamilySaga *);
friend Zfb::AsTable<"Zum.fbs.CodeFamily"> ZfbFmt(CodeFamilySaga *);

  using Base = ZdbSaga<CodeFamilySaga, DB>;
  using Base::db;
  using Base::id;
  using Base::iteration;
  using Base::skip;
  using Base::insert;
  using Base::update;
  using Base::findUpd;
  using Base::findDel;
  using Base::result_;
  using Base::shard;
  using Type = ZuStringT<"codeFamily.v6">;
  static const ZdbSagaPhase	phases[];

  Bytes		codeID;
  Bytes		codeDigest;
  Bytes		familyID;
  String	issuer;
  AppID		appID = 0;
  UserID	userID = 0;
  String	clientID;
  Bytes		credentialID;
  String	audience;
  IDVec		requestedRoleIDs;
  IDVec		roleIDs;
  ActionBitmap	actions;
  Bytes		digest;
  uint64_t	authVersion = 0;
  uint64_t	userVersion = 1;
  int64_t	authTime = 0;
  int64_t	created = 0;
  int64_t	expires = 0;
  String	scope;
  String	nonce;
  ProviderID	authorityProviderID = 0;
  uint64_t	policyVersion = 0;
  uint64_t	evidenceVersion = 0;
  UserSource::T	authoritySource = UserSource::Local;

  Grant		beforeGrant;
  uint64_t	clientVersion = 0;
  uint64_t	assignmentVersion = 0;
  template <bool Fwd> void updateGrant(CompleteFn complete);
  template <bool Fwd> void insertRefresh(CompleteFn complete);
  template <bool Fwd> void updateRefresh(CompleteFn complete);
  template <bool Fwd> void releaseRefresh(CompleteFn complete);
  void finish(CompleteFn complete);

  CodeFamilySaga() = default;
  CodeFamilySaga(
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
      uint64_t assignmentVersion_);
  CodeFamilySaga(CodeFamilyArgs args);
  static const Zdb_::SagaDef &def();
  ~CodeFamilySaga() override;
};

} // namespace Zum

#endif /* zumd_code_family_HH */

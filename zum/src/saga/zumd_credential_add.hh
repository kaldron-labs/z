//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_credential_add_HH
#define zumd_credential_add_HH

#include <zof/zumd_saga_credential_add.hh>

namespace Zum {

struct CredentialAddSaga : public ZmHeap<CredentialAddSaga>,
    public ZdbSaga<CredentialAddSaga, DB> {
friend inline ZuStringT<"Zum.CredentialAddSaga"> ZmHeapID(CredentialAddSaga *);
friend Zfb::AsTable<"Zum.fbs.CredentialAdd"> ZfbFmt(CredentialAddSaga *);

  using Base = ZdbSaga<CredentialAddSaga, DB>;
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
  using Type = ZuStringT<"credentialAdd.v2">;
  static const ZdbSagaPhase	phases[];

  Bytes		ceremonyID;
  String	issuer;
  UserID	userID = 0;
  Bytes		userHandle;
  Bytes		credentialID;
  Bytes		publicKey;
  uint32_t	signCount = 0;
  int64_t	created = 0;
  bool		backupEligible = false;
  bool		backedUp = false;
  String	label;
  uint64_t	userVersion = 1;
  Grant		beforeGrant;
  template <bool Fwd>
  void consume(CompleteFn complete);
  template <bool Fwd> void updateGrant(CompleteFn complete);
  template <bool Fwd> void insertCred(CompleteFn complete);
  template <bool Fwd> void updateCred(CompleteFn complete);
  template <bool Fwd> void releaseCred(CompleteFn complete);
  void finish(CompleteFn complete);

  CredentialAddSaga() = default;
  CredentialAddSaga(
      Bytes ceremonyID_, String issuer_,
      UserID userID_, Bytes userHandle_,
      Bytes credentialID_, Bytes publicKey_,
      uint32_t signCount_, int64_t created_,
      bool backupEligible_, bool backedUp_,
      String label_, uint64_t userVersion_,
      Grant beforeGrant_);
  CredentialAddSaga(CredentialAddArgs args);
  static const Zdb_::SagaDef &def();
  ~CredentialAddSaga() override;
};

} // namespace Zum

#endif /* zumd_credential_add_HH */

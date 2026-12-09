//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_recovery_enroll_HH
#define zumd_recovery_enroll_HH

#include <zof/zumd_saga_recovery_enroll.hh>

namespace Zum {

struct RecoveryEnrollSaga : public ZmHeap<RecoveryEnrollSaga>,
    public ZdbSaga<RecoveryEnrollSaga, DB> {
friend inline ZuStringT<"Zum.RecoveryEnrollSaga"> ZmHeapID(RecoveryEnrollSaga *);
friend Zfb::AsTable<"Zum.fbs.RecoveryEnroll"> ZfbFmt(RecoveryEnrollSaga *);

  using Base = ZdbSaga<RecoveryEnrollSaga, DB>;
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
  using Type = ZuStringT<"recoveryEnroll.v2">;
  static const ZdbSagaPhase	phases[];

  Bytes		ceremonyID;
  String	issuer;
  String	actor;
  UserID	userID = 0;
  uint64_t	userVersion = 0;
  Bytes		oldHandle;
  Bytes		newHandle;
  Bytes		credentialID;
  Bytes		publicKey;
  uint32_t	signCount = 0;
  int64_t	created = 0;
  bool		backupEligible = false;
  bool		backedUp = false;
  String	label;
  Grant		beforeGrant;
  User		beforeUser;
  template <bool Fwd>
  void consume(CompleteFn complete);
  template <bool Fwd> void updateGrant(CompleteFn complete);
  template <bool Fwd> void insertCred(CompleteFn complete);
  template <bool Fwd> void updateCred(CompleteFn complete);
  template <bool Fwd> void updateUser(CompleteFn complete);
  template <bool Fwd> void releaseCred(CompleteFn complete);
  template <bool Fwd> void releaseUser(CompleteFn complete);
  void finish(CompleteFn complete);

  RecoveryEnrollSaga() = default;
  RecoveryEnrollSaga(
      Bytes ceremonyID_, String issuer_,
      String actor_, UserID userID_,
      uint64_t userVersion_, Bytes oldHandle_,
      Bytes newHandle_, Bytes credentialID_,
      Bytes publicKey_, uint32_t signCount_,
      int64_t created_, bool backupEligible_,
      bool backedUp_, String label_,
      Grant beforeGrant_, User beforeUser_);
  RecoveryEnrollSaga(RecoveryEnrollArgs args);
  static const Zdb_::SagaDef &def();
  ~RecoveryEnrollSaga() override;
};

} // namespace Zum

#endif /* zumd_recovery_enroll_HH */

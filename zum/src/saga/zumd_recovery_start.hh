//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_recovery_start_HH
#define zumd_recovery_start_HH

#include <zof/zumd_saga_recovery_start.hh>

namespace Zum {

struct RecoveryStartSaga : public ZmHeap<RecoveryStartSaga>,
    public ZdbSaga<RecoveryStartSaga, DB> {
friend inline ZuStringT<"Zum.RecoveryStartSaga"> ZmHeapID(RecoveryStartSaga *);
friend Zfb::AsTable<"Zum.fbs.RecoveryStart"> ZfbFmt(RecoveryStartSaga *);

  using Base = ZdbSaga<RecoveryStartSaga, DB>;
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
  using Type = ZuStringT<"recoveryStart.v3">;
  static const ZdbSagaPhase	phases[];

  Bytes		capabilityID;
  Bytes		digest;
  String	issuer;
  UserID	userID = 0;
  uint64_t	userVersion = 0;
  int64_t	created = 0;
  int64_t	expires = 0;
  String	actor;
  uint64_t	version = 0;
  State::T	oldState = State::Active;
  int64_t	oldUpdated = 0;
  IdemRequest	request;
  void validate(Zdb_::SagaCompleteFn);
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void updateUser(CompleteFn complete);
  template <bool Fwd> void insertGrant(CompleteFn complete);
  template <bool Fwd> void releaseUser(CompleteFn complete);
  template <bool Fwd> void updateGrant(CompleteFn complete);
  void finish(CompleteFn complete);

  RecoveryStartSaga() = default;
  RecoveryStartSaga(
      Bytes capabilityID_, Bytes digest_,
      String issuer_, UserID userID_,
      uint64_t userVersion_, int64_t created_,
      int64_t expires_, String actor_,
      uint64_t version_, State::T oldState_,
      int64_t oldUpdated_, IdemRequest request_);
  RecoveryStartSaga(RecoveryStartArgs args);
  static const Zdb_::SagaDef &def();
  ~RecoveryStartSaga() override;
};

} // namespace Zum

#endif /* zumd_recovery_start_HH */

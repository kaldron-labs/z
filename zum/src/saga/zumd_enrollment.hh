//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_enrollment_HH
#define zumd_enrollment_HH

#include <zof/zumd_saga_enrollment.hh>

namespace Zum {

struct EnrollmentSaga : public ZmHeap<EnrollmentSaga>,
    public ZdbSaga<EnrollmentSaga, DB> {
friend inline ZuStringT<"Zum.EnrollmentSaga"> ZmHeapID(EnrollmentSaga *);
friend Zfb::AsTable<"Zum.fbs.Enrollment"> ZfbFmt(EnrollmentSaga *);

  using Base = ZdbSaga<EnrollmentSaga, DB>;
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
  using Type = ZuStringT<"enrollment.v2">;
  static const ZdbSagaPhase	phases[];

  Bytes		ceremonyID;
  UserID	userID = 0;
  String	name;
  Bytes		handle;
  Bytes		credentialID;
  Bytes		publicKey;
  uint32_t	signCount = 0;
  int64_t	created = 0;
  bool		backupEligible = false;
  bool		backedUp = false;
  String	label;
  bool		precreated = false;
  Grant		beforeGrant;
  User		beforeUser;
  template <bool Fwd> void updateGrant(CompleteFn complete);
  template <bool Fwd> void updateUser(CompleteFn complete);
  template <bool Fwd> void insertUser(CompleteFn complete);
  template <bool Fwd> void insertCred(CompleteFn complete);
  template <bool Fwd> void updateCred(CompleteFn complete);
  template <bool Fwd> void releaseUser(CompleteFn complete);
  template <bool Fwd> void releaseCred(CompleteFn complete);
  template <bool Fwd> void publishUser(CompleteFn complete);
  void finish(CompleteFn complete);

  EnrollmentSaga() = default;
  EnrollmentSaga(
      Bytes ceremonyID_, UserID userID_,
      String name_, Bytes handle_,
      Bytes credentialID_, Bytes publicKey_,
      uint32_t signCount_, int64_t created_,
      bool backupEligible_, bool backedUp_,
      String label_, bool precreated_,
      Grant beforeGrant_, User beforeUser_);
  EnrollmentSaga(EnrollmentArgs args);
  static const Zdb_::SagaDef &def();
  ~EnrollmentSaga() override;
};

} // namespace Zum

#endif /* zumd_enrollment_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_app_enrollment_HH
#define zumd_app_enrollment_HH

#include <zof/zumd_saga_app_enrollment.hh>

namespace Zum {

struct AppEnrollmentSaga : public ZmHeap<AppEnrollmentSaga>,
    public ZdbSaga<AppEnrollmentSaga, DB> {
friend inline ZuStringT<"Zum.AppEnrollmentSaga"> ZmHeapID(AppEnrollmentSaga *);
friend Zfb::AsTable<"Zum.fbs.AppEnrollment"> ZfbFmt(AppEnrollmentSaga *);

  using Base = ZdbSaga<AppEnrollmentSaga, DB>;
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
  using Type = ZuStringT<"appEnrollment.v6">;
  static const ZdbSagaPhase	phases[];

  AppID		appID = 0;
  String	appName;
  String	appLabel;
  String	audience;
  SignKey	signKey;
  String	clientID;
  Bytes		secretDigest;
  int64_t	created = 0;
  ActionID	catalogPublishOp = 0;
  ActionID	operationQueryOp = 0;
  IdemRequest	request;
  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void insertApp(CompleteFn complete);
  template <bool Fwd> void insertSignKey(CompleteFn complete);
  template <bool Fwd> void insertClient(CompleteFn complete);
  template <bool Fwd> void insertAdminAccess(CompleteFn complete);
  template <bool Fwd> void insertAuthPolicy(CompleteFn complete);
  template <bool Fwd> void releaseSignKey(CompleteFn complete);
  template <bool Fwd> void releaseClient(CompleteFn complete);
  template <bool Fwd> void releaseAdminAccess(CompleteFn complete);
  template <bool Fwd> void releaseAuthPolicy(CompleteFn complete);


  template <bool Fwd> void updateApp(CompleteFn complete);
  void finish(CompleteFn complete);

  AppEnrollmentSaga() = default;
  AppEnrollmentSaga(AppID appID_, String appName_, String appLabel_,
      String audience_, SignKey signKey_, String clientID_, Bytes secretDigest_,
      int64_t created_, ActionID catalogPublishOp_, ActionID operationQueryOp_,
      IdemRequest request_);
  AppEnrollmentSaga(AppEnrollmentArgs args);
  static const Zdb_::SagaDef &def();
  ~AppEnrollmentSaga() override;
};

} // namespace Zum

#endif /* zumd_app_enrollment_HH */

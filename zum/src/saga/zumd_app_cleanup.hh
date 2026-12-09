//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_app_cleanup_HH
#define zumd_app_cleanup_HH

#include <zof/zumd_saga_app_cleanup.hh>

namespace Zum {

struct AppCleanupSaga : public ZmHeap<AppCleanupSaga>,
    public ZdbSaga<AppCleanupSaga, DB> {
friend inline ZuStringT<"Zum.AppCleanupSaga"> ZmHeapID(AppCleanupSaga *);
friend Zfb::AsTable<"Zum.fbs.AppCleanup"> ZfbFmt(AppCleanupSaga *);

  using Base = ZdbSaga<AppCleanupSaga, DB>;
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
  using Type = ZuStringT<"appCleanup.v2">;
  static const ZdbSagaPhase	phases[];

  AppID			appID = 0;
  EvidenceDeleteVec	evidence;
  ConsentDeleteVec	consents;
  int64_t		updated = 0;
  unsigned		error = 0;
  template <bool Fwd> void deleteEvidence(CompleteFn complete);
  template <bool Fwd> void deleteConsent(CompleteFn complete);
  void finish(CompleteFn complete);

  AppCleanupSaga() = default;
  AppCleanupSaga(AppID appID_, EvidenceDeleteVec evidence_,
      ConsentDeleteVec consents_, int64_t updated_);
  AppCleanupSaga(AppCleanupArgs args);
  static const Zdb_::SagaDef &def();
  ~AppCleanupSaga() override;
};

} // namespace Zum

#endif /* zumd_app_cleanup_HH */

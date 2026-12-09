//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_grant_cleanup_HH
#define zumd_grant_cleanup_HH

#include <zof/zumd_saga_grant_cleanup.hh>

namespace Zum {

struct GrantCleanupSaga : public ZmHeap<GrantCleanupSaga>,
    public ZdbSaga<GrantCleanupSaga, DB> {
friend inline ZuStringT<"Zum.GrantCleanupSaga"> ZmHeapID(GrantCleanupSaga *);
friend Zfb::AsTable<"Zum.fbs.GrantCleanup"> ZfbFmt(GrantCleanupSaga *);

  using Base = ZdbSaga<GrantCleanupSaga, DB>;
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
  using Type = ZuStringT<"grantCleanup.v3">;
  static const ZdbSagaPhase	phases[];

  GrantDeleteVec	grants;
  int64_t		updated = 0;
  IdemRequest		request;
  unsigned		error = 0;
  ZmRef<RevokeResult>	result;
  void setError(unsigned value) {
    error = value;
    if (result) result->error = value;
  }

  template <bool Fwd> void openRequest(CompleteFn complete);
  template <bool Fwd> void deleteGrant(CompleteFn complete);
  void finish(CompleteFn complete);

  GrantCleanupSaga() = default;
  GrantCleanupSaga(GrantDeleteVec grants_, int64_t updated_,
      IdemRequest request_, ZmRef<RevokeResult> result_ = {});
  GrantCleanupSaga(GrantCleanupArgs args);
  static const Zdb_::SagaDef &def();
  ~GrantCleanupSaga() override;
};

} // namespace Zum

#endif /* zumd_grant_cleanup_HH */

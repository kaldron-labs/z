//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_refresh_cleanup_HH
#define zumd_refresh_cleanup_HH

#include <zof/zumd_saga_refresh_cleanup.hh>

namespace Zum {

struct RefreshCleanupSaga : public ZmHeap<RefreshCleanupSaga>,
    public ZdbSaga<RefreshCleanupSaga, DB> {
friend inline ZuStringT<"Zum.RefreshCleanupSaga"> ZmHeapID(RefreshCleanupSaga *);
friend Zfb::AsTable<"Zum.fbs.RefreshCleanup"> ZfbFmt(RefreshCleanupSaga *);

  using Base = ZdbSaga<RefreshCleanupSaga, DB>;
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
  using Type = ZuStringT<"refreshCleanup.v2">;
  static const ZdbSagaPhase	phases[];

  RefreshDeleteVec	refreshes;
  int64_t		updated = 0;
  unsigned		error = 0;
  template <bool Fwd> void deleteRefresh(CompleteFn complete);
  void finish(CompleteFn complete);

  RefreshCleanupSaga() = default;
  RefreshCleanupSaga(RefreshDeleteVec refreshes_, int64_t updated_);
  RefreshCleanupSaga(RefreshCleanupArgs args);
  static const Zdb_::SagaDef &def();
  ~RefreshCleanupSaga() override;
};

} // namespace Zum

#endif /* zumd_refresh_cleanup_HH */

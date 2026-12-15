//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_refresh_cleanup.hh"

namespace Zum {

ZfStruct(, (RefreshCleanupSaga, FB),
  (refreshes,	(Ctor<0>),	UDTVec),
  (updated,	(Ctor<1>),	Int64));

RefreshCleanupSaga::RefreshCleanupSaga(RefreshDeleteVec refreshes_, int64_t updated_) :
  refreshes{ZuMv(refreshes_)}, updated{updated_} { }

RefreshCleanupSaga::RefreshCleanupSaga(RefreshCleanupArgs args) :
  RefreshCleanupSaga{ZuMv(args.refreshes), args.updated} { }

RefreshCleanupSaga::~RefreshCleanupSaga() = default;

SagaRef refreshCleanup(ZuBSpan data) {
  return RefreshCleanupSaga::load(data);
}

Zdb_::SagaDef refreshCleanupDef() {
  return RefreshCleanupSaga::def();
}

SagaRef refreshCleanup(RefreshCleanupArgs args) {
  return new RefreshCleanupSaga{ZuMv(args)};
}

} // namespace Zum

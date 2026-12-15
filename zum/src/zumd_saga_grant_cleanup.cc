//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_grant_cleanup.hh"

namespace Zum {

ZfStruct(, (GrantCleanupSaga, FB),
  (grants,	(Ctor<0>),	UDTVec),
  (updated,	(Ctor<1>),	Int64),
  (request,	(Ctor<2>),	UDT));

GrantCleanupSaga::GrantCleanupSaga(GrantDeleteVec grants_, int64_t updated_,
    IdemRequest request_, ZmRef<RevokeResult> result_) :
  grants{ZuMv(grants_)}, updated{updated_}, request{ZuMv(request_)},
  result{ZuMv(result_)} { }

GrantCleanupSaga::GrantCleanupSaga(GrantCleanupArgs args) :
  GrantCleanupSaga{ZuMv(args.grants), args.updated, ZuMv(args.request),
    ZuMv(args.result)} { }

GrantCleanupSaga::~GrantCleanupSaga() = default;

SagaRef grantCleanup(ZuBSpan data) {
  return GrantCleanupSaga::load(data);
}

Zdb_::SagaDef grantCleanupDef() {
  return GrantCleanupSaga::def();
}

SagaRef grantCleanup(GrantCleanupArgs args) {
  return new GrantCleanupSaga{ZuMv(args)};
}

} // namespace Zum

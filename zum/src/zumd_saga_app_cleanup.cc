//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_app_cleanup.hh"

namespace Zum {

ZfStruct(, (AppCleanupSaga, FB),
  (appID,	(Ctor<0>),	UInt64),
  (evidence,	(Ctor<1>),	UDTVec),
  (consents,	(Ctor<2>),	UDTVec),
  (updated,	(Ctor<3>),	Int64));

AppCleanupSaga::AppCleanupSaga(AppID appID_, EvidenceDeleteVec evidence_,
    ConsentDeleteVec consents_, int64_t updated_) :
  appID{appID_}, evidence{ZuMv(evidence_)},
  consents{ZuMv(consents_)}, updated{updated_} { }

AppCleanupSaga::AppCleanupSaga(AppCleanupArgs args) :
  AppCleanupSaga{args.appID, ZuMv(args.evidence),
    ZuMv(args.consents), args.updated} { }

AppCleanupSaga::~AppCleanupSaga() = default;

SagaRef appCleanup(ZuBSpan data) {
  return AppCleanupSaga::load(data);
}

Zdb_::SagaDef appCleanupDef() {
  return AppCleanupSaga::def();
}

SagaRef appCleanup(AppCleanupArgs args) {
  return new AppCleanupSaga{ZuMv(args)};
}

} // namespace Zum

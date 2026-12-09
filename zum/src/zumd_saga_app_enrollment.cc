//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_app_enrollment.hh"

namespace Zum {

ZfStruct(, (AppEnrollmentSaga, FB),
  (appID,		(Ctor<0>),	UInt64),
  (appName,		(Ctor<1>),	String),
  (appLabel,		(Ctor<2>),	String),
  (audience,		(Ctor<3>),	String),
  (signKey,		(Ctor<4>),	UDT),
  (clientID,		(Ctor<5>),	String),
  (secretDigest,	(Ctor<6>),	Bytes),
  (created,		(Ctor<7>),	Int64),
  (catalogPublishOp,	(Ctor<8>),	UInt32),
  (operationQueryOp,	(Ctor<9>),	UInt32),
  (request,		(Ctor<10>),	UDT));

AppEnrollmentSaga::AppEnrollmentSaga(AppID appID_, String appName_, String appLabel_,
    String audience_, SignKey signKey_, String clientID_, Bytes secretDigest_,
    int64_t created_, ActionID catalogPublishOp_, ActionID operationQueryOp_,
    IdemRequest request_) :
  appID{ZuMv(appID_)},
  appName{ZuMv(appName_)},
  appLabel{ZuMv(appLabel_)},
  audience{ZuMv(audience_)},
  signKey{ZuMv(signKey_)},
  clientID{ZuMv(clientID_)},
  secretDigest{ZuMv(secretDigest_)},
  created{ZuMv(created_)},
  catalogPublishOp{ZuMv(catalogPublishOp_)},
  operationQueryOp{ZuMv(operationQueryOp_)},
  request{ZuMv(request_)} { }

AppEnrollmentSaga::AppEnrollmentSaga(AppEnrollmentArgs args) :
  AppEnrollmentSaga{ZuMv(args.appID), ZuMv(args.appName),
    ZuMv(args.appLabel), ZuMv(args.audience), ZuMv(args.signKey),
    ZuMv(args.clientID), ZuMv(args.secretDigest), ZuMv(args.created),
    ZuMv(args.catalogPublishOp), ZuMv(args.operationQueryOp),
    ZuMv(args.request)} { }

AppEnrollmentSaga::~AppEnrollmentSaga() = default;

SagaRef appEnrollment(ZuBSpan data) {
  return AppEnrollmentSaga::load(data);
}

Zdb_::SagaDef appEnrollmentDef() {
  return AppEnrollmentSaga::def();
}

SagaRef appEnrollment(AppEnrollmentArgs args) {
  return new AppEnrollmentSaga{ZuMv(args)};
}

} // namespace Zum

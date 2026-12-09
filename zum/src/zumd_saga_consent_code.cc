//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_consent_code.hh"

namespace Zum {

ZfStruct(, (ConsentCodeSaga, FB),
  (beforeGrant,		(Ctor<0>),	UDT),
  (afterGrant,		(Ctor<1>),	UDT),
  (beforeConsent,	(Ctor<2>),	UDT),
  (roleIDs,		(Ctor<3>),	UInt64Vec),
  (now,			(Ctor<4>),	Int64));

ConsentCodeSaga::ConsentCodeSaga(Grant beforeGrant_, Grant afterGrant_,
    Consent beforeConsent_, IDVec roleIDs_, int64_t now_) :
  beforeGrant{ZuMv(beforeGrant_)}, afterGrant{ZuMv(afterGrant_)},
  beforeConsent{ZuMv(beforeConsent_)}, roleIDs{ZuMv(roleIDs_)}, now{now_} { }

ConsentCodeSaga::ConsentCodeSaga(ConsentCodeArgs args) :
  ConsentCodeSaga{ZuMv(args.beforeGrant), ZuMv(args.afterGrant),
    ZuMv(args.beforeConsent), ZuMv(args.roleIDs), args.now} { }

ConsentCodeSaga::~ConsentCodeSaga() = default;

SagaRef consentCode(ZuBSpan data) {
  return ConsentCodeSaga::load(data);
}

Zdb_::SagaDef consentCodeDef() {
  return ConsentCodeSaga::def();
}

SagaRef consentCode(ConsentCodeArgs args) {
  return new ConsentCodeSaga{ZuMv(args)};
}

} // namespace Zum

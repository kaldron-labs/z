//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_revoke.hh"

namespace Zum {

ZfStruct(, (RevokeSaga, FB),
  (sessions,	(Ctor<0>),	BytesVec),
  (consents,	(Ctor<1>),	BytesVec),
  (grants,	(Ctor<2>),	BytesVec),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

RevokeSaga::RevokeSaga(BytesVec sessions_, BytesVec consents_, BytesVec grants_,
    int64_t updated_, IdemRequest request_,
    ZmRef<RevokeResult> result_) :
  sessions(ZuMv(sessions_)), consents(ZuMv(consents_)),
  grants(ZuMv(grants_)), updated{updated_}, request{ZuMv(request_)},
  result{ZuMv(result_)} { }

RevokeSaga::RevokeSaga(RevokeArgs args) :
  RevokeSaga{ZuMv(args.sessions), ZuMv(args.consents),
    ZuMv(args.grants), args.updated, ZuMv(args.request),
    ZuMv(args.result)} { }

RevokeSaga::~RevokeSaga() = default;

SagaRef revoke(ZuBSpan data) {
  return RevokeSaga::load(data);
}

Zdb_::SagaDef revokeDef() {
  return RevokeSaga::def();
}

SagaRef revoke(RevokeArgs args) {
  return new RevokeSaga{ZuMv(args)};
}

} // namespace Zum

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_admin_access_put.hh"

namespace Zum {

ZfStruct(, (AdminAccessPutSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (ifMatch,	(Ctor<3>),	String),
  (ifNoneMatch,	(Ctor<4>),	String),
  (updated,	(Ctor<5>),	Int64),
  (request,	(Ctor<6>),	UDT));

AdminAccessPutSaga::AdminAccessPutSaga(
  App app_, AdminAccess before_, AdminAccess values_, String ifMatch_,
  String ifNoneMatch_, int64_t updated_, IdemRequest request_)
:
  app{ZuMv(app_)},
  before{ZuMv(before_)},
  values{ZuMv(values_)},
  ifMatch{ZuMv(ifMatch_)},
  ifNoneMatch{ZuMv(ifNoneMatch_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)} { }

AdminAccessPutSaga::AdminAccessPutSaga(AdminAccessPutArgs args) :
  AdminAccessPutSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), ZuMv(args.ifMatch),
    ZuMv(args.ifNoneMatch), ZuMv(args.updated), ZuMv(args.request)}
{
  response = ZuMv(args.result);
  if (response) response->item = result();
}

AdminAccessPutSaga::~AdminAccessPutSaga() = default;

SagaRef adminAccessPut(ZuBSpan data) {
  return AdminAccessPutSaga::load(data);
}

Zdb_::SagaDef adminAccessPutDef() {
  return AdminAccessPutSaga::def();
}

SagaRef adminAccessPut(AdminAccessPutArgs args) {
  return new AdminAccessPutSaga{ZuMv(args)};
}

} // namespace Zum

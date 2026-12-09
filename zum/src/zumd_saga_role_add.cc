//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_add.hh"

namespace Zum {

ZfStruct(ZumAPI, (RoleAddSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

RoleAddSaga::RoleAddSaga(App app_, Role before_, Role values_, int64_t updated_,
    IdemRequest request_, ResultRef response_) :
  app{ZuMv(app_)}, before{ZuMv(before_)}, values{ZuMv(values_)},
  updated{updated_}, request{ZuMv(request_)}, response{ZuMv(response_)} {
  if (response) response->item = result();
}

RoleAddSaga::RoleAddSaga(RoleAddArgs args) :
  RoleAddSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), args.updated,
    ZuMv(args.request), ZuMv(args.result)}
{ }

RoleAddSaga::~RoleAddSaga() = default;

SagaRef roleAdd(ZuBSpan data) {
  return RoleAddSaga::load(data);
}

Zdb_::SagaDef roleAddDef() {
  return RoleAddSaga::def();
}

SagaRef roleAdd(RoleAddArgs args) { return new RoleAddSaga{ZuMv(args)}; }

} // namespace Zum

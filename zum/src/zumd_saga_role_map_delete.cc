//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_map_delete.hh"

namespace Zum {

ZfStruct(ZumAPI, (RoleMapDeleteSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (ifMatch,	(Ctor<2>),	String),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

RoleMapDeleteSaga::RoleMapDeleteSaga(App app_, RoleMap before_, String ifMatch_,
    int64_t updated_, IdemRequest request_,
    ResultRef response_) :
  app{ZuMv(app_)}, before{ZuMv(before_)}, ifMatch{ZuMv(ifMatch_)},
  updated{updated_}, request{ZuMv(request_)}, response{ZuMv(response_)} { }

RoleMapDeleteSaga::RoleMapDeleteSaga(RoleMapDeleteArgs args) :
  RoleMapDeleteSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.ifMatch), args.updated,
    ZuMv(args.request), ZuMv(args.result)}
{ }

RoleMapDeleteSaga::~RoleMapDeleteSaga() = default;

SagaRef roleMapDelete(ZuBSpan data) {
  return RoleMapDeleteSaga::load(data);
}

Zdb_::SagaDef roleMapDeleteDef() {
  return RoleMapDeleteSaga::def();
}

SagaRef roleMapDelete(RoleMapDeleteArgs args) { return new RoleMapDeleteSaga{ZuMv(args)}; }

} // namespace Zum

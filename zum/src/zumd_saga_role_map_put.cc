//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_map_put.hh"

namespace Zum {

ZfStruct(ZumAPI, (RoleMapPutSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (roleID,	(Ctor<2>),	UInt64),
  (ifMatch,	(Ctor<3>),	String),
  (ifNoneMatch,	(Ctor<4>),	String),
  (updated,	(Ctor<5>),	Int64),
  (request,	(Ctor<6>),	UDT));

RoleMapPutSaga::RoleMapPutSaga(App app_, RoleMap before_, RoleID roleID_, String ifMatch_,
    String ifNoneMatch_, int64_t updated_, IdemRequest request_,
    ResultRef response_) :
  app{ZuMv(app_)}, before{ZuMv(before_)}, roleID{roleID_},
  ifMatch{ZuMv(ifMatch_)}, ifNoneMatch{ZuMv(ifNoneMatch_)},
  updated{updated_}, request{ZuMv(request_)}, response{ZuMv(response_)} {
  if (response) response->item = result();
}

RoleMapPutSaga::RoleMapPutSaga(RoleMapPutArgs args) :
  RoleMapPutSaga{
    ZuMv(args.app), ZuMv(args.before), args.roleID, ZuMv(args.ifMatch),
    ZuMv(args.ifNoneMatch), args.updated, ZuMv(args.request), ZuMv(args.result)}
{ }

RoleMapPutSaga::~RoleMapPutSaga() = default;

SagaRef roleMapPut(ZuBSpan data) {
  return RoleMapPutSaga::load(data);
}

Zdb_::SagaDef roleMapPutDef() {
  return RoleMapPutSaga::def();
}

SagaRef roleMapPut(RoleMapPutArgs args) { return new RoleMapPutSaga{ZuMv(args)}; }

} // namespace Zum

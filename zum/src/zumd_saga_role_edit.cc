//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_role_edit.hh"

namespace Zum {

ZfStruct(ZumAPI, (RoleEditSaga, FB),
  (app,		(Ctor<0>),			UDT),
  (before,	(Ctor<1>),			UDT),
  (actionIDs,	(Ctor<2>),			UInt32Vec),
  (ifMatch,	(Ctor<3>),			String),
  (updated,	(Ctor<4>),			Int64),
  (request,	(Ctor<5>),			UDT),
  (kind,	(Ctor<6>),			Int8),
  (label,	(Ctor<7>),			String),
  (state,	(Ctor<8>, Enum<State::Map>),	Int8));

RoleEditSaga::RoleEditSaga(App app_, Role before_, ActionIDVec actionIDs_,
    String ifMatch_, int64_t updated_, IdemRequest request_, int8_t kind_,
    String label_, State::T state_,
    ResultRef response_) :
  app{ZuMv(app_)}, before{ZuMv(before_)}, actionIDs{ZuMv(actionIDs_)},
  ifMatch{ZuMv(ifMatch_)}, updated{updated_}, request{ZuMv(request_)},
  kind{kind_}, label{ZuMv(label_)}, state{state_},
  response{ZuMv(response_)} { }

RoleEditSaga::RoleEditSaga(RoleEditArgs args) :
  RoleEditSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.actionIDs), ZuMv(args.ifMatch),
    args.updated, ZuMv(args.request), args.kind, ZuMv(args.label), args.state,
    ZuMv(args.result)}
{ }

RoleEditSaga::~RoleEditSaga() = default;

SagaRef roleEdit(ZuBSpan data) {
  return RoleEditSaga::load(data);
}

Zdb_::SagaDef roleEditDef() {
  return RoleEditSaga::def();
}

SagaRef roleEdit(RoleEditArgs args) { return new RoleEditSaga{ZuMv(args)}; }

} // namespace Zum

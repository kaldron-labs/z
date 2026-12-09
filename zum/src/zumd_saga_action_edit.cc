//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_action_edit.hh"

namespace Zum {

ZfStruct(ZumAPI, (ActionEditSaga, FB),
  (app,		(Ctor<0>),			UDT),
  (before,	(Ctor<1>),			UDT),
  (ifMatch,	(Ctor<2>),			String),
  (updated,	(Ctor<3>),			Int64),
  (request,	(Ctor<4>),			UDT),
  (state,	(Ctor<5>, Enum<State::Map>),	Int8));

ActionEditSaga::ActionEditSaga(App app_, Action before_, String ifMatch_, int64_t updated_,
    IdemRequest request_, State::T state_,
    ResultRef response_) :
  app{ZuMv(app_)}, before{ZuMv(before_)}, ifMatch{ZuMv(ifMatch_)},
  updated{updated_}, request{ZuMv(request_)}, state{state_},
  response{ZuMv(response_)} { }

ActionEditSaga::ActionEditSaga(ActionEditArgs args) :
  ActionEditSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.ifMatch), args.updated,
    ZuMv(args.request), args.state, ZuMv(args.result)}
{ }

ActionEditSaga::~ActionEditSaga() = default;

SagaRef actionEdit(ZuBSpan data) {
  return ActionEditSaga::load(data);
}

Zdb_::SagaDef actionEditDef() {
  return ActionEditSaga::def();
}

SagaRef actionEdit(ActionEditArgs args) { return new ActionEditSaga{ZuMv(args)}; }

} // namespace Zum

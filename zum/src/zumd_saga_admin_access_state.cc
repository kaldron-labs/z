//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_admin_access_state.hh"

namespace Zum {

ZfStruct(, (AdminAccessStateSaga, FB),
  (before,	(Ctor<0>),			UDT),
  (ifMatch,	(Ctor<1>),			String),
  (updated,	(Ctor<2>),			Int64),
  (request,	(Ctor<3>),			UDT),
  (state,	(Ctor<4>, Enum<State::Map>),	Int8));

AdminAccessStateSaga::AdminAccessStateSaga(
  AdminAccess before_, String ifMatch_, int64_t updated_, IdemRequest request_,
  State::T state_)
:
  before{ZuMv(before_)},
  ifMatch{ZuMv(ifMatch_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)},
  state{ZuMv(state_)} { }

AdminAccessStateSaga::AdminAccessStateSaga(AdminAccessStateArgs args) :
  AdminAccessStateSaga{
    ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.updated), ZuMv(args.request),
    ZuMv(args.state)}
{
  response = ZuMv(args.result);
}

AdminAccessStateSaga::~AdminAccessStateSaga() = default;

SagaRef adminAccessState(ZuBSpan data) {
  return AdminAccessStateSaga::load(data);
}

Zdb_::SagaDef adminAccessStateDef() {
  return AdminAccessStateSaga::def();
}

SagaRef adminAccessState(AdminAccessStateArgs args) {
  return new AdminAccessStateSaga{ZuMv(args)};
}

} // namespace Zum

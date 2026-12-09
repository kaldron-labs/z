//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_user_edit.hh"

namespace Zum {

ZfStruct(, (UserEditSaga, FB),
  (before,	(Ctor<0>),			UDT),
  (ifMatch,	(Ctor<1>),			String),
  (profile,	(Ctor<2>),			String),
  (updated,	(Ctor<3>),			Int64),
  (request,	(Ctor<4>),			UDT),
  (stateOnly,	(Ctor<5>),			Bool),
  (state,	(Ctor<6>, Enum<State::Map>),	Int8),
  (email,	(Ctor<7>),			String),
  (fields,	(Ctor<8>),			UInt8));

UserEditSaga::UserEditSaga(
  User before_, String ifMatch_, String profile_, int64_t updated_, IdemRequest request_,
  bool stateOnly_, State::T state_, String email_, uint8_t fields_)
:
  before{ZuMv(before_)},
  ifMatch{ZuMv(ifMatch_)},
  profile{ZuMv(profile_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)},
  stateOnly{ZuMv(stateOnly_)},
  state{ZuMv(state_)},
  email{ZuMv(email_)},
  fields{ZuMv(fields_)} { }

UserEditSaga::UserEditSaga(UserEditArgs args) :
  UserEditSaga{
    ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.profile), ZuMv(args.updated),
    ZuMv(args.request), ZuMv(args.stateOnly), ZuMv(args.state), ZuMv(args.email),
    ZuMv(args.fields)}
{
  response = ZuMv(args.result);
}

UserEditSaga::~UserEditSaga() = default;

SagaRef userEdit(ZuBSpan data) {
  return UserEditSaga::load(data);
}

Zdb_::SagaDef userEditDef() {
  return UserEditSaga::def();
}

SagaRef userEdit(UserEditArgs args) {
  return new UserEditSaga{ZuMv(args)};
}

} // namespace Zum

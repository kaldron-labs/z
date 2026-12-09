//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_cred_edit.hh"

namespace Zum {

ZfStruct(, (CredEditSaga, FB),
  (before,	(Ctor<0>),			UDT),
  (ifMatch,	(Ctor<1>),			String),
  (label,	(Ctor<2>),			String),
  (updated,	(Ctor<3>),			Int64),
  (request,	(Ctor<4>),			UDT),
  (stateOnly,	(Ctor<5>),			Bool),
  (state,	(Ctor<6>, Enum<State::Map>),	Int8));

CredEditSaga::CredEditSaga(
  Cred before_, String ifMatch_, String label_, int64_t updated_, IdemRequest request_,
  bool stateOnly_, State::T state_)
:
  before{ZuMv(before_)},
  ifMatch{ZuMv(ifMatch_)},
  label{ZuMv(label_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)},
  stateOnly{ZuMv(stateOnly_)},
  state{ZuMv(state_)} { }

CredEditSaga::CredEditSaga(CredEditArgs args) :
  CredEditSaga{
    ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.label), ZuMv(args.updated),
    ZuMv(args.request), ZuMv(args.stateOnly), ZuMv(args.state)}
{
  response = ZuMv(args.result);
}

CredEditSaga::~CredEditSaga() = default;

SagaRef credEdit(ZuBSpan data) {
  return CredEditSaga::load(data);
}

Zdb_::SagaDef credEditDef() {
  return CredEditSaga::def();
}

SagaRef credEdit(CredEditArgs args) {
  return new CredEditSaga{ZuMv(args)};
}

} // namespace Zum

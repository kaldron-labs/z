//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_provider_edit.hh"

namespace Zum {

ZfStruct(, (ProviderEditSaga, FB),
  (before,	(Ctor<0>),			UDT),
  (ifMatch,	(Ctor<1>),			String),
  (values,	(Ctor<2>),			UDT),
  (updated,	(Ctor<4>),			Int64),
  (request,	(Ctor<5>),			UDT),
  (stateOnly,	(Ctor<6>),			Bool),
  (state,	(Ctor<7>, Enum<State::Map>),	Int8),
  (fields,	(Ctor<3>),			UInt8));

ProviderEditSaga::ProviderEditSaga(
  Provider before_, String ifMatch_, Provider values_, uint8_t fields_, int64_t updated_,
  IdemRequest request_, bool stateOnly_, State::T state_)
:
  before{ZuMv(before_)},
  ifMatch{ZuMv(ifMatch_)},
  values{ZuMv(values_)},
  fields{ZuMv(fields_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)},
  stateOnly{ZuMv(stateOnly_)},
  state{ZuMv(state_)} { }

ProviderEditSaga::ProviderEditSaga(ProviderEditArgs args) :
  ProviderEditSaga{
    ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.values), ZuMv(args.fields),
    ZuMv(args.updated), ZuMv(args.request), ZuMv(args.stateOnly), ZuMv(args.state)}
{
  response = ZuMv(args.result);
}

ProviderEditSaga::~ProviderEditSaga() = default;

SagaRef providerEdit(ZuBSpan data) {
  return ProviderEditSaga::load(data);
}

Zdb_::SagaDef providerEditDef() {
  return ProviderEditSaga::def();
}

SagaRef providerEdit(ProviderEditArgs args) {
  return new ProviderEditSaga{ZuMv(args)};
}

} // namespace Zum

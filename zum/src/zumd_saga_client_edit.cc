//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_client_edit.hh"

namespace Zum {

ZfStruct(, (ClientEditSaga, FB),
  (before,		(Ctor<0>),			UDT),
  (ifMatch,		(Ctor<1>),			String),
  (values,		(Ctor<2>),			UDT),
  (updated,		(Ctor<4>),			Int64),
  (request,		(Ctor<5>),			UDT),
  (stateOnly,		(Ctor<6>),			Bool),
  (state,		(Ctor<7>, Enum<State::Map>),	Int8),
  (fields,		(Ctor<3>),			UInt8),
  (overlapSeconds,	(Ctor<8>),			UInt32));

ClientEditSaga::ClientEditSaga(
  Client before_, String ifMatch_, Client values_, uint8_t fields_, int64_t updated_,
  IdemRequest request_, bool stateOnly_, State::T state_, uint32_t overlapSeconds_)
:
  before{ZuMv(before_)},
  ifMatch{ZuMv(ifMatch_)},
  values{ZuMv(values_)},
  fields{ZuMv(fields_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)},
  stateOnly{ZuMv(stateOnly_)},
  state{ZuMv(state_)},
  overlapSeconds{ZuMv(overlapSeconds_)} { }

ClientEditSaga::ClientEditSaga(ClientEditArgs args) :
  ClientEditSaga{
    ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.values), ZuMv(args.fields),
    ZuMv(args.updated), ZuMv(args.request), ZuMv(args.stateOnly), ZuMv(args.state),
    ZuMv(args.overlapSeconds)}
{
  response = ZuMv(args.result);
  if (response) response->item = result();
}

ClientEditSaga::~ClientEditSaga() = default;

SagaRef clientEdit(ZuBSpan data) {
  return ClientEditSaga::load(data);
}

Zdb_::SagaDef clientEditDef() {
  return ClientEditSaga::def();
}

SagaRef clientEdit(ClientEditArgs args) {
  return new ClientEditSaga{ZuMv(args)};
}

} // namespace Zum

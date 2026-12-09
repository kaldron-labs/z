//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_client_add.hh"

namespace Zum {

ZfStruct(, (ClientAddSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

ClientAddSaga::ClientAddSaga(
  App app_, Client before_, Client values_, int64_t updated_, IdemRequest request_)
:
  app{ZuMv(app_)},
  before{ZuMv(before_)},
  values{ZuMv(values_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)} { }

ClientAddSaga::ClientAddSaga(ClientAddArgs args) :
  ClientAddSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), ZuMv(args.updated),
    ZuMv(args.request)}
{
  response = ZuMv(args.result);
  if (response) response->item = result();
}

ClientAddSaga::~ClientAddSaga() = default;

SagaRef clientAdd(ZuBSpan data) {
  return ClientAddSaga::load(data);
}

Zdb_::SagaDef clientAddDef() {
  return ClientAddSaga::def();
}

SagaRef clientAdd(ClientAddArgs args) {
  return new ClientAddSaga{ZuMv(args)};
}

} // namespace Zum

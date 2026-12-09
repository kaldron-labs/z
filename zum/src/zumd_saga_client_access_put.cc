//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_client_access_put.hh"

namespace Zum {

ZfStruct(, (ClientAccessPutSaga, FB),
  (app,		(Ctor<0>),	UDT),
  (before,	(Ctor<1>),	UDT),
  (values,	(Ctor<2>),	UDT),
  (ifMatch,	(Ctor<3>),	String),
  (ifNoneMatch,	(Ctor<4>),	String),
  (updated,	(Ctor<5>),	Int64),
  (request,	(Ctor<6>),	UDT));

ClientAccessPutSaga::ClientAccessPutSaga(
  App app_, ClientAccess before_, ClientAccess values_, String ifMatch_,
  String ifNoneMatch_, int64_t updated_, IdemRequest request_)
:
  app{ZuMv(app_)},
  before{ZuMv(before_)},
  values{ZuMv(values_)},
  ifMatch{ZuMv(ifMatch_)},
  ifNoneMatch{ZuMv(ifNoneMatch_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)} { }

ClientAccessPutSaga::ClientAccessPutSaga(ClientAccessPutArgs args) :
  ClientAccessPutSaga{
    ZuMv(args.app), ZuMv(args.before), ZuMv(args.values), ZuMv(args.ifMatch),
    ZuMv(args.ifNoneMatch), ZuMv(args.updated), ZuMv(args.request)}
{
  response = ZuMv(args.result);
  if (response) response->item = result();
}

ClientAccessPutSaga::~ClientAccessPutSaga() = default;

SagaRef clientAccessPut(ZuBSpan data) {
  return ClientAccessPutSaga::load(data);
}

Zdb_::SagaDef clientAccessPutDef() {
  return ClientAccessPutSaga::def();
}

SagaRef clientAccessPut(ClientAccessPutArgs args) {
  return new ClientAccessPutSaga{ZuMv(args)};
}

} // namespace Zum

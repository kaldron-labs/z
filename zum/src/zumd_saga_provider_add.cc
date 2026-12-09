//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_provider_add.hh"

namespace Zum {

ZfStruct(, (ProviderAddSaga, FB),
  (before,	(Ctor<0>),	UDT),
  (values,	(Ctor<1>),	UDT),
  (updated,	(Ctor<2>),	Int64),
  (request,	(Ctor<3>),	UDT));

ProviderAddSaga::ProviderAddSaga(
    Provider before_, Provider values_, int64_t updated_, IdemRequest request_) :
  before{ZuMv(before_)},
  values{ZuMv(values_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)} { }

ProviderAddSaga::ProviderAddSaga(ProviderAddArgs args) :
  ProviderAddSaga{
    ZuMv(args.before), ZuMv(args.values), ZuMv(args.updated), ZuMv(args.request)}
{
  response = ZuMv(args.result);
  if (response) response->item = result();
}

ProviderAddSaga::~ProviderAddSaga() = default;

SagaRef providerAdd(ZuBSpan data) {
  return ProviderAddSaga::load(data);
}

Zdb_::SagaDef providerAddDef() {
  return ProviderAddSaga::def();
}

SagaRef providerAdd(ProviderAddArgs args) {
  return new ProviderAddSaga{ZuMv(args)};
}

} // namespace Zum

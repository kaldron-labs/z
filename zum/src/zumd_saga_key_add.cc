//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_key_add.hh"

namespace Zum {

ZfStruct(, (KeyAddSaga, FB),
  (before,	(Ctor<0>),	UDT),
  (values,	(Ctor<1>),	UDT),
  (updated,	(Ctor<2>),	Int64),
  (request,	(Ctor<3>),	UDT));

KeyAddSaga::KeyAddSaga(SignKey before_, SignKey values_, int64_t updated_, IdemRequest request_) :
  before{ZuMv(before_)},
  values{ZuMv(values_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)} { }

KeyAddSaga::KeyAddSaga(KeyAddArgs args) :
  KeyAddSaga{ZuMv(args.before), ZuMv(args.values), ZuMv(args.updated), ZuMv(args.request)} {
  response = ZuMv(args.result);
  if (response) response->item = result();
}

KeyAddSaga::~KeyAddSaga() = default;

SagaRef keyAdd(ZuBSpan data) {
  return KeyAddSaga::load(data);
}

Zdb_::SagaDef keyAddDef() {
  return KeyAddSaga::def();
}

SagaRef keyAdd(KeyAddArgs args) {
  return new KeyAddSaga{ZuMv(args)};
}

} // namespace Zum

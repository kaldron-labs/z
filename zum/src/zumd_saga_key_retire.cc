//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_key_retire.hh"

namespace Zum {

ZfStruct(, (KeyRetireSaga, FB),
  (before,	(Ctor<0>),	UDT),
  (ifMatch,	(Ctor<1>),	String),
  (retireAfter,	(Ctor<2>),	Int64),
  (updated,	(Ctor<3>),	Int64),
  (request,	(Ctor<4>),	UDT));

KeyRetireSaga::KeyRetireSaga(
  SignKey before_, String ifMatch_, int64_t retireAfter_, int64_t updated_,
  IdemRequest request_)
:
  before{ZuMv(before_)},
  ifMatch{ZuMv(ifMatch_)},
  retireAfter{ZuMv(retireAfter_)},
  updated{ZuMv(updated_)},
  request{ZuMv(request_)} { }

KeyRetireSaga::KeyRetireSaga(KeyRetireArgs args) :
  KeyRetireSaga{
    ZuMv(args.before), ZuMv(args.ifMatch), ZuMv(args.retireAfter), ZuMv(args.updated),
    ZuMv(args.request)}
{
  response = ZuMv(args.result);
}

KeyRetireSaga::~KeyRetireSaga() = default;

SagaRef keyRetire(ZuBSpan data) {
  return KeyRetireSaga::load(data);
}

Zdb_::SagaDef keyRetireDef() {
  return KeyRetireSaga::def();
}

SagaRef keyRetire(KeyRetireArgs args) {
  return new KeyRetireSaga{ZuMv(args)};
}

} // namespace Zum

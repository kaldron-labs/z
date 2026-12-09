//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_key_binding.hh"

namespace Zum {

ZfStruct(, (KeyBindingSaga, FB),
  (issuer,		(Ctor<0>),	String),
  (beforeCheck,		(Ctor<1>),	Bytes),
  (afterCheck,		(Ctor<2>),	Bytes),
  (beforePending,	(Ctor<3>),	Bytes),
  (afterPending,		(Ctor<4>),	Bytes));

KeyBindingSaga::KeyBindingSaga(String issuer_, Bytes beforeCheck_, Bytes afterCheck_,
    Bytes beforePending_, Bytes afterPending_) :
  issuer{ZuMv(issuer_)}, beforeCheck{ZuMv(beforeCheck_)},
  afterCheck{ZuMv(afterCheck_)}, beforePending{ZuMv(beforePending_)},
  afterPending{ZuMv(afterPending_)} { }

KeyBindingSaga::KeyBindingSaga(KeyBindingArgs args) :
  KeyBindingSaga{ZuMv(args.issuer), ZuMv(args.beforeCheck),
    ZuMv(args.afterCheck), ZuMv(args.beforePending),
    ZuMv(args.afterPending)} { }

KeyBindingSaga::~KeyBindingSaga() = default;

SagaRef keyBinding(ZuBSpan data) {
  return KeyBindingSaga::load(data);
}

Zdb_::SagaDef keyBindingDef() {
  return KeyBindingSaga::def();
}

SagaRef keyBinding(KeyBindingArgs args) {
  return new KeyBindingSaga{ZuMv(args)};
}

} // namespace Zum

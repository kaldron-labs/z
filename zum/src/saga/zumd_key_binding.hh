//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_key_binding_HH
#define zumd_key_binding_HH

#include <zof/zumd_saga_key_binding.hh>

namespace Zum {

struct KeyBindingSaga : public ZmHeap<KeyBindingSaga>,
    public ZdbSaga<KeyBindingSaga, DB> {
friend inline ZuStringT<"Zum.KeyBindingSaga"> ZmHeapID(KeyBindingSaga *);
friend Zfb::AsTable<"Zum.fbs.KeyBinding"> ZfbFmt(KeyBindingSaga *);

  using Base = ZdbSaga<KeyBindingSaga, DB>;
  using Base::db;
  using Base::id;
  using Base::iteration;
  using Base::skip;
  using Base::insert;
  using Base::update;
  using Base::findUpd;
  using Base::findDel;
  using Base::result_;
  using Base::shard;
  using Type = ZuStringT<"keyBinding.v1">;
  static const ZdbSagaPhase	phases[];

  String	issuer;
  Bytes		beforeCheck;
  Bytes		afterCheck;
  Bytes		beforePending;
  Bytes		afterPending;
  void finish(CompleteFn complete);

  KeyBindingSaga() = default;
  KeyBindingSaga(String issuer_, Bytes beforeCheck_, Bytes afterCheck_,
      Bytes beforePending_, Bytes afterPending_);
  KeyBindingSaga(KeyBindingArgs args);
  static const Zdb_::SagaDef &def();
  ~KeyBindingSaga() override;
};

} // namespace Zum

#endif /* zumd_key_binding_HH */

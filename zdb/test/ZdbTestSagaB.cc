//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct SagaB : public ZmHeap<SagaB>, public ZdbSaga<SagaB, SagaDB> {
friend inline ZuStringT<"Zdb.Test.SagaB"> ZmHeapID(SagaB *);
friend Zfb::AsTable<"zdbtest.fbs.SagaB"> ZfbFmt(SagaB *);

  using Base = ZdbSaga<SagaB, SagaDB>;
  using Base::db;
  using Type = ZuStringT<"sagaB">;
  static const ZdbSagaPhase	phases[];

  uint32_t	value;

  void finish(CompleteFn) { }

  SagaB(uint32_t value_) : value{ZuMv(value_)} { }
};

constexpr ZdbSagaPhase SagaB::phases[] = {
  ZdbSagaPhase(payment, Update, ZdbSagaFn(finish))
};

ZfStruct(, (SagaB, FB),
  (value, (Ctor<0>),		UInt32));

ZmRef<ZdbAnySaga> sagaB(uint32_t value_) {
  return new SagaB{ZuMv(value_)};
}

Zdb_::SagaDef sagaBDef() {
  return SagaB::def();
}

} // zdbtest

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct SagaA : public ZmHeap<SagaA>, public ZdbSaga<SagaA, SagaDB> {
friend inline ZuStringT<"Zdb.Test.SagaA"> ZmHeapID(SagaA *);
friend Zfb::AsTable<"zdbtest.fbs.SagaA"> ZfbFmt(SagaA *);

  using Base = ZdbSaga<SagaA, SagaDB>;
  using Base::db;
  using Type = ZuStringT<"sagaA">;
  static const ZdbSagaPhase	phases[];

  uint64_t	value;

  template <bool Fwd> void insertOrder(CompleteFn complete) {
    complete(true);
  }
  template <bool Fwd> void updateOrder(CompleteFn) { }
  void finish(CompleteFn) { }

  SagaA(uint64_t value_) : value{ZuMv(value_)} { }
  ~SagaA() override;
};

constexpr ZdbSagaPhase SagaA::phases[] = {
  ZdbSagaPhase(order, Insert, ZdbSagaBoth(insertOrder)),
  ZdbSagaPhase(order, Update, ZdbSagaBoth(updateOrder)),
  ZdbSagaPhase(payment, Delete, ZdbSagaFn(finish))
};

ZfStruct(, (SagaA, FB),
  (value, (Ctor<0>),		UInt64));

static ZmAtomic<unsigned> destroyed = 0;
SagaA::~SagaA() { ++destroyed; }
unsigned sagaADestroyed() { return destroyed.load_(); }

ZmRef<ZdbAnySaga> sagaA(uint64_t value_) {
  return new SagaA{ZuMv(value_)};
}

Zdb_::SagaDef sagaADef() {
  return SagaA::def();
}

} // zdbtest

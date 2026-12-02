//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct RepeatSaga : public ZmHeap<RepeatSaga>, public ZdbSaga<RepeatSaga, SagaDB> {
friend inline ZuStringT<"Zdb.Test.RepeatSaga"> ZmHeapID(RepeatSaga *);
friend Zfb::AsTable<"zdbtest.fbs.RepeatSaga"> ZfbFmt(RepeatSaga *);

  using Base = ZdbSaga<RepeatSaga, SagaDB>;
  using Type = ZuStringT<"repeatSaga">;
  static const ZdbSagaPhase	phases[];

  uint64_t	first;
  uint64_t	second;

  template <bool Fwd> void insertOrder(CompleteFn) { }
  template <bool Fwd> void updateOrder(CompleteFn) { }
  template <bool Fwd> void deletePayment(CompleteFn) { }
  void finish(CompleteFn) { }

  RepeatSaga(uint64_t first_, uint64_t second_) : first{ZuMv(first_)}, second{ZuMv(second_)} { }
};

constexpr ZdbSagaPhase RepeatSaga::phases[] = {
  ZdbSagaRepeatPhase(order, Insert, saga.first, ZdbSagaBoth(insertOrder)),
  ZdbSagaPhase(order, Update, ZdbSagaBoth(updateOrder)),
  ZdbSagaRepeatPhase(payment, Delete, saga.second, ZdbSagaBoth(deletePayment)),
  ZdbSagaPhase(payment, Update, ZdbSagaFn(finish))
};

// Apply the same descriptor validation used by registration to malformed layouts.
static constexpr bool validPhases(ZuSpan<const ZdbSagaPhase> phases) {
  return Zdb_::SagaDef{"test", phases,
    [](ZuBSpan) -> ZmRef<Zdb_::AnySaga> { return {}; }}.valid();
}
ZuAssert(!validPhases({}));
ZuAssert(!validPhases({RepeatSaga::phases, 1})); // repeated terminal phase
ZuAssert([] {
  auto phase = RepeatSaga::phases[3];
  phase.op = ZdbSagaOp::Invalid;
  return !validPhases({&phase, 1});
}());
ZuAssert([] {
  auto phase = RepeatSaga::phases[3];
  phase.count = RepeatSaga::phases[0].count;
  return !validPhases({&phase, 1});
}());
ZuAssert(!validPhases({RepeatSaga::phases + 1, 1})); // reversible terminal phase

ZfStruct(, (RepeatSaga, FB),
  (first,	(Ctor<0>),	UInt64),
  (second,	(Ctor<1>),	UInt64));

ZmRef<ZdbAnySaga> repeatSaga(uint64_t first_, uint64_t second_) {
  return new RepeatSaga{ZuMv(first_), ZuMv(second_)};
}

Zdb_::SagaDef repeatSagaDef() {
  return RepeatSaga::def();
}

} // zdbtest

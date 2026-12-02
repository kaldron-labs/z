//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct ChangedSaga : public ZmHeap<ChangedSaga>, public ZdbSaga<ChangedSaga, LiveDB> {
friend inline ZuStringT<"Zdb.Test.ChangedSaga"> ZmHeapID(ChangedSaga *);
friend Zfb::AsTable<"zdbtest.fbs.ChangedSaga"> ZfbFmt(ChangedSaga *);

  using Base = ZdbSaga<ChangedSaga, LiveDB>;
  using Type = ZuStringT<"liveSaga">;
  static const ZdbSagaPhase	phases[];

  uint64_t	orderID;
  template <bool Fwd> void insertOrder(CompleteFn) { }
  template <bool Fwd> void deleteOrder(CompleteFn) { }
  void finish(CompleteFn) { }

  ChangedSaga(uint64_t orderID_) : orderID{ZuMv(orderID_)} { }
};

constexpr ZdbSagaPhase ChangedSaga::phases[] = {
  ZdbSagaPhase(o, Insert, ZdbSagaBoth(insertOrder)),
  ZdbSagaPhase(o, Delete, ZdbSagaBoth(deleteOrder)),
  ZdbSagaPhase(o, Delete, ZdbSagaFn(finish))
};

ZfStruct(, (ChangedSaga, FB),
  (orderID, (Ctor<0>),		UInt64));

ZmRef<ZdbAnySaga> changedSaga(uint64_t orderID_) {
  return new ChangedSaga{ZuMv(orderID_)};
}

Zdb_::SagaDef changedSagaDef() {
  return ChangedSaga::def();
}

} // zdbtest

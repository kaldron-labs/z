//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct ShortSaga : public ZmHeap<ShortSaga>, public ZdbSaga<ShortSaga, LiveDB> {
friend inline ZuStringT<"Zdb.Test.ShortSaga"> ZmHeapID(ShortSaga *);
friend Zfb::AsTable<"zdbtest.fbs.ShortSaga"> ZfbFmt(ShortSaga *);

  using Base = ZdbSaga<ShortSaga, LiveDB>;
  using Type = ZuStringT<"liveSaga">;
  static const ZdbSagaPhase	phases[];

  uint64_t	orderID;
  void finish(CompleteFn) { }

  ShortSaga(uint64_t orderID_) : orderID{ZuMv(orderID_)} { }
};

constexpr ZdbSagaPhase ShortSaga::phases[] = {
  ZdbSagaPhase(o, Insert, ZdbSagaFn(finish))
};

ZfStruct(, (ShortSaga, FB),
  (orderID, (Ctor<0>),		UInt64));

ZmRef<ZdbAnySaga> shortSaga(uint64_t orderID_) {
  return new ShortSaga{ZuMv(orderID_)};
}

Zdb_::SagaDef shortSagaDef() {
  return ShortSaga::def();
}

} // zdbtest

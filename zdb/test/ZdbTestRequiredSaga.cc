//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct RequiredSaga : public ZmHeap<RequiredSaga>, public ZdbSaga<RequiredSaga, PayloadDB> {
friend inline ZuStringT<"Zdb.Test.RequiredSaga"> ZmHeapID(RequiredSaga *);
friend Zfb::AsTable<"zdbtest.fbs.RequiredSaga"> ZfbFmt(RequiredSaga *);

  using Base = ZdbSaga<RequiredSaga, PayloadDB>;
  using Base::db;
  using Type = ZuStringT<"requiredSaga">;
  static const ZdbSagaPhase	phases[];
  ZtString<>	name;

  void finish(CompleteFn complete) {
    ++db()->runs;
    complete(false);
  }

  RequiredSaga(ZuCSpan name_) : name{ZuMv(name_)} { }
};

constexpr ZdbSagaPhase RequiredSaga::phases[] = {
  ZdbSagaPhase(o, Update, ZdbSagaFn(finish))
};

ZfStruct(, (RequiredSaga, FB), (name, (Ctor<0>, Required), String));

ZmRef<ZdbAnySaga> requiredSaga(const char * name_) {
  return new RequiredSaga{ZuMv(name_)};
}

Zdb_::SagaDef requiredSagaDef() {
  return RequiredSaga::def();
}

} // zdbtest

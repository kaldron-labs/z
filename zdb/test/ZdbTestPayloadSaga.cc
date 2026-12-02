//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zdb.hh>
#include <zof/ZfbReflect.hh>
#include "ZdbSagaTestDefs.hh"

namespace zdbtest {

struct PayloadSaga : public ZmHeap<PayloadSaga>, public ZdbSaga<PayloadSaga, PayloadDB> {
friend inline ZuStringT<"Zdb.Test.PayloadSaga"> ZmHeapID(PayloadSaga *);
friend Zfb::AsTable<"zdbtest.fbs.PayloadSaga"> ZfbFmt(PayloadSaga *);

  using Base = ZdbSaga<PayloadSaga, PayloadDB>;
  using Base::db;
  using Type = ZuStringT<"payloadSagaWithATypeNameThatExceedsBuiltinStringStorage">;
  static const ZdbSagaPhase	phases[];

  Zdb_::SagaPayload	data;

  void finish(CompleteFn complete) {
    if (db()) {
      db()->complete = ZuMv(complete);
      db()->entered.post();
    }
  }

  PayloadSaga(Zdb_::SagaPayload data_) : data{ZuMv(data_)} { }
};

constexpr ZdbSagaPhase PayloadSaga::phases[] = {
  ZdbSagaPhase(o, Update, ZdbSagaFn(finish))
};

ZfStruct(, (PayloadSaga, FB),
  (data, (Ctor<0>),	Bytes));

ZmRef<ZdbAnySaga> payloadSaga(Zdb_::SagaPayload data_) {
  return new PayloadSaga{ZuMv(data_)};
}

Zdb_::SagaDef payloadSagaDef() {
  return PayloadSaga::def();
}

} // zdbtest

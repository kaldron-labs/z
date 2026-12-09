//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "saga/zumd_ssf_delivery_add.hh"

namespace Zum {

ZfStruct(, (SSFDeliveryAddSaga, FB),
  (delivery, (Ctor<0>),		UDT));

SSFDeliveryAddSaga::SSFDeliveryAddSaga(SSFDelivery delivery_) : delivery{ZuMv(delivery_)} { }

SSFDeliveryAddSaga::~SSFDeliveryAddSaga() = default;

SagaRef ssfDeliveryAdd(ZuBSpan data) {
  return SSFDeliveryAddSaga::load(data);
}

Zdb_::SagaDef ssfDeliveryAddDef() {
  return SSFDeliveryAddSaga::def();
}

SagaRef ssfDeliveryAdd(SSFDelivery args) {
  return new SSFDeliveryAddSaga{ZuMv(args)};
}

} // namespace Zum

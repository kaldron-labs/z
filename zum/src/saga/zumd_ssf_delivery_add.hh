//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zumd_ssf_delivery_add_HH
#define zumd_ssf_delivery_add_HH

#include <zof/zumd_saga_ssf_delivery.hh>

namespace Zum {

struct SSFDeliveryAddSaga : public ZmHeap<SSFDeliveryAddSaga>,
    public ZdbSaga<SSFDeliveryAddSaga, DB> {
friend inline ZuStringT<"Zum.SSFDeliveryAddSaga"> ZmHeapID(SSFDeliveryAddSaga *);
friend Zfb::AsTable<"Zum.fbs.SSFDeliveryAdd"> ZfbFmt(SSFDeliveryAddSaga *);

  using Base = ZdbSaga<SSFDeliveryAddSaga, DB>;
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
  using Type = ZuStringT<"ssfDeliveryAdd.v1">;
  static const ZdbSagaPhase	phases[];

  SSFDelivery	delivery;
  template <bool Fwd> void insertSsfDelivery(CompleteFn complete);
  void finish(CompleteFn complete);

  SSFDeliveryAddSaga() = default;
  SSFDeliveryAddSaga(SSFDelivery delivery_);
  static const Zdb_::SagaDef &def();
  ~SSFDeliveryAddSaga() override;
};

} // namespace Zum

#endif /* zumd_ssf_delivery_add_HH */

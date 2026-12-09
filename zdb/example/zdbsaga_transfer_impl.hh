//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdbsaga_transfer_impl_HH
#define zdbsaga_transfer_impl_HH

#include "zdbsaga_transfer.hh"

namespace zdbsaga {

struct DB;

struct BalanceTransfer : public ZmHeap<BalanceTransfer>,
    public ZdbSaga<BalanceTransfer, DB> {
friend inline ZuStringT<"Zdb.Example.BalanceTransfer"> ZmHeapID(BalanceTransfer *);
friend Zfb::AsTable<"zdbsaga.fbs.BalanceTransfer"> ZfbFmt(BalanceTransfer *);

  using Base = ZdbSaga<BalanceTransfer, DB>;
  using Base::db;
  using Type = ZuStringT<"balanceTransfer">;
  static const ZdbSagaPhase	phases[];

  uint64_t	transferID = 0;
  uint64_t	fromID = 0;
  uint64_t	toID = 0;
  int64_t	amount = 0;

  template <bool Fwd> void openTransfer(CompleteFn complete);

  template <bool Fwd> void debit(CompleteFn complete);

  template <bool Fwd> void credit(CompleteFn complete);

  void finish(CompleteFn complete);

  static ZmRef<ZdbAnySaga> decode(ZuBSpan);
  static const Zdb_::SagaDef &def();
  ~BalanceTransfer() override;
  BalanceTransfer() = default;
  BalanceTransfer(uint64_t transferID_, uint64_t fromID_,
      uint64_t toID_, int64_t amount_) :
    transferID{transferID_}, fromID{fromID_}, toID{toID_}, amount{amount_} { }
};

} // namespace zdbsaga

#endif /* zdbsaga_transfer_impl_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zdbsaga_transfer_impl.hh"

namespace zdbsaga {

ZfStruct(, (BalanceTransfer, FB),
  (transferID,	(Ctor<0>),	UInt64),
  (fromID,	(Ctor<1>),	UInt64),
  (toID,	(Ctor<2>),	UInt64),
  (amount,	(Ctor<3>),	Int64));

ZfStructImpl(BalanceTransfer);
ZfStructImpl(BalanceTransfer, FB);

Zdb_::SagaDef balanceTransferDef() {
  return BalanceTransfer::def();
}

BalanceTransfer::~BalanceTransfer() = default;

ZmRef<ZdbAnySaga> BalanceTransfer::decode(ZuBSpan data) { return load(data); }

ZmRef<ZdbAnySaga> balanceTransfer(uint64_t transferID, uint64_t fromID, uint64_t toID,
    int64_t amount)
{
  return new BalanceTransfer{transferID, fromID, toID, amount};
}

} // namespace zdbsaga

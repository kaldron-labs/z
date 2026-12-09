//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdbsaga_transfer_HH
#define zdbsaga_transfer_HH

#include <zof/ZdbSaga.hh>

namespace zdbsaga {

Zdb_::SagaDef balanceTransferDef();
ZmRef<ZdbAnySaga> balanceTransfer(uint64_t transferID, uint64_t fromID, uint64_t toID,
  int64_t amount);

} // namespace zdbsaga

#endif /* zdbsaga_transfer_HH */

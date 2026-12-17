//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdbsaga_db_HH
#define zdbsaga_db_HH

#include <zof/Zdb.hh>

namespace zdbsaga {

struct TransferTable;
struct AccountTable;

struct DB : public ZdbSagaDB {
  ZmSemaphore		active;
  TransferTable		*transfers = nullptr;
  AccountTable		*accounts = nullptr;
  ZmSemaphore		completed;
  bool			failed = false;
};

void registerTables(DB *);
ZdbShard transferShard(uint64_t);
bool accountInsert(AccountTable *, ZdbShard, uint64_t id, int64_t balance);
bool accountBalance(AccountTable *, ZdbShard, uint64_t id, int64_t &balance);
bool transferComplete(TransferTable *, ZdbShard, uint64_t id);

} // namespace zdbsaga

#endif /* zdbsaga_db_HH */

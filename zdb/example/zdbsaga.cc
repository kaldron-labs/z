//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Canonical Zdb saga example: transfer a balance between two accounts.

#include <stdint.h>

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmBlock.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZfCf.hh>

#include <zof/ZiLog.hh>

#include <zof/ZiMxConfig.hh>

#include "zdbsaga_db.hh"
#include "zdbsaga_transfer.hh"
#include <zof/ZdbMemStore.hh>

namespace zdbsaga {

struct ConfigFields {
  ZfCf::Union<>	mx;
  ZfCf::Union<>	zdb;
};
ZfStruct(, (ConfigFields, Cf),
  (mx,		(Ctor<0>),	UDT),
  (zdb,		(Ctor<1>),	UDT));

static ZuPtr<const ZfCf::AnyNode> config()
{
  auto scan = ZfCf::scan(
    "zdb: {\n"
    "  thread: zdb, shards: 2, threads: [shard0, shard1],\n"
    "  store: {thread: store},\n"
    "  hostID: self, hosts: {self: {standalone: true}},\n"
    "  tables: {transfer: {cacheMode: All}, account: {cacheMode: All}}\n"
    "},\n"
    "mx: {\n"
    "  nThreads: 6, rxThread: rx, txThread: tx, threads: {\n"
    "    1: {name: rx, isolated: true},\n"
    "    2: {name: tx, isolated: true},\n"
    "    3: {name: zdb, isolated: true},\n"
    "    4: {name: store, isolated: true},\n"
    "    5: {name: shard0, isolated: true},\n"
    "    6: {name: shard1, isolated: true}\n"
    "  }\n"
    "}\n");
  return ZuMv(scan.p<1>());
}

static int run()
{
  auto cf = config();
  auto cfFields = ZfCf::handler<zdbsaga::ConfigFields>(cf).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

  ZmRef<ZdbMem::Store> store = new ZdbMem::Store{};
  ZmRef<DB> db = new DB{};

  db->init(ZdbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = [](Zdb *db_, ZdbHost *) {
      static_cast<DB *>(db_)->active.post();
    }
  }, store);
  registerTables(db);
  db->sagas({balanceTransferDef()});

  if (!mx.start()) return 1;
  bool ok = db->start();
  if (ok) {
    db->active.wait();
    ok = accountInsert(db->accounts, 0, 1, 1000) &&
	accountInsert(db->accounts, 1, 2, 250);
  }

  if (ok) {
    ZmRef<ZdbAnySaga> saga =
      balanceTransfer(1, 1, 2, 125);
    ok = ZmBlock<bool>{}([
      db = db.ptr(), saga = ZuMv(saga)
    ](auto wake) mutable {
      if (!db->saga(transferShard(1), ZdbSagaID{1}, ZuMv(saga),
	[wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
	[db](bool ok) {
	  db->failed = !ok;
	  db->completed.post();
	})) wake(false);
    });
  }

  if (ok) {
    db->completed.wait();
    ok = !db->failed;
  }

  int64_t fromBalance = 0;
  int64_t toBalance = 0;
  if (ok)
    ok = accountBalance(db->accounts, 0, 1, fromBalance) &&
	accountBalance(db->accounts, 1, 2, toBalance) &&
	transferComplete(db->transfers, 0, 1);

  if (ok) {
    std::cout << "transfer 1 complete: account 1 = " << fromBalance <<
      ", account 2 = " << toBalance << '\n';
    ok = fromBalance == 875 && toBalance == 375;
  }

  if (!db->stop()) ok = false;
  if (!mx.stop()) ok = false;
  db->final();
  db = {};
  store = {};
  return ok ? 0 : 1;
}

} // namespace zdbsaga

int main()
{
  ZiLog::init("zdbsaga");
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();
  int result = 1;
  try {
    result = zdbsaga::run();
  } catch (const ZeException &e) {
    std::cerr << e << '\n';
  } catch (const ZeError &e) {
    std::cerr << e << '\n';
  } catch (...) {
    std::cerr << "unknown exception\n";
  }
  ZiLog::stop();
  return result;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTime.hh>

#include <zof/ZfCf.hh>

#include "../../zdb/test/ZdbTestCf.hh"
#include <zof/ZiMxConfig.hh>

#include <zof/ZiLog.hh>

#include <zof/Zdb.hh>
#include <zof/ZdbSL.hh>

#include "ZdbTest.hh"

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

struct ReplDB : public Zdb {
  ZmSemaphore	*up = nullptr;
};

static ZuPtr<const ZfCf::AnyNode> config(
    ZuCSpan connection, ZuCSpan hostID)
{
  ZmRef<ZfCf::Defines> defines = new ZfCf::Defines{};
  defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{connection});
  defines->add(ZfCf::DefKey{"HOST"}, ZfCf::DefVal{hostID});
  return ZfCf::scan(
    "thread: zdb, shards: 2, hostID: ${HOST},\n"
    "hosts: {\n"
    "  0: {priority: 100, ip: 127.0.0.1, port: 19945},\n"
    "  1: {priority: 80, ip: 127.0.0.1, port: 19946}\n"
    "},\n"
    "store: {thread: store, connect: ${CONNECT}},\n"
    "tables: {order: {}},\n"
    "mx: {nThreads: 4, threads: {\n"
    "  1: {name: rx, isolated: true},\n"
    "  2: {name: tx, isolated: true},\n"
    "  3: {name: zdb, isolated: true},\n"
    "  4: {name: store, isolated: true}\n"
    "}, rxThread: rx, txThread: tx}\n", {}, ZuMv(defines)).p<1>();
}

int main()
{
  ZuTestMain();
  ZiTest::init("zdbslrepltest");

  ZiLog::start();

  ZiTestDir fixture;
  auto base = ZuCSpan{getenv("ZDB_CONNECT")};
  bool ready = base || fixture.init("zdbslrepltest") == Zi::OK;
  ZuCheck(ready);
  if (!ready) {
    ZiLOG(Error, "zdbslrepltest", "could not create a private SQLite fixture directory");
    ZiLog::stop();
    return 1;
  }
  ZtString<> ownedBase;
  if (!base) {
    ownedBase = ZiFile::append(fixture.path(), "sqlite.db");
    base = ownedBase;
  }
  ZtString leaderPath;
  ZtString followerPath;
  leaderPath << base << ".leader";
  followerPath << base << ".follower";
  auto leaderCf = config(leaderPath, "0");
  auto leaderCfFields = ZfCf::handler<zdbtest::ConfigFields>(leaderCf).ctor();
  auto followerCf = config(followerPath, "1");

  ZiMultiplex mx{ZiMxParams_load("mx", leaderCfFields.mx.p<const ZfCf::AnyNode *>())};
#if ZiMultiplex_DEBUG
  mx.frag(true);
#endif

  ZmSemaphore leaderUp;
  ZmSemaphore followerUp;
  ZmSemaphore rowWritten;
  ZmRef<ReplDB> leader = new ReplDB{};
  ZmRef<ReplDB> follower = new ReplDB{};
  leader->up = &leaderUp;
  follower->up = &followerUp;
  leader->init(ZdbCf{leaderCf}, &mx, ZdbHandler{
    .upFn = [](Zdb *db, ZdbHost *) { static_cast<ReplDB *>(db)->up->post(); }
  }, new ZdbSL::Store{});
  auto followerStore = new ZdbSL::Store{};
  follower->init(ZdbCf{followerCf}, &mx, ZdbHandler{
    .upFn = [](Zdb *db, ZdbHost *) { static_cast<ReplDB *>(db)->up->post(); }
  }, followerStore);
  auto leaderOrders = leader->initTable<zdbtest::Order>("order");
  auto followerOrders = follower->initTable<zdbtest::Order>("order");

  ZuCheck(mx.start());
  ZmSemaphore started;
  bool leaderStarted = false;
  bool followerStarted = false;
  leader->start([&leaderStarted, &started](bool ok) {
    leaderStarted = ok; started.post();
  });
  follower->start([&followerStarted, &started](bool ok) {
    followerStarted = ok; started.post();
  });
  started.wait();
  started.wait();
  ZuCheck(leaderStarted && followerStarted);
  leaderUp.wait();

  // Local commit queues replication. Observe the follower's insert before
  // taking the leader offline, even when the transport fragments the record.
  followerStore->run([followerStore, &rowWritten] {
    sqlite3_update_hook(followerStore->conn(),
      [](void *arg, int op, const char *, const char *table, sqlite3_int64) {
	if (op == SQLITE_INSERT && !strcmp(table, "a_order"))
	  static_cast<ZmSemaphore *>(arg)->post();
      }, &rowWritten);
  });

  bool committed = ZmBlock<bool>{}([orders = leaderOrders.ptr()](auto wake) {
    orders->run(0, [orders, wake = ZuMv(wake)]() mutable {
      ZdbRowRef<zdbtest::Order> row = new ZdbRow<zdbtest::Order>{orders, 0};
      orders->insert(ZuMv(row), [wake = ZuMv(wake)](
	  ZdbRow<zdbtest::Order> *row) mutable {
	if (!row) { wake(false); return; }
	new (row->ptr()) zdbtest::Order{
	  "REPL", 1, "SL", "sqlite", 1,
	  zdbtest::Side::Buy, {100}, {7}};
	wake(bool(row->commit()));
      });
    });
  });
  ZuCheck(committed);

  ZuCheck(rowWritten.timedwait(Zm::now(10)) == 0);
  ZuCheck(leader->stop());
  followerUp.wait();
  bool replicated = ZmBlock<bool>{}([orders = followerOrders.ptr()](auto wake) {
    orders->run(0, [orders, wake = ZuMv(wake)]() mutable {
      orders->find<0>(0, ZuFwdTuple("REPL", uint64_t(1)),
	[wake = ZuMv(wake)](ZdbRowRef<zdbtest::Order> row) mutable {
	  wake(row && row->data().clOrdID == "sqlite");
	});
    });
  });
  ZuCheck(replicated);
  ZuCheck(follower->stop());
  // Reopen the promoted follower's own file and evict the cached row so this
  // read verifies persisted replicated data through the store, not memory.
  ZuCheck(follower->start());
  followerUp.wait();
  bool persisted = ZmBlock<bool>{}([orders = followerOrders.ptr()](auto wake) {
    orders->run(0, [orders, wake = ZuMv(wake)]() mutable {
      orders->evict<0>(0, ZuFwdTuple("REPL", uint64_t{1}));
      orders->find<0>(0, ZuFwdTuple("REPL", uint64_t{1}),
	[wake = ZuMv(wake)](ZdbRowRef<zdbtest::Order> row) mutable {
	  wake(row && row->data().clOrdID == "sqlite");
	});
    });
  });
  ZuCheck(persisted);
  ZuCheck(follower->stop());

  leaderOrders = {};
  followerOrders = {};
  ZuCheck(mx.stop());
  leader->final();
  follower->final();
  leader = {};
  follower = {};
  ZuCheck(fixture.close() == Zi::OK);
  ZiLog::stop();
  return 0;
}

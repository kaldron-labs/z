//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// PostgreSQL saga journaling/recovery across two distinct shard threads.

#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#include <iostream>

#include <zof/ZuTestUtil.hh>
#include <zof/ZtPlatform.hh>
#include <zof/ZfCf.hh>

#include "../../zdb/test/ZdbTestCf.hh"
#include <zof/ZfCLI.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/Zdb.hh>

#include "ZiTest.hh"
#include "ZdbTest.hh"
#include "ZdbRepairTest.hh"
#include <zof/ZfbReflect.hh>

using namespace ZuTestUtil;

namespace zdbtest {

namespace Fault { enum { None, NoCommit }; }

struct SagaDB : public ZdbSagaDB {
  ZdbTable<Order>	*orders = nullptr;
  ZdbTable<Order>	*items = nullptr;
  ZmSemaphore		*paused = nullptr;
  ZmSemaphore		*done = nullptr;
  unsigned		runs = 0;
  unsigned		inserts = 0;
  unsigned		updates = 0;
  unsigned		deletes = 0;
  unsigned		errors = 0;
  unsigned		fault = Fault::None;
  bool			pauseReverse = false;
  uint32_t		pauseAt = UINT32_MAX;
  bool			holdIntent = false;
  ZtArray<int>		dirs;
  Zdb_::SagaCompleteFn	pausedComplete;
};

// Reuse the test intent schema; runtime context is deliberately not saved.
struct LiveSaga : public ZmHeap<LiveSaga>, public ZdbSaga<LiveSaga, SagaDB> {
friend inline ZuStringT<"Zdb.Store.LiveSaga"> ZmHeapID(LiveSaga *);
friend Zfb::AsTable<"zdbtest.fbs.LiveSaga"> ZfbFmt(LiveSaga *);

  using Base = ZdbSaga<LiveSaga, SagaDB>;
  using Base::db;
  using Type = ZuStringT<"pqSaga1">;
  static const ZdbSagaPhase	phases[];

  uint64_t	orderID = 0;

  template <bool Fwd> void insertPqSagaOrder(CompleteFn complete) {
    ++db()->runs;
	db()->orders->run(0,
	  [this, complete = ZuMv(complete)]() mutable {
	if constexpr (Fwd) {
	  ZdbRowRef<Order> row = new ZdbRow<Order>{db()->orders, 0};
	  this->insert(db()->orders, ZuMv(row), ZuMv(complete),
	  [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	    ++db()->inserts;
	    new (row->ptr()) Order{
	      "SAGA", orderID, "PQ", "saga", 0, Side::Buy, {100}, {7}};
	    complete(bool(row->commit()));
	  });
	} else {
	  this->template findDel<0>(db()->orders, 0, ZuFwdTuple("SAGA", orderID),
	    ZuMv(complete), [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	      if (db()->pauseReverse) {
		db()->pausedComplete = ZuMv(complete);
		db()->paused->post();
		return;
	      }
	      complete(bool(row->commit()));
	    });
	}
	});
  }

  template <bool Fwd> void updatePqSagaOrder(CompleteFn complete) {
	++db()->runs;
	db()->orders->run(0,
	  [this, complete = ZuMv(complete)]() mutable {
	this->template findUpd<0>(db()->orders, 0, ZuFwdTuple("SAGA", orderID),
	  ZuMv(complete), [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	    ++db()->updates;
	    if constexpr (Fwd)
	      ++row->data().qtys[0]; // UN replay must not increment this twice
	    else
	      --row->data().qtys[0];
	    if (db()->fault == Fault::NoCommit) { complete(false); return; }
	    complete(bool(row->commit()));
	  });
	});
  }

  void finish(CompleteFn complete) {
	++db()->runs;
	++db()->deletes;
	if (db()->paused) {
	  db()->pausedComplete = ZuMv(complete);
	  db()->paused->post();
	  return;
	}
	db()->items->run(1,
	  [this, complete = ZuMv(complete)]() mutable {
	  this->template findDel<0>(db()->items, 1, ZuFwdTuple("SAGA", orderID),
	  ZuMv(complete), [](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	    complete(bool(row->commit()));
	  });
	});
  }
  LiveSaga() = default;
  LiveSaga(uint64_t orderID_) : orderID{orderID_} { }
};

constexpr ZdbSagaPhase LiveSaga::phases[] = {
  ZdbSagaPhase(pq_saga_order, Insert, ZdbSagaBoth(insertPqSagaOrder)),
  ZdbSagaPhase(pq_saga_order, Update, ZdbSagaBoth(updatePqSagaOrder)),
  ZdbSagaPhase(pq_saga_item, Delete, ZdbSagaFn(finish))
};

ZfStruct(, (LiveSaga, FB),
  (orderID, (Ctor<0>),		UInt64));

struct BatchSaga : public ZmHeap<BatchSaga>, public ZdbSaga<BatchSaga, SagaDB> {
friend inline ZuStringT<"Zdb.Store.BatchSaga"> ZmHeapID(BatchSaga *);
friend Zfb::AsTable<"zdbtest.fbs.BatchSaga"> ZfbFmt(BatchSaga *);

  using Base = ZdbSaga<BatchSaga, SagaDB>;
  using Base::db;
  using Type = ZuStringT<"pqBatch1">;
  static const ZdbSagaPhase	phases[];
  ZtArray<uint64_t>	ids;
  uint32_t		failAt = UINT32_MAX;

  template <bool Fwd>
  bool begin(CompleteFn &complete) {
    db()->dirs.push(Fwd ? int(this->step() + 1) : -int(this->step() + 1));
    if constexpr (Fwd) {
      if (this->step() == failAt) { complete(false); return false; }
      if (!db()->holdIntent && hold(complete)) return false;
    }
    return true;
  }

  bool hold(CompleteFn &complete) {
    if (!db()->paused || this->step() != db()->pauseAt) return false;
    db()->pausedComplete = ZuMv(complete);
    db()->paused->post();
    return true;
  }

  template <bool Fwd> void insertPqSagaOrder(CompleteFn complete) {
    if (!begin<Fwd>(complete)) return;
    auto id = ids[this->iteration()];
    auto shard = ZdbShard(this->iteration() & 1);
    db()->orders->run(shard, [
      this, id, shard, complete = ZuMv(complete)]() mutable {
      if constexpr (Fwd) {
	ZdbRowRef<Order> row = new ZdbRow<Order>{db()->orders, shard};
	this->insert(db()->orders, ZuMv(row), ZuMv(complete),
	  [this, id](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	    ZtString name;
	    name << id;
	    new (row->ptr()) Order{
	      "BATCH", id, "BATCH", name, id, Side::Buy, {100}, {7}};
	    if (db()->holdIntent && hold(complete)) return;
	    complete(bool(row->commit()));
	  });
      } else {
	this->template findDel<0>(db()->orders, shard, ZuFwdTuple("BATCH", id),
	  ZuMv(complete), [](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	    complete(bool(row->commit()));
	  });
      }
    });
  }

  template <bool Fwd> void updatePqSagaOrder(CompleteFn complete) {
    if (!begin<Fwd>(complete)) return;
    auto id = ids[this->iteration()];
    auto shard = ZdbShard(this->iteration() & 1);
    db()->orders->run(shard, [
      this, id, shard, complete = ZuMv(complete)]() mutable {
      this->template findUpd<0>(db()->orders, shard, ZuFwdTuple("BATCH", id),
	ZuMv(complete), [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	  if (Fwd && db()->holdIntent && hold(complete)) return;
	  row->data().qtys[0] += Fwd ? 1 : -1;
	  complete(bool(row->commit()));
	});
    });
  }

  void finish(CompleteFn complete) {
    if (!begin<true>(complete)) return;
    db()->items->run(1, [this, complete = ZuMv(complete)]() mutable {
      this->template findDel<0>(db()->items, 1, ZuFwdTuple("BATCH", uint64_t(0)),
	ZuMv(complete), [this](ZdbRow<Order> *row, CompleteFn &&complete) mutable {
	  if (db()->holdIntent && hold(complete)) return;
	  complete(bool(row->commit()));
	});
    });
  }
  BatchSaga() = default;
  BatchSaga(ZtArray<uint64_t> ids_, uint32_t failAt_) :
    ids{ZuMv(ids_)}, failAt{failAt_} { }
};

constexpr ZdbSagaPhase BatchSaga::phases[] = {
  ZdbSagaRepeatPhase(pq_saga_order, Insert, saga.ids.length(), ZdbSagaBoth(insertPqSagaOrder)),
  ZdbSagaRepeatPhase(pq_saga_order, Update, saga.ids.length(), ZdbSagaBoth(updatePqSagaOrder)),
  ZdbSagaPhase(pq_saga_item, Delete, ZdbSagaFn(finish))
};

ZfStruct(, (BatchSaga, FB),
  (ids,		(Ctor<0>),	UInt64Vec),
  (failAt,	(Ctor<1>),	UInt32));

Zdb_::SagaDef liveSagaDef() {
  return LiveSaga::def();
}

Zdb_::SagaDef batchSagaDef() {
  return BatchSaga::def();
}

} // zdbtest

using DB = zdbtest::SagaDB;

namespace Mode { enum { Live, Reconnect, Crash, Replay, NoCommit }; }
enum { CrashStatus = 73 }; // distinguishes the deliberate cut from a failed child
enum { FailureStatus = 74 };

struct Options {
  bool	crash = false;
  bool	uncommitted = false;
};
ZfStruct(, (Options, CLI),
  (crash, (CLI::Flag<'c'>, CLI::Long<"crash">),			Bool),
  (uncommitted, (CLI::Flag<'u'>, CLI::Long<"uncommitted">),	Bool));

static ZuPtr<const ZfCf::AnyNode> config()
{
  ZmRef<ZfCf::Defines> defines = new ZfCf::Defines{};
  ZfCf::DefVal module;
  if (auto path = Zt::getpath("ZDB_MODULE")) module = path;
  defines->add(ZfCf::DefKey{"MODULE"}, ZuMv(module));
  defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{getenv("ZDB_CONNECT")});
  auto scan = ZfCf::scan(
    "thread: zdb, shards: 4, threads: [saga0, saga1, saga2, saga3],\n"
    "hostID: self, hosts: {self: {standalone: true}},\n"
    "store: {thread: store, replicated: true,\n"
    "  module: ${MODULE}, connect: ${CONNECT}},\n"
    "tables: {pq_saga_order: {cacheMode: All},\n"
    "  pq_saga_item: {cacheMode: All}},\n"
    "mx: {nThreads: 8, rxThread: rx, txThread: tx, threads: {\n"
    "  1: {name: rx, isolated: true},\n"
    "  2: {name: tx, isolated: true},\n"
    "  3: {name: zdb, isolated: true},\n"
    "  4: {name: store, isolated: true},\n"
    "  5: {name: saga0, isolated: true},\n"
    "  6: {name: saga1, isolated: true},\n"
    "  7: {name: saga2, isolated: true},\n"
    "  8: {name: saga3, isolated: true}}}\n", {}, ZuMv(defines));
  return ZuMv(scan.p<1>());
}

static bool erase(ZdbTable<zdbtest::Order> *table, ZdbShard shard)
{
  return ZmBlock<bool>{}([table, shard](auto wake) {
    table->run(shard, [table, shard, wake = ZuMv(wake)]() mutable {
      table->findDel<0>(shard, ZuFwdTuple("SAGA", uint64_t(1)),
	[wake = ZuMv(wake)](ZdbRow<zdbtest::Order> *row) mutable {
	  wake(!row || row->commit());
	});
    });
  });
}

static bool seed(ZdbTable<zdbtest::Order> *table)
{
  return ZmBlock<bool>{}([table](auto wake) {
    table->run(1, [table, wake = ZuMv(wake)]() mutable {
      ZdbRowRef<zdbtest::Order> row = new ZdbRow<zdbtest::Order>{table, 1};
      table->insert(row,
	[wake = ZuMv(wake)](ZdbRow<zdbtest::Order> *row) mutable {
	  if (!row) { wake(false); return; }
	  new (row->ptr()) zdbtest::Order{
	    "SAGA", 1, "PQ", "saga", 0, zdbtest::Side::Buy, {100}, {1}};
	  wake(row->commit());
	});
    });
  });
}

static void exercise(unsigned mode)
{
  ZuTestScopeRT(exercise);
  auto cf = config();
  auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
  ZuPtr<ZiMultiplex> previousMx;
  ZuPtr<ZiMultiplex> mx = new ZiMultiplex{
    ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<DB> db = new DB{};
  db->init(ZdbCf{cf}, mx, {});
  auto orders = db->initTable<zdbtest::Order>("pq_saga_order");
  auto items = db->initTable<zdbtest::Order>("pq_saga_item");
  ZmRef<zdbtest::SagaDB> context = db;
  context->orders = orders;
  context->items = items;
  auto contextPtr = context.ptr();
  db->sagas({zdbtest::liveSagaDef(), zdbtest::batchSagaDef()});
  ZuCheckRT(mx->start());
  bool started = db->start();
  ZuCheckRT(started);
  if (!started) {
    orders = {}; items = {};
    ZuCheckRT(mx->stop());
    db->final();
    return;
  }

  ZmSemaphore paused;
  ZmSemaphore done;
  if (mode != Mode::Replay) {
    // Remove only this fixture's rows; repeated test runs share the test DB.
    ZuCheckRT(erase(orders, 0));
    ZuCheckRT(erase(items, 1));
    ZuCheckRT(seed(items));
    contextPtr->paused = mode != Mode::Live ? &paused : nullptr;
    contextPtr->done = &done;
    contextPtr->fault =
      mode == Mode::NoCommit || mode == Mode::Crash ?
      zdbtest::Fault::NoCommit : zdbtest::Fault::None;
    contextPtr->pauseReverse = mode == Mode::Crash;
    ZmRef<ZdbAnySaga> saga = new zdbtest::LiveSaga{1};
    bool admitted = ZmBlock<bool>{}([
      db = db.ptr(), saga = ZuMv(saga), context = contextPtr
    ](auto wake) mutable {
      // The main row belongs to neither of the target shards (0 and 1).
      db->saga(2, 1, ZuMv(saga),
	[wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
	[context](bool ok) {
	  if (!ok) ++context->errors;
	  if (context->done) context->done->post();
	});
    });
    ZuCheckRT(admitted);
    if (mode != Mode::Live) {
      if (mode == Mode::NoCommit) {
	done.wait();
	bool stopped = db->stop();
	_Exit(stopped && contextPtr->errors == 1 && contextPtr->runs == 3 &&
	  contextPtr->inserts == 1 &&
	  contextPtr->updates == 1 ? FailureStatus : 1);
      }
      paused.wait();
      ZuCheckRT(contextPtr->inserts == 1);
      ZuCheckRT(contextPtr->updates == 1);
      if (mode == Mode::Crash) {
	// A backend SELECT establishes this exact durable cut. Do not call
	// stop/final or run destructors: all DB state is lost with the process.
	bool durable = ZmBlock<bool>{}([table = orders.ptr()](auto wake) {
	  table->selectRows<0>({}, 1,
	    [durable = false, wake = ZuMv(wake)](auto result, unsigned) mutable {
	      using Tuple = ZdbTable<zdbtest::Order>::Tuple;
	      if (result.template is<Tuple>()) {
		auto &row = result.template p<Tuple>();
		durable = row.template p<1>() == 1 &&
		  row.template p<7>().length() == 1 && row.template p<7>()[0] == 7;
	      } else wake(durable);
	    });
	});
	_Exit(admitted && durable && contextPtr->runs == 3 &&
	  contextPtr->inserts == 1 &&
	  contextPtr->updates == 1 ? CrashStatus : 1);
      }
      db->run([db = db.ptr(), context = contextPtr]() {
	db->fail();
	context->pausedComplete(false);
      });
      // This intentionally interrupted saga is preserved; stop flushes the
      // driver before a fresh connection reopens it. This is not a hard-crash test.
      ZuCheckRT(db->stop());
      orders = {}; items = {};
      ZuCheckRT(mx->stop());
      db->final();
      db = new zdbtest::SagaDB{};
      previousMx = ZuMv(mx);
      mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};
      db->init(ZdbCf{cf}, mx, {});
      orders = db->initTable<zdbtest::Order>("pq_saga_order");
      items = db->initTable<zdbtest::Order>("pq_saga_item");
      context = db;
      context->orders = orders;
      context->items = items;
      context->done = &done;
      contextPtr = context.ptr();
      db->sagas({zdbtest::liveSagaDef(), zdbtest::batchSagaDef()});
      ZuCheckRT(mx->start());
      started = db->start();
      ZuCheckRT(started);
      if (!started) {
	orders = {}; items = {};
	ZuCheckRT(mx->stop());
	db->final();
	return;
      }
    }
    // A reconstructed saga has no callback from the old live submission.
    // start() has already waited for replay and activation in reconnect mode.
    if (mode != Mode::Reconnect) done.wait();
  }
  const bool replay = mode == Mode::Replay;
  // The crash leaves the rollback intent just before the reverse insert.
  ZuCheckRT(contextPtr->runs == (replay ? 1U : 3U));
  ZuCheckRT(contextPtr->inserts == unsigned(mode == Mode::Live));
  ZuCheckRT(contextPtr->updates == unsigned(mode == Mode::Live));
  ZuCheckRT(contextPtr->deletes == unsigned(!replay));

  bool orderOK = ZmBlock<bool>{}([table = orders.ptr(), replay](auto wake) {
    table->run(0, [table, replay, wake = ZuMv(wake)]() mutable {
      table->find<0>(0, ZuFwdTuple("SAGA", uint64_t(1)),
	[replay, wake = ZuMv(wake)](ZdbRowRef<zdbtest::Order> row) mutable {
	  wake(replay ? !row : row && row->data().qtys[0] == 8);
	});
    });
  });
  ZuCheckRT(orderOK);
  if (replay) {
    bool itemOK = ZmBlock<bool>{}([table = items.ptr()](auto wake) {
      table->run(1, [table, wake = ZuMv(wake)]() mutable {
	table->find<0>(1, ZuFwdTuple("SAGA", uint64_t(1)),
	  [wake = ZuMv(wake)](ZdbRowRef<zdbtest::Order> row) mutable {
	    wake(row && row->data().qtys[0] == 1);
	  });
      });
    });
    ZuCheckRT(itemOK);
  }
  bool clean = ZmBlock<bool>{}([db = db.ptr(), replay](auto wake) {
    db->run([db, replay, wake = ZuMv(wake)]() mutable {
      wake(db->table("saga")->count() == 0 &&
	db->table("saga_step")->count() == 0 &&
	db->table("pq_saga_item")->count() == unsigned(replay));
    });
  });
  ZuCheckRT(clean);
  ZuCheckRT(db->stop());
  orders = {}; items = {};
  ZuCheckRT(mx->stop());
  db->final();
  db = {};
}

static void batches(
    unsigned count, bool recover, bool fail = false, bool expired = false)
{
  ZuTestScopeRT(batches);
  auto cf = config();
  auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
  auto cuts = recover ? (fail ? 2 : 2 * (2 * count + 1)) : 1;
  for (unsigned cut = 0; cut < cuts; ++cut) {
    ZuPtr<ZiMultiplex> mx, previousMx;
    ZmRef<DB> db;
    ZdbTblRef<zdbtest::Order> orders, items;
    ZmRef<zdbtest::SagaDB> context;
    auto start = [&db, &orders, &items, &context, &cf, &cfFields, &mx, &previousMx]() {
      previousMx = ZuMv(mx);
      mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};
      db = new DB{};
      db->init(ZdbCf{cf}, mx, {});
      orders = db->initTable<zdbtest::Order>("pq_saga_order");
      items = db->initTable<zdbtest::Order>("pq_saga_item");
      context = db;
      context->orders = orders;
      context->items = items;
      db->sagas({zdbtest::liveSagaDef(), zdbtest::batchSagaDef()});
      return mx->start() && db->start();
    };
    auto stop = [&db, &orders, &items, &context, &mx]() {
      bool ok = db->stop(); // drains PostgreSQL and shard callbacks
      orders = {}; items = {}; context = {};
      ZuCheckRT(mx->stop());
      db->final();
      return ok;
    };
    ZuCheckRT(start());
    ZuCheckRT(ZmBlock<bool>{}([items = items.ptr()](auto wake) {
      items->run(1, [items, wake = ZuMv(wake)]() mutable {
	ZdbRowRef<zdbtest::Order> row = new ZdbRow<zdbtest::Order>{items, 1};
	items->insert(row, [wake = ZuMv(wake)](ZdbRow<zdbtest::Order> *row) mutable {
	  if (!row) { wake(false); return; }
	  new (row->ptr()) zdbtest::Order{
	    "BATCH", 0, "BATCH", "marker", 0, zdbtest::Side::Buy, {100}, {1}};
	  wake(bool(row->commit()));
	});
      });
    }));
    ZtArray<uint64_t> ids;
    for (unsigned i = 0; i < count; ++i) ids.push(100 + i);
    // Each crash or recovery cut starts with a fresh saga.
    ZmRef<ZdbAnySaga> saga = new zdbtest::BatchSaga{ // @z{suppress: allocation_in_loop}
      ZuMv(ids), fail ? count + 1 : UINT32_MAX};
    ZuCheckRT(saga->nSteps() == 2 * count + 1);
    ZmSemaphore submitted, done, paused;
    bool admitted = false, outcome = true;
    if (recover) {
      context->paused = &paused;
      context->pauseAt = fail ? count : cut / 2;
      context->holdIntent = cut & 1;
    }
    ZuCheckRT(db->saga(2, 400 + cut, ZuMv(saga),
      [&admitted, &submitted](bool ok) { admitted = ok; submitted.post(); },
      [&outcome, &done](bool ok) { outcome = ok; done.post(); },
      expired ? ZuTime{0} : ZuTime{}));
    submitted.wait();
    ZuCheckRT(admitted);
    if (recover) {
      paused.wait();
      db->run([db = db.ptr(), context = context.ptr()]() {
	db->fail();
	context->pausedComplete(false);
      });
      ZuCheckRT(stop());
          ZuCheckRT(start());
      // Recovered work has no callback from the interrupted live instance.
    } else {
      done.wait();
      ZuCheckRT(outcome == !fail);
    }
    if (expired) {
      auto reverses = cut / 2;
      ZuCheckRT(context->dirs.length() == reverses);
      for (unsigned i = 0; i < reverses; ++i)
	ZuCheckRT(context->dirs[i] == -int(reverses - i));
    } else {
      auto forwards = fail ? count + 2 : 2 * count + 1;
      auto reverses = fail ? count + 1 : 0;
      ZuCheckRT(context->dirs.length() == forwards + reverses);
      for (unsigned i = 0; i < forwards; ++i)
	ZuCheckRT(context->dirs[i] == int(i + 1));
      for (unsigned i = 0; i < reverses; ++i)
	ZuCheckRT(context->dirs[forwards + i] == -int(reverses - i));
    }
    for (unsigned i = 0; i < count; ++i) {
      ZuCheckRT(ZmBlock<bool>{}([
	orders = orders.ptr(), id = uint64_t(100 + i),
	shard = ZdbShard(i & 1), fail, expired
      ](auto wake) {
	orders->run(shard, [
	  orders, id, shard, fail, expired, wake = ZuMv(wake)]() mutable {
	  orders->find<0>(shard, ZuFwdTuple("BATCH", id), [
	    orders, id, shard, fail, expired, wake = ZuMv(wake)
	  ](ZdbRowRef<zdbtest::Order> row) mutable {
	    bool valid = fail || expired ? !row :
	      row && row->data().qtys[0] == 8;
	    orders->findDel<0>(shard, ZuFwdTuple("BATCH", id),
	      [valid, wake = ZuMv(wake)](ZdbRow<zdbtest::Order> *row) mutable {
		wake(valid && (!row || row->commit()));
	      });
	  });
	});
      }));
    }
    ZuCheckRT(ZmBlock<bool>{}([items = items.ptr(), fail, expired](auto wake) {
      items->run(1, [items, fail, expired, wake = ZuMv(wake)]() mutable {
	items->findDel<0>(1, ZuFwdTuple("BATCH", uint64_t(0)),
	  [fail, expired, wake = ZuMv(wake)](
	      ZdbRow<zdbtest::Order> *row) mutable {
	    bool valid = bool(row) == (fail || expired);
	    wake(valid && (!row || row->commit()));
	  });
      });
    }));
    ZuCheckRT(ZmBlock<bool>{}([db = db.ptr()](auto wake) {
      db->run([db, wake = ZuMv(wake)]() mutable {
	wake(!db->table("saga")->count() && !db->table("saga_step")->count());
      });
    }));
    ZuCheckRT(stop());
  }
}

static Zdb_::OpenResult open(
    Zi::IOBufAllocator *allocator, Zdb_::Store *store, bool internal, Zdb_::IDString id,
        Zdb_::Schema schema)
{
  using namespace Zdb_;
  using zdbtest::Order;
  return ZmBlock<OpenResult>{}([store, allocator, internal, id = ZuMv(id),
    schema](auto wake) mutable {
    store->open(internal, ZuMv(id), ZfVFields<Order>(), ZfVKeyFields<Order>(),
      schema, appBufAllocFn(allocator),
      [wake = ZuMv(wake)](OpenResult result) mutable {
	if (result.is<ZeException>())
	  ZiLogEvent(ZuMv(result).p<ZeException>());
	wake(ZuMv(result));
      });
  });
}

static void close(Zdb_::StoreTbl *table)
{
  ZmBlock<>{}([table](auto wake) {
    table->close([wake = ZuMv(wake)]() mutable { wake(); });
  });
}

static bool write(
  Zi::IOBufAllocator *allocator, Zdb_::OpenData &state, ZuCSpan id,
  int vn, int qty, ZdbShard shard = 0, ZdbUN un = ZdbNullUN())
{
  using namespace Zdb_;
  using zdbtest::Order;
  if (un == nullUN()) un = state.un[shard] == nullUN() ? 0 : state.un[shard] + 1;
  SN sn = state.sn + 1;
  Order row{"NS", uint64_t(shard) + 1, "NS", "probe", 0, zdbtest::Side::Buy, {100}, {qty}};
  Builder fbb{allocator->allocBuf()};
  auto nested = fbb.startNested();
  auto data = fbb.endNested(nested, Zfb::save(fbb, row));
  fbb.finish(saveMsg(fbb, saveRecord(fbb, id, un, sn, vn, shard, data),
    Msg::Tag::Replication));
  bool ok = ZmBlock<bool>{}([table = state.storeTbl, buf = saveHdr(fbb)](auto wake) mutable {
    table->write(ZuMv(buf),
      [wake = ZuMv(wake)](ZmRef<IOBuf>, CommitResult result) mutable {
	wake(result.is<void>());
      });
  });
  if (ok) { state.un[shard] = un; state.sn = sn; }
  return ok;
}

static int read(Zi::IOBufAllocator *allocator, Zdb_::StoreTbl *table, ZdbShard shard = 0)
{
  using namespace Zdb_;
  using zdbtest::Order;
  Table<Order>::Key<0> key{"NS", uint64_t(shard) + 1};
  Builder fbb{allocator->allocBuf()};
  fbb.finish(Zfb::save(fbb, key));
  return ZmBlock<int>{}([table, buf = fbb.buf()](auto wake) mutable {
    table->find(0, ZuMv(buf), [wake = ZuMv(wake)](RowResult result) mutable {
      if (result.is<void>()) { wake(-1); return; }
      if (!result.is<RowData>()) { wake(-2); return; }
      auto buf = ZuMv(result).p<RowData>().buf;
      auto rec = record(msg(buf->hdr()));
      if (!rec) { wake(-2); return; }
      auto bytes = rec.get<Msg::ZfField(Record, data)>();
      if (!Zfb::verify<Order>(bytes)) { wake(-2); return; }
      auto row = Zfb::load<Order>(bytes);
      wake(row.qtys.length() == 1 ? row.qtys[0] : -2);
    });
  });
}

static void namespaces(bool maxID)
{
  ZuTestScopeRT(namespaces);
  using namespace Zdb_;
  IDString id{"saga_ns"};
  if (maxID)
    while (id.length() < IDSize_ - 1) id << 'n';
  auto cf = config();
  auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
  ZuPtr<ZiMultiplex> previousMx;
  ZuPtr<ZiMultiplex> mx = new ZiMultiplex{
    ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<Zdb> db = new Zdb{};
  db->init(ZdbCf{cf}, mx, {});
  auto orders = db->initTable<zdbtest::Order>("pq_saga_order");
  ZuCheckRT(mx->start());
  bool started = db->start();
  ZuCheckRT(started);
  if (!started) {
    orders = {};
    ZuCheckRT(mx->stop());
    db->final();
    db = {};
    return;
  }
  SchemaBuf appSchema = SchemaBuf(Zfb::SchemaOut::Schema<zdbtest::Order>::Size);
  SchemaBuf internalSchema = SchemaBuf(Zfb::SchemaOut::Schema<zdbtest::Order>::Size);
  Zfb::saveSchema<zdbtest::Order>(appSchema);
  Zfb::saveSchema<zdbtest::Order>(internalSchema);
  auto app = open(orders->appAllocator(), db->store(), false, id,
      Schema::from<zdbtest::Order>(appSchema));
  auto internal = open(orders->appAllocator(), db->store(), true, id,
      Schema::from<zdbtest::Order>(internalSchema));
  bool opened = app.is<OpenData>() && internal.is<OpenData>();
  ZuCheckRT(opened);
  if (opened) {
    auto &a = app.p<OpenData>();
    auto &b = internal.p<OpenData>();
    ZuCheckRT(a.storeTbl != b.storeTbl);
    // Clean this fixture's keys if an earlier failed run left them behind.
    if (read(orders->appAllocator(), a.storeTbl) >= 0)
      ZuCheckRT(write(orders->appAllocator(), a, id, -1, 0));
    if (read(orders->appAllocator(), a.storeTbl, 1) >= 0)
      ZuCheckRT(write(orders->appAllocator(), a, id, -1, 0, 1));
    if (b.count) ZuCheckRT(write(orders->appAllocator(), b, id, -1, 0));
    ZuCheckRT(write(orders->appAllocator(), a, id, 0, 11));
    ZuCheckRT(write(orders->appAllocator(), b, id, 0, 22));
    ZuCheckRT(read(orders->appAllocator(), a.storeTbl) == 11 && read(orders->appAllocator(),
        b.storeTbl) == 22);
    ZuCheckRT(write(orders->appAllocator(), a, id, 1, 12));
    ZuCheckRT(write(orders->appAllocator(), b, id, 1, 23));
    UN sharedUN = a.un[0] + 1;
    if (a.un[1] != nullUN() && a.un[1] >= sharedUN) sharedUN = a.un[1] + 1;
    ZuCheckRT(write(orders->appAllocator(), a, id, 2, 13, 0, sharedUN));
    SN shardZeroSN = a.sn;
    ZuCheckRT(write(orders->appAllocator(), a, id, 0, 14, 1, sharedUN));
    ZuCheckRT(a.sn > shardZeroSN, log_("same UN across shards with distinct SNs"));
    ZuCheckRT(read(orders->appAllocator(), a.storeTbl) == 13 && read(orders->appAllocator(),
        b.storeTbl) == 23);
    close(a.storeTbl);
    close(b.storeTbl);
    auto app2 = open(orders->appAllocator(), db->store(), false, id,
        Schema::from<zdbtest::Order>(appSchema));
    auto internal2 = open(orders->appAllocator(), db->store(), true, id,
        Schema::from<zdbtest::Order>(internalSchema));
    bool reopened = app2.is<OpenData>() && internal2.is<OpenData>();
    ZuCheckRT(reopened);
    if (reopened) {
      auto &a2 = app2.p<OpenData>();
      auto &b2 = internal2.p<OpenData>();
      ZuCheckRT(a2.count == 2 && a2.un[0] == sharedUN && a2.un[1] == sharedUN &&
        a2.un[2] == nullUN() && a2.sn == a.sn);
      ZuCheckRT(b2.count == 1 && b2.un[0] == b.un[0] && b2.sn == b.sn);
      ZuCheckRT(read(orders->appAllocator(), a2.storeTbl) == 13 && read(orders->appAllocator(),
          b2.storeTbl) == 23);
      ZuCheckRT(read(orders->appAllocator(), a2.storeTbl, 1) == 14);
      ZuCheckRT(write(orders->appAllocator(), a2, id, -3, 0));
      ZuCheckRT(write(orders->appAllocator(), a2, id, -1, 0, 1));
      ZuCheckRT(write(orders->appAllocator(), b2, id, -2, 0));
      ZuCheckRT(read(orders->appAllocator(), a2.storeTbl) == -1 && read(orders->appAllocator(),
          b2.storeTbl) == -1);
      close(a2.storeTbl);
      close(b2.storeTbl);
      // Reconnect with retained handles, then repeat with an entirely new store.
      for (unsigned restart = 0; restart < 2; ++restart) {
	ZuCheckRT(db->stop());
	if (restart) {
	  orders = {};
	  ZuCheckRT(mx->stop());
	  db->final();
	  previousMx = ZuMv(mx);
	  mx = new ZiMultiplex{ // @z{suppress: allocation_in_loop}
	    ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};
	  db->init(ZdbCf{cf}, mx, {});
	  orders = db->initTable<zdbtest::Order>("pq_saga_order");
	  ZuCheckRT(mx->start());
	}
	bool started = db->start();
	ZuCheckRT(started);
	if (!started) break;
	auto app3 = open(orders->appAllocator(), db->store(), false, id,
	    Schema::from<zdbtest::Order>(appSchema));
	auto internal3 = open(orders->appAllocator(), db->store(), true, id,
	  Schema::from<zdbtest::Order>(internalSchema));
	bool deleted = app3.is<OpenData>() && internal3.is<OpenData>();
	ZuCheckRT(deleted);
	if (deleted) {
	  auto &a3 = app3.p<OpenData>();
	  auto &b3 = internal3.p<OpenData>();
	  // With no rows left, only MRD can restore these positions.
	  ZuCheckRT(a3.count == 0 && a3.un[0] == a2.un[0] && a3.un[1] == a2.un[1] &&
	    a3.un[2] == nullUN() && a3.sn == a2.sn);
	  ZuCheckRT(b3.count == 0 && b3.un[0] == b2.un[0] && b3.sn == b2.sn);
	}
	if (app3.is<OpenData>()) close(app3.p<OpenData>().storeTbl);
	if (internal3.is<OpenData>()) close(internal3.p<OpenData>().storeTbl);
      }
    } else {
      if (app2.is<OpenData>()) close(app2.p<OpenData>().storeTbl);
      if (internal2.is<OpenData>()) close(internal2.p<OpenData>().storeTbl);
    }
  } else {
    if (app.is<OpenData>()) close(app.p<OpenData>().storeTbl);
    if (internal.is<OpenData>()) close(internal.p<OpenData>().storeTbl);
  }
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx->stop());
  db->final();
  db = {};
}

static int child(const char *self, const char *option)
{
#ifndef _WIN32
  pid_t pid = fork();
  if (pid < 0) return -1;
  if (!pid) {
    // Keep child TAP out of the parent's TAP stream. After fork, only use
    // async-signal-safe operations until exec replaces the threaded process.
    int fd = ::open("/dev/null", O_WRONLY);
    if (fd < 0 || ::dup2(fd, STDOUT_FILENO) < 0) _exit(126);
    if (fd != STDOUT_FILENO) ::close(fd);
    execl(self, self, option, static_cast<char *>(nullptr));
    _exit(127);
  }
  int status;
  pid_t result;
  do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
  if (result != pid) return -1;
  if (WIFSIGNALED(status)) return -WTERMSIG(status);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#else
  ZtString<> command;
  ZfCLI::CmdQuote::quote(command, self);
  command << ' ' << option;
  STARTUPINFOA start{};
  start.cb = sizeof(start);
  start.dwFlags = STARTF_USESTDHANDLES;
  SECURITY_ATTRIBUTES attrs{sizeof(attrs), nullptr, TRUE};
  HANDLE discard = CreateFileA("NUL", GENERIC_WRITE,
    FILE_SHARE_READ | FILE_SHARE_WRITE, &attrs, OPEN_EXISTING, 0, nullptr);
  if (discard == INVALID_HANDLE_VALUE) return -1;
  ZuGuard closeOutput{[discard] { CloseHandle(discard); }};
  start.hStdOutput = discard;
  start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION process{};
  if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0,
      nullptr, nullptr, &start, &process)) return -1;
  DWORD status = DWORD(-1);
  if (WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0)
    GetExitCodeProcess(process.hProcess, &status);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return int(status);
#endif
}

static void crash(const char *self)
{
  ZuTestScopeRT(crash);
  bool cut = child(self, "--crash") == CrashStatus;
  ZuCheckRT(cut);
  if (cut) ZuTestCallRT(exercise, Mode::Replay);
}

static void failure(const char *self, const char *option)
{
  ZuTestScopeRT(failure);
  bool failed = child(self, option) == FailureStatus;
  ZuCheckRT(failed);
  if (failed) ZuTestCallRT(exercise, Mode::Live);
}

static void repairColumns(bool fail, bool restart = false)
{
  ZuTestScopeRT(repairColumns);
  auto cf = config();
  auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
  ZuTestCallRT(zdbtest::repairSaga, cf.ptr(), cfFields.mx.p<const ZfCf::AnyNode *>(),
    ZmRef<Zdb_::Store>{}, fail, ZdbShard{2}, !restart, restart);
}

int main(int argc, char **argv)
{
  Options options;
  if (ZfCLI::load(options, argc, argv) != 1) return 1;
  if (auto connect = ::getenv("ZDB_CONNECT"); !connect || !*connect) {
    std::cout << "1..0 # SKIP ZDB_CONNECT is required\n";
    return 0;
  }
  bool childMode = options.crash || options.uncommitted;
  ZiTest::init("zdbpqsagatest");
  ZiLog::start();
  if (childMode) {
    ZuTestMain();
    ZuTestCall(exercise, options.crash ? Mode::Crash : Mode::NoCommit);
    ZiLog::stop();
    return 1; // a successful cut never returns
  }
  ZuTestMain();
  ZuTestCall(repairColumns, false);
  ZuTestCall(repairColumns, true);
  ZuTestCall(repairColumns, false, true);
  ZuTestCall(repairColumns, true, true);
  ZuTestCall(namespaces, false);
  ZuTestCall(namespaces, true);
  ZuTestCall(exercise, Mode::Live);
  ZuTestCall(exercise, Mode::Reconnect);
  ZuTestCall(crash, argv[0]);
  ZuTestCall(failure, argv[0], "--uncommitted");
  ZuTestCall(batches, 0, false);
  ZuTestCall(batches, 3, false);
  ZuTestCall(batches, 3, false, true);
  ZuTestCall(batches, 3, true);
  ZuTestCall(batches, 3, true, true);
  ZuTestCall(batches, 3, true, false, true);
  ZiLog::stop();
}

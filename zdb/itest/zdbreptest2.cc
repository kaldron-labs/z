//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <limits.h>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmHash.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>

#include <zof/ZiLog.hh>

#include "ZiTestResidue.hh"

#include <zof/ZfCf.hh>

#include "../../zdb/test/ZdbTestCf.hh"
#include <zof/ZiMxConfig.hh>

#include <zof/Zdb.hh>

#include "ZdbMockStore.hh"
#include "ZdbTest.hh"

using namespace zdbtest;
using namespace ZuTestUtil;

// mock data stores
ZmRef<zdbtest::Store> store[2];

// databases
ZmRef<Zdb> db[2];

// tables
ZmRef<ZdbTable<Order>> orders[2];

// multiplexer
ZuPtr<ZiMultiplex> mx;

ZmSemaphore done;

void sigint()
{
  // Cancellation must not satisfy a database operation's completion wait.
  Zm::exit(1);
}

ZuPtr<const ZfCf::AnyNode> inlineCf(ZuCSpan s)
{
  auto scan = ZfCf::scan(s);
  return ZuMv(scan.p<1>());
}

void gtfo()
{
  if (mx) mx->stop();
  ZiLog::stop();
  Zm::exit(1);
}

static void run()
{
  ZuTestScope(run);
  ZuPtr<const ZfCf::AnyNode> cf;

  try {
    cf = inlineCf(
      "thread: zdb,\n"
      "store: {thread: zdb_mem},\n"
      "hostID: 0,\n"
      "hosts: {\n"
      "  0: {priority: 100, ip: 127.0.0.1, port: 9943},\n"
      "  1: {priority: 80, ip: 127.0.0.1, port: 9944}\n"
      "},\n"
      "tables: {order: {}},\n"
      "debug: true,\n"
      "mx: {\n"
      "  nThreads: 4,\n"
      "  threads: {\n"
      "    1: {name: rx, isolated: true},\n"
      "    2: {name: tx, isolated: true},\n"
      "    3: {name: zdb, isolated: true},\n"
      "    4: {name: zdb_mem, isolated: true}\n"
      "  },\n"
      "  rxThread: rx,\n"
      "  txThread: tx\n"
      "}\n"
    );

  } catch (const ZeException &e) {
    std::cerr << e << '\n' << std::flush;
    Zm::exit(1);
  } catch (const ZeError &e) {
    std::cerr << e << '\n' << std::flush;
    Zm::exit(1);
  } catch (...) {
    Zm::exit(1);
  }

  ZiTestResidue::init("zdbreptest2");
  ZiLog::init("zdbreptest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  try {
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};


    // Each fixture host starts its own DB and store.
    for (unsigned i = 0; i < 2; i++) {
      store[i] = new zdbtest::Store(); // @z{suppress: allocation_in_loop}
      db[i] = new Zdb(); // @z{suppress: allocation_in_loop}

      ZdbCf dbCf{cf};

      dbCf.hostID = (ZuCArray<16>{} << i);

      db[i]->init(ZuMv(dbCf), mx, ZdbHandler{
	.upFn = [](Zdb *db_, ZdbHost *host) {
	  ZiLOG(Info, "zdbreptest2", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	    s << "ACTIVE (was " << id << ')';
	  }));
	  if (db_ == db[1]) done.post();
	},
	.downFn = [](Zdb *, bool) { ZiLOG(Info, "zdbreptest2", "INACTIVE"); }
      }, store[i]);

      orders[i] = db[i]->initTable<Order>("order"); // might throw
    }

    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdbreptest2", "multiplexer start failed");
    auto ok = ZmBlock<unsigned>{}(2, [](unsigned i, auto wake) {
      db[i]->start([wake = ZuMv(wake)](bool started) mutable { wake(unsigned(started)); });
    }, [](unsigned &count, unsigned started) { count += started; });

    if (ok >= 2) {
      ZmAssert(db[0]->active());
      ZmAssert(!db[1]->active());

      orders[0]->writeCache(true); // change to false to cause find() to fail

      store[0]->deferWork(true);
      store[0]->deferCallbacks(true);

      auto id = ZmBlock<uint64_t>{}([](auto wake) {
	orders[0]->run(0, [wake = ZuMv(wake)]() mutable {
	  uint64_t id = 0;
	  ZdbRowRef<Order> o = new ZdbRow<Order>{orders[0], 0};
	  orders[0]->insert(o, [](ZdbRow<Order> *o) {
	    if (ZuUnlikely(!o)) return;
	    new (o->ptr())
	      Order{"IBM", 0, "FIX0", "order0", 0, Side::Buy, {100}, {100}};
	    o->commit();
	  });
	  o = new ZdbRow<Order>{orders[0], 0};
	  orders[0]->insert(o, [&id](ZdbRow<Order> *o) {
	    if (ZuUnlikely(!o)) return;
	    new (o->ptr())
	      Order{"IBM", 1, "FIX0", "order1", 2, Side::Buy, {100}, {100}};
	    id = o->data().orderID;
	    ZiLOG(Info, "zdbreptest2", ([id](auto &s) { s << "orderID=" << id; }));
	    o->commit();
	  });
	  o = new ZdbRow<Order>{orders[0], 0};
	  orders[0]->insert(o, [](ZdbRow<Order> *o) {
	    if (ZuUnlikely(!o)) return;
	    new (o->ptr())
	      Order{"IBM", 2, "FIX0", "order2", 4, Side::Buy, {100}, {100}};
	    o->commit();
	  });
	  wake(id);
	});
      });

      orders[0]->selectKeys<2>(ZuFwdTuple("FIX0"), 1, [](auto max, unsigned) {
	using Key = ZuStructKeyT<Order, 2>;
	if (max.template is<Key>())
	  ZiLOG(Info, "zdbreptest2", ([max = ZuMv(max)](auto &s) {
	    s << "#1 maximum(FIX0): " << max.template p<Key>();
	  }));
	else {
	  ZiLOG(Info, "zdbreptest2", ([max = ZuMv(max)](auto &s) {
	    s << "#1 maximum(FIX0): EOR";
	  }));
	  done.post(); // first select completed
	}
      });

      store[0]->performWork();
      store[0]->performCallbacks();

      done.wait(); // first select completed

      orders[0]->run(0, [id] {
	orders[0]->find<0>(0, ZuFwdTuple("IBM", id),
	  [id](ZmRef<ZdbRow<Order>> o) {
	    if (!o)
	      ZiLOG(Info, "zdbreptest2", ([id](auto &s) {
		s << "find(IBM, " << id << "): (null)";
	      }));
	    else
	      ZiLOG(Info, "zdbreptest2", ([id, o = ZuMv(o)](auto &s) {
		s << "find(IBM, " << id << "): " << o->data();
	      }));
	    done.post(); // #3
	  });
      });
      ZmBlock<>{}([](auto wake) {
	orders[0]->run(0, [wake = ZuMv(wake)]() mutable { wake(); });
      });

      orders[0]->selectKeys<2>(ZuFwdTuple("FIX0"), 1,
	[](auto max, unsigned) {
	  using Key = ZuStructKeyT<Order, 2>;
	  if (max.template is<Key>())
	    ZiLOG(Info, "zdbreptest2", ([max = ZuMv(max)](auto &s) {
	      s << "#2 maximum(FIX0): " << max.template p<Key>();
	    }));
	  else {
	    ZiLOG(Info, "zdbreptest2", ([max = ZuMv(max)](auto &s) {
	      s << "#2 maximum(FIX0): EOR";
	    }));
	    done.post(); // #4
	  }
	});

      store[0]->performWork();
      store[0]->deferWork(false);
      store[0]->performCallbacks();
      store[0]->deferCallbacks(false);

      done.wait(); // #3
      done.wait(); // #4

      ZiLOG(Debug, "zdbreptest2", "ENV 0 STOPPING");

      db[0]->stop();

      ZiLOG(Debug, "zdbreptest2", "ENV 0 STOPPED");

      done.wait(); // wait for db[1] to become active

      orders[1]->run(0, [id] {
	orders[1]->find<0>(0, ZuFwdTuple("IBM", id),
	  [id](ZmRef<ZdbRow<Order>> o) {
	    if (!o)
	      ZiLOG(Info, "zdbreptest2", ([id](auto &s) {
		s << "find(IBM, " << id << "): (null)";
	      }));
	    else
	      ZiLOG(Info, "zdbreptest2", ([id, o = ZuMv(o)](auto &s) {
		s << "find(IBM, " << id << "): " << o->data();
	      }));
	    done.post(); // #5
	  });
      });
      done.wait(); // #5

      orders[1]->selectKeys<2>(ZuFwdTuple("FIX0"), 1, [](auto max, unsigned) {
	using Key = ZuStructKeyT<Order, 2>;
	if (max.template is<Key>())
	  ZiLOG(Info, "zdbreptest2", ([max = ZuMv(max)](auto &s) {
	    s << "#3 maximum(FIX0): " << max.template p<Key>();
	  }));
	else {
	  ZiLOG(Info, "zdbreptest2", ([max = ZuMv(max)](auto &s) {
	    s << "#3 maximum(FIX0): EOR";
	  }));
	  done.post(); // #6
	}
      });
      done.wait(); // #6
    }

    for (unsigned i = 0; i < 2; i++)
      db[i]->stop();

    // ZiLOG(Debug, "zdbreptest2", (ZeString{} << '\n' << Ztc::hashCSV()));

    for (unsigned i = 0; i < 2; i++) {
      orders[i] = {};
      db[i]->final(); // calls Store::final()
      db[i] = {};
      store[i] = {};
    }
    ZuCHECK(mx->running(), "DB/table allocator owners retire before multiplexer stop");
    mx->stop();

  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
    gtfo();
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "zdbreptest2", e.message());
    gtfo();
  } catch (...) {
    ZiLOG(Fatal, "zdbreptest2", "unknown exception");
    gtfo();
  }

  mx = {};

  ZiLog::stop();

  ZuCHECK(true, "replication restart lifecycle");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(run);
  return 0;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>
#include <atomic>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/Zfb.hh>

#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfStore.hh>

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

static ZmAtomic<const char *> failure{};
static ZmAtomic<unsigned> completed{0};

// Worker callbacks record failures for the main thread to report in TAP.
#define ZdfTestCheck(x) do { if (!(x)) failure = #x; } while (0)

// database
ZmRef<Zdb> db;

// dataframe store
ZuPtr<Zdf::Store> store;

// multiplexer
ZuPtr<ZiMultiplex> mx;

static ZmSemaphore done;
static ZmAtomic<unsigned> ready = 0, finished = 0;
static std::atomic<bool> interrupted{false};
static_assert(decltype(interrupted)::is_always_lock_free);

static void sigint()
{
  interrupted.store(true, std::memory_order_relaxed);
  done.post();
}

static void waitFor(const ZmAtomic<unsigned> &complete)
{
  // A wakeup from SIGINT does not establish that the operation has completed.
  while (!complete) done.wait();
}

static void finish()
{
  finished = 1;
  done.post();
}

struct Frame {
  uint64_t	v1;
  int64_t	v2_;

  ZuFixed v2() const { return ZuFixed{v2_, 9}; }
  void v2(ZuFixed v) { v2_ = v.adjust(9); }
};
ZfStruct(, Frame,
  (v1,	(Ctor<0>, Series, Index, Delta),		UInt64),
  ((v2, Fn),	(Series, Delta, NDP<9>),		Fixed));

using DF = Zdf::DataFrame<Frame, false>;
using DFWriter = DF::Writer;

struct Test {
  ZmRef<DF>	df;

  void run() {
    store->openDF<Frame, false, true>(
      0, "fixed_frame", {this, ZmFnPtr<&Test::run_opened>{}});
  }
  void run_opened(ZmRef<DF> df_) {
    if (!df_) {
      ZiLOG(Fatal, "ZdfTest", "data frame open failed");
      failure = "data frame open failed";
      finish();
      return;
    }
    df = ZuMv(df_);
    if (auto count = df->count()) {
      if (count == 300) run_read1();
      else {
	failure = "unexpected persisted dataframe length";
	finish();
      }
      return;
    }
    df->write({this, ZmFnPtr<&Test::run_write>{}}, []{
      ZiLOG(Fatal, "ZdfTest", "data frame write failed");
      failure = "data frame write failed";
      finish();
    });
  }
  void run_write(ZmRef<DFWriter> w) {
    Frame frame;
    for (uint64_t i = 0; i < 300; i++) { // 1000
      frame.v1 = i;
      frame.v2_ = i * 42;
      w->write(frame);
    }
    df->run([this]() { run_read1(); });
  }
  void run_read1() {
    using Field = ZfField(Frame, v1);
    using Ctrl = Zdf::FieldRdrCtrl<Field>;
    df->find<Field>(
      ZuFixed{20, 0}, {this, ZmFnPtr<&Test::run_read2<Ctrl>>{}}, []{
	ZiLOG(Fatal, "ZdfTest", "data frame read1 failed");
	failure = "data frame read1 failed";
	finish();
      });
  }
  template <typename Ctrl>
  bool run_read2(Ctrl &rc, ZuFixed v) {
    ZdfTestCheck(v.mantissa == 20 && !v.ndp);
    df->seek<ZfField(Frame, v2)>(
      rc.stop(), {this, ZmFnPtr<&Test::run_read3<Ctrl>>{}}, []{
	ZiLOG(Fatal, "ZdfTest", "data frame read2 failed");
	failure = "data frame read2 failed";
	finish();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read3(Ctrl &rc, ZuFixed v) {
    ZiLOG(Debug, "ZdfTest", ([v](auto &s) { s << "v=" << v; }));
    ZdfTestCheck(v.mantissa == 20 * 42);
    ZdfTestCheck(v.ndp == 9);
    rc.fn({this, ZmFnPtr<&Test::run_read4<Ctrl>>{}});
    rc.findFwd(ZuFixed{200 * 42, 9});
    return false;
  }
  template <typename Ctrl>
  bool run_read4(Ctrl &rc, ZuFixed v) {
    ZiLOG(Debug, "ZdfTest", ([v](auto &s) { s << "v=" << v; }));
    ZdfTestCheck(v.mantissa == 200 * 42);
    ZdfTestCheck(v.ndp == 9);
    df->seek<ZfField(Frame, v1)>(
      rc.stop(), {this, ZmFnPtr<&Test::run_read5<Ctrl>>{}}, []{
	ZiLOG(Fatal, "ZdfTest", "data frame read4 failed");
	failure = "data frame read4 failed";
	finish();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read5(Ctrl &rc, ZuFixed) {
    rc.fn({this, ZmFnPtr<&Test::run_read6<Ctrl>>{}});
    rc.findRev(ZuFixed{100, 0});
    return false;
  }
  template <typename Ctrl>
  bool run_read6(Ctrl &rc, ZuFixed v) {
    ZdfTestCheck(v.mantissa == 100 && !v.ndp);
    df->seek<ZfField(Frame, v2)>(
      rc.stop(), {this, ZmFnPtr<&Test::run_read7<Ctrl>>{}}, []{
	ZiLOG(Fatal, "ZdfTest", "data frame read6 failed");
	failure = "data frame read6 failed";
	finish();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read7(Ctrl &rc, ZuFixed v) {
    ZiLOG(Debug, "ZdfTest", ([v](auto &s) { s << "v=" << v; }));
    ZdfTestCheck(v.mantissa == 100 * 42);
    ZdfTestCheck(v.ndp == 9);
    rc.stop();
    completed = 1;
    finish();
    return false;
  }
};

#if 0
    reader.seekRev(index.offset());
    AnyReader cleaner;
    {
      auto offset = reader.offset();
      offset = offset < 100 ? 0 : offset - 100;
      df.seek(cleaner, 1, offset);
    }
    Zdf::StatsTree<> w;
    while (reader.read(v)) {
      w.add(v);
      if (cleaner.read(v)) w.del(v);
      std::cout << "min=" << ZuBoxed(w.minimum()) <<
	" max=" << ZuBoxed(w.maximum()) <<
	" mean=" << ZuBoxed(w.mean()) <<
	" stddev=" << ZuBoxed(w.std()) <<
	" median=" << ZuBoxed(w.median()) <<
	" 95%=" << ZuBoxed(w.rank(0.95)) << '\n';
    }
    // for (auto k = w.begin(); k != w.end(); ++k) std::cout << *k << '\n';
    // for (auto k: w) std::cout << k.first << '\n';
    // std::cout << "stddev=" << w.std() << '\n';
#endif

Test test;

int main(int argc, char **argv)
{
  ZiTest::init("ZdfTest");
  if (argc != 1 && (argc != 2 || ::strcmp(argv[1], "-q"))) {
    ZiLOG(Error, "ZdfTest", "Usage: ZdfTest [-q]");
    ZiLog::stop();
    return 1;
  }
  parse(argc, argv);
  ZuTestMain();
  auto module = zdftest::storeModule();
  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(module, getenv("ZDB_CONNECT"), true);
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new Zdb();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    Zdf::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "ZdfTest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	ZiLOG(Info, "ZdfTest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "ZdfTest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "ZdfTest", "database start failed");
    waitFor(ready);

    if (!interrupted) {
      store->run(0, []() {
        store->open([](bool ok) {
	  if (!ok) failure = "opening Zdf store";
	  if (ok)
	    test.run();
	  else
	    finish();
        });
      });
      waitFor(finished);
    }

    db->stop(); // closes all tables

    db->final();

    // ZiLOG(Debug, "ZdfTest", (ZeString{} << '\n' << Ztc::hashCSV()));
    // ZiLOG(Debug, "ZdfTest", (ZeString{} << '\n' << Ztc::heapCSV()));

    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfTest", "SIGINT");

  const char *failed = failure;
  ZuCHECK(!interrupted && lifecycleOK && completed && !failed,
    interrupted ? "interrupted" : failed ? failed : "test did not complete", " in ",
    "dataframe lifecycle and queries");
  ZiLog::stop();
  return 0;
}

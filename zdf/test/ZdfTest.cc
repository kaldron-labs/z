//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/Zfb.hh>

#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfStore.hh>

#include "ZdfTestCf.hh"
#include "ZiTestResidue.hh"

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

ZmSemaphore done;

void sigint()
{
  log_("SIGINT");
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

void usage() {
  std::cerr << "Usage: zdftest\n" << std::flush;
  ::exit(1);
}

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
      ZiLOG(Fatal, "zdftest", "data frame open failed");
      failure = "data frame open failed";
      done.post();
      return;
    }
    df = ZuMv(df_);
    if (auto count = df->count()) {
      if (count == 300) run_read1();
      else {
	failure = "unexpected persisted dataframe length";
	done.post();
      }
      return;
    }
    df->write({this, ZmFnPtr<&Test::run_write>{}}, []{
      ZiLOG(Fatal, "zdftest", "data frame write failed");
      failure = "data frame write failed";
      done.post();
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
	ZiLOG(Fatal, "zdftest", "data frame read1 failed");
	failure = "data frame read1 failed";
	done.post();
      });
  }
  template <typename Ctrl>
  bool run_read2(Ctrl &rc, ZuFixed v) {
    ZdfTestCheck(v.mantissa == 20 && !v.ndp);
    df->seek<ZfField(Frame, v2)>(
      rc.stop(), {this, ZmFnPtr<&Test::run_read3<Ctrl>>{}}, []{
	ZiLOG(Fatal, "zdftest", "data frame read2 failed");
	failure = "data frame read2 failed";
	done.post();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read3(Ctrl &rc, ZuFixed v) {
    ZiLOG(Debug, "zdftest", ([v](auto &s) { s << "v=" << v; }));
    ZdfTestCheck(v.mantissa == 20 * 42);
    ZdfTestCheck(v.ndp == 9);
    rc.fn({this, ZmFnPtr<&Test::run_read4<Ctrl>>{}});
    rc.findFwd(ZuFixed{200 * 42, 9});
    return false;
  }
  template <typename Ctrl>
  bool run_read4(Ctrl &rc, ZuFixed v) {
    ZiLOG(Debug, "zdftest", ([v](auto &s) { s << "v=" << v; }));
    ZdfTestCheck(v.mantissa == 200 * 42);
    ZdfTestCheck(v.ndp == 9);
    df->seek<ZfField(Frame, v1)>(
      rc.stop(), {this, ZmFnPtr<&Test::run_read5<Ctrl>>{}}, []{
	ZiLOG(Fatal, "zdftest", "data frame read4 failed");
	failure = "data frame read4 failed";
	done.post();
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
	ZiLOG(Fatal, "zdftest", "data frame read6 failed");
	failure = "data frame read6 failed";
	done.post();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read7(Ctrl &rc, ZuFixed v) {
    ZiLOG(Debug, "zdftest", ([v](auto &s) { s << "v=" << v; }));
    ZdfTestCheck(v.mantissa == 100 * 42);
    ZdfTestCheck(v.ndp == 9);
    rc.stop();
    completed = 1;
    done.post();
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
  parse(argc, argv);
  ZuTestMain();
  auto module = zdftest::storeModule();
  ZiTestResidue::init("ZdfTest");
  ZiLog::init("zdftest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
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
	ZiLOG(Info, "zdftest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	ZiLOG(Info, "zdftest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdftest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdftest", "database start failed");
    done.wait(); // ensure active

    store->run(0, []() {
      store->open([](bool ok) {
	if (!ok) failure = "opening Zdf store";
	if (ok)
	  test.run();
	else
	  done.post();
      });
    });

    done.wait();

    db->stop(); // closes all tables

    db->final();

    // ZiLOG(Debug, "zdftest", (ZeString{} << '\n' << Ztc::hashCSV()));
    // ZiLOG(Debug, "zdftest", (ZeString{} << '\n' << Ztc::heapCSV()));

    lifecycleOK = true;
  } catch (const ZeException &e) {
    log_(e);
  } catch (const ZeError &e) {
    log_(e);
  } catch (...) {
    log_("unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  ZiLog::stop();

  const char *failed = failure;
  ZuCHECK(lifecycleOK && completed && !failed,
    failed ? failed : "test did not complete", " in ",
    "dataframe lifecycle and queries");
  return 0;
}

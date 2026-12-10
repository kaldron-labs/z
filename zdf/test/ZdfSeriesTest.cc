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

#include <zof/ZiMxConfig.hh>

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

using Series = Zdf::Series<Zdf::Decoder>;

struct Test {
  ZmRef<Series>	series;

  void run() {
    store->openSeries<Zdf::Decoder, true>(0, "test",
      [this](ZmRef<Series> series_) {
	series = ZuMv(series_);
	run_opened();
      });
  }
  void run_opened() {
    if (!series) {
      ZiLOG(Fatal, "zdfseriestest", "open failed");
      failure = "open failed";
      done.post();
      return;
    }
    if (auto count = series->count()) {
      if (count == 308) run_read();
      else {
	failure = "unexpected persisted series length";
	done.post();
      }
      return;
    }
    series->write([this](auto w) {
      run_write(ZuMv(w));
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "write1 failed");
      failure = "write1 failed";
      done.post();
    }, 0);
  }
  void run_write(ZmRef<Series::Writer> w) {
    ZdfTestCheck(w->write(42));
    ZdfTestCheck(w->write(42));
    w->stop();
    series->write([this](auto w) {
      run_write2(ZuMv(w));
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "write2 failed");
      failure = "write2 failed";
      done.post();
    }, 2);
  }
  void run_write2(ZmRef<Series::Writer> w) {
    ZdfTestCheck(w->write(4301));
    ZdfTestCheck(w->write(4302));
    w->stop();
    series->write([this](auto w) {
      run_write3(ZuMv(w));
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "write3 failed");
      failure = "write3 failed";
      done.post();
    }, 3);
  }
  void run_write3(ZmRef<Series::Writer> w) {
    ZdfTestCheck(w->write(43030));
    ZdfTestCheck(w->write(43040));
    w->stop();
    series->write([this](auto w) mutable {
      run_write4(ZuMv(w));
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "write4 failed");
      failure = "write4 failed";
      done.post();
    }, 4);
  }
  void run_write4(ZmRef<Series::Writer> w) {
    ZdfTestCheck(w->write(430500));
    ZdfTestCheck(w->write(430600));
    for (unsigned i = 0; i < 300; i++) {
      ZdfTestCheck(w->write(430700));
    }
    ZdfTestCheck(w->series()->blkCount() == 4);
    w->stop();
    run_read();
  }
  void run_read() {
    series->seek(0, [this, i = 0](auto &rc, ZuFixed v) mutable {
      switch (i++) {
	case 0:
	  ZdfTestCheck(v.mantissa == 42 && !v.ndp);
	  break;
	case 1:
	  ZdfTestCheck(v.mantissa == 42 && !v.ndp);
	  break;
	case 2:
	  ZdfTestCheck(v.mantissa == 4301 && v.ndp == 2);
	  break;
	case 3:
	  ZdfTestCheck(v.mantissa == 4302 && v.ndp == 2);
	  break;
	case 4:
	  ZdfTestCheck(v.mantissa == 43030 && v.ndp == 3);
	  break;
	case 5:
	  ZdfTestCheck(v.mantissa == 43040 && v.ndp == 3);
	  break;
	case 6:
	  ZdfTestCheck(v.mantissa == 430500 && v.ndp == 4);
	  break;
	case 7:
	  ZdfTestCheck(v.mantissa == 430600 && v.ndp == 4);
	  break;
	default:
	  ZdfTestCheck(v.mantissa == 430700 && v.ndp == 4);
	  break;
      }
      if (i >= 308) {
	rc.stop([this]() { run_read2(); });
	return false;
      }
      return true;
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "read failed");
      failure = "read failed";
      done.post();
    });
  }
  void run_read2() {
    series->find(ZuFixed{425, 1}, [this](auto &rc, ZuFixed v) {
      ZdfTestCheck(v.mantissa == 4301 && v.ndp == 2);
      rc.stop([this]() { run_read3(); });
      return false;
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "read2 failed");
      failure = "read2 failed";
      done.post();
    });
  }
  void run_read3() {
    series->find(ZuFixed{43020, 3}, [this](auto &rc, ZuFixed v) {
      ZdfTestCheck(v.mantissa == 4302 && v.ndp == 2);
      rc.purge();
      rc.stop([this]() { run_read4(); });
      return false;
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "read3 failed");
      failure = "read3 failed";
      done.post();
    });
  }
  void run_read4() {
    series->find(ZuFixed{44, 0}, [this](auto &rc, ZuFixed v) {
      ZdfTestCheck(!*v);
      rc.stop([this]() { run_read5(); });
      return false;
    }, []() {
      ZiLOG(Fatal, "zdfseriestest", "read4 failed");
      failure = "read4 failed";
      done.post();
    });
  }
  void run_read5() {
    ZdfTestCheck(series->blkCount() == 4);
    completed = 1;
    done.post();
  }
};
// FIXME
#if 0
    {
      auto r = series->find<DeltaDecoder<>>(ZuFixed{44, 0});
      ZuFixed v;
      ZdfTestCheck(!r);
      ZdfTestCheck(!r.read(v));
    }
    {
      auto r = series->seek<DeltaDecoder<>>();
      ZuFixed v;
      ZdfTestCheck(r.read(v)); ZdfTestCheck(v.mantissa == 4301 && v.ndp == 2);
    }
    {
      auto r = series->seek<DeltaDecoder<>>(208);
      ZuFixed v;
      for (unsigned i = 0; i < 50; i++) {
	ZdfTestCheck(r.read(v));
	ZdfTestCheck(v.mantissa == 430700 && v.ndp == 4);
      }
      ZdfTestCheck(r.offset() == 258);
      for (unsigned i = 0; i < 50; i++) {
	ZdfTestCheck(r.read(v));
	ZdfTestCheck(v.mantissa == 430700 && v.ndp == 4);
      }
      ZdfTestCheck(!r.read(v));
    }
#endif

Test test;

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  auto module = zdftest::storeModule();
  ZiTestResidue::init("ZdfSeriesTest");
  ZiLog::init("zdfstoretest");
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
	ZiLOG(Info, "zdfseriestest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	ZiLOG(Info, "zdfseriestest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdfseriestest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdfseriestest", "database start failed");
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

    ZiLOG(Debug, "zdfseriestest", (ZeString{} << '\n' << Ztc::hashCSV()));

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
    "series lifecycle and queries");
  return 0;
}

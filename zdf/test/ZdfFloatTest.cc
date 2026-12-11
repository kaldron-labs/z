//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <atomic>

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZfCLI.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfStore.hh>
#include <zof/ZdfStats.hh>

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
  uint64_t	seqNo;
  ZuTime	time;
  double	price;
};
ZfStruct(, Frame,
  (seqNo,	(Ctor<0>, Series, Index, Delta),				UInt64),
  (time,	(Ctor<1>, Series, Index, Delta, Deflt<"2020/01/01"_z>),		Time),
  (price,	(Ctor<2>, Series, NDP<9>),					Float));

void usage()
{
  static const char *help =
    "Usage: ZdfFloatTest [OPTION]...\n\n"
    "Options:\n"
    "      --help\t\tthis help\n"
    "  -m, --module=MODULE\tspecify data store module (default: $ZDB_MODULE)\n"
    "  -c, --connect=CONNECT\t"
      "specify data store connection (default: $ZDB_CONNECT)\n"
    "  -d, --debug\t\tenable Zdb debug logging\n"
    "  -t, --hash-tel\toutput hash table telemetry CSV at exit\n"
    "  -T, --heap-tel\toutput heap telemetry CSV at exit\n"
    ;

  ZiLOG(Error, "ZdfFloatTest", help);
  ZiLog::stop();
  Zm::exit(1);
}

using DF = Zdf::DataFrame<Frame, false>;
using DFWriter = DF::Writer;
using Seq = ZfField(Frame, seqNo);
using Price = ZfField(Frame, price);

struct Test {
  ZmRef<DF>		df;
  ZmQueue<double>	queue{ZmQueueParams{}.initial(100)};
  Zdf::StatsTree<>	stats;
  ZuFixed		seq[2];
  double		prices[1];

  static double price(double i) {
    return (double(i) * 42) * .000000001;
  }

  void run() {
    store->openDF<Frame, false, true>(
      0, "frame", {this, ZmFnPtr<&Test::run_opened>{}});
  }
  void run_opened(ZmRef<DF> df_) {
    if (!df_) {
      ZiLOG(Fatal, "ZdfFloatTest", "data frame open failed");
      failure = "data frame open failed";
      finish();
      return;
    }
    df = ZuMv(df_);
    auto count = df->series<ZfField(Frame, seqNo)>()->count();
    if (count) {
      df->run([this]() { matchedProjection(); });
    } else
      df->write({this, ZmFnPtr<&Test::run_write>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame write failed";
	finish();
      });
  }
  void run_write(ZmRef<DFWriter> w) {
    Frame frame;
    for (int64_t i = 0; i < 100000; i++) { // 10000; i++) {
      frame.seqNo = i;
      frame.time = Zm::now();
      frame.price = price(i);
      w->write(frame);
    }
    df->run([this]() { matchedProjection(); });
  }
  void matchedProjection() {
    df->readBy<Seq, Seq, Price>(ZuFixed{20, 0},
      ZuTuple{ZuSpan<ZuFixed>{seq}, ZuSpan<double>{prices}}, [this](Zdf::ReadResult result) {
	if (!result.is<Zdf::ReadRange>()) {
	  failure = "matchedProjection lookup failed";
	  finish();
	  return;
	}
	auto [filled, next] = result.p<Zdf::ReadRange>();
	ZdfTestCheck(filled == 1 && next == 21);
	ZdfTestCheck(seq[0].mantissa == 20 && ZuBoxed(prices[0]).feq(price(20)));
	df->read<Price>(next, ZuSpan<double>{prices}, [this](Zdf::ReadResult nextResult) {
	  ZdfTestCheck(nextResult.is<Zdf::ReadRange>());
	  if (nextResult.is<Zdf::ReadRange>()) {
	    auto [filled, next] = nextResult.p<Zdf::ReadRange>();
	    ZdfTestCheck(filled == 1 && next == 22);
	    ZdfTestCheck(ZuBoxed(prices[0]).feq(price(21)));
	  }
	  run_read1();
	});
      });
  }
  void run_read1() {
    using Field = ZfField(Frame, seqNo);
    using Ctrl = Zdf::FieldRdrCtrl<Field>;
    df->find<Field>(
      ZuFixed{20, 0}, {this, ZmFnPtr<&Test::run_read2<Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame read2 failed";
	finish();
      });
  }
  template <typename Ctrl>
  bool run_read2(Ctrl &rc, ZuFixed) {
    using Field = ZfField(Frame, price);
    using V2Ctrl = Zdf::FieldRdrCtrl<Field>;
    df->seek<Field>(
      rc.stop() - 1, {this, ZmFnPtr<&Test::run_read3<V2Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame read3 failed";
	finish();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read3(Ctrl &rc, double v) {
    ZdfTestCheck(ZuBoxed(v).feq(0.00000084));
    rc.fn({this, ZmFnPtr<&Test::run_read4<Ctrl>>{}});
    rc.findFwd(0.0000084);
    return false;
  }
  template <typename Ctrl>
  bool run_read4(Ctrl &rc, double v) {
    ZdfTestCheck(ZuBoxed(v).feq(0.0000084));
    using Field = ZfField(Frame, seqNo);
    using V1Ctrl = Zdf::FieldRdrCtrl<Field>;
    df->seek<Field>(
      rc.stop() - 1, {this, ZmFnPtr<&Test::run_read5<V1Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame read5 failed";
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
  bool run_read6(Ctrl &rc, ZuFixed) {
    using Field = ZfField(Frame, price);
    using V2Ctrl = Zdf::FieldRdrCtrl<Field>;
    df->seek<Field>(
      rc.stop() - 1, {this, ZmFnPtr<&Test::run_read7<V2Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame read7 failed";
	finish();
      });
    return false;
  }
  template <typename Ctrl>
  bool run_read7(Ctrl &rc, double v) {
    ZdfTestCheck(ZuBoxed(v).feq(0.0000042));
    rc.fn({this, ZmFnPtr<&Test::run_read8<Ctrl>>{}});
    rc.seekRev(0);
    return false;
  }
  template <typename Ctrl>
  bool run_read8(Ctrl &rc, double v) {
    queue.push(v);
    stats.add(v);

    if (queue.count_() < 100) return true;

    v = queue.shift();
    stats.del(v);
    ZeString text;
    text << "min=" << ZuBoxed(stats.minimum()) <<
      " max=" << ZuBoxed(stats.maximum()) <<
      " mean=" << ZuBoxed(stats.mean()) <<
      " stdev=" << ZuBoxed(stats.std()) <<
      " median=" << ZuBoxed(stats.median()) <<
      " 95%=" << ZuBoxed(stats.rank(0.95));
    ZiLOG(Info, "ZdfFloatTest", ([text = ZuMv(text)](auto &s) { s << text; }));

    if (rc.reader.offset() < 110) return true;
    df->run([this]() { run_read9(); });
    return false;
  }
  void run_read9() {
    using Field = ZfField(Frame, price);
    using Ctrl = Zdf::FieldRdrCtrl<Field>;
    df->seek<Field>(
      Zdf::MaxOffset,
      {this, ZmFnPtr<&Test::run_read10<Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame read10 failed";
	finish();
      });
  }
  template <typename Ctrl>
  bool run_read10(Ctrl &rc, double v) {
    auto j = rc.reader.offset() - 1;
    if (ZuCmp<double>::null(v)) {
      df->run([this]() { run_live_write(); });
    } else {
      ZdfTestCheck(ZuBoxed(v).feq(price(j)));
    }
    return true;
  }
  void run_live_write() {
    df->write({this, ZmFnPtr<&Test::run_live_write2>{}}, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "data frame live_write2 failed";
      finish();
    });
  }
  void run_live_write2(ZmRef<DFWriter> w) {
    auto end = df->count();
    Frame frame;
    for (uint64_t i = 0; i < 10; i++) {
      auto j = i + end;
      frame.seqNo = j;
      frame.time = Zm::now();
      frame.price = price(j);
      w->write(frame);
    }
    df->stopWriting([]{
      completed = 1;
      finish();
    });
    df->stopReading();
  }
};

Test test;

// command line options
struct Options {
  ZuCSpan	module;
  ZuCSpan	connect;
  bool		debug;
  bool		hashTel;
  bool		heapTel;
  bool		help;
};
ZfStruct(, Options,
  (module,    (CLI::Opt<'m'>),		String),
  (connect,   (CLI::Opt<'c'>),		String),
  (debug,     (CLI::Flag<'d'>),		Bool),
  (hashTel,   (CLI::Flag<'t'>),		Bool),
  (heapTel,   (CLI::Flag<'T'>),		Bool),
  (help,      (CLI::Flag<'h'>),		Bool));

int main(int argc_, char **argv)
{
  ZiTest::init("ZdfFloatTest");
  parse(1, argv);
  Options options{};
  int argc;
  try {
    argc = ZfCLI::load(options, argc_, argv);
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
    usage();
  }
  if (argc != 1) usage();
  if (options.help) usage();
  ZuTestMain();
  if (!options.connect) options.connect = getenv("ZDB_CONNECT");
  auto module = options.module ? ZtString<>{options.module} : zdftest::storeModule();

  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(module, options.connect, options.debug);
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new Zdb();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    Zdf::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "ZdfFloatTest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "Zdb ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	ZiLOG(Info, "ZdfFloatTest", "Zdb INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "ZdfFloatTest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "ZdfFloatTest", "database start failed");
    waitFor(ready);

    if (!interrupted) {
      store->run(0, []() {
        store->open([](bool ok) {
	  if (!ok) failure = "opening Zdf store";
	  ZiLOG(Info, "ZdfFloatTest", ([ok](auto &s) {
	    s << "Zdf::Store open: " << (ok ? "OK" : "NOT OK");
	  }));
	  if (ok)
	    test.run();
	  else
	    finish();
        });
      });
      waitFor(finished);
    }

    if (options.hashTel)
      ZiLOG(Debug, "ZdfFloatTest", ([](auto &s) { s << '\n' << Ztc::hashCSV(); }));

    if (options.heapTel)
      ZiLOG(Debug, "ZdfFloatTest", ([](auto &s) { s << '\n' << Ztc::heapCSV(); }));

    db->stop(); // closes all tables

    db->final();
    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfFloatTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfFloatTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfFloatTest", "SIGINT");

  const char *failed = failure;
  ZuCHECK(!interrupted && lifecycleOK && completed && !failed,
    interrupted ? "interrupted" : failed ? failed : "test did not complete", " in ",
    "floating-point dataframe lifecycle and queries");
  ZiLog::stop();
  return 0;
}

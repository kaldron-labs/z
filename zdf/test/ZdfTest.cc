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
  ZuDecimal	v2;
};
ZfStruct(, Frame,
  (v1,	(Ctor<0>, Series, Index, Delta),		UInt64),
  (v2,	(Series, Delta, NDP<9>),			Decimal));

struct RetainedSeed {
  uint64_t	v1;
};
ZfStruct(, RetainedSeed, (v1, (Ctor<0>, Series, Index, Delta), UInt64));

using DF = Zdf::DataFrame;
using DFWriter = Zdf::FrameWriter<Frame>;
using IntSeries = Zdf::Series<Zdf::DeltaDecoder<Zdf::IntDecoder>>;
using IntCtrl = IntSeries::Reader::Ctrl;
using DecimalSeries = Zdf::Series<Zdf::DeltaDecoder<Zdf::DecimalDecoder>>;
using DecimalCtrl = DecimalSeries::Reader::Ctrl;
using FirstWriter = IntSeries::Writer;
using SecondWriter = DecimalSeries::Writer;

constexpr Zdf::SeriesIndex First = 0, Second = 1;
constexpr Zdf::SeriesIndex Wide[]{First, Second};
constexpr Zdf::SeriesIndex Narrow[]{First};
constexpr ZuSemVer Version{1, 0, 0};

struct Test {
  ZmRef<DF>			df;
  DFWriter			rowWriter;
  ZmRef<Zdf::FollowCtrl>	wide, narrow;
  ZmRef<IntSeries::Reader>	scalar;
  ZmRef<DecimalSeries::Reader>	forwarding;
  Zdf::Offset			expectedWide = 0, expectedNarrow = 0, expectedScalar = 0;
  unsigned			wideCalls = 0, narrowCalls = 0, scalarCalls = 0;
  unsigned			readErrors = 0, writeErrors = 0;
  bool				reentrant = false;
  int128_t			left[3];
  ZuDecimal			right[2];

  static void projectionError(ZeException error) {
    ZiLogEvent(ZuMv(error));
    failure = "dataframe projection error";
    finish();
  }

  static ZuDecimal second(Zdf::Offset offset) {
    auto x = (offset + 1) * uint64_t(0x9e3779b97f4a7c15);
    x = (x ^ (x >> 30)) * uint64_t(0xbf58476d1ce4e5b9);
    auto magnitude = ZuDecimal::maximum() - int128_t(x) * ZuDecimal::scale();
    return ZuDecimal{ZuDecimal::Unscaled{offset & 1 ? -magnitude : magnitude}};
  }

  struct WideRx {
    Test *test;
    void value(Zdf::FollowCtrl &, Zdf::Offset offset, Zdf::RowView row) {
      auto v1 = row.integer(0);
      auto v2 = row.decimal(1);
      ZdfTestCheck(test->df->series<DecimalSeries>(Second)->count() > offset);
      ZdfTestCheck(offset == test->expectedWide++ && v1 == int64_t(offset));
      ZdfTestCheck(v2 == second(offset));
      ++test->wideCalls;
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct NarrowRx {
    Test *test;
    void value(Zdf::FollowCtrl &ctrl, Zdf::Offset offset, Zdf::RowView row) {
      auto v = row.integer(0);
      ZdfTestCheck(offset == test->expectedNarrow++ && v == int64_t(offset));
      ZdfTestCheck(test->df->series<DecimalSeries>(Second)->count() > offset);
      ++test->narrowCalls;
      if (!test->reentrant) return;
      ZdfTestCheck(ctrl.stop() == offset + 1);
      test->rowWriter.write(Frame{offset + 1, second(offset + 1)});
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct ScalarRx {
    Test *test;
    void value(IntCtrl &, int128_t v) {
      auto offset = test->expectedScalar++;
      ZdfTestCheck(v == int64_t(offset));
      ZdfTestCheck(test->df->series<DecimalSeries>(Second)->count() == offset);
      auto calls = test->narrowCalls;
      test->narrow->notify();
      ZdfTestCheck(test->narrowCalls == calls);
      ++test->scalarCalls;
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct ForwardingRx {
    Test *test;
    void value(DecimalCtrl &, ZuDecimal) { test->wide->notify(); }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct StopWriterRx {
    Test *test;
    void value(DecimalCtrl &ctrl, ZuDecimal) {
      ctrl.stop();
      test->rowWriter.stop();
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };

  struct RetainedRx {
    Test		*test;
    Zdf::Offset		first;
    void value(Zdf::FollowCtrl &ctrl, Zdf::Offset offset, Zdf::RowView row) {
      auto v1 = row.integer(0);
      auto v2 = row.decimal(1);
      ZdfTestCheck(offset == first && v1 == int64_t(first));
      ZdfTestCheck(v2 == second(first));
      ctrl.stop([test = test] {
	test->wide = {};
	test->df = {};
	completed = 1;
	finish();
      });
    }
    void caughtUp() {
      failure = "projectionRetention caught up before replaying the retained row";
      finish();
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };

  auto binding() { return df->bind(ZfSchema<Frame>::instance()); }

  template <typename L>
  static void open(ZuCSpan name, L fn) {
    store->openDF({"unit", Zdf::FrameString{name}}, Version,
      ZfSchema<Frame>::instance(), Zdf::OpenMode::CreateIfMissing, ZuMv(fn));
  }

  void run() {
    open("decimal_frame", [this](ZmRef<DF> frame) { run_opened(ZuMv(frame)); });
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
    frameBusyPrefix<First>([this] {
      frameBusyPrefix<Second>([this] { acquire(); });
    });
  }

  template <Zdf::SeriesIndex I, typename Next>
  void frameBusyPrefix(Next next) {
    auto series = df->series<ZuIf<I == First, IntSeries, DecimalSeries>>(I);
    ZdfTestCheck(series->write([this, next](auto held) {
      ZdfTestCheck(!binding().write(
	[](auto) { failure = "frameBusyPrefix ready callback"; },
	[](ZeException) { failure = "frameBusyPrefix error callback"; }));
      ZdfTestCheck(!held->failed() && held->series());
      if constexpr (I == Second) {
	auto first = df->series<IntSeries>(First);
	ZdfTestCheck(first->write([held, next](auto prefix) {
	  prefix->stop([held, next] { held->stop(next); });
	}, [](ZeException) {
	  failure = "frameBusyPrefix reacquisition failed";
	  finish();
	}));
      } else {
	held->stop(next);
      }
    }, [](ZeException) {
      failure = "frameBusyPrefix initial acquisition failed";
      finish();
    }));
  }

  void acquire() {
    binding().write({this, ZmFnPtr<&Test::run_write>{}}, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "data frame write failed";
      finish();
    });
  }
  void run_write(DFWriter w) {
    Frame frame;
    for (uint64_t i = 0; i < 300; i++) { // 1000
      frame.v1 = i == 21 ? 20 : i;
      frame.v2 = second(i);
      ZdfTestCheck(w.write(frame));
    }
    w.stop([this] { run_read1(); });
  }
  void run_read1() {
    const Zdf::ReadColumn wrong[]{{First, ZuSpan<ZuDecimal>{right}}};
    const Zdf::ReadColumn selection[]{
      {First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
    };
    auto rejected = [this](Zdf::ReadResult result) {
      ZdfTestCheck(result.is<ZeException>());
      ++readErrors;
    };
    df->read(0, wrong, rejected);
    df->readBy(First, ZuDecimal{20}, selection, rejected);
    df->readBy(First, ZuCmp<int128_t>::null(), selection, rejected);
    df->readBy(First, int128_t{20}, selection, [this](Zdf::ReadResult result) {
      ZdfTestCheck(readErrors == 3 && result.is<Zdf::ReadRange>());
      if (result.is<Zdf::ReadRange>()) {
	auto [filled, next] = result.p<Zdf::ReadRange>();
	ZdfTestCheck(filled == 2 && next == 22);
	ZdfTestCheck(left[0] == 20 && left[1] == 20);
	ZdfTestCheck(right[0] == second(20) && right[1] == second(21));
      }
      run_read2();
    });
  }

  void run_read2() {
    df->series<IntSeries>(First)->find(int128_t{20}, [this](auto &ctrl, int128_t v) {
      auto offset = ctrl.stop() - 1;
      ZdfTestCheck(v == 20);
      df->series<DecimalSeries>(Second)->seek(offset, [this](auto &ctrl, ZuDecimal value) {
	ZdfTestCheck(value == second(20));
	ctrl.stop();
	open("projected_frame", [this](ZmRef<DF> frame) { rowNotify(ZuMv(frame)); });
	return false;
      }, ZmFnPtr<&Test::projectionError>{});
      return false;
    }, ZmFnPtr<&Test::projectionError>{});
  }

  auto followWide() {
    return df->follow(Zdf::MaxOffset, Wide,
      [rx = WideRx{this}](Zdf::FollowCtrl &ctrl, Zdf::Offset offset, Zdf::RowView row) mutable {
	rx.value(ctrl, offset, row);
      }, {}, ZmFnPtr<&Test::projectionError>{});
  }

  void rowNotify(ZmRef<DF> frame) {
    if (!frame) {
      failure = "rowNotify frame open failed";
      finish();
      return;
    }
    df = ZuMv(frame);
    expectedWide = expectedNarrow = expectedScalar = df->count();
    wide = followWide();
    narrow = df->follow(Zdf::MaxOffset, Narrow,
      [rx = NarrowRx{this}](Zdf::FollowCtrl &ctrl, Zdf::Offset offset, Zdf::RowView row) mutable {
	rx.value(ctrl, offset, row);
      }, {}, ZmFnPtr<&Test::projectionError>{});
    scalar = df->series<IntSeries>(First)->follow(Zdf::MaxOffset, ScalarRx{this});
    df->run([this] {
      ZdfTestCheck(binding().write([this](DFWriter w) {
	rowWriter = ZuMv(w);
	auto first = df->series<IntSeries>(First);
	auto next = df->series<DecimalSeries>(Second);
	bool rolled = false;
	for (unsigned i = 0; i <= Zdf::MaxBlkCount && !rolled; ++i) {
	  auto offset = first->count();
	  auto firstBlocks = first->blkCount();
	  auto nextBlocks = next->blkCount();
	  rowWriter.write(Frame{offset, second(offset)});
	  ZdfTestCheck(wideCalls == i + 1 && narrowCalls == i + 1 && scalarCalls == i + 1);
	  rolled = (first->blkCount() != firstBlocks) != (next->blkCount() != nextBlocks);
	}
	ZdfTestCheck(rolled);
	rowNotifyReentrant();
      }, ZmFnPtr<&Test::projectionError>{}));
    });
  }

  void rowNotifyReentrant() {
    auto offset = df->count();
    auto wc = wideCalls, nc = narrowCalls, sc = scalarCalls;
    reentrant = true;
    rowWriter.write(Frame{offset, second(offset)});
    ZdfTestCheck(wideCalls == wc + 2 && narrowCalls == nc + 1 && scalarCalls == sc + 2);
    ZdfTestCheck(wide->offset() == offset + 2 && narrow->stopped());
    scalar->stop();
    scalar = {};
    rowWriter.stop([this] {
      rowWriter = {};
      standaloneNotify();
    });
  }

  void standaloneNotify() {
    ZdfTestCheck(df->series<IntSeries>(First)->write([this](ZmRef<FirstWriter> first) {
      auto column = df->series<DecimalSeries>(Second);
      ZdfTestCheck(column->write([this, first](ZmRef<SecondWriter> secondWr) {
	auto offset = df->count();
	auto calls = wideCalls;
	ZdfTestCheck(first->write(offset));
	const Zdf::ReadColumn selection[]{
	  {First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
	};
	df->read(offset - 1, selection,
	  [this, first, secondWr, offset, calls](Zdf::ReadResult result) {
	    projectionBounds(result, offset);
	    ZdfTestCheck(secondWr->write(second(offset)));
	    ZdfTestCheck(wideCalls == calls);
	    wide->stop();
	    expectedWide = offset + 1;
	    wide = followWide();
	    forwarding = df->series<DecimalSeries>(Second)->follow(
	      Zdf::MaxOffset, ForwardingRx{this});
	    df->run([this, first, secondWr, offset, calls] {
	      ZdfTestCheck(first->write(offset + 1));
	      wide->notify();
	      ZdfTestCheck(wideCalls == calls);
	      ZdfTestCheck(secondWr->write(second(offset + 1)));
	      ZdfTestCheck(wideCalls == calls + 1 && wide->offset() == offset + 2);
	      forwarding->stop();
	      forwarding = {};
	      first->stop([this, secondWr] { secondWr->stop([this] { rowNotifyFailure(); }); });
	    });
	  });
      }, ZmFnPtr<&Test::projectionError>{}));
    }, ZmFnPtr<&Test::projectionError>{}));
  }

  void projectionBounds(const Zdf::ReadResult &result, Zdf::Offset offset) {
    ZdfTestCheck(result.is<Zdf::ReadRange>());
    if (!result.is<Zdf::ReadRange>()) return;
    auto [filled, next] = result.p<Zdf::ReadRange>();
    ZdfTestCheck(filled == 1 && next == offset);
    ZdfTestCheck(left[0] == int64_t(offset - 1));
    ZdfTestCheck(right[0] == second(offset - 1));
  }

  void rowNotifyFailure() {
    ZdfTestCheck(binding().write([this](DFWriter w) {
      auto col = df->series<DecimalSeries>(Second);
      rowWriter = ZuMv(w);
      col->stopWriting([this, col] {
	auto offset = df->count();
	auto calls = wideCalls;
	ZdfTestCheck(!rowWriter.write({offset, second(offset)}) && writeErrors == 1);
	ZdfTestCheck(wideCalls == calls && wide->offset() == offset);
	ZdfTestCheck(df->count() == offset + 1 && col->count() == offset);
	wide->stop();
	rowWriter.stop([this, col, offset] {
	  rowWriter = {};
	  ZdfTestCheck(binding().write([](auto) {
	    failure = "unaligned writer unexpectedly ready";
	  }, [this](ZeException error) {
	    ZdfTestCheck(!!error);
	    ++writeErrors;
	  }));
	  ZdfTestCheck(writeErrors == 2);
	  ZdfTestCheck(col->write([this, offset](auto wr) {
	    ZdfTestCheck(wr->write(second(offset)));
	    wr->stop([this] { rowNotifyStopped(); });
	  }, ZmFnPtr<&Test::projectionError>{}));
	});
      });
    }, [this](ZeException error) {
      ZdfTestCheck(!!error);
      ++writeErrors;
    }));
  }

  void rowNotifyStopped() {
    auto offset = df->count();
    auto calls = wideCalls;
    expectedWide = offset;
    wide = followWide();
    forwarding = df->series<DecimalSeries>(Second)->follow(Zdf::MaxOffset, StopWriterRx{this});
    df->run([this, offset, calls] {
      ZdfTestCheck(binding().write([this, offset, calls](DFWriter w) {
	rowWriter = ZuMv(w);
	rowWriter.write(Frame{offset, second(offset)});
	ZdfTestCheck(wideCalls == calls + 1 && wide->offset() == offset + 1);
	rowWriter = {};
	forwarding = {};
	wide->stop();
	seedRetained();
      }, ZmFnPtr<&Test::projectionError>{}));
    });
  }
  void seedRetained() {
    Zdf::FrameKey key{"unit", "retained_frame"};
    auto schema = ZfSchema<RetainedSeed>::instance();
    store->openDF(key, Version, schema, Zdf::OpenMode::CreateIfMissing,
      [this, key, schema](ZmRef<DF> frame) {
	if (!frame) { failure = "retention seed open"; finish(); return; }
	auto shard = frame->shard();
	ZdfTestCheck(frame->bind(schema).write([this, key, shard](auto writer) {
	  for (uint64_t i = 0; i < 100; ++i)
	    if (!writer.write({i})) return;
	  writer.stop([this, key, shard] {
	    store->run(shard, [this, key] {
	      store->openDF(key, {1, 1, 0}, ZfSchema<Frame>::instance(), Zdf::OpenMode::FindOnly,
		[this](ZmRef<DF> frame) { openRetained(ZuMv(frame)); });
	    });
	  });
	}, ZmFnPtr<&Test::projectionError>{}));
      });
  }

  void openRetained(ZmRef<DF> frame) {
    if (!frame) {
      failure = "projectionRetention frame open failed";
      finish();
      return;
    }
    df = ZuMv(frame);
    ZdfTestCheck(df->start(Second) == 100);
    if (df->series<DecimalSeries>(Second)->firstOffset()) {
      projectionRetention();
      return;
    }
    ZdfTestCheck(binding().write([this](DFWriter writer) {
      auto col = df->series<DecimalSeries>(Second);
      for (auto offset = df->count(); col->blkCount() <= Zdf::IndexBlkSize; ++offset) {
	if (!writer.write({offset, second(offset)})) return;
      }
      auto offset = df->count();
      if (!writer.write({offset, second(offset)})) return;
      ZdfTestCheck(col->blkCount() == Zdf::IndexBlkSize + 1);
      writer.stop([this] {
	auto last = df->count() - 1 - df->start(Second);
	df->series<DecimalSeries>(Second)->seek(last, [this](DecimalCtrl &ctrl, ZuDecimal) {
	  ctrl.purge();
	  ctrl.stop();
	  df->run([this] { appendRetained(); });
	  return false;
	}, ZmFnPtr<&Test::projectionError>{});
      });
    }, ZmFnPtr<&Test::projectionError>{}));
  }

  void appendRetained() {
    auto offset = df->count();
    ZdfTestCheck(binding().write([this, offset](auto writer) {
      ZdfTestCheck(writer.write({offset, second(offset)}));
      ZdfTestCheck(df->count() == offset + 1);
      writer.stop([this] { projectionRetention(); });
    }, ZmFnPtr<&Test::projectionError>{}));
  }

  void projectionRetention() {
    auto first = df->series<DecimalSeries>(Second)->firstOffset();
    ZdfTestCheck(first && !df->series<IntSeries>(First)->firstOffset());
    first += df->start(Second);
    const Zdf::ReadColumn buffers[]{
      {First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
    };
    df->read(0, buffers, [this, first](Zdf::ReadResult read) {
      ZdfTestCheck(read.is<Zdf::ReadRange>());
      if (read.is<Zdf::ReadRange>()) {
	const auto range = read.p<Zdf::ReadRange>();
	ZdfTestCheck(range.filled == 2 && range.next == first + 2);
	for (unsigned i = 0; i < 2; ++i) {
	  ZdfTestCheck(left[i] == int64_t(first + i));
	  ZdfTestCheck(right[i] == second(first + i));
	}
      }
      const Zdf::ReadColumn selection[]{
	{First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
      };
      df->readBy(First, int128_t(first), selection,
	[this, first](Zdf::ReadResult matched) {
	  ZdfTestCheck(matched.is<Zdf::ReadRange>());
	  if (matched.is<Zdf::ReadRange>()) {
	    const auto range = matched.p<Zdf::ReadRange>();
	    ZdfTestCheck(range.filled == 2 && range.next == first + 2);
	  }
	  wide = df->followBy(First, int128_t(first - 1), Wide,
	    [rx = RetainedRx{this, first}](
	      auto &ctrl, Zdf::Offset offset, Zdf::RowView row) mutable {
	      rx.value(ctrl, offset, row);
	    }, [rx = RetainedRx{this, first}]() mutable { rx.caughtUp(); },
	    ZmFnPtr<&Test::projectionError>{});
	});
    });
  }
};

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
	store->close();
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

    store->final();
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

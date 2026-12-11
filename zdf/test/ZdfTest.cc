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
using First = ZfField(Frame, v1);
using Second = ZfField(Frame, v2);

struct Test {
  ZmRef<DF>	df;
  ZmRef<DFWriter> rowWriter;
  ZmRef<DF::FollowCtrl> wide, narrow;
  ZmRef<Zdf::FieldReader<First>> scalar;
  ZmRef<Zdf::FieldReader<Second>> forwarding;
  Zdf::Offset expectedWide = 0, expectedNarrow = 0, expectedScalar = 0;
  unsigned wideCalls = 0, narrowCalls = 0, scalarCalls = 0, writeErrors = 0;
  bool reentrant = false;
  ZuFixed left[3], right[2];

  static void projectionError(ZeException error) {
    ZiLogEvent(ZuMv(error));
    failure = "dataframe projection error";
    finish();
  }

  static int64_t second(Zdf::Offset offset) {
    auto x = (offset + 1) * uint64_t(0x9e3779b97f4a7c15);
    x = (x ^ (x >> 30)) * uint64_t(0xbf58476d1ce4e5b9);
    return int64_t(x >> 7);
  }

  struct WideRx {
    Test *test;
    void value(DF::FollowCtrl &, Zdf::Offset offset, ZuFixed v1, ZuFixed v2) {
      ZdfTestCheck(test->df->series<Second>()->count() > offset);
      ZdfTestCheck(offset == test->expectedWide++ && v1.mantissa == int64_t(offset));
      ZdfTestCheck(v2.mantissa == second(offset) && v2.ndp == 9);
      ++test->wideCalls;
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct NarrowRx {
    Test *test;
    void value(DF::FollowCtrl &ctrl, Zdf::Offset offset, ZuFixed v) {
      ZdfTestCheck(offset == test->expectedNarrow++ && v.mantissa == int64_t(offset));
      ZdfTestCheck(test->df->series<Second>()->count() > offset);
      ++test->narrowCalls;
      if (!test->reentrant) return;
      ZdfTestCheck(ctrl.stop() == offset + 1);
      test->rowWriter->write(Frame{offset + 1, second(offset + 1)});
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct ScalarRx {
    Test *test;
    void value(Zdf::FieldRdrCtrl<First> &, ZuFixed v) {
      auto offset = test->expectedScalar++;
      ZdfTestCheck(v.mantissa == int64_t(offset));
      ZdfTestCheck(test->df->series<Second>()->count() == offset);
      auto calls = test->narrowCalls;
      test->narrow->notify();
      ZdfTestCheck(test->narrowCalls == calls);
      ++test->scalarCalls;
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct ForwardingRx {
    Test *test;
    void value(Zdf::FieldRdrCtrl<Second> &, ZuFixed) { test->wide->notify(); }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct StopWriterRx {
    Test *test;
    void value(Zdf::FieldRdrCtrl<Second> &ctrl, ZuFixed) {
      ctrl.stop();
      test->rowWriter->stop();
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };

  struct RetainedRx {
    Zdf::Offset first;
    void value(DF::FollowCtrl &ctrl, Zdf::Offset offset, ZuFixed v1, ZuFixed v2) {
      ZdfTestCheck(offset == first && v1.mantissa == int64_t(first));
      ZdfTestCheck(v2.mantissa == second(first));
      ctrl.stop();
      completed = 1;
      finish();
    }
    void caughtUp() {
      failure = "projectionRetention caught up before replaying the retained row";
      finish();
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };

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
    frameBusyPrefix<ZfField(Frame, v1)>([this] {
      frameBusyPrefix<ZfField(Frame, v2)>([this] { acquire(); });
    });
  }

  template <typename Field, typename Next>
  void frameBusyPrefix(Next next) {
    auto series = df->template series<Field>();
    ZdfTestCheck(series->write([this, next](auto held) {
      ZdfTestCheck(!df->write(
	[](auto) { failure = "frameBusyPrefix ready callback"; },
	[](ZeException) { failure = "frameBusyPrefix error callback"; }));
      ZdfTestCheck(!held->failed() && held->series());
      if constexpr (ZuIsSame<Field, ZfField(Frame, v2)>{}) {
	auto first = df->template series<ZfField(Frame, v1)>();
	ZdfTestCheck(first->write([held, next](auto prefix) {
	  prefix->stop([held, next] { held->stop(next); });
	}, [](ZeException) {
	  failure = "frameBusyPrefix reacquisition failed";
	  finish();
	}, 0));
      } else {
	held->stop(next);
      }
    }, [](ZeException) {
      failure = "frameBusyPrefix initial acquisition failed";
      finish();
    }, Zdf::GetNDP<Field>{}));
  }

  void acquire() {
    df->write({this, ZmFnPtr<&Test::run_write>{}}, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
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
      ZuFixed{20, 0}, {this, ZmFnPtr<&Test::run_read2<Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "data frame read1 failed";
	finish();
      });
  }
  template <typename Ctrl>
  bool run_read2(Ctrl &rc, ZuFixed v) {
    ZdfTestCheck(v.mantissa == 20 && !v.ndp);
    df->seek<ZfField(Frame, v2)>(
      rc.stop() - 1, {this, ZmFnPtr<&Test::run_read3<Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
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
      rc.stop(), {this, ZmFnPtr<&Test::run_read5<Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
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
      rc.stop() - 1, {this, ZmFnPtr<&Test::run_read7<Ctrl>>{}}, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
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
    store->openDF<Frame, false, true>(0, "projected_frame",
      {this, ZmFnPtr<&Test::rowNotify>{}});
    return false;
  }

  void rowNotify(ZmRef<DF> frame) {
    if (!frame) {
      failure = "rowNotify frame open failed";
      finish();
      return;
    }
    df = ZuMv(frame);
    expectedWide = expectedNarrow = expectedScalar = df->count();
    wide = df->follow<First, Second>(Zdf::MaxOffset, WideRx{this});
    narrow = df->follow<First>(Zdf::MaxOffset, NarrowRx{this});
    scalar = df->series<First>()->follow(Zdf::MaxOffset, ScalarRx{this});
    df->run([this] {
      ZdfTestCheck(df->write([this](ZmRef<DFWriter> w) {
	rowWriter = ZuMv(w);
	auto first = df->series<First>();
	auto next = df->series<Second>();
	bool rolled = false;
	for (unsigned i = 0; i <= Zdf::MaxBlkCount && !rolled; ++i) {
	  auto offset = first->count();
	  auto firstBlocks = first->blkCount();
	  auto nextBlocks = next->blkCount();
	  rowWriter->write(Frame{offset, second(offset)});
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
    rowWriter->write(Frame{offset, second(offset)});
    ZdfTestCheck(wideCalls == wc + 2 && narrowCalls == nc + 1 && scalarCalls == sc + 2);
    ZdfTestCheck(wide->offset() == offset + 2 && narrow->stopped());
    scalar->stop();
    scalar = {};
    df->stopWriting([this] {
      rowWriter = {};
      standaloneNotify();
    });
  }

  void standaloneNotify() {
    using FirstWriter = Zdf::FieldSeries<First>::Writer;
    using SecondWriter = Zdf::FieldSeries<Second>::Writer;
    ZdfTestCheck(df->series<First>()->write([this](ZmRef<FirstWriter> first) {
      ZdfTestCheck(df->series<Second>()->write([this, first](ZmRef<SecondWriter> secondWr) {
	auto offset = df->count();
	auto calls = wideCalls;
	ZdfTestCheck(first->write(offset));
	df->read<First, Second>(offset - 1,
	  ZuTuple{ZuSpan<ZuFixed>{left}, ZuSpan<ZuFixed>{right}},
	  [this, first, secondWr, offset, calls](Zdf::ReadResult result) {
	    projectionBounds(result, offset);
	    ZdfTestCheck(secondWr->write(second(offset)));
	    ZdfTestCheck(wideCalls == calls);
	    wide->stop();
	    expectedWide = offset + 1;
	    wide = df->follow<First, Second>(Zdf::MaxOffset, WideRx{this});
	    forwarding = df->series<Second>()->follow(Zdf::MaxOffset, ForwardingRx{this});
	    df->run([this, first, secondWr, offset, calls] {
	      ZdfTestCheck(first->write(offset + 1));
	      wide->notify();
	      ZdfTestCheck(wideCalls == calls);
	      ZdfTestCheck(secondWr->write(second(offset + 1)));
	      ZdfTestCheck(wideCalls == calls + 1 && wide->offset() == offset + 2);
	      forwarding->stop();
	      forwarding = {};
	      df->stopWriting([this] { rowNotifyFailure(); });
	    });
	  });
      }, ZmFnPtr<&Test::projectionError>{}, 9));
    }, ZmFnPtr<&Test::projectionError>{}, 0));
  }

  void projectionBounds(const Zdf::ReadResult &result, Zdf::Offset offset) {
    ZdfTestCheck(result.is<Zdf::ReadRange>());
    if (!result.is<Zdf::ReadRange>()) return;
    auto [filled, next] = result.p<Zdf::ReadRange>();
    ZdfTestCheck(filled == 1 && next == offset);
    ZdfTestCheck(left[0].mantissa == int64_t(offset - 1));
    ZdfTestCheck(right[0].mantissa == second(offset - 1));
  }

  void rowNotifyFailure() {
    ZdfTestCheck(df->write([this](ZmRef<DFWriter> w) {
      auto col = df->series<Second>();
      col->stopWriting([this, w, col] {
	auto offset = df->count();
	auto calls = wideCalls;
	w->write(Frame{offset, second(offset)});
	ZdfTestCheck(w->failed() && writeErrors == 1);
	ZdfTestCheck(wideCalls == calls && wide->offset() == offset);
	ZdfTestCheck(df->count() == offset + 1 && col->count() == offset);
	wide->stop();
	// Restore aligned persisted columns so the fixture also runs after reopen.
	ZdfTestCheck(col->write([this, offset](auto wr) {
	  ZdfTestCheck(wr->write(second(offset)));
	  df->stopWriting([this] { rowNotifyStopped(); });
	}, ZmFnPtr<&Test::projectionError>{}, 9));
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
    wide = df->follow<First, Second>(Zdf::MaxOffset, WideRx{this});
    forwarding = df->series<Second>()->follow(Zdf::MaxOffset, StopWriterRx{this});
    df->run([this, offset, calls] {
      ZdfTestCheck(df->write([this, offset, calls](ZmRef<DFWriter> w) {
	rowWriter = ZuMv(w);
	rowWriter->write(Frame{offset, second(offset)});
	ZdfTestCheck(rowWriter->stopped() && !rowWriter->failed());
	ZdfTestCheck(wideCalls == calls + 1 && wide->offset() == offset + 1);
	rowWriter = {};
	forwarding = {};
	wide->stop();
	store->openDF<Frame, false, true>(0, "retained_frame",
	  {this, ZmFnPtr<&Test::openRetained>{}});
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
    if (df->series<Second>()->firstOffset()) {
      projectionRetention();
      return;
    }
    ZdfTestCheck(df->write([this](ZmRef<DFWriter> writer) {
      auto col = df->series<Second>();
      for (auto offset = df->count(); col->blkCount() <= Zdf::IndexBlkSize; ++offset) {
	writer->write(Frame{offset, second(offset)});
	if (writer->failed()) return;
      }
      auto offset = df->count();
      writer->write(Frame{offset, second(offset)});
      if (writer->failed()) return;
      ZdfTestCheck(col->blkCount() == Zdf::IndexBlkSize + 1);
      df->stopWriting([this] {
	df->seek<Second>(df->count() - 1, [this](Zdf::FieldRdrCtrl<Second> &ctrl, ZuFixed) {
	  ctrl.purge();
	  ctrl.stop();
	  df->run([this] { projectionRetention(); });
	  return false;
	}, ZmFnPtr<&Test::projectionError>{});
      });
    }, ZmFnPtr<&Test::projectionError>{}));
  }

  void projectionRetention() {
    auto first = df->series<Second>()->firstOffset();
    ZdfTestCheck(first && !df->series<First>()->firstOffset());
    auto buffers = ZuTuple{ZuSpan<ZuFixed>{left}, ZuSpan<ZuFixed>{right}};
    df->read<First, Second>(0, buffers, [this, first, buffers](Zdf::ReadResult read) {
      ZdfTestCheck(read.is<Zdf::ReadRange>());
      if (read.is<Zdf::ReadRange>()) {
	const auto range = read.p<Zdf::ReadRange>();
	ZdfTestCheck(range.filled == 2 && range.next == first + 2);
	for (unsigned i = 0; i < 2; ++i) {
	  ZdfTestCheck(left[i].mantissa == int64_t(first + i));
	  ZdfTestCheck(right[i].mantissa == second(first + i));
	}
      }
      df->readBy<First, First, Second>(
	ZuFixed{0, 0}, buffers, [this, first](Zdf::ReadResult matched) {
	  ZdfTestCheck(matched.is<Zdf::ReadRange>());
	  if (matched.is<Zdf::ReadRange>()) {
	    const auto range = matched.p<Zdf::ReadRange>();
	    ZdfTestCheck(!range.filled && range.next == first);
	  }
	  wide = df->follow<First, Second>(0, RetainedRx{first});
	});
    });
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

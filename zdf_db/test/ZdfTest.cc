//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>
#include <atomic>

#include <zof/ZuArray.hh>
#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/Zu_ntoa.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/Zfb.hh>

#include <zof/ZdfDBCompress.hh>
#include <zof/ZdfDBColumn.hh>
#include <zof/ZdfTable.hh>
#include <zof/ZdfDBStore.hh>
#include <zof/ZdfDBString.hh>

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

static ZmAtomic<const char *> failure{};
static ZmAtomic<unsigned> completed{0};

// Worker callbacks record failures for the main thread to report in TAP.
#define ZdfTestCheck(x) do { if (!(x)) failure = #x; } while (0)

// database
ZmRef<ZdbSagaDB> db;

// dataframe store
ZuPtr<ZdfDB::Store> store;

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

using Tbl = ZdfDB::Table;
using TblWriter = ZdfDB::TableWriter<Frame>;
using IntColumn = ZdfDB::Column<ZdfDB::DeltaDecoder<ZdfDB::IntDecoder>>;
using IntCtrl = IntColumn::Reader::Ctrl;
using DecimalColumn = ZdfDB::Column<ZdfDB::DeltaDecoder<ZdfDB::DecimalDecoder>>;
using DecimalCtrl = DecimalColumn::Reader::Ctrl;
using FirstWriter = IntColumn::Writer;
using SecondWriter = DecimalColumn::Writer;

constexpr Zdf::ColIndex First = 0, Second = 1;
constexpr Zdf::ColIndex Wide[]{First, Second};
constexpr Zdf::ColIndex Narrow[]{First};
constexpr ZuSemVer Version{1, 0, 0};

struct Test {
  ZmRef<Tbl>			df;
  TblWriter			tupleWriter;
  ZmRef<ZdfDB::FollowCtrl>	wide, narrow;
  ZmRef<IntColumn::Reader>	scalar;
  ZmRef<DecimalColumn::Reader>	forwarding;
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
    void value(ZdfDB::FollowCtrl &, Zdf::Offset offset, const ZfVTuple &tuple) {
      auto v1 = tuple.schema->fields[0]->get.get<ZfFieldTC::UInt64>(&tuple, 0);
      auto v2 = tuple.schema->fields[1]->get.get<ZfFieldTC::Decimal>(&tuple, 1);
      ZdfTestCheck(test->df->column<DecimalColumn>(Second)->count() > offset);
      ZdfTestCheck(offset == test->expectedWide++ && v1 == offset);
      ZdfTestCheck(v2 == second(offset));
      ++test->wideCalls;
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct NarrowRx {
    Test *test;
    void value(ZdfDB::FollowCtrl &ctrl, Zdf::Offset offset, const ZfVTuple &tuple) {
      auto v = tuple.schema->fields[0]->get.get<ZfFieldTC::UInt64>(&tuple, 0);
      ZdfTestCheck(offset == test->expectedNarrow++ && v == offset);
      ZdfTestCheck(test->df->column<DecimalColumn>(Second)->count() > offset);
      ++test->narrowCalls;
      if (!test->reentrant) return;
      ZdfTestCheck(ctrl.stop() == offset + 1);
      test->tupleWriter.write(Frame{offset + 1, second(offset + 1)});
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };
  struct ScalarRx {
    Test *test;
    void value(IntCtrl &, int128_t v) {
      auto offset = test->expectedScalar++;
      ZdfTestCheck(v == offset);
      ZdfTestCheck(test->df->column<DecimalColumn>(Second)->count() == offset);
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
      test->tupleWriter.stop();
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };

  struct RetainedRx {
    Test		*test;
    Zdf::Offset		first;
    void value(ZdfDB::FollowCtrl &ctrl, Zdf::Offset offset, const ZfVTuple &tuple) {
      auto v1 = tuple.schema->fields[0]->get.get<ZfFieldTC::UInt64>(&tuple, 0);
      auto v2 = tuple.schema->fields[1]->get.get<ZfFieldTC::Decimal>(&tuple, 1);
      ZdfTestCheck(offset == first && v1 == first);
      ZdfTestCheck(v2 == second(first));
      ctrl.stop([test = test] {
	test->wide = {};
	test->df = {};
	completed = 1;
	finish();
      });
    }
    void caughtUp() {
      failure = "projectionRetention caught up before replaying the retained tuple";
      finish();
    }
    void error(ZeException e) { projectionError(ZuMv(e)); }
  };


  template <typename L>
  static void open(ZuCSpan name, L fn) {
    store->openTbl({"unit", Zdf::TableString{name}}, Version,
      ZfSchema<Frame>::instance(), ZdfDB::OpenMode::CreateIfMissing, ZuMv(fn));
  }

  void run() {
    open("decimal_frame", [this](ZmRef<Tbl> frame) { run_opened(ZuMv(frame)); });
  }
  void run_opened(ZmRef<Tbl> df_) {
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

  template <Zdf::ColIndex I, typename Next>
  void frameBusyPrefix(Next next) {
    auto series = df->column<ZuIf<I == First, IntColumn, DecimalColumn>>(I);
    ZdfTestCheck(series->write([this, next](auto held) {
      ZdfTestCheck(!df->write<Frame>(
	[](auto) { failure = "frameBusyPrefix ready callback"; },
	[](ZeException) { failure = "frameBusyPrefix error callback"; }));
      ZdfTestCheck(!held->failed() && held->column());
      if constexpr (I == Second) {
	auto first = df->column<IntColumn>(First);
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
    df->write<Frame>({this, ZmFnPtr<&Test::run_write>{}}, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "data frame write failed";
      finish();
    });
  }
  void run_write(TblWriter w) {
    Frame frame;
    for (uint64_t i = 0; i < 300; i++) { // 1000
      frame.v1 = i == 21 ? 20 : i;
      frame.v2 = second(i);
      ZdfTestCheck(w.write(frame));
    }
    w.stop([this] { run_read1(); });
  }
  void run_read1() {
    const ZdfDB::ReadCol wrong[]{{First, ZuSpan<ZuDecimal>{right}}};
    const ZdfDB::ReadCol selection[]{
      {First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
    };
    auto rejected = [this](const Zdf::TblReaderContext &result) {
      ZdfTestCheck(result.error.is<ZeException>());
      ++readErrors;
    };
    df->read(0, wrong, rejected);
    df->readBy(First, ZuDecimal{20}, selection, rejected);
    df->readBy(First, ZuCmp<int128_t>::null(), selection, rejected);
    df->readBy(First, int128_t{20}, selection, [this](const Zdf::TblReaderContext &result) {
      ZdfTestCheck(readErrors == 3 && !result.error.type());
      if (!result.error.type()) {
	auto filled = result.outRows;
	auto next = result.next;
	ZdfTestCheck(filled == 2 && next == 22);
	ZdfTestCheck(left[0] == 20 && left[1] == 20);
	ZdfTestCheck(right[0] == second(20) && right[1] == second(21));
      }
      run_read2();
    });
  }

  void run_read2() {
    df->column<IntColumn>(First)->find(int128_t{20}, [this](auto &ctrl, int128_t v) {
      auto offset = ctrl.stop() - 1;
      ZdfTestCheck(v == 20);
      df->column<DecimalColumn>(Second)->seek(offset, [this](auto &ctrl, ZuDecimal value) {
	ZdfTestCheck(value == second(20));
	ctrl.stop();
	open("projected_frame", [this](ZmRef<Tbl> frame) { rowNotify(ZuMv(frame)); });
	return false;
      }, ZmFnPtr<&Test::projectionError>{});
      return false;
    }, ZmFnPtr<&Test::projectionError>{});
  }

  auto followWide() {
    return df->follow(Zdf::MaxOffset, Wide,
      [rx = WideRx{this}](
	ZdfDB::FollowCtrl &ctrl, Zdf::Offset offset, const ZfVTuple &tuple
      ) mutable {
	rx.value(ctrl, offset, tuple);
      }, {}, ZmFnPtr<&Test::projectionError>{});
  }

  void rowNotify(ZmRef<Tbl> frame) {
    if (!frame) {
      failure = "tupleNotify frame open failed";
      finish();
      return;
    }
    df = ZuMv(frame);
    expectedWide = expectedNarrow = expectedScalar = df->count();
    wide = followWide();
    narrow = df->follow(Zdf::MaxOffset, Narrow,
      [rx = NarrowRx{this}](
	ZdfDB::FollowCtrl &ctrl, Zdf::Offset offset, const ZfVTuple &tuple
      ) mutable {
	rx.value(ctrl, offset, tuple);
      }, {}, ZmFnPtr<&Test::projectionError>{});
    scalar = df->column<IntColumn>(First)->follow(Zdf::MaxOffset, ScalarRx{this});
    df->run([this] {
      ZdfTestCheck(df->write<Frame>([this](TblWriter w) {
	tupleWriter = ZuMv(w);
	auto first = df->column<IntColumn>(First);
	auto next = df->column<DecimalColumn>(Second);
	bool rolled = false;
	for (unsigned i = 0; i <= ZdfDB::MaxBlkCount && !rolled; ++i) {
	  auto offset = first->count();
	  auto firstBlocks = first->blkCount();
	  auto nextBlocks = next->blkCount();
	  tupleWriter.write(Frame{offset, second(offset)});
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
    tupleWriter.write(Frame{offset, second(offset)});
    ZdfTestCheck(wideCalls == wc + 2 && narrowCalls == nc + 1 && scalarCalls == sc + 2);
    ZdfTestCheck(wide->offset() == offset + 2 && narrow->stopped());
    scalar->stop();
    scalar = {};
    tupleWriter.stop([this] {
      tupleWriter = {};
      standaloneNotify();
    });
  }

  void standaloneNotify() {
    ZdfTestCheck(df->column<IntColumn>(First)->write([this](ZmRef<FirstWriter> first) {
      auto series = df->column<DecimalColumn>(Second);
      ZdfTestCheck(series->write([this, first](ZmRef<SecondWriter> secondWr) {
	auto offset = df->count();
	auto calls = wideCalls;
	ZdfTestCheck(first->write(offset));
	const ZdfDB::ReadCol selection[]{
	  {First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
	};
	df->read(offset - 1, selection,
	  [this, first, secondWr, offset, calls](const Zdf::TblReaderContext &result) {
	    projectionBounds(result, offset);
	    ZdfTestCheck(secondWr->write(second(offset)));
	    ZdfTestCheck(wideCalls == calls);
	    wide->stop();
	    expectedWide = offset + 1;
	    wide = followWide();
	    forwarding = df->column<DecimalColumn>(Second)->follow(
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

  void projectionBounds(const Zdf::TblReaderContext &result, Zdf::Offset offset) {
    ZdfTestCheck(!result.error.type());
    if (result.error.type()) return;
    auto filled = result.outRows;
    auto next = result.next;
    ZdfTestCheck(filled == 2 && next == offset + 1);
    ZdfTestCheck(left[0] == int64_t(offset - 1) && left[1] == int64_t(offset));
    ZdfTestCheck(right[0] == second(offset - 1) && ZuNull(right[1]));
  }

  void rowNotifyFailure() {
    ZdfTestCheck(df->write<Frame>([this](TblWriter w) {
      auto series = df->column<DecimalColumn>(Second);
      tupleWriter = ZuMv(w);
      series->stopWriting([this, series] {
	auto offset = df->count();
	auto calls = wideCalls;
	ZdfTestCheck(!tupleWriter.write({offset, second(offset)}) && writeErrors == 1);
	ZdfTestCheck(wideCalls == calls && wide->offset() == offset);
	ZdfTestCheck(df->count() == offset + 1 && series->count() == offset);
	wide->stop();
	tupleWriter.stop([this, series, offset] {
	  tupleWriter = {};
	  ZdfTestCheck(df->write<Frame>([](auto) {
	    failure = "unaligned writer unexpectedly ready";
	  }, [this](ZeException error) {
	    ZdfTestCheck(!!error);
	    ++writeErrors;
	  }));
	  ZdfTestCheck(writeErrors == 2);
	  ZdfTestCheck(series->write([this, offset](auto wr) {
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
    forwarding = df->column<DecimalColumn>(Second)->follow(Zdf::MaxOffset, StopWriterRx{this});
    df->run([this, offset, calls] {
      ZdfTestCheck(df->write<Frame>([this, offset, calls](TblWriter w) {
	tupleWriter = ZuMv(w);
	tupleWriter.write(Frame{offset, second(offset)});
	ZdfTestCheck(wideCalls == calls + 1 && wide->offset() == offset + 1);
	tupleWriter = {};
	forwarding = {};
	wide->stop();
	seedRetained();
      }, ZmFnPtr<&Test::projectionError>{}));
    });
  }
  void seedRetained() {
    Zdf::TableKey key{"unit", "retained_frame"};
    auto schema = ZfSchema<RetainedSeed>::instance();
    store->openTbl(key, Version, schema, ZdfDB::OpenMode::CreateIfMissing,
      [this, key](ZmRef<Tbl> frame) {
	if (!frame) { failure = "retention seed open"; finish(); return; }
	auto shard = frame->shard();
	ZdfTestCheck(frame->write<RetainedSeed>([this, key, shard](auto writer) {
	  for (uint64_t i = 0; i < 100; ++i)
	    if (!writer.write({i})) return;
	  writer.stop([this, key, shard] {
	    store->run(shard, [this, key] {
	      store->openTbl(key, {1, 1, 0}, ZfSchema<Frame>::instance(), ZdfDB::OpenMode::FindOnly,
		[this](ZmRef<Tbl> frame) { openRetained(ZuMv(frame)); });
	    });
	  });
	}, ZmFnPtr<&Test::projectionError>{}));
      });
  }

  void openRetained(ZmRef<Tbl> frame) {
    if (!frame) {
      failure = "projectionRetention frame open failed";
      finish();
      return;
    }
    df = ZuMv(frame);
    ZdfTestCheck(df->start(Second) == 100);
    if (df->column<DecimalColumn>(Second)->firstOffset()) {
      projectionRetention();
      return;
    }
    ZdfTestCheck(df->write<Frame>([this](TblWriter writer) {
      auto series = df->column<DecimalColumn>(Second);
      for (auto offset = df->count(); series->blkCount() <= ZdfDB::IndexBlkSize; ++offset) {
	if (!writer.write({offset, second(offset)})) return;
      }
      auto offset = df->count();
      if (!writer.write({offset, second(offset)})) return;
      ZdfTestCheck(series->blkCount() == ZdfDB::IndexBlkSize + 1);
      writer.stop([this] {
	auto last = df->count() - 1 - df->start(Second);
	df->column<DecimalColumn>(Second)->seek(last, [this](DecimalCtrl &ctrl, ZuDecimal) {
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
    ZdfTestCheck(df->write<Frame>([this, offset](auto writer) {
      ZdfTestCheck(writer.write({offset, second(offset)}));
      ZdfTestCheck(df->count() == offset + 1);
      writer.stop([this] { projectionRetention(); });
    }, ZmFnPtr<&Test::projectionError>{}));
  }

  void projectionRetention() {
    auto first = df->column<DecimalColumn>(Second)->firstOffset();
    ZdfTestCheck(first && !df->column<IntColumn>(First)->firstOffset());
    first += df->start(Second);
    const ZdfDB::ReadCol buffers[]{
      {First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
    };
    df->read(0, buffers, [this, first](const Zdf::TblReaderContext &read) {
      ZdfTestCheck(!read.error.type());
      if (!read.error.type()) {
	const auto &range = read;
	ZdfTestCheck(range.outRows == 2 && range.next == first + 2);
	for (unsigned i = 0; i < 2; ++i) {
	  ZdfTestCheck(left[i] == int64_t(first + i));
	  ZdfTestCheck(right[i] == second(first + i));
	}
      }
      const ZdfDB::ReadCol selection[]{
	{First, ZuSpan<int128_t>{left}}, {Second, ZuSpan<ZuDecimal>{right}}
      };
      df->readBy(First, int128_t(first), selection,
	[this, first](const Zdf::TblReaderContext &matched) {
	  ZdfTestCheck(!matched.error.type());
	  if (!matched.error.type()) {
	    const auto &range = matched;
	    ZdfTestCheck(range.outRows == 2 && range.next == first + 2);
	  }
	  wide = df->followBy(First, int128_t(first - 1), Wide,
	    [rx = RetainedRx{this, first}](
	      auto &ctrl, Zdf::Offset offset, const ZfVTuple &tuple) mutable {
	      rx.value(ctrl, offset, tuple);
	    }, [rx = RetainedRx{this, first}]() mutable { rx.caughtUp(); },
	    ZmFnPtr<&Test::projectionError>{});
	});
    });
  }
};

struct GuardedTrade {
  ZuDateTime		time;
  ZdfDB::StopFn		stop;
  mutable unsigned	calls = 0;

  ZuCSpan venue() const {
    ++calls;
    if (stop) stop();
    return "rejected";
  }
};
ZfStruct(, GuardedTrade,
  ((venue, RdFn), (Series, Keys<1>),		String),
  (time,	  (Series, Index),		DateTime));

struct TradeSeed {
  ZuDateTime	time;
  uint64_t	seq;
};
ZfStruct(, TradeSeed,
  (time,	(Series, Index),	DateTime),
  (seq,		(Series, Index, Delta),	UInt64));

struct Trade {
  ZuDateTime	time;
  uint64_t	seq;
  ZuCSpan	venue;
  ZuCSpan	message = {};
  ZuBSpan	payload = {};
};
ZfStruct(, Trade,
  (time,	(Series, Index),	DateTime),
  (seq,		(Series, Index, Delta),	UInt64),
  (venue,	(Series, Keys<1>),	String),
  (message,	(Series),		String),
  (payload,	(Series),		Bytes));

struct TradeRange : public ZmHeap<TradeRange>, public ZmPolymorph {
friend inline ZuStringT<"ZdfTest.TradeRange"> ZmHeapID(TradeRange *);

  ZuDateTime	times[1000];
  int32_t	seq[1000];
  ZuCSpan	labels[1000], messages[1000];
  ZuBSpan	bytes[1000];
  uint8_t	narrow[1000];
  ZdfDB::CArray	retained;

  template <typename T>
  void add(Zdf::Table &batch, T *data, unsigned n) {
    batch.columns.push(new Zdf::Column<T>{{data, 0}, this, n});
  }
};

struct VenueTest {
  using Offset = Zdf::Offset;
  using Writer = ZdfDB::TableWriter<Trade>;
  using Error = ZmFnPtr<&Test::projectionError>;
  using Label = ZuCArray<sizeof("V") + Zu_ulen<Offset>()>;
  enum {
    Prefix = 6, History = Prefix + ZdfDB::MaxBlkCount + 1,
    Batch = (ZdfDB::ReadBatch::Size<<1) + 3,
    Sequence = 1, Venue = 2, Message = 3, Payload = 4
  };

  ZmRef<TradeRange>		range;
  unsigned			rangeCalls = 0;
  ZmRef<Tbl>			frame;
  ZmRef<ZdfDB::FollowCtrl>	follower, native, runtime;
  Writer			writer;
  ZuCSpan			labels[Batch + 1], messages[Batch];
  ZuBSpan			payloads[Batch], repeat[Batch];
  Zdf::TableString		first;
  ZuCSpan			slot;
  int128_t			seq[Batch];
  Offset			next = 0, bound = History - 2, runtimeNext = History - 2;
  unsigned			handoffs = 0, errors = 0, stops = 0;
  bool				guarding = false;

  static ZuDateTime stamp(Offset key) { return ZuDateTime{0, int(key)}; }

  static Label label(Offset rank) {
    Label text;
    if (rank < Prefix || rank == Prefix + 1) return text;
    if (rank == Prefix || rank == History) text << "X";
    else text << "V" << ZuBoxed(rank);
    return text;
  }

  void run() {
    store->openTbl({"unit", "guarded_trade"}, Version, ZfSchema<GuardedTrade>::instance(),
      ZdfDB::OpenMode::CreateIfMissing, ZuDateTime{0}, {this, [](VenueTest *self, ZmRef<Tbl> df) {
	if (!df) { failure = "guarded trade open"; finish(); return; }
	self->frame = ZuMv(df);
	self->guard(true);
      }});
  }

  void guard(bool stop) {
    auto accepted = frame->write<GuardedTrade>([this, stop](auto w) {
      GuardedTrade tuple{stop ? stamp(10) : ZuDateTime{}, {}};
      if (stop) tuple.stop = {&w, [](auto w) { w->stop(); }};
      guarding = true;
      // A missing primary timestamp fails before the venue getter runs.
      ZdfTestCheck(!w.write(tuple) && tuple.calls == unsigned(stop));
      guarding = false;
      ZdfTestCheck(w.stopped() && w.failed() == !stop && errors == unsigned(!stop));
      for (const auto &info : frame->columns()) ZdfTestCheck(!info.end());
      ZdfTestCheck(!frame->column<ZdfDB::SymColumn>(0)->dictEntries());
      frame->run([this, stop] {
	if (stop) guard(false);
	else seed();
      });
    }, {this, [](VenueTest *self, ZeException e) {
      if (!self->guarding) { Test::projectionError(ZuMv(e)); return; }
      ZdfTestCheck(!!e);
      ++self->errors;
    }});
    if (!accepted) { failure = "guarded writer busy"; finish(); }
  }

  void seed() {
    using namespace ZdfDB;
    frame = {};
    TableKey key{"unit", "trades"};
    store->openTbl(key, Version, ZfSchema<TradeSeed>::instance(),
      OpenMode::CreateIfMissing, ZuDateTime{0}, [this, key](ZmRef<Tbl> df) {
	if (!df) { failure = "trade seed open"; finish(); return; }
	if (!df->write<TradeSeed>([this, key](auto w) {
	  for (unsigned i = 0; i < Prefix; ++i)
	    if (!w.write({stamp(i<<1), i<<1})) return;
	  w.stop([this, key] {
	    store->run(store->shard(key), [this, key] {
	      store->openTbl(key, {1, 1, 0}, ZfSchema<Trade>::instance(), OpenMode::FindOnly,
		{this, ZmFnPtr<&VenueTest::opened>{}});
	    });
	  });
	}, Error{})) { failure = "trade seed writer busy"; finish(); }
      });
  }

  static Label message(Offset rank) {
    Label text;
    if (rank >= Prefix) text << "M" << ZuBoxed(rank);
    return text;
  }

  static uint8_t payloadByte(Offset rank) { return uint8_t(rank << 3); }

  static bool matches(Offset rank, ZuCSpan text, ZuBSpan bytes) {
    if (text != message(rank)) return false;
    if (rank < Prefix) return !bytes.length();
    return bytes.length() == 1 && bytes[0] == payloadByte(rank);
  }

  bool append(Offset rank) {
    auto text = label(rank);
    auto msg = message(rank);
    auto byte = payloadByte(rank);
    return writer.write({stamp(rank<<1), rank<<1, text, msg, {&byte, 1}});
  }

  void opened(ZmRef<Tbl> df) {
    if (!df) { failure = "trade frame open"; finish(); return; }
    frame = ZuMv(df);
    ZdfTestCheck(frame->start(Venue) == Prefix);
    if (!frame->write<Trade>({this, [](VenueTest *self, Writer w) {
      self->writer = ZuMv(w);
      if (!self->append(Prefix)) return;
      const ZdfDB::ReadCol selection[]{{Venue, ZuSpan<ZuCSpan>{&self->slot, 1}}};
      self->frame->read(Prefix, selection, {self, ZmFnPtr<&VenueTest::grow>{}});
    }}, Error{})) { failure = "trade writer busy"; finish(); }
  }

  void grow(const Zdf::TblReaderContext &result) {
    ZdfTestCheck(!result.error.type() && result.outRows == 1 && slot == "X");
    first = slot;
    for (unsigned i = Prefix + 1; i < History; ++i)
      if (!append(i)) return;
    ZdfTestCheck(first == "X");
    ZdfTestCheck(frame->column<ZdfDB::SymColumn>(Venue)->dictEntries() == History - Prefix - 1);
    auto id = frame->column<ZdfDB::SymColumn>(Venue)->id();
    store->dictTbl()->find<0>(frame->shard(), ZuFwdTuple(id, uint32_t(0)),
      [this](ZdbRowRef<ZdfDB::DB::Dict> row) {
	ZdfTestCheck(row && row->data().code == 0 && row->data().text == first);
	range = new TradeRange;
	ranges(0);
      });
  }

  void ranges(unsigned step) {
    using namespace ZdfDB;
    auto start = step == 0 ? 3 : step == 1 ? History - 30 : step == 2 ? History - 1 : 0;
    auto offset = step == 2 ? 30 : 0;
    auto capacity = step == 0 ? 6 : step == 3 ? 0 : 1000 - offset;
    ZmRef<Zdf::Table> batch = new Zdf::Table;
    range->add(*batch, range->times + offset, step ? 1000 - offset : 8);
    if (step == 5) range->add(*batch, range->narrow, capacity);
    else range->add(*batch, range->seq + offset, capacity);
    range->add(*batch, range->labels + offset, 1000 - offset);
    range->add(*batch, range->messages + offset, 1000 - offset);
    range->add(*batch, range->bytes + offset, 1000 - offset);
    if (step == 6) batch->columns[Sequence]->owner = {};
    auto done = [this, batch, step, start, capacity, offset](const TblReaderContext &result) {
      ZdfTestCheck(rangeCalls++ == step);
      auto n = step == 0 ? 6 : step == 1 ? 30 : step == 2 ? 1 : 0;
      ZdfTestCheck(bool(result.error.type()) == (step >= 5));
      ZdfTestCheck(result.next == (step == 4 ? History : start + n));
      ZdfTestCheck(batch->rows == n && result.outRows == n);
      ZdfTestCheck(batch->columns[Sequence]->size == capacity);
      for (const auto &column : batch->columns)
	ZdfTestCheck(column->data.cdispatch([n](auto, auto span) { return span.length() == n; }));
      auto text = batch->columns[Message];
      ZdfTestCheck(text->data.p<ZuSpan<ZuCSpan>>().data() == range->messages + offset);
      text->retain(range->retained);
      if (!n) ZdfTestCheck(!range->retained.length());
      for (unsigned i = 0; i < n; ++i) {
	auto j = i + offset;
	auto rank = start + i;
	ZdfTestCheck(range->times[j] == stamp(rank<<1) && range->seq[j] == (rank<<1));
	ZdfTestCheck(range->labels[j] == label(rank));
	ZdfTestCheck(matches(rank, range->messages[j], range->bytes[j]));
      }
      if (step == 2) ZdfTestCheck(range->seq[0] == ((History - 30)<<1));
      frame->run([this, step] {
	if (step == 0) ZdfTestCheck(range->messages[3] == "M6");
	if (step == 6) { range = {}; project(0); }
	else ranges(step + 1);
      });
    };
    if (!step) frame->readTime(stamp(start<<1), batch, ZuMv(done));
    else if (step == 1) frame->readBy(Sequence, int128_t(start<<1), batch, ZuMv(done));
    else frame->read(step == 4 ? MaxOffset : start, batch, ZuMv(done));
  }

  void project(unsigned query) {
    using namespace ZdfDB;
    const ReadCol inputs[]{
      {Venue, ZuSpan<ZuCSpan>{labels}}, {Sequence, ZuSpan<int128_t>{seq}},
      {Payload, ZuSpan<ZuBSpan>{payloads}},
      {Message, ZuSpan<ZuCSpan>{messages}},
      {Payload, ZuSpan<ZuBSpan>{repeat}}
    };
    if (!query) {
      const ReadCol wrong[]{{Venue, ZuSpan<int128_t>{seq}}};
      TblReadFn rejected{this, [](VenueTest *self, const TblReaderContext &result) {
	ZdfTestCheck(result.error.type());
	++self->errors;
      }};
      frame->read(0, wrong, rejected);
      frame->readBy(Venue, ZuCSpan{"X"}, inputs, rejected);
      const ReadCol wrongBytes[]{{Payload, ZuSpan<ZuCSpan>{messages}}};
      frame->read(0, wrongBytes, rejected);
      frame->readBy(Payload, ZuBSpan{}, inputs, rejected);
      ZdfTestCheck(errors == 5);
    }
    labels[Batch] = labels[Batch - 1] = "guard";
    Offset firstRank = query == 2 ? History - Batch + 1 : 0;
    auto done = [this, query, firstRank](const TblReaderContext &result) {
      unsigned n = Batch - (query == 2);
      if (result.error.type()) { Test::projectionError(result.error.p<1>()); return; }
      ZdfTestCheck(result.outRows == n && result.next == firstRank + n);
      ZdfTestCheck(labels[n] == "guard" && labels[Batch] == "guard");
      for (unsigned i = 0; i < n; ++i) {
	auto rank = firstRank + i;
	ZdfTestCheck(labels[i] == label(rank) && seq[i] == int128_t(rank<<1));
	ZdfTestCheck(matches(rank, messages[i], payloads[i]));
	ZdfTestCheck(payloads[i] == repeat[i] && payloads[i].data() == repeat[i].data());
      }
      if (query == 2) bulkReplay();
      else project(query + 1);
    };
    switch (query) {
      case 0: frame->read(firstRank, inputs, ZuMv(done)); break;
      case 1: frame->readBy(Sequence, int128_t(0), inputs, ZuMv(done)); break;
      case 2: frame->readTime(stamp((firstRank<<1) - 1), inputs, ZuMv(done)); break;
    }
  }

  void bulkReplay() {
    const ZdfDB::ReadCol inputs[]{
      {Venue, ZuSpan<ZuCSpan>{labels}}, {Sequence, ZuSpan<int128_t>{seq}},
      {Payload, ZuSpan<ZuBSpan>{payloads}},
      {Message, ZuSpan<ZuCSpan>{messages}},
      {Payload, ZuSpan<ZuBSpan>{repeat}}
    };
    follower = frame->followTime(stamp(0), inputs,
      [this](ZdfDB::FollowCtrl &ctrl, ZdfDB::ReadRange range) {
	const auto &progress = ctrl.context();
	ZdfTestCheck(!progress.error.type() && progress.next == range.next &&
	  progress.outRows == range.next && progress.inRows == progress.outRows &&
	  !progress.rounded && !progress.clamped && !progress.nulled && !progress.zeroed);
	ZdfTestCheck(range.next == next + range.filled && labels[Batch] == "guard");
	ZdfTestCheck(range.filled == Batch || range.next == History);
	for (unsigned i = 0; i < range.filled; ++i, ++next) {
	  ZdfTestCheck(labels[i] == label(next) && seq[i] == int128_t(next<<1));
	  ZdfTestCheck(matches(next, messages[i], payloads[i]));
	  ZdfTestCheck(payloads[i] == repeat[i] && payloads[i].data() == repeat[i].data());
	}
      }, [this] {
	ZdfTestCheck(next == History);
	follower->stop([this] {
	  next = 0;
	  replay();
	});
      }, Error{});
  }

  void replay() {
    const Zdf::ColIndex inputs[]{Venue, Sequence};
    follower = frame->followTime(stamp(0), inputs,
      {this, ZmFnPtr<&VenueTest::value>{}},
      {this, [](VenueTest *self) {
	ZdfTestCheck(!self->handoffs++ && self->next == History);
	self->followBindings();
      }}, Error{});
  }

  void value(ZdfDB::FollowCtrl &ctrl, Offset rank, const ZfVTuple &tuple) {
    auto view = tuple.schema->fields[0]->get.get<ZfFieldTC::String>(&tuple, 0);
    auto seq = tuple.schema->fields[1]->get.get<ZfFieldTC::UInt64>(&tuple, 1);
    ZdfTestCheck(rank == next++ && view == label(rank) && seq == (rank<<1));
    if (rank == Prefix) {
      ctrl.pause();
      frame->run({this, [](VenueTest *self) {
	ZdfTestCheck(self->follower->paused() && self->next == Prefix + 1 && !self->handoffs);
	self->follower->resume();
      }});
    } else if (rank == History) {
      ZdfTestCheck(view == first);
      ZdfTestCheck(append(rank + 1));
      ZdfTestCheck(view == "X");
      ZdfTestCheck(tuple.schema->fields[0]->get.get<ZfFieldTC::String>(&tuple, 0) == view);
    }
  }

  void followBindings() {
    ZdfDB::CaughtUpFn caughtUp{this, [](VenueTest *self) {
      if (++self->handoffs == 3)
	self->frame->run({self, ZmFnPtr<&VenueTest::live>{}});
    }};
    native = frame->follow<Trade>(bound,
      {this, [](VenueTest *self, Offset rank, const Trade &tuple) {
	auto original = self->bound++;
	ZdfTestCheck(rank == original + (original >= History + 3 ? 3 : 0));
	ZdfTestCheck(tuple.venue == label(original));
	ZdfTestCheck(tuple.seq == original<<1 && tuple.time == stamp(original<<1));
	ZdfTestCheck(matches(original, tuple.message, tuple.payload));
      }}, caughtUp, Error{});
    auto factory = frame->factory();
    runtime = frame->follow(runtimeNext,
      [this, factory](Offset rank, const ZfVTuple &tuple) {
	auto venue = factory->fields[Venue]->get.get<ZfFieldTC::String>(&tuple, Venue);
	ZdfTestCheck(rank == runtimeNext++ && venue == label(rank));
	ZdfTestCheck(factory->fields[Sequence]->get.get<ZfFieldTC::UInt64>(
	  &tuple, Sequence) == rank<<1);
      }, caughtUp, Error{});
  }

  void live() {
    ZdfTestCheck(bound == History && runtimeNext == History);
    auto msg = message(History);
    auto byte = payloadByte(History);
    writer.insertAt(History, {stamp(History<<1), History<<1, "X", msg, {&byte, 1}},
      {this, ZmFnPtr<&VenueTest::appended>{}});
  }

  void appended(ZdfDB::LocateResult result) {
    if (result.type()) { Test::projectionError(ZuMv(result.p<1>())); return; }
    ZdfTestCheck(result.p<0>() == History + 1 && next == History + 2);
    follower->pause();
    if (!append(History + 2)) return;
    ZdfTestCheck(next == History + 2);
    follower->resume();
    ZdfTestCheck(next == History + 3 && handoffs == 3 && bound == next && runtimeNext == next);
    runtime->stop();
    runtime = {};
    follower->stop();
    follower = {};
    writer.insertAt(2, {stamp(20), 20, "discard"}, {this, ZmFnPtr<&VenueTest::rejected>{}});
  }

  void rejected(ZdfDB::LocateResult result) {
    ZdfTestCheck(result.type() && frame->count() == History + 3);
    auto series = frame->column<ZdfDB::SymColumn>(Venue);
    ZdfTestCheck(series->dictEntries() == History - Prefix + 1);
    writer.insertAt(2, {stamp(3), 3, {}}, {this, ZmFnPtr<&VenueTest::implicit>{}});
  }

  void implicit(ZdfDB::LocateResult result) {
    if (result.type()) { Test::projectionError(ZuMv(result.p<1>())); return; }
    ZdfTestCheck(result.p<0>() == 3 && frame->start(Venue) == Prefix + 1);
    Label text{"XNYS"};
    writer.insertAt(1, {stamp(1), 1, text}, {this, ZmFnPtr<&VenueTest::materialized>{}});
    text[0] = '?';
  }

  void materialized(ZdfDB::LocateResult result) {
    if (result.type()) { Test::projectionError(ZuMv(result.p<1>())); return; }
    ZdfTestCheck(result.p<0>() == 2 && frame->start(Venue) == 1);
    // The time and sequence blocks rolled over at the count limit.
    constexpr Offset key = ((ZdfDB::MaxBlkCount - 2)<<1) - 1;
    writer.insertAt(ZdfDB::MaxBlkCount, {stamp(key), key, "BATS"},
      {this, ZmFnPtr<&VenueTest::seam>{}});
  }

  void seam(ZdfDB::LocateResult result) {
    if (result.type()) { Test::projectionError(ZuMv(result.p<1>())); return; }
    ZdfTestCheck(result.p<0>() == ZdfDB::MaxBlkCount + 1);
    ZdfTestCheck(frame->count() == History + 6 && next == History + 3);
    ZdfTestCheck(bound == History + 3 && native->context().next == History + 6);
    ZdfTestCheck(native->context().outRows == 5);
    if (!append(History + 3)) return;
    ZdfTestCheck(bound == History + 4 && native->context().outRows == 6);
    ZdfTestCheck(native->stop() == History + 7 && native->context().next == History + 7);
    native = {};
    next = 1;
    const Zdf::ColIndex inputs[]{Venue, Sequence};
    follower = frame->follow(next, inputs,
      {this, ZmFnPtr<&VenueTest::replayEdit>{}}, {}, Error{});
  }

  void replayEdit(ZdfDB::FollowCtrl &ctrl, Offset rank, const ZfVTuple &tuple) {
    auto view = tuple.schema->fields[0]->get.get<ZfFieldTC::String>(&tuple, 0);
    auto key = tuple.schema->fields[1]->get.get<ZfFieldTC::UInt64>(&tuple, 1);
    ZdfTestCheck(rank == next++);
    if (rank == 1) ZdfTestCheck(key == 1 && view == "XNYS");
    else if (rank == 3) ZdfTestCheck(key == 3 && !view.length());
    else if (rank == ZdfDB::MaxBlkCount) {
      ZdfTestCheck(key == ((ZdfDB::MaxBlkCount - 2)<<1) - 1 && view == "BATS");
    } else {
      auto original = rank - 1 - (rank > 3) - (rank > ZdfDB::MaxBlkCount);
      ZdfTestCheck(key == (original<<1) && view == label(original));
      if (original == Prefix) ZdfTestCheck(view == first);
    }
    if (rank != History + 6) return;
    ZdfTestCheck(next == frame->count() && handoffs == 3);
    ctrl.stop({this, ZmFnPtr<&VenueTest::close>{}});
  }

  void close() {
    follower = {};
    writer.stop({this, [](VenueTest *self) {
      // Drain store writes and the evictions they post back to this shard.
      mx->run([self] {
	store->run(0, [self] { self->cancel(); });
      }, mx->sid("zdb_store"));
    }});
  }

  void cancel() {
    auto id = frame->column<ZdfDB::SymColumn>(Venue)->id();
    store->blkDataTbl()->evict<0>(frame->shard(), ZuFwdTuple(id, Zdf::BlkOffset(0)));
    const Zdf::ColIndex inputs[]{Venue};
    follower = frame->follow(Prefix, inputs, [](ZdfDB::FollowCtrl &, Offset, const ZfVTuple &) {
      failure = "cancelled tuple delivered";
    }, [] { failure = "cancelled reader caught up"; }, Error{});
    follower->pause();
    frame->run({this, [](VenueTest *test) {
      test->follower->resume();
      test->follower->stop({test, [](VenueTest *self) {
	++self->stops;
	self->frame->run({self, ZmFnPtr<&VenueTest::stopped>{}});
      }});
      ZdfTestCheck(!test->stops);
    }});
  }

  void stopped() {
    ZdfTestCheck(stops == 1 && !follower->context().outRows);
    follower = {};
    frame = {};
    completed = 1;
    finish();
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

  VenueTest venues;
  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(module, getenv("ZDB_CONNECT"), true);
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new zdftest::SagaDB();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    auto limits = ZdfDB::Store::dbCf(cf, dbCf);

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

    store = new ZdfDB::Store{};
    store->init(db, limits);
    Zdb_::SagaDefs defs;
    ZdfDB::Store::addSagas(defs);
    db->sagas(ZuMv(defs));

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
      if (completed && !failure && !interrupted) {
	finished = 0;
	completed = 0;
	venues.run();
	waitFor(finished);
      }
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

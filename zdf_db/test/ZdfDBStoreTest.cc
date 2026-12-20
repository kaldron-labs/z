//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)


#include <atomic>

#include <zof/ZuHash.hh>
#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZuUnroll.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>

#include <zof/ZfJSON.hh>

#include <zof/ZiLog.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/ZdfDBStore.hh>
#include <zof/ZdfDBTest.hh>

#include "ZdfTestCf.hh"
#include "ZdfTestBatch.hh"
#include "ZiTest.hh"

// database
ZmRef<ZdbSagaDB> db;

using namespace ZuTestUtil;

static ZmAtomic<unsigned> opened{0};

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

using TableRef = ZmRef<ZdfDB::Table>;
using Mode = ZdfDB::OpenMode::T;

struct HistoricalRow {
  ZuDateTime	primary;
  ZuDateTime	source;
};
ZfStruct(, HistoricalRow,
  (primary,	(Ctor<0>, Series, Index),			DateTime),
  (source,	(Ctor<1>, Series, Deflt<1546300800>),		DateTime));

struct ConstantRow {
  Zdf::TableString	symbol;
  Zdf::TableString	currency;
  ZuDecimal		tick;
  int128_t		maximum;
  double		multiplier;
  double		close;
  ZuCSpan		venue;
};
ZfStruct(, ConstantRow,
  (symbol,	(Keys<0>),		String),
  (currency,,				String),
  (tick,,				Decimal),
  (maximum,,				Int128),
  (multiplier,,				Float),
  (close,	(Series),		Float),
  (venue,	(Series, Keys<1>),	String));

struct IDRow {
  Zdf::TableString	symbol;
  double		close;
};
ZfStruct(, IDRow,
  (symbol,	(Keys<0>),	String),
  (close,	(Series),	Float));

struct ExtendedRow {
  ZuDateTime	primary;
  ZuDateTime	source;
  ZuDateTime	extra;
};
ZfStruct(, ExtendedRow,
  (primary,	(Ctor<0>, Series, Index),	DateTime),
  (source,	(Ctor<1>, Series),		DateTime),
  (extra,	(Ctor<2>, Series),		DateTime));

struct BadOrder {
  ZuDateTime	primary;
  ZuDateTime	extra;
  ZuDateTime	source;
};
ZfStruct(, BadOrder,
  (primary,	(Ctor<0>, Series, Index),	DateTime),
  (extra,	(Ctor<1>, Series),		DateTime),
  (source,	(Ctor<2>, Series),		DateTime));

struct SourceRow {
  ZuDateTime	source;
};
ZfStruct(, SourceRow,
  (source,	(Ctor<0>, Series),		DateTime));

struct SourcePrimary {
  ZuDateTime	source;
  ZuDateTime	primary;
};
ZfStruct(, SourcePrimary,
  (source,	(Series),		DateTime),
  (primary,	(Series, Index),	DateTime));

struct Native {
  double	foo;
  unsigned	ignored = 17;
  double	bar;
};
ZfStruct(, Native,
  (foo,		(Series, Mutable),	Float),
  (ignored,,				UInt32),
  (bar,		(Series, Mutable),	Float));

struct Presentation {
  double	foo;
  double	bar;
};
ZfStruct(, (Presentation, JSON),
  (foo, (Series, Deflt<1>, (Range<-10, 10>), JSON::String<ZuFmt::FP<4>>),	Float),
  (bar, (Series),								Float));

struct Reordered {
  double	bar;
  double	foo;
};
ZfStruct(, Reordered,
  (bar,		(Series),	Float),
  (foo,		(Series),	Float));

struct GetterOnly {
  double	value;
  double foo() const { return value; }
};
ZfStruct(, GetterOnly,
  ((foo, RdFn), (Series), Float));

struct Tick {
  double	price;
};
ZfStruct(, Tick, (price, (Series), Float));

struct VenueTick {
  Zdf::TableString	venue;
  Zdf::TableString	market;
  uint128_t		quantity;
  double		price;
};
ZfStruct(, VenueTick,
  (price,	(Series),		Float),
  (venue,	(Series, Keys<1>),	String),
  (market,	(Series, Keys<1>),	String),
  (quantity,	(Series),		UInt128));

struct VenueGetters {
  unsigned	venueCalls = 0;
  unsigned	marketCalls = 0;
};

struct VenueInput {
  uint128_t	quantity;
  ZuCSpan	value;
  ZuCSpan	code;
  VenueGetters	*calls;
  double	price;

  ZuCSpan venue() const { ++calls->venueCalls; return value; }
  ZuCSpan market() const { ++calls->marketCalls; return code; }
};
ZfStruct(, VenueInput,
  (price,		(Series),		Float),
  ((venue, RdFn),	(Series, Keys<1>),	String),
  ((market, RdFn),	(Series, Keys<1>),	String),
  (quantity,		(Series),		UInt128));

struct TickSize {
  double	price;
  int64_t	signedSize;
  uint64_t	unsignedSize;
};
ZfStruct(, TickSize,
  (price,	(Series),		Float),
  (signedSize,	(Series),		Int64),
  (unsignedSize,	(Series),	UInt64));

struct InsertTickSize {
  double	price;
  int64_t	signedSize;
  uint64_t	unsignedSize;
};
ZfStruct(, InsertTickSize,
  (price,		(Series),		Float),
  (signedSize,		(Series, Index),	Int64),
  (unsignedSize,	(Series),		UInt64));

struct ProjectionQuantity {
  uint8_t	quantity;
};
ZfStruct(, ProjectionQuantity, (quantity, (Series), UInt8));

struct IntegerRow {
  int128_t	signedWide;
  uint128_t	unsignedWide;
  int64_t	signedLarge;
  uint64_t	unsignedLarge;
  int32_t	signedWord;
  uint32_t	unsignedWord;
  int16_t	signedShort;
  uint16_t	unsignedShort;
  int8_t	signedByte;
  uint8_t	unsignedByte;
};
ZfStruct(, IntegerRow,
  (signedWide,	 (Series),		Int128),
  (unsignedWide, (Series),		UInt128),
  (signedLarge,	 (Series, Delta2),	Int64),
  (unsignedLarge,(Series, Delta2),	UInt64),
  (signedWord,	 (Series, Delta),	Int32),
  (unsignedWord, (Series, Delta),	UInt32),
  (signedShort,	 (Series),		Int16),
  (unsignedShort,(Series),		UInt16),
  (signedByte,	 (Series),		Int8),
  (unsignedByte, (Series),		UInt8));

struct CheckedGetters {
  ZmFn<void()>	stop;
  unsigned	firstCalls = 0;
  unsigned	secondCalls = 0;

  uint128_t first(uint128_t value) {
    ++firstCalls;
    if (stop) stop();
    return value;
  }
  uint128_t second(uint128_t value) {
    ++secondCalls;
    return value;
  }
};

struct CheckedRow {
  uint128_t		firstValue;
  uint128_t		secondValue;
  double		price;
  CheckedGetters	*getters;

  uint128_t first() const { return getters->first(firstValue); }
  uint128_t second() const { return getters->second(secondValue); }
};
ZfStruct(, CheckedRow,
  (price,	   (Series),	Float),
  ((first, RdFn),  (Series),	UInt128),
  ((second, RdFn), (Series),	UInt128));

struct TimedCheckedRow {
  uint128_t	first;
  uint128_t	second;
  double	price;
  ZuDateTime	event;
};
ZfStruct(, TimedCheckedRow,
  (event,	(Series, Index),	DateTime),
  (price,	(Series),		Float),
  (first,	(Series),		UInt128),
  (second,	(Series),		UInt128));

template <typename T, typename L>
static auto onShard(ZdfDB::Shard shard, L start)
{
  return ZmBlock<T>{}([shard, start = ZuMv(start)](auto done) mutable {
    store->run(shard, [start = ZuMv(start), done = ZmFn<void(T)>{ZuMv(done)}]() mutable {
      start(done);
    });
  });
}

static TableRef open(const Zdf::TableKey &key)
{
  return ZmBlock<TableRef>{}([&key](auto done) { store->openTbl(key, ZuMv(done)); });
}

template <typename Tuple>
static TableRef open(
  const Zdf::TableKey &key, ZuSemVer version,
  Mode mode = ZdfDB::OpenMode::CreateIfMissing, ZuUnion<void, ZuDateTime> epoch = {})
{
  return ZmBlock<TableRef>{}([&key, version, mode, epoch](auto done) {
    store->openTbl(key, version, ZfSchema<Tuple>::instance(), mode, epoch, ZuMv(done));
  });
}

template <typename Schema, typename L>
static bool append(
  const TableRef &frame, Schema *schema, L write,
  unsigned expectedErrors = 0, Zdf::Event *failure = nullptr)
{
  if (!frame) return false;
  unsigned errors = 0;
  bool acquired = false;
  return onShard<bool>(frame->shard(), [
    frame, schema, write = ZuMv(write), expectedErrors, failure, &acquired, &errors
  ](auto done) mutable {
    if (!frame->write(schema, [
      schema, write = ZuMv(write), done, expectedErrors, &acquired, &errors
    ](ZmRef<ZdfDB::TblWriter> w) mutable {
      ZdfDB::TableWriter<typename Schema::Object> writer{ZuMv(w), schema};
      acquired = true;
      auto ok = write(writer);
      writer.stop([done, ok, expectedErrors, &errors] {
	done(ok == !expectedErrors && errors == expectedErrors);
      });
    }, [done, failure, &acquired, &errors](ZeException error) {
      if (!acquired) {
	ZiLogEvent(ZuMv(error));
	done(false);
      } else {
	if (failure) *failure = ZuMv(error);
	++errors;
      }
    })) done(false);
  });
}

template <typename Tuple, typename L>
static bool append(const TableRef &frame, L write, unsigned expectedErrors = 0)
{
  return append(frame, ZfSchema<Tuple>::instance(), ZuMv(write), expectedErrors);
}

static auto ns(int64_t n) { return ZuTime{0, n}; }

static bool timeOffsets(
  const TableRef &frame, unsigned i, ZuDateTime epoch, ZuSpan<const int64_t> expected)
{
  using namespace ZdfDB;
  if (!frame) return false;
  auto series = frame->column<TimeColumn>(i);
  if (!series || series->epoch() != epoch) return false;
  ZuDecimal values[4];
  auto result = onShard<ReadResult>(frame->shard(), [
    series, &values, expected
  ](auto done) {
    series->read(0, {values, expected.length()}, [done](ReadResult result) {
      done(ZuMv(result));
    });
  });
  if (!result.is<ReadRange>() || result.p<ReadRange>().filled != expected.length())
    return false;
  for (unsigned n = 0; n < expected.length(); ++n)
    if (values[n] != TimeColumn::decimalOffset(expected[n]) ||
	series->time(values[n]) != epoch + ns(expected[n]))
      return false;
  return true;
}

static void historicalEpoch()
{
  ZuTestScope(historicalEpoch);
  Zdf::TableKey key{"test", "history"};
  const ZuDateTime epoch{1980, 1, 1};
  const int64_t primary[]{100, 250}, source[]{80, 0};
  auto frame = open<HistoricalRow>(key, {1, 0, 0}, ZdfDB::OpenMode::CreateIfMissing, epoch);
  ZuCheck(append<HistoricalRow>(frame, [epoch](auto &writer) {
    return writer.write({epoch + ns(100), epoch + ns(80)}) &&
      writer.write({epoch + ns(250), epoch});
  }));
  frame = {};
  frame = open(key);
  ZuCheck(timeOffsets(frame, 0, epoch, primary) && timeOffsets(frame, 1, epoch, source));

  auto defaults = open<HistoricalRow>({"test", "default"}, {1, 0, 0});
  const ZuDateTime earliest{2019, 1, 1};
  ZuCheck(defaults && defaults->epoch() == earliest &&
    defaults->column<ZdfDB::TimeColumn>(0)->epoch() == earliest &&
    defaults->column<ZdfDB::TimeColumn>(1)->epoch() == earliest);

  auto zero = open<HistoricalRow>(
    {"test", "zero"}, {1, 0, 0}, ZdfDB::OpenMode::CreateIfMissing, ZuDateTime{0});
  ZuCheck(append<HistoricalRow>(zero, [](auto &writer) {
    return writer.write({ns(100), ns(80)}) && writer.write({ns(250), ns(0)});
  }));
  ZuCheck(timeOffsets(zero, 0, ZuDateTime{0}, primary) &&
    timeOffsets(zero, 1, ZuDateTime{0}, source));
}

static void frameConstants()
{
  ZuTestScope(frameConstants);
  using namespace ZdfDB;
  namespace TC = ZfFieldTC;
  const TableKey key{"const", "AAPL"};
  auto schema = ZfSchema<ConstantRow>::instance();
  const auto tick = ZuDecimal{ZuDecimal::Unscaled{ZuDecimal::maximum()}};
  const auto maximum = ZuCmp<int128_t>::maximum();
  ConstantRow values{"AAPL", "USD", tick, maximum, -0.0, 12.5, "XNAS"};
  auto openValues = [&key, schema](const ConstantRow &tuple) {
    return ZmBlock<TableRef>{}([&key, schema, &tuple](auto done) {
      store->openTbl(key, {1, 0, 0}, schema, OpenMode::CreateIfMissing, {}, &tuple, ZuMv(done));
    });
  };
  auto frame = openValues(values);
  ZuCheck(frame && frame->idField() && frame->idField()->id == "symbol");
  if (!frame) return;
  ZuCheck(append(frame, schema, [&values](auto &writer) {
    if (!writer.write(values)) return false;
    values.venue = "ARCX";
    return writer.write(values);
  }));
  ZuCheck(openValues(values) == frame);
  auto changed = values;
  changed.currency = "EUR";
  ZuCheck(!openValues(changed));
  changed = values;
  changed.symbol = "MSFT";
  ZuCheck(!openValues(changed));
  frame = {};
  frame = open(key);
  ZuCheck(frame && frame->constants() && frame->key().name == "AAPL");
  if (!frame || !frame->constants()) return;
  const auto &layout = *frame->schema();
  auto tuple = frame->constants();
  auto symbol = layout.lookup("symbol");
  auto currency = layout.lookup("currency");
  auto decimal = layout.lookup("tick");
  auto integer = layout.lookup("maximum");
  auto floating = layout.lookup("multiplier");
  ZuCheck(symbol >= 0 && currency >= 0 && decimal >= 0 && integer >= 0 && floating >= 0);
  if (symbol < 0 || currency < 0 || decimal < 0 || integer < 0 || floating < 0) return;
  ZuCheck(layout.fields[symbol]->get.get<TC::String>(tuple, symbol) == "AAPL");
  ZuCheck(layout.fields[currency]->get.get<TC::String>(tuple, currency) == "USD");
  ZuCheck(layout.fields[decimal]->get.get<TC::Decimal>(tuple, decimal) == tick);
  ZuCheck(layout.fields[integer]->get.get<TC::Int128>(tuple, integer) == maximum);
  ZuCheck((ZuPun<double, uint64_t>(layout.fields[floating]->get.get<TC::Float>(
    tuple, floating)).out == (uint64_t(1) << 63)));
  ZuCheck(onShard<bool>(frame->shard(), [frame](auto done) {
    done(frame->count() == 2 && frame->columns().length() == 2 &&
      frame->columns()[0].field->id == "close" &&
      frame->columns()[1].field->id == "venue" &&
      frame->column<SymColumn>(1) && frame->column<SymColumn>(1)->dictEntries() == 2);
  }));

  auto idOnly = open<IDRow>({"const", "MSFT"}, {1, 0, 0});
  ZuCheck(idOnly && idOnly->idField() && idOnly->constants() &&
    idOnly->idField()->get.get<TC::String>(idOnly->constants(), 0) == "MSFT");

  ZfFactory factory;
  factory.addField(factory.addType(TC::CString), "currency");
  factory.addField(factory.addType(TC::Float), "close", ZfVFieldProp::Series());
  factory.finish();
  auto constants = ZfLocal(&factory);
  factory.fields[0]->set.set<TC::CString>(constants.ptr(), 0, "USD");
  auto rejected = ZmBlock<TableRef>{}([&factory, &constants](auto done) {
    store->openTbl({"const", "cstring"}, {1, 0, 0}, &factory,
	OpenMode::CreateIfMissing, {}, constants.ptr(), ZuMv(done));
  });
  ZuCheck(!rejected);
}

struct Measurements {
  bool		active;
  ZuTime	elapsed;
  ZuDateTime	event;
};
ZfStruct(, Measurements,
  (active,	(Series),		Bool),
  (elapsed,	(Series),		Time),
  (event,	(Series, Index),	DateTime));

static void timeAndDuration()
{
  ZuTestScope(timeAndDuration);
  using namespace ZdfDB;
  namespace TC = ZfFieldTC;
  const ZuDateTime epoch{2001, 1, 1};
  const auto last = epoch + ZuTime{INT64_MAX/1000000000, INT64_MAX % 1000000000};
  TableKey key{"test", "measurements"};
  auto frame = open<Measurements>(key, {1, 0, 0}, OpenMode::CreateIfMissing, epoch);
  ZuCheck(frame);
  if (!frame) return;
  const Measurements rows[]{
    {false, ZuTime{0}, epoch},
    {true, ZuTime{-2, 750000000}, epoch + ns(1)},
    {false, {}, last}
  };
  ZuCheck(append<Measurements>(frame, [&rows](auto &writer) {
    return writer.write(rows[0]) && writer.write(rows[1]);
  }));
  auto factory = frame->factory();
  ZuCheck(append(frame, factory, [factory, &rows](auto &writer) {
    auto tuple = ZfLocal(factory);
    factory->fields[0]->set.set<TC::Bool>(tuple.ptr(), 0, rows[2].active);
    factory->fields[1]->set.set<TC::Time>(tuple.ptr(), 1, rows[2].elapsed);
    factory->fields[2]->set.set<TC::DateTime>(tuple.ptr(), 2, rows[2].event);
    return writer.write(*tuple);
  }));
  for (auto bad : {ZuDateTime{}, epoch - ns(1), last + ns(1)}) {
    ZuCheck(append<Measurements>(frame, [bad](auto &writer) {
      return writer.write({true, ZuTime{1}, bad});
    }, 1));
    ZuCheck(onShard<bool>(frame->shard(), [frame](auto done) {
      for (const auto &info : frame->columns())
	if (info.end() != 3) { done(false); return; }
      done(true);
    }));
  }
  frame = {};
  frame = open(key);
  ZuCheck(frame && frame->epoch() == epoch);
  if (!frame) return;
  unsigned seen = 0;
  bool ok = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &rows, &seen, &ok](auto done) {
    frame->read<Measurements>(0, 4, [&rows, &seen, &ok](Offset i, const Measurements &row) {
      ok &= i == seen++ && i < 3 && row.active == rows[i].active &&
	row.elapsed == rows[i].elapsed && row.event == rows[i].event;
    }, [&seen, &ok, done](const TblReaderContext &r) {
      done(ok && seen == 3 && !r.error.type() && r.inRows == 3 && r.outRows == 3 &&
	r.next == 3 && !r.rounded && !r.clamped && !r.nulled && !r.zeroed);
    });
  }));
  ZuCheck(onShard<bool>(frame->shard(), [frame](auto done) {
    frame->scan(ZfSchema<Measurements>::instance(), 0, 3,
      [](Offset i, ZuDateTime, const void *) -> Event {
	if (i == 1) return ZeEXCEPT(Error, "ZdfDBStoreTest", "scan interrupted");
	return {};
      }, [done](const TblReaderContext &r) {
	done(r.error.type() && r.inRows == 3 && r.outRows == 1 && r.next == 1 &&
	  !r.rounded && !r.clamped && !r.nulled && !r.zeroed);
      });
  }));
}

static void timeFloor()
{
  ZuTestScope(timeFloor);
  using namespace ZdfDB;
  const ZuDateTime epoch{1980, 1, 1};
  auto frame = open<HistoricalRow>(
    {"test", "floor"}, {1, 0, 0}, OpenMode::CreateIfMissing, epoch);
  ZuCheck(append<HistoricalRow>(frame, [epoch](auto &writer) {
    return writer.write({epoch, epoch}) && writer.write({epoch + ns(1), epoch - ns(1)});
  }, 1));
  ZuCheck(frame && onShard<bool>(frame->shard(), [frame](auto done) {
    done(frame->column<TimeColumn>(0)->count() == 1 &&
      frame->column<TimeColumn>(1)->count() == 1);
  }));
}

static void nativeAndRuntime()
{
  ZuTestScope(nativeAndRuntime);
  using namespace ZdfDB;
  TableKey key{"test", "native"};
  auto frame = open<Native>(key, {1, 0, 0});
  ZuCheck(frame && frame->colIndex("foo") == 0 && frame->colIndex("bar") == 1);
  ZuCheck(append<Native>(frame, [](auto &writer) { return writer.write({1., 99, 2.}); }));
  ZuCheck(ZmBlock<TableRef>{}([&key](auto done) {
    store->openTbl(key, {1, 0, 0}, ZfSchema<Presentation, ZuFacet::JSON>::instance(),
      OpenMode::FindOnly, {}, ZuMv(done));
  }).ptr() == frame.ptr());
  ZuCheck(!open<Reordered>(key, {1, 0, 0}));
  frame = {};
  ZuCheck(!open<Reordered>(key, {1, 0, 0}));
  frame = open(key);
  ZuCheck(frame);
  if (!frame) return;
  ZuCheck(append(frame, frame->factory(), [factory = frame->factory()](auto &writer) {
    auto tuple = ZfLocal(factory);
    auto foo = factory->lookup("foo"), bar = factory->lookup("bar");
    factory->fields[foo]->set.set<ZfFieldTC::Float>(tuple.ptr(), foo, 3.);
    factory->fields[bar]->set.set<ZfFieldTC::Float>(tuple.ptr(), bar, 4.);
    return writer.write(*tuple);
  }));
  unsigned seen = 0;
  bool ok = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &seen, &ok](auto done) {
    frame->read<Native>(0, 2,
      [&seen, &ok](Offset offset, const Native &tuple) {
	ok = ok && offset == seen && tuple.foo == 1. + 2*seen &&
	  tuple.bar == 2. + 2*seen && tuple.ignored == 17;
	++seen;
      }, [done, &seen, &ok](const TblReaderContext &result) {
	done(ok && seen == 2 && !result.error.type() && result.next == 2);
      });
  }));
  bool acquired = false;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &acquired](auto done) {
    ZfVSchema *schema = ZfSchema<Native>::instance();
    if (!frame->write(schema, [frame, done, &acquired](ZmRef<TblWriter> writer) {
      acquired = true;
      Native tuple{5., 0, 6.};
      const bool rejected = !writer->write(frame->schema(), &tuple);
      writer->stop([frame, rejected, done] {
	done(rejected && frame->count() == 2);
      });
    }, [done, &acquired](Event) {
      if (!acquired) done(false);
    })) done(false);
  }));
}

static void stringProperties()
{
  ZuTestScope(stringProperties);
  using namespace ZdfDB;
  namespace Prop = ZfVFieldProp;
  namespace TC = ZfFieldTC;
  auto unsupported = [](unsigned code, Prop::T props = {}) {
    ZfFactory factory;
    factory.addField(factory.addType(code), "venue", Prop::Series() | props);
    factory.finish();
    ZdfDB::Table::ColList list;
    return !!ZdfDB::Table::describe(&factory, list);
  };
  ZuCheck(!unsupported(TC::String));
  ZuCheck(unsupported(TC::String, Prop::Index()));
  ZuCheck(unsupported(TC::String, Prop::Delta()));
  ZuCheck(unsupported(TC::String, Prop::Delta2()));
  ZuCheck(unsupported(TC::CString));
  ZuCheck(unsupported(TC::CStringVec));
  ZuCheck(unsupported(TC::StringVec));
  ZuCheck(!unsupported(TC::Bytes));
  ZuCheck(unsupported(TC::Bytes, Prop::Index()));
  ZuCheck(unsupported(TC::Bytes, Prop::Delta()));
  ZuCheck(unsupported(TC::Bytes, Prop::Delta2()));
}

static void stringBindings()
{
  ZuTestScope(stringBindings);
  using namespace ZdfDB;
  namespace TC = ZfFieldTC;
  const TableKey key{"test", "venues"};
  {
    auto initial = open<Tick>(key, {1, 0, 0});
    ZuCheck(append<Tick>(initial, [](auto &writer) { return writer.write({1.}); }));
  }
  auto frame = open<VenueTick>(key, {1, 1, 0}, OpenMode::FindOnly);
  ZuCheck(frame && frame->start(1) == 1 && frame->start(2) == 1);
  if (!frame) return;
  ZuCheck(frame->column<SymColumn>(1) && !frame->column<ZdfDB::Column<IntDecoder>>(1));
  ZuCheck(append<VenueTick>(frame, [](auto &writer) {
    return writer.write({"XNAS", "US", 10, 2.}) && writer.write({"", "CA", 20, 3.});
  }));

  // The first dictionary has room for one more entry. Leave that slot free
  // when the second dictionary or the trailing integer rejects the tuple.
  auto reject = [&frame](ZuCSpan market, uint128_t quantity, ZuCSpan field, ZuCSpan reason) {
    VenueGetters calls;
    Event event;
    auto put = [market, quantity, &calls](auto &writer) {
      return writer.write({quantity, "LATE", market, &calls, 4.});
    };
    if (!append(frame, ZfSchema<VenueInput>::instance(), put, 1, &event)) return false;
    auto message = ZeString{} << event;
    ZuCSpan text{message};
    return calls.venueCalls == 1 && calls.marketCalls == 1 &&
      text.find(field) >= 0 && text.find(reason) >= 0 && text.find("offset 3") >= 0;
  };
  ZuCheck(reject("MX", 30, "market", "dictEntries"));
  ZuCheck(reject("CA", uint128_t(ZuCmp<int128_t>::maximum()) + 1, "quantity", "UInt128"));
  ZuCheck(onShard<bool>(frame->shard(), [frame](auto done) {
    auto venue = frame->column<SymColumn>(1);
    auto market = frame->column<SymColumn>(2);
    bool aligned = frame->count() == 3;
    for (const auto &info : frame->columns()) aligned &= info.end() == 3;
    done(aligned && venue && market &&
      venue->dictEntries() == 1 && venue->dictBytes() == 4 &&
      market->dictEntries() == 2 && market->dictBytes() == 4);
  }));

  frame = {};
  frame = open(key);
  ZuCheck(frame && frame->version() == ZuSemVer(1, 1, 0) && frame->start(1) == 1);
  if (!frame) return;
  auto factory = frame->factory();
  ZuCheck(append(frame, factory, [factory](auto &writer) {
    auto tuple = ZfLocal(factory);
    auto put = [factory, &tuple, &writer](double price, ZuCSpan venue, uint128_t quantity) {
      factory->fields[0]->set.set<TC::Float>(tuple.ptr(), 0, price);
      factory->fields[1]->set.set<TC::String>(tuple.ptr(), 1, venue);
      factory->fields[2]->set.set<TC::String>(tuple.ptr(), 2, "");
      factory->fields[3]->set.set<TC::UInt128>(tuple.ptr(), 3, quantity);
      return writer.write(*tuple);
    };
    return put(4., {"A\0BC", 4}, 30) && put(5., "", 40);
  }));
  VenueGetters calls;
  ZuCheck(append<VenueInput>(frame, [&calls](auto &writer) {
    return writer.write({50, "XNAS", "CA", &calls, 6.});
  }));
  ZuCheck(calls.venueCalls == 1 && calls.marketCalls == 1);

  unsigned seen = 0;
  bool matches = true;
  auto check = [&seen, &matches](
    Offset offset, double price, ZuCSpan venue, ZuCSpan market, uint128_t quantity)
  {
    const ZuCSpan venues[]{"", "XNAS", "", {"A\0BC", 4}, "", "XNAS"};
    const ZuCSpan markets[]{"", "US", "CA", "", "", "CA"};
    matches &= offset == seen && seen < 6 && price == 1. + seen &&
      venue == venues[seen] && market == markets[seen] &&
      quantity == (seen ? seen * 10 : ZuCmp<uint128_t>::null());
    ++seen;
  };
  auto complete = [&seen, &matches](const TblReaderContext &result) {
    return matches && seen == 6 && !result.error.type() && result.next == 6;
  };
  ZuCheck(onShard<bool>(frame->shard(), [frame, &check, &complete](auto done) {
    frame->read<VenueTick>(0, 6,
      [&check](Offset offset, const VenueTick &tuple) {
	check(offset, tuple.price, tuple.venue, tuple.market, tuple.quantity);
      }, [done, &complete](const TblReaderContext &result) { done(complete(result)); });
  }));
  seen = 0;
  ZuCheck(onShard<bool>(frame->shard(), [frame, factory, &check, &complete](auto done) {
    frame->read(0, 6, [factory, &check](Offset offset, const ZfVTuple &tuple) {
      auto &fields = factory->fields;
      check(offset, fields[0]->get.get<TC::Float>(&tuple, 0),
	fields[1]->get.get<TC::String>(&tuple, 1), fields[2]->get.get<TC::String>(&tuple, 2),
	fields[3]->get.get<TC::UInt128>(&tuple, 3));
    }, [done, &complete](const TblReaderContext &result) { done(complete(result)); });
  }));

  auto component = frame->column<SymColumn>(1);
  frame = {};
  ZuCheck(component);
  if (!component) return;
  ZuCSpan contents[3];
  ZuCheck(onShard<bool>(component->shard(), [component, &contents](auto done) {
    component->read(0, contents, [&contents, done](ReadResult result) {
      done(result.is<ReadRange>() && result.p<ReadRange>().filled == 3 &&
	contents[0] == "XNAS" && !contents[1].length() && contents[2] == ZuCSpan("A\0BC", 4));
    });
  }));
}

static auto instant(int64_t n) { return ZuDateTime{ns(n)}; }

static void externalTime()
{
  ZuTestScope(externalTime);
  using namespace ZdfDB;
  const ZuDateTime epoch{0};
  auto frame = open<HistoricalRow>(
    {"test", "external"}, {1, 0, 0}, OpenMode::CreateIfMissing, epoch);
  ZuCheck(frame);
  if (!frame) return;
  auto rejected = [frame](ZfVSchema *schema, ColIndex time) {
    return onShard<bool>(frame->shard(), [frame, schema, time](auto done) {
      if (!frame->write(schema, time, [](const void *) { return instant(1); },
	[done](ZmRef<TblWriter> writer) { writer->stop([done] { done(false); }); },
	[done](Event) { done(true); })) done(false);
    });
  };
  ZuCheck(rejected(ZfSchema<HistoricalRow>::instance(), NoCol));
  ZuCheck(rejected(ZfSchema<HistoricalRow>::instance(), 0));
  ZuCheck(rejected(ZfSchema<SourceRow>::instance(), 1));
  ZuCheck(rejected(ZfSchema<GetterOnly>::instance(), 0));
  unsigned providerCalls = 0;
  auto ok = onShard<bool>(frame->shard(), [frame, &providerCalls](auto done) {
    auto index = frame->colIndex("primary");
    bool acquired = frame->write<SourceRow>(index, [&providerCalls](const SourceRow &) {
      return instant(++providerCalls * 100);
    }, [done](auto writer) {
      bool written = writer.write({instant(80)}) && writer.write({instant(70)});
      writer.stop([done, written] { done(written); });
    }, [done](ZeException error) {
      ZiLogEvent(ZuMv(error));
      done(false);
    });
    if (!acquired) done(false);
  });
  ZuCheck(ok && providerCalls == 2);
  unsigned seen = 0;
  bool matches = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &seen, &matches](auto done) {
    frame->read<SourceRow>(0, 0, 2, [&seen, &matches](
      Offset offset, ZuDateTime event, const SourceRow &tuple
    ) {
      matches = matches && offset == seen && event == instant((seen + 1) * 100) &&
	tuple.source == instant(80 - seen * 10);
      ++seen;
    }, [done, &seen, &matches](const TblReaderContext &result) {
      done(matches && seen == 2 && !result.error.type());
    });
  }));
  ZuCheck(providerCalls == 2);

  auto reverse = open<SourcePrimary>(
    {"test", "external-second"}, {1, 0, 0}, OpenMode::CreateIfMissing, epoch);
  ZuCheck(reverse && reverse->colIndex("primary") == 1);
  if (!reverse) return;
  bool matched = false;
  ZuCheck(onShard<bool>(reverse->shard(), [reverse, &matched](auto done) {
    if (!reverse->write<SourceRow>(1,
      [](const SourceRow &) { return instant(10); },
      [reverse, done, &matched](TableWriter<SourceRow> writer) mutable {
	auto ok = writer.write({instant(7)});
	writer.stop([reverse, done, ok, &matched]() mutable {
	  if (!ok) { done(false); return; }
	  reverse->readTime<SourceRow>(1, instant(10), 1,
	    [&matched](Offset offset, ZuDateTime event, const SourceRow &tuple) {
	      matched = offset == 0 && event == instant(10) && tuple.source == instant(7);
	    }, [done, &matched](const TblReaderContext &result) {
	      done(matched && !result.error.type() && result.outRows == 1);
	    });
	});
      }, [done](Event) { done(false); })) done(false);
  }));
}

static void getterOnly()
{
  ZuTestScope(getterOnly);
  using namespace ZdfDB;
  auto frame = open<GetterOnly>({"test", "getter"}, {1, 0, 0});
  ZuCheck(append<GetterOnly>(frame, [](auto &writer) { return writer.write({42.}); }));
  if (!frame) return;
  ZuCheck(onShard<bool>(frame->shard(), [frame](auto done) {
    frame->read<GetterOnly>(0, 1,
      [](Offset, const GetterOnly &) { }, [done](const TblReaderContext &result) {
	done(result.error.is<ZeException>());
      });
  }));
  bool matched = false;
  auto factory = frame->factory();
  ZuCheck(onShard<bool>(frame->shard(), [frame, factory, &matched](auto done) {
    frame->read(0, 1,
      [factory, &matched](Offset offset, const ZfVTuple &tuple) {
	matched = offset == 0 && factory->fields[0]->get.get<ZfFieldTC::Float>(&tuple, 0) == 42.;
      }, [&matched, done](const TblReaderContext &result) {
	done(!result.error.type() && result.outRows == 1 && matched);
      });
  }));
}

static void versionAndRetry()
{
  ZuTestScope(versionAndRetry);
  using namespace ZdfDB;
  TableKey key{"test", "upgrade"};
  const ZuDateTime epoch{1980, 1, 1};
  auto frame = open<HistoricalRow>(key, {1, 0, 0}, OpenMode::CreateIfMissing, epoch);
  ZuCheck(append<HistoricalRow>(frame, [epoch](auto &writer) {
    return writer.write({epoch + ns(100), epoch + ns(80)});
  }));
  frame = {};
  ZuCheck(!open<BadOrder>(key, {1, 1, 0}, OpenMode::FindOnly));
  frame = open<ExtendedRow>(key, {1, 1, 0}, OpenMode::FindOnly, ZuDateTime{1975, 1, 1});
  ZuCheck(frame && frame->epoch() == epoch && frame->version() == ZuSemVer(1, 1, 0));
  if (!frame) return;
  ZuCheck(frame->start(2) == 1 && frame->column<TimeColumn>(2)->epoch() == epoch);
  frame = {};
  frame = open(key);
  ZuCheck(frame && frame->start(2) == 1 && frame->version() == ZuSemVer(1, 1, 0));
  ZuCheck(!open<HistoricalRow>(key, {1, 0, 0}));
  ZuCheck(!open<ExtendedRow>({"test", "otherMajor"}, {2, 0, 0}));
  ZuCheck(append<ExtendedRow>(frame, [epoch](auto &writer) {
    return writer.write({epoch + ns(250), epoch, epoch});
  }));
  const int64_t primary[]{100, 250}, source[]{80, 0}, extra[]{0};
  ZuCheck(timeOffsets(frame, 0, epoch, primary));
  ZuCheck(timeOffsets(frame, 1, epoch, source));
  ZuCheck(timeOffsets(frame, 2, epoch, extra));
}

static void prefixNulls()
{
  ZuTestScope(prefixNulls);
  using namespace ZdfDB;
  TableKey key{"test", "prefixNulls"};
  {
    auto original = open<Tick>(key, {1, 0, 0});
    ZuCheck(append<Tick>(original, [](auto &writer) {
      for (unsigned i = 0; i < 100; ++i)
	if (!writer.write({1.})) return false;
      return true;
    }));
  }
  auto frame = open<TickSize>(key, {1, 1, 0}, OpenMode::FindOnly);
  ZuCheck(frame && frame->start(1) == 100 && frame->start(2) == 100);
  if (!frame) return;
  ZuCheck(append<TickSize>(frame, [](auto &writer) {
    return writer.write({1., 0, 0}) &&
      writer.write({1., ZuCmp<int64_t>::minimum(), ZuCmp<uint64_t>::maximum()});
  }));
  unsigned seen = 0;
  bool values = true;
  auto check = [&seen, &values](Offset offset, int64_t signedSize, uint64_t unsignedSize) {
    constexpr int64_t signedValues[]{
      ZuCmp<int64_t>::null(), 0, ZuCmp<int64_t>::minimum()};
    constexpr uint64_t unsignedValues[]{
      ZuCmp<uint64_t>::null(), 0, ZuCmp<uint64_t>::maximum()};
    values = values && seen < 3 && offset == 99 + seen &&
      signedSize == signedValues[seen] && unsignedSize == unsignedValues[seen];
    ++seen;
  };
  auto finite = [&seen, &values](const TblReaderContext &result) {
    return values && seen == 3 && !result.error.type() &&
      result.next == 102;
  };
  ZuCheck(onShard<bool>(frame->shard(), [frame, &check, &finite](auto done) {
    frame->read<TickSize>(99, 3,
      [&check](Offset offset, const TickSize &tuple) {
	check(offset, tuple.signedSize, tuple.unsignedSize);
      }, [&finite, done](const TblReaderContext &result) { done(finite(result)); });
  }));
  seen = 0;
  values = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &check, &finite](auto done) {
    auto factory = frame->factory();
    auto signedSlot = factory->lookup("signedSize");
    auto unsignedSlot = factory->lookup("unsignedSize");
    frame->read(99, 3, [factory, signedSlot, unsignedSlot, &check](
      Offset offset, const ZfVTuple &tuple
    ) {
      check(offset,
	factory->fields[signedSlot]->get.get<ZfFieldTC::Int64>(&tuple, signedSlot),
	factory->fields[unsignedSlot]->get.get<ZfFieldTC::UInt64>(&tuple, unsignedSlot));
    }, [&finite, done](const TblReaderContext &result) { done(finite(result)); });
  }));
}

static void insertAligned()
{
  ZuTestScope(insertAligned);
  using namespace ZdfDB;
  TableKey key{"test", "insertAligned"};
  enum { OriginalCount = MaxBlkCount + 2, Rank = MaxBlkCount - 1 };
  {
    auto original = open<Tick>(key, {1, 0, 0});
    auto seeded = append<Tick>(original, [](auto &writer) {
      for (unsigned i = 0; i < OriginalCount; ++i)
	if (!writer.write({double(i)})) return false;
      return true;
    });
    ZuCheck(seeded);
    if (!seeded) return;
  }
  auto frame = open<InsertTickSize>(key, {1, 1, 0}, OpenMode::FindOnly);
  auto seeded = append<InsertTickSize>(frame, [](auto &writer) {
    return writer.write({10001., 5, 6}) && writer.write({10002., 7, 8});
  });
  ZuCheck(seeded);
  if (!seeded) return;
  TableWriter<InsertTickSize> writer;
  bool acquired = false;
  auto inserted = onShard<bool>(frame->shard(), [frame, &writer, &acquired](auto done) {
    if (!frame->write<InsertTickSize>([&writer, &acquired, done](auto ready) {
      acquired = true;
      writer = ZuMv(ready);
      writer.insertAt(Rank, {-1., -98, 99}, [&writer, done](LocateResult rejected) {
	if (!rejected.is<Event>()) { writer.stop([done] { done(false); }); return; }
	writer.insertAt(Rank, {-1., ZuCmp<int64_t>::null(), 99}, [
	  &writer, done
	](LocateResult result) {
	  auto ok = result.is<Offset>() && result.p<Offset>() == Rank + 1;
	  writer.stop([done, ok] { done(ok); });
	});
      });
    }, [&acquired, done](Event) {
      if (!acquired) done(false);
    })) done(false);
  });
  ZuCheck(inserted);
  if (!inserted) return;

  unsigned seen = 0;
  bool valid = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &seen, &valid](auto done) {
    frame->read<InsertTickSize>(Rank - 1, OriginalCount + 4 - Rank, [
      &seen, &valid
    ](Offset rank, const InsertTickSize &tuple) {
      valid &= rank == Rank - 1 + seen;
      ++seen;
      if (rank == Rank) {
	valid &= tuple.price == -1. && tuple.signedSize == ZuCmp<int64_t>::null() &&
	  tuple.unsignedSize == 99;
      } else if (rank > OriginalCount) {
	auto last = rank == OriginalCount + 2;
	valid &= tuple.price == (last ? 10002. : 10001.) &&
	  tuple.signedSize == (last ? 7 : 5) && tuple.unsignedSize == (last ? 8 : 6);
      } else {
	valid &= tuple.price == double(rank - (rank > Rank)) &&
	  tuple.signedSize == ZuCmp<int64_t>::null() &&
	  tuple.unsignedSize == ZuCmp<uint64_t>::null();
      }
    }, [&seen, &valid, done](const TblReaderContext &result) {
      done(valid && !result.error.type() && result.outRows == seen &&
	result.next == OriginalCount + 3);
    });
  }));
}

#ifdef Zdf_TEST
struct PrefixTick {
  double	price;
  int64_t	signedSize;
  uint64_t	unsignedSize;
  int64_t	tag;
};
ZfStruct(, PrefixTick,
  (price,		(Series),	Float),
  (signedSize,		(Series),	Int64),
  (unsignedSize,	(Series),	UInt64),
  (tag,			(Series),	Int64));

struct PrefixTest {
  Zdf::TableKey		key{"test", "prefixInsert"};
  TableRef		frame;
  ZmRef<Zdf::Table>	batch = new Zdf::Table;
  ZdfDB::TestState	probe;
  unsigned		errors = 0;
  bool			acquired = false;
  bool			observed = false;

  bool seed() {
    using namespace ZdfDB;
    {
      auto original = open<Tick>(key, {1, 0, 0});
      if (!append<Tick>(original, [](auto &writer) {
	for (unsigned i = 0; i < 4; ++i)
	  if (!writer.write({double(i)})) return false;
	return true;
      })) return false;
    }
    frame = open<PrefixTick>(key, {1, 1, 0}, OpenMode::FindOnly);
    return append<PrefixTick>(frame, [](auto &writer) {
      return writer.write({4., 5, 6, 7}) && writer.write({5., 8, 9, 10});
    });
  }

  bool aligned(unsigned fault) const {
    const auto &list = frame->columns();
    if (list.length() != 4 || list[0].start || list[1].start != 5 ||
	list[2].start != (fault == 2 ? 4 : 1) ||
	list[3].start != (fault == Zdf::NoCol ? 1 : 4)) return false;
    for (unsigned i = 0; i < list.length(); ++i)
      if (list[i].end() != (i < fault ? 7 : 6)) return false;
    return true;
  }

  bool inspect(unsigned fault) {
    using namespace ZdfDB;
    return onShard<bool>(frame->shard(), [this, fault](auto done) {
      if (!aligned(fault)) { done(false); return; }
      store->tblCatalog()->find<0>(frame->shard(), ZuFwdTuple(key.ns, key.name),
	[this, done](ZdbRowRef<DB::Table> row) {
	  if (!row || row->data().starts.length() != 4) { done(false); return; }
	  for (unsigned i = 0; i < 4; ++i)
	    if (frame->start(i) != row->data().starts[i]) { done(false); return; }
	  done(true);
	});
    });
  }

  bool checkGuard(bool blocked) {
    using namespace ZdfDB;
    return onShard<bool>(frame->shard(), [this, blocked](auto done) {
      frame->read<Tick>(0, 7, [](Offset, const Tick &) { },
	[blocked, done](const TblReaderContext &ctx) {
	  done(bool(ctx.error.type()) == blocked && ctx.outRows == (blocked ? 0U : 7U));
	});
    });
  }

  bool removeCatalog() {
    using namespace ZdfDB;
    return onShard<bool>(frame->shard(), [this](auto done) {
      store->tblCatalog()->findDel<0>(frame->shard(), ZuFwdTuple(key.ns, key.name),
	[done](ZdbRow<DB::Table> *row) { done(row && row->commit()); });
    });
  }

  bool attempt(unsigned fault, bool missing = false) {
    using namespace ZdfDB;
    acquired = observed = false;
    errors = 0;
    return onShard<bool>(frame->shard(), [this, fault, missing](auto done) {
      batch->rows = 1;
      zdftest::column<double>(*batch, 1).data()[0] = -1.;
      zdftest::column<int64_t>(*batch, 1).data()[0] = ZuCmp<int64_t>::null();
      zdftest::column<uint64_t>(*batch, 1).data()[0] = 99;
      zdftest::column<int64_t>(*batch, 1).data()[0] = 88;
      constexpr WriteColumn bindings[]{{0, 0}, {1, 1}, {2, 2}, {3, 3}};
      auto ready = [this, fault, missing, done](ZmRef<TblWriter> w) {
	acquired = true;
	probe.failWrite = fault;
	testState() = &probe;
	auto finish = [w, done](bool ok) {
	  w->stop([done, ok] {
	    testState() = nullptr;
	    done(ok);
	  });
	};
	auto callback = [this, finish, fault, missing](const TblWriteContext &ctx) {
	  if (missing) {
	    finish(errors == 1 && ctx.error.type() && !frame->opened());
	  } else if (fault != NoCol) {
	    finish(errors == 1 && observed && ctx.error.type() && ctx.column == fault &&
	      ctx.inRows == 1 && !ctx.outRows);
	  } else finish(!errors && !ctx.error.type() && ctx.outRows == 1 && aligned(fault));
	};
	bool admitted = w->insertAt(1, batch, 0, callback);
	if (!admitted) finish(false);
      };
      auto error = [this, fault, missing, done](Event) {
	if (!acquired) { done(false); return; }
	++errors;
	if (!missing) observed = aligned(fault);
      };
      bool admitted = frame->write(*batch, bindings, ready, error);
      if (!admitted) done(false);
    });
  }

  bool verify() {
    using namespace ZdfDB;
    return onShard<bool>(frame->shard(), [this](auto done) {
      frame->read<PrefixTick>(0, 7, [this](Offset rank, const PrefixTick &row) {
	auto n = rank - unsigned(rank > 1);
	if (row.price != (rank == 1 ? -1. : double(n)) ||
	    row.signedSize != (rank < 5 ? ZuCmp<int64_t>::null() : rank == 5 ? 5 : 8) ||
	    row.unsignedSize != (rank == 1 ? 99 : rank < 5 ? ZuCmp<uint64_t>::null() :
	      rank == 5 ? 6 : 9) ||
	    row.tag != (rank == 1 ? 88 : rank < 5 ? ZuCmp<int64_t>::null() : rank == 5 ? 7 : 10))
	  ++errors;
      }, [this, done](const TblReaderContext &ctx) {
	done(!errors && !ctx.error.type() && ctx.outRows == 7);
      });
    });
  }
};

static void prefixInsert()
{
  ZuTestScopeRT(prefixInsert);
  using namespace ZdfDB;
  for (unsigned fault : {2U, 3U, NoCol}) {
    PrefixTest run;
    run.key.name << ZuBoxed(fault);
    ZuCheckRT(run.seed());
    if (!run.frame) return;
    ZuCheckRT(run.attempt(fault));
    ZuCheckRT(run.inspect(fault));
    if (fault != NoCol) ZuCheckRT(run.checkGuard(true));
    run.frame = {};
    run.frame = open(run.key);
    ZuCheckRT(run.frame);
    if (!run.frame) return;
    ZuCheckRT(run.inspect(fault));
    if (fault != NoCol) ZuCheckRT(run.checkGuard(false));
    else ZuCheckRT(run.verify());
  }
}

// Catalog loss invalidates the store. Run this case in its own process.
static void missingCatalog()
{
  ZuTestScope(missingCatalog);
  PrefixTest run;
  ZuCheck(run.seed());
  if (!run.frame) return;
  ZuCheck(run.removeCatalog());
  ZuCheck(run.attempt(Zdf::NoCol, true));
}
#endif

static void concurrentEpoch()
{
  ZuTestScope(concurrentEpoch);
  using namespace ZdfDB;
  TableKey key{"race", "history"};
  const ZuDateTime epoch{1980, 1, 1};
  const ZuDateTime alternate{1975, 1, 1};
  TableRef first, unrelated;
  TableKey other{"race", "unrelated"};
  for (unsigned i = 0; i < 32 && store->shard(key) == store->shard(other); ++i)
    other.name << 'x';
  ZuCheck(store->shard(key) != store->shard(other));
  ZmSemaphore completions;
  store->openTbl(key, {1, 0, 0}, ZfSchema<HistoricalRow>::instance(),
    OpenMode::CreateIfMissing, epoch, [&first, &completions](auto frame) {
      first = ZuMv(frame);
      completions.post();
    });
  store->openTbl(other, {1, 0, 0}, ZfSchema<HistoricalRow>::instance(),
    OpenMode::CreateIfMissing, [&unrelated, &completions](auto frame) {
      unrelated = ZuMv(frame);
      completions.post();
    });
  completions.wait();
  completions.wait();
  auto second = open<HistoricalRow>(key, {1, 0, 0}, OpenMode::CreateIfMissing, alternate);
  ZuCheck(first && second && unrelated && first.ptr() == second.ptr());
  ZuCheck(first && second && first->epoch() == epoch && second->epoch() == epoch);
}

static void componentNames()
{
  ZuTestScope(componentNames);
  using namespace ZdfDB;
  auto a = open<Tick>({"n:a", "b/c"}, {1, 0, 0});
  auto b = open<Tick>({"n", "a:b/c"}, {1, 0, 0});
  ZuCheck(a && b && a.ptr() != b.ptr());
  if (a && b) {
    auto x = a->column<ZdfDB::Column<FloatDecoder>>(0);
    auto y = b->column<ZdfDB::Column<FloatDecoder>>(0);
    ZuCheck(x && y && x->id() != y->id());
    ZuCheck(a->key().ns == "n:a" && a->key().name == "b/c");
    ZuCheck(b->key().ns == "n" && b->key().name == "a:b/c");
    ZuCheck(x && x->name() == "@df/3:n:a3:b/c/0");
    ZuCheck(y && y->name() == "@df/1:n5:a:b/c/0");
    constexpr char canonical[] = "@df/3:n:a3:b/c";
    ZuCheck(a->shard() == (ZuCharSpanHash::hash(canonical, sizeof(canonical) - 1) & 1));
  }
  TableKey longKey{"n", "123456789012345678901234567890123456"};
  ZuCheck(open<Tick>(longKey, {1, 0, 0}));
  longKey.name << '0';
  ZuCheck(!open<Tick>(longKey, {1, 0, 0}));
  using DirectRef = ZmRef<ZdfDB::Column<DecimalDecoder>>;
  auto reserved = ZmBlock<DirectRef>{}([](auto done) {
    store->openColumn<DecimalDecoder, true>(0, "@df/1:n1:k/0", ZuMv(done));
  });
  ZuCheck(!reserved);
}

static void damagedComponent(const Zdf::TableKey &key, uint8_t type, ZuDateTime actual)
{
  ZuTestScope(damagedComponent);
  using namespace ZdfDB;
  auto shard = store->shard(key);
  const ZuDateTime expected{1980, 1, 1};
  auto staged = onShard<bool>(shard, [key, shard, expected, actual, type](auto done) {
    auto table = store->tblCatalog();
    ZmRef<ZdbRow<DB::Table>> row = new ZdbRow<DB::Table>{table, shard};
    TableString json;
    ZmRef<ZfSchemaData> data;
    if (ZfSchema<HistoricalRow>::instance()->saveSchema(data).type()) {
      done(false);
      return;
    }
    ZfJSON::save(json, *data);
    new (row->ptr()) DB::Table{
      .ns = key.ns, .name = key.name,
      .version = ZuSemVer(1, 0, 0).value(),
      .json = ZuMv(json), .epoch = expected, .starts = {0, 0}
    };
    table->insert(ZuMv(row), [key, shard, actual, type, done](ZdbRow<DB::Table> *record) {
      if (!record || !record->commit()) { done(false); return; }
      auto table = store->colCatalog();
      ZmRef<ZdbRow<DB::Column>> row = new ZdbRow<DB::Column>{table, shard};
      IDString name;
      name << "@df/4:test" << ZuBoxed(key.name.length()) << ':' << key.name << "/0";
      new (row->ptr()) DB::Column{
	.id = 0xffffU + uint32_t(type), .name = name, .type = type, .epoch = actual
      };
      table->insert(ZuMv(row), [done](ZdbRow<DB::Column> *record) {
	done(record && record->commit());
      });
    });
  });
  ZuCheck(staged);
  ZuCheck(!open(key));
  ZuCheck(!open<HistoricalRow>(key, {1, 0, 0}));
}

static void standaloneNames()
{
  ZuTestScope(standaloneNames);
  using namespace ZdfDB;
  using Delta = DeltaDecoder<DecimalDecoder>;
  using DirectRef = ZmRef<ZdfDB::Column<Delta>>;
  using PlainRef = ZmRef<ZdfDB::Column<DecimalDecoder>>;
  using FloatRef = ZmRef<ZdfDB::Column<FloatDecoder>>;
  constexpr Shard shard = 1;
  const IDString name{"standalone"};
  const auto before = store->colCatalog()->count();
  ZuCheck(!ZmBlock<DirectRef>{}([&name](auto done) {
    store->openColumn<Delta, false>(shard, name, ZuMv(done));
  }));
  ZuCheck(store->colCatalog()->count() == before);
  auto first = ZmBlock<DirectRef>{}([&name](auto done) {
    store->openColumn<Delta, true>(shard, name, ZuMv(done));
  });
  ZuCheck(first);
  if (!first) return;
  const auto rows = store->colCatalog()->count();
  ZuCheck(rows == before + 1);
  auto second = ZmBlock<DirectRef>{}([&name](auto done) {
    store->openColumn<Delta, false>(shard, name, ZuMv(done));
  });
  ZuCheck(second && first->id() == second->id());
  ZuCheck(onShard<bool>(shard, [first](auto done) {
    done(first->dbColumn()->data().type == ColType::DecimalDelta);
  }));
  ZuCheck(!ZmBlock<PlainRef>{}([&name](auto done) {
    store->openColumn<DecimalDecoder, true>(shard, name, ZuMv(done));
  }));
  ZuCheck(!ZmBlock<FloatRef>{}([&name](auto done) {
    store->openColumn<FloatDecoder, true>(shard, name, ZuMv(done));
  }));
  ZuCheck(!ZmBlock<ZmRef<TimeColumn>>{}([&name](auto done) {
    store->openTimeColumn<true>(shard, name, ZuDateTime{0}, ZuMv(done));
  }));
  ZuCheck(!ZmBlock<ZmRef<SymColumn>>{}([&name](auto done) {
    store->openSymColumn<true>(shard, name, ZuMv(done));
  }));
  ZuCheck(store->colCatalog()->count() == rows);
}

static void dictionaryConfig()
{
  ZuTestScope(dictionaryConfig);
  using namespace ZdfDB;
  auto cf = zdftest::testCf({}, {}, true, true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
  ZdbCf config{fields.zdb.p<const ZfCf::AnyNode *>()};
  auto limits = Store::dbCf(cf, config);
  ZmRef<ZdbSagaDB> otherDB = new zdftest::SagaDB{};
  otherDB->init(ZuMv(config), mx, {}, zdftest::testStore({}));
  Store other;
  other.init(otherDB, limits);
  Zdb_::SagaDefs defs;
  ZdfDB::Store::addSagas(defs);
  otherDB->sagas(ZuMv(defs));
  ZuCheck(other.dictLimits().dictEntries == 65536 && other.dictLimits().dictBytes == 4194304);
  ZuCheck(store->dictLimits().dictEntries == 2 && store->dictLimits().dictBytes == 8);
  other.final();
  otherDB->final();

  auto large = zdftest::testCf({}, {}, true, true, "dictBytes: 4294967296,");
  ZdbCf largeConfig;
  auto wide = Store::dbCf(large, largeConfig);
  ZuCheck(wide.dictBytes == (uint64_t(1)<<32) && wide.dictEntries == 65536);
  ZdbCf maxConfig;
  auto maxCf = zdftest::testCf({}, {}, true, true,
    "readBytes: 18446744073709551615, readFills: 4294967295,");
  auto maximum = Store::dbCf(maxCf, maxConfig);
  ZuCheck(maximum.readBytes == UINT64_MAX && maximum.readFills == UINT32_MAX);
  auto rejected = [](ZuCSpan settings) {
    auto invalid = zdftest::testCf({}, {}, true, true, settings);
    try {
      ZdbCf config;
      (void)Store::dbCf(invalid, config);
    } catch (const ZeException &) {
      return true;
    }
    return false;
  };
  ZuCheck(rejected("readBytes: 0,"));
  ZuCheck(rejected("readFills: 0,"));
  ZuCheck(rejected("readBytes: 18446744073709551616,"));
  ZuCheck(rejected("readFills: 4294967296,"));
  ZuCheck(rejected("dictEntries: 0,"));
  ZuCheck(rejected("dictBytes: 0,"));
  ZuCheck(rejected("dictEntries: 4294967296,"));
  ZuCheck(rejected("dictEntries: 4294967297,"));
  ZuCheck(rejected("dictBytes: 18446744073709551617,"));
}

static void dictionaries()
{
  ZuTestScope(dictionaries);
  using namespace ZdfDB;
  auto labels = [](IDString name) {
    return ZmBlock<ZmRef<SymColumn>>{}([&name](auto done) {
      store->openSymColumn<true>(0, name, ZuMv(done));
    });
  };
  ZuCheck(!labels("@df/1:n1:k/0"));
  auto venue = labels("venue"), market = labels("market");
  ZuCheck(venue && market && venue->id() != market->id());
  if (!venue || !market) return;
  auto fill = [](const ZmRef<SymColumn> &series) {
    bool acquired = false, failed = false;
    return onShard<bool>(0, [series, &acquired, &failed](auto done) {
      if (!series->write([series, done, &acquired, &failed](auto writer) {
	acquired = true;
	bool ok = writer->write("XNAS") && writer->write("ARCX") &&
	  writer->write("") && writer->write("XNAS");
	writer->stop([series, done, ok, &failed] {
	  done(ok && !failed && series->count() == 4 &&
	    series->dictEntries() == 2 && series->dictBytes() == 8);
	});
      }, [done, &acquired, &failed](Event) {
	failed = true;
	if (!acquired) done(false);
      })) done(false);
    });
  };
  ZuCheck(fill(venue));
  ZuCheck(fill(market));
  venue = {};
  ZuCheck(!ZmBlock<ZmRef<ZdfDB::Column<IntDecoder>>>{}([](auto done) {
    store->openColumn<IntDecoder, true>(0, "venue", ZuMv(done));
  }));
}

template <bool Create>
static ZmRef<ZdfDB::StrColumn> openText(
  ZdfDB::Shard shard, ZdfDB::IDString name, ZdfDB::Compression::T policy = ZdfDB::Compression::Raw)
{
  return ZmBlock<ZmRef<ZdfDB::StrColumn>>{}([&name, shard, policy](auto done) {
    store->openStrColumn<Create>(shard, name, ZuMv(done), policy);
  });
}

static void directPolicies()
{
  ZuTestScope(directPolicies);
  using namespace ZdfDB;
  auto rows = store->colCatalog()->count();
  auto dictRows = store->dictTbl()->count();
  ZuCheck(!openText<true>(0, "invalid-policy", Compression::T(255)));
  ZuCheck(rows == store->colCatalog()->count());
  ZuCheck(openText<true>(0, "invalid-policy"));

  bool havePlugins = bool(ZuCSpan{getenv("ZDF_LIBDIR")});
  if (!havePlugins) {
    ZuCheck(!openText<true>(1, "missing-plugin", Compression::Lz4));
    ZuCheck(openText<true>(1, "missing-plugin"));
  }
  const unsigned policies = havePlugins ? Compression::N : 1;
  for (unsigned from = 0; from < policies; ++from) {
    for (unsigned to = 0; to < policies; ++to) {
      IDString name;
      name << "open-direct-" << ZuBoxed(from) << '-' << ZuBoxed(to);
      auto shard = Shard((from + to) & 1);
      auto a = openText<true>(shard, name, Compression::T(from));
      ZuCheck(a);
      if (!a) continue;
      auto id = a->id();
      a = nullptr;
      auto b = openText<false>(shard, name, Compression::T(to));
      ZuCheck(b && b->id() == id && onShard<bool>(shard, [b](auto done) {
	done(!b->count());
      }));
      if (!b) continue;
      const char input[]{'x', 0, 'y'};
      bool acquired = false;
      ZuCheck(onShard<bool>(shard, [b, &input, &acquired](auto done) {
	if (!b->write([&input, &acquired, done](auto writer) {
	  acquired = true;
	  bool ok = writer->write(ZuCSpan{input, sizeof(input)});
	  writer->stop([done, ok] { done(ok); });
	}, [&acquired, done](Event) { if (!acquired) done(false); })) done(false);
      }));
      b = nullptr;
      auto c = openText<false>(shard, name);
      ZuCheck(c && c->id() == id && onShard<bool>(shard, [c](auto done) {
	done(c->count() == 1);
      }));
      if (!c) continue;
      CArray saved;
      ZuCSpan slots[1];
      ZuCheck(onShard<bool>(shard, [c, &slots, &saved](auto done) {
	c->read(0, slots, [&slots, &saved, done](ReadResult result) {
	  if (!result.is<ReadRange>()) { done(false); return; }
	  auto [filled, next] = result.p<ReadRange>();
	  auto shadow = slots[0].data();
	  saved = slots[0];
	  done(filled == 1 && next == 1 && saved.data() != shadow);
	});
      }));
      ZuCheck(ZuCSpan{saved} == (ZuCSpan{input, sizeof(input)}));
    }
  }
  ZuCheck(store->dictTbl()->count() == dictRows);
}

static void closedStore()
{
  ZuTestScope(closedStore);
  using namespace ZdfDB;
  auto rows = store->colCatalog()->count();
  using DirectRef = ZmRef<ZdfDB::Column<DecimalDecoder>>;
  ZuCheck(!onShard<DirectRef>(1, [](auto done) {
    store->openColumn<DecimalDecoder, true>(1, "atClose", [done](DirectRef series) {
      done(ZuMv(series));
    });
    store->close();
  }));
  ZuCheck(!open<Tick>({"test", "afterClose"}, {1, 0, 0}));
  ZuCheck(store->colCatalog()->count() == rows);
}

static void compatibility()
{
  ZuTestScope(compatibility);
  using namespace ZdfDB;
  namespace TC = ZfFieldTC;
  namespace Prop = ZfVFieldProp;
  enum {
    Base, Missing, Added, Renamed, Reordered, Inserted, Width,
    Sign, Codec, Index, Primary, EnumValue, EnumMissing, EnumName, LabelType, FlagBit,
    Ignored, Precision, MapOrder
  };
  // A factory-owned map always enumerates in ordinal order, even after reversed inserts.
  struct ReverseSides : public ZfVFieldEnum {
    const char *id() const final { return "Side"; }
    void all(const Fn &fn) const final { fn("Sell", 1); fn("Buy", 0); }
    ZuCSpan print(int i) const final {
      return i == 1 ? ZuCSpan{"Sell"} : i == 0 ? ZuCSpan{"Buy"} : ZuCSpan{};
    }
    int scan(ZuCSpan s) const final { return s == "Sell" ? 1 : s == "Buy" ? 0 : -1; }
  } reversed;
  auto schema = [&reversed](unsigned change) {
    ZfFactory factory;
    auto add = [&factory](unsigned code, ZuCSpan id, ZfVFieldProp::T props = {}) {
      return factory.addField(factory.addType(code), id, Prop::Series() | props);
    };
    auto addInt = [&add, change] {
      unsigned code = change == Width ? TC::Int64 : change == Sign ? TC::UInt32 : TC::Int32;
      add(code, change == Renamed ? "renamed" : "seq",
	(change == Codec ? Prop::Delta() : 0) |
	(change == Index ? 0 : Prop::Index()));
    };
    auto addDecimal = [&add, change] {
      add(TC::Decimal, "price")->ndp = change == Precision ? 4 : 3;
    };
    if (change == Reordered) {
      addDecimal();
      addInt();
    } else {
      addInt();
      if (change == Inserted) add(TC::Float, "inserted");
      if (change == Ignored) factory.addField(factory.addType(TC::Float), "ignored");
      if (change != Missing) addDecimal();
    }
    ZfVFieldEnum *side = &reversed;
    if (change != MapOrder) {
      ZfVSchemaEnum sides{"Side"};
      (void)sides.map.add("Sell", change == EnumValue ? 2 : 1);
      if (change != EnumMissing)
	(void)sides.map.add(change == EnumName ? "Bid" : "Buy", 0);
      side = factory.addEnum(ZuMv(sides));
    }
    factory.addField(
      factory.addType(TC::UInt8, Prop::Enum(), {.enum_ = side}), "side", Prop::Series());
    ZfVSchemaFlags permissions{"Permissions"};
    (void)permissions.map.add("Write", 0);
    (void)permissions.map.add("Read", change == FlagBit ? 2 : 1);
    auto bits = factory.addFlags(ZuMv(permissions));
    factory.addField(
      factory.addType(TC::UInt8, Prop::Flags(), {.flags = bits}), "flags", Prop::Series());
    add(TC::DateTime, "event", change == Primary ? 0 : Prop::Index());
    add(change == LabelType ? TC::UInt32 : TC::String, "venue");
    if (change == Added) add(TC::Float, "added");
    factory.finish();
    return factory;
  };
  auto base = schema(Base);
  const TableKey key{"test", "compatibility"};
  auto supplied = [&key](ZfFactory &factory) {
    return ZmBlock<TableRef>{}([&key, &factory](auto done) {
      store->openTbl(key, {1, 0, 0}, &factory, OpenMode::CreateIfMissing, {}, ZuMv(done));
    });
  };
  auto catalogJSON = [&key] {
    return onShard<TableString>(store->shard(key), [&key](auto done) {
      store->tblCatalog()->find<0>(store->shard(key), ZuFwdTuple(key.ns, key.name),
	[done](ZdbRowRef<DB::Table> row) { done(row ? row->data().json : TableString{}); });
    });
  };
  auto frame = supplied(base);
  ZuCheck(frame && frame->columns().length() == 6);
  auto original = catalogJSON();
  ZuCheck(original);
  for (unsigned variant = Missing; variant <= FlagBit; ++variant) {
    auto candidate = schema(variant);
    ZuCheck(!supplied(candidate), log_(variant));
  }
  auto ignored = schema(Ignored);
  ZuCheck(supplied(ignored).ptr() == frame.ptr());
  auto precision = schema(Precision);
  ZuCheck(supplied(precision).ptr() == frame.ptr());
  auto order = schema(MapOrder);
  ZuCheck(supplied(order).ptr() == frame.ptr());
  frame = {};
  for (unsigned variant = Missing; variant <= FlagBit; ++variant) {
    auto candidate = schema(variant);
    ZuCheck(!supplied(candidate), log_(variant));
  }
  ZuCheck(supplied(ignored));
  ZuCheck(supplied(precision));
  ZuCheck(supplied(order));
  ZuCheck(catalogJSON() == original);
}

template <typename T>
static T integerBound(unsigned pos)
{
  if (!pos) return ZuCmp<T>::null();
  if (pos == 1) return ZuCmp<T>::minimum();
  if constexpr (ZuIsSame<T, uint128_t>{}) return uint128_t(ZuCmp<int128_t>::maximum());
  else return ZuCmp<T>::maximum();
}

static void integerBindings()
{
  ZuTestScope(integerBindings);
  using namespace ZdfDB;
  TableKey key{"test", "integerBindings"};
  auto frame = open<IntegerRow>(key, {1, 0, 0});
  ZuCheck(frame);
  if (!frame) return;
  using Fields = ZuFields<IntegerRow>;
  ZuCheck(append<IntegerRow>(frame, [](auto &writer) {
    for (unsigned i = 0; i < 3; ++i) {
      IntegerRow tuple;
      ZuUnroll::all<Fields>([&tuple, i]<typename F> {
	F::set(tuple, integerBound<typename F::T>(i));
      });
      if (!writer.write(tuple)) return false;
    }
    return true;
  }));
  frame = nullptr;
  frame = open(key);
  ZuCheck(frame);
  if (!frame) return;
  auto factory = frame->factory();
  ZuCheck(append(frame, factory, [factory](auto &writer) {
    auto tuple = ZfLocal(factory);
    for (unsigned i = 0; i < 3; ++i) {
      ZuUnroll::all<Fields>([factory, &tuple, i]<typename F> {
	auto slot = factory->lookup(F::id());
	factory->fields[slot]->set.template set<F::Code>(
	  tuple.ptr(), slot, integerBound<typename F::T>(i));
      });
      if (!writer.write(*tuple)) return false;
    }
    return true;
  }));
  unsigned next = 0;
  bool matches = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &next, &matches](auto done) {
    frame->read<IntegerRow>(0, 6,
      [&next, &matches](Offset offset, const IntegerRow &tuple) {
	matches = matches && offset == next++;
	ZuUnroll::all<Fields>([&tuple, offset, &matches]<typename F> {
	  matches = matches && F::get(tuple) == integerBound<typename F::T>(offset % 3);
	});
      }, [&next, &matches, done](const TblReaderContext &result) {
	done(matches && next == 6 && !result.error.type() && result.next == 6);
      });
  }));
  next = 0;
  matches = true;
  ZuCheck(onShard<bool>(frame->shard(), [frame, factory, &next, &matches](auto done) {
    frame->read(0, 6, [factory, &next, &matches](
      Offset offset, const ZfVTuple &tuple
    ) {
      matches = matches && offset == next++;
      ZuUnroll::all<Fields>([factory, &tuple, offset, &matches]<typename F> {
	auto slot = factory->lookup(F::id());
	matches = matches && factory->fields[slot]->get.template get<F::Code>(&tuple, slot) ==
	  integerBound<typename F::T>(offset % 3);
      });
    }, [&next, &matches, done](const TblReaderContext &result) {
      done(matches && next == 6 && !result.error.type() && result.next == 6);
    });
  }));
}

struct CheckedAttempt {
  uint128_t	first;
  uint128_t	second;
  const char	*invalid = nullptr;
  bool		stopInGetter = false;
};

template <bool External, typename Schema, typename Put>
static bool checkedAppend(
  const TableRef &frame, Schema *schema, Zdf::Offset before, CheckedAttempt attempt, Put put)
{
  using namespace ZdfDB;
  struct State {
    CheckedGetters	getters;
    ZmRef<FollowCtrl>	reader;
    StopFn		stopped;
    unsigned		delivered = 0;
    unsigned		errors = 0;
    bool		matches = true;
    bool		acquired = false;
    bool		stoppedInGetter = false;
  } state;
  return onShard<bool>(frame->shard(), [
    frame, schema, before, attempt, &state, put = ZuMv(put)
  ](auto done) {
    const ColIndex selected[]{
      frame->colIndex("price"), frame->colIndex("first"), frame->colIndex("second")
    };
    state.reader = frame->follow(before, selected,
      [&state, before, attempt](FollowCtrl &, Offset offset, const ZfVTuple &tuple) {
	++state.delivered;
	auto fields = tuple.schema->fields;
	state.matches = state.matches && !attempt.invalid && !attempt.stopInGetter &&
	  offset == before && fields[0]->get.get<ZfFieldTC::Float>(&tuple, 0) == 9. &&
	  fields[1]->get.get<ZfFieldTC::UInt128>(&tuple, 1) == attempt.first &&
	  fields[2]->get.get<ZfFieldTC::UInt128>(&tuple, 2) == attempt.second;
      }, [frame, schema, before, attempt, &state, put, done] {
	auto ready = [frame, before, attempt, &state, put, done](auto writer) {
	  if (attempt.stopInGetter) state.getters.stop = [&writer, &state] {
	    writer.stop([&state] {
	      state.stoppedInGetter = true;
	      auto stopped = ZuMv(state.stopped);
	      stopped();
	    });
	  };
	  state.acquired = true;
	  auto written = put(writer, state.getters, attempt);
	  state.getters.stop = {};
	  const bool accept = !attempt.invalid && !attempt.stopInGetter;
	  const auto end = before + accept;
	  const bool firstInvalid = attempt.invalid && ZuCSpan{attempt.invalid} == "first";
	  bool ok = written == accept && writer.failed() == bool(attempt.invalid) &&
	    writer.stopped() == !accept && state.getters.firstCalls == 1 &&
	    state.getters.secondCalls == unsigned(!attempt.stopInGetter && !firstInvalid) &&
	    state.delivered == unsigned(accept) && state.matches &&
	    state.errors == unsigned(attempt.invalid != nullptr) && frame->count() == end;
	  for (const auto &info : frame->columns()) ok = ok && info.end() == end;
	  auto finish = [ok, &state, done] {
	    state.reader->stop([ok, done] { done(ok); });
	  };
	  if (attempt.stopInGetter && state.getters.firstCalls) {
	    if (state.stoppedInGetter) finish();
	    else state.stopped = ZuMv(finish);
	  } else writer.stop(ZuMv(finish));
	};
	auto error = [before, attempt, &state, done](Event event) {
	  ++state.errors;
	  auto where = ZeString{} << "offset " << ZuBoxed(before);
	  auto what = ZeString{} << event;
	  state.matches = state.matches && attempt.invalid &&
	    ZuCSpan{what}.find(attempt.invalid) >= 0 && ZuCSpan{what}.find(where) >= 0;
	  if (!state.acquired) state.reader->stop([done] { done(false); });
	};
	frame->run([
	  frame, schema, before, &state, done, ready = ZuMv(ready), error = ZuMv(error)
	]() mutable {
	  static_cast<void>(before); // Only the external time provider uses this offset.
	  auto acquired = [schema, ready = ZuMv(ready)](ZmRef<TblWriter> w) {
	    ready(TableWriter<typename Schema::Object>{ZuMv(w), schema});
	  };
	  bool started;
	  if constexpr (External) {
	    started = frame->write(schema, 0,
	      [before](const void *) { return instant(before + 10); },
	      ZuMv(acquired), ZuMv(error));
	  } else {
	    started = frame->write(schema, ZuMv(acquired), ZuMv(error));
	  }
	  if (!started) state.reader->stop([done] { done(false); });
	});
      }, [&state, done](Event) {
	state.matches = false;
	if (!state.acquired) done(false);
      });
  });
}

template <bool External, typename Schema, typename Put>
static void checkUInt128(const TableRef &frame, Schema *schema, Put put)
{
  ZuTestScopeRT(checkUInt128);
  constexpr auto null = ZuCmp<uint128_t>::null();
  constexpr auto max = uint128_t(ZuCmp<int128_t>::maximum());
  ZuCheckRT(checkedAppend<External>(frame, schema, 0, {0, max}, put));
  ZuCheckRT(checkedAppend<External>(frame, schema, 1, {null, 0}, put));
  ZuCheckRT(checkedAppend<External>(frame, schema, 2, {max + 1, 0, "first"}, put));
  ZuCheckRT(checkedAppend<External>(frame, schema, 2, {0, null - 1, "second"}, put));
  ZuCheckRT(checkedAppend<External>(frame, schema, 2, {0, max, nullptr, true}, put));
  ZuCheckRT(checkedAppend<External>(frame, schema, 2, {max, null}, put));
  if constexpr (External) {
    constexpr int64_t expected[]{10, 11, 12};
    ZuCheckRT(timeOffsets(frame, 0, ZuDateTime{0}, expected));
  }
}

static CheckedGetters *runtimeGetters;

static void checkedUInt128()
{
  ZuTestScope(checkedUInt128);
  using namespace ZdfDB;
  using namespace ZfFieldTC;
  auto nativePut = [](auto &writer, CheckedGetters &getters, CheckedAttempt attempt) {
    return writer.write({attempt.first, attempt.second, 9., &getters});
  };
  auto native = open<CheckedRow>({"test", "checkedNative"}, {1, 0, 0});
  auto timed = open<TimedCheckedRow>(
    {"test", "checkedTimedNative"}, {1, 0, 0}, OpenMode::CreateIfMissing, ZuDateTime{0});
  ZuCheck(native && timed);
  if (!native || !timed) return;
  ZuTestCall(checkUInt128<false>, native, ZfSchema<CheckedRow>::instance(), nativePut);
  ZuTestCall(checkUInt128<true>, timed, ZfSchema<CheckedRow>::instance(), nativePut);

  ZfFactory factory;
  factory.addField(factory.addType(Float), "price", ZfVFieldProp::Series());
  auto type = factory.addType(UInt128);
  auto first = factory.addField(type, "first", ZfVFieldProp::Series());
  using RowField = ZfTupleAccess<UInt128, ZfVTuple>::F;
  first->get.get_.uint128 = [](const void *tuple, unsigned slot) {
    return runtimeGetters->first(RowField::get(tuple, slot));
  };
  auto second = factory.addField(type, "second", ZfVFieldProp::Series());
  second->get.get_.uint128 = [](const void *tuple, unsigned slot) {
    return runtimeGetters->second(RowField::get(tuple, slot));
  };
  factory.finish();
  auto put = [&factory](auto &writer, CheckedGetters &getters, CheckedAttempt attempt) {
    auto tuple = ZfLocal(&factory);
    factory.fields[0]->set.set<Float>(tuple.ptr(), 0, 9.);
    factory.fields[1]->set.set<UInt128>(tuple.ptr(), 1, attempt.first);
    factory.fields[2]->set.set<UInt128>(tuple.ptr(), 2, attempt.second);
    runtimeGetters = &getters;
    auto written = writer.write(*tuple);
    runtimeGetters = nullptr;
    return written;
  };
  auto runtime = open<CheckedRow>({"test", "checkedRuntime"}, {1, 0, 0});
  auto timedRuntime = open<TimedCheckedRow>(
    {"test", "checkedTimedRuntime"}, {1, 0, 0}, OpenMode::CreateIfMissing, ZuDateTime{0});
  ZuCheck(runtime && timedRuntime);
  if (!runtime || !timedRuntime) return;
  ZuTestCall(checkUInt128<false>, runtime, &factory, put);
  ZuTestCall(checkUInt128<true>, timedRuntime, &factory, put);
}

static void projectionRange()
{
  ZuTestScope(projectionRange);
  using namespace ZdfDB;
  auto frame = open<ProjectionQuantity>({"test", "projectionRange"}, {1, 0, 0});
  ZuCheck(frame);
  if (!frame) return;
  auto series = frame->column<ZdfDB::Column<IntDecoder>>(0);
  ZuCheck(bool(series));
  if (!series) return;
  ZuCheck(onShard<bool>(frame->shard(), [series](auto done) {
    if (!series->write([done](auto writer) {
      if (!writer->write(256) || !writer->write(-1) ||
	  !writer->write(ZuCmp<uint8_t>::null())) return;
      writer->stop([done] { done(true); });
    }, [done](Event) { done(false); })) done(false);
  }));
  for (Offset i = 0; i < 3; ++i) {
    bool delivered = false;
    ZuCheck(onShard<bool>(frame->shard(), [frame, i, &delivered](auto done) {
      frame->read<ProjectionQuantity>(i, 1,
        [&delivered](Offset, const ProjectionQuantity &) { delivered = true; },
        [done](const TblReaderContext &result) { done(result.error.is<Event>()); });
    }));
    ZuCheck(!delivered);
  }
  bool delivered = false;
  ZmRef<FollowCtrl> reader;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &reader, &delivered](auto done) {
    reader = frame->follow<ProjectionQuantity>(0,
      [&delivered](Offset, const ProjectionQuantity &) { delivered = true; },
      [&reader, done] { reader->stop([done] { done(false); }); },
      [&reader, done](Event) { done(reader->stopped()); });
  }));
  ZuCheck(!delivered);
}

struct SpanRecord {
  ZuTime	elapsed;
  uint8_t	quantity;
  ZuCSpan	label;
  ZuCSpan	text;
};
ZfStruct(, SpanRecord,
  (elapsed,	(Series, Index),	Time),
  (quantity,	(Series),		UInt8),
  (label,	(Series, Keys<1>),	String),
  (text,	(Series),		String));

struct SpanSource {
  ZuTime	elapsed;
  int64_t	quantity;
  ZuCSpan	label;
  ZuCSpan	text;
};
ZfStruct(, SpanSource,
  (elapsed,	(Series),	Time),
  (quantity,	(Series),	Int64),
  (label,	(Series),	String),
  (text,	(Series),	String));

static void spanBindings()
{
  ZuTestScope(spanBindings);
  using namespace ZdfDB;
  TableKey key{"test", "spanBindings"};
  auto frame = open<SpanRecord>(key, {1, 0, 0});
  if (!frame) { ZuCheck(frame); return; }
  char data[DirectMaxLength + 3];
  memset(data, 'a', sizeof(data));
  data[1] = data[4] = 0;
  const ZuCSpan label{data, 3}, text{data + 3, DirectMaxLength};
  const SpanSource rows[]{
    {ZuTime{-2}, ZuCmp<int64_t>::null(), label, text},
    {ZuTime{-1}, 254, {}, {}},
    {ZuTime{0}, 255, label, text}
  };
  ZuCheck(append<SpanSource>(frame, [&rows](auto &writer) {
    for (const auto &row : rows)
      if (!writer.write(row)) return false;
    return true;
  }));
  frame = {};
  frame = open(key);
  ZuCheck(frame);
  if (!frame) return;
  bool ok = true;
  unsigned seen = 0;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &rows, &seen, &ok](auto done) {
    auto symbols = frame->column<SymColumn>(2);
    ok = symbols && symbols->dictEntries() == 1 && symbols->dictBytes() == 3;
    frame->readBy<SpanSource>(0, ZuDecimal{-2}, 3,
      [&rows, &seen, &ok](Offset i, const SpanSource &row) {
	ok &= i == seen++ && i < 3 && row.elapsed == rows[i].elapsed &&
	  row.quantity == rows[i].quantity && row.label == rows[i].label &&
	  row.text == rows[i].text;
      }, [done, &ok, &seen](const TblReaderContext &result) {
	done(ok && seen == 3 && !result.error.type() && result.next == 3);
      });
  }));
  // The wider source's 255 is present and collides with the UInt8 null on projection.
  seen = 0;
  ZuCheck(onShard<bool>(frame->shard(), [frame, &seen, &ok](auto done) {
    frame->read<SpanRecord>(0, 3, [&seen, &ok](Offset i, const SpanRecord &row) {
      ok &= i == seen++ && i < 2 && row.quantity == (i ? 254 : ZuCmp<uint8_t>::null());
    }, [done, &ok, &seen](const TblReaderContext &result) {
      done(ok && seen == 2 && result.error.type() && result.next == 2 && result.outRows == 2);
    });
  }));
}

struct DirectFields {
  Zdf::TableString	id;
  Zdf::TableString	region;
  uint64_t		seq;
  ZuCSpan		venue;
  ZuCSpan		message;
  ZuBSpan		attachment;
};
ZfStruct(, DirectFields,
  (id,		(Keys<0>),			String),
  (region,	(Keys<1>),			String),
  (seq,		(Series, Index, Keys<0>),	UInt64),
  (venue,	(Series, Keys<1>),		String),
  (message,	(Series),			String),
  (attachment,	(Series, Keys<1>),		Bytes));

struct DirectProjection {
  ZdfDB::BArray		attachment;
  Zdf::TableString	message;
  Zdf::TableString	venue;
};
ZfStruct(, DirectProjection,
  (attachment,	(Series),	Bytes),
  (message,	(Series),	String),
  (venue,	(Series),	String));

struct BytesOnly {
  ZuBSpan attachment;
};
ZfStruct(, BytesOnly, (attachment, (Series), Bytes));

static void directFields()
{
  ZuTestScope(directFields);
  using namespace ZdfDB;
  namespace TC = ZfFieldTC;
  const TableKey key{"direct", "capture"};
  auto schema = ZfSchema<DirectFields>::instance();
  const DirectFields constants{"capture", "US", 0, {}, {}, {}};
  auto frame = ZmBlock<TableRef>{}([&key, schema, &constants](auto done) {
    store->openTbl(key, {1, 0, 0}, schema, OpenMode::CreateIfMissing,
      {}, &constants, ZuMv(done));
  });
  ZuCheck(frame && frame->idField() && frame->idField()->id == "id");
  if (!frame) return;
  constexpr unsigned Rows = 6;
  const uint8_t binary[]{0, 0xff};
  const uint8_t tooLarge[4094]{};
  Event event;
  ZuCheck(append(frame, schema, [&tooLarge](auto &writer) {
    return writer.write({"capture", "US", 0, "ARCA", "reject", tooLarge});
  }, 1, &event));
  auto message = ZeString{} << event;
  ZuCheck(ZuCSpan{message}.find("attachment") >= 0, log_(message));
  ZuCheck(ZuCSpan{message}.find("offset 0") >= 0, log_(message));
  auto symbols = frame->column<SymColumn>(1);
  ZuCheck(symbols && frame->column<StrColumn>(2) && frame->column<ByteColumn>(3));
  if (!symbols) return;
  ZuCheck(onShard<bool>(frame->shard(), [frame, symbols](auto done) {
    done(!frame->count() && !symbols->dictEntries() && !symbols->dictBytes());
  }));
  ZuCheck(append(frame, schema, [&binary](auto &writer) {
    for (unsigned i = 0; i < Rows; ++i) {
      char message[]{'m', '\0', char('0' + i)};
      const auto bytes = i == 1 ? ZuBSpan{} : ZuBSpan{binary, i == 2 ? 1U : 2U};
      if (!writer.write({"capture", "US", i, "XNAS", {message, 3}, bytes})) return false;
    }
    return true;
  }));
  ZuCheck(onShard<bool>(frame->shard(), [frame, symbols](auto done) {
    done(frame->count() == Rows && symbols->dictEntries() == 1 && symbols->dictBytes() == 4);
  }));

  auto changed = [schema](bool duplicateID) {
    ZfFactory candidate;
    for (auto source : schema->fields) {
      auto type = candidate.addType(source->type->code);
      auto field = candidate.addField(type, source->id, source->props);
      field->keys = source->keys;
      if (duplicateID && source->id == "region") field->keys |= 1;
      if (!duplicateID && source->id == "venue") field->keys = 0;
    }
    candidate.finish();
    return candidate;
  };
  auto unkeyed = changed(false);
  ZuCheck(!ZmBlock<TableRef>{}([&key, &unkeyed](auto done) {
    store->openTbl(key, {1, 0, 0}, &unkeyed, OpenMode::FindOnly, ZuMv(done));
  }));
  auto duplicateID = changed(true);
  ZuCheck(!ZmBlock<TableRef>{}([&duplicateID](auto done) {
    store->openTbl({"direct", "duplicateID"}, {1, 0, 0}, &duplicateID,
      OpenMode::CreateIfMissing, ZuMv(done));
  }));
  frame = {};
  frame = open(key);
  ZuCheck(frame && frame->idField() && frame->idField()->id == "id");
  if (!frame) return;
  auto factory = frame->factory();
  auto region = factory->lookup("region");
  auto position = factory->lookup("seq");
  auto venue = factory->lookup("venue");
  ZuCheck(region >= 0 && position >= 0 && venue >= 0);
  if (region < 0 || position < 0 || venue < 0) return;
  ZuCheck(factory->fields[region]->get.get<TC::String>(frame->constants(), region) == "US");
  ZuCheck(factory->fields[position]->keys == 1 && factory->fields[venue]->keys == 2);
  // Scalar bindings resolve text storage from the frame, regardless of source keys.
  ZuCheck(append(frame, &unkeyed, [](auto &) { return true; }));
  ZfFactory wrong;
  wrong.addField(wrong.addType(TC::String), "attachment", ZfVFieldProp::Series());
  wrong.finish();
  ZuCheck(onShard<bool>(frame->shard(), [frame, &wrong](auto done) {
    frame->read(&wrong, 0, 1, [](Offset, ZuDateTime, const void *) {},
      [done](const TblReaderContext &result) { done(result.error.is<Event>()); });
  }));

  unsigned copied = 0;
  DirectProjection saved[Rows];
  ZuCheck(onShard<bool>(frame->shard(), [frame, &saved, &copied](auto done) {
    frame->read<DirectProjection>(0, Rows,
      [&saved, &copied](Offset offset, const DirectProjection &tuple) {
	if (offset >= Rows) return;
	saved[offset] = tuple;
	++copied;
      }, [done](const TblReaderContext &result) {
	done(!result.error.type() && result.outRows == Rows &&
	  result.next == Rows);
      });
  }));
  ZuCheck(copied == Rows);
  for (unsigned i = 0; i < Rows; ++i) {
    const char message[]{'m', '\0', char('0' + i)};
    const auto bytes = i == 1 ? ZuBSpan{} : ZuBSpan{binary, i == 2 ? 1U : 2U};
    ZuCheck(saved[i].message == ZuCSpan(message, 3) && saved[i].venue == "XNAS");
    ZuCheck(ZuBSpan{saved[i].attachment} == bytes);
  }

  auto bytesFrame = open<BytesOnly>({"direct", "bytesOnly"}, {1, 0, 0});
  ZuCheck(append<BytesOnly>(bytesFrame, [&tooLarge](auto &writer) {
    return writer.write({tooLarge});
  }, 1));
  ZuCheck(append<BytesOnly>(bytesFrame, [&binary](auto &writer) {
    return writer.write({binary});
  }));
  if (!bytesFrame) return;
  auto binaryFactory = bytesFrame->factory();
  ZuCheck(append(bytesFrame, binaryFactory, [binaryFactory, &tooLarge](auto &writer) {
    auto tuple = ZfLocal(binaryFactory);
    binaryFactory->fields[0]->set.set<TC::Bytes>(tuple.ptr(), 0, tooLarge);
    return writer.write(*tuple);
  }, 1));
  ZuCheck(onShard<bool>(bytesFrame->shard(), [bytesFrame](auto done) {
    done(bytesFrame->count() == 1);
  }));
}

struct DirectGetters {
  mutable uint8_t	scratch[3];
  mutable ZuBSpan	bytes;
  mutable unsigned	textCalls = 0;
  mutable unsigned	binaryCalls = 0;

  ZuCSpan message() const {
    ++textCalls;
    scratch[0] = 'X';
    scratch[1] = 0;
    scratch[2] = 'Z';
    return {reinterpret_cast<const char *>(scratch), 3};
  }
  const ZuBSpan &attachment() const {
    ++binaryCalls;
    scratch[0] = 0;
    scratch[1] = 0xff;
    bytes = {scratch, 2};
    return bytes;
  }
};
ZfStruct(, DirectGetters,
  ((message, RdFn),	(Series),	String),
  ((attachment, RdFn),	(Series),	Bytes));

static void directGetters()
{
  ZuTestScope(directGetters);
  using namespace ZdfDB;
  auto frame = open<DirectGetters>({"direct", "scratch"}, {1, 0, 0});
  ZuCheck(append<DirectGetters>(frame, [](auto &writer) {
    DirectGetters tuple{};
    return writer.write(tuple) && tuple.textCalls == 1 && tuple.binaryCalls == 1;
  }));
  if (!frame) return;
  ZuCSpan messages[1];
  ZuBSpan attachments[1];
  ZuCheck(onShard<bool>(frame->shard(), [frame, &messages, &attachments](auto done) {
    const ReadCol selection[]{
      {0, ZuSpan<ZuCSpan>{messages}}, {1, ZuSpan<ZuBSpan>{attachments}}
    };
    frame->read(0, selection, [&messages, &attachments, done](const TblReaderContext &result) {
      const uint8_t bytes[]{0, 0xff};
      done(!result.error.type() && result.outRows == 1 &&
	messages[0] == ZuCSpan{"X\0Z", 3} && attachments[0] == ZuBSpan{bytes});
    });
  }));
}

#ifdef Zdf_TEST
struct FollowRow {
  uint128_t	quantity;
  ZuCSpan	venue;
  ZuBSpan	payload;
};
ZfStruct(, FollowRow,
  (quantity,	(Series),		UInt128),
  (venue,	(Series, Keys<1>),	String),
  (payload,	(Series),		Bytes));

struct FollowTest {
  TableRef				frame;
  ZdfDB::TestState			probe;
  ZmRef<Zdf::Table>			input = new Zdf::Table;
  ZmRef<ZdfDB::FollowCtrl>		tuples, batches;
  ZdfDB::TableWriter<FollowRow>		*scalar = nullptr;
  Zdf::Offset				nextRow = 1, nextBatch = 1;
  int128_t				numbers[3];
  ZuCSpan				venues[3];
  ZuBSpan				payloads[3];
  uint8_t				bytes[7][2]{};
  uint8_t				oversized[4094]{};
  unsigned				errors = 0;
  bool					valid = true;
  bool					acquired = false;
  unsigned				started = 0;

  void init() {
    input->rows = 7;
    auto values = zdftest::column<uint128_t>(*input, 7);
    auto indices = zdftest::column<uint8_t>(*input, 7);
    auto data = zdftest::column<ZuBSpan>(*input, 7);
    ZmRef<Zdf::Table> dict = new Zdf::Table;
    dict->rows = 2;
    auto labels = zdftest::column<ZuCSpan>(*dict, 2);
    labels[0] = "XNAS";
    labels[1] = "ARCX";
    input->columns[1]->dictionary = dict->columns[0];
    for (unsigned i = 0; i < 7; ++i) {
      values[i] = i == 3 ? uint128_t(ZuCmp<int128_t>::maximum()) + 1 : i;
      indices[i] = i & 1;
      bytes[i][1] = i;
      data[i] = ZuBSpan{bytes[i], 2};
    }
    data[6] = ZuBSpan{oversized, sizeof(oversized)};
  }

  bool check(Zdf::Offset rank, uint128_t quantity, ZuCSpan venue, ZuBSpan payload) {
    for (const auto &info : frame->columns())
      if (info.end() <= rank) return false;
    return rank < 6 && quantity == (rank == 3 ? uint128_t(ZuCmp<int128_t>::maximum()) : rank) &&
      venue == (rank & 1 ? "ARCX" : "XNAS") && payload == ZuBSpan{bytes[rank], 2};
  }

  bool follow() {
    using namespace ZdfDB;
    return onShard<bool>(frame->shard(), [this](auto done) {
      const ColIndex ids[]{0, 1, 2};
      tuples = frame->follow(MaxOffset, ids, [this](
	FollowCtrl &ctrl, Offset rank, const ZfVTuple &tuple)
      {
	auto fields = tuple.schema->fields;
	valid &= rank == nextRow++;
	valid &= check(rank, fields[0]->get.get<ZfFieldTC::UInt128>(&tuple, 0),
	  fields[1]->get.get<ZfFieldTC::String>(&tuple, 1),
	  fields[2]->get.get<ZfFieldTC::Bytes>(&tuple, 2));
	if (rank == 1) {
	  ctrl.pause();
	  valid &= scalar && scalar->write({2, "XNAS", {bytes[2], 2}});
	}
      }, [this, done] { ++started; done(true); }, [this, done](Event) {
	valid = false;
	if (!started) done(false);
      });
    }) && onShard<bool>(frame->shard(), [this](auto done) {
      const ReadCol selection[]{
	{0, ZuSpan<int128_t>{numbers}}, {1, ZuSpan<ZuCSpan>{venues}},
	{2, ZuSpan<ZuBSpan>{payloads}}
      };
      batches = frame->follow(MaxOffset, selection, [this](FollowCtrl &, ReadRange range) {
	valid &= range.filled && range.filled <= 3 && range.next == nextBatch + range.filled;
	for (unsigned i = 0; i < range.filled && i < 3; ++i)
	  valid &= check(nextBatch++, numbers[i], venues[i], payloads[i]);
      }, [this, done] { ++started; done(true); }, [this, done](Event) {
	valid = false;
	if (started < 2) done(false);
      });
    });
  }

  bool write(Zdf::Offset at, unsigned count, bool replay = false) {
    using namespace ZdfDB;
    return onShard<bool>(frame->shard(), [this, at, count, replay](auto done) {
      constexpr WriteColumn bindings[]{{0, 0}, {1, 1}, {2, 2}};
      auto ready = [this, at, count, replay, done](ZmRef<TblWriter> writer) {
	acquired = true;
	auto reads = probe.counts.readSegments;
	auto finish = [this, writer, done](bool ok) {
	  writer->stop([this, done, ok] {
	    testState() = nullptr;
	    done(ok && valid);
	  });
	};
	auto result = [this, at, count, replay, reads, finish](const TblWriteContext &ctx) {
	  bool partial = at == 5;
	  auto filled = count - unsigned(partial);
	  bool ok = ctx.outRows == filled && bool(ctx.error.type()) == partial &&
	    ctx.clamped == unsigned(at == 3 && !replay) && errors == unsigned(partial);
	  if (!at || replay) ok &= probe.counts.readSegments == reads;
	  else ok &= probe.counts.readSegments > reads;
	  finish(ok);
	};
	if (!writer->write(at, input, at, count, result)) finish(false);
      };
      testState() = &probe;
      acquired = false;
      auto error = [this, done](Event) {
	++errors;
	if (!acquired) {
	  testState() = nullptr;
	  done(false);
	}
      };
      if (!frame->write(*input, bindings, ready, error)) {
	testState() = nullptr;
	done(false);
      }
    });
  }
};

static void bulkFollowers()
{
  ZuTestScopeRT(bulkFollowers);
  using namespace ZdfDB;
  FollowTest test;
  test.frame = open<FollowRow>({"test", "bulkFollowers"}, {1, 0, 0});
  ZuCheckRT(test.frame);
  if (!test.frame) return;
  test.init();
  ZuCheckRT(test.write(0, 1));
  auto following = test.follow();
  ZuCheckRT(following);
  if (!following) {
    onShard<bool>(test.frame->shard(), [&test](auto done) {
      if (test.tuples && !test.tuples->stopped()) test.tuples->stop([done] { done(false); });
      else done(false);
    });
    return;
  }
  ZuCheckRT(append<FollowRow>(test.frame, [&test](auto &writer) {
    test.scalar = &writer;
    bool ok = writer.write({1, "ARCX", {test.bytes[1], 2}});
    test.scalar = nullptr;
    return ok && test.nextBatch == 1 && test.nextRow == 2 && test.tuples->paused();
  }));
  ZuCheckRT(test.write(3, 2));
  ZuCheckRT(onShard<bool>(test.frame->shard(), [&test](auto done) {
    bool ok = test.nextBatch == 5 && test.nextRow == 2;
    test.tuples->resume();
    done(ok && test.nextRow == 5 && test.valid);
  }));
  ZuCheckRT(test.write(3, 2, true));
  ZuCheckRT(test.write(5, 2));
  ZuCheckRT(onShard<bool>(test.frame->shard(), [&test](auto done) {
    test.tuples->stop([&test, done] {
      test.batches->stop([&test, done] {
	done(test.nextRow == 6 && test.nextBatch == 6 && test.valid);
      });
    });
  }));
}
#endif

static void catalog()
{
#ifdef Zdf_TEST
  if (getenv("ZDF_FAIL_CATALOG")) { missingCatalog(); return; }
#endif
  ZuTestScope(catalog);
  ZuTestCall(historicalEpoch);
  ZuTestCall(frameConstants);
  ZuTestCall(timeFloor);
  ZuTestCall(timeAndDuration);
  ZuTestCall(nativeAndRuntime);
  ZuTestCall(compatibility);
  ZuTestCall(stringProperties);
  ZuTestCall(spanBindings);
  ZuTestCall(directFields);
  ZuTestCall(directGetters);
  ZuTestCall(stringBindings);
  ZuTestCall(externalTime);
  ZuTestCall(getterOnly);
  ZuTestCall(versionAndRetry);
  ZuTestCall(prefixNulls);
#ifdef Zdf_TEST
  ZuTestCall(prefixInsert);
  ZuTestCall(bulkFollowers);
#endif
  ZuTestCall(insertAligned);
  ZuTestCall(integerBindings);
  ZuTestCall(checkedUInt128);
  ZuTestCall(projectionRange);
  ZuTestCall(concurrentEpoch);
  ZuTestCall(componentNames);
  ZuTestCall(damagedComponent, (Zdf::TableKey{"test", "wrongEpoch"}),
    ZdfDB::ColType::Time, ZuDateTime{1975, 1, 1});
  ZuTestCall(damagedComponent, (Zdf::TableKey{"test", "unknownType"}),
    uint8_t{255}, ZuDateTime{1980, 1, 1});
  ZuTestCall(damagedComponent, (Zdf::TableKey{"test", "decimalDelta"}),
    ZdfDB::ColType::DecimalDelta, ZuDateTime{1980, 1, 1});
  ZuTestCall(standaloneNames);
  ZuTestCall(dictionaries);
  ZuTestCall(directPolicies);
  ZuTestCall(closedStore);
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfDBStoreTest");
  parse(argc, argv);
  ZuTestMain();
  auto module = zdftest::storeModule();
  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(module, getenv("ZDB_CONNECT"), true, true,
      "dictEntries: 2, dictBytes: 8,");
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new zdftest::SagaDB();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    auto limits = ZdfDB::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "ZdfDBStoreTest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	store->close();
	ZiLOG(Info, "ZdfDBStoreTest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new ZdfDB::Store{};
    store->init(db, limits, Zi::Path{ZuCSpan{getenv("ZDF_LIBDIR")}});
    Zdb_::SagaDefs defs;
    ZdfDB::Store::addSagas(defs);
    db->sagas(ZuMv(defs));
    ZuTestCall(dictionaryConfig);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "ZdfDBStoreTest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "ZdfDBStoreTest", "database start failed");
    waitFor(ready);

    if (!interrupted) {
      store->run(0, []() {
        store->open([](bool ok) {
	  opened = ok;
	  finish();
        });
      });
      waitFor(finished);
      if (opened) ZuTestCall(catalog);
    }

    db->stop(); // closes all tables

    store->final();
    db->final();

    ZiLOG(Debug, "ZdfDBStoreTest", (ZeString{} << '\n' << Ztc::hashCSV()));

    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfDBStoreTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfDBStoreTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfDBStoreTest", "SIGINT");

  ZuCHECK(!interrupted && lifecycleOK && opened, "Zdf store lifecycle");
  ZiLog::stop();
  return 0;
}

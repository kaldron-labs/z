//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)


#include <atomic>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>

#include <zof/ZiLog.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/ZdfStore.hh>

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

// database
ZmRef<Zdb> db;

using namespace ZuTestUtil;

static ZmAtomic<unsigned> opened{0};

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

struct HistoricalRow {
  ZuTime	primary;
  ZuTime	source;
};
ZfStruct(, HistoricalRow,
  (primary,	(Ctor<0>, Series, Index),				Time),
  (source,	(Ctor<1>, Series, Deflt<"2019/01/01"_z>),		Time));

struct ExtendedRow {
  ZuTime	early;
  ZuTime	primary;
  ZuTime	source;
};
ZfStruct(, ExtendedRow,
  (early,	(Ctor<0>, Series),					Time),
  (primary,	(Ctor<1>, Series, Index),				Time),
  (source,	(Ctor<2>, Series),					Time));

struct SourceRow {
  ZuTime	source;
};
ZfStruct(, SourceRow,
  (source,	(Ctor<0>, Series),					Time));

using HistoricalPrimary = ZfField(HistoricalRow, primary);
using HistoricalSource = ZfField(HistoricalRow, source);

template <typename T, typename L>
static T awaitShard(L start)
{
  T value{};
  ZmAtomic<unsigned> complete = 0;
  store->run(0, [
    start = ZuMv(start), &value, &complete
  ]() mutable {
    start([&value, &complete](T result) {
      value = ZuMv(result);
      complete = 1;
      done.post();
    });
  });
  waitFor(complete);
  return value;
}

template <typename Row, bool Synthetic, bool Create, typename ...Epoch>
static auto openFrame(Zdf::IDString name, Epoch... epoch)
{
  using Ref = ZmRef<Zdf::DataFrame<Row, Synthetic>>;
  return awaitShard<Ref>([name, ...epoch = epoch](auto done) {
    store->openDF<Row, Synthetic, Create>(0, name, epoch..., ZuMv(done));
  });
}

template <typename DF, typename L>
static bool append(const ZmRef<DF> &df, L write, unsigned expectedErrors = 0)
{
  if (!df) return false;
  unsigned errors = 0;
  bool acquired = false;
  return awaitShard<bool>([df, write = ZuMv(write), expectedErrors,
    &acquired, &errors](auto done) mutable {
    bool accepted = df->write(
      [write = ZuMv(write), done, expectedErrors, &acquired, &errors](auto writer) mutable {
	acquired = true;
	write(writer.ptr());
	bool ok = errors == expectedErrors && writer->failed() == bool(expectedErrors);
	writer->stop();
	done(ok);
      },
      [done, &acquired, &errors](ZeException event) {
	if (!acquired) {
	  ZiLogEvent(ZuMv(event));
	  done(false);
	} else {
	  ++errors;
	}
      });
    if (!accepted) done(false);
  });
}

static Zdf::IDString fixtureName(ZuCSpan prefix, uint64_t fixtureID)
{
  Zdf::IDString name;
  name << prefix << fixtureID;
  return name;
}

static auto ns(int64_t n) { return ZuTime{0, n}; }

static bool checkOffsets(
  ZmRef<Zdf::TimeSeries> series, ZuTime epoch,
  ZuSpan<const int64_t> expected, Zdf::Offset first = 0)
{
  if (series->epoch() != epoch) return false;
  return awaitShard<bool>([series, expected, first, epoch](auto done) {
    series->seek(first, [series, expected, first, epoch, done, i = 0U](
      auto &ctrl, ZuFixed value
    ) mutable -> bool {
      bool good = *value && ctrl.reader.offset() == first + i + 1 &&
	value.mantissa == expected[i] && series->time(value.mantissa) == epoch + ns(expected[i]);
      if (good && ++i < expected.length()) return true;
      ctrl.stop();
      done(good);
      return false;
    }, [done](ZeException event) {
      ZiLogEvent(ZuMv(event));
      done(false);
    });
  });
}

static void historicalEpoch(uint64_t fixtureID)
{
  ZuTestScope(historicalEpoch);
  using P = HistoricalPrimary;
  using S = HistoricalSource;
  auto name = fixtureName("hist", fixtureID);
  const ZuTime epoch{"1980/01/01"};
  int64_t primary[]{100, 250};
  int64_t source[]{80, 0};
  auto df = openFrame<HistoricalRow, false, true>(name, epoch);
  bool ok = append(df, [epoch](auto writer) {
    writer->write({epoch + ns(100), epoch + ns(80)});
    writer->write({epoch + ns(250), epoch});
  });
  ok = ok && checkOffsets(df->series<P>(), epoch, primary) &&
    checkOffsets(df->series<S>(), epoch, source);
  df = {};
  df = openFrame<HistoricalRow, false, false>(name);
  ok = ok && df && checkOffsets(df->series<P>(), epoch, primary) &&
    checkOffsets(df->series<S>(), epoch, source);
  ZuCHECK(ok, "historicalEpoch declared primary and source round-trip");

  auto dfDefault = openFrame<HistoricalRow, false, true>(fixtureName("deflt", fixtureID));
  const ZuTime earliest{"2019/01/01"};
  ZuCHECK(dfDefault && dfDefault->series<P>()->epoch() == earliest &&
    dfDefault->series<S>()->epoch() == earliest, "historicalEpoch earliest effective default");

  using Time = Zdf::TimeField<SourceRow>;
  using SyntheticSource = ZfField(SourceRow, source);
  auto zeroName = fixtureName("zero", fixtureID);
  auto zero = openFrame<SourceRow, true, true>(zeroName, ZuTime{0});
  ok = append(zero, [](auto writer) {
    writer->write({ns(80)}, ns(100));
    writer->write({ns(0)}, ns(250));
  });
  zero = {};
  zero = openFrame<SourceRow, true, false>(zeroName);
  ZuCHECK(ok && zero && checkOffsets(zero->series<Time>(), ZuTime{0}, primary) &&
    checkOffsets(zero->series<SyntheticSource>(), ZuTime{0}, source),
    "historicalEpoch synthetic event time with explicit Unix zero");
}

static void epochOnReopen(uint64_t fixtureID)
{
  ZuTestScope(epochOnReopen);
  using P = ZfField(ExtendedRow, primary);
  using S = ZfField(ExtendedRow, source);
  using Early = ZfField(ExtendedRow, early);
  const ZuTime epoch{"1980/01/01"};
  const ZuTime candidate{"1975/01/01"};
  auto name = fixtureName("extend", fixtureID);
  auto first = openFrame<HistoricalRow, false, true>(name, epoch);
  bool ok = append(first, [epoch](auto writer) {
    writer->write({epoch + ns(100), epoch + ns(80)});
  });
  first = {};
  auto extended = openFrame<ExtendedRow, false, true>(name, candidate);
  ok = ok && extended && extended->series<Early>()->epoch() == epoch &&
    extended->series<P>()->epoch() == epoch && extended->series<S>()->epoch() == epoch;
  ok = ok && append(extended, [epoch](auto writer) {
    writer->write({epoch, epoch + ns(250), epoch});
  });
  int64_t primary[]{100, 250};
  int64_t source[]{80, 0};
  int64_t early[]{0};
  ZuCHECK(ok && checkOffsets(extended->series<P>(), epoch, primary) &&
    checkOffsets(extended->series<S>(), epoch, source) &&
    checkOffsets(extended->series<Early>(), epoch, early),
    "epochOnReopen preserves the epoch when a new field is ordered first");

  auto legacy = fixtureName("legacy", fixtureID);
  using TimeRef = ZmRef<Zdf::TimeSeries>;
  auto openLegacy = [legacy](ZuCSpan field, ZuTime epoch) {
    Zdf::IDString name;
    name << legacy << '/' << field;
    return awaitShard<TimeRef>([name, epoch](auto done) {
      store->openTimeSeries<true>(0, name, epoch, ZuMv(done));
    });
  };
  auto oldPrimary = openLegacy("primary", epoch);
  auto oldSource = openLegacy("source", candidate);
  auto mismatch = openFrame<ExtendedRow, false, true>(legacy, epoch);
  auto unchanged = openFrame<HistoricalRow, false, false>(legacy);
  Zdf::IDString missingName;
  missingName << legacy << "/early";
  auto missing = awaitShard<TimeRef>([missingName](auto done) {
    store->openTimeSeries<false>(0, missingName, ZuTime{}, ZuMv(done));
  });
  ZuCHECK(oldPrimary && oldSource && !mismatch && !missing && unchanged &&
    unchanged->series<HistoricalPrimary>()->epoch() == epoch &&
    unchanged->series<HistoricalSource>()->epoch() == candidate,
    "epochOnReopen rejects a conflicting legacy origin before metadata changes");
}

static void timeFloor(uint64_t fixtureID)
{
  ZuTestScope(timeFloor);
  const ZuTime epoch{"1980/01/01"};
  auto df = openFrame<HistoricalRow, false, true>(fixtureName("floor", fixtureID), epoch);
  bool ok = append(df, [epoch](auto writer) {
    writer->write({epoch, epoch});
    writer->write({epoch - ns(1), epoch});
  }, 1);
  using P = HistoricalPrimary;
  using S = HistoricalSource;
  int64_t floor[]{0};
  ok = ok && checkOffsets(df->series<P>(), epoch, floor) &&
    checkOffsets(df->series<S>(), epoch, floor);
  ZuCHECK(ok, "timeFloor includes the epoch and rejects a primary value one nanosecond below");
  auto secondary = openFrame<HistoricalRow, false, true>(fixtureName("sfloor", fixtureID), epoch);
  ok = append(secondary, [epoch](auto writer) {
    writer->write({epoch, epoch});
    writer->write({epoch + ns(1), epoch - ns(1)});
  }, 1);
  ok = ok && awaitShard<bool>([secondary](auto done) {
    done(secondary->series<P>()->count() == 2 && secondary->series<S>()->count() == 1);
  });
  ZuCHECK(ok, "timeFloor rejects a secondary timestamp without discarding the primary append");
}

static int64_t primaryNS(Zdf::Offset row)
{
  return 10 + (row + 1)/2;
}

static int64_t sourceNS(Zdf::Offset row)
{
  constexpr int64_t offsets[]{80, 0, 0, 40};
  return offsets[row % 4];
}

using HistoricalFrame = Zdf::DataFrame<HistoricalRow>;

static bool checkProjection(
  const ZmRef<HistoricalFrame> &df, ZuTime epoch, Zdf::Offset first,
  unsigned expected)
{
  if (!df) return false;
  ZuFixed primary[3], source[3];
  auto columns = ZuTuple{ZuSpan<ZuFixed>{primary}, ZuSpan<ZuFixed>{source}};
  auto result = awaitShard<Zdf::ReadResult>([df, epoch, first, columns](auto done) {
    df->readTime<HistoricalPrimary, HistoricalSource>(
      epoch + ns(primaryNS(first)), columns, ZuMv(done));
  });
  if (result.is<ZeException>()) {
    ZiLogEvent(ZuMv(result).p<ZeException>());
    return false;
  }
  const auto &range = result.p<Zdf::ReadRange>();
  if (range.filled != expected || range.next != first + expected) return false;
  for (unsigned i = 0; i < expected; ++i) {
    if (primary[i].mantissa != primaryNS(first + i) ||
	source[i].mantissa != sourceNS(first + i))
      return false;
  }
  return true;
}

struct TimeFollower {
  Zdf::Offset		*next;
  bool			*ok;
  Zdf::Offset		catchUpOffset;
  ZmFn<void(bool)>	ready;
  ZuTime		epoch;
  Zdf::TimeSeries	*primarySeries;
  Zdf::TimeSeries	*sourceSeries;

  void value(HistoricalFrame::FollowCtrl &, Zdf::Offset offset, ZuFixed primary, ZuFixed source) {
    *ok = *ok && offset == *next &&
      primarySeries->time(primary.mantissa) == epoch + ns(primaryNS(offset)) &&
      sourceSeries->time(source.mantissa) == epoch + ns(sourceNS(offset));
    ++*next;
  }

  void caughtUp() {
    auto fn = ZuMv(ready);
    fn(*ok && *next == catchUpOffset);
  }

  void error(ZeException event) {
    ZiLogEvent(ZuMv(event));
    *ok = false;
    auto fn = ZuMv(ready);
    fn(false);
  }
};

static void sourceTimestamps(uint64_t fixtureID)
{
  ZuTestScope(sourceTimestamps);
  auto name = fixtureName("source", fixtureID);
  const ZuTime epoch{"1980/01/01"};
  constexpr Zdf::Offset first = Zdf::MaxBlkCount - 1;
  constexpr Zdf::Offset end = Zdf::MaxBlkCount + 3;
  auto df = openFrame<HistoricalRow, false, true>(name, epoch);
  bool ok = append(df, [epoch](auto writer) {
    for (Zdf::Offset row = 0; row < end; ++row)
      writer->write({epoch + ns(primaryNS(row)), epoch + ns(sourceNS(row))});
  });
  ok = ok && awaitShard<bool>([df](auto done) {
    done(df->series<HistoricalPrimary>()->blkCount() > 1 &&
      df->series<HistoricalSource>()->blkCount() > 1);
  });
  df = {};
  df = openFrame<HistoricalRow, false, true>(name, ZuTime{0});
  ZuCHECK(ok && df, "sourceTimestamps imported and reopened with a block rollover");
  if (!ok || !df) return;
  Zdf::Offset next = first;
  bool valuesOK = true;
  ZmRef<HistoricalFrame::FollowCtrl> reader;
  bool replayOK = awaitShard<bool>([df, epoch, &reader, &next, &valuesOK](auto done) {
    reader = df->followTime<HistoricalPrimary, HistoricalSource>(
      epoch + ns(primaryNS(first)),
      TimeFollower{&next, &valuesOK, end, ZuMv(done), epoch,
	df->series<HistoricalPrimary>().ptr(), df->series<HistoricalSource>().ptr()});
  });
  bool appended = append(df, [epoch](auto writer) {
    for (Zdf::Offset row = end; row < end + 3; ++row)
      writer->write({epoch + ns(primaryNS(row)), epoch + ns(sourceNS(row))});
  });
  bool liveOK = awaitShard<bool>([&reader, &next, &valuesOK](auto done) {
    reader->stop();
    reader = {};
    done(valuesOK && next == end + 3);
  });
  ZuCHECK(replayOK && appended && liveOK,
    "sourceTimestamps lookup starts at the first equal primary and follows a later import");
  df = {};
  df = openFrame<HistoricalRow, false, false>(name);
  ZuCHECK(checkProjection(df, epoch, first, 3) && checkProjection(df, epoch, end, 3),
    "sourceTimestamps compound reads preserve both offset streams after reopen");
}

static void persistentReopen(uint64_t fixtureID)
{
  ZuTestScope(persistentReopen);
  const ZuTime epoch{"1980/01/01"};
  int64_t primary[]{100, 250};
  int64_t source[]{80, 0};
  auto historical = openFrame<HistoricalRow, false, false>(fixtureName("hist", fixtureID));
  auto synthetic = openFrame<SourceRow, true, false>(fixtureName("zero", fixtureID));
  ZuCHECK(historical && checkOffsets(historical->series<HistoricalPrimary>(), epoch, primary) &&
    checkOffsets(historical->series<HistoricalSource>(), epoch, source),
    "historicalEpoch reads declared timestamps from the reopened backend");
  using Time = Zdf::TimeField<SourceRow>;
  using Source = ZfField(SourceRow, source);
  ZuCHECK(synthetic && checkOffsets(synthetic->series<Time>(), ZuTime{0}, primary) &&
    checkOffsets(synthetic->series<Source>(), ZuTime{0}, source),
    "historicalEpoch reads synthetic timestamps and Unix zero from the reopened backend");

  auto rolled = openFrame<HistoricalRow, false, false>(fixtureName("source", fixtureID));
  ZuCHECK(checkProjection(rolled, epoch, Zdf::MaxBlkCount - 1, 3) &&
    checkProjection(rolled, epoch, Zdf::MaxBlkCount + 3, 3),
    "sourceTimestamps finds the projected rows from the reopened backend");
}

static void concurrentEpoch(uint64_t fixtureID)
{
  ZuTestScope(concurrentEpoch);
  using Original = ZmRef<HistoricalFrame>;
  using Extended = ZmRef<Zdf::DataFrame<ExtendedRow>>;
  using Early = ZfField(ExtendedRow, early);
  using Primary = ZfField(ExtendedRow, primary);
  using Source = ZfField(ExtendedRow, source);
  auto name = fixtureName("race", fixtureID);
  const ZuTime epoch{"1980/01/01"};
  const ZuTime alternate{"1975/01/01"};

  Original original;
  Extended extended;
  unsigned remaining = 2;
  bool ok = awaitShard<bool>([
    name, epoch, alternate, &original, &extended, &remaining
  ](auto done) {
    auto complete = [done, epoch, &original, &extended, &remaining]() {
      if (--remaining) return;
      done(original && extended && original->series<HistoricalPrimary>()->epoch() == epoch &&
	original->series<HistoricalSource>()->epoch() == epoch &&
	extended->series<Early>()->epoch() == epoch &&
	extended->series<Primary>()->epoch() == epoch &&
	extended->series<Source>()->epoch() == epoch);
    };
    store->openDF<HistoricalRow, false, true>(0, name, epoch,
      [complete, &original](Original df) { original = ZuMv(df); complete(); });
    store->openDF<ExtendedRow, false, true>(0, name, alternate,
      [complete, &extended](Extended df) { extended = ZuMv(df); complete(); });
  });
  ZuCHECK(ok, "concurrent create-if-missing requests share the first accepted origin");
}

static void historicalStorage(ZuCSpan module)
{
  ZuTestScopeRT(historicalStorage);
  ZuCSpan mode = getenv("ZDF_TEST_PERSISTENCE");
  if (mode && (!module || (mode != "seed" && mode != "reopen")))
    throw ZeEXCEPT(Error, "ZdfStoreTest", "select seed or reopen with a persistent backend");
  if (mode == "reopen") {
    ZuTestCallRT(persistentReopen, 1);
  } else {
    auto now = Zm::now();
    uint64_t fixtureID = mode ? 1 : uint64_t(now.sec()) * 1000000000 + now.nsec();
    ZuTestCallRT(historicalEpoch, fixtureID);
    ZuTestCallRT(epochOnReopen, fixtureID);
    ZuTestCallRT(concurrentEpoch, fixtureID);
    ZuTestCallRT(timeFloor, fixtureID);
    ZuTestCallRT(sourceTimestamps, fixtureID);
  }
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfStoreTest");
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
	ZiLOG(Info, "ZdfStoreTest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	ZiLOG(Info, "ZdfStoreTest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "ZdfStoreTest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "ZdfStoreTest", "database start failed");
    waitFor(ready);

    if (!interrupted) {
      store->run(0, []() {
        store->open([](bool ok) {
	  opened = ok;
	  finish();
        });
      });
      waitFor(finished);
      if (opened) ZuTestCall(historicalStorage, module);
    }

    db->stop(); // closes all tables

    db->final();

    ZiLOG(Debug, "ZdfStoreTest", (ZeString{} << '\n' << Ztc::hashCSV()));

    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfStoreTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfStoreTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfStoreTest", "SIGINT");

  ZuCHECK(!interrupted && lifecycleOK && opened, "Zdf store lifecycle");
  ZiLog::stop();
  return 0;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuSort.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdfDBStore.hh>
#include <zof/ZdfDBTest.hh>
#include <zof/ZdfPq.hh>
#include "ZdfPqTestStore.hh"

#include "../../zdf_db/test/ZdfTestCf.hh"

#include "ZiTest.hh"
#include "ZiTestDir.hh"
#include "ZdfPqTestData.hh"

using namespace ZuTestUtil;
using namespace ZdfPqTest;

class Fixture {
  class DB : public ZmHeap<DB>, public ZdbSagaDB {
  friend inline ZuStringT<"ZdfPqTest.DB"> ZmHeapID(DB *);

  public:
    explicit DB(Fixture *owner_) : owner{owner_} { }
    Fixture	*owner;
  };

public:
  ~Fixture() { stop(); }

  bool start() {
    auto cf = zdftest::testCf({}, {}, false, true);
    auto config = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    m_mx = new ZiMultiplex{ZiMxParams_load("mx", config.mx.p<const ZfCf::AnyNode *>())};
    ZdbCf dbCf{config.zdb.p<const ZfCf::AnyNode *>()};
    auto limits = ZdfDB::Store::dbCf(cf, dbCf);
    m_db = new DB{this};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->owner->m_ready.post(); },
      .downFn = [](Zdb *db, bool failed) {
	auto &owner = *static_cast<DB *>(db)->owner;
	owner.m_store.close();
	if (failed) owner.m_failed = true;
	owner.m_ready.post();
      }
    }, zdftest::testStore({}));
    m_store.init(m_db, limits, Zi::Path{getenv("ZDF_LIBDIR")});
    Zdb_::SagaDefs defs;
    ZdfDB::Store::addSagas(defs);
    m_db->sagas(ZuMv(defs));
    if (!(m_mxStarted = m_mx->start()) || !(m_dbStarted = m_db->start())) return false;
    m_ready.wait();
    return !m_failed && ZmBlock<bool>{}([this](auto done) {
      m_store.run(0, [this, done]() mutable { m_store.open(ZuMv(done)); });
    });
  }

  bool stop() {
    bool ok = true;
    if (m_dbStarted) {
      m_dbStarted = false;
      ok = m_db->stop();
    }
    if (m_db) {
      m_store.final();
      m_db->final();
      m_db = {};
    }
    if (m_mxStarted) {
      m_mxStarted = false;
      ok = m_mx->stop() && ok;
    }
    return ok && !m_failed;
  }

  ZdfDB::Store &store() { return m_store; }

private:
  ZuPtr<ZiMultiplex>	m_mx;
  ZmRef<ZdbSagaDB>	m_db;
  ZdfDB::Store		m_store;
  ZmSemaphore		m_ready;
  ZmAtomic<unsigned>	m_failed{0};
  bool			m_mxStarted = false;
  bool			m_dbStarted = false;
};

struct TableValues {
  ZuDecimal		timestamps[Rows];
  ZuDecimal		prices[Rows];
  ZuDecimal		fractions[Rows];
  int128_t		counts[Rows];
  double		signals[Rows];
};

static void checkTable(
  ZdfDB::Store &store, unsigned group, Zdf::TableString ns)
{
  using namespace ZdfDB;
  ZuTestScopeRT(checkTable);
  TableKey key{ZuMv(ns), TableString{symbol(group)}};
  auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &key](auto done) {
    store.openTbl(key, done);
  });
  ZuCheckRT(bool(frame));
  if (!frame) return;
  auto schema = frame->schema();
  for (auto field : schema->fields) {
    if (field->id == "timestamp") ZuCheckRT(field->type->code == ZfFieldTC::DateTime);
    if (field->id == "trade_count") ZuCheckRT(field->type->code == ZfFieldTC::Int64);
  }
  TableValues values{};
  ReadCol selection[] = {
    {frame->colIndex("timestamp"), ZuSpan<ZuDecimal>{values.timestamps, Rows}},
    {frame->colIndex("price"), ZuSpan<ZuDecimal>{values.prices, Rows}},
    {frame->colIndex("fraction"), ZuSpan<ZuDecimal>{values.fractions, Rows}},
    {frame->colIndex("trade_count"), ZuSpan<int128_t>{values.counts, Rows}},
    {frame->colIndex("signal"), ZuSpan<double>{values.signals, Rows}}
  };
  // @z{push; disable: escaping_callback_borrow}
  auto filled = ZmBlock<bool>{}([frame, &selection](auto done) {
    frame->run([frame, &selection, done]() mutable {
      if (frame->count() != Rows) { done(false); return; }
      frame->read(0, selection, [done](const TblReaderContext &result) mutable {
	done(!result.error.type() && result.inRows == Rows && result.outRows == Rows &&
	  result.next == Rows && !result.rounded && !result.clamped &&
	  !result.nulled && !result.zeroed);
      });
    });
  });
  // @z{pop}
  ZuCheckRT(filled);
  if (!filled) return;
  auto bits = [](double value) { return ZuPun<double, uint64_t>(value).out; };
  for (unsigned row = 0; row < Rows; ++row) {
    unsigned time = group * Rows + row;
    ZuCheckRT(values.timestamps[row] == TimeColumn::decimalOffset(time));
    auto count = row == 2 || Counts[row] == INT64_MIN ?
      ZuCmp<int128_t>::null() : int128_t(Counts[row]);
    ZuCheckRT(values.counts[row] == count);
    if (!row || row == 3) {
      ZuCheckRT(values.prices[row] == ZuDecimal{row ? "-123.45" : "123.45"});
    } else {
      ZuCheckRT(!*values.prices[row]);
    }
    if (row == 2) {
      ZuCheckRT(!*values.fractions[row]);
    } else {
      ZuCheckRT(values.fractions[row].value == (row == 3 ? -1 : 1));
    }
    if (row < 2) ZuCheckRT(bits(values.signals[row]) == SignalBits[row]);
  }
  ZuCheckRT(ZuNull(values.signals[2]) && ZuNull(values.signals[3]));
}

static void convert(
  ZdfDB::Store &store, const Zi::Path &path, Zdf::TableString ns, int encoding)
{
  ZuTestScopeRT(convert);
  bool written = writeFixture(path, encoding);
  ZuCheckRT(written);
  if (!written) return;
  ZmAtomic<unsigned> magnitude{0};
  ZmAtomic<unsigned> fraction{0};
  ZmAtomic<unsigned> unexpected{0};
  ZdfPq::LoadOptions options{
    .nameSpace = ns, .version = {1, 0, 0}, .id = "symbol", .time = "timestamp",
    .diagnostic = [&magnitude, &fraction, &unexpected](const ZdfPq::LoadIssue &issue) {
      if (issue.row != 1 || issue.group != magnitude || issue.key.name != symbol(issue.group) ||
	  !issue.event)
	++unexpected;
      else if (issue.field == "price")
	++magnitude;
      else if (issue.field == "fraction")
	++fraction;
      else
	++unexpected;
    }
  };
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &options](auto done) {
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), done);
  });
  ZuCheckRT(!report.issue.event, log_(report.issue.event));
  if (!!report.issue.event) return;
  ZuCheckRT(report.rowsSubmitted == Rows * Groups && report.rowsCompleted == Rows * Groups);
  ZuCheckRT(!report.io.error.type() && report.io.inRows == Rows * Groups &&
    report.io.outRows == Rows * Groups);
  ZuCheckRT(report.io.nulled == Groups && report.io.rounded == Groups &&
    !report.io.zeroed && !report.io.clamped);
  ZuCheckRT(report.conversionErrors == Groups);
  ZuCheckRT(magnitude == Groups && !fraction && !unexpected);
  for (unsigned group = 0; group < Groups; ++group)
    ZuTestCallRT(checkTable, store, group, ns);
}

static void timeFailure(
  ZdfDB::Store &store, const Zi::Path &path, int fault, Zdf::TableString name)
{
  using namespace ZdfDB;
  ZuTestScopeRT(timeFailure);
  bool written = writeFixture(path, fault);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &name](auto done) {
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), {
      .nameSpace = name, .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    }, done);
  });
  if (fault == BeforeEpoch) {
    ZuCheckRT(!report.io.error.type() && report.io.clamped == 1);
    ZuCheckRT(report.io.outRows == Rows * Groups);
    return;
  }
  ZuCheckRT(report.io.error.type() && report.io.inRows == Rows * Groups &&
    !report.io.outRows);
  ZuCheckRT(!!report.issue.event && report.issue.group == 0 && report.issue.row == 1);
  ZuCheckRT(report.issue.field == "timestamp");
  // The time series submits the first row and rejects the missing timestamp
  // before dispatching the second. Neither row reaches every series.
  ZuCheckRT(report.rowsSubmitted == 1 && !report.rowsCompleted);
  auto later = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &name](auto done) {
    store.openTbl({name, "MSFT"}, done);
  });
  ZuCheckRT(!later);
}

static void decodeFailure(ZdfDB::Store &store, const Zi::Path &path, int fault)
{
  ZuTestScopeRT(decodeFailure);
  bool written = writeFixture(path, fault);
  ZuCheckRT(written);
  if (!written) return;
  ZmAtomic<unsigned> diagnostics{0};
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &diagnostics, fault](auto done) {
    ZdfPq::LoadOptions options{
      .nameSpace = fault == BadIndex ? "bad_index" : "first_index",
      .version = {1, 0, 0}, .id = "symbol", .time = "timestamp",
      .diagnostic = [&diagnostics](const ZdfPq::LoadIssue &issue) {
	if (issue.field == "price" && issue.key.name == "AAPL" &&
	    !issue.group && issue.row == 1) ++diagnostics;
      }
    };
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), done);
  });
  auto accepted = unsigned(fault == FirstIndex);
  ZuCheckRT(report.io.error.type() && report.io.inRows == Rows * Groups &&
    report.io.outRows == accepted);
  ZuCheckRT(report.rowsSubmitted == accepted && report.rowsCompleted == accepted);
  ZuCheckRT(report.issue.group == 0 && report.issue.row == 1 && !report.issue.key.name);
  ZuCheckRT(report.issue.field == "trade_count");
  ZuCheckRT(!diagnostics && !report.conversionErrors && !report.io.nulled &&
    !report.io.rounded && !report.io.zeroed && !report.io.clamped);
}

static void corruptSnappy(
  ZdfDB::Store &store, const Zi::Path &path, ZmAtomic<unsigned> &completions)
{
  ZuTestScopeRT(corruptSnappy);
  bool written = writeFixture(path, BadSnappy);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &completions](auto done) {
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), {
      .nameSpace = "bad_snappy", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    }, [&completions, done](ZdfPq::LoadReport result) mutable {
      if (++completions == 1) done(ZuMv(result));
    });
  });
  ZuCheckRT(!!report.issue.event && report.issue.field == "signal");
  ZuCheckRT(report.io.error.type() && report.io.inRows == Rows * Groups &&
    report.io.outRows == 2 && report.io.nulled == 1 && report.io.rounded == 1);
  ZuCheckRT(report.issue.group == 0 && report.issue.row == 2);
  ZuCheckRT(report.rowsSubmitted == 2 && report.rowsCompleted == 2);
}

static void setupCoordinates(
  ZdfDB::Store &store, const Zi::Path &path, const Zi::Path &absent)
{
  using namespace ZdfDB;
  ZuTestScopeRT(setupCoordinates);
  enum { MissingFile, DuplicateStart, BadMapping, BadModeCount, BadMode };
  for (int fault : {MissingFile, DuplicateStart, BadMapping, BadModeCount, BadMode}) {
    ZdfPq::LoadOptions options{
      .nameSpace = "setup", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    };
    if (fault == DuplicateStart) {
      options.positions.push(ZdfPq::LoadPosition{{"setup", "AAPL"}, 0});
      options.positions.push(ZdfPq::LoadPosition{{"setup", "AAPL"}, 1});
    }
    if (fault == BadMapping) options.time = "missing";
    if (fault == BadModeCount) options.modes.push(ConvMode::Clamp);
    if (fault == BadMode)
      for (unsigned i = 0; i < Fields; ++i) options.modes.push(ConvMode::N);
    const auto &source = fault == MissingFile ? absent : path;
    auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &source, &options](auto done) {
      ZdfPq::load(source, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), done);
    });
    ZuCheckRT(!!report.issue.event && report.io.error.type());
    ZuCheckRT(report.issue.path == source && !report.issue.key.name);
    ZuCheckRT(!report.rowsSubmitted && !report.rowsCompleted && !report.io.outRows);
    ZuCheckRT(report.issue.group == unsigned(-1) && report.issue.row == MaxOffset);
  }
}

static void decodeCoordinates(ZdfDB::Store &store, const Zi::Path &path)
{
  ZuTestScopeRT(decodeCoordinates);
  for (int fault : {BadDictionary, BadLaterSnappy}) {
    bool written = writeFixture(path, fault);
    ZuCheckRT(written);
    if (!written) return;
    auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, fault](auto done) {
      ZdfPq::LoadOptions options{
	.nameSpace = fault == BadDictionary ? "first_group" : "later_group",
	.version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
      };
      ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), done);
    });
    auto later = fault == BadLaterSnappy;
    ZuCheckRT(!!report.issue.event && report.io.error.type());
    ZuCheckRT(report.issue.path == path && !report.issue.key.name);
    ZuCheckRT(report.issue.group == unsigned(later) && report.issue.row == (later ? 2U : 0U));
    ZuCheckRT(report.issue.field == (later ? "signal" : "symbol"));
    ZuCheckRT(report.rowsSubmitted == (later ? Rows + 2U : 0U));
    ZuCheckRT(report.rowsCompleted == report.rowsSubmitted);
  }
}

static void rejectVaryingText(ZdfDB::Store &store, const Zi::Path &path)
{
  using namespace ZdfDB;
  ZuTestScopeRT(rejectVaryingText);
  bool written = writeFixture(path, VaryingText);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path](auto done) {
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), {
      .nameSpace = "var_text", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    }, done);
  });
  ZuCheckRT(!!report.issue.event && report.issue.field == "signal");
  ZuCheckRT(!report.rowsSubmitted && !report.rowsCompleted);
  auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store](auto done) {
    store.openTbl({"var_text", "AAPL"}, done);
  });
  ZuCheckRT(!frame);

  const struct {
    const char	*field;
    unsigned	type;
    uint64_t	keys;
  } cases[]{
    {"venue", ZfFieldTC::String, 2},
    {"message", ZfFieldTC::String, 0},
    {"attachment", ZfFieldTC::Bytes, 0}
  };
  for (const auto &test : cases) {
    ZfFactory schema;
    auto type = schema.addType(test.type);
    schema.addField(type, test.field, ZfVFieldProp::Series())->keys = test.keys;
    schema.finish();
    frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &schema, &test](auto done) {
      store.openTbl({"native", test.field}, {1, 0, 0}, &schema,
	OpenMode::CreateIfMissing, done);
    });
    ZuCheckRT(frame);
    if (!frame) continue;
    for (ConvMode::T mode : {ConvMode::Clamp, ConvMode::Null}) {
      auto saved = ZmBlock<TblIOContext>{}([&store, &path, &frame, mode](auto done) {
	frame->run([&store, &path, frame, mode, done]() mutable {
	  ZdfPq::ConvModes modes;
	  modes.push(mode);
	  ZdfPq::save(path, store.codecDir(), frame, ZuMv(modes), done);
	});
      });
      ZuCheckRT(saved.error.is<ZeException>());
      if (saved.error.is<ZeException>()) {
	auto message = ZeString{} << saved.error.p<ZeException>();
	auto issue = ZeString{} << test.field
	  << " at dataframe offset 0: unsupported native field";
	ZuCheckRT(ZuCSpan{message}.find(ZuCSpan{issue}) >= 0);
      }
    }
    frame = nullptr;
  }
}

static void explicitEpoch(ZdfDB::Store &store, const Zi::Path &path)
{
  ZuTestScopeRT(explicitEpoch);
  bool written = writeFixture(path, BeforeEpoch);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path](auto done) {
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), {
      .nameSpace = "explicit_epoch", .version = {1, 0, 0},
      .id = "symbol", .time = "timestamp", .epoch = ZuDateTime{2010, 1, 1}
    }, done);
  });
  ZuCheckRT(!report.issue.event, log_(report.issue.event));
  ZuCheckRT(report.rowsCompleted == Rows * Groups && !report.io.clamped);
}

#ifdef Zdf_TEST
static ZdfPq::LoadReport interrupted(
  ZdfDB::Store &store, const Zi::Path &path, const Zdf::TableString &ns,
  Zdf::ColIndex series, bool stop = false)
{
  using namespace ZdfDB;
  auto shard = store.shard({ns, "AAPL"});
  TestState state;
  state.failStop = stop;
  state.failWrite = series;
  // @z{push; disable: escaping_callback_borrow}
  ZmBlock<>{}([&store, shard, &state](auto done) {
    store.run(shard, [&state, done]() mutable {
      testState() = &state;
      done();
    });
  });
  ZdfPq::LoadOptions options{
    .nameSpace = ns, .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
  };
  options.positions.push(ZdfPq::LoadPosition{{ns, "AAPL"}, 0});
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&path, &store, &options](auto done) {
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), done);
  });
  ZmBlock<>{}([&store, shard](auto done) {
    store.run(shard, [done]() mutable {
      testState() = nullptr;
      done();
    });
  });
  // @z{pop}
  return report;
}

static void failures(ZdfDB::Store &store, const Zi::Path &path)
{
  using namespace ZdfDB;
  ZuTestScopeRT(failures);
  auto written = writeFixture(path, FirstIndex);
  ZuCheckRT(written);
  if (!written) return;
  auto report = interrupted(store, path, "early_writer", 1);
  ZuCheckRT(report.io.error.type() && !report.io.outRows && report.rowsSubmitted == 1);
  ZuCheckRT(report.issue.group == 0 && report.issue.row == 0 && report.issue.field);
  ZuCheckRT(!report.io.nulled && !report.io.rounded && !report.conversionErrors);

  written = writeFixture(path, StopFailure);
  ZuCheckRT(written);
  if (!written) return;
  report = interrupted(store, path, "late_stop", NoCol, true);
  ZuCheckRT(report.io.error.type() && report.io.outRows == 3);
  ZuCheckRT(report.rowsSubmitted == 3 && report.rowsCompleted == 2);
  ZuCheckRT(report.issue.group == unsigned(-1) && report.issue.row == MaxOffset);
  ZuCheckRT(report.io.nulled == 1 && report.io.rounded == 1 &&
    report.conversionErrors == 1);
}

static void replay(ZdfDB::Store &store, const Zi::Path &path)
{
  using namespace ZdfDB;
  ZuTestScopeRT(replay);
  ZuCheckRT(writeFixture(path, Good));
  ZdfPq::Test::Probe probe{ZdfPq::Test::Bulk, false};
  auto run = [&store, &path, &probe](unsigned n) {
    ZdfPq::LoadOptions options{
      .nameSpace = "replay", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    };
    for (unsigned i = 0; i < n; ++i)
      options.positions.push(ZdfPq::LoadPosition{{"replay", symbol(i % Groups)}, 0});
    for (unsigned i = 0; i < Fields; ++i)
      options.modes.push(i & 1 ? ConvMode::Clamp : ConvMode::Null);
    probe = {ZdfPq::Test::Bulk, false};
    return ZmBlock<ZdfPq::LoadReport>{}([&path, &store, &options, &probe](auto done) {
      ZdfPq::Test::measure(
        path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), probe, done);
    });
  };
  for (unsigned n : {0U, 1U, 2U}) {
    auto result = run(n);
    ZuCheckRT(!result.io.error.type(), log_(result.issue.event));
    ZuCheckRT(result.io.inRows == Rows * Groups && result.io.outRows == result.io.inRows);
    ZuCheckRT(result.rowsSubmitted == (Groups - n) * Rows);
    ZuCheckRT(result.rowsCompleted == result.rowsSubmitted);
    ZuCheckRT(probe.positions == n && probe.lookups == Groups && probe.defaults == Groups - n);
    if (!n) for (unsigned group = 0; group < Groups; ++group)
      ZuTestCallRT(checkTable, store, group, Zdf::TableString{"replay"});
  }
}

static void reorderedModes(ZdfDB::Store &store, const Zi::Path &path)
{
  using namespace ZdfDB;
  ZuTestScopeRT(reorderedModes);
  constexpr const char *names[]{
    "symbol", "timestamp", "fraction", "price", "trade_count", "signal"
  };
  constexpr unsigned types[]{ZfFieldTC::String, ZfFieldTC::DateTime, ZfFieldTC::Decimal,
    ZfFieldTC::Decimal, ZfFieldTC::Int64, ZfFieldTC::Float};
  ZfFactory schema;
  for (unsigned i = 0; i < Fields; ++i) {
    auto props = i ? ZfVFieldProp::Series() : ZfVFieldProp::T{};
    if (i == 1) props |= ZfVFieldProp::Index();
    schema.addField(schema.addType(types[i]), names[i], props)->keys = i ? 0 : 1;
  }
  schema.finish();
  bool written = writeFixture(path, Good);
  ZuCheckRT(written);
  if (!written) return;

  for (unsigned test = 0; test < 3; ++test) {
    constexpr const char *spaces[]{"mode_default", "mode_price", "mode_fraction"};
    TableString ns{spaces[test]};
    for (unsigned group = 0; group < Groups; ++group) {
      auto name = symbol(group);
      ZuPtr<ZfVTuple> row{static_cast<ZfVTuple *>(schema.alloc())};
      schema.fields[0]->set.set<ZfFieldTC::String>(row.ptr(), 0, name);
      auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &schema, &row, &ns, name](auto done) {
	store.openTbl({ns, TableString{name}}, {1, 0, 0}, &schema,
	  OpenMode::CreateIfMissing, DefltEpoch(), row.ptr(), done);
      });
      ZuCheckRT(bool(frame));
      if (!frame) return;
      ZuCheckRT(frame->colIndex("fraction") < frame->colIndex("price"));
    }

    auto nulled = test == 1 ? ZuCSpan{"price"} : test == 2 ? ZuCSpan{"fraction"} : ZuCSpan{};
    ZdfPq::LoadOptions options{
      .nameSpace = ns, .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    };
    if (test)
      for (const auto &field : Meta)
	options.modes.push(nulled == field.name ? ConvMode::Null : ConvMode::Clamp);
    unsigned acquired = 0;
    bool matched = true;
    ZdfPq::Test::Probe probe{ZdfPq::Test::Bulk, false};
    // @z{push; disable: escaping_callback_borrow}
    probe.bind = [nulled, &acquired, &matched](
      const ZdfDB::Table &frame, ZuSpan<const WriteColumn> bindings)
    {
      ++acquired;
      matched &= bindings.length() == Fields - 1;
      for (unsigned source = 1; source < Fields; ++source) {
	ZuCSpan field{Meta[source].name};
	auto destination = frame.colIndex(field);
	auto mode = field == nulled ? ConvMode::Null : ConvMode::Clamp;
	if (destination >= bindings.length()) { matched = false; continue; }
	const auto &binding = bindings[destination];
	matched &= binding.destination == destination && binding.sourceSlot == source &&
	  binding.mode == mode;
      }
    };
    auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &options, &probe](auto done) {
      ZdfPq::Test::measure(
        path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), probe, done);
    });
    // @z{pop}
    ZuCheckRT(!report.issue.event, log_(report.issue.event));
    ZuCheckRT(report.rowsSubmitted == Rows * Groups && report.rowsCompleted == Rows * Groups);
    ZuCheckRT(acquired == Groups && matched);
    for (unsigned group = 0; group < Groups; ++group)
      ZuTestCallRT(checkTable, store, group, ns);
  }
}
#endif

static void constants(ZdfDB::Store &store, const Zi::Path &path)
{
  ZuTestScopeRT(constants);
  auto written = writeFixture(path, Alternating);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&path, &store](auto done) {
    ZdfPq::LoadOptions options{
      .nameSpace = "return_key", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    };
    options.constants.push("signal");
    ZdfPq::load(path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), done);
  });
  ZuCheckRT(report.io.error.type() && report.io.outRows == 2);
  ZuCheckRT(report.rowsSubmitted == 2 && report.rowsCompleted == 2);
  ZuCheckRT(report.issue.group == 0 && report.issue.row == 2 && report.issue.key.name == "AAPL");
  ZuCheckRT(report.issue.field == "signal");
  ZuCheckRT(report.io.nulled == 1 && report.io.rounded == 1 &&
    report.conversionErrors == 1);
}

#ifdef Zdf_TEST
enum { BenchRows = 3200, Wide = 16 };
static constexpr const char *BenchNames[] = {
  "symbol", "timestamp", "a", "b", "c", "d", "e", "f", "g", "h",
  "i", "j", "k", "l", "m", "n", "o"
};

// Each late row exchanges positions with its immediate predecessor.
static bool benchFile(const Zi::Path &path, unsigned width, bool late)
{
  using namespace ZdfPq;
  ZdfPqTest::Bytes file;
  file.append(reinterpret_cast<const uint8_t *>("PAR1"), 4);
  Chunk chunks[Wide + 1]{};
  for (unsigned i = 0; i <= width; ++i) {
    auto &chunk = chunks[i];
    chunk.start = chunk.data = file.length();
    ZdfPqTest::Bytes data;
    for (unsigned row = 0; row < BenchRows; ++row) {
      if (!i) {
	word(data, 4, 4);
	data.append(reinterpret_cast<const uint8_t *>("AAPL"), 4);
      } else {
	auto index = late && (row & 31) >= 30 ? row ^ 1 : row;
	word(data, i == 1 ? EpochNs + index : index + i - 2, 8);
      }
    }
    if (!appendPage(file, chunk, data, false, BenchRows, 0, false)) return false;
  }
  auto footer = file.length();
  CompactOut out{file};
  out.integer(1, 1);
  out.records(2, width + 2, [width](CompactOut &item, unsigned i) {
    if (!i) {
      item.string(4, "schema");
      item.integer(5, width + 1);
      return;
    }
    item.integer(1, i == 1 ? Physical::ByteArray : Physical::Int64);
    item.integer(3, 0);
    item.string(4, BenchNames[i - 1]);
    if (i == 1) item.integer(6, 0);
  });
  out.integer(3, BenchRows, Compact::I64);
  out.records(4, 1, [&chunks, width, footer](CompactOut &group, unsigned) {
    group.records(1, width + 1, [&chunks](CompactOut &column, unsigned i) {
      const auto &chunk = chunks[i];
      column.integer(2, chunk.start, Compact::I64);
      column.record(3, [&chunk, i](CompactOut &meta) {
	meta.integer(1, i ? Physical::Int64 : Physical::ByteArray);
	constexpr unsigned plain[] = {0};
	meta.integers(2, plain);
	meta.textList(3, BenchNames[i]);
	meta.integer(4, 0);
	meta.integer(5, BenchRows, Compact::I64);
	meta.integer(6, chunk.uncompressed, Compact::I64);
	meta.integer(7, chunk.compressed, Compact::I64);
	meta.integer(9, chunk.data, Compact::I64);
      });
    });
    group.integer(2, footer - 4, Compact::I64);
    group.integer(3, BenchRows, Compact::I64);
  });
  out.finish();
  word(file, file.length() - footer, 4);
  file.append(reinterpret_cast<const uint8_t *>("PAR1"), 4);
  ZiFile output{path, ZiFile::Write | ZiFile::GC};
  return output && output.write(file.data(), file.length()) == Zi::OK;
}

static void measure(ZdfDB::Store &store, const Zi::Path &path)
{
  using namespace ZdfDB;
  namespace Test = ZdfPq::Test;
  ZuTestScopeRT(measure);
  unsigned run = 0;
  for (unsigned width : {2U, unsigned(Wide)}) for (bool late : {false, true}) {
    bool written = benchFile(path, width, late);
    ZuCheckRT(written);
    if (!written) return;
    for (bool follow : {false, true}) for (int mode : {Test::Row, Test::Direct, Test::Bulk}) {
      TableKey key{{}, "AAPL"};
      key.ns << "bench" << ZuBoxed(++run);
      auto shard = store.shard(key);
      TestState state;
      Test::Probe probe{mode, follow};
      ZdfPq::LoadOptions options{
	.nameSpace = key.ns, .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
      };
      // @z{push; disable: escaping_callback_borrow}
      ZmBlock<>{}([&store, shard, &state](auto done) {
	store.run(shard, [&state, done]() mutable {
	  testState() = &state;
	  done();
	});
      });
      auto begin = Zm::monotonicNS();
      auto result = ZmBlock<ZdfPq::LoadReport>{}([
	&store, &path, &options, &probe
      ](auto done) {
	ZdfPq::Test::measure(
	  path, store.codecDir(), ZdfPqTest::resolve(store), ZuMv(options), probe, done);
      });
      auto elapsed = Zm::monotonicNS() - begin;
      ZmBlock<>{}([&store, shard](auto done) {
	store.run(shard, [done]() mutable {
	  testState() = nullptr;
	  done();
	});
      });
      // @z{pop}
      ZuCheckRT(!result.io.error.type(), log_(result.issue.event));
      ZuCheckRT(result.io.outRows == BenchRows && result.rowsCompleted == BenchRows);
      ZuCheckRT(probe.delivered == (follow ? BenchRows - (late ? BenchRows/32 : 0) : 0));
      ZuCheckRT(probe.samples == BenchRows/32);
      ZuCheckRT(probe.turnCount == BenchRows/32 - 1);
      if (mode == Test::Bulk) {
	ZuCheckRT(state.counts.bindings == width && !state.counts.getters && !probe.copies);
	if (!late) {
	  ZuCheckRT(state.counts.appendCalls == (BenchRows/ZdfPq::BatchRows) * width);
	  ZuCheckRT(state.counts.appendValues == BenchRows * width);
	}
      }
      if (!probe.samples || !probe.turnCount) continue;
      auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &key](auto done) {
	store.openTbl(key, done);
      });
      ZuCheckRT(frame);
      if (!frame) return;
      bool valid = true;
      // @z{push; disable: escaping_callback_borrow}
      auto exact = ZmBlock<bool>{}([frame, width, &valid](auto done) {
	frame->run([frame, width, &valid, done] {
	  frame->read(0, BenchRows, [width, &valid](Offset rank, const ZfVTuple &tuple) {
	    using namespace ZfFieldTC;
	    auto fields = tuple.schema->fields;
	    auto time = fields[0]->get.get<DateTime>(&tuple, 0);
	    valid &= time.as_time().nanosecs() == EpochNs + rank;
	    for (unsigned i = 2; i <= width; ++i)
	      valid &= fields[i]->get.get<Int64>(&tuple, i) == rank + i - 2;
	  }, [&valid, done](const TblReaderContext &ctx) mutable {
	    done(valid && ctx.outRows == BenchRows && !ctx.error.type());
	  });
	});
      });
      // @z{pop}
      ZuCheckRT(exact);
      ZuSort(probe.batches, probe.samples);
      ZuSort(probe.turns, probe.turnCount);
      // One retained Raw page per field and one contiguous Values array.
      // The symbol is length-prefixed AAPL, also eight bytes per row.
      auto bytes = (width + 1) * ((BenchRows<<3) + sizeof(ZdfPq::Values));
      log_("import width=", width, " late=", late, " follow=", follow, " mode=", mode,
	" ns/row=", elapsed/BenchRows, " batch-p99-ns=", probe.batches[(probe.samples*99-1)/100],
	" turn-p99-ns=", probe.turns[(probe.turnCount * 99 - 1)/100],
	" bindings=", state.counts.bindings, " getters=", state.counts.getters,
	" tuple-copies=", probe.copies, " page_and_block_bytes=", bytes,
	" append_calls=", state.counts.appendCalls);
    }
  }
}
#endif

static void exercise()
{
  ZuTestScopeRT(exercise);
  ZiTestDir dir;
  bool ready = dir.init("ZdfPqLoad") == Zi::OK;
  ZuCheckRT(ready);
  if (!ready) return;
  auto path = ZiFile::append(dir.path(), "observations.parquet");
  bool written = writeFixture(path, Good);
  ZuCheckRT(written);
  if (!written) return;

  ZiLog::start();
  ZmAtomic<unsigned> snappyCompletions{0};
  Fixture fixture;
  try {
    auto started = fixture.start();
    ZuCheckRT(started);
    if (started) {
      ZuTestCallRT(setupCoordinates, fixture.store(), path,
	ZiFile::append(dir.path(), "missing.parquet"));
      ZuTestCallRT(decodeCoordinates, fixture.store(), path);
      ZuTestCallRT(convert, fixture.store(), path, Zdf::TableString{"pq_test"}, Good);
      ZuTestCallRT(convert, fixture.store(), path, Zdf::TableString{"pq_dict"}, Numeric);
      ZuTestCallRT(convert, fixture.store(), path, Zdf::TableString{"pq_legacy"}, Legacy);
      ZuTestCallRT(constants, fixture.store(), path);
#ifdef Zdf_TEST
      if (getenv("ZDF_PQ_BENCH")) ZuTestCallRT(measure, fixture.store(), path);
      ZuTestCallRT(failures, fixture.store(), path);
      ZuTestCallRT(replay, fixture.store(), path);
      ZuTestCallRT(reorderedModes, fixture.store(), path);
#endif
      ZuTestCallRT(decodeFailure, fixture.store(), path, BadIndex);
      ZuTestCallRT(decodeFailure, fixture.store(), path, FirstIndex);
      ZuTestCallRT(corruptSnappy, fixture.store(), path, snappyCompletions);
      ZuTestCallRT(timeFailure, fixture.store(), path, BeforeEpoch, Zdf::TableString{"before"});
      ZuTestCallRT(timeFailure, fixture.store(), path, NullTime, Zdf::TableString{"no_time"});
      ZuTestCallRT(explicitEpoch, fixture.store(), path);
      ZuTestCallRT(rejectVaryingText, fixture.store(), path);
    }
  } catch (const ZeException &e) {
    ZuCheckRT(false, log_(e));
  }
  ZuCheckRT(fixture.stop());
  ZuCheckRT(snappyCompletions == 1);
  ZiLog::stop();
  ZuCheckRT(dir.close() == Zi::OK);
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfPqLoadTest");
  parse(argc, argv);
  ZuTestMain();

  ZuTestCall(exercise);
  return 0;
}

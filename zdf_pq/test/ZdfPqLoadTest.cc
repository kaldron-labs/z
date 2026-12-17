//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdfStore.hh>
#include <zof/ZdfPq.hh>

#include "../../zdf/test/ZdfTestCf.hh"

#include "ZiTest.hh"
#include "ZiTestDir.hh"
#include "ZdfPqTestData.hh"

using namespace ZuTestUtil;
using namespace ZdfPqTest;

class Fixture {
  class DB : public ZmHeap<DB>, public Zdb {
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
    auto limits = Zdf::Store::dbCf(cf, dbCf);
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

  Zdf::Store &store() { return m_store; }

private:
  ZuPtr<ZiMultiplex>	m_mx;
  ZmRef<Zdb>		m_db;
  Zdf::Store		m_store;
  ZmSemaphore		m_ready;
  ZmAtomic<unsigned>	m_failed{0};
  bool			m_mxStarted = false;
  bool			m_dbStarted = false;
};

struct FrameValues {
  ZuDecimal		timestamps[Rows];
  ZuDecimal		prices[Rows];
  ZuDecimal		fractions[Rows];
  int128_t		counts[Rows];
  double		signals[Rows];
};

static void checkFrame(Zdf::Store &store, unsigned group)
{
  using namespace Zdf;
  ZuTestScopeRT(checkFrame);
  FrameKey key{"pq_test", FrameString{symbol(group)}};
  auto frame = ZmBlock<ZmRef<DataFrame>>{}([&store, &key](auto done) {
    store.openDF(key, done);
  });
  ZuCheckRT(bool(frame));
  if (!frame) return;
  FrameValues values{};
  ReadSeries selection[] = {
    {frame->seriesIndex("timestamp"), ZuSpan<ZuDecimal>{values.timestamps, Rows}},
    {frame->seriesIndex("price"), ZuSpan<ZuDecimal>{values.prices, Rows}},
    {frame->seriesIndex("fraction"), ZuSpan<ZuDecimal>{values.fractions, Rows}},
    {frame->seriesIndex("trade_count"), ZuSpan<int128_t>{values.counts, Rows}},
    {frame->seriesIndex("signal"), ZuSpan<double>{values.signals, Rows}}
  };
  // @z{push; disable: escaping_callback_borrow}
  auto filled = ZmBlock<bool>{}([frame, &selection](auto done) {
    frame->run([frame, &selection, done]() mutable {
      if (frame->count() != Rows) { done(false); return; }
      frame->read(0, selection, [done](ReadResult result) mutable {
	done(result.is<ReadRange>() && result.p<ReadRange>().filled == Rows);
      });
    });
  });
  // @z{pop}
  ZuCheckRT(filled);
  if (!filled) return;
  for (unsigned row = 0; row < Rows; ++row)
    ZuCheckRT(values.timestamps[row] == TimeSeries::decimalOffset(group * Rows + row));
  ZuCheckRT(values.prices[0] == ZuDecimal{"123.45"} && values.prices[3] == ZuDecimal{"-123.45"});
  ZuCheckRT(!*values.prices[1] && !*values.prices[2]);
  ZuCheckRT(values.fractions[0].value == 1 && values.fractions[3].value == -1);
  ZuCheckRT(!*values.fractions[1] && !*values.fractions[2]);
  ZuCheckRT(values.counts[0] == Counts[0] && values.counts[1] == Counts[1]);
  ZuCheckRT(values.counts[2] == ZuCmp<int128_t>::null() && values.counts[3] == Counts[3]);
  auto bits = [](double value) { return ZuPun<double, uint64_t>(value).out; };
  ZuCheckRT(bits(values.signals[0]) == SignalBits[0] && bits(values.signals[1]) == SignalBits[1]);
  ZuCheckRT(ZuNull(values.signals[2]) && ZuNull(values.signals[3]));
}

static void convert(Zdf::Store &store, const Zi::Path &path)
{
  ZuTestScopeRT(convert);
  ZmAtomic<unsigned> magnitude{0};
  ZmAtomic<unsigned> fraction{0};
  ZmAtomic<unsigned> unexpected{0};
  ZdfPq::LoadOptions options{
    .nameSpace = "pq_test", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp",
    .diagnostic = [&magnitude, &fraction, &unexpected](const ZdfPq::LoadIssue &issue) {
      if (issue.row != 1 || issue.group >= Groups || issue.key.name != symbol(issue.group))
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
    ZdfPq::load(path, store, ZuMv(options), done);
  });
  ZuCheckRT(!report.issue.event, log_(report.issue.event));
  if (!!report.issue.event) return;
  ZuCheckRT(report.rowsSubmitted == Rows * Groups && report.rowsCompleted == Rows * Groups);
  ZuCheckRT(report.conversionErrors == 2 * Groups);
  ZuCheckRT(magnitude == Groups && fraction == Groups && !unexpected);
  for (unsigned group = 0; group < Groups; ++group)
    ZuTestCallRT(checkFrame, store, group);
}

static void timeFailure(
  Zdf::Store &store, const Zi::Path &path, int fault, Zdf::FrameString name)
{
  using namespace Zdf;
  ZuTestScopeRT(timeFailure);
  bool written = writeFixture(path, fault);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &name](auto done) {
    ZdfPq::load(path, store, {
      .nameSpace = name, .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    }, done);
  });
  ZuCheckRT(!!report.issue.event && report.issue.group == 0 && report.issue.row == 1);
  ZuCheckRT(report.issue.field == "timestamp");
  ZuCheckRT(report.rowsSubmitted == 1 && report.rowsCompleted == 1);
  auto later = ZmBlock<ZmRef<DataFrame>>{}([&store, &name](auto done) {
    store.openDF({name, "MSFT"}, done);
  });
  ZuCheckRT(!later);
}

static void corruptSnappy(
  Zdf::Store &store, const Zi::Path &path, ZmAtomic<unsigned> &completions)
{
  ZuTestScopeRT(corruptSnappy);
  bool written = writeFixture(path, BadSnappy);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path, &completions](auto done) {
    ZdfPq::load(path, store, {
      .nameSpace = "bad_snappy", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    }, [&completions, done](ZdfPq::LoadReport result) mutable {
      if (++completions == 1) done(ZuMv(result));
    });
  });
  ZuCheckRT(!!report.issue.event && report.issue.field == "signal");
  ZuCheckRT(report.issue.group == 0 && report.issue.row == 2);
  ZuCheckRT(report.rowsSubmitted == 2 && report.rowsCompleted == 2);
}

static void rejectVaryingText(Zdf::Store &store, const Zi::Path &path)
{
  using namespace Zdf;
  ZuTestScopeRT(rejectVaryingText);
  bool written = writeFixture(path, VaryingText);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path](auto done) {
    ZdfPq::load(path, store, {
      .nameSpace = "var_text", .version = {1, 0, 0}, .id = "symbol", .time = "timestamp"
    }, done);
  });
  ZuCheckRT(!!report.issue.event && report.issue.field == "signal");
  ZuCheckRT(!report.rowsSubmitted && !report.rowsCompleted);
  auto frame = ZmBlock<ZmRef<DataFrame>>{}([&store](auto done) {
    store.openDF({"var_text", "AAPL"}, done);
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
    frame = ZmBlock<ZmRef<DataFrame>>{}([&store, &schema, &test](auto done) {
      store.openDF({"native", test.field}, {1, 0, 0}, &schema,
	OpenMode::CreateIfMissing, done);
    });
    ZuCheckRT(frame);
    if (!frame) continue;
    auto saved = ZmBlock<ZdfPq::SaveResult>{}([&store, &path, &frame](auto done) {
      ZdfPq::save(path, store, frame->key(), done);
    });
    ZuCheckRT(saved.is<ZeException>());
    if (saved.is<ZeException>()) {
      auto message = ZeString{} << saved.p<ZeException>();
      auto issue = ZeString{} << test.field << " at dataframe offset 0: unsupported native field";
      ZuCheckRT(ZuCSpan{message}.find(ZuCSpan{issue}) >= 0);
    }
    frame = nullptr;
  }
}

static void explicitEpoch(Zdf::Store &store, const Zi::Path &path)
{
  ZuTestScopeRT(explicitEpoch);
  bool written = writeFixture(path, BeforeEpoch);
  ZuCheckRT(written);
  if (!written) return;
  auto report = ZmBlock<ZdfPq::LoadReport>{}([&store, &path](auto done) {
    ZdfPq::load(path, store, {
      .nameSpace = "explicit_epoch", .version = {1, 0, 0},
      .id = "symbol", .time = "timestamp", .epoch = ZuTime{"2010/01/01"}
    }, done);
  });
  ZuCheckRT(!report.issue.event, log_(report.issue.event));
  ZuCheckRT(report.rowsCompleted == Rows * Groups);
}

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
      ZuTestCallRT(convert, fixture.store(), path);
      ZuTestCallRT(corruptSnappy, fixture.store(), path, snappyCompletions);
      ZuTestCallRT(timeFailure, fixture.store(), path, BeforeEpoch, Zdf::FrameString{"before"});
      ZuTestCallRT(timeFailure, fixture.store(), path, NullTime, Zdf::FrameString{"no_time"});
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

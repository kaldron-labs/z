//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifdef _WIN32
#include <process.h>
#else
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmSemaphore.hh>

#include <zof/ZfJSON.hh>

#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/ZdfDBStore.hh>

#include "../test/ZdfTestBatch.hh"

#include "../../zi/test/ZiTest.hh"
#include "../../zi/test/ZiTestDir.hh"

using namespace ZuTestUtil;
using namespace ZdfDB;

using TableRef = ZmRef<ZdfDB::Table>;
using TestString = ZtString<ZtStringHeapID<"ZdfDB.Persistence.Text">>;

struct Config {
  ZfCf::Union<>	mx;
  ZfCf::Union<>	zdb;
};
ZfStruct(ZuPP_Empty(), (Config, Cf),
  (mx,	(Ctor<0>),	UDT),
  (zdb,	(Ctor<1>),	UDT));

struct Sample {
  double	foo;
  double	bar;
};
ZfStruct(ZuPP_Empty(), Sample,
  (foo,	(Series),	Float),
  (bar,	(Series),	Float));

struct WrongRow {
  double	foo;
  int32_t	bar;
};
ZfStruct(ZuPP_Empty(), WrongRow,
  (foo,	(Series),	Float),
  (bar,	(Series),	Int32));

struct FirstField {
  double	foo;
};
ZfStruct(ZuPP_Empty(), FirstField, (foo,	(Series),	Float));

struct TableRow {
  TestString	symbol;
  TestString	currency;
  ZuDecimal	close;
};
ZfStruct(ZuPP_Empty(), TableRow,
  (symbol,	(Keys<0>),	String),
  (currency,,			String),
  (close,	(Series),	Decimal));

struct Scalar {
  ZuDecimal	value;
};
ZfStruct(ZuPP_Empty(), Scalar, (value, (Series, Index, Delta), Decimal));

struct Original {
  ZuDateTime	event;
  double	price;
};
ZfStruct(ZuPP_Empty(), Original,
  (event,	(Series, Index),	DateTime),
  (price,	(Series),		Float));

struct Extended {
  ZuDateTime	event;
  double	price;
  int32_t	quantity;
};
ZfStruct(ZuPP_Empty(), Extended,
  (event,	(Series, Index),	DateTime),
  (price,	(Series),		Float),
  (quantity,	(Series, Index),	Int32));

struct ExtendedAgain {
  ZuDateTime	event;
  double	price;
  int32_t	quantity;
  double	mid;
};
ZfStruct(ZuPP_Empty(), ExtendedAgain,
  (event,	(Series, Index),	DateTime),
  (price,	(Series),		Float),
  (quantity,	(Series, Index),	Int32),
  (mid,		(Series),		Float));

struct Quote {
  ZuDateTime	event;
  double	price;
  TestString	venue;
};
ZfStruct(ZuPP_Empty(), Quote,
  (event,	(Series, Index),	DateTime),
  (price,	(Series),		Float),
  (venue,	(Series, Keys<1>),	String));

struct Mixed {
  int128_t	key;
  ZuDecimal	price;
  ZuDateTime	event;
  double	measurement;
  TestString	venue;
  ZuTime	elapsed;
  bool		active;
};
ZfStruct(ZuPP_Empty(), Mixed,
  (key,		(Series, Index),	Int128),
  (price,	(Series),		Decimal),
  (event,	(Series),		DateTime),
  (measurement,	(Series),		Float),
  (venue,	(Series, Keys<1>),	String),
  (elapsed,	(Series),		Time),
  (active,	(Series),		Bool));

static const TableKey NativeKey{"app/n:s", "native"};
static const TableKey ConstantKey{"market", "AAPL"};
static const TableKey ManualKey{"app/n:s", "manual"};
static const TableKey CompiledKey{"app/n:s", "compiled"};
static const TableKey ScalarKey{"app/n:s", "scalar"};
static const TableKey QuotesKey{"market", "quotes"};
static const TableKey MixedKey{"market", "mixed"};
static constexpr ZuSemVer V10{1, 0, 0}, V11{1, 1, 0}, V111{1, 1, 1}, V12{1, 2, 0}, V20{2, 0, 0};
static const ZuDateTime Epoch{2020, 1, 1};

static void require(bool condition, const char *message)
{
  if (!condition) throw ZeEXCEPT(Error, "ZdfPersistenceTest", message);
}

static TestString schemaJSON(const ZfVSchema &schema)
{
  ZmRef<ZfSchemaData> data;
  require(!schema.saveSchema(data).type(), "collect catalog schema");
  TestString json;
  ZfJSON::save(json, *data);
  return json;
}

template <typename T, typename Fn>
static T wait(Fn start)
{
  T value{};
  ZmSemaphore complete;
  start([&value, &complete](T result) {
    value = ZuMv(result);
    complete.post();
  });
  complete.wait();
  return value;
}

class Fixture {
  class FixtureDB : public ZmHeap<FixtureDB>, public ZdbSagaDB {
    friend inline ZuStringT<"ZdfDB.Persistence.DB"> ZmHeapID(FixtureDB *);
  public:
    explicit FixtureDB(Fixture *fixture) : fixture{fixture} { }
    Fixture *fixture;
  };

public:
  Fixture() = default;
  ~Fixture() { stop(); }

  void start(ZuCSpan connect, ZuCSpan settings, Zi::Path libdir = {}) {
    ZuCSpan module = getenv("ZDB_MODULE");
    require(module && connect, "missing SQLite module or connect path");
    m_connect = connect;
    ZmRef<ZfCf::Defines> defines = new ZfCf::Defines{};
    defines->add(ZfCf::DefKey{"MODULE"}, ZfCf::DefVal{module});
    defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{connect});
    TestString source;
    source << settings << "threads: [df0, df1],"
      "zdb: {thread: zdb, shards: 2, hostID: self,"
      "  hosts: {self: {standalone: true}}, tables: {},"
      "  store: {thread: store, replicated: true, module: ${MODULE}, connect: ${CONNECT}}},"
      "mx: {nThreads: 6, rxThread: rx, txThread: tx, threads: {"
      "  1: {name: rx, isolated: true}, 2: {name: tx, isolated: true},"
      "  3: {name: zdb, isolated: true}, 4: {name: store, isolated: true},"
      "  5: {name: df0, isolated: true}, 6: {name: df1, isolated: true}}}";
    auto parsed = ZfCf::scan(source, {}, ZuMv(defines));
    const auto *cf = parsed.p<1>().ptr();
    require(bool(cf), "invalid fixture configuration");
    auto config = ZfCf::handler<Config>(cf).ctor();
    m_mx = new ZiMultiplex{ZiMxParams_load("mx", config.mx.p<const ZfCf::AnyNode *>())};
    ZdbCf dbCf{config.zdb.p<const ZfCf::AnyNode *>()};
    auto limits = Store::dbCf(cf, dbCf);
    m_db = new FixtureDB{this};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<FixtureDB *>(db)->fixture->m_active.post(); },
      .downFn = [](Zdb *db, bool failed) {
	auto &fixture = *static_cast<FixtureDB *>(db)->fixture;
	fixture.m_store.close();
	if (failed) fixture.m_failed = 1;
	fixture.m_active.post();
      }
    }, {});
    m_store.init(m_db, limits, ZuMv(libdir));
    Zdb_::SagaDefs defs;
    ZdfDB::Store::addSagas(defs);
    m_db->sagas(ZuMv(defs));
    m_initialized = true;
    require((m_mxStarted = m_mx->start()), "multiplexer start failed");
    require((m_dbStarted = m_db->start()), "database start failed");
    m_active.wait();
    require(!m_failed && on<bool>(0, [this](auto complete) {
      m_store.open(ZuMv(complete));
    }), "store open failed");
  }

  bool stop() {
    bool ok = true;
    if (m_dbStarted) {
      m_dbStarted = false;
      ok = m_db->stop();
    }
    if (m_initialized) {
      m_initialized = false;
      m_store.final();
    }
    if (m_mxStarted) {
      m_mxStarted = false;
      ok = m_mx->stop() && ok;
    }
    if (m_db) {
      m_db->final();
      m_db = {};
    }
    return ok && !m_failed;
  }

  template <typename T, typename Fn>
  T on(Shard shard, Fn start) {
    return wait<T>([this, shard, start = ZuMv(start)](auto complete) mutable {
      m_store.run(shard, [start = ZuMv(start), complete]() mutable {
	start(complete);
      });
    });
  }

  template <typename ...Args>
  TableRef open(const TableKey &key, Args &&...args) {
    return on<TableRef>(m_store.shard(key), [this, &key, &args...](auto complete) {
      m_store.openTbl(key, ZuFwd<Args>(args)..., ZuMv(complete));
    });
  }

  template <typename Schema, typename Fn>
  bool append(ZdfDB::Table &frame, Schema *schema, Fn appender) {
    using Object = typename Schema::Object;
    bool acquired = false;
    return on<bool>(frame.shard(), [
      &frame, schema, appender = ZuMv(appender), &acquired
    ](auto complete) mutable {
      auto accepted = frame.write(schema,
	[schema, appender = ZuMv(appender), complete, &acquired](ZmRef<TblWriter> writer) mutable {
	  acquired = true;
	  bool ok = appender([&writer, schema](const Object &tuple) {
	    return writer->write(schema, &tuple);
	  });
	  writer->stop([complete, ok] { complete(ok); });
	},
	[complete, &acquired](ZeException event) {
	  ZiLogEvent(ZuMv(event));
	  if (!acquired) complete(false);
	});
      if (!accepted) complete(false);
    });
  }

  template <typename Schema, typename Fn>
  bool read(ZdfDB::Table &frame, Schema *schema, Offset first, Offset count, Fn check) {
    using Object = typename Schema::Object;
    Offset next = first;
    bool ok = true;
    auto result = on<TblReaderContext>(frame.shard(), [
      &frame, schema, first, count, &next, &ok, check = ZuMv(check)
    ](auto complete) mutable {
      frame.read(schema, first, count,
	[&next, &ok, check = ZuMv(check)](Offset offset, ZuDateTime, const void *tuple) mutable {
	  ok = offset == next++ && check(offset, *static_cast<const Object *>(tuple)) && ok;
	}, ZuMv(complete));
    });
    return ok && !result.error.type() && result.outRows == count &&
      next == first + count && result.next == next;
  }

  ZdbVN catalogVN(const TableKey &key) {
    return on<ZdbVN>(m_store.shard(key), [this, &key](auto complete) {
      m_store.tblCatalog()->find<0>(
	m_store.shard(key), ZuFwdTuple(key.ns, key.name), [complete](auto row) {
	  complete(row ? row->vn() : -1);
	});
    });
  }

  DB::Table catalog(const TableKey &key) {
    return on<DB::Table>(m_store.shard(key), [this, &key](auto complete) {
      m_store.tblCatalog()->find<0>(
	m_store.shard(key), ZuFwdTuple(key.ns, key.name), [complete](auto row) {
	  complete(row ? *row->ptr() : DB::Table{});
	});
    });
  }

  bool stage(const TableKey &key, ZuSemVer version, ZuCSpan json, Starts starts, bool create) {
    return on<bool>(m_store.shard(key), [
      this, &key, version, json, starts = ZuMv(starts), create
    ](auto complete) mutable {
      auto *table = m_store.tblCatalog();
      auto shard = m_store.shard(key);
      if (create) {
	ZdbRowRef<DB::Table> row = new ZdbRow<DB::Table>{table, shard};
	new (row->ptr()) DB::Table{key.ns, key.name, version.value(), json, Epoch, ZuMv(starts)};
	table->insert(ZuMv(row), [complete](ZdbRow<DB::Table> *row) {
	  complete(row && row->commit());
	});
	return;
      }
      table->find<0>(shard, ZuFwdTuple(key.ns, key.name), [
	table, version, json, starts = ZuMv(starts), complete
      ](auto row) mutable {
	if (!row) { complete(false); return; }
	table->update(ZuMv(row), [
	  version, json, starts = ZuMv(starts), complete
	](ZdbRow<DB::Table> *row) mutable {
	  if (!row) { complete(false); return; }
	  row->data().version = version.value();
	  row->data().json = json;
	  row->data().starts = ZuMv(starts);
	  complete(bool(row->commit()));
	});
      });
    });
  }

  bool rejectsReserved() {
    return on<bool>(0, [this](auto complete) {
      m_store.openColumn<DecimalDecoder, true>(0, "@df/reserved", [this, complete](auto series) {
	if (series) { complete(false); return; }
	m_store.openTimeColumn<true>(0, "@df/reserved", Epoch, [complete](auto time) {
	  complete(!time);
	});
      });
    });
  }

  template <typename Decoder, bool Create = false>
  ZmRef<ZdfDB::Column<Decoder>> openColumn(Shard shard, IDString name) {
    return wait<ZmRef<ZdfDB::Column<Decoder>>>([this, shard, name = ZuMv(name)](auto complete) {
      m_store.openColumn<Decoder, Create>(shard, name, ZuMv(complete));
    });
  }

  Store &store() { return m_store; }

  uint64_t seriesCount() const { return m_store.colCatalog()->count(); }

  template <bool Create = false>
  ZmRef<SymColumn> openStrings(Shard shard, IDString name) {
    return wait<ZmRef<SymColumn>>([this, shard, name = ZuMv(name)](auto complete) {
      m_store.openSymColumn<Create>(shard, name, ZuMv(complete));
    });
  }

  uint64_t dictCount() const { return m_store.dictTbl()->count(); }

  bool entry(SymColumn &series, uint32_t code, ZuCSpan text) {
    return on<bool>(series.shard(), [
      this, shard = series.shard(), id = series.id(), code, text
    ](auto complete) {
      m_store.dictTbl()->find<0>(shard, ZuFwdTuple(id, code), [text, complete](auto row) {
	complete(row && row->ptr()->text == text);
      });
    });
  }

  DB::BlkInt integerBlock(Shard shard, ColID id, BlkOffset block) {
    return on<DB::BlkInt>(shard, [this, shard, id, block](auto complete) {
      m_store.blkIntTbl()->find<0>(shard, ZuFwdTuple(id, block), [complete](auto row) {
	complete(row ? *row->ptr() : DB::BlkInt{});
      });
    });
  }

  bool stageSeries(Shard shard, DB::Column data) {
    return on<bool>(shard, [this, shard, data = ZuMv(data)](auto complete) mutable {
      auto table = m_store.colCatalog();
      ZdbRowRef<DB::Column> row = new ZdbRow<DB::Column>{table, shard};
      new (row->ptr()) DB::Column{ZuMv(data)};
      table->insert(ZuMv(row), [complete](ZdbRow<DB::Column> *record) {
	complete(record && record->commit());
      });
    });
  }

  template <typename S, typename Fn>
  bool appendColumn(S &series, Fn append) {
    bool acquired = false;
    return on<bool>(series.shard(), [&series, &acquired, append = ZuMv(append)](
      auto complete
    ) mutable {
      if (!series.write([&acquired, append = ZuMv(append), complete](auto writer) mutable {
	acquired = true;
	bool ok = append(*writer);
	writer->stop([ok, complete] { complete(ok); });
      }, [&acquired, complete](ZeException error) {
	ZiLogEvent(ZuMv(error));
	if (!acquired) complete(false);
      })) complete(false);
    });
  }

  template <unsigned N>
  void recordIDs(const char *suffix, const ColID (&ids)[N]) const {
    TestString path = m_connect;
    path << '.' << suffix;
    constexpr unsigned flags = ZiFile::GC | ZiFile::WriteOnly | ZiFile::Create | ZiFile::Truncate;
    ZiFile file{Zi::Path{path}, flags};
    require(file && file.write(ids, sizeof(ids)) == Zi::OK, "record fixture series IDs");
  }

  template <unsigned N>
  void checkIDs(const char *suffix, const ColID (&ids)[N]) const {
    TestString path = m_connect;
    path << '.' << suffix;
    ZiFile file{Zi::Path{path}, ZiFile::GC | ZiFile::ReadOnly};
    ColID expected[N];
    require(file && file.read(expected, sizeof(expected)) == sizeof(expected),
      "read fixture series IDs");
    for (unsigned i = 0; i < N; ++i)
      require(ids[i] && ids[i] == expected[i], "series ID changed across loads");
  }

private:
  ZuPtr<ZiMultiplex>	m_mx;
  ZmRef<ZdbSagaDB>	m_db;
  TestString		m_connect;
  Store			m_store;
  ZmSemaphore		m_active;
  ZmAtomic<unsigned>	m_failed{0};
  bool			m_initialized = false;
  bool			m_mxStarted = false;
  bool			m_dbStarted = false;
};

static ZuDateTime timestamp(Offset offset) { return Epoch + ZuTime{int64_t(offset + 1)}; }

template <typename Schema>
static TableRef create(Fixture &fixture, const TableKey &key, Schema *schema, ZuSemVer v = V10)
{
  auto frame = fixture.open(key, v, schema, OpenMode::CreateIfMissing, Epoch);
  require(bool(frame), "schema-supplied create failed");
  return frame;
}

static bool frameInfo(const TableRef &frame, ZuSemVer version, Offset count)
{
  if (!frame) return false;
  return wait<bool>([&frame, version, count](auto complete) {
    frame->run([frame, version, count, complete] {
      complete(frame->version() == version && frame->count() == count);
    });
  });
}

template <typename Column>
static ColID seriesID(ZdfDB::Table &frame, ColIndex index)
{
  auto series = frame.column<Column>(index);
  require(bool(series), "unexpected decoder for stored series");
  require(series->id() != 0, "series ID must be nonzero");
  return series->id();
}

static void tupleMetadata(ZdfDB::Table &frame)
{
  require(frame.colIndex("foo") == 0 && frame.colIndex("bar") == 1,
    "stored field ordering");
  require(seriesID<ZdfDB::Column<FloatDecoder>>(frame, 0) != seriesID<ZdfDB::Column<FloatDecoder>>(frame, 1),
    "distinct stored series share a series ID");
}

static void nativeSeed(Fixture &fixture)
{
  auto schema = ZfSchema<Sample>::instance();
  auto frame = create(fixture, NativeKey, schema);
  require(fixture.append(*frame, schema, [](auto append) { return append(Sample{1., 2.}); }),
    "native tuple append failed");
  tupleMetadata(*frame);
  fixture.recordIDs("native",
    {seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 0), seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 1)});

  using Prop = ZfVFieldProp::T;
  ZfFactory manually;
  auto type = manually.addType(ZfFieldTC::Float);
  const Prop series = ZfVFieldProp::Series();
  manually.addField(type, "foo", series);
  manually.addField(type, "bar", series);
  manually.finish();
  frame = create(fixture, ManualKey, &manually);
  auto *factory = &manually;
  auto tuple = ZfLocal(factory);
  auto &record = *static_cast<ZfVTuple *>(tuple.ptr());
  manually.fields[0]->set.set<ZfFieldTC::Float>(&record, 0, 5.);
  manually.fields[1]->set.set<ZfFieldTC::Float>(&record, 1, 6.);
  require(fixture.append(*frame, &manually, [&record](auto append) { return append(record); }),
    "manual factory append failed");

  using Compiled = ZfTuple<Sample>;
  auto compiled = ZfSchema<Compiled>::instance();
  frame = create(fixture, CompiledKey, compiled);
  auto value = ZfLocal(compiled);
  compiled->fields[0]->set.set<ZfFieldTC::Float>(value.ptr(), 0, 7.);
  compiled->fields[1]->set.set<ZfFieldTC::Float>(value.ptr(), 1, 8.);
  require(fixture.append(*frame, compiled, [&value](auto append) {
    return append(*static_cast<const Compiled *>(value.ptr()));
  }), "compiled tuple append failed");

  auto scalar = ZfSchema<Scalar>::instance();
  frame = create(fixture, ScalarKey, scalar);
  require(fixture.append(*frame, scalar, [](auto append) {
    return append(Scalar{ZuDecimal::Unscaled{ZuDecimal::minimum()}}) &&
      append(Scalar{ZuDecimal::Unscaled{ZuDecimal::maximum()}});
  }), "append standalone numeric series");
  fixture.recordIDs("scalar", {seriesID<ZdfDB::Column<DeltaDecoder<DecimalDecoder>>>(*frame, 0)});
}

static void runtimeAppend(Fixture &fixture)
{
  auto frame = fixture.open(NativeKey);
  require(frameInfo(frame, V10, 1), "native frame reopened by key");
  tupleMetadata(*frame);
  fixture.checkIDs("native",
    {seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 0), seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 1)});
  auto *factory = frame->factory();
  require(fixture.read(*frame, factory, 0, 1, [factory](Offset, const ZfVTuple &tuple) {
    return factory->fields[0]->get.get<ZfFieldTC::Float>(&tuple, 0) == 1. &&
      factory->fields[1]->get.get<ZfFieldTC::Float>(&tuple, 1) == 2.;
  }), "native object read into runtime tuple");
  {
    auto value = ZfLocal(factory);
    auto &tuple = *static_cast<ZfVTuple *>(value.ptr());
    factory->fields[0]->set.set<ZfFieldTC::Float>(&tuple, 0, 3.);
    factory->fields[1]->set.set<ZfFieldTC::Float>(&tuple, 1, 4.);
    require(fixture.append(*frame, factory, [&tuple](auto append) { return append(tuple); }),
      "append with restored factory");
  }
  require(!fixture.open(NativeKey, V10, ZfSchema<WrongRow>::instance(), OpenMode::FindOnly),
    "active frame accepted incompatible schema");

  frame = fixture.open(ScalarKey);
  require(frameInfo(frame, V10, 2) && frame->colIndex("value") == 0,
    "reopen numeric series by key");
  fixture.checkIDs("scalar", {seriesID<ZdfDB::Column<DeltaDecoder<DecimalDecoder>>>(*frame, 0)});
  factory = frame->factory();
  require(fixture.read(*frame, factory, 0, 2, [factory](Offset index, const ZfVTuple &tuple) {
    return factory->fields[0]->get.get<ZfFieldTC::Decimal>(&tuple, 0).value ==
      (index ? ZuDecimal::maximum() : ZuDecimal::minimum());
  }), "read numeric series by key");
}

static void nativeInspect(Fixture &fixture)
{
  auto *schema = ZfSchema<Sample>::instance();
  require(!fixture.open(NativeKey, V10, ZfSchema<WrongRow>::instance(), OpenMode::FindOnly),
    "cold frame accepted incompatible schema");
  auto frame = fixture.open(NativeKey, V10, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V10, 2), "native reopen after runtime append");
  tupleMetadata(*frame);
  fixture.checkIDs("native",
    {seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 0), seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 1)});
  require(fixture.read(*frame, schema, 0, 2, [](Offset offset, const Sample &tuple) {
    return tuple.foo == double(2 * offset + 1) && tuple.bar == double(2 * offset + 2);
  }), "native tuples after runtime append");

  auto catalog = fixture.catalog(NativeKey);
  auto json = schemaJSON(*schema);
  require(catalog.json == json && catalog.version == V10.value(), "native catalog bytes");

  frame = fixture.open(ManualKey, V10, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V10, 1), "manual frame native reopen");
  require(fixture.read(*frame, schema, 0, 1, [](Offset, const Sample &tuple) {
    return tuple.foo == 5. && tuple.bar == 6.;
  }), "tuple created by manual factory");
  frame = fixture.open(CompiledKey, V10, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V10, 1), "compiled frame native reopen");
  require(fixture.read(*frame, schema, 0, 1, [](Offset, const Sample &tuple) {
    return tuple.foo == 7. && tuple.bar == 8.;
  }), "tuple from compiled tuple schema");
}

static void seedQuotes(Fixture &fixture)
{
  auto schema = ZfSchema<Original>::instance();
  auto frame = create(fixture, QuotesKey, schema);
  require(fixture.append(*frame, schema, [](auto append) {
    for (Offset i = 0; i < 100; ++i)
      if (!append(Original{timestamp(i), double(i) + .5})) return false;
    return true;
  }), "seed 100 tuples");
  fixture.recordIDs("seed",
    {seriesID<TimeColumn>(*frame, 0), seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 1)});
}

static void extendQuotes(Fixture &fixture)
{
  auto frame = fixture.open(QuotesKey, V11, ZfSchema<Extended>::instance(), OpenMode::FindOnly);
  require(frameInfo(frame, V11, 100) && frame->start(2) == 100, "upgrade on open");
}

static void inspectExtension(Fixture &fixture)
{
  auto frame = fixture.open(QuotesKey);
  require(frameInfo(frame, V11, 100), "upgrade persisted before append");
  require(frame->epoch() == Epoch && frame->start(2) == 100 &&
    frame->colIndex("quantity") == 2,
    "old epoch and new series start");
  fixture.checkIDs("seed",
    {seriesID<TimeColumn>(*frame, 0), seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 1)});
  auto quantity = frame->column<ZdfDB::Column<IntDecoder>>(2);
  require(quantity && fixture.on<bool>(frame->shard(), [&quantity](auto complete) {
    complete(quantity->count() == 0);
  }), "new series has no values");
  auto catalog = fixture.catalog(QuotesKey);
  auto json = schemaJSON(*ZfSchema<Extended>::instance());
  require(catalog.json == json && catalog.version == V11.value() &&
    catalog.starts.length() == 3 && catalog.starts[2] == 100, "saved extension catalog");
}

static void appendExtension(Fixture &fixture)
{
  auto schema = ZfSchema<Extended>::instance();
  auto frame = fixture.open(QuotesKey, V11, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V11, 100), "open for first extended append");
  require(fixture.append(*frame, schema, [](auto append) {
    return append(Extended{timestamp(100), 100.5, 7});
  }), "first extended append");
  require(fixture.read(*frame, schema, 98, 3, [](Offset offset, const Extended &tuple) {
    return tuple.event == timestamp(offset) && tuple.price == double(offset) + .5 &&
      tuple.quantity == (offset == 100 ? 7 : ZuCmp<int32_t>::null());
  }), "cross-start object read");

  int128_t quantity[3];
  ReadCol inputs[]{{2, ZuSpan<int128_t>{quantity}}};
  auto past = fixture.on<TblReaderContext>(frame->shard(), [&frame, &inputs](auto complete) {
    frame->read(97, inputs, ZuMv(complete));
  });
  require(!past.error.type() && past.outRows == 3 && past.next == 100 &&
    ZuNull(quantity[0]) && ZuNull(quantity[1]) && ZuNull(quantity[2]),
    "null-only batch in added series");
  auto atStart = fixture.on<TblReaderContext>(frame->shard(), [&frame, &inputs](auto complete) {
    frame->readBy(2, int128_t(7), inputs, ZuMv(complete));
  });
  require(!atStart.error.type() && atStart.outRows == 1 && atStart.next == 101 &&
    quantity[0] == 7, "added index searches stored values from its logical start");
}

static void staleSchema(Fixture &fixture)
{
  auto schema = ZfSchema<Original>::instance();
  require(!fixture.open(QuotesKey, V10, schema, OpenMode::FindOnly) &&
    !fixture.open(QuotesKey, V10, schema, OpenMode::CreateIfMissing), "reject stale schema");
  require(frameInfo(fixture.open(QuotesKey), V11, 101), "stale open preserved frame");
}

static void patchWrite(Fixture &fixture)
{
  auto schema = ZfSchema<Extended>::instance();
  auto frame = fixture.open(QuotesKey, V111, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V11, 101), "patch keeps stored version");
  require(!fixture.open(QuotesKey, V111, ZfSchema<ExtendedAgain>::instance(), OpenMode::FindOnly),
    "patch cannot add a series");
  require(fixture.append(*frame, schema, [](auto append) {
    return append(Extended{timestamp(101), 101.5, 8});
  }), "patch append");
}

static void minimum(Fixture &fixture)
{
  require(frameInfo(fixture.open(QuotesKey), V11, 102) &&
    frameInfo(fixture.open(QuotesKey, ZuSemVer{0, 9, 0}), V11, 102) &&
    frameInfo(fixture.open(QuotesKey, V11), V11, 102), "minimum acceptance");
  require(!fixture.open(QuotesKey, V111) && !fixture.open(QuotesKey, V20), "minimum rejection");
  require(fixture.catalog(QuotesKey).version == V11.value(), "minimum request changed version");
}

static void extendAgain(Fixture &fixture)
{
  auto frame = create(fixture, QuotesKey, ZfSchema<ExtendedAgain>::instance(), V12);
  require(frameInfo(frame, V12, 102), "second extension");
  require(frame->start(0) == 0 && frame->start(1) == 0 &&
    frame->start(2) == 100 && frame->start(3) == 102, "saved starts across two upgrades");
}

static void major(Fixture &fixture)
{
  auto schema = ZfSchema<ExtendedAgain>::instance();
  require(!fixture.open(QuotesKey, V20, schema, OpenMode::FindOnly) &&
    !fixture.open(TableKey{"other", "quotes"}, V20, schema, OpenMode::CreateIfMissing),
    "reject a different major for both existing and new keys");
  require(frameInfo(fixture.open(QuotesKey), V12, 102), "different major preserved frame");
}

static void reversePatchSeed(Fixture &fixture)
{
  auto frame = create(fixture, QuotesKey, ZfSchema<Extended>::instance(), V111);
  require(frameInfo(frame, V111, 0), "seed patch 1");
}

static void reversePatch(Fixture &fixture)
{
  auto schema = ZfSchema<Extended>::instance();
  auto frame = fixture.open(QuotesKey, V11, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V111, 0), "patch zero must open a layout stored by patch one");
}

static void unchangedMinor(Fixture &fixture)
{
  auto schema = ZfSchema<Extended>::instance();
  auto frame = fixture.open(QuotesKey, V12, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V12, 0) && frame->start(0) == 0 &&
    frame->start(1) == 0 && frame->start(2) == 0, "minor without layout changes");
}

static void followExtension(Fixture &fixture)
{
  auto schema = ZfSchema<Extended>::instance();
  auto frame = fixture.open(QuotesKey);
  require(frameInfo(frame, V11, 101) && frame->start(2) == 100,
    "open history crossing an extension");
  auto quantity = frame->column<ZdfDB::Column<IntDecoder>>(2);
  require(quantity && fixture.on<bool>(frame->shard(), [&quantity](auto complete) {
    complete(quantity->firstOffset() == 0 && quantity->count() == 1);
  }), "recover physical offsets of extended series");
  int128_t value;
  ReadCol inputs[]{{2, ZuSpan<int128_t>{&value, 1}}};
  auto match = fixture.on<TblReaderContext>(frame->shard(), [&frame, &inputs](auto complete) {
    frame->readBy(2, int128_t(7), inputs, ZuMv(complete));
  });
  require(!match.error.type() && match.outRows == 1 &&
    match.next == 101 && value == 7, "recover index at extended series start");

  unsigned caughtUp = 0;
  Offset next = 98;
  bool ok = true;
  ZmRef<FollowCtrl> follower;
  ZmFn<void(bool)> replayed;
  const ColIndex selection[]{2, 1};
  require(fixture.on<bool>(frame->shard(), [
    &frame, &selection, &follower, &caughtUp, &next, &ok, &replayed
  ](auto complete) {
    replayed = complete;
    follower = frame->follow(98, selection, [&caughtUp, &next, &ok](
      FollowCtrl &, Offset index, const ZfVTuple &tuple
    ) {
      auto fields = tuple.schema->fields;
      ok &= fields.length() == 2 && index == next++ &&
	fields[1]->get.get<ZfFieldTC::Float>(&tuple, 1) == double(index) + .5;
      auto qty = fields[0]->get.get<ZfFieldTC::Int32>(&tuple, 0);
      if (index < 100) ok &= ZuNull(qty) && caughtUp == 0;
      else ok &= qty == (index == 100 ? 7 : 8) && caughtUp == unsigned(index == 101);
    }, [&caughtUp, &replayed] {
      ++caughtUp;
      auto done = ZuMv(replayed);
      done(true);
    }, [&replayed, &ok](ZeException event) {
      ZiLogEvent(ZuMv(event));
      ok = false;
      auto done = ZuMv(replayed);
      done(false);
    });
  }), "follower failed to catch up");

  require(fixture.append(*frame, schema, [](auto append) {
    return append(Extended{timestamp(101), 101.5, 8});
  }), "live append after replay");
  require(fixture.on<bool>(frame->shard(), [&follower, &next, &caughtUp, &ok](auto complete) {
    follower->stop([complete, result = ok && next == 102 && caughtUp == 1] {
      complete(result);
    });
  }), "follower crossed extension boundary without duplicate offsets");
}

static void cutCreate(Fixture &fixture)
{
  auto json = schemaJSON(*ZfSchema<Sample>::instance());
  require(fixture.stage(NativeKey, V10, json, Starts{0, 0}, true),
    "stage a catalog row without components");
}

static void resumeCreate(Fixture &fixture)
{
  require(!fixture.open(NativeKey), "key-only open accepted a cut creation");
  auto *wrong = ZfSchema<WrongRow>::instance();
  require(!fixture.open(NativeKey, V10, wrong, OpenMode::CreateIfMissing),
    "incompatible schema accepted a cut creation");
  auto schema = ZfSchema<Sample>::instance();
  auto frame = create(fixture, NativeKey, schema);
  tupleMetadata(*frame);
  require(fixture.append(*frame, schema, [](auto append) { return append(Sample{1., 2.}); }),
    "recovered creation did not accept the first tuple");
  require(frameInfo(fixture.open(NativeKey), V10, 1), "recovered creation by key");
}

static void cutPopulated(Fixture &fixture)
{
  auto schema = ZfSchema<FirstField>::instance();
  auto frame = create(fixture, NativeKey, schema);
  require(fixture.append(*frame, schema, [](auto append) {
    return append(FirstField{1.});
  }), "populate the first component before cutting creation");
  fixture.recordIDs("first", {seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 0)});
  frame = {};
  auto json = schemaJSON(*ZfSchema<Sample>::instance());
  require(fixture.stage(NativeKey, V10, json, Starts{0, 0}, false),
    "stage creation with one populated component and another missing");
}

static void resumePopulated(Fixture &fixture)
{
  require(!fixture.open(NativeKey), "key-only open accepted the missing second component");
  auto schema = ZfSchema<Sample>::instance();
  auto frame = fixture.open(NativeKey, V10, schema, OpenMode::CreateIfMissing);
  require(frameInfo(frame, V10, 1), "resume creation with a populated component");
  tupleMetadata(*frame);
  fixture.checkIDs("first", {seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 0)});
  double value = -1.;
  auto projection = fixture.on<TblReaderContext>(frame->shard(), [&frame, &value](auto done) {
    const ReadCol first[]{{0, ZuSpan<double>{&value, 1}}};
    frame->read(0, first, ZuMv(done));
  });
  require(!projection.error.type() && projection.outRows == 1 && value == 1.,
    "read the populated component before backfill");
  require(fixture.read(*frame, schema, 0, 1, [](Offset, const Sample &tuple) {
    return tuple.foo == 1. && ZuNull(tuple.bar);
  }), "read a null for the missing component");
  auto second = frame->column<ZdfDB::Column<FloatDecoder>>(1);
  require(second && fixture.on<bool>(frame->shard(), [&second](auto complete) {
    if (second->count() != 0) { complete(false); return; }
    if (!second->write(
      [complete](auto writer) {
	bool ok = writer->write(2.);
	writer->stop([complete, ok] { complete(ok); });
      },
      [complete](ZeException event) {
	ZiLogEvent(ZuMv(event));
	complete(false);
      })) complete(false);
  }), "repair the missing value in the second series");
  require(fixture.read(*frame, schema, 0, 1, [](Offset, const Sample &tuple) {
    return tuple.foo == 1. && tuple.bar == 2.;
  }), "recover original value and new series after manual repair");
}

static void stageExtension(Fixture &fixture, bool firstAdded)
{
  if (firstAdded) {
    auto frame = fixture.open(QuotesKey, V11, ZfSchema<Extended>::instance(), OpenMode::FindOnly);
    require(frameInfo(frame, V11, 100) && frame->start(2) == 100,
      "pre-existing component at interrupted boundary");
    fixture.recordIDs("quantity", {seriesID<ZdfDB::Column<IntDecoder>>(*frame, 2)});
  }
  auto json = schemaJSON(*ZfSchema<ExtendedAgain>::instance());
  require(fixture.stage(QuotesKey, V11, json, Starts{0, 0, 100, 100}, false),
    "stage a catalog update cut before all new components exist");
}

static void recoverExtension(Fixture &fixture, bool firstAdded)
{
  auto before = fixture.catalog(QuotesKey);
  auto count = fixture.seriesCount();
  auto schema = ZfSchema<ExtendedAgain>::instance();
  require(!fixture.open(QuotesKey), "key-only open accepted an incomplete extension");
  require(!fixture.open(QuotesKey, V11, schema, OpenMode::FindOnly),
    "find-only repaired an incomplete extension");
  require(!fixture.open(QuotesKey, V12, schema, OpenMode::FindOnly),
    "upgrade accepted a missing previously declared component");
  auto after = fixture.catalog(QuotesKey);
  require(fixture.seriesCount() == count && after.version == before.version &&
    after.epoch == before.epoch && after.json == before.json && after.starts == before.starts,
    "failed lookup changed the catalog or created a component");
  auto frame = fixture.open(QuotesKey, V11, schema, OpenMode::CreateIfMissing);
  require(frameInfo(frame, V11, 100) && frame->start(2) == 100 && frame->start(3) == 100,
    "retry changed saved starts");
  fixture.checkIDs("seed",
    {seriesID<TimeColumn>(*frame, 0), seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 1)});
  auto quantity = seriesID<ZdfDB::Column<IntDecoder>>(*frame, 2);
  if (firstAdded) fixture.checkIDs("quantity", {quantity});
  require(quantity == 3 && seriesID<ZdfDB::Column<FloatDecoder>>(*frame, 3) == 4 &&
    fixture.seriesCount() == 4, "failed lookup consumed a series ID");
  require(fixture.append(*frame, schema, [](auto append) {
    return append(ExtendedAgain{timestamp(100), 100.5, 7, 99.5});
  }), "retry could not append at the saved boundary");
  require(fixture.read(*frame, schema, 99, 2, [](Offset offset, const ExtendedAgain &tuple) {
    return tuple.price == double(offset) + .5 &&
      (offset == 100 ? tuple.quantity == 7 && tuple.mid == 99.5 :
       tuple.quantity == ZuCmp<int32_t>::null() && ZuNull(tuple.mid));
  }), "retry did not preserve earlier values or starts");
}

static void malformed(Fixture &fixture)
{
  auto catalog = fixture.catalog(NativeKey);
  TestString broken;
  auto check = [&fixture, &catalog](ZuCSpan json) {
    require(fixture.stage(NativeKey, V10, json, Starts{catalog.starts}, false),
      "stage corrupt JSON");
    require(!fixture.open(NativeKey), "invalid catalog JSON opened");
    require(fixture.catalog(NativeKey).json == json, "failed open modified catalog bytes");
  };
  check("{}");
  broken = catalog.json;
  broken << " trailing";
  check(broken);
  broken = catalog.json;
  auto pos = broken.find("\"type\":0");
  require(pos >= 0, "fixture has explicit type zero");
  broken.splice(pos + 1, 4, "xype");
  check(broken);
  broken = catalog.json;
  pos = broken.find("\"finished\":true");
  require(pos >= 0, "fixture is finished");
  broken.splice(pos + 11, 4, "false");
  check(broken);
  check(R"({"types":[],"fields":[{"id":"bad","type":1}],"finished":true})");
  check(R"({"udts":[{"schema":42}],"types":[],"fields":[],"finished":true})");
  require(fixture.stage(NativeKey, V10, catalog.json, ZuMv(catalog.starts), false),
    "restore catalog");
  require(frameInfo(fixture.open(NativeKey), V10, 1), "restored record with explicit zero");
}

static constexpr ZuSemVer VMax{ZuSemVer::Mask, ZuSemVer::Mask, ZuSemVer::Mask};

static void maxSeed(Fixture &fixture)
{
  create(fixture, NativeKey, ZfSchema<Sample>::instance(), VMax);
}

static void maxInspect(Fixture &fixture)
{
  require(frameInfo(fixture.open(NativeKey, VMax), VMax, 0) &&
    fixture.catalog(NativeKey).version == VMax.value(),
    "packed maximum version did not round trip");
}

static void zeroSeed(Fixture &fixture)
{
  create(fixture, NativeKey, ZfSchema<Sample>::instance(), ZuSemVer{});
}

static void zeroInspect(Fixture &fixture)
{
  require(frameInfo(fixture.open(NativeKey, ZuSemVer{}), ZuSemVer{}, 0) &&
    fixture.catalog(NativeKey).version == 0, "packed zero version did not round trip");
}

static void catalogKeys(Fixture &fixture)
{
  auto schema = ZfSchema<Sample>::instance();
  auto a = create(fixture, TableKey{"a:b", "c/d"}, schema);
  auto b = create(fixture, TableKey{"a", "b:c/d"}, schema);
  require(a.ptr() != b.ptr() && fixture.open(a->key()).ptr() == a.ptr() &&
    fixture.open(b->key()).ptr() == b.ptr(), "frame keys distinguish separators on reopen");
  const TableKey limit{"x", "012345678901234567890123456789012345"};
  const TableKey over{"x", "0123456789012345678901234567890123456"};
  require(frameInfo(create(fixture, limit, schema), V10, 0), "48-byte component name rejected");
  require(!fixture.open(over, V10, schema, OpenMode::CreateIfMissing),
    "49-byte component name accepted");
  require(fixture.rejectsReserved(), "standalone series accepted a reserved name");

  ZfFactory unfinished;
  unfinished.addField(unfinished.addType(ZfFieldTC::Float), "value", ZfVFieldProp::Series());
  require(!fixture.open(TableKey{"x", "bad"}, V10, &unfinished, OpenMode::CreateIfMissing),
    "unfinished application factory accepted");
}

static constexpr auto RetainedOffset = Offset(IndexBlkSize) * MaxBlkCount;

static void seriesMetadataSeed(Fixture &fixture, bool highestFloat)
{
  if (!highestFloat) {
    auto floats = fixture.openColumn<FloatDecoder, true>(1, "floating");
    require(floats && floats->id() == 1, "first floating-point series ID");
  }
  auto retained = fixture.openColumn<DecimalDecoder, true>(0, "retained");
  require(retained && retained->id() == (highestFloat ? 1 : 2), "seed retained series ID");
  require(fixture.appendColumn(*retained, [](auto &writer) {
    for (Offset i = 0; i < RetainedOffset; ++i)
      if (!writer.write(ZuDecimal{1})) return false;
    return writer.write(ZuDecimal{2});
  }), "seed full index group and tail");
  require(fixture.on<bool>(retained->shard(), [retained](auto complete) {
    retained->seek(RetainedOffset, [retained, complete](auto &ctrl, ZuDecimal value) {
      ctrl.purge();
      bool ok = value == ZuDecimal{2} && retained->head() == IndexBlkSize &&
	retained->firstOffset() == RetainedOffset;
      ctrl.stop([complete, ok] { complete(ok); });
      return false;
    }, [complete](Event) { complete(false); });
  }), "persist retained head");
  if (highestFloat) {
    auto floats = fixture.openColumn<FloatDecoder, true>(1, "floating");
    require(floats && floats->id() == 2, "highest floating-point series ID");
  }
  require(fixture.seriesCount() == 2, "seed two series metadata rows");
}

static void seriesMetadataInspect(Fixture &fixture, bool highestFloat)
{
  auto retained = fixture.openColumn<DecimalDecoder>(0, "retained");
  auto floats = fixture.openColumn<FloatDecoder>(1, "floating");
  require(retained && retained->id() == (highestFloat ? 1 : 2) &&
    floats && floats->id() == (highestFloat ? 2 : 1), "recover both series IDs");
  require(fixture.on<bool>(retained->shard(), [retained](auto complete) {
    if (retained->head() != IndexBlkSize || retained->firstOffset() != RetainedOffset ||
	retained->count() != RetainedOffset + 1) {
      complete(false);
      return;
    }
    retained->locate(0, ZuDecimal{1}, [complete](LocateResult result) {
      complete(result.is<Offset>() && result.p<Offset>() == RetainedOffset);
    });
  }), "recover retained block and logical offset");
  auto next = fixture.openColumn<DecimalDecoder, true>(1, "next");
  require(next && next->id() == 3 && fixture.seriesCount() == 3,
    "allocate after highest series ID");
}

static constexpr auto LastColID = ZuCmp<ColID>::maximum();

static void seriesLimitSeed(Fixture &fixture)
{
  require(fixture.stageSeries(0, DB::Column{
    .id = LastColID - 1, .name = "penultimate", .type = ColType::Decimal,
    .epoch = ZuDateTime{0}
  }), "seed penultimate series ID");
}

static void seriesLimitAllocate(Fixture &fixture)
{
  auto series = fixture.openColumn<FloatDecoder, true>(1, "last");
  require(series && series->id() == LastColID && fixture.seriesCount() == 2,
    "allocate last usable series ID after restart");
}

static void seriesLimitInspect(Fixture &fixture)
{
  auto existing = fixture.openColumn<FloatDecoder, true>(1, "last");
  require(existing && existing->id() == LastColID, "reopen last usable series ID");
  auto earlier = fixture.openColumn<DecimalDecoder>(0, "penultimate");
  require(earlier && earlier->id() == LastColID - 1, "reopen penultimate series ID");
  auto extra = fixture.openColumn<DecimalDecoder, true>(0, "over-limit");
  require(!extra && fixture.seriesCount() == 2, "reject new name after ID exhaustion");
}

using IntDelta = DeltaDecoder<IntDecoder>;
using IntDelta2 = DeltaDecoder<IntDelta>;
enum { IntSeed = MaxBlkCount + 3, IntEnd = IntSeed + 2 };

template <typename Fn>
static void integerModes(Fn fn)
{
  fn.template operator()<IntDecoder>(0, "int-plain", 1);
  fn.template operator()<IntDelta>(1, "int-delta", 2);
  fn.template operator()<IntDelta2>(0, "int-delta2", 3);
}

static int128_t integerValue(Offset offset)
{
  if (offset < MaxBlkCount) return 0;
  auto tail = int128_t(offset - MaxBlkCount);
  return (int128_t(1)<<100) + (tail * (tail + 1)>>1);
}

template <typename Decoder>
static void appendIntegers(Fixture &fixture, ZdfDB::Column<Decoder> &series, Offset first, Offset end)
{
  require(fixture.appendColumn(series, [first, end](auto &writer) {
    if (writer.offset() != first) return false;
    for (auto offset = first; offset < end; ++offset)
      if (!writer.write(integerValue(offset))) return false;
    return true;
  }), "append integer series from expected writer offset");
}

template <typename Decoder>
static void checkIntegers(Fixture &fixture, ZdfDB::Column<Decoder> &series, Offset end)
{
  auto first = fixture.integerBlock(series.shard(), series.id(), 0);
  auto last = fixture.integerBlock(series.shard(), series.id(), 1);
  require(first.seriesID == series.id() && first.blkOffset == 0 && first.offset == 0 &&
    first.count == MaxBlkCount && first.last == 0, "recover full integer block index");
  require(last.seriesID == series.id() && last.blkOffset == 1 && last.offset == MaxBlkCount &&
    last.count == end - MaxBlkCount && last.last == integerValue(end - 1),
    "recover partial integer block index");

  ZtArray<int128_t, ZtArrayHeapID<"ZdfDB.Persistence.IntValues">> values;
  values.length(end, false);
  ReadResult read = fixture.on<ReadResult>(series.shard(), [&series, &values](auto complete) {
    series.read(0, values, ZuMv(complete));
  });
  require(read.is<ReadRange>() && read.p<ReadRange>().filled == end &&
    read.p<ReadRange>().next == end, "recover integer series offsets");
  for (Offset i = 0; i < end; ++i)
    require(values[i] == integerValue(i), "recover exact integer series value");
}

static void integerSeed(Fixture &fixture)
{
  integerModes([&fixture]<typename Decoder>(Shard shard, const char *name, ColID id) {
    auto series = fixture.openColumn<Decoder, true>(shard, name);
    require(series && series->id() == id, "create integer series");
    appendIntegers(fixture, *series, 0, IntSeed);
  });
  require(fixture.seriesCount() == 3, "seed one series per integer mode");
}

static void integerResume(Fixture &fixture)
{
  integerModes([&fixture]<typename Decoder>(Shard shard, const char *name, ColID id) {
    using Other = ZuIf<ZuIsSame<Decoder, IntDecoder>{}, IntDelta, IntDecoder>;
    require(!fixture.openColumn<DecimalDecoder, true>(shard, name),
      "conflicting decimal family open fails after restart");
    require(!fixture.openColumn<Other, true>(shard, name),
      "conflicting integer predictor open fails after restart");
    require(fixture.seriesCount() == 3, "conflicting opens leave the series count unchanged");

    auto series = fixture.openColumn<Decoder>(shard, name);
    require(series && series->id() == id, "reopen saved integer series");
    checkIntegers(fixture, *series, IntSeed);
    appendIntegers(fixture, *series, IntSeed, IntEnd);
    checkIntegers(fixture, *series, IntEnd);
  });
}

static void integerInspect(Fixture &fixture)
{
  require(fixture.seriesCount() == 3, "reopen exactly three integer series");
  integerModes([&fixture]<typename Decoder>(Shard shard, const char *name, ColID id) {
    auto series = fixture.openColumn<Decoder>(shard, name);
    require(series && series->id() == id, "reopen resumed integer series");
    checkIntegers(fixture, *series, IntEnd);
  });
}

template <typename Column, bool Create = false>
static ZmRef<Column> openDirect(
  Fixture &fixture, Shard shard, IDString name,
  Compression::T compression = Compression::Raw)
{
  return fixture.on<ZmRef<Column>>(shard, [
    &fixture, shard, name = ZuMv(name), compression
  ](auto complete) {
    if constexpr (ZuIsSame<Column, StrColumn>{})
      fixture.store().openStrColumn<Create>(shard, name, ZuMv(complete), compression);
    else
      fixture.store().openByteColumn<Create>(shard, name, ZuMv(complete), compression);
  });
}

template <typename Column>
using DirectArray = ZuIf<ZuIsSame<Column, StrColumn>{}, CArray, BArray>;

template <typename Column>
using DirectElem = ZuIf<ZuIsSame<Column, StrColumn>{}, char, uint8_t>;

template <typename Column>
static void checkDirect(
  Fixture &fixture, Column &series, Offset offset,
  ZuSpan<const DirectElem<Column>> expected)
{
  DirectArray<Column> saved;
  ZuSpan<const DirectElem<Column>> slot[1];
  require(fixture.on<bool>(series.shard(), [
    &series, offset, &slot, &saved
  ](auto complete) {
    series.read(offset, slot, [offset, &slot, &saved, complete](ReadResult result) {
      if (!result.is<ReadRange>()) { complete(false); return; }
      auto [filled, next] = result.p<ReadRange>();
      saved = slot[0];
      complete(filled == 1 && next == offset + 1 &&
	(!saved || saved.data() != slot[0].data()));
    });
  }), "copy a direct value before callback return");
  require(ZuSpan<const DirectElem<Column>>{saved} == expected, "recover exact direct input");
}

template <typename Column>
static void directPhase(
  Fixture &fixture, Shard shard, IDString name, Compression::T phase)
{
  using Elem = DirectElem<Column>;
  using Span = ZuSpan<const Elem>;
  constexpr unsigned MaxInput = 4093;
  Elem repeated[MaxInput];
  Elem zero{};
  if (phase == Compression::Lz4) {
    auto series = openDirect<Column, true>(fixture, shard, name, phase);
    memset(repeated, 'A', sizeof(repeated));
    require(series && fixture.appendColumn(*series, [&zero, &repeated](auto &writer) {
      if (!writer.write({}) || !writer.write(Span{&zero, 1}) ||
          !writer.write(Span{repeated, MaxInput})) return false;
      repeated[0] = '!';
      return true;
    }), "seed null, zero byte and compressed value");
    return;
  }

  auto series = openDirect<Column>(fixture, shard, name, phase);
  require(bool(series), "reopen with a different write policy");
  require(fixture.on<bool>(shard, [&series](auto complete) {
    complete(series->blkCount() == 1);
  }), "retain a single mixed partial block");
  checkDirect(fixture, *series, 0, {});
  checkDirect(fixture, *series, 1, {&zero, 1});
  for (unsigned tag = Compression::Lz4; tag < phase; ++tag) {
    memset(repeated, 'A' + tag - 1, sizeof(repeated));
    checkDirect(fixture, *series, tag + 1, {repeated, MaxInput});
  }
  memset(repeated, 'A' + phase - 1, sizeof(repeated));
  require(fixture.appendColumn(*series, [&repeated](auto &writer) {
    return writer.write(Span{repeated, MaxInput});
  }), "resume mixed partial block with new encoding");
}

template <typename Column>
static void directMissing(Fixture &fixture, Shard shard, IDString name)
{
  using Elem = DirectElem<Column>;
  auto series = openDirect<Column>(fixture, shard, name);
  require(series && fixture.on<bool>(shard, [&series](auto complete) {
    complete(series->count() == 5);
  }), "raw open needs no historical plugins");
  require(!openDirect<Column>(fixture, shard, name, Compression::Lz4),
    "write selection fails when its plugin is absent");
  Elem repeated[4093];
  memset(repeated, 'C', sizeof(repeated));
  checkDirect(fixture, *series, 4, {repeated, sizeof(repeated)});
  ZuSpan<const Elem> dest[1];
  require(fixture.on<bool>(shard, [&series, &dest](auto complete) {
    series->read(2, dest, [complete](ReadResult result) {
      complete(result.is<Event>());
    });
  }), "reading the LZ4 entry reports the missing plugin");
  const Elem tail[]{'t', 0, 'l'};
  require(fixture.appendColumn(*series, [&tail](auto &writer) {
    return writer.write(ZuSpan<const Elem>{tail, 3});
  }), "append raw after compressed history without the LZ4 plugin");
  checkDirect(fixture, *series, 5, {tail, 3});
}

template <typename Column>
static void directInspect(Fixture &fixture, Shard shard, IDString name)
{
  using Elem = DirectElem<Column>;
  auto series = openDirect<Column>(fixture, shard, name);
  require(series && fixture.on<bool>(shard, [&series](auto complete) {
    complete(series->count() == 6 && series->blkCount() == 1);
  }) && !fixture.dictCount(), "recover six direct values without dictionary rows");
  DirectArray<Column> values[6];
  ZuSpan<const Elem> slots[6];
  require(fixture.on<bool>(shard, [&series, &slots, &values](auto complete) {
    series->read(0, slots, [&slots, &values, complete](ReadResult result) {
      if (!result.is<ReadRange>()) { complete(false); return; }
      auto [filled, next] = result.p<ReadRange>();
      bool ok = filled == 6 && next == 6;
      for (unsigned i = 0; i < filled; ++i) {
	values[i] = slots[i];
	ok &= !values[i] || values[i].data() != slots[i].data();
      }
      complete(ok);
    });
  }), "retain copies of mixed raw and compressed values");
  using Span = ZuSpan<const Elem>;
  Elem repeated[4093], zero{};
  const Elem tail[]{'t', 0, 'l'};
  require(!values[0].length() && Span{values[1]} == Span{&zero, 1},
    "distinguish null and embedded zero in a mixed bulk read");
  for (unsigned tag = Compression::Lz4; tag <= Compression::Zstd; ++tag) {
    memset(repeated, 'A' + tag - 1, sizeof(repeated));
    require(Span{values[tag + 1]} == Span{repeated, sizeof(repeated)},
      "retain each decoded payload beyond bulk completion");
  }
  require(Span{values[5]} == Span{tail, 3}, "retain raw tail beyond bulk completion");

  auto id = series->id();
  auto header = fixture.on<DB::BlkBytes>(shard, [&fixture, shard, id](auto complete) {
    fixture.store().blkBytesTbl()->find<0>(shard, ZuFwdTuple(id, BlkOffset{0}),
      [complete](auto row) { complete(row ? *row->ptr() : DB::BlkBytes{}); });
  });
  require(header.seriesID == id && !header.blkOffset && !header.offset && header.count == 6,
    "inspect direct index independently of the reader");
  auto payload = fixture.on<DB::BlkDataBuf>(shard, [&fixture, shard, id](auto complete) {
    fixture.store().blkDataTbl()->find<0>(shard, ZuFwdTuple(id, BlkOffset{0}),
      [complete](auto row) { complete(row ? row->ptr()->buf : DB::BlkDataBuf{}); });
  });
  unsigned pos = 0;
  const unsigned tags[]{0, 0, 1, 2, 3, 0};
  for (unsigned i = 0; i < 6; ++i) {
    require(pos + 3 <= payload.length() && payload[pos] == tags[i],
      "inspect persisted direct tags");
    unsigned length = unsigned(payload[pos + 1]) | (unsigned(payload[pos + 2]) << 8);
    pos += 3;
    require(length <= payload.length() - pos, "inspect persisted direct length");
    if (tags[i]) require(length && length < sizeof(repeated), "codec shrinks stored payload");
    else if (!i) require(!length, "raw null has zero stored bytes");
    else if (i == 1) require(length == 1 && !payload[pos], "raw zero occupies one byte");
    else require(length == 3 && !memcmp(payload.data() + pos, tail, 3), "inspect raw tail bytes");
    pos += length;
  }
  require(pos == payload.length(), "framed entries consume exactly the used length");
}

static void directPhase(Fixture &fixture, Compression::T phase)
{
  directPhase<StrColumn>(fixture, 0, "direct-text", phase);
  directPhase<ByteColumn>(fixture, 1, "direct-bytes", phase);
}

static void directMissing(Fixture &fixture)
{
  directMissing<StrColumn>(fixture, 0, "direct-text");
  directMissing<ByteColumn>(fixture, 1, "direct-bytes");
}

static void directWrongLz4(Fixture &fixture)
{
  auto count = fixture.seriesCount();
  require(!openDirect<StrColumn, true>(fixture, 0, "wrong-kind", Compression::Lz4) &&
    fixture.seriesCount() == count, "wrong plugin kind leaves the series name free");
  require(bool(openDirect<StrColumn, true>(fixture, 0, "wrong-kind")),
    "raw creation still works after a wrong plugin kind");
}

static void directInspect(Fixture &fixture)
{
  directInspect<StrColumn>(fixture, 0, "direct-text");
  directInspect<ByteColumn>(fixture, 1, "direct-bytes");
}

template <typename Column>
static void directLateSeed(Fixture &fixture, Shard shard, const char *name)
{
  using Elem = DirectElem<Column>;
  Elem value[4093];
  memset(value, 'a', sizeof(value));
  auto series = openDirect<Column, true>(fixture, shard, name);
  require(series && fixture.appendColumn(*series, [&value](auto &writer) {
    for (unsigned i = 0; i < 512; ++i)
      if (!writer.write(ZuSpan<const Elem>{value, sizeof(value)})) return false;
    return true;
  }), "seed one full raw entry in each of the first 512 blocks");

  series = nullptr;
  series = openDirect<Column>(fixture, shard, name, Compression::Lz4);
  memset(value, 'b', sizeof(value));
  require(series && fixture.appendColumn(*series, [&value](auto &writer) {
    const Elem raw[]{'z'};
    return writer.write(ZuSpan<const Elem>{value, sizeof(value)}) &&
      writer.write(ZuSpan<const Elem>{raw, 1});
  }), "append the first encoded entry after the first 512 headers");
}

template <typename Column>
static void directLateRead(Fixture &fixture, Shard shard, const char *name)
{
  using Elem = DirectElem<Column>;
  auto series = openDirect<Column>(fixture, shard, name);
  require(series && fixture.on<bool>(shard, [&series](auto complete) {
    complete(series->blkCount() == 513 && series->count() == 514);
  }), "recover the byte index beyond its first query page");
  Elem value[4093];
  memset(value, 'a', sizeof(value));
  checkDirect(fixture, *series, 511, {value, sizeof(value)});
  memset(value, 'b', sizeof(value));
  checkDirect(fixture, *series, 512, {value, sizeof(value)});
  const Elem raw[]{'z'};
  checkDirect(fixture, *series, 513, {raw, 1});
}

static void directLateSeed(Fixture &fixture)
{
  directLateSeed<StrColumn>(fixture, 0, "late-text");
  directLateSeed<ByteColumn>(fixture, 1, "late-bytes");
}

static void directLateRead(Fixture &fixture)
{
  directLateRead<StrColumn>(fixture, 0, "late-text");
  directLateRead<ByteColumn>(fixture, 1, "late-bytes");
}

static void directFaultSeed(Fixture &fixture)
{
  auto series = openDirect<ByteColumn, true>(fixture, 1, "fault-insert");
  require(series && fixture.appendColumn(*series, [](auto &writer) {
    uint8_t value[4093];
    memset(value, 'a', 2045);
    if (!writer.write(ZuBSpan{value, 2045})) return false;
    memset(value, 'b', 2045);
    if (!writer.write(ZuBSpan{value, 2045})) return false;
    memset(value, 'c', sizeof(value));
    return writer.write(ZuBSpan{value, sizeof(value)});
  }), "seed a full insertion block and its full successor");
}

static void directFaultInsert(Fixture &fixture)
{
  auto series = openDirect<ByteColumn>(fixture, 1, "fault-insert", Compression::Lz4);
  require(bool(series), "open with the failing LZ4 codec");
  auto header = fixture.store().blkBytesTbl();
  auto payload = fixture.store().blkDataTbl();
  bool acquired = false;
  require(fixture.on<bool>(1, [series, header, payload, &acquired](auto complete) {
    if (!series->write([series, header, payload, &acquired, complete](auto writer) {
      acquired = true;
      auto shard = series->shard();
      auto indexUN = header->nextUN(shard);
      auto dataUN = payload->nextUN(shard);
      uint8_t input[4093]{};
      if (!writer->insertAt(1, ZuBSpan{input, sizeof(input)}, [
	series, header, payload, shard, indexUN, dataUN, writer, complete
      ](LocateResult result) {
	bool failed = false;
	if (result.is<Event>()) {
	  auto message = ZeString{} << result.p<Event>();
	  failed = ZuCSpan{message}.find("encode direct value failed at offset 1") >= 0;
	}
	writer->stop([
	  series, header, payload, shard, indexUN, dataUN, failed, complete
	] {
	  complete(failed && series->count() == 3 && series->blkCount() == 2 &&
	    header->nextUN(shard) == indexUN && payload->nextUN(shard) == dataUN);
	});
      })) writer->stop([complete] { complete(false); });
    }, [&acquired, complete](Event) { if (!acquired) complete(false); })) complete(false);
  }), "fail compression before submitting any header or payload operation");
}

static void directFaultInspect(Fixture &fixture)
{
  auto series = openDirect<ByteColumn>(fixture, 1, "fault-insert");
  require(series && fixture.on<bool>(1, [series](auto complete) {
    complete(series->count() == 3 && series->blkCount() == 2);
  }), "recover exactly the original two blocks after the rejected insertion");
  uint8_t value[4093];
  memset(value, 'a', 2045);
  checkDirect(fixture, *series, 0, {value, 2045});
  memset(value, 'b', 2045);
  checkDirect(fixture, *series, 1, {value, 2045});
  memset(value, 'c', sizeof(value));
  checkDirect(fixture, *series, 2, {value, sizeof(value)});
}

static void stringSeed(Fixture &fixture)
{
  auto series = fixture.openStrings<true>(1, "venue");
  require(series && fixture.appendColumn(*series, [](auto &writer) {
    return writer.write("XNAS") && writer.write("XNAS") &&
      writer.write("") && writer.write("ARCX");
  }), "seed standalone labels on the second shard");
}

static void checkStrings(Fixture &fixture, SymColumn &series, unsigned count, unsigned last)
{
  constexpr const char *expected[]{"XNAS", "XNAS", "", "ARCX", "XNAS", "XNYS"};
  enum { N = sizeof(expected)/sizeof(expected[0]) };
  ZuCSpan values[N];
  auto read = fixture.on<ReadResult>(series.shard(), [&series, &values](auto complete) {
    series.read(0, values, ZuMv(complete));
  });
  require(read.is<ReadRange>() && read.p<ReadRange>().filled == count &&
    read.p<ReadRange>().next == count, "reopen standalone label offsets");
  for (unsigned i = 0; i < count; ++i)
    require(values[i] == expected[i], "recover exact label or null");
  bool added = count == N;
  require(fixture.dictCount() == (added ? 3 : 2) &&
    fixture.entry(series, 0, "XNAS") && fixture.entry(series, 1, "ARCX") &&
    (!added || fixture.entry(series, 2, "XNYS")), "recover stable first-use codes");
  auto block = fixture.integerBlock(series.shard(), series.id(), 0);
  require(block.count == count && block.last == last,
    "resume the same partial block with the expected last code");
}

static void stringTooLarge(Fixture &fixture)
{
  require(!fixture.openStrings<true>(1, "venue") && fixture.seriesCount() == 1 &&
    fixture.dictCount() == 2, "reject existing series over the lowered byte limit");
}

static void stringResume(Fixture &fixture)
{
  auto series = fixture.openStrings(1, "venue");
  require(bool(series), "reopen standalone venues");
  checkStrings(fixture, *series, 4, 1);
  require(fixture.appendColumn(*series, [](auto &writer) {
    return writer.write("XNAS");
  }), "reuse an old label after restart");
  checkStrings(fixture, *series, 5, 0);
  require(fixture.appendColumn(*series, [](auto &writer) {
    return writer.write("XNYS");
  }), "append a new label after restart");
}

static void stringInspect(Fixture &fixture)
{
  auto series = fixture.openStrings(1, "venue");
  require(bool(series), "reopen resumed venues");
  checkStrings(fixture, *series, 6, 2);
}

static constexpr int128_t DuplicateKey = int128_t(1000000000000ULL) * 1000000000;
enum { FirstDuplicate = MaxBlkCount - 1, MixedSeedCount = MaxBlkCount + 1 };

// One full dictionary page plus one entry, then reuse both ends and include a null.
static TestString venue(Offset offset)
{
  if (offset == MaxBlkCount) return {};
  if (offset == MixedSeedCount) offset = IndexBlkSize;
  if (!offset || offset > IndexBlkSize) return ZuCSpan{"N\0Y", 3};
  TestString text;
  text << "V" << ZuBoxed(offset);
  return text;
}

static Mixed mixedTuple(Offset offset)
{
  int128_t key = 0;
  if (offset >= FirstDuplicate) key = DuplicateKey + (offset >= MixedSeedCount);
  return {
    key, ZuDecimal{ZuDecimal::Unscaled{int128_t(offset + 1)}},
    Epoch + ZuTime{0, int64_t(offset + 1)}, double(offset) + .5, venue(offset),
    !offset ? ZuTime{0} : offset & 1 ? ZuTime{-2, 750000000} : ZuTime{}, bool(offset & 1)
  };
}

static void mixedSeed(Fixture &fixture)
{
  auto schema = ZfSchema<Mixed>::instance();
  auto frame = create(fixture, MixedKey, schema);
  require(fixture.append(*frame, schema, [](auto append) {
    for (Offset i = 0; i < MixedSeedCount; ++i)
      if (!append(mixedTuple(i))) return false;
    return true;
  }), "seed mixed tuples across the integer block boundary");

  auto id = seriesID<ZdfDB::Column<IntDecoder>>(*frame, 0);
  auto first = fixture.integerBlock(frame->shard(), id, 0);
  auto second = fixture.integerBlock(frame->shard(), id, 1);
  require(first.offset == 0 && first.count == MaxBlkCount && first.last == DuplicateKey &&
    second.offset == MaxBlkCount && second.count == 1 && second.last == DuplicateKey,
    "duplicate integer key lies in two persisted blocks");
}

static void mixedTooLarge(Fixture &fixture)
{
  auto before = fixture.catalog(MixedKey);
  require(!fixture.open(MixedKey), "reject a second page beyond the new entry limit");
  auto after = fixture.catalog(MixedKey);
  require(fixture.dictCount() == IndexBlkSize + 1 && fixture.seriesCount() == 7 &&
    after.json == before.json && after.version == before.version && after.starts == before.starts,
    "failed dictionary load changed storage");
}

static void mixedResume(Fixture &fixture)
{
  auto frame = fixture.open(MixedKey);
  require(frameInfo(frame, V10, MixedSeedCount) && frame->epoch() == Epoch,
    "reopen catalog with both duplicate tuples");
  auto key = frame->column<ZdfDB::Column<IntDecoder>>(0);
  require(key && fixture.on<bool>(frame->shard(), [&key](auto complete) {
    key->locate(DuplicateKey, [complete](LocateResult result) {
      complete(result.is<Offset>() && result.p<Offset>() == FirstDuplicate);
    });
  }), "locate returns the first duplicate offset across integer blocks");

  unsigned caughtUp = 0;
  Offset next = FirstDuplicate;
  bool ok = true;
  ZmRef<FollowCtrl> follower;
  ZmFn<void(bool)> replayed;
  const ColIndex selection[]{0, 1, 2, 3, 4};
  bool replay = fixture.on<bool>(frame->shard(), [
    &frame, &selection, &follower, &caughtUp, &next, &ok, &replayed
  ](auto complete) {
    replayed = complete;
    follower = frame->followBy(0, DuplicateKey, selection, [&caughtUp, &next, &ok](
      FollowCtrl &, Offset offset, const ZfVTuple &tuple
    ) {
      const auto expected = mixedTuple(offset);
      auto fields = tuple.schema->fields;
      ok &= offset == next++ && caughtUp == unsigned(offset >= MixedSeedCount) &&
	fields.length() == 5 &&
	fields[0]->get.get<ZfFieldTC::Int128>(&tuple, 0) == expected.key &&
	fields[1]->get.get<ZfFieldTC::Decimal>(&tuple, 1) == expected.price &&
	fields[2]->get.get<ZfFieldTC::DateTime>(&tuple, 2) == expected.event &&
	fields[3]->get.get<ZfFieldTC::Float>(&tuple, 3) == expected.measurement &&
	fields[4]->get.get<ZfFieldTC::String>(&tuple, 4) == expected.venue;
    }, [&caughtUp, &next, &ok, &replayed] {
      ++caughtUp;
      auto done = ZuMv(replayed);
      if (done) done(ok && next == MixedSeedCount);
    }, [&replayed, &ok](ZeException event) {
      ZiLogEvent(ZuMv(event));
      ok = false;
      auto done = ZuMv(replayed);
      if (done) done(false);
    });
  });
  bool appended = replay && fixture.append(*frame, ZfSchema<Mixed>::instance(), [](auto append) {
    return append(mixedTuple(MixedSeedCount));
  });
  bool followed = fixture.on<bool>(frame->shard(), [
    &follower, &next, &caughtUp, &ok
  ](auto complete) {
    if (!follower) { complete(false); return; }
    follower->stop([complete, result = ok && next == MixedSeedCount + 1 && caughtUp == 1] {
      complete(result);
    });
  });
  require(replay && appended && followed, "replay both duplicates and deliver one live tuple");
}

static void mixedInspect(Fixture &fixture)
{
  auto frame = fixture.open(MixedKey);
  require(frameInfo(frame, V10, MixedSeedCount + 1), "reopen mixed frame with live tuple saved");
  auto factory = frame->factory();
  auto labels = frame->column<SymColumn>(4);
  require(labels && fixture.dictCount() == IndexBlkSize + 1 &&
    fixture.entry(*labels, 0, venue(0)) &&
    fixture.entry(*labels, IndexBlkSize, venue(IndexBlkSize)), "codes on both dictionary pages");
  require(fixture.read(*frame, factory, 0, MixedSeedCount + 1, [factory](
    Offset offset, const ZfVTuple &tuple
  ) {
    const auto expected = mixedTuple(offset);
    return factory->fields[0]->get.get<ZfFieldTC::Int128>(&tuple, 0) == expected.key &&
      factory->fields[1]->get.get<ZfFieldTC::Decimal>(&tuple, 1) == expected.price &&
      factory->fields[2]->get.get<ZfFieldTC::DateTime>(&tuple, 2) == expected.event &&
      factory->fields[3]->get.get<ZfFieldTC::Float>(&tuple, 3) == expected.measurement &&
      factory->fields[4]->get.get<ZfFieldTC::String>(&tuple, 4) == expected.venue &&
      factory->fields[5]->get.get<ZfFieldTC::Time>(&tuple, 5) == expected.elapsed &&
      factory->fields[6]->get.get<ZfFieldTC::Bool>(&tuple, 6) == expected.active;
  }), "project all mixed tuples through the restored runtime schema");
}

enum { InsertRank = FirstDuplicate, InsertedMeasurement = -123 };

static void mixedInsert(Fixture &fixture)
{
  auto frame = fixture.open(MixedKey);
  require(frameInfo(frame, V10, MixedSeedCount), "reopen mixed frame before inserting");
  auto vn = fixture.catalogVN(MixedKey);
  ZfVSchema *schema = ZfSchema<Mixed>::instance();
  bool acquired = false;
  require(fixture.on<bool>(frame->shard(), [frame, schema, &acquired](auto complete) {
    if (!frame->write(schema, [schema, complete, &acquired](ZmRef<TblWriter> writer) {
      acquired = true;
      auto tuple = mixedTuple(InsertRank);
      tuple.measurement = InsertedMeasurement;
      tuple.venue = "late";
      writer->insertAt(InsertRank, schema, &tuple, [writer, complete](LocateResult result) {
	auto ok = result.is<Offset>() && result.p<Offset>() == InsertRank + 1;
	writer->stop([complete, ok] { complete(ok); });
      });
    }, [complete, &acquired](Event event) {
      ZiLogEvent(ZuMv(event));
      if (!acquired) complete(false);
    })) complete(false);
  }), "insert a distinct tuple at the first duplicate and drain saves");
  require(vn >= 0 && fixture.catalogVN(MixedKey) == vn,
    "inserting without changing series starts must leave the catalog row untouched");
}

static void mixedInsertResume(Fixture &fixture)
{
  auto frame = fixture.open(MixedKey);
  require(frameInfo(frame, V10, MixedSeedCount + 1), "reopen the expanded frame");
  auto key = frame->column<ZdfDB::Column<IntDecoder>>(0);
  require(key && fixture.on<bool>(frame->shard(), [key](auto complete) {
    key->locate(DuplicateKey, [complete](LocateResult result) {
      complete(result.is<Offset>() && result.p<Offset>() == InsertRank);
    });
  }), "locate returns the inserted tuple offset before the old duplicates");
  auto schema = ZfSchema<Mixed>::instance();
  require(fixture.append(*frame, schema, [](auto append) {
    return append(mixedTuple(MixedSeedCount));
  }), "append after reopening an edited frame");
}

static void mixedInsertInspect(Fixture &fixture)
{
  auto frame = fixture.open(MixedKey);
  require(frameInfo(frame, V10, MixedSeedCount + 2), "reopen the edited and appended frame");
  auto labels = frame->column<SymColumn>(4);
  require(labels && fixture.dictCount() == IndexBlkSize + 2 &&
    fixture.entry(*labels, IndexBlkSize + 1, "late"), "late label gets the next unused code");
  require(fixture.read(*frame, ZfSchema<Mixed>::instance(), 0, MixedSeedCount + 2, [](
    Offset rank, const Mixed &tuple
  ) {
    auto expected = mixedTuple(rank - (rank > InsertRank));
    if (rank == InsertRank) {
      expected.measurement = InsertedMeasurement;
      expected.venue = "late";
    }
    return tuple.key == expected.key && tuple.price == expected.price &&
      tuple.event == expected.event && tuple.measurement == expected.measurement &&
      tuple.venue == expected.venue && tuple.elapsed == expected.elapsed &&
      tuple.active == expected.active;
  }), "read aligned historical, inserted, shifted and appended tuples across the split");
}

static void addVenue(Fixture &fixture)
{
  auto schema = ZfSchema<Quote>::instance();
  auto frame = fixture.open(QuotesKey, V11, schema, OpenMode::FindOnly);
  require(frameInfo(frame, V11, 100) && frame->start(2) == 100,
    "upgrade numeric history with a late string series");
  require(fixture.append(*frame, schema, [](auto append) {
    return append(Quote{timestamp(100), 100.5, "XNAS"});
  }), "append the first labelled quote");
}

static void purgeVenues(Fixture &fixture)
{
  auto frame = fixture.open(QuotesKey);
  require(frameInfo(frame, V11, 101) && frame->start(2) == 100 &&
    frame->colIndex("venue") == 2, "recover the logical start of the venue series");
  auto schema = ZfSchema<Quote>::instance();
  require(fixture.read(*frame, schema, 0, 101, [](Offset i, const Quote &tuple) {
    return tuple.event == timestamp(i) && tuple.price == double(i) + .5 &&
      tuple.venue == (i == 100 ? "XNAS" : "");
  }), "recover the null prefix and first label before appending");
  require(fixture.append(*frame, schema, [](auto append) {
    Quote quote{timestamp(101), 101.5, "ARCX"};
    for (Offset i = 1; i < RetainedOffset; ++i)
      if (!append(quote)) return false;
    return append(Quote{timestamp(102), 102.5, "XNAS"});
  }), "extend venue history beyond a complete index group");
  auto labels = frame->column<SymColumn>(2);
  require(labels && fixture.on<bool>(frame->shard(), [&labels](auto complete) {
    labels->seek(RetainedOffset, [&labels, complete](auto &ctrl, ZuCSpan value) {
      ctrl.purge();
      bool ok = value == "XNAS" && labels->firstOffset() == RetainedOffset;
      ctrl.stop([complete, ok] { complete(ok); });
      return false;
    }, [complete](Event) { complete(false); });
  }), "persist a purged venue head with a reference to the first code");
}

static void resumeVenues(Fixture &fixture)
{
  auto frame = fixture.open(QuotesKey);
  constexpr auto first = 100 + RetainedOffset;
  require(frameInfo(frame, V11, first + 1) && frame->start(2) == 100,
    "recover purged frame length and original series start");
  ZuCSpan labels[2];
  double prices[2];
  ReadCol inputs[]{{2, ZuSpan<ZuCSpan>{labels}}, {1, ZuSpan<double>{prices}}};
  auto read = fixture.on<TblReaderContext>(frame->shard(), [&frame, &inputs](auto complete) {
    frame->read(0, inputs, ZuMv(complete));
  });
  require(!read.error.type() && read.outRows == 1 &&
    read.next == first + 1 && prices[0] == 102.5 && labels[0] == "XNAS",
    "join starts at the purged label's logical offset");
  auto schema = ZfSchema<Quote>::instance();
  require(fixture.append(*frame, schema, [](auto append) {
    return append(Quote{timestamp(103), 103.5, "ARCX"});
  }) && fixture.dictCount() == 2, "reuse a label found only in purged history");
  require(fixture.read(*frame, schema, first, 2, [](Offset i, const Quote &tuple) {
    auto n = i - first + 102;
    return tuple.event == timestamp(n) && tuple.price == double(n) + .5 &&
      tuple.venue == (n == 102 ? "XNAS" : "ARCX");
  }), "read retained and newly appended quotes together");
}

static void constantSeed(Fixture &fixture)
{
  auto schema = ZfSchema<TableRow>::instance();
  TableRow tuple{"AAPL", "USD", ZuDecimal{"123.45"}};
  auto frame = fixture.open(
    ConstantKey, V10, schema, OpenMode::CreateIfMissing, OpenEpoch{}, &tuple);
  require(frame && frame->idField() && frame->constants(), "create native frame constants");
  require(fixture.append(*frame, schema, [&tuple](auto write) {
    return write(tuple) && write(tuple);
  }), "append tuples with equal prices");
}

static void constantInspect(Fixture &fixture)
{
  auto frame = fixture.open(ConstantKey);
  require(frameInfo(frame, V10, 2) && frame->columns().length() == 1 &&
    frame->idField() && frame->idField()->id == "symbol" && frame->constants(),
    "key-only reopen restores the native frame schema and constant values");
  auto currency = frame->schema()->lookup("currency");
  auto symbol = frame->schema()->lookup("symbol");
  require(symbol >= 0 && currency >= 0 &&
    frame->idField()->get.get<ZfFieldTC::String>(frame->constants(), symbol) == "AAPL" &&
    frame->schema()->fields[currency]->get.get<ZfFieldTC::String>(
      frame->constants(), currency) == "USD", "read persisted frame ID and currency");
  require(fixture.read(*frame, ZfSchema<TableRow>::instance(), 0, 2, [
    price = ZuDecimal{"123.45"}
  ](Offset, const TableRow &tuple) {
    return tuple.close == price;
  }), "equal prices remain series observations");
}

struct DirectSeed {
  uint64_t seq;
};
ZfStruct(, DirectSeed, (seq, (Series, Index, Delta), UInt64));

struct DirectTable {
  uint64_t	seq;
  ZuCSpan	venue;
  ZuCSpan	message;
  ZuBSpan	payload;
};
ZfStruct(, DirectTable,
  (seq,		(Series, Index, Delta),	UInt64),
  (venue,	(Series, Keys<1>),	String),
  (message,	(Series),		String),
  (payload,	(Series),		Bytes));

static const TableKey DirectPresent{"direct", "present"};
static const TableKey DirectNull{"direct", "null"};
static const TableKey DirectWide{"direct", "wide"};
static const TableKey DirectSplit{"direct", "split"};
static const TableKey DirectLegacy{"direct", "legacy"};

static uint64_t directSeedSize(const TableKey &key)
{
  if (key.name == DirectSplit.name) return 0;
  return key.name == DirectWide.name ? 4102 : 10;
}

static void directFrameSeed(Fixture &fixture)
{
  auto schema = ZfSchema<DirectSeed>::instance();
  auto extended = ZfSchema<DirectTable>::instance();
  for (const auto &key : {DirectPresent, DirectNull, DirectWide, DirectSplit}) {
    const auto start = directSeedSize(key);
    if (start) {
      auto frame = fixture.open(key, V10, schema, OpenMode::CreateIfMissing);
      require(frame && fixture.append(*frame, schema, [start](auto append) {
	for (uint64_t i = 0; i < start; ++i)
	  if (!append(DirectSeed{i * 2})) return false;
	return true;
      }), "seed a frame before adding direct columns");
    }
    auto frame = fixture.open(key, start ? V11 : V10, extended, OpenMode::CreateIfMissing);
    require(frame && fixture.append(*frame, extended, [start](auto append) {
      uint8_t full[2045]{};
      for (unsigned i = 0; i < 3; ++i) {
	full[1] = uint8_t(i + 1);
	if (!append(DirectTable{(start + i) * 2, "XNAS", {"A\0Z", 3}, full})) return false;
      }
      return true;
    }), "append framed bytes and direct strings");
  }
}

static void directFrameInsert(Fixture &fixture)
{
  auto schema = ZfSchema<DirectTable>::instance();
  for (const auto &key : {DirectPresent, DirectNull, DirectWide, DirectSplit}) {
    auto frame = fixture.open(key);
    require(bool(frame), "reopen the direct frame for an offline splice");
    const Offset rank = key.name == DirectSplit.name ? 1 : 6;
    const bool missing = key.name == DirectNull.name;
    bool acquired = false;
    const auto inserted = fixture.on<bool>(frame->shard(), [
      frame, schema, rank, missing, &acquired
    ](auto done) {
      if (!frame->write(schema, [schema, rank, missing, done, &acquired](ZmRef<TblWriter> writer) {
	acquired = true;
	uint8_t bytes[4093]{};
	bytes[0] = 0xff;
	char message[]{"fresh"};
	DirectTable tuple{
	  rank * 2 - 1, missing ? ZuCSpan{} : ZuCSpan{"XNAS"},
	  missing ? ZuCSpan{} : ZuCSpan{message, 5}, missing ? ZuBSpan{} : ZuBSpan{bytes}
	};
	writer->insertAt(rank, schema, &tuple, [done, writer, rank](LocateResult inserted) {
	  auto ok = inserted.is<Offset>() && inserted.p<Offset>() == rank + 1;
	  writer->stop([done, ok] { done(ok); });
	});
	bytes[0] = 0x11;
	message[0] = '?';
      }, [done, &acquired](Event event) {
	ZiLogEvent(ZuMv(event));
	if (!acquired) done(false);
      })) done(false);
    });
    require(inserted, "insert a full framed entry or leave an implicit null");
  }
}

static void directFrameInspect(Fixture &fixture)
{
  auto schema = ZfSchema<DirectTable>::instance();
  for (const auto &key : {DirectPresent, DirectNull, DirectWide, DirectSplit}) {
    const auto start = directSeedSize(key);
    auto frame = fixture.open(key);
    const Offset rank = key.name == DirectSplit.name ? 1 : 6;
    const bool missing = key.name == DirectNull.name;
    require(frameInfo(frame, start ? V11 : V10, start + 4), "reopen edited direct dataframe");
    require(frame->start(2) == (start ? (missing ? start + 1 : rank) : 0) &&
      frame->start(3) == frame->start(2), "reopen physical starts for text and bytes");
    const auto matches = fixture.read(*frame, schema, 0, start + 4, [
      start, rank, missing
    ](Offset offset, const DirectTable &value) {
      if (offset == rank) {
	if (value.seq != rank * 2 - 1) return false;
	if (missing) return !value.message.length() && !value.payload.length();
	return value.venue == "XNAS" && value.message == "fresh" &&
	  value.payload.length() == 4093 && value.payload[0] == 0xff;
      }
      auto old = offset - (offset > rank);
      if (value.seq != old * 2) return false;
      if (old < start)
	return !value.venue.length() && !value.message.length() && !value.payload.length();
      return value.venue == "XNAS" && value.message == ZuCSpan("A\0Z", 3) &&
	value.payload.length() == 2045 && !value.payload[0] &&
	value.payload[1] == old - start + 1;
    });
    require(matches, "read every aligned tuple after restart");
    require(fixture.append(*frame, schema, [start](auto append) {
      return append(DirectTable{(start + 3) * 2, "XNAS", {}, {}});
    }), "append to the edited frame after reopen");
  }
}

static void wideReplay(Fixture &fixture, bool seed)
{
  using zdftest::column;
  constexpr unsigned Rows = MaxBlkCount + 1;
  ZmRef<Zdf::Table> batch = new Zdf::Table;
  ZmRef<Zdf::Table> out = new Zdf::Table;
  batch->rows = Rows;
  for (auto width : {2U, 16U}) {
    TableKey key{"native", width == 2 ? "narrow" : "wide"};
    ZfFactory factory;
    batch->columns.clear();
    WriteColumn mapping[16];
    for (unsigned i = 0; i < width; ++i) {
      TableString name;
      name << "series" << ZuBoxed(i);
      auto props = ZfVFieldProp::Series();
      if (!i) props |= ZfVFieldProp::Index();
      auto code = !i ? ZfFieldTC::DateTime : i & 1 ? ZfFieldTC::Float : ZfFieldTC::Int32;
      require(factory.addField(factory.addType(code), name, props), "add native range field");
      mapping[i] = {i, i};
      if (!i) {
	auto slots = column<ZuDateTime>(*batch, Rows);
	for (unsigned j = 0; j < Rows; ++j) slots[j] = timestamp(j);
      } else if (i & 1) {
	auto slots = column<double>(*batch, Rows);
	for (unsigned j = 0; j < Rows; ++j) slots[j] = i + j * .125;
      } else {
	auto slots = column<int32_t>(*batch, Rows);
	for (unsigned j = 0; j < Rows; ++j) slots[j] = int32_t(i * 10000 + j);
      }
    }
    factory.finish();
    auto frame = seed ? create(fixture, key, &factory) : fixture.open(key);
    require(frameInfo(frame, V10, seed ? 0 : Rows), "open native range frame");
    require(fixture.on<bool>(frame->shard(), [
      frame, batch, &mapping, width, seed
    ](auto done) {
      if (!frame->write(*batch, {mapping, width}, [batch, done, seed](ZmRef<TblWriter> w) {
	if (!w->write(0, batch, 0, Rows, [w, done, seed](const TblWriteContext &ctx) {
	  bool ok = ctx.outRows == Rows && !ctx.error.type();
	  w->stop([w, ok, seed, done] {
	    auto n = seed ? Rows : 0;
	    done(ok && w->rowsSubmitted() == n && w->rowsCompleted() == n);
	  });
	})) done(false);
      }, [done](Event) { done(false); })) done(false);
    }), "native range append and covered replay");
    out->rows = 0;
    out->columns.clear();
    column<ZuDateTime>(*out, Rows);
    for (unsigned i = 1; i < width; ++i) {
      if (i & 1) column<double>(*out, Rows);
      else column<int32_t>(*out, Rows);
    }
    auto ctx = fixture.on<TblReaderContext>(frame->shard(), [frame, out](auto done) {
      frame->read(0, out, ZuMv(done));
    });
    require(!ctx.error.type() && ctx.outRows == Rows && out->rows == Rows,
      "native range read after rollover");
    for (unsigned i = 0; i < width; ++i) {
      auto &a = batch->columns[i]->data;
      auto &b = out->columns[i]->data;
      auto same = [&a, &b]<typename T>() {
	return a.p<ZuSpan<T>>() == b.p<ZuSpan<T>>();
      };
      require(!i ? same.operator ()<ZuDateTime>() :
	i & 1 ? same.operator ()<double>() : same.operator ()<int32_t>(),
	"native values after replay");
    }
  }
}

struct Replay {
  double	a;
  double	b;
  double	c;
  double	d;
};
ZfStruct(, Replay,
  (a,	(Series),	Float),
  (b,	(Series),	Float),
  (c,	(Series),	Float),
  (d,	(Series),	Float));

struct ReplayValues : public ZmHeap<ReplayValues>, public ZmPolymorph {
friend inline ZuStringT<"ZdfDB.Persistence.Replay"> ZmHeapID(ReplayValues *);

  double	data[4][10];
};

static void replaySeed(Fixture &fixture)
{
  auto frame = create(fixture, NativeKey, ZfSchema<Replay>::instance());
  constexpr unsigned ends[]{0, 5, 9, 10};
  for (unsigned i = 1; i < 4; ++i) {
    auto series = frame->column<ZdfDB::Column<FloatDecoder>>(i);
    require(series && fixture.on<bool>(frame->shard(), [
      series, i, n = ends[i]
    ](auto done) {
      if (!series->write([i, n, done](auto writer) {
	bool ok = true;
	for (unsigned j = 0; j < n; ++j) ok &= writer->write(i * 10 + j);
	writer->stop([done, ok] { done(ok); });
      }, [done](Event) { done(false); })) done(false);
    }), "persist the initial series prefix");
  }

  auto schema = ZfSchema<Original>::instance();
  frame = create(fixture, QuotesKey, schema);
  require(fixture.append(*frame, schema, [](auto append) {
    return append(Original{timestamp(1), 20.});
  }), "seed a complete row before interrupting an edit");
  bool acquired = false;
  require(fixture.on<bool>(frame->shard(), [frame, schema, &acquired](auto done) {
    if (!frame->write(schema, [frame, schema, done, &acquired](ZmRef<TblWriter> writer) {
      acquired = true;
      // Stop the second writer so the timestamp shifts before the edit fails.
      frame->column<ZdfDB::Column<FloatDecoder>>(1)->stopWriting([writer, schema, done] {
	Original tuple{timestamp(0), 10.};
	writer->insertAt(0, schema, &tuple, [writer, done](LocateResult result) {
	  writer->stop([done, failed = bool(result.type())] { done(failed); });
	});
      });
    }, [done, &acquired](Event) { if (!acquired) done(false); })) done(false);
  }), "interrupt a dataframe insertion after the timestamp shifts");
}

static void replayResume(Fixture &fixture, bool recovered)
{
  auto frame = fixture.open(NativeKey);
  require(frameInfo(frame, V10, 10), "reopen with the longest series as the frame end");
  if (!recovered)
    require(fixture.read(*frame, ZfSchema<Replay>::instance(), 0, 10, [](
      Offset i, const Replay &v
    ) {
      return ZuNull(v.a) && (i < 5 ? v.b == i + 10 : ZuNull(v.b)) &&
	(i < 9 ? v.c == i + 20 : ZuNull(v.c)) && v.d == i + 30;
    }), "read unequal series as a rectangle before replay");
  ZmRef<ReplayValues> values = new ReplayValues{};
  ZmRef<Zdf::Table> batch = new Zdf::Table;
  batch->rows = 10;
  auto column = [&values](unsigned i) {
    for (unsigned j = 0; j < 10; ++j) values->data[i][j] = i * 10 + j;
    return ZmRef<Zdf::VColumn>{new Zdf::Column<double>{values->data[i], values}};
  };
  batch->columns = {column(0), column(1), column(2), column(3)};
  for (unsigned pass = 0; pass < 2; ++pass) {
    require(fixture.on<bool>(frame->shard(), [frame, batch, pass, recovered](auto done) {
      Offset earliest = 10;
      for (const auto &info : frame->columns())
	if (info.end() < earliest) earliest = info.end();
      auto changed = 10 - earliest;
      if ((pass || recovered) && changed) { done(false); return; }
      const WriteColumn bindings[]{{0, 0}, {1, 1}, {2, 2}, {3, 3}};
      if (!frame->write(*batch, bindings, [batch, changed, done](ZmRef<TblWriter> writer) {
	if (!writer->write(0, batch, 0, 10, [
	  writer, changed, done
	](const TblWriteContext &ctx) {
	  auto ok = !ctx.error.type() && ctx.outRows == 10 &&
	    writer->rowsSubmitted() == changed && !writer->rowsCompleted();
	  writer->stop([writer, changed, done, ok] {
	    done(ok && writer->rowsSubmitted() == changed && writer->rowsCompleted() == changed);
	  });
	})) done(false);
      }, [done](Event) { done(false); })) done(false);
    }), "submit the same ten positions after reopening");
    require(frameInfo(frame, V10, 10) &&
      fixture.read(*frame, ZfSchema<Replay>::instance(), 0, 10, [](Offset i, const Replay &v) {
	return v.a == i && v.b == i + 10 && v.c == i + 20 && v.d == i + 30;
      }), "each replay fills only missing suffixes");
  }

  frame = fixture.open(QuotesKey);
  require(bool(frame), "reopen an interrupted insertion");
  // The repair guard belongs to the original open handle. After restart
  // these physical ends are indistinguishable from a short append.
  double prices[2]{};
  auto projection = fixture.on<TblReaderContext>(frame->shard(), [frame, &prices](auto done) {
    const ReadCol selection[]{{1, ZuSpan<double>{prices}}};
    frame->read(0, selection, ZuMv(done));
  });
  require(!projection.error.type() && projection.outRows == 2 && projection.next == 2 &&
    prices[0] == 20. && ZuNull(prices[1]), "read the short price series through the frame end");
  require(fixture.on<bool>(frame->shard(), [frame](auto done) {
    if (!frame->write(ZfSchema<Original>::instance(), [done](ZmRef<TblWriter> writer) {
      writer->stop([done] { done(false); });
    }, [done](Event) { done(true); })) done(false);
  }), "reject scalar writer acquisition with unequal series ends");
  require(fixture.on<bool>(frame->shard(), [frame](auto done) {
    done(frame->column<TimeColumn>(0)->count() == 2 &&
      frame->column<ZdfDB::Column<FloatDecoder>>(1)->count() == 1);
  }), "reading the implicit suffix preserves both physical ends");
}

struct LegacyTable {
  uint64_t	seq;
  ZuCSpan	venue;
  ZuCSpan	message;
  ZuBSpan	payload;
};
ZfStruct(, LegacyTable,
  (seq,		(Series, Index, Delta),	UInt64),
  (venue,	(Series),		String),
  (message,	(Series),		String),
  (payload,	(Series),		Bytes));

static void directLegacySeed(Fixture &fixture)
{
  auto schema = ZfSchema<DirectTable>::instance();
  auto frame = create(fixture, DirectLegacy, schema);
  require(fixture.append(*frame, schema, [](auto append) {
    return append(DirectTable{0, "XNAS", {}, {}});
  }), "seed a catalog backed by a symbol component");
  frame = {};
  auto record = fixture.catalog(DirectLegacy);
  auto json = schemaJSON(*ZfSchema<LegacyTable>::instance());
  require(fixture.stage(DirectLegacy, V10, json, ZuMv(record.starts), false),
    "restore the legacy unkeyed catalog shape");
}

static void directLegacyInspect(Fixture &fixture)
{
  auto original = fixture.catalog(DirectLegacy);
  require(!fixture.open(DirectLegacy), "reject legacy unkeyed text backed by a symbol");
  require(fixture.catalog(DirectLegacy).json == original.json,
    "preserve the catalog bytes after type mismatch");
}

static constexpr struct {
  const char	*name;
  void		(*fn)(Fixture &);
  const char	*settings = "";
} Phases[]{
  {"wide-seed", [](Fixture &f) { wideReplay(f, true); }},
  {"wide-replay", [](Fixture &f) { wideReplay(f, false); }},
  {"replay-seed", replaySeed},
  {"replay-resume", [](Fixture &f) { replayResume(f, false); }},
  {"replay-verify", [](Fixture &f) { replayResume(f, true); }},
  {"native-seed", nativeSeed},
  {"runtime-append", runtimeAppend},
  {"native-inspect", nativeInspect},
  {"quote-seed", seedQuotes},
  {"extend", extendQuotes},
  {"inspect-extension", inspectExtension},
  {"append-extension", appendExtension},
  {"stale-schema", staleSchema},
  {"patch", patchWrite},
  {"minimum", minimum},
  {"extend-again", extendAgain},
  {"major", major},
  {"reverse-patch-seed", reversePatchSeed},
  {"reverse-patch-open", reversePatch},
  {"unchanged-minor", unchangedMinor},
  {"follow", followExtension},
  {"cut-create", cutCreate},
  {"resume-create", resumeCreate},
  {"cut-populated", cutPopulated},
  {"resume-populated", resumePopulated},
  {"cut-extension", [](Fixture &f) { stageExtension(f, true); }},
  {"resume-extension", [](Fixture &f) { recoverExtension(f, true); }},
  {"cut-at-catalog", [](Fixture &f) { stageExtension(f, false); }},
  {"resume-at-catalog", [](Fixture &f) { recoverExtension(f, false); }},
  {"malformed", malformed},
  {"max-seed", maxSeed},
  {"max-inspect", maxInspect},
  {"zero-seed", zeroSeed},
  {"zero-inspect", zeroInspect},
  {"keys", catalogKeys},
  {"highest-float-seed", [](Fixture &f) { seriesMetadataSeed(f, true); }},
  {"highest-float-inspect", [](Fixture &f) { seriesMetadataInspect(f, true); }},
  {"highest-decimal-seed", [](Fixture &f) { seriesMetadataSeed(f, false); }},
  {"highest-decimal-inspect", [](Fixture &f) { seriesMetadataInspect(f, false); }},
  {"series-limit-seed", seriesLimitSeed},
  {"series-limit-allocate", seriesLimitAllocate},
  {"series-limit-inspect", seriesLimitInspect},
  {"integer-seed", integerSeed},
  {"integer-resume", integerResume},
  {"integer-inspect", integerInspect},
  {"string-seed", stringSeed},
  {"direct-lz4", [](Fixture &f) { directPhase(f, Compression::Lz4); }},
  {"direct-snappy", [](Fixture &f) { directPhase(f, Compression::Snappy); }},
  {"direct-zstd", [](Fixture &f) { directPhase(f, Compression::Zstd); }},
  {"direct-missing-lz4", directMissing},
  {"direct-inspect", directInspect},
  {"direct-wrong-lz4", directWrongLz4},
  {"direct-late-seed", directLateSeed},
  {"direct-late-read", directLateRead},
  {"direct-fault-seed", directFaultSeed},
  {"direct-fault-insert", directFaultInsert},
  {"direct-fault-inspect", directFaultInspect},
  {"string-too-large", stringTooLarge, "dictBytes: 7, "},
  {"string-resume", stringResume},
  {"string-inspect", stringInspect},
  {"mixed-seed", mixedSeed},
  {"mixed-too-large", mixedTooLarge, "dictEntries: 512, "},
  {"mixed-resume", mixedResume},
  {"mixed-inspect", mixedInspect},
  {"mixed-insert", mixedInsert},
  {"mixed-insert-resume", mixedInsertResume},
  {"mixed-insert-inspect", mixedInsertInspect},
  {"add-venue", addVenue},
  {"purge-venues", purgeVenues},
  {"resume-venues", resumeVenues},
  {"direct-frame-seed", directFrameSeed},
  {"direct-frame-insert", directFrameInsert},
  {"direct-frame-inspect", directFrameInspect},
  {"direct-legacy-seed", directLegacySeed},
  {"direct-legacy-inspect", directLegacyInspect},
  {"constant-seed", constantSeed},
  {"constant-inspect", constantInspect}
};

static int dispatch(ZuCSpan phase, ZuCSpan connect)
{
  ZiTest::init("ZdfPersistenceTest");
  ZiLog::start();
  ZuGuard stopLogger{[] { ZiLog::stop(); }};
  try {
    ZiTestDir missing;
    for (auto &entry : Phases)
      if (phase == entry.name) {
	Fixture fixture;
	Zi::Path libdir;
	if (phase.find("direct-") == 0) libdir = ZuCSpan{getenv("ZDF_LIBDIR")};
	if (phase == "direct-fault-insert")
	  libdir = ZuCSpan{getenv("ZDF_FAILING_CODEC_DIR")};
	bool wrong = phase == "direct-wrong-lz4";
	if (wrong || phase == "direct-missing-lz4") {
	  require(missing.init("missing-lz4") == Zi::OK, "create alternate plugin directory");
#ifdef _WIN32
	  constexpr char Lz4[] = "Zcomp_lz4.dll", Snappy[] = "Zcomp_snappy.dll";
	  constexpr char Zstd[] = "Zcomp_zstd.dll";
#else
	  constexpr char Lz4[] = "libZcomp_lz4.so", Snappy[] = "libZcomp_snappy.so";
	  constexpr char Zstd[] = "libZcomp_zstd.so";
#endif
	  require(ZiFile::copy(ZiFile::append(libdir, Snappy),
	    ZiFile::append(missing.path(), wrong ? Lz4 : Snappy)) == Zi::OK,
	    "copy Snappy plugin into alternate directory");
	  require(ZiFile::copy(ZiFile::append(libdir, Zstd),
	    ZiFile::append(missing.path(), Zstd)) == Zi::OK,
	    "copy Zstd plugin into alternate directory");
	  libdir = missing.path();
	}
	fixture.start(connect, entry.settings, ZuMv(libdir));
	entry.fn(fixture);
	require(fixture.stop(), "fixture shutdown");
	return 0;
      }
    require(false, "unknown phase");
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  }
  return 1;
}

static bool runChild(const char *exec, const char *const *args)
{
#ifdef _WIN32
  return _spawnv(_P_WAIT, exec, args) == 0;
#else
  auto pid = fork();
  if (pid < 0) return false;
  if (!pid) {
    execv(exec, const_cast<char *const *>(args));
    _exit(127);
  }
  int status = 0;
  pid_t result;
  do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
  return result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

static bool runPhase(const char *exec, const char *phase, const char *connect)
{
  const char *args[]{exec, "--phase", phase, connect, nullptr};
  return runChild(exec, args);
}

static void storageWrite(Fixture &fixture, ZuCSpan workload, Compression::T compression)
{
  bool large = workload == "long";
  unsigned values = large ? 256 : 8192;
  auto series = openDirect<StrColumn, true>(fixture, 0, "storage", compression);
  require(bool(series), "create storage measurement series");
  require(fixture.appendColumn(*series, [large, values, workload](auto &writer) {
    if (large) {
      char text[DirectMaxLength];
      memset(text, 'A', sizeof(text));
      for (unsigned i = 0; i < values; ++i)
	if (!writer.write(ZuCSpan{text, sizeof(text)})) return false;
      return true;
    }
    for (unsigned i = 0; i < values; ++i) {
      if (workload == "distinct") {
	char text[4];
	unsigned n = 1000 + i;
	for (unsigned digit = 4; digit; --digit) {
	  text[digit - 1] = char('0' + (n % 10));
	  n /= 10;
	}
	if (!writer.write(ZuCSpan{text, sizeof(text)})) return false;
      } else if (!writer.write(workload == "alternate" && (i & 1) ? "ARCX" : "XNAS")) {
	return false;
      }
    }
    return true;
  }), "write and drain the storage workload");

  auto shard = series->shard();
  auto id = series->id();
  auto blocks = fixture.on<BlkOffset>(shard, [&series](auto complete) {
    complete(series->blkCount());
  });
  auto expectedTag = large ? compression : Compression::Raw;
  unsigned used = 0, next = 0;
  for (BlkOffset block = 0; block < blocks; ++block) {
    auto header = fixture.on<DB::BlkBytes>(shard, [&fixture, shard, id, block](auto complete) {
      fixture.store().blkBytesTbl()->find<0>(shard, ZuFwdTuple(id, block),
	[complete](auto row) { complete(row ? *row->ptr() : DB::BlkBytes{}); });
    });
    require(header.seriesID == id && header.blkOffset == block &&
      header.offset == next && header.count, "measure contiguous byte-index headers");
    auto buf = fixture.on<DB::BlkDataBuf>(shard, [&fixture, shard, id, block](auto complete) {
      fixture.store().blkDataTbl()->find<0>(shard, ZuFwdTuple(id, block), [complete](auto row) {
	complete(row ? row->ptr()->buf : DB::BlkDataBuf{});
      });
    });
    require(bool(buf), "load matching byte-block payload");
    StrDecoder decoder{buf.data(), buf.data() + buf.length()};
    for (unsigned i = 0; i < header.count; ++i) {
      DirectEntry entry;
      require(decoder.read(entry) && entry.tag == expectedTag, "measure the stored tag");
      auto length = entry.payload.length();
      bool validLength = large && expectedTag ? (length && length < DirectMaxLength) :
	length == (large ? DirectMaxLength : 4);
      require(validLength, "measure stored value length");
    }
    require(decoder.pos() == decoder.end(), "measure exactly the used bytes of the block");
    next += header.count;
    used += unsigned(buf.length());
  }
  require(next == values && !fixture.dictCount(), "measure all values without dictionary rows");
  if (!large) require(used == 57344 && blocks == 15, "four-byte framing size and block count");
  ZiLOG(Info, "ZdfPersistenceTest", ([workload, compression, blocks, used](auto &s) {
    s << workload << ' ' << Compression::name(compression) << ": used bytes " << used
      << ", blocks " << blocks;
  }));
}

static int dispatchStorage(ZuCSpan workload, ZuCSpan policy, ZuCSpan connect)
{
  ZiTest::init("ZdfPersistenceTest");
  ZiLog::start();
  ZuGuard stopLogger{[] { ZiLog::stop(); }};
  try {
    auto compression = Compression::lookup(policy);
    Fixture fixture;
    fixture.start(connect, {}, Zi::Path{getenv("ZDF_LIBDIR")});
    if (workload != "empty") storageWrite(fixture, workload, compression);
    require(fixture.stop(), "storage fixture closed");
    return 0;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
    return 1;
  }
}

static Zi::Offset storageSize(const char *exec, const char *workload, const char *policy)
{
  ZiTestDir directory;
  if (directory.init("direct-storage") != Zi::OK) return -1;
  auto path = ZiFile::append(directory.path(), "data.sqlite");
  TestString connect{path};
  const char *args[]{exec, "--storage", workload, policy, connect.data(), nullptr};
  if (!runChild(exec, args)) return -1;
  // The child drained Zdb and closed the last SQLite connection.
  ZiFile file{path, ZiFile::GC | ZiFile::ReadOnly};
  return file ? file.size() : -1;
}

static void storage(const char *exec)
{
  ZuTestScopeRT(storage);
  auto baseline = storageSize(exec, "empty", "Raw");
  log_("initialized SQLite bytes: ", baseline);
  ZuCheckRT(baseline > 0);
  if (baseline <= 0) return;
  constexpr const char *workloads[]{"repeated", "alternate", "distinct", "long"};
  constexpr const char *policies[]{"Raw", "Lz4", "Snappy", "Zstd"};
  unsigned n = ZuCSpan{getenv("ZDF_LIBDIR")} ? Compression::N : 1;
  for (unsigned i = 0; i < n; ++i) {
    for (auto workload : workloads) {
      auto bytes = storageSize(exec, workload, policies[i]);
      log_(workload, ' ', policies[i], " SQLite bytes: ", bytes, ", growth: ", bytes - baseline);
      ZuCheckRT(bytes >= baseline);
    }
  }
}

template <unsigned N>
static void scenario(
  const char *exec, const char *name, const char *const (&phases)[N])
{
  ZuTestScopeRT(scenario);
  ZiTestDir directory;
  const auto created = directory.init(name) == Zi::OK;
  ZuCheckRT(created, log_(name));
  if (!created) return;
  TestString connect{ZiFile::append(directory.path(), "data.sqlite")};
  for (auto phase : phases) {
    bool ok = runPhase(exec, phase, connect.data());
    ZuCheckRT(ok, log_(phase));
    if (!ok) return;
  }
}

int main(int argc, char **argv)
{
  if (argc == 4 && ZuCSpan{argv[1]} == "--phase") return dispatch(argv[2], argv[3]);
  if (argc == 5 && ZuCSpan{argv[1]} == "--storage")
    return dispatchStorage(argv[2], argv[3], argv[4]);
  ZiTest::init("ZdfPersistenceTest");
  parse(argc, argv);
  ZuTestMain();
  const char *const wide[]{"wide-seed", "wide-replay"};
  const char *const replay[]{"replay-seed", "replay-resume", "replay-verify"};
  const char *const native[]{"native-seed", "runtime-append", "native-inspect"};
  const char *const upgrades[]{
    "quote-seed", "extend", "inspect-extension", "append-extension",
    "stale-schema", "patch", "minimum", "extend-again", "major"
  };
  const char *const patches[]{"reverse-patch-seed", "reverse-patch-open", "unchanged-minor"};
  const char *const live[]{"quote-seed", "extend", "append-extension", "follow"};
  const char *const cutCreation[]{"cut-create", "resume-create"};
  const char *const cutPopulated[]{"cut-populated", "resume-populated"};
  const char *const cutUpgrade[]{"quote-seed", "cut-extension", "resume-extension"};
  const char *const cutAtCatalog[]{"quote-seed", "cut-at-catalog", "resume-at-catalog"};
  const char *const malformedCatalog[]{"native-seed", "malformed"};
  const char *const packedMax[]{"max-seed", "max-inspect"};
  const char *const packedZero[]{"zero-seed", "zero-inspect"};
  const char *const keys[]{"keys"};
  const char *const highestFloat[]{"highest-float-seed", "highest-float-inspect"};
  const char *const highestDecimal[]{"highest-decimal-seed", "highest-decimal-inspect"};
  const char *const seriesLimit[]{
    "series-limit-seed", "series-limit-allocate", "series-limit-inspect"
  };
  const char *const integers[]{"integer-seed", "integer-resume", "integer-inspect"};
  const char *const strings[]{
    "string-seed", "string-too-large", "string-resume", "string-inspect"
  };
  const char *const direct[]{
    "direct-lz4", "direct-snappy", "direct-zstd", "direct-missing-lz4", "direct-inspect",
    "direct-wrong-lz4", "direct-late-seed", "direct-late-read"
  };
  const char *const directFailure[]{
    "direct-fault-seed", "direct-fault-insert", "direct-fault-inspect"
  };
  const char *const mixed[]{"mixed-seed", "mixed-too-large", "mixed-resume", "mixed-inspect"};
  const char *const venues[]{"quote-seed", "add-venue", "purge-venues", "resume-venues"};
  const char *const inserted[]{
    "mixed-seed", "mixed-insert", "mixed-insert-resume", "mixed-insert-inspect"
  };
  const char *const directFrames[]{
    "direct-frame-seed", "direct-frame-insert", "direct-frame-inspect"
  };
  const char *const directLegacy[]{"direct-legacy-seed", "direct-legacy-inspect"};
  const char *const constants[]{"constant-seed", "constant-inspect"};
  ZuTestCall(scenario, argv[0], "wide", wide);
  ZuTestCall(scenario, argv[0], "replay", replay);
  ZuTestCall(scenario, argv[0], "native", native);
  ZuTestCall(scenario, argv[0], "upgrade", upgrades);
  ZuTestCall(scenario, argv[0], "patch", patches);
  ZuTestCall(scenario, argv[0], "follow", live);
  ZuTestCall(scenario, argv[0], "cut-create", cutCreation);
  ZuTestCall(scenario, argv[0], "cut-populated", cutPopulated);
  ZuTestCall(scenario, argv[0], "cut-upgrade", cutUpgrade);
  ZuTestCall(scenario, argv[0], "cut-at-catalog", cutAtCatalog);
  ZuTestCall(scenario, argv[0], "malformed", malformedCatalog);
  ZuTestCall(scenario, argv[0], "packed-max", packedMax);
  ZuTestCall(scenario, argv[0], "packed-zero", packedZero);
  ZuTestCall(scenario, argv[0], "keys", keys);
  ZuTestCall(scenario, argv[0], "highest-float", highestFloat);
  ZuTestCall(scenario, argv[0], "highest-decimal", highestDecimal);
  ZuTestCall(scenario, argv[0], "series-limit", seriesLimit);
  ZuTestCall(scenario, argv[0], "integers", integers);
  ZuTestCall(scenario, argv[0], "strings", strings);
  if (ZuCSpan{getenv("ZDF_LIBDIR")})
    ZuTestCall(scenario, argv[0], "direct", direct);
  if (ZuCSpan{getenv("ZDF_FAILING_CODEC_DIR")})
    ZuTestCall(scenario, argv[0], "direct-fault", directFailure);
  ZuTestCall(storage, argv[0]);
  ZuTestCall(scenario, argv[0], "mixed", mixed);
  ZuTestCall(scenario, argv[0], "venues", venues);
  ZuTestCall(scenario, argv[0], "inserted", inserted);
  ZuTestCall(scenario, argv[0], "direct-frames", directFrames);
  ZuTestCall(scenario, argv[0], "direct-legacy", directLegacy);
  ZuTestCall(scenario, argv[0], "constants", constants);
}

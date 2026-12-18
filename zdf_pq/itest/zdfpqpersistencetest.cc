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

#include <limits.h>
#include <stdlib.h>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmTime.hh>

#include <zof/ZtArray.hh>

#include <zof/ZiDir.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>
#include "../../zi/test/ZiTest.hh"

#include <zof/ZdfStore.hh>
#include <zof/ZdfPq.hh>

using namespace ZuTestUtil;
using namespace Zdf;
using FrameRef = ZmRef<DataFrame>;
namespace PqCompression = ZdfPq::Compression;

struct Config {
  ZfCf::Union<>	mx;
  ZfCf::Union<>	zdb;
};
ZfStruct(, (Config, Cf),
  (mx,	(Ctor<0>),	UDT),
  (zdb,	(Ctor<1>),	UDT));

struct Native {
  ZtString<>	symbol;
  ZtString<>	currency;
  ZuDateTime	timestamp;
  int128_t	tradeCount;
  double	price;
  ZuDecimal	close;
};
ZfStruct(, Native,
  (symbol,	(Ctor<0>, Keys<0>),				String),
  (currency,	(Ctor<1>),					String),
  (timestamp,	(Ctor<2>, Series, Index),			DateTime),
  (tradeCount,	(Ctor<3>, Series, Name<"trade_count">),		Int128),
  (price,	(Ctor<4>, Series),				Float),
  (close,	(Ctor<5>, Series),				Decimal));

struct Bare {
  ZtString<>	symbol;
  ZuDateTime	timestamp;
  int128_t	tradeCount;
  double	price;
  ZuDecimal	close;
};
ZfStruct(, Bare,
  (symbol,	(Ctor<0>, Keys<0>),				String),
  (timestamp,	(Ctor<1>, Series, Index),			DateTime),
  (tradeCount,	(Ctor<2>, Series, Name<"trade_count">),		Int128),
  (price,	(Ctor<3>, Series),				Float),
  (close,	(Ctor<4>, Series),				Decimal));

struct Wide {
  ZtString<>	symbol;
  ZuDateTime	timestamp;
  int128_t	value;
  uint128_t	size;
};
ZfStruct(, Wide,
  (symbol,	(Ctor<0>, Keys<0>),		String),
  (timestamp,	(Ctor<1>, Series, Index),	DateTime),
  (value,	(Ctor<2>, Series),		Int128),
  (size,	(Ctor<3>, Series),		UInt128));

struct Boundary {
  ZtString<>	symbol;
  int128_t	fixed;
  ZuDateTime	timestamp;
  int32_t	tradeCount;
  double	price;
  ZuDecimal	close;
};
ZfStruct(, Boundary,
  (symbol,	(Ctor<0>, Keys<0>),			String),
  (fixed,	(Ctor<1>),				Int128),
  (timestamp,	(Ctor<2>, Series, Index),		DateTime),
  (tradeCount,	(Ctor<3>, Series, Name<"trade_count">),	Int32),
  (price,	(Ctor<4>, Series),			Float),
  (close,	(Ctor<5>, Series),			Decimal));

static const ZuDateTime Epoch{2020, 1, 1};
static constexpr ZuSemVer Version{1, 0, 0};

enum { CodecRows = 2049, Omitted = -1 };

struct CodecCase {
  const char		*file;
  const char		*ns;
  PqCompression::T	codec;
};

static constexpr CodecCase Cases[]{
  {"default.pq", "default", Omitted},
  {"raw.pq", "raw", PqCompression::Raw},
  {"zstd.pq", "zstd", PqCompression::Zstd},
  {"snappy.pq", "snappy", PqCompression::Snappy},
  {"lz4.pq", "lz4", PqCompression::Lz4}
};

static void require(bool ok, const char *message)
{
  if (!ok) throw ZeEXCEPT(Error, "ZdfPqTest", ([message](auto &s) { s << message; }));
}

template <typename... T, typename Fn>
static auto wait(Fn start)
{
  return ZmBlock<T...>{}([&start](auto done) {
    start([done](T... result) {
      auto wake = done;
      wake(ZuMv(result)...);
    });
  });
}

class Session {
  class DB : public ZmHeap<DB>, public Zdb {
  friend inline ZuStringT<"ZdfPqTest.DB"> ZmHeapID(DB *);
  public:
    explicit DB(Session *s) : session{s} { }
    Session *session;
  };

public:
  Store &store() { return m_store; }

  void start(ZuCSpan connect) {
    ZuCSpan module = getenv("ZDB_MODULE");
    require(bool(module), "missing SQLite module");
    ZmRef<ZfCf::Defines> defines = new ZfCf::Defines{};
    defines->add(ZfCf::DefKey{"MODULE"}, ZfCf::DefVal{module});
    defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{connect});
    auto parsed = ZfCf::scan(
      "threads: [df],"
      "zdb: {thread: zdb, shards: 1, hostID: self, hosts: {self: {standalone: true}},"
      "      store: {thread: store, replicated: true, module: ${MODULE},"
      "              connect: ${CONNECT}}, tables: {}},"
      "mx: {nThreads: 5, rxThread: rx, txThread: tx, threads: {"
      "  1: {name: rx, isolated: true}, 2: {name: tx, isolated: true},"
      "  3: {name: zdb, isolated: true}, 4: {name: store, isolated: true},"
      "  5: {name: df, isolated: true}}}", {}, ZuMv(defines));
    auto *cf = parsed.p<1>().ptr();
    require(bool(cf), "invalid SQLite fixture configuration");
    auto config = ZfCf::handler<Config>(cf).ctor();
    m_mx = new ZiMultiplex{ZiMxParams_load("mx", config.mx.p<const ZfCf::AnyNode *>())};
    ZdbCf dbCf{config.zdb.p<const ZfCf::AnyNode *>()};
    auto limits = Store::dbCf(cf, dbCf);
    m_db = new DB{this};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->session->m_active.post(); },
      .downFn = [](Zdb *db, bool failed) {
	auto &session = *static_cast<DB *>(db)->session;
	session.m_store.close();
	if (failed) session.m_failed = 1;
	session.m_active.post();
      }
    }, {});
    m_store.init(m_db, limits, Zi::Path{getenv("ZDF_LIBDIR")});
    m_inited = true;
    require((m_mxStarted = m_mx->start()), "multiplexer start");
    require((m_dbStarted = m_db->start()), "database start");
    m_active.wait();
    require(!m_failed && wait<bool>([this](auto done) {
      m_store.run(0, [this, done] { m_store.open(done); });
    }), "store open");
  }

  bool stop() {
    bool ok = true;
    if (m_dbStarted) {
      m_dbStarted = false;
      ok = m_db->stop();
    }
    if (m_inited) {
      m_inited = false;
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

  ~Session() { stop(); }

private:
  ZuPtr<ZiMultiplex>	m_mx;
  ZmRef<Zdb>		m_db;
  Store			m_store;
  ZmSemaphore		m_active;
  ZmAtomic<unsigned>	m_failed{0};
  bool			m_inited = false;
  bool			m_mxStarted = false;
  bool			m_dbStarted = false;
};

template <typename Row>
static void pairRow(Row &row, unsigned i)
{
  if (!i) return;
  row.timestamp += ZuTime{0, 1};
  row.tradeCount = ZuCmp<int128_t>::null();
  row.price = ZuCmp<double>::null();
  row.close = {};
}

static void wideRow(Wide &row, unsigned i)
{
  row.timestamp = Epoch + ZuTime{0, i};
  switch (i % 3) {
    case 0: row.value = INT64_MIN; row.size = UINT64_MAX; break;
    case 1: row.value = int128_t(INT64_MAX) + 1; row.size = ZuCmp<uint128_t>::null(); break;
    case 2: row.value = -INT64_MAX; row.size = UINT64_MAX - 1; break;
  }
}

static void boundaryRow(Native &row, unsigned i)
{
  row.timestamp = ZuDateTime{INT64_MAX/1000000000, int(INT64_MAX % 1000000000) + (i == 1024)};
  row.tradeCount = i ? 7 : int128_t(INT32_MAX) + 1;
  row.price = i & 1 ? 0. : -0.;
  row.close = ZuDecimal{"1.25"};
}

static void codecRow(Native &row, unsigned i)
{
  row.timestamp = Epoch + ZuTime{0, i};
  row.tradeCount = int64_t(uint64_t(i + 1) * 0x9e3779b97f4a7c15ULL);
  row.price = i & 1 ? ZuCmp<double>::null() : i & 2 ? double(i) : -0.;
  row.close = {};
}

template <typename Row>
static void seed(
  Store &store, const FrameKey &key, Row row,
  unsigned count = 2, void (*prepare)(Row &, unsigned) = pairRow<Row>,
  Boundary *boundary = nullptr)
{
  auto schema = ZfSchema<Row>::instance();
  auto frame = wait<FrameRef>([&store, &key, schema, &row, boundary](auto opened) {
    if (boundary)
      store.openDF(key, Version, ZfSchema<Boundary>::instance(),
	OpenMode::CreateIfMissing, Epoch, boundary, opened);
    else store.openDF(key, Version, schema, OpenMode::CreateIfMissing, Epoch, &row, opened);
  });
  require(bool(frame), "create native frame");
  bool acquired = false;
  require(wait<bool>([frame, schema, &row, count, prepare, &acquired](auto done) {
    auto ready = [schema, &row, count, prepare, &acquired, done](ZmRef<DFWriter> writer) {
      acquired = true;
      bool ok = true;
      for (unsigned i = 0; ok && i < count; ++i) {
	prepare(row, i);
	ok = writer->write(schema, &row);
      }
      writer->stop([writer, done, ok] { done(ok && !writer->failed()); });
    };
    frame->run([frame, schema, ready, &acquired, done] {
      if (!frame->write(schema, ready, [&acquired, done](Event event) {
	ZiLogEvent(ZuMv(event));
	if (!acquired) done(false);
      })) done(false);
    });
  }), "write native frame");
}

static void save(
  Store &store, const FrameKey &key, const Zi::Path &path,
  Offset expected, PqCompression::T codec = Omitted,
  ExportMode::T mode = ExportMode::Clamp, Offset adjustments = 0)
{
  auto [result, elapsed] = wait<DFIOContext, uint64_t>([
    &store, &key, &path, codec, mode
  ](auto done) {
    if (codec == Omitted) {
      ZdfPq::save(path, store, key, mode, [done](DFIOContext r) { done(ZuMv(r), 0); });
      return;
    }
    ZdfPq::save(path, store, key, mode, [done, start = Zm::monotonicNS()](DFIOContext r) {
      done(ZuMv(r), Zm::monotonicNS() - start);
    }, codec);
  });
  if (result.error.type()) throw ZuMv(result.error.p<1>());
  require(result.inRows == expected && result.outRows == expected &&
    result.overflows == adjustments && !result.underflows && !result.roundings,
    "Parquet save counts");
  if (codec != Omitted) {
    auto size = ZiStat{path}.size();
    require(size > 0, "missing Parquet output");
    log_(PqCompression::name(codec), " save ", expected, " rows, ", elapsed, " ns, ", size,
      " bytes");
  }
}

static auto snapshot(const Zi::Path &path)
{
  ZiFile file{path, ZiFile::ReadOnly | ZiFile::GC};
  auto size = file.size();
  require(size > 0 && size <= INT_MAX, "invalid fixture size");
  ZtBArray<ZtArrayHeapID<"ZdfPqTest.Snapshot">> bytes;
  bytes.length(size);
  require(file.read(bytes.data(), size) == size, "read Parquet fixture");
  return bytes;
}

static void preserved(const Zi::Path &path, ZuBSpan before)
{
  require(snapshot(path) == before, "save failure changed the previous output");
  ZiDir dir;
  require(dir.open(ZiFile::dirname(path)) == Zi::OK, "open fixture directory");
  Zi::Path name;
  while (dir.read(name) == Zi::OK)
    require(name.length() < 8 || memcmp(name.data(), ".zdf-pq-", 8), "temporary file leaked");
}

static void rejectSave(
  Store &store, const FrameKey &key, const Zi::Path &path,
  ZmAtomic<unsigned> &calls, ExportMode::T mode, PqCompression::T codec, Offset rows = 0)
{
  auto before = snapshot(path);
  unsigned expected = calls + 1;
  require(wait<bool>([&store, &key, &path, &calls, expected, mode, codec, rows](auto done) {
    ZdfPq::save(path, store, key, mode, [
      &store, shard = store.shard(key), &calls, expected, rows, done
    ](DFIOContext result) {
      if (++calls != expected) return;
      bool ok = store.invoked(shard) && result.error.type() && result.outRows == rows &&
	result.inRows == (rows ? CodecRows : 0);
      if (ok && rows) {
	auto message = ZeString{} << result.error.p<ZeException>();
	auto reason = rows == CodecRows ? "injected publication failure" :
	  "injected dictionary data page failure";
	ok = ZuCSpan{message}.find(ZuCSpan{reason}) >= 0;
      }
      done(ok);
    }, codec);
  }), "expected save error on the frame shard");
  preserved(path, before);
}

#ifdef Zdf_TEST
static void saveAcrossEdit(Store &store, const Zi::Path &path)
{
  FrameKey key{"native", "EDIT"};
  Native row{"EDIT", "USD", Epoch, 0, 0., {}};
  constexpr unsigned count = ReadBatch::Size<<1;
  seed(store, key, row, count, codecRow);
  auto before = snapshot(path);
  bool acquired = false, inserted = false;
  // @z{push; disable: escaping_callback_borrow}
  auto result = wait<DFIOContext>([
    &store, &key, &path, &row, &acquired, &inserted
  ](auto done) {
    ZdfPq::Test::saveAcrossEdit(path, store, key, [
      &row, &acquired, &inserted
    ](DataFrame &frame, ZdfPq::Test::ResumeFn resume) {
      auto schema = ZfSchema<Native>::instance();
      if (!frame.write(schema, [
	schema, &row, &acquired, &inserted, resume
      ](ZmRef<DFWriter> writer) {
	acquired = true;
	writer->insertAt(0, schema, &row, [
	  writer, &inserted, resume
	](LocateResult result) {
	  inserted = !result.type();
	  writer->stop([writer, resume] { resume(); });
	});
      }, [&acquired, resume](Event) { if (!acquired) resume(); })) resume();
    }, done);
  });
  // @z{pop}
  require(inserted && result.error.type() && result.inRows == count &&
    result.outRows == ReadBatch::Size, "export crossed an insertion");
  auto message = ZeString{} << result.error.p<ZeException>();
  require(ZuCSpan{message}.find("frame range changed during export") >= 0,
    "missing export range error");
  preserved(path, before);
}
#endif

static void load(
  Store &store, Zi::Path path, const char *ns, bool constant,
  Offset expected, const char *field = nullptr)
{
  ZdfPq::LoadOptions options;
  options.nameSpace = ns;
  options.version = Version;
  options.id = "symbol";
  options.time = "timestamp";
  if (constant) options.constants.push("currency");
  auto result = wait<ZdfPq::LoadReport>([
    &store, path = ZuMv(path), options = ZuMv(options)
  ](auto done) mutable {
    ZdfPq::load(ZuMv(path), store, ZuMv(options), done);
  });
  if (!field && result.issue.event) throw ZuMv(result.issue.event);
  require(bool(result.issue.event) == bool(field), "Parquet load status");
  require(bool(result.io.error.type()) == bool(field) && result.io.outRows == expected &&
    (field || result.io.inRows == expected), "load context");
  require(result.rowsSubmitted == expected && result.rowsCompleted == expected,
    "Parquet load count");
  if (field)
    require(result.issue.group == 0 && result.issue.row == 0 &&
      result.issue.field == field && result.issue.key.name == "AAPL",
      "Parquet failure position");
}

static void checkCount(Store &store, FrameKey key, Offset expected)
{
  auto count = wait<Offset>([&store, key = ZuMv(key)](auto done) mutable {
    store.openDF(ZuMv(key), [done](FrameRef frame) {
      done(frame ? frame->count() : MaxOffset);
    });
  });
  require(count == expected, "reopened row count");
}

static void checkWide(Store &store, const char *ns, bool clamp)
{
  for (unsigned n : {3U, 1026U}) {
    unsigned seen = 0;
    require(wait<bool>([&store, ns, n, clamp, &seen](auto done) {
      store.openDF({ns, n == 3 ? "OVER" : "REPEAT"}, [done, n, clamp, &seen](FrameRef frame) {
	if (!frame || frame->count() != n) { done(false); return; }
	auto factory = frame->factory();
	int value = factory->lookup("value"), size = factory->lookup("size");
	if (value < 0 || size < 0 ||
	    factory->fields[value]->type->code != ZfFieldTC::Int64 ||
	    factory->fields[size]->type->code != ZfFieldTC::UInt64) { done(false); return; }
	frame->read(0, n, [
	  factory, value, size, clamp, &seen
	](Offset i, const ZfVTuple &row) {
	  int64_t a = i % 3 == 1 ? INT64_MAX : -INT64_MAX;
	  uint64_t b = i % 3 == 1 ? UINT64_MAX : UINT64_MAX - 1;
	  if (!clamp && i % 3 != 2) { a = INT64_MIN; b = UINT64_MAX; }
	  if (i == seen && factory->fields[value]->get.get<ZfFieldTC::Int64>(&row, value) == a &&
	      factory->fields[size]->get.get<ZfFieldTC::UInt64>(&row, size) == b) ++seen;
	}, [done, n, &seen](const DFReaderContext &result) {
	  done(!result.error.type() && result.outRows == n && result.next == n && seen == n);
	});
      });
    }), "reopened export mode values");
  }
}

static void checkCodec(Store &store, const char *ns)
{
  using namespace ZfFieldTC;
  unsigned seen = 0;
  Native expected{};
  require(wait<bool>([&store, ns, &seen, &expected](auto done) {
    store.openDF({ns, "CODEC"}, [&seen, &expected, done](FrameRef frame) {
      if (!frame || frame->count() != CodecRows) { done(false); return; }
      auto factory = frame->factory();
      auto slot = [factory](ZuCSpan name, unsigned type) {
	int i = factory->lookup(name);
	return i >= 0 && factory->fields[i]->type->code == type ? i : -1;
      };
      int symbol = slot("symbol", String), currency = slot("currency", String);
      int time = slot("timestamp", DateTime), count = slot("trade_count", Int64);
      int price = slot("price", Float), close = slot("close", Decimal);
      auto constants = frame->constants();
      if (!constants || symbol < 0 || currency < 0 || time < 0 || count < 0 ||
	  price < 0 || close < 0 || frame->idField() != factory->fields[symbol] ||
	  factory->fields[symbol]->get.get<String>(constants, symbol) != "CODEC" ||
	  factory->fields[currency]->get.get<String>(constants, currency) != "USD") {
	done(false);
	return;
      }
      frame->read(0, CodecRows, [
	factory, time, count, price, close, &seen, &expected
      ](Offset index, const ZfVTuple &row) {
	if (index != seen) return;
	codecRow(expected, seen);
	auto value = factory->fields[price]->get.get<Float>(&row, price);
	if (factory->fields[time]->get.get<DateTime>(&row, time) == expected.timestamp &&
	    factory->fields[count]->get.get<Int64>(&row, count) == expected.tradeCount &&
	    !*factory->fields[close]->get.get<Decimal>(&row, close) &&
	    (ZuNull(expected.price) ? ZuNull(value) :
	      ZuPun<double, uint64_t>(value).out == ZuPun<double, uint64_t>(expected.price).out))
	  ++seen;
      }, [done, &seen](const DFReaderContext &result) {
	done(!result.error.type() && result.next == result.outRows &&
	  result.outRows == CodecRows &&
	  seen == CodecRows);
      });
    });
  }), "reopened codec fixture schema, values or nulls");
}

static void checkAAPL(Store &store)
{
  using namespace ZfFieldTC;
  auto hash = uint64_t(14695981039346656037ULL);
  auto checksum = wait<uint64_t>([&store, &hash](auto done) {
    store.openDF({"fixture", "AAPL"}, [&hash, done](FrameRef frame) {
      if (!frame || frame->count() != 846) { done(0); return; }
      const auto factory = frame->factory();
      const int time = factory->lookup("timestamp");
      const int count = factory->lookup("trade_count");
      const int prices[]{
	factory->lookup("open"), factory->lookup("high"), factory->lookup("low"),
	factory->lookup("close"), factory->lookup("volume")
      };
      if (time < 0 || count < 0 || factory->fields[time]->type->code != DateTime ||
	  factory->fields[count]->type->code != Int64) { done(0); return; }
      for (auto slot : prices)
	if (slot < 0 || factory->fields[slot]->type->code != Decimal) { done(0); return; }
      // One bounded native scan. Both callbacks live on the same shard.
      frame->read(0, 846, [factory, time, count, prices, &hash](
	Offset, const ZfVTuple &row
      ) {
	auto mix = [&hash](uint64_t word) { hash = (hash ^ word) * 1099511628211ULL; };
	auto event = factory->fields[time]->get.get<DateTime>(&row, time);
	mix(uint64_t(event.as_time_t()) * 1000000000 + event.nsec());
	for (auto slot : prices) {
	  auto price = factory->fields[slot]->get.get<Decimal>(&row, slot);
	  auto bits = uint128_t(price.value);
	  mix(uint64_t(bits));
	  mix(uint64_t(bits>>64));
	}
	mix(uint64_t(factory->fields[count]->get.get<Int64>(&row, count)));
      }, [frame, &hash, done](const DFReaderContext &result) {
	done(!result.error.type() && result.next == result.outRows &&
	  result.outRows == 846 ? hash : 0);
      });
    });
  });
  // Word-wise checksum of every DuckDB-sorted timestamp, scale-18 mantissa
  // and signed count from the hash-pinned input file.
  require(checksum == 0xa8e7160ce01ce639ULL, "pinned AAPL native values");
}

static Zi::Path path(ZuCSpan root, const char *leaf)
{
  return Zi::Path{ZtString<>{root} << '/' << leaf};
}

static int dispatch(ZuCSpan phase, ZuCSpan root)
{
  ZiTest::init("ZdfPqPersistenceTest");
  ZiLog::start();
  ZuGuard stopLog{[] { ZiLog::stop(); }};
  try {
    ZmAtomic<unsigned> invalidCalls{0};
    Session session;
    session.start(ZtString<>{root} << "/frames.sqlite");
    auto &store = session.store();
    if (phase == "seed-native") {
      const ZuDecimal close{"123.45"};
      seed(store, {"native", "AAPL"}, Native{"AAPL", "USD", Epoch, 7, -0., close});
      seed(store, {"native", "MSFT"}, Bare{"MSFT", Epoch, 7, -0., close});
      seed(store, {"native", "OVER"},
	Wide{"OVER", {}, 0, 0}, 3, wideRow);
      seed(store, {"native", "REPEAT"},
	Wide{"REPEAT", {}, 0, 0}, 1026, wideRow);
      Boundary boundary{"LIMIT", INT64_MIN, {}, 0, 0., {}};
      seed(store, {"native", "LIMIT"}, Native{}, 1025, boundaryRow, &boundary);
      seed(store, {"native", "CODEC"}, Native{"CODEC", "USD", {}, 0, 0., {}},
	CodecRows, codecRow);
    } else if (phase == "save-native") {
      save(store, {"native", "AAPL"}, path(root, "native-aapl.pq"), 2);
      auto output = path(root, "native-msft.pq");
      save(store, {"native", "MSFT"}, output, 2);
      for (auto mode : {ExportMode::Clamp, ExportMode::Null}) {
	bool clamp = mode == ExportMode::Clamp;
	save(store, {"native", "LIMIT"}, path(root, clamp ? "low.pq" : "empty.pq"),
	  1025, PqCompression::Raw, mode, 1027);
	save(store, {"native", "OVER"}, path(root, clamp ? "clamp.pq" : "null.pq"),
	  3, PqCompression::Raw, mode, 3);
	save(store, {"native", "REPEAT"}, path(root, clamp ? "many.pq" : "none.pq"),
	  1026, PqCompression::Raw, mode, 1026);
      }
      const FrameKey key{"native", "CODEC"};
      for (const auto &test : Cases)
	save(store, key, path(root, test.file), CodecRows, test.codec);
      auto previous = path(root, Cases[0].file);
      rejectSave(store, key, previous, invalidCalls, ExportMode::Clamp, PqCompression::N);
      rejectSave(store, key, previous, invalidCalls, ExportMode::N, PqCompression::Raw);
#ifdef Zdf_TEST
      ZdfPq::Test::exportProbe(ZdfPq::Test::FailPublish);
      rejectSave(store, key, previous, invalidCalls, ExportMode::Null, PqCompression::Raw,
	CodecRows);
      ZdfPq::Test::exportProbe(ZdfPq::Test::FailDataPage);
      rejectSave(store, key, previous, invalidCalls, ExportMode::Clamp, PqCompression::Raw,
	1024);
      ZdfPq::Test::exportProbe(ZdfPq::Test::PlainOnly);
      for (const auto &test : Cases)
	if (test.codec != Omitted)
	  save(store, key, path(root, "plain.pq"), CodecRows, test.codec);
      ZdfPq::Test::exportProbe(ZdfPq::Test::Normal);
      saveAcrossEdit(store, previous);
#endif
    } else if (phase == "reload-native") {
      load(store, path(root, "clamp.pq"), "clamp", false, 3);
      load(store, path(root, "null.pq"), "null", false, 3);
      load(store, path(root, "many.pq"), "clamp", false, 1026);
      load(store, path(root, "none.pq"), "null", false, 1026);
      load(store, path(root, "native-aapl.pq"), "reload", true, 2);
      load(store, path(root, "native-msft.pq"), "reload", false, 2);
      for (const auto &test : Cases)
	load(store, path(root, test.file), test.ns, true, CodecRows);
    } else if (phase == "check-native") {
      checkWide(store, "clamp", true);
      checkWide(store, "null", false);
      checkCount(store, {"reload", "AAPL"}, 2);
      checkCount(store, {"reload", "MSFT"}, 2);
      for (const auto &test : Cases) checkCodec(store, test.ns);
    } else if (phase == "load-aapl") {
      load(store, Zi::Path{getenv("ZDF_PQ_AAPL")}, "fixture", false, 846);
    } else if (phase == "save-aapl") {
      checkAAPL(store);
      save(store, {"fixture", "AAPL"}, path(root, "aapl.pq"), 846);
    } else if (phase == "load-mixed") {
      load(store, path(root, "numeric.pq"), "numeric", true, 4);
      load(store, path(root, "base.pq"), "mixed", true, 4);
      load(store, path(root, "late.pq"), "mixed", true, 5);
      load(store, path(root, "bad.pq"), "mixed", true, 0, "timestamp");
      load(store, path(root, "conflict.pq"), "mixed", true, 0, "currency");
    } else if (phase == "save-mixed") {
      save(store, {"numeric", "AAPL"}, path(root, "numeric-aapl.pq"), 2);
      save(store, {"numeric", "MSFT"}, path(root, "numeric-msft.pq"), 2);
      save(store, {"mixed", "AAPL"}, path(root, "mixed-aapl.pq"), 6);
      save(store, {"mixed", "MSFT"}, path(root, "mixed-msft.pq"), 3);
    } else {
      require(false, "unknown test phase");
    }
    require(session.stop(), "store shutdown");
    if (phase == "save-native") {
#ifdef Zdf_TEST
      require(invalidCalls == 4, "save error callback count");
#else
      require(invalidCalls == 2, "save error callback count");
#endif
    }
    return 0;
  } catch (const ZeException &error) {
    ZiLogEvent(error);
  }
  return 1;
}

template <typename... Args>
static bool spawn(const char *exec, const Args &...args_)
{
  const char *argv[]{exec, args_..., nullptr};
#ifdef _WIN32
  return _spawnv(_P_WAIT, exec, argv) == 0;
#else
  auto pid = fork();
  if (pid < 0) return false;
  if (!pid) {
    execv(exec, const_cast<char *const *>(argv));
    _exit(127);
  }
  int status = 0;
  pid_t result;
  do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
  return result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

static auto tempDir(const char *scenario)
{
  return ZtString<>{} << "fixture-" << ZuBoxed(Zm::getPID()) << '-' << scenario;
}

static void native(const char *self, const char *peer)
{
  ZuTestScopeRT(native);
  auto dir = tempDir("native");
  Zi::Path directory{dir};
  bool created = ZiFile::mkdir(directory) == Zi::OK;
  ZuCheckRT(created);
  if (!created) return;
  ZuGuard rm{[&directory] { ZiFile::removeTree(directory); }};
  const char *const phases[] = {"seed-native", "save-native", "reload-native", "check-native"};
  for (auto phase : phases) {
    bool passed = spawn(self, "--phase", phase, dir.data());
    ZuCheckRT(passed, log_(phase));
    if (!passed) return;
  }
  if (peer) {
    ZtString<> aapl = ZtString<>{dir} << "/native-aapl.pq";
    ZtString<> msft = ZtString<>{dir} << "/native-msft.pq";
    for (auto file : {"low.pq", "empty.pq"}) {
      ZtString<> output = ZtString<>{dir} << '/' << file;
      ZuCheckRT(spawn(peer, "verify-boundary", output.data(), file), log_(file));
    }
    for (auto file : {"clamp.pq", "null.pq", "many.pq", "none.pq"}) {
      ZtString<> output = ZtString<>{dir} << '/' << file;
      ZuCheckRT(spawn(peer, "verify-wide", output.data(), file), log_(file));
    }
    ZuCheckRT(spawn(peer, "verify-native", aapl.data(), msft.data()));
    for (const auto &test : Cases) {
      ZtString<> file = ZtString<>{dir} << '/' << test.file;
      auto codec = test.codec == Omitted ? PqCompression::Snappy : test.codec;
      ZtString<> name{PqCompression::name(codec)};
      ZuCheckRT(spawn(peer, "verify-codec", file.data(), name.data()), log_(test.file));
    }
  }
}

static void aapl(const char *self, const char *peer, const char *fixture)
{
  ZuTestScopeRT(aapl);
  auto dir = tempDir("aapl");
  Zi::Path directory{dir};
  bool created = ZiFile::mkdir(directory) == Zi::OK;
  ZuCheckRT(created);
  if (!created) return;
  ZuGuard rm{[&directory] { ZiFile::removeTree(directory); }};
  bool loaded = spawn(self, "--phase", "load-aapl", dir.data());
  ZuCheckRT(loaded);
  if (!loaded) return;
  bool saved = spawn(self, "--phase", "save-aapl", dir.data());
  ZuCheckRT(saved);
  if (peer && saved) {
    ZtString<> output = ZtString<>{dir} << "/aapl.pq";
    ZuCheckRT(spawn(peer, "verify-aapl", fixture, output.data()));
  }
}

static void mixed(const char *self, const char *peer)
{
  ZuTestScopeRT(mixed);
  auto dir = tempDir("mixed");
  Zi::Path directory{dir};
  bool created = ZiFile::mkdir(directory) == Zi::OK;
  ZuCheckRT(created);
  if (!created) return;
  ZuGuard rm{[&directory] { ZiFile::removeTree(directory); }};
  const char *const kinds[]{"base", "numeric", "late", "bad", "conflict"};
  for (auto kind : kinds) {
    ZtString<> file = ZtString<>{dir} << '/' << kind << ".pq";
    bool made = spawn(peer, "write", kind, file.data());
    ZuCheckRT(made, log_(kind));
    if (!made) return;
  }
  bool loaded = spawn(self, "--phase", "load-mixed", dir.data());
  ZuCheckRT(loaded);
  if (!loaded) return;
  bool saved = spawn(self, "--phase", "save-mixed", dir.data());
  ZuCheckRT(saved);
  if (saved) {
    ZtString<> aapl = ZtString<>{dir} << "/mixed-aapl.pq";
    ZtString<> msft = ZtString<>{dir} << "/mixed-msft.pq";
    ZtString<> first = ZtString<>{dir} << "/numeric-aapl.pq";
    ZtString<> second = ZtString<>{dir} << "/numeric-msft.pq";
    ZuCheckRT(spawn(peer, "verify-numeric", first.data(), second.data()));
    ZuCheckRT(spawn(peer, "verify-mixed", aapl.data(), msft.data()));
  }
}

static void roundTrip(const char *self)
{
  ZuTestScopeRT(roundTrip);
  auto peer = getenv("ZDF_PQ_PEER");
  auto fixture = getenv("ZDF_PQ_AAPL");
  ZuTestCallRT(native, self, peer);
  if (peer) ZuTestCallRT(mixed, self, peer);
  if (fixture) ZuTestCallRT(aapl, self, peer, fixture);
}

int main(int argc, char **argv)
{
  if (argc == 4 && ZuCSpan{argv[1]} == "--phase") return dispatch(argv[2], argv[3]);
  ZiTest::init("ZdfPqPersistenceTest");
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(roundTrip, argv[0]);
}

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

#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>
#include "../../zi/test/ZiTest.hh"

#include <zof/ZdfStore.hh>
#include <zof/ZdfPq.hh>

using namespace ZuTestUtil;
using namespace Zdf;
using FrameRef = ZmRef<DataFrame>;
namespace Compression = ZdfPq::Compression;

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
  ZuTime	timestamp;
  int128_t	tradeCount;
  double	price;
  ZuDecimal	close;
};
ZfStruct(, Native,
  (symbol,	(Ctor<0>, Keys<0>),				String),
  (currency,	(Ctor<1>),					String),
  (timestamp,	(Ctor<2>, Series, Index),			Time),
  (tradeCount,	(Ctor<3>, Series, Name<"trade_count">),		Int128),
  (price,	(Ctor<4>, Series),				Float),
  (close,	(Ctor<5>, Series),				Decimal));

struct Bare {
  ZtString<>	symbol;
  ZuTime	timestamp;
  int128_t	tradeCount;
  double	price;
  ZuDecimal	close;
};
ZfStruct(, Bare,
  (symbol,	(Ctor<0>, Keys<0>),				String),
  (timestamp,	(Ctor<1>, Series, Index),			Time),
  (tradeCount,	(Ctor<2>, Series, Name<"trade_count">),		Int128),
  (price,	(Ctor<3>, Series),				Float),
  (close,	(Ctor<4>, Series),				Decimal));

static const ZuTime Epoch{"2020/01/01"};
static constexpr ZuSemVer Version{1, 0, 0};

enum { CodecRows = 2049, Omitted = -1 };

struct CodecCase {
  const char		*file;
  const char		*ns;
  Compression::T	codec;
};

static constexpr CodecCase Cases[]{
  {"default.pq", "default", Omitted},
  {"raw.pq", "raw", Compression::Raw},
  {"zstd.pq", "zstd", Compression::Zstd},
  {"snappy.pq", "snappy", Compression::Snappy}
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
    m_store.init(m_db, limits);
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
  unsigned count = 2, void (*prepare)(Row &, unsigned) = pairRow<Row>)
{
  auto schema = ZfSchema<Row>::instance();
  auto frame = wait<FrameRef>([&store, &key, schema, &row](auto opened) {
    store.openDF(key, Version, schema, OpenMode::CreateIfMissing, Epoch, &row, opened);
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
      auto bound = frame->bind(static_cast<ZfVSchema *>(schema));
      if (!bound || !bound->write({}, ready, [&acquired, done](Event event) {
	ZiLogEvent(ZuMv(event));
	if (!acquired) done(false);
      })) done(false);
    });
  }), "write native frame");
}

static void save(
  Store &store, const FrameKey &key, const Zi::Path &path,
  Offset expected, bool reject = false, Compression::T codec = Omitted)
{
  auto [result, elapsed] = wait<ZdfPq::SaveResult, uint64_t>([
    &store, &key, &path, codec
  ](auto done) {
    if (codec == Omitted) {
      ZdfPq::save(path, store, key, [done](ZdfPq::SaveResult r) { done(ZuMv(r), 0); });
      return;
    }
    ZdfPq::save(path, store, key, [done, start = Zm::monotonicNS()](ZdfPq::SaveResult r) {
      done(ZuMv(r), Zm::monotonicNS() - start);
    }, codec);
  });
  if (reject) {
    require(result.is<Event>(), "wide integer export was accepted");
    return;
  }
  if (result.is<Event>()) throw ZuMv(result.p<Event>());
  require(result.template p<Offset>() == expected, "Parquet save count");
  if (codec != Omitted) {
    auto size = ZiStat{path}.size();
    require(size > 0, "missing Parquet output");
    log_(Compression::name(codec), " save ", expected, " rows, ", elapsed, " ns, ", size,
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

static void rejectCodec(
  Store &store, const FrameKey &key, const Zi::Path &path,
  ZmAtomic<unsigned> &calls)
{
  auto before = snapshot(path);
  require(wait<bool>([&store, &key, &path, &calls](auto done) {
    ZdfPq::save(path, store, key, [
      &store, shard = store.shard(key), &calls, done
    ](ZdfPq::SaveResult result) {
      if (++calls == 1) done(store.invoked(shard) && result.is<Event>());
    }, Compression::N);
  }), "expected invalid compression error on the frame shard");
  require(snapshot(path) == before, "invalid compression changed the previous output");
}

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
      int time = slot("timestamp", Time), count = slot("trade_count", Int128);
      int price = slot("price", Float), close = slot("close", Decimal);
      auto constants = frame->constants();
      if (!constants || symbol < 0 || currency < 0 || time < 0 || count < 0 ||
	  price < 0 || close < 0 || frame->idField() != factory->fields[symbol] ||
	  factory->fields[symbol]->get.get<String>(constants, symbol) != "CODEC" ||
	  factory->fields[currency]->get.get<String>(constants, currency) != "USD") {
	done(false);
	return;
      }
      auto scan = frame->bind(factory);
      if (!scan) { done(false); return; }
      scan.read(0, CodecRows, [
	factory, time, count, price, close, &seen, &expected
      ](Offset index, const ZfVTuple &row) {
	if (index != seen) return;
	codecRow(expected, seen);
	auto value = factory->fields[price]->get.get<Float>(&row, price);
	if (factory->fields[time]->get.get<Time>(&row, time) == expected.timestamp &&
	    factory->fields[count]->get.get<Int128>(&row, count) == expected.tradeCount &&
	    !*factory->fields[close]->get.get<Decimal>(&row, close) &&
	    (ZuNull(expected.price) ? ZuNull(value) :
	      ZuPun<double, uint64_t>(value).out == ZuPun<double, uint64_t>(expected.price).out))
	  ++seen;
      }, [done, &seen](ReadResult result) {
	done(result.is<ReadRange>() && result.p<ReadRange>().filled == CodecRows &&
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
      if (time < 0 || count < 0 || factory->fields[time]->type->code != Time ||
	  factory->fields[count]->type->code != Int128) { done(0); return; }
      for (auto slot : prices)
	if (slot < 0 || factory->fields[slot]->type->code != Decimal) { done(0); return; }
      // One bounded native scan. Both callbacks live on the same shard.
      auto scan = frame->bind(factory);
      if (!scan) { done(0); return; }
      scan.read(0, 846, [factory, time, count, prices, &hash](
	Offset, const ZfVTuple &row
      ) {
	auto mix = [&hash](uint64_t word) { hash = (hash ^ word) * 1099511628211ULL; };
	auto event = factory->fields[time]->get.get<Time>(&row, time);
	mix(uint64_t(event.sec()) * 1000000000 + event.nsec());
	for (auto slot : prices) {
	  auto price = factory->fields[slot]->get.get<Decimal>(&row, slot);
	  auto bits = uint128_t(price.value);
	  mix(uint64_t(bits));
	  mix(uint64_t(bits>>64));
	}
	mix(uint64_t(factory->fields[count]->get.get<Int128>(&row, count)));
      }, [frame, &hash, done](ReadResult result) {
	done(result.is<ReadRange>() && result.p<ReadRange>().filled == 846 ? hash : 0);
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
	Bare{"OVER", Epoch, int128_t(INT64_MAX) + 1, 0., close});
      seed(store, {"native", "CODEC"}, Native{"CODEC", "USD", {}, 0, 0., {}},
	CodecRows, codecRow);
    } else if (phase == "save-native") {
      save(store, {"native", "AAPL"}, path(root, "native-aapl.pq"), 2);
      auto output = path(root, "native-msft.pq");
      save(store, {"native", "MSFT"}, output, 2);
      save(store, {"native", "OVER"}, output, 0, true);
      const FrameKey key{"native", "CODEC"};
      for (const auto &test : Cases)
	save(store, key, path(root, test.file), CodecRows, false, test.codec);
      rejectCodec(store, key, path(root, Cases[0].file), invalidCalls);
    } else if (phase == "reload-native") {
      load(store, path(root, "native-aapl.pq"), "reload", true, 2);
      load(store, path(root, "native-msft.pq"), "reload", false, 2);
      for (const auto &test : Cases)
	load(store, path(root, test.file), test.ns, true, CodecRows);
    } else if (phase == "check-native") {
      checkCount(store, {"reload", "AAPL"}, 2);
      checkCount(store, {"reload", "MSFT"}, 2);
      for (const auto &test : Cases) checkCodec(store, test.ns);
    } else if (phase == "load-aapl") {
      load(store, Zi::Path{getenv("ZDF_PQ_AAPL")}, "fixture", false, 846);
    } else if (phase == "save-aapl") {
      checkAAPL(store);
      save(store, {"fixture", "AAPL"}, path(root, "aapl.pq"), 846);
    } else if (phase == "load-mixed") {
      load(store, path(root, "base.pq"), "mixed", true, 4);
      load(store, path(root, "late.pq"), "mixed", true, 5);
      load(store, path(root, "bad.pq"), "mixed", true, 0, "timestamp");
      load(store, path(root, "conflict.pq"), "mixed", true, 0, "currency");
    } else if (phase == "save-mixed") {
      save(store, {"mixed", "AAPL"}, path(root, "mixed-aapl.pq"), 6);
      save(store, {"mixed", "MSFT"}, path(root, "mixed-msft.pq"), 3);
    } else {
      require(false, "unknown test phase");
    }
    require(session.stop(), "store shutdown");
    if (phase == "save-native") require(invalidCalls == 1, "invalid codec callback count");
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
    ZuCheckRT(spawn(peer, "verify-native", aapl.data(), msft.data()));
    for (const auto &test : Cases) {
      ZtString<> file = ZtString<>{dir} << '/' << test.file;
      auto codec = test.codec == Omitted ? Compression::Snappy : test.codec;
      ZtString<> name{Compression::name(codec)};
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
  const char *const kinds[]{"base", "late", "bad", "conflict"};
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

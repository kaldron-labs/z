//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/Zu_ntoa.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZtcHash.hh>
#include <zof/ZtcHeap.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/ZdbMsg.hh>
#include <zof/ZdfDBStore.hh>

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

struct Frame {
  int64_t	value;
};
ZfStruct(, Frame, (value, (Series), Int64));

struct Pair {
  int64_t	value;
  int64_t	other = 0;
};
ZfStruct(, Pair, (value, (Series), Int64), (other, (Series), Int64));

struct DecimalTable {
  ZuDecimal	value;
};
ZfStruct(, DecimalTable, (value, (Series), Decimal));

struct Fault {
  enum {
    None, Startup, Catalog, IntIndex, DecimalIndex, FirstPayload, BlockWrite,
    Measure, DictScan, DictWrite, ByteIndex, DirectMeasure, SaveIDs
  };
};

// Observe the shard's submissions after local commit. Each sample uses a
// fresh store with one series. Charge the nested FlatBuffer, excluding the
// replication envelope. The compression samples never rewrite a block.
struct DictWrites {
  enum { Blocks = 16 };
  int128_t		last[Blocks]{};
  unsigned		count[Blocks]{};
  ZdfDB::ColID		id = 0;
  unsigned		period = 0;
  unsigned		entries = 0;
  unsigned		text = 0;
  unsigned		bytes = 0;
  unsigned		codes = 0;
  unsigned		values = 0;
  unsigned		payloads = 0;
  bool			ordered = true;

  bool known(int128_t code) const {
    return code == ZuCmp<int128_t>::null() || (code >= 0 && code < entries);
  }

  void record(const Zdb_::IOBuf *buf) {
    using namespace Zdb_;
    auto record = record_(msg_(buf->hdr()));
    auto data = record.get<Msg::ZfField(Record, data)>();
    auto table = record.get<Msg::ZfField(Record, table)>();
    bytes += data.length();
    if (table == "zdf.series") {
      id = Zfb::view<ZdfDB::DB::Column>(data).get<ZdfDB::DB::ZfField(Column, id)>();
    } else if (table == "zdf.dict") {
      auto row = Zfb::view<ZdfDB::DB::Dict>(data);
      ordered &= row.get<ZdfDB::DB::ZfField(Dict, seriesID)>() == id &&
	row.get<ZdfDB::DB::ZfField(Dict, code)>() == entries;
      ++entries;
      text += row.get<ZdfDB::DB::ZfField(Dict, text)>().length();
    } else if (table == "zdf.blk_int") {
      auto row = Zfb::view<ZdfDB::DB::BlkInt>(data);
      auto block = row.get<ZdfDB::DB::ZfField(BlkInt, blkOffset)>();
      if (block >= Blocks) { ordered = false; return; }
      count[block] = row.get<ZdfDB::DB::ZfField(BlkInt, count)>();
      last[block] = row.get<ZdfDB::DB::ZfField(BlkInt, last)>();
      ordered &= row.get<ZdfDB::DB::ZfField(BlkInt, seriesID)>() == id && known(last[block]);
    } else if (table == "zdf.blk_data") {
      auto row = Zfb::view<ZdfDB::DB::BlkData>(data);
      auto block = row.get<ZdfDB::DB::ZfField(BlkData, blkOffset)>();
      if (block >= Blocks) { ordered = false; return; }
      ordered &= row.get<ZdfDB::DB::ZfField(BlkData, seriesID)>() == id;
      auto payload = row.get<ZdfDB::DB::ZfField(BlkData, buf)>();
      ++payloads;
      codes += payload.length();
      ZdfDB::IntDecoder decoder{payload.data(), payload.data() + payload.length()};
      int128_t code = 0;
      while (decoder.read(code)) {
	ordered &= known(code);
	if (period) ordered &= code == (values + decoder.offset() - 1) % period;
      }
      values += decoder.offset();
      ordered &= count[block] && decoder.offset() == count[block] && code == last[block];
      count[block] = 0;
    }
  }
};

struct DirectWrites {
  static constexpr unsigned Values = 8192, Blocks = 15;

  struct Block {
    ZdfDB::ColID	id = 0;
    ZdfDB::ColID	payloadID = 0;
    Zdf::Offset		offset = 0;
    unsigned		count = 0;
    unsigned		filled = 0;
    unsigned		used = 0;
    unsigned		indexBytes = 0;
    unsigned		payloadBytes = 0;
  };

  Block			blocks[Blocks];
  ZdfDB::ColID		id = 0;
  unsigned		seriesBytes = 0;
  unsigned		period = 0;
  unsigned		dictRows = 0;
  bool			valid = true;

  static auto expected(unsigned period, unsigned i) {
    ZuCArray<Zu_ulen<unsigned>() + 1> label;
    if (period <= 2) label = i % period ? "ARCX" : "XNAS";
    else label << ZuBoxed(1000 + i);
    return label;
  }

  void record(const Zdb_::IOBuf *buf) {
    using namespace Zdb_;
    using namespace ZdfDB;
    auto record = record_(msg_(buf->hdr()));
    auto table = record.get<Msg::ZfField(Record, table)>();
    auto data = record.get<Msg::ZfField(Record, data)>();
    if (table == "zdf.series") {
      id = Zfb::view<ZdfDB::DB::Column>(data).get<ZdfDB::DB::ZfField(Column, id)>();
      seriesBytes = data.length();
    } else if (table == "zdf.dict") {
      ++dictRows;
    } else if (table == "zdf.blk_bytes") {
      auto row = Zfb::view<ZdfDB::DB::BlkBytes>(data);
      auto key = row.get<ZdfDB::DB::ZfField(BlkBytes, blkOffset)>();
      if (key >= Blocks) { valid = false; return; }
      auto &block = blocks[key];
      block.id = row.get<ZdfDB::DB::ZfField(BlkBytes, seriesID)>();
      block.offset = row.get<ZdfDB::DB::ZfField(BlkBytes, offset)>();
      block.count = row.get<ZdfDB::DB::ZfField(BlkBytes, count)>();
      block.indexBytes = data.length();
    } else if (table == "zdf.blk_data") {
      auto row = Zfb::view<ZdfDB::DB::BlkData>(data);
      auto key = row.get<ZdfDB::DB::ZfField(BlkData, blkOffset)>();
      if (key >= Blocks) { valid = false; return; }
      auto &block = blocks[key];
      block.payloadID = row.get<ZdfDB::DB::ZfField(BlkData, seriesID)>();
      auto payload = row.get<ZdfDB::DB::ZfField(BlkData, buf)>();
      block.used = payload.length();
      block.payloadBytes = data.length();
      valid &= !(block.used % 7);
      block.filled = block.used/7;
      for (unsigned i = 0; i < block.filled; ++i) {
	auto entry = payload.data() + i * 7;
	auto label = expected(period, key * 585 + i);
	valid &= entry[0] == 0 && entry[1] == 4 && entry[2] == 0 &&
	  !memcmp(entry + 3, label.data(), 4);
      }
    }
  }
};

class FaultTable : public ZdbMem::StoreTbl {
public:
  using ZdbMem::StoreTbl::StoreTbl;

  static void arm(int fault) {
    m_rows = 0;
    m_fault = fault;
  }
  static bool distinctIDs() { return m_ids[0] && m_ids[1] && m_ids[0] != m_ids[1]; }
  static unsigned rows() { return m_rows; }
  static void measure(unsigned period) {
    m_writes = DictWrites{.period = period};
    arm(Fault::Measure);
  }
  static const DictWrites &writes() { return m_writes; }
  static void measureDirect(unsigned period) {
    m_direct = DirectWrites{};
    m_direct.period = period;
    arm(Fault::DirectMeasure);
  }
  static const DirectWrites &directWrites() { return m_direct; }
  static void stale(ZdfDB::Store *store) { m_stale = store; }
  static bool failWrite() {
    if (auto fail = ZuMv(m_fail)) { fail(); return true; }
    return false;
  }

  void find(
    Zdb_::KeyID key, ZmRef<Zdb_::IOBuf> request, Zdb_::RowFn fn) override
  {
    if (id() == "zdf.frame" && m_fault.cmpXch(Fault::None, Fault::Catalog) == Fault::Catalog) {
      store()->run([fn = ZuMv(fn)] {
	fn(Zdb_::RowResult{ZeEXCEPT(Error, "ZdfOpenFailureTest", "catalog lookup failure")});
      });
      return;
    }
    StoreTbl::find(key, ZuMv(request), ZuMv(fn));
  }

  void write(ZmRef<Zdb_::IOBuf> buf, Zdb_::CommitFn fn) override
  {
    if (m_fault == Fault::SaveIDs && id() == "saga") {
      using namespace Zdb_;
      auto record = record_(msg_(buf->hdr()));
      if (!record.get<Msg::ZfField(Record, vn)>()) {
	auto row = Zfb::view<SagaData>(record.get<Msg::ZfField(Record, data)>());
	m_ids[row.get<ZfField(SagaData, shard)>()] = row.get<ZfField(SagaData, id)>();
      }
    }
    if (m_fault == Fault::Measure) m_writes.record(buf);
    if (m_fault == Fault::DirectMeasure) m_direct.record(buf);
    if (id() == "zdf.dict" &&
	m_fault.cmpXch(Fault::None, Fault::DictWrite) == Fault::DictWrite) {
      m_fail = [this, buf = ZuMv(buf), fn = ZuMv(fn)]() mutable {
	store()->run([buf = ZuMv(buf), fn = ZuMv(fn)]() mutable {
	  fn(ZuMv(buf), Zdb_::CommitResult{
	    ZeEXCEPT(Error, "ZdfOpenFailureTest", "dictionary write failure")});
	});
      };
      return;
    }
    if (id() == "zdf.blk_data" &&
	m_fault.cmpXch(Fault::BlockWrite, Fault::FirstPayload) == Fault::FirstPayload) {
      StoreTbl::write(ZuMv(buf), ZuMv(fn));
      return;
    }
    if (id() == "zdf.blk_data" &&
	m_fault.cmpXch(Fault::None, Fault::BlockWrite) == Fault::BlockWrite) {
      // Deliver this backend rejection only after the local saga has settled.
      m_fail = [this, buf = ZuMv(buf), fn = ZuMv(fn)]() mutable {
	store()->run([buf = ZuMv(buf), fn = ZuMv(fn)]() mutable {
	  fn(ZuMv(buf), Zdb_::CommitResult{
	    ZeEXCEPT(Error, "ZdfOpenFailureTest", "block write failure")});
	});
      };
      return;
    }
    StoreTbl::write(ZuMv(buf), ZuMv(fn));
  }

  void select(
    bool row, bool next, bool inclusive, Zdb_::KeyID key,
    ZmRef<Zdb_::IOBuf> request, unsigned limit, Zdb_::TupleFn fn) override
  {
    if (id() == "zdf.dict" && m_stale) {
      auto stale = m_stale;
      m_stale = nullptr;
      StoreTbl::select(row, next, inclusive, key, ZuMv(request), limit,
	[fn = ZuMv(fn), stale](Zdb_::TupleResult result) mutable {
	  if (!result.is<Zdb_::TupleData>()) stale->close();
	  fn(ZuMv(result));
	});
      return;
    }
    int fault = id() == "zdf.series" ? Fault::Startup :
      id() == "zdf.dict" ? Fault::DictScan :
      id() == "zdf.blk_int" ? Fault::IntIndex :
      id() == "zdf.blk_decimal" ? Fault::DecimalIndex :
      id() == "zdf.blk_bytes" ? Fault::ByteIndex : Fault::None;
    if (fault != Fault::None && m_fault.cmpXch(Fault::None, fault) == fault) {
      StoreTbl::select(row, next, inclusive, key, ZuMv(request), limit,
	[fn = ZuMv(fn)](Zdb_::TupleResult result) mutable {
	  if (result.is<Zdb_::TupleData>()) {
	    ++m_rows;
	    fn(ZuMv(result));
	  } else {
	    fn(Zdb_::TupleResult{ZeEXCEPT(Error, "ZdfOpenFailureTest", "scan failure")});
	  }
	});
      return;
    }
    StoreTbl::select(row, next, inclusive, key, ZuMv(request), limit, ZuMv(fn));
  }

private:
  static inline ZdbSagaID		m_ids[2]{};
  static inline DictWrites		m_writes;
  static inline DirectWrites		m_direct;
  static inline ZdfDB::Store		*m_stale = nullptr;
  static inline ZdfDB::StopFn		m_fail;
  static inline ZmAtomic<int>		m_fault = Fault::None;
  static inline ZmAtomic<unsigned>	m_rows = 0;
};

class Session {
  class DB : public ZmHeap<DB>, public ZdbSagaDB {
  friend ZuStringT<"ZdfOpenFailureTest.DB"> ZmHeapID(DB *);

  public:
    DB(ZdfDB::Store *store) : m_store{store} { }
    void up() { m_ready.post(); }
    void wait() { m_ready.wait(); }
    void down(bool failed) {
      m_store->close();
      if (failed) { ++m_failures; m_down.post(); }
    }
    bool waitDown() { return !m_down.timedwait(Zm::now(5)); }
    unsigned failures() const { return m_failures; }

  private:
    ZdfDB::Store		*m_store;
    ZmSemaphore		m_ready;
    ZmSemaphore		m_down;
    ZmAtomic<unsigned>	m_failures = 0;
  };

public:
  struct Result {
    bool		ok;
    unsigned		failures;
    ZdfDB::ColID	seriesID = 0;
  };

  bool start(Zi::Path libdir = {})
  {
    FaultTable::arm(Fault::None);
    auto cf = zdftest::testCf({}, {}, false, true);
    auto fields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    m_mx = new ZiMultiplex{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
    ZdbCf dbCf{fields.zdb.p<const ZfCf::AnyNode *>()};
    auto limits = ZdfDB::Store::dbCf(cf, dbCf);
    m_db = new DB{&m_store};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->up(); },
      .downFn = [](Zdb *db, bool failed) { static_cast<DB *>(db)->down(failed); }
    }, ZmRef<Zdb_::Store>{new ZdbMem::Store_<FaultTable>{}});
    m_store.init(m_db, limits, ZuMv(libdir));
    static constexpr ZdbSagaPhase phases[]{
      {"zdf.series", ZdbSagaOp::Insert, nullptr,
	[](ZdbAnySaga *, Zdb_::SagaCompleteFn done) { done(false); }}
    };
    Zdb_::SagaDefs defs{{"application", phases,
      [](ZuBSpan) -> ZmRef<ZdbAnySaga> { return {}; }}};
    ZdfDB::Store::addSagas(defs);
    if (defs.length() != 9 || defs[0].type != "application") return false;
    m_db->sagas(ZuMv(defs));
    if (!(m_mxStarted = m_mx->start()) || !(m_dbStarted = m_db->start()))
      return false;
    m_db->wait();
    return true;
  }

  ~Session() { stop(); }

  bool stop()
  {
    bool ok = true;
    if (m_dbStarted) {
      m_dbStarted = false;
      ok = m_db->stop();
    }
    if (m_db) {
      m_store.final();
      m_db->final();
      m_db = nullptr;
    }
    if (m_mxStarted) {
      m_mxStarted = false;
      ok = m_mx->stop() && ok;
    }
    return ok;
  }

  Result open()
  {
    return ZmBlock<Result>{}([this](auto done) {
      m_store.open([this, done](bool ok) mutable { done(Result{ok, m_db->failures()}); });
    });
  }

  template <typename Tuple = Frame, typename Decoder = ZdfDB::IntDecoder>
  Result openTbl(const Zdf::TableKey &key, bool create)
  {
    return ZmBlock<Result>{}([this, &key, create](auto done) {
      ZdfDB::OpenTblFn fn = [this, done](ZmRef<ZdfDB::Table> frame) mutable {
	ZdfDB::ColID id = 0;
	if (frame) {
	  auto series = frame->column<ZdfDB::Column<Decoder>>(0);
	  if (series) id = series->id();
	}
	bool ok = bool(frame);
	frame = nullptr;
	done(Result{ok, m_db->failures(), id});
      };
      if (create)
	m_store.openTbl(key, {1, 0, 0}, ZfSchema<Tuple>::instance(),
	  ZdfDB::OpenMode::CreateIfMissing, ZuMv(fn));
      else
	m_store.openTbl(key, ZuMv(fn));
    });
  }

  template <typename Row>
  bool insert(ZdfDB::Shard shard, ZdbTable<Row> *table, Row data)
  {
    return ZmBlock<bool>{}([table, shard, data = ZuMv(data)](auto done) mutable {
      table->run(shard, [table, shard, data = ZuMv(data), done]() mutable {
	ZmRef<ZdbRow<Row>> row = new ZdbRow<Row>{table, shard};
	table->insert(ZuMv(row), [data = ZuMv(data), done](ZdbRow<Row> *row) mutable {
	  if (!row) { done(false); return; }
	  new (row->ptr_()) Row{ZuMv(data)};
	  done(bool(row->commit()));
	});
      });
    });
  }

  bool waitDown() { return m_db->waitDown() && m_db->failures() == 1; }

  ZdfDB::Store &store() { return m_store; }

private:
  ZdfDB::Store		m_store;
  ZuPtr<ZiMultiplex>	m_mx;
  ZmRef<DB>		m_db;
  bool			m_mxStarted = false;
  bool			m_dbStarted = false;
};

static void startup()
{
  ZuTestScope(startup);
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  ZuCheck(session.insert(0, store.colCatalog(), ZdfDB::DB::Column{
    .id = 41, .name = "standalone", .type = ZdfDB::ColType::Decimal, .epoch = ZuDateTime{0}
  }));
  FaultTable::arm(Fault::Startup);
  auto result = session.open();
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(FaultTable::rows() == 1 && !store.tblCatalog()->count());
  ZuCheck(session.stop());
}

static void catalog()
{
  ZuTestScope(catalog);
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  auto opened = session.open();
  ZuCheck(opened.ok && !opened.failures);
  Zdf::TableKey key{"failure", "catalog"};
  auto missing = session.openTbl(key, false);
  ZuCheck(!missing.ok && !missing.failures);
  FaultTable::arm(Fault::Catalog);
  auto result = session.openTbl(key, true);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(!store.tblCatalog()->count() && !store.colCatalog()->count());
  result = session.openTbl(key, true);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(session.stop());
}

template <bool Integer>
static void index()
{
  ZuTestScope(index);
  using namespace ZdfDB;
  using Tuple = ZuIf<Integer, Frame, DecimalTable>;
  using Decoder = ZuIf<Integer, IntDecoder, DecimalDecoder>;
  using Block = ZuIf<Integer, DB::BlkInt, DB::BlkDecimal>;
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  auto opened = session.open();
  ZuCheck(opened.ok && !opened.failures);
  TableKey key{"failure", "index"};
  auto created = session.openTbl<Tuple, Decoder>(key, true);
  ZuCheck(created.ok && created.seriesID);
  if (!created.ok || !created.seriesID) return;
  auto shard = store.shard(key);
  auto table = [&store] {
    if constexpr (Integer) return store.blkIntTbl();
    else return store.blkDecimalTbl();
  }();
  ZuCheck(session.insert(shard, table, Block{
    .blkOffset = 0, .offset = 0, .last = 3,
    .seriesID = created.seriesID, .count = 1
  }));

  FaultTable::arm(Integer ? Fault::IntIndex : Fault::DecimalIndex);
  auto result = session.openTbl<Tuple, Decoder>(key, false);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(FaultTable::rows() == 1);
  ZuCheck(store.tblCatalog()->count() == 1 && store.colCatalog()->count() == 1);
  ZuCheck(table->count() == 1);
  ZuCheck(session.stop());
}

class StringTest : public Session {
public:
  bool column() {
    m_writer = nullptr;
    m_series = nullptr;
    m_series = ZmBlock<ZmRef<ZdfDB::SymColumn>>{}([this](auto done) {
      store().openSymColumn<true>(0, "labels", [this, done](auto series) mutable {
	++m_opens;
	done(ZuMv(series));
      });
    });
    return !!m_series;
  }
  unsigned opens() const { return m_opens; }
  ZdfDB::ColID id() const { return m_series->id(); }

  bool acquire() {
    m_writer = nullptr;
    ZmBlock<>{}([this](auto done) {
      m_series->run([this, done]() mutable {
	if (!m_series->write([this, done](auto w) mutable {
	  m_writer = ZuMv(w);
	  done();
	}, [this, done](ZeException) mutable {
	  ++m_errors;
	  if (!m_writer) done();
	})) done();
      });
    });
    return !!m_writer;
  }

  bool sample(unsigned entries, bool split) {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this, entries, split](auto done) {
      m_series->run([this, entries, split, done] {
	auto stop = [this, done](bool ok) {
	  m_writer->stop([this, ok, done]() mutable { done(ok && !m_errors); });
	};
	for (unsigned i = 0; i < (MaxBlkCount<<1); ++i) {
	  ZuCArray<Zu_ulen<unsigned>() + 1> label;
	  if (entries <= 2)
	    label = i % entries ? "ARCX" : "XNAS";
	  else
	    label << ZuBoxed(1000 + i);
	  if (!m_writer->write(label)) { stop(false); return; }
	}
	bool ok = m_series->dictEntries() == entries && m_series->dictBytes() == (entries<<2);
	if (!split || !ok) { stop(ok); return; }
	if (!m_writer->write({}) ||
	    !m_writer->insertAt(1, "late", [stop](LocateResult result) {
	      stop(result.is<Offset>() && result.p<Offset>() == 2);
	    })) stop(false);
      });
    });
  }

  bool backend() {
    FaultTable::arm(Fault::DictWrite);
    return ZmBlock<bool>{}([this](auto done) {
      m_series->run([this, done] {
	bool ok = m_writer->write("XNAS");
	m_writer->stop([this, ok, done]() mutable {
	  bool accepted = ok && !m_errors && !m_writer->failed() &&
	    m_series->count() == 1 && m_series->dictEntries() == 1;
	  done(FaultTable::failWrite() && accepted);
	});
      });
    });
  }

  bool dropCode() {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this](auto done) {
      m_series->run([this, done] {
	auto key = ZuTuple<ColID, uint32_t>{id(), 1};
	store().dictTbl()->findDel<0>(0, key, [done](ZdbRow<ZdfDB::DB::Dict> *row) mutable {
	  done(row && row->commit());
	});
      });
    });
  }

  static bool unknown(const Zdf::Event &event) {
    auto msg = ZeString{} << event;
    return ZuCSpan{msg}.find("labels") >= 0 &&
      ZuCSpan{msg}.find("unknown dictionary code at offset 1") >= 0;
  }

  bool missing() {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this](auto done) {
      m_series->run([this, done] {
	m_series->read(0, {m_values, 2}, [this, done](ReadResult result) mutable {
	  done(result.is<Event>() && unknown(result.p<Event>()) &&
	    m_series->dictEntries() == 1 && m_values[1] == "unchanged");
	});
      });
    });
  }

  bool missingReplay() {
    return ZmBlock<bool>{}([this](auto done) {
      m_series->run([this, done] {
	m_series->seek(1, [done](auto &ctrl, ZuCSpan) mutable {
	  ctrl.stop();
	  done(false);
	  return false;
	}, [this, done](Zdf::Event event) mutable {
	  done(++m_errors == 1 && unknown(event));
	});
      });
    });
  }

private:
  ZmRef<ZdfDB::SymColumn>			m_series;
  ZmRef<ZdfDB::SymColumn::Writer>		m_writer;
  ZuCSpan				m_values[2]{{}, "unchanged"};
  unsigned				m_opens = 0;
  unsigned				m_errors = 0;
};

struct DictHeap {
  uint64_t	slots = 0;
  uint64_t	nodes = 0;
  uint64_t	views = 0;
  uint64_t	nodePeak = 0;
  uint64_t	viewPeak = 0;

  DictHeap() {
    Ztc::HashMgr::all({this, [](DictHeap *self, Ztc::Hash *hash) {
      if (hash->telKey().p<0>() != "ZdfDB.Dict") return;
      Ztc::HashTelemetry data;
      hash->telemetry(data);
      self->slots += uint64_t(1)<<data.bits;
    }});
    Ztc::HeapMgr::all({this, [](DictHeap *self, Ztc::Heap *heap) {
      Ztc::HeapTelemetry data;
      heap->telemetry(data);
      if (data.id == "ZdfDB.Dict.Node") {
	self->nodes += data.allocated() * data.size;
	self->nodePeak = data.globalHeapMax;
      } else if (data.id == "ZdfDB.Dict.Views") {
	self->views += data.allocated() * data.size;
	self->viewPeak = data.globalHeapMax;
      }
    }});
  }
};

static void compression(unsigned entries, bool split = false)
{
  ZuTestScope(compression);
  DictHeap before;
  ZuCheck(!before.slots && !before.nodes && !before.views);
  StringTest test;
  bool ready = test.start() && test.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  FaultTable::measure(split ? 0 : entries);
  bool ok = test.column() && test.acquire() && test.sample(entries, split);
  ZuCheck(ok);
  if (!ok) return;
  auto &w = FaultTable::writes();
  ZuCheck(w.id && w.ordered && w.entries == entries + split && w.text == (w.entries<<2));
  enum { Values = ZdfDB::MaxBlkCount<<1, Text = Values<<2 };
  ZuCheck(split ? w.payloads >= 6 && w.values > Values : w.values == Values && w.payloads >= 2);
  ZuCheck(split || (entries == Values ? w.bytes > Text : w.bytes < Text));
  DictHeap heap;
  ZuCheck(heap.slots && heap.nodes && heap.viewPeak);
  // Large arrays bypass the tracked size classes. Report the occupied
  // span slots separately from the allocation peaks of tracked heaps.
  if (split) return;
  log_("labels=", entries, " input=", Text, " dictionary=", w.text,
    " codes=", w.codes, " metadata=", w.bytes - w.text - w.codes,
    " total=", w.bytes, " nodes=", heap.nodes, " hashSlots=", heap.slots,
    " viewBytes=", sizeof(ZuCSpan) * entries,
    " nodePeak=", heap.nodePeak, " viewPeak=", heap.viewPeak);
}

static void dictScan()
{
  ZuTestScope(dictScan);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.column();
  ZuCheck(ready);
  if (!ready) return;
  auto &store = test.store();
  // An accepted but unreferenced row survives a failed open and can be reused.
  ZuCheck(test.insert(0, store.dictTbl(), ZdfDB::DB::Dict{test.id(), 0, "XNAS"}));
  FaultTable::stale(&store);
  ZuCheck(!test.column() && test.opens() == 2);
  ZuCheck(test.open().ok && test.column() && test.acquire() && test.sample(1, false));
  ZuCheck(store.dictTbl()->count() == 1);
  FaultTable::arm(Fault::DictScan);
  ZuCheck(!test.column() && test.opens() == 4);
  ZuCheck(test.waitDown() && FaultTable::rows() == 1 && store.dictTbl()->count() == 1);
}

static void invalidEntry(unsigned code, ZuCSpan text)
{
  ZuTestScope(invalidEntry);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.column();
  ZuCheck(ready);
  if (!ready) return;
  auto table = test.store().dictTbl();
  ZuCheck(test.insert(0, table, ZdfDB::DB::Dict{test.id(), 0, "XNAS"}));
  ZuCheck(test.insert(0, table, ZdfDB::DB::Dict{test.id(), code, ZdfDB::DictString{text}}));
  ZuCheck(!test.column() && test.opens() == 2 && table->count() == 2);
}

static void missingCode()
{
  ZuTestScope(missingCode);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.column() && test.acquire() &&
    test.sample(2, false) && test.dropCode();
  ZuCheck(ready);
  if (!ready) return;
  ZuCheck(test.column() && test.missing() && test.missingReplay());
}

static void dictBackend()
{
  ZuTestScope(dictBackend);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.column() && test.acquire();
  ZuCheck(ready);
  if (!ready) return;
  ZuCheck(test.backend());
  ZuCheck(test.waitDown());
}

namespace SaveFault { enum { AbortedPayload, MissingHeader, Rollover, Backend }; }

struct Venues {
  ZuCSpan	venue;
  int64_t	other;
  ZuCSpan	second;
};
ZfStruct(, Venues,
  (venue,	(Series, Keys<1>),	String),
  (other,	(Series),		Int64),
  (second,	(Series, Keys<1>),	String));

class BlockSaveTest : public Session {
public:
  explicit BlockSaveTest(ZfVSchema *schema = ZfSchema<Pair>::instance()) :
    m_schema{schema} { }

  bool openTable() {
    Zdf::TableKey key{"failure", "block"};
    m_table = ZmBlock<ZmRef<ZdfDB::Table>>{}([this, &key](auto done) {
      store().openTbl(key, {1, 0, 0}, m_schema, ZdfDB::OpenMode::CreateIfMissing, done);
    });
    return !!m_table;
  }

  bool acquire() {
    m_writer = nullptr;
    ZmBlock<>{}([this](auto done) {
      m_table->run([this, done]() mutable {
	if (!m_table->write(m_schema, [this, done](ZmRef<ZdfDB::TblWriter> w) mutable {
	  m_writer = ZuMv(w);
	  done();
	}, [this, done](ZeException event) mutable {
	  auto msg = ZeString{} << event;
	  m_dictError = ZuCSpan{msg}.find("save dictionary entry failed") >= 0;
	  ++m_errors;
	  if (!m_writer) done();
	})) done();
      });
    });
    return !!m_writer;
  }

  bool seed(unsigned count = 1) {
    return ZmBlock<bool>{}([this, count](auto done) {
      m_table->run([this, count, done] {
	Pair tuple{7};
	bool ok = true;
	for (unsigned i = 0; i < count && ok; ++i) ok = m_writer->write(m_schema, &tuple);
	m_writer->stop([ok, done]() mutable { done(ok); });
      });
    });
  }

  void subscribe() {
    using namespace ZdfDB;
    ZmBlock<>{}([this](auto done) {
      m_table->run([this, done]() mutable {
	const ColIndex ids[]{1};
	m_follow = m_table->follow(MaxOffset, ids,
	  [this](auto &, Offset, const ZfVTuple &) { ++m_deliveries; }, {},
	  [this](ZeException) { ++m_readErrors; });
	m_follow->pause();
	auto other = m_table->column<ZdfDB::Column<IntDecoder>>(1);
	m_reader = other->seek<true>(0,
	  [this](auto &, int128_t) { ++m_deliveries; return true; },
	  [this](ZeException) { ++m_readErrors; });
	done();
      });
    });
  }

  bool closed() {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this](auto done) {
      m_table->run([this, done]() mutable {
	auto other = m_table->column<ZdfDB::Column<IntDecoder>>(1);
	if (m_follow) {
	  m_follow->resume();
	  m_reader->resume();
	}
	other->read(0, {}, [this](ReadResult r) { m_rejections += r.type() != 0; });
	other->locate(0, [this](LocateResult r) { m_rejections += r.type() != 0; });
	other->write([](auto w) { w->stop(); }, [this](ZeException) { ++m_rejections; });
	m_table->read(m_schema, 0, 0, [](Offset, ZuDateTime, const void *) {},
	  [this](const TblReaderContext &r) { m_rejections += r.error.type() != 0; });
	m_table->write(m_schema, [](auto w) { w->stop(); },
	  [this](ZeException) { ++m_rejections; });
	bool closed = !m_table->opened() && !other->opened() && m_table->count() == MaxOffset &&
	  other->count() == MaxOffset && m_rejections == 5;
	if (!m_follow) { done(closed); return; }
	m_table->run([this, closed, done]() mutable {
	  done(closed && m_readErrors == 2 && !m_deliveries &&
	    m_follow->stopped() && m_reader->failed());
	});
      });
    });
  }

  bool reopen() {
    auto old = m_table;
    store().close();
    if (!open().ok || !openTable()) return false;
    return ZmBlock<bool>{}([this, &old](auto done) {
      m_table->run([this, old, done]() mutable {
	auto component = old->column<ZdfDB::Column<ZdfDB::IntDecoder>>(1);
	done(old.ptr() != m_table.ptr() && !old->opened() && !component->opened() &&
	  old->count() == Zdf::MaxOffset && m_table->opened() && m_table->count() == 1);
      });
    });
  }

#ifdef ZmHeap_DEBUG
  bool injectDict() {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this](auto done) {
      m_table->run([this, done] {
	// A duplicate key is idempotent. To force a local rejection, consume
	// the pending update number with a nested insert while constructing a Zdb record.
	// Warm the allocation class before arming its debug trace.
	constexpr char text[] = "a-venue-name-longer-than-an-inline-string";
	DictString warm{ZuCSpan{text}};
	static BlockSaveTest *test;
	test = this;
	ZmHeapMgr::trace("ZdfDB.Dict.String", [](ZuCSpan, unsigned) {
	  auto first = test->m_table->column<SymColumn>(0);
	  if (!first->dictEntries()) return; // still staging the inputs
	  auto table = test->store().dictTbl();
	  ZdbRowRef<ZdfDB::DB::Dict> row = new ZdbRow<ZdfDB::DB::Dict>{table, Shard(first->shard())};
	  table->insert(ZuMv(row), [id = first->id()](ZdbRow<ZdfDB::DB::Dict> *row) {
	    if (!row) return;
	    new (row->ptr_()) ZdfDB::DB::Dict{id, 1, "unused"};
	    row->commit();
	  });
	}, nullptr);
	Venues tuple{"XNAS", 7, text};
	bool rejected = !m_writer->write(m_schema, &tuple);
	ZmHeapMgr::trace("ZdfDB.Dict.String", nullptr, nullptr);
	test = nullptr;
	m_writer->stop([this, done, rejected]() mutable {
	  done(rejected && m_writer->failed() && m_errors == 1 && m_dictError &&
	    store().dictTbl()->count() == 2 && !store().blkIntTbl()->count() &&
	    !store().blkDataTbl()->count());
	});
      });
    });
  }
#endif

  bool injectSplit() {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this](auto done) {
      m_table->run([this, done]() mutable {
	auto series = m_table->column<ZdfDB::Column<IntDecoder>>(1);
	// Reject the replacement after the split has moved the live tail.
	auto key = ZuTuple<ColID, BlkOffset>{series->id(), 0};
	store().blkIntTbl()->findDel<0>(series->shard(), key, [
	  this, done
	](ZdbRow<ZdfDB::DB::BlkInt> *row) mutable {
	  if (!row || !row->commit()) { done(false); return; }
	  Pair inserted{7, 42};
	  m_writer->insertAt(1, m_schema, &inserted, [this, done](LocateResult result) {
	    bool failed = result.is<Event>();
	    m_writer->stop([this, done, failed]() mutable {
	      done(failed && m_writer->failed() && m_errors == 1);
	    });
	  });
	});
      });
    });
  }

  bool inject(int fault) {
    using namespace ZdfDB;
    return ZmBlock<bool>{}([this, fault](auto done) {
      m_table->run([this, fault, done]() mutable {
	Pair tuple{8};
	if (!m_writer->write(m_schema, &tuple)) { done(false); return; }
	auto stop = [this, fault, done](bool injected) {
	  if (fault == SaveFault::Rollover) {
	    Pair tuple{9};
	    for (unsigned i = 0; i < MaxBlkCount; ++i)
	      if (!m_writer->write(m_schema, &tuple)) break;
	  }
	  m_writer->stop([this, fault, injected, done]() mutable {
	    const bool local = fault != SaveFault::Backend;
	    Pair tuple{10};
	    auto ok = injected && m_writer->failed() == local && m_errors == unsigned(local) &&
	      !m_writer->write(m_schema, &tuple);
	    done((local || FaultTable::failWrite()) && ok);
	  });
	};
	auto series = m_table->column<ZdfDB::Column<IntDecoder>>(0);
	auto key = ZuTuple<ColID, BlkOffset>{series->id(), 0};
	if (fault == SaveFault::Backend) {
	  FaultTable::arm(Fault::FirstPayload);
	  stop(true);
	} else if (fault == SaveFault::AbortedPayload) {
	  store().blkDataTbl()->findUpd<0>(series->shard(), key,
	    [stop](ZdbRow<ZdfDB::DB::BlkData> *row) {
	      stop(row && row->pinned() && row->abort());
	    });
	} else {
	  store().blkIntTbl()->findDel<0>(series->shard(), key,
	    [stop](ZdbRow<ZdfDB::DB::BlkInt> *row) { stop(row && row->commit()); });
	}
      });
    });
  }

private:
  ZfVSchema				*m_schema;
  ZmRef<ZdfDB::Table>			m_table;
  ZmRef<ZdfDB::TblWriter>			m_writer;
  ZmRef<ZdfDB::FollowCtrl>		m_follow;
  ZmRef<ZdfDB::Reader<ZdfDB::IntDecoder>>	m_reader;
  unsigned				m_errors = 0;
  unsigned				m_rejections = 0;
  unsigned				m_readErrors = 0;
  unsigned				m_deliveries = 0;
  bool					m_dictError = false;
};

#ifdef ZmHeap_DEBUG
static void dictReject()
{
  ZuTestScope(dictReject);
  BlockSaveTest test{ZfSchema<Venues>::instance()};
  bool ready = test.start() && test.open().ok && test.openTable() && test.acquire();
  ZuCheck(ready);
  if (!ready) return;
  test.subscribe();
  ZuCheck(test.injectDict());
  ZuCheck(test.waitDown());
  ZuCheck(test.closed());
}
#endif

static void blockSave(int fault)
{
  ZuTestScope(blockSave);
  BlockSaveTest test;
  bool ready = test.start() && test.open().ok && test.openTable() &&
    test.acquire() && test.seed() && test.acquire();
  ZuCheck(ready);
  if (!ready) return;
  test.subscribe();
  ZuCheck(test.inject(fault));
  ZuCheck(test.waitDown());
  ZuCheck(test.closed());
}

static void splitSave()
{
  ZuTestScope(splitSave);
  BlockSaveTest test;
  bool ready = test.start() && test.open().ok && test.openTable() &&
    test.acquire() && test.seed(ZdfDB::MaxBlkCount + 1) && test.acquire();
  ZuCheck(ready);
  if (!ready) return;
  ZuCheck(test.injectSplit());
  ZuCheck(test.waitDown());
  ZuCheck(test.closed());
}

static void reopenHandles()
{
  ZuTestScope(reopenHandles);
  BlockSaveTest test;
  bool ready = test.start() && test.open().ok && test.openTable() &&
    test.acquire() && test.seed();
  ZuCheck(ready);
  if (ready) ZuCheck(test.reopen());
}

static void seriesLimit()
{
  ZuTestScope(seriesLimit);
  using namespace ZdfDB;
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  constexpr auto limit = ZuCmp<ColID>::maximum();
  ZuCheck(session.insert(0, store.colCatalog(), DB::Column{
    .id = limit - 1, .name = "penultimate", .type = ColType::Decimal, .epoch = ZuDateTime{0}
  }));
  auto opened = session.open();
  ZuCheck(opened.ok && !opened.failures);
  if (!opened.ok) return;

  constexpr const char *names[]{"contender0", "contender1"};
  ColID ids[2]{};
  ZmSemaphore complete;
  for (Shard shard = 0; shard < 2; ++shard)
    store.openColumn<DecimalDecoder, true>(shard, names[shard],
      [shard, &ids, &complete](auto series) {
	if (series) ids[shard] = series->id();
	complete.post();
      });
  complete.wait();
  complete.wait();
  ZuCheck((ids[0] == limit && !ids[1]) || (ids[1] == limit && !ids[0]));
  ZuCheck(store.colCatalog()->count() == 2);
  auto existing = ZmBlock<ColID>{}([&store](auto done) {
    store.openColumn<DecimalDecoder, true>(0, "penultimate", [done](auto series) mutable {
      done(series ? series->id() : 0);
    });
  });
  ZuCheck(existing == limit - 1 && store.colCatalog()->count() == 2);
  ZuCheck(session.stop());
}

static void directMeasurement(unsigned period, ZdfDB::Compression::T policy)
{
  ZuTestScope(directMeasurement);
  using namespace ZdfDB;
  Session session;
  bool started = session.start(Zi::Path{ZuCSpan{getenv("ZDF_LIBDIR")}});
  ZuCheck(started);
  if (!started || !session.open().ok) return;
  FaultTable::measureDirect(period);
  auto series = ZmBlock<ZmRef<StrColumn>>{}([&session, policy](auto done) {
    session.store().openStrColumn<true>(0, "messages", ZuMv(done), policy);
  });
  ZuCheck(series);
  if (!series) return;
  bool acquired = false;
#ifdef Zdf_TEST
  TestState metrics;
#endif
  bool written = ZmBlock<bool>{}([&series, period, &acquired
#ifdef Zdf_TEST
    , &metrics
#endif
  ](auto done) {
    series->run([&series, period, &acquired, done
#ifdef Zdf_TEST
      , &metrics
#endif
    ]() mutable {
#ifdef Zdf_TEST
      testState() = &metrics;
#endif
      if (!series->write([period, &acquired, done](auto writer) {
	acquired = true;
	bool ok = true;
	for (unsigned i = 0; i < DirectWrites::Values && ok; ++i)
	  ok = writer->write(DirectWrites::expected(period, i));
	writer->stop([writer, done, ok]() mutable {
#ifdef Zdf_TEST
	  testState() = nullptr;
#endif
	  done(ok && !writer->failed());
	});
      }, [&acquired, done](Event) mutable {
	if (!acquired) {
#ifdef Zdf_TEST
	  testState() = nullptr;
#endif
	  done(false);
	}
      })) {
#ifdef Zdf_TEST
	testState() = nullptr;
#endif
	done(false);
      }
    });
  });
  ZuCheck(written);
#ifdef Zdf_TEST
  const auto &counts = metrics.counts;
  ZuCheck(counts.appendCopies == DirectWrites::Values && counts.appendBytes == 32768 &&
    counts.placementRetries == DirectWrites::Blocks - 1 && !counts.stageCopies &&
    counts.compressions == (policy ? DirectWrites::Values : 0));
#endif
  series = nullptr;
  ZuCheck(session.stop());
  auto &sample = FaultTable::directWrites();
  unsigned used = 0, indexBytes = 0, payloadBytes = 0;
  Offset next = 0;
  bool valid = sample.valid && !sample.dictRows && sample.seriesBytes;
  for (auto &block : sample.blocks) {
    valid &= block.id == sample.id && block.payloadID == sample.id &&
      block.offset == next && block.count == block.filled && block.count &&
      block.used == block.count * 7 && block.indexBytes && block.payloadBytes;
    used += block.used;
    indexBytes += block.indexBytes;
    payloadBytes += block.payloadBytes;
    next += block.count;
  }
  ZuCheck(valid && next == DirectWrites::Values && used == 57344);
  log_("direct workload distinct=", period, " policy=", unsigned(policy),
    " used=", used, " series=", sample.seriesBytes, " index=", indexBytes,
    " payload=", payloadBytes, " total=", sample.seriesBytes + indexBytes + payloadBytes);
}

static void directMeasurements()
{
  ZuTestScopeRT(directMeasurements);
  auto policies = ZuCSpan{getenv("ZDF_LIBDIR")} ? ZdfDB::Compression::N : 1;
  for (unsigned i = 0; i < unsigned(policies); ++i) {
    auto policy = ZdfDB::Compression::T(i);
    ZuTestCallRT(directMeasurement, 1, policy);
    ZuTestCallRT(directMeasurement, 2, policy);
    ZuTestCallRT(directMeasurement, DirectWrites::Values, policy);
  }
}

static void directIndexFailure()
{
  ZuTestScope(directIndexFailure);
  using namespace ZdfDB;
  Session session;
  bool started = session.start();
  ZuCheck(started);
  if (!started || !session.open().ok) return;
  auto series = ZmBlock<ZmRef<ByteColumn>>{}([&session](auto done) {
    session.store().openByteColumn<true>(0, "bytes", ZuMv(done));
  });
  ZuCheck(series);
  if (!series) return;
  auto id = series->id();
  series = nullptr;
  ZuCheck(session.insert(Shard{0}, session.store().blkBytesTbl(), DB::BlkBytes{
    .blkOffset = 0, .offset = 0, .seriesID = id, .count = 1
  }));
  FaultTable::arm(Fault::ByteIndex);
  auto result = ZmBlock<ZmRef<ByteColumn>>{}([&session](auto done) {
    session.store().openByteColumn<false>(0, "bytes", ZuMv(done));
  });
  ZuCheck(!result && FaultTable::rows() == 1);
  ZuCheck(session.waitDown());
  ZuCheck(session.stop());
}

static void directSaveFailure(bool header)
{
  ZuTestScope(directSaveFailure);
  using namespace ZdfDB;
  Session session;
  bool started = session.start();
  ZuCheck(started);
  if (!started || !session.open().ok) return;
  auto &store = session.store();
  auto series = ZmBlock<ZmRef<ByteColumn>>{}([&store](auto done) {
    store.openByteColumn<true>(0, "direct-save", ZuMv(done));
  });
  ZuCheck(series);
  if (!series) return;

  bool acquired = false;
  bool seeded = ZmBlock<bool>{}([&series, &acquired](auto done) {
    series->run([&series, &acquired, done]() mutable {
      if (!series->write([&acquired, done](auto writer) {
	acquired = true;
	bool ok = writer->write({});
	writer->stop([ok, done]() mutable { done(ok); });
      }, [&acquired, done](Event) mutable { if (!acquired) done(false); })) done(false);
    });
  });
  ZuCheck(seeded);
  if (!seeded) return;

  acquired = false;
  unsigned errors = 0;
  ZuCheck(ZmBlock<bool>{}([&store, &series, &acquired, &errors, header](auto done) {
    series->run([&store, s = series.ptr(), &acquired, &errors, header, done]() mutable {
      if (!s->write([&store, s, &acquired, &errors, header, done](auto writer) {
	acquired = true;
	bool wrote = writer->write({});
	auto stop = [writer, &errors, wrote, done](bool injected) {
	  writer->stop([writer, &errors, injected, wrote, done]() mutable {
	    done(wrote && injected && writer->failed() && errors == 1);
	  });
	};
	auto key = ZuFwdTuple(s->id(), BlkOffset{0});
	if (header)
	  store.blkBytesTbl()->findDel<0>(s->shard(), key, [stop](ZdbRow<DB::BlkBytes> *row) {
	    stop(row && row->commit());
	  });
	else
	  store.blkDataTbl()->findUpd<0>(s->shard(), key, [stop](ZdbRow<DB::BlkData> *row) {
	    if (!row || !row->pinned()) { stop(false); return; }
	    DeliveryPins batch;
	    batch.pin(row);
	    bool aborted = row->abort() && !row->pinned() && !batch.valid();
	    batch.clear();
	    stop(aborted);
	  });
      }, [&acquired, &errors, done](Event) mutable {
	++errors;
	if (!acquired) done(false);
      })) done(false);
    });
  }));
  ZuCheck(session.waitDown());
  series = nullptr;
  ZuCheck(session.stop());
}

#ifdef Zdf_TEST
struct DelayedSaves {
  enum { Capacity = 64 };

  ZdfDB::TestState	state;
  ZdfDB::TestSaveDone	owners[Capacity];
  unsigned		stops = 0;
  unsigned		writeErrors = 0;
  bool			valid = true;
};

static void saveOwner(int result)
{
  ZuTestScope(saveOwner);
  unsigned calls = 0;
  bool success = false;
  {
    ZdfDB::BlockDone done{[&calls, &success](bool ok) { ++calls; success = ok; }};
    if (result >= 0) done(bool(result));
    ZuCheck(!calls);
    ZdfDB::BlockDone moved{ZuMv(done)};
    ZuCheck(!calls);
  }
  ZuCheck(calls == 1 && success == (result > 0));
}

// Exercise both release orders on a committed row with no writer or cursor.
static bool checkDeliveryPins(ZdfDB::BlkData *row)
{
  if (row->pinned()) return false;
  ZdfDB::DeliveryPins batch;
  {
    ZdfDB::DeliveryPin notification{row};
    batch.pin(row);
  }
  if (!row->pinned()) return false;
  batch.clear();
  if (row->pinned()) return false;
  {
    ZdfDB::DeliveryPin notification{row};
    batch.pin(row);
    batch.clear();
    if (!row->pinned()) return false;
  }
  return !row->pinned();
}

static void concurrentSaves()
{
  ZuTestScope(concurrentSaves);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  FaultTable::arm(Fault::SaveIDs);
  ZmRef<ByteColumn> series[2];
  ZmSemaphore finished;
  for (unsigned i = 0; i < 2; ++i) {
    series[i] = ZmBlock<ZmRef<ByteColumn>>{}([&store, i](auto done) {
      store.openByteColumn<true>(i, i ? "save-B" : "save-A", ZuMv(done));
    });
    ZuCheck(series[i]);
    if (!series[i]) return;
  }
  for (auto &item : series) {
    item->run([s = item.ptr(), &finished] {
      if (!s->write([&finished](auto writer) {
	uint8_t value[]{42};
	writer->write(value);
	writer->stop([&finished] { finished.post(); });
      }, [](Event error) { ZiLogEvent(ZuMv(error)); })) finished.post();
    });
  }
  finished.wait();
  finished.wait();
  for (auto &item : series) {
    ZuBSpan value[1];
    ZuCheck(ZmBlock<bool>{}([s = item.ptr(), &store, &value](auto done) {
      s->run([s, table = store.blkDataTbl(), &value, done] {
	table->find<0>(s->shard(), ZuFwdTuple(s->id(), BlkOffset{0}),
	  [s, table, &value, done](ZmRef<BlkData> row) mutable {
	    if (!row || !row->data().blk || !checkDeliveryPins(row)) { done(false); return; }
	    table->evict(row);
	    if (row->data().blk) { done(false); return; }
	    s->read(0, value, [&value, done](ReadResult result) mutable {
	      done(!result.type() && value[0].length() == 1 && value[0][0] == 42);
	    });
	  });
      });
    }));
    item = nullptr;
  }
  ZuCheck(session.stop());
  ZuCheck(FaultTable::distinctIDs());
}

namespace SaveResult { enum { Success, Reject, Dispose, LateRollover }; }

static void overlappingSaves(unsigned count, int fault = SaveResult::Success)
{
  ZuTestScope(overlappingSaves);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  auto series = ZmBlock<ZmRef<ByteColumn>>{}([&store](auto done) {
    store.openByteColumn<true>(0, "delayed-saves", ZuMv(done));
  });
  ZuCheck(series);
  if (!series) return;

  DelayedSaves test;
  auto seeded = ZmBlock<bool>{}([s = series.ptr(), &test, count](auto done) {
    s->run([s, &test, count, done]() mutable {
      testState() = &test.state;
      test.state.save = [&test](BlkOffset offset, TestSaveDone resume) {
	if (offset >= DelayedSaves::Capacity || test.owners[offset]) {
	  test.valid = false;
	  return;
	}
	test.owners[offset] = ZuMv(resume);
      };
      if (!s->write([&test, count, done](auto writer) mutable {
	uint8_t bytes[DirectMaxLength]{};
	bool ok = true;
	for (unsigned i = 0; i < count && ok; ++i) {
	  bytes[0] = uint8_t(i);
	  bytes[DirectMaxLength - 1] = uint8_t(count - i);
	  ok = writer->write(bytes);
	}
	writer->stop([&test] { ++test.stops; });
	done(ok && !test.stops);
      }, [&test](Event) { ++test.writeErrors; })) done(false);
    });
  });
  ZuCheck(seeded);

  if (seeded)
    for (unsigned i = count; i--;) {
      ZuBSpan value[1];
      auto read = ZmBlock<bool>{}([s = series.ptr(), &value, i, count](auto done) {
	s->run([s, &value, i, count, done] {
	  s->read(i, value, [&value, i, count, done](ReadResult result) mutable {
	    done(!result.type() && result.p<0>().next == i + 1 &&
	      value[0].length() == DirectMaxLength && value[0][0] == uint8_t(i) &&
	      value[0][DirectMaxLength - 1] == uint8_t(count - i));
	  });
	});
      });
      ZuCheck(read);
    }

  auto settled = ZmBlock<bool>{}([s = series.ptr(), &test, count, fault](auto done) {
    s->run([&test, count, fault, done]() mutable {
      auto &metrics = test.state.counts;
      bool ok = !metrics.checkedFrames && metrics.trustedFrames == count &&
	metrics.pins == count && metrics.unpins == count &&
	metrics.appendCopies == count && metrics.appendBytes == count * DirectMaxLength &&
	metrics.placementRetries == count - 1 && !metrics.compressions;
      for (unsigned i = 0; i < count; ++i) {
	// The tail may succeed before an earlier rollover reports a failure.
	auto &owner = test.owners[fault == SaveResult::LateRollover ? count - 1 - i : i];
	if (!owner) { ok = false; continue; }
	if (i + 1 < count || fault != SaveResult::Dispose)
	  owner(i + 1 < count || fault == SaveResult::Success);
	ok &= !test.stops && metrics.saveUnpins == i;
	owner = {};
      }
      ok &= test.valid && test.stops == 1 &&
	test.writeErrors == unsigned(fault != SaveResult::Success) && metrics.saveUnpins == count;
      testState() = nullptr;
      done(ok);
    });
  });
  ZuCheck(settled);
  if (settled && fault != SaveResult::Success) ZuCheck(session.waitDown());
  series = nullptr;
  ZuCheck(session.stop());
}
#endif

static void directWideIndex()
{
  ZuTestScope(directWideIndex);
  using namespace ZdfDB;
  Session session;
  bool started = session.start();
  ZuCheck(started);
  if (!started || !session.open().ok) return;
  auto &store = session.store();
  constexpr Shard ShardID = 0;
  constexpr ColID ID = 1;
  constexpr BlkOffset Boundary = BlkOffset(1)<<32;
  constexpr Offset First = Offset(1)<<33;
  constexpr char Name[] = "wide-bytes";
  ZuCheck(session.insert(ShardID, store.colCatalog(), DB::Column{
    .id = ID, .name = Name, .type = ColType::Bytes, .blkOffset = Boundary - 1
  }));
  ZuCheck(session.insert(ShardID, store.blkBytesTbl(), DB::BlkBytes{
    .blkOffset = Boundary - 1, .offset = First, .seriesID = ID, .count = 1
  }));
  DB::BlkData data{.blkOffset = Boundary - 1, .seriesID = ID};
  auto bytes = data.buf.data();
  bytes[0] = 0;
  bytes[1] = 0xfd;
  bytes[2] = 0x0f;
  memset(bytes + 3, 0xee, 4093);
  data.buf.length(4096);
  ZuCheck(session.insert(ShardID, store.blkDataTbl(), ZuMv(data)));

  auto open = [&store, &Name] {
    return ZmBlock<ZmRef<ByteColumn>>{}([&store, &Name](auto done) {
      store.openByteColumn<false>(ShardID, Name, ZuMv(done));
    });
  };
  auto series = open();
  ZuCheck(series);
  if (!series) return;
  bool acquired = false;
  ZuCheck(ZmBlock<bool>{}([&series, &acquired](auto done) {
    series->run([&series, &acquired, done]() mutable {
      if (!series->write([&series, &acquired, done](auto writer) {
	acquired = true;
	const uint8_t zero[1]{};
	bool ok = writer->write(ZuBSpan{zero, 1}) && series->count() == First + 2 &&
	  series->head() == Boundary - 1 && series->blkCount() == 2 &&
	  series->length() == 4100;
	writer->stop([ok, done]() mutable { done(ok); });
      }, [&acquired, done](Event) mutable { if (!acquired) done(false); })) done(false);
    });
  }));
  series = nullptr;
  series = open();
  ZuCheck(series);
  if (!series) return;
  ZmRef<ByteColumn::Reader> reader;
  ZuCheck(ZmBlock<bool>{}([&series, &reader](auto done) {
    series->run([&reader, s = series.ptr(), done] {
      reader = s->seek(First + 1, [&reader, s, done](ZuBSpan value) {
	bool right = value.length() == 1 && !value[0];
	reader->fn([&reader, s, right, done](ZuBSpan prior) {
	  auto shadow = prior.data();
	  BArray copy{prior};
	  bool left = prior.length() == 4093 && prior[0] == 0xee &&
	    prior[4092] == 0xee && shadow != copy.data();
	  reader->fn([&reader, s, left, right, done](ZuBSpan tail) mutable {
	    auto lastShadow = tail.data();
	    reader->purge();
	    reader->stop();
	    BArray copy{tail};
	    bool kept = tail.length() == 1 && !tail[0] && copy.data() != lastShadow;
	    done(left && right && kept && s->head() == Boundary &&
	      s->firstOffset() == First + 1 && s->blkCount() == 1);
	  });
	  reader->seekFwd(First + 1);
	});
	reader->seekRev(First);
      }, [done](Event) mutable { done(false); });
    });
  }));
  reader = nullptr;
  series = nullptr;
  series = open();
  ZuCheck(series && ZmBlock<bool>{}([&series](auto done) {
    series->run([s = series.ptr(), done]() mutable {
      done(s->head() == Boundary && s->firstOffset() == First + 1 && s->blkCount() == 1);
    });
  }));
  series = nullptr;
  ZuCheck(session.stop());
}

static void directPausedPurge()
{
  ZuTestScope(directPausedPurge);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  auto open = [&store](bool create) {
    return ZmBlock<ZmRef<ByteColumn>>{}([&store, create](auto done) {
      if (create)
	store.openByteColumn<true>(0, "paused-purge", ZuMv(done));
      else
	store.openByteColumn<false>(0, "paused-purge", ZuMv(done));
    });
  };
  auto series = open(true);
  ZuCheck(series);
  if (!series) return;
  auto seeded = ZmBlock<bool>{}([s = series.ptr()](auto done) {
    s->run([s, done]() mutable {
      if (!s->write([done](auto writer) {
	uint8_t bytes[4093]{};
	bool ok = true;
	for (unsigned i = 0; i <= IndexBlkSize && ok; ++i) {
	  bytes[0] = uint8_t(i);
	  bytes[4092] = uint8_t(i >> 8);
	  ok = writer->write(ZuBSpan{bytes, sizeof(bytes)});
	}
	writer->stop([ok, done]() mutable { done(ok); });
      }, [](Event) {})) done(false);
    });
  });
  ZuCheck(seeded);
  if (!seeded) return;

  for (bool purge : {false, true}) {
    series = nullptr;
    series = open(false);
    ZuCheck(series);
    if (!series) return;
    ZmRef<ByteColumn::Reader> reader;
    auto checked = ZmBlock<bool>{}([s = series.ptr(), &store, &reader, purge](auto done) {
      s->run([s, &store, &reader, purge, done]() mutable {
	reader = s->seek<true>(0, [
	  s, &store, &reader, purge, done, i = 0U, ok = true
	](ZuBSpan value) mutable {
	  ok = ok && value.length() == 4093 && value[0] == uint8_t(i) &&
	    value[4092] == uint8_t(i >> 8);
	  if (i++ != IndexBlkSize) return;
	  if (purge) {
	    store.colCatalog()->update(ZmRef{s->dbColumn()},
	      [s, &reader, &ok](ZdbRow<DB::Column> *row) {
		reader->purge();
		const bool kept = row && !s->head() && !s->firstOffset();
		ok = row && row->commit() && kept && ok;
	      });
	    reader->purge();
	  }
	  const auto head = purge ? IndexBlkSize : 0;
	  ok = ok && s->head() == head && s->firstOffset() == head;
	  reader->stop([ok, done]() mutable { done(ok); });
	}, [done](Event) mutable { done(false); });
	reader->purge();
	if (reader->offset() || s->head() || s->firstOffset()) {
	  reader->stop([done]() mutable { done(false); });
	  return;
	}
	reader->seekFwd(1);
	reader->purge();
	if (reader->offset() != 1 || s->head() || s->firstOffset()) {
	  reader->stop([done]() mutable { done(false); });
	  return;
	}
	reader->seekFwd(0);
	reader->resume();
      });
    });
    ZuCheck(checked);
    if (!checked) return;
  }
  series = nullptr;
  series = open(false);
  ZuCheck(series && ZmBlock<bool>{}([s = series.ptr()](auto done) {
    s->run([s, done]() mutable {
      done(s->head() == IndexBlkSize && s->firstOffset() == IndexBlkSize);
    });
  }));
  series = nullptr;
  ZuCheck(session.stop());
}

struct DirectFailure {
  ZuCSpan		message;
  ZuBSpan		attachment;
};
ZfStruct(, DirectFailure,
  (message,	(Series),	String),
  (attachment,	(Series),	Bytes));

#ifdef Zdf_TEST
struct ReadLoad {
  using Done = ZmFn<void(bool), ZmFnHeapID<"ZdfDB.Test.ReadDone">>;
  enum { Columns = 32, Rows = 1024 };
  using Slots = ZtArray<ZuBSpan, ZtArrayHeapID<"ZdfDB.Test.ReadSlots">>;

  ZdfDB::TestState	state;
  ZdfDB::TestReadFn	held[2 * Columns];
  ZdfDB::ReadCol	select[2 * Columns];
  Slots			slots;
  unsigned		pending = 0;
  unsigned		completed = 0;
  unsigned		errors = 0;
  bool			valid = true;

  ReadLoad() {
    slots.length(2 * Columns * Rows);
    for (unsigned i = 0; i < 2 * Columns; ++i)
      select[i] = {i % Columns, ZuSpan<ZuBSpan>{slots.data() + Rows * i, Rows}};
  }

  void drain() {
    if (!pending || pending != state.counts.readFills) return;
    while (pending) {
      auto fn = ZuMv(held[--pending]);
      fn();
    }
  }

  bool run(ZdfDB::Table *frame, unsigned width, bool cancel = false) {
    using namespace ZdfDB;
    state.counts = {};
    pending = completed = errors = 0;
    valid = true;
    ZmRef<FollowCtrl> reader;
    return ZmBlock<bool>{}([this, frame, width, cancel, &reader](Done done) {
      frame->run([this, frame, width, cancel, &reader, done] {
	testState() = &state;
	auto finish = [this, frame, done] {
	  frame->run([this, done] {
	    testState() = nullptr;
	    state.holdRead = {};
	    done(valid && !pending && !state.counts.readBytes && !state.counts.readFills);
	  });
	};
	state.holdRead = [this, frame, cancel, &reader, finish](TestReadFn fn) {
	  held[pending++] = ZuMv(fn);
	  frame->run([this, cancel, &reader, finish] {
	    if (cancel && pending && !reader->stopped()) {
	      auto offset = reader->stop(finish);
	      valid &= offset == reader->context().next && !reader->context().outRows;
	    }
	    drain();
	  });
	};
	if (cancel) {
	  reader = frame->follow(0, {select, width},
	    [this](FollowCtrl &, ReadRange) { valid = false; }, {},
	    [this, finish](Event) { valid = false; finish(); });
	  return;
	}
	for (unsigned i = 0; i < 2; ++i) {
	  auto base = i * Columns;
	  frame->read(0, {select + base, width},
	    [this, finish, base, width](const TblReaderContext &r) {
	      if (r.error.type()) {
		++errors;
		valid &= !r.outRows;
	      } else {
		valid &= r.inRows == Rows && r.outRows == Rows && r.next == Rows &&
		  !r.rounded && !r.clamped && !r.nulled && !r.zeroed;
		for (unsigned col = 0; col < width; ++col)
		  for (unsigned row = 0; row < Rows; ++row) {
		    auto v = slots[(base + col) * Rows + row];
		    valid &= v.length() == DirectMaxLength && v[0] == uint8_t(row) &&
		      v[DirectMaxLength - 1] == uint8_t(row>>8);
		  }
	      }
	      if (++completed == 2) finish();
	    });
	}
      });
    });
  }
};

static void readLimits(bool cancelOnly)
{
  ZuTestScopeRT(readLimits);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheckRT(ready);
  if (!ready) return;
  auto &store = session.store();
  ZfFactory schema;
  auto columns = cancelOnly ? 1U : unsigned(ReadLoad::Columns);
  auto type = schema.addType(ZfFieldTC::Bytes);
  for (unsigned i = 0; i < columns; ++i) {
    TableString field;
    field << "column" << ZuBoxed(i);
    schema.addField(type, field, ZfVFieldProp::Series());
  }
  schema.finish();
  auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &schema](auto done) {
    store.openTbl({"unit", "read-limits"}, {1, 0, 0}, &schema,
      OpenMode::CreateIfMissing, ZuMv(done));
  });
  ZuCheckRT(frame);
  if (!frame) return;
  auto seeded = ZmBlock<bool>{}([f = frame.ptr(), &schema](ReadLoad::Done done) {
    f->run([f, &schema, done] {
      if (!f->write(&schema, [&schema, done](ZmRef<TblWriter> writer) {
	auto tuple = ZfLocal(&schema);
	uint8_t data[DirectMaxLength]{};
	bool ok = true;
	for (unsigned i = 0; ok && i < ReadLoad::Rows; ++i) {
	  data[0] = uint8_t(i);
	  data[DirectMaxLength - 1] = uint8_t(i>>8);
	  for (unsigned j = 0; j < schema.fields.length(); ++j)
	    schema.fields[j]->set.set<ZfFieldTC::Bytes>(tuple.ptr(), j, data);
	  ok = writer->write(&schema, tuple.ptr());
	}
	writer->stop([ok, done] { done(ok); });
      }, [done](Event) { done(false); })) done(false);
    });
  });
  ZuCheckRT(seeded);
  if (!seeded) return;
  ReadLoad load;
  auto &state = load.state;
  state.readBytes = UINT64_MAX;
  state.readFills = UINT32_MAX;
  if (!cancelOnly) {
    for (auto width : {1U, unsigned(ReadLoad::Columns)}) {
      ZuCheckRT(load.run(frame.ptr(), width) && load.completed == 2 && !load.errors);
      log_("read limits columns=", width, " peak bytes=", state.counts.peakReadBytes,
	" peak fills=", state.counts.peakReadFills);
      ZuCheckRT(state.counts.peakReadFills == 2 * width);
    }
    auto peak = state.counts;
    for (auto delta : {0, 1, -1}) {
      for (bool bytes : {false, true}) {
	state.readBytes = peak.peakReadBytes + (bytes ? delta : 0);
	state.readFills = peak.peakReadFills + (bytes ? 0 : delta);
	ZuCheckRT(load.run(frame.ptr(), ReadLoad::Columns) && load.completed == 2 &&
	  load.errors == unsigned(delta < 0));
      }
    }
  }
  ZuCheckRT(load.run(frame.ptr(), 1, true));
  frame = nullptr;
  ZuCheckRT(session.stop());
}

struct HeldJoin {
  using Writer = ZdfDB::TableWriter<DirectFailure>;

  ZdfDB::TestState		state;
  ZdfDB::TestReadFn		fills[2];
  ZuCSpan			text[1];
  ZuBSpan			bytes[1];
  Writer			writer;
  unsigned			held = 0;
  unsigned			errors = 0;
  bool				inserted = false;
  bool				valid = true;

  bool run(ZdfDB::Table *frame, bool fail) {
    using namespace ZdfDB;
    const ReadCol selection[]{
      {0, ZuSpan<ZuCSpan>{text}}, {1, ZuSpan<ZuBSpan>{bytes}}
    };
    return ZmBlock<bool>{}([this, frame, fail, &selection](ReadLoad::Done done) {
      frame->run([this, frame, fail, &selection, done] {
	auto finish = [this, frame, fail, done] {
	  writer.stop([this, frame, fail, done] {
	    frame->run([this, fail, done] {
	      testState() = nullptr;
	      done(valid && inserted && held == 2 && errors == unsigned(fail) &&
		!state.counts.readBytes && !state.counts.readFills);
	    });
	  });
	};
	if (!frame->write<DirectFailure>([this, frame, fail, &selection, finish](auto w) {
	  writer = ZuMv(w);
	  const uint8_t original[]{1};
	  if (!writer.write({"before", original})) { finish(); return; }
	  testState() = &state;
	  state.holdRead = [this, frame, fail](TestReadFn fn) {
	    fills[held++] = ZuMv(fn);
	    if (held != 2) return;
	    frame->run([this, fail] {
	      state.holdRead = {};
	      if (fail) state.failWrite = 1;
	      const uint8_t replacement[]{2};
	      writer.insertAt(0, {"after", replacement}, [this, fail](LocateResult result) {
		inserted = bool(result.type()) == fail;
		for (auto &resume : fills) {
		  auto fn = ZuMv(resume);
		  fn();
		}
	      });
	    });
	  };
	  frame->read(0, selection, [
	    this, frame, fail, &selection, finish
	  ](const TblReaderContext &r) {
	    if (!fail) {
	      valid &= !r.error.type() && r.inRows == 1 && r.outRows == 1 && r.next == 1 &&
		text[0] == "after" && bytes[0].length() == 1 && bytes[0][0] == 2;
	      finish();
	      return;
	    }
	    valid &= r.error.type() && !r.outRows;
	    frame->read(0, {selection, 1}, [this, finish](const TblReaderContext &r) {
	      valid &= r.error.type() && !r.outRows;
	      finish();
	    });
	  });
	}, [this, done](Event) {
	  ++errors;
	  if (writer.stopped() && !held) done(false);
	})) done(false);
      });
    });
  }
};

static void delayedJoin(bool fail)
{
  ZuTestScope(delayedJoin);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store](auto done) {
    store.openTbl({"unit", "delayed-join"}, {1, 0, 0}, ZfSchema<DirectFailure>::instance(),
      OpenMode::CreateIfMissing, ZuMv(done));
  });
  HeldJoin join;
  ZuCheck(frame && join.run(frame.ptr(), fail));
  frame = nullptr;
  ZuCheck(session.stop());
}

static void frameVisits()
{
  ZuTestScope(frameVisits);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  auto series = ZmBlock<ZmRef<ByteColumn>>{}([&store](auto done) {
    store.openByteColumn<true>(0, "frame-visits", ZuMv(done));
  });
  ZuCheck(series);
  if (!series) return;

  TestState local;
  ZuBSpan activeValue[1];
  auto seeded = ZmBlock<bool>{}([s = series.ptr(), &local, &activeValue](auto done) {
    s->run([s, &local, &activeValue, done]() mutable {
      if (!s->write([s, &local, &activeValue, done](auto writer) {
	testState() = &local;
	bool ok = true;
	for (unsigned i = 0; i < DirectMaxCount && ok; ++i) ok = writer->write({});
	s->read(0, activeValue, [writer, &local, done, ok](ReadResult result) mutable {
	  const auto &counts = local.counts;
	  bool valid = ok && !result.type() && result.p<0>().next == 1 &&
	    !counts.checkedFrames && counts.trustedFrames == 1 && !counts.appendCopies &&
	    !counts.stageGrowth && !counts.placementRetries;
	  testState() = nullptr;
	  writer->stop([valid, done]() mutable { done(valid); });
	});
      }, [](Event) {})) done(false);
    });
  });
  ZuCheck(seeded);
  if (seeded)
    for (Offset first : {Offset{0}, Offset{DirectMaxCount - 1}}) {
      TestState metrics;
      ZuBSpan value[1];
      auto read = ZmBlock<bool>{}([s = series.ptr(), first, &value, &metrics](auto done) {
	s->run([s, first, &value, &metrics, done] {
	  s->store()->blkDataTbl()->evict<0>(s->shard(), ZuFwdTuple(s->id(), BlkOffset{0}));
	  testState() = &metrics;
	  s->read(first, value, [first, &value, done](ReadResult result) mutable {
	    testState() = nullptr;
	    done(!result.type() && result.p<0>().next == first + 1 && !value[0]);
	  });
	});
      });
      ZuCheck(read && metrics.counts.checkedFrames == DirectMaxCount &&
	metrics.counts.trustedFrames == 1 && !metrics.counts.pins && !metrics.counts.unpins);
      log_("stored null block offset=", first, " checked=", metrics.counts.checkedFrames,
	" delivered=", metrics.counts.trustedFrames);
    }
  series = nullptr;
  ZuCheck(session.stop());
}

static void pinWorkload(unsigned count, bool packed)
{
  ZuTestScope(pinWorkload);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store](auto done) {
    store.openTbl({"unit", "pin-work"}, {1, 0, 0}, ZfSchema<DirectFailure>::instance(),
      OpenMode::CreateIfMissing, ZuMv(done));
  });
  ZuCheck(frame);
  if (!frame) return;

  enum { Capacity = 256 };
  using Write = TableWriter<DirectFailure>;
  using Done = ZmFn<void(bool), ZmFnHeapID<"ZdfDB.Test.PinWorkDone">>;
  ZuCSpan text[Capacity + 1];
  ZuBSpan bytes[Capacity + 1], repeated[Capacity];
  const ReadCol select[]{
    {1, ZuSpan<ZuBSpan>{bytes, count + 1}},
    {0, ZuSpan<ZuCSpan>{text, count + 1}},
    {1, ZuSpan<ZuBSpan>{repeated, count}}
  };
  // A full first block forces rollover on a null. The next block holds
  // both halves of the shorter subscription's workload.
  auto length = [count, packed](unsigned i) -> unsigned {
    if (!packed || !i) return DirectMaxLength;
    return i == 1 || i == (count>>1) ? 0 : 1;
  };
  auto matches = [count, length, &text, &bytes, &repeated](ReadRange range) {
    if (range.filled != count || range.next != count + 1) return false;
    for (unsigned i = 0; i < count; ++i) {
      auto n = length(i);
      if (bytes[i].length() != n || text[i].length() != n ||
	  repeated[i].data() != bytes[i].data() ||
	  (n && (bytes[i][0] != uint8_t(i) || uint8_t(text[i][0]) != uint8_t(i)))) return false;
    }
    return true;
  };

  Write writer;
  ZmRef<FollowCtrl> follower;
  TestState metrics;
  auto primed = ZmBlock<bool>{}([f = frame.ptr(), &writer, &metrics](Done done) {
    f->run([f, &writer, &metrics, done] {
      if (!f->write<DirectFailure>([&writer, &metrics, done](Write ready) {
	writer = ZuMv(ready);
	uint8_t value[DirectMaxLength]{};
	testState() = &metrics;
	bool ok = writer.write({{reinterpret_cast<const char *>(value), sizeof(value)}, value});
	testState() = nullptr;
	done(ok);
      }, [](Event) {})) done(false);
    });
  });
  ZuCheck(primed && metrics.counts.stageGrowth == 2);
  if (!primed) return;

  unsigned deliveries = 0, errors = 0;
  bool caughtUp = false;
  auto followed = ZmBlock<bool>{}([
    f = frame.ptr(), &select, &follower, &deliveries, &matches, &caughtUp, &errors
  ](Done done) {
    f->run([f, &select, &follower, &deliveries, &matches, &caughtUp, &errors, done] {
      follower = f->follow(MaxOffset, select,
	[&deliveries, &matches](FollowCtrl &, ReadRange range) {
	  deliveries += matches(range);
	}, [&caughtUp] { caughtUp = true; }, [&errors](Event) { ++errors; });
      f->run([&caughtUp, &errors, done] { done(caughtUp && !errors); });
    });
  });
  ZuCheck(followed);
  if (!followed) return;

  ZmRef<FollowCtrl> shorter;
  ZuBSpan half[Capacity>>1];
  unsigned batches = 0;
  if (packed) {
    auto subscribed = ZmBlock<bool>{}([
      f = frame.ptr(), &shorter, &half, &batches, &errors, count, length
    ](Done done) {
      f->run([f, &shorter, &half, &batches, &errors, count, length, done] {
	const ReadCol selection[]{{1, ZuSpan<ZuBSpan>{half, count>>1}}};
	shorter = f->follow(MaxOffset, selection,
	  [&half, &batches, count, length](FollowCtrl &, ReadRange range) {
	    auto first = batches * (count>>1);
	    if (range.filled != (count>>1) || range.next != first + range.filled + 1) return;
	    for (unsigned i = 0; i < range.filled; ++i) {
	      auto n = length(first + i);
	      if (half[i].length() != n || (n && half[i][0] != uint8_t(first + i))) return;
	    }
	    ++batches;
	  }, {}, [&errors](Event) { ++errors; });
	f->run([&shorter, done] { done(shorter && !shorter->stopped()); });
      });
    });
    ZuCheck(subscribed);
  }

  const auto live = ZmBlock<TestCounts>{}([
    f = frame.ptr(), &writer, &follower, &shorter, &metrics, count, length
  ](auto done) {
    f->run([&writer, &follower, &shorter, &metrics, count, length, done]() mutable {
      metrics.counts = {};
      testState() = &metrics;
      uint8_t bytes[DirectMaxLength]{};
      for (unsigned i = 0; i < count; ++i) {
	bytes[0] = uint8_t(i);
	auto n = length(i);
	if (!writer.write({{reinterpret_cast<const char *>(bytes), n}, {bytes, n}})) break;
      }
      if (shorter) shorter->stop();
      follower->stop([&metrics, done]() mutable {
	testState() = nullptr;
	done(metrics.counts);
      });
    });
  });
  auto copies = packed ? 2 * (count - 2) : 2 * count;
  auto size = packed ? 2 * (DirectMaxLength + count - 3) : copies * DirectMaxLength;
  auto blocks = packed ? 4U : 2 * count;
  // The shorter subscriber borrows two blocks, then the second block again.
  auto batchPins = blocks + (packed ? 3 : 0);
  ZuCheck(deliveries == 1 && batches == (packed ? 2 : 0) && !errors &&
    live.appendCopies == copies && live.appendBytes == size && live.stageCopies == copies &&
    live.stageBytes == size && !live.stageGrowth && !live.compressions &&
    live.placementRetries == blocks && !live.checkedFrames && !live.trustedFrames);
  ZuCheck(live.pins == copies + batchPins && live.unpins == live.pins);

  const auto reread = ZmBlock<bool>{}([
    f = frame.ptr(), &select, &matches, &metrics
  ](Done done) {
    f->run([f, &select, &matches, &metrics, done] {
      metrics.counts = {};
      testState() = &metrics;
      f->read(1, select, [f, &matches, done](const TblReaderContext &result) {
	bool ok = !result.error.type() && matches({result.outRows, result.next});
	f->run([ok, done] {
	  testState() = nullptr;
	  done(ok);
	});
      });
    });
  });
  const auto &replay = metrics.counts;
  ZuCheck(reread && replay.pins == blocks && replay.unpins == replay.pins &&
    !replay.checkedFrames && replay.trustedFrames == 2 * count);
  log_("direct delivery rows=", count, " blocks=", blocks, " live pins=", live.pins,
    " live unpins=", live.unpins, " replay pins=", replay.pins,
    " replay unpins=", replay.unpins, " staging growth=", live.stageGrowth);
  ZuCheck(ZmBlock<bool>{}([f = frame.ptr(), &writer](Done done) {
    f->run([&writer, done] { writer.stop([done] { done(true); }); });
  }));
  shorter = nullptr;
  follower = nullptr;
  frame = nullptr;
  ZuCheck(session.stop());
}
#endif

static void directReadFailure()
{
  ZuTestScope(directReadFailure);
  using namespace ZdfDB;
  Session session;
  auto ready = session.start() && session.open().ok;
  ZuCheck(ready);
  if (!ready) return;
  auto &store = session.store();
  const TableKey key{"unit", "directFailure"};
  auto frame = ZmBlock<ZmRef<ZdfDB::Table>>{}([&store, &key](auto done) {
    store.openTbl(key, {1, 0, 0}, ZfSchema<DirectFailure>::instance(),
      OpenMode::CreateIfMissing, ZuMv(done));
  });
  ZuCheck(frame);
  if (!frame) return;
  using Complete = ZmFn<void(bool), ZmFnHeapID<"ZdfOpenFailureTest.DirectRead">>;
  bool acquired = false;
  auto seeded = ZmBlock<bool>{}([frame, &acquired](Complete done) {
    frame->run([frame, &acquired, done] {
      bool accepted = frame->write<DirectFailure>([&acquired, done](
	TableWriter<DirectFailure> writer
      ) {
	acquired = true;
	const uint8_t value[]{0xff};
	auto ok = writer.write({"readable", value}) && writer.write({"still readable", value});
	writer.stop([done, ok] { done(ok); });
      }, [&acquired, done](Event) { if (!acquired) done(false); });
      if (!accepted) done(false);
    });
  });
  ZuCheck(seeded);
  if (!seeded) return;
  auto table = store.blkDataTbl();
  unsigned completions = 0;
  ZuCSpan messages[1];
  ZuBSpan attachments[1];
  ZuCheck(ZmBlock<bool>{}([frame, table, &messages, &attachments, &completions](Complete done) {
    frame->run([frame, table, &messages, &attachments, &completions, done] {
      auto text = frame->column<StrColumn>(0);
      auto bytes = frame->column<ByteColumn>(1);
      if (!text || !bytes) { done(false); return; }
      table->findUpd<0>(frame->shard(), ZuFwdTuple(bytes->id(), BlkOffset(0)),
	[frame, table, text, &messages, &attachments, &completions, done](
	  ZdbRow<DB::BlkData> *row
	) {
	  if (!row) { done(false); return; }
	  row->data().buf[DirectPrefix + 1] = 0xff;
	  if (!row->commit()) { done(false); return; }
	  table->evict(row);
	  table->find<0>(frame->shard(), ZuFwdTuple(text->id(), BlkOffset(0)),
	    [frame, &messages, &attachments, &completions, done](ZdbRowRef<DB::BlkData> first) {
	      if (!first || first->pinned()) { done(false); return; }
	      const ReadCol selection[]{
		{0, ZuSpan<ZuCSpan>{messages}}, {1, ZuSpan<ZuBSpan>{attachments}}
	      };
	      frame->read(0, selection,
		[frame, first, &completions, done](const TblReaderContext &result) {
		  ++completions;
		  bool error = false;
		  if (result.error.is<Event>()) {
		    auto msg = ZeString{} << result.error.p<Event>();
		    error = ZuCSpan{msg}.find("validate direct block failed at offset 1") >= 0;
		  }
		  frame->run([first, &completions, done, error] {
		    done(error && completions == 1 && !first->pinned());
		  });
		});
	    });
	});
    });
  }));
}

static void cases()
{
  ZuTestScopeRT(cases);
#ifdef Zdf_TEST
  const bool direct = ZuCSpan{getenv("ZDF_TEST_DIRECT")} == "1";
#else
  const bool direct = false;
#endif
  if (!direct) {
    ZuTestCallRT(compression, 1);
    ZuTestCallRT(compression, 2);
    ZuTestCallRT(compression, ZdfDB::MaxBlkCount<<1);
    ZuTestCallRT(compression, 1, true);
    ZuTestCallRT(dictScan);
    ZuTestCallRT(invalidEntry, 2, "ARCX");
    ZuTestCallRT(invalidEntry, 1, "XNAS");
    ZuTestCallRT(invalidEntry, 1, "");
    ZuTestCallRT(missingCode);
    ZuTestCallRT(dictBackend);
#ifdef ZmHeap_DEBUG
    ZuTestCallRT(dictReject);
#endif
    ZuTestCallRT(startup);
    ZuTestCallRT(catalog);
    ZuTestCallRT(index<true>);
    ZuTestCallRT(index<false>);
  }
  ZuTestCallRT(directIndexFailure);
  ZuTestCallRT(directSaveFailure, true);
  ZuTestCallRT(directSaveFailure, false);
#ifdef Zdf_TEST
  ZuTestCallRT(frameVisits);
  ZuTestCallRT(delayedJoin, false);
  ZuTestCallRT(delayedJoin, true);
  ZuTestCallRT(readLimits, direct);
  ZuTestCallRT(pinWorkload, 128, false);
  ZuTestCallRT(pinWorkload, 256, false);
  ZuTestCallRT(pinWorkload, 128, true);
  ZuTestCallRT(pinWorkload, 256, true);
  ZuTestCallRT(concurrentSaves);
  ZuTestCallRT(saveOwner, -1);
  ZuTestCallRT(saveOwner, 0);
  ZuTestCallRT(saveOwner, 1);
  ZuTestCallRT(overlappingSaves, 1);
  ZuTestCallRT(overlappingSaves, 16);
  ZuTestCallRT(overlappingSaves, 64);
  ZuTestCallRT(overlappingSaves, 16, SaveResult::Reject);
  ZuTestCallRT(overlappingSaves, 16, SaveResult::Dispose);
  ZuTestCallRT(overlappingSaves, 16, SaveResult::LateRollover);
#endif
  ZuTestCallRT(directReadFailure);
  if (!direct) {
    ZuTestCallRT(directWideIndex);
    ZuTestCallRT(directPausedPurge);
    ZuTestCallRT(directMeasurements);
    ZuTestCallRT(blockSave, SaveFault::AbortedPayload);
    ZuTestCallRT(blockSave, SaveFault::MissingHeader);
    ZuTestCallRT(blockSave, SaveFault::Rollover);
    ZuTestCallRT(blockSave, SaveFault::Backend);
    ZuTestCallRT(splitSave);
    ZuTestCallRT(reopenHandles);
    ZuTestCallRT(seriesLimit);
  }
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfOpenFailureTest");
  parse(argc, argv);
  ZuTestMain();
  ZiLog::start();
  ZuTestCall(cases);
  ZiLog::stop();
}

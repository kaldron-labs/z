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
#include <zof/ZdfStore.hh>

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

struct DecimalFrame {
  ZuDecimal	value;
};
ZfStruct(, DecimalFrame, (value, (Series), Decimal));

struct Fault {
  enum {
    None, Startup, Catalog, IntIndex, DecimalIndex, FirstPayload, BlockWrite,
    Measure, DictScan, DictWrite
  };
};

// Observe the shard's submissions after local commit. Each sample uses a
// fresh store with one series. Charge the nested FlatBuffer, excluding the
// replication envelope. The compression samples never rewrite a block.
struct DictWrites {
  int128_t		last = 0;
  Zdf::BlkOffset	block = 0;
  Zdf::SeriesID		id = 0;
  unsigned		period = 0;
  unsigned		count = 0;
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
      id = Zfb::view<Zdf::DB::Series>(data).get<Zdf::DB::ZfField(Series, id)>();
    } else if (table == "zdf.dict") {
      auto row = Zfb::view<Zdf::DB::Dict>(data);
      ordered &= row.get<Zdf::DB::ZfField(Dict, seriesID)>() == id &&
	row.get<Zdf::DB::ZfField(Dict, code)>() == entries;
      ++entries;
      text += row.get<Zdf::DB::ZfField(Dict, text)>().length();
    } else if (table == "zdf.blk_int") {
      auto row = Zfb::view<Zdf::DB::BlkInt>(data);
      block = row.get<Zdf::DB::ZfField(BlkInt, blkOffset)>();
      count = row.get<Zdf::DB::ZfField(BlkInt, count)>();
      last = row.get<Zdf::DB::ZfField(BlkInt, last)>();
      ordered &= row.get<Zdf::DB::ZfField(BlkInt, seriesID)>() == id && known(last);
    } else if (table == "zdf.blk_data") {
      auto row = Zfb::view<Zdf::DB::BlkData>(data);
      ordered &= row.get<Zdf::DB::ZfField(BlkData, seriesID)>() == id &&
	row.get<Zdf::DB::ZfField(BlkData, blkOffset)>() == block;
      auto payload = row.get<Zdf::DB::ZfField(BlkData, buf)>();
      ++payloads;
      codes += payload.length();
      Zdf::IntDecoder decoder{payload.data(), payload.data() + payload.length()};
      int128_t code = 0;
      while (decoder.read(code)) {
	ordered &= known(code);
	if (period) ordered &= code == (values + decoder.offset() - 1) % period;
      }
      values += decoder.offset();
      ordered &= count && decoder.offset() == count && code == last;
      count = 0;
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
  static unsigned rows() { return m_rows; }
  static void measure(unsigned period) {
    m_writes = DictWrites{.period = period};
    arm(Fault::Measure);
  }
  static const DictWrites &writes() { return m_writes; }
  static void stale(Zdf::Store *store) { m_stale = store; }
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
    if (m_fault == Fault::Measure) m_writes.record(buf);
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
      store()->run([buf = ZuMv(buf), fn = ZuMv(fn)]() mutable {
	fn(ZuMv(buf), Zdb_::CommitResult{
	  ZeEXCEPT(Error, "ZdfOpenFailureTest", "block write failure")});
      });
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
      id() == "zdf.blk_decimal" ? Fault::DecimalIndex : Fault::None;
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
  static inline DictWrites		m_writes;
  static inline Zdf::Store		*m_stale = nullptr;
  static inline Zdf::StopFn		m_fail;
  static inline ZmAtomic<int>		m_fault = Fault::None;
  static inline ZmAtomic<unsigned>	m_rows = 0;
};

class Session {
  class DB : public Zdb {
  friend ZuStringT<"ZdfOpenFailureTest.DB"> ZmHeapID(DB *);

  public:
    DB(Zdf::Store *store) : m_store{store} { }
    void up() { m_ready.post(); }
    void wait() { m_ready.wait(); }
    void down(bool failed) {
      m_store->close();
      if (failed) { ++m_failures; m_down.post(); }
    }
    bool waitDown() { return !m_down.timedwait(Zm::now(5)); }
    unsigned failures() const { return m_failures; }

  private:
    Zdf::Store		*m_store;
    ZmSemaphore		m_ready;
    ZmSemaphore		m_down;
    ZmAtomic<unsigned>	m_failures = 0;
  };

public:
  struct Result {
    bool		ok;
    unsigned		failures;
    Zdf::SeriesID	seriesID = 0;
  };

  bool start()
  {
    FaultTable::arm(Fault::None);
    auto cf = zdftest::testCf({}, {}, false, true);
    auto fields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    m_mx = new ZiMultiplex{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
    ZdbCf dbCf{fields.zdb.p<const ZfCf::AnyNode *>()};
    auto limits = Zdf::Store::dbCf(cf, dbCf);
    m_db = new DB{&m_store};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->up(); },
      .downFn = [](Zdb *db, bool failed) { static_cast<DB *>(db)->down(failed); }
    }, ZmRef<Zdb_::Store>{new ZdbMem::Store_<FaultTable>{}});
    m_store.init(m_db, limits);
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

  template <typename Tuple = Frame, typename Decoder = Zdf::IntDecoder>
  Result openDF(const Zdf::FrameKey &key, bool create)
  {
    return ZmBlock<Result>{}([this, &key, create](auto done) {
      Zdf::Store::OpenDFFn fn = [this, done](ZmRef<Zdf::DataFrame> frame) mutable {
	Zdf::SeriesID id = 0;
	if (frame) {
	  auto series = frame->series<Zdf::Series<Decoder>>(0);
	  if (series) id = series->id();
	}
	bool ok = bool(frame);
	frame = nullptr;
	done(Result{ok, m_db->failures(), id});
      };
      if (create)
	m_store.openDF(key, {1, 0, 0}, ZfSchema<Tuple>::instance(),
	  Zdf::OpenMode::CreateIfMissing, ZuMv(fn));
      else
	m_store.openDF(key, ZuMv(fn));
    });
  }

  template <typename Row>
  bool insert(Zdf::Shard shard, ZdbTable<Row> *table, Row data)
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

  Zdf::Store &store() { return m_store; }

private:
  Zdf::Store		m_store;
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
  ZuCheck(session.insert(0, store.seriesTbl(), Zdf::DB::Series{
    .id = 41, .name = "standalone", .type = Zdf::SeriesType::Decimal, .epoch = ZuTime{0}
  }));
  FaultTable::arm(Fault::Startup);
  auto result = session.open();
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(FaultTable::rows() == 1 && !store.frameTbl()->count());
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
  Zdf::FrameKey key{"failure", "catalog"};
  auto missing = session.openDF(key, false);
  ZuCheck(!missing.ok && !missing.failures);
  FaultTable::arm(Fault::Catalog);
  auto result = session.openDF(key, true);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(!store.frameTbl()->count() && !store.seriesTbl()->count());
  result = session.openDF(key, true);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(session.stop());
}

template <bool Integer>
static void index()
{
  ZuTestScope(index);
  using namespace Zdf;
  using Tuple = ZuIf<Integer, Frame, DecimalFrame>;
  using Decoder = ZuIf<Integer, IntDecoder, DecimalDecoder>;
  using Block = ZuIf<Integer, DB::BlkInt, DB::BlkDecimal>;
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  auto opened = session.open();
  ZuCheck(opened.ok && !opened.failures);
  FrameKey key{"failure", "index"};
  auto created = session.openDF<Tuple, Decoder>(key, true);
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
  auto result = session.openDF<Tuple, Decoder>(key, false);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(FaultTable::rows() == 1);
  ZuCheck(store.frameTbl()->count() == 1 && store.seriesTbl()->count() == 1);
  ZuCheck(table->count() == 1);
  ZuCheck(session.stop());
}

class StringTest : public Session {
public:
  bool series() {
    m_writer = nullptr;
    m_series = nullptr;
    m_series = ZmBlock<ZmRef<Zdf::StringSeries>>{}([this](auto done) {
      store().openStringSeries<true>(0, "labels", [this, done](auto series) mutable {
	++m_opens;
	done(ZuMv(series));
      });
    });
    return !!m_series;
  }
  unsigned opens() const { return m_opens; }
  Zdf::SeriesID id() const { return m_series->id(); }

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
    using namespace Zdf;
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
    using namespace Zdf;
    return ZmBlock<bool>{}([this](auto done) {
      m_series->run([this, done] {
	auto key = ZuTuple<SeriesID, uint32_t>{id(), 1};
	store().dictTbl()->findDel<0>(0, key, [done](ZdbRow<Zdf::DB::Dict> *row) mutable {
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
    using namespace Zdf;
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
  ZmRef<Zdf::StringSeries>		m_series;
  ZmRef<Zdf::StringSeries::Writer>	m_writer;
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
      if (hash->telKey().p<0>() != "Zdf.Dict") return;
      Ztc::HashTelemetry data;
      hash->telemetry(data);
      self->slots += uint64_t(1)<<data.bits;
    }});
    Ztc::HeapMgr::all({this, [](DictHeap *self, Ztc::Heap *heap) {
      Ztc::HeapTelemetry data;
      heap->telemetry(data);
      if (data.id == "Zdf.Dict.Node") {
	self->nodes += data.allocated() * data.size;
	self->nodePeak = data.globalHeapMax;
      } else if (data.id == "Zdf.Dict.Views") {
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
  bool ok = test.series() && test.acquire() && test.sample(entries, split);
  ZuCheck(ok);
  if (!ok) return;
  auto &w = FaultTable::writes();
  ZuCheck(w.id && w.ordered && w.entries == entries + split && w.text == (w.entries<<2));
  enum { Values = Zdf::MaxBlkCount<<1, Text = Values<<2 };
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
  bool ready = test.start() && test.open().ok && test.series();
  ZuCheck(ready);
  if (!ready) return;
  auto &store = test.store();
  // An accepted but unreferenced row survives a failed open and can be reused.
  ZuCheck(test.insert(0, store.dictTbl(), Zdf::DB::Dict{test.id(), 0, "XNAS"}));
  FaultTable::stale(&store);
  ZuCheck(!test.series() && test.opens() == 2);
  ZuCheck(test.open().ok && test.series() && test.acquire() && test.sample(1, false));
  ZuCheck(store.dictTbl()->count() == 1);
  FaultTable::arm(Fault::DictScan);
  ZuCheck(!test.series() && test.opens() == 4);
  ZuCheck(test.waitDown() && FaultTable::rows() == 1 && store.dictTbl()->count() == 1);
}

static void invalidEntry(unsigned code, ZuCSpan text)
{
  ZuTestScope(invalidEntry);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.series();
  ZuCheck(ready);
  if (!ready) return;
  auto table = test.store().dictTbl();
  ZuCheck(test.insert(0, table, Zdf::DB::Dict{test.id(), 0, "XNAS"}));
  ZuCheck(test.insert(0, table, Zdf::DB::Dict{test.id(), code, Zdf::DictString{text}}));
  ZuCheck(!test.series() && test.opens() == 2 && table->count() == 2);
}

static void missingCode()
{
  ZuTestScope(missingCode);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.series() && test.acquire() &&
    test.sample(2, false) && test.dropCode();
  ZuCheck(ready);
  if (!ready) return;
  ZuCheck(test.series() && test.missing() && test.missingReplay());
}

static void dictBackend()
{
  ZuTestScope(dictBackend);
  StringTest test;
  bool ready = test.start() && test.open().ok && test.series() && test.acquire();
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
  (venue,	(Series),	String),
  (other,	(Series),	Int64),
  (second,	(Series),	String));

class BlockSaveTest : public Session {
public:
  explicit BlockSaveTest(ZfVSchema *schema = ZfSchema<Pair>::instance()) :
    m_schema{schema} { }

  bool openFrame() {
    Zdf::FrameKey key{"failure", "block"};
    m_frame = ZmBlock<ZmRef<Zdf::DataFrame>>{}([this, &key](auto done) {
      store().openDF(key, {1, 0, 0}, m_schema, Zdf::OpenMode::CreateIfMissing, done);
    });
    return !!m_frame;
  }

  bool acquire() {
    m_writer = nullptr;
    ZmBlock<>{}([this](auto done) {
      m_frame->run([this, done]() mutable {
	if (!m_frame->write(m_schema, [this, done](ZmRef<Zdf::DFWriter> w) mutable {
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
      m_frame->run([this, count, done] {
	Pair tuple{7};
	bool ok = true;
	for (unsigned i = 0; i < count && ok; ++i) ok = m_writer->write(m_schema, &tuple);
	m_writer->stop([ok, done]() mutable { done(ok); });
      });
    });
  }

  void subscribe() {
    using namespace Zdf;
    ZmBlock<>{}([this](auto done) {
      m_frame->run([this, done]() mutable {
	const SeriesIndex ids[]{1};
	m_follow = m_frame->follow(MaxOffset, ids,
	  [this](auto &, Offset, const ZfVTuple &) { ++m_deliveries; }, {},
	  [this](ZeException) { ++m_readErrors; });
	m_follow->pause();
	auto other = m_frame->series<Series<IntDecoder>>(1);
	m_reader = other->seek<true>(0,
	  [this](auto &, int128_t) { ++m_deliveries; return true; },
	  [this](ZeException) { ++m_readErrors; });
	done();
      });
    });
  }

  bool closed() {
    using namespace Zdf;
    return ZmBlock<bool>{}([this](auto done) {
      m_frame->run([this, done]() mutable {
	auto other = m_frame->series<Series<IntDecoder>>(1);
	if (m_follow) {
	  m_follow->resume();
	  m_reader->resume();
	}
	other->read(0, {}, [this](ReadResult r) { m_rejections += r.type() != 0; });
	other->locate(0, [this](LocateResult r) { m_rejections += r.type() != 0; });
	other->write([](auto w) { w->stop(); }, [this](ZeException) { ++m_rejections; });
	m_frame->read(m_schema, 0, 0, [](Offset, ZuTime, const void *) {},
	  [this](ReadResult r) { m_rejections += r.type() != 0; });
	m_frame->write(m_schema, [](auto w) { w->stop(); },
	  [this](ZeException) { ++m_rejections; });
	bool closed = !m_frame->opened() && !other->opened() && m_frame->count() == MaxOffset &&
	  other->count() == MaxOffset && m_rejections == 5;
	if (!m_follow) { done(closed); return; }
	m_frame->run([this, closed, done]() mutable {
	  done(closed && m_readErrors == 2 && !m_deliveries &&
	    m_follow->stopped() && m_reader->failed());
	});
      });
    });
  }

  bool reopen() {
    auto old = m_frame;
    store().close();
    if (!open().ok || !openFrame()) return false;
    return ZmBlock<bool>{}([this, &old](auto done) {
      m_frame->run([this, old, done]() mutable {
	auto component = old->series<Zdf::Series<Zdf::IntDecoder>>(1);
	done(old.ptr() != m_frame.ptr() && !old->opened() && !component->opened() &&
	  old->count() == Zdf::MaxOffset && m_frame->opened() && m_frame->count() == 1);
      });
    });
  }

#ifdef ZmHeap_DEBUG
  bool injectDict() {
    using namespace Zdf;
    return ZmBlock<bool>{}([this](auto done) {
      m_frame->run([this, done] {
	// A duplicate key is idempotent. To force a local rejection, consume
	// the pending update number with a nested insert while constructing a Zdb record.
	// Warm the allocation class before arming its debug trace.
	constexpr char text[] = "a-venue-name-longer-than-an-inline-string";
	DictString warm{ZuCSpan{text}};
	static BlockSaveTest *test;
	test = this;
	ZmHeapMgr::trace("Zdf.Dict.String", [](ZuCSpan, unsigned) {
	  auto first = test->m_frame->series<StringSeries>(0);
	  if (!first->dictEntries()) return; // still staging the inputs
	  auto table = test->store().dictTbl();
	  ZdbRowRef<Zdf::DB::Dict> row = new ZdbRow<Zdf::DB::Dict>{table, Shard(first->shard())};
	  table->insert(ZuMv(row), [id = first->id()](ZdbRow<Zdf::DB::Dict> *row) {
	    if (!row) return;
	    new (row->ptr_()) Zdf::DB::Dict{id, 1, "unused"};
	    row->commit();
	  });
	}, nullptr);
	Venues tuple{"XNAS", 7, text};
	bool rejected = !m_writer->write(m_schema, &tuple);
	ZmHeapMgr::trace("Zdf.Dict.String", nullptr, nullptr);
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
    using namespace Zdf;
    return ZmBlock<bool>{}([this](auto done) {
      m_frame->run([this, done]() mutable {
	auto series = m_frame->series<Series<IntDecoder>>(1);
	// Reject the replacement after the split has moved the live tail.
	auto key = ZuTuple<SeriesID, BlkOffset>{series->id(), 0};
	store().blkIntTbl()->findDel<0>(series->shard(), key, [
	  this, done
	](ZdbRow<Zdf::DB::BlkInt> *row) mutable {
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
    using namespace Zdf;
    return ZmBlock<bool>{}([this, fault](auto done) {
      m_frame->run([this, fault, done]() mutable {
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
	    done(injected && m_writer->failed() == local && m_errors == unsigned(local) &&
	      !m_writer->write(m_schema, &tuple));
	  });
	};
	auto series = m_frame->series<Series<IntDecoder>>(0);
	auto key = ZuTuple<SeriesID, BlkOffset>{series->id(), 0};
	if (fault == SaveFault::Backend) {
	  FaultTable::arm(Fault::FirstPayload);
	  stop(true);
	} else if (fault == SaveFault::AbortedPayload) {
	  store().blkDataTbl()->findUpd<0>(series->shard(), key,
	    [stop](ZdbRow<Zdf::DB::BlkData> *row) {
	      stop(row && row->pinned() && row->abort());
	    });
	} else {
	  store().blkIntTbl()->findDel<0>(series->shard(), key,
	    [stop](ZdbRow<Zdf::DB::BlkInt> *row) { stop(row && row->commit()); });
	}
      });
    });
  }

private:
  ZfVSchema				*m_schema;
  ZmRef<Zdf::DataFrame>			m_frame;
  ZmRef<Zdf::DFWriter>			m_writer;
  ZmRef<Zdf::FollowCtrl>		m_follow;
  ZmRef<Zdf::Reader<Zdf::IntDecoder>>	m_reader;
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
  bool ready = test.start() && test.open().ok && test.openFrame() && test.acquire();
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
  bool ready = test.start() && test.open().ok && test.openFrame() &&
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
  bool ready = test.start() && test.open().ok && test.openFrame() &&
    test.acquire() && test.seed(Zdf::MaxBlkCount + 1) && test.acquire();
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
  bool ready = test.start() && test.open().ok && test.openFrame() &&
    test.acquire() && test.seed();
  ZuCheck(ready);
  if (ready) ZuCheck(test.reopen());
}

static void seriesLimit()
{
  ZuTestScope(seriesLimit);
  using namespace Zdf;
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  constexpr auto limit = ZuCmp<SeriesID>::maximum();
  ZuCheck(session.insert(0, store.seriesTbl(), DB::Series{
    .id = limit - 1, .name = "penultimate", .type = SeriesType::Decimal, .epoch = ZuTime{0}
  }));
  auto opened = session.open();
  ZuCheck(opened.ok && !opened.failures);
  if (!opened.ok) return;

  constexpr const char *names[]{"contender0", "contender1"};
  SeriesID ids[2]{};
  ZmSemaphore complete;
  for (Shard shard = 0; shard < 2; ++shard)
    store.openSeries<DecimalDecoder, true>(shard, names[shard],
      [shard, &ids, &complete](auto series) {
	if (series) ids[shard] = series->id();
	complete.post();
      });
  complete.wait();
  complete.wait();
  ZuCheck((ids[0] == limit && !ids[1]) || (ids[1] == limit && !ids[0]));
  ZuCheck(store.seriesTbl()->count() == 2);
  auto existing = ZmBlock<SeriesID>{}([&store](auto done) {
    store.openSeries<DecimalDecoder, true>(0, "penultimate", [done](auto series) mutable {
      done(series ? series->id() : 0);
    });
  });
  ZuCheck(existing == limit - 1 && store.seriesTbl()->count() == 2);
  ZuCheck(session.stop());
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfOpenFailureTest");
  parse(argc, argv);
  ZuTestMain();
  ZiLog::start();
  ZuTestCall(compression, 1);
  ZuTestCall(compression, 2);
  ZuTestCall(compression, Zdf::MaxBlkCount<<1);
  ZuTestCall(compression, 1, true);
  ZuTestCall(dictScan);
  ZuTestCall(invalidEntry, 2, "ARCX");
  ZuTestCall(invalidEntry, 1, "XNAS");
  ZuTestCall(invalidEntry, 1, "");
  ZuTestCall(missingCode);
  ZuTestCall(dictBackend);
#ifdef ZmHeap_DEBUG
  ZuTestCall(dictReject);
#endif
  ZuTestCall(startup);
  ZuTestCall(catalog);
  ZuTestCall(index<true>);
  ZuTestCall(index<false>);
  ZuTestCall(blockSave, SaveFault::AbortedPayload);
  ZuTestCall(blockSave, SaveFault::MissingHeader);
  ZuTestCall(blockSave, SaveFault::Rollover);
  ZuTestCall(blockSave, SaveFault::Backend);
  ZuTestCall(splitSave);
  ZuTestCall(reopenHandles);
  ZuTestCall(seriesLimit);
  ZiLog::stop();
}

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

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

struct Frame {
  int64_t	value;
};
ZfStruct(, Frame, (value, (Series), Int64));

struct Fault {
  enum { None, Startup, Catalog, Index };
};

class FaultTable : public ZdbMem::StoreTbl {
public:
  using ZdbMem::StoreTbl::StoreTbl;

  static void arm(int fault) {
    m_rows = 0;
    m_fault = fault;
  }
  static unsigned rows() { return m_rows; }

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

  void select(
    bool row, bool next, bool inclusive, Zdb_::KeyID key,
    ZmRef<Zdb_::IOBuf> request, unsigned limit, Zdb_::TupleFn fn) override
  {
    int fault = id() == "zdf.series_decimal" ? Fault::Startup :
      id() == "zdf.blk_decimal" ? Fault::Index : Fault::None;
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
      if (failed) ++m_failures;
    }
    unsigned failures() const { return m_failures; }

  private:
    Zdf::Store		*m_store;
    ZmSemaphore		m_ready;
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
    Zdf::Store::dbCf(cf, dbCf);
    m_db = new DB{&m_store};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->up(); },
      .downFn = [](Zdb *db, bool failed) { static_cast<DB *>(db)->down(failed); }
    }, ZmRef<Zdb_::Store>{new ZdbMem::Store_<FaultTable>{}});
    m_store.init(m_db);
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

  Result openDF(const Zdf::FrameKey &key, bool create)
  {
    return ZmBlock<Result>{}([this, &key, create](auto done) {
      Zdf::Store::OpenDFFn fn = [this, done](ZmRef<Zdf::DataFrame> frame) mutable {
	Zdf::SeriesID id = 0;
	if (frame) {
	  auto series = frame->series<Zdf::Series<Zdf::Decoder>>(0);
	  if (series) id = series->id();
	}
	bool ok = bool(frame);
	frame = nullptr;
	done(Result{ok, m_db->failures(), id});
      };
      if (create)
	m_store.openDF(key, {1, 0, 0}, ZfSchema<Frame>::instance(),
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
  ZuCheck(session.insert(0, store.seriesDecimalTbl(), Zdf::DB::SeriesDecimal{
    .id = 41, .name = "standalone", .epoch = ZuTime{0}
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
  ZuCheck(!store.frameTbl()->count() && !store.seriesDecimalTbl()->count());
  result = session.openDF(key, true);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(session.stop());
}

static void index()
{
  ZuTestScope(index);
  Session session;
  auto started = session.start();
  ZuCheck(started);
  if (!started) return;
  auto &store = session.store();
  auto opened = session.open();
  ZuCheck(opened.ok && !opened.failures);
  Zdf::FrameKey key{"failure", "index"};
  auto created = session.openDF(key, true);
  ZuCheck(created.ok && created.seriesID);
  if (!created.ok || !created.seriesID) return;
  auto shard = store.shard(key);
  ZuCheck(session.insert(shard, store.blkDecimalTbl(), Zdf::DB::BlkDecimal{
    .blkOffset = 0, .offset = 0, .last = 3,
    .seriesID = created.seriesID, .count = 1
  }));

  FaultTable::arm(Fault::Index);
  auto result = session.openDF(key, false);
  ZuCheck(!result.ok && result.failures == 1);
  ZuCheck(FaultTable::rows() == 1);
  ZuCheck(store.frameTbl()->count() == 1 && store.seriesDecimalTbl()->count() == 1);
  ZuCheck(store.blkDecimalTbl()->count() == 1);
  ZuCheck(session.stop());
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfOpenFailureTest");
  parse(argc, argv);
  ZuTestMain();
  ZiLog::start();
  ZuTestCall(startup);
  ZuTestCall(catalog);
  ZuTestCall(index);
  ZiLog::stop();
}

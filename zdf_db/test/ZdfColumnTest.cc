//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <atomic>

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtcHash.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/ZdfDBCompress.hh>
#include <zof/ZdfDBColumn.hh>
#include <zof/ZdfDBString.hh>
#include <zof/ZdfDBStore.hh>
#ifdef Zdf_TEST
#include <zof/ZdfDBTest.hh>
#endif

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

static ZmAtomic<const char *> failure{};
static ZmAtomic<unsigned> completed{0};

// Worker callbacks record failures for the main thread to report in TAP.
#define ZdfTestCheck(x) do { if (!(x)) failure = #x; } while (0)

// database
ZmRef<ZdbSagaDB> db;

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

using TestColumn = ZdfDB::Column<ZdfDB::DecimalDecoder>;
using IntColumn = ZdfDB::Column<ZdfDB::IntDecoder>;

// Retain one backing lookup to let the test drive its completion on the shard.
class FaultTbl : public ZdbMem::StoreTbl {
public:
  using ZdbMem::StoreTbl::StoreTbl;

  static unsigned payloadReads() { return m_payloadReads; }

  static unsigned dictWrites() { return m_dictWrites; }

  void write(ZmRef<Zdb_::IOBuf> buf, Zdb_::CommitFn fn) override {
    if (id() == "zdf.dict") ++m_dictWrites;
    StoreTbl::write(ZuMv(buf), ZuMv(fn));
  }

  static void hold(ZdfDB::StopFn fn, ZuCSpan table = "zdf.blk_data") {
    m_heldTable = table;
    m_heldFn = ZuMv(fn);
  }

  static void release(bool missing) {
    if (missing) {
      m_request = {};
      auto fn = ZuMv(m_resultFn);
      fn(Zdb_::RowResult{});
    } else {
      m_tbl->StoreTbl::find(m_key, ZuMv(m_request), ZuMv(m_resultFn));
    }
  }

  void find(Zdb_::KeyID key, ZmRef<Zdb_::IOBuf> request, Zdb_::RowFn fn)
    override
  {
    if (id() == "zdf.blk_data") ++m_payloadReads;
    if (id() == m_heldTable && m_heldFn) {
      m_tbl = this;
      m_key = key;
      m_request = ZuMv(request);
      m_resultFn = ZuMv(fn);
      auto heldFn = ZuMv(m_heldFn);
      heldFn();
      return;
    }
    StoreTbl::find(key, ZuMv(request), ZuMv(fn));
  }

private:
  static inline ZmAtomic<unsigned>	m_payloadReads = 0;
  static inline ZmAtomic<unsigned>	m_dictWrites = 0;
  static inline FaultTbl		*m_tbl = nullptr;
  static inline Zdb_::KeyID		m_key = 0;
  static inline ZmRef<Zdb_::IOBuf>	m_request;
  static inline Zdb_::RowFn		m_resultFn;
  static inline ZdfDB::StopFn		m_heldFn;
  static inline ZuCSpan		m_heldTable;
};

static void evict(const auto &series, Zdf::BlkOffset blk)
{
  auto tbl = static_cast<ZdbTable<ZdfDB::DB::BlkData> *>(
    db->table("zdf.blk_data").ptr());
  tbl->evict<0>(series->shard(), ZuFwdTuple(series->id(), blk));
}

struct Test {
#ifdef Zdf_TEST
  ZdfDB::TestState		probe;
#endif
  ZfFactory			faultFactory;
  ZmRef<TestColumn>		series;
  ZmRef<TestColumn>		followColumn;
  ZmRef<TestColumn::Reader>	reader;
  ZmRef<IntColumn::Reader>	coldReader;
  ZuDecimal			values[320];
  unsigned			errors = 0;
  unsigned			deliveries = 0;
  unsigned			handoffs = 0;
  bool				injectFaults = false;
  bool				receiverDestroyed = false;
  bool				failedRxDestroyed = false;
  unsigned			writerErrors = 0;

  void run() {
    store->openColumn<ZdfDB::DecimalDecoder, true>(0, "test",
      [this](ZmRef<TestColumn> series_) {
	series = ZuMv(series_);
	run_opened();
      });
  }
  void run_opened() {
    if (!series) {
      ZiLOG(Fatal, "zdfcolumntest", "open failed");
      failure = "open failed";
      finish();
      return;
    }
    if (auto count = series->count()) {
      if (count == 308) run_read();
      else {
	failure = "unexpected persisted series length";
	finish();
      }
      return;
    }
    series->write([this](auto w) {
      run_write(ZuMv(w));
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "write1 failed";
      finish();
    });
  }
  static void afterStore(ZdfDB::StopFn fn) {
    // Store writes post their cache eviction back to the series shard.
    mx->run([fn = ZuMv(fn)] {
      store->run(0, [fn] { fn(); });
    }, mx->sid("zdb_store"));
  }

  static bool writeFaultRow(
    ZdfDB::Table *frame, ZdfDB::TableWriter<ZfVTuple> &writer, uint64_t a, uint64_t b
  ) {
    auto factory = frame->factory();
    auto tuple = ZfLocal(factory);
    factory->fields[0]->set.set<ZfFieldTC::UInt64>(tuple.ptr(), 0, a);
    factory->fields[1]->set.set<ZfFieldTC::UInt64>(tuple.ptr(), 1, b);
    return writer.write(*static_cast<const ZfVTuple *>(tuple.ptr()));
  }

  void writerLoadFailure() {
    auto type = faultFactory.addType(ZfFieldTC::UInt64);
    faultFactory.addField(type, "a", ZfVFieldProp::Series());
    faultFactory.addField(type, "b", ZfVFieldProp::Series());
    faultFactory.finish();
    store->openTbl(
      {"", "writer_fault"}, ZuSemVer{1, 0, 0}, &faultFactory,
      ZdfDB::OpenMode::CreateIfMissing, [this](ZmRef<ZdfDB::Table> frame) {
	if (!frame) {
	  failure = "writerLoadFailure fixture open";
	  finish();
	  return;
	}
	ZdfTestCheck(frame->write(
	    [this, frame](ZdfDB::TableWriter<ZfVTuple> writer) {
	  ZdfTestCheck(writeFaultRow(frame, writer, 1, 2));
	  writer.stop([this, frame] {
	    afterStore([this, frame] { failWriterLoad(frame); });
	  });
	}, failTest()));
      });
  }

  void failWriterLoad(ZmRef<ZdfDB::Table> frame) {
    auto component = frame->column<IntColumn>(frame->colIndex("a"));
    if (!component) {
      failure = "writerLoadFailure fixture series";
      finish();
      return;
    }
    evict(component, 0);
    FaultTbl::hold([frame] {
      frame->run([] { FaultTbl::release(true); });
    });
    ZdfTestCheck(frame->write([](ZdfDB::TableWriter<ZfVTuple>) {
      failure = "writerLoadFailure ready callback";
      finish();
    }, [this, frame](ZeException error) {
      ZdfTestCheck(++writerErrors == 1);
      auto msg = ZeString{} << error;
      ZdfTestCheck(ZuCSpan{msg}.find("writer_fault") >= 0);
      ZdfTestCheck(ZuCSpan{msg}.find("writer block lookup failed at offset 0") >= 0);
      frame->run([this, frame] {
	ZdfTestCheck(frame->write(
	    [this, frame](ZdfDB::TableWriter<ZfVTuple> writer) {
	  ZdfTestCheck(writerErrors == 1);
	  ZdfTestCheck(writeFaultRow(frame, writer, 3, 4));
	  ZdfTestCheck(frame->count() == 2);
	  writer.stop([this, frame] {
	    afterStore([this, frame] { frameColdCancel(frame); });
	  });
	}, failTest()));
      });
    }));
  }

  void frameColdCancel(ZmRef<ZdfDB::Table> frame) {
    auto component = frame->column<IntColumn>(frame->colIndex("a"));
    if (!component) {
      failure = "frameColdCancel fixture series";
      finish();
      return;
    }
    evict(component, 0);
    FaultTbl::hold([this] {
      ZdfTestCheck(coldReader && coldReader->offset() == 0);
      coldReader->stop([this] {
	ZdfTestCheck(coldReader->stopped());
	coldReader = nullptr;
	finishedTests();
      });
      FaultTbl::release(false);
    });
    coldReader = component->seek(0, [](auto &, int128_t) {
      failure = "frameColdCancel value";
      return false;
    }, failTest(), [] { failure = "frameColdCancel caughtUp"; });
  }

  void seriesBusy(TestColumn::Writer *w) {
    ZdfTestCheck(!series->write(
      [](auto) { failure = "seriesBusy ready callback"; },
      [](ZeException) { failure = "seriesBusy error callback"; }));
    ZdfTestCheck(w->write(42));
  }

  void run_write(ZmRef<TestColumn::Writer> w) {
    ZdfTestCheck(w->write(42));
    seriesBusy(w);
    w->stop([this] {
      series->write([this](auto w) {
	run_write2(ZuMv(w));
      }, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "write2 failed";
	finish();
      });
    });
  }
  void run_write2(ZmRef<TestColumn::Writer> w) {
    ZdfTestCheck(w->write(ZuDecimal{"43.01"}));
    ZdfTestCheck(w->write(ZuDecimal{"43.02"}));
    w->stop([this] {
      series->write([this](auto w) {
	run_write3(ZuMv(w));
      }, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "write3 failed";
	finish();
      });
    });
  }
  void run_write3(ZmRef<TestColumn::Writer> w) {
    ZdfTestCheck(w->write(ZuDecimal{"43.030"}));
    ZdfTestCheck(w->write(ZuDecimal{"43.040"}));
    w->stop([this] {
      series->write([this](auto w) mutable {
	run_write4(ZuMv(w));
      }, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "write4 failed";
	finish();
      });
    });
  }
  void run_write4(ZmRef<TestColumn::Writer> w) {
    ZdfTestCheck(w->write(ZuDecimal{"43.0500"}));
    ZdfTestCheck(w->write(ZuDecimal{"43.0600"}));
    constexpr auto repeated = ZuDecimal::fromScaled(430700, 4);
    for (unsigned i = 0; i < 300; i++) ZdfTestCheck(w->write(repeated));
    ZdfTestCheck(w->column()->blkCount() == 1);
    w->stop([this] { run_read(); });
  }
  void run_read() {
    series->seek(0, [this, i = 0](auto &rc, ZuDecimal v) mutable {
      switch (i++) {
	case 0:
	  ZdfTestCheck(v == ZuDecimal{42});
	  break;
	case 1:
	  ZdfTestCheck(v == ZuDecimal{42});
	  break;
	case 2:
	  ZdfTestCheck(v == ZuDecimal{"43.01"});
	  break;
	case 3:
	  ZdfTestCheck(v == ZuDecimal{"43.02"});
	  break;
	case 4:
	  ZdfTestCheck(v == ZuDecimal{"43.030"});
	  break;
	case 5:
	  ZdfTestCheck(v == ZuDecimal{"43.040"});
	  break;
	case 6:
	  ZdfTestCheck(v == ZuDecimal{"43.0500"});
	  break;
	case 7:
	  ZdfTestCheck(v == ZuDecimal{"43.0600"});
	  break;
	default:
	  ZdfTestCheck(v == ZuDecimal{"43.0700"});
	  break;
      }
      if (i >= 308) {
	rc.stop([this]() { run_read2(); });
	return false;
      }
      return true;
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "read failed";
      finish();
    });
  }
  void run_read2() {
    series->find(ZuDecimal{"42.5"}, [this](auto &rc, ZuDecimal v) {
      ZdfTestCheck(v == ZuDecimal{"43.01"});
      rc.stop([this]() { run_read3(); });
      return false;
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "read2 failed";
      finish();
    });
  }
  void run_read3() {
    series->find(ZuDecimal{"43.020"}, [this](auto &rc, ZuDecimal v) {
      ZdfTestCheck(v == ZuDecimal{"43.02"});
      rc.purge();
      rc.stop([this]() { run_read4(); });
      return false;
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "read3 failed";
      finish();
    });
  }
  void run_read4() {
    reader = series->find(ZuDecimal{44}, [](auto &, ZuDecimal) {
      failure = "unmatched find delivered a value";
      return false;
    }, failTest(), [this] {
      ZdfTestCheck(reader->offset() == 308);
      reader->stop([this] {
	reader = nullptr;
	run_read5();
      });
    });
  }
  void run_read5() {
    ZdfTestCheck(series->blkCount() == 1);
    series->locate(1, ZuDecimal{42}, [this](ZdfDB::LocateResult result) {
      ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == 1);
      boundedRead();
    });
  }

  void boundedRead() {
    series->read(1, {}, [this](ZdfDB::ReadResult result) {
      checkRead(result, 0, 1);
      series->read(1, {values, 4}, [this](ZdfDB::ReadResult result) {
	checkRead(result, 4, 5);
	ZdfTestCheck(values[0] == ZuDecimal{42});
	ZdfTestCheck(values[1] == ZuDecimal{"43.01"});
	ZdfTestCheck(values[2] == ZuDecimal{"43.02"});
	ZdfTestCheck(values[3] == ZuDecimal{"43.030"});
	series->read(307, values, [this](ZdfDB::ReadResult result) {
	  checkRead(result, 1, 308);
	  ZdfTestCheck(values[0] == ZuDecimal{"43.0700"});
	  if (injectFaults)
	    afterStore([this] { boundedAppend(); });
	  else
	    finishedTests();
	});
      });
    });
  }

  void boundedAppend() {
    series->write([this](ZmRef<TestColumn::Writer> w) {
      constexpr auto before = ZdfDB::MaxBlkCount + 1;
      const ZuDecimal appended{"43.08"};
      for (auto i = series->count(); i < before; ++i) ZdfTestCheck(w->write(appended));
      ZdfTestCheck(series->blkCount() == 2);
      // Settle the rollover save before forcing a cold read of block zero.
      w->stop([this] { afterStore([this] { boundedColdRead(); }); });
    }, failTest());
  }
  void boundedColdRead() {
    series->write([this](ZmRef<TestColumn::Writer> w) {
      constexpr auto before = ZdfDB::MaxBlkCount + 1;
      const ZuDecimal appended{"43.08"};
      evict(series, 0);
      FaultTbl::hold([w, appended] {
	for (unsigned i = 1; i < ZdfDB::MaxBlkCount; ++i)
	  ZdfTestCheck(w->write(appended));
	ZdfTestCheck(w->write(ZuDecimal{"43.09"}));
	FaultTbl::release(false);
      });
#ifdef Zdf_TEST
      probe.counts = {};
      ZdfDB::testState() = &probe;
#endif
      series->read(before - 308, values, [this, w, appended](ZdfDB::ReadResult result) {
#ifdef Zdf_TEST
	ZdfDB::testState() = nullptr;
	ZdfTestCheck(probe.counts.readSegments == 2 && probe.counts.readValues == 308);
#endif
	checkRead(result, 308, before);
	ZdfTestCheck(series->count() == before + ZdfDB::MaxBlkCount);
	ZdfTestCheck(series->blkCount() == 3 && values[307] == appended);
	w->stop([this] { checkLaterBlock(); });
      });
    }, failTest());
  }
  void checkLaterBlock() {
    constexpr auto last = Zdf::Offset(2) * ZdfDB::MaxBlkCount;
    const ZuDecimal target{"43.09"};
    series->write([this, target](auto writer) {
      series->locate(0, target, [this, writer](ZdfDB::LocateResult result) {
	ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == last);
	writer->stop([this] { readLaterBlock(); });
      });
    }, failTest());
  }
  void readLaterBlock() {
    constexpr auto last = Zdf::Offset(2) * ZdfDB::MaxBlkCount;
    const ZuDecimal target{"43.09"};
    series->locate(0, target, [this, target](ZdfDB::LocateResult result) {
      ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == last);
#ifdef Zdf_TEST
      probe.counts = {};
      ZdfDB::testState() = &probe;
#endif
      series->read(last, values, [this, target](ZdfDB::ReadResult tail) {
#ifdef Zdf_TEST
	ZdfDB::testState() = nullptr;
	ZdfTestCheck(probe.counts.readSegments == 1 && probe.counts.readValues == 1);
#endif
	checkRead(tail, 1, last + 1);
	ZdfTestCheck(values[0] == target);
	resumeRollover();
      });
    });
  }
  static ZuDecimal rolloverValue(unsigned i) {
    return ZuDecimal{ZuDecimal::Unscaled{int128_t(1000000000ULL * i)*ZuDecimal::scale() + 1}};
  }
  void resumeRollover() {
    // Every distinct value requires 17 bytes. The reset marker fits in the
    // remaining space, but the next value must start a new block.
    constexpr auto count = ZdfDB::BlkSize / 17;
    store->openColumn<ZdfDB::DecimalDecoder, true>(0, "resume_rollover", [this](auto opened) {
      if (!opened) {
	failure = "open resume rollover series";
	finish();
	return;
      }
      opened->write([this, opened](auto writer) {
	for (unsigned i = 1; i <= count; ++i) ZdfTestCheck(writer->write(rolloverValue(i)));
	ZdfTestCheck(writer->encoder().end() - writer->encoder().pos() == ZdfDB::BlkSize % 17);
	writer->stop([this, opened] {
	  opened->write([this, opened](auto resumed) {
	    ZdfTestCheck(resumed->encoder().offset() == count);
	    ZdfTestCheck(resumed->write(rolloverValue(count + 1)));
	    ZdfTestCheck(opened->blkCount() == 2 && opened->count() == count + 1);
	    resumed->stop([this] { readResumeRollover(); });
	  }, failTest());
	});
      }, failTest());
    });
  }
  void readResumeRollover() {
    constexpr auto count = ZdfDB::BlkSize / 17;
    store->openColumn<ZdfDB::DecimalDecoder, false>(0, "resume_rollover", [this](auto opened) {
      if (!opened) {
	failure = "reopen resume rollover series";
	finish();
	return;
      }
      opened->locate(0, rolloverValue(count), [this, opened](ZdfDB::LocateResult result) {
	ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == count - 1);
#ifdef Zdf_TEST
	probe.counts = {};
	ZdfDB::testState() = &probe;
#endif
	opened->read(count - 1, {values, 2}, [this](ZdfDB::ReadResult tail) {
#ifdef Zdf_TEST
	  ZdfDB::testState() = nullptr;
	  ZdfTestCheck(probe.counts.readSegments == 2 && probe.counts.readValues == 2);
#endif
	  checkRead(tail, 2, count + 1);
	  ZdfTestCheck(values[0] == rolloverValue(count) &&
	    values[1] == rolloverValue(count + 1));
	  coldLoadCancel();
	});
      });
    });
  }

  struct Receiver {
    TestColumn::ReadFn	valueFn;
    ZdfDB::StopFn		caughtUpFn;
    ZdfDB::ErrorFn	errorFn;

    void value(TestColumn::Reader::Ctrl &ctrl, ZuDecimal value) { valueFn(ctrl, value); }
    void caughtUp() { caughtUpFn(); }
    void error(ZeException e) { errorFn(ZuMv(e)); }
  };

  struct ReceiverLife {
    bool &destroyed;
    ~ReceiverLife() { destroyed = true; }
  };

  static void checkRead(ZdfDB::ReadResult &result, Zdf::Offset n, Zdf::Offset next) {
    ZdfTestCheck(result.is<ZdfDB::ReadRange>());
    if (result.is<ZdfDB::ReadRange>()) {
      auto range = result.p<ZdfDB::ReadRange>();
      ZdfTestCheck(range.filled == n && range.next == next);
    }
  }

  static ZdfDB::ErrorFn failTest() {
    return [](ZeException e) {
      ZiLogEvent(ZuMv(e));
      failure = "series test operation failed";
      finish();
    };
  }

  void finishedTests() {
    completed = 1;
    finish();
  }

  void coldLoadCancel(bool missing = true) {
    receiverDestroyed = false;
    evict(series, 0);
    FaultTbl::hold([this, missing] {
      ZdfTestCheck(reader && reader->offset() == 0 && !receiverDestroyed);
      ZdfTestCheck(reader->stop([this, missing] {
	ZdfTestCheck(reader->stopped() && receiverDestroyed && !errors);
	reader = nullptr;
	if (missing) coldLoadCancel(false);
	else coldLoadFailure();
      }) == 0);
      ZdfTestCheck(!reader->stopped());
      FaultTbl::release(missing);
    });
    reader = series->follow(0, Receiver{
      [life = ZuPtr{new ReceiverLife{receiverDestroyed}}](auto &, ZuDecimal) {
	ZdfTestCheck(!life->destroyed);
	failure = "coldLoadCancel value";
	return false;
      },
      [] { failure = "coldLoadCancel caughtUp"; },
      [this](ZeException) { ++errors; }
    });
    ZdfTestCheck(reader && !reader->stopped());
  }

  void coldLoadFailure() {
    evict(series, 0);
    FaultTbl::hold([this] {
      ZdfTestCheck(reader && !reader->stopped() && !failedRxDestroyed);
      FaultTbl::release(true);
    });
    reader = series->follow(0, Receiver{
      [life = ZuPtr{new ReceiverLife{failedRxDestroyed}}](auto &, ZuDecimal) {
	ZdfTestCheck(!life->destroyed);
	failure = "coldLoadFailure value";
	return false;
      },
      [] { failure = "coldLoadFailure caughtUp"; },
      [this](ZeException e) {
	++errors;
	auto message = ZeString{} << e;
	ZdfTestCheck(ZuCSpan{message}.find("load block") >= 0);
	ZdfTestCheck(ZuCSpan{message}.find("offset 0") >= 0);
	ZdfTestCheck(reader->failed() && reader->stopped() && !failedRxDestroyed);
	series->run([this] {
	  ZdfTestCheck(errors == 1 && failedRxDestroyed);
	  reader = nullptr;
	  coldReadFailure();
	});
      }
    });
  }

  void coldReadFailure() {
    FaultTbl::hold([] { FaultTbl::release(true); });
    series->read(0, values, [this](ZdfDB::ReadResult result) {
      ZdfTestCheck(result.is<ZeException>() && ++errors == 2);
      series->run([this] {
	ZdfTestCheck(errors == 2);
	followHandoff();
      });
    });
  }

  void followHandoff() {
    store->openColumn<ZdfDB::DecimalDecoder, true>(0, "follow",
      [this](ZmRef<TestColumn> opened) {
	if (!opened) {
	  failure = "open follow series";
	  finish();
	  return;
	}
	followColumn = ZuMv(opened);
	followColumn->read(0, values, [](ZdfDB::ReadResult result) {
	  checkRead(result, 0, 0);
	});
	followColumn->write([this](ZmRef<TestColumn::Writer> w) {
	  followTail(ZuMv(w));
	}, failTest());
      });
  }

  void followTail(ZmRef<TestColumn::Writer> w) {
    reader = followColumn->follow(Zdf::MaxOffset, Receiver{
      [this](auto &ctrl, ZuDecimal value) {
	ZdfTestCheck(handoffs == 1 && value == ZuDecimal{7});
	ZdfTestCheck(ctrl.reader.offset() == ++deliveries);
	return true;
      },
      [this, w] {
	ZdfTestCheck(reader && reader->live() && !deliveries);
	++handoffs;
	ZdfTestCheck(w->write(7));
	ZdfTestCheck(!deliveries);
      },
      failTest()
    });
    ZdfTestCheck(!handoffs && !deliveries);
    followColumn->run([this, w] {
      ZdfTestCheck(handoffs == 1 && deliveries == 1);
      ZdfTestCheck(w->write(7));
      ZdfTestCheck(w->write(7));
      ZdfTestCheck(deliveries == 3);
      reader->pause();
      ZdfTestCheck(w->write(7));
      ZdfTestCheck(deliveries == 3);
      reader->resume();
      followColumn->run([this, w] {
	ZdfTestCheck(deliveries == 4 && reader->stop() == 4);
	ZdfTestCheck(w->write(8));
	ZdfTestCheck(deliveries == 4);
	w->stop([this] { followControl(); });
      });
    });
  }

  void followControl() {
    deliveries = 0;
    reader = followColumn->follow(0, Receiver{
      [this](auto &ctrl, ZuDecimal value) {
	ZdfTestCheck(value == ZuDecimal{7});
	ZdfTestCheck(ctrl.reader.offset() == ++deliveries);
	if (deliveries == 1) {
	  ctrl.pause();
	  followColumn->run([this] {
	    ZdfTestCheck(reader->paused() && deliveries == 1);
	    reader->resume();
	  });
	} else {
	  ZdfTestCheck(ctrl.stop([this] {
	    ZdfTestCheck(deliveries == 2 && reader->stopped());
	    reader = nullptr;
	    liveFind();
	  }) == 2);
	}
	return true;
      },
      [] { failure = "followControl caughtUp after stop"; },
      failTest()
    });
  }
  void liveFind() {
    auto observed = deliveries;
    auto caughtUp = handoffs;
    reader = followColumn->find(
      ZuDecimal{9}, [this, observed, caughtUp](auto &ctrl, ZuDecimal v) {
	ZdfTestCheck(v == ZuDecimal{9} && handoffs == caughtUp + 1);
	ZdfTestCheck(++deliveries == observed + 1);
	ctrl.stop();
	return false;
      }, failTest(), [this, observed] {
	++handoffs;
	ZdfTestCheck(deliveries == observed);
	followColumn->write([this, observed](auto w) {
	  ZdfTestCheck(w->write(8) && deliveries == observed);
	  ZdfTestCheck(w->write(9));
	  followColumn->run([this, observed, w] {
	    ZdfTestCheck(deliveries == observed + 1);
	    w->stop([this] {
	      reader = nullptr;
	      decimalNull();
	    });
	  });
	}, failTest());
      });
  }

  void decimalNull() {
    store->openColumn<ZdfDB::DecimalDecoder, true>(0, "missing_decimal", [this](auto decimal) {
      if (!decimal) {
	failure = "open series for decimal null";
	finish();
	return;
      }
      decimal->write([this, decimal](auto writer) {
	ZdfTestCheck(writer->write(ZuDecimal{}));
	writer->stop([this, decimal] {
	  auto n = deliveries;
	  reader = decimal->seek(0, [this](auto &, ZuDecimal v) {
	    ZdfTestCheck(ZuNull(v));
	    ++deliveries;
	    return true;
	  }, failTest(), [this, n] {
	    ZdfTestCheck(deliveries == n + 1);
	    reader->stop([this] {
	      reader = nullptr;
	      floatNull();
	    });
	  });
	});
      }, failTest());
    });
  }

  void floatNull() {
    store->openColumn<ZdfDB::FloatDecoder, true>(0, "missing_values", [this](auto floats) {
      if (!floats) {
	failure = "open series for NaN values";
	finish();
	return;
      }
      floats->write([this, floats](auto writer) {
	auto n = deliveries;
	auto replayed = handoffs;
	auto nan = ZuFP<double>::nan();
	ZdfTestCheck(writer->write(nan));
	floats->seek(0, [this, writer, n](auto &ctrl, double v) {
	  ZdfTestCheck(ZuNull(v));
	  if (++deliveries == n + 2) {
	    ctrl.stop([this, writer] {
	      writer->stop([this] { writerLoadFailure(); });
	    });
	    return false;
	  }
	  return true;
	}, failTest(), [this, writer, n, replayed, nan] {
	  ZdfTestCheck(++handoffs == replayed + 1 && deliveries == n + 1);
	  ZdfTestCheck(writer->write(nan));
	});
      }, failTest());
    });
  }
};

Test test;

static constexpr auto PurgeOffset = Zdf::Offset(ZdfDB::IndexBlkSize) * ZdfDB::MaxBlkCount;

static bool purgeAtTail(TestColumn *series, bool aborted)
{
  using namespace ZdfDB;
  return ZmBlock<bool>{}([series, aborted](auto done) {
    series->run([series, aborted, done = ZmFn<void(bool)>{ZuMv(done)}] {
      if (aborted) {
	ZdbRowRef<DB::Column> row = series->dbColumn();
	if (!row) { done(false); return; }
	bool updated = false;
	store->colCatalog()->update(ZuMv(row), [&updated](ZdbRow<DB::Column> *record) {
	  if (!record) return;
	  record->data().blkOffset = IndexBlkSize;
	  record->abort();
	  updated = true;
	});
	if (!updated || series->dbColumn()) { done(false); return; }
      }
      series->seek(PurgeOffset, [series, aborted, done](auto &ctrl, ZuDecimal value) {
	ctrl.purge();
	auto row = series->dbColumn();
	bool ok = value == ZuDecimal{2} && series->name() == "purge_boundary" &&
	  series->head() == (aborted ? 0 : IndexBlkSize) &&
	  series->firstOffset() == (aborted ? 0 : PurgeOffset) &&
	  (aborted ? !row : row && row->data().blkOffset == IndexBlkSize);
	ctrl.stop([ok, done] { done(ok); });
	return false;
      }, [done](ZeException) { done(false); });
    });
  });
}

static void purgeBoundary()
{
  ZuTestScope(purgeBoundary);
  using namespace ZdfDB;
  using ColRef = ZmRef<TestColumn>;
  auto open = []<bool Create>() {
    return ZmBlock<ColRef>{}([](auto done) {
      store->openColumn<DecimalDecoder, Create>(0, "purge_boundary", ZuMv(done));
    });
  };
  auto series = open.template operator()<true>();
  ZuCheck(series);
  if (!series) return;
  auto seeded = ZmBlock<bool>{}([&series](auto done) {
    series->run([&series, done = ZmFn<void(bool)>{ZuMv(done)}] {
      if (!series->write([&series, done](auto writer) {
	bool ok = true;
	for (Offset i = 0; i < PurgeOffset && ok; ++i) ok = writer->write(ZuDecimal{1});
	ok = ok && writer->write(ZuDecimal{2}) && series->blkCount() == IndexBlkSize + 1;
	writer->stop([ok, done] { done(ok); });
      }, [done](ZeException) { done(false); })) done(false);
    });
  });
  ZuCheck(seeded);
  if (!seeded) return;
  ZuCheck(purgeAtTail(series.ptr(), true));
  series = nullptr;

  series = open.template operator()<false>();
  ZuCheck(series);
  if (!series) return;
  ZuCheck(ZmBlock<bool>{}([&series](auto done) {
    series->run([&series, done = ZmFn<void(bool)>{ZuMv(done)}] {
      done(series->head() == 0 && series->count() == PurgeOffset + 1);
    });
  }));
  ZuCheck(purgeAtTail(series.ptr(), false));
  series = nullptr;

  series = open.template operator()<false>();
  ZuCheck(series);
  if (!series) return;
  ZuCheck(ZmBlock<bool>{}([&series](auto done) {
    series->run([&series, done = ZmFn<void(bool)>{ZuMv(done)}] {
      series->locate(0, ZuDecimal{1}, [&series, done](LocateResult result) {
	if (!result.is<Offset>() || result.p<Offset>() != PurgeOffset) {
	  done(false);
	  return;
	}
	if (!series->write([&series, done](auto writer) {
	  bool ok = series->firstOffset() == PurgeOffset &&
	    series->count() == PurgeOffset + 1 && writer->write(ZuDecimal{3}) &&
	    series->count() == PurgeOffset + 2;
	  writer->stop([ok, done] { done(ok); });
	}, [done](ZeException) { done(false); })) done(false);
      });
    });
  }));
}

template <typename Decoder, bool Create>
static ZmRef<ZdfDB::Column<Decoder>> openTestColumn(ZdfDB::IDString name)
{
  return ZmBlock<ZmRef<ZdfDB::Column<Decoder>>>{}([&name](auto done) {
    store->openColumn<Decoder, Create>(0, name, ZuMv(done));
  });
}

template <typename Column, typename Fn>
static bool onColumn(Column *series, Fn fn)
{
  return ZmBlock<bool>{}([series, fn = ZuMv(fn)](auto done) mutable {
    series->run([fn = ZuMv(fn), done = ZmFn<void(bool)>{ZuMv(done)}]() mutable {
      fn(done);
    });
  });
}

template <typename Column, typename Fn>
static bool withWriter(Column *series, Fn fn)
{
  bool acquired = false;
  return onColumn(series, [series, fn = ZuMv(fn), &acquired](auto done) mutable {
    if (!series->write([fn = ZuMv(fn), &acquired, done](auto writer) mutable {
      acquired = true;
      fn(ZuMv(writer), done);
    }, [&acquired, done](Zdf::Event) {
      if (!acquired) done(false);
    })) done(false);
  });
}

template <bool Create>
static ZmRef<ZdfDB::SymColumn> openStrings(ZdfDB::IDString name)
{
  return ZmBlock<ZmRef<ZdfDB::SymColumn>>{}([&name](auto done) {
    store->openSymColumn<Create>(0, name, ZuMv(done));
  });
}

template <typename S, typename = void> struct HasDirectFind : ZuFalse { };
template <typename S>
struct HasDirectFind<S, decltype(ZuDeclVal<S &>().find({}, {}), void())> : ZuTrue { };
template <typename S, typename = void> struct HasDirectLocate : ZuFalse { };
template <typename S>
struct HasDirectLocate<S, decltype(ZuDeclVal<S &>().locate({}, {}), void())> : ZuTrue { };
template <typename S, typename = void> struct HasDirectFindFwd : ZuFalse { };
template <typename S>
struct HasDirectFindFwd<S, decltype(
  ZuDeclVal<typename S::Reader::Ctrl &>().findFwd({}), void())> : ZuTrue { };
template <typename S, typename = void> struct HasDirectFindRev : ZuFalse { };
template <typename S>
struct HasDirectFindRev<S, decltype(
  ZuDeclVal<typename S::Reader::Ctrl &>().findRev({}), void())> : ZuTrue { };
template <typename S, typename = void> struct HasDirectReadVec : ZuFalse { };
template <typename S>
struct HasDirectReadVec<S, decltype(
  ZuDeclVal<S &>().readVec((typename S::Value *)nullptr, 1, [](auto) {}), void())> : ZuTrue { };

static_assert(!HasDirectFind<ZdfDB::StrColumn>{} &&
  !HasDirectLocate<ZdfDB::StrColumn>{} &&
  !HasDirectFindFwd<ZdfDB::StrColumn>{} &&
  !HasDirectFindRev<ZdfDB::StrColumn>{} &&
  !HasDirectReadVec<ZdfDB::StrColumn>{});

static_assert(!HasDirectFind<ZdfDB::ByteColumn>{} &&
  !HasDirectLocate<ZdfDB::ByteColumn>{} &&
  !HasDirectFindFwd<ZdfDB::ByteColumn>{} &&
  !HasDirectFindRev<ZdfDB::ByteColumn>{} &&
  !HasDirectReadVec<ZdfDB::ByteColumn>{});

template <bool Create>
static ZmRef<ZdfDB::ByteColumn> openBytes(ZdfDB::IDString name)
{
  return ZmBlock<ZmRef<ZdfDB::ByteColumn>>{}([&name](auto done) {
    store->openByteColumn<Create>(0, name, ZuMv(done));
  });
}

static void directSeries()
{
  ZuTestScopeRT(directSeries);
  using namespace ZdfDB;
  auto series = openBytes<true>("bytes");
  ZuCheckRT(series);
  if (!series) return;
  ZuCheckRT(!ZmBlock<ZmRef<StrColumn>>{}([](auto done) {
    store->openStrColumn<true>(0, "bytes", ZuMv(done));
  }));
  constexpr unsigned Half = 2045, MaxInput = 4093;
  uint8_t first[Half], second[Half], inserted[MaxInput + 1];
  memset(first, 0xff, sizeof(first));
  memset(second, 0x80, sizeof(second));
  memset(inserted, 0xa7, sizeof(inserted));
  const uint8_t zero[]{0};

  ZuCheckRT(withWriter(series.ptr(), [&series, &first, &second, &zero](auto writer, auto done) {
    bool ok = writer->write(ZuBSpan{first, Half}) &&
      writer->write(ZuBSpan{second, Half}) && writer->write({}) &&
      writer->write(ZuBSpan{zero, 1}) && series->blkCount() == 2;
    writer->stop([ok, done] { done(ok); });
  }));

  ZuCheckRT(withWriter(series.ptr(), [&series, &inserted](auto writer, auto done) {
    auto count = series->count();
    bool ok = !writer->write(ZuBSpan{inserted, MaxInput + 1}) && series->count() == count;
    writer->stop([ok, done] { done(ok); });
  }));

  ZuCheckRT(withWriter(series.ptr(), [&series, &inserted](auto writer, auto done) {
    if (!writer->insertAt(1, ZuBSpan{inserted, MaxInput}, [
      writer, s = series.ptr(), done
    ](LocateResult result) {
      bool ok = result.is<Offset>() && result.p<Offset>() == 2 &&
	s->count() == 5 && s->blkCount() == 4;
      writer->stop([ok, done] { done(ok); });
    })) writer->stop([done] { done(false); });
    inserted[0] = 0;
  }));
  inserted[0] = 0xa7;

  series = nullptr;
  series = openBytes<false>("bytes");
  ZuCheckRT(series);
  if (!series) return;

  BArray saved[5];
  ZuBSpan slots[5];
  ZuCheckRT(onColumn(series.ptr(), [s = series.ptr(), &saved, &slots](auto done) {
    for (BlkOffset block = 0; block < 4; ++block) evict(s, block);
    s->read(0, slots, [&saved, &slots, done](ReadResult result) {
      if (!result.is<ReadRange>()) { done(false); return; }
      auto [filled, next] = result.p<ReadRange>();
      for (unsigned i = 0; i < filled; ++i)
	saved[i] = BArray{slots[i].data(), slots[i].length()};
      done(filled == 5 && next == 5);
    });
  }));
  ZuCheckRT(ZuBSpan{saved[0]} == (ZuBSpan{first, Half}));
  ZuCheckRT(ZuBSpan{saved[1]} == (ZuBSpan{inserted, MaxInput}));
  ZuCheckRT(ZuBSpan{saved[2]} == (ZuBSpan{second, Half}));
  ZuCheckRT(!saved[3].length());
  ZuCheckRT(ZuBSpan{saved[4]} == (ZuBSpan{zero, 1}));

  ZmRef<ByteColumn::Reader> cursor;
  bool rejected = false;
  ZuCheckRT(onColumn(series.ptr(), [
    s = series.ptr(), &cursor, &slots, &rejected
  ](auto done) {
    evict(s, 0);
    s->read(0, {slots, 1}, [&cursor, &slots, &rejected, done](ReadResult result) {
      bool ok = rejected && !result.type() && result.p<ReadRange>().filled == 1 &&
	slots[0].length() == Half && slots[0][0] == 0xff;
      cursor->stop([ok, done] { done(ok); });
    }, &cursor);
    s->read(0, {slots + 1, 1}, [&cursor, &rejected, done](ReadResult result) {
      rejected = result.type();
      if (!rejected) cursor->stop([done] { done(false); });
    }, &cursor);
  }));
}

static void liveBytes()
{
  ZuTestScopeRT(liveBytes);
  using namespace ZdfDB;
  auto series = openBytes<true>("live_bytes");
  ZuCheckRT(series);
  if (!series) return;
  unsigned n = 0;
  uintptr_t observed = 0;
  bool matched = true;
  ZuCheckRT(withWriter(series.ptr(), [
    series, &n, &observed, &matched
  ](auto writer, auto done) {
    auto callback = [writer, &n, &observed, &matched](ZuBSpan bytes) {
      auto index = n++;
      if (!index) {
	const uint8_t second[]{2};
	matched &= writer->write(second);
      }
      matched &= bytes.length() == 1 && bytes[0] == 1 + (index>>1);
      if (!(index & 1)) observed = uintptr_t(bytes.data());
      else matched &= observed == uintptr_t(bytes.data());
    };
    auto a = series->seek(0, callback);
    auto b = series->seek(0, callback);
    series->run([a, b, writer, done, &n, &matched] {
      const uint8_t first[]{1};
      bool ok = a->live() && b->live() && writer->write(first) && matched && n == 4;
      ok &= a->stop() == 2;
      ok &= b->stop() == 2;
      writer->stop([ok, done] { done(ok); });
    });
  }));
}

static void pendingDirectSave()
{
  ZuTestScopeRT(pendingDirectSave);
  using namespace ZdfDB;
  auto series = openBytes<true>("pending-bytes");
  ZuCheckRT(series);
  if (!series) return;
  const uint8_t old[]{1}, added[]{2};
  ZuCheckRT(withWriter(series.ptr(), [&old](auto writer, auto done) {
    bool ok = writer->write(ZuBSpan{old, 1});
    writer->stop([ok, done] { done(ok); });
  }));

  uint8_t full[4093];
  memset(full, 'x', sizeof(full));
  bool released = false, stoppedEarly = false;
  ZuBSpan before[1], after[1];
  ZuCheckRT(withWriter(series.ptr(), [
    s = series.ptr(), &added, &full, &released, &stoppedEarly, &before, &after
  ](auto writer, auto done) {
    Test::afterStore([
      s, &added, &full, &released, &stoppedEarly, &before, &after, writer, done
    ] {
      store->blkBytesTbl()->evict<0>(s->shard(), ZuFwdTuple(s->id(), BlkOffset{0}));
      // Journal admission can cross shards before the header lookup starts.
      // Read only once the backing table has actually intercepted that lookup.
      auto check = [s, &released, &stoppedEarly, &before, &after, writer, done] {
	s->read(1, before, [
	  s, &released, &stoppedEarly, &before, &after, writer, done
	](ReadResult result) {
	  bool pending = s->count() == 4 && result.is<ReadRange>() &&
	    before[0].length() == 1 && before[0][0] == 2;
	  writer->stop([s, &released, &stoppedEarly, &after, done, pending] {
	    if (!released) { stoppedEarly = true; return; }
	    s->read(1, after, [&after, done, pending](ReadResult committed) {
	      done(pending && committed.is<ReadRange>() &&
		after[0].length() == 1 && after[0][0] == 2);
	    });
	  });
	  released = true;
	  mx->run([s, early = stoppedEarly, done] {
	    FaultTbl::release(false);
	    if (early) s->run([done] { done(false); });
	  }, mx->sid("zdb_store"));
	});
      };
      FaultTbl::hold([s, check = ZuMv(check)] { s->run(check); }, "zdf.blk_bytes");
      if (!writer->write(ZuBSpan{added, 1}) ||
	  !writer->write(ZuBSpan{full, sizeof(full)}) ||
	  !writer->write(ZuBSpan{full, sizeof(full)})) {
	FaultTbl::hold({});
	writer->stop([done] { done(false); });
      }
    });
  }));
}

static bool dictRow(ZdfDB::SymColumn *series, uint32_t code, ZuCSpan text)
{
  return onColumn(series, [series, code, text](auto done) {
    store->dictTbl()->find<0>(series->shard(), ZuFwdTuple(series->id(), code),
      [text, done](ZdbRowRef<ZdfDB::DB::Dict> row) { done(row && text == row->data().text); });
  });
}

static bool readStrings(
  ZdfDB::SymColumn *series, Zdf::Offset offset, ZuSpan<ZuCSpan> dest, unsigned filled)
{
  using namespace ZdfDB;
  return onColumn(series, [series, offset, dest, filled](auto done) {
    series->read(offset, dest, [offset, filled, done](ReadResult result) {
      done(!result.type() && result.p<ReadRange>().filled == filled &&
	result.p<ReadRange>().next == offset + filled);
    });
  });
}

static bool rejectLabel(ZdfDB::SymColumn *series, ZuCSpan setting)
{
  using namespace ZdfDB;
  unsigned errors = 0;
  bool acquired = false;
  return onColumn(series, [series, setting, &errors, &acquired](auto done) {
    auto count = series->count();
    auto writes = FaultTbl::dictWrites();
    if (!series->write([series, count, writes, &errors, &acquired, done](auto writer) {
      acquired = true;
      bool ok = !writer->write("!") && series->count() == count;
      writer->stop([writes, ok, &errors, done] {
	done(ok && errors == 1 && FaultTbl::dictWrites() == writes);
      });
    }, [setting, &errors, &acquired, done](Event error) {
      if (!acquired) { done(false); return; }
      auto message = ZeString{} << error;
      if (ZuCSpan{message}.find(setting) >= 0) ++errors;
    })) done(false);
  });
}

static void stringSeries()
{
  ZuTestScope(stringSeries);
  using namespace ZdfDB;
  ZuCheck(!openStrings<true>("@df/reserved"));
  ZuCheck(!openStrings<false>("venue"));
  auto series = openStrings<true>("venue");
  ZuCheck(series);
  if (!series) return;
  ZuCSpan labels[6];
  ZuCheck(readStrings(series, 0, labels, 0));
  ZuCheck(withWriter(series.ptr(), [](auto writer, auto done) {
    writer->stop([writer, done] { writer->stop([done] { done(true); }); });
  }));

  auto writes = FaultTbl::dictWrites();
  series = nullptr;
  series = openStrings<false>("venue");
  ZuCheck(series);
  if (!series) return;
  ZuCheck(withWriter(series.ptr(), [s = series.ptr(), writes](auto writer, auto done) {
    bool ok = !s->count() && !s->dictEntries() && !s->dictBytes() &&
      !s->write([](auto) { failure = "second string writer"; },
	[](Event) { failure = "busy string writer error"; });
    char input[] = "XNAS";
    ok = ok && writer->write({input, 4}) && FaultTbl::dictWrites() == writes + 1;
    input[0] = '!';
    ok = ok && writer->write("XNAS") && writer->write({input, 0}) &&
      writer->write("") && FaultTbl::dictWrites() == writes + 1 &&
      writer->write("XNA") && writer->write("東京") &&
      s->dictEntries() == 3 && s->dictBytes() == 13 && s->count() == 6;
    writer->stop([ok, done] { done(ok); });
  }));
  ZuCheck(readStrings(series, 0, labels, 6));
  ZuCheck(labels[0] == "XNAS" && labels[1].data() == labels[0].data());
  ZuCheck(!labels[2].data() && !labels[3].data());
  ZuCheck(labels[4] == "XNA" && labels[5] == "東京");

  series = nullptr;
  series = openStrings<false>("venue");
  ZuCheck(series);
  if (!series) return;
  ZuCSpan embedded{"XNA\0S", 5};
  ZuCheck(withWriter(series.ptr(), [s = series.ptr(), embedded, writes](auto writer, auto done) {
    bool ok = s->count() == 6 && s->dictEntries() == 3 && s->dictBytes() == 13;
    for (unsigned i = 6; i <= MaxBlkCount && ok; ++i) ok = writer->write("XNAS");
    ok = ok && s->blkCount() == 2 && FaultTbl::dictWrites() == writes + 3 &&
      writer->write(embedded) && s->dictEntries() == 4 && s->dictBytes() == 18;
    writer->stop([ok, done] { done(ok); });
  }));

  series = nullptr;
  series = openStrings<false>("venue");
  ZuCheck(series);
  if (!series) return;
  ZuCheck(dictRow(series, 0, "XNAS"));
  ZuCheck(dictRow(series, 1, "XNA"));
  ZuCheck(dictRow(series, 2, "東京"));
  ZuCheck(dictRow(series, 3, embedded));
  ZuCheck(rejectLabel(series, "dictEntries"));
  ZuCheck(withWriter(series.ptr(), [](auto writer, auto done) {
    bool ok = writer->write("XNA") && writer->write({});
    writer->stop([ok, done] { done(ok); });
  }));
  ZuCheck(readStrings(series, MaxBlkCount - 1, labels, 5));
  ZuCheck(labels[0] == "XNAS" && labels[1] == "XNAS" && labels[2] == embedded &&
    labels[3] == "XNA" && !labels[4].data());
  ZuCheck(FaultTbl::dictWrites() == writes + 4);

  series = openStrings<true>("byte_limit");
  ZuCheck(series);
  if (!series) return;
  constexpr char longLabel[] = "1234567890123456789012345678901";
  ZuCheck(withWriter(series.ptr(), [s = series.ptr(), &longLabel](auto writer, auto done) {
    bool ok = writer->write("X") && writer->write(longLabel) &&
      s->dictEntries() == 2 && s->dictBytes() == 32;
    writer->stop([ok, done] { done(ok); });
  }));
  ZuCheck(rejectLabel(series, "dictBytes"));
  ZuCheck(readStrings(series, 0, labels, 2));
  ZuCheck(labels[0] == "X" && labels[1] == longLabel);
}

static bool insertString(
  ZdfDB::SymColumn *series, Zdf::Offset rank, ZuCSpan text, bool reject = false)
{
  using namespace ZdfDB;
  return withWriter(series, [series, rank, text, reject](auto writer, auto done) {
    auto count = series->count();
    auto entries = series->dictEntries();
    ZuCArray<16> input{text};
    if (!writer->insertAt(rank, input, [
      series, writer, rank, reject, count, entries, done
    ](LocateResult result) {
      bool ok = reject ?
	result.type() && series->count() == count && series->dictEntries() == entries :
	!result.type() && result.p<Offset>() == rank + 1 && series->count() == count + 1;
      writer->stop([ok, done] { done(ok); });
    })) writer->stop([done] { done(false); });
    if (input.length()) input[0] = '!';
  });
}

static bool cancelStrings(ZdfDB::SymColumn *series)
{
  using namespace ZdfDB;
  ZmRef<SymColumn::Reader> cursor;
  ZuCSpan values[2];
  unsigned errors = 0;
  bool cancelling = false;
  return onColumn(series, [series, &cursor, &values, &errors, &cancelling](auto done) {
    Test::afterStore([series, &cursor, &values, &errors, &cancelling, done] {
      evict(series, 0);
      FaultTbl::hold([&cursor, &errors, &cancelling, done] {
	cancelling = true;
	cursor->stop([&cursor, &errors, done] { done(cursor->stopped() && errors == 1); });
	FaultTbl::release(false);
      });
      series->read(0, values, [&cursor, &errors, &cancelling, done](ReadResult result) {
	if (result.type()) ++errors;
	if (!cancelling) {
	  FaultTbl::hold({});
	  if (cursor) cursor->stop([done] { done(false); });
	  else done(false);
	}
      }, &cursor);
    });
  });
}

static void stringInserts()
{
  ZuTestScope(stringInserts);
  using namespace ZdfDB;
  auto series = openStrings<true>("venue_edits");
  ZuCheck(series);
  if (!series) return;
  ZuCheck(withWriter(series.ptr(), [](auto writer, auto done) {
    bool ok = true;
    for (unsigned i = 0; i <= MaxBlkCount && ok; ++i) ok = writer->write("old");
    writer->stop([ok, done] { done(ok); });
  }));
  ZuCheck(insertString(series, MaxBlkCount, "seam"));
  ZuCheck(insertString(series, 0, "first"));
  ZuCheck(insertString(series, 17, "middle"));
  ZuCheck(insertString(series, MaxBlkCount + 4, "old"));
  ZuCheck(insertString(series, 3, "excess", true));
  series = nullptr;
  series = openStrings<false>("venue_edits");
  ZuCheck(series);
  if (!series) return;
  ZuCheck(cancelStrings(series));
  ZuCheck(dictRow(series, 0, "old"));
  ZuCheck(dictRow(series, 1, "seam"));
  ZuCheck(dictRow(series, 2, "first"));
  ZuCheck(dictRow(series, 3, "middle"));
  ZuCheck(onColumn(series.ptr(), [s = series.ptr()](auto done) {
    done(s->blkCount() == 3 && s->count() == MaxBlkCount + 5);
  }));
  ZtArray<ZuCSpan, ZtArrayHeapID<"ZdfDB.Test.Labels">> labels;
  labels.length(MaxBlkCount + 5);
  ZuCheck(readStrings(series, 0, labels, labels.length()));
  bool ok = true;
  for (unsigned i = 0; i < MaxBlkCount + 5 && ok; ++i) {
    ZuCSpan expected = i == 0 ? "first" : i == 17 ? "middle" :
      i == MaxBlkCount + 2 ? "seam" : "old";
    ok = labels[i] == expected;
  }
  ZuCheck(ok);

  // Alternating nulls and code zero saturate bytes before the count limit.
  uint8_t bytes[BlkSize];
  IntEncoder probe{bytes, bytes + BlkSize};
  unsigned count = 0;
  while (count < MaxBlkCount && probe.write(count & 1 ? ZuCmp<int128_t>::null() : 0)) ++count;
  ZuCheck(count && count < MaxBlkCount);
  series = openStrings<true>("venue_bytes");
  ZuCheck(series);
  if (!series) return;
  ZuCheck(withWriter(series.ptr(), [s = series.ptr(), count](auto writer, auto done) {
    bool ok = true;
    for (unsigned i = 0; i < count && ok; ++i) ok = writer->write(i & 1 ? "" : "old");
    ok = ok && s->blkCount() == 1;
    writer->stop([ok, done] { done(ok); });
  }));
  ZuCheck(insertString(series, 0, {}));
  series = nullptr;
  series = openStrings<false>("venue_bytes");
  ZuCheck(series);
  if (!series) return;
  ZuCheck(onColumn(series.ptr(), [s = series.ptr()](auto done) {
    done(s->blkCount() == 2 && s->dictEntries() == 1);
  }));
  ZuCheck(readStrings(series, 0, labels, count + 1));
  ok = true;
  for (unsigned i = 0; i <= count && ok; ++i) ok = labels[i] == (i & 1 ? "old" : "");
  ZuCheck(ok);
}

static bool purgeStrings(ZdfDB::SymColumn *series, unsigned cycle, Zdf::Offset &first)
{
  using namespace ZdfDB;
  // Each cycle introduces a new single-byte label. Keep two values in the
  // last block and refer to the first code again after purging its origin.
  if (!withWriter(series, [series, cycle](auto writer, auto done) {
    char label = 'A' + cycle;
    bool ok = true;
    for (unsigned i = 0; ok && i <= PurgeOffset && series->blkCount() <= IndexBlkSize; ++i)
      ok = writer->write(i & 1 ? ZuCSpan{} : ZuCSpan{&label, 1});
    ok = ok && writer->write("A");
    writer->stop([ok, done] { done(ok); });
  })) return false;
  return onColumn(series, [series, cycle, &first](auto done) {
    first = series->count() - 2;
    series->seek(first + 1, [series, cycle, first, done](auto &ctrl, ZuCSpan label) {
      ctrl.purge();
      bool ok = label == "A" && series->head() == (cycle + 1) * IndexBlkSize &&
	series->firstOffset() == first && series->blkCount() == 1 &&
	series->dictEntries() == cycle + 1 && series->dictBytes() == cycle + 1;
      ctrl.stop([ok, done] { done(ok); });
      return false;
    }, [done](Event) { done(false); });
  });
}

struct StringReceiver {
  ZmRef<ZdfDB::SymColumn::Reader>		&reader;
  ZmFn<void(bool)>			done;
  ZuCSpan				view;
  unsigned				count = 0;
  bool					ok = true;

  void value(ZdfDB::SymColumn::Reader::Ctrl &, ZuCSpan label) {
    if (count < 2) ok &= label == "A" && label.data() == view.data();
    else ok &= !label;
    ++count;
  }

  void caughtUp() {
    reader->stop([done = ZuMv(done), matched = ok && count == 3] { done(matched); });
  }
  void error(Zdf::Event) { done(false); }
};

static void stringRetention()
{
  ZuTestScopeRT(stringRetention);
  using namespace ZdfDB;
  auto series = openStrings<true>("venue_purge");
  ZuCheckRT(series);
  if (!series) return;
  auto writes = FaultTbl::dictWrites();
  Offset first = 0;
  ZuCSpan held[1];
  for (unsigned cycle = 0; cycle < 4; ++cycle) {
    bool ok = purgeStrings(series, cycle, first);
    ZuCheckRT(ok);
    if (!ok) return;
    if (!cycle) ZuCheckRT(readStrings(series, first + 1, held, 1));
    ZuCheckRT(held[0] == "A");
    ZuCheckRT(FaultTbl::dictWrites() == writes + cycle + 1);
    ZuCheckRT(insertString(series, first - 1, "invalid", true));
  }
  ZuCSpan prior[2];
  ZuCheckRT(readStrings(series, first, prior, 2));
  ZuCheckRT(held[0].data() == prior[1].data());
  bool wasNull = !prior[0];
  ZuCheckRT(rejectLabel(series, "dictEntries"));
  ZuCheckRT(insertString(series, first, "B"));
  ZuCheckRT(withWriter(series.ptr(), [](auto writer, auto done) {
    bool ok = writer->write("A") && writer->write("");
    writer->stop([ok, done] { done(ok); });
  }));
  ZuCheckRT(FaultTbl::dictWrites() == writes + 4);
  series = nullptr;
  series = openStrings<false>("venue_purge");
  ZuCheckRT(series);
  if (!series) return;
  ZuCheckRT(onColumn(series.ptr(), [s = series.ptr(), first](auto done) {
    evict(s, s->head());
    done(s->dictEntries() == 4 && s->dictBytes() == 4 && s->firstOffset() == first);
  }));
  auto reads = FaultTbl::payloadReads();
  ZuCSpan retained[5];
  ZuCheckRT(readStrings(series, first, retained, 5));
  ZuCheckRT(FaultTbl::payloadReads() > reads);
  ZuCheckRT(retained[0] == "B" && retained[1] == (wasNull ? "" : "D") &&
    retained[2] == "A" && retained[3] == "A" && !retained[4]);

  // Drop the caller's series handle before the first replay callback.
  ZmRef<SymColumn::Reader> reader;
  ZuCheckRT(onColumn(series.ptr(), [&series, &reader, first, view = retained[2]](auto done) {
    reader = series->follow(first + 2, StringReceiver{reader, ZuMv(done), view});
    series = nullptr;
  }));
}

static constexpr int128_t integerValue(unsigned i)
{
  constexpr auto min = ZuCmp<int128_t>::minimum();
  constexpr auto max = ZuCmp<int128_t>::maximum();
  constexpr auto null = ZuCmp<int128_t>::null();
  constexpr auto wide = int128_t(1) << 117;
  constexpr int128_t values[]{min, max, 1, min, null, max, -wide, wide + 1, wide + 1};
  return values[i % (sizeof(values) / sizeof(*values))];
}

template <typename Decoder>
static void integerByteRollover(ZdfDB::IDString name)
{
  ZuTestScope(integerByteRollover);
  using namespace ZdfDB;
  uint8_t bytes[BlkSize];
  typename Decoder::Encoder probe{bytes, bytes + BlkSize};
  unsigned split = 0;
  for (; split < MaxBlkCount; ++split)
    if (!probe.write(integerValue(split))) break;
  ZuCheck(split > 0 && split < MaxBlkCount);
  if (!split || split == MaxBlkCount) return;
  auto series = openTestColumn<Decoder, true>(name);
  ZuCheck(series);
  if (!series) return;
  auto seeded = withWriter(series.ptr(), [&series, split](auto writer, auto done) {
    bool ok = true;
    for (unsigned i = 0; i < split && ok; ++i) ok = writer->write(integerValue(i));
    ok = ok && series->blkCount() == 1;
    writer->stop([done, ok] { done(ok); });
  });
  ZuCheck(seeded);
  if (!seeded) return;
  series = openTestColumn<Decoder, false>(name);
  ZuCheck(series);
  if (!series) return;
  const unsigned count = split + 17;
  auto appended = withWriter(series.ptr(), [&series, split, count](auto writer, auto done) {
    bool ok = series->count() == split && writer->write(integerValue(split));
    ok = ok && series->blkCount() == 2 && writer->encoder().offset() == 1;
    for (unsigned i = split + 1; i < count && ok; ++i) ok = writer->write(integerValue(i));
    writer->stop([done, ok] { done(ok); });
  });
  ZuCheck(appended);
  if (!appended) return;
  series = openTestColumn<Decoder, false>(name);
  ZuCheck(series);
  if (!series) return;
  constexpr unsigned capacity = 24;
  int128_t values[capacity];
  for (unsigned start = 0; start < count; start += capacity) {
    auto length = count - start;
    if (length > capacity) length = capacity;
    ZuCheck(onColumn(series.ptr(), [&series, start, length, &values](auto done) {
      series->read(start, {values, length}, [start, length, &values, done](ReadResult result) {
	bool ok = result.is<ReadRange>() && result.p<ReadRange>().filled == length &&
	  result.p<ReadRange>().next == start + length;
	for (unsigned i = 0; i < length && ok; ++i) ok = values[i] == integerValue(start + i);
	done(ok);
      });
    }));
  }
}

static constexpr int128_t IntegerKey = int128_t(1) << 90;

template <typename Decoder>
static void integerOrdered(ZdfDB::IDString name)
{
  ZuTestScope(integerOrdered);
  using namespace ZdfDB;
  auto series = openTestColumn<Decoder, true>(name);
  ZuCheck(series);
  if (!series) return;
  auto seeded = withWriter(series.ptr(), [&series](auto writer, auto done) {
    bool ok = true;
    for (Offset i = 0; i < PurgeOffset - 1 && ok; ++i) ok = writer->write(-IntegerKey);
    ok = ok && writer->write(IntegerKey) && writer->write(IntegerKey) &&
      series->blkCount() == IndexBlkSize + 1 && writer->encoder().offset() == 1;
    if (!ok) {
      writer->stop([done] { done(false); });
      return;
    }
    series->locate(IntegerKey, [writer, done](LocateResult result) {
      bool ok = result.is<Offset>() && result.p<Offset>() == PurgeOffset - 1;
      writer->stop([ok, done] { done(ok); });
    });
  });
  ZuCheck(seeded);
  if (!seeded) return;
  ZuCheck(onColumn(series.ptr(), [&series](auto done) {
    evict(series, IndexBlkSize - 1);
    series->locate(IntegerKey, [done](LocateResult result) {
      done(result.is<Offset>() && result.p<Offset>() == PurgeOffset - 1);
    });
  }));
  auto purged = onColumn(series.ptr(), [&series](auto done) {
    series->seek(PurgeOffset, [&series, done](auto &ctrl, int128_t value) {
      ctrl.purge();
      bool ok = value == IntegerKey && series->head() == IndexBlkSize &&
	series->firstOffset() == PurgeOffset;
      ctrl.stop([ok, done] { done(ok); });
      return false;
    }, [done](Event) { done(false); });
  });
  ZuCheck(purged);
  if (!purged) return;

  series = openTestColumn<Decoder, false>(name);
  ZuCheck(series);
  if (!series) return;
  ZuCheck(withWriter(series.ptr(), [&series](auto writer, auto done) {
    if (!writer->write(IntegerKey + 3)) {
      writer->stop([done] { done(false); });
      return;
    }
    series->locate(IntegerKey + 1, [writer, done](LocateResult result) {
      bool ok = result.is<Offset>() && result.p<Offset>() == PurgeOffset + 1;
      writer->stop([ok, done] { done(ok); });
    });
  }));
  constexpr int128_t keys[]{0, IntegerKey, IntegerKey + 1, IntegerKey + 4};
  constexpr Offset offsets[]{PurgeOffset, PurgeOffset, PurgeOffset + 1, PurgeOffset + 2};
  for (unsigned i = 0; i < sizeof(keys) / sizeof(*keys); ++i) {
    const auto key = keys[i];
    const auto offset = offsets[i];
    ZuCheck(onColumn(series.ptr(), [&series, key, offset](auto done) {
      evict(series, IndexBlkSize);
      series->locate(key, [offset, done](LocateResult result) {
	done(result.is<Offset>() && result.p<Offset>() == offset);
      });
    }));
  }
  ZmRef<typename ZdfDB::Column<Decoder>::Reader> reader;
  bool cancelling = false, delivered = false;
  ZuCheck(onColumn(series.ptr(), [&series, &reader, &cancelling, &delivered](auto done) {
    Test::afterStore([&series, &reader, &cancelling, &delivered, done] {
      evict(series, IndexBlkSize);
      FaultTbl::hold([&reader, &cancelling, &delivered, done] {
	cancelling = true;
	reader->stop([&reader, &delivered, done] { done(reader->stopped() && !delivered); });
	FaultTbl::release(false);
      });
      reader = series->seek(PurgeOffset, [&cancelling, &delivered, done](auto &ctrl, int128_t) {
	delivered = true;
	if (!cancelling) {
	  FaultTbl::hold({});
	  ctrl.stop([done] { done(false); });
	}
	return false;
      }, [&cancelling, &delivered, done](Event) {
	delivered = true;
	if (!cancelling) {
	  FaultTbl::hold({});
	  done(false);
	}
      });
    });
  }));
}

template <typename Value>
static bool spliceEqual(Value a, Value b)
{
  if constexpr (ZuIsSame<Value, double>{})
    return ZuPun<double, uint64_t>(a).out == ZuPun<double, uint64_t>(b).out;
  else
    return a == b;
}

template <typename Decoder>
static auto seriesValue(typename Decoder::Value value)
{
  using Value = typename ZdfDB::Column<Decoder>::Value;
  if constexpr (ZuIsSame<Value, ZuDecimal>{}) return ZuDecimal{ZuDecimal::Unscaled{value}};
  else return value;
}

struct SpliceCase {
  enum { BytePattern = 3 };

  unsigned	count;
  unsigned	rank;
  unsigned	run;

  template <typename Value> Value value(unsigned i) const {
    if (run == BytePattern) {
      uint64_t lo = uint64_t(i + 1) * 0x9e3779b97f4a7c15ULL;
      if constexpr (ZuIsSame<Value, double>{})
	return ZuPun<uint64_t, double>(lo).out;
      else
	return int128_t((uint128_t((lo ^ (lo>>11))>>2)<<64) | lo);
    }
    if constexpr (ZuIsSame<Value, double>{}) {
      if (i == 5) return -0.;
      if (i == 6) return ZuPun<uint64_t, double>(0x7ff8000000000042ULL).out;
    }
    unsigned neighbor = rank == count && rank ? rank - 1 : rank;
    if (i == neighbor && run == 2) return Value(12);
    return i == ZdfDB::MaxBlkCount ? Value(31) : Value(7);
  }

  template <typename Value> Value added() const {
    if (run == BytePattern) return value<Value>(count);
    return run == 0 ? Value(7) : Value(9);
  }
};

template <typename Decoder, typename Fn>
static bool verifySplice(
  unsigned n, const ZdfDB::Blk &left, const ZdfDB::DB::BlkDataBuf &leftBuf,
  const ZdfDB::Blk &right, const ZdfDB::DB::BlkDataBuf &rightBuf,
  unsigned count, unsigned rank, typename Decoder::Value added, Fn original)
{
  using namespace ZdfDB;
  using Value = typename Decoder::Value;
  unsigned i = 0;
  auto verify = [&i, &left, count, rank, added, &original](
    const Blk &blk, const DB::BlkDataBuf &buf
  ) {
    if (blk.offset() != left.offset() + i || blk.count() > MaxBlkCount ||
	!buf.length() || buf.length() > BlkSize) return false;
    Decoder d{buf.data(), buf.data() + buf.length()};
    Value value{};
    for (unsigned j = 0; j < blk.count(); ++j, ++i) {
      if (i > count || !d.read(value)) return false;
      if (!spliceEqual(value, i == rank ? added : original(i - (i > rank)))) return false;
    }
    return spliceEqual(blk.template last<Value>(), value);
  };
  return n && verify(left, leftBuf) &&
    (n == 1 || verify(right, rightBuf)) && i == count + 1;
}

template <typename Decoder>
static unsigned byteLimit(typename Decoder::Encoder &writer)
{
  SpliceCase input{0, 0, SpliceCase::BytePattern};
  using Value = typename Decoder::Value;
  unsigned count = 0;
  while (count < ZdfDB::MaxBlkCount && writer.write(input.value<Value>(count))) ++count;
  return count;
}

template <typename Decoder>
static void spliceByteLimit()
{
  ZuTestScope(spliceByteLimit);
  using namespace ZdfDB;
  using Value = typename Decoder::Value;
  uint8_t bytes[BlkSize];
  typename Decoder::Encoder w{bytes, bytes + BlkSize};
  unsigned count = byteLimit<Decoder>(w);
  w.finish();
  ZuCheck(count && count < MaxBlkCount);
  if (!count || count == MaxBlkCount) return;
  Blk left, right;
  DB::BlkDataBuf leftBuf, rightBuf;
  SpliceCase input{count, count, SpliceCase::BytePattern};
  auto original = [input](unsigned i) { return input.value<Value>(i); };
  auto added = input.added<Value>();
  auto n = Blk::splice<Decoder>(
    {bytes, unsigned(w.pos() - bytes)}, count, count, added,
    left, leftBuf, right, rightBuf);
  ZuCheck(n == 2 && verifySplice<Decoder>(
    n, left, leftBuf, right, rightBuf, count, count, added, original));
}

template <typename Decoder>
static void spliceCases()
{
  ZuTestScope(spliceCases);
  using namespace ZdfDB;
  using Value = typename Decoder::Value;
  ZuTestCall(spliceByteLimit<Decoder>);
  for (unsigned resumed = 0; resumed < 2; ++resumed)
    for (unsigned full = 0; full < 2; ++full)
      for (unsigned pos = 0; pos < 3; ++pos)
	for (unsigned run = 0; run < 3; ++run) {
	  unsigned count = full ? MaxBlkCount : 21;
	  unsigned rank = pos == 0 ? 0 : pos == 1 ? count>>1 : count;
	  SpliceCase input{count, rank, run};
	  auto original = [input](unsigned i) { return input.value<Value>(i); };
	  Value added = input.added<Value>();
	  uint8_t bytes[BlkSize];
	  typename Decoder::Encoder w{bytes, bytes + BlkSize};
	  bool valid = true;
	  unsigned split = resumed ? count>>1 : count;
	  for (unsigned i = 0; i < split && valid; ++i) valid = w.write(original(i));
	  w.finish();
	  if (resumed && valid) {
	    Decoder d{bytes, w.pos()};
	    Value last;
	    for (unsigned i = 0; i < split && valid; ++i) valid = d.read(last);
	    if (valid) {
	      typename Decoder::Encoder continuation{d, bytes + BlkSize};
	      for (unsigned i = split; i < count && valid; ++i)
		valid = continuation.write(original(i));
	      continuation.finish();
	      w = ZuMv(continuation);
	    }
	  }
	  if (valid) {
	    Blk left, right;
	    left.offset(13);
	    DB::BlkDataBuf leftBuf, rightBuf;
	    unsigned n = Blk::splice<Decoder>(
	      {bytes, unsigned(w.pos() - bytes)}, count, rank, added,
	      left, leftBuf, right, rightBuf);
	    valid = n == full + 1 && left.offset() == 13 && verifySplice<Decoder>(
	      n, left, leftBuf, right, rightBuf, count, rank, added, original);
	  }
	  ZuCHECK(valid, "resumed=", resumed, " full=", full, " position=", pos, " shape=", run);
	}
}

template <typename Decoder>
static bool seedSplice(ZdfDB::Column<Decoder> *series, auto writer, SpliceCase input)
{
  using PValue = typename Decoder::Value;
  for (unsigned i = 0; i < input.count; ++i)
    if (!writer->write(seriesValue<Decoder>(input.value<PValue>(i)))) return false;
  return series->count() == input.count;
}

template <typename Decoder>
static void readSplice(
  ZdfDB::Column<Decoder> *series, SpliceCase input,
  ZuSpan<typename ZdfDB::Column<Decoder>::Value> values, ZmFn<void(bool)> done)
{
  using PValue = typename Decoder::Value;
  if (series->count() != values.length()) { done(false); return; }
  series->read(0, values, [input, values, done = ZuMv(done)](ZdfDB::ReadResult result) {
    const auto end = values.length();
    if (result.type() || result.p<ZdfDB::ReadRange>().filled != end ||
	result.p<ZdfDB::ReadRange>().next != end) { done(false); return; }
    for (unsigned i = 0; i < end; ++i) {
      auto expected = i > input.count ? PValue(47) : i == input.rank ?
	input.added<PValue>() : input.value<PValue>(i - (i > input.rank));
      if (!spliceEqual(values[i], seriesValue<Decoder>(expected))) { done(false); return; }
    }
    done(true);
  });
}

template <typename Decoder>
static bool storedSplice(ZdfDB::IDString name, SpliceCase input, bool reloaded, unsigned blocks)
{
  using namespace ZdfDB;
  using Value = typename ZdfDB::Column<Decoder>::Value;
  using PValue = typename Decoder::Value;
  auto series = openTestColumn<Decoder, true>(name);
  if (!series) return false;
  if (reloaded) {
    if (!withWriter(series.ptr(), [series, input](auto writer, auto done) {
      bool seeded = seedSplice(series.ptr(), writer, input);
      writer->stop([seeded, done] { done(seeded); });
    })) return false;
    series = nullptr;
    series = openTestColumn<Decoder, false>(name);
    if (!series || !onColumn(series.ptr(), [series](auto done) {
      evict(series, 0);
      done(true);
    })) return false;
  }
  ZtArray<Value, ZtArrayHeapID<"ZdfDB.Test.Splice">> storage;
  storage.length(input.count + 2);
  ZuSpan<Value> values{storage.data(), input.count + 1};
  ZuSpan<Value> fullValues{storage.data(), storage.length()};
  auto reads = FaultTbl::payloadReads();
  if (!withWriter(series.ptr(), [series, input, reloaded, blocks, values, reads](
    auto writer, auto done
  ) {
    bool ready = reloaded ? FaultTbl::payloadReads() > reads :
      seedSplice(series.ptr(), writer, input);
    if (!ready) { writer->stop([done] { done(false); }); return; }
    auto reader = series->seek(MaxOffset, [](auto &, Value) { return true; });
    series->run([series, reader, writer, input, blocks, values, done] {
      auto added = seriesValue<Decoder>(input.added<PValue>());
      if (!reader->live() || !writer->insertAt(input.rank, added, [
	series, reader, writer, input, blocks, values, done
      ](LocateResult result) {
	auto ok = !result.type() && result.p<Offset>() == input.rank + 1 &&
	  series->blkCount() == blocks && reader->live() &&
	  series->inserted() == (input.rank < input.count) &&
	  reader->offset() == input.count + 1;
	reader->pause();
	ok &= reader->stop() == input.count + 1;
	if (!ok) { writer->stop([done] { done(false); }); return; }
	readSplice(series.ptr(), input, values, [writer, done](bool matched) {
	  writer->stop([matched, done] { done(matched); });
	});
      })) {
	reader->stop();
	writer->stop([done] { done(false); });
      }
    });
  })) return false;
  series = nullptr;
  series = openTestColumn<Decoder, false>(name);
  if (!series || !onColumn(series.ptr(), [series, input, blocks, values](auto done) {
    if (series->blkCount() != blocks) { done(false); return; }
    readSplice(series.ptr(), input, values, ZuMv(done));
  })) return false;
  if (!withWriter(series.ptr(), [](auto writer, auto done) {
    bool ok = writer->write(seriesValue<Decoder>(PValue(47)));
    writer->stop([ok, done] { done(ok); });
  })) return false;
  series = nullptr;
  series = openTestColumn<Decoder, false>(name);
  return series && onColumn(series.ptr(), [series, input, fullValues](auto done) {
    readSplice(series.ptr(), input, fullValues, ZuMv(done));
  });
}

template <typename Decoder>
static void insertMatrix(const char *codec)
{
  ZuTestScopeRT(insertMatrix);
  using namespace ZdfDB;
  unsigned n = 0;
  for (unsigned reloaded = 0; reloaded < 2; ++reloaded)
    for (unsigned full = 0; full < 2; ++full)
      for (unsigned pos = 0; pos < 3; ++pos)
	for (unsigned run = 0; run < 3; ++run) {
	  unsigned count = full ? MaxBlkCount : 21;
	  unsigned rank = pos == 0 ? 0 : pos == 1 ? count>>1 : count;
	  IDString name;
	  name << "edit_" << codec << '_' << ZuBoxed(++n);
	  ZuCheckRT(storedSplice<Decoder>(name, {count, rank, run}, reloaded, 1 + full),
	    log_(codec, " reloaded=", reloaded, " full=", full, " position=", pos, " run=", run));
	}
  uint8_t bytes[BlkSize];
  typename Decoder::Encoder probe{bytes, bytes + BlkSize};
  unsigned count = byteLimit<Decoder>(probe);
  ZuCheckRT(count && count < MaxBlkCount);
  if (!count || count == MaxBlkCount) return;
  for (unsigned reloaded = 0; reloaded < 2; ++reloaded) {
    IDString name;
    name << "edit_byte_" << codec << '_' << ZuBoxed(reloaded);
    SpliceCase input{count, count>>1, SpliceCase::BytePattern};
    ZuCheckRT(storedSplice<Decoder>(name, input, reloaded, 2),
      log_(codec, " reloaded=", reloaded, " byte-limited middle insertion"));
  }
}

template <typename Decoder, typename Base, unsigned Order>
static void repeatCodes()
{
  ZuTestScopeRT(repeatCodes);
  using namespace ZdfDB;
  constexpr unsigned Run = 127, Rank = 2*Run, Count = 4*Run;
  uint8_t bytes[BlkSize];
  typename Decoder::Encoder encoder{bytes, bytes + BlkSize};
  bool seeded = true;
  for (unsigned i = 0; i < Count && seeded; ++i) seeded = encoder.write(0);
  encoder.finish();
  ZuCheckRT(seeded);
  if (!seeded) return;
  for (int128_t value = 0; value <= 9; value += 9) {
    Blk left, right;
    DB::BlkDataBuf buf, spare;
    left.offset(0);
    auto blocks = Blk::splice<Decoder>({bytes, unsigned(encoder.pos() - bytes)},
      Count, Rank, value, left, buf, right, spare);
    ZuCheckRT(blocks == 1);
    if (blocks != 1) continue;
    Base decoder{buf.data(), buf.data() + buf.length()};
    unsigned pos = 0, saturated = 0;
    bool matched = true;
    bool read = decoder.seek(Count + 1, [value, &pos, &saturated, &matched](
      int128_t raw, unsigned length
    ) {
      saturated += length == Run;
      for (unsigned end = pos + length; pos < end; ++pos) {
	int128_t expected = pos == Rank ? value : 0;
	if constexpr (Order > 0) if (pos == Rank + 1) expected = -value*Order;
	if constexpr (Order == 2) if (pos == Rank + 2) expected = value;
	matched &= raw == expected;
      }
    });
    ZuCheckRT(read && matched && saturated >= 3);
  }
}

static void liveInsertions()
{
  ZuTestScopeRT(liveInsertions);
  using namespace ZdfDB;
  auto series = openTestColumn<IntDecoder, true>("live_insertions");
  ZuCheckRT(series);
  if (!series) return;
  unsigned received = 0;
  auto ok = withWriter(series.ptr(), [series, &received](auto writer, auto done) {
    auto reader = series->seek(0, [&received](auto &ctrl, int128_t value) {
      if (received >= 4 || value != "ABCF"[received] ||
	  ctrl.reader.offset() != (received == 3 ? 6 : received + 1))
	received = 5;
      else
	++received;
      return true;
    });
    series->run([reader, writer, done, &received] {
      auto finish = [reader, writer, done](bool ok) {
	auto offset = reader->stop();
	writer->stop([ok, offset, done] { done(ok && offset == 6); });
      };
      if (!reader->live() || !writer->write('A') ||
	  !writer->write('B') || !writer->write('C')) {
	finish(false);
	return;
      }
      if (!writer->insertAt(0, 'D', [reader, writer, finish, &received](LocateResult result) {
	if (result.type() || reader->offset() != 4) { finish(false); return; }
	if (!writer->insertAt(0, 'E', [
	  reader, writer, finish, &received
	](LocateResult result) {
	  finish(!result.type() && reader->offset() == 5 && received == 3 &&
	    writer->write('F') && received == 4);
	})) finish(false);
      })) finish(false);
    });
  });
  ZuCheckRT(ok);
  int128_t values[6];
  ZuCheckRT(onColumn(series.ptr(), [series, &values](auto done) {
    series->read(0, values, [done, &values](ReadResult result) {
      bool ok = !result.type() && result.p<ReadRange>().filled == 6;
      for (unsigned i = 0; ok && i < 6; ++i) ok = values[i] == "EDABCF"[i];
      done(ok);
    });
  }));
}

static void insertBoundaries()
{
  ZuTestScope(insertBoundaries);
  using namespace ZdfDB;
  ZuCheck(storedSplice<IntDecoder>("edit_empty", {0, 0, 1}, false, 1));
  ZuCheck(storedSplice<IntDecoder>(
    "edit_seam", {MaxBlkCount + 1, MaxBlkCount, 2}, false, 2));
  ZuCheck(storedSplice<FloatDecoder>(
    "edit_live_suffix", {MaxBlkCount + 1, MaxBlkCount - 1, 1}, false, 3));

  // purgeBoundary has retained the last block and appended the value 3.
  auto series = openTestColumn<DecimalDecoder, false>("purge_boundary");
  ZuCheck(series);
  if (!series) return;
  auto inserted = withWriter(series.ptr(), [series](auto writer, auto done) {
    writer->insertAt(PurgeOffset - 1, ZuDecimal{0}, [series, writer, done](LocateResult result) {
      if (!result.type() || series->inserted() || series->count() != PurgeOffset + 2) {
	writer->stop([done] { done(false); });
	return;
      }
      writer->insertAt(PurgeOffset, ZuDecimal{1}, [writer, done](LocateResult result) {
	bool ok = !result.type() && result.p<Offset>() == PurgeOffset + 1;
	writer->stop([done, ok] { done(ok); });
      });
    });
  });
  ZuCheck(inserted);
  if (!inserted) return;
  series = nullptr;
  series = openTestColumn<DecimalDecoder, false>("purge_boundary");
  ZuDecimal retained[3];
  ZuCheck(series && onColumn(series.ptr(), [series, &retained](auto done) {
    if (series->firstOffset() != PurgeOffset || series->count() != PurgeOffset + 3) {
      done(false);
      return;
    }
    series->read(PurgeOffset, retained, [series, &retained, done](ReadResult result) {
      if (result.type() || result.p<ReadRange>().filled != 3 ||
	  retained[0] != ZuDecimal{1} || retained[1] != ZuDecimal{2} ||
	  retained[2] != ZuDecimal{3}) { done(false); return; }
      series->locate(ZuDecimal{2}, [done](LocateResult result) {
	done(!result.type() && result.p<Offset>() == PurgeOffset + 1);
      });
    });
  }));
}

static void readBatches()
{
  ZuTestScope(readBatches);
  using namespace ZdfDB;
  auto series = openTestColumn<FloatDecoder, false>("edit_live_suffix");
  ZuCheck(series);
  if (!series) return;
  ZmRef<Reader<FloatDecoder>> cursor;
  double values[32];
  ZuCheck(onColumn(series.ptr(), [series, &cursor, &values](auto done) {
    series->read(32, values, [series, &cursor, &values, done](ReadResult result) {
      if (result.type() || result.p<ReadRange>().next != 64 || !cursor) {
	if (cursor) cursor->stop([done] { done(false); });
	else done(false);
	return;
      }
      auto first = cursor;
      series->read(64, values, [first, &cursor, &values, done](ReadResult second) {
	bool ok = cursor.ptr() == first.ptr() && !second.type() &&
	  second.p<ReadRange>().next == 96 && second.p<ReadRange>().filled == 32;
	if (ok) for (auto v : values) ok &= v == 7.;
	cursor->stop([ok, done] { done(ok); });
      }, &cursor);
    }, &cursor);
  }));
}

struct InsertSample {
  uint64_t	ns = 0;
  unsigned	reads = 0;
};

static bool timedInserts(
  ZdfDB::IDString name, bool cold, unsigned blocks,
  InsertSample &split, InsertSample &repack)
{
  using namespace ZdfDB;
  auto series = openTestColumn<IntDecoder, true>(name);
  if (!series) return false;
  unsigned count = blocks * MaxBlkCount + 1;
  if (!withWriter(series.ptr(), [count](auto writer, auto done) {
    bool ok = true;
    for (unsigned i = 0; i < count && ok; ++i) ok = writer->write(7);
    writer->stop([done, ok] { done(ok); });
  })) return false;

  enum { Repeats = 16 };
  constexpr Offset rank = MaxBlkCount>>2;
  for (unsigned i = 0; i <= Repeats; ++i) {
    auto &sample = i ? repack : split;
    if (!withWriter(series.ptr(), [series, cold, &sample](auto writer, auto done) {
      if (cold) evict(series, 0);
      auto reads = FaultTbl::payloadReads();
      auto start = Zm::monotonicNS();
      if (!writer->insertAt(rank, 7, [writer, done, start, reads, &sample](LocateResult result) {
	sample.ns += Zm::monotonicNS() - start;
	sample.reads += FaultTbl::payloadReads() - reads;
	bool ok = result.is<Offset>() && result.p<Offset>() == rank + 1;
	writer->stop([done, ok] { done(ok); });
      })) writer->stop([done] { done(false); });
    })) return false;
  }
  series = openTestColumn<IntDecoder, false>(name);
  if (!series) return false;
  return withWriter(series.ptr(), [series, count](auto writer, auto done) {
    if (!writer->write(8)) { writer->stop([done] { done(false); }); return; }
    writer->stop([series, count, done] {
      int128_t expected = 8;
      series->locate(expected, [count, done](LocateResult result) {
	done(result.is<Offset>() && result.p<Offset>() == count + Repeats + 1);
      });
    });
  });
}

static void insertCache()
{
  ZuTestScope(insertCache);
  InsertSample warmSplit, warmRepack, coldSplit, coldRepack;
  InsertSample longSplit, longRepack;
  bool warm = timedInserts("insert_warm", false, 2, warmSplit, warmRepack);
  bool cold = timedInserts("insert_cold", true, 2, coldSplit, coldRepack);
  bool longer = timedInserts("insert_long", false, 8, longSplit, longRepack);
  ZuCheck(warm && cold && longer);
  if (!warm || !cold || !longer) return;
  ZuCheck(warmRepack.reads < coldRepack.reads);
  auto report = [](const char *label, const InsertSample &sample) {
    log_(label, " total ns=", sample.ns, " payload reads=", sample.reads);
  };
  report("warm split with 2 later blocks", warmSplit);
  report("warm repack with 2 later blocks", warmRepack);
  report("evicted split with 2 later blocks", coldSplit);
  report("evicted repack with 2 later blocks", coldRepack);
  report("warm split with 8 later blocks", longSplit);
  report("warm repack with 8 later blocks", longRepack);
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfColumnTest");
  parse(argc, argv);
  ZuTestMain();
  auto module = zdftest::storeModule();
  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(
      module, getenv("ZDB_CONNECT"), true, false, "dictEntries: 4, dictBytes: 32,\n");
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new zdftest::SagaDB();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    auto limits = ZdfDB::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "zdfcolumntest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	if (store) store->close();
	ZiLOG(Info, "zdfcolumntest", "INACTIVE");
      }
    }, module ? ZmRef<Zdb_::Store>{} :
      ZmRef<Zdb_::Store>{new ZdbMem::Store_<FaultTbl>{}});

    store = new ZdfDB::Store{};
    store->init(db, limits);
    Zdb_::SagaDefs defs;
    ZdfDB::Store::addSagas(defs);
    db->sagas(ZuMv(defs));

    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdfcolumntest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdfcolumntest", "database start failed");
    waitFor(ready);

    test.injectFaults = !module;
    if (!interrupted) {
      bool stringsOnly = !module && ZuCSpan{getenv("ZDF_TEST_STRINGS")} == "1";
      store->run(0, [stringsOnly] {
	store->open([stringsOnly](bool ok) {
	  if (!ok) {
	    failure = "opening Zdf store";
	    finish();
	  } else if (stringsOnly) test.finishedTests();
	  else test.run();
	});
      });
      waitFor(finished);
      ZuTestRT(seriesChecks);
      ZuCheckRT(completed);
      if (completed && !module) {
	ZuTestCallRT(stringSeries);
	ZuTestCallRT(stringInserts);
	ZuTestCallRT(stringRetention);
      }
      if (completed && !module && !stringsOnly) {
	using Plain = ZdfDB::IntDecoder;
	using Delta = ZdfDB::DeltaDecoder<Plain>;
	using Delta2 = ZdfDB::DeltaDecoder<Delta>;
	using Decimal = ZdfDB::DecimalDecoder;
	using DecimalDelta = ZdfDB::DeltaDecoder<Decimal>;
	ZuTestCallRT(directSeries);
	ZuTestCallRT(liveBytes);
	ZuTestCallRT(pendingDirectSave);
	ZuTestCallRT(spliceCases<Plain>);
	ZuTestCallRT(spliceCases<Delta>);
	ZuTestCallRT(spliceCases<Delta2>);
	ZuTestCallRT(spliceCases<Decimal>);
	ZuTestCallRT(spliceCases<DecimalDelta>);
	ZuTestCallRT(spliceCases<ZdfDB::DeltaDecoder<DecimalDelta>>);
	ZuTestCallRT(spliceCases<ZdfDB::FloatDecoder>);
	ZuTestCallRT(insertMatrix<Plain>, "int");
	ZuTestCallRT(insertMatrix<Delta>, "int_d");
	ZuTestCallRT(insertMatrix<Delta2>, "int_dd");
	ZuTestCallRT(insertMatrix<Decimal>, "dec");
	ZuTestCallRT(insertMatrix<DecimalDelta>, "dec_d");
	ZuTestCallRT(insertMatrix<ZdfDB::DeltaDecoder<DecimalDelta>>, "dec_dd");
	ZuTestCallRT(insertMatrix<ZdfDB::FloatDecoder>, "chimp");
	ZuTestCallRT((repeatCodes<Plain, Plain, 0>));
	ZuTestCallRT((repeatCodes<Delta, Plain, 1>));
	ZuTestCallRT((repeatCodes<Delta2, Plain, 2>));
	ZuTestCallRT((repeatCodes<Decimal, Decimal, 0>));
	ZuTestCallRT((repeatCodes<DecimalDelta, Decimal, 1>));
	ZuTestCallRT((repeatCodes<ZdfDB::DeltaDecoder<DecimalDelta>, Decimal, 2>));
	ZuTestCallRT(insertCache);
	ZuTestCallRT(purgeBoundary);
	ZuTestCallRT(insertBoundaries);
	ZuTestCallRT(liveInsertions);
	ZuTestCallRT(readBatches);
	ZuTestCallRT(integerByteRollover<Plain>, "int_byte_plain");
	ZuTestCallRT(integerByteRollover<Delta>, "int_byte_delta");
	ZuTestCallRT(integerByteRollover<Delta2>, "int_byte_delta2");
	ZuTestCallRT(integerOrdered<Plain>, "int_ordered_plain");
	ZuTestCallRT(integerOrdered<Delta>, "int_ordered_delta");
	ZuTestCallRT(integerOrdered<Delta2>, "int_ordered_delta2");
      }
    }

    ZmSemaphore drained;
    store->run(0, [&drained] {
      if (test.reader) test.reader->stop();
      test.reader = nullptr;
      if (test.coldReader) test.coldReader->stop();
      test.coldReader = nullptr;
      test.followColumn = nullptr;
      test.series = nullptr;
      drained.post();
    });
    drained.wait();
    db->stop(); // closes all tables
    store->final();
    db->final();

    ZiLOG(Debug, "zdfcolumntest", (ZeString{} << '\n' << Ztc::hashCSV()));

    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfColumnTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfColumnTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfColumnTest", "SIGINT");

  const char *failed = failure;
  ZuCHECK(!interrupted && lifecycleOK && completed && !failed,
    interrupted ? "interrupted" : failed ? failed : "test did not complete", " in ",
    "series lifecycle and queries");
  ZiLog::stop();
  return 0;
}

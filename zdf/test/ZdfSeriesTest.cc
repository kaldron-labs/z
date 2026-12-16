//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <atomic>

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfStore.hh>

#include "ZdfTestCf.hh"
#include "ZiTest.hh"

using namespace ZuTestUtil;

static ZmAtomic<const char *> failure{};
static ZmAtomic<unsigned> completed{0};

// Worker callbacks record failures for the main thread to report in TAP.
#define ZdfTestCheck(x) do { if (!(x)) failure = #x; } while (0)

// database
ZmRef<Zdb> db;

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

using TestSeries = Zdf::Series<Zdf::DecimalDecoder>;
using IntSeries = Zdf::Series<Zdf::IntDecoder>;

// Retain one backing lookup to let the test drive its completion on the shard.
class FaultTbl : public ZdbMem::StoreTbl {
public:
  using ZdbMem::StoreTbl::StoreTbl;

  static void hold(Zdf::StopFn fn) { m_heldFn = ZuMv(fn); }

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
    if (id() == "zdf.blk_data" && m_heldFn) {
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
  static inline FaultTbl		*m_tbl = nullptr;
  static inline Zdb_::KeyID		m_key = 0;
  static inline ZmRef<Zdb_::IOBuf>	m_request;
  static inline Zdb_::RowFn		m_resultFn;
  static inline Zdf::StopFn		m_heldFn;
};

static void evict(const auto &series, Zdf::BlkOffset blk)
{
  auto tbl = static_cast<ZdbTable<Zdf::DB::BlkData> *>(
    db->table("zdf.blk_data").ptr());
  tbl->evict<0>(series->shard(), ZuFwdTuple(series->id(), blk));
}

struct Test {
  using Owned = Zdf::OwnedRow<ZfVTuple>;

  ZfFactory			faultFactory;
  ZmRef<TestSeries>		series;
  ZmRef<TestSeries>		followSeries;
  ZmRef<TestSeries::Reader>	reader;
  ZmRef<IntSeries::Reader>	coldReader;
  ZuUnion<void, Owned>		ownedRow;
  ZuDecimal			values[320];
  unsigned			errors = 0;
  unsigned			deliveries = 0;
  unsigned			handoffs = 0;
  bool				injectFaults = false;
  bool				receiverDestroyed = false;
  bool				failedRxDestroyed = false;
  unsigned			writerErrors = 0;

  void run() {
    store->openSeries<Zdf::DecimalDecoder, true>(0, "test",
      [this](ZmRef<TestSeries> series_) {
	series = ZuMv(series_);
	run_opened();
      });
  }
  void run_opened() {
    if (!series) {
      ZiLOG(Fatal, "zdfseriestest", "open failed");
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
  static void afterStore(Zdf::StopFn fn) {
    // Store writes post their cache eviction back to the series shard.
    mx->run([fn = ZuMv(fn)] {
      store->run(0, [fn] { fn(); });
    }, mx->sid("zdb_store"));
  }

  static bool writeFaultRow(
    Zdf::DataFrame *frame, Zdf::FrameWriter<ZfVTuple> &writer, uint64_t a, uint64_t b
  ) {
    auto factory = frame->factory();
    auto row = ZfLocal(factory);
    factory->fields[0]->set.set<ZfFieldTC::UInt64>(row.ptr(), 0, a);
    factory->fields[1]->set.set<ZfFieldTC::UInt64>(row.ptr(), 1, b);
    return writer.write(*static_cast<const ZfVTuple *>(row.ptr()));
  }

  void writerLoadFailure() {
    auto type = faultFactory.addType(ZfFieldTC::UInt64);
    faultFactory.addField(type, "a", ZfVFieldProp::Series());
    faultFactory.addField(type, "b", ZfVFieldProp::Series());
    faultFactory.finish();
    store->openDF(
      {"", "writer_fault"}, ZuSemVer{1, 0, 0}, &faultFactory,
      Zdf::OpenMode::CreateIfMissing, [this](ZmRef<Zdf::DataFrame> frame) {
	if (!frame) {
	  failure = "writerLoadFailure fixture open";
	  finish();
	  return;
	}
	ZdfTestCheck(frame->bind(frame->factory()).write(
	    [this, frame](Zdf::FrameWriter<ZfVTuple> writer) {
	  ZdfTestCheck(writeFaultRow(frame, writer, 1, 2));
	  writer.stop([this, frame] {
	    afterStore([this, frame] { failWriterLoad(frame); });
	  });
	}, failTest()));
      });
  }

  void failWriterLoad(ZmRef<Zdf::DataFrame> frame) {
    auto column = frame->series<IntSeries>(frame->seriesIndex("a"));
    if (!column) {
      failure = "writerLoadFailure fixture column";
      finish();
      return;
    }
    evict(column.ref, 0);
    FaultTbl::hold([frame] {
      frame->run([] { FaultTbl::release(true); });
    });
    ZdfTestCheck(frame->bind(frame->factory()).write([](Zdf::FrameWriter<ZfVTuple>) {
      failure = "writerLoadFailure ready callback";
      finish();
    }, [this, frame](ZeException error) {
      ZdfTestCheck(++writerErrors == 1);
      auto msg = ZeString{} << error;
      ZdfTestCheck(ZuCSpan{msg}.find("writer_fault") >= 0);
      ZdfTestCheck(ZuCSpan{msg}.find("writer block lookup failed at offset 0") >= 0);
      frame->run([this, frame] {
	ZdfTestCheck(frame->bind(frame->factory()).write(
	    [this, frame](Zdf::FrameWriter<ZfVTuple> writer) {
	  ZdfTestCheck(writerErrors == 1);
	  ZdfTestCheck(writeFaultRow(frame, writer, 3, 4));
	  ZdfTestCheck(frame->count() == 2);
	  writer.stop([this, frame] {
	    afterStore([this, frame] { ownRuntimeRow(frame); });
	  });
	}, failTest()));
      });
    }));
  }

  void ownRuntimeRow(ZmRef<Zdf::DataFrame> frame) {
    frame->bind(frame->factory()).readOwned(0, 1,
      [this](Zdf::Offset offset, Owned row) {
	ZdfTestCheck(offset == 0 && bool(row.ptr()));
	ownedRow = ZuMv(row);
      }, [this, frame](Zdf::ReadResult result) {
	checkRead(result, 1, 1);
	if (!ownedRow.is<Owned>()) {
	  failure = "own runtime row";
	  finish();
	  return;
	}
	frame->run([this, frame]() mutable { frameColdCancel(ZuMv(frame)); });
      });
  }

  void frameColdCancel(ZmRef<Zdf::DataFrame> frame) {
    auto column = frame->series<IntSeries>(frame->seriesIndex("a"));
    if (!column) {
      failure = "frameColdCancel fixture column";
      finish();
      return;
    }
    evict(column.ref, 0);
    FaultTbl::hold([this, original = frame.ptr()] {
      ZdfTestCheck(coldReader && coldReader->offset() == 0);
      coldReader->stop([this, original] {
	ZdfTestCheck(coldReader->stopped());
	coldReader = nullptr;
	store->openDF({"", "writer_fault"}, [this, original](auto reopened) {
	  auto &row = ownedRow.p<Owned>();
	  auto rowSchema = row->schema;
	  ZdfTestCheck(reopened.ptr() == original && rowSchema == original->factory());
	  ZdfTestCheck(rowSchema->fields[0]->get.get<ZfFieldTC::UInt64>(row.ptr(), 0) == 1);
	  ownedRow.null();
	  finishedTests();
	});
      });
      FaultTbl::release(false);
    });
    coldReader = column->seek(0, [](auto &, int128_t) {
      failure = "frameColdCancel value";
      return false;
    }, failTest(), [] { failure = "frameColdCancel caughtUp"; });
  }

  void seriesBusy(TestSeries::Writer *w) {
    ZdfTestCheck(!series->write(
      [](auto) { failure = "seriesBusy ready callback"; },
      [](ZeException) { failure = "seriesBusy error callback"; }));
    ZdfTestCheck(w->write(42));
  }

  void run_write(ZmRef<TestSeries::Writer> w) {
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
  void run_write2(ZmRef<TestSeries::Writer> w) {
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
  void run_write3(ZmRef<TestSeries::Writer> w) {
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
  void run_write4(ZmRef<TestSeries::Writer> w) {
    ZdfTestCheck(w->write(ZuDecimal{"43.0500"}));
    ZdfTestCheck(w->write(ZuDecimal{"43.0600"}));
    constexpr auto repeated = ZuDecimal::fromScaled(430700, 4);
    for (unsigned i = 0; i < 300; i++) ZdfTestCheck(w->write(repeated));
    ZdfTestCheck(w->series()->blkCount() == 1);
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
    series->lookup(1, ZuDecimal{42}, [this](Zdf::LookupResult result) {
      ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == 1);
      boundedRead();
    });
  }

  void boundedRead() {
    series->read(1, {}, [this](Zdf::ReadResult result) {
      checkRead(result, 0, 1);
      series->read(1, {values, 4}, [this](Zdf::ReadResult result) {
	checkRead(result, 4, 5);
	ZdfTestCheck(values[0] == ZuDecimal{42});
	ZdfTestCheck(values[1] == ZuDecimal{"43.01"});
	ZdfTestCheck(values[2] == ZuDecimal{"43.02"});
	ZdfTestCheck(values[3] == ZuDecimal{"43.030"});
	series->read(307, values, [this](Zdf::ReadResult result) {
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
    series->write([this](ZmRef<TestSeries::Writer> w) {
      constexpr auto before = Zdf::MaxBlkCount + 1;
      const ZuDecimal appended{"43.08"};
      for (auto i = series->count(); i < before; ++i) ZdfTestCheck(w->write(appended));
      ZdfTestCheck(series->blkCount() == 2);
      evict(series, 0);
      FaultTbl::hold([w, appended] {
	for (unsigned i = 1; i < Zdf::MaxBlkCount; ++i)
	  ZdfTestCheck(w->write(appended));
	ZdfTestCheck(w->write(ZuDecimal{"43.09"}));
	FaultTbl::release(false);
      });
      series->read(before - 308, values, [this, w, appended](Zdf::ReadResult result) {
	checkRead(result, 308, before);
	ZdfTestCheck(series->count() == before + Zdf::MaxBlkCount);
	ZdfTestCheck(series->blkCount() == 3 && values[307] == appended);
	w->stop([this] { checkLaterBlock(); });
      });
    }, failTest());
  }
  void checkLaterBlock() {
    constexpr auto last = Zdf::Offset(2) * Zdf::MaxBlkCount;
    const ZuDecimal target{"43.09"};
    series->write([this, target](auto writer) {
      series->lookup(0, target, [this, writer](Zdf::LookupResult result) {
	ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == last);
	writer->stop([this] { readLaterBlock(); });
      });
    }, failTest());
  }
  void readLaterBlock() {
    constexpr auto last = Zdf::Offset(2) * Zdf::MaxBlkCount;
    const ZuDecimal target{"43.09"};
    series->lookup(0, target, [this, target](Zdf::LookupResult result) {
      ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == last);
      series->read(last, values, [this, target](Zdf::ReadResult tail) {
	checkRead(tail, 1, last + 1);
	ZdfTestCheck(values[0] == target);
	resumeRollover();
      });
    });
  }
  static ZuDecimal rolloverValue(unsigned i) {
    return ZuDecimal{1000000000ULL * i};
  }
  void resumeRollover() {
    // Every distinct value requires 17 bytes. The reset marker fits in the
    // remaining space, but the next value must start a new block.
    constexpr auto count = Zdf::BlkSize / 17;
    store->openSeries<Zdf::DecimalDecoder, true>(0, "resume_rollover", [this](auto opened) {
      if (!opened) {
	failure = "open resume rollover series";
	finish();
	return;
      }
      opened->write([this, opened](auto writer) {
	for (unsigned i = 1; i <= count; ++i) ZdfTestCheck(writer->write(rolloverValue(i)));
	ZdfTestCheck(writer->encoder().end() - writer->encoder().pos() == Zdf::BlkSize % 17);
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
    constexpr auto count = Zdf::BlkSize / 17;
    store->openSeries<Zdf::DecimalDecoder, false>(0, "resume_rollover", [this](auto opened) {
      if (!opened) {
	failure = "reopen resume rollover series";
	finish();
	return;
      }
      opened->lookup(0, rolloverValue(count), [this, opened](Zdf::LookupResult result) {
	ZdfTestCheck(result.is<Zdf::Offset>() && result.p<Zdf::Offset>() == count - 1);
	opened->read(count - 1, {values, 2}, [this](Zdf::ReadResult tail) {
	  checkRead(tail, 2, count + 1);
	  ZdfTestCheck(values[0] == rolloverValue(count) &&
	    values[1] == rolloverValue(count + 1));
	  coldLoadCancel();
	});
      });
    });
  }

  struct Receiver {
    TestSeries::ReadFn	valueFn;
    Zdf::StopFn		caughtUpFn;
    Zdf::ErrorFn	errorFn;

    void value(TestSeries::Reader::Ctrl &ctrl, ZuDecimal value) { valueFn(ctrl, value); }
    void caughtUp() { caughtUpFn(); }
    void error(ZeException e) { errorFn(ZuMv(e)); }
  };

  struct ReceiverLife {
    bool &destroyed;
    ~ReceiverLife() { destroyed = true; }
  };

  static void checkRead(Zdf::ReadResult &result, Zdf::Offset n, Zdf::Offset next) {
    ZdfTestCheck(result.is<Zdf::ReadRange>());
    if (result.is<Zdf::ReadRange>()) {
      auto range = result.p<Zdf::ReadRange>();
      ZdfTestCheck(range.filled == n && range.next == next);
    }
  }

  static Zdf::ErrorFn failTest() {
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
    series->read(0, values, [this](Zdf::ReadResult result) {
      ZdfTestCheck(result.is<ZeException>() && ++errors == 2);
      series->run([this] {
	ZdfTestCheck(errors == 2);
	followHandoff();
      });
    });
  }

  void followHandoff() {
    store->openSeries<Zdf::DecimalDecoder, true>(0, "follow",
      [this](ZmRef<TestSeries> opened) {
	if (!opened) {
	  failure = "open follow series";
	  finish();
	  return;
	}
	followSeries = ZuMv(opened);
	followSeries->read(0, values, [](Zdf::ReadResult result) {
	  checkRead(result, 0, 0);
	});
	followSeries->write([this](ZmRef<TestSeries::Writer> w) {
	  followTail(ZuMv(w));
	}, failTest());
      });
  }

  void followTail(ZmRef<TestSeries::Writer> w) {
    reader = followSeries->follow(Zdf::MaxOffset, Receiver{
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
    followSeries->run([this, w] {
      ZdfTestCheck(handoffs == 1 && deliveries == 1);
      ZdfTestCheck(w->write(7));
      ZdfTestCheck(w->write(7));
      ZdfTestCheck(deliveries == 3);
      reader->pause();
      ZdfTestCheck(w->write(7));
      ZdfTestCheck(deliveries == 3);
      reader->resume();
      followSeries->run([this, w] {
	ZdfTestCheck(deliveries == 4 && reader->stop() == 4);
	ZdfTestCheck(w->write(8));
	ZdfTestCheck(deliveries == 4);
	w->stop([this] { followControl(); });
      });
    });
  }

  void followControl() {
    deliveries = 0;
    reader = followSeries->follow(0, Receiver{
      [this](auto &ctrl, ZuDecimal value) {
	ZdfTestCheck(value == ZuDecimal{7});
	ZdfTestCheck(ctrl.reader.offset() == ++deliveries);
	if (deliveries == 1) {
	  ctrl.pause();
	  followSeries->run([this] {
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
    reader = followSeries->find(
      ZuDecimal{9}, [this, observed, caughtUp](auto &ctrl, ZuDecimal v) {
	ZdfTestCheck(v == ZuDecimal{9} && handoffs == caughtUp + 1);
	ZdfTestCheck(++deliveries == observed + 1);
	ctrl.stop();
	return false;
      }, failTest(), [this, observed] {
	++handoffs;
	ZdfTestCheck(deliveries == observed);
	followSeries->write([this, observed](auto w) {
	  ZdfTestCheck(w->write(8) && deliveries == observed);
	  ZdfTestCheck(w->write(9));
	  followSeries->run([this, observed, w] {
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
    store->openSeries<Zdf::DecimalDecoder, true>(0, "missing_decimal", [this](auto decimal) {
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
    store->openSeries<Zdf::FloatDecoder, true>(0, "missing_values", [this](auto floats) {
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

static constexpr auto PurgeOffset = Zdf::Offset(Zdf::IndexBlkSize) * Zdf::MaxBlkCount;

static bool purgeAtTail(TestSeries *series, bool aborted)
{
  using namespace Zdf;
  return ZmBlock<bool>{}([series, aborted](auto done) {
    series->run([series, aborted, done = ZmFn<void(bool)>{ZuMv(done)}] {
      if (aborted) {
	ZdbRowRef<DB::Series> row = series->dbSeries();
	if (!row) { done(false); return; }
	bool updated = false;
	store->seriesTbl()->update(ZuMv(row), [&updated](ZdbRow<DB::Series> *record) {
	  if (!record) return;
	  record->data().blkOffset = IndexBlkSize;
	  record->abort();
	  updated = true;
	});
	if (!updated || series->dbSeries()) { done(false); return; }
      }
      series->seek(PurgeOffset, [series, aborted, done](auto &ctrl, ZuDecimal value) {
	ctrl.purge();
	auto row = series->dbSeries();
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
  using namespace Zdf;
  using SeriesRef = ZmRef<TestSeries>;
  auto open = []<bool Create>() {
    return ZmBlock<SeriesRef>{}([](auto done) {
      store->openSeries<DecimalDecoder, Create>(0, "purge_boundary", ZuMv(done));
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
      series->lookup(0, ZuDecimal{1}, [&series, done](LookupResult result) {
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
static ZmRef<Zdf::Series<Decoder>> openInteger(Zdf::IDString name)
{
  return ZmBlock<ZmRef<Zdf::Series<Decoder>>>{}([&name](auto done) {
    store->openSeries<Decoder, Create>(0, name, ZuMv(done));
  });
}

template <typename Decoder, typename Fn>
static bool onInteger(Zdf::Series<Decoder> *series, Fn fn)
{
  return ZmBlock<bool>{}([series, fn = ZuMv(fn)](auto done) mutable {
    series->run([fn = ZuMv(fn), done = ZmFn<void(bool)>{ZuMv(done)}]() mutable {
      fn(done);
    });
  });
}

template <typename Decoder, typename Fn>
static bool writeInteger(Zdf::Series<Decoder> *series, Fn fn)
{
  bool acquired = false;
  return onInteger(series, [series, fn = ZuMv(fn), &acquired](auto done) mutable {
    if (!series->write([fn = ZuMv(fn), &acquired, done](auto writer) mutable {
      acquired = true;
      fn(ZuMv(writer), done);
    }, [&acquired, done](Zdf::Event) {
      if (!acquired) done(false);
    })) done(false);
  });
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
static void integerByteRollover(Zdf::IDString name)
{
  ZuTestScope(integerByteRollover);
  using namespace Zdf;
  uint8_t bytes[BlkSize];
  typename Decoder::Encoder probe{bytes, bytes + BlkSize};
  unsigned split = 0;
  for (; split < MaxBlkCount; ++split)
    if (!probe.write(integerValue(split))) break;
  ZuCheck(split > 0 && split < MaxBlkCount);
  if (!split || split == MaxBlkCount) return;
  auto series = openInteger<Decoder, true>(name);
  ZuCheck(series);
  if (!series) return;
  auto seeded = writeInteger(series.ptr(), [&series, split](auto writer, auto done) {
    bool ok = true;
    for (unsigned i = 0; i < split && ok; ++i) ok = writer->write(integerValue(i));
    ok = ok && series->blkCount() == 1;
    writer->stop([done, ok] { done(ok); });
  });
  ZuCheck(seeded);
  if (!seeded) return;
  series = openInteger<Decoder, false>(name);
  ZuCheck(series);
  if (!series) return;
  const unsigned count = split + 17;
  auto appended = writeInteger(series.ptr(), [&series, split, count](auto writer, auto done) {
    bool ok = series->count() == split && writer->write(integerValue(split));
    ok = ok && series->blkCount() == 2 && writer->encoder().offset() == 1;
    for (unsigned i = split + 1; i < count && ok; ++i) ok = writer->write(integerValue(i));
    writer->stop([done, ok] { done(ok); });
  });
  ZuCheck(appended);
  if (!appended) return;
  series = openInteger<Decoder, false>(name);
  ZuCheck(series);
  if (!series) return;
  constexpr unsigned capacity = 24;
  int128_t values[capacity];
  for (unsigned start = 0; start < count; start += capacity) {
    auto length = count - start;
    if (length > capacity) length = capacity;
    ZuCheck(onInteger(series.ptr(), [&series, start, length, &values](auto done) {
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
static void integerOrdered(Zdf::IDString name)
{
  ZuTestScope(integerOrdered);
  using namespace Zdf;
  auto series = openInteger<Decoder, true>(name);
  ZuCheck(series);
  if (!series) return;
  auto seeded = writeInteger(series.ptr(), [&series](auto writer, auto done) {
    bool ok = true;
    for (Offset i = 0; i < PurgeOffset - 1 && ok; ++i) ok = writer->write(-IntegerKey);
    ok = ok && writer->write(IntegerKey) && writer->write(IntegerKey) &&
      series->blkCount() == IndexBlkSize + 1 && writer->encoder().offset() == 1;
    if (!ok) {
      writer->stop([done] { done(false); });
      return;
    }
    series->lookup(IntegerKey, [writer, done](LookupResult result) {
      bool ok = result.is<Offset>() && result.p<Offset>() == PurgeOffset - 1;
      writer->stop([ok, done] { done(ok); });
    });
  });
  ZuCheck(seeded);
  if (!seeded) return;
  ZuCheck(onInteger(series.ptr(), [&series](auto done) {
    evict(series, IndexBlkSize - 1);
    series->lookup(IntegerKey, [done](LookupResult result) {
      done(result.is<Offset>() && result.p<Offset>() == PurgeOffset - 1);
    });
  }));
  auto purged = onInteger(series.ptr(), [&series](auto done) {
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

  series = openInteger<Decoder, false>(name);
  ZuCheck(series);
  if (!series) return;
  ZuCheck(writeInteger(series.ptr(), [&series](auto writer, auto done) {
    if (!writer->write(IntegerKey + 3)) {
      writer->stop([done] { done(false); });
      return;
    }
    series->lookup(IntegerKey + 1, [writer, done](LookupResult result) {
      bool ok = result.is<Offset>() && result.p<Offset>() == PurgeOffset + 1;
      writer->stop([ok, done] { done(ok); });
    });
  }));
  constexpr int128_t keys[]{0, IntegerKey, IntegerKey + 1, IntegerKey + 4};
  constexpr Offset offsets[]{PurgeOffset, PurgeOffset, PurgeOffset + 1, PurgeOffset + 2};
  for (unsigned i = 0; i < sizeof(keys) / sizeof(*keys); ++i) {
    const auto key = keys[i];
    const auto offset = offsets[i];
    ZuCheck(onInteger(series.ptr(), [&series, key, offset](auto done) {
      evict(series, IndexBlkSize);
      series->lookup(key, [offset, done](LookupResult result) {
	done(result.is<Offset>() && result.p<Offset>() == offset);
      });
    }));
  }
  ZmRef<typename Series<Decoder>::Reader> reader;
  bool cancelling = false, delivered = false;
  ZuCheck(onInteger(series.ptr(), [&series, &reader, &cancelling, &delivered](auto done) {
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

int main(int argc, char **argv)
{
  ZiTest::init("ZdfSeriesTest");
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
	ZiLOG(Info, "zdfseriestest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	if (store) store->close();
	ZiLOG(Info, "zdfseriestest", "INACTIVE");
      }
    }, module ? ZmRef<Zdb_::Store>{} :
      ZmRef<Zdb_::Store>{new ZdbMem::Store_<FaultTbl>{}});

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdfseriestest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdfseriestest", "database start failed");
    waitFor(ready);

    test.injectFaults = !module;
    if (!interrupted) {
      store->run(0, []() {
	store->open([](bool ok) {
	  if (!ok) failure = "opening Zdf store";
	  if (ok)
	    test.run();
	  else
	    finish();
	});
      });
      waitFor(finished);
      if (completed && !module) {
	using Plain = Zdf::IntDecoder;
	using Delta = Zdf::DeltaDecoder<Plain>;
	using Delta2 = Zdf::DeltaDecoder<Delta>;
	ZuTestCall(purgeBoundary);
	ZuTestCall(integerByteRollover<Plain>, "int_byte_plain");
	ZuTestCall(integerByteRollover<Delta>, "int_byte_delta");
	ZuTestCall(integerByteRollover<Delta2>, "int_byte_delta2");
	ZuTestCall(integerOrdered<Plain>, "int_ordered_plain");
	ZuTestCall(integerOrdered<Delta>, "int_ordered_delta");
	ZuTestCall(integerOrdered<Delta2>, "int_ordered_delta2");
      }
    }

    ZmSemaphore drained;
    store->run(0, [&drained] {
      if (test.reader) test.reader->stop();
      test.reader = nullptr;
      if (test.coldReader) test.coldReader->stop();
      test.coldReader = nullptr;
      test.ownedRow.null();
      test.followSeries = nullptr;
      test.series = nullptr;
      drained.post();
    });
    drained.wait();
    db->stop(); // closes all tables
    store->final();
    db->final();

    ZiLOG(Debug, "zdfseriestest", (ZeString{} << '\n' << Ztc::hashCSV()));

    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfSeriesTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfSeriesTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfSeriesTest", "SIGINT");

  const char *failed = failure;
  ZuCHECK(!interrupted && lifecycleOK && completed && !failed,
    interrupted ? "interrupted" : failed ? failed : "test did not complete", " in ",
    "series lifecycle and queries");
  ZiLog::stop();
  return 0;
}

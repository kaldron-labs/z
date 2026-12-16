//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <atomic>

#include <iostream>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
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

using TestSeries = Zdf::Series<Zdf::Decoder>;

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

static void evict(TestSeries *series, Zdf::BlkOffset blk)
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
    store->openSeries<Zdf::Decoder, true>(0, "test",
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
    auto column = frame->series<TestSeries>(frame->seriesIndex("a"));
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
    auto column = frame->series<TestSeries>(frame->seriesIndex("a"));
    if (!column) {
      failure = "frameColdCancel fixture column";
      finish();
      return;
    }
    evict(column.ref, 0);
    FaultTbl::hold([this, original = frame.ptr()] {
      ZdfTestCheck(reader && reader->offset() == 0);
      reader->stop([this, original] {
	ZdfTestCheck(reader->stopped());
	reader = nullptr;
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
    reader = column->seek(0, [](auto &, ZuDecimal) {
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
    store->openSeries<Zdf::Decoder, true>(0, "resume_rollover", [this](auto opened) {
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
    store->openSeries<Zdf::Decoder, false>(0, "resume_rollover", [this](auto opened) {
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
    store->openSeries<Zdf::Decoder, true>(0, "follow",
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
    store->openSeries<Zdf::Decoder, true>(0, "missing_decimal", [this](auto decimal) {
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
    }

    ZmSemaphore drained;
    store->run(0, [&drained] {
      if (test.reader) test.reader->stop();
      test.reader = nullptr;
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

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

using ZuFieldProp::Ctor;
struct FaultRow {
  uint64_t	a;
  uint64_t	b;
};
ZfStruct(, FaultRow,
  (a,	(Ctor<0>, Series),	UInt64),
  (b,	(Ctor<1>, Series),	UInt64));

using FaultFrame = Zdf::DataFrame<FaultRow>;

struct Test {
  ZmRef<TestSeries>		series;
  ZmRef<TestSeries>		followSeries;
  ZmRef<TestSeries::Reader>	reader;
  ZuFixed		values[320];
  unsigned		errors = 0;
  unsigned		deliveries = 0;
  unsigned		handoffs = 0;
  bool			injectFaults = false;
  bool			receiverDestroyed = false;
  bool			failedRxDestroyed = false;
  unsigned	writerErrors = 0;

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
    }, 0);
  }
  static void afterStore(Zdf::StopFn fn) {
    // Store writes post their cache eviction back to the series shard.
    mx->run([fn = ZuMv(fn)] {
      store->run(0, [fn] { fn(); });
    }, mx->sid("zdb_store"));
  }

  void writerLoadFailure() {
    store->openDF<FaultRow, false, true>(0, "writer_fault", [this](auto frame) {
      if (!frame) {
	failure = "writerLoadFailure fixture open";
	finish();
	return;
      }
      ZdfTestCheck(frame->write([this, frame](auto writer) {
	writer->write(FaultRow{1, 2});
	frame->stopWriting([this, frame] {
	  afterStore([this, frame] { failWriterLoad(frame); });
	});
      }, [](ZeException error) {
	ZiLogEvent(ZuMv(error));
	failure = "writerLoadFailure fixture write";
	finish();
      }));
    });
  }

  void failWriterLoad(ZmRef<FaultFrame> frame) {
    auto column = frame->series<ZfField(FaultRow, a)>();
    auto *tbl = static_cast<ZdbTable<Zdf::DB::BlkData> *>(db->table("zdf.blk_data").ptr());
    tbl->evict<0>(column->shard(), ZuFwdTuple(column->id(), Zdf::BlkOffset{0}));
    FaultTbl::hold([frame] {
      frame->run([] { FaultTbl::release(true); });
    });
    ZdfTestCheck(frame->write([](auto) {
      failure = "writerLoadFailure ready callback";
      finish();
    }, [this, frame](ZeException error) {
      ZdfTestCheck(++writerErrors == 1);
      auto msg = ZeString{} << error;
      ZdfTestCheck(ZuCSpan{msg}.find("writer_fault/a") >= 0);
      ZdfTestCheck(ZuCSpan{msg}.find("writer block lookup failed at offset 0") >= 0);
      frame->stopWriting([this, frame] {
	ZdfTestCheck(frame->write([this, frame](auto writer) {
	  ZdfTestCheck(writerErrors == 1);
	  writer->write(FaultRow{3, 4});
	  ZdfTestCheck(!writer->failed() && frame->count() == 2);
	  frame->stopWriting([] { completed = 1; finish(); });
	}, [](ZeException error) {
	  ZiLogEvent(ZuMv(error));
	  failure = "writerLoadFailure reacquisition";
	  finish();
	}));
      });
    }));
  }

  void seriesBusy(TestSeries::Writer *w) {
    ZdfTestCheck(!series->write(
      [](auto) { failure = "seriesBusy ready callback"; },
      [](ZeException) { failure = "seriesBusy error callback"; }, 0));
    ZdfTestCheck(w->write(42));
  }

  void run_write(ZmRef<TestSeries::Writer> w) {
    ZdfTestCheck(w->write(42));
    seriesBusy(w);
    w->stop();
    series->write([this](auto w) {
      run_write2(ZuMv(w));
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "write2 failed";
      finish();
    }, 2);
  }
  void run_write2(ZmRef<TestSeries::Writer> w) {
    ZdfTestCheck(w->write(4301));
    ZdfTestCheck(w->write(4302));
    w->stop();
    series->write([this](auto w) {
      run_write3(ZuMv(w));
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "write3 failed";
      finish();
    }, 3);
  }
  void run_write3(ZmRef<TestSeries::Writer> w) {
    ZdfTestCheck(w->write(43030));
    ZdfTestCheck(w->write(43040));
    w->stop();
    series->write([this](auto w) mutable {
      run_write4(ZuMv(w));
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "write4 failed";
      finish();
    }, 4);
  }
  void run_write4(ZmRef<TestSeries::Writer> w) {
    ZdfTestCheck(w->write(430500));
    ZdfTestCheck(w->write(430600));
    for (unsigned i = 0; i < 300; i++) {
      ZdfTestCheck(w->write(430700));
    }
    ZdfTestCheck(w->series()->blkCount() == 4);
    w->stop();
    run_read();
  }
  void run_read() {
    series->seek(0, [this, i = 0](auto &rc, ZuFixed v) mutable {
      switch (i++) {
	case 0:
	  ZdfTestCheck(v.mantissa == 42 && !v.ndp);
	  break;
	case 1:
	  ZdfTestCheck(v.mantissa == 42 && !v.ndp);
	  break;
	case 2:
	  ZdfTestCheck(v.mantissa == 4301 && v.ndp == 2);
	  break;
	case 3:
	  ZdfTestCheck(v.mantissa == 4302 && v.ndp == 2);
	  break;
	case 4:
	  ZdfTestCheck(v.mantissa == 43030 && v.ndp == 3);
	  break;
	case 5:
	  ZdfTestCheck(v.mantissa == 43040 && v.ndp == 3);
	  break;
	case 6:
	  ZdfTestCheck(v.mantissa == 430500 && v.ndp == 4);
	  break;
	case 7:
	  ZdfTestCheck(v.mantissa == 430600 && v.ndp == 4);
	  break;
	default:
	  ZdfTestCheck(v.mantissa == 430700 && v.ndp == 4);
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
    series->find(ZuFixed{425, 1}, [this](auto &rc, ZuFixed v) {
      ZdfTestCheck(v.mantissa == 4301 && v.ndp == 2);
      rc.stop([this]() { run_read3(); });
      return false;
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "read2 failed";
      finish();
    });
  }
  void run_read3() {
    series->find(ZuFixed{43020, 3}, [this](auto &rc, ZuFixed v) {
      ZdfTestCheck(v.mantissa == 4302 && v.ndp == 2);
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
    series->find(ZuFixed{44, 0}, [this](auto &rc, ZuFixed v) {
      ZdfTestCheck(!*v);
      rc.stop([this]() { run_read5(); });
      return false;
    }, [](ZeException error) {
      ZiLogEvent(ZuMv(error));
      failure = "read4 failed";
      finish();
    });
  }
  void run_read5() {
    ZdfTestCheck(series->blkCount() == 4);
    boundedRead();
  }

  void boundedRead() {
    series->read(1, {}, [this](Zdf::ReadResult result) {
      checkRead(result, 0, 1);
      series->read(1, {values, 4}, [this](Zdf::ReadResult result) {
	checkRead(result, 4, 5);
	ZdfTestCheck(values[0].mantissa == 42 && values[0].ndp == 0);
	ZdfTestCheck(values[1].mantissa == 4301 && values[1].ndp == 2);
	ZdfTestCheck(values[2].mantissa == 4302 && values[2].ndp == 2);
	ZdfTestCheck(values[3].mantissa == 43030 && values[3].ndp == 3);
	series->read(307, values, [this](Zdf::ReadResult result) {
	  checkRead(result, 1, 308);
	  ZdfTestCheck(values[0].mantissa == 430700 && values[0].ndp == 4);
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
      evict(series, 0);
      FaultTbl::hold([w] {
	for (unsigned i = 0; i < Zdf::MaxBlkCount; ++i)
	  ZdfTestCheck(w->write(430800));
	FaultTbl::release(false);
      });
      series->read(0, values, [this, w](Zdf::ReadResult result) {
	checkRead(result, 308, 308);
	ZdfTestCheck(series->count() == 308 + Zdf::MaxBlkCount);
	ZdfTestCheck(series->blkCount() == 5 && values[307].mantissa == 430700);
	w->stop([this] { coldLoadCancel(); });
      });
    }, failTest(), 4);
  }

  struct Receiver {
    TestSeries::ReadFn	valueFn;
    Zdf::StopFn		caughtUpFn;
    Zdf::ErrorFn	errorFn;

    void value(TestSeries::Reader::Ctrl &ctrl, ZuFixed value) { valueFn(ctrl, value); }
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

  void coldLoadCancel() {
    evict(series, 0);
    FaultTbl::hold([this] {
      ZdfTestCheck(reader && reader->offset() == 0 && !receiverDestroyed);
      ZdfTestCheck(reader->stop([this] {
	ZdfTestCheck(reader->stopped() && receiverDestroyed && !errors);
	reader = nullptr;
	coldLoadFailure();
      }) == 0);
      ZdfTestCheck(!reader->stopped());
      FaultTbl::release(true);
    });
    reader = series->follow(0, Receiver{
      [life = ZuPtr{new ReceiverLife{receiverDestroyed}}](auto &, ZuFixed) {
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
    FaultTbl::hold([this] {
      ZdfTestCheck(reader && !reader->stopped() && !failedRxDestroyed);
      FaultTbl::release(true);
    });
    reader = series->follow(0, Receiver{
      [life = ZuPtr{new ReceiverLife{failedRxDestroyed}}](auto &, ZuFixed) {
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
	}, failTest(), 0);
      });
  }

  void followTail(ZmRef<TestSeries::Writer> w) {
    reader = followSeries->follow(Zdf::MaxOffset, Receiver{
      [this](auto &ctrl, ZuFixed value) {
	ZdfTestCheck(handoffs == 1 && value.mantissa == 7);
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
      [this](auto &ctrl, ZuFixed value) {
	ZdfTestCheck(value.mantissa == 7);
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
	    writerLoadFailure();
	  }) == 2);
	}
	return true;
      },
      [] { failure = "followControl caughtUp after stop"; },
      failTest()
    });
  }
};
// FIXME
#if 0
    {
      auto r = series->find<DeltaDecoder<>>(ZuFixed{44, 0});
      ZuFixed v;
      ZdfTestCheck(!r);
      ZdfTestCheck(!r.read(v));
    }
    {
      auto r = series->seek<DeltaDecoder<>>();
      ZuFixed v;
      ZdfTestCheck(r.read(v)); ZdfTestCheck(v.mantissa == 4301 && v.ndp == 2);
    }
    {
      auto r = series->seek<DeltaDecoder<>>(208);
      ZuFixed v;
      for (unsigned i = 0; i < 50; i++) {
	ZdfTestCheck(r.read(v));
	ZdfTestCheck(v.mantissa == 430700 && v.ndp == 4);
      }
      ZdfTestCheck(r.offset() == 258);
      for (unsigned i = 0; i < 50; i++) {
	ZdfTestCheck(r.read(v));
	ZdfTestCheck(v.mantissa == 430700 && v.ndp == 4);
      }
      ZdfTestCheck(!r.read(v));
    }
#endif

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

    db->stop(); // closes all tables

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

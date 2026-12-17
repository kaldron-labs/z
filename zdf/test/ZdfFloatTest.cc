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
#include <zof/ZtcHeap.hh>

#include <zof/ZfCLI.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>

#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfStore.hh>
#include <zof/ZdfStats.hh>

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

struct Frame {
  uint64_t	seqNo;
  double	price;
  uint64_t	quantity;
  ZuCSpan	venue = {};
  ZuCSpan	message = {};
  ZuBSpan	attachment = {};
};
ZfStruct(, Frame,
  (seqNo,	(Ctor<0>, Series, Index, Delta),	UInt64),
  (price,	(Ctor<1>, Series),			Float),
  (quantity,	(Ctor<2>, Series, Delta),		UInt64),
  (venue,	(Series, Keys<1>),			String),
  (message,	(Series),				String),
  (attachment,	(Series),				Bytes));

void usage()
{
  static const char *help =
    "Usage: ZdfFloatTest [OPTION]...\n\n"
    "Options:\n"
    "      --help\t\tthis help\n"
    "  -m, --module=MODULE\tspecify data store module (default: $ZDB_MODULE)\n"
    "  -c, --connect=CONNECT\t"
      "specify data store connection (default: $ZDB_CONNECT)\n"
    "  -d, --debug\t\tenable Zdb debug logging\n"
    "  -t, --hash-tel\toutput hash table telemetry CSV at exit\n"
    "  -T, --heap-tel\toutput heap telemetry CSV at exit\n"
    ;

  ZiLOG(Error, "ZdfFloatTest", help);
  ZiLog::stop();
  Zm::exit(1);
}

using namespace Zdf;
using FrameRef = ZmRef<DataFrame>;
using TradeWriter = FrameWriter<Frame>;

struct Test {
  FrameRef		frame;
  TradeWriter		writer;
  ZmRef<FollowCtrl>	selection, native, runtime, wide;
  ZuBSpan		shortBytes[3], longBytes[3], dupBytes[2];
  ZuCSpan		liveText[2];
  Offset		shortNext = 0, longNext = 0;
  unsigned		liveReady = 0;
  int128_t		qty[2];
  double		prices[1];
  SeriesIndex		seqID, priceID, qtyID, venueID, messageID, attachmentID;
  unsigned		projected = 0, nativeCount = 0, tupleCount = 0;
  unsigned		handoffs = 0, unchanged = 0;

  enum { Capacity = 64 };
  int128_t		quantities[Capacity + 1];
  double		bids[Capacity];
  ZuCSpan		venues[Capacity], messages[Capacity];
  ZuBSpan		attachments[Capacity];
  BArray		saved;
  ReadRange		savedRange;
  Offset		next = 0, replayEnd = 0;
  unsigned		batches = 0, caught = 0;

  static double price(Offset offset) { return double(offset) * 0.125; }
  static unsigned attachmentLength(Offset offset) {
    if (!(offset % 5)) return 0;
    return offset % 7 < 2 ? 2045 : 2;
  }

  bool append(Offset offset, TradeWriter &w) {
    const char message[]{char('0' + offset % 10), '\0', char('0' + offset / 10 % 10)};
    uint8_t payload[2045];
    auto length = attachmentLength(offset);
    memset(payload, uint8_t(offset), length);
    if (length) payload[0] = 0;
    const auto written = w.write({
      offset / 2, price(offset), offset + 10, "XNAS", {message, 3}, {payload, length}
    });
    memset(payload, 0xaa, length);
    return written;
  }

  static bool matches(Offset offset, ZuCSpan venue, ZuCSpan message, ZuBSpan attachment) {
    const char text[]{char('0' + offset % 10), '\0', char('0' + offset / 10 % 10)};
    if (venue != "XNAS" || message != ZuCSpan{text, 3} ||
	attachment.length() != attachmentLength(offset)) return false;
    if (!attachment.length()) return true;
    if (attachment[0]) return false;
    for (unsigned i = 1; i < attachment.length(); ++i)
      if (attachment[i] != uint8_t(offset)) return false;
    return true;
  }

  static void error(ZeException error) {
    ZiLogEvent(ZuMv(error));
    failure = "floating-point dataframe error";
    finish();
  }

  void run() {
    store->openDF({"unit", "mixed"}, {1, 0, 0}, ZfSchema<Frame>::instance(),
      OpenMode::CreateIfMissing, [this](auto df) {
	if (!df) { failure = "dataframe open failed"; finish(); return; }
	frame = ZuMv(df);
	seqID = frame->seriesIndex("seqNo");
	priceID = frame->seriesIndex("price");
	qtyID = frame->seriesIndex("quantity");
	venueID = frame->seriesIndex("venue");
	messageID = frame->seriesIndex("message");
	attachmentID = frame->seriesIndex("attachment");
	auto accepted = frame->write<Frame>(
	  [this](TradeWriter w) {
	    writer = ZuMv(w);
	    auto end = frame->count();
	    if (!end) {
	      constexpr Offset tuples = MaxBlkCount + 32;
	      for (Offset i = 0; i < tuples; ++i) {
		if (!append(i, writer)) return;
	      }
	    }
	    matchedProjection();
	  }, ZmFnPtr<&Test::error>{});
	if (!accepted) { failure = "dataframe writer busy"; finish(); }
      });
  }

  void matchedProjection() {
    // Runtime indexes resolve against the saved layout. Request reversed order.
    const ReadSeries inputs[]{
      {qtyID, ZuSpan<int128_t>{qty}},
      {priceID, ZuSpan<double>{prices}}
    };
    frame->readBy(seqID, int128_t{20}, inputs, [this](ReadResult result) {
      ZdfTestCheck(result.is<ReadRange>());
      if (result.is<ReadRange>()) {
	auto [filled, next] = result.p<ReadRange>();
	ZdfTestCheck(filled == 1 && next == 41);
	ZdfTestCheck(qty[0] == 50 && prices[0] == price(40));
      }
      const ReadSeries known[]{
	{2, ZuSpan<int128_t>{qty}},
	{1, ZuSpan<double>{prices}}
      };
      frame->read(41, known, [this](ReadResult next) {
	ZdfTestCheck(next.is<ReadRange>() && next.p<ReadRange>().next == 42);
	ZdfTestCheck(qty[0] == 51 && prices[0] == price(41));
	const ReadSeries bad[]{{qtyID, ZuSpan<double>{prices}}};
	frame->read(0, bad, [this](ReadResult invalid) {
	  ZdfTestCheck(invalid.is<ZeException>());
	  bulk();
	});
      });
    });
  }

  void bulk() {
    const ReadSeries empty[]{{priceID, ZuSpan<double>{}}};
    frame->follow(0, empty, [](FollowCtrl &, ReadRange) { ZdfTestCheck(false); },
      {}, [this](Event) { followBatches(); });
  }

  void followBatches() {
    replayEnd = frame->count();
    next = (replayEnd - 2 * Capacity - 4) & ~Offset{1};
    quantities[Capacity] = -1;
    const ReadSeries inputs[]{
      {qtyID, ZuSpan<int128_t>{quantities}},
      {priceID, ZuSpan<double>{bids}},
      {attachmentID, ZuSpan<ZuBSpan>{attachments}},
      {venueID, ZuSpan<ZuCSpan>{venues}},
      {messageID, ZuSpan<ZuCSpan>{messages}}
    };
    selection = frame->followBy(seqID, int128_t(next / 2), inputs,
      {this, ZmFnPtr<&Test::batch>{}}, [this] {
	ZdfTestCheck(++caught == 1 && batches == 3 && next == replayEnd);
      }, ZmFnPtr<&Test::error>{});
  }

  void append(unsigned count) {
    auto i = frame->count();
    while (count--) {
      ZdfTestCheck(append(i, writer));
      ++i;
    }
  }

  void batch(FollowCtrl &ctrl, ReadRange range) {
    ZdfTestCheck(range.filled && range.filled <= Capacity && range.next == ctrl.offset());
    ZdfTestCheck(range.next == next + range.filled && quantities[Capacity] == -1);
    for (unsigned i = 0; i < range.filled; ++i, ++next) {
      ZdfTestCheck(quantities[i] == next + 10 && bids[i] == price(next));
      ZdfTestCheck(matches(next, venues[i], messages[i], attachments[i]));
    }
    switch (++batches) {
      case 1:
	ctrl.pause();
	append(3);
	frame->run([this] {
	  ZdfTestCheck(selection->paused() && batches == 1 && !caught);
	  selection->resume();
	});
	[[fallthrough]];
      case 2:
	ZdfTestCheck(range.filled == Capacity && !caught);
	break;
      case 3:
	ZdfTestCheck(next == replayEnd && !caught);
	break;
      case 4:
	ZdfTestCheck(caught == 1 && range.filled == 3);
	frame->run([this] {
	  append(Capacity + 1);
	  ZdfTestCheck(batches == 5);
	});
	break;
      case 5:
	ZdfTestCheck(range.filled == Capacity);
	break;
      case 6: {
	ZdfTestCheck(range.filled == 1);
	auto first = next - 1;
	saved = attachments[0];
	savedRange = range;
	append(2);
	ZdfTestCheck(batches == 6 && bids[0] == price(first));
	ZdfTestCheck(matches(first, venues[0], messages[0], attachments[0]));
	ZdfTestCheck(ZuBSpan{saved} == attachments[0]);
	break;
      }
      case 7:
	ZdfTestCheck(range.filled == 2 && caught == 1 && next == frame->count());
	ctrl.stop([this] { livePair(); });
	break;
      default:
	ZdfTestCheck(false);
    }
  }

  void livePair() {
    shortNext = longNext = frame->count();
    CaughtUpFn caughtUp{this, [](Test *self) {
      if (++self->liveReady == 2) self->frame->run({self, ZmFnPtr<&Test::writeLivePair>{}});
    }};
    const ReadSeries shortSelection[]{
      {attachmentID, ZuSpan<ZuBSpan>{shortBytes}},
      {messageID, ZuSpan<ZuCSpan>{liveText}},
      {attachmentID, ZuSpan<ZuBSpan>{dupBytes}}
    };
    const ReadSeries longSelection[]{{attachmentID, ZuSpan<ZuBSpan>{longBytes}}};
    selection = frame->follow(MaxOffset, shortSelection,
      {this, [](Test *self, FollowCtrl &, ReadRange range) {
	for (unsigned i = 0; i < range.filled; ++i) {
	  ZdfTestCheck(self->dupBytes[i].data() == self->shortBytes[i].data());
	  ZdfTestCheck(self->dupBytes[i] == self->shortBytes[i]);
	  ZdfTestCheck(matches(
		    self->shortNext + i, "XNAS", self->liveText[i], self->dupBytes[i]));
	}
	checkLive(range, self->shortNext, self->shortBytes);
      }}, caughtUp, ZmFnPtr<&Test::error>{});
    wide = frame->follow(MaxOffset, longSelection,
      {this, [](Test *self, FollowCtrl &, ReadRange range) {
	checkLive(range, self->longNext, self->longBytes);
      }}, caughtUp, ZmFnPtr<&Test::error>{});
  }

  static void checkLive(ReadRange range, Offset &first, ZuSpan<ZuBSpan> values) {
    ZdfTestCheck(range.filled && range.filled <= values.length() &&
      range.next == first + range.filled);
    for (unsigned i = 0; i < range.filled; ++i, ++first) {
      auto value = values[i];
      ZdfTestCheck(value.length() == attachmentLength(first));
      for (unsigned j = 0; j < value.length(); ++j)
	ZdfTestCheck(value[j] == (j ? uint8_t(first) : 0));
    }
  }

  void writeLivePair() {
    auto first = frame->count();
    append(1);
    ZdfTestCheck(shortNext == first && longNext == first);
    frame->run([this, first] {
      ZdfTestCheck(shortNext == first + 1 && longNext == first + 1);
      append(2);
      ZdfTestCheck(shortNext == first + 3 && longNext == first + 1);
      frame->run([this, first] {
	ZdfTestCheck(shortNext == first + 3 && longNext == first + 3);
	selection->stop([this] {
	  wide->stop([this] {
	    wide = {};
	    cancelPartial();
	  });
	});
      });
    });
  }

  void cancelPartial() {
    auto savedOffset = savedRange.next - 1;
    ZdfTestCheck(savedRange.filled == 1 && saved.length() == attachmentLength(savedOffset));
    for (unsigned i = 0; i < saved.length(); ++i)
      ZdfTestCheck(saved[i] == (i ? uint8_t(savedOffset) : 0));
    const ReadSeries inputs[]{{attachmentID, ZuSpan<ZuBSpan>{attachments}}};
    selection = frame->follow(MaxOffset, inputs,
      [](FollowCtrl &, ReadRange) { ZdfTestCheck(false); },
      [this] {
	frame->run([this] {
	  auto first = frame->count();
	  append(1);
	  auto stopped = selection->stop([this] {
	    selection = {};
	    attachments[0] = {};
	    frame->run([this] {
	      ZdfTestCheck(!attachments[0].length());
	      follow();
	    });
	  });
	  ZdfTestCheck(stopped == first);
	});
      }, ZmFnPtr<&Test::error>{});
  }

  void follow() {
    auto first = frame->count() - 2;
    const SeriesIndex ids[]{qtyID, priceID};
    selection = frame->follow(first, ids,
      [this, first](FollowCtrl &, Offset offset, const ZfVTuple &tuple) {
	ZdfTestCheck(offset == first + projected++);
	auto fields = tuple.schema->fields;
	ZdfTestCheck(fields.length() == 2);
	ZdfTestCheck(tuple.schema->lookup("quantity") == 0 && tuple.schema->lookup("price") == 1);
	ZdfTestCheck(fields[0]->type->code == ZfFieldTC::UInt64);
	ZdfTestCheck(fields[0]->get.get<ZfFieldTC::UInt64>(&tuple, 0) == offset + 10);
	ZdfTestCheck(fields[1]->get.get<ZfFieldTC::Float>(&tuple, 1) == price(offset));
      }, [this] { ++handoffs; }, ZmFnPtr<&Test::error>{});
    auto factory = frame->factory();
    auto priceSlot = factory->lookup("price"), qtySlot = factory->lookup("quantity");
    runtime = frame->follow(first,
      [this, first, factory, priceSlot, qtySlot](Offset offset, const ZfVTuple &tuple) {
	ZdfTestCheck(offset == first + tupleCount++);
	ZdfTestCheck(factory->fields[priceSlot]->get.get<ZfFieldTC::Float>(&tuple, priceSlot)
	  == price(offset));
	ZdfTestCheck(factory->fields[qtySlot]->get.get<ZfFieldTC::UInt64>(&tuple, qtySlot)
	  == offset + 10);
      }, [this] { ++handoffs; }, ZmFnPtr<&Test::error>{});
    native = frame->follow<Frame>(first,
      [this, first](Offset offset, const Frame &tuple) {
	ZdfTestCheck(offset == first + nativeCount++);
	ZdfTestCheck(tuple.price == price(offset) && tuple.quantity == offset + 10);
	ZdfTestCheck(matches(offset, tuple.venue, tuple.message, tuple.attachment));
	if (offset != first + 2) return;
	auto copy = tuple;
	BArray bytes{tuple.attachment};
	ZdfTestCheck(append(offset + 1, writer));
	ZdfTestCheck(copy.price == tuple.price && copy.quantity == tuple.quantity);
	ZdfTestCheck(matches(offset, tuple.venue, tuple.message, tuple.attachment));
	ZdfTestCheck(ZuBSpan{bytes} == tuple.attachment);
	++unchanged;
      }, [this] { ++handoffs; }, ZmFnPtr<&Test::error>{});
    frame->run([this, first] {
      ZdfTestCheck(handoffs == 3);
      auto live = first + 2;
      if (!append(live, writer)) return;
      ZdfTestCheck(projected == 4 && nativeCount == 4 && tupleCount == 4 && unchanged == 1);
      selection->stop([this] {
	native->stop([this] {
	  runtime->stop([this] {
	    selection = {};
	    native = {};
	    runtime = {};
	    writer.stop([this] {
	      writer = {};
	      frame = {};
	      shortIndex();
	    });
	  });
	});
      });
    });
  }

  void shortIndex() {
    store->openDF({"unit", "shortIndex"}, {1, 0, 0}, ZfSchema<Frame>::instance(),
      OpenMode::CreateIfMissing, [this](FrameRef df) {
	if (!df) { failure = "short index fixture open failed"; finish(); return; }
	frame = ZuMv(df);
	ZdfTestCheck(frame->write<Frame>([this](TradeWriter writer) {
	  for (Offset i = 0; i < 100; ++i)
	    if (!writer.write({i, price(i), i + 10})) return;
	  writer.stop([this] { lengthenPrice(); });
	}, ZmFnPtr<&Test::error>{}));
      });
  }

  void lengthenPrice() {
    auto info = frame->series<Series<FloatDecoder>>(priceID);
    ZdfTestCheck(info->write([this](auto writer) {
      ZdfTestCheck(writer->write(price(100)) && writer->write(price(101)));
      writer->stop([this] { unmatched(); });
    }, ZmFnPtr<&Test::error>{}));
  }

  void unmatched() {
    const ReadSeries inputs[]{{priceID, ZuSpan<double>{prices}}};
    frame->readBy(seqID, int128_t{100}, inputs, [this](ReadResult result) {
      ZdfTestCheck(result.is<ReadRange>() && !result.p<ReadRange>().filled &&
	result.p<ReadRange>().next == 100);
      projected = handoffs = 0;
      const SeriesIndex ids[]{priceID};
      selection = frame->followBy(seqID, int128_t{100}, ids,
	[this](FollowCtrl &, Offset offset, const ZfVTuple &tuple) {
	  ZdfTestCheck(++projected == 1 && offset == 101 &&
	    tuple.schema->fields[0]->get.get<ZfFieldTC::Float>(&tuple, 0) == price(101));
	}, [this] { ++handoffs; }, ZmFnPtr<&Test::error>{});
      frame->run([this] {
	ZdfTestCheck(handoffs == 1 && !projected);
	auto index = frame->series<Series<DeltaDecoder<IntDecoder>>>(seqID);
	ZdfTestCheck(index->write([this](auto writer) {
	  ZdfTestCheck(writer->write(99));
	  selection->notify();
	  ZdfTestCheck(!projected && handoffs == 1);
	  ZdfTestCheck(writer->write(100));
	  selection->notify();
	  writer->stop([this] { finishShortIndex(); });
	}, ZmFnPtr<&Test::error>{}));
      });
    });
  }

  void finishShortIndex() {
    // Resume can require an asynchronous index lookup. Enqueue a finite query
    // for the new match before stopping the follower.
    const ReadSeries inputs[]{{priceID, ZuSpan<double>{prices}}};
    frame->readBy(seqID, int128_t{100}, inputs, [this](ReadResult result) {
      ZdfTestCheck(result.is<ReadRange>() && result.p<ReadRange>().next == 102);
      ZdfTestCheck(projected == 1 && handoffs == 1);
      selection->stop([this] {
	selection = {};
	frame = {};
	completed = 1;
	finish();
      });
    });
  }

};

Test test;

// command line options
struct Options {
  ZuCSpan	module;
  ZuCSpan	connect;
  bool		debug;
  bool		hashTel;
  bool		heapTel;
  bool		help;
};
ZfStruct(, Options,
  (module,    (CLI::Opt<'m'>),		String),
  (connect,   (CLI::Opt<'c'>),		String),
  (debug,     (CLI::Flag<'d'>),		Bool),
  (hashTel,   (CLI::Flag<'t'>),		Bool),
  (heapTel,   (CLI::Flag<'T'>),		Bool),
  (help,      (CLI::Flag<'h'>),		Bool));

int main(int argc_, char **argv)
{
  ZiTest::init("ZdfFloatTest");
  parse(1, argv);
  Options options{};
  int argc;
  try {
    argc = ZfCLI::load(options, argc_, argv);
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
    usage();
  }
  if (argc != 1) usage();
  if (options.help) usage();
  ZuTestMain();
  if (!options.connect) options.connect = getenv("ZDB_CONNECT");
  auto module = options.module ? zdftest::Module{options.module} : zdftest::storeModule();

  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(module, options.connect, options.debug);
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new Zdb();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    auto limits = Zdf::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "ZdfFloatTest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "Zdb ACTIVE (was " << id << ')';
	}));
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	store->close();
	ZiLOG(Info, "ZdfFloatTest", "Zdb INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db, limits);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "ZdfFloatTest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "ZdfFloatTest", "database start failed");
    waitFor(ready);

    if (!interrupted) {
      store->run(0, []() {
        store->open([](bool ok) {
	  if (!ok) failure = "opening Zdf store";
	  ZiLOG(Info, "ZdfFloatTest", ([ok](auto &s) {
	    s << "Zdf::Store open: " << (ok ? "OK" : "NOT OK");
	  }));
	  if (ok)
	    test.run();
	  else
	    finish();
        });
      });
      waitFor(finished);
    }

    if (options.hashTel)
      ZiLOG(Debug, "ZdfFloatTest", ([](auto &s) { s << '\n' << Ztc::hashCSV(); }));

    if (options.heapTel)
      ZiLOG(Debug, "ZdfFloatTest", ([](auto &s) { s << '\n' << Ztc::heapCSV(); }));

    db->stop(); // closes all tables

    store->final();
    db->final();
    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfFloatTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfFloatTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfFloatTest", "SIGINT");

  const char *failed = failure;
  ZuCHECK(!interrupted && lifecycleOK && completed && !failed,
    interrupted ? "interrupted" : failed ? failed : "test did not complete", " in ",
    "floating-point dataframe lifecycle and queries");
  ZiLog::stop();
  return 0;
}

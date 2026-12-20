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
#ifdef Zdf_TEST
#include <zof/ZdfTest.hh>
#endif

#include "ZdfTestBatch.hh"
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
#ifdef Zdf_TEST
  TestState		state;
  TestReadFn		held[65];
  unsigned		pending = 0;
  unsigned		pressureCalls = 0;
  bool			expectWriteError = false;
#endif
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
  Offset		next = 0, replayEnd = 0, replayStart = 0;
  unsigned		batches = 0, caught = 0;

  static double price(Offset offset) { return offset ? double(offset) * 0.125 : -0.; }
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
#ifdef Zdf_TEST
	    pressure(0);
#else
	    matchedProjection();
#endif
	  }, ZmFnPtr<&Test::error>{});
	if (!accepted) { failure = "dataframe writer busy"; finish(); }
      });
  }

#ifdef Zdf_TEST
  void pressure(unsigned step) {
    state.counts = {};
    testState() = &state;
    state.shortRead = step == 2;
    state.failDecode = step == 3;
    state.readBytes = step == 4 ? 1 : 0;
    auto n = step == 0 ? 64 : step == 1 ? 65 : 1;
    if (step < 2) state.holdRead = {this, [](Test *self, TestReadFn fn) {
      self->held[self->pending++] = ZuMv(fn);
      if (self->pending == 64) self->frame->run({self, [](Test *self) {
	while (self->pending) {
	  auto resume = ZuMv(self->held[--self->pending]);
	  resume();
	}
      }});
    }};
    ReadSeries inputs[65];
    for (unsigned i = 0; i < n; ++i)
      inputs[i] = {seqID, ZuSpan<int128_t>{quantities + i, 1}};
    frame->read(40, {inputs, unsigned(n)}, [this, step](const DFReaderContext &result) {
      ZdfTestCheck(pressureCalls++ == step);
      ZdfTestCheck(bool(result.error.type()) == bool(step));
      ZdfTestCheck(result.outRows == !step && result.next == 40 + !step);
      if (!step) for (unsigned i = 0; i < 64; ++i) ZdfTestCheck(quantities[i] == 20);
      if (step < 2) ZdfTestCheck(state.counts.peakReadFills == 64);
      frame->run([this, step] {
	ZdfTestCheck(!state.counts.readFills && !state.counts.readBytes);
	state.holdRead = {};
	testState() = nullptr;
	if (step == 4) converted(0);
	else pressure(step + 1);
      });
    });
  }

  void converted(unsigned step) {
    state = {};
    testState() = &state;
    state.shortRead = step == 2;
    state.failDecode = step == 3;
    auto n = step == 0 ? 1U : 32U;
    auto first = step == 1 ? MaxBlkCount - 16 : 0;
    ZmRef<ZfVBatch> batch = new ZfVBatch;
    zdftest::column<int32_t>(*batch, n);
    zdftest::column<float>(*batch, n);
    zdftest::column<uint64_t>(*batch, n);
    zdftest::column<ZuCSpan>(*batch, n);
    zdftest::column<ZuCSpan>(*batch, n);
    zdftest::column<ZuBSpan>(*batch, n);
    frame->read(first, batch, [this, batch, step, first, n](const DFReaderContext &result) {
      auto count = step < 2 ? n : 0;
      ZdfTestCheck(bool(result.error.type()) == (step >= 2));
      ZdfTestCheck(result.next == first + count && result.outRows == count);
      ZdfTestCheck(batch->rows == count && state.counts.readBindings == 6);
      for (const auto &column : batch->columns) {
	ZdfTestCheck(column->size == n);
	ZdfTestCheck(column->data.cdispatch([count](auto, auto span) {
	  return span.data() && span.length() == count;
	}));
      }
      auto seq = batch->columns[0]->data.p<ZuSpan<int32_t>>();
      auto price = batch->columns[1]->data.p<ZuSpan<float>>();
      auto qty = batch->columns[2]->data.p<ZuSpan<uint64_t>>();
      auto venue = batch->columns[3]->data.p<ZuSpan<ZuCSpan>>();
      auto message = batch->columns[4]->data.p<ZuSpan<ZuCSpan>>();
      auto bytes = batch->columns[5]->data.p<ZuSpan<ZuBSpan>>();
      for (unsigned i = 0; i < count; ++i) {
	auto rank = first + i;
	ZdfTestCheck(seq[i] == (rank>>1) && qty[i] == rank + 10);
	ZdfTestCheck(price[i] == Test::price(rank));
	if (!rank) ZdfTestCheck(__builtin_signbit(price[i]));
	ZdfTestCheck(matches(rank, venue[i], message[i], bytes[i]));
      }
      frame->run([this, step] {
	ZdfTestCheck(!state.counts.readFills && !state.counts.readBytes);
	testState() = nullptr;
	if (step == 3) matchedProjection();
	else converted(step + 1);
      });
    });
  }
#endif

  void matchedProjection() {
    // Runtime indexes resolve against the saved layout. Request reversed order.
    const ReadSeries inputs[]{
      {qtyID, ZuSpan<int128_t>{qty}},
      {priceID, ZuSpan<double>{prices}}
    };
    frame->readBy(seqID, int128_t{20}, inputs, [this](const DFReaderContext &result) {
      ZdfTestCheck(!result.error.type());
      if (!result.error.type()) {
	auto filled = result.outRows;
	auto next = result.next;
	ZdfTestCheck(filled == 1 && next == 41);
	ZdfTestCheck(qty[0] == 50 && prices[0] == price(40));
      }
      const ReadSeries known[]{
	{2, ZuSpan<int128_t>{qty}},
	{1, ZuSpan<double>{prices}}
      };
      frame->read(41, known, [this](const DFReaderContext &next) {
	ZdfTestCheck(!next.error.type() && next.next == 42);
	ZdfTestCheck(qty[0] == 51 && prices[0] == price(41));
	const ReadSeries bad[]{{qtyID, ZuSpan<double>{prices}}};
	frame->read(0, bad, [this](const DFReaderContext &invalid) {
	  ZdfTestCheck(invalid.error.is<ZeException>());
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
    next = replayStart = (replayEnd - 2 * Capacity - 4) & ~Offset{1};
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
    const auto &progress = ctrl.context();
    ZdfTestCheck(!progress.error.type() && progress.next == range.next &&
      progress.inRows == progress.outRows && progress.outRows == range.next - replayStart &&
      !progress.rounded && !progress.clamped && !progress.nulled && !progress.zeroed);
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
      writer->stop([this] { lengthenTail(); });
    }, ZmFnPtr<&Test::error>{}));
  }

  void lengthenTail() {
    // Keep the final series at the same end as the projected price.
    // Only the delayed index should constrain the lookup.
    auto tail = frame->series<ByteSeries>(attachmentID);
    ZdfTestCheck(tail->write([this](auto writer) {
      ZdfTestCheck(writer->write({}) && writer->write({}));
      writer->stop([this] { shortMatch(); });
    }, ZmFnPtr<&Test::error>{}));
  }

  void shortMatch() {
    ZdfTestCheck(frame->count() == 102);
    const ReadSeries inputs[]{
      {seqID, ZuSpan<int128_t>{quantities, 3}}, {priceID, ZuSpan<double>{bids, 3}}
    };
    frame->readBy(seqID, int128_t{99}, inputs, [this](const DFReaderContext &result) {
      ZdfTestCheck(!result.error.type() && result.next == 102 && result.outRows == 3);
      ZdfTestCheck(quantities[0] == 99 && ZuNull(quantities[1]) && ZuNull(quantities[2]));
      ZdfTestCheck(bids[0] == price(99) && bids[1] == price(100) && bids[2] == price(101));
      unmatched();
    });
  }

  void unmatched() {
    const ReadSeries inputs[]{{priceID, ZuSpan<double>{prices}}};
    frame->readBy(seqID, int128_t{100}, inputs, [this](const DFReaderContext &result) {
      ZdfTestCheck(!result.error.type() && !result.inRows && !result.outRows &&
	result.next == 102 && !result.rounded && !result.clamped &&
	!result.nulled && !result.zeroed);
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

  void liveEdits() {
    store->openDF({"unit", "liveEdits"}, {1, 0, 0}, ZfSchema<Frame>::instance(),
      OpenMode::CreateIfMissing, [this](FrameRef df) {
	if (!df) { failure = "live edit frame open failed"; finish(); return; }
	frame = ZuMv(df);
	ZdfTestCheck(frame->write<Frame>([this](TradeWriter w) {
	  writer = ZuMv(w);
	  projected = 0;
	  const ReadSeries inputs[]{
	    {qtyID, ZuSpan<int128_t>{quantities, 3}},
	    {messageID, ZuSpan<ZuCSpan>{messages, 3}}
	  };
	  selection = frame->follow(0, inputs,
	    [this](FollowCtrl &ctrl, ReadRange range) {
	      const auto &progress = ctrl.context();
	      ZdfTestCheck(!progress.error.type() && range.next == ctrl.offset());
	      ZdfTestCheck(range.filled == (projected ? 1 : 3));
	      for (unsigned i = 0; i < range.filled; ++i, ++projected) {
		ZdfTestCheck(projected < 4 && quantities[i] == "ABCF"[projected]);
		ZdfTestCheck(messages[i].length() == 1 && quantities[i] == messages[i][0]);
	      }
	      ZdfTestCheck(progress.inRows == projected && progress.outRows == projected);
	      if (projected == 4) {
		ZdfTestCheck(ctrl.stop([this] { checkEdits(); }) == 6);
	      }
	    }, [this] {
	      frame->run([this] {
		ZdfTestCheck(writer.write({3, 3., 'A', {}, "A"}));
		ZdfTestCheck(writer.write({4, 4., 'B', {}, "B"}));
		ZdfTestCheck(writer.write({5, 5., 'C', {}, "C"}));
		ZdfTestCheck(projected == 3 && selection->offset() == 3);
		interleave();
	      });
	    }, ZmFnPtr<&Test::error>{});
	}, [this](Event event) {
#ifdef Zdf_TEST
	  if (expectWriteError) { expectWriteError = false; return; }
#endif
	  error(ZuMv(event));
	}));
      });
  }

  void edit() {
    writer.insertAt(0, {1, 1., 'E', {}, "E"}, [this](LocateResult e) {
      if (e.type()) { error(e.p<1>()); return; }
      selection->pause();
      ZdfTestCheck(selection->context().outRows == 3 && selection->offset() == 5);
      selection->resume();
      ZdfTestCheck(writer.write({6, 6., 'F', {}, "F"}));
    });
  }

  void interleave() {
    auto insert = [this](StopFn resume) {
      writer.insertAt(0, {2, 2., 'D', {}, "D"}, [this, resume = ZuMv(resume)](LocateResult d) {
	if (d.type()) { error(d.p<1>()); return; }
	if (resume) resume();
	else edit();
      });
    };
#ifdef Zdf_TEST
    state = {};
    testState() = &state;
    state.holdRead = [this, insert](TestReadFn fn) {
      if (pending++) { fn(); return; }
      frame->run([this, insert, fn = ZuMv(fn)]() mutable {
	state.holdRead = {};
	insert([fn = ZuMv(fn)] { fn(); });
      });
    };
    const ReadSeries inputs[]{
      {qtyID, ZuSpan<int128_t>{qty}}, {priceID, ZuSpan<double>{prices}}
    };
    frame->readBy(seqID, int128_t{2}, inputs, [this](const DFReaderContext &result) {
      ZdfTestCheck(!result.error.type() && result.next == 1 && result.outRows == 1);
      ZdfTestCheck(qty[0] == 'D' && prices[0] == 2.);
      ZdfTestCheck(state.counts.readRestarts == 1 && state.counts.readBindings == 2);
      frame->run([this] {
	ZdfTestCheck(!state.counts.readFills);
	edit();
      });
    });
#else
    insert({});
#endif
  }

  void checkEdits() {
    selection = {};
#ifdef Zdf_TEST
    // The registered subscriber owns its buffers until stop completes.
    ZdfTestCheck(!state.counts.readFills && !state.counts.readBytes);
    testState() = nullptr;
#endif
    frame->read<Frame>(0, 6, [](Offset i, const Frame &row) {
      ZdfTestCheck(i < 6 && row.seqNo == i + 1 && row.quantity == "EDABCF"[i]);
      ZdfTestCheck(row.message.length() == 1 && row.message[0] == row.quantity);
    }, [this](const DFReaderContext &result) {
      ZdfTestCheck(!result.error.type() && result.inRows == 6 &&
	result.outRows == 6 && result.next == 6);
      frame->scan(frame->factory(), 0, 6, [](Offset i, ZuDateTime, const void *) -> Event {
	if (i == 3) return ZeEXCEPT(Error, "ZdfFloatTest", "scan interruption");
	return {};
      }, [this](const DFReaderContext &result) {
	ZdfTestCheck(result.error.type() && result.inRows == 6 &&
	  result.outRows == 3 && result.next == 3);
#ifdef Zdf_TEST
	partialAppend();
#else
	finishEdits();
#endif
      });
    });
  }

#ifdef Zdf_TEST
  void partialAppend() {
    // The flush posted for row 6 must not catch up through the unaccepted
    // row 7, even though the selected column has already appended it.
    projected = 0;
    const ReadSeries inputs[]{{seqID, ZuSpan<int128_t>{qty}}};
    selection = frame->follow(MaxOffset, inputs,
      [this](FollowCtrl &ctrl, ReadRange range) {
	ZdfTestCheck(!projected && range.filled == 1 && range.next == 7 && qty[0] == 7);
	ZdfTestCheck(ctrl.context().outRows == 1);
	++projected;
      }, [this] {
	frame->run([this] {
	  ZdfTestCheck(writer.write({7, 7., 'G'}));
	  TestState state;
	  state.failWrite = priceID;
	  expectWriteError = true;
	  testState() = &state;
	  ZdfTestCheck(!writer.write({8, 8., 'H'}));
	  testState() = nullptr;
	  ZdfTestCheck(!expectWriteError && writer.failed() && !projected);
	  ZdfTestCheck(frame->seriesList()[seqID].end() == 8 &&
	    frame->seriesList()[priceID].end() == 7);
	  frame->run([this] {
	    ZdfTestCheck(projected == 1 && selection->offset() == 7);
	    selection->stop([this] {
	      selection = {};
	      finishEdits();
	    });
	  });
	});
      }, ZmFnPtr<&Test::error>{});
  }
#endif

  void finishEdits() {
    writer.stop([this] {
      frame = {};
      completed = 1;
      finish();
    });
  }

  void finishShortIndex() {
    // Resume can require an asynchronous index lookup. Enqueue a finite query
    // for the new match before stopping the follower.
    const ReadSeries inputs[]{{priceID, ZuSpan<double>{prices}}};
    frame->readBy(seqID, int128_t{100}, inputs, [this](const DFReaderContext &result) {
      ZdfTestCheck(!result.error.type() && result.next == 102);
      ZdfTestCheck(projected == 1 && handoffs == 1);
      selection->stop([this] {
	selection = {};
	frame = {};
	liveEdits();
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

    db = new zdftest::SagaDB();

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
    Zdb_::SagaDefs defs;
    Zdf::Store::addSagas(defs);
    db->sagas(ZuMv(defs));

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

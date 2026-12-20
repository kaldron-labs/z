//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)


#include <atomic>

#include <zof/ZuLib.hh>
#include <zof/ZuSort.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTime.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>


#include <zof/ZiLog.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/ZdfStore.hh>
#include <zof/ZdfTest.hh>

#include "ZdfTestCf.hh"
#include "ZdfTestBatch.hh"
#include "ZiTest.hh"

// database
ZmRef<ZdbSagaDB> db;

using namespace ZuTestUtil;

static ZmAtomic<unsigned> opened{0};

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

using FrameRef = ZmRef<Zdf::DataFrame>;
using Mode = Zdf::OpenMode::T;

template <typename T, typename L>
static auto onShard(Zdf::Shard shard, L start)
{
  return ZmBlock<T>{}([shard, start = ZuMv(start)](auto done) mutable {
    using Done = ZmFn<void(T), ZmFnHeapID<"Zdf.Test.Done">>;
    store->run(shard, [start = ZuMv(start), done = Done{ZuMv(done)}]() mutable {
      start(done);
    });
  });
}

static FrameRef open(const Zdf::FrameKey &key)
{
  return ZmBlock<FrameRef>{}([&key](auto done) { store->openDF(key, ZuMv(done)); });
}

template <typename Tuple>
static FrameRef open(
  const Zdf::FrameKey &key, ZuSemVer version,
  Mode mode = Zdf::OpenMode::CreateIfMissing, ZuUnion<void, ZuDateTime> epoch = {})
{
  return ZmBlock<FrameRef>{}([&key, version, mode, epoch](auto done) {
    store->openDF(key, version, ZfSchema<Tuple>::instance(), mode, epoch, ZuMv(done));
  });
}

using namespace Zdf;
using WriterRef = ZmRef<DFWriter>;

struct Sample {
  ZuDateTime	stamp;
  int64_t	id;
  bool		flag;
};
ZfStruct(, Sample,
  (stamp,	(Series, Index),	DateTime),
  (id,		(Series),		Int64),
  (flag,	(Series),		Bool));

template <typename T>
using Input = ZtArray<T, ZtArrayHeapID<"Zdf.WriteTest.Input">>;
struct Batch : public ZfVBatch {
  ZuSpan<int64_t>	id;
  ZuSpan<uint8_t>	flag;
  ZuSpan<ZuDateTime>	stamp;

  Batch(unsigned first, unsigned count) {
    rows = count;
    id = zdftest::column<int64_t>(*this, count + 1);
    flag = zdftest::column<uint8_t>(*this, count + 1);
    stamp = zdftest::column<ZuDateTime>(*this, count + 1);
    for (unsigned i = 0; i < count; ++i) {
      id[i] = first + i + 1;
      flag[i] = (first + i) & 1 ? 254 : 0;
      stamp[i] = time(first + i);
    }
  }
  static ZuDateTime time(unsigned i) {
    return ZuDateTime{i == 2 || i >= 5 ? 20 : 10};
  }
};

struct Run {
  FrameRef	frame;
  WriterRef	writer;
  unsigned	errors = 0;
  unsigned	mismatches = 0;
#ifdef Zdf_TEST
  TestState	probes;
#endif
  bool rejects() {
    return onShard<bool>(frame->shard(), [this](auto done) {
      constexpr WriteSeries duplicate[]{{0, 2}, {0, 1}, {1, 0}};
      constexpr WriteSeries wrong[]{{0, 0}, {1, 2}, {2, 1}};
      Batch layout{0, 0};
      constexpr WriteSeries invalid[]{{0, 2}, {1, 0}, {2, 1, ConvMode::T(-1)}};
      auto ready = [](WriterRef w) { w->stop(); };
      auto error = [this](Event) { ++errors; };
      done(frame->write(layout, duplicate, ready, error) &&
	frame->write(layout, wrong, ready, error) &&
	frame->write(layout, {wrong, 2}, ready, error) &&
	frame->write(layout, invalid, ready, error) &&
	errors == 4 && !frame->count());
    });
  }

  bool reject(unsigned reason) {
    Batch batch{0, 6};
    if (!reason) batch.columns[1]->data = ZuSpan<uint8_t>{batch.flag.data(), 5};
    if (reason == 1) batch.columns[1] = batch.columns[2];
    if (reason == 2) batch.columns[0]->owner = nullptr;
    Offset at = reason == 3 ? MaxOffset - 1 : reason == 4 ? 1 : 0;
    Offset first = reason == 5 ? 1 : 0;
    return onShard<bool>(frame->shard(), [this, &batch, at, first](auto done) {
      if (!writer->write(at, &batch, first, 6, [this, &batch, done](const DFWriteContext &ctx) {
	done(ctx.error.type() && ctx.inRows == 6 && !ctx.outRows &&
	  !writer->rowsSubmitted() && !frame->count() &&
	  !writer->write(0, &batch, 0, 1, [](const DFWriteContext &) {}));
      })) done(false);
    });
  }

  bool overlap() {
    Batch batch{0, 39}, next{39, 1};
    bool rejected = false;
    return onShard<bool>(frame->shard(), [this, &batch, &next, &rejected](auto done) {
      if (!writer->write(0, &batch, 0, 39, [
	this, &batch, &next, &rejected, done
      ](const DFWriteContext &ctx) {
	if (batch.columns[0]->size != 40 ||
	    batch.columns[0]->data.p<ZuSpan<int64_t>>().length() != 39) {
	  done(false);
	  return;
	}
	batch.columns.null();
	if (!rejected || ctx.error.type() || ctx.inRows != 39 || ctx.outRows != 39 ||
	    !writer->write(39, &next, 0, 1, [done](const DFWriteContext &suffix) {
	      done(!suffix.error.type() && suffix.inRows == 1 && suffix.outRows == 1);
	    })) done(false);
      })) { done(false); return; }
      auto progress = writer->context().outRows;
      rejected = !writer->write(39, &next, 0, 1, [](const DFWriteContext &) {}) &&
	writer->context().inRows == 39 && writer->context().outRows == progress;
    });
  }

#ifdef Zdf_TEST
  bool interrupt() {
    Batch batch{5, 36};
    bool yielded = false;
    return onShard<bool>(frame->shard(), [this, &batch, &yielded](auto done) {
      if (!writer->write(0, &batch, 1, 35, [
	this, &batch, &yielded, done
      ](const DFWriteContext &ctx) {
	done(yielded && ctx.error.type() && ctx.series == 1 && ctx.outRows == 32 &&
	  ctx.ends.length() == 3 && ctx.ends[0] == 35 && ctx.ends[1] == 32 &&
	  ctx.ends[2] == 32 &&
	  !writer->write(0, &batch, 1, 35, [](const DFWriteContext &) {}));
      })) { done(false); return; }
      yielded = writer->context().outRows == 32;
      probes.failWrite = 1;
    });
  }

  bool unsaved() {
    Batch batch{0, 2};
    return onShard<bool>(frame->shard(), [this, &batch](auto done) {
      probes.failStop = true;
      if (!writer->insertAt(1, &batch, 1, [this, done](const DFWriteContext &ctx) {
	const bool accepted = !ctx.error.type() && ctx.outRows == 1;
	writer->stop([this, accepted, done] {
	  testState() = nullptr;
	  done(accepted && writer->context().error.type() &&
	    writer->rowsSubmitted() == 2 && !writer->rowsCompleted());
	});
      })) done(false);
    });
  }
#endif

  bool explicitRank() {
    Batch batch{0, 6};
    return onShard<bool>(frame->shard(), [this, &batch](auto done) {
      if (!writer->insertAt(0, &batch, 3, [this, done](const DFWriteContext &ctx) {
	done(!ctx.error.type() && ctx.inRows == 1 && ctx.outRows == 1 && frame->count() == 4);
      })) done(false);
    });
  }

  bool acquire() {
    return onShard<bool>(frame->shard(), [this](auto done) {
#ifdef Zdf_TEST
      testState() = &probes;
#endif
      Batch layout{0, 0};
      constexpr WriteSeries bindings[]{{1, 0}, {2, 1}, {0, 2}};
      auto ready = [this, done](WriterRef handle) {
	writer = ZuMv(handle);
	done(true);
      };
      auto error = [this, done](ZeException e) {
	if (!writer) {
	  ZiLogEvent(ZuMv(e));
	  done(false);
	} else ++errors;
      };
      bool admitted = frame->write(layout, bindings, ready, error);
      if (!admitted) done(false);
    });
  }

  bool send(unsigned first, unsigned count) {
    Batch batch{first, count};
    return onShard<bool>(frame->shard(), [this, &batch, first, count](auto done) {
      if (!writer->write(first, &batch, 0, count, [
	this, done, count
      ](const DFWriteContext &ctx) {
	done(&ctx == &writer->context() && ctx.inRows == count && !ctx.rounded &&
	  !ctx.clamped && !ctx.nulled && !ctx.zeroed && !ctx.error.type() &&
	  ctx.outRows == count);
      })) done(false);
    });
  }

  bool invalidRank(Offset rank) {
    Batch batch{3, 1};
    return onShard<bool>(frame->shard(), [this, &batch, rank](auto done) {
      if (!writer->insertAt(rank, &batch, 0, [this, done](const DFWriteContext &ctx) {
	done(ctx.error.type() && !ctx.outRows && frame->count() == 3);
      })) done(false);
    });
  }

  bool stop(Offset expected) {
    auto ok = onShard<bool>(frame->shard(), [this, expected](auto done) {
      writer->stop([this, done, expected] {
#ifdef Zdf_TEST
	testState() = nullptr;
#endif
	done(writer->rowsSubmitted() == expected && writer->rowsCompleted() == expected);
      });
    });
    writer = nullptr;
    return ok;
  }

  bool verify(unsigned count) {
    return onShard<bool>(frame->shard(), [this, count](auto done) {
      frame->read<Sample>(0, count, [this](Offset rank, const Sample &row) {
	constexpr unsigned order[]{4, 3, 0, 1, 2, 5};
	auto i = rank < 6 ? order[rank] : rank;
	if (row.id != i + 1 || row.flag != bool(i & 1) || row.stamp != Batch::time(i))
	  ++mismatches;
      }, [this, count, done](const DFReaderContext &ctx) {
	done(!ctx.error.type() && ctx.inRows == count && ctx.outRows == count &&
	  ctx.next == count && !mismatches);
      });
    });
  }
};

#ifdef Zdf_TEST
struct TimeLast {
  int64_t	id;
  bool		flag;
  ZuDateTime	stamp;
};
ZfStruct(, TimeLast,
  (id,		(Series, Index),	Int64),
  (flag,	(Series),		Bool),
  (stamp,	(Series, Index),	DateTime));

struct KeyLast {
  bool		flag;
  int64_t	id;
};
ZfStruct(, KeyLast,
  (flag,	(Series),		Bool),
  (id,		(Series, Index),	Int64));

static bool writeOrder()
{
  TestState probes;
  Input<SeriesIndex> order;
  probes.write = [&order](SeriesIndex i) { order.push(i); };
  auto key = open<KeyLast>({"bulk", "keyLast"}, {1, 0, 0});
  if (!key || !onShard<bool>(key->shard(), [&key, &probes](auto done) {
    if (!key->write<KeyLast>([&probes, done](auto writer) {
      testState() = &probes;
      bool ok = writer.write(KeyLast{true, 1});
      writer.stop([done, ok] { testState() = nullptr; done(ok); });
    }, [done](Event) { if (!testState()) done(false); })) done(false);
  })) return false;
  if (order.length() != 2 || order[0] != 1 || order[1] != 0) return false;
  order.length(0);
  auto frame = open<TimeLast>({"bulk", "timeLast"}, {1, 0, 0},
    OpenMode::CreateIfMissing, ZuDateTime{0});
  Batch batch{0, 2};
  batch.stamp[0] = ZuDateTime{20};
  batch.id[0] = 3;
  if (!frame || !onShard<bool>(frame->shard(), [&frame, &probes, &batch](auto done) {
    constexpr WriteSeries bindings[]{{0, 0}, {1, 1}, {2, 2}};
    auto ready = [&probes, &batch, done](WriterRef writer) {
      testState() = &probes;
      if (!writer->write(0, &batch, 0, 2, [writer, done](const DFWriteContext &ctx) {
	bool ok = !ctx.error.type() && ctx.outRows == 2;
	writer->stop([done, ok] { testState() = nullptr; done(ok); });
      })) { testState() = nullptr; done(false); }
    };
    if (!frame->write(batch, bindings, ready,
	[done](Event) { if (!testState()) done(false); })) done(false);
  })) return false;
  // The second timestamp forces a late insert. Both writes must lead with time.
  return order.length() == 6 && order[0] == 2 && order[1] == 0 && order[2] == 1 &&
    order[3] == 2 && order[4] == 0 && order[5] == 1;
}

// Time a submission on its owning shard. Late samples include the wait for
// lookup and insertion. Input preparation, acquisition, drain and checks are
// outside the interval. All paths use the same column-major source.
struct WriterBench {
  enum { Tuple, Direct, Columns, Rows = 32, Turns = 100 };
  unsigned		width;
  unsigned		path;
  bool			late;
  bool			follow;
  ZfFactory		schema{};
  ZfFactory		source{};
  ZuPtr<ZfVTuple>	tuple;
  FrameRef		frame;
  WriterRef		writer;
  ZmRef<FollowCtrl>	follower;
  TestState		probes;
  Input<WriteSeries>	bindings;
  ZfVBatch		batch;
  using Spans = Input<ZuSpan<int64_t>>;
  Spans			values;
  ZuSpan<ZuDateTime>	stamps;
  uint64_t		samples[Turns];
  uint64_t		turns[Turns];
  unsigned		row = 0;
  unsigned		delivered = 0;
  unsigned		mismatches = 0;
  unsigned		errors = 0;
  uint64_t		copies = 0;

  static const WriterBench &input(const void *p) {
    return *static_cast<const WriterBench *>(p);
  }

  bool setup(unsigned sequence) {
    using namespace ZfFieldTC;
    batch.rows = Rows;
    stamps = zdftest::column<ZuDateTime>(batch, Rows);
    for (unsigned i = 1; i < width; ++i)
      values.push(zdftest::column<int64_t>(batch, Rows));
    for (unsigned i = 0; i < width; ++i) {
      FrameString name;
      name << "field" << ZuBoxed(i);
      auto code = i ? Int64 : DateTime;
      auto props = ZfVFieldProp::Series();
      if (!i) props |= ZfVFieldProp::Index();
      if (!schema.addField(schema.addType(code), name, props)) return false;
      bindings.push(WriteSeries{i, i});
      if (path == Columns) continue;
      auto f = source.addField(source.addType(code), name, props);
      if (!f) return false;
      if (path != Tuple) {
	f->writable = false;
	f->set = {};
	auto &get = f->get.get_;
	if (i) get.int64 = [](const void *p, unsigned slot) {
	  return input(p).values[slot - 1][input(p).row];
	};
	else get.dateTime = [](const void *p, unsigned) {
	  return input(p).stamps[input(p).row];
	};
      }
    }
    schema.finish();
    if (path != Columns) source.finish();
    if (path == Tuple) tuple = static_cast<ZfVTuple *>(source.alloc());
    FrameKey key{"benchmark", {}};
    key.name << "case" << ZuBoxed(sequence);
    frame = ZmBlock<FrameRef>{}([this, &key](auto done) {
      store->openDF(key, {1, 0, 0}, &schema, OpenMode::CreateIfMissing,
	ZuDateTime{0}, ZuMv(done));
    });
    if (!frame) return false;
    if (follow && !onShard<bool>(frame->shard(), [this](auto done) {
      const SeriesIndex ids[]{1};
      follower = frame->follow(MaxOffset, ids,
	[this](FollowCtrl &, Offset rank, const ZfVTuple &o) {
	  auto value = o.schema->fields[0]->get.get<ZfFieldTC::Int64>(&o, 0);
	  auto expected = rank + (late && rank % Rows == Rows - 2);
	  if (value != expected) ++mismatches;
	  ++delivered;
	}, [done] { done(true); }, [this](Event) { ++errors; });
    })) return false;
    return onShard<bool>(frame->shard(), [this](auto done) {
      testState() = &probes;
      auto ready = [this, done](WriterRef handle) {
	writer = ZuMv(handle);
	done(true);
      };
      auto error = [this, done](Event e) {
	++errors;
	ZiLogEvent(ZuMv(e));
	if (!writer) done(false);
      };
      bool admitted = path == Columns ? frame->write(batch, bindings, ready, error) :
	frame->write(&source, ready, error);
      if (!admitted) done(false);
    });
  }

  const void *prepare() {
    if (path == Direct) return this;
    source.fields[0]->set.set<ZfFieldTC::DateTime>(tuple.ptr(), 0, stamps[row]);
    for (unsigned i = 1; i < width; ++i)
      source.fields[i]->set.set<ZfFieldTC::Int64>(
	tuple.ptr(), i, values[i - 1][row]);
    copies += width;
    return tuple.ptr();
  }

  bool turn(unsigned n) {
    for (unsigned i = 0; i < Rows; ++i) {
      auto rank = n * Rows + (late && i >= Rows - 2 ? i ^ 1 : i);
      stamps[i] = ZuDateTime{rank + 1};
      for (unsigned j = 0; j < width - 1; ++j) values[j][i] = rank + j;
    }
    return onShard<bool>(frame->shard(), [this, n](auto done) {
      auto start = Zm::monotonicNS();
      auto end = [this, start, n, done](bool ok) {
	samples[n] = Zm::monotonicNS() - start;
	done(ok);
      };
      submit(end);
      turns[n] = Zm::monotonicNS() - start;
    });
  }

  template <typename End>
  void submit(End end) {
    if (path == Columns) {
      if (!writer->write(frame->count(), &batch, 0, Rows, [end](const DFWriteContext &ctx) {
	end(!ctx.error.type() && ctx.outRows == Rows);
      })) end(false);
      return;
    }
    for (row = 0; row < Rows; ++row) {
      auto p = prepare();
      if (row && stamps[row] < stamps[row - 1]) {
	frame->locateTime(stamps[row], [this, p, end](Offset, LocateResult rank) {
	  if (rank.type()) { end(false); return; }
	  writer->insertAt(rank.p<Offset>(), &source, p, [end](LocateResult result) {
	    end(!result.type());
	  });
	});
	return;
      }
      if (!writer->write(&source, p)) { end(false); return; }
    }
    end(true);
  }

  bool run(unsigned sequence) {
    bool ok = setup(sequence);
    for (unsigned n = 0; ok && n < Turns; ++n) ok = turn(n);
    if (!frame) return false;
    bool stopped = onShard<bool>(frame->shard(), [this](auto done) {
      testState() = nullptr;
      if (follower) follower->stop();
      if (!writer) { done(false); return; }
      writer->stop([this, done] {
	done(!errors && frame->count() == Turns * Rows &&
	  delivered == (follow ? Turns * (Rows - late) : 0));
      });
    });
    if (!ok || !stopped) return false;
    writer = nullptr;
    if (!onShard<bool>(frame->shard(), [this](auto done) {
      frame->read(&schema, 0, Rows * Turns, [this](Offset rank, ZuDateTime, const void *p) {
	using namespace ZfFieldTC;
	if (schema.fields[0]->get.get<DateTime>(p, 0) != ZuDateTime{rank + 1}) ++mismatches;
	for (unsigned i = 1; i < width; ++i)
	  if (schema.fields[i]->get.get<Int64>(p, i) != rank + i - 1) ++mismatches;
      }, [this, done](const DFReaderContext &ctx) {
	done(!ctx.error.type() && ctx.outRows == Rows * Turns && !mismatches);
      });
    })) return false;
    uint64_t total = 0;
    for (auto ns : samples) total += ns;
    ZuSort(samples, Turns);
    ZuSort(turns, Turns);
    auto &counts = probes.counts;
    auto bytes = Rows * (sizeof(ZuDateTime) + (width - 1) * sizeof(int64_t));
    if (tuple) bytes += source.size;
    log_("writer ", path == Tuple ? "tuple" : path == Direct ? "direct" : "columns",
      " fields=", width, " late=", late, " follow=", follow,
      " ns/row=", total/(Turns * Rows), " p99_submit_ns=", samples[98],
      " p99_turn_ns=", turns[98], " source_bytes=", bytes,
      " setter_copies=", copies, " bindings=", counts.bindings, " getters=", counts.getters);
    if (counts.bindings != width) return false;
    if (path != Columns) return counts.getters == width * Turns * Rows;
    return !counts.getters && counts.refreshes == width * Turns &&
      (late || (counts.appendCalls == width * Turns &&
	counts.appendValues == width * Turns * Rows));
  }
};

static bool writerBench()
{
  unsigned sequence = 0;
  for (unsigned width : {2U, 16U})
    for (bool late : {false, true})
      for (bool follow : {false, true})
	for (unsigned path = 0; path <= WriterBench::Columns; ++path) {
	  WriterBench bench{width, path, late, follow};
	  if (!bench.run(++sequence)) return false;
	}
  return true;
}
#endif

struct Measurements {
  bool		flag;
  uint8_t	byte;
  uint128_t	high;
  uint128_t	low;
};
ZfStruct(, Measurements,
  (flag,	(Series),	Bool),
  (byte,	(Series),	UInt8),
  (high,	(Series),	UInt128),
  (low,		(Series),	UInt128));

struct Clocks {
  ZuDateTime	required;
  ZuDateTime	optional;
  ZuDateTime	stamp;
};
ZfStruct(, Clocks,
  (required,	(Series),		DateTime),
  (optional,	(Series, Opt),		DateTime),
  (stamp,	(Series, Index),	DateTime));

static WriterRef acquire(
  const FrameRef &frame, const ZfVBatch &layout,
  ZuSpan<const WriteSeries> bindings)
{
  WriterRef writer;
  onShard<bool>(frame->shard(), [
    &frame, &layout, bindings, &writer
  ](auto done) {
    auto ready = [&writer, done](WriterRef handle) { writer = ZuMv(handle); done(true); };
    auto error = [&writer, done](Event e) {
      ZiLogEvent(ZuMv(e));
      if (!writer) done(false);
    };
    if (!frame->write(layout, bindings, ready, error)) done(false);
  });
  return writer;
}

static bool conversions()
{
  auto frame = open<Measurements>({"bulk", "measurements"}, {1, 0, 0});
  if (!frame) return false;
  ZfVBatch input, output;
  input.rows = 256;
  auto bytes = zdftest::column<uint8_t>(input, 256);
  auto wide = zdftest::column<uint128_t>(input, 256);
  for (unsigned i = 0; i < 256; ++i) {
    bytes[i] = i;
    wide[i] = i + 1;
  }
  wide[5] = uint128_t(1)<<127;
  wide[6] = ZuCmp<uint128_t>::null();
  constexpr WriteSeries bindings[]{{0, 0}, {1, 0}, {2, 1}, {3, 1, ConvMode::Null}};
  auto writer = acquire(frame, input, bindings);
  if (!writer) return false;
  auto check = [](const DFWriteContext &ctx, Offset n) {
    return !ctx.error.type() && ctx.outRows == n && ctx.clamped == 1 &&
      ctx.nulled == 1 && !ctx.rounded && !ctx.zeroed;
  };
  bool success = onShard<bool>(frame->shard(), [&input, writer, check](auto done) {
    if (!writer->write(0, &input, 0, 8, [check, done](const DFWriteContext &ctx) {
      done(check(ctx, 8));
    })) done(false);
  });
  if (success) success = onShard<bool>(frame->shard(), [&input, writer](auto done) {
    if (!writer->write(0, &input, 0, 256, [done](const DFWriteContext &ctx) {
      done(!ctx.error.type() && ctx.outRows == 256 && !ctx.clamped && !ctx.nulled);
    })) done(false);
  });
  if (success) success = onShard<bool>(frame->shard(), [&input, writer, check](auto done) {
    if (!writer->insertAt(0, &input, 5, [check, done](const DFWriteContext &ctx) {
      done(check(ctx, 1));
    })) done(false);
  });
  if (!onShard<bool>(frame->shard(), [writer](auto done) {
    writer->stop([writer, done] {
      done(writer->rowsSubmitted() == 257 && writer->rowsCompleted() == 257);
    });
  }) || !success) return false;
  auto flag = zdftest::column<uint8_t>(output, 257);
  auto byte = zdftest::column<uint8_t>(output, 257);
  auto high = zdftest::column<int128_t>(output, 257);
  auto low = zdftest::column<int128_t>(output, 257);
  if (!onShard<bool>(frame->shard(), [&frame, &output](auto done) {
    frame->read(0, &output, [done](const DFReaderContext &ctx) {
      done(!ctx.error.type() && ctx.outRows == 257);
    });
  })) return false;
  for (unsigned i = 0; i < 257; ++i) {
    unsigned j = i ? i - 1 : 5;
    if (byte[i] != j || flag[i] != (j == 255 ? 255 : !!j)) return false;
    if (high[i] != (j == 5 ? ZuCmp<int128_t>::maximum() :
	j == 6 ? ZuCmp<int128_t>::null() : int128_t(j + 1)) ||
	low[i] != (j == 5 || j == 6 ? ZuCmp<int128_t>::null() : int128_t(j + 1)))
      return false;
  }
  return true;
}

static bool epochs(ConvMode::T mode)
{
  FrameKey key{"bulk", mode == ConvMode::Null ? "null" : "clamp"};
  auto frame = open<Clocks>(key, {1, 0, 0}, OpenMode::CreateIfMissing, ZuDateTime{0});
  if (!frame) return false;
  const ZuDateTime times[]{
    {-1, 999999999}, {0}, {int64_t(9223372036), 854775807}, {int64_t(9223372036), 854775808}};
  ZfVBatch input, output;
  input.rows = 5;
  auto required = zdftest::column<ZuDateTime>(input, 5);
  auto optional = zdftest::column<ZuDateTime>(input, 5);
  for (unsigned i = 0; i < 4; ++i) required[i] = optional[i] = times[i];
  required[4] = times[2];
  optional[4] = ZuDateTime{};
  WriteSeries bindings[]{{0, 0, mode}, {1, 1, mode}, {2, 0, mode}};
  auto writer = acquire(frame, input, bindings);
  if (!writer) return false;
  bool null = mode == ConvMode::Null;
  if (!onShard<bool>(frame->shard(), [&input, writer, null](auto done) {
    if (!writer->write(0, &input, 0, 5, [writer, done, null](const DFWriteContext &ctx) {
      bool ok = !ctx.error.type() && ctx.outRows == 5 && ctx.clamped == (null ? 4 : 6) &&
	ctx.nulled == (null ? 2 : 0);
      writer->stop([done, ok] { done(ok); });
    })) done(false);
  })) return false;
  auto a = zdftest::column<ZuDateTime>(output, 5);
  auto b = zdftest::column<ZuDateTime>(output, 5);
  auto c = zdftest::column<ZuDateTime>(output, 5);
  if (!onShard<bool>(frame->shard(), [&frame, &output](auto done) {
    frame->read(0, &output, [done](const DFReaderContext &ctx) {
      done(!ctx.error.type() && ctx.outRows == 5);
    });
  })) return false;
  for (unsigned i = 0; i < 5; ++i) {
    auto expected = times[i < 2 ? 1 : 2];
    if (a[i] != expected || c[i] != expected ||
	(i == 4 || (null && (!i || i == 3)) ? !!*b[i] : b[i] != expected)) return false;
  }
  return true;
}

static void bulk()
{
  ZuTestScope(bulk);
  ZuCheck(conversions());
  ZuCheck(epochs(ConvMode::Clamp));
  ZuCheck(epochs(ConvMode::Null));
  {
    SeriesIOContext counts{1, 2, 3, 4};
    counts += SeriesIOContext{4, 3, 2, 1};
    DFIOContext io;
    io.inRows = 7;
    io.outRows = 6;
    io.error = ZeException{};
    io += counts;
    ZuCheck(io.rounded == 5 && io.clamped == 5 && io.nulled == 5 && io.zeroed == 5);
    ZuCheck(io.inRows == 7 && io.outRows == 6 && io.error.is<ZeException>());
  }
#ifdef Zdf_TEST
  ZuCheck(writeOrder());
  if (getenv("ZDF_WRITE_BENCH")) ZuCheck(writerBench());
#endif
  unsigned sequence = 0;
  auto create = [&sequence] {
    FrameKey key{"bulk", {}};
    key.name << "split" << ZuBoxed(++sequence);
    return open<Sample>(key, {1, 0, 0}, OpenMode::CreateIfMissing, ZuDateTime{0});
  };
  for (unsigned reason = 0; reason < 6; ++reason) {
    Run run{create()};
    ZuCheck(run.frame && run.rejects());
    ZuCheck(run.acquire());
    if (!run.writer) return;
    ZuCheck(run.reject(reason));
    ZuCheck(run.stop(0));
    ZuCheck(run.errors == 5);
  }
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.send(0, 3));
    ZuCheck(run.explicitRank());
    ZuCheck(run.send(4, 2));
    ZuCheck(run.stop(6));
    ZuCheck(!run.errors && run.verify(6));
  }
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.overlap());
    ZuCheck(run.stop(40));
    ZuCheck(!run.errors && run.verify(40));
  }
  for (Offset rank : {3, 4}) {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.send(0, 3));
    ZuCheck(run.invalidRank(rank));
    ZuCheck(run.stop(3));
  }
#ifdef Zdf_TEST
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.send(0, 1));
    ZuCheck(run.unsaved());
    ZuCheck(run.errors == 1);
  }
#endif
  for (unsigned split = 0; split <= 39; ++split) {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.send(0, split));
    ZuCheck(run.send(split, 39 - split));
    ZuCheck(run.stop(39));
    ZuCheck(!run.errors && run.verify(39));
#ifdef Zdf_TEST
    if (split == 32) {
      ZuCheck(run.probes.counts.bindings == 3);
      ZuCheck(!run.probes.counts.getters);
    }
#endif
  }
#ifdef Zdf_TEST
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.interrupt());
    ZuCheck(run.errors == 1);
    onShard<bool>(run.frame->shard(), [&run](auto done) {
      run.writer->stop([done] { testState() = nullptr; done(true); });
    });
  }
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.send(0, 39));
    ZuCheck(run.send(0, 39));
    ZuCheck(run.send(2, 7));
    ZuCheck(run.stop(39));
    ZuCheck(run.verify(39));
  }
#endif
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfWriteSeriesTest");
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

    db = new zdftest::SagaDB();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    auto limits = Zdf::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *) {
	ready = 1;
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	store->close();
	ZiLOG(Info, "ZdfWriteSeriesTest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db, limits, Zi::Path{ZuCSpan{getenv("ZDF_LIBDIR")}});
    Zdb_::SagaDefs defs;
    Zdf::Store::addSagas(defs);
    db->sagas(ZuMv(defs));


    if (!mx->start()) throw ZeEXCEPT(Fatal, "ZdfWriteSeriesTest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "ZdfWriteSeriesTest", "database start failed");
    waitFor(ready);

    if (!interrupted) {
      store->run(0, []() {
        store->open([](bool ok) {
	  opened = ok;
	  finish();
        });
      });
      waitFor(finished);
      if (opened) ZuTestCall(bulk);
    }

    db->stop(); // closes all tables

    store->final();
    db->final();

    ZiLOG(Debug, "ZdfWriteSeriesTest", (ZeString{} << '\n' << Ztc::hashCSV()));

    lifecycleOK = true;
  } catch (ZeException &e) {
    ZiLogEvent(ZuMv(e));
  } catch (const ZeError &e) {
    ZiLOG(Fatal, "ZdfWriteSeriesTest", e.message());
  } catch (...) {
    ZiLOG(Fatal, "ZdfWriteSeriesTest", "unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  if (interrupted) ZiLOG(Info, "ZdfWriteSeriesTest", "SIGINT");

  ZuCHECK(!interrupted && lifecycleOK && opened, "Zdf store lifecycle");
  ZiLog::stop();
  return 0;
}

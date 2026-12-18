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
#include "ZiTest.hh"

// database
ZmRef<Zdb> db;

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
    store->run(shard, [start = ZuMv(start), done = ZmFn<void(T)>{ZuMv(done)}]() mutable {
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
struct Batch {
  Input<int64_t>	id;
  Input<uint8_t>	flag;
  Input<ZuDateTime>	stamp;

  Batch() = default;
  Batch(unsigned first, unsigned count) {
    for (unsigned i = first; i < first + count; ++i) {
      id.push(i + 1);
      flag.push(i & 1 ? 255 : 0);
      stamp.push(time(i));
    }
  }
  static ZuDateTime time(unsigned i) {
    return ZuDateTime{i == 2 || i >= 5 ? 20 : 10};
  }
};
ZfStruct(, Batch,
  (id,		(Mutable),	Int64Vec),
  (flag,	(Mutable),	UInt8Vec),
  (stamp,	(Mutable),	DateTimeVec));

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
      auto schema = ZfSchema<Batch>::instance();
      auto ready = [](WriterRef w) { w->stop(); };
      auto error = [this](Event) { ++errors; };
      done(frame->write(schema, duplicate, ready, error) &&
	frame->write(schema, wrong, ready, error) &&
	frame->write(schema, {wrong, 2}, ready, error) && errors == 3 && !frame->count());
    });
  }

  bool coverage() {
    Batch batch{0, 6};
    batch.flag.length(5);
    return onShard<bool>(frame->shard(), [this, &batch](auto done) {
      if (!writer->submit(&batch, 0, 6, [this, done](const DFWriteContext &ctx) {
	done(ctx.error.type() && ctx.series == 2 && ctx.inRows == 6 && !ctx.outRows &&
	  !ctx.partial && ctx.retryable && !writer->rowsSubmitted() && !frame->count());
      })) done(false);
    });
  }

  bool overlap() {
    Batch batch{0, 39}, next{39, 1};
    bool rejected = false;
    return onShard<bool>(frame->shard(), [this, &batch, &next, &rejected](auto done) {
      if (!writer->submit(&batch, 0, 39, [
	this, &batch, &next, &rejected, done
      ](const DFWriteContext &ctx) {
	batch.id.null();
	batch.stamp.null();
	batch.flag.null();
	if (!rejected || ctx.error.type() || ctx.inRows != 39 || ctx.outRows != 39 ||
	    !writer->submit(&next, 0, 1, [done](const DFWriteContext &suffix) {
	      done(!suffix.error.type() && suffix.inRows == 1 && suffix.outRows == 1);
	    })) done(false);
      })) { done(false); return; }
      auto progress = writer->context().outRows;
      rejected = !writer->submit(&next, 0, 1, [](const DFWriteContext &) {}) &&
	writer->context().inRows == 39 && writer->context().outRows == progress;
    });
  }

#ifdef Zdf_TEST
  bool interrupt(DFWriteContext &snapshot) {
    Batch batch{0, 6};
    return onShard<bool>(frame->shard(), [this, &batch, &snapshot](auto done) {
      probes.failWrite = 1;
      probes.skipWrites = 1;
      if (!writer->submit(&batch, 1, 2, [this, &snapshot, done](const DFWriteContext &ctx) {
	snapshot = ctx;
	done(ctx.retryable && ctx.partial && ctx.retryOffset == 2 && ctx.outRows == 1 &&
	  ctx.rank == 1 && ctx.preRows == 1 && ctx.series == 1 && writer->rowsSubmitted() == 2);
      })) done(false);
    });
  }

  bool finishRow() {
    Batch batch{2, 1};
    return onShard<bool>(frame->shard(), [this, &batch](auto done) {
      if (!writer->retry(&batch, 0, 1, [this, done](const DFWriteContext &ctx) {
	done(!ctx.error.type() && ctx.inRows == 2 && ctx.outRows == 2 && frame->count() == 2);
      })) done(false);
    });
  }
#endif

  bool unordered(DFWriteContext &snapshot, bool retry) {
    Batch late{3, 1};
    return onShard<bool>(frame->shard(), [this, &late, &snapshot, retry](auto done) {
      auto rejected = [this, &snapshot, done](const DFWriteContext &ctx) {
	snapshot = ctx;
	done(ctx.error.type() && !ctx.partial && ctx.retryable && !ctx.outRows &&
	  ctx.rank == 3 && ctx.preRows == 3 && frame->count() == 3);
      };
      if (!(retry ? writer->retry(&late, 0, 1, rejected) :
	    writer->insertAt(3, &late, 0, rejected))) done(false);
    });
  }

  struct Retries {
    Batch		empty;
    DFWriter		*handle;
    unsigned		attempts = 0;
    bool		yielded = false;
    ZmFn<void(bool)>	done;

    void complete(const DFWriteContext &ctx) {
      if (!ctx.error.type() || !ctx.retryable || ctx.outRows) { done(false); return; }
      if (++attempts == 100) { done(yielded); return; }
      if (!handle->retry(&empty, 0, 1, {this, [](Retries *self, const DFWriteContext &r) {
	self->complete(r);
      }})) done(false);
    }
  };

  bool inlineErrors() {
    Retries retries{{}, writer.ptr()};
    return onShard<bool>(frame->shard(), [this, &retries](auto done) {
      retries.done = done;
      frame->run([&retries] { retries.yielded = true; });
      if (!writer->submit(&retries.empty, 0, 1, [&retries](const DFWriteContext &ctx) {
	retries.complete(ctx);
      })) done(false);
    });
  }

#ifdef Zdf_TEST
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

  bool acquire(const DFWriteContext *saved = nullptr) {
    return onShard<bool>(frame->shard(), [this, saved](auto done) {
#ifdef Zdf_TEST
      testState() = &probes;
#endif
      auto schema = ZfSchema<Batch>::instance();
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
      bool admitted = saved ?
	frame->recover(schema, bindings, *saved, ready, error) :
	frame->write(schema, bindings, ready, error);
      if (!admitted) done(false);
    });
  }

  bool send(unsigned first, unsigned count, SeriesIndex fault = NoSeries, bool retry = false) {
    Batch batch{first, count};
    return onShard<bool>(frame->shard(), [this, &batch, count, fault, retry](auto done) {
#ifdef Zdf_TEST
      probes.failWrite = fault;
#endif
      auto complete = [this, done, fault, count](const DFWriteContext &ctx) {
	bool ok = &ctx == &writer->context() && ctx.inRows == count &&
	  !ctx.overflows && !ctx.underflows && !ctx.roundings;
	if (fault == NoSeries)
	  ok = ok && !ctx.error.type() && ctx.outRows == count && !ctx.retryable;
	else
	  ok = ok && ctx.error.type() && ctx.retryable && ctx.series == fault &&
	    !ctx.outRows && !ctx.retryOffset && !ctx.rank &&
	    ctx.preRows == (count == 3 ? 3 : 0) && ctx.partial == bool(fault);
	done(ok);
      };
      if (!(retry ? writer->retry(&batch, 0, count, complete) :
	    writer->submit(&batch, 0, count, complete))) done(false);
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
  Input<int64_t>	values;
  ZuDateTime		stamps[Rows];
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
    for (unsigned i = 0; i < width; ++i) {
      FrameString name;
      name << "field" << ZuBoxed(i);
      auto code = i ? Int64 : DateTime;
      auto props = ZfVFieldProp::Series();
      if (!i) props |= ZfVFieldProp::Index();
      if (!schema.addField(schema.addType(code), name, props)) return false;
      if (path == Columns) code = i ? Int64Vec : DateTimeVec;
      auto f = source.addField(source.addType(code), name, path == Columns ? 0 : props);
      if (!f) return false;
      if (path != Tuple) {
	f->writable = false;
	f->set = {};
	auto &get = f->get.get_;
	if (path == Columns) {
	  if (i) get.int64Vec = [](const void *p, unsigned slot, bool) {
	    auto &first = input(p).values.data()[(slot - 1) * Rows];
	    return ZfStruct_::Int64Vec{first, Rows, [](const void *v, uint64_t i) {
	      return static_cast<const int64_t *>(v)[i];
	    }};
	  };
	  else get.dateTimeVec = [](const void *p, unsigned, bool) {
	    return ZfStruct_::DateTimeVec{input(p).stamps};
	  };
	} else {
	  if (i) get.int64 = [](const void *p, unsigned slot) {
	    return input(p).values[(slot - 1) * Rows + input(p).row];
	  };
	  else get.dateTime = [](const void *p, unsigned) {
	    return input(p).stamps[input(p).row];
	  };
	}
      }
      bindings.push(WriteSeries{i, i});
    }
    schema.finish();
    source.finish();
    if (path == Tuple) tuple = static_cast<ZfVTuple *>(source.alloc());
    values.length((width - 1) * Rows);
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
      bool admitted = path == Columns ? frame->write(&source, bindings, ready, error) :
	frame->write(&source, ready, error);
      if (!admitted) done(false);
    });
  }

  const void *prepare() {
    if (path == Direct) return this;
    source.fields[0]->set.set<ZfFieldTC::DateTime>(tuple.ptr(), 0, stamps[row]);
    for (unsigned i = 1; i < width; ++i)
      source.fields[i]->set.set<ZfFieldTC::Int64>(
	tuple.ptr(), i, values[(i - 1) * Rows + row]);
    copies += width;
    return tuple.ptr();
  }

  bool turn(unsigned n) {
    for (unsigned i = 0; i < Rows; ++i) {
      auto rank = n * Rows + (late && i >= Rows - 2 ? i ^ 1 : i);
      stamps[i] = ZuDateTime{rank + 1};
      for (unsigned j = 0; j < width - 1; ++j) values[j * Rows + i] = rank + j;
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
      if (!writer->submit(this, 0, Rows, [end](const DFWriteContext &ctx) {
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
    auto bytes = sizeof(stamps) + values.size() * sizeof(int64_t);
    if (tuple) bytes += source.size;
    log_("writer ", path == Tuple ? "tuple" : path == Direct ? "direct" : "columns",
      " fields=", width, " late=", late, " follow=", follow,
      " ns/row=", total/(Turns * Rows), " p99_submit_ns=", samples[98],
      " p99_turn_ns=", turns[98], " source_bytes=", bytes,
      " source_allocations=", 1 + (path == Tuple),
      " setter_copies=", copies, " bindings=", counts.bindings, " getters=", counts.getters);
    return counts.bindings == width && counts.getters == width * Turns *
      (path == Columns ? 1 : Rows);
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

static void bulk()
{
  ZuTestScope(bulk);
#ifdef Zdf_TEST
  if (getenv("ZDF_WRITE_BENCH")) ZuCheck(writerBench());
#endif
  unsigned sequence = 0;
  auto create = [&sequence] {
    FrameKey key{"bulk", {}};
    key.name << "split" << ZuBoxed(++sequence);
    return open<Sample>(key, {1, 0, 0}, OpenMode::CreateIfMissing, ZuDateTime{0});
  };
  {
    Run run{create()};
    ZuCheck(run.frame && run.rejects());
    ZuCheck(run.acquire());
    if (!run.writer) return;
    ZuCheck(run.coverage());
    ZuCheck(run.send(0, 6, NoSeries, true));
    ZuCheck(run.stop(6));
    ZuCheck(run.errors == 4 && run.verify(6));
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
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.inlineErrors());
    ZuCheck(run.errors == 100 && run.stop(0));
  }
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    ZuCheck(run.send(0, 3));
    DFWriteContext snapshot;
    ZuCheck(run.unordered(snapshot, false));
    ZuCheck(run.stop(3));
    ZuCheck(run.acquire(&snapshot));
    if (!run.writer) return;
    ZuCheck(run.unordered(snapshot, true));
    ZuCheck(run.stop(0));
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
      ZuCheck(run.probes.counts.getters == 6);
    }
#endif
  }
#ifdef Zdf_TEST
  {
    Run run{create()};
    ZuCheck(run.frame && run.acquire());
    if (!run.writer) return;
    DFWriteContext saved;
    ZuCheck(run.interrupt(saved));
    ZuCheck(run.finishRow());
    ZuCheck(run.stop(2));
    auto invalid = saved;
    invalid.rank = invalid.preRows = 0;
    ZuCheck(!run.acquire(&invalid));
    ZuCheck(run.acquire(&saved));
    if (!run.writer) return;
    ZuCheck(run.send(2, 1, NoSeries, true));
    ZuCheck(run.stop(1));
    ZuCheck(onShard<bool>(run.frame->shard(), [&run](auto done) {
      done(run.frame->count() == 2);
    }));
  }
  for (unsigned prefix : {0U, 3U}) {
    for (unsigned field = 0; field < 3; ++field) {
      Run run{create()};
      ZuCheck(run.frame && run.acquire());
      if (!run.writer) return;
      if (prefix) ZuCheck(run.send(0, prefix));
      ZuCheck(run.send(prefix, 6 - prefix, field));
      ZuCheck(run.send(prefix, 6 - prefix, field, true));
      ZuCheck(run.errors == 2);
      ZuCheck(run.send(prefix, 6 - prefix, NoSeries, true));
      ZuCheck(run.stop(6));
      ZuCheck(run.verify(6));
    }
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

    db = new Zdb();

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

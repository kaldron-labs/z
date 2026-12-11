# Zdf

`Zdf` is a real-time columnar time-series datastore layered on `Zdb`. It
stores each column as an append-only series of compressed blocks, indexes
block metadata in memory, and loads block payloads through the `Zdb` row
cache. Readers can scan a column's history and continue receiving new values
after a separate caught-up signal.

Applications can open series directly or use a typed dataframe to group
related columns. Appending an object through the dataframe writes each field
marked `Series` to its own column. Applications can read columns
independently or select fields together in a row-aligned projection.

## Features

- Typed dataframes generated from `ZfStruct` metadata.
- Standalone fixed-point, integer, floating-point, and time series.
- Append-only writers with one active writer per series.
- Asynchronous historical reads, forward and reverse repositioning, and live
  tailing without changing reader objects.
- Offset seeks and lower-bound value searches for monotonically increasing
  series.
- Byte-aligned signed integer compression with run-length encoding, plus
  optional delta and delta-of-delta transforms.
- Chimp compression for IEEE-754 `double` values.
- 4 KiB compressed data blocks containing at most 4096 values.
- A sparse in-memory block index with interpolation search.
- Asynchronous block persistence and on-demand block loading through `Zdb`.
- Cache pinning while blocks are being read or written, using the Zdb cache
  for persisted block payloads.
- Logical prefix purging for archival/retention workflows.
- Rolling count, total, mean, population variance, and population standard
  deviation; `StatsTree` adds minimum, maximum, median, rank, and duplicate-
  aware order statistics.

## Public headers

Most applications need:

```c++
#include <zof/ZdfStore.hh>
```

`ZdfStore.hh` includes the dataframe, series, compression, schema, and basic
type APIs. Include `ZdfStats.hh` separately for rolling statistics.

The principal types are:

- `Zdf::Store`: owns the five `Zdb` tables and maps logical shards to
  `ZiMultiplex` threads.
- `Zdf::DataFrame<O, TimeIndex>`: typed collection of the `Series` fields in
  reflected object `O`.
- `Zdf::Series<Decoder>` and `Zdf::TimeSeries`: independently openable series.
- `Zdf::Writer<Decoder>`: one append session for one series.
- `Zdf::Reader<Decoder>` and `Reader::Ctrl`: asynchronous read stream and its
  callback control interface.
- `Zdf::Stats` and `Zdf::StatsTree`: rolling statistical accumulators.

## Dataframe schema

Mark every persisted column with the `ZuFieldProp::Series` property in its
`ZfStruct` declaration. Other reflected fields are ignored by `Zdf`. A
usable dataframe needs at least one `Series` field.

```c++
struct Tick {
  uint64_t seqNo;
  ZuTime  time;
  double  price;
  int64_t size;
};

ZfStruct(, Tick,
  (seqNo, (Ctor<0>, Series, Index, Delta),					UInt64),
  (time,   (Ctor<1>, Series, Index, Delta, NDP<9>, Deflt<"2020/01/01"_z>),	Time),
  (price,  (Ctor<2>, Series),							Float),
  (size,   (Ctor<3>, Series, Delta),						Int64));

using TickDF = Zdf::DataFrame<Tick, false>;
```

For a dataframe named `ticks`, these fields are persisted as the independent
series `ticks/seqNo`, `ticks/time`, `ticks/price`, and `ticks/size`. The
combined dataframe name, slash, and field ID must fit in `Zdf::IDSize_` bytes.
There is no persisted dataframe catalog or runtime row schema: reopening a
dataframe requires the same C++ object definition, field IDs, and codec
properties.

### Field and codec mapping

| Reflected field | Stored/read value | Codec properties |
| --- | --- | --- |
| `Int8`..`Int64`, `UInt8`..`UInt64` | signed 64-bit mantissa, exposed as `ZuFixed` | none, `Delta`, or `Delta2` |
| `Fixed` | declared-NDP mantissa, exposed as `ZuFixed` | none, `Delta`, or `Delta2` |
| `Decimal` | converted to a declared-NDP `ZuFixed` | none, `Delta`, or `Delta2` |
| `Float` | `double` | Chimp; do not add `Delta` or `Delta2` |
| `Time` | nanoseconds relative to the series epoch, exposed as `ZuFixed` | delta encoding at `NDP<9>` |

`Delta` compresses the first derivative and `Delta2` the second derivative.
Do not specify both. `Index` documents that a field is intended for ordered
lookup, but ordering is not checked at runtime; `find()` is correct only when
the appended values are monotonically non-decreasing.

Integer codecs are signed internally. In particular, a `UInt64` series must
not contain values greater than `INT64_MAX`, and `ZuFixedNull` is reserved for
the read sentinel. Boolean, string, byte-vector, 128-bit integer, `DateTime`,
UDT, and vector fields are not dataframe series types in the current
implementation.

Fixed-point blocks have one NDP. Starting a new writer with a different NDP
forces a new block. Dataframe writers normalize `Fixed` and `Decimal` fields
to the field's declared `NDP`, avoiding mixed scales within ordinary writes.

## Storage and caching

Call `Zdf::Store::dbCf()` before `Zdb::init()` so that the following tables are
present in the database configuration:

- `zdf.series_fixed`: fixed/integer/time series identity, first value, epoch,
  and logical head block.
- `zdf.series_float`: floating-point series identity, first value, and logical
  head block.
- `zdf.blk_fixed`: fixed-series block offsets, counts, scales, and last values.
- `zdf.blk_float`: floating-series block offsets, counts, and last values.
- `zdf.blk_data`: compressed 4 KiB payloads.

Series open loads block headers into a sparse skip-list index but does not load
all compressed payloads. A reader first checks the `Zdb` row cache, falls
through to the backing store on a miss, and pins the payload until it advances
or stops. Writers pin the active block until its asynchronous insert/update
completes. Cache sizing, cache mode, replication, and backing-store durability
are consequently `Zdb` concerns; `Zdf` does not add a second cache or a second
durability layer. An active partial block is saved when it fills or its writer
stops; wait for the stop callback before treating the final partial block as
durable.

`Store::dbCf()` applies its optional `threads` setting to the containing
`Zdb::DB`. `Store::run()` and `Store::invoke()` dispatch through that DB's
shard API. The shard count is configured once on the DB, and every table in
the DB—including non-Zdf tables—shares the same count and shard-to-thread
mapping. Shard and thread counts must be powers of two, the thread count must
not exceed the shard count, and a DB supports at most 64 shards.

## Store lifecycle

The `Zdb`, `ZiMultiplex`, and `Zdf::Store` objects must outlive every dataframe,
series, reader, writer, and pending callback. The essential initialization
order is:

```c++
ZmRef<Zdb> db = new Zdb;
ZuPtr<ZiMultiplex> mx = new ZiMultiplex{mxParams};
ZuPtr<Zdf::Store> store = new Zdf::Store;

mx->start();

ZdbCf dbCf{cf->resolve("zdb")};
Zdf::Store::dbCf(cf, dbCf);       // inject/configure the five Zdf tables
db->init(ZuMv(dbCf), mx, handler, backingStore);
store->init(db);

db->start();                      // wait for the Zdb up callback
store->run(0, [store = store.ptr()] {
  store->open([store](bool ok) {
    if (!ok) {
      // initialization/recovery failed
      return;
    }
    // The store is ready; open dataframes or standalone series here.
  });
});
```

`Store::open()` recovers the next global series ID from the fixed and float
series tables. Do not open dataframes or series until its callback reports
success.

For shutdown, stop dataframe writers and readers, wait for their stop
callbacks, and release their references before stopping `Zdb`. Then stop the
database, call `store->final()` to release table references, finalize `Zdb`,
and stop the multiplexer. `Store::close()` is declared but is not implemented
at present; do not call it.

## Shards and callbacks

Series state is thread-affined. Methods that inspect or mutate an open series
assert that they are running on its shard. This includes `count()`,
`blkCount()`, `length()`, `seek()`, `find()`, `write()`, and reader/writer stop
operations.

Use the dispatch helpers on the most specific object available:

```c++
df->run([df] {
  auto rows = df->count();
  // dataframe operations are safe here
});

df->invoke([df] {
  // Runs inline if already on the shard, otherwise invokes on it.
});
```

`Store` has corresponding `run(shard, ...)`, `invoke(shard, ...)`, and
`invoked(shard)` methods. `DataFrame` and `Series` expose `run(...)`,
`invoke(...)`, and `invoked()` without a shard argument.

Open, write-acquisition, read, stop, and persistence completion callbacks are
asynchronous continuations. Keep captured objects alive explicitly, avoid
blocking a shard callback, and perform dependent work from the completion
callback rather than assuming it has completed when the initiating method
returns.

## Opening a dataframe

The last `openDF` template argument selects find-only or create-if-missing
behavior:

```c++
// Called after Store::open() succeeded.
store->openDF<Tick, false, true>(
  0, "ticks",
  [](ZmRef<TickDF> df) {
    if (!df) {
      // At least one underlying series could not be opened or created.
      return;
    }
    // Callback runs on dataframe shard 0.
  });
```

- `Create == true` creates missing component series.
- `Create == false` returns a null dataframe if any component series is absent.
- `df->name()` returns the dataframe name and `df->shard()` its logical shard.
- `df->series<Field>()` returns the typed component series.
- `df->count()` returns the first component series' count.

The implementation assumes all component series remain offset-aligned. It
does not validate equal counts when opening a dataframe.

## Writing rows

Acquire a dataframe writer asynchronously, append objects on the dataframe
shard, and stop it when the batch is complete:

```c++
df->write(
  [df](ZmRef<TickDF::Writer> writer) {
    Tick tick{
      .seqNo = 42,
      .time = Zm::now(),
      .price = 101.25,
      .size = 500
    };

    writer->write(tick);

    // Flush every component's active block and wait for persistence.
    df->stopWriting([] {
      // The dataframe has no active writers here.
    });
  },
  [](ZeException error) {
    ZiLogEvent(ZuMv(error));
  });
```

Only one writer may be active for a series. An acquisition that encounters
a busy slot returns `false` synchronously without a callback. An accepted
acquisition returns `true`. Its ready continuation may run inline or after
block loading, and its error callback receives a `ZeException`.
`Writer::write()` returns `false` after failure. The dataframe
`Writer::write()` marks the whole dataframe writer failed if any component
write returns false. Destroying a dataframe writer also stops its component
writers, but an explicit `stopWriting(completion)` is preferable whenever
subsequent work depends on persistence completing.

Rows are not transactional across component series. The fields are appended
sequentially, so a process error or component failure can leave series with
different counts. Applications that require atomic row commits must layer
their own sequence/commit protocol above `Zdf`.

## Reading and aligning columns

Use `series->read(first, span, done)` for a finite read. The shard captures
the available end when the read starts. Keep the typed writable span alive
through completion. The result contains either a `ZeException` or a
`ReadRange` with `filled` values and the next unread offset in `next`.

Use `series->follow(first, receiver)` for replay and live delivery. A
receiver provides `value(ctrl, value)`, `error(ZeException)`, and optionally
`caughtUp()`. Keep the returned reader handle to pause, resume, reposition,
or stop. `Zdf::MaxOffset` starts at the current tail, including an empty
series. The handle is available before the first receiver call. Stop
suppresses later receiver calls, including those from a pending block load.

Dataframe `read<Field...>` and `follow<Field...>` select fields at a common
row offset. `readBy<Index, Field...>` and `followBy<Index, Field...>` start at
the first matching row of a monotonic index. `readTime<Field...>` and `followTime<Field...>` use the primary
time index. A projected follow receives one `value(ctrl, rowOffset, values...)`
call after each completed dataframe append. Independent series subscribers
receive their values when each column is written. For a standalone write,
call the dataframe reader's `notify()` inline to explicitly forward it.

The `seek<Field>(offset, ...)` and `find<Field>(value, ...)` controls also
remain available. Their value callbacks receive the historical end
sentinel, a null fixed-point value or floating-point NaN. A callback can
return false to yield or use `Ctrl::stop()` to detach. `Ctrl::ref()` retains
the reader for a later resume or stop. `seekFwd`, `seekRev`, `findFwd`, and
`findRev` reposition it within the corresponding range. `stop(completion)`
returns the next unread offset and completes after pending loads settle.

See [the examples](example/README.md) for bounded reads, series
subscriptions, and dataframe projections.

## Time series

Every time field in a dataframe shares an inclusive epoch. Its stored
mantissa is the nonnegative nanosecond offset from the epoch. Use
`TimeSeries::timeOffset(when, offset)` for checked conversion and
`TimeSeries::time(offset)` to reconstruct a timestamp. A dataframe may
have zero time fields or one primary time index and additional time
fields. Primary time must be nondecreasing for ordered lookup, including
across writer sessions. Secondary timestamps may go backward or repeat.

To create a historical frame, call
`openDF<O, TimeIndex, true>(shard, name, epoch, ready)`. An explicit Unix
epoch is valid. With no explicit epoch, a new time-indexed frame uses the
earliest effective time field default, with `Zdf::DefltEpoch()` for
unspecified defaults. Reopening recovers the persisted epoch before
creating missing time fields. An append-open with inconsistent persisted
epochs fails before creating columns.

`DataFrame<O, true>` prepends the synthetic primary `_time` field. Its
writer uses the ingestion clock for `write(row)` and the supplied
timestamp for `write(row, eventTime)`. Declared time fields take their
values from the row in either form.

## Standalone series

Applications that do not need reflected dataframes can open codecs directly:

```c++
using RawSeries = Zdf::Series<Zdf::Decoder>;
using DeltaSeries = Zdf::Series<Zdf::DeltaDecoder<>>;
using Delta2Series =
  Zdf::Series<Zdf::DeltaDecoder<Zdf::DeltaDecoder<>>>;
using FloatSeries = Zdf::Series<Zdf::FloatDecoder>;

store->openSeries<Zdf::DeltaDecoder<>, true>(
  shard, "orders/seqNo",
  [](ZmRef<DeltaSeries> series) {
    series->write(
      [](ZmRef<DeltaSeries::Writer> writer) {
        writer->write(100);
        writer->write(101);
        writer->stop([] {
          // Active block has been saved.
        });
      },
      [](ZeException error) {
        ZiLogEvent(ZuMv(error));
      },
      0);                         // NDP for all fixed codecs
  });
```

Use `openTimeSeries<Create>(shard, name, epoch, callback)` for an independently
named `TimeSeries`. The `Create` behavior is the same as for dataframes.

Useful series inspection methods, all shard-affined, are `head()`,
`blkCount()`, `count()`, `lastBlk()`, and `length()`. `length()` is a mild
overestimate of compressed bytes: it assumes every block except the active
last block occupies the full 4 KiB.

## Retention and purge

`Reader::Ctrl::purge()` advances the series' logical head toward the reader's
current block. Purging is coarse-grained: the target is rounded down to an
in-memory index-block boundary of 512 compressed blocks, and the active last
block is retained. The series record is updated with the new head and the
preceding value needed by ordered block search.

This operation makes the prefix inaccessible through the open series index;
it does **not** delete old `zdf.blk_*` or `zdf.blk_data` rows from the backing
database. Physical archival/deletion and its coordination with replicas are
an application or backing-store maintenance responsibility.

## Rolling statistics

`Stats` supports efficient add/remove windows without retaining samples:

```c++
Zdf::Stats stats;
stats.add(value);
stats.del(expired);

auto n = stats.count();
auto total = stats.total();
auto mean = stats.mean();
auto variance = stats.var();
auto deviation = stats.std();
```

Variance and standard deviation use the population formula. Empty `Stats`
returns zero for mean, variance, and standard deviation.

`StatsTree` additionally retains values in a duplicate-aware GNU PBDS order-
statistics tree:

```c++
Zdf::StatsTree<> stats;
stats.add(value);
stats.del(expired);

auto lo = stats.minimum();
auto hi = stats.maximum();
auto median = stats.median();
auto p95 = stats.rank(.95);       // floor(.95 * count), 0 <= rank < 1
```

Empty tree extrema/ranks return `NaN`. For an even count, `median()` returns
the upper middle element rather than the average of the two middle elements.
Use `StatsTree<StatsTreeHeapID<"App.Window">>` to customize the Z heap ID.

## Current constraints

- Dataframe fields are independent series, not an atomic row store.
- A dataframe must contain at least one reflected `Series` field.
- Series are append-only; there is no point update, truncation, or dataframe
  deletion API.
- One writer is allowed per series; readers may be historical or live.
- Value search requires monotonic non-decreasing data and is not validated.
- Unsigned integer values must fit in signed 64 bits; `ZuFixedNull` is
  reserved.
- Purge is logical and coarse-grained, not physical database reclamation.
- Schema/codec changes are not versioned or migrated automatically.
- `Store::close()` is not implemented; use orderly reader/writer shutdown,
  `Zdb` stop, and `Store::final()`.

## Source map

- `src/Zdf.hh`: reflected field selection, codec mapping, dataframe, and
  dataframe writer.
- `src/ZdfSeries.hh`: block index, series, asynchronous reader/writer state
  machines, live delivery, and purge.
- `src/ZdfCompress.hh`: integer/RLE/delta and floating-point codecs.
- `src/ZdfBlk.hh`: compact in-memory block header and payload access.
- `src/ZdfSchema.hh` and `src/fbs/`: persisted `Zdb` table records.
- `src/ZdfStore.hh` / `src/ZdfStore.cc`: table injection, lifecycle, shard
  dispatch, and series/dataframe open.
- `src/ZdfStats.hh` / `src/ZdfStatsTree.hh`: rolling and order statistics.

## Building and testing

Configure Zdf in a separate build directory. The suite target also builds
the libraries and generated headers the tests need.

```sh
ZBUILD=../z-dataframe-build
./zconfig.sh --components df --test-modules zdf --build-dir "$ZBUILD"
cmake --build "$ZBUILD" --target zdf-unit-tests
ctest --test-dir "$ZBUILD" -L '^zdf-unit$' --no-tests=error --output-on-failure
```

The unit binaries cover codecs, statistics, store lifecycle, standalone
series, dataframe writes, offset/value searches, and the in-memory `Zdb`
backend.

`ZdfFloatTest` covers floating-point searches, rolling statistics, and live
tailing. Store-backed tests use the built-in memory store by default. Set both
`ZDB_MODULE` and `ZDB_CONNECT` to check a persistent backend. Use a
disposable database because these tests write fixture data.

```sh
ZDB_MODULE=/path/to/libZdbPQ.so \
ZDB_CONNECT='host=/tmp dbname=test' \
ctest --test-dir "$ZBUILD" -L '^zdf-unit$' --no-tests=error --output-on-failure
```

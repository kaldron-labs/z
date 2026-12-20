# Zdf

`Zdf` is a low-latency, real-time embedded time-series database built on
[`Zdb`](../zdb/README.md). A dataframe is a collection of named series
aligned by logical offset. Each series contains values of one type.
A tuple combines values at the same offset. In a tick dataframe,
`time[i]`, `price[i]`, `size[i]` and `venue[i]` form one tuple.

Applications submit and read tuples as native C++ objects described by a
`ZfVSchema` or as runtime `ZfVTuple` objects. Each field marked `Series`
maps to a series. A projection selects a subset of fields. Applications
can also open an individual series to write and read one value at a time.

Zdf stores series values in compressed blocks, indexes block metadata in
memory and loads block payloads through the Zdb row cache. Readers can
scan history and continue receiving live values after a caught-up signal.

## Features

- Dataframe reads and writes for native C++ objects and runtime tuples.
- Bound column writes with source-ordered inserts and positional replay.
- Standalone `int128_t`, `ZuDecimal` and `double` series, plus `TimeSeries` for timestamps.
- Dictionary-compressed symbols and direct text and binary series.
- Optional per-value LZ4, Snappy or Zstandard compression for standalone
  direct series.
- One active writer per series for appends and positional inserts.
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

- `Zdf::Store` owns the eight `Zdb` tables and maps logical shards to
  `ZiMultiplex` threads.
- `Zdf::DataFrame` holds the ordered series and stored schema for a dataframe.
  Each reader and writer maps the fields of its own schema to those series.
- `Zdf::Series<Decoder>` and `Zdf::TimeSeries`: independently openable series.
- `Zdf::StringSeries` exposes symbols as borrowed `ZuCSpan` labels.
- `Zdf::StrSeries` and `Zdf::ByteSeries` expose direct values as
  borrowed `ZuCSpan` and `ZuBSpan` values.
- `Zdf::Writer<Decoder>`: one append session for one series.
- `Zdf::Reader<Decoder>` and `Reader::Ctrl`: asynchronous read stream and its
  callback control interface.
- `Zdf::Stats` and `Zdf::StatsTree`: rolling statistical accumulators.

## Dataframe schema

Mark each persisted series field with the `ZuFieldProp::Series` property in its
`ZfStruct` declaration. A dataframe needs at least one `Series` field.
Other fields can hold a frame ID or constants.

```c++
using namespace ZuFieldProp;

struct Tick {
  uint64_t	seqNo;
  ZuDateTime	time;
  double	price;
  int64_t	size;
  ZuCSpan	venue;
  ZuCSpan	message;
  ZuBSpan	attachment;
};

ZfStruct(, Tick,
  (seqNo,	(Ctor<0>, Series, Index, Delta),			UInt64),
  (time,	(Ctor<1>, Series, Index, Delta, Deflt<"2020/01/01"_z>),	DateTime),
  (price,	(Ctor<2>, Series),					Float),
  (size,	(Ctor<3>, Series, Delta),				Int64),
  (venue,	(Ctor<4>, Series, Keys<1>),				String),
  (message,	(Ctor<5>, Series),					String),
  (attachment,	(Ctor<6>, Series),					Bytes));
```

The catalog stores the schema JSON, full version, epoch and logical starting
offset of every series. Component names come from the namespace, name and
zero-based position. The same key and shard mapping apply across versions.

### Field and codec mapping

| Reflected field | Stored/read value | Base decoder | Predictors |
| --- | --- | --- | --- |
| `Int8` through `Int128`, `UInt8` through `UInt128` | `int128_t` | `IntDecoder` | plain, `Delta`, `Delta2` |
| `Decimal` | `ZuDecimal` | `DecimalDecoder` | plain, `Delta`, `Delta2` |
| `Float` | `double` | `FloatDecoder` (Chimp) | built in |
| `Bool` | `int128_t` zero or one | `IntDecoder` | plain, `Delta`, `Delta2` |
| `DateTime` | epoch-relative decimal seconds, `ZuDateTime` in object callbacks | `DecimalDecoder` | delta |
| `Time` | signed decimal seconds, `ZuTime` in object callbacks | `DecimalDecoder` | plain, `Delta`, `Delta2` |
| `String` in any key | dictionary code on disk, `ZuCSpan` on read | `IntDecoder` | plain |
| `String` outside all keys | direct text, `ZuCSpan` on read | direct | plain |
| `Bytes` | direct binary, `ZuBSpan` on read | direct | plain |

`Delta` compresses the first derivative and `Delta2` the second derivative.
Specify at most one. `Index` marks a field for ordered lookup. Append values
in nondecreasing order for value searches.

Integer series store signed `int128_t` values. The schema preserves each
field's width and signedness. Writers map the field's null sentinel to
the series null before widening. Non-null `UInt128` values
must fall between 0 and 2¹²⁷−1. The all-ones `UInt128` sentinel (2¹²⁸−1)
maps to the signed series null. Other values above the signed maximum
fail before any series advances. The error identifies the field and logical
offset. On read, a stored null maps to the destination's
null sentinel. A value outside the destination's usable range causes a
projection error before the reader delivers the tuple.

Decimal series store 38 digits with an implicit scale of 18. `NDP` controls
presentation. Bulk reads preserve the full precision.

Both byte-aligned codecs accept signed `int128_t` values. Select the pair
that matches the input distribution. Each prefix selects one of seven
payload lengths.

| Encoder and decoder | Magnitude widths in bits | Bytes after the prefix |
| --- | --- | --- |
| `IntEncoder`, `IntDecoder` | 5, 12, 19, 34, 57, 88, 128 | 0, 1, 2, 4, 7, 11, 16 |
| `DecimalEncoder`, `DecimalDecoder` | 5, 36, 51, 58, 65, 88, 128 | 0, 4, 6, 7, 8, 11, 16 |

Use the integer pair for raw integers concentrated near zero. The decimal
pair takes an already scaled mantissa such as `ZuDecimal::value` and favors
values between 0.01 and 10⁶ before scaling. Integer series use the raw integer
pair. Decimal series and timestamps use the decimal pair.
`DeltaDecoder<Base>` inherits the histogram of its base. Its default base
is `IntDecoder`. Each decoder exposes its matching encoder as `Decoder::Encoder`.

Time series store epoch-relative nanoseconds as scale-18 decimal seconds.
The mantissa is the nanosecond offset multiplied by 10⁹.
`TimeSeries::time(ZuDecimal)` recovers the exact nanosecond offset and
returns the corresponding `ZuDateTime`. A missing timestamp or an
offset outside 0 through `INT64_MAX` nanoseconds fails validation.
A `Time` field holds a duration independent of the epoch. Negative
fractions, zero and null remain distinct. Only an indexed `DateTime`
can serve as the primary timestamp. Existing timestamp declarations
must change from `Time` to `DateTime`.

Supply UTF-8 without a byte order mark (BOM). The caller is responsible
for encoding. Zdf neither validates UTF-8 nor handles a BOM. Nonempty
labels compare byte for byte, including case and embedded zero bytes.
Use an explicit length for input containing zeros. Every zero-length
input occupies one logical offset and reads back as null. Null symbols
consume no dictionary entry. Direct text and binary values accept up to
4,093 bytes each. A one-byte payload containing zero is present.

Symbol, direct text and binary series reject `Index`, `Delta` and
`Delta2`. Codes follow first use. Select tuples by a numeric or time
index. Zdf excludes `CString` and `CStringVec`. Convert UDTs to
supported scalar fields before storage. Native spans carry batch inputs. The
[Parquet adapter](../zdf_pq/README.md) excludes all three varying
text and binary representations.

## Storage and caching

Call `Zdf::Store::dbCf()` before `Zdb::init()` so that the following tables are
present in the database configuration:

- `zdf.frame` stores the schema catalog keyed by namespace and name.
- `zdf.series` records each series ID, name, value type and predictor,
  time epoch and first retained block. Reopening a series checks its type.
- `zdf.blk_int` stores block offsets, counts and signed 128-bit last values.
- `zdf.blk_decimal` stores block offsets, counts and decimal last values.
- `zdf.blk_float` stores block offsets, counts and floating-point last values.
- `zdf.blk_bytes` stores block offsets and counts for direct text and binary.
- `zdf.blk_data` stores payloads for every series.
- `zdf.dict` stores each nonempty label once per symbol series, keyed by
  series ID and code. Symbol codes use `zdf.blk_int` and `zdf.blk_data`.

New timestamp blocks encode nanosecond offsets directly. Decimal blocks
can use a compact scale for prices while preserving values with additional
fractional digits. Existing untagged blocks remain readable. Reading a
new tagged block requires a Zdf runtime that supports the compact encoding.

New series IDs range from 1 through 2³²−2. At exhaustion, existing series
can reopen and creation requests fail.

Opening a series loads its headers into a sparse skip-list index.
Each integer or decimal entry occupies 32 bytes. Float and timestamp
entries occupy 24 bytes, and direct text and byte entries occupy 16.
Timestamp entries keep the last epoch-relative offset in nanoseconds.
The persisted header still stores decimal seconds. Use
`TimeSeries::Reader` and `TimeSeries::Writer` for timestamp cursors.
An indexed block holds a reference to its cached payload. On eviction
Zdb clears the matching reference. A cache miss loads the payload on
demand. Readers hold independent pins for delivery.

On rollover and stop, a one-shot Zdb saga saves a block's typed header
and payload. An update journals the previous header. The encoded bytes
stay with the live save. During activation Zdb reconciles each outstanding
intent before the store reopens. If only the header committed, recovery
deletes a new header or restores its previous fields. If both rows
committed, recovery keeps them. Header-only edits use a single operation.
A saga covers one block. Dataframe recovery still requires knowing
whether the interrupted operation appended or inserted rows.

Recovery assumes the backend persists an ordered prefix of writes.
After a backend failure, confirm that guarantee before replay. If later
journal changes committed while an earlier payload write was rejected,
keep the store offline for repair. The [SQLite recovery checks](../arc/zdf_arrow/001_vector_schema/recovery_checks.md)
demonstrate both outcomes.

A failed local block save fails the writer and invalidates the series
or its owning frame. Subscriptions receive an error. Stop the writer
and inspect its final context even when all inputs have completed.

Zdb manages caching, replication and backing-store durability. A backing-store
write can fail after writer stop completes. Zdb reports that failure through
the same `downFn`. Calling `Store::close()` there invalidates handles from
that activation. Their next data operation reports closure, including a
subscription resumed after deactivation. After Zdb reactivates, open the
store and acquire fresh dataframe or series handles.

`Store::dbCf()` applies its optional `threads` setting to the containing
`Zdb::DB`. `Store::run()` and `Store::invoke()` dispatch through that DB's
shard API. The shard count is configured once on the DB, and every table in
the DB—including non-Zdf tables—shares the same count and shard-to-thread
mapping. Shard and thread counts must be powers of two, the thread count must
not exceed the shard count, and a DB supports at most 64 shards.

## Store lifecycle

The `ZdbSagaDB`, `ZiMultiplex`, and `Zdf::Store` objects must outlive every dataframe,
series, reader, writer, and pending callback. In this example, `dbNode` and
`cf` point to the Zdb and Zdf configuration nodes. Capture the limits before
moving the database configuration into Zdb. The
[example session](example/zdfexample.hh) shows a complete startup and shutdown.

```c++
ZmRef<ZdbSagaDB> db = new ZdbSagaDB;
ZuPtr<ZiMultiplex> mx = new ZiMultiplex{mxParams};
ZuPtr<Zdf::Store> store = new Zdf::Store;

ZdbCf dbCf{dbNode};
auto limits = Zdf::Store::dbCf(cf, dbCf);
db->init(ZuMv(dbCf), mx, handler, backingStore);
store->init(db, limits);

Zdb_::SagaDefs defs;
// Add any application-defined sagas to the same list.
Zdf::Store::addSagas(defs);
db->sagas(ZuMv(defs));

mx->start();
db->start();

// After handler.upFn reports activation, open the catalog.
store->open([](bool ok) {
  if (!ok) return;
  // Open dataframes or standalone series here.
});
```

`Store::open()` recovers the next global series ID from `zdf.series`.
Wait for its callback to report success before opening dataframes or series.

For shutdown, stop dataframe writers and readers, wait for their stop
callbacks, and release their references before stopping `Zdb`. Then stop the
database, call `store->final()` to release table references, call `db->final()`,
and stop the multiplexer. Use `Store::close()` to stop admission on database
deactivation.

### Reader limits

Set `readBytes` and `readFills` beside `threads` to limit each shard's
direct read storage and simultaneous fills. Defaults are 269,297,152 bytes and 64 fills. Use positive 64-bit and
32-bit unsigned counts respectively. Distinct direct selections consume
payload and descriptor space. A read that exhausts either limit stops
launching fills and reports an error after outstanding work settles.
Keep the supplied buffers valid during cancellation and through
completion. Reservations last through delivery or cancellation drain.

### String dictionary limits

Set these optional positive counts beside `threads` on the node passed to
`Store::dbCf()`. The store copies the resulting `Zdf::DictLimits` at
initialization. Each open symbol series has its own budget.

| Setting | Default | What counts |
| --- | ---: | --- |
| `dictEntries` | 65,536 | Distinct nonempty labels |
| `dictBytes` | 4,194,304 | Sum of those labels' byte lengths |

The dictionary grows on demand and stays in memory while the series is
open. Allow room for hash nodes, span slots and allocator overhead in
addition to the text. At the defaults, 100 open dictionaries could hold
400 MiB of text. A smaller limit on restart can prevent an existing series
or its frame from opening. Raise the indicated setting to cover the stored
usage and reopen. Zdf never renumbers or drops labels to fit the new limits.

## Shards and callbacks

Series state is thread-affined. Methods that inspect or mutate an open series
assert that they are running on its shard. This includes `count()`,
`blkCount()`, `length()`, `seek()`, `find()`, `locate()`, `write()`, and
reader/writer stop operations.

Use the dispatch helpers on the most specific object available:

```c++
df->run([df] {
  auto count = df->count();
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

Open a dataframe by namespace and name. A reader can specify a minimum
`ZuSemVer` and use the stored layout. A writer can supply a compiled schema
or a finished factory.

Wait for the open callback before opening the same key again. Opens for
different keys can overlap. A compatible reopen shares the active frame
and uses its original epoch.

`frame->series<S>(i)` returns a `ZmRef<S>`. The untyped
`frame->series(i)` returns a `DataFrame::SeriesRef`. Both references
retain the component independently of the dataframe. A component can
outlive its frame. If reopening the frame would create another instance
of that same series, release the old component before reopening.

```cpp
store->openDF({"market", "ticks"}, ZuSemVer{1, 0, 0},
  ZfSchema<Tick>::instance(), Zdf::OpenMode::CreateIfMissing, {},
  [](ZmRef<Zdf::DataFrame> df) {
    if (!df) return;
    df->read<Tick>(0, 1, [](Zdf::Offset, const Tick &tick) {
      // Use the first tick here.
    }, [](const Zdf::DFReaderContext &result) {
      // Check for an error or an empty dataframe.
    });
  });
```

A key-only open leaves the catalog unchanged and accepts any stored version
at or above the requested minimum. A supplied schema must match the database
major. The same minor accepts a compatible ordered list of series at any
patch. If a declared component is missing, `FindOnly` fails. A compatible
schema-supplied `CreateIfMissing` open can create the missing component at
its stored start. A higher-minor open, including `FindOnly`, may append
new series once every previously declared component exists. Each new
series starts at the longest existing logical end. The open saves the
extended definition. Existing tuples expose nulls in the new series.
Versions stay fixed during an application run. Major-version migration
is outside the catalog contract.

For enum and flag fields, the supplied names and ordinals must match
the stored pairs exactly. Declaration order can differ.

Declare a named frame ID with `Keys<0>` on a non-series `String` field.
Use `String` for text constants too. `CString` is unsupported.
Its value comes from the name in the frame key. Key 0 may also contain
series fields. A non-series field outside key 0, including a field in a
secondary key, is a constant. For additional non-series
constants, pass a tuple from the supplied schema to the `openDF` overload that
accepts `values` after the epoch. Keep the tuple alive through the open
callback. When supplied, the ID in that tuple must match the key, and
reopening with a tuple of constants requires the stored constant values to match.
`DataFrame::key()` returns the original namespace and name as a
`const FrameKey &`. Pass it to `openDF()` to reopen the same dataframe.
Use `idField()` for the ID descriptor and `constants()` for the restored
typed tuple. The tuple uses the frame's schema and remains valid while
the dataframe is open.
The catalog stores the additional values in a `constants` object inside
the frame JSON. Existing stores can reopen frames created before that object
was introduced.

Catalog opens check the exact stored representation of each
series. An older unkeyed `String` declaration backed by a symbol component
fails to open. Use the earlier reader to export its values, then import
them under a new name and the desired key masks. A text read projection
can receive either representation, subject to the usual logical field
checks.

<a id="writing-rows"></a>

## Writing tuples

Acquire a writer on the dataframe shard. Use `write<Tick>()` for a native
object or `write()` for a `ZfVTuple` using the dataframe's schema. The
writer checks the complete ordered series list once at acquisition.
Integer bindings can vary in width and sign. All other logical types
must match. A text binding uses the frame's key membership to choose
dictionary or direct storage.

For native objects with only fixed-width series, the writer can call
each getter and series writer directly when the codecs and write order
match. It validates all values before appending the first one. Runtime
tuples, external timestamps, variable-width series and other compatible
bindings use the runtime mapping.

```cpp
Tick tick{100, ZuDateTime{2026, 12, 16}, 101.5, 20, "XNAS", "New order", {}};
df->write<Tick>(
  [tick](Zdf::FrameWriter<Tick> writer) {
    if (writer.write(tick)) writer.stop([] { /* Writes have settled. */ });
  },
  [](ZeException error) { ZiLogEvent(ZuMv(error)); });
```

A busy series makes acquisition return false. An accepted request completes
through its ready or error callback.

Scalar writes, bulk writes and inserts process the indexed `DateTime`
first. Without one, the first series marked `Index` leads. The remaining
series follow in declaration order. A frame without an index uses
declaration order throughout. Schema slots and bindings stay unchanged.
For example, if the declared series are `price, size, event` and `event`
is the primary timestamp, the writer processes `event, price, size`.
The final write to `size` completes the append for frame followers.

An error can leave an earlier series advanced. Followers
receive only completed tuples. Repair a short series with its direct writer,
stop that writer, and acquire a new dataframe writer once all logical ends agree.

Scalar writes stage symbol labels and direct text and binary values before
advancing any series. It checks dictionary budgets, direct value
lengths, integer conversions and timestamp offsets. A validation error
identifies the field and logical offset. Once the writer has stopped, a
new writer can retry at that offset.

Use `FrameWriter::insertAt(rank, tuple, done)` to insert a complete tuple at a
logical offset on the frame shard. The rank can range from the retained
first tuple through the current end. Before editing, the writer checks the
tuple and its neighbors in each ordered series. Equal keys are allowed. The
series use the same frame rank even when their physical block boundaries
or starts differ. A series added later keeps its implicit null prefix.
When an insertion supplies a value inside that prefix, the series starts
at the insertion rank and reads nulls up to the shifted old start. An ordered
or time series rejects a present value in its implicit prefix.

Live readers skip historical inserts and receive later appends once.
A tail append that pads shorter series skips those padded positions
for live readers. Paused readers receive earlier pending rows first.
A fresh read includes the inserted rows. Historical joins recheck
positions across edits. A partial historical insert blocks joined reads
and dataframe writers on the affected open frame. This includes projections
that omit the affected series. Standalone series reads remain available.
Insertion at the current end checks key order and sends the usual live
notifications.

The `LocateResult` callback can run inline, including on a successful
append. Its `Offset` alternative gives the next rank after the inserted
tuple. The event alternative reports validation or save failure. A rejected
block save closes the open frame and its series. Wait for the writer's stop callback to drain
local saves.

## Writing batches with WriteSeries

On the frame shard, supply one mapping for every series. For example,
a frame with price and quantity series can consume an input with
quantity in slot zero, an unused routing key in slot one and price in
slot two.

```c++
const Zdf::WriteSeries bindings[]{{0, 2}, {1, 0, Zdf::ConvMode::Null}};
df->write(layout, bindings, ready, error);
```

The `ZfVBatch` layout supplies physical span types, including dictionary
indices and labels. The frame supplies the logical types. Acquisition
borrows the layout only during the call. A typed empty batch suffices.
The ready callback receives a `ZmRef<Zdf::DFWriter>`. Keep the frame and
writer on their owning shard.

```c++
writer->write(at, &batch, first, count, done);
```

This appends source rows `[first, first + count)` at absolute positions
`[at, at + count)`. A new append normally starts at `df->count()`.
Supply matching spans with owners, published lengths covering
`batch.rows` and capacities covering those lengths. Keep values stable
until completion. For text and binary descriptors, copy borrowed
payloads with `retain` before an asynchronous handoff. Retain dictionary
label bytes separately. Each submission can use fresh storage.

For Boolean series, byte 255 means null, zero means false and other
bytes mean true. A numeric byte keeps its value except for the null
sentinel. `ConvMode::Clamp` is the default for each binding. It limits
an overflowing unsigned integer to the largest signed series value.
`ConvMode::Null` substitutes a null. Required timestamps always clamp
to the frame epoch or its maximum offset and reject missing values.
Optional secondary timestamps follow their binding's mode.

Rows earlier than the indexed timestamp tail are inserted in source
order. Use `writer->insertAt(rank, &batch, row, done)` for an explicit
rank. Historical insertions shift positions and require separate repair
after an interruption.

For an open frame with unequal series ends, an explicit insertion can
reach the longest series' end. A present value beyond a shorter series'
end materializes the intervening nulls. For example, inserting three
present values at rank 34 with ends `[35, 32, 32]` gives `[36, 35, 35]`.
The shorter series store nulls at offsets 32 and 33. A historical null
in an implicit suffix leaves that suffix implicit. Zdf rejects gaps
in ordered series before changing any series. An insertion updates
the frame catalog only when a series start changes.

### Completion and retry

A false return rejects the request without a callback. An admitted
request calls `done(const Zdf::DFWriteContext &)` once, possibly inline,
after releasing its input. The context records `at`, `inRows`, the common
covered prefix in `outRows`, each series' exclusive end in `ends`, and
the first error with its series, position and block when known.
An error leaves the writer failed. Stop it and inspect the final context
for local save errors, which can arrive after input completion.

For a known append, record the original start and retain the source.
After intervention and Zdb recovery, reopen by key, acquire a new writer
and repeat the entire request with the original positions and values.
Each series skips its covered prefix. A gap fails before mutation.
For example, replaying ten rows at zero against ends five and nine
appends five values to the first series and one to the second.
Repeating this request returns ten covered rows and issues no writes.
`rowsSubmitted()` counts a position once when the first series attempts
to write it, even if that write fails. A conversion failure before any
series attempts the position leaves it uncounted. `rowsCompleted()`
counts complete positions after local settlement. Zdb owns durability.

Do not replay an interrupted insert or an operation of unknown kind.
The repair guard lives in memory. After a fresh open, series lengths
alone cannot distinguish an interrupted historical insert from an append
that left a short series. If an insert may have been interrupted, verify
row alignment and repair any shifted values before using the frame.

### Native range reads

Pass a writable `ZfVBatch *` to `read`, `readBy` or `readTime` with one
owned column per series in frame order. Start with zero rows and spans
`ZuSpan<T>{ptr, 0}` over separate regions with capacity in `size`.
Keep the batch alive and the regions exclusive through completion.
The smallest capacity, dataframe end and latest retained head bound
the result. Each column receives nulls before its start and after its
last stored value.
The callback receives `DFReaderContext` with `next` at the first
undelivered position. Success publishes the same length on every span.
Failure publishes zero rows even if a fill already changed some bytes.
Capacities and pointers survive either result. Copy borrowed text and
binary payloads during the callback before retaining them.

Parquet export uses `DataFrame::bindRead` to select destinations for one
frame, fixed batch storage and a captured end. Each fill resets the
published lengths and limits the writable extent to the remaining range.
Keep the store open and use and release the binding on the frame shard,
with one fill outstanding at a time. The binding owns the frame and batch.
The read callback has the same borrowed payload lifetime as a one-shot read.

## Conversion results

[`Zdf::DFIOContext`](src/ZdfTypes.hh#L101) tracks `inRows`, `outRows` and
`error` for dataframe operations, [Arrow](../zdf_arrow/README.md) and
[Parquet](../zdf_pq/README.md). It inherits four per-value counters from
[`Zdf::SeriesIOContext`](src/ZdfTypes.hh#L86). Each is a zero-initialized
`uint64_t`.

| Member | Increment once when |
| --- | --- |
| `rounded` | Precision is lost and the result remains nonzero, including truncation toward zero. |
| `clamped` | A value is replaced by a range endpoint, including a clamp to zero. |
| `nulled` | A present value is replaced by null during conversion. |
| `zeroed` | A nonzero value loses all significant digits and becomes zero. |

Exact conversions and source nulls contribute nothing. Each adjustment
increments one counter. On a native read into a `float` span, a nonzero
`double` that becomes zero increments `zeroed`. Other inexact finite
conversions within range increment `rounded`.
Count every occurrence of a repeated constant
or dictionary value. Use `+=` to combine these counts
without changing row progress or the error.

<a id="reading-and-aligning-columns"></a>

## Reading tuples and series

For a bulk read of the tick dataframe, request `seqNo` and `size` as integers,
`price` as a double, `time` as decimal seconds relative to the epoch and
`venue` and `message` as text spans, and `attachment` as a byte span.

| Series | Read buffer | Projected tuple field | Index key |
| --- | --- | --- | --- |
| Integer | `ZuSpan<int128_t>` | Declared integer width and sign | `int128_t` |
| Boolean | `ZuSpan<int128_t>` | `bool` | `int128_t` |
| Decimal, duration or timestamp | `ZuSpan<ZuDecimal>` | `ZuDecimal`, `ZuTime` or `ZuDateTime` | `ZuDecimal` |
| Floating point | `ZuSpan<double>` | `double` | `double` |
| Symbol or direct text | `ZuSpan<ZuCSpan>` | `String` | Unsupported |
| Direct binary | `ZuSpan<ZuBSpan>` | `Bytes` | Unsupported |

Pass an ordered selection to dataframe `read`. Each `ReadSeries` pairs a
series index with a `SeriesBuffer` holding a typed span. Search keys use
`SeriesValue`. Mismatched buffers and null or mistyped search keys are
rejected. `readBy` looks up an ordered index and `readTime` uses
the primary timestamp. Only stored index values can match. A match starts
a read through the logical dataframe end, subject to capacity and retention.
A miss returns zero rows with `next` at the dataframe end. Keep buffers
alive through completion.

Dataframe reads and scans complete with a `const DFReaderContext &`
valid through callback return. The inherited `inRows` counts the
available range after lookup, retention and capacity limits. `outRows`
counts complete delivered rows. Check `error` even after partial success.
Resume at `next`, the first undelivered logical offset or `MaxOffset`
while the position is unknown. Individual series still use `ReadResult`.

For example, read one projected tuple starting at the first sequence at
or above 100. Here `sequence`, `price`, `size` and `venue` are caller-owned
arrays with one element each, kept alive through `done`.

```cpp
const Zdf::ReadSeries selection[]{
  {df->seriesIndex("seqNo"), ZuSpan<int128_t>{sequence}},
  {df->seriesIndex("price"), ZuSpan<double>{price}},
  {df->seriesIndex("size"), ZuSpan<int128_t>{size}},
  {df->seriesIndex("venue"), ZuSpan<ZuCSpan>{venue}}
};
df->readBy(df->seriesIndex("seqNo"), int128_t{100}, selection, ZuMv(done));
```

### Following batches

Pass a `ReadSeries` selection to `follow`, `followBy` or `followTime` to
receive aligned batches. Zdf copies the selection descriptors. Keep the
destination arrays alive and reserved for this subscription through stop
completion. Every span must be nonempty. The shortest span determines
the maximum batch size.

```cpp
// The subscriber owns prices and sizes for the lifetime of the subscription.
const Zdf::ReadSeries buffers[]{
  {df->seriesIndex("price"), ZuSpan<double>{prices}},
  {df->seriesIndex("size"), ZuSpan<int128_t>{sizes}}
};
auto reader = df->follow(0, buffers,
  [this](Zdf::FollowCtrl &ctrl, Zdf::ReadRange range) {
    consume(range.next - range.filled, prices, sizes, range.filled);
  });
```

Each callback receives the first `filled` slots of every array at logical
offsets `[next - filled, next)`. Replay decodes into these arrays directly.
The last replay batch can be short. Zdf signals caught-up once and then
delivers any appends that arrived during replay. Live appends fill the
same arrays. A full batch can run inline. Zdf posts a flush on the
dataframe shard for a partial batch so an idle feed still delivers it.

Zdf can reuse the arrays as soon as the callback returns. For an
asynchronous transfer, pause in the callback and resume on the shard
when the transfer finishes, or transfer from a separate owned buffer.
Copy borrowed text and binary payloads during the callback even when pausing. Seeking or
stopping discards any undelivered partial batch. The offset returned by
`stop()` is the next undelivered position.

A follower's `context()` exposes the same reader context with cumulative
counts. Pausing keeps pending rows. While rows await delivery, `next`
identifies the first pending offset. An insertion gap separates batches.
Position changes across edits or explicit seeks do not count as deliveries.

### Following tuples

Use `follow` with an ordered selection of distinct series indexes. Its
`Zdf::TupleFn` receives the control, tuple offset and a `const ZfVTuple &` valid
during the callback. Its schema lists only the selected fields, in selection
order, with their declared names and types. Use the tuple's own schema
for field access. For example, if the first selected field is a `UInt64`,
read it with `tuple.schema->fields[0]->get.get<ZfFieldTC::UInt64>(&tuple, 0)`.
The [projection example](example/zdfprojection.cc) reads two fields this way.
Use `followBy` or `followTime` to start from an indexed value.

Use `seriesList()` to inspect the ordered `DataFrame::SeriesInfo` descriptors.
Use `series(index)` to obtain a series handle.

Use `read<Tick>(first, count, tuple, done)` for native objects. Omit the
type argument to receive `const ZfVTuple &` using the dataframe's schema.
Each reader resolves fields by ID once. A smaller destination schema can
select a subset in its own order. The same rules apply to `readBy()`,
`readTime()` and the corresponding followers. Individual series callbacks
receive scalar values.

```cpp
auto nativeReader = df->follow<Tick>(0, [](Zdf::Offset offset, const Tick &tick) {
  // Use tick during the callback.
});
auto tupleReader = df->follow(0, [](Zdf::Offset offset, const ZfVTuple &tuple) {
  // Use tuple during the callback.
});
```

For an explicit `ZfVSchema *schema`, call `df->read(schema, first, count,
tuple, done)` or `df->write(schema, ready, error)`. A read callback receives
`(offset, externalTime, const void *object)`. The ready callback receives a
`ZmRef<Zdf::DFWriter>` that accepts `writer->write(schema, object)`.
Use the actual object schema, including for a tuple from a custom factory.
Keep that schema alive until the operation or subscription ends and through
writer stop. Each operation retains its own field mapping.

`DataFrame::count()` is the maximum of each series' logical start plus
its physical count. Every projection, scan and historical subscription
uses that end. With ends `[35, 32, 32]`, rows 33 through 35 (offsets 32
through 34) read as `value, null, null`. A projection of the second
series alone also includes those three nulls.

Implicit prefixes and suffixes use the destination's null value, including
`ZuCmp<T>::null()` for integers, NaN for doubles and an empty span for
text and binary fields. Reads leave physical series counts unchanged.
Purged tuples remain outside the retained range.

Use borrowed tuples, text and binary spans only during the callback
that delivers them. For bulk reads, use the spans inside the completion
callback. Copy the payload into application-owned storage before
returning if you need it later.

Series and dataframe subscriptions signal `caughtUp()` once at the end
of replay. An indexed dataframe follower searches up to the end captured
for that lookup and resumes there when the index grows. Null and NaN can
appear in both historical and live values.
Keep the control to pause, resume or stop. The stop callback runs after
outstanding reads settle. Only a fully accepted dataframe append
triggers live tuple delivery. Independent series repair sends no tuple.

## Time series

Each time series records nanoseconds from the dataframe epoch. Declare
the primary timestamp with both `Series` and `Index`. A caller supplying
an epoch can pass Unix zero explicitly. The default is the earliest
effective time-field default, or `Zdf::DefltEpoch()` when unspecified.
On open every stored time series must agree with the catalog epoch.

An application can keep its native type unchanged by declaring the time
series in the catalog schema and supplying its index and a timestamp
provider to the writer. The provider runs once per attempted append.

```cpp
auto event = df->seriesIndex("event");
df->write<Quote>(event,
  [](const Quote &) { return ZuDateTime{Zm::now()}; },
  [quote](Zdf::FrameWriter<Quote> writer) {
    writer.write(quote);
    writer.stop();
  },
  [](ZeException error) { ZiLogEvent(ZuMv(error)); });
```

Use `df->read<Quote>(event, first, count, tuple, done)` to receive
`(offset, eventTime, const Quote &)`.
Readers using the full stored schema receive the timestamp as a tuple field.

## Standalone series

Applications can open series directly by decoder and name. A name
identifies one series on its owning shard across all value types. Use
that shard consistently and wait for creation to complete before reopening.
A conflicting value type or predictor returns an empty handle even with
creation enabled. The `@df/` prefix is reserved for dataframe components.
Use only one writer for a given series across handles.

```c++
using PlainSeries = Zdf::Series<Zdf::IntDecoder>;
using Delta = Zdf::DeltaDecoder<Zdf::IntDecoder>;
using DeltaSeries = Zdf::Series<Delta>;
using Delta2Series = Zdf::Series<Zdf::DeltaDecoder<Delta>>;
using DecimalSeries = Zdf::Series<Zdf::DecimalDecoder>;
using FloatSeries = Zdf::Series<Zdf::FloatDecoder>;

store->openSeries<Delta, true>(
  shard, "orders/seqNo",
  [](ZmRef<DeltaSeries> series) {
    if (!series) return;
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
      });
  });
```

Use `seek(offset, ...)` to start a reader at an offset and `find(value, ...)`
to start one at the first value greater than or equal to the target.
For just the offset, use `locate(value, done)` or
`locate(first, value, done)` on a nondecreasing numeric series. The
callback receives a `LocateResult` containing the first matching offset,
the end captured at entry if no value qualifies, or a `ZeException`.
A file or recovery loader can use `df->locate(index, key, done)` to find
the first logical tuple offset whose indexed value is at least the key.
Use `df->locateTime(time, done)` to search the primary timestamp with a
`ZuDateTime`. Both callbacks receive the indexed series' captured logical
end followed by a `LocateResult`. This end can precede the dataframe end.
If the search succeeds, pass the returned offset to
`writer.insertAt(rank, tuple, done)`. A loader that already knows the
rank can skip the search.

Use `Writer::insertAt(rank, value, done)` on a standalone series. Here
rank is a physical series offset. Inserting at the current end uses the
append path. Live readers skip earlier insertions. Numeric inserts
re-encode the affected block and split
it if the result exceeds the encoded byte or value count limit. Direct
inserts preserve existing framed bytes and can produce up to three
replacement blocks.
A false return means the standalone writer could not start the insert. An
accepted operation follows the same completion and stop rules as a frame
insert.

Use `openTimeSeries<Create>(shard, name, epoch, callback)` for an independently
named `TimeSeries`. A false `Create` argument only opens an existing series.

CMake consumers inherit `-fwrapv` from the Zdf target. The `Zdf.pc` package
exports the same flag. Supply `-fwrapv` explicitly when compiling code that
includes `ZdfCompress.hh` outside either build interface.

Useful series inspection methods, all shard-affined, are `head()`,
`blkCount()`, `count()`, `lastBlk()`, and `length()`. `length()` is a mild
overestimate of compressed bytes: it assumes every block except the active
last block occupies the full 4 KiB.

<a id="string-series"></a>

### Symbol series

Use `openSymSeries<true>` to create or reopen a series. Pass `false`
to find an existing one. Share the returned handle until all users have
finished, then release it before reopening the same name.

```cpp
store->openSymSeries<true>(shard, "orders/venue", [](ZmRef<Zdf::StringSeries> series) {
  if (!series) return;
  series->write(
    [](ZmRef<Zdf::StringSeries::Writer> writer) {
      constexpr const char *venues[]{"XNAS", "XNAS", "", "ARCX"};
      for (auto venue : venues)
	if (!writer->write(venue)) break;
      writer->stop([] { /* Local saves have settled. */ });
    },
    [](ZeException error) { ZiLogEvent(ZuMv(error)); });
});
```

On a fresh series this uses two dictionary entries and eight bytes of text.
Check usage on the shard with `series->dictEntries()` and `series->dictBytes()`.
Read into caller-owned span slots with `series->read(first, slots, done)`,
where `slots` is a `ZuSpan<ZuCSpan>`. The four results are `XNAS`, `XNAS`,
null and `ARCX`.

Zdf assigns each new label the next code even when inserting it before
older labels. Reopening loads all entries in code order. Block payloads
load on demand. Appending `XNAS` again reuses the first entry. A missing
code fails the read with the series and offset.

Zdf submits each new dictionary entry to Zdb before any block that uses
it. A rejected local insert follows the block-save failure path. Accepted
entries keep their codes and count against both budgets even if a later
failure prevents the observation from reaching a block. Writer stop
reports local completion. [Zdb](../zdb/README.md#ordinary-operations)
handles durability, replication and recovery.

### Direct text and binary series

Use `openStrSeries<Create>(shard, name, callback, compression)` for
UTF-8 text and `openByteSeries<Create>(shard, name, callback, compression)`
for arbitrary bytes. The callbacks receive `ZmRef<Zdf::StrSeries>` and
`ZmRef<Zdf::ByteSeries>`, respectively. Writers accept `ZuCSpan` and
`ZuBSpan`. Inputs can be reused as soon as the writer call returns.

Each entry has a one-byte compression tag, a two-byte little-endian
stored length and its payload. An uncompressed 4,093-byte value fills
a block. An all-null block holds 1,365 entries. A value always occupies a
single block. It is too large if its input exceeds 4,093 bytes, regardless
of how well it compresses. A rejected value leaves the logical end
unchanged.

`Zdf::Compression::T` selects `Raw`, `Lz4`, `Snappy` or `Zstd` for
new writes. The default is `Raw`. Zdf stores a compressed representation
when its complete payload shrinks. Nulls, ties and expansions use the raw
tag. Every dataframe direct field writes raw values.

To deploy all three codecs, configure and install the Zcomp plugins
alongside Zdf.

```sh
./zconfig.sh --components 'df;comp_lz4;comp_snappy;comp_zstd'
```

Pass the installed plugin directory to `store.init(db, limits, libdir)`.
On Linux it contains `libZcomp_lz4.so`, `libZcomp_snappy.so` and
`libZcomp_zstd.so`. On Windows pass the `bin` directory containing
`Zcomp_lz4.dll`, `Zcomp_snappy.dll` and `Zcomp_zstd.dll`.
Omit `libdir` for raw-only stores. Zdf loads one instance per codec on
each shard that needs it. See [Zcomp build and install](../zcomp/README.md#build-and-install).

A reopened handle may select any policy. Run these opens in separate
sessions, finishing readers, writers, callbacks and saves and releasing
the handle before each reopen.

```cpp
store->openByteSeries<true>(shard, "capture/packet", onCapture, Zdf::Compression::Lz4);
store->openByteSeries<false>(shard, "capture/packet", onCapture, Zdf::Compression::Zstd);
store->openByteSeries<false>(shard, "capture/packet", onCapture); // Raw writes
```

The last session can read entries written in all sessions. Each entry
keeps its original tag, including in a resumed tail or after an
insertion. A missing write codec fails the open before changing storage.
A missing historical codec fails a read of its entry. An offset seek can
skip that entry by its stored length to reach a later value.

Standalone readers deliver borrowed spans for raw and compressed
values alike. Bulk reads fill `ZuSpan<ZuCSpan>` or `ZuSpan<ZuBSpan>`.
Copy any retained payload before callback return. Keeping the reader
or the span slot does not extend the lifetime of the bytes.

```cpp
// savedText is an application-owned Zdf::FrameString.
auto textReader = text->seek(first, [&savedText](ZuCSpan value) {
  savedText.copy(value);
});
```

## Retention and purge

`Reader::Ctrl::purge()` advances the series' logical head toward the reader's
current block. Purging is coarse-grained: the target is rounded down to an
in-memory index-block boundary of 512 compressed blocks, and the active last
block is retained. The in-memory head advances after the stored first
retained block is committed. A rejected purge leaves the head unchanged.
If a failed update invalidates the metadata row, release the handle and
reopen the series before purging again.

Purging a symbol series preserves its entire dictionary. Later blocks and
active readers can still refer to earlier labels. Purge never restores
capacity for new labels. Known labels and nulls remain writable at either
limit.

The open series index excludes the purged prefix. Old block indexes and
payloads remain in the backing database. Physical archival or deletion
and its coordination with replicas are an application or backing-store
maintenance responsibility.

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

- Appending a tuple updates the series independently. An append can fail partway through.
- A dataframe must contain at least one reflected `Series` field.
- Writers support append and insertion. There is no point update, truncation
  or dataframe deletion API.
- One writer is allowed per series; readers may be historical or live.
- Value search requires monotonic non-decreasing data and is not validated.
- Register all eight tables and all eight block sagas on every host. Rebuild consumers for the new
  initialization API and series unions.
- Purge is logical and coarse-grained, not physical database reclamation.
- Compatible schema changes take effect on open between runs.
- Stop readers and writers and drain outstanding work before `Store::final()`.

## Source map

- `src/Zdf.hh` and `src/Zdf.cc` define dataframe operations and field mappings.
- `src/ZdfRead.hh` and `src/ZdfRead.cc` handle bulk reads and followers.
- `src/ZdfSeries.hh`: block index, series, asynchronous reader/writer state
  machines, live delivery, and purge.
- `src/ZdfString.hh` and `src/ZdfString.cc` implement symbol series and dictionaries.
- `src/ZdfBytes.hh` implements the shared framing for direct text and binary.
- `src/ZdfCompress.hh`: integer/RLE/delta and floating-point codecs.
- `src/ZdfBlk.hh`: compact in-memory block header and payload access.
- `src/ZdfSchema.hh`: persisted `Zdb` table records.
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

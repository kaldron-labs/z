# ZdfArrow · Native Arrow implementation plan

- **Author** hrogers-kaldron
- **Status** Draft
- **Date** 2026-12-17

## Overview

`zdf_arrow` lets a Z application build one record batch, share it with
another Z component and exchange it with an independent Apache Arrow
implementation through IPC streams and files. A batch contains a schema
and equal-length columns. Reader callbacks borrow raw data and receive
decompressed data by move. To keep a batch, own its borrowed buffers
and move the batch before returning.

A live subscriber can consume a publisher's Arrow IPC stream directly
through `zdf_arrow`, including over [shared memory](design_draft.md#shared-memory-with-an-apache-arrow-sender).
The subscriber links Zdf and can run without opening a database. The publisher
and the receiving code use the same IPC format in either case.

Vertical integration and heap tracking drive this design. Z owns the
native objects, [Zfb](../../../zfb/README.md) handles IPC metadata,
[Zcomp](../../../zcomp/README.md) compresses and decompresses buffers
and [Zi](../../../zi/README.md) handles I/O. Operators can measure
batch storage and codec workspace separately.

Three decisions supersede the [reviewed design](design_draft.md) and
[review findings](consolidated_review_report.md). Import applies the
[Z value conversions](conversions.md) before delivering a batch.
Streams and files support both reading and writing Zstandard and
LZ4 Frame compression. Callback lifetimes follow
[Zdf direct reads](../../zdf/014_bytes/plan.md#read-ownership).

## The Problem

A span of prices and a span of venue codes leave a consumer guessing.
Which prices are missing? Which dictionary gives a code its meaning?
How long may the consumer read either span? Reusing the underlying
storage while a write is pending can change a trade in transit.

The [Arrow format](review_sources/Columnar.html) describes the columns
on the wire. Z also needs a consistent way to retain their backing
through asynchronous writes, dictionary changes and reader shutdown.
A mapped file adds a second lifetime. Each process controls its own
mapping, while the publisher controls when the shared bytes can change.

## Goals

1. **Normalize immediately on import.** Expose a Z schema and Z values
   before the first consumer callback or read result. Preserve field names,
   row order and compatible metadata. Arrow nulls and values matching a
   Z null sentinel become the same Z null. On export, mark every sentinel
   as a logical Arrow null. For example, a valid NaN and a null both
   return as null. Preserve signed zero.
2. **Export canonical Z values.** Convert floating-point inputs to
   `double` and emit Float64. Rescale decimals to `ZuDecimal`, mapping
   overflow to null and underflow to zero. Emit Decimal128(38,18).
   Convert dates, times of day and timestamps to `ZuTime` and emit
   timestamps. Represent supported intervals as integer nanoseconds.
   Preserve non-null text and binary payloads byte for byte.
   For dictionary strings, apply the same rules to the referenced label
   as to plain text. A null index, a null label and an empty label all
   yield Z null. Check that index zero can mean different labels in
   different columns. Verify re-export against the normalized values.
3. **Share compatible storage.** Borrow compatible raw buffers through
   callback return, including mapped bytes and raw fallback buffers.
   Move the final decompressed or converted storage into delivery.
   Verify that retaining a mixed batch copies only its borrowed data.
   Check the retained values after source reuse and reader close.
4. **Support live subscribers without opening a database.** Deliver successive batches
   under one schema directly to the subscriber without blocking Z I/O
   threads. Build and run a live shared-memory subscriber without opening a database.
   Verify that it resumes after an idle period, handles cancellation and
   retains earlier labels across dictionary growth and replacement.
   Keep each input region stable through its last callback. A subscriber
   that retains data must let the publisher reuse the region afterwards.
5. **Interoperate through Arrow IPC.** Read and write uncompressed,
   Zstandard and LZ4 Frame data in both streams and files. Exercise
   record batches, dictionary batches and individual buffers left
   uncompressed within a compressed message. Check each mode in both
   directions with an independent peer running in a separate process.
   Process streams incrementally and access a file batch without decoding preceding
   record batches. Distinguish a schema with no batches from one zero-row
   batch. Report EOF before any input as an error.
6. **Account for ownership.** Track batch storage, dictionaries and
   IPC scratch space by stable heap ID. Account for mappings separately.
   Verify that writes retain their buffers until settled, dependent Zi
   buffers return before allocator teardown and outstanding heap block
   counts return to baseline after consumers release their references.
7. **Exclude C++ and STL-dependent external libraries.** This applies
   to all direct and transitive third-party dependencies of `zdf_arrow`
   and `zdf`, including static libraries. A C interface to a C++
   implementation fails this requirement. Check implementation language,
   build inputs and linked dependencies. Build and run the native
   `zdf_arrow` tests without Apache Arrow or an external FlatBuffers
   toolchain. Keep independent peer software outside the build and
   exchange only IPC bytes with it.
8. **Use Zcomp for IPC compression.** Link `Z::comp` and load the
   configured `comp_zstd` or `comp_lz4` plugin through
   [`Zcomp::Codec::load`](../../../zcomp/src/Zcomp.hh). Each worker
   reuses its own instance of each enabled codec. The instance owns
   its workspace. ZdfArrow supplies input and output spans and handles
   Arrow framing, lengths, padding and the choice to store a buffer
   uncompressed. Verify that plain IPC works without either plugin.
   The plugins use [in-tree Z ports](../../zcomp/000_init/plan.md)
   of the C algorithms. ZdfArrow adds no direct dependency on `libzstd`
   or `liblz4`.

## Non-Goals

- Lossless reconstruction of the input Arrow representation after
  normalization is out of scope. `zdf_arrow` owns Arrow validity conversion,
  canonical Z values and IPC framing. Codec implementations remain
  in Zcomp.
- Recording into Zdf is outside this plan. In the other direction, the
  `zdf_arrow` adapter owns [replay and live follow from Zdf](design_draft.md#live-follow),
  projection, Zdf epoch conversion and series decompression. This plan
  leaves Zdf storage, readers and writers unchanged.
- Applications decide admission, memory budgets, batch retention and
  any queueing. Transports coordinate live shared-memory reuse and
  remote confirmation. The library owns format bounds and local errors.
- The release excludes the Arrow C interfaces, shared heap allocation,
  GPU exchange, Parquet conversion, query
  execution and full coverage of Arrow types and extensions.
- No compatibility shims or migration of earlier storage formats.

## Technical Plan

### One batch model for live and stored data

Add the `df_arrow` component in [the component registry](../../../cmake/ZComponents.cmake).
Install `<zof/ZdfArrow.hh>` and export `Z::df_arrow`. Link publicly to `df`
and privately to `fb` and `comp`. Keep codec plugins selectable at
deployment. Use [`Zdf::SeriesIOContext`](../../../zdf/src/ZdfTypes.hh#L86)
for conversion counts. Readers and writers expose `context()` as a
const reference to `Zdf::DFIOContext`, which adds rows and error.
The [native batch plan](../001_vector_schema/plan.md) covers the
subsequent migration of the Arrow representation.

```text
publisher ── Arrow IPC over a stream or shared memory ──┐
IPC file ── selected block and its dictionaries ────────┤
                                                       v
                         verify metadata and ranges → decode buffers
                                                       |
                                            normalize to Z values
                                                       |
native Z columns ── build ───────────────────────→ RecordBatch
                                                       |
                         ┌─────────────────────────────┼─────────────┐
                         v                             v             v
                   live consumer                 IPC writer     recorder
                   (in memory)                   stream/file    (Zdf store)
```

The recorder receives the same normalized batch as any other consumer.
The subscriber can also connect to an independent Arrow publisher that
has never used Zdf. The transport supplies bytes and ownership guarantees.
It handles discovery, attachment and notification. The Arrow reader
handles a schema, dictionary updates, batches and completion.

### Native API and ownership

Expose these types in `ZdfArrow`. Keep the wire schema and conversion
instructions private to the reader and writer.

| Proposed API | Contract |
| --- | --- |
| `Schema`, `Field` | Hold ordered field names, normalized [Z field types](../../../zf/src/ZfStruct.hh), dictionary attributes and compatible key/value metadata. Address columns by ordinal so duplicate names remain distinct. |
| `Array`, `Dictionary` | Provide typed read-only values, null tests and string or byte spans. A dictionary array holds signed 32-bit codes and an immutable label dictionary. |
| `RecordBatch` | Hold the schema, row count and equal-length arrays. Validate types, ranges and lengths at construction. `slice(first, count)` checks bounds and preserves each buffer's ownership. |
| `StreamReader` | Accept ordered byte ranges with their owners through `feed`. Publish the normalized schema once, then invoke a batch callback for each complete record batch. Expose `finish` for transport EOF and `cancel` for local cancellation. |
| `FileReader` | Open a bounded file or mapped region. Expose the normalized schema and batch count. Deliver an indexed `read` through the same batch callback as a stream. |
| `StreamWriter`, `FileWriter` | Open with a fixed schema and compression mode. Validate each `write` against that schema. Complete `finish` after the stream terminator or file footer has been written. Allow local cancellation. |

#### Callback lifetimes

Use the same by-value delivery pattern as
[`Zdf::CArrayFn` and `Zdf::BArrayFn`](../../../zdf_db/src/ZdfDBColumn.hh#L111-L112).
Move each complete `RecordBatch` into the callback. Keep completion and
errors separate. Decide ownership per buffer, since one column can
have borrowed offsets and an owned payload.

| Buffer delivered | Lifetime |
| --- | --- |
| Compatible raw input, including a mapped range or a `-1` fallback inside a compressed message | A read-only view valid through callback return. The reader keeps the input stable. Moving the view preserves the borrow. |
| Decompressed on demand | Move the final allocation into the batch. The callback may move it out without copying. |
| Materialized for conversion | Move the final normalized allocation in the same way. Keep temporary decode scratch private. |

If fragmented or misaligned raw data needs staging, the reader owns
the staging buffer and lends its contents through callback return.

To retain selected values, copy them during the callback, including any
referenced text, bytes or labels. To keep a whole batch or a slice,
call `own()` on that object and move it into the destination before
returning. This works for every encoding.

```cpp
using BatchFn = ZmFn<void(RecordBatch), ZmFnHeapID<"ZdfArrow.BatchFn">>;

BatchFn keep{[&saved](RecordBatch batch) {
  batch.own();
  saved = ZuMv(batch);
}};
```

Like [`ZtArray::own()`](../../../zt/src/ZtArray.hh#L605), `RecordBatch::own()`
detaches borrowed storage and leaves owned allocations in place.
Include every reachable borrowed range, including offsets, payloads
and dictionary labels. Preserve sharing within the result. Repeating
`own()` makes no further copies. An entirely owned batch can move
directly. A slice shares immutable owned backing through `ZmRef` and
inherits the expiry of any borrowed views. Owning a slice leaves
other views unchanged. Neither a move, a pause nor keeping the reader
open extends a borrow. Never post borrowed views to another worker.

An in-process producer may supply immutable owned ranges or copy
transient values synchronously into the builder. For an asynchronous
write, the caller must own the batch before moving it to the writer.
Reject a batch with outstanding borrows before accepting the write.
On export, rebase offsets, repack bits starting at bit zero and emit
only the slice's referenced value range.

Use `ZmFn` callbacks and [Z result conventions](../../../docs/framework.md).
A fallible operation returns `ZuUnion<T, ZeException>` or delivers that
result to its completion callback. Preserve underlying I/O errors.
Identify the operation, field, message or file block, and offending
row or byte offset when known. Distinguish an unsupported layout,
malformed input, numeric overflow, unavailable codec, cancellation and
I/O failure. Reject a bad batch before any consumer sees part of it.

### Import and export

At schema time, derive a conversion for each field from its wire type.
Publish a normalized schema even for an empty stream. A field that can
acquire a sentinel during conversion must permit nulls on export, even
if its input field was non-nullable. Keep user metadata that remains
true of the normalized field. Derive physical types, compression flags
and dictionary parameters from the output layout.

For each batch, verify the wire layout, decompress where needed and
apply Arrow validity before inspecting values. Bytes under a null slot
can be arbitrary. Write the Z sentinel for that slot. A valid input
equal to the sentinel also reads as null. On export derive the null
count and least-significant-bit-first validity bitmap from Z values.
An all-valid column can omit the bitmap. Clear unused bits and padding.

| Arrow input | Native interpretation | Arrow output |
| --- | --- | --- |
| Bool | Unpack into bytes with distinct false, true and unsigned byte null values | Bit-packed Bool |
| Signed and unsigned integers of 8, 16, 32 or 64 bits | Keep width and signedness. Apply [`ZuCmp<T>::null()`](../../../zu/src/ZuCmp.hh) for the target type. | Matching integer |
| Half, single and double precision | Widen to `double`. NaN means null. Preserve signed zero and infinities. | Float64 |
| Decimal32, Decimal64, Decimal128, Decimal256 | Rescale the signed coefficient to [`ZuDecimal`](../../../zu/src/ZuDecimal.hh). | Decimal128(38,18) |
| Date32, Date64 | Midnight UTC on the specified day in [`ZuTime`](../../../zu/src/ZuTime.hh). Check that Date64 represents whole days. | Timestamp(ns, UTC) |
| Time32, Time64 | Time since midnight on 1970-01-01 UTC. Reject values outside that day. | Timestamp(ns, UTC) |
| Timestamp | Convert seconds, milliseconds, microseconds or nanoseconds to `ZuTime`. Treat an absent or empty zone as UTC. Preserve the instant for a zoned value. | Timestamp(ns, UTC) |
| Duration | Scale to signed 64-bit nanoseconds with checked arithmetic. | Int64 |
| Utf8, LargeUtf8, Binary, LargeBinary | Signed 32-bit offsets and a payload. Empty spans mean null. Validate UTF-8 for text. | Utf8 or Binary |
| Dictionary of Utf8 or LargeUtf8 | Normalize the labels as text and the indices to signed 32-bit values. | Dictionary of Utf8 with Int32 indices |

Treat UTC for an unzoned timestamp as an explicit Z convention. A
publisher with local clock readings must convert them to UTC first
to preserve the instant. Never apply a second offset to a zoned
timestamp. Use wide intermediate arithmetic for negative fractions,
duration scaling and timestamp export. Report overflow before narrowing.
A duration equal to the Z Int64 sentinel becomes null.

For decimal scale `s`, the target coefficient is the input coefficient
times `10^(18 - s)`. Drop excess fractional digits toward zero. A
magnitude below one unit at scale 18 becomes zero. A magnitude above
the 38-digit limit after rescaling becomes null. Handle wide coefficients
before narrowing, including a Decimal256 that fits only after division.
Compare digit counts before multiplying or dividing to handle extreme
scales without constructing an unbounded power of ten.

Report unsupported fields at schema binding. These include native
`Int128` and `UInt128`, calendar [Interval](https://github.com/apache/arrow/blob/main/format/Schema.fbs#L377-L418),
nested fields, view layouts, extensions and dictionaries of other
value types. All Arrow decimals use the decimal rule regardless of scale.
The first release handles the flat types in the table.

### Strings and dictionary versions

Validate signed 32- or 64-bit offsets for monotonicity and bounds before
taking a span. Check the terminal offset as well as the first. Rebase
to the retained payload and reject any normalized offset above
`INT32_MAX`. A null slot can occupy bytes on the wire. Expose it as
empty and omit those bytes when rebuilding offsets. Reuse compatible
offsets and payloads independently.

Accept signed and unsigned 8-, 16-, 32- and 64-bit dictionary indices.
Skip invalid slots, reject negative or out-of-range valid codes and
check the Int32 limit before casting. A null index or a reference to
a null or empty label becomes the native null code. Preserve label
positions, duplicates and the ordering flag. Never merge two dictionaries
because their codes happen to match.

Keep one current dictionary per IPC ID within the reader. Fields sharing
an ID must agree on the label layout. A base defines a version. A delta
appends labels to an existing version. Copy raw labels needed for
later messages before releasing their source. Move decoded labels into
the version. Share immutable owned versions with batches so a retained
batch keeps its original labels. Bound the cumulative label count and payload by
the native index and offset ranges. A stream replacement installs
a new base for later batches only. Reject a delta without a base.
An all-null index array can precede its dictionary because it
references no labels.

Writers assign stable IDs for the schema and emit a base before use.
Emit only the suffix for a dictionary that extends an identical prefix.
Emit a replacement on a stream if earlier labels change. Fail a file
write that would need replacement. Test two fields in which code zero
means `XNAS` and `AAPL`, then replace only the venue dictionary and
read both retained and current batches.

### IPC metadata, streams and files

Implement the [encapsulated message format](review_sources/Columnar.html#encapsulated-message-format)
in `zdf_arrow/src`. Map the Arrow `Schema`, `Message` and `Footer` tables
and their referenced types with [Zfb](../../../zfb/README.md).
Match field IDs, scalar defaults, inline struct alignment and union
positions, including positions reserved for unsupported types.
Verify metadata before typed access. Reject unsupported discriminators
without following their payloads. Write current V5 metadata and
little-endian bodies. Report unsupported versions or byte orders
explicitly.

1. Accumulate the continuation marker and little-endian metadata
   length across input fragments. Validate lengths and alignment
   before advancing. Include metadata padding in that length.
2. Verify the FlatBuffer, message kind and body length. Check field
   node counts, row and null counts, buffer counts and every offset
   and length against the bounded body. Check additions, products
   and alignment rounding before allocating or forming a pointer.
3. Check decoded buffer extents against their field layouts, including
   bitmap sizes, fixed-width products and the final variable-length
   offset. Validate index and offset values only after these checks.
   Borrow an aligned, contiguous range only if its owner guarantees
   stability through callback return and the normalized representation
   already matches.
4. Build outgoing metadata from the buffers actually selected for
   output. Align buffers to eight bytes. Exclude trailing padding from
   each buffer length and include it in the body length. With a Zfb
   `IOBuilder`, detach the completed owner first and take the span from
   that owner.

A [stream](review_sources/Columnar.html#ipc-streaming-format) starts
with one schema. Process dictionary and record messages in wire order.
Accept a split message or several messages per input range. An idle
source leaves the reader open. A zero metadata length after the
continuation marker ends the stream. Clean transport EOF between
messages after a schema also ends it. Reject EOF before a schema,
truncated input and a second schema. A schema alone delivers no
batches. One record message of length zero delivers one empty batch.

For an [IPC file](review_sources/Columnar.html#ipc-file-format), write
`ARROW1`, alignment padding, the stream with its end marker, a matching
footer, the little-endian footer length and trailing `ARROW1`. Record
block offsets and sizes while writing. On open, verify both magic
strings, the footer extent, matching schema and metadata, and block
ranges. Resolve each required dictionary base and its deltas in footer
order, including blocks physically after the requested record batch.
Reject duplicate bases for one ID. Seek directly to the selected
record block without decoding preceding records.

### Compression with Zcomp

Use the same [per-buffer compression](review_sources/Columnar.html#compression)
for record and dictionary batches. At worker setup load each enabled
plugin by its configured path and check the returned kind. Map
`LZ4_FRAME` to `Kind::Lz4` and `ZSTD` to `Kind::Zstd`. Keep paths out
of IPC metadata. An unavailable requested codec is an explicit error.
Plain IPC needs no plugin.

- **Write.** Use the IPC `BUFFER` method and one codec per message.
  Leave zero-length buffers empty. For each other buffer check
  [`compressLen`](../../../zcomp/src/Zcomp.hh) before reserving a
  separate destination. Call `compress` on the exact input. If the
  frame is smaller, prefix it with the original byte length. Otherwise
  prefix the original bytes with `-1`. The prefix is a signed 64-bit
  little-endian integer. Include it in the stored buffer length.
  A plain message has no prefixes.
- **Read.** Skip empty buffers. In a compressed message require at
  least eight bytes for every nonempty buffer. Strip the prefix.
  For `-1`, apply the raw borrow rules to the remaining bytes. Reject
  other negative lengths. For a nonnegative length, validate the declared size and
  the encoded span before allocating. Pass only the frame, excluding
  alignment padding, to `decompress` with a disjoint destination.
  Require the returned byte count to equal the prefix exactly. Decode
  directly into the allocation moved to delivery when the layout
  matches. If conversion is required, move the converted result.
- **Limits and errors.** Enforce [Zcomp's span and codec limits](../../../zcomp/README.md#use-a-codec)
  on every codec call, including the compression bound. Check signed
  results before casting. Discard failed output and report the codec,
  buffer ordinal and error. Never interpret a failed decode as raw
  data. Keep instance and span owners alive through each call. Drain
  work on the owning worker before releasing its workspace.

### Live shared memory and teardown

A completed file and a live stream use different publication rules.
For a file, the publisher finishes the footer, then publishes the
location and exact length. Map that extent read-only with
[`ZiMMapFile`](../../../zi/src/ZiFile.hh). Resolve offsets relative to
the local mapping. Each process owns its own objects and references.
The publisher must keep the file immutable until all readers finish.
No shared `ZmHeap` arena is needed.

For a live stream, have the transport publish complete IPC messages
and supply a read that keeps each region stable. A new reader needs
the schema and current dictionaries before the first batch that
references them. A transport supporting late attachment must provide
that state or start a fresh stream for the subscriber. Arrow IPC alone
does not coordinate attachment or reuse. [ZiRing](../../../zi/README.md#shared-memory-rings)
is usable when both endpoints implement its protocol.

A local mapping cannot prevent a remote overwrite. Hold a live read
through the last callback using its bytes, including a callback that
cancels or closes the reader. Retire the read once on its owning
context when parsing and delivery finish or pending input is discarded.
If the transport cannot keep a range stable across a handoff, copy it
before posting. Retained batches and writes cannot delay input reuse.
For files, defer unmapping until active reads and callbacks have returned.
The mapping owner calls `ZiMMapFile::close()` once, including on failure
after mapping.

Follow [Zi ownership and lifecycle rules](../../../docs/io.md).
Rx and Tx each own their transport state. Post retained byte ranges
to the application worker for ordered decoding and direct batch
callbacks. Prepare outgoing buffers on the worker and post owners
and ranges to Tx. Keep codec calls and blocking file operations off
the I/O threads. Applications control admission and retention.
ZdfArrow has no internal queue of completed batches.

Once a write is accepted, its operation owns all required ranges
through partial writes and local completion. The transport retains
any backing it still needs until retirement. On cancellation or error,
stop admission and let the active callback return. Check cancellation
before the next batch even within the same feed. Drain Rx, join accepted
worker operations asynchronously and drain Tx. Settle each accepted
write once and report one terminal result. Retire dependent buffers
before allocator teardown. Local completion makes no claim about remote
processing. Data the consumer copied or took ownership of survives close.

### Heap accounting

Use named Z heaps for batch storage (`ZdfArrow.Batch`), dictionary
storage (`ZdfArrow.Dictionary`) and temporary IPC buffers (`ZdfArrow.IPC`).
Use `ZmHeap` for fixed objects and heap-tagged `ZtArray` or `ZmVHeap`
for variable storage. Keep original allocator identities on borrowed
Zi buffers and account for mapped lengths separately. Zcomp reports
its instance and workspace heaps independently.

In an isolated test, establish a baseline after setup. Own and move
a slice with a dictionary before returning from its callback. Keep it
past reader shutdown and delay an outgoing write from owned data.
Confirm that the retained ranges remain readable. Complete or cancel
the write, release the last references and drain work before comparing
[heap block counts](../../../zm/README.md#statistics) with baseline.
Check codec workspace release separately against the pre-load baseline.

## Alternatives Considered

The [reviewed design](design_draft.md#alternatives-considered) chose
one batch model for Z components and IPC. ZdfArrow pays for that choice
by maintaining the supported wire layouts and testing both directions
against an independent implementation.

### Library and ownership

| Alternative | Benefit | Reason for rejection |
| --- | --- | --- |
| Link an external Arrow runtime | Reuse existing readers, writers and type coverage. | Rejected by author: vertical integration and heap tracking require a single path through Z allocation, Zfb and Zi. An external C++ runtime also violates the dependency policy. |
| Build only a Zdf exporter | Ship the first trade export with less code. | Rejected by author: a live subscriber must be able to receive a feed directly from a shared-memory publisher without opening a database. |
| Keep separate native and IPC batch models | Optimize each layout independently. | Rejected by author: a second batch would duplicate ownership rules and could force copies even for compatible columns. Private wire metadata suffices for conversion. |
| Call the external Zstandard and LZ4 C libraries directly | Access each library's full codec API. | Rejected by author: Zcomp already supplies both frame formats, reusable worker instances and tracked workspaces. Direct integration would duplicate setup and accounting. |

### Representation

| Alternative | Benefit | Reason for rejection |
| --- | --- | --- |
| Retain Arrow values until a consumer requests Z values | Preserve distinctions such as valid NaN versus null for re-export. | Rejected by author: every consumer must receive normalized Z values on first delivery. This deliberately loses distinctions that Z sentinels cannot express. |
| Preserve every offset and dictionary index width | Borrow more mapped buffers and address larger payloads. | Rejected by author: signed 32-bit offsets and indices give consumers one layout. Import pays for conversion and rejects overflow. |
| Encode 128-bit integers as tagged Decimal256 | Carry the full integer range between peers that preserve the tag. | Rejected by author: losing the tag changes the interpretation. Every decimal follows the same `ZuDecimal` rule. |
| Convert calendar intervals to nanoseconds | Accept more SQL column types. | Rejected by author: months and local days can require calendar context. Fixed durations alone give an unambiguous elapsed time. |
| Preserve unzoned clock readings as a distinct timestamp type | Preserve the publisher's uncertainty about the time zone. | Rejected by author: the Z representation uses one UTC convention. A producer sending local clock readings must resolve them first. |

## Detailed Implementation Plan

All paths below are relative to the repository root. Create the listed
`zdf_arrow/` files and update the named existing files. There are no file
deletions, generated headers, external schema compiler steps or data
migrations. Leave Zdf, Zfb, Zcomp, Zi and their public APIs unchanged.

Use the current build directory, compiler, platform and build flags.
Keep its existing selections when adding the required component and
test roles with [zconfig](../../../docs/build.md). Reuse build artifacts.
Batch changes and rebuild incrementally at the handoffs below. Defer
rebuilding dependents until the final handoff. At each handoff audit
the changed files against [engineering priorities](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [style](../../../docs/style.md),
[framework conventions](../../../docs/framework.md) and applicable
module guidance. Repair findings before starting the next slice.
Use [ZuTest and TAP](../../../docs/testing.md) for native suites.

### 1. Share a native batch in memory

- Update [`cmake/ZComponents.cmake`](../../../cmake/ZComponents.cmake).
  Register `df_arrow` with public dependency `df` and private dependencies
  `fb` and `comp`. Public headers include `ZdfTypes.hh`. Keep wire types
  and plugin instances private. Add integration and interop dependencies
  on `comp_lz4` and `comp_zstd` when those suites land. Append `df_arrow`
  to the explicit interop list so normal builds never request a peer.
- Create `zdf_arrow/src/CMakeLists.txt` using
  [`z_add_library`](../../../cmake/ZTargets.cmake) for `ZdfArrow` with
  `ZdfArrow_EXPORTS`. Install `ZdfArrowLib.hh` for symbol visibility and
  `ZdfArrow.hh` for the public API. List the new implementation units
  here as each slice lands. The existing component loop, installation
  rules and pkg-config generator handle the target.
- In `zdf_arrow/src/ZdfArrow.hh` declare the schema, field, array, dictionary
  and batch interfaces. Expose read-only accessors, checked construction
  from owned ranges and synchronous copying of borrowed values. Declare
  [`BatchFn` and `RecordBatch::own()`](#callback-lifetimes). Add reader
  and writer declarations with their implementing slices.
  In `zdf_arrow/src/ZdfArrow_.hh` define
  shared private backing objects, checked range operations and heap IDs.
  Store an immutable span with a shared owner for owned storage.
  A borrowed span carries no reference to the reader or transport.
- In `zdf_arrow/src/ZdfArrow.cc` implement schema binding, ownership, slicing
  and value access. Start with fixed-width integers and plain UTF-8.
  Keep a stable owner per allocation, even when several arrays refer
  to it. Copy schema names and metadata at construction. Pack borrowed
  text into checked offsets and payload when copying. Implement `own()`
  on the batch and its slices by detaching only borrowed ranges.
  Track outstanding owned bytes by purpose at allocation and
  final release, including [large allocations](../../../zm/src/ZmVHeap.hh)
  that bypass size-class counters. Count mapped lengths once per mapping.
- Create `zdf_arrow/test/CMakeLists.txt` to register each unit driver below
  with `z_add_unit_tests`. In `zdf_arrow/test/ZdfArrowBatchTest.cc`, build
  a trade batch, take an interior slice and drop the producer, then the
  parent. Check addresses, values, duplicate names, zero rows, zero
  columns, nulls, lengths and final release. Move a borrowed slice
  within a callback and verify it still points into the source. Call
  `own()` twice, move it out, overwrite the source and check the saved
  values. Verify only the first call detached the borrowed bytes.

**Handoff.** Build `zdf_arrow-unit-tests` and run the `zdf_arrow-unit` suite.
Check the resolved `df_arrow` dependency graph and the staged headers.
An ordinary consumer must link without a codec plugin, an Apache
Arrow SDK or external FlatBuffers tools.

### 2. Exchange normalized columns through a plain stream

- In `zdf_arrow/src/ZdfArrowWire.hh` declare private Zfb mappings for the
  Arrow 26.0.1 [format](review_sources/Columnar.html). Record the
  upstream `Schema.fbs`, `Message.fbs` and `File.fbs` revisions beside
  their mappings. Include the schema's type and feature enums, inline
  nodes and buffer descriptors. Retain the exact union positions in
  [`Zfb::AsUnion`](../../../zfb/src/Zfb.hh). Add dictionary, footer and
  compression fields as their slices land. Keep protocol definitions
  private and independent of any generated Apache header.
- In `zdf_arrow/src/ZdfArrowWire.cc` implement verification, bounded metadata
  views and emission. Shared helpers compute padded lengths and body
  offsets. Check actual metadata defaults with independent fixtures,
  especially omitted index types and the default decimal bit width.
- In `zdf_arrow/src/ZdfArrowConvert.cc` implement the [conversion table](#import-and-export)
  for all plain columns. Extend `ZdfArrow.cc` with the corresponding typed
  accessors. Bind the conversion once per field, borrow compatible raw
  buffers and move converted storage into the batch. Extend synchronous
  copying to binary values. Build export validity while scanning
  the normalized values. Use signed wide intermediates for time and
  bounded digit arithmetic for decimal rescaling. Own any metadata whose
  wire storage expires before its schema.
- In `zdf_arrow/src/ZdfArrowStream.cc` implement both stream endpoints.
  Retain incomplete prefix, metadata and body ranges between feeds.
  Consume complete messages in order. Keep the schema fixed, process
  EOF separately from idle input and allow cancellation while waiting.
  Move complete batches into `BatchFn`. Keep source ranges stable
  through callback return even on nested cancellation. Stop before
  the next message when cancelled. Reject borrowed input to an
  asynchronous write. Move accepted owners into the pending operation
  before submitting output.
- Create `zdf_arrow/test/ZdfArrowConvertTest.cc` for each table row.
  Include integer sentinels, all three Boolean states, signed zero,
  infinities, NaN, valid and null empty spans, embedded zero bytes,
  multibyte UTF-8, large offsets, decimals on both sides of the scale
  and precision limits, dates before 1970, subsecond negative times,
  unzoned timestamps, UTC instants, duration overflow and unsupported
  calendar and native 128-bit fields. Copy transient text and binary
  spans, overwrite the descriptors and bytes, then check the retained
  offsets and payloads, including invalid UTF-8 in binary data.
- Create `zdf_arrow/test/ZdfArrowStreamTest.cc` for one-byte fragments,
  combined messages, a split at every framing boundary, retained input,
  partial writes, empty input, schema-only streams, zero-row messages
  and both legal stream endings. Compare schema, row order and every
  value with independently specified normalized expectations. Cancel
  in the first callback of a two-batch feed and verify only one batch
  arrives. Check rejection of a borrowed write and successful delayed
  completion after owning and moving the batch.

**Handoff.** Run the expanded unit suite. Compare emitted wire fields,
bitmap bits, lengths, padding and offsets with documented examples.
Inspect required bounds checks before allocation or access. Avoid
unnecessary validation of unused payloads. Completely corrupt input
terminates the local stream without a reply to the peer. Exercise safe
termination without making exhaustive rejection diagnostics a goal.

### 3. Retain dictionary versions and seek in files

- Create `zdf_arrow/src/ZdfArrowDictionary.cc` to resolve IDs, normalize
  labels and codes, and implement immutable bases, append deltas and
  stream replacements. Extend `ZdfArrowStream.cc` to apply updates before
  use. Own labels needed across messages before releasing the input.
  Preserve an old version while any owned batch references it. Compare
  labels and ordering before emitting a delta. Handle all-null input
  without reading undefined code bytes.
- Create `zdf_arrow/src/ZdfArrowFile.cc` for file opening, writing, footer
  lookup, indexed reads through `BatchFn` and explicit mapping close
  after the last active read. Reuse `ZdfArrowWire.cc`,
  `ZdfArrowConvert.cc` and the dictionary implementation. Keep footer
  indices distinct from physical record order. Finish the footer before
  publishing the file. Check every block against the published extent.
- Create `zdf_arrow/test/ZdfArrowDictionaryTest.cc`. Exercise all index
  widths, both offset widths, checked narrowing, a shared ID, distinct
  IDs with code zero, null labels and indices, repeated labels, ordered
  dictionaries, delayed definition, growth and replacement. Use boundary
  arithmetic tests for oversized offsets without allocating gigabytes.
- Create `zdf_arrow/test/ZdfArrowFileTest.cc`. Use bounded in-memory file
  images to test both empty cases and direct access to the last batch
  with dictionary blocks out of physical order. Count record decodes
  to prove earlier batches were skipped. Test file replacement refusal.

**Handoff.** Run the unit suite. Own and move a slice in each reader's
callback. Verify the saved labels after source reuse, stream dictionary
replacement and reader close. Confirm
that a failed conversion publishes no partial record batch.

### 4. Deliver live batches and exercise compressed IPC

- Create `zdf_arrow/src/ZdfArrowIPC.cc` for shared body processing in both
  readers and writers. Implement the [Zcomp contract](#compression-with-zcomp)
  for each nonempty buffer. Reuse one instance of each enabled codec
  on each worker. Use checked frame lengths. Borrow compatible raw
  buffers through callback return, including `-1` fallback. Move final
  decompressed buffers into delivery. Apply the same decoding rules to
  dictionaries and keep their versions independent of transport storage.
- Extend `ZdfArrowStream.cc` with [Zi handoffs](../../../docs/io.md),
  callback ordering and shutdown. Retain input owners across posted
  work and keep Tx progress separate from immutable byte ranges. Use
  the workload's registered allocator. Retire each transport read on
  its owning context after its final callback or discard. Copy before
  posting if the source expires sooner. Follow the [shutdown sequence](#live-shared-memory-and-teardown).
- Create `zdf_arrow/itest/CMakeLists.txt` to register the native integration
  drivers. Use the [Zcomp loading test](../../../zcomp/itest/CMakeLists.txt)
  pattern for target dependencies and build-tree module paths. Pass
  these paths only to tests using plugins. Describe selection, process
  lifetime and cleanup in `zdf_arrow/itest/README.md`.
- Create `zdf_arrow/itest/zdfarrowlivetest.cc`. Run a publisher and a
  subscriber in separate processes without opening a database. Publish a completed
  mapped file and then a live stream over reusable shared regions.
  Synchronize publication and retirement explicitly. Attempt reuse
  during the callback and verify it waits. Own and move a slice, return
  and verify the publisher can overwrite the region while the subscriber
  still holds the saved slice. Check its values after the overwrite.
  Also exercise copying before posting when reuse cannot wait. Check
  idle resumption, dictionary changes, late
  attachment with state, cancellation and shutdown during pending I/O.
  Verify one retirement on cancellation and one mapping close after
  the last active callback, including close requested inside it. Check
  cleanup after a failed footer check. Recheck the saved slice after close.
- Create `zdf_arrow/itest/zdfarrowcodectest.cc` to exchange plain, Zstandard
  and LZ4 Frame streams and files with multiple workers. Exercise
  dictionary deltas, a mix of compressed and raw buffers, zero-length
  buffers, absent plugins, exact output lengths and codec limits.
  Combine raw offsets and a compressed payload in one column. Verify
  that `own()` detaches the offsets and preserves the decoded payload
  address through the move. Check a fully owned batch moved directly
  and a raw-only callback that returns without copying.
  Exercise raw-only delivery in a fresh process with neither plugin
  available, before any successful codec load.
- Create `zdf_arrow/itest/zdfarrowheaptest.cc` for the [accounting test](#heap-accounting).
  Sum reserve balances across arenas and count shared fallback counters
  once per ID. Include a buffer larger than the allocator's largest
  cached size, a shared mapping and a delayed write. Release all owners
  and finalize codecs before the final balance check.

**Handoff.** Build `zdf_arrow-integration-tests` and run the unit and
integration suites. Use explicit notifications and bounded waits.
Verify raw addresses during delivery and retained values after reuse.
Check that cancellation drains local operations exactly once.

### 5. Verify independently and publish the interface

- Create `zdf_arrow/interop/peer/CMakeLists.txt` and
  `zdf_arrow/interop/peer/zdfarrowpeer.cc` as an independent Apache Arrow
  C++ project. Only that project locates the Arrow SDK. Build the
  peer separately from Z and record its version and available codecs.
  Give it write and check modes for streams, files and a completed
  mapped file. Use standard IPC bytes for data exchange. Keep expected
  schemas and values independent of ZdfArrow's conversion code.
- Create `zdf_arrow/interop/CMakeLists.txt` for the explicit `zdf_arrow`
  interop role. Register a Z-only driver from
  `zdf_arrow/itest/zdfarrowinteroptest.cc`. The driver invokes the external
  executable identified by `ZDF_ARROW_PEER` and checks its exit status.
  Fail an explicitly selected run if the peer or a required codec is
  missing. Never add the peer project to the Z build. Document separate
  setup, invocation and cleanup in `zdf_arrow/interop/README.md`.
- Exercise both directions for each combination of stream or file
  and plain, Zstandard or LZ4 Frame encoding. Have the peer inspect
  metadata and body prefixes so an accidentally plain writer cannot
  pass a compression test. Use compressible and incompressible inputs.
  Verify null normalization, UTC output, checked widths, dictionary
  evolution, direct file access, schema-only and zero-row cases. Include
  a peer-published mapping at a different local address.
- Create `zdf_arrow/README.md` with the supported types, known losses,
  plugin configuration, examples of immediate consumption, selective
  copying and `own()` followed by a move for mixed batches,
  and the live subscriber's transport contract. Update the
  [module list](../../../README.md), [dependency guide](../../../docs/dependencies.md)
  and [test guide](../../../docs/testing.md) with the module link, optional
  peer boundary, plugin paths and suite selectors respectively. Update
  [the phase index](index.md) with actual implementation and test evidence.

**Final handoff.** Use the configured build tree and the repository's
[build and test workflow](../../../docs/testing.md#build-and-run).
Build the three `zdf_arrow-` suite targets ending in `unit-tests`,
`integration-tests` and `interop-tests`. Run CTest with the label
expression `^zdf_arrow-(unit|integration|interop)$`, output on failure
and an error on no tests. Confirm that all three suites ran. Record
the peer version and the result of each direction and codec.

Stage an install and build a small downstream subscriber against the
installed headers and `Z::df_arrow`. Inspect the resolved component graph,
compile inputs, static archives, link commands and runtime dependencies
including loaded plugins. Verify the subscriber can run without the
peer SDK and can read plain IPC with neither plugin installed.
Distinguish Z's own C++ code and compiler runtime from external libraries.
Report any dependency-policy violation before release.

Rebuild affected dependents once. Reserve Valgrind for investigating
memory corruption and the final leak and corruption check on the
ownership, cancellation and codec cases. Run `scripts/zverify` on the
changed files, complete the implementation audit and repair any findings.
Record unexecuted checks explicitly.

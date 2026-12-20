# Shared native batches for ZdfArrow and Zdf

* **Author** — hrogers-kaldron
* **Status** — Implementation plan review concluded on 2026-12-20 after [Round 4](round_4/goldfish_review_report.md). All findings are resolved.
* **Date** — 2026-12-18
* **Revised** — 2026-12-20 for [plan verification repairs](verification.md), [heap identification](#heap-identification), [incremental Arrow dictionaries](#arrow-dictionary-updates) and [Parquet load and save](#4-load-and-save-runtime-parquet-layouts-by-range)

## Repair scope

The [December 20 repair plan](repair.md) governs the follow-up to the
[drift report](2026-12-20_DRIFT_REPORT.md). Its acceptance checks
supersede the earlier design where they differ. The original dictionary
interchange and temporal cases remain historical implementation coverage.
The repair adds no interchange scenario or temporal verification.
Allocation and ownership diagnostics use the
[existing framework telemetry](repair.md#scope-and-sequence) and final
memory checks.

## Overview

An application should be able to load two Parquet files with different
columns, reopen either dataframe by key and export its series to Arrow
using the same executable. The file and the stored frame tell the
application which columns exist. It should be able to move a range of
rows in either direction without constructing a tuple for every row.

Use [`ZfVArray`](../../../zdf/src/ZdfTable.hh#L57) to exchange a column
across bulk reads, writes, loads and saves. [`ZfVBatch`](../../../zdf/src/ZdfTable.hh#L99)
groups column references and a row count. Logical field descriptions
stay in the dataframe and format adapters. ZdfArrow decodes directly
into native columns and encodes from their spans. A separate read-only
view lets a callback inspect compatible
Arrow buffers without copying them. Zdf stores series blocks and uses
Zdb for recovery.

## The Problem

Today [ZdfArrow's record batch](../../../zdf_arrow/src/ZdfArrow.hh#L196) carries
an Arrow schema. Zdf has a [scalar frame schema](../../../zdf_db/src/ZdfDBTable.cc#L136)
and separate bulk interfaces. `ZfVBatch` carries a row count and column
references alone. Given a byte span, a consumer cannot tell whether
`2` means the number two or Boolean true. Bind that distinction once in the I/O context.
A reopened dataframe supplies its own field definitions.

The cost of crossing these interfaces grows with the number of values.
Zdf [fetches a view per column](../../../zdf_db/src/ZdfDBTable.cc#L457), then
[calls a getter for every element](../../../zdf_db/src/ZdfDBTable.cc#L263).
In the other direction, the [projected reader](../../../zdf_db/src/ZdfDBRead.cc#L55)
expects an integer series to fill an `int128_t` span. Producing an
`int32_t` column through that interface requires temporary storage and
a second pass.

An append failure can leave different series at different positions.
A later process needs to write the same range without duplicating
values already present. [Today's retry protocol](../../../zdf_db/README.md#completion-and-retry)
assumes at most one incomplete row. On reads, a fast column can finish
before another column encounters an error. Consumers need a single
answer about which rows are complete across all dataframe series.

## Goals

* **Use one owned batch representation.** ZdfArrow stream and file readers
  produce `ZfVBatch` directly. Both writers accept it directly. Preserve
  zero-copy inspection of compatible borrowed input and selective copying
  of slices. Share validation and conversion loops across both read modes.
* **Preserve runtime schemas.** Load, reopen and save supported Parquet
  layouts with different field names, orders, widths and types. Preserve
  source slots, routing fields, constants and destination mappings.
* **Select types once per column.** Bind each bulk operation to the
  column's representation and conversion. Reuse that choice across
  blocks, retries, restarts and one-row tails while the layout holds.
  Only explicit single-tuple APIs may select types per value. Neither
  ZdfArrow nor Zdf may use `ZuVArray`, including through reflected getters.
* **Read and write fixed-width ranges from the first release.** Cover
  supported integers, Booleans, floating point, decimals, durations and
  timestamps together. Decode directly into the requested column type.
  Publish a read only after every column covers the same interval.
  A failed fill publishes zero rows.
* **Make positional appends idempotent.** Append a range at a specified
  logical position. On error report progress and fail the writer.
  After operational intervention and Zdb recovery, a new process can
  resubmit a known positional append under the
  [ordered persistence assumption](../../../zdf_db/README.md#storage-and-caching).
* **Preserve logical values.** For `BoolVec`, test
  `ZuCmp<uint8_t>::null()` first. Zero means false and 1–254 mean true.
  Decode true as 1. Preserve numeric values in `UInt8Vec`.
  Round-trip signed durations as Arrow `Duration(ns)` and instants as
  `Timestamp(ns, UTC)`. Normalize signed temporal inputs during import
  so the nanosecond component lies in `[0, 1000000000)`. Only instants
  use the frame epoch.
* **Keep column storage owned.** Each `ZfVArray` has a ref-counted
  `owner` for its backing storage. Only payloads reached through
  descriptors can borrow callback scratch. Consumers must copy any
  borrowed payloads they retain.
* **Verify bulk behavior.** Check that type selection counts stay
  independent of row counts. Compare typed-span reads and reopened
  results with the original input. Check copies and retained bytes on narrow and
  wide frames.

## Non-Goals

* Migrate stored data or maintain backward compatibility with earlier
  binaries, APIs or data formats.
* Make Zdf depend on a format adapter or replace Arrow-specific
  metadata and buffer handling.
* Require a compiled tuple type for each frame, extend `ZfVField` with
  a column accessor or infer ownership from a borrowed span.
* Preserve the original encoding of Boolean true across conversions.
* Add file formats, reinterpret unmarked `Int64` values as durations
  or require range writes for symbols and variable-width values.
* Maintain a second owned Arrow batch model or compatibility shims for
  displaced APIs. Update callers and documentation together. Rewrite
  or delete obsolete tests.

## Open Questions

1. **Resolved on 2026-12-19.** The author removed the speedup requirement.
   No throughput or latency threshold applies.

## Critical User Journeys

### Inspect a stream or send its columns to a dataframe

* **Given** an aligned, uncompressed Float64 column with no nulls, a
  subscriber needs one value and a recorder needs the full batch.
* **When** the subscriber chooses borrowed inspection, it reads that
  value from the input during the callback. The recorder chooses native
  delivery and submits the resulting Zf columns to Zdf.
* **Then** inspection allocates no value buffer. The recorder can hold
  its fixed-width columns after the input is retired. Exporting them
  uses the same columns without building another batch.

### Load and reopen two different layouts

* **Given** two Parquet files with columns `id, event, price` and
  `size, event, id, price`, the application assigns the ID and time roles.
* **When** it loads each file, closes the frames, reopens by key and saves
  each frame, the same binary resolves the slots from each schema.
* **Then** the ID routes each row, the event timestamp indexes it, and
  measurements reach the intended series. Reordering columns preserves
  values and constants. The Arrow export needs no original file schema.

### Read a range into a smaller destination

* **Given** a read starting at 100, a retained head of 102, an
  earliest end of 115 and column capacities of eight and six, the common
  interval is `[102, 108)`.
* **When** a series starting at 105 joins another that covers the interval,
  its first three slots receive nulls and the next three receive values.
* **Then** both spans start empty and reach length six on success with
  `next = 108`. A failed fill leaves both lengths zero even if one column
  finished. The capacities stay eight and six in both cases.

<a id="resume-a-partially-accepted-batch"></a>

### Replay a positional append after restart

* **Given** ten values for positions `[0, 10)` in each series, the
  writer fails during the append. It reports its progress and stops.
* **When** the underlying problem is resolved, a new process lets Zdb
  recover outstanding block saves, reopens the frame and submits the
  same ten values at position zero.
* **Then** each series receives only its missing suffix. A series with
  five values receives positions 5–9. A series with nine receives
  position 9. An empty series receives all ten. A complete series
  receives no writes. Repeating the request leaves the result unchanged.

## Technical Plan

### One native representation for owned columns

```text
 Arrow IPC ⇄ ZdfArrow ⇄ ZfVBatch ⇄ Zdf ⇄ series blocks
               │         ⇅
               │       ZdfPq ⇄ Parquet
               └─ borrowed view → callback

 ZfVBatch   rows + columns
    └─ column i   ZfVArray   size + typed span + owner [+ dictionary]
```

Zf supplies the column and batch contract. Both `zdf_arrow` and `zdf_pq`
depend publicly on Zdf. Link `Z::df_arrow` for Arrow IPC. The application
defines the dataframe and chooses the producer and consumer.
A `ZfVBatch` has exactly two data members, `rows` and `columns`.
Column order is physical. Zdf binds the frame's series, Arrow binds
IPC fields and Parquet binds footer fields [in their own contexts](#column-metadata-lifetime).
Preserve original Arrow names by ordinal, including duplicates and
empty names. A name-based mapping requires exactly one match.

**Physical types.** Bind each [`ZfVArrayData`](../../../zdf/src/ZdfTable.hh#L36)
tag directly to its typed span. With a dictionary, `data` supplies the
index type and `dictionary->data` supplies the label type. A byte span
can hold either Boolean or numeric values. The logical field determines
which interpretation to use. Keep existing type code numbers stable
when adding `BoolVec`.

**Tuple access.** [`ZfSchema` and `ZfVSchema`](../../../zf/src/ZfStruct.hh#L4699)
describe tuple fields. Their vector getters use `ZuVArray` because an
element may be constructed on demand. Keep those getters and tuple
object operations separate from [native column storage](../../../zdf/src/ZdfTable.hh).
The existing scalar dataframe interface continues to use its tuple schema.

### Heap identification

Every dynamic allocation made by Z code in this plan must have a
nonempty, stable heap ID. Apply the [storage rules](../../../docs/framework.md#storage-and-lifetime)
to each slice, including tests, examples, adapters, temporary buffers
and error paths. Reuse tagged types. Names identify an allocation
purpose and never depend on a frame key, column name or batch.

* For new fixed-size owners and request objects, inherit `ZmHeap<T>`
  first on the concrete type and declare its ADL `ZmHeapID(T *)`.
  Use a named `ZmVHeap` for variable-sized raw storage, as in
  [Arrow's buffer owner](../../../zdf_arrow/src/ZdfArrow.cc#L22).
* Supply `ZtArrayHeapID` for `ZtArray`, `ZtCArray` and `ZtBArray` and
  `ZtStringHeapID` for `ZtString`. Tag the underlying array for
  `ZtScratch` and `ZtBuiltin` heap fallback. Check nested storage too.
  Reuse [`ZfVColumns`](../../../zdf/src/ZdfTable.hh#L97),
  [`Wire::List`](../../../zdf_arrow/src/ZdfArrowWire.hh#L149) and
  [Parquet scratch types](../../../zdf_pq/src/ZdfPqWrite.cc#L673)
  where applicable.
* Use [`ZmFnHeapID`](../../../zm/src/ZmFn_.hh#L33) for callbacks
  that can allocate. Give lookup tables and independently allocated
  nodes their own identities, following the [Zdf dictionary](../../../zdf_db/src/ZdfDBString.cc#L21).
  Verify the allocation behind aliases and fallback paths. A tagged
  outer object alone does not identify its dynamic members.
* When borrowing or adopting a buffer, preserve the original allocator,
  owner and release path. Never copy external storage just to tag it.

### Column capacity and published length

Add `uint64_t size = 0` to [ZfVArray](../../../zdf/src/ZdfTable.hh#L57).
It counts element slots available from the typed span's data pointer.
The span length counts published elements. Maintain
`span.length() <= size`. Each batch column must cover `rows` within
its published length. A dictionary's label column has its own length
and capacity. Bound indexes by the label length.

| Operation | `size` | `span.length()` | `rows` |
| --- | ---: | ---: | ---: |
| Submit a read destination | 1,000 | 0 | 0 |
| Deliver a short read | 1,000 | 30 | 30 |
| Deliver a failed read | 1,000 | 0 | 0 |
| Submit and complete a write of 800 rows | 1,000 | 800 | 800 |

The ref-counted `ZfVArray::owner` backs all `size` slots. For
`ZuSpan<double>` it backs the doubles. For
`ZuSpan<ZuCSpan>` or `ZuSpan<ZuBSpan>` it backs the descriptors. The
callback invoker may use scratch for the referenced bytes, for example
when decompressing a string. A consumer that needs borrowed bytes
after return calls `retain` before returning, including for an
asynchronous handoff. Retaining the column alone suffices for
fixed-width storage. Clarify the
[owner comment and constructor](../../../zdf/src/ZdfTable.hh#L56) and
require `ZmAssert_(owner_)` before installing supplied backing in the
span constructor. Default empty construction remains valid.

For a read destination use [`ZuSpan<T>{ptr, 0}`](../../../zu/src/ZuSpan.hh#L301)
with the available capacity. Reset a populated span the same way.
[`trunc(0)`](../../../zu/src/ZuSpan.hh#L327) would clear its pointer.
For a subregion set the pointer and capacity together, bounded by that
region. The caller can reuse storage after release or choose another
region for each request. Neither operation requires allocation by Zf.

### Retaining borrowed payloads

Add `template <typename Data> void retain(Data &data);` to
[`ZfVArray`](../../../zdf/src/ZdfTable.hh#L57). The caller supplies a
[`ZtCArray` or `ZtBArray`](../../../zt/src/ZtArray.hh#L1808) with a
[heap ID](#heap-identification), for example [`Zdf::CArray` or `Zdf::BArray`](../../../zdf/src/ZdfTypes.hh#L60).
Keep the Zf template independent of Zdf.
Select the physical column type once. Only `ZuSpan<ZuCSpan>` and
`ZuSpan<ZuBSpan>` require work. Every other type leaves both the
column and `data` unchanged, including dictionary index columns.

1. Sum the span lengths. Before each addition use
   `ZmAssert_(length <= INT64_MAX - total)` because
   [ZtArray reserves the high bit](../../../zt/src/ZtArray.hh#L1015).
   Leave the destination and descriptors untouched until sizing succeeds.
   Set [`data.length(total, false)`](../../../zt/src/ZtArray.hh#L1133)
   once, reusing existing capacity where possible.
2. Copy each payload in order into consecutive bytes of `data`. Repoint
   each descriptor in place to its copied range with the original length.
   Preserve nulls and embedded zeros. No terminators or further resizing
   are needed.

The descriptor array, its `size` and its `owner` stay in place. The caller needs
exclusive access to the descriptors and a destination separate from the
source bytes. Keep the destination storage alive and stable while the
updated spans are in use. Iterate exactly `span.length()` descriptors.
After a short read this covers only the filled prefix.

Extend [ZfArrayTest](../../../zdf/test/ZdfTableTest.cc) to overwrite the
original scratch after the call and verify payloads, offsets, lengths
and unchanged ownership. Cover empty input, a short fill, reused capacity
and a fixed-width column with a prefilled destination.

### Select once, operate on a span

Resolve the logical field, physical span and destination together at
binding. Compile the loops for supported types and codecs. A new field
combination changes the list of bindings at runtime. It needs no new
compiled loop. Keep the chosen operations beside the existing column
mapping in each module.

| Stage | Work |
| --- | --- |
| Bind a column | Select the typed span, null handling, conversion and read or write operations. For dictionaries include the index width, sign and label type. |
| Receive another buffer | Check the expected tags, owner, extent and slice. Refresh addresses. Rebind a changed representation only if the logical mapping permits it. |
| Enter a block or range | Invoke the bound operation. Resolve raw or compact storage at block entry. |
| Process a value | Use concrete types for validation, conversion and the codec call. No type switch, virtual getter or per-value indirect call in a fixed-width range. |

Apply this rule through short reads, one-row remainders, block changes
and read restarts. Count bound calls separately from type selections.
Keep the single-tuple APIs independent. Neither module may invoke
`ZuVArray`, even indirectly. Trace [configuration](../../../zdf_db/src/ZdfDBStore.cc#L71),
[frame metadata](../../../zdf_db/src/ZdfDBSchema.hh#L43) and
[wire metadata](../../../zdf_arrow/src/ZdfArrowWire.hh#L84) through their
actual serializers. Verify that both modules use the bound spans directly.

### Zdf range reads

Add these batch overloads to [DataFrame](../../../zdf_db/src/ZdfDBTable.hh#L127).

```cpp
void read(Offset first, ZfVBatch *batch, DFReadFn done) const;
void readBy(
  SeriesIndex index, SeriesValue key, ZfVBatch *batch, DFReadFn done) const;
void readTime(ZuDateTime time, ZfVBatch *batch, DFReadFn done) const;
```

The application defines the dataframe's series and their order. Require
one writable column per series. Series *i* fills column *i* directly.
There is no selection argument or identity mapping to build. The index
in `readBy` identifies the lookup series only. The smallest destination
capacity limits the row count. Complete once through `DFReadFn`, including
on an invalid request. Keep the existing typed-span entry points.
Both paths feed [`ReadJoin`](../../../zdf_db/src/ZdfDBRead.cc#L223).
Bind the physical types explicitly because `SeriesBuffer` and
`ZfVArrayData` number their alternatives differently.

1. The reader supplies [empty spans with capacity](#column-capacity-and-published-length)
   over exclusive, nonoverlapping writable regions. Hold the frame,
   columns and owners through completion. On admission clear `rows`.
   Bind a private writable span from each destination pointer and
   `size`. Keep the existing typed-span API's length convention.
   Use direct output columns, including for logical labels.
2. On the frame shard use the [existing range calculation](../../../zdf_db/src/ZdfDBRead.cc#L408).
   Respect the latest retained head, earliest series end and smallest
   destination capacity. The writer's turn budget does not
   limit reads. `MaxOffset` starts at the end. For
   each column fill any prefix before its series start with typed nulls,
   then subtract the start to obtain the first physical offset.
3. At [`Reader::drain`](../../../zdf_db/src/ZdfDBColumn.hh#L2498), run the
   bound loop once per contiguous segment. Decode, convert and store
   directly into the final span. For example, narrow a decoded
   `int128_t` into an `int32_t` slot after checking null and range.
   Keep the matching-type loop, cursor reuse, cold loads and cancellation
   in this reader. Hoist the [scaled decoder choice](../../../zdf_db/src/ZdfDBScale.hh#L101)
   outside the value loop. Each series may cross blocks independently.
4. Drain every launched fill, including inline completions. Recheck edits,
   repeat stale lookups and recompute intervals with the same bindings.
   Verify both count and next physical offset for every fill. Charge
   working storage and concurrent fills to [existing shard limits](../../../zdf_db/README.md#reader-limits).
   On exhaustion stop launching work and drain before reporting failure.
5. On success set `rows = outRows = inRows` and advance `next` once.
   A short interval chosen before decoding is valid. An unexpected short
   fill is an error. Keep `rows` and `outRows` zero on failure and leave
   `next` at the first undelivered position. Bytes may have changed.
   Report the series, slot, logical range, physical offset and original
   cause. Include expected and actual progress for short fills.
   Before invoking the callback, publish each batch column span with
   length `outRows`, zero on failure. Preserve its pointer, `size` and
   owner. Leave the delivered columns untouched after callback return.

For subscriptions bind the destination stores once at registration.
Reuse them for replay and [live appends](../../../zdf_db/src/ZdfDBRead.cc#L832).
Preserve callback-scoped delivery and the subscriber's existing buffer
reuse rules. Retaining storage does not prevent its producer from
overwriting it on the next fill.

### Zdf range writes

Keep the [WriteSeries mapping](../../../zdf_db/src/ZdfDBTable.cc#L396) from
source slots to destination series. Rename `Zdf::ExportMode` to
`Zdf::ConvMode` and select the conversion policy per mapping.

```cpp
ZtEnumNS(ZdfAPI, ConvMode, int8_t, Clamp, Null);

struct WriteSeries {
  SeriesIndex	destination;
  unsigned	sourceSlot;
  ConvMode::T	mode = ConvMode::Clamp;
};
```

For [bulk writer acquisition](../../../zdf_db/src/ZdfDBTable.hh#L155) pass a
borrowed layout, which may have zero rows.

```cpp
bool write(
  const ZfVBatch &layout, ZuSpan<const WriteSeries> bindings,
  ReadyFn ready, ErrorFn error);
```

Resolve each mapping's mode with its source slot and destination. Reject an unknown
mode as a binding error before creating the writer. Bind the policy
once for both range appends and typed `insertAt`. Add this overload to
`DFWriter`.

```cpp
bool write(
  Offset at, const ZfVBatch *batch, Offset first, Offset count, DoneFn done);
```

`at` is the absolute destination position within the frame.
`first, count` identify the source slice. The
caller supplies the same values for the same positions on replay.
Preserve the zero-count case. Check the layout, owners, source slice,
published lengths and destination arithmetic once before mutation.

Preserve the [admission convention](../../../zdf_db/src/ZdfDBTable.cc#L1295).
Return `false` without a callback or progress change if the writer
cannot accept the request, including when busy, stopped or failed.
Return `true` for an admitted write and invoke `done` exactly once,
possibly inline. Retain the input through use and release it before
`done`. A layout mismatch, short source, arithmetic overflow or destination
gap fails the admitted write before mutation. Report zero rows and the
error, and leave the writer failed.

**Append by position.** For each mapped series use its own
[logical end](../../../zdf_db/src/ZdfDBTable.cc#L86), including its start.
For a nonempty request let `stop = at + count`.

| Series end | Action |
| --- | --- |
| `end < at` | Report a gap at the requested position. |
| `at <= end < stop` | Skip `end - at` inputs and append `stop - end` values from source index `first + (end - at)`. |
| `end >= stop` | The range is already present. Leave the series unchanged. |

Use positions to recognize overlap. Do not read back existing values,
compare timestamps to detect duplicates or emit notifications for
skipped positions. Apply existing conversions and timestamp rules as
new values are written. Keep explicit inserts and late-event placement
separate from positional append. An insertion changes positions and
does not carry this replay guarantee.

**One bulk operation.** Bind the typed append loop for each column
once. Use the [frame shard pump](../../../zdf_db/src/ZdfDBTable.cc#L1385) and
its existing 32-row turn budget, including inline submissions. Each
series appends its range through normal [block rollover](../../../zdf_db/src/ZdfDBColumn.hh#L1659).
A block boundary can differ by column. Keep the binding through a
one-row tail. No cross-series capacity proof, speculative encoding or
switch to a row writer is required.

**Conversion results.** Reuse [`Zdf::SeriesIOContext`](../../../zdf/src/ZdfTypes.hh#L86)
across Arrow, Parquet and Zdf. Each adjusted value increments exactly
one `uint64_t` counter. Use `rounded` for lost precision with a nonzero
result, `clamped` for replacement by an endpoint, `nulled` for replacement
by null and `zeroed` for loss of all significant digits. Clamping to zero
increments `clamped`. Count each occurrence of a constant or dictionary
reference. Keep exact values and source nulls uncounted.

[`Zdf::DFIOContext`](../../../zdf/src/ZdfTypes.hh#L101) inherits those counters
and tracks `inRows`, `outRows` and `error` separately. Use `+=` to combine
disjoint conversion results without changing row progress or the error.
Keep Parquet's `conversionErrors` for decimal overflow diagnostics.

**Range adjustments.** Apply each column's bound `Clamp` or `Null` policy inline
as each value is converted. A present `UInt128Vec` value above the signed
series maximum becomes that maximum or the series null. Increment
`clamped` or `nulled` once and continue. Recognize the source null
sentinel first and leave it uncounted. Skip covered values on replay
without converting or counting them again.

For a present timestamp outside the frame's inclusive range of zero
through `INT64_MAX` nanoseconds from its epoch, increment `clamped` or
`nulled` according to the actual adjustment. The primary timestamp is always
required. Any other timestamp is optional only if the destination field
or its type carries `Optional`. Clamp a required timestamp to the nearer
endpoint in either mode. For an optional timestamp use the bound policy.
A missing required timestamp is an error. Preserve an optional null
without counting it.

**Write order.** Use the [same order](../../../zdf_db/src/ZdfDBTable.hh#L410)
for scalar writes, bulk writes and inserts. Process the indexed
`DateTime` first. Without one, lead with the first series marked
`Index`. Keep the other series in declaration order. If there is no
index, use declaration order throughout. Preserve schema slots, input
bindings and reader projections. `Keys<0>` has no role in this order.

**Late rows.** Preserve Zdf's [mixed submission algorithm](../../zdf/020_write_series/plan.md#process-a-mixed-submission-in-source-order).
For new rows in a time-indexed frame, append the primary timestamp
range first. Compare each adjusted timestamp with the current tail
as it is converted. At the first earlier value, retain it for insertion.
Append exactly the ordered prefix to the other series. Never scan the
timestamp range separately or convert the late value twice. Wait for the
[lookup and insertion](../../../zdf_db/src/ZdfDBTable.cc#L1449) to finish, count
the row once and resume the same batch in source order.

**Frame delivery.** Use the last series in [write order](../../../zdf_db/src/ZdfDBTable.cc#L975).
For an ordinary append, the last series advances only after the earlier
series have covered the same positions. Its end bounds the complete rows
visible to frame readers.
Keep the [scalar tuple notification](../../../zdf_db/src/ZdfDBTable.cc#L861).
For a bulk append, account for the newly complete prefix and clear
`m_writing` before waking followers. If the visible end advanced and
the frame has followers, use the [existing dispatch traversal](../../../zdf_db/src/ZdfDBRead.cc#L999)
to call [`FollowCtrl::notify()`](../../../zdf_db/src/ZdfDBRead.cc#L657) once
per follower for that prefix. Skip dispatch when nobody follows the
frame. No per-row tuple staging or separate range notification API is
needed.

Each follower's [pump](../../../zdf_db/src/ZdfDBRead.cc#L906) delivers buffered
rows first, then reads from its cursor to [the visible end](../../../zdf_db/src/ZdfDBRead.cc#L708)
in capacity-sized batches. Read the stored values after adjustment and
preserve dictionary labels and reader-held byte pins. Keep pause, stop,
detach and nested callback handling. A partial append exposes only the
newly complete rows. Preserve individual series notifications. Dataframe
readers need no synchronization with independent series writers. Direct
series repair emits no frame tuple.

If the usual last series is already covered, the last required write
completes the replayed prefix. Historical readers use the logical frame
extent. An entirely covered range triggers no write or notification.

**Failure and progress.** Keep each series' exclusive end reached by
the writer. For this request the number of complete rows is the
smallest covered count across the series, including positions already
present and capped at `count`. Report it in `outRows`. Also report
the destination range, per-series progress, first error and failing
series and position when known. Distinguish progress in the running
writer from completion of local block saves.

Count each position requiring a change once in `rowsSubmitted()` at
its first dispatch, including a late insertion. Advance `rowsCompleted()`
for those positions once complete and locally settled. Covered positions
contribute only to `outRows`. A fully covered replay of ten rows reports
`outRows = 10` and leaves both cumulative counters unchanged.

An append or save error makes the writer terminally failed. Stop
issuing writes, reject further submissions and
report the first error once. Release input before its single completion
callback. A later save failure must still be observable at stop without
another input completion. Report the known series and block. Supply a
source row only when the operation identifies it. Never infer it from
`outRows` or the most recent submission.
Do not undo completed blocks, resubmit internally or require a saved
writer context.

**Restart.** After intervention and [block recovery](#block-save-recovery),
the caller may replay a known positional append by submitting the original
range in a new process. First confirm the
[ordered persistence assumption](../../../zdf_db/README.md#storage-and-caching).
Use the reopened series ends even when they differ. The failed process's
counters are diagnostic only. Historical reads expose the longest logical
end with implicit nulls for shorter series, as described in
[Zdf phase 024](../../zdf/024_logical_extent/index.md).

Positional replay applies only to known appends. Unequal ends alone leave
the operation unknown. If a historical insert was interrupted or the
operation is unknown, leave the frame out of ordinary use pending
operational repair and an alignment check.

### Block save recovery

Zdb commits one row per operation. Zdf currently saves the
[header](../../../zdf_db/src/ZdfDBColumn.hh#L1430) and
[payload](../../../zdf_db/src/ZdfDBColumn.hh#L1880) separately. Keep both
tables and the header-only index load. For each save that writes both
rows, submit a [one-shot Zdb saga](../../../zdb/README.md#submission-and-terminal-outcome) with
deadline `ZuTime{0}`. The default `ZuTime{}` would permit forward replay.

1. Insert or update the typed header. Journal the series ID, block
   offset and, for an update, the previous header fields captured before
   mutation. Compensation deletes a newly inserted header or restores
   those fields. Repeating either action must be harmless.
2. Insert or update the payload as the terminal step. Hold the encoded
   block in the live saga only. Never serialize its bytes into the intent.

Zdf assigns each save an incrementing ID. Both live and recovered
sagas access the tables [bound by Zdb at startup](../../../zdb/src/ZdbSaga.cc#L641)
through the protected `phaseTable()` accessor. The deadline allows both
steps to run live. On activation, before Zdf
opens any series, [Zdb reconciles the last step](../../../zdb/src/Zdb.cc#L715)
using its journal and the target table's update number.

| Effects applied before interruption | Recovery |
| --- | --- |
| Neither | Discard the intent. |
| Header only | Compensate the header and leave the payload untouched. |
| Header and payload | Keep both and finish journal cleanup. |

Recovery never invokes the forward payload operation. No special
`complete(false)` on reload, payload scan or Zdf recovery log is needed.
Propagate ordinary open and writer preparation errors. Submit each
rolled block directly to Zdb in series order. Zdb owns backend failure
handling, durability, callback scheduling and recovery under the
[storage contract](../../../zdf_db/README.md#storage-and-caching).

Each [codec-specific index entry](../../../zdf_db/src/ZdfDBBlk.hh#L149)
inherits the payload reference from `BlkCache`. Readers use that
reference while cached and pin delivery independently. On stop, finish
the encoder and save the tail. When saves overlap, the writer and save
callbacks share a [`SaveDrain`](../../../zdf_db/src/ZdfDBColumn.hh#L498).
When stopping, the tail save takes the writer's reference. If there
is no tail save, `savedBlk()` releases it. The last owner calls
`savedBlk()` on the series shard and completes stop after save cleanup.
A tail-only save can complete stop directly. See the
[stop ordering audit](removals.md#stop-ordering).

The [live completion callback](#3-append-ranges-by-position) owns the
pending save. Invocation only records the result. The owner's destructor
always initiates cleanup, using failure if Zdb never invoked it. The journal
determines which effects survived. Keep the existing Zdb callback contract.

### Dictionary indices across formats

Match the index type at every external format boundary. Preserve the
declared integer width and signedness on import and export. When the
format packs unsigned indices in a specified number of bits, use that
width for the packed data and the smallest matching unsigned span if
indices are materialized. Bind the type once per schema or page, wherever
the format specifies it. Do not normalize indices to Int32 or scan values
to choose a type. Reject an unsupported declared type at binding.

**Never clamp a dictionary index.** Apply these rules in the existing
decode loop for every external format, regardless of conversion mode.

1. A source null stays null and adds nothing to the count.
2. For a present index, reject a negative value or one outside the
   source dictionary. Check this before interpreting any Z sentinel.
3. If a valid index coincides with the matching Z index type's null
   sentinel, leave it null and increment the count of nulled values
   once for that occurrence. Keep the index type unchanged.
4. Otherwise use the index as supplied. Propagate null labels.

Report the count of newly nulled values with the import operation.
Keep it separate from the source null count. Slicing,
Zdf label lookup and re-export see the resulting null without counting
it again.

**Zdf symbol dictionaries are append-only.** Zdf writes cannot reset,
replace or renumber a stored dictionary. [Existing codes remain valid](../../../zdf_db/README.md#symbol-column)
for every stored reference. Resolve each non-null input index against its source
dictionary, then look up the label in Zdf. Reuse the existing code or
append a new label. An Arrow IPC stream reset changes only the source
mapping.

### Arrow reads and writes

The [representation analysis](arrow_representation.md) separates
ownership from IPC layout. Replace the owned roles of
[`Array` and `RecordBatch`](../../../zdf_arrow/src/ZdfArrow.hh#L105)
with `ZfVArray` and `ZfVBatch`. Keep the Arrow view limited to read-only
inspection and slicing. Neither native direction constructs an
intermediate Arrow batch or a second list of column descriptors.

**Bind once.** On import, use the [wire tag](../../../zdf_arrow/src/ZdfArrowWire.cc#L112)
to select a native span and record the logical type, units, dictionary
ID, index type, ordering, original name and metadata in the Arrow binding.
On export from Zdf use the frame's logical fields and the physical spans.
Preserve supplied Arrow metadata when available. Select [conversion](../../../zdf_arrow/src/ZdfArrowConvert.cc#L198),
index decoding and the [typed export validity scan](../../../zdf_arrow/src/ZdfArrowConvert.cc#L322)
outside the element loops.

**Read.** Choose the delivery mode before decoding the record. Use one
record traversal and the same layout checks, null rules, conversions
and diagnostics for both destinations.

| Destination | Compatible raw values | Values requiring conversion or decompression |
| --- | --- | --- |
| Native `ZfVBatch` | Adopt an aligned allocation only if ownership, write access and lifetime permit it. Otherwise copy directly into the final owned span. | Decode into the final span. Adopt a compatible [decompressor allocation](../../../zdf_arrow/src/ZdfArrowIPC.cc#L112) while it is still writable. Use temporary wire bytes only when further conversion requires them. |
| Borrowed Arrow view | Expose the validated read-only slice through callback return. | Keep necessary decoded storage alive through delivery. Reuse the same typed conversion loops. |

A mapped file, reusable stream staging buffer or Rx region may be
read-only or recycled. Never cast away constness or install a dummy
owner. On explicit retention of a borrowed slice, copy only the selected
ranges into owned storage. Preserve [overlap coalescing](../../../zdf_arrow/src/ZdfArrow.cc#L441)
for read-only consumers. Independent writable columns require disjoint
storage. This operation is distinct from `ZfVArray::retain`, which
copies payloads reached through descriptors in an already owned column.

**Write.** Bind Arrow fields and physical types at stream or file open.
For each write validate column count, representation,
owners and published extents before emitting any frames. Require
`rows <= span.length()` and encode the first `rows` elements. Leave
the source length and capacity unchanged. Produce bitmaps,
offsets, [dictionary updates](#arrow-dictionary-updates) and [IPC body bytes](../../../zdf_arrow/src/ZdfArrowIPC.cc#L128)
within ZdfArrow. Encoding and compression still require output storage.
Keep the input stable through settlement, release it before `done` and
preserve the existing single-operation and cancellation rules.

| Logical vector | Native values and conversion |
| --- | --- |
| Integer | Preserve width and sign through 64 bits in Arrow. Translate nulls first. Apply [Zdf write adjustments](#zdf-range-writes) inline before narrowing to the signed 128-bit series value. |
| `BoolVec` | Check 255 for null before testing nonzero. Pack truth and validity separately. Emit 0, 1 or 255 on decode. `UInt8Vec` keeps numeric values. |
| `FloatVec` | Normalize Arrow floats to double, preserve signed zero and map NaNs to null. |
| `DecimalVec` | Use `ZuDecimal` and preserve Arrow's existing rescaling and null rules. |
| `TimeVec` | Convert signed durations to `ZuTime` and Zdf decimal seconds. Export Arrow `Duration(ns)`. |
| `DateTimeVec` | Convert instants to `ZuDateTime`. Apply the [epoch adjustment policy](#zdf-range-writes) on Zdf write. Export `Timestamp(ns, UTC)`. |

Select temporal units once, check signed nanosecond range on export and
leave unmarked `Int64` values numeric. In Zdf and ZdfArrow reserve
`Time` and `TimeVec` for durations. Use `DateTime` and `DateTimeVec`
for dates and date/times. Keep the existing [normalization](../../../zdf_arrow/src/ZdfArrowConvert.cc#L168)
of Date32 and Date64 to UTC midnight and Time32 and Time64 to a clock
time on 1970-01-01 UTC. Bind all four to `DateTimeVec` and export
`Timestamp(ns, UTC)`. Preserve source nulls. A present instant outside
`ZuDateTime`’s calendar range fails import before delivery.

Apply the [dictionary index rules](#dictionary-indices-across-formats)
in both directions. Preserve slice offsets and dictionary ordering.

### Parquet load and save

On [Parquet load](../../../zdf_pq/src/ZdfPq.cc#L231), expose decoded
columns as owned `ZfVArray` spans in footer order. Preserve ID routing,
constants, indexed time and original source positions. A new load appends
at each frame's current extent by default. The application can supply
explicit offsets, including zero, by frame key in `LoadOptions::positions`.
To retry an append, reuse the original offset for each key.
On [save](../../../zdf_pq/src/ZdfPqWrite.cc#L415), read the reopened
frame in series order, retaining physical widths until export policy
runs. Feed the filled prefix to the bound column
encoders in segments ending at fill or page boundaries. Keep range-change
checks and page limits. Count rows and adjustments for completed segments.

### Performance checks

For 16 columns and 32 new rows, expect 16 bound append calls when
the range fits in one turn. Count block transitions separately.
Compare one row with many rows using the same bindings. Selection
counts must stay fixed. Track segment lengths, copies and allocations.

The original ZdfArrow performance cases compared native import, direct
export and borrowed inspection at two and 16 columns with 32 and 65,536
rows. For the repair, verify retained dictionary versions across growth.
Use [framework diagnostics](repair.md#scope-and-sequence) for allocation
and release investigation.

Compare hot and cold read results with existing typed-span reads.
Check appended and replayed values after reopen on two and 16 columns,
including mixed timestamps, integers and floating-point data, staggered
block ends and observers.

## Alternatives Considered

### How modules exchange columns

| Alternative | Benefit | Rejected by author |
| --- | --- | --- |
| Keep the existing interfaces alone | Existing producers could continue supplying computed elements. | The [vector writer](../../../zdf_db/src/ZdfDBTable.cc#L457) would still fetch reflected views. A producer with only getters must supply native storage to participate in bulk operations. Keep the useful series mappings and typed-span reads. |
| Use reflected vector getters throughout | One reflection interface can describe native and computed values. | Even a single getter call per column can leave an [indirect call per element](../../../zdf_db/src/ZdfDBTable.cc#L263). The resulting view also gives no ownership guarantee. Tuple clients retain computed views. |
| Keep owned `RecordBatch` and convert to and from `ZfVBatch` | Existing Arrow callers could keep their current batch objects. | Even when buffers are shared, the adapter builds two sets of descriptors. Converting after storage has become a const byte view can also force another copy. Bind the encoder and decoder directly to Zf columns. |
| Require owned Zf columns for every Arrow read | All callbacks could receive the same object type. | Inspecting one value in a borrowed million-row Float64 column could require copying 8 MB. Keep [borrowed slices](../../../zdf_arrow/README.md#reading-and-retention) for synchronous inspection. |

### How Zdf processes a range

**Read into temporary columns and convert afterwards.** This would leave
the typed reader unchanged. For an `int32_t` destination, each integer
would first be written and read back as a 16-byte `int128_t`. Converting
in [the existing decoder loop](../../../zdf_db/src/ZdfDBColumn.hh#L2498)
avoids that extra pass and reuses the reader's block loading, cancellation
and restart handling.

**Stage each row before writing.** Even matching native values would
pass through a temporary row and [one append call per field](../../../zdf_db/src/ZdfDBTable.cc#L985).
The bound series loop consumes the supplied range directly.

**Prove all series can finish a range before appending.** This preserved
the old one-row repair limit at the cost of codec capacity predictions
and extra input scans. Positional replay handles different series ends
directly. The [earlier codec analysis](float_capacity.md) is historical.

## Detailed Implementation Plan

The paths below are relative to the repository root. Each slice includes
its tests and documentation. Files are modified unless marked **create**.
A slice passes only after its required builds, tests and checks succeed.
Record the commands, configuration and results. A missing or skipped
required check leaves that criterion unverified.
Derive tests from the agreed behavior. Legacy tests impose no requirements.
Reuse, rewrite or delete them as appropriate. Remove obsolete interfaces
and their callers in the same slice. Keep the existing shard assignments.
Slice 3 uses Zdb's internal saga tables.

### 1. Move a native batch through Arrow, Zdf and Parquet

Start with owned doubles through both Arrow directions, positional Zdf
writes and matching-type frame reads. Reopen by key before
export. Before this checkpoint, bind every supported fixed-width writer
and move all existing vector producers to native batches. Remove the
untyped writer in this slice. Slice 2 adds converted reads.

#### Native Zf columns

| File | Change and reason |
| --- | --- |
| `zf/src/ZfArray.hh` | Add [column capacity](#column-capacity-and-published-length) and update ZfArray construction and assignment. Keep `ZfVBatch` unchanged. Remove the comment about borrowing a tuple view. Implement [`retain`](#retaining-borrowed-payloads) inline. Constrain the destination to the two array families including heap parameters. |
| `zf/src/ZfStruct.hh` | For ordinary tuple fields, keep Boolean support independent of native arrays. Append `BoolVec` after existing codes. Add byte-valued view, getter, setter, field adapter, owned vector and vector traits. Map `Elem<BoolVec>` to UInt8 for nullable storage. Select Boolean semantics by the vector code. Extend `ZfVFieldGet::print` and vector scanning for nullable Boolean defaults. Extend `ZfVField_Codes` so generated accessors cover it. |
| `zf/test/ZfArrayTest.cc` | Replace the [missing-owner expectation](../../../zdf/test/ZdfTableTest.cc#L36) with subprocess abort tests as in ZfTupleTest. Cover a missing owner, length exceeding capacity, a null pointer with nonzero capacity and retention size overflow. Exercise default empty construction, owner lifetime, the two-pass copy, direct index and label spans, short fills and empty batches. |
| `zf/test/ZfVectorTest.cc` and `zf/test/ZfTupleTest.cc` | Exercise typed and runtime Boolean vector access, copy and round trip through schema metadata. Check false, true and null for the default `[0,2,254,255]` before and after restoration. Accept `[0,1,1,255]`. Verify the logical field code and unchanged existing codes. |
| `zf/README.md` and `zf/test/README.md` | Document native span access, valid column extents, owner and callback lifetimes, and focused regression coverage. |

**Column construction.** Default an empty column to zero capacity.
Keep the [two-argument constructor](../../../zdf/src/ZdfTable.hh#L67)
for populated columns, setting `size` to the supplied span length.
Add an overload taking `(span, owner, size)` for empty or partially
filled storage. Preserve the declared capacity in copy construction
and assignment. Set it when installing a span directly in ZfVArray,
including Arrow adoption and Parquet load. For decoded columns use
the decoded element count unless extra slots are explicitly available.

In ZfArrayTest copy and assign partially filled columns. Check pointer,
length, capacity and ownership. Verify a backed empty destination keeps
its pointer and that `retain` ignores unused descriptors.

**Nullable Booleans.** In ordinary tuple defaults, Arrow and Zdf,
test the byte sentinel 255 before interpreting nonzero as true. Reuse
the unsigned byte vector formatting and scanning conventions for null.
Existing spans can expose any true byte from 1 through 254. Leave
source storage untouched. When decoding into new Boolean storage,
emit 0, 1 or 255. Fold conversion into the existing loop. For round
trips compare truth and nullability for `BoolVec`, and exact numeric
values and the null sentinel for `UInt8Vec`.

**Input validation.** Reject malformed external extents through the
existing error channel before constructing owned columns. For supplied
backing assert the owner, `span.length() <= size` and a data pointer
when `size` is nonzero. Keep the retention assertion for internal
length overflow.

A null [dictionary pointer](../../../zdf/src/ZdfTable.hh#L32) means direct
values. Every dictionary-encoded column has a non-null dictionary,
including a column with zero labels.

Keep the [native sentinel convention](../../../zdf/src/ZdfTable.hh#L34).
Apply the [import rules](#dictionary-indices-across-formats) before
publishing native indices. No separate native validity bitmap is needed.

Native producers must supply either a null index or an index in range
for the associated dictionary. Preserve this precondition when changing
indices or replacing labels. Consumers skip null indices and use the
remaining indices directly.

#### Column metadata lifetime

* Zdf retains its [frame schema](../../../zdf_db/src/ZdfDBTable.hh#L110).
  Resolve bulk operations from the frame, slot mapping and native span
  tags. Retain the resolved operations through writer use. A read uses
  frame order and the caller's destination tags.
* Arrow retains logical fields and wire details in its reader or writer
  binding. Copy field names and metadata bytes at writer open. A native
  batch can outlive the reader through its column owners. Callers that
  need names or logical types later must also retain that information.
* Parquet keeps [footer fields](../../../zdf_pq/src/ZdfPqWire.hh#L73)
  and source ordinals in the load context. Use the scalar frame factory
  for frame creation only. On save bind from the reopened frame.

Test replacing a layout with fresh storage after binding. Verify that
owned native values and dictionary labels remain accessible by typed span
after reader close. Exercise Boolean and numeric byte columns with the
same physical tag and different logical fields.

#### Arrow native batches and borrowed views

| File | Change and reason |
| --- | --- |
| `zdf_arrow/src/ZdfArrow.hh` and `zdf_arrow/src/ZdfArrow.cc` | Include `ZfArray.hh`. Remove public `ZdfArrow::Schema`, `SchemaRef`, `Field` and the owned `Array` and `RecordBatch` APIs. Use Zf batches for native I/O. Keep Arrow buffers, field metadata and read-only views with slicing and selective retention. |
| `zdf_arrow/src/ZdfArrow_.hh` | Share allocation and type checks, including alignment, write access and `ZuDateTime`. Accept every Boolean byte without a validation scan. Preserve the owner when transferring a writable allocation. |
| `zdf_arrow/src/ZdfArrowWire.hh` and `zdf_arrow/src/ZdfArrowWire.cc` | Bind each wire layout to a native column ordinal in private `Wire::Binding`. Use it for schema frames, footer encoding and schema comparisons. Expose the bound index type in reader metadata. Bind dictionary IDs to [shared slots](#arrow-dictionary-updates). Keep original names, metadata, IDs and ordering by ordinal. Separate instant, duration and numeric tags while preserving date and time-of-day normalization. |
| `zdf_arrow/src/ZdfArrowIPC.hh` and `zdf_arrow/src/ZdfArrowIPC.cc` | Change the record, decode and encode contracts to use the selected destination or a native source column and count. Let the body reader transfer writable decompression storage before it becomes a const byte view. Keep bounds, alignment and codec checks in one place. |
| `zdf_arrow/src/ZdfArrowConvert.cc` | Bind width, temporal units and index conversion once. Count source nulls in the decoding loop. Decode into the selected destination and encode from typed Zf spans. Preserve Boolean nulls and report invalid input at the original row. |
| `zdf_arrow/src/ZdfArrowDictionary.cc` | Use the bound slot for each encoded column and the reader hash for incoming dictionary messages. Replace the temporary `Columns` list and `RecordBatch::make` in the record loop with direct delivery to the chosen destination. Replace full dictionary concatenation with [incremental label storage](#arrow-dictionary-updates). Batches and owned slices retain published versions through `ZmRef`. |
| `zdf_arrow/src/ZdfArrowStream.hh` and `zdf_arrow/src/ZdfArrowStream.cc` | Select the callback mode when constructing a reader. Bind the common writer at `open` from Arrow fields and a native layout. Retain input only for `write` through settlement in `submit` and pending state. Replace writer label comparisons with [counts and explicit resets](#arrow-dictionary-updates). Preserve fragmented input, Rx retirement, cancellation and asynchronous output settlement. |
| `zdf_arrow/src/ZdfArrowFile.cc` | Route indexed reads through the same destination selection and file writes through the common native writer. Keep the mapping live through callbacks, even on inline close. Preserve footer offsets. Reject dictionary resets in files. |
| `zdf_arrow/test/ZdfArrowTest.hh` | Build shared fixtures from explicitly owned Zf columns. Supply borrowed wire input separately so tests can detect accidental ownership or copying. |
| `zdf_arrow/test/ZdfArrowBatchTest.cc` and `zdf_arrow/test/ZdfArrowDictionaryTest.cc` | Check duplicate names, empty batches, slicing, owner release, selective copying, overlapping read-only ranges, shared dictionaries, null labels and invalid indices on IPC import. |
| `zdf_arrow/test/ZdfArrowConvertTest.cc`, `zdf_arrow/test/ZdfArrowStreamTest.cc` and `zdf_arrow/test/ZdfArrowFileTest.cc` | Exercise both read modes and direct native writes. Test all 256 input bytes under both logical types. Check durations, instants, integers, units, overflow, dates, nulls and reopen. |
| `zdf_arrow/README.md` | Replace the old batch API and temporal table. Show opening from an empty typed Zf batch and Arrow fields, native reads and writes, borrowed inspection, slice retention, dictionary extension, explicit stream resets and callback payload lifetimes. |

**Arrow dictionary indices.** Use the [declared index type](../../../zdf_arrow/src/ZdfArrowWire.cc#L161)
for both read destinations. Delete the [fixed Int32 conversion](../../../zdf_arrow/src/ZdfArrowConvert.cc#L260)
and the [hard-coded signed four-byte schema field](../../../zdf_arrow/src/ZdfArrowWire.cc#L287).
Derive the emitted type from the opening index span. Use its width for
body sizes, alignment and slice arithmetic. Keep UTF-8 byte offsets and
IPC dictionary IDs independent of the index type.

Use `Zdf::SeriesIOContext` for record conversions. Stream and file readers
and writers expose `const Zdf::DFIOContext &context() const`. Start at zero
for each stream or opened file. On read count verified input rows, then
add adjustments with `+=` and advance `outRows` before either delivery
callback. Leave the IPC null count unchanged when validating the bitmap.
On write count admitted rows and advance `outRows` after acknowledgement
of the batch. Preserve progress on failure. Framing adds no rows.

Round-trip signed and unsigned 8-, 16-, 32- and 64-bit indices through
stream and file I/O. Check the actual IPC schema, typed span and sliced
values, including a zero-row opening batch. With 256 labels, import
UInt8 indices `[254, 255, null, 255]`. Require `[254, null, null, null]`
and exactly two newly nulled values in both read modes. Check that
label lookup and re-export preserve those nulls. With only 255 labels,
import a null followed by a present 255. Report the second row as an
invalid reference and withhold the batch.
With UInt16 indices and 256 labels, 255 still selects label 255.
Separately check a native sentinel null and a null label.

**Dictionary delivery.** Before Arrow supplies the first dictionary,
use a shared immutable empty label column for native dictionary storage.
The existing index check accepts null indexes and rejects every non-null
index against zero labels. No all-null scan or extra flag is needed.
Leave the [bound slot](#arrow-dictionary-updates) without a current version
until a base arrives. Reject deltas until then. An empty base counts as
a version. In ZdfArrowDictionaryTest retain an all-null batch across
the first base and verify its dictionary stays empty. Cover zero rows,
an invalid non-null index and a delta before the base.

**Arrow fields.** Use an Arrow-local `Metadata` view with
`ZuSpan<const FieldMeta> fields` and `ZuSpan<const KeyValue> keys`.
Each `FieldMeta` supplies `ZuCSpan name` and `int type` (a logical vector
code), optional key-value pairs, `bool ordered = false` and a trailing
`int indexType = -1`. On read, `-1` identifies direct storage. For a
dictionary, `type` describes the labels. Set `indexType` from the
[bound width and signedness](../../../zdf_arrow/src/ZdfArrowWire.cc#L159)
to the matching [integer vector code](../../../zf/src/ZfStruct.hh#L231).
Publish it with the schema and preserve it in views and retained slices.
Keep input dictionary IDs private to the reader.

Supply one field per column in ordinal order. For a Zdf export, take
names and logical types from the frame in output order. The keys may be
empty. Use ordinal dictionary IDs on output. `indexType` describes reader
output only. Writers derive it solely from the opening column's physical
index span, even when forwarding metadata from a reader.

**Open from a batch.** StreamWriter and FileWriter share these signatures.

```cpp
Result<> open(const ZfVBatch &layout, Metadata metadata,
              int compression, DoneFn done);
Result<> write(ZmRef<const ZfVBatch> batch, DoneFn done,
               ZuSpan<const unsigned> resetDictionaries = {});
```

Derive normalized wire tags from Arrow fields and physical column tags
by ordinal. Bind dictionary presence, index and label types directly
from the columns. Reject incompatible fields, ordering on direct fields
and unsupported extensions before opening output. A typed zero-row batch
suffices. Opening reads no values and emits only the opening IPC framing
and schema. To send the first batch, call write after open settles.

Copy names, field information and all key and value bytes into the
[writer binding](#column-metadata-lifetime) before open returns. Keep
the binding through stream completion or file footer generation. Retain
no references to the opening layout, its columns or values.

Round-trip an empty name, two fields named `price` and a unique name
through streams and files. Verify original names and values by ordinal.
A consumer requesting a field by name can bind only if there is one
match. Use the [repair metadata checks](repair.md#d--batch-ownership-and-arrow-metadata)
for the name match counts, delayed acknowledgement, schema-only metadata,
records from new storage and the footer. Release the opening layout
and overwrite its names and metadata backing storage before acknowledgement.
For retained asynchronous submissions, own the batch header with
`ZmRef<ZfVBatch>` on the heap and preserve the backing owners and borrowed
bytes through completion, including error exits.

**Read.** Give SchemaFn the signature `void(Metadata)` and expose
`Metadata FileReader::metadata() const`. Publish the Arrow fields even
with no records. The views borrow the reader binding through the stream
schema callback or until file close, respectively. Copy metadata needed
later. Keep active callbacks valid through inline close.

Open a schema-only stream and file with three UTF-8 fields, one direct
and two unordered dictionaries. Omit `indexType` from writer input.
Check `SchemaFn` and `FileReader::metadata()` before any record. All
three fields must report `StringVec` and `ordered == false`, with
`indexType` respectively `-1`, `UInt8Vec` and `Int16Vec`. Check the
reader metadata in the signed and unsigned round trips above too.

Deliver only complete batches to BatchFn with signature
`void(ZmRef<ZfVBatch>)`. Overload the StreamReader constructor and
FileReader::read with `ViewFn` in place of BatchFn. Define ViewFn as
`ZmFn<void(const BatchView &), ZmFnHeapID<"ZdfArrow.ViewFn">>`.
Preserve existing read-only access through the views to Arrow metadata,
row count, columns, typed values, nulls, strings, bytes and dictionaries.
On BatchView provide `Result<BatchView> slice(uint64_t first, uint64_t count) const`
and `Result<BatchView> own() const`. A slice inherits the backing lifetime.
Borrowed data expires on callback return. Calling own on a slice retains
only its selected ranges in a read-only view with stable backing and
dictionary versions. Retain the view's Arrow metadata as well. Coalesce overlapping borrowed ranges.

Check incoming offset bounds and ordering once before accessing each
range, including null slots. Keep the existing import conversions and
null rules. Use converted values directly without rescanning them.

**Import validity.** Remove the [per-row bitmap prepass](../../../zdf_arrow/src/ZdfArrowConvert.cc#L264).
Check the bitmap extent before access. An absent bitmap requires zero
declared nulls and needs no scan. For a supplied bitmap, read each
presence bit once in the existing conversion, index or variable-length
loop. Use it both to handle the value and to count source nulls. Compare
the count with the IPC declaration once before delivery. A null label
or a newly nulled index leaves that source count unchanged.

Only when the raw path has no value loop, use a bulk population count
on the supplied bitmap, masking unused bits in the last byte. A declared
zero alone cannot justify ignoring a supplied bitmap. Withhold the
batch on mismatch in either delivery mode.

Exercise nine rows with an omitted bitmap, an explicit all-present
bitmap and a source null in the last row. Vary padding bits. Reject a
missing required bitmap and a count mismatch, including a declared zero.
Check identical values and errors in both modes. Verify one presence
test per converted row with a bitmap, no separate scan and no value
visits solely to count bits on raw input. In the UInt8 example above, verify the
bitmap check accepts one source null and `nulled` increases by two.

**Temporal import.** For valid Arrow durations and timestamps, normalize
signed values in the conversion loop for both read modes. When splitting a signed total
into seconds and nanoseconds, [adjust a negative remainder](../../../zdf_arrow/src/ZdfArrowConvert.cc#L180)
by subtracting one second and adding 1,000,000,000 nanoseconds.
Preserve the total. For example, −1 ns imports as `(-1, 999999999)`.
Keep time-of-day bounds unchanged.

Check wire validity before converting a date or timestamp. Preserve
wire nulls. For a present value, if the existing calendar conversion
[returns a null instant](../../../zu/src/ZuDateTime.hh#L1147), report
conversion overflow with the row before either callback receives the
batch. Use that result directly without recomputing Julian days.
Test Date32 at `INT32_MAX`, extreme timestamp seconds, the reserved
day, its adjacent valid day and a source null in both read modes.
Keep the export nanosecond check and Zdf epoch policy separate.

**Write.** Check the physical layout against the bound Arrow fields by ordinal.
Accept new addresses with matching types. Reject a mismatch synchronously
through Result without a completion, dictionary update or new sink output.
Retain accepted input through settlement and release it before done.
The caller keeps values unchanged and must copy borrowed payloads before
an asynchronous handoff. A dictionary index span is numeric, so `retain`
on it leaves labels alone. Keep label bytes stable through settlement.
Use [explicit resets](#arrow-dictionary-updates) for whole-dictionary
replacement in streams.

Check non-null decimal coefficients with `ZuDecimal::valid` while
building validity. Require `0 <= nsec < 1000000000` for non-null
instants. For signed durations use `ZuTime::nanosecs()`. Check each
wide total once before narrowing to signed 64-bit nanoseconds.
Keep frames, offsets and dictionary changes local until every column
encodes successfully.

**Text and binary.** In the read and write loops validate UTF-8 per
non-null text value, including new labels. Leave binary opaque. Bound
offset storage before allocation and require `length <= INT32_MAX - total`
before adding payload bytes to Int32 offsets. Keep the reader's
[combined count and payload limits](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L16)
when applying deltas. On write validate only the labels being emitted.
Skip rescans of generated offsets.

In ZdfArrowConvertTest import −1 ns as both a duration and a timestamp.
Check `ZuTime` and `ZuDateTime::as_time()` for `(-1, 999999999)` and
verify both export as −1 ns with their respective wire tags. For native
duration input, also check that `ZuTime{0, -1}` exports as −1 ns. Reject
a native instant supplied with a negative nanosecond component.

Cover coefficient overflow, malformed text and labels, and cumulative
offset overflow. Check the original row or label position for value
errors. In ZdfArrowStreamTest
fail the last column after staging a dictionary delta. Verify no new
output and a successful corrected retry that still sends the delta.

In ZdfArrowStreamTest and ZdfArrowFileTest open from a typed empty batch,
release it and overwrite the source metadata before delayed settlement.
Check schema-only output, names and field metadata through stream
readback and the file footer. In a separate run write compatible columns from new storage. Reject both
direct-to-dictionary and dictionary-to-direct changes without new output.
For both ZdfArrow and Zdf test a write with spare capacity. Reject a row
count exceeding the published length even when it fits the capacity.
After a successful write verify that the caller can reuse the unchanged
backing and capacity once the writer releases the input.
In ZdfArrowFrameTest open with fields from the reopened frame and its
native layout. Write the batch directly with no optional keys.

Migrate the Arrow drivers listed in slice 5 in this first slice so every
caller builds when the old batch and schema APIs go away. Extend the independent
wire checks and performance coverage in slice 5.

#### Arrow dictionary updates

**Arrow IPC writer.** The `resetDictionaries` argument belongs only to
Arrow IPC output. Neither `ZfVBatch` nor the Zdf write APIs carry a reset.
Replace the [label comparison](../../../zdf_arrow/src/ZdfArrowStream.cc#L322)
and [retained dictionaries](../../../zdf_arrow/src/ZdfArrowStream.hh#L37)
with the last emitted label count indexed by column ordinal. Use the
ordinal directly for counts, staged changes and reset flags. An absent
entry means no base has been emitted. A count of zero means an empty
base has been emitted. Read the new count from the published length of
the submitted dictionary's label span.

The producer supplies the full current dictionary. Existing indices
keep their meanings until an explicit reset. For a stream write,
`resetDictionaries` lists the dictionary column ordinals to reset in
that batch. Read the list during the call. Reject unknown or direct
columns and any file reset before emitting output. A reset affects
only the named dictionaries and replaces each one in full.

| State for one ID | Message before the record batch |
| --- | --- |
| First use, including zero labels | Emit the full base with `isDelta = false`. |
| Explicit stream reset, regardless of count | Emit the full replacement with `isDelta = false`. |
| Same count without reset | Emit no dictionary message. |
| Growth without reset | Emit only `[oldCount, newCount)` with `isDelta = true`. |
| Shrinkage without reset | Reject the write before output. |

Stage counts with the encoded frames. Commit them only after all columns
encode successfully. A rejected write leaves the previous counts in place.
Release the batch and labels before `done`. Never compare prior label
bytes or retain them between writes.

**Reader ID lookup.** Follow the [Zdf dictionary hash](../../../zdf_db/src/ZdfDBString.cc#L21)
for incoming IPC IDs. Use the key-value form of `ZmHash` with separate
hash and node heap IDs.

```cpp
using DictIDs = ZmHashKV<int64_t, unsigned,
  ZmHashID<"ZdfArrow.DictIDs", ZmHashHeapID<"ZdfArrow.DictIDs.Node">>>;
```

At schema binding, create the hash on the first dictionary field. Keep
it in the reader's [heap-identified](#heap-identification) dictionary
state through close. Transfer ownership of that state when opening a
file. The [hash itself](../../../zm/src/ZmHash.hh#L681) stays in place.

Use `findPtr` as in [Zdf](../../../zdf_db/src/ZdfDBString.cc#L183) so a hit
on slot zero is distinct from a miss. For a new wire ID, append one slot
to a [`Wire::List`](../../../zdf_arrow/src/ZdfArrowWire.hh#L149) and map
the ID to its slot number. Each slot holds the label layout and current
dictionary version. Reuse the slot on a hash hit and check the common
label tag and ordering there. Replace the [scan of preceding fields](../../../zdf_arrow/src/ZdfArrowWire.cc#L165).
Keep index width and signedness per field. Store the slot number in
each dictionary field's `Wire::Layout`. Sparse IDs cost one entry each.

For each [dictionary message](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L47),
look up the ID once. Reject an unknown ID and apply a valid update to
that slot. Remove the [linear `find`](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L10)
and its [declaration](../../../zdf_arrow/src/ZdfArrowIPC.hh#L58). The
[record loop](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L96) reads the
current version directly by slot. Fields sharing an ID see the same
updates. Earlier batches retain their published versions.

**Reader storage.** A full stream replacement starts fresh storage
for that ID. Reject a second base in a file. For a delta, replace
[`appendLabels`](../../../zdf_arrow/src/ZdfArrowDictionary.cc#L16)
with an append of the new labels only. Never recopy earlier label bytes,
rebuild earlier offsets or revalidate the prefix. Keep running label and
payload counts for the combined limits.

Reuse the [dictionary heap ID](../../../zdf_arrow/src/ZdfArrow.cc#L58)
for the reader's owned byte blocks and published descriptors.

Before adding new labels, check the combined count and validate the
incoming offsets, payload bounds, UTF-8 of present labels, declared
null count and combined normalized byte extent. Use the input offsets
directly where possible. Use `ZtScratch` with a named heap fallback if
normalization needs temporary offsets. Skip physical bytes for nulls
and copy each present suffix label directly into a stable owned block.
Reuse the tail block's free capacity and start another block when
necessary. The [dictionary repair](repair.md#c--dictionary-growth)
publishes only final descriptors after successful validation.

Once the new bytes are stable, form descriptors for the added labels
in the unused tail of the contiguous descriptor array. Publish a fixed length for each
version. Grow descriptor capacity geometrically. Only when that capacity
is exhausted, copy the existing descriptors into a larger allocation.
Keep the backing blocks shared. A retained version pins its own descriptor
storage and backing blocks through `ZmRef`. Never resize a published
span or overwrite its elements. Release the reader's old version on
extension, replacement or close.

**Coverage.** Update the [stream replacement fixture](../../../zdf_arrow/test/ZdfArrowDictionaryTest.cc#L77)
to request a reset when changing `XNAS` to `XNYS` at the same count.
Verify that an earlier retained batch and owned slice still see `XNAS`.
Reuse the writer's input storage at `done`. Check that a subsequent
extension sends only the new labels relative to the reset count.
Cover an empty base, unchanged count, unannounced shrinkage and file
reset rejection. Verify that [different IDs](../../../zdf_arrow/test/ZdfArrowDictionaryTest.cc#L95)
advance independently and failed encoding leaves the counts unchanged.

Bind sparse IDs, including an ID shared by fields with different index
widths. Verify one slot per distinct ID, one hash lookup per dictionary
message and zero ID lookups in record decoding. Check both fields see
the same delta and stream replacement. Reject an unknown message ID
and conflicting ordering on a shared ID.

Feed a base and successive single-label deltas across byte and descriptor
capacity changes. Retain the first batch and a middle slice. Check their
lengths, values and label byte addresses after growth, reset and close.
Require zero prior payload bytes copied and linear total descriptor work
across the sequence. Verify that releasing the last references frees the
backing storage. Use the [allocation and copy probes](#performance-checks).

#### Zdf positional writes and load migration

| File | Change and reason |
| --- | --- |
| `zdf/src/Zdf.hh` and `zdf/src/Zdf.cc` | Split scalar object access from native batch binding in `Mapping`. Delete the view union, vector getter and untyped batch arguments. Bind concrete source and writer operations and replace the per-row insert switches. Carry source offsets and frame progress across mixed types and queued turns. Preserve `WriteSeries` slot order and use the [final-series trigger](#zdf-range-writes) to wake followers once per newly completed prefix. |
| `zdf/src/ZdfTypes.hh` | Rename `ExportMode` to `ConvMode` and append the defaulted `mode` to `WriteSeries`. Remove the recovery fields from `DFWriteContext` as detailed below. Report the destination interval, first failure and per-series progress. Preserve logical field types, including Boolean on byte storage. |
| `zdf/src/ZdfSeries.hh` | Append each missing span through its bound fixed-width encoder. Preserve bindings through staggered block rollover and one-row tails. Expose the end reached on success or error. |
| `zdf/src/ZdfScale.hh` | Bind the Raw, Price or Nano loop at block entry. Preserve the direct timestamp offset path and per-value representability checks. |
| `zdf/src/ZdfStore.cc` | Rename the enum implementation to `ZtEnumImplNS(ConvMode)`. Preserve reopened series ends. A caller replaying a known append can complete unequal tails. The guard for a partially applied historical insertion lasts for the open frame. |
| `zdf/src/ZdfRead.hh` and `zdf/src/ZdfRead.cc` | Rename [DFReadDoneFn](../../../zdf_db/src/ZdfDBRead.hh#L39) to `DFReadFn`, retaining `void(const DFReaderContext &)`. Feed the existing join directly in series order. Build private fill spans from `data()` and `size`. Publish lengths together on completion. Start with matching representations and share position tracking with typed-span reads. Route bulk dispatch through `FollowCtrl::notify()` and keep `onTuple` for scalar writes. |
| `zdf/test/ZdfTest.cc` | Migrate the explicit callback type with all read and scan declarations and definitions. Verify frame order, capacity limits and a single completion on error. |
| `zdf/src/ZdfTest.hh` | Split shard-local counters for binding, buffer refresh, getter invocation, bound calls and copied bytes. Keep probes inside `Zdf_TEST`. |
| `zdf_pq/src/ZdfPqWire.hh` and `zdf_pq/src/ZdfPqRead.cc` | Keep decoded blocks and outcomes in stable ref-counted storage. Expose owned spans over the decoded blocks. Preserve page and row-group limits and reuse slots only after consumption. |
| `zdf_pq/src/ZdfPq.hh` and `zdf_pq/src/ZdfPq.cc` | Remove the vector tuple factory. Bind footer fields by ordinal to native column tags. Carry `LoadOptions::modes` into the series mappings by footer slot. Preserve frame keys and source coordinates for diagnostics. Remove `LoadOptions::restart`, `LoadIssue::writer` and the failed-row skip. Add `LoadOptions::positions` and default omitted keys to `DataFrame::count()`. |
| `zdf_pq/src/ZdfPqWrite.cc` and `zdf_pq/itest/zdfpqpersistencetest.cc` | Replace the single save mode with per-column modes. Migrate the export binding, probe and persistence fixtures with the public declaration. |
| `zdf/test/ZdfWriteSeriesTest.cc` and `zdf/test/ZdfStoreTest.cc` | Replace reflected vector fixtures and benchmark inputs with owned native columns. Test changed addresses, invalid slices, all 256 input bytes under both logical types, explicit ranks and positional replay. |
| `zdf_pq/test/ZdfPqLoadTest.cc` and `zdf_pq/README.md` | Migrate mode arguments and document column order and defaults. Show how the application records each frame's `count()` and passes the same `positions` on the first load and on retry. Remove writer snapshots and failed-row restart examples. Keep source diagnostics and test late inserts separately. |
| `cmake/ZComponents.cmake`, `zdf_arrow/test/CMakeLists.txt` and `zdf_arrow/test/ZdfArrowFrameTest.cc` | **Create** `ZdfArrowFrameTest.cc`. Add `db_mem` to `Z_ROLE_DEPENDENCIES_unit_df_arrow` and register a serial in-memory round trip with `ZdbMem`, `ZiTest` and `Z::df_arrow`. Write native reader output directly to Zdf and pass the reopened frame's batch directly to the Arrow writer. Link `ZdbMem` only on the test executable. |
| `zdf/README.md`, `zdf/EGM.md` and `zdf/src/EGM.md` | Replace reflected vector examples and descriptions with acquisition, input ownership, typed submission, completion and recovery rules. |
| `docs/framework.md` and `docs/z_stl_boost_folly_bde_rust.md` | Direct bulk callers to native columns and distinguish them from computed reflection views. |

In the bulk `DataFrame::write` overload and its mapping constructor,
replace the source schema pointer with the [native layout](#zdf-range-writes).
Resolve each `(destination, sourceSlot, mode)` synchronously in the
[existing mapping loop](../../../zdf_db/src/ZdfDBTable.cc#L396). Use the destination
series for logical semantics and `layout.columns[sourceSlot]` for the
physical span and any dictionary tags. Leave routing slots unmapped.
Retain the frame and bound operations. Acquisition neither reads values
nor retains the layout or its columns. On each write refresh addresses
and owners and reject incompatible layouts before mutation.

**Scalar selection.** [`FrameWriter`](../../../zdf_db/src/ZdfDBTable.hh#L625)
selects the direct path at acquisition for a nonempty reflected object
whose reflected fields use supported fixed-width types. The schema,
field count, first write slot and concrete codec writers must match, and the writer
must have no external timestamp provider. Runtime tuples, external
timestamp providers, variable-width fields and other compatible
bindings use runtime mapping. The direct path invokes each reflected
getter once in frame write order and stages converted values before
dispatch. A conversion failure stops staging before any series append.
Both paths retain the same tuple lifetime and deliver successful writes
to live subscribers. See [Zdf phase 022](../../zdf/022_native_appends/index.md).

**Parquet starting positions.** In [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh#L26)
define the following types in `ZdfPq` and add `LoadPositions positions`
to `LoadOptions`.

```cpp
struct LoadPosition {
  Zdf::FrameKey key;
  Zdf::Offset   at;
};

using LoadPositions =
  ZtArray<LoadPosition, ZtArrayHeapID<"ZdfPq.LoadPositions">>;
```

Move the options into the import as today. Seed a load-local hash of
[per-key cursors](#4-load-and-save-runtime-parquet-layouts-by-range)
in one pass over `positions`. Key it by the pair of namespace and frame
name. Use `ZmHashID<"ZdfPq.Cursors", ZmHashHeapID<"ZdfPq.Cursors.Node">>`.
Reject duplicate keys while seeding. An empty collection requests the
default for every key. An explicit zero is a valid starting position.

**Per-column Parquet modes.** In [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh#L26)
define `ConvModes` as
`ZtArray<Zdf::ConvMode::T, ZtArrayHeapID<"ZdfPq.ConvModes">>`.
Add `ConvModes modes` to `LoadOptions` and replace the scalar mode
argument of `save` with `ConvModes modes` passed by value. An empty
array selects `Clamp` throughout. Otherwise supply one mode per column,
including IDs and constants. Check the count and enum values during
schema binding before processing rows. On load use footer order and
[carry the source ordinal](../../../zdf_pq/src/ZdfPq.cc#L228) through
frame reordering. Use `modes[b.source]` for each series mapping when
the array is populated. On save use emitted column order and bind
the effective policy in [schema setup](../../../zdf_pq/src/ZdfPqWrite.cc#L473).
Keep required fields' existing clamp rules. Remove the writer-wide mode.

Delete [DFWriter::submit](../../../zdf_db/src/ZdfDBTable.hh#L455) and its
[definition](../../../zdf_db/src/ZdfDBTable.cc#L1279). Migrate the Parquet loader,
Zdf tests and examples to `write(at, batch, first, count, done)`.
Replace the [untyped rank overload](../../../zdf_db/src/ZdfDBTable.hh#L456) with
`bool insertAt(Offset rank, const ZfVBatch *batch, Offset row, DoneFn done)`.
Keep the scalar `write` and `insertAt` overloads. Update all read and scan uses of
the callback type in Zdf.hh and Zdf.cc. Keep no compatibility aliases.

**Write context.** Remove `retryOffset`, `retryable`, `rank`, `preRows`,
`partial`, `key`, `version` and `layout` from
[`DFWriteContext`](../../../zdf/src/ZdfTypes.hh#L123). Keep `series`
for diagnostics and the inherited row counts, conversion counters and
error. Keep insertion state local to the active edit and use the
writer's bound mapping for dispatch. For [Parquet diagnostics](../../../zdf_pq/src/ZdfPq.cc#L568)
resolve the failing series through the loader's bindings and footer
fields. Remove the saved writer snapshot, its recovery checks and the
[extra call to `outcomes(m_first)`](../../../zdf_pq/src/ZdfPq.cc#L566)
on writer failure.

Convert only known append uses of [retry](../../../zdf_db/src/ZdfDBTable.hh#L457)
and [recover](../../../zdf_db/src/ZdfDBTable.hh#L156) to [positional replay](#zdf-range-writes).
Delete the [insert retry](../../../zdf_db/test/ZdfWriteColumnTest.cc#L211)
and [writer reacquisition](../../../zdf_db/test/ZdfWriteColumnTest.cc#L688)
cases. Test invalid rank and ordering through the typed `insertAt`.
Require an error, zero accepted rows and no change to any series.
Check interrupted insert behavior in [slice 3](#3-append-ranges-by-position).
For a known interrupted append, a fresh process uses ordinary writer
acquisition with the reopened frame and an equivalent native layout. Permit unequal
ends for that positional replay. Keep the guard for a partially applied
historical insertion on the open frame. The input owner remains independent
of the writer.

Bind range writes for Boolean, signed and unsigned integers through
128 bits within Zdf's limits, floating point, decimal, duration and
timestamp series. Feed symbol, string and byte inputs through the same
native batch binding into their existing storage operations. Preserve
[Zdf symbol codes](#dictionary-indices-across-formats) through the existing
[label lookup and insertion](../../../zdf_db/src/ZdfDBString.cc#L173).
If source index zero changes from `XNAS` to `XNYS` after an Arrow stream
reset, the two stored rows must still read back as `XNAS` and `XNYS`.
Do not route fixed-width ranges through a temporary scalar row.

Replace the [UInt128 conversion error](../../../zdf_db/src/ZdfDBTable.cc#L288)
in the batch path with the bound adjustment policy. In ZdfWriteSeriesTest
write five ordinary values, then 2^127, the unsigned null sentinel and
another ordinary value. In both modes require all eight rows accepted
and exactly one adjustment. Under `Clamp` the sixth value reads back as
2^127 − 1 with `clamped = 1`. Under `Null` it reads back as null with
`nulled = 1`. All other adjustment counters remain zero. The seventh
value remains null.

Map two overflowing columns with different modes in the same writer.
Check one clamp and one null on both append and typed insert. Verify a
two-member mapping defaults to `Clamp` and an invalid mode fails acquisition.
For Parquet test empty modes, wrong counts, invalid modes and mixed modes
on load and save. Reorder the destination fields on load and check the
converted values by field name.

Exercise both epoch endpoints and one nanosecond beyond each in both
modes. Test the primary timestamp, an unmarked secondary timestamp and
secondary timestamps marked `Optional` on the field or type. Check
nulls and adjustment totals.
For optional nulls, carry the decimal null through [time validation](../../../zdf_db/src/ZdfDBColumn.hh#L541)
and [Nano encoding](../../../zdf_db/src/ZdfDBScale.hh#L198) without applying
offset arithmetic. Keep the required check at conversion. Split the
[Parquet time cases](../../../zdf_pq/test/ZdfPqLoadTest.cc#L201).
`BeforeEpoch` clamps to zero and counts one adjustment. With the earlier
explicit epoch the instant fits unchanged. `NullTime` still fails.
Declare the primary timestamp last and write `[10, 5, 20]`. Check that
the late row is inserted once, all values stay aligned and the final
write triggers readers. Repeat without a timestamp using an indexed
integer declared last to check write order alone.

For a new Auto block, apply the [existing first-value rule](../../../zdf_db/src/ZdfDBScale.hh#L189).
A null or a value with an exact price quotient selects Price. Otherwise
select Raw. Encode the first value once and continue in the selected
loop. For Nano, pass timestamp offsets directly to the compact encoder.
On resume use the [decoded scale](../../../zdf_db/src/ZdfDBScale.hh#L161).
Keep the mode across turns and submissions until rollover.

Implement the [per-series overlap rules](#zdf-range-writes) in this
slice. Reject gaps, skip covered positions and append each missing span
within the shared 32-row turn budget. Report per-series ends and complete
rows. Make append and save failures terminal, including errors arriving
after input release. Remove the displaced retry and recovery APIs with
all callers, fixtures and assertions that depend on them.

Check the [write admission rules](#zdf-range-writes) with a busy writer
and separate invalid inputs for layout, length, overflow and a gap.
Assert the return value, callback count, progress and writer state.
Before advancing, fail an append and verify progress, one completion and
rejection of further submissions. Reopen a frame with unequal append
tails, replay the original range twice and verify values and counts.
Load [the two mixed files](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L645)
as successive default appends. In an interleaved append-only fixture,
supply an explicit zero for one existing key and omit another. Check
that only the omitted key starts at its current extent. Reject duplicate
entries before any write. Verify a single traversal of `positions`,
one cursor lookup per key run and no per-row search within the run.
Retry with both original positions, including
the nonzero start. Verify full coverage and no new writes.
Exercise the [mixed time, integer and Boolean fixture](../../../zdf_db/test/ZdfWriteColumnTest.cc#L100)
and [indexed Parquet routing](../../../zdf_pq/src/ZdfPq.cc#L126).
Run these tests with the old APIs removed.

**Acceptance.** Read the same logical values back after reopening, export
them through Arrow and check all published row counts. Release the acquisition
layout and submit fresh columns with matching tags. Exercise [store configuration](../../../zdf_db/src/ZdfDBStore.cc#L71),
[frame serialization](../../../zdf_db/src/ZdfDBSchema.hh#L43) and [Arrow metadata](../../../zdf_arrow/src/ZdfArrowWire.hh#L84)
and check for any `ZuVArray` access in generated handlers and direct uses.
Check that unchanged bindings survive a one-row tail and block rollover. Verify
that the Arrow reader hands its final column allocations to the consumer
and the writer uses the submitted spans without a second column list.
Check that inspection of aligned raw values borrows the input. Run the
Zf, ZdfArrow, Zdf and Parquet unit suites at this migration milestone.

<a id="2-decode-projected-ranges-into-their-final-types"></a>

### 2. Decode dataframe ranges into their final types

| File | Change and reason |
| --- | --- |
| `zdf/src/ZdfRead.hh` and `zdf/src/ZdfRead.cc` | Bind series state access, position lookup, capacity, typed null fill, decode and live stores in frame order. Reuse bindings during replay, edit restart and delivery. Use the same range reads for followers woken by bulk appends. |
| `zdf/src/Zdf.hh` and `zdf/src/Zdf.cc` | Share existing checked scalar conversions with the typed range loops. Preserve narrowing, unsigned limits, signed duration and timestamp epoch rules without materializing a row. |
| `zdf/src/ZdfSeries.hh` and `zdf/src/ZdfScale.hh` | Pass a bound destination loop into the current reader and expose raw or compact decoding at segment entry. Keep seek, cold loading, cursor ownership and stop in the reader. Advance progress only through successfully converted values. |
| `zdf/src/ZdfTest.hh` | Extend delayed completion to fixed-width fills. Count segments, restarts, conversions and reservations. Permit controlled short fills and decoder errors. |
| `zdf/test/ZdfSeriesTest.cc` and `zdf/test/ZdfFloatTest.cc` | Compare converted results with typed reads across hot and cold blocks, staggered ends, compact and raw encodings and signed zero. Check replay-to-live transitions and one-row tails. |
| `zdf/test/ZdfTest.cc` and `zdf/test/ZdfOpenFailureTest.cc` | Exercise joins, null prefixes, limits, edits, cancellation and failed fills. Check the descriptor prefix exposed to `retain` after a shorter read. |
| `zdf_arrow/test/ZdfArrowFrameTest.cc` | Export mixed-width frames in their declared series order, including the [six-row example](#read-a-range-into-a-smaller-destination). Verify that a failed or short read cannot export stale values. |

Use the [private fill spans](#zdf-range-reads) through internal restarts.
Keep public lengths zero until successful delivery. Test a read into
`{ptr, 0}` with `size = 1000` that returns 30 elements. The reader can
continue with `{ptr + 30, 0}` and `size = 970` while preserving the first
result. Separately test reuse after release with `{ptr, 0}` and the
original capacity. On failure verify zero lengths, unchanged pointers
and capacities, and no descriptors visible to `retain`.

Reserve working storage on the shard before launching fills. Use the
existing pending count to tolerate inline completion. On stale results
drain, discard progress and restart with the original request. Release
reservations once on all exits, including launch failure.

**Acceptance.** Check zero capacity, `MaxOffset`, all-null prefixes,
different column starts, overflow and a short final interval. After a
purge, request a range starting before the latest retained head. Verify
that the result starts at that head and `next` advances by `outRows`.

Hold a cold series while another finishes. After a successful intervening
insert, require a restart of the original request and aligned results
from the edited frame. In separate runs inject an unexpected short fill,
decoder failure and cancellation. Each must report an error with zero
rows and zero published column lengths. In every case require one
completion and release of all reservations.
Exercise the fill limit at 64 and 65 concurrent fills with default
settings. Vary the byte limit independently. Verify unchanged selection
counts across block changes, retries and restarts.

<a id="3-append-a-guaranteed-common-range"></a>

### 3. Append ranges by position

Add [one-shot block saves](#block-save-recovery) and instrument the
slice 1 writer. Exercise mixed ranges spanning several turns and blocks,
delayed failures and replay in a new process.

| File | Change and reason |
| --- | --- |
| `zdb/src/ZdbSaga.hh` and `zdb/README.md` | Expose the existing `AnySaga::phaseTable` to derived sagas and document its phase argument and borrowed result. |
| `zdf/src/ZdfBlk.hh` and `zdf/src/ZdfSchema.hh` | Share the in-memory payload reference through `BlkCache` and release it through Zdb's eviction hook. [Assert codec-specific sizes](../../../zdf_db/src/ZdfDBBlk.hh#L313). Keep the persisted row layout unchanged. |
| `zdf/src/ZdfSeries.hh` | Delete `m_pendingSaves`, `m_afterSaves` and `m_pendingRows`. Use direct payload lookup in the block index and share `SaveDrain` across overlapping saves. Use the same two-step save for rollover, resumed tails and edits that write both rows. Keep header-only edits as single operations. |
| `zdf/src/ZdfStore.hh` and `zdf/src/ZdfStore.cc` | Change the first parameter of `Store::init` and the stored DB pointer to `ZdbSagaDB *`. Add `static void Store::addSagas(Zdb_::SagaDefs &)` to append all eight block-save definitions. |
| `zdf/src/ZdfSeries.cc` and `zdf/src/ZdfSchema.hh` | Define the [block save phases](#block-save-recovery), serialized compensation fields and decoder. Bind recovery to registered tables so it works without an open series or live writer. |
| `zdf/example/zdfexample.hh` and `packaging/tests/storage/df.cc` | Migrate the shared example setup and installed storage consumer to the saga-enabled database. |
| `zdf/test/ZdfFloatTest.cc`, `zdf/test/ZdfOpenFailureTest.cc`, `zdf/test/ZdfSeriesTest.cc`, `zdf/test/ZdfStoreTest.cc`, `zdf/test/ZdfTest.cc` and `zdf/test/ZdfWriteSeriesTest.cc` | Apply the same store initialization, registration and teardown to every Zdf unit fixture. |
| `zdf/itest/zdfpersistencetest.cc`, `zdf_pq/test/ZdfPqLoadTest.cc`, `zdf_pq/itest/zdfpqpersistencetest.cc` and `zdf_arrow/test/ZdfArrowFrameTest.cc` | Migrate the persistence fixtures, the Parquet loader and the Arrow frame test created in slice 1. The Parquet persistence source also builds the interop test. |
| `zdf/src/ZdfTest.hh` and `zdf/test/ZdfWriteSeriesTest.cc` | Remove the pending-index probes. Count scaled encoder mode choices separately from range calls and values. Exercise failures inside the bulk operation with existing test controls. Check progress, input release and terminal failure. |
| `zdf/test/ZdfOpenFailureTest.cc` and `zdf/itest/zdfpersistencetest.cc` | Test rollover, stop, delayed errors and positional replay after reopening series with different ends. |
| `zdf/test/README.md`, `zdf/README.md` and `zdf/src/EGM.md` | Document direct block access, eviction, rollover, stop and restart fixtures. Zdb owns block durability. |

**Saga registration.** Keep the [existing table IDs](../../../zdf_db/src/ZdfDBStore.cc#L127).
For each of `zdf.blk_int`, `zdf.blk_decimal`, `zdf.blk_float` and
`zdf.blk_bytes`, define an insert and an update saga. Append `.insert`
or `.update` to the header table ID for the saga type. Each definition
applies its operation to the typed header first and `zdf.blk_data` second.

After setting up the tables, the application calls `Store::addSagas(defs)`
to append these definitions to its own, then [registers the combined list](../../../zdb/src/ZdbSaga.cc#L470)
with `db->sagas(ZuMv(defs))` once before startup. Call `final()` on
the saga database at teardown. Test registration of all eight definitions
alongside an application-defined saga.

**Phase tables.** Move the [existing declaration](../../../zdb/src/ZdbSaga.hh#L266)
to `protected` on `Zdb_::AnySaga` and export the out-of-line method as
`ZdbAPI AnyTable *phaseTable(const SagaPhase *) const`. Keep the
[implementation](../../../zdb/src/ZdbSaga.cc#L55). Pass a pointer into
the saga definition's own static phase array. Use `&phases[0]` for
the typed header, including compensation, and `&phases[1]` for the
payload. Use the registered table type for each borrowed pointer.
[Live submission](../../../zdb/src/ZdbSaga.cc#L588) and
[recovery](../../../zdb/src/ZdbSaga.cc#L803) already supply these bindings.
Submit on the series shard and use the saga's saved shard for both steps.

**Save IDs.** In `ZdfSeries.cc` share one `ZmAtomic<uint64_t>` counter
across the eight Zdf save types and all series shards. Initialize it to
zero once per process. Pass `ZdbSagaID{++lastSaveID}` on each submission
through the [existing API](../../../zdb/src/Zdb.hh#L2772). Keep the counter
across store close and reopen. A retry of a positional append uses the
original destination positions independently of the save IDs.

[Abandoned compensation](../../../zdb/README.md#recovery-and-rollback-persistence)
can leave an intent in the journal. At entry to header compensation,
call [`lastSaveID.maximum(uint64_t(id()))`](../../../zm/src/ZmAtomic.hh#L363).
This covers retained IDs during activation before new saves start, using
the ID Zdb already restored. No extra journal scan or counter row is needed.

**Rollover.** Restore `Series::write_` from `4af6577dc` in the current
[block writer](../../../zdf_db/src/ZdfDBColumn.hh#L1657). Finish the block,
call `saveBlk()`, call `pushBlk()` and continue encoding. Submit the
header and payload directly through the block saga. For an update
retain the original header before the encoder changes it.

**Block access.** [`BlkCache`](../../../zdf_db/src/ZdfDBBlk.hh#L149)
holds the packed offset and count and the indexed payload reference.
A reader uses a cached row when present and loads it through Zdb on a
miss, holding the index page alive across the lookup. Eviction clears
the matching association. Replacing or purging an entry detaches the
association. Reader delivery pins are independent. Copied and journaled
header values carry only header data.

On a 64-bit build, the shared base occupies 16 bytes. General integer
and decimal entries add 16 bytes for the endpoint and total 32 bytes.
Timestamp and float entries add eight bytes and total 24 bytes. Direct
text and byte entries have no endpoint and total 16 bytes. The
[size assertions](../../../zdf_db/src/ZdfDBBlk.hh#L313) cover all four layouts.
Time entries store the endpoint in epoch-relative nanoseconds in memory
and retain the decimal seconds representation in persisted headers.
Header layouts and payload codecs follow the existing storage formats.

**Stop and edit.** Set `m_stopping`, retain `m_stopFn`, finish the
encoder and save the tail when needed. Each save owner settles its result
and releases the payload pin. The [stop path](#block-save-recovery) waits
for all outstanding owners. For
[ordered insertion](../../../zdf_db/src/ZdfDBColumn.hh#L1178), continue from
sealing the tail directly into `editSealed()`.

**Live completion.** Pass a [move-only callback](../../../zdb/src/Zdb.hh#L2743)
to Zdb for the terminal result. The callback itself owns the pending
save and initializes its result to `false`. Its `operator()(bool ok)`
only records `ok`. The owner's destructor always performs cleanup on
the owning series shard using the recorded result. This is the sole
cleanup path for success, failure and disposal without invocation.
Moving the callback transfers both ownership and the result. A moved-from
callback owns nothing and its destructor does nothing. Keep this state
entirely in memory.

The default failure result covers immediate rejection, `submit(false)`,
[deactivation after admission](../../../zdb/src/ZdbSaga.cc#L625) and
[abandoned compensation](../../../zdb/src/ZdbSaga.cc#L441). Admission
alone leaves the save pending. Release the captured block's pin once
if held. Report failure through the existing writer error path and
call `savedBlk()`.

**Acceptance.** Exercise 0, 1, 31, 32, 33 and 35 rows, nonzero source
and destination offsets, inline resubmission, staggered block ends,
resumed blocks and live readers. Compare the reopened contents with
the input. Check equal timestamps and exercise late inserts separately.
In `zdf/test/ZdfStoreTest.cc` exercise both tuple and batch followers
across a buffered scalar append and a bulk append. Check adjusted numbers,
dictionary labels and bytes. Pause one follower and append from a nested
callback. Verify each follower receives each completed row once, after
the final series write. Cover partial completion, a fully covered replay
and a frame without subscribers. The last two cases trigger no read.

Exercise Auto blocks starting with null, an exact price quotient and
a value requiring Raw. Check one mode choice per block across split
submissions. Verify the saved mode on resume, a fresh choice on
rollover and direct Nano timestamp writes.

For 35 rows start in a fresh [onShard](../../../zdf_db/test/ZdfWriteColumnTest.cc#L73)
task. After submission returns, verify a 32-row turn and set the existing
fault for the second series before the [queued continuation](../../../zdf_db/src/ZdfDBTable.cc#L1407).
Check the actual ends of all
series, the complete row count, one error, one completion and rejection
of further submissions. Also fail a block save after input release and
verify the failed state and error at stop, the affected block and
exactly one input completion. Check both cumulative counters on a fully
covered replay and a late insertion. Adapt the [rollover fixture](../../../zdf_db/test/ZdfOpenFailureTest.cc#L1275)
to check direct submission, cached reads, eviction, reload and one
stop completion. Delete the pending-hash and save-count assertions.
Exercise ordered insertion after rollover.

With stop pending, exercise rejection and disposal of the Zdf save
callback without invocation. Require one writer error, one stop
completion, no retained pins and no new submissions after failure.
For both terminal results, hold
the callback alive after invocation and verify the save is still pending.
Move it and destroy the moved-from callback. The save must remain pending
until the owner is destroyed. Verify that destruction performs exactly one
cleanup with the recorded result. Destroy an uninvoked owner and verify
one cleanup with failure.

Submit concurrent saves of the same type on two shards and check that
their IDs differ.

Run the [ten-row replay](#replay-a-positional-append-after-restart)
in a new process with 0, 5, 9 and 10 rows already present, including
different ends within one frame. Use complete blocks for each fixture.
Submit the identical request twice and check values, counts and absence
of duplicate notifications. Cover a destination gap and a range wholly
inside a longer series. No failed-process context is required.

Separately, interrupt an insert at rank zero. Persist the timestamp
block with the inserted row and leave the value block unchanged. Reopen
and verify that unequal ends alone do not set the in-memory insert guard.
Exercise the caller's decision to withhold replay and check alignment
before bringing the frame into ordinary use. Verify that neither series
changes.

### 4. Load and save runtime Parquet layouts by range

| File | Change and reason |
| --- | --- |
| `zdf_pq/src/ZdfPqWire.hh` and `zdf_pq/src/ZdfPqRead.cc` | Replace the [per-cell decoder call](../../../zdf_pq/src/ZdfPqRead.cc#L676) with a bound typed loop per column over the minimum available page interval. Preserve definition levels and dictionary checks. Stop at the first error encountered. |
| `zdf_pq/src/ZdfPq.cc` | Bind each [constant comparison](../../../zdf_pq/src/ZdfPq.cc#L335) once and scan ID runs with those operations. Stop on the first mismatch encountered. Preserve signed zero, null equality and original footer positions for diagnostics. |
| `zdf_pq/src/ZdfPqWrite.cc` | Write directly to the destination. Replace the per-row series encoder calls with bound column loops. Account for completed ranges, including repeated constants. Preserve export modes and edit checks. |
| `zdf_pq/src/ZdfPq.hh` and `zdf_pq/itest/zdfpqpersistencetest.cc` | Delete `FailPublish`, its injection case and the previous-file and temporary-file assertions. Check page failures and edits between reads. |
| `zdf_pq/test/ZdfPqTestData.hh`, `zdf_pq/test/ZdfPqWireTest.cc` and `zdf_pq/test/ZdfPqLoadTest.cc` | Exercise both layouts, staggered pages and load errors. Check routing, constants, completed rows, conversion counts and restart from a new buffer. |
| `zdf_pq/itest/zdfpqpersistencetest.cc` and `zdf_pq/interop/zdfpqpeer.cc` | Reopen by key in another process and compare both layouts with the independent Parquet implementation. |
| `zdf_pq/README.md`, `zdf_pq/itest/README.md` and `zdf_pq/interop/README.md` | Record the bulk contract, layout fixtures, restart expectations and independent comparison. |

**Bind conversions once.** At footer binding select each column's
physical width, signedness, decimal conversion and precomputed scale
factor, floating-point conversion and optionality. Keep these bindings
across row groups. Keep the dictionary for its column chunk. At each
[data page header](../../../zdf_pq/src/ZdfPqRead.cc#L931) select PLAIN
or dictionary decoding once and initialize the page cursors. Support
[Parquet's switch to PLAIN](https://parquet.apache.org/docs/file-format/data-pages/encodings/)
within the same chunk without rebinding the column conversion. On export
bind the output width, conversions and adjustment policy once per
column in [schema setup](../../../zdf_pq/src/ZdfPqWrite.cc#L452).
Call each typed loop for the current interval. Inside the loop apply
the bound conversion and value checks directly. Do not select a
converter, compute a scale factor or dispatch indirectly per value.

**Parquet dictionary indices.** Bind the [packed bit width](../../../zdf_pq/src/ZdfPqRead.cc#L944)
at each dictionary data page. Definition levels determine presence.
Consume an unsigned index only for a present value and resolve it
directly against the chunk dictionary. A packed width describes the
encoding. Direct lookup uses no Z index sentinel. Avoid an intermediate
index column.
When saving, [pack indices](../../../zdf_pq/src/ZdfPqWrite.cc#L715)
according to the output dictionary cardinality. Exercise 8- and 9-bit
pages, including index 255, a null and a switch to PLAIN. Verify the
decoded labels and the emitted widths for 256 and 257 distinct labels
in fixtures with sufficient repetition to select dictionary encoding.

Use `Zdf_TEST` counters in ZdfPqWire.hh, ZdfPqRead.cc and ZdfPqWrite.cc.
In ZdfPqWireTest reuse the [signal fixture](../../../zdf_pq/test/ZdfPqTestData.hh#L353)
whose second data page uses PLAIN after dictionary encoding. Check both
pages in the same column chunk. Vary row counts across two row groups
and cover export in zdfpqpersistencetest.cc. Require one type
binding per column per direction and one encoding selection per input
data page. Verify converted values and original error positions.

**Load positions.** Look up the [cursor](#zdf-positional-writes-and-load-migration)
once per contiguous key run. Reuse it for the run. For a supplied key,
start at `LoadPosition::at`. On a miss, insert the key and initialize its cursor
from [`DataFrame::count()`](../../../zdf_db/src/ZdfDBTable.hh#L113), the next append
position on an aligned frame. A new frame starts at zero. Use the
[existing positional write rules](#zdf-range-writes) for gaps and overlap.

Submit each key's rows in source order at `start + accepted`, where
`accepted` counts rows for that key [accepted by Zdf](../../../zdf_db/src/ZdfDBTable.cc#L1352)
in this load. Include late inserts and positions already covered on retry.
Keep this cursor across pages, row groups and key changes. Resolve the
start only once per key, even when a writer is reacquired.

**Retry.** The application owns coordination and retention of the
starting positions. For a retryable append it can record each frame's
`count()` before loading and supply those offsets in `positions` on the
first attempt and each retry. Keep the same input and routing. Read
the file from the beginning. Zdf skips each series' covered prefix and
appends only missing values. A fully covered retry makes no changes.
Recomputing the start from the latest extent would request a new append.

After a failed append, wait for [Zdb recovery](#block-save-recovery)
and use the original positions even when the reopened series ends differ.
Keep the [interrupted insert rule](#zdf-range-writes). No writer snapshot,
failed-row offset or comparison with stored values is needed. Keep the
cursors local to the load. Leave import tracking and retries to the application.

**Load validation.** [Decode at most 32 rows per batch](../../../zdf_pq/src/ZdfPqRead.cc#L657),
stopping at the earliest page boundary across columns.

Preserve [Parquet timestamp decoding](../../../zdf_pq/src/ZdfPqRead.cc#L555)
through [`ZuDateTime`](../../../zu/src/ZuDateTime.hh#L390), which already
normalizes its `ZuTime` input. In ZdfPqWireTest verify that −1 ns
decodes to one nanosecond before the Unix epoch with `nsec() == 999999999`.

At [dictionary admission](../../../zdf_pq/src/ZdfPqRead.cc#L892)
check the fixed-width byte count against the entry count and width once.
For each present value decode and check the index before lookup. Use
the established width to locate the entry. Keep narrowing checks on the
referenced value so errors retain their original row. Preserve string
length and UTF-8 checks during dictionary decoding. Avoid a second pass.

**Save validation.** Check constants and required fields at setup.
Reject an export interval that includes the [implicit null prefix](../../../zdf_db/src/ZdfDBRead.cc#L437)
of a required timestamp by comparing its series start with the first
exported position for a nonempty interval. Trust Zdf's validation of
[stored timestamps and decimals](../../../zdf_db/src/ZdfDBColumn.hh#L1713).
Propagate each read error. Before encoding a returned
prefix, [check once](../../../zdf_pq/src/ZdfPqWrite.cc#L423) for zero
progress before the captured end, `next != first + outRows` or a change
in series starts or insertion counts. Fail the save on any of these.
Trust Zdf's individual fill checks. Finish from buffered output after
the last prefix without rescanning the frame or retrying a changed range.

Keep the 64 MiB expanded PLAIN body check in
[page](../../../zdf_pq/src/ZdfPqWrite.cc#L750) before allocating scratch.
Remove the duplicate expanded-size check in
[prepare](../../../zdf_pq/src/ZdfPqWrite.cc#L602). Dictionary entries
are a subset of the checked values. The index page holds at most 1,024
ten-bit codes plus bounded run headers and definition levels. Keep the
codec capacity, result and stored-size checks because compression can
expand the page.

**Load failures.** Stop at the first error encountered during normal
decoding, ID routing or constant comparison. Report the error with the
known source coordinates. Keep completed rows and their conversion counts.
Publish [decode outcomes](../../../zdf_pq/src/ZdfPq.cc#L528) only for
completed rows. Never submit an incomplete row. Do not inspect partially
decoded fields, process further columns or search for an earlier error.

For writer errors, [advance the input cursor](../../../zdf_pq/src/ZdfPq.cc#L557)
by `outRows` and publish Parquet decode outcomes only for those rows.
Add the writer's per-value adjustments once, including conversions
already performed before another series failed. Use an identified
source position for the diagnostic. On [delayed failure](../../../zdf_pq/src/ZdfPq.cc#L600)
keep the known frame, series and block and use the [unknown row and
group values](../../../zdf_pq/src/ZdfPq.hh#L33) when necessary.
Trace translation of the Zdf writer result through the single Parquet
load completion. The [repair import checks](repair.md#a--parquet-imports)
cover setup errors with unknown coordinates and no submissions, actual
failures with source coordinates and per-field mode binding in
destination order. Verify default modes and reject a wrong mode count
or an invalid mode during setup. Storage failure and recovery belong to Zdb.

**Direct output.** After schema and codec setup, [open the requested
path](../../../zdf_pq/src/ZdfPqWrite.cc#L506) with
[`ZiFile::Write`](../../../zi/src/ZiFile.hh#L117), retaining `NoFollow`,
`GC` and mode `0600`. This creates or truncates the destination. Delete
temporary name generation, `m_temp`, rename and temporary-file cleanup.
Close the output on every exit. An interrupted write can leave an
incomplete file. The writer never restores or removes the destination.

**Save buffers.** Bind the export batch in frame order to the existing
[physical series spans](../../../zdf_pq/src/ZdfPqWrite.cc#L460). Use
`int128_t` for integers, `ZuDecimal` for decimals and epoch-relative
timestamp offsets, and `double` for floats. Bind each declared field,
epoch and per-column `ConvMode` once. Apply `Clamp` or `Null` before narrowing,
including for constants. For example, an Int32 field containing
`INT32_MAX + 1` must reach the bound encoder at full width.
Reuse the [32-row capacity](../../../zdf_db/src/ZdfDBRead.hh#L96),
reset lengths for each fill and encode only the returned rows.
Bind stored destination arrays and typed operations once in
[export-local read state](repair.md#e--parquet-export) with the captured
frame end. Refresh writable extents for each sequential fill, including
the short final fill. Bind constants only in the exporter. Keep
position state and delivery pins charged per join. Each fill still
checks range validity and series insertion counts.

**Save progress.** Encode each range column by column. Apply the
bound `Clamp` or `Null` policy and count each adjustment, including
each occurrence of an adjusted constant. Once all columns have encoded
the range, advance `outRows` and merge its `Zdf::SeriesIOContext` into the
operation with `+=` before any page flush. No per-cell save outcomes are needed.

Allow a short final page of complete rows. Write the footer with the
complete row count, sync and close. On a read, frame consistency, page
or file error, stop and return the error once with progress through the
last completely encoded range. A later output failure leaves those
counters intact even if the file is unreadable.

**Acceptance.** In one binary load both layouts, reorder against an
existing frame and save after reopening. Verify actual range calls on
timestamp, integer and float series together. Compare nullable and
required values, equal and late timestamps, epoch limits, dictionaries,
short pages, failure positions and both export modes. For one initially empty key, submit timestamps `[10, 5]`
followed by `[20]` across a page boundary with another key interleaved.
Check that the second submission starts at position 2 and the frame
contains exactly `[5, 10, 20]`.

Exercise [separate base and late files](../../../zdf_pq/interop/zdfpqpeer.cc#L71).
After the first load each frame has two rows. Start the second load at
position 2 for both keys and verify six AAPL and three MSFT rows.
Cover reordered fields, invalid timestamps and conflicting currency values.

For an append-only file with interleaved keys, start the frames at
different nonzero extents and supply both offsets in `positions`. Load
a prefix, reopen the frames and load the full file at the original
positions. Check that only missing suffixes are appended. In the [load helper](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L427)
check `outRows` separately from submitted and completed mutations.
A further retry at the same positions reports the full row count and
zero new mutations.

On load, check a truncated dictionary, an out-of-range index and an
INT32 value of 256 declared as UInt8. Check that a decode or routing error
stops the load, reports the known source position and preserves only
completed rows and their adjustments. Exercise the 64 MiB page boundary and compressed expansion.

On save, verify adjustment totals in both modes, including repeated
constants and a short final range. For LIMIT check 1,027 clamped values
in `Clamp` and one clamped timestamp plus 1,026 nulled values in `Null`.
Verify the short final fill contributes only returned rows and adjustments.
Reject a missing required timestamp
prefix at setup. For the [injected page failure](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L615)
check the error, 1,024 processed rows and one callback. Use a separate output
path for failure tests so they cannot truncate a later reload fixture.

Reuse [saveAcrossEdit](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L372).
Insert at rank zero between two 32-row fills. Require the range-change
error after 32 rows. A pure append beyond the captured
end leaves the exported interval unchanged.

<a id="5-verify-interchange-compatibility-and-cost"></a>

### 5. Verify interchange and cost

| File | Change and reason |
| --- | --- |
| `zdf_arrow/itest/zdfarrowinteroptest.cc` and `zdf_arrow/interop/peer/zdfarrowpeer.cc` | Use native Zf columns in the ZdfArrow driver and exchange Arrow IPC streams and files with the independent peer. Verify duration, instant, integer, Boolean and numeric bytes together in both directions. Inspect tags, units and validity for every stream, file and codec combination. Keep the peer independent of Zf. |
| `zdf_arrow/itest/zdfarrowcodectest.cc` | Check direct adoption of compatible decompression output, borrowed raw fallback and necessary conversions under all supported codecs. |
| `zdf_arrow/itest/zdfarrowheaptest.cc` and `zdf_arrow/itest/zdfarrowlivetest.cc` | Check release after slicing, mapped-file closure, Rx reuse, retained column owners, callback scratch replacement and cancellation during a delayed write. Use framework diagnostics for repair allocation checks. |
| `zdf_arrow/itest/README.md` and `zdf_arrow/interop/README.md` | Describe the ownership checks, peer fixtures and expected normalized wire types. |

**Arrow acceptance.** Verify actual addresses and owner releases.
Overwrite retired input and recheck retained fixed-width values and
explicitly copied payloads. Compare invalid input diagnostics between
modes and require zero delivery of partial records. For the repair, use
the [dictionary growth checks](repair.md#c--dictionary-growth) and
[batch and IPC metadata checks](repair.md#d--batch-ownership-and-arrow-metadata)
for the changed paths.

Use the [current build](../../../docs/build.md), [test rules](../../../docs/testing.md)
and [milestone constraints](../../../skills/build-and-test/SKILL.md).
At every slice review the changed declarations, lifetime, allocation,
control flow and errors against the [engineering guidelines](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [style](../../../docs/style.md),
[framework](../../../docs/framework.md), [I/O rules](../../../docs/io.md)
and [audit flags](../../../skills/audit/SKILL.md). Repair findings and
rerun the affected checks before advancing. Run `scripts/zverify` on
the slice paths and review generated code paths manually.

* **Verify heap identification at every slice.** Trace every changed
  allocation to its concrete [heap ID](#heap-identification), including
  indirect allocations, callbacks and scratch fallback. Require zero
  unidentified Z allocations. Use
  [framework allocation diagnostics](repair.md#scope-and-sequence)
  and [memory checks](repair.md#verification-and-closure) for the repair.

* **Build once per milestone.** Reuse `build/clang-debug`, its toolchain,
  flags and existing artifacts. Record the active [profile and role
  selectors](../../../docs/build.md#build-system) and confirm `Z_DF_TEST`
  is enabled. Use `zconfig.sh` for any missing suites or test controls.
  Preserve the effective selections for each role and restore changed
  settings after verification. Batch edits before rebuilding. Defer
  the full dependent rebuild to the final milestone.
* **Run the selected suites.** At each checkpoint build the listed
  targets and run CTest with the [corresponding labels](../../../cmake/ZTests.cmake#L289),
  `--no-tests=error` and `--output-on-failure`.
  * **Slice 1.** Build `zf-unit-tests`, `zdf_arrow-unit-tests`,
    `zdf-unit-tests` and `zdf_pq-unit-tests`. Check that the Arrow
    unit suite includes `ZdfArrowFrameTest`.
  * **Slices 2 and 3.** At both checkpoints build `zdf-unit-tests`,
    `zdf-integration-tests` and `zdf_arrow-unit-tests`. Run the
    `zdf-unit`, `zdf-integration` and `zdf_arrow-unit` labels.
  * **Slice 3.** Also build [`zdf-examples`](../../../zdf_db/example/CMakeLists.txt)
    and check the [packaged storage consumer](../../../packaging/tests/storage/CMakeLists.txt#L26)
    against the updated installation. Build its `df` target and run
    `installed-df` in the consumer build.
  * **Slices 3 and 4.** At both checkpoints build `zdf_pq-unit-tests`,
    `zdf_pq-integration-tests` and `zdf_pq-interop-tests`. Run the
    `zdf_pq-unit`, `zdf_pq-integration` and `zdf_pq-interop` labels.
* **Verify peers and memory.** At the final milestone rebuild the
  affected dependents and the [separate Arrow peer](../../../zdf_arrow/interop/README.md).
  Set `ZDF_ARROW_PEER` to its absolute executable path. Run the [Arrow IPC
  matrix](../../../docs/testing.md#zdfarrow-ipc-tests), [Parquet peer](../../../zdf_pq/interop/README.md)
  and all affected suites again. Confirm required peer cases ran and
  passed. Identify any optional fixtures separately.
  Reserve Valgrind for investigating corruption and final leak and memory
  checks on ownership, cancellation and restart.
* **Verify dispatch and storage.** Use the test counters to check
  [dispatch and range lengths](#performance-checks). Include the full
  allocation held by a slice when bounding outstanding batches and
  retained bytes.

*Drafted with EGM*

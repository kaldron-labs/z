# Native integer series in Zdf

- **Author** hrogers-kaldron
- **Status** Approved for implementation
- **Date** 2026-12-16
- **Review** [All eight findings resolved](implementation_readiness_report.md)

## Overview

Add `int128_t` as the third series value type alongside `ZuDecimal` and
`double`. Applications can open an integer series directly. Every scalar
`Int*` and `UInt*` dataframe field marked `Series` uses an integer series,
whether the application supplies a C++ row or a runtime tuple.

Integer series store unscaled values with the existing `IntEncoder` and
`IntDecoder` in [ZdfCompress.hh](../../../zdf_db/src/ZdfDBCompress.hh).
Decimal, time and floating-point series keep their current behavior.

## The Problem

Today [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) converts integer fields up to
64 bits to decimals and rejects `Int128` and `UInt128` series. For example,
a sequence number of 42 becomes a mantissa of 42 × 10¹⁸. This increases
the size of small values and limits whole numbers to the integer range
of a scale-18 decimal.

The integer codec already handles unscaled values. The gap is in
[ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh), where readers, writers and
series interpret every `int128_t` supplied by a codec as a decimal mantissa.
Applications need to append, retrieve and search integers without scaling
them or losing precision.

## Goals

- Expose native integer values through standalone series, dataframe row
  bindings, column reads, indexed lookups and live subscriptions.
- Route signed and unsigned fields of 8, 16, 32, 64 and 128 bits to integer
  series. Preserve accepted values, nulls and numeric ordering through
  writes, reads and projection back to the declared field type.
- Support plain, delta and delta-of-delta compression. Preserve values and
  offsets across block boundaries, fresh-process reopen and resumed append.
- Keep time series in decimal seconds. The scale-18 mantissa remains the
  epoch-relative nanosecond offset multiplied by 10⁹. Reading the timestamp
  divides the mantissa by 10⁹ to recover the exact nanosecond offset.
- Verify mixed dataframes with integer, decimal, time and floating-point
  columns. Preserve decimal precision, timestamp conversion, floating-point
  encoding and row alignment.

## Non-Goals

- Redesigning the [existing integer or decimal codes](index.md).
- Migrating stored data, reading earlier integer columns as decimals or
  retaining legacy APIs for compatibility.
- Adding another series value type for unsigned integers or changing the
  representation of decimal, time or floating-point series.

## Decisions

1. **Unsigned range.** Accept non-null `UInt128` values from 0 through
   2¹²⁷−1. Recognize the unsigned null sentinel first. Reject any other
   larger value before appending any column of that row. Column reads
   and search keys use ordinary signed `int128_t` values.
2. **Series metadata.** Use one `zdf.series` table with a type column.
   Keep separate integer, decimal and floating-point block indexes and
   the shared compressed payload table. Remove the unused `first` field.
3. **Series identity.** A standalone name identifies one series across
   all types on its owning shard. Reopening with a different value type
   or predictor fails, even when creation is enabled.
4. **Caller responsibility.** Applications sequence opens of the same
   dataframe key, finish standalone creation before reopening a name
   and use one writer per series across handles. Keep opens direct.

## Critical user journeys

### Write and reopen a mixed dataframe

- **Given** a dataframe with an indexed integer sequence, a decimal
  price, a floating-point measurement and a timestamp.
- **When** a writer appends across a block boundary, stops and a fresh
  process opens the frame by key.
- **Then** lookup finds the first matching sequence, including duplicates
  across blocks. Reading the row reproduces all four values. A follower
  receives subsequent appends once, starting at the next offset.

### Reject an unrepresentable row

- **Given** a native or runtime row with a `UInt128` field after other
  writable fields.
- **When** that field contains 2¹²⁷.
- **Then** the writer reports the field and row offset. Every column
  retains its previous count and subscribers receive no row. The unsigned
  null sentinel remains writable as null.

### Reopen a standalone series

- **Given** a named delta-encoded integer series with a partially filled
  last block.
- **When** an application tries to open the same name as a decimal or
  plain integer series.
- **Then** the open fails without creating another row or touching block
  data. Reopening with the original decoder resumes at the saved offset.

## Technical plan

### Separate the series value from the codec word

Both integer and decimal decoders produce `int128_t`. Replace the checks
against that primitive in [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh)
with one compile-time mapping from decoder to series value, block row
and stored type. A delta wrapper inherits its base's value and block row
and selects the next predictor. Share the mapping across readers, writers,
series and block handling. Keep the existing codec implementations and
their leading-zero lookup tables.

| Source | Series value | Codec base | Block index |
| --- | --- | --- | --- |
| All scalar `Int*` and `UInt*` | `int128_t` | `IntDecoder` | `zdf.blk_int` |
| `Decimal` | `ZuDecimal` | `DecimalDecoder` | `zdf.blk_decimal` |
| `Time` | Decimal seconds, exposed as `ZuTime` in time bindings | Delta over `DecimalDecoder` | `zdf.blk_decimal` |
| `Float` | `double` | `FloatDecoder` | `zdf.blk_float` |

Plain, delta and delta-of-delta modes apply to integer and decimal
series. Keep the existing time and float predictor rules. Standalone
callers select `Series<IntDecoder>` or its delta variants through
`Store::openSeries`. Their readers, writers, buffers and search targets
use `int128_t` directly.

```text
Native row or runtime tuple
  → bound getters and UInt128 range check
  → typed column values → series writer → predictor → encoder → zdf.blk_data
                              │
                              └→ last value, count and offset → typed block index

Series name → zdf.series → check type → load the retained block index
  → select block by offset or last value → decode payload → typed buffer or live row
```

### Persist identity once and keep block endpoints typed

Replace `DB::SeriesDecimal` and `DB::SeriesFloat` in
[ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh) with one `DB::Series` row.
The six tables are `zdf.frame`, `zdf.series`, `zdf.blk_int`,
`zdf.blk_decimal`, `zdf.blk_float` and `zdf.blk_data`.

| Field | Storage type | Contract |
| --- | --- | --- |
| `id` | `UInt32` | Immutable global ID from 1 through 2³²−2, descending primary key |
| `name` | `String` | Immutable secondary lookup key, including reserved dataframe component names |
| `type` | `UInt8` | Immutable value family and predictor |
| `epoch` | `DateTime` | Stored time origin for time series, existing zero value otherwise |
| `blkOffset` | `UInt64` | Mutable first retained block number, initially zero |

Give `type` eight explicit, stable codes for integer plain, delta and
delta-of-delta, decimal plain, delta and delta-of-delta, float and time.
Keep persisted codes independent of union positions. Time has its own
code because its epoch and conversion rules differ from decimal delta.
The dataframe schema continues to record each field's signedness and
width. A standalone series needs no dataframe schema to check its codec.

Commit `119510e15` removed the search path that read `first`.
Today's `findBlk` compares block endpoints and `Reader::drain` searches
the selected payload. Remove `write_firstValue` and its initial append
update. Purge only commits the new `blkOffset` before advancing the
in-memory head. Remove the preceding block lookup and capture used to
copy its endpoint. A rejected purge leaves the head unchanged. If Zdb
aborts the metadata update, discard the invalid reference and require
a reopen before the next purge. Keep physical rows unchanged.

Add `DB::BlkInt` with the same key, grouping, offset and count layout
as `DB::BlkDecimal`, using the existing Zf `Int128` field for `last`.
Keep the decimal and float block schemas intact. All three share the
existing payload key of series ID and block number.

### Open, create and recover

In [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc) and
[ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh), register, initialize and
release a single series table and all three block tables. Recover the
last allocated series ID from one descending maximum-ID scan. An empty
table starts allocation at 1. Reserve the unsigned null sentinel. At the
last usable ID, existing series still open and new allocations fail.
Retain the database activity check after scan completion
and the separate frame-major check before admitting opens.

Use one name lookup per dataframe component. Compare its stored type
with the type derived from the catalog before selecting the block table.
Reject unknown or mismatched types, a conflicting component at a new
column position, or a time epoch mismatch. Keep the current rules for
missing components, interrupted creation, schema extension, logical
starts and active frame reuse. Preserve the reserved `@df/` namespace.

[Zdb secondary keys can repeat](../../../zdb/README.md#ordinary-operations).
Route each standalone name consistently to its owning shard. Start each
lookup directly there. Different dataframe keys can open concurrently.
A compatible reopen after the first callback reuses the active frame.

### Append and project integer fields

Extend [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh) and
[Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) with three integer series and writer
alternatives. Derive the stored code from the reflected field and its
predictor once during schema description. Keep exact field type, index,
enum and flag compatibility checks. Select writers by their concrete type,
including the decimal delta writer used by time series.

Bind integer getters and setters once for native and runtime rows. Convert
each source type's `ZuCmp<T>::null()` to the signed 128-bit null sentinel
before widening. For `UInt128`, check the non-null value against the signed
maximum before conversion. Bind the positions requiring this check so a
row without `UInt128` keeps its existing single pass.

For a row with `UInt128`, read and validate those fields once under the
existing append guard. Keep the checked values in writer-owned storage
sized at binding time and reuse them in the append loop. On overflow,
restore the guard and use the existing writer failure path before any
column write or notification. Keep the current failure semantics for
unrelated errors after appending starts.

On projection, map a stored null to the destination sentinel. Check each
non-null value against the destination's usable range before narrowing.
Direct series writes can exceed a narrow field's range. Report such a
projection error before delivering the row. Remove decimal floor and
fraction checks from the integer path.

### Read, search and resume

In [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh) and
[ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc), add `int128_t` to `ColumnValue`,
`ZuSpan<int128_t>` to `ColumnBuffer` and `integer(i)` to `RowView`.
Use the same three value types in selection checks, row access, historical
batches, live notifications and lookup keys. Replace two-way float tests
with dispatch on the column's value type. Allocate only the selected
buffer type for each batch. Fill rows preceding a column's logical start
with its typed null. Reject mismatched buffers and null or mistyped index
keys before dispatch.

In [ZdfBlk.hh](../../../zdf_db/src/ZdfDBBlk.hh), use the existing 128-bit
storage for either an integer endpoint or a decimal mantissa. Convert
only decimal endpoints to `ZuDecimal`. Compare signed integer values
directly for the retained index, the active block and decoded runs.
Preserve the captured search end and the first matching offset across
duplicate values, block boundaries and the transition to live delivery.

Use byte positions for both integer and decimal blocks. Keep the partial
byte accounting and minimum resume space specific to the float codec.
Restore predictors by decoding the saved block before appending. Retain
the current reset marker, short-buffer retry, independent rollover and
signed-wrap arithmetic. Predictor differences may contain the null bit
pattern and must be decoded as differences before interpreting the value.

Keep series operations on their owning shard. Preserve row pins, borrowed
buffer lifetimes, callback ordering, writer stop completion and reader
cancellation. The change requires no new threads, timers or network paths.

## Alternatives considered

### Keep separate series tables for each value type

Adding `SeriesInt` alongside `SeriesDecimal` and `SeriesFloat` would preserve
the existing table definitions. It would also require three maximum-ID
scans at startup and up to three name lookups per dataframe component.
Removing the unused `first` field leaves the same metadata in every table.

**Rejected by author** because one series table eliminates the repeated
scans and lookups while retaining the type and predictor on each row.

### Combine block indexes as well

One block index would reduce table registration and share the offset
and count fields. Its `last` field would need a representation that
preserves signed integers, decimal mantissas and floating-point values.
Readers would still need to recover the appropriate type for ordered
comparisons.

**Rejected by author** because block endpoints participate directly in
searches. Separate block tables keep those values typed through storage
and lookup. The compressed bytes already share `zdf.blk_data`.

### Preserve the full unsigned 128-bit range

An order-preserving offset can map every usable unsigned value onto the
signed range while reserving the signed null. It maps small integers near
the signed minimum, making plain values expensive to encode and shifting
raw lookup keys. Preserving the bits instead keeps small values compact,
but 2¹²⁷ then coincides with signed null. Indexed comparisons, null tests
and column views would all need unsigned semantics.

**Rejected by author** because the integer series should expose ordinary
signed values and keys. The cost of this choice is explicit rejection of
non-null `UInt128` values above 2¹²⁷−1 before any column is appended.

### Scope standalone names by value family

Looking up a series by name and family would let a decimal and a float
share a name. A caller requesting another family with creation enabled
could silently create a second series instead of detecting a mismatch.

**Rejected by author** because one name must identify one series on its
owning shard. A conflicting open must fail even when creation is enabled.

## Detailed implementation plan

Begin with [phase 1](#1-share-metadata-across-the-existing-series).
The [codec and direct open changes](index.md) are already in the working
tree. Preserve both. Record the starting revision, working diff and
untracked files before editing. Use the existing Clang Debug build,
codecs and backend adapters throughout.

Run the phases in order. At each handoff, meet the phase acceptance
criteria and run the [verification plan](#verification-plan). Start each
storage scenario with a fresh database and reuse it across that scenario's
restart steps. Databases written before the schema change are out of scope.

**Implementation scope.** Freeze all files outside `zdf/` except for
changes to Zdf dependents required by this work and repairs for verified
audit findings. The [installed Zdf test](../../../packaging/tests/storage/df_db.cc)
is a dependent. Keep the archive and unrelated files unchanged during
implementation. Preserve existing working-tree changes.

**Acceptance for every phase.** Require a clean
[`skills/audit`](../../../skills/audit/SKILL.md) review and a passing
[`zverify` run](#verification-plan) with zero outstanding findings.
Fix all findings in repository dependency headers reached by verification,
including those that predate the phase. The two scope exceptions above
apply to each phase's **Modify** list. Report every path changed outside
`zdf/` and the dependent change or verification finding that required it.

### 1. Share metadata across the existing series

**Modify**

- `zdf/src/ZdfTypes.hh`, `zdf/src/ZdfSchema.hh`, `zdf/src/ZdfSeries.hh`
- `zdf/src/ZdfStore.hh`, `zdf/src/ZdfStore.cc`, `zdf/src/Zdf.hh`
- `zdf/test/ZdfOpenFailureTest.cc`, `zdf/test/ZdfStoreTest.cc`,
  `zdf/test/ZdfSeriesTest.cc`, `zdf/itest/zdfpersistencetest.cc`

Include the [140 member alignment findings in 16 dependency headers](index.md#direct-dataframe-opens)
in the first phase audit. Verify and repair them before phase 1 handoff.

1. In [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh), define the stored
   series type alongside the other Zdf vocabulary types. Assign codes
   1–3 to plain, delta and delta-of-delta integer, 4–6 to the corresponding
   decimal modes, 7 to float and 8 to time. Reject every other code.
   In [ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh), replace both metadata
   rows, their reflection and their table declarations with the five-field
   `DB::Series` schema above. Keep the primary key descending so startup
   can request just one key.
2. In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh), centralize the decoder
   mapping for existing families and both delta depths. Give `TimeSeries`
   its own stored type. Use a common pinned series row and table throughout.
   Delete the first-value write and the preceding-block dependency in
   `purge`. Advance the retained head only after the offset update succeeds.
   Keep the synchronous shard-local update. Own the immutable `IDString`
   name in the series so logging never borrows an aborted row. A null
   update callback leaves a valid pin intact. On update failure check
   the row state. If aborted, drop the reference without unpinning it
   and log the series ID and offset. Check for an aborted row before
   purge and teardown too, since another handle may share the same row.
   Never expose an aborted row via `dbSeries()`. With no valid reference,
   log and decline further purges. Reads still see the old retained range.
   Release the handles and reopen normally to acquire a fresh row and pin.
   A failed reopen completes with a null handle. Follow the
   [Zdb update contract](../../../zdb/README.md#ordinary-operations).
3. In [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc), replace both registrations
   for native and FlatBuffers rows, default table configuration, initialization
   and teardown. Collapse the two maximum-ID queries into one, followed by
   frame-major recovery. Check database activity at both completions so a
   failed scan cannot be mistaken for an empty table.
   In `ZdfStore.hh` replace the next-ID counter with
   `ZmAtomic<SeriesID> m_lastSeriesID`. Reset it to zero at startup
   and store the scanned maximum directly. Before inserting a series,
   load the last ID and fail with a null handle if it is at or above
   `ZuCmp<SeriesID>::maximum()`. Otherwise reserve `last + 1` with
   `cmpXch(last + 1, last)`. Retry with the returned value on contention.
   Never decrement the counter on insertion failure. Keep the existing
   interrupted-frame retry rules if allocation fails after catalog commit.
4. In [ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh) and
   [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc), expose `seriesTbl()`, write
   the type at insertion and compare it before constructing a series.
   Keep the reserved-prefix check and start standalone lookup directly
   on the requested shard. Check admission before lookup and again on
   completion. Complete each request once on success, a find-only miss,
   type conflict, commit failure or shutdown.
5. In [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh), associate each dataframe codec
   with its stored type explicitly. In `Store::Open`, replace the paired
   component lookups with a single row reference. Check the expected type,
   column position and time epoch before opening a block index. Use the same
   mapping for creation and recovery, including retries after partial creation.
6. In [ZdfOpenFailureTest.cc](../../../zdf_db/test/ZdfOpenFailureTest.cc),
   seed the shared table and inject startup failure there. In
   [ZdfStoreTest.cc](../../../zdf_db/test/ZdfDBStoreTest.cc), update the epoch
   fixture and cover unknown codes, time versus decimal delta, conflicting
   predictors, reserved names, sequential reopens and opens at close.
   Keep the two-shard test for different frame keys. Reopen one key
   after its callback with a different proposed epoch and check the
   original handle and epoch. For standalone series, create then reopen
   on the same shard, checking the ID, type and unchanged table count.
   In [zdfpersistencetest.cc](../../../zdf_db/itest/zdfpersistencetest.cc),
   reopen mixed series with the highest ID in different families and check
   the next allocation and retained offsets.
7. In `ZdfOpenFailureTest.cc`, seed the penultimate usable ID before
   startup. Create distinct names on two shards. Exactly one receives
   the final ID. In `zdfpersistencetest.cc`, repeat at the limit after
   restart. Existing opens succeed, a new name fails and no row is added.
8. In [ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc), reach
   `IndexBlkSize + 1` blocks and purge from the last block. Test both
   success and abort. For the failure case, take a row reference from
   `dbSeries()` on the owning shard. In `seriesTbl()->update`, assign
   the new offset and call `row->abort()`. After callback exit, discard
   the test reference and invoke `Ctrl::purge`. Verify the old head,
   valid name, refused purge and clean release. Reopen, verify
   the old offset, then purge successfully and check the saved head.

**Acceptance.** A new store starts at ID 1. Each open completes once.
A matching reopen reuses the stored ID. A conflict leaves the row
and blocks intact. At ID exhaustion, existing series still open and new
names fail without adding rows. An aborted purge leaves the retained head
unchanged. After a successful purge, reopen finds the first retained value
and append resumes at the saved end. Startup and component failures propagate.

### 2. Persist and search standalone integer series

**Modify**

- `zdf/src/ZdfSchema.hh`, `zdf/src/ZdfStore.cc`, `zdf/src/ZdfStore.hh`,
  `zdf/src/ZdfSeries.hh`, `zdf/src/ZdfBlk.hh`
- `zdf/test/ZdfSeriesTest.cc`, `zdf/itest/zdfpersistencetest.cc`

1. Add `DB::BlkInt` and its reflected table in
   [ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh). Mirror the decimal block
   key grouped by series ID and ordered by block number. Keep mutable
   offset and count and give `last` the signed `Int128` field type.
   Register both row formats and configure, initialize, expose and release
   `zdf.blk_int` in [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc) and
   [ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh).
2. Extend the mapping in [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh)
   to `IntDecoder` and its two delta variants. Carry the mapped value type
   through writer input, scalar and vector reads, callbacks and search.
   In [ZdfBlk.hh](../../../zdf_db/src/ZdfDBBlk.hh), share the 128-bit endpoint
   storage. Set and recover integer endpoints directly during initialization,
   synchronization, rollover, save and reload. Compare signed endpoints
   consistently for active and persisted blocks.
3. In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh), use byte positions
   for integer resume and keep partial-byte handling specific to float.
   Restore predictor state from the saved payload. Exercise count-limited
   and byte-limited rollover independently, including retry of the value
   that did not fit.
4. In [ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc), exercise
   all three integer modes with null, both usable signed limits, repeated
   values, wrapping deltas and a difference equal to the null bit pattern.
   Use sorted fixtures for lower bounds before, within and beyond the
   retained range. Split duplicate runs across blocks and repeat after
   eviction, purge and writer reacquisition. Exercise cancellation during
   a load. Keep the original decimal cases.
5. In [zdfpersistencetest.cc](../../../zdf_db/itest/zdfpersistencetest.cc),
   write a partial last block for each mode, reopen in another process,
   check saved endpoints and offsets, append and read the combined sequence.
   Try conflicting family and predictor opens before the valid reopen.

**Acceptance.** All modes reproduce the input sequence and offsets through
cold reload. Lookup returns the earliest matching retained offset even
when duplicates span saved and active blocks. Rejected opens allocate no
second series. The decimal, time and float suites still pass.

### 3. Route every scalar integer dataframe field through integer series

**Modify**

- `zdf/src/Zdf.hh`, `zdf/src/Zdf.cc`, `zdf/src/ZdfStore.cc`,
  `zdf/src/ZdfRead.hh`, `zdf/src/ZdfRead.cc`
- `zdf/test/ZdfStoreTest.cc`, `zdf/test/ZdfTest.cc`, `zdf/test/ZdfFloatTest.cc`,
  `zdf/test/ZdfSeriesTest.cc`, `zdf/test/ZdfOpenFailureTest.cc`
- `zdf/itest/zdfpersistencetest.cc`

1. Extend `DataFrame::Codec`, `SeriesRef` and `DFWriter::WriterRef` in
   [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh). In [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc),
   select the integer mode in `describe` for all ten signed and unsigned
   field types. Preserve exact schema checks in `compatible`. Add matching
   component open and create dispatch in
   [ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc). Select writers by concrete
   type so time still uses decimal delta independently of union ordering.
2. In [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh) and [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc),
   bind native and runtime integer accessors in `RowBinding`. Record
   `UInt128` positions and size reusable checked-value storage when the
   writer acquires the binding. Under `m_appending`, map nulls first,
   validate all those positions once and reuse their values during append.
   On overflow restore the guard and report the field ID and logical offset
   through the writer failure path. Preserve stop and reentrancy behavior.
   Record final positions in `m_fields` after inserting any external time
   placeholder. Use a tagged `ZtArray` for the positions and one for
   the writer's checked `int128_t` values, both in field order. For each
   position call `get<TC::UInt128>(row, f.slot)` directly. Keep the raw
   `uint128_t` until after the unsigned null and signed maximum checks.
   A getter that stops the writer ends this pass immediately. Restore
   the guard and return false without touching the stopped writers.
   During append use the next cached result at each recorded position.
   Never call the ordinary `Field::Get` for those positions.
3. In [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh), extend `ColumnValue`,
   `ColumnBuffer`, `RowView` and follower storage with the signed integer
   alternative. Keep value and buffer tags consistent. In
   [ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc), dispatch validation, lookup,
   batch reads and follow by value type. Use typed nulls before a column's
   start. Capture `m_replayEnd` when following starts and `m_searchEnd`
   for each indexed lookup. Clamp the lookup to its captured end.
   An exhausted search resumes there if the index grows. Replay ends
   at the original boundary. Deliver a qualifying live append once.
4. In [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc), have `ReadContext` allocate only
   the selected typed buffers. In `populate`, restore destination nulls and
   check non-null values against the field's usable bounds before conversion.
   Reject negative unsigned projections, overflow and narrowing into a
   reserved sentinel before calling the row consumer.
   For `UInt128` reject negative non-null values and convert nonnegative
   values to unsigned. Never cast the unsigned maximum to `int128_t`.
5. In [ZdfStoreTest.cc](../../../zdf_db/test/ZdfDBStoreTest.cc), round-trip
   null and both accepted limits for each width through native and runtime
   bindings. Write out-of-range values through direct integer handles to
   test projection failure. Put multiple `UInt128` fields after other
   columns. Round-trip 0 and 2¹²⁷−1. Map 2¹²⁸−1 to null. Reject 2¹²⁷
   and 2¹²⁸−2 with the offending field ID and logical offset. Count
   one getter call per checked field and verify that a rejected row
   changes no count and triggers no notification. Repeat with a leading
   external timestamp and with a getter that stops its writer.
6. In [ZdfTest.cc](../../../zdf_db/test/ZdfTest.cc), separate integer and
   decimal callbacks, spans and keys for mixed frames. Check retained
   offsets, duplicates, wrong buffer and key types, null keys, reentrant
   stop and follow. In [ZdfFloatTest.cc](../../../zdf_db/test/ZdfFloatTest.cc),
   use integer sequence and quantity columns while retaining float price
   checks in native, runtime and live projections.
7. In [ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc), use integer
   handles for the runtime writer-load and cold cancellation fixtures.
   In [ZdfOpenFailureTest.cc](../../../zdf_db/test/ZdfOpenFailureTest.cc),
   target the integer index for the `Int64` frame and keep a decimal
   index failure case so both dispatch paths remain covered.
8. In [zdfpersistencetest.cc](../../../zdf_db/itest/zdfpersistencetest.cc),
   switch the added quantity field to integer handles, reads, keys and
   callbacks in extension, follow and interrupted-creation scenarios.
   Reopen an extended mixed frame from the catalog, check its null prefix,
   physical and logical offsets, lookup and resumed follow.
9. Add a separate mixed-frame scenario to `zdfpersistencetest.cc`.
   Register each worker in `Phases` and run the sequence from `main`
   against one fresh SQLite database. Use an indexed plain `Int128`
   key, a decimal, a timestamp and a float. At row `i` use mantissa
   `i + 1`, epoch plus `i + 1` nanoseconds and `double(i) + 0.5`.
   - Seed 4,095 zero keys then two copies of 10²¹. Verify the duplicate
     crosses the 4,096-value boundary and wait for writer stop.
   - Reopen by key in another process. Lookup of 10²¹ must return 4,095.
     Follow from that key, verify both rows in order, then append
     10²¹ + 1 after catch-up. Require exactly one delivery at 4,097.
     Check all four values at each offset and wait for both stops.
   - Reopen again. Require 4,098 rows and verify the last three rows
     through the restored runtime schema.

**Acceptance.** Both binding paths deliver the same values. In memory,
verify mixed reads, standalone resume and rejection before any append.
Rows without `UInt128` require no extra getter pass. The SQLite driver
verifies mixed-frame and standalone reopen, resumed writes and offsets
in fresh processes.

### 4. Update consumers and verify the complete change

**Modify**

- `zdf/example/zdfprojection.cc`, `packaging/tests/storage/df.cc`
- `zdf/README.md`, `zdf/example/README.md`, `zdf/test/README.md`,
  `zdf/EGM.md`, `zdf/src/EGM.md`

1. In [zdfprojection.cc](../../../zdf_db/example/zdfprojection.cc), use a
   signed 128-bit sequence key and print `RowView::integer` with `ZuBoxed`.
   Keep the example's output stable. The test program
   [df.cc](../../../packaging/tests/storage/df_db.cc) builds against installed
   Zdf headers and libraries. Add an integer round trip alongside its
   decimal delta-of-delta case to check linking and signed arithmetic.
2. Update the [module README](../../../zdf/README.md) with the mapping,
   typed reads and searches, unsigned bounds, name rules, retention and
   six tables. Update the [example README](../../../zdf_db/example/README.md)
   to explain the sequence key and the [test README](../../../zdf/test/README.md)
   to describe boundary and restart coverage. Record public invariants in
   [Zdf's EGM guide](../../../zdf/EGM.md) and storage, dispatch and failure
   behavior in the [source guide](../../../zdf/src/EGM.md).
3. Check other Zdf dependents for obsolete table names and decimal-only
   handling of integer fields. Update affected uses and rebuild them.

**Acceptance.** The documented examples produce their expected output.
The `installed-df` test round-trips integer and decimal values through
both CMake and pkg-config builds. Affected dependents use the new tables
and typed integer interfaces. Report suite results and the final memory
check at handoff.

### Verification plan

- At each phase boundary, inspect the diff against the
  [engineering priorities](../../../docs/guidelines.md),
  [C++ rules](../../../docs/cpp.md), [naming rules](../../../docs/style.md#naming),
  [framework guidance](../../../docs/framework.md) and
  [shard rules](../../../docs/io.md#io-sharding). Follow
  [`skills/audit`](../../../skills/audit/SKILL.md) across all four audit
  topics, including allocation, pin lifetimes and callback completion.
- Run `scripts/zverify --json --module zdf` and
  `scripts/zverify --json --change BASE` with the recorded starting
  revision and the phase paths, including repaired headers. Run
  `scripts/zverify` on changed documents. Inspect `files` and `diagnostics`
  for dependency coverage, unresolved includes and syntax recovery.
  Check each finding against the source and follow the owning module's
  guidelines when fixing it. The starting diff identifies prior work
  but grants no exemptions. Rerun the full checks and affected tests
  after repairs. Record the commands and clean results before advancing.
- Follow the [build](../../../docs/build.md) and [test](../../../docs/testing.md)
  guides. Batch edits through each acceptance milestone and reuse the
  configured Clang Debug tree. Run
  `cmake --build build/clang-debug --target zdf-unit-tests zdf-integration-tests`
  and
  `ctest --test-dir build/clang-debug --no-tests=error --output-on-failure -L '^zdf-(unit|integration)$'`.
  Require all seven unit tests and the SQLite persistence test to run and
  pass. Investigate skipped tests and new diagnostics before continuing.
- At the final milestone, rebuild dependents and the `zdf-examples` target.
  Run the [documented examples](../../../zdf_db/example/README.md) and compare
  their output. Stage the SDK from the same build and run `installed-df`
  through both CMake and pkg-config.
- Run the final Valgrind memory check on series, binding and follower
  lifetimes. Require no invalid accesses or leaks attributable to the change.
  Report commands, results and outstanding checks at handoff.
  Keep other compiler, sanitizer and platform configurations outside this
  incremental build.

*Drafted with EGM*

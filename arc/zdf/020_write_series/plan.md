# WriteSeries bulk writes and value conversions for Zdf and ZdfPq

* **Author** hrogers-kaldron
* **Status** Ready for implementation
* **Date** 2026-12-18
* **Source** [WriteSeries concept brief](concepts_brief.md)

Start with [step 1](#1-align-native-fields-projections-and-the-serial-reference).
Implement steps 1–3 in Zdf before switching the Parquet adapter in
steps 4–5. [Verification](#verification-plan) covers both modules and
the installed SDK. This plan incorporates the
[readiness findings](implementation_readiness_report.md#work-to-resolve)
and supersedes conflicting proposals in the brief.

## Overview

This phase changes how `zdf` interprets native fields and moves the
[`zdf_pq` importer](../../../zdf_pq/README.md#load-and-save) to bulk
writes. The [conversion rules](conversions.md) apply in two steps.
An adapter converts each external logical value to a Z field. Zdf maps
that field to a series consistently across tuple writes, `WriteSeries`,
reads and projections. Native callers can use the same mappings directly.

This is an intentional API change across Zdf and ZdfPq. Timestamps use
`ZuDateTime` (field code `DateTime`). Time intervals use `ZuTime`
(field code `Time`). Callers that currently pass a `ZuTime` timestamp
must switch to `ZuDateTime`.

With `WriteSeries`, a producer binds native columns to a frame once and
submits successive batches from different buffers. Given the same initial
frame and normalized input, bulk writes must match serial writes in stored
values, the observations each reader receives and the first failure.
Callback batch sizes can vary.

If a tuple fails and each series remains internally consistent, the
caller can retry on the same dataframe writer. It retains the source
offset, destination rank and pre-row count while all component writers
stop. The caller supplies the input again from that row whether
the first attempt wrote none of its fields or only some of them. Zdf
skips completed fields without comparing values and writes the missing
fields at the original position. A caller restarting a Parquet load
can pass the saved context to a new writer after the old writer drains.

Importing the same Parquet file under the new rules can produce
different nulls and decimals. For [every Zdf export](conversions.md#range-handling-for-all-zdf-exports),
the application selects `Clamp` or `Null` at runtime. The exporter
continues through range adjustments. Bulk reads, bulk writes and
adapters share [`Zdf::DFIOContext`](conversions.md#shared-operation-context).
The application receives input and output row counts, three conversion
counters and any error together, even when processing stops early.
Bulk readers own a [`Zdf::DFReaderContext`](#bulk-reader-context) with
the logical resume offset. The dataframe writer owns a
[`Zdf::DFWriteContext`](#bulk-write-context) with retry coordinates.
Both extend the common context and expose a const reference to the
application. Individual series have no copy of the dataframe's context.

## The Problem

[Zdf today](../../../zdf_db/README.md#field-and-codec-mapping) excludes
`Bool` and `DateTime` from series fields. It uses `Time` for
timestamps. Under the new rules, `DateTime` identifies an instant and
`Time` measures a duration. A duration of −2 seconds is valid even
though an event two seconds before the frame epoch is invalid.

The [Parquet loader](../../../zdf_pq/src/ZdfPq.cc#L63) and
[exporter](../../../zdf_pq/src/ZdfPqWrite.cc#L224) both use `Time` for
timestamps today. They need to change together so an exported event
retains its instant when loaded again.

The [current importer](../../../zdf_pq/src/ZdfPq.cc#L70) describes
integer fields as `Int128` or `UInt128`. This loses the source width
that determines which value means null. For example, −2⁶³ is the Z
null sentinel for `Int64` and a present value for `Int128`. The current
importer also discards a decimal as null if it loses fractional digits
at scale 18. The new rule keeps the value truncated toward zero.

The [current exporter](../../../zdf_pq/src/ZdfPqWrite.cc#L198) fails
the whole save for an integer beyond the physical output range. It also
allows a present `Int128` value of −2⁶³ to pass through as a present
`Int64`, which Z maps to null on input. Both cases need the same
application-selected policy.

The [import loop](../../../zdf_pq/src/ZdfPq.cc#L350) fills a reusable
tuple for every row, and Zdf reads those fields back to write individual
series. Processing 32 rows per turn leaves that work in place. The
effect of removing it on import latency is unknown.

Sorting a batch by timestamp changes where equal keys land.
An observation equal to the current tail appends. The same timestamp
arriving after a later one goes before the first equal key.

Today a [partial append](../../../zdf_db/README.md#writing-rows) can
leave series of different lengths. A [failed insert](../../../zdf_db/src/ZdfDBTable.cc#L896)
can invalidate the frame after some columns have shifted. Repeating
the insert everywhere would shift those columns twice. Overwriting
every column at that rank would destroy a neighboring row in the
columns that never shifted. Equal timestamps cannot identify which
row to replace.

Today's [insertion contract](../../../zdf_db/README.md#writing-rows)
requires readers to stop for an insert before the end. Keeping them
active introduces a further risk. An insert can move an observation
past a reader's saved position and cause a second delivery. A historical
read spanning the edit can also combine fields from different rows.

## Goals

### Apply the same field rules throughout Zdf

Use the [Z field mappings](conversions.md#z-types-to-zdf) for frame
schemas, writer bindings, appends, inserts, reads and projections.
Retain the six existing storage representations.
Change timestamp fields, time index lookups, callback arguments and
their callers to `ZuDateTime` together. Update tests, examples and
documentation to distinguish instants from intervals.

| Field | Required behavior |
| --- | --- |
| `DateTime` | Use `ZuDateTime` for dates and timestamps. Combining a time of day with an application-supplied date also yields a timestamp. Store seconds from the series epoch at scale 18 in `SeriesType::Time`. Reject missing timestamps and nanosecond offsets outside 0 through `INT64_MAX`. |
| `Time` | Use `ZuTime` for durations and fixed-length intervals. Store signed seconds at scale 18 with nanosecond precision, independent of any epoch. |
| `Bool` | Store false as 0 and true as 1 in signed 128-bit integer storage. External null and overflow both become false. There is no separate Boolean null. |
| Signed and unsigned integers | Preserve width and sign in the schema. Map the source sentinel to series null before widening to signed 128-bit storage. A narrower projection can fail even when the write succeeds. |
| `Decimal` | Use `ZuDecimal` with 38 significant digits and 18 decimal places. Truncate excess fractional digits toward zero. Underflow gives zero and overflow gives null. |
| `Float` | Preserve the `double` value, including signed zero. NaN represents null. |
| `String` | Resolve source dictionary labels first. Store text in the series dictionary if the field belongs to any frame key. Otherwise store UTF-8 directly. Empty text denotes null and takes no dictionary entry. |
| `Bytes` | Store binary data directly. An empty payload denotes null. |

For fields with a distinct null sentinel, an absent value and a present
sentinel yield the same null. For `UInt128`, 2¹²⁸−1 is null. Reject any
other value above 2¹²⁷−1 before any series advances for that row on
either append or insert.

### Use bulk writes for Parquet imports

* Check source compatibility once per writer and layout. Reject missing,
  repeated or incompatible bindings before reading values. Accept fresh
  buffers and different row counts without rebuilding a tuple per row.
* Make `ZdfPq::load` submit decoded columns through `WriteSeries`.
  Append ordered ranges and insert late rows from the same bound columns.
  Check frame constants and drain the current writer before switching
  keys. Preserve source order and duplicate placement across batches.
* Apply [external conversion rules](conversions.md#external-types-to-z)
  to every supported Parquet field, including IDs and constants. Interpret
  logical types before physical carriers. Treat event times as `DateTime`
  and reject null IDs and missing or invalid timestamps.
* Accept [dictionary encoding](parquet_dictionaries.md) for every
  supported input type. A switch to PLAIN within a column chunk must
  preserve the schema, values, conversion counts and diagnostics.
* Preserve the Parquet integer's logical width and sign in `ZfVSchema`
  and in the frame schema created from it. Use signed physical width
  for unannotated integers. Bind the column by its native element type.
  Only Zdf converts that element to the signed 128-bit series value,
  translating a source null to the series null before widening.
* Retain separate `rounded`, `clamped`, `nulled` and `zeroed` totals across
  batches, row groups and frame switches. Increment
  `LoadReport::conversionErrors` and invoke the configured
  diagnostic callback once per decimal overflow to null. Preserve source
  order and report the row group, row and field. Truncation, underflow
  to zero and source nulls produce no decimal diagnostic.
* Compare bulk imports with serial writes of the same normalized values.
  Check reopened data, submitted rows, completed local saves and conversion
  diagnostics. Keep accepted rows and the first fatal error visible even
  if a later page fails to decode. Preserve the original event and source
  coordinates when known. Distinguish acceptance, input buffer release
  and local save completion. Zdb provides durability.

### Apply the Zdf export rule to Parquet saves

* Apply the [general export rule](conversions.md#range-handling-for-all-zdf-exports)
  to `ZdfPq::save` through a runtime enum with two modes, `Clamp` and `Null`.
  The application selects one mode for the entire save, independently
  of compression. The choice leaves the source frame unchanged.
* Allow dictionary output for every supported Parquet field. Choose
  [the encoding per column chunk](#choose-the-output-encoding) after
  conversion. Keep PLAIN for columns where a dictionary adds overhead.
* Preserve event times as UTC nanosecond timestamps. Keep the primary
  timestamp required in both modes. Emit logical nulls for existing
  optional Z nulls. These contribute zero to all four counters.
  A missing required value still fails validation.
* For each present integer, compare the full stored value with the
  [usable Z range](../../../zu/src/ZuCmp.hh#L87) of the output's logical
  width and sign before narrowing. This range excludes its null sentinel.
  A narrow [tuple projection](../../../zdf_db/src/ZdfDBTable.cc#L253) can fail
  before the exporter sees the value. Supply the exporter with the
  full-width series value so it can apply the mode itself. Keep the
  range checks for ordinary projected reads unchanged.

| Output field and mode | Value below the usable minimum | Value above the usable maximum |
| --- | --- | --- |
| Required, either mode | Write the minimum as present. | Write the maximum as present. |
| Optional, `Clamp` | Write the minimum as present. | Write the maximum as present. |
| Optional, `Null` | Write a logical null. | Write a logical null. |

Increment `clamped` or `nulled` once per adjustment according to the
result, including values below the minimum. Two affected
columns in one row contribute two. Count across all columns and row
groups, including each occurrence of a repeated constant. Preserve
in-range values unchanged. Neither mode aborts the save or raises an
error callback for a range adjustment.

Return `Zdf::DFIOContext` at save completion. Nonzero conversion
counts alone leave the save successful. On success
`outRows` gives the row count in the [published file](../../../zdf_pq/src/ZdfPqWrite.cc#L598).
The application can report an error at that point without undoing publication.
Unrelated failures such as a write or compression error still fail
the save and preserve the previous destination.

### Restart at the failed row

* Give the caller the first source offset to resubmit and retain the
  corresponding Parquet row group and row in `zdf_pq`. A frame rank
  describes where a row belongs in storage. It can differ from the
  source offset and can be unknown if lookup failed.
* Before the first field of each tuple, capture the aligned logical
  row count `N` and the destination rank `P`. For an append, `P = N`.
  For a late insert, `P < N`. On partial failure stop all component
  writers and invoke the dataframe error callback once with the original
  error, source offset, `P` and `N`. Keep those coordinates unchanged
  through repeated retries. Wait for stop completion before reacquiring
  the component writers.
* Accept the same restart request after a clean rejection or a possible
  partial write. The caller resubmits the same logical row. Skip completed
  fields without checking their values against the input. Write only
  missing fields. Preserve the accepted prefix, later stored rows and
  the order of equal timestamps. The caller need not identify or repair
  individual series.
* Make retries idempotent while the writer or caller retains the context
  and each series remains internally consistent. A repeated
  retry must neither duplicate a row nor shift a column twice. Deliver
  each successful append once to an uninterrupted live reader.
* Report clean rejection versus possible partial write for logging and
  diagnosis. Neither outcome by itself establishes which local saves
  completed.

### Preserve reader behavior and bound resource use

* Keep [live readers](live_readers.md) active across inserts for both
  single and bulk writes. During uninterrupted live reading, deliver
  each matching append exactly once and skip historical inserts.
  In the [six-row example](examples.md#followers-skip-late-insertions),
  a live reader sees **A B C F** and a fresh read sees **E D A B C F**.
  Keep historical fields aligned across edits.
* Let series readers observe successful field appends even if a later
  field fails. Deliver a tuple only after the final series signals and
  the frame writer accepts the row, even for projections that omit that
  series. Keep borrowed text and bytes valid through callback return.
  Callers that retain a value must copy it during delivery.
* Bound decoding memory and work per shard turn. Measure writer cost
  separately from import through writer stop. Compare latency, peak
  memory, copies, allocations and getter calls against the reused tuple
  on narrow and wide frames.

## Non-Goals

* Backwards compatibility and data migration. This phase provides no
  compatibility shims, legacy schema detection or conversion of existing
  frames.
* Changing the catalog format, codecs, Parquet types or page versions.
  Extend the [Parquet profile](../../../zdf_pq/README.md#supported-parquet-profile)
  only to read and write dictionaries for the types each path supports.
* Storing `UDT` or vector field codes directly as series values. Producers
  must convert each value to a supported field type first.
* Adding an Arrow adapter in this phase or requiring either format to
  use `WriteSeries`.
* Transactional rollback and automatic replay. The caller initiates a
  restart at the reported offset.
* Adding durability mechanisms to Zdf. [Zdb](../../../zdb/README.md)
  owns persistence and recovery.

## Open Questions

No open questions remain. The decisions below continue the numbering
from the [live reader decisions](live_readers.md).

* **Q6. Closed.** The author excluded backwards compatibility and data
  migration. The new field meanings apply directly.
* **Q7. Resolved.** Zdf handles out-of-order rows in a mixed batch.
  The bound columns at each source position form a logical tuple.
  `zdf_pq` selects one frame, checks constants and submits the rows
  in source order. The frame writer uses the primary `DateTime` index
  to choose between appending and inserting each row.
* **Q8. Resolved.** Report the source offset, the fully accepted count,
  the pre-row count and the original failure with field and frame rank
  when known. Distinguish clean rejection from a possible partial write
  for diagnostics. The [restart procedure](#restart-at-the-failed-row)
  skips completed fields without comparing or overwriting their values.
* **Q9. Resolved.** Only decimal overflow to null counts as a conversion
  error and triggers a diagnostic. In the [Parquet fixture](../../../zdf_pq/test/ZdfPqTestData.hh#L45),
  row 1 produces one error per group for `price`. The truncated
  `fraction` has coefficient 1 at scale 18 and adds one to `rounded`
  without producing an error.
* **Q10. Resolved.** The application selects [`Clamp` or `Null`](conversions.md#range-handling-for-all-zdf-exports)
  for every Zdf export and receives the four counters at completion.
  This replaces the range error proposed in the [brief](concepts_brief.md#key-decisions--staging-for-next-steps).
  The [import rule](#load-a-signed-64-bit-parquet-column) still uses the
  source field's own null sentinel.
* **Q11. Resolved.** Support caller-initiated retry with the retained
  coordinates and internally consistent series. The dataframe writer
  reacquires the component writers after drain.
* **Q12. Resolved.** Every Zdf exporter clamps a present out-of-range
  value in a required field, including in `Null` mode. Count it once.
  Timestamp overflow is a boundary case outside the expected workload.
* **Q13. Resolved.** Bind [`UInt8Vec` to `Bool`](conversions.md#boolean-columns-in-writeseries).
  Zero is false and every nonzero byte is true, including 255.
  This uses the existing Zf vector type.
* **Q14. Resolved.** Define [`Zdf::DFIOContext`](#shared-bulk-io-context)
  for dataframe operations and adapters. `DFWriter` owns the derived
  `DFWriteContext` and exposes a const reference through `context()`.
  Retry uses the retained context after component drain. The loader
  records upstream losses while it can still distinguish an exact zero
  from an underflow.
* **Q15. Resolved.** [`Zdf::DFReaderContext`](#bulk-reader-context)
  publicly derives from `DFIOContext` and adds `next`. One const
  reference exposes progress and the logical resume position. Physical
  series cursors and decoder state remain private.
* **Q16. Resolved.** [Default writers and published data](parquet_dictionaries.md)
  show routine use of numeric dictionaries. Extend `ZdfPq::load` to
  read them, superseding the [brief's profile restriction](concepts_brief.md).
  Include dictionary output in `ZdfPq::save`. The
  [selection rule](#choose-the-output-encoding) uses the existing row
  group bounds and requires no new application setting.
* **Q17. Resolved.** Use `String` and `StringVec` for length-delimited
  text. Exclude `CString` and `CStringVec` from Zdf and ZdfPq, including
  IDs, constants, schema bindings, projections and export. Preserve
  Zf's independent vocabulary. Use [Z scratch facilities](#storage-and-callback-heaps)
  for temporary copies.

### Q11 · Retry by logical end

Assume the frame was aligned before this row and no other write to the
frame or its component series intervenes before retry. Use the original
rank even if the timestamp series has already changed. After the writers
drain, inspect each usable series separately. [Frame count](../../../zdf_db/src/ZdfDBTable.hh#L107)
reports only the first series' end and can already have advanced.

For a complete series edit with a consistent start and payload, compare
the [logical end](../../../zdf_db/src/ZdfDBTable.cc#L87) (start plus physical count)
with the original `N`.

| Logical end | Meaning for this attempt |
| --- | --- |
| `N` | Apply the missing append or insert at `P`. |
| `N + 1` | Skip this field. Do not compare values, write it again or repeat a live notification. |
| Anything else | Reject the retry before modifying any series. |

Check all ends before writing any missing fields. If all ends are
`N + 1`, the row is already present. Resume with the next source row
without emitting new notifications.

The [prefix example](examples.md#one-row-three-different-series-offsets)
starts with six rows. After insertion the physical counts are 7, 2 and 6.
The starts are 0, 5 and 1, so all three logical ends are 7. Use the
current series starts in the comparison. Reject an [invalid handle](../../../zdf_db/src/ZdfDBColumn.hh#L615)
before interpreting its `MaxOffset` result as a count.

## Critical User Journeys

### Load a signed 64-bit Parquet column

* **Given** a signed Parquet integer column containing −2⁶³, an absent
  value and −2⁶³ + 1, the adapter declares the field as `Int64` in
  `ZfVSchema`. The bulk accessor exposes an [`Int64Vec` with `Int64`
  elements](../../../zf/src/ZfStruct.hh#L280).
* **When** Zdf consumes the column, the first two entries both carry
  the `Int64` null sentinel. Zdf translates them to the `int128_t`
  series null and widens the third value unchanged.
* **Then** the frame field remains `Int64`. A bulk read yields two
  series nulls followed by −2⁶³ + 1. Saving the optional field to Parquet
  produces two logical nulls and one present signed 64-bit integer.
  Repeat with plain and dictionary-encoded input.

### Save a frame with values outside the output range

* **Given** two optional native columns declared `Int128` and `UInt128`,
  the first row contains −2⁶³ and 2⁶⁴−1. Both are present at their
  source widths. The second row contains a signed value of 2⁶³ and an
  existing null. The third row contains the usable endpoints −(2⁶³−1)
  and 2⁶⁴−2.
* **When** the application saves the same frame twice with signed and
  unsigned 64-bit output, it selects a different mode for each save.
* **Then** both saves publish three rows. `Clamp` reports `clamped = 3`.
  `Null` reports `nulled = 3`. All other counters remain zero.

| Row | `Clamp` signed | `Clamp` unsigned | `Null` signed | `Null` unsigned | Adjusted values |
| --- | --- | --- | --- | --- | ---: |
| 1 | −(2⁶³−1) | 2⁶⁴−2 | absent | absent | 2 |
| 2 | 2⁶³−1 | absent | absent | absent | 1 |
| 3 | −(2⁶³−1) | 2⁶⁴−2 | −(2⁶³−1) | 2⁶⁴−2 | 0 |

Repeat across a row group boundary. Also save a signed 128-bit series
value of 2³¹ in a field declared `Int32`. Expect 2³¹−1 with `Clamp`
and an absent value with `Null`. Each save reports one affected value.

As a boundary test, use a required event time one nanosecond above
`INT64_MAX` Unix nanoseconds with a frame epoch that makes the stored
offset valid. Both modes write `INT64_MAX` as a present timestamp,
keep the column required and report one adjustment. The exact endpoint
passes through unchanged and contributes zero.

### Load one frame with late and duplicate observations

* **Given** an empty frame with a primary timestamp index and a live
  reader, the importer has two aligned columns. The timestamps are
  10, 10, 20, 10, 10 and 20 seconds after the epoch. An integer column
  identifies the rows as 1 through 6, shown here as A through F.
* **When** `zdf_pq` submits the [six observations](examples.md#two-equal-timestamps-can-take-different-paths)
  as one range, Zdf appends A, B and C. D is earlier than the tail, so
  Zdf finds the first timestamp at least 10 and inserts D at rank 0.
  Once that insert completes, Zdf searches again for E and inserts it
  at rank 0. F equals the tail and appends.
* **Then** the live reader receives A B C F. A historical read returns
  E D A B C F. Splitting the input between D and E or starting with
  A B C already stored must produce the same stored order.

### Retry an append after two fields succeed

* **Given** 100 complete rows, the timestamp and price append at rank
  100 before the volume write fails. Their logical ends are 101, 101
  and 100. Zdf stops all three writers and reports `P = N = 100`.
* **When** the caller retries the row after the writers drain, Zdf
  skips timestamp and price without comparing values and appends volume.
* **Then** all three ends are 101. Timestamp and price readers receive
  no repeat notifications. The final field completes the tuple once.

### Retry a late row after a partial insert

* **Given** A B C are stored, source row 3 (D) belongs at frame rank 0.
  The failure reports source offset 3, rank 0 and pre-row count 3.
  One series has inserted D before A. Another still starts at A.
* **When** the caller restarts at source row 3, Zdf skips the first
  series at end 4 and inserts D before A in the second at end 3. If the first
  attempt failed before changing either series, both insert D. Repeat
  with another failure partway through the retry.
* **Then** each series contains D A B C exactly once before processing
  E and F. The final stored order is E D A B C F. D and E produce no
  live append notifications.

## Technical Plan

### Data flow and responsibility

The importer controls which frame receives a range of source rows.
The frame writer controls the position of each tuple in that frame.
All frame operations run on the owning shard. Native producers enter
at the same binding step and need no Parquet or Arrow dependency.

```text
Parquet pages, dictionaries and definition levels
    |
    v
ZdfPq reader -> typed columns and source coordinates
    |
    v
ZdfPq loader -> select frame, verify constants, submit range
    |
    v
Zdf frame writer <--- native batch and ZfVSchema bindings
    |
    +-- DFWriteContext ---> retain progress and coordinates on DFWriter
    +-- retry ----------> reacquire components, use saved rank and ends
    +-- ordered row ----> append in frame series order
    +-- late row -------> locate, validate neighbors, insert, resume
    |
    +-- series writes --> series readers and completed tuple followers
    +-- completion -----> release inputs, expose writer.context()

Zdf series buffers + frame metadata
    -> bulk read (DFReaderContext) -> ZdfPq range conversion
    -> Parquet pages -> publish -> DFIOContext
```

### Public declarations

These declarations specify the bulk interfaces. Add the fragments to
the stated namespace or class. Existing declarations shown for context
stay in their original scope. Retain the scalar writer overloads.

#### Dataframe types

In namespace `Zdf` in [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh) use the
existing `Offset` (`uint64_t`), `SeriesIndex` (`unsigned`), `FrameKey`
and `FrameString`. Replace the epoch alias and include `ZuDateTime.hh`.
Define `ZtEnumImplNS(ExportMode)` once in `ZdfStore.cc`.

```cpp
using OpenEpoch = ZuUnion<void, ZuDateTime>;
ZtEnumNS(ZdfAPI, ExportMode, int8_t, Clamp, Null);

struct WriteSeries {
  SeriesIndex	destination;
  unsigned	sourceSlot;
};

struct SeriesIOContext {
  uint64_t			rounded = 0;
  uint64_t			clamped = 0;
  uint64_t			nulled = 0;
  uint64_t			zeroed = 0;

  SeriesIOContext &operator +=(const SeriesIOContext &v) {
    rounded += v.rounded;
    clamped += v.clamped;
    nulled += v.nulled;
    zeroed += v.zeroed;
    return *this;
  }
};

struct DFIOContext : public SeriesIOContext {
  uint64_t			inRows = 0;
  uint64_t			outRows = 0;
  ZuUnion<void, ZeException>	error;

  DFIOContext &operator +=(const SeriesIOContext &v) {
    SeriesIOContext::operator +=(v);
    return *this;
  }
};

struct DFReaderContext : public DFIOContext {
  Offset	next = MaxOffset;
};

struct WriteField {
  unsigned	sourceSlot;
  int		element;
  FrameString	name;
};
using WriteLayout = ZtArray<WriteField, ZtArrayHeapID<"Zdf.WriteLayout">>;

struct DFWriteContext : public DFIOContext {
  Offset	retryOffset = MaxOffset;
  Offset	rank = MaxOffset;
  Offset	preRows = MaxOffset;
  SeriesIndex	series = NoSeries;
  bool		partial = false;
  bool		retryable = false;
  FrameKey	key;
  ZuSemVer	version;
  WriteLayout	layout;
};
```

`layout[destination]` records the source slot, scalar `ZfFieldTC`
element code and owned source field name. The code has the type of
[`ZfVFieldType::code`](../../../zf/src/ZfStruct.hh#L758). Retain this
identity across submissions. Reset progress and retry state in place.
Copy the layout only for a retained recovery snapshot. Keep callable
getters and borrowed vector views private to the writer.

#### Writer acquisition and completion

Reuse these existing [namespace aliases](../../../zdf_db/src/ZdfDBColumn.hh#L78).

```cpp
using ErrorFn = ZmFn<void(ZeException), ZmFnHeapID<"Zdf.Series.ErrorFn">>;
using StopFn = ZmFn<void(), ZmFnHeapID<"Zdf.Series.StopFn">>;
```

In the public section of [`DataFrame`](../../../zdf_db/src/ZdfDBTable.hh#L144)
reuse `ReadyFn` and add the two overloads below. Require the error
callback on both bulk entry points.

```cpp
using ReadyFn = ZmFn<void(ZmRef<DFWriter>), ZmFnHeapID<"Zdf.Frame.ReadyFn">>;

bool write(
  const ZfVSchema *schema, ZuSpan<const WriteSeries> bindings,
  ReadyFn ready, ErrorFn error);
bool recover(
  const ZfVSchema *schema, ZuSpan<const WriteSeries> bindings,
  const DFWriteContext &savedContext, ReadyFn ready, ErrorFn error);
```

In the public section of [`DFWriter`](../../../zdf_db/src/ZdfDBTable.hh#L411)
add `DoneFn`, the three bulk operations and accessors. Reuse the
existing `stop` declaration.

```cpp
using DoneFn = ZmFn<void(const DFWriteContext &), ZmFnHeapID<"Zdf.DFWriter.DoneFn">>;

bool submit(const void *batch, Offset first, Offset count, DoneFn done);
bool insertAt(Offset rank, const void *batch, Offset row, DoneFn done);
bool retry(const void *batch, Offset first, Offset count, DoneFn done);
void stop(StopFn done = {});

const DFWriteContext &context() const;
Offset rowsSubmitted() const;
Offset rowsCompleted() const;
```

`batch` points to one object described by the bound vector schema,
either a native record or a runtime `ZfVTuple`. Each bound field
supplies its read-only view through `field->get.get<Code>(batch, slot)`.
For example, `Int64Vec` supplies a view of `int64_t` elements. The
separate persisted frame field is `Int64`. A `StringVec` element is
`ZuCSpan`. Unbound routing columns never enter the writer. An empty
range can use a null batch. Reject a null batch for a nonempty range.
Check coverage before indexing any view.

The caller keeps the finished schema alive and unchanged through
final stop. Consume the binding span and saved snapshot synchronously
on acquisition, taking ownership of any state needed afterwards.
An admitted acquisition calls `ready` with a retained handle or
`error` with the acquisition failure. After readiness the same error
handler receives writer failures. `done` on an admitted bulk attempt
receives the writer's `context()` by reference. Failure invokes
`error` once and still completes the attempt after drain. A stop
callback takes no arguments. Read the final error and counts from
the retained handle there. Keep this control flow safe for inline
callbacks, including a stop requested by the error handler.

#### Reader declarations

Declare the dataframe callback in [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh#L39).
Keep `ReadDoneFn` for individual series and private fills returning
`ReadResult`. Reuse `BatchFn` for follower delivery.

```cpp
using DFReadDoneFn = ZmFn<
  void(const DFReaderContext &), ZmFnHeapID<"Zdf.Frame.ReadDoneFn">>;
using BatchFn = ZmFn<void(FollowCtrl &, ReadRange), ZmFnHeapID<"Zdf.BatchFn">>;
```

In `DataFrame` use these signatures for buffer, runtime and scan
operations. Update the typed forwarding overloads and `followTime`,
`locateTime` and typed timestamp providers to match. Keep each existing
typed callback heap ID.

```cpp
using TimeFn = ZmFn<ZuDateTime(const void *), ZmFnHeapID<"Zdf.Frame.TimeFn">>;
using ObjectFn = ZmFn<
  void(Offset, ZuDateTime, const void *), ZmFnHeapID<"Zdf.Frame.ObjectFn">>;
using ScanFn = ZmFn<
  Event(Offset, ZuDateTime, const void *), ZmFnHeapID<"Zdf.Frame.ScanFn">>;

void read(Offset first, ZuSpan<const ReadSeries> selection, DFReadDoneFn done) const;
void readBy(
  SeriesIndex index, SeriesValue key, ZuSpan<const ReadSeries> selection,
  DFReadDoneFn done) const;
void readTime(
  ZuDateTime time, ZuSpan<const ReadSeries> selection, DFReadDoneFn done) const;
void read(
  ZfVSchema *schema, Offset first, Offset count, ObjectFn fn,
  DFReadDoneFn done, SeriesIndex external = NoSeries);
void readBy(
  ZfVSchema *schema, SeriesIndex index, SeriesValue key, Offset count, ObjectFn fn,
  DFReadDoneFn done, SeriesIndex external = NoSeries);
void readTime(
  ZfVSchema *schema, ZuDateTime time, Offset count, ObjectFn fn,
  DFReadDoneFn done, SeriesIndex external = NoSeries);
void scan(
  ZfVSchema *schema, Offset first, Offset count, ScanFn fn, DFReadDoneFn done);
```

Add `const DFReaderContext &context() const` to `FollowCtrl`,
`ReadJoin` and `DataFrame::ReadContext`. Finite readers expose that
reference through `DFReadDoneFn` until callback return. A follower
exposes it through the retained `FollowCtrl`.

#### Parquet declarations

In [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh) keep `Compression` and
`ConstantNames`, replace `SaveResult` and update the following types
in `ZdfPq`. Pass the report and save context by value to transfer
ownership at completion. Borrow a diagnostic only for its callback.

```cpp
struct LoadIssue {
  ZeException		event;
  Zdf::FrameKey		key;
  Zdf::FrameString	field;
  uint64_t		row = Zdf::MaxOffset;
  unsigned		group = unsigned(-1);
  Zi::Path		path;
  ZuUnion<void, Zdf::DFWriteContext> writer;
};

using DiagnosticFn = ZmFn<
  void(const LoadIssue &), ZmFnHeapID<"ZdfPq.DiagnosticFn">>;

struct LoadOptions {
  Zdf::FrameString	nameSpace;
  ZuSemVer		version;
  Zdf::FrameString	id;
  Zdf::FrameString	time;
  ConstantNames		constants;
  Zdf::OpenEpoch	epoch;
  DiagnosticFn		diagnostic;
  ZuUnion<void, LoadIssue> restart;
};

struct LoadReport {
  Zdf::DFIOContext	io;
  LoadIssue		issue;
  Zdf::Offset		rowsSubmitted = 0;
  Zdf::Offset		rowsCompleted = 0;
  Zdf::Offset		conversionErrors = 0;
};

using LoadFn = ZmFn<void(LoadReport), ZmFnHeapID<"ZdfPq.LoadFn">>;
using SaveFn = ZmFn<void(Zdf::DFIOContext), ZmFnHeapID<"ZdfPq.SaveFn">>;

ZdfPqAPI void load(
  Zi::Path path, Zdf::Store &store, LoadOptions options, LoadFn done);
ZdfPqAPI void save(
  Zi::Path path, Zdf::Store &store, Zdf::FrameKey key, Zdf::ExportMode::T mode,
  SaveFn done, Compression::T compression = Compression::Snappy);
```

`report.io.error` determines load success. On fatal failure populate
`issue` with the same event and its location. Set `issue.writer` only
for an interrupted write that can resume after drain. The caller can
move that issue into `options.restart`. Both optional unions default
to `void`. Decimal diagnostics carry no recovery snapshot.

### Storage and callback heaps

Follow [Z's storage rules](../../../docs/framework.md#storage-and-lifetime)
and [callback conventions](../../../docs/framework.md#callbacks).
Use the `ZmFnHeapID` tags in the declarations for allocating closures.
Keep the contexts inside their owners. A captureless callback with a
bound pointer borrows that object. Direct [owning capture](../../../zm/src/ZmContext.hh#L96)
of `ZmRef<T>` requires a `ZmPolymorph` base, as in `DFWriter::Insert`
and `DataFrame::ReadContext`. Use `mvFn` for a one-shot transfer of
such a reference.

`DFWriter` derives from `ZmObject`. Each admitted attempt retains a
`ZmRef<DFWriter>` through completion, including inline failure and
drain. Carry that reference across suspension and release it after
`done` returns. Bind a borrowed pointer only while this retention
covers the callback. A completion that needs only the context uses
`[](const DFWriteContext &result) { ... }` without capturing the
writer. Apply the same lifetime check to `Import` and `Export`.
When a continuation must itself own a non-polymorphic reference, use
the named callback heap for its owning closure.

| Lifetime and use | Type and heap ID |
| --- | --- |
| Frame, writer and outstanding insert | Existing `ZmHeap` owners `Zdf.DataFrame`, `Zdf.DFWriter` and `Zdf.Frame.Insert` with `ZmRef` retention |
| Per-destination executable bindings | Extend `DFWriter::BoundWriter` in `Writers` on `Zdf.Writers` with the resolved getter, conversion and current view. Clear views on input release. |
| Snapshot layout and names | `WriteLayout` on `Zdf.WriteLayout` and `FrameString` on `Zdf.Frame.String`. Own name bytes even when the source was a span. |
| Reader and subscription ownership | Existing `ZmHeap` IDs `Zdf.ReadJoin`, `Zdf.ReadContext` and `Zdf.Follower`. Keep `Zdf.ReadBatch` for typed arrays and `Zdf.Read.DirectEntries` for selection metadata. |
| Direct payloads and offsets retained across fills | `BArray` on `Zdf.BArray` and `ZtArray<Offset, ZtArrayHeapID<"Zdf.Read.Offsets">>` per distinct selection |
| Parquet adapter owners | Existing `ZmHeap` IDs `ZdfPq.Import`, `ZdfPq.Reader` and `ZdfPq.Export` |
| Parquet metadata and recovery | `ConstantNames` on `ZdfPq.ConstantNames`, `Zi::Path` on `Zi.Path`, and `ZtArray<WriteSeries, ZtArrayHeapID<"ZdfPq.Bindings">>` for the acquisition span |
| Parquet decoded columns and output | Reuse `ReadArray<T>` on `ZdfPq.Read`, `Bytes` on `ZdfPq.Bytes`, `WriteBytes` on `ZdfPq.WriteBytes` and `Columns` on `ZdfPq.ExportColumns` |

Use Z scratch facilities for every temporary copy. Use
[`ZtScratch`](../../../zt/src/ZtScratch.hh) with a named array for
variable-length data, including `Zdf.Writer.Values`, `Zdf.Writer.DirectSlots`
and `Zdf.BArray`. Use [`ZmLocal`](../../../zm/src/ZmLocal.hh) for a
temporary object and `ZfLocal` for a schema-owned local tuple. For
per-chunk output selection use `ZtScratch` with `WriteBytes` and
`ZtArray<unsigned, ZtArrayHeapID<"ZdfPq.Indices">>`. Scope scratch to
one synchronous call. Decode directly into the retained owner's final
buffer when data must survive a return, suspension or cancellation.
Never retain a pointer into scratch or stage a copy solely to add NUL.

### Bind fields once and refresh each batch

Extend [`DataFrame` and `DFWriter`](../../../zdf_db/src/ZdfDBTable.hh#L144) with
column binding and submission. Keep one set of component writers for
the frame. A `WriteSeries` binding pairs the destination series index
with a source field slot. The writer resolves the vector getter, element
code and conversion once, storing the bindings in destination order.
For source slots `size, id, time` and frame series `time, size`, the
bindings are 0 → 2 and 1 → 0. The importer uses slot 1 for routing.

| Public operation | Contract on the frame shard |
| --- | --- |
| `WriteSeries{destination, sourceSlot}` | Bind one destination series to one source vector field. |
| `DataFrame::write(schema, bindings, ready, error)` | Require equal logical ends. Validate a finished source schema and one binding per series. Reject missing, duplicate or incompatible bindings before fetching values. Identify the field and types on mismatch. |
| `DataFrame::recover(schema, bindings, savedContext, ready, error)` | Acquire a fresh handle for one interrupted operation using the [recovery checks](#stop-on-failure-and-resume-at-the-original-position). Admit only `retry` or final stop first. |
| `DFWriter::submit(batch, first, count, done)` | Fetch each bound view once, check coverage and consume rows in order. Use the primary timestamp index for mixed input. Without it, append the range. |
| `DFWriter::insertAt(rank, batch, row, done)` | Submit one row at a known rank. Validate the supplied position and ordered neighbors. |
| `DFWriter::retry(batch, first, count, done)` | Supply the remaining input starting with the failed tuple after drain. Finish that tuple before resuming the suffix. |
| `DFWriter::stop(done)` | Close admission, settle pending work, drain components and report local save results. |

Use the existing frame ready and error callback conventions. Acquisition
and bulk submission calls return `false` on busy admission without a
callback or context change. Keep one outstanding attempt. Each admitted
submit, insert or retry receives one `done` after releasing all input
and clearing the busy state. On failure first finish the component
drain. Callbacks may run inline. Read `context()` before starting new
work. Keep the schema and copied binding descriptors through final stop.

Use [Zf vector views](../../../zf/src/ZfStruct.hh#L831) only for the
current submission. A subsequent batch may contain seven rows at new
addresses after a 32-row batch. Retaining the previous `ZuVArray` would
retain stale addresses and lengths. The caller owns the batch and any
referenced bytes through completion. A schema can outlive many batches.

### Share conversions between scalar and bulk paths

Update [frame description and field mapping](../../../zdf_db/src/ZdfDBTable.cc#L130)
and [store metadata](../../../zdf_db/src/ZdfDBStore.cc#L382) together.
Keep the declared code for projection, constants and reopening. Bind
the storage conversion independently of the [frame compatibility check](../../../zdf_db/src/ZdfDBTable.cc#L204).
Use the same source-sentinel checks, range checks and row preparation
for native objects, runtime tuples and column elements. Value-dependent
checks run only when the writer reaches that row.

* When binding `UInt8Vec` to `Bool`, select a conversion that tests the
  raw byte for zero. Store 0 for false and 1 for true on both append
  and insert. Bypass the integer null check for this binding. For an
  integer destination, keep the `UInt8` sentinel check. The [worked
  example](examples.md#bind-a-byte-vector-to-a-boolean-series) covers both.
* Resolve `String` labels before committing dictionary changes.
  Use lengths throughout. Never scan for a terminator or add one.
* Move epoch and instant APIs in [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh),
  [ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh), [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh),
  frame callbacks and [time lookups](../../../zdf_db/src/ZdfDBRead.cc#L113)
  to `ZuDateTime`. Only indexed `DateTime` selects the primary timestamp.
  Subtract the epoch before checking the offset in nanoseconds. Add the
  epoch back on projection. Keep bulk timestamp values in decimal seconds.
* Map a `Time` interval through the decimal series path. Convert signed
  nanoseconds to scale-18 seconds and back without consulting an epoch.
  Exercise negative fractions, zero and null independently.

Preserve per-row staging of direct bytes, dictionary reservations and
checked unsigned values. Reject an invalid row before advancing its
first series whenever the failure is detectable during preparation.
Avoid allocating or filling a runtime tuple for each source row.

### Process a mixed submission in source order

Move the [importer's tail lookup and late-row handling](../../../zdf_pq/src/ZdfPq.cc#L330)
to the bound frame writer. Read the last stored primary timestamp at
acquisition when there is one. On an empty frame the first valid row
appends. Compare each row with the current tail, including changes from
previous submissions and any accepted nested write.

1. Capture the pre-row count. Append an equal or later timestamp in
   frame order. Advance the tail only on a successful append.
2. For an earlier timestamp, pause consumption and call
   [`locateTime`](../../../zdf_db/src/ZdfDBRead.cc#L113). Retain the input
   row until the lookup completes. Use the first rank with a timestamp
   greater than or equal to the incoming key.
3. Reuse [insertion validation and application](../../../zdf_db/src/ZdfDBTable.cc#L805)
   with the prepared column values. Check retention, implicit prefixes
   and both neighbors in every ordered series. Resume after the insert
   completes. Each late row gets its own lookup.
4. Advance the source position only after full acceptance. Use the
   current shard turn's remaining row allowance across inline callbacks.
   Post the continuation when that allowance runs out. A delayed callback
   resumes at its pending operation without processing the row twice.

### Stop on failure and resume at the original position

Store the first error in the writer's context before starting component
shutdown. Stop all component writers on a partial dataframe write.
Invoke the dataframe error callback once, preserving the original event, source position,
field, rank and pre-row count when available. Include the diagnostic
distinction between clean rejection and possible partial change. Send
one completion per attempt even when stop or an error
callback runs inline. The importer must wait for the drain before
releasing the writer or reporting final local save counts.

Keep the [normal acquisition check](../../../zdf_db/src/ZdfDBTable.cc#L341)
for equal logical ends. On retry the dataframe writer reads its retained
coordinates and applies the [Q11 check](#q11--retry-by-logical-end)
before admitting any writes. Skip completed fields during insertion
validation and application. For missing fields, use the original rank
and each series' start to derive its physical position. Preserve the
implicit prefix rules. Recheck alignment before admitting the next row.
Do not repeat a time lookup, compare completed values or register their
dictionary labels again.

Complete each prefix edit by updating that series' start immediately.
An implicit null moves the start forward one with no physical growth.
A successful materialized insertion before the old start sets it to
`P`. Both increase the logical end by one. Persist changed starts on
both success and failure before completing the attempt. A failed
catalog update or inconsistent series precludes retry. Preserve the
first error, invalidate through the storage failure path and never
undo a completed field.

For a fresh handle, `recover` checks the saved frame key, schema
version and binding layout on the owning shard before ordinary writer
admission would reject unequal ends. Require a drained attempt with
an unaccepted row and `retryable` set. When positioned, require
`P ≤ N` and `N + 1` strictly below `MaxOffset`. Validate starts and
all logical ends before mutation. Reject missing coordinates
after possible mutation. A clean failure before positioning can use
ordinary aligned acquisition. The caller supplies the same tuple and
ensures no intervening writes. Never compare its contents. Rebuild
the tail after repair before positioning the next row.

For a retried append, keep the caller's resubmitted row available to
populate a completed tuple even when its earlier fields were skipped.
Only a newly successful final series append can trigger delivery.
If all fields already advanced, proceed without another notification.
Keep standalone series failure handling separate. Zdb owns durability.

### Deliver aligned values to readers

Apply the [approved reader rules](live_readers.md) to scalar and bulk
writes. In [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh#L1406), publish
the physical insertion count once at successful edit completion after
writer preparation. An implicit null adds zero. Materializing a gap adds
the gap length plus one. A block split adds nothing extra. Rejection
leaves the count unchanged.

* Each reader samples the count on open and on every transition to
  `Live`. Settle the difference before live delivery, pause or stop.
  Discard stale decoder state while preserving a pending lower bound.
  Report the effective live offset without decoding. An explicit seek
  selects a new position. Historical replay never applies the live shift.
* Keep individual series callbacks in append order. Advance a recipient
  before its callback and honor removal of another reader. Record the
  final-series signal with the active frame write. Publish a full tuple
  after acceptance and clearing the writing state, even for a projection
  omitting the final field. Finish delivery before draining a stop
  requested by a successful final callback. Suppress tuples on failure,
  independent repair and historical insertion.
* In [ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc#L167), capture starts and
  insertion counts for the entire historical join, including its lookup
  index. Defer lookup during an edit. If coordinates changed before
  delivery, drain and retry the undelivered range together. Propagate
  cancellation or failure with the original series, offset and cause.
* Guard the entire frame from the first insertion mutation through
  publication of consistent starts and ends. A partial insert can
  shift one column while leaving the next untouched. Even a stable
  snapshot of the shorter range can then pair unrelated values.
  On failure drain and fail undelivered joins and reject new frame
  reads, scans, keyed lookups and historical replay with a repair
  error. Include projections omitting the affected field. Keep the
  guard through writer release. On reopen treat unequal logical ends
  as requiring repair before joined delivery. Allow standalone series
  reads. Clear the guard after successful realignment and catalog
  completion, then repeat any affected lookup.
* Keep the first undelivered slot separate from the next live position.
  An insertion alone never flushes a batch. Finish a buffered contiguous
  range before adding an append across a gap. Check pause and stop before
  a posted flush. Resume a pending batch first, discard it on seek and
  return its first undelivered offset on stop.

For direct text and bytes, share one synchronous `ZtScratch` copy or
decode per observation. In [ZdfRead.hh](../../../zdf_db/src/ZdfDBRead.hh)
and the series reader, keep asynchronous bytes in batch-owned storage
per distinct selection. Track offsets until growth ends, then form
borrowed spans. Charge bytes and outstanding fills to a tunable shard
budget through callback return or cancellation. On exhaustion fail the
read and drain pending fills before returning slots. Measure the default
budget with narrow and wide frames. Hold the series lock only during
copy or decompression and actual insertion mutations. Release it before
waiting for I/O or calling application code.

### Shared bulk IO context

Declare the [public context schema](conversions.md#shared-operation-context)
once in [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh). `Zdf::DFIOContext`
inherits the four [per-value counters](conversions.md#conversion-counters)
from `Zdf::SeriesIOContext`. Use `+=` to merge these counters alone.
The derived context adds two
zero-initialized `uint64_t` members, `inRows` and `outRows`. Its final member is
`ZuUnion<void, ZeException> error`. Start with `void`. On failure keep
the first exception and all progress in the same context. The dataframe
operation owns it. Individual series keep their existing `ReadResult`,
`LocateResult` and writer callbacks.

| Operation | `inRows` | `outRows` |
| --- | --- | --- |
| Finite dataframe read | Available input rows in the selected range after lookup, retention and buffer limits | Complete rows delivered to the caller |
| Bulk subscription | Rows admitted for replay or live delivery during this subscription | Complete rows delivered across its callbacks |
| `WriteSeries` submission | Requested row count, including an unprocessed suffix | Fully accepted source rows in order |
| Parquet load | Rows in the validated file or requested restart suffix | Rows accepted by Zdf across all frame writers |
| Parquet save | Rows in the selected frame range at the start of the save | Complete rows processed for output, equal to published rows on success |

If an error prevents determining the input range, leave `inRows` at
zero and return the error. A valid empty range has both row counts
zero and no error. A cell adjustment alone leaves `error` empty and
the row can still succeed. A new submission resets the counts. Retrying
an interrupted submission continues the same operation.

* For [bulk readers](#bulk-reader-context), update the context once
  for the joined rows, including rows with implicit nulls. Keep the
  next offset explicit because lookup and retention can move the first
  position.
* For writes, [`DFWriteContext`](#bulk-write-context) reports the accepted
  prefix. It excludes a failed tuple even if several fields advanced.
  A later drain failure preserves the prefix.
* For an adapter, establish the outer input range once. Combine
  successful row counts across disjoint ranges. Never sum the same
  rows over columns, decoding, submission and drain. Add each conversion
  where it occurs. A normalized zero arriving at Zdf carries no evidence
  of upstream underflow. Keep that count in the loader's result.

### Bulk reader context

`Zdf::DFReaderContext` publicly derives from `Zdf::DFIOContext`.
Its only additional member is `Offset next`, the logical dataframe
position at which reading would resume. Keep physical series offsets,
block numbers, decoder state and pending fills private.

Expose `const DFReaderContext &context() const` on the reader and on
[`FollowCtrl`](../../../zdf_db/src/ZdfDBRead.hh) for bulk subscriptions.
For the finite `read`, `readBy`, `readTime` and `scan` entry points,
pass that same const reference as the sole completion argument.
Keep the owner alive through callback return. Concurrent reads of
one frame have independent contexts.

* Initialize `next` to `MaxOffset` while the start is unknown. After
  lookup and retention checks set it to the first selected position
  or the end for a lookup with no match. Count a logical row
  once across all columns, repeated selections and internal batches.
  Advance `outRows` and `next` when aligned rows reach the caller.
  For scans, advance after each successful row callback. On failure
  leave `next` at the first undelivered row, including when a later
  projection fails within the same batch.
* Count rounded, clamped, nulled and zeroed values at the conversion that
  observes them. Exact full-width reads leave all three at zero.
  Keep a projection range error fatal. Capture the original exception
  in `error` before invoking completion or the error callback.
* Keep tentative counts with pending fills. Discard them when a join
  must be reread after an edit. A failed fill contributes no output
  rows. A reader's counters never include later conversions performed
  by an exporter.
* A bulk follower keeps cumulative counts from start through stop.
  Update the context before calling the application. Keep `ReadRange`
  for the current delivery. While a batch awaits delivery, `next`
  identifies its first undelivered slot. Otherwise expose the settled
  logical position, including any pending live shift. Pause preserves
  the batch. Stop reports the same position as `context().next`.
  A seek discards pending slots and replaces `next` without changing
  the delivered count. Deliberate replay counts as another read.
* In the [six-row case](examples.md#bulk-operation-contexts), after
  A B C and the two historical inserts, a caught-up reader has
  `outRows = 3` and `next = 5`. Delivering F changes them to 4 and 6.
  The application can resume from `next` without inspecting any
  component series.

### Bulk write context

`Zdf::DFWriteContext` publicly derives from `Zdf::DFIOContext`.
[`DFWriter`](../../../zdf_db/src/ZdfDBTable.hh#L411) owns one instance and exposes
`const DFWriteContext &context() const`. Inspect it on the frame shard.
The reference stays valid while the writer lives. Its values change
when work resumes. Read them before starting another operation from a
callback. Copy the context only when an independent snapshot is needed.
Keep the writer alive during every callback, including inline completion.

| Additional member | Type | Meaning |
| --- | --- | --- |
| `retryOffset` | `Offset` | First unaccepted source position in the original submission, `first + outRows` on row failure. |
| `rank` | `Offset` | Original destination position `P` for that tuple. |
| `preRows` | `Offset` | Aligned logical count `N` before the first series write for that tuple. |
| `series` | `SeriesIndex` | Failing destination series when known. |
| `partial` | `bool` | True when a field may have advanced. Use for diagnosis only. |
| `retryable` | `bool` | True after drain only when the failed row can be resumed safely. |
| `key`, `version` | `FrameKey`, `ZuSemVer` | Identify the destination and its schema for recovery. |
| `layout` | Owned binding descriptors | Retain source slots, names and element codes in destination order, without borrowed views. |

Keep `rowsSubmitted()` and `rowsCompleted()` as cumulative counters
on `DFWriter` across its submissions. A new handle starts both at zero.
Count a logical row once at its first mutation dispatch, including
one that fails. A same-handle retry of that row adds no second attempt
to this count. A repaired row already present in every field counts
once when adopted by a new handle. Acceptance advances `outRows`.
Credit pending accepted rows through a successful local insert or
clean component drain. Never credit an incomplete row or the pending
tail on a failed drain. Keep the totals readable after stop. For an
append, successful late insert, append and failed stop, the totals
are three submitted, three accepted and two locally completed.

Initialize unavailable offsets to `MaxOffset`, the series to
`NoSeries` and both flags to false. Leave retry coordinates unset on
success or a drain error after all rows were accepted. A failure before
position lookup can still identify the source row. Resume at that row
using ordinary positioning if the failure preceded any mutation and
there is no saved rank. With saved coordinates use the
[logical-end check](#q11--retry-by-logical-end) for both clean rejection
and a possible partial write. Preserve the original `rank` and `preRows`
on another failure of the same tuple.

1. On admission of a new submission initialize the context. Reject an
   overlapping request without disturbing the active context. Before
   notifying the application of failure, store the first exception
   and retry details. Keep them through component shutdown.
2. Separate [component shutdown](../../../zdf_db/src/ZdfDBTable.cc#L427) from
   final release of the dataframe writer. Stop every component and
   call the error callback once per failed attempt. Release borrowed
   views before completion. Keep the frame, bindings and context on
   the retained `DFWriter`. The context contains no input pointers.
3. After drain the caller invokes `retry` on the retained handle with
   the remaining rows, beginning with the failed tuple. Refresh views
   from the supplied buffer, which may start at a new address or slot.
   Use the retained original offset, rank and count internally. The
   caller passes no separate coordinates. Reclaim and prepare component
   writers before editing. Require `count = inRows - outRows` on
   the retained handle. A rejected request leaves the context intact.
4. On admission of same-handle retry clear the prior attempt's error, retain
   `inRows`, `outRows`, the conversion counters and the failed tuple's
   coordinates. Record the first new error if retry fails. Count the
   repaired row once when all fields are aligned. Clear its retry
   details before continuing. Skip any conversion already counted for
   this row. If the caller chooses final stop, release the bindings
   after drain and leave the context readable for the handle's lifetime.
5. A fresh load instead starts a new operation on the requested suffix.
   Keep the saved rank and pre-row count for its first tuple, rebase
   `retryOffset` to the new batch and initialize progress from zero.
   Preserve the original file coordinates on another failure there.
   Do not carry the prior load's counts into this one.

### Retain conversion counts

| Counter | Count once per affected cell |
| --- | --- |
| `clamped` | A present value is replaced by a range endpoint. |
| `nulled` | A present value is replaced by null. |
| `zeroed` | A nonzero value too small to represent becomes zero. |
| `rounded` | Precision is lost and the result remains nonzero, including truncation toward zero. |

Apply the [classification rules](conversions.md#conversion-counters)
in table order. Capture the outcome where the source value is still
available. For example, decimal coefficients 100, 101 and 1 at scale
20 become 1, 1 and 0 at scale 18. Only the second adds a rounding and
only the third adds an underflow. Exact results and source nulls add
nothing. Keep these totals separate from fatal errors and the decimal
overflow diagnostic. The [two-group example](examples.md#parquet-and-arrow-conversion-parity)
checks both totals and callback counts.

### Load Parquet columns

Replace the [one-row borrowing contract](../../../zdf_pq/src/ZdfPqWire.hh#L83)
with bounded batches in [ZdfPqRead.cc](../../../zdf_pq/src/ZdfPqRead.cc).
Decode definition levels first. For a present value, take its PLAIN
bytes directly from the data page or look them up in that column
chunk's dictionary. Use the same decoder for both paths. A dictionary
index never reaches `ZfVSchema` or a Zdf series. For example, a signed
64-bit dictionary value still binds as `Int64` and −2⁶³ becomes null
before widening. Resolve text to labels before Zdf applies its own
key dictionary rules.

Retain page bytes or copy borrowed values into batch storage before a
page can be reused. Keep logical widths through plain and dictionary
decoding. Preserve the existing page and row-group limits and bound
additional storage by decoded bytes as well as rows.

In [ZdfPq.cc](../../../zdf_pq/src/ZdfPq.cc), resolve roles once from the
footer. Submit contiguous rows for one frame at a time. Stop and drain
on a key change, end of input or fatal error. Keep source coordinates
for each submitted range. If decoding discovers a later error, first
submit the valid prefix. Apply pending conversion counts and release
diagnostics in source order only as the corresponding rows are reached.
Do this once even when a lookup suspends processing of the current row.
Discard outcomes for any unvisited suffix. An earlier writer failure wins
over a later decode error. Translate `DFWriteContext::retryOffset` to the
file's row group and row using the batch origin. Carry these and the
saved frame coordinates through [ZdfPq.hh](../../../zdf_pq/src/ZdfPq.hh).
`LoadReport` embeds a `DFIOContext` and retains `rowsSubmitted`,
`rowsCompleted` and `conversionErrors` for attempted submissions,
local saves and decimal diagnostics. Keep the first fatal event in
`DFIOContext::error` with its location alongside it. A load can accept
all input rows and still report a stop error. Return the report once
after drain. Before releasing a failed writer, save its
`DFWriteContext` in the load issue for a caller restarting through
`LoadOptions`. This snapshot lets the loader restore the interrupted
row on a newly opened writer without borrowing a destroyed handle.
The new load counts the requested suffix. Account for the interrupted
submission only once and exclude the prior load's accepted prefix.

### Save Parquet columns

Expose the [export mode](conversions.md#range-handling-for-all-zdf-exports)
from Zdf for use by each adapter. Pass the selection into `ZdfPq::save`
with the compression choice. Change [save completion](../../../zdf_pq/src/ZdfPq.hh#L61)
to return `Zdf::DFIOContext` directly. Preserve processed counts and
the original event on failure. Only an empty `error` confirms publication.

In [ZdfPqWrite.cc](../../../zdf_pq/src/ZdfPqWrite.cc#L332), obtain bounded
aligned buffers through [`DataFrame::read`](../../../zdf_db/src/ZdfDBTable.hh#L121)
so a narrow projection cannot reject a value before conversion. Use
frame metadata for output widths and signedness. Test for source null
before range conversion. Resolve the effective mode once per field.
Required fields always use `Clamp`. For timestamps compute the absolute
Unix nanoseconds with a wide intermediate before narrowing.

Write the definition level after deciding whether a value is present.
Count adjustments once per output cell, including a constant repeated
across rows. Carry all totals across page flushes. Preserve temporary
file cleanup and publish only after sync and close. Complete once after
publication or failure cleanup. Update callers and fixtures to exercise both
modes and distinguish adjusted values from actual save errors.

### Choose the output encoding

At [group flush](../../../zdf_pq/src/ZdfPqWrite.cc#L418), choose between
one PLAIN data page and a dictionary page followed by one
RLE_DICTIONARY data page. Decide independently for each column in each
row group. Keep V1 data pages and the selected codec. A save never
needs to change encoding halfway through a chunk because the writer
already holds the entire group.

The [dictionary size](parquet_dictionaries.md#dictionary-size) follows
the distinct present values after conversion. With at most 1,024 rows,
a chunk needs at most 1,024 entries and 10 bits per index. A frame ID
or a present constant needs one entry. Exclude nulls. Group by exact
output bytes so that −0.0 and +0.0 remain distinct and different
values clamped to one endpoint share an entry. Each clamped occurrence
still contributes to `clamped`.

Keep PLAIN if no present value repeats. Otherwise compare the stored
page bytes for both encodings, including page headers and definition
levels, after applying the selected codec. Choose the dictionary only
when its two pages together are smaller. This comparison excludes
footer bytes. Reuse the winning buffers without recompressing or
revisiting the source. Measure the extra compression work and peak
scratch space against PLAIN output.

## Alternatives Considered

### Keep the row-based importer

Raising the 32-row limit would reduce the number of times the loader
posts a continuation. Every row would still pass through the tuple,
and other work on the shard would wait longer. Keep the current limit
as a comparison point when measuring shard latency.

Bypassing only the tuple setters isolates their cost and is worth
measuring. The [reader](../../../zdf_pq/src/ZdfPqRead.cc#L574) would
still assemble widened cells for every row. Its [borrowed views](../../../zdf_pq/src/ZdfPqWire.hh#L101)
expire on the next read, so a caller could not submit a range across
an asynchronous lookup without retaining or copying those values.
Keep this variant as a benchmark baseline.

### Convert all input to a common width first

Widening every integer to 128 bits in the adapter simplifies dispatch.
It also makes a present unsigned byte of 255 indistinguishable from
an ordinary 32-bit value of 255 once the source width is lost.
Keeping a separate validity bitmap could distinguish a present sentinel
from an absent value. The [conversion rules](conversions.md#external-types-to-z)
deliberately map both to the same Z null. Carrying that distinction
through each writer would add work without changing the result.

Adding `BoolVec` to Zf would let a consumer recognize a Boolean column
from the source schema alone. **Rejected by author:** The destination
already identifies the Boolean conversion. A [byte vector](examples.md#bind-a-byte-vector-to-a-boolean-series)
can express every input, including 255 as true, without extending Zf.

### Reorder or validate the entire batch

Sorting could reduce late insertions. In the [six-row case](examples.md#two-equal-timestamps-can-take-different-paths),
a stable sort yields A B D E C F. Processing in source order produces
E D A B C F and keeps D and E out of live delivery. Validating every
value before writing also changes observable results. A bad value on
row 20 could hide 20 acceptable rows or mask an earlier write failure.
Only binding and range coverage checks apply to the entire submission.

Keeping late-row lookups in the Parquet importer would reuse its current
tail tracking. **Rejected by author:** A mixed submission is a sequence
of logical tuples. Each producer would otherwise have to implement the
same tail comparisons, duplicate placement and pauses for inserts.

### Undo or repeat successful writes

Rollback could restore equal series lengths. **Rejected by author:**
Undoing appends and historical edits would complicate failure handling.
A reader may already have observed an append. Removing the stored value
cannot retract that callback.

Replaying the full row at the saved rank could simplify the caller.
Inserting again shifts completed columns twice. Overwriting every
column destroys the next observation in a column that never shifted.
**Rejected by author:** With the original rank and pre-row count,
the writer can [skip completed fields](#q11--retry-by-logical-end)
without comparing or replacing them.

Persisting a separate operation record could cover a lost callback.
**Rejected by author:** The retry contract starts with a retained
writer context and internally consistent series. Zdb owns
durability. Maintaining another recovery record adds coordination
outside that contract.

### Use one position adjustment for all readers

Advancing every reader by one per inserted row would simplify tracking.
The [implicit-prefix example](examples.md#one-row-three-different-series-offsets)
moves physical ends by 1, 0 and 4 for the same insert. Applying even
the exact physical change to a paused reader can skip unread history.
Only uninterrupted live readers skip historical inserts.

Using stack scratch for every direct value avoids retaining batch
storage. It expires while asynchronous fills can still be pending.
Pinning a source block keeps it alive, but an insertion can change its
bytes. Shared scratch covers synchronous callbacks. Deferred delivery
needs [batch-owned bytes](live_readers.md#resolution-3--bulk-string-and-bytes-reads).

### Treat precision loss as an error or stop on export overflow

Sending an error callback for each lost digit would give applications
individual field locations. **Rejected by author:** Truncation and
underflow produce usable results. Count these cells in `rounded` and
`zeroed`. Only decimal overflow to null increments the decimal error
count and triggers its diagnostic.

Rejecting an export on the first range violation would preserve the
previous file. Writing a colliding integer unchanged would preserve its
bits for other consumers but turn it into null on Z import.
**Rejected by author:** Applications need the complete export and the
total number of affected values before deciding whether to report an
error or warning. The [export rule](conversions.md#range-handling-for-all-zdf-exports)
provides that choice.

Making a required field optional would allow `Null` to apply uniformly.
**Rejected by author:** A missing primary timestamp prevents a later
load. Clamping keeps the field present and counts the adjustment, at
the cost of mapping distinct out-of-range values to the same endpoint.

## Detailed Implementation Plan

Work in the order below. Paths start at the repository root. Modify the
listed files in place except for the new test named in step 3. Delete no
files. Keep one implementation of each conversion and each series edit.
Use the existing shard callbacks, typed results and named Z heaps. Keep
test probes behind `Zdf_TEST`. After each step check the diff against
the [project constraints](../../../skills/project-constraints/SKILL.md)
and repair findings before continuing.

### 1. Align native fields, projections and the serial reference

Use this binding matrix in `DataFrame::Mapping` and bulk binding. Keep
catalog comparisons exact for declared types and key membership. Use
the vector element code for a bulk field. Reject unlisted pairs before
accessing any value.

| Source and destination | Write or projection rule |
| --- | --- |
| Integer to integer, any width or sign | On write check the source sentinel and signed 128-bit storage range. On projection map null to the destination sentinel and reject a present value outside the usable destination range. |
| `Bool` to `Bool` | Store 0 or 1. Accept `UInt8Vec` as the bulk source with every nonzero byte true. |
| `String` to `String` | Use the frame's key membership for storage. Resolve dictionary labels before projection. |
| `Bytes`, `Float`, `Decimal`, `Time` or `DateTime` | Require the same logical code. Sharing a physical series representation does not permit cross-conversion. |

* `zdf/src/ZdfTypes.hh` and `zdf/src/ZdfStore.hh` change `OpenEpoch`,
  the default epoch and time-series opens to `ZuDateTime`. Declare
  `Zdf::SeriesIOContext` and its public derivative
  [`Zdf::DFIOContext`](conversions.md#shared-operation-context) in
  `zdf/src/ZdfTypes.hh` for dataframe operations, `zdf_arrow` and `zdf_pq`. Define its public
  derivative `DFReaderContext` there with `Offset next`. Keep the existing
  series `ReadResult` and `LocateResult` types. In
  `zdf/src/ZdfStore.cc` retain the UTC default, use the catalog's
  existing date-time fields directly, and round-trip declared codes,
  constants, key membership and series starts through key-only opens.
  Include the new scalar codes in validation and schema comparisons.
* `zdf/src/Zdf.hh` and `zdf/src/Zdf.cc` update frame description,
  mapping, projection, timestamp providers and writer entry points
  together. Dispatch by source code and series representation once.
  Use the same prepared values for native and runtime append and
  insert. Stage direct payload lengths, dictionary reservations and
  checked unsigned values before mutation. Preserve integer projection
  errors and distinguish keyed from direct `String` storage. Reject
  `CString` constants and series, and `CStringVec` bindings. Test
  adjacent length-delimited spans, empty labels, embedded NUL and
  the 4,093-byte direct limit in
  `zdf/test/ZdfStoreTest.cc`, covering direct and dictionary reads.
* `zdf/src/ZdfSeries.hh` changes `TimeSeries` to keep the instant
  epoch and convert the difference in wide arithmetic before narrowing
  to nanoseconds. Reconstruct by adding the elapsed time to the epoch.
  Use ordinary decimal series for signed intervals. In `zdf/src/ZdfRead.hh`
  and `zdf/src/ZdfRead.cc` change lookup, scan and follow arguments and
  dispatch for indexed instants. Keep interval arithmetic independent.
* In `zdf/src/ZdfRead.hh` define a dataframe completion callback taking
  `const DFReaderContext &`. Keep the series callback separate. Give
  `ReadJoin` in `zdf/src/ZdfRead.cc` and `DataFrame::ReadContext` in `zdf/src/Zdf.cc`
  the [reader context](#bulk-reader-context) and const accessor.
  Thread it through lookup, empty ranges, early errors and all internal
  fills. Validate each series' `filled` and `next` as before. Accumulate
  joined progress at the dataframe boundary. Update public read and
  scan overloads in `zdf/src/Zdf.hh` to expose the same const reference.
* Migrate dataframe read callers in `zdf/example/zdfimport.cc`,
  `zdf/test/ZdfFloatTest.cc`, `zdf/test/ZdfStoreTest.cc`,
  `zdf/test/ZdfOpenFailureTest.cc`, `zdf/test/ZdfTest.cc`,
  and `zdf/itest/zdfpersistencetest.cc`.
  Replace success-union checks with `error` checks and `filled` with
  `outRows`. Test empty, capacity-limited, retained and keyed ranges,
  duplicate selections, concurrent reads and failure after a delivered
  scan prefix. Assert all six inherited fields and `next`, including
  zero adjustment counts on exact reads. Leave standalone series
  callers on their series API.
* `zdf/example/zdfimport.cc` and `zdf/example/README.md` change both
  UTC CSV fields and the epoch argument. In `zdf/test/ZdfStoreTest.cc`
  check native and runtime mappings, typed keys, both text layouts,
  interval signs and fractional seconds, epoch endpoints, nulls, all
  integer widths and the distinction between storage and projection.
  Update time-based cases in `zdf/test/ZdfTest.cc` and verify the same
  values after a fresh-process open in `zdf/itest/zdfpersistencetest.cc`.

The serial writer is the reference for subsequent tests. Assert that
invalid instants and oversized non-null unsigned inputs leave every
series unchanged, including when the invalid field is last. An exact
epoch and a zero interval must both round-trip as present.

### 2. Make live delivery and historical reads safe across edits

* In `zdf/src/ZdfSeries.hh` publish `m_inserted` once at successful
  edit completion, after any fallible writer reload. Derive the change
  from physical growth. On every transition into or out of live reading
  implement the [position rules](live_readers.md). Update the public
  offset query, seek bounds and decoder invalidation together. Forward
  the code series' movement and reader state through `zdf/src/ZdfString.hh`
  and `zdf/src/ZdfString.cc`, including delayed dictionary reads.
* In `zdf/src/ZdfBytes.hh` and `zdf/src/ZdfSeries.cc` decode into storage
  supplied by the caller. Keep encoded-length, payload and codec checks.
  Change `zdf/src/ZdfBlk.hh` so block pins protect access while copying.
  Give deferred consumers independent bytes. Change standalone direct
  delivery in `zdf/src/ZdfSeries.hh` to borrowed spans and share a single
  `ZtScratch` decode across synchronous recipients. Lock while reading
  mutable payloads or applying edits. Leave the lock before any callback,
  asynchronous wait or nested write.
  Select the delivery owner explicitly in the bulk fill path. Identical
  slot types cannot distinguish a standalone read from a joined one.
  A standalone operation owns its bounded bytes, offsets and validation
  pins through callback return or cancelled-fill drain. A joined fill
  uses the parent join's owner. Never dereference an absent join.
* In `zdf/src/ZdfTypes.hh`, `zdf/src/ZdfStore.hh` and `zdf/src/ZdfStore.cc`
  expose byte and pending-fill limits in store configuration and charge
  them per shard. In `zdf/src/ZdfRead.hh` and `zdf/src/ZdfRead.cc` reserve
  before each allocation or fill. Keep one byte buffer per distinct
  direct selection and offsets until spans can be formed. On exhaustion,
  stop launching fills, drain and report one error. Release reservations
  on callback return or after the last cancelled fill retires. Never
  reuse a slot while a prior completion can still reference it.
  Add `readBytes` (1 through `UINT64_MAX`) and `readFills` (1 through
  `UINT32_MAX`) to `StoreCf`. Use the checked wide limit parser and
  pass the limits through `Store::dbCf` and `Store::init`. Charge
  descriptors as well as bytes. Set defaults by the [sizing run](#verification-plan).
* In the same read files snapshot the starts and insertion counts for
  all inputs to each historical join. Include the lookup series. Wait
  for active edits, recheck before publishing and restart only the
  undelivered range after draining stale work. In live batches keep the
  first undelivered offset across pause and stop. Split a buffered range
  before adding an append across an insertion gap. Give `FollowCtrl`
  its own `DFReaderContext` and public const accessor. Resolve `next`
  from the same resume position used by stop. Keep cumulative counts
  separate from offset adjustments and pending fills.
* Implement the [frame read guard](#deliver-aligned-values-to-readers)
  in `zdf/src/Zdf.hh`, `zdf/src/Zdf.cc` and `zdf/src/ZdfRead.cc`.
  Set it before mutation, check it before lookup and publication, and
  retain it on a partial insertion independently of the writer handle.
  In `zdf/src/ZdfStore.cc` check alignment after reopening all series,
  before admitting joined readers. Keep the frame accessible for
  recovery. A clean rejection leaves no repair pending.
* In `zdf/src/Zdf.cc` and `zdf/src/Zdf.hh` retain the prepared row while
  delivering individual appends. Record the last-series signal on its
  frame write. Accept the tuple and clear the writing flag before
  dispatching follows, then settle a pending stop. Protect the outer
  observation from reentrant writes. Suppress tuple delivery on a
  failed row, an independent repair or a historical insert.
* In `zdf/test/ZdfCompressTest.cc` verify direct decoding into bounded
  destinations. Extend `zdf/test/ZdfSeriesTest.cc` across the existing
  252 insert cases and test the live offsets on success and rejection.
  In `zdf/test/ZdfFloatTest.cc` and `zdf/test/ZdfTest.cc` cover projected
  follows, omitted final fields, nested writes, removal of another reader,
  stop during the final callback, gaps, seeks and the delayed join.
  Inspect reader contexts at delivery, cancellation, failure and stop.
  Verify that rereading a discarded join adds no duplicate counts.
* Add held-fill and allocation probes to `zdf/src/ZdfTest.hh`. Exercise
  cancellation, exhaustion, delayed completion and block replacement
  in `zdf/test/ZdfOpenFailureTest.cc`. Update direct consumers there, in
  `zdf/test/ZdfStoreTest.cc`, `zdf/test/ZdfSeriesTest.cc`,
  `zdf/itest/zdfpersistencetest.cc` and
  `packaging/tests/storage/df.cc` to copy retained spans during delivery.
  In the store test supply `ZuCSpan` slots, copy during the callback
  and compare the owned bytes afterwards. Exercise standalone and
  joined reads with raw and compressed values.
  Explicitly check retained bytes after return in the installed SDK test.

Require the [reader examples](examples.md#followers-skip-late-insertions)
to pass across block splits, cold fills and changed starts. Verify zero
outstanding charges after drain, one decode for synchronous recipients
and all fields matching a fresh post-edit read at the requested
position, repeating any affected keyed lookup. Delay one join across a
failed insert, start another during drain and attempt a projection
omitting the incomplete series. Require a repair error without mixed
rows. Repeat after abandoning the writer, reopening and then repairing.
After repair require successful joined reads.

### 3. Submit bound columns and resume a failed tuple

* In `zdf/src/ZdfTypes.hh` define [`DFWriteContext`](#bulk-write-context)
  as a public extension of `DFIOContext`. In `zdf/src/Zdf.hh` give
  `DFWriter` a `DFWriteContext` member and a public const accessor.
  Implement the [public operations](#bind-fields-once-and-refresh-each-batch)
  and [writer progress counters](#bulk-write-context). Keep the
  submitted and locally completed totals across new submissions.
  Keep the schema through final stop. Store source slots, getters and
  conversions in destination order. Reset the context on new admission.
  Set `inRows` before coverage checks. Advance `outRows` once per
  fully accepted tuple. Store the original exception and retry details
  before any callback can inspect them.
* In `zdf/src/Zdf.cc` bind once and refresh each source view once per
  submission. Validate lengths using subtraction after checking the
  start. Complete an empty range without advancing a series. Reject
  overlapping submissions. Select Boolean conversion before integer
  sentinel handling. Route both tuple and vector inputs into step 1's
  preparation and step 2's delivery paths.
* Drive ordered runs and one pending lookup or insert at a time. Keep
  the source cursor unchanged across pauses. Read the current tail
  after acquisition and refresh it after a nested append. Consume the
  same turn allowance across inline completions. Drop views and clear
  admission state before calling completion, including on failure.
* In [`DFWriter::Insert`](../../../zdf_db/src/ZdfDBTable.cc#L857) remove the
  tuple-wide `m_starts` staging and success-only copy in `finish`.
  For `P < start`, increment the start immediately for an implicit
  null. For a present value insert at physical zero with gap
  `start - P` and set the start to `P` on successful completion.
  Count either case as a completed edit, including zero physical
  growth. If any start changed, pass the frame's current starts to
  `saveStarts` on both success and failure. Include that callback
  in drain. Replace blanket `editFailed` on a later field failure
  with the repair guard for consistent partial edits. Retain
  `editFailed` on catalog or storage failure. Keep the original
  exception and leave `retryable` false in that case.
* Connect append and insert errors to one first-failure path. Stop
  every component on partial failure, invoke the frame error callback
  once and drain. In `zdf/src/Zdf.cc` separate component drain from
  final stop. Keep the writer's context and bindings through retry.
  Rebuild per-component claims, pending counts and error callbacks on
  reacquisition. Preserve genuine storage failure handling. Allow a
  consistent partial edit to be reopened using [the saved rank and
  original logical end](#q11--retry-by-logical-end). Validate all
  handles, starts, ends and rank before applying any missing field.
  Bypass ordinary equal-end admission only for that recovery. Do no
  lookup, reservation, comparison or replay for completed fields.
  Check alignment at the original end plus one before continuing.
  Set `retryable` only after all callbacks settle and the checks for
  the interrupted row pass. Clear it on retry admission.
* Implement `DataFrame::recover` on the frame shard before the
  ordinary equal-end check. Use the same validators and component
  acquisition as a retained handle. Require matching frame identity,
  version and binding descriptors. Rebuild callbacks using the new
  handle. Prevent ordinary submissions and tail lookups until the
  interrupted tuple is complete. Reject an invalid or stale request
  without modifying the frame.
* Add per-field fault and getter probes in `zdf/src/ZdfTest.hh`.
  Create `zdf/test/ZdfWriteSeriesTest.cc` for differential tests
  against the serial writer. Register it with the in-memory test
  dependencies and serial execution in `zdf/test/CMakeLists.txt`.
  Document coverage and measurement controls in `zdf/test/README.md`.

Compare the same input at every batch split, including 32 then 7 rows
at new addresses. Check invalid bindings, short columns, zero and
nonzero Boolean bytes including 255, explicit ranks, duplicate times,
retention and implicit prefixes. Free submitted buffers in completion
and resubmit inline. Inject failures before the first, middle and last
fields on append and insert, fail again during retry and cover all
fields already complete. Check saved coordinates, skipped callbacks,
one stop per claimed component and one dataframe error callback per
failed attempt, and exact reopened values. Reject invalid
ends without mutation. Verify the [context examples](examples.md#bulk-operation-contexts)
through the same const accessor during failure, drain and retry. Check
that a new submission resets counts and rejected overlap leaves them
unchanged. In the [prefix case](examples.md#one-row-three-different-series-offsets)
fail the field following each prefix edit. Check in-memory and catalog
starts before drain completes, after reopening and on a second failed
attempt. Require logical end 7 for both completed fields. Inject a
catalog failure separately. Run the Zdf milestone below.

### 4. Decode Parquet columns and feed one frame at a time

* Replace `Cell`, `Row` and `next(Row &)` in `zdf_pq/src/ZdfPqWire.hh`
  with a batch of typed columns, group, starting row, valid length,
  conversion outcomes and any deferred failure with its coordinates.
  In `zdf_pq/src/ZdfPqRead.cc` decode definition levels and plain or
  dictionary values at their logical widths. Stop a batch at the first
  column page boundary, group end or 32 rows. Keep page and dictionary
  storage stable until all ranges using the batch finish. Preserve the
  4,096-field and 64 MiB page limits. Account for typed arrays and
  outcomes separately from the 256 MiB resident page and dictionary
  limit. Check the total allocation against the row and field caps
  before reserving space. Borrow variable-length labels from the pages.
* In `ZdfPqRead.cc` replace the text-only checks in footer validation
  and `readDictionary`. Keep the existing schema checks. Accept INT32
  and INT64 integers, FLOAT, DOUBLE, DECIMAL on INT32, INT64 or
  FIXED_LEN_BYTE_ARRAY, and both supported INT64 event time forms.
  Each column chunk may have one dictionary page before its first
  data page. Clear it at the chunk boundary. Accept PLAIN entries
  including the legacy PLAIN_DICTIONARY header. Keep UTF-8 validation
  and entry spans for text.
* For fixed-width values, check the nonnegative entry count times
  the physical byte width against the exact decoded body length using
  checked arithmetic. Retain that body under the 256 MiB limit.
  Index it directly by width, including one- and two-byte decimals.
  This avoids a second expanded array and the text length-prefix
  assumption. Charge retained pages, dictionary bytes and text spans
  before allocation.
* Dispatch each V1 data page independently. PLAIN pages can follow
  RLE_DICTIONARY or legacy PLAIN_DICTIONARY pages in the same chunk.
  Both dictionary encodings require a preceding dictionary. Read one
  hybrid index per present value and none for a null. Check the bit
  width (0–32), each index against the entry count and exact stream
  consumption apart from final bit-packed group padding. Report a bad
  index at its row and field, preserving the valid prefix.
* Normalize before exposing a column. For scale above 18 divide the
  signed coefficient by the required power of ten toward zero. Use
  the remainder and quotient to distinguish exact conversion, underflow
  and rounding. For lower scales use checked decimal rescaling. Mark
  overflow to null separately from source null. Test both signs and
  the 38-digit boundary. Record outcomes for each referenced cell.
  Reading the dictionary itself adds no counts or diagnostics.
* In `zdf_pq/src/ZdfPq.hh` embed `Zdf::DFIOContext` in `LoadReport`
  and carry a retained `DFWriteContext` snapshot through `LoadIssue`
  and `LoadOptions` for restart after the original writer is released.
  Use the validated footer count from `zdf_pq/src/ZdfPqRead.cc` for
  `inRows`, subtracting skipped rows on restart. Keep the diagnostic
  callback's event distinct from the result's fatal error.
  In `zdf_pq/src/ZdfPq.cc` build the scalar schema and vector accessors
  from footer roles. Keep the original integer code in the frame and
  expose the matching vector, including `Int64Vec` for signed 64-bit
  values. Treat the event field as `DateTime`. Resolve the ID and
  initialize constants at frame open. Compare normalized constants for
  subsequent rows. Remove per-row series tuple filling, tail tracking
  and late insert dispatch from the production loader.
* Submit a contiguous range for one key. Retain the batch through
  delayed completion and through a drain if the next key uses the same
  batch. Track group and row independently of the frame rank. Defer
  errors beyond the valid prefix and discard later outcomes if an
  earlier write fails. Read `DFWriter::context()` before releasing the
  writer. Add each submission's progress once, using only the increase
  in `outRows` on retry. Preserve counts through an error and exclude
  unvisited cells. Take deltas of `rowsSubmitted()` and `rowsCompleted()`
  per handle, including the last drain. Reset the baseline when the
  handle changes. After final drain deliver one `LoadReport` with
  the first fatal exception in `DFIOContext::error` or `void` on success.
* Return the drained recovery snapshot with the source path, group,
  row and frame key on a retryable write failure. In `LoadOptions`
  accept that issue as the caller's restart request. Require the same
  input, validate the path, footer layout, group and row bounds,
  and resolve the same key, version and constants before acquisition.
  Skip preceding rows without emitting diagnostics. Open the existing
  frame and call `DataFrame::recover` for the first range. Submit it
  through `retry` starting at the failed tuple. Subsequent ranges use
  ordinary submission. Do not compare the tuple against stored fields.
  Reject a mismatched source, key, version or layout before mutation.
* In `zdf_pq/test/ZdfPqTestData.hh` provide signed and unsigned width
  boundaries, exact and inexact decimals, nulls, duplicates, alternating
  IDs, repeated constants and malformed later pages. Change
  `zdf_pq/test/ZdfPqWireTest.cc` to inspect typed batches across uneven
  page boundaries, dictionary changes and byte limits. Compare
  `zdf_pq/test/ZdfPqLoadTest.cc` with serial writes from the same
  normalized values. Compare `DFIOContext` on success and failure.
  Exercise inline completion, stop failure, a bad constant on returning
  to a key and a writer error before a decode error.
  Migrate the [frame read](../../../zdf_pq/test/ZdfPqLoadTest.cc#L120)
  to `DFReaderContext` and the [epoch](../../../zdf_pq/test/ZdfPqLoadTest.cc#L274)
  to `ZuDateTime`. Release the failed writer and restart a fresh load
  after both a partial append and a partial insert. Fail again on the
  same row, check rank and pre-row count and exercise each mismatch.
  Verify suffix counts and the three submitted, three accepted, two
  completed case across multiple submissions followed by failed stop.
* Extend those fixtures beyond the symbol dictionary. Compare PLAIN
  and dictionary pages for every carrier above, including narrow
  integer sentinels, required timestamps, floating NaN and signed zero.
  Cover [repeated decimal indices](examples.md#count-dictionary-values-by-row),
  nulls, a single entry with zero-bit indices, PLAIN fallback within
  a chunk and reuse of an index with a new meaning in the next group.
  Reject missing, late or duplicate dictionaries, invalid body lengths,
  out-of-range indices, truncated or excessive runs and resident limit
  violations. Check error coordinates and the accepted prefix.
* Add an independent input in `zdf_pq/interop/zdfpqpeer.cc` alongside
  the symbol-only fixture. Enable numeric dictionaries in the Apache
  writer and verify the actual data page encodings before loading.
  Compare the imported rows and counts with a PLAIN control. Exercise
  both dictionary markers and mixed pages in the wire tests.

Require the [fixture totals](examples.md#parquet-and-arrow-conversion-parity)
at every split. Compare submitted and completed counts, conversion
counters, diagnostic order and coordinates, first failure, follow
delivery and reopened data independently.

### 5. Apply the common export rules to Parquet saves

* In `zdf/src/ZdfTypes.hh` declare the shared `ExportMode` with
  `ZtEnumNS`. Define the mode alongside the existing enums in
  `zdf/src/ZdfStore.cc`.
* In `zdf_pq/src/ZdfPq.hh` require the export mode before the completion
  callback and keep the trailing compression choice with Snappy as its
  default. Replace the row-count-or-error union with `Zdf::DFIOContext`
  as the `SaveFn` argument on every completion path.
  In [`zdf_pq/test/ZdfPqLoadTest.cc`](../../../zdf_pq/test/ZdfPqLoadTest.cc#L252)
  exercise each unsupported field with both modes. Read the exception
  from `DFIOContext::error` and check the field and dataframe offset.
* In `zdf_pq/src/ZdfPqWrite.cc` validate both selections before opening
  a file. Bind required fields to clamping and optional fields to the
  requested policy. Inspect the bulk reader's `DFReaderContext` and
  use `next` to request the following range. Propagate read errors and count each
  output adjustment once. Read bounded full-width series buffers, reconstruct
  instants with their epoch and use source metadata for ID and constants.
  Check nulls and usable endpoints before casting. Decide presence before
  emitting levels. Classify each output occurrence once, including cached
  constants. Accept only `String` for text IDs and constants.
  Encode the exact span length and bytes, including embedded zeros.
  Preserve the group size estimate, page checks, codec errors
  and temporary file cleanup. Publish after sync and close, then return
  the result. Set `inRows` once for the retained input range. Advance
  `outRows` only after all fields of a row have been processed. Preserve
  both counts and adjustments if a later flush, close or rename fails.
* In `ZdfPqWrite.cc` separate page preparation from writing in
  `Export::page`, `compress` and `pageHeader`. In `flushGroup` reuse
  scratch for one column at a time. Build a first-occurrence table
  over its converted PLAIN bytes and record one index per present
  cell. Bound both by the actual group length. Reuse the existing
  1,024-row cap, 4 MiB group estimate and 64 MiB checks on each
  expanded and stored body. Reset entries and indices between chunks.
* For a dictionary candidate, write distinct PLAIN values in index
  order into the dictionary page body. Its header gives the entry
  count and PLAIN encoding. The V1 data page contains the usual
  optional definition levels, then one width byte and the hybrid
  RLE/bit-packed index stream without a length prefix. Use the bits
  needed for the largest index, with a minimum of one. Compress the
  two bodies separately. Never attach levels to the dictionary page.
  Compare candidates before writing either. Propagate codec and I/O
  errors through the existing cleanup path.
* Record the selected encodings in the chunk metadata, including
  PLAIN for the entries, RLE_DICTIONARY for indices and RLE for
  optional levels as used. Set `dictionary_page_offset` only when
  present and `data_page_offset` to the actual data header. Count
  rows including nulls in the data header and chunk. Include headers
  for both pages in stored and expanded totals and update the row
  group total. Keep offsets and size sums checked.
* In `zdf_pq/itest/zdfpqpersistencetest.cc` update timestamp handling
  and inspect `DFIOContext` on saves and `DFReaderContext` on finite
  reads. Replace the wide-integer rejection case with the [two-mode
  matrix](#save-a-frame-with-values-outside-the-output-range) and test
  repeated constants across groups. In the reimported CODEC and pinned
  AAPL checks require `Int64` for `trade_count` and `DateTime` for
  timestamps. Use the corresponding getters and keep the independent
  AAPL checksum for exact values. Preserve native `Int128` fixtures
  that exercise narrowing.
* Keep the invalid codec test. Add invalid mode and publication failure
  cases. Inject a test-only failure after close and before rename in
  `zdf_pq/src/ZdfPqWrite.cc`. Check the prior destination byte for
  byte, temporary file removal, one completion with the original
  error and the processed counts at failure.
  Extend `zdf_pq/interop/zdfpqpeer.cc` to inspect logical widths,
  required timestamps, optional definition levels, endpoint values and
  decimal coefficients independently with Apache Parquet. Leave the
  input INT64 minimum present, expect absence on re-export and verify
  zero export overflows for that normalized null. Remove sorting from
  `checkOutput`. Assert the late counts in wire order 8, 8, 3.
* Replace the [peer's blanket dictionary rejection](../../../zdf_pq/interop/zdfpqpeer.cc#L324)
  with checks of the selected encoding, page order, offsets, sizes
  and counts. Verify [per-group selection](examples.md#choose-dictionary-output-per-column)
  with Raw and round-trip through Apache and ZdfPq for every codec.
  Cover repeated timestamps, text, integers, decimals and signed
  zeros, a one-entry dictionary, all-null and unique columns, ties,
  and both export modes. Check that conversion counts match the
  PLAIN control and a failed second page preserves the destination.

Verify published rows and all four counts after separate saves of the
same frame. Exact Parquet scale-18 and nanosecond output adds no
zeroed or rounded values. Check the input frame after each save and
reopen the output in another process. Inspect the wire separately
where importing it could hide an incorrect sentinel.

### 6. Document the public contract and verify the whole change

* Update `zdf/README.md` with scalar and vector bindings, new field
  meanings, callback lifetimes, reader limits, explicit retry and the
  shared `DFIOContext` contract for bulk reads, writes and adapters.
  Refresh `zdf/EGM.md` and `zdf/src/EGM.md` with the writer,
  reader and ownership boundaries. Replace obsolete array ownership
  advice in `docs/framework.md` and `docs/z_stl_boost_folly_bde_rust.md`.
* Update `zdf_pq/README.md` with the bounded load path, source widths,
  retry coordinates, decimal diagnostics, explicit export mode and both
  reports. Explain mixed input pages and per-chunk output selection.
  Describe the persistence matrix in `zdf_pq/itest/README.md`
  and independent wire checks in `zdf_pq/interop/README.md`.
* Record the configuration, measurements, chosen shard limits, remaining
  gaps and verification results in `arc/zdf/020_write_series/index.md`.
  Keep [conversion rules](conversions.md) and [worked cases](examples.md)
  linked as the shared acceptance criteria.

### Verification plan

Use the build selected by `build/.z-build-dir`. The inspected Clang Debug
configuration has `Z_DF_TEST`, SQLite and the Apache peer enabled. Keep
that configuration. Build incrementally at these milestones.

| Milestone | Targets for `cmake --build` | CTest label expression |
| --- | --- | --- |
| After step 3 | `zdf-unit-tests zdf-integration-tests zdf-examples` | `^(zdf-unit\|zdf-integration)$` |
| After steps 4 and 5 | `zdf_pq-unit-tests zdf_pq-integration-tests zdf_pq-interop-tests` | `^(zdf_pq-unit\|zdf_pq-integration\|zdf_pq-interop)$` |
| Final | All targets above and affected dependents | Repeat both suites after the final rebuild |

Pass the selected directory to the build and to `ctest --test-dir`.
Use `-L` with the indicated expression, `--output-on-failure` and
`--no-tests=error`. Use CTest's registered plugin, failure fixture,
SQLite and peer paths. Exercise Raw, Snappy, LZ4_RAW and Zstd. Run the
[example commands](../../../zdf_db/example/README.md). When the pinned
AAPL input is available verify its [hash](../006_parquet/mapping.md)
before the additional persistence run.

Run `scripts/zverify --module zdf` and `scripts/zverify --module zdf_pq`
and check changed documentation and the SDK consumer by path. With a
fresh installed SDK, configure `packaging/tests/storage` once with CMake
package discovery and once with `Z_CONSUMER_PKG_CONFIG=ON`. For the
latter put the installed pkg-config directory on `PKG_CONFIG_PATH`.
In each consumer build run `cmake --build <consumer-build> --target df`
and `ctest --test-dir <consumer-build> -R '^installed-df$' --no-tests=error`.
Run CTest in separate processes first with `ZDF_LIBDIR` unset for Raw,
then set to the installed plugin directory for compressed round trips.
Require all four runs to pass. Run the changed writer, direct reader
and loader tests
under [Valgrind](../../../docs/testing.md) with their fixture environments,
full leak checks, origin tracking and a failing exit code for errors.
Require no invalid access or definite or indirect leaks.

Use the test drivers in steps 3 and 4 to compare the reused tuple,
a path bypassing only tuple setters and bound columns on identical
normalized data. Measure writer-only and full import through drain
separately. Include narrow and wide frames, ordered and late rows,
with and without followers. Record time per row, p99 shard turn
duration, peak live bytes, copies, allocations, bindings and getter
calls. Measure dictionary selection against PLAIN on repeated and
unique columns for each codec. Use Debug for functional checks,
resource measurements and diagnostic timings. Base speed claims only
on matching Release runs with compiler, CPU, affinity and heap tuning
recorded. Require matching results and bounded work regardless of speed.

Size the per-shard read limits in step 2 with explicit test limits.
Hold fills to overlap two 1,024-row reads on one shard, each selecting
32 distinct direct columns with 4,093-byte values. Include narrow
reads and cancellation while fills are pending. Record peak charged
bytes including descriptors and peak simultaneous fills. Use the
maximum observed for each as its default. Repeat the controlling case
at each limit, one unit above and one below, varying one resource at
a time. Require success at and above the limit and one drained error
below it. Record exact values and zero residual charges in the archive.

*Drafted with EGM*

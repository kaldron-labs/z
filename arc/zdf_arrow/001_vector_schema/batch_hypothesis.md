# Shared native batches for ZdfArrow and Zdf

Share `ZfVBatch` across Zdf, ZdfArrow and ZdfPq. Keep `rows` and
`columns` as its only members. Bind physical spans directly from
`ZfVArrayData` once per column. The dataframe and format adapters keep
their [logical field descriptions](plan.md#column-metadata-lifetime).
Both adapters depend on Zdf and use its I/O contexts.

## What the review should test

- Bind direct values or dictionary indices and labels by their physical tags.
- Keep tuple reflection separate. Get bulk spans from the batch.
- Cover both directions. Can Zdf consume and populate the shared representation without routing each value through a callback or staging entire columns? Distinguish the cost of interchange from existing work inside the writer and codecs.
- Require explicit ownership of the native column storage.
- Identify where sharing storage is sound and where conversion or retention is necessary. Test the case for keeping the existing module interfaces.

## Performance constraint

Neither `zdf` nor `zdf_arrow` may use `ZuVArray`, including indirectly through
reflected vector getters. `ZuVArray` serves callers that may need to construct
elements on demand. `ZfArray` exposes native spans for efficient bulk work.
The module-wide restriction applies to the existing Zdf writer too.

## Working design for typed range reads and writes

The initial scope includes both directions for supported fixed-width
columns. Select the source and destination operations once per column
from the context's logical fields and the native span tags. Test integers, Boolean values, floating point,
decimal, durations and timestamps within each module's supported set.

### Range reads

Choose one logical interval across the frame's series. Respect retention,
the shortest destination and each series' start. Fill missing prefixes
with nulls. Decode into the final typed spans, converting in the typed
loop where necessary. Carry the binding across block boundaries. Publish
the common filled extent only after all series succeed.

### Range writes

Use [positional range appends](plan.md#zdf-range-writes). Bind each
series once and append the missing values directly, including across
block boundaries. A failed append stops the writer. Report the error
and each series' progress. A [one-shot Zdb saga](plan.md#block-save-recovery)
recovers each block's header and payload together.

After operational intervention a new process can repeat the same write
at the same position. Each reopened series end determines how much to
skip. A write to `[0, 10)` adds ten, five, one or zero values if the
series already contains zero, five, nine or ten. The writer needs no
saved partial-row context, speculative capacity pass or internal retry.

## Runtime requirements clarified during the range review

Keep the [runtime dataframe model](../../zdf/004_runtime/index.md).
Parquet files and other inputs determine field names, order, count and
types at runtime. Compile operations for supported physical types without
requiring a C++ type or generated code for each frame layout.

For bulk operations using `ZfArray.hh`, select a type-specific operation
once per bound column, never per value. This applies to both directions,
including one-row tails, rollover and dictionary access. Refresh storage
addresses independently of type selection. Measure calls to already bound
operations separately.

Single-tuple reads and writes may select types per value. A bulk read
returning one row or a bulk write with one row left keeps its bindings.
The exclusion of `ZuVArray` applies to both modules throughout.

## Boolean decision after the combined review

Add `BoolVec` as a distinct logical vector type backed by `uint8_t`.
Test for `ZuCmp<uint8_t>::null()` first. Zero means false and every
other non-null byte means true. Preserve null in both bulk directions.
`UInt8Vec` retains ordinary unsigned integer semantics.

## Temporal decision after the combined review

Reserve `Time` and `TimeVec` for durations in Zdf and ZdfArrow. Use
`DateTime` and `DateTimeVec` for dates and date/times. Preserve the
[normalization of Arrow dates and clock times](plan.md#arrow-reads-and-writes).
Export durations as `Duration(ns)` and instants as `Timestamp(ns, UTC)`.
Apply the Zdf frame epoch only to instants. Ordinary `Int64Vec`
columns remain integers.

## Column capacity decision · 2026-12-19

The [revised resolution of issue 9](goldfish_review_report.md#9-scope-destination-spans-to-one-read--major)
adds `uint64_t size` to `ZfVArray`. It records capacity in elements
from the current data pointer. The span length records published
elements. Start a read with an empty span over the chosen destination.
Publish the common filled length on success and zero on failure.
Writes leave capacity and length unchanged. The reader can choose
successive regions or reuse storage once released. See the
[column contract](plan.md#column-capacity-and-published-length).

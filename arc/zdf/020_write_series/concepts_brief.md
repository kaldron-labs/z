# WriteSeries for Zdf

* **Author** hrogers-kaldron
* **Date** 2026-12-17
* **Status** Brainstorm finalized. The author approved the [live reader decisions](live_readers.md) and [review resolutions](#live-reader-review).

## Overview

The [Parquet importer](../../../zdf_pq/src/ZdfPq.cc#L118) already allocates
one tuple per configuration. Its [32-row loop](../../../zdf_pq/src/ZdfPq.cc#L350)
still fills the tuple for each row, then Zdf reads the same fields back.
`WriteSeries` would let a producer bind `ZfVSchema` column accessors once
and submit successive batches without building a tuple for each row.
Parquet is the first consumer. It follows the [conversion rules](conversions.md)
even when ZdfArrow is absent. A future Arrow adapter can expose the same
native values to Zdf.

## Analysis

### Common conversion rules

**Normalize at the source type before widening.** The adapter decodes
[Parquet definition levels](../../../zdf_pq/src/ZdfPqRead.cc#L881) and
logical types. For fields with a distinct null sentinel, both an absent
value and a present sentinel become the same native null. On export a Z
null becomes a logical null. A required field that cannot represent a null
still fails validation.

| Source | Native input to Zdf | Output convention |
| --- | --- | --- |
| Boolean | Convert to `Bool`. Null and overflow both become false. | Boolean |
| Integer | Use the logical width and sign, falling back to signed physical width for unannotated integers. Translate the source sentinel to series null before widening other values to signed `int128_t`. | Use the declared integer mapping and emit null for the sentinel. |
| Floating point | Promote to `double`. NaN denotes null. | Float64 |
| Decimal | Convert to `ZuDecimal` at scale 18. Truncate excess digits toward zero. Underflow gives zero and overflow gives null. | Decimal128 with precision 38 and scale 18 |
| Date, time of day or timestamp | Convert to `ZuDateTime`. For a time of day, the application supplies the date at conversion time. Validate the timestamp against the frame epoch. | Timestamp |
| Duration or fixed-length interval | Convert to `ZuTime` and store signed decimal seconds without an epoch. | Signed 64-bit integer in nanoseconds |
| Text and bytes | Keep text and binary distinct. Empty values become null. Resolve dictionary labels before applying this rule. | Text or binary, respectively |

The [proposed Zdf mappings](conversions.md#z-types-to-zdf) extend support
to `Bool` and `DateTime` and reserve `Time` for durations.
Use `String` for all text in Zdf and ZdfPq.
Each adapter applies these rules to the types it supports. The Parquet
importer retains its existing
[Parquet profile](../../../zdf_pq/README.md#supported-parquet-profile).
Apply the same rules to frame constants and IDs. A null ID or event
time still fails the import. Interpret the logical type first, so a
decimal or timestamp stored in an integer column uses its own rules.

For example, a Parquet `UInt8` carried in INT32 maps 255 to null. An
unannotated INT32 carrying 255 retains 255. The [current decoder](../../../zdf_pq/src/ZdfPqRead.cc#L504)
widens both. Keep the source width and sign through normalization even
when the persisted field uses 128 bits. Neither adapter needs to pass
a validity bitmap into `WriteSeries`.

The [current Parquet loader](../../../zdf_pq/src/ZdfPq.cc#L248) reports
lost precision and range together. Follow [Arrow's rescaling](../../../zdf_arrow/src/ZdfArrowConvert.cc#L124)
for values. We propose counting only overflow as a decimal conversion
error. Truncation and underflow are successful conversions. Preserve
the order and source coordinates of remaining diagnostics.

### Binding and submission

**Storage and projection have different limits.** Bind integer inputs
against signed `int128_t` storage. An `Int64` value of 2³¹ can be written
to an integer series declared as `Int32`. A bulk read returns 2³¹, while
an [`Int32` projection](../../../zdf_db/src/ZdfDBTable.cc#L253) fails. Keep this
write rule separate from [catalog compatibility](../../../zdf_db/src/ZdfDBStore.cc#L714).

**Proposed division of work**

1. **Bind once per writer and source layout.** Match each required series
   to one [Zf vector field](../../../zf/src/ZfStruct.hh#L831). Save the
   source slot, getter and conversion for the native Z type.
   Report missing, repeated or incompatible fields before reading values.
   Include the field and both types on a conversion mismatch.
2. **Refresh views on each submission.** For example, submit 32 rows.
   On completion, submit 7 rows from new buffers on the same writer.
   Supply a batch object and row range each time. Fetch the columns once,
   check coverage and keep the object and payloads alive until completion, which
   may run inline. Keep the schema through writer stop.
   [`ZuVArray`](../../../zu/src/ZuVArray.hh#L143) borrows its source and
   captures its length. Reusing a view risks stale storage, and each
   [element access](../../../zu/src/ZuVArray.hh#L283) still costs a call.
3. **Process contiguous rows in order.** Let the importer handle frame
   switches and constants. Follow the [serial rule](../../../zdf_pq/src/ZdfPq.cc#L350).
   Append when the time equals or exceeds the current tail.
   For a time earlier than the tail, pause, locate the first time at least
   as large and insert that row from the bound columns. Resume only after
   completion. These pauses preserve [duplicate order](examples.md#two-equal-timestamps-can-take-different-paths).

### What followers see

**A caught-up series reader receives each successful in-order append
that matches its selection exactly once and skips out-of-order inserts.**
This applies to individual writes and `WriteSeries` batches. An equal-tail append is
still an append. An insert before the end changes stored history without
waking live readers or causing an observation to repeat.
For the [six-row example](examples.md#followers-skip-late-insertions), a
live follower sees A B C F while a fresh read sees E D A B C F.

Restore the December 10 model of individual series notifications.
A later field can fail after an earlier series has notified its readers.
Applications aligning fields use the series start at append time plus
the physical offset. In the [prefix example](examples.md#one-row-three-different-series-offsets),
physical offsets 7, 2 and 6 all identify logical row 7.

**The last series in the frame's append order triggers full tuples.**
Even a projection omitting that series waits for it. For `follow()`,
`followBy()` and `followTime()`, the [last-series trigger](live_readers.md#q2--the-last-series-triggers-tuple-delivery)
keeps [completed tuple delivery](../../../zdf_db/README.md#writing-rows).
Record the signal with the frame write. Deliver once after the writer
accepts the row and clears its writing state so a callback can append
again. Keep earlier direct values in the writer's row storage through
delivery. A failed field or stop before the final append suppresses
the tuple. If the final field succeeds and its callback requests writer
stop, deliver the accepted row once before draining the writer.
Independent repairs and historical inserts never trigger a tuple.

Each series counts the physical positions added by successful inserts
in `m_inserted`. Each reader saves that counter on open and on every
transition to `Live`. Apply the difference before the next live delivery
or before leaving live reading with a position to preserve. A paused
reader resumes historical traversal without the live skip. An explicit
seek replaces the position. A late-starting column can gain zero, one
or several physical positions from one inserted row.

Direct String and Bytes callbacks borrow spans. Copy or decompress once
into shared `ZtScratch` storage for synchronous delivery. For asynchronous
bulk reads, keep decoded bytes with the batch until callback return.
The series lock covers the read and copy or decompression, and actual
block mutations during an out-of-order insert. Release it before callbacks
and asynchronous waits. See the [reader examples](examples.md#followers-skip-late-insertions).

### Live reader review

**Two cases can misalign rows.** A [historical join](../../../zdf_db/src/ZdfDBRead.cc#L191)
can copy one column before an edit and another after it. Counts and pins
can still pass. Test a delayed column across a block split or a change of
series start. Compare starts and insertion counts before and after the
join. Drain and retry an affected range as a unit after the edit settles.
Propagate failure or cancellation. Keep locks out of asynchronous waits.

A [buffered range](../../../zdf_db/src/ZdfDBRead.cc#L607) assumes consecutive
offsets. If C at 2 is pending when D and E are inserted, finish the old
range at its recorded offsets before adding F at 5. This can shorten
batches. The insert itself stays silent. Check pause and stop before a
posted flush. Track the next undelivered position separately from the
number of buffered values.

**Approved responses to the remaining review findings**

* The [index update](../../../zdf_db/src/ZdfDBColumn.hh#L1406) precedes a
  fallible writer reload. Publish the counter increment at successful
  edit completion before another write can start. Rejection preserves
  the old position. A failed reload closes the affected handle. Check
  pause, stop and reopen on both paths.
* Have [`offset()`](../../../zdf_db/src/ZdfDBColumn.hh#L156) report the effective
  live position without decoding. Preserve a [pending lower bound](../../../zdf_db/src/ZdfDBColumn.hh#L2379)
  when discarding a stale decoder. A saved offset is a position. Pause
  after A, then insert X before A. Historical resume at position 1 can
  deliver A again. Exactly-once delivery covers uninterrupted live
  reading of matching appends.
* Share scratch per observation across the [reader traversal](../../../zdf_db/src/ZdfDBColumn.hh#L1621).
  Advance each recipient before its callback. Test nested appends and
  removal of another reader. Migrate scalar and bulk callers, tests and
  documentation together. Replace `own()` with a copy during the callback.
* Bound outstanding fills and decoded bytes per shard, including posted
  and cancelled batches. At 4,093 bytes per value, 1,024 rows across 32
  direct columns can consume nearly 128 MiB. The [bulk storage design](live_readers.md#resolution-3--bulk-string-and-bytes-reads)
  reports an error at the budget limit and drains outstanding fills
  before callers can reuse slots. Preserve the failing series, offset
  and original cause through the join. Measure representative workloads
  before choosing the default budget.

### Proposed caller contract

Use `WriteSeries` as a binding between a destination series index and a
source field slot. For example, a frame with series `time` and `size`
can bind to a source with fields `size`, `id`, `time` in that order.
Bind series 0 to slot 2 and series 1 to slot 0. The adapter uses slot 1
to select the frame. The writer takes its codec, epoch and index rules
from the frame. Keep the [existing compatibility check](../../../zdf_db/src/ZdfDBTable.cc#L204)
for opening a frame and bind source conversions separately.

| Operation on one frame shard | Proposed behavior |
| --- | --- |
| Acquire | Supply the source schema and one binding per destination series. Keep the resolved accessors with the [frame writer](../../../zdf_db/src/ZdfDBTable.hh#L411). |
| Append a range | Supply the batch object, first source row and count. Check that every bound column covers the range before the first write. Consume each row directly from the views in source order. |
| Insert one row | Supply the same batch, source row and destination rank. Reuse the [existing insertion checks](../../../zdf_db/src/ZdfDBTable.cc#L805) and wait for completion before consuming the next row. |
| Complete | Report the number of fully accepted rows in this submission. On failure include the first failing source position, field and frame rank when known, and the original event. Release all input borrows before invoking the callback. |
| Stop | Drain the writer on a frame change, end of input or fatal failure. Preserve the importer's [local save accounting](../../../zdf_pq/src/ZdfPq.cc#L425). |

Start with one outstanding submission per writer. The adapter must keep
the underlying batch while it still needs later ranges. For example, the
[six-row case](examples.md#two-equal-timestamps-can-take-different-paths)
uses one three-row append, two separate lookups and inserts, then one
append. A general caller with no event-time index can supply append ranges
or known ranks directly. Zdf could also split a mixed submission by event
time internally. Either way, Zdf maintains follower positions for both
individual and bulk insertions.

This design removes tuple filling while retaining one writer's
validation, insertion, follower notifications and stop handling. A later
decode error must leave earlier rows and diagnostics observable in serial
order. Preserve the first structured error, input position and frame offset
when known. A [partial append](../../../zdf_db/README.md#writing-rows) can advance
individual series. Avoid automatic replay. Keep submission, buffer release
and [local save completion](../../../zdf_pq/README.md#load-and-save) distinct.

## Goals vs. Non-Goals

* **Agreed goals** include format-independent native-width input, one
  compatibility decision per binding and serial results for the same
  normalized input. Reject non-null `UInt128` above 2¹²⁷−1 before any series
  advances for that row, on [append](../../../zdf_db/src/ZdfDBTable.cc#L521)
  and [insert](../../../zdf_db/src/ZdfDBTable.cc#L604).
* **Proposed exclusions** include catalog or codec changes, transactional
  rollback and implementing an [Arrow adapter](../../../zdf_arrow/src/ZdfArrow.hh#L119)
  in the first stage.

## Alternatives Weighed

* Widening Parquet integers before checking their source sentinel would
  preserve present extrema that Arrow maps to null. Carrying separate
  validity through Zdf would retain a distinction the common conversion
  rules discard. Both approaches conflict with the revised requirement.
* Increasing the scheduling limit keeps the tuple work and delays other
  work on the shard.
* Applying the live shift during historical replay can skip an unread
  append. Counting one per row also breaks series with implicit prefixes.
  A stack buffer cannot provide borrowed spans across asynchronous loads.
  The [three resolutions](live_readers.md) address these cases.
* Sorting a batch changes late duplicate placement. Checking all values
  up front can hide a valid prefix or report the wrong first error.
* Bypassing tuple setters alone is worth measuring as a baseline. The
  [reader](../../../zdf_pq/src/ZdfPqRead.cc#L574) still assembles widened
  row cells whose [views expire on the next read](../../../zdf_pq/src/ZdfPqWire.hh#L101).

## Key Decisions & Staging for Next Steps

1. Align Parquet conversion in the serial and bulk paths. Keep existing
   frame declarations and stored data intact. Reimporting a file can
   now yield different nulls and decimal values. Update the Parquet
   documentation and fixtures when implementing this change. Check
   [export narrowing](../../../zdf_pq/src/ZdfPqWrite.cc#L195) for
   existing 128-bit values that become a sentinel at the wire width.
   We propose reporting a range error for such a present value to avoid
   silently losing it on reimport.
2. Compare repeated submissions with serial writes of the same normalized
   values using the
   [worked cases](examples.md). Include malformed later pages, key changes,
   inline and delayed callbacks, partial writes and stop failures. Compare
   reopened values, diagnostics, notifications and all load counters.
   Check the reader transitions, prefix shifts and batch lifetimes.
   Check the final-series trigger with an omitted field, a nested append,
   a partial failure and a repair. Resolve who splits mixed batches and
   whether the proposed completion contract suffices.
3. Measure writer cost separately from end-to-end import through drain.
   Bound additional decoding memory by bytes and work per shard turn.
   Compare latency, peak memory, copies, allocations and getter calls on
   narrow and wide frames. No speedup has been measured.

All seven Goldfish reviewers assessed the [original hypothesis](hypothesis.md).
The Arrow conversion and follower requirements came after that review. The caller
contract, diagnostics and export collision handling remain proposals.

All seven Goldfish roles completed a separate review of the [live reader
proposal](live_readers.md) only. The last-series decision arrived during
that review. Four reviewers covered it in their reports and three in
follow-up responses.

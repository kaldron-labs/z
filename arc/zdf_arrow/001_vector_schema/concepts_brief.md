# Shared native batches for ZdfArrow and Zdf

* **Author:** hrogers-kaldron
* **Date:** 2026-12-18
* **Status** — Approved as a concepts brief on 2026-12-18. Implementation and performance verification remain pending.
* **Revised** — 2026-12-19 for [column capacity](plan.md#column-capacity-and-published-length), [positional writes](plan.md#zdf-range-writes) and [Parquet conversions](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

## Overview

Zdf's [projected reader](../../../zdf_db/src/ZdfDBRead.cc#L55) accepts
`int128_t` for an integer series. A batch may need `int32_t`. To fill that
column in one pass, the reader must convert while decoding. The batch
must stay private until the last column succeeds.

Zdf appends ranges by position. A failed writer records progress and
stops. After intervention a new process can submit the same range
using the reopened end of each series. Zdb owns block durability.

Applications moving data between Arrow and a dataframe would use one
`ZfVBatch` in both directions. It holds a row count and references to
explicitly owned `ZfVArray` columns. Each module binds native
spans at runtime. ZdfArrow handles Arrow encoding and Zdf handles persistence.
Both ZdfArrow and ZdfPq depend on Zdf and use its I/O contexts.

**The initial scope includes fixed-width range reads and writes.**
Cover supported integers, Boolean values, floating point, decimals,
durations and timestamps. The [Parquet loader](../../../zdf_pq/src/ZdfPq.cc#L126)
requires an indexed timestamp. The [writer benchmark](../../../zdf_db/test/ZdfWriteColumnTest.cc#L439)
uses a timestamp and integers. Both need mixed-column tests.

## Analysis

### Runtime schemas and native spans

Preserve Zdf's ability to load and save dataframes whose shape is known
only at runtime. The file or stored catalog determines names, order, width
and types within each adapter's supported set. Compile loops for supported
types and codecs once. A new combination of fields needs no compilation.

Keep [`ZfVBatch`](../../../zdf/src/ZdfTable.hh#L99) limited to `rows` and
`columns`. Bind physical types from `ZfVArrayData`. Zdf uses its
[scalar frame schema](../../../zdf_db/src/ZdfDBTable.cc#L136), Arrow keeps field
descriptions in the IPC binding and Parquet uses footer fields. See
[column metadata lifetime](plan.md#column-metadata-lifetime).

[Tuple reflection](../../../zf/src/ZfStruct.hh#L4699) uses `ZfVField`
and `ZuVArray` to support elements computed on demand. The native bulk
path operates directly on contiguous spans.

**Column capacity.** Add `uint64_t size` to each `ZfVArray` for the
number of element slots backed by its owner from the span pointer.
The span length describes published values. For every batch column
require `rows <= span.length() <= size`. A populated column defaults
to capacity equal to its length. An explicit capacity allows a partially
filled or empty destination. Preserve it through copies and writes.

For a `StringVec` with indices `[1, null, 0]` and labels `[A, B]`, the
consumer reads the two spans and resolves `[B, null, A]`.
**Neither Zdf nor ZdfArrow may use `ZuVArray`
anywhere, including through reflected vector getters.** Both read the
[physical spans](../../../zdf/src/ZdfTable.hh#L32) directly. Match the
[dictionary index type](plan.md#dictionary-indices-across-formats) at
every external format boundary. Preserve Arrow width and signedness
and use the packed width of each Parquet dictionary data page.
Check external validity and dictionary bounds before applying a native
sentinel. Never clamp an index. A valid external UInt8 index of 255
becomes null in a Z UInt8 index span and increments the nulled count
once. Source nulls stay uncounted. Propagate null labels and reject
invalid indices. Zdf resolves labels against its own append-only symbol
dictionary. Arrow IPC stream resets never change existing Zdf codes.

### Select the type once per column in bulk operations

The [dispatch rule](dispatch.md) follows the API the caller chooses.

| Operation | Read | Write |
| --- | --- | --- |
| Single tuple | May select a type per value | May select a type per value |
| Bulk with [ZfArray.hh](../../../zdf/src/ZdfTable.hh) | Select the decoder and conversion once per column | Select the encoder and conversion once per column |

A short read returning one row and a bulk write of one remaining
row keep their bulk bindings. The module-wide `ZuVArray` exclusion
applies to both APIs.

Today [refresh](../../../zdf_db/src/ZdfDBTable.cc#L457) fetches a reflected view once
per column. Then [`f.get`](../../../zdf_db/src/ZdfDBTable.cc#L897) calls
[`view[row].get()`](../../../zdf_db/src/ZdfDBTable.cc#L263), which invokes
[`m_getFn`](../../../zu/src/ZuVArray.hh#L283). The getter counter misses
both indirect calls. [`writer.write`](../../../zdf_db/src/ZdfDBTable.cc#L985)
adds a separate [series append](../../../zdf_db/src/ZdfDBTable.hh#L480).

1. At writer acquisition preserve the [`WriteSeries`](../../../zdf_db/README.md#writing-batches-with-writecolumn)
   mapping from source slot to destination series. Inspect the borrowed
   layout's column tags and bind each mapping's `ConvMode`
   once for appends and typed inserts. Unbound slots can
   carry routing fields. Report binding errors with the slot, destination
   and both types.
2. Replace the [untyped vector arguments](../../../zdf_db/src/ZdfDBTable.hh#L455)
   with typed batches. Keep destination position separate from source
   slice. Refresh addresses and owners on each submission. Retain the
   scalar tuple APIs.
3. Select the span and codec once per bound column, including dictionary
   index width, signedness and label access. Reuse the binding through
   block rollover. Keep explicit insert validation and application
   separate from positional append.
4. Count calls to bound operations separately from type selection.
   Apply the same rule to bulk reads and both Arrow directions.

### Range reads in dataframe order

**The main implementation gap is the destination type.**
[`Series::read`](../../../zdf_db/src/ZdfDBColumn.hh#L667) takes a span of
the decoder's series value type. Wrapping it in a batch would still force
a temporary column for every conversion. The proposed change keeps
[`ReadJoin`](../../../zdf_db/src/ZdfDBRead.cc#L223) in charge of the logical
range and gives the existing reader a typed operation for each contiguous
part of a block.

**Bind once.** The application defines the frame. Bind series *i*
directly to destination column *i* without a selection argument. Validate
the logical field, [stored type](../../../zdf_db/src/ZdfDBTable.cc#L94) and physical
span together. [`SeriesBuffer`](../../../zdf_db/src/ZdfDBRead.hh#L34) and
`ZfVArrayData` use different alternative numbers. Bind a typed null fill
and a decoder loop that writes the final type. Keep the existing direct
loop where the types match. Start with direct output columns even for
logical values supplied elsewhere by dictionaries.

**Keep each fill private.** The proposed contract gives Zdf exclusive
access to nonoverlapping writable destinations through completion.
Retain the frame, columns and owners. Start each destination with an
empty span pointing at its storage. On admission clear `rows` and bind
private fill spans using each pointer and `size`. The reader can choose
successive regions of an allocation or reuse released storage.

1. [Choose the interval](../../../zdf_db/src/ZdfDBRead.cc#L408) on the frame
   shard. Take the earliest series end, then advance
   the requested start to the latest [retained head](../../../zdf_db/src/ZdfDBRead.cc#L42).
   A request at `MaxOffset` starts at the end. Cap the available count by
   the smallest column capacity. An empty interval succeeds with zero rows
   and `next` at the effective start.
2. For each series fill the part before its start with destination nulls.
   Skip the decoder for a prefix covering the range. Otherwise subtract
   the series start from the first remaining logical offset. Decode from
   there into the remaining slots.
3. In [`Reader::drain`](../../../zdf_db/src/ZdfDBColumn.hh#L2498) invoke the
   bound operation once per block segment. It reads, converts and stores
   in one loop. Keep seek, cursor reuse, [cold loads](../../../zdf_db/src/ZdfDBColumn.hh#L2274),
   stop and error handling in the reader. Choose the raw or compact
   [scaled codec](../../../zdf_db/src/ZdfDBScale.hh#L101) at block entry.
   Different columns can cross block boundaries independently. This
   costs a bound call per segment and compiled code per supported
   conversion. The writer's 32-row turn budget does not limit reads.
4. [Drain launched fills](../../../zdf_db/src/ZdfDBRead.cc#L327), including
   inline completions. Preserve the existing [edit and restart checks](../../../zdf_db/src/ZdfDBRead.cc#L275).
   If a start or insertion count changed, discard progress, repeat any
   lookup and recompute the interval and prefixes with the same operations.
   Require each physical fill to match both its expected count and next
   offset. A short final interval chosen before decoding is valid.
5. Publish `rows = outRows = inRows` and advance `next` only on success.
   Set each public span length to `outRows` before callback delivery.
   Keep its pointer and capacity unchanged. On a failed fill, bytes may
   have changed. Leave `rows`, `outRows` and all span lengths zero and
   do not advance past the undelivered interval.
   Preserve the original error and identify the series, slot, logical
   range and physical offset. For short fills include expected and
   actual progress.

For example, start a read at offset 100 with a retained head of 102,
an earliest end of 115 and capacities 8 and 6. Both outputs cover
`[102, 108)`. A series starting at 105 contributes three nulls and its
first three stored values. Success publishes six rows with `next = 108`.
If the second column fails after the first fills, neither column is
available for export.

Charge new descriptors against the [shard limits](../../../zdf_db/README.md#reader-limits).
At the default limit, 65 simultaneous cold fills can exhaust a shard
even if the same frame read succeeds with inline completions. Stop
launching on exhaustion, drain outstanding work and release reservations.
Account separately for retained output that outlives the request.

Existing [subscriptions](../../../zdf_db/README.md#following-batches) reuse
their buffers after callback return. Preserve that lifetime. The
[live append loop](../../../zdf_db/src/ZdfDBRead.cc#L857) currently dispatches
on each destination for every row. Bind the store at subscription and
reuse it across replay and live delivery. Delivering retained batches
to subscribers would also require an explicit storage handoff.

### Range writes on the frame shard

Call `writer->write(at, batch, first, count, done)` with the destination
position and the published source slice.
Keep the [frame shard pump](../../../zdf_db/src/ZdfDBTable.cc#L1385) and its
32-row turn budget. Each series skips positions it already covers and
appends the remaining span. Let the encoder handle block boundaries.
A gap before the requested position is an error. Preserve the caller's
storage and capacity through input release.

Process the indexed timestamp first, otherwise the first indexed
series. Keep the remaining series in declaration order. Compare adjusted
timestamps with the tail as they are appended. At a late row finish the
same prefix in every other series, insert that row once and resume.
The last series in write order triggers frame readers. Bulk appends
wake each follower once per completed prefix through
[`FollowCtrl::notify()`](../../../zdf_db/src/ZdfDBRead.cc#L657). The existing
pump delivers buffered rows and reads from the follower's cursor to the
visible end. Scalar writes keep their tuple delivery path.

Report each series end and the number of request rows covered across
all series. Covered rows count toward `outRows`. Only positions requiring
mutation count toward submitted and completed writes. On failure report
the first error and stop the writer. Report only known coordinates.
A local save error can surface after input release. A [one-shot Zdb
saga](plan.md#block-save-recovery) compensates the header if the payload
was never committed. Zdf allocates save IDs from a shared atomic counter.
Live and recovered sagas use Zdb's cached phase tables. Submit each
rolled block directly to Zdb. The block index holds a `ZmRef<BlkData>`
for reader access until eviction. The move-only Zdf completion callback
owns its save. Invocation only records the result, which defaults to
failure. The owner's destructor handles cleanup. On stop, finish the
encoder and save the tail. `savedBlk()` completes the stopping writer.
Zdb manages backend writes and drains its callbacks.
A new process uses the reopened ends after Zdb recovery. No further
durability checks belong in Zdf.

### Parquet append positions

A new Parquet load defaults to each frame's `count()`. The application
can supply `LoadOptions::positions`, a collection of frame keys and
starting offsets. Omitted keys use the default. The application retains
and reuses the original offsets for retries. For example, loading ten rows at
position 40 extends the frame to 50. Repeating the same load at 40 leaves
the frame at 50. A new append starts at 50. The [loader](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
advances each key independently across the file.

On a decoding, routing or constant error, stop and report the first
error encountered. Preserve completed rows and their conversion counts.
Never submit an incomplete row or search it for another error.

### Recovery example

For [positions 0 through 9](plan.md#replay-a-positional-append-after-restart)
a new process submits all ten values again after intervention. If one
series has five and another nine, append five values to the first and
one to the second. Repeating the request after both reach ten has no
effect. Explicit insertions change positions and remain separate.

### Conversion and ownership

Use [`Zdf::SeriesIOContext`](../../../zdf/src/ZdfTypes.hh#L86) to count `rounded`,
`clamped`, `nulled` and `zeroed` values in every adapter. Accumulate
adjustments with `+=`. `Zdf::DFIOContext` derives from this type and
adds `inRows`, `outRows` and `error`. An
adjusted value contributes once, including each occurrence of a repeated
constant or dictionary reference.

Select [`Zdf::ConvMode`](plan.md#zdf-range-writes) per column.
`WriteSeries::mode` defaults to `Clamp`. Parquet load takes modes in
footer order and save takes them in output order. An empty array selects
`Clamp` for every column. The primary timestamp is required. Other
timestamps are required unless the destination field or type is marked
`Optional`.

A span alone cannot distinguish a Boolean from an unsigned byte or a
duration from an integer count. Bind logical meaning while the
[Arrow wire tag](../../../zdf_arrow/src/ZdfArrowWire.cc#L112) is available.
Select the [import conversion](../../../zdf_arrow/src/ZdfArrowConvert.cc#L198),
[dictionary code and label checks](../../../zdf_arrow/src/ZdfArrowConvert.cc#L277)
and [export validity scan](../../../zdf_arrow/src/ZdfArrow.cc#L333) outside
the element loops. Each loop still validates individual values.

| Proposed logical batch value | Zdf read and write | ZdfArrow import and export |
| --- | --- | --- |
| `FloatVec` of `double` | Fill owned spans and consume by typed loop. | Normalize to double. Share aligned, compatible storage where lifetime and access permit. Preserve signed zero and map NaNs to null. |
| Signed or unsigned integer vector | Translate sentinels first. Check [read narrowing](../../../zdf_db/src/ZdfDBTable.cc#L317). On [batch write](plan.md#zdf-range-writes), clamp or null a present value above the signed series range and increment `clamped` or `nulled` once. | Match integer width and sign through 64 bits. |
| `DecimalVec` | Use `ZuDecimal` directly. | Preserve [scale and null rules](../../../zdf_arrow/README.md#values) including truncation of excess fractional digits. |
| `TimeVec` duration | Convert between signed `ZuTime` and decimal seconds independently of the frame epoch. | Read Arrow `Duration` in its declared unit. Export `Duration(ns)`. |
| `DateTimeVec` instant | Apply [epoch bounds](plan.md#zdf-range-writes) during conversion. Clamp out-of-range required instants in both modes. Optional instants follow the bound policy. Count each adjustment once. | Read Arrow `Timestamp` in its declared unit. Export `Timestamp(ns, UTC)`. |
| Text, bytes and dictionary labels | Copy retained payloads before [delivery pins clear](../../../zdf_db/src/ZdfDBRead.cc#L340) unless ownership and its memory charge transfer. | Translate [offsets and payloads](../../../zdf_arrow/src/ZdfArrow.cc#L237) to span descriptors and back. Preserve index width, signedness, ordering, slice offsets and metadata. Count sentinel collisions on import. |
| `BoolVec` backed by `ZuSpan<uint8_t>` | Map false, true and null to 0, 1 and the integer null sentinel. Reverse this mapping on bulk reads. | Pack truth and validity separately. Restore the [byte sentinel](../../../zdf_arrow/src/ZdfArrowConvert.cc#L303) for nulls on import. |

On Arrow import preserve wire nulls. Report a present date or timestamp
that converts to a null `ZuDateTime` as a row-specific calendar overflow
before delivery. On Parquet save keep physical series spans wide until
the bound export policy runs. Narrow only after applying `Clamp` or `Null`.

**Boolean decision.** Add `BoolVec` to the [Zf vector types](../../../zf/src/ZfStruct.hh#L228).
Reuse the existing byte span in `ZfVArrayData`. Bind Boolean semantics
from the frame or format field once per column. Test [the sentinel](../../../zu/src/ZuCmp.hh#L93)
before testing for nonzero.

| Input byte | `BoolVec` | `UInt8Vec` |
| --- | --- | --- |
| 0 | False | 0 |
| 1–254 | True | Original numeric value |
| `ZuCmp<uint8_t>::null()` (255) | Null | Null |

Accept every true representation without rewriting the source. Emit 1
for true when decoding a Boolean into new storage. Use the byte sentinel
for missing prefixes. Preserve the byte until the null check so coercion
to [scalar `bool`](../../../zdf_db/src/ZdfDBTable.cc#L305) cannot erase a null.

Migrate [Zdf's Boolean binding](../../../zdf_db/src/ZdfDBTable.cc#L430) and
[test fixture](../../../zdf_db/test/ZdfWriteColumnTest.cc#L121), which uses
255 for true. Update [ZdfArrow validation](../../../zdf_arrow/src/ZdfArrow.cc#L219)
and [bit packing](../../../zdf_arrow/src/ZdfArrowConvert.cc#L353) together.
Round-trip all 256 byte values through both modules. Compare logical
truth and nulls for `BoolVec` and exact numeric values for `UInt8Vec`.

**Temporal decision.** Reserve `Time` and `TimeVec` for durations.
Dates and date/times use `DateTime` and `DateTimeVec`.
Keep elapsed time, instants and ordinary integers
distinct from [wire binding](../../../zdf_arrow/src/ZdfArrowWire.cc#L112)
through [IPC export](../../../zdf_arrow/src/ZdfArrowWire.cc#L237). Derive the
output tag from the Arrow field and physical span. A reopened Zdf frame
supplies logical fields without the original Arrow schema. Select unit conversion
once per column. Normalize valid signed durations and timestamps during
import. Preserve the total and keep the nanosecond component in
`[0, 1000000000)`. For example, −1 ns becomes `(-1, 999999999)`.
Check signed 64-bit nanosecond range before export. Keep the existing
UTC convention for instants. The frame epoch never shifts a duration.

[Previous exports](../../../zdf_arrow/README.md#values) encoded durations as
`Int64`. Treat an unmarked integer as an integer. Exercise both streams
and files with a duration, a timestamp and an integer side by side.
Verify the tags and values with the [independent Arrow reader](../../../zdf_arrow/interop/peer/zdfarrowpeer.cc#L92)
and after reopening. Include negative, zero, fractional and null durations,
timestamp epoch boundaries, unit conversion and overflow. Check Arrow
date and time-of-day inputs separately so neither is mistaken for a duration.

[Arrow permits duplicate names](../../../zdf_arrow/README.md#values). Use
ordinals for column identity and require unambiguous destination bindings.
Arrow readers expose the dictionary index type in [field metadata](plan.md#arrow-native-batches-and-borrowed-views)
even without records. Use a [hash](plan.md#arrow-dictionary-updates)
to bind incoming dictionary IDs to slots and route dictionary messages.
Read each column's slot directly during record decoding. Count source
nulls as values are converted.
[Arrow writers](plan.md#arrow-dictionary-updates) track label counts
by column ordinal. Emit only newly appended labels unless the stream
producer explicitly resets a whole dictionary. Files forbid replacement.
Readers build new labels in owned `ZtArray` blocks using offsets. Deltas
append only new labels. Publish `ZuCSpan` views over stable bytes.
Retained batches keep their original dictionary lengths and backing.
Hold inputs unchanged through completion, release the writer's input
references before `done`, and keep published output stable through the
last consumer's release. Diagnose missing owners at construction. Today
[`ZfArray`](../../../zdf/src/ZdfTable.hh#L66) silently empties an ownerless span.

[Arrow buffers](../../../zdf_arrow/src/ZdfArrow.hh#L85) may be borrowed and expose
const data. Detach borrowed storage before it escapes the callback.
An owner alone cannot grant write access. Share through read-only access
or transfer exclusive writable storage where permitted. Otherwise copy.
Bound outstanding batches and retained bytes, including entire allocations
pinned by small slices. [Arrow heap counters](../../../zdf_arrow/src/ZdfArrow.hh#L42)
alone miss external storage.

Bind each Parquet column conversion once per file. Read the encoding
from each data page header. A dictionary-to-PLAIN transition changes
how to fetch the value while the same conversion applies throughout.
Count type selections, bound calls and copies separately.

## Goals vs. Non-Goals

* **In scope** — Prove both directions for runtime-defined shapes, direct
  span access, explicit ownership, fixed-width range reads and writes,
  and positional replay after a failed write.
* **Out of scope** — Batch reflection, inferred owners, per-schema
  compilation, new file types, stored data migration, backward compatibility and a
  dependency from Zdf to either format adapter.

## Alternatives Weighed

* **Keep existing interfaces alone.** Retain useful slot mappings,
  [`ReadSeries`](../../../zdf_db/src/ZdfDBRead.hh#L34) and Arrow's native
  interface. The current Zdf vector writer violates the module-wide rule.
  Getter-only producers must provide native storage.
* **Use reflected views for all access.** Computed elements keep per-value
  dispatch and a borrowed view supplies no owner.
* **Require a guaranteed fit across all series.** This would preserve
  single-row repair at the cost of extra scans and codec predictions.
  Positional writes let each series advance through its own blocks.
* **Convert after reading into temporary columns.** This adds a full
  extra write and read for each converted column. A separate reader
  would duplicate block loading, cancellation and restart handling.
* **Stage temporary rows.** Copying matching values still leaves a
  persistence call per element.
* **Replace both module representations.** This would force ownership on
  [borrowed Arrow slices](../../../zdf_arrow/README.md#reading-and-retention)
  and lose format-specific information. Zdf needs its own physical buffers.

## Key Decisions & Staging for Next Steps

The following sequence implements the revised decisions.
Review each slice against the [engineering guidelines](../../../docs/guidelines.md)
and resolve findings before proceeding.

1. **Establish native interchange.** Round-trip owned doubles
   through Arrow, a runtime frame, key-only reopen and Arrow output. Replace
   [Zdf's view storage](../../../zdf_db/src/ZdfDBTable.hh#L341) and
   [vector getter](../../../zdf_db/src/ZdfDBTable.cc#L433). Migrate existing callers,
   tests and documentation together. The [Parquet loader](../../../zdf_pq/src/ZdfPq.cc#L84)
   can bind decoded typed storage through completion. Preserve footer slot
   numbers, routing by ID, constants, destination positions
   and first diagnostics. Trace [configuration](../../../zdf_db/src/ZdfDBStore.cc#L71),
   [frame metadata](../../../zdf_db/src/ZdfDBSchema.hh#L43) and
   [Arrow wire metadata](../../../zdf_arrow/src/ZdfArrowWire.hh#L84) for implicit
   access. Vector declarations alone do not establish getter calls. Require
   zero direct or implicit `ZuVArray` use in both modules. Trace both
   bulk directions through their bound span operations.
   Compare type selections for one-row and many-row bulk reads and writes
   with identical columns. Include a short final read and a resumed write.
   Bind all fixed-width range writers and replace untyped batch
   arguments for both append and explicit insertion before this checkpoint.
2. **Prove fixed-width range reads.** Compare results after reopen with
   typed-span reads and, where lossless, scalar reads. Test different
   frame orders, null prefixes, unequal capacities, staggered block ends,
   `MaxOffset`, zero capacity and one-row tails. Extend the [direct-only
   delay probe](../../../zdf_db/src/ZdfDBColumn.hh#L2643) to fixed-width fills.
   After a purge, verify that reads respect the latest retained head.
   Hold a cold column after another finishes. A successful intervening
   insert must restart the read and return aligned results. A decoder
   error, unexpected short fill or cancellation must report an error and
   zero rows. Verify one completion, release of all reservations and safe
   reuse after a shorter read. Exercise fill and byte limits. Require
   stable selection counts across restarts and changing block encodings.
3. **Verify positional writes.** Test 0, 1, 31, 32 and 33 rows,
   inline submissions, block boundaries and observers. Check terminal
   append and save failures, progress, callback order and replay by a
   new process with unequal series ends.
4. **Prove a runtime workload.** Load two supported Parquet layouts with
   different names, order and width in one binary. Reorder source fields
   against a stored frame, preserve ID and constants, [reopen by key and save](../../../zdf_pq/README.md#save-options-and-completion).
   Verify schema, values, equal and late timestamps, epoch limits and
   restart. Show actual range reads and writes for timestamp, integer
   and floating-point columns together.
5. **Exercise conversions and retention.** Test dictionary nulls, invalid
   indices, slices, short columns, integer limits, Boolean nulls and ordinary
   bytes. Retain a read across callback return and another fill. Check
   cancellation, final owner release and read budgets. Run existing
   [Arrow interoperability checks](../../../docs/testing.md#zdfarrow-ipc-tests).

### Measurement and open decisions

For 16 columns and 32 new rows in one turn expect 16 bound append
calls. Count selections, bound calls, copies, allocations and retained
bytes. Verify that type selections stay proportional to columns across
turns. Compare hot and cold reads with typed-span reads. Verify
reopened values for mixed frames with and without observers. The
[revised plan](plan.md#open-questions) requires no speedup measurement.

### Objections and review status

* **Blockers for lossless interchange.** Verify the Boolean and temporal
  mappings in both directions. Prove the typed reader can convert directly and keep failed output
  private. Verify positional replay after a failed append.
* **Major risks.** Decide whether retained reads may transfer pins and
  how to bound retained storage.

Seven fresh reviewers completed the [combined read and write review](batch_hypothesis.md).
Each reported reading the assigned persona, hypothesis, engineering and
metadata guidance and relevant sections of all five selected source files.
The author selected `BoolVec` and the distinct duration and timestamp
mappings after this review. Implementation and performance checks remain
pending.

| Lens | Status |
| --- | --- |
| Design | Completed |
| Codebase details | Completed |
| Zoom-out | Completed |
| Comprehension | Completed |
| Implementation readiness | Completed |
| Structure | Completed |
| Inventive catalyst | Completed |

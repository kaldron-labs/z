# Comparing WriteSeries with serial writes

These are proposed checks for the design. No implementation was benchmarked.
First compare equivalent Parquet and Arrow inputs under the
[common conversion rules](conversions.md). Then run
serial and bulk writes from the same initial state with those normalized
values. Vary batch boundaries, including one row per batch, and compare
values, order, errors and notifications.

## Two equal timestamps can take different paths

Start with an empty frame with one primary time index and an unindexed
label. Submit the following rows in this order.
Times are seconds after the frame epoch.

| Source row | Time | Label | Serial operation | Labels after the operation |
| --- | ---: | --- | --- | --- |
| 0 | 10 | A | Append | A |
| 1 | 10 | B | Append at the current tail | A B |
| 2 | 20 | C | Append | A B C |
| 3 | 10 | D | Insert at rank 0 | D A B C |
| 4 | 10 | E | Insert at rank 0 again | E D A B C |
| 5 | 20 | F | Append at the current tail | E D A B C F |

The [importer](../../../zdf_pq/src/ZdfPq.cc#L350) looks up a rank only
for times strictly earlier than the tail. The [series lookup](../../../zdf_db/src/ZdfDBColumn.hh#L702)
finds the first value greater than or equal to the key. A stable sort
of the input would give a different answer. Splitting the batch between
D and E must leave the answer unchanged. Repeat with A through C already
stored and a freshly acquired writer.

## Followers skip late insertions

Start a series reader at the empty tail before submitting A through F.
Repeat with single-row writes and a mixed batch. In both cases the
reader must receive A B C F exactly once each.
A fresh historical read returns E D A B C F.

After delivering A B C the next offset is 3. Inserting D and E moves
C to offset 4. F arrives at offset 5. Resuming from stale offset 3
would repeat B and C. Verify that the next delivery contains only F.

### Last-series trigger and buffered tuples

Write time, label and size in that order. Follow all three and also
project just label and time, in that order. Both tuple readers wait for
size. Verify the earlier label remains valid through tuple delivery.
Stop or fail before size and expect no tuple. Repair size independently
and expect no automatic tuple. A fresh successful frame append must
trigger each active tuple reader once. Repeat with a writer stop requested
inside the successful final series callback and expect the accepted row
before shutdown. Check a one-column frame and an insertion at the tail.

Hold the posted batch A B C across both inserts. Expect no callback caused
by D or E. F starts a new range. Check that the callbacks report
`[0, 3)` and `[5, 6)` with no holes. Pause and resume before the first
flush. In a separate run stop before the flush and expect the first
undelivered offset 0. With the batch already delivered, stop after the
two inserts returns 5.

### Pause on either side of an insertion

* Pause after D and E have been inserted but before F arrives. The live
  reader advances from 3 to 5 before the pause. Resume before F and
  check that neither B nor C repeats. Append F and check it arrives once.
  Repeat with stop returning offset 5. An explicit seek to 0 must start
  at E regardless of the old counter.
* In a fresh run deliver A at time 10, pause, append B at 20 and C at 30,
  then insert X at 25. The stored order is A B X C. Historical resume
  from offset 1 delivers B X C. On returning to `Live`, copy the counter
  so the next append arrives without a second shift.

### One row, three different series offsets

Start with six rows. A full column starts at 0, and two unindexed columns
start at 4. All readers are live. Insert one row at logical rank 1.

| Column | Old physical end | Inserted positions | New start | New physical end |
| --- | ---: | ---: | ---: | ---: |
| Full column | 6 | 1 | 0 | 7 |
| Late column receiving null | 2 | 0 | 5 | 2 |
| Late column receiving a value | 2 | 4 | 1 | 6 |

The last column gains a value and three stored nulls. Each new start
plus its physical end is 7. Append the next row. Each reader delivers
its field once at the physical offset in the last column of the table.
Repeat with a block split and a rejected insert. Neither the split itself
nor the rejection adds to any counter.

Make each of the three columns the last series in turn. All tuple
callbacks must report row 7, even when the final series has a zero
counter difference. Delay a historical lookup across the insertion.
Check that the join rereads the affected range together before delivery.
Fail writer preparation after the block updates and verify that the
reader sees the failure and a reopened handle starts with counter zero.

Now let a later field fail after either prefix edit. The implicit
null leaves start 5 and physical count 2. The materialized insertion
leaves start 1 and physical count 6. Both ends are already 7. Persist
those starts before completing drain. With `preRows = 6` and `rank = 1`,
retry skips each completed field even after reopening. Confirm that
another failure cannot shift either field again. While the frame is
misaligned, a projection omitting the failed field must also fail.

### Direct values across a delayed completion

Read raw text, compressed bytes, nulls and a maximum-size value across
several blocks. Force storage growth and delay the last load. Overwrite a
source block through insertion after its values have been copied. Verify
the completed spans still contain the copied bytes. Select a direct
column twice and check that both destinations see the same bytes. Cancel
and fail pending fills in separate runs and check that storage is released
after they settle. For synchronous delivery, count one copy or decode for
multiple live readers of the same value. Copy a span during the callback
and verify the retained copy after return.

## Bind a byte vector to a Boolean series

Submit the same [`UInt8Vec` input](conversions.md#boolean-columns-in-writeseries)
in two runs, changing the destination field.

| Input byte | Stored in `Bool` | Stored in `UInt8` |
| ---: | ---: | ---: |
| 0 | 0 | 0 |
| 1 | 1 | 1 |
| 2 | 1 | 2 |
| 255 | 1 | null |

Repeat with 255 arriving late. Check that the inserted Boolean reads
back as true and that the inserted integer reads back as null.

## Apply native nulls before widening

| Source | Input | Expected stored result |
| --- | --- | --- |
| Native Zf `Int32` | `INT32_MIN` | Integer null |
| Parquet or Arrow signed 32-bit | Present `INT32_MIN`, then absent | Two integer nulls |
| Parquet or Arrow unsigned 64-bit | Present `UINT64_MAX`, then absent | Two integer nulls |
| Parquet or Arrow unsigned 8-bit | 254, 255, absent | 254, null, null |
| Unannotated Parquet INT32 or Arrow Int32 | 255 | 255 |
| Parquet or Arrow signed 64-bit | −2147483648 | −2147483648 |
| Native Zf `UInt128` | 2¹²⁸−1 | Integer null |
| Native Zf `UInt128` | 2¹²⁷−1 | 2¹²⁷−1 |
| Native Zf `UInt128` | 2¹²⁷ | Existing range error before any series advances for this row |

The same bit pattern can have different meanings at different widths.
Use the [source type's sentinel](../../../zu/src/ZuCmp.hh#L110), even
for a present value. Verify both plain and dictionary-encoded Parquet
values, including an unsigned byte carried by a physical INT32. Export
each normalized null and check the wire validity or definition level.

Bind a native `Int64` source to an integer series declared as `Int32`
and write 2³¹. A [bulk read](../../../zdf_db/README.md#reading-and-aligning-columns)
must retain 2³¹. A subsequent projection into `Int32` must report the
[read-side range error](../../../zdf_db/src/ZdfDBTable.cc#L253). Also try a text
source for that integer series. Reject the incompatible binding before
reading any values.

## Count dictionary values by row

Use a nullable DECIMAL(38,12) column on 16 fixed bytes. Dictionary
entries 0, 1 and 2 have coefficients 10³², 1 and −10³². The first and
last overflow on rescaling to 18 places. Read four rows with definition
levels `1, 0, 1, 1` and indices `0, 1, 0`. The null consumes no index.

Expect null, null, 10⁻¹² and null. Both `nulled` and `conversionErrors`
are 2. Report diagnostics at rows 0 and 3. Entry 2 contributes nothing.
Then read a PLAIN page containing coefficient 1 and start a new row
group whose index 0 means coefficient 1. Both values must be 10⁻¹².
Compare against an all-PLAIN file across batch splits. Restarting at
row 2 should report only the overflow at row 3.

## Choose dictionary output per column

Save 2,049 rows with Raw compression and a narrow schema so the group
sizes are 1,024, 1,024 and 1. Repeat the frame ID in every row and use
unique event times. In the first group cycle an INT64 column through
eight values. In the second, use 1,024 distinct values. Keep a separate
optional decimal column null throughout.

* In group one expect eight INT64 entries, three-bit indices and a
  single-entry ID dictionary. The timestamp and decimal stay PLAIN.
* In group two the ID still uses a dictionary. The INT64 column now
  uses PLAIN. In the last group every column uses PLAIN.
* In a separate group alternate an exact signed INT64 maximum with
  2⁶³ from an `Int128` series. `Clamp` produces one entry referenced
  1,024 times. `Null` produces the same entry with 512 indices and
  512 absent cells. Both saves report 1,024 output rows. The first reports
  512 clamped values and the second reports 512 nulled values. Read back the values and definition levels independently.

## Parquet and Arrow conversion parity

| Source | Expected normalized value |
| --- | --- |
| Decimal coefficient 101 or −101 at scale 20 | Coefficient 1 or −1 at scale 18 |
| Decimal coefficient 1 or −1 at scale 20 | Present zero |
| Decimal coefficient 10³² at scale 12 | Null from overflow |
| Null decimal | Null with no conversion error |
| Floating NaN, negative zero, 1.5 | Null, negative zero, 1.5 as doubles |
| Empty text constant | Null |
| Empty frame ID or absent event time | Required field error |

The [fixture](../../../zdf_pq/test/ZdfPqTestData.hh#L36) has two row
groups. In each, row 0's `trade_count` becomes null at its source width
and adds nothing. Row 1's `fraction` loses a nonzero digit and retains
coefficient 1 at scale 18. Its `price` overflows to null. The
[load test](../../../zdf_pq/test/ZdfPqLoadTest.cc#L130) should verify
the [counters](conversions.md#conversion-counters) and diagnostics separately.

| Input | `rounded` | `clamped` | `nulled` | `zeroed` | Decimal error callbacks |
| --- | ---: | ---: | ---: | ---: | ---: |
| One group | 1 | 0 | 1 | 0 | 1 |
| Both groups | 2 | 0 | 2 | 0 | 2 |
| Both groups with row 1's `fraction` changed to −1 at scale 20 in each | 0 | 0 | 2 | 2 | 2 |

Repeat with different batch boundaries. Exact rescaling of 100 and −100
from scale 20 to scale 18 contributes zero in all cases. The two-group
load returns `inRows = outRows = 8` with `error` holding `void` even
though two decimal overflow diagnostics fired.

Exercise [both export modes](conversions.md#range-handling-for-all-zdf-exports)
with present native `Int128` and `UInt128` values of −2⁶³ and 2⁶⁴−1.
For signed and unsigned 64-bit output, `Clamp` writes −(2⁶³−1) and
2⁶⁴−2. `Null` writes two absent values. The first save reports `clamped = 2`
and the second reports `nulled = 2`. All other counters remain zero.
Existing nulls contribute zero.

For a required output field, both modes clamp present out-of-range
values and count each adjustment once. The [timestamp boundary test](plan.md#save-a-frame-with-values-outside-the-output-range)
checks this rule without changing the column's required status.

## Bulk operation contexts

Inspect [`Zdf::DFIOContext`](conversions.md#shared-operation-context)
on each dataframe reader and writer. Use the six observations A through F.

| Operation | `inRows` | `outRows` | `error` | Additional observation |
| --- | ---: | ---: | --- | --- |
| Submit all six and fail partway through D | 6 | 3 | Original `ZeException` | Source offset 3, rank 0, pre-row count 3 |
| Retry D on the same writer and fail again during D | 6 | 3 | New attempt's `ZeException` | Original rank and pre-row count survive both drains |
| Finish D, E and F on that writer | 6 | 6 | `void` | Skip D's completed fields and count D once |
| Read two columns at offset 4 into buffers with seven slots | 2 | 2 | `void` | Next offset 6 |
| Read again at offset 6 | 0 | 0 | `void` | Next offset 6 |
| Fail one column of a six-row join before delivery | 6 | 0 | Original `ZeException` | No partial batch delivered |
| Scan six rows and fail the fourth projection | 6 | 3 | Projection `ZeException` | Keep three delivered rows even within one internal batch |
| Follow live from the empty tail through F | 4 | 4 | `void` | A B C F count once each, D and E add nothing |
| Read all six rows historically after F | 6 | 6 | `void` | E D A B C F count once each |

Read [`DFWriter::context()`](plan.md#bulk-write-context) in the
error callback and after drain. Inspect the same `DFWriteContext`
through its `DFIOContext` base and confirm the same counts and error.
For a clean rejection of D at the same rank, `partial` is false. For
a failure after one series advanced, it is true. Both contexts give
`retryOffset = 3`, `rank = 0` and `preRows = 3`. Submit the same six
rows starting at buffer offset 8. Now `retryOffset = 11` while `rank`,
`preRows` and the row counts stay unchanged. Supply D through F in a
fresh buffer beginning at slot 0 on retry. The writer uses its retained
coordinates. A new independent submission starts with zero counts.

For a Parquet restart, release the failed writer after drain and pass
the saved issue back through `LoadOptions`. If the load resumes at D
and completes D through F, expect `inRows = outRows = 3`. A new failure
at D keeps the original file row, rank 0 and pre-row count 3.

In a separate run submit one append, a late insert and another append
on the same writer. Fail the final drain. Across the three submissions
expect `rowsSubmitted() = 3`, three accepted rows and
`rowsCompleted() = 2`. The insert settled the first two rows. The
last submission still has `outRows = 1` and carries the stop error.

Inspect the [`DFReaderContext`](plan.md#bulk-reader-context)
from `FollowCtrl::context()`. After A B C have been delivered,
`outRows = 3` and `next = 3`. Insert D and E, then pause. Expect
`outRows = 3` and `next = 5`. Resume and deliver F. Now `outRows = 4`
and `next = 6`. In a separate run stop with A B C still buffered.
Expect `outRows = 0` and `next = 0`.

For a finite historical read force a join to restart across an edit.
Inspect the single const reference at completion. Expect six rows
counted once and `next = 6`. Fail a projection at offset 3 in a scan
from zero and check that `next = 3`. All exact reads leave the
four conversion counters at zero.

For a separate save, process three rows with two clamped fields in one
row, then fail publication. Expect `inRows = outRows = 3`,
`clamped = 2`, zero for the other counters, and the publication
exception in `error`. The previous destination remains intact.

## A failed row is distinct from its frame rank

Use the time sequence above with an additional `UInt128` column. Give
D the value 2¹²⁷ and all other rows the value 1. Expect A B C, an error
on source row 3 at insertion rank 0 and no attempt to write E or F.
Repeat with D at time 30 to exercise the append path. Check the
[append guard](../../../zdf_db/src/ZdfDBTable.cc#L522) and the
[insert preparation](../../../zdf_db/src/ZdfDBTable.cc#L599) against the same data.

Separately, inject a failure **after** a series has advanced. Compare
individual series ends and writer state with the serial writer. A count
of completed rows does not guarantee that the next row left no partial
changes. Compare local save completion after writer stop separately from
row acceptance. See [writer failure behavior](../../../zdf_db/README.md#writing-rows).

## Batch lifetime and performance

* Compare follower delivery with the serial path when a callback pauses
  or stops. Include an insertion while a historical
  read is pending and check for stale buffered offsets and invalid pins.
* Force a delayed lookup or insert, then release the source buffers as
  soon as completion permits. Exercise inline completion as well. Include
  borrowed text, binary, dictionary values and a Parquet page boundary.
* For Parquet, alternate keys A, B, A and fail a constant check on the
  second A. Compare the failing group, row, field, submitted and completed
  counts, and decimal diagnostics with the aligned serial loader.
* Measure the writer alone on already decoded columns and the importer
  end to end. Compare against today's reused tuple. Include narrow and
  wide frames, ordered and late input, and appends with followers. Report
  time per row, p99 shard turn duration, allocations,
  peak scratch bytes and bytes copied. Count schema bindings and getter
  calls to distinguish saved work from work moved into the adapter.

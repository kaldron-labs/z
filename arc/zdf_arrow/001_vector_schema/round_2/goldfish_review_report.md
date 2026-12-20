# Round 2 · Implementation readiness decisions

**Status:** resolved. All 11 [Round 2 findings](implementation_readiness_report.md) are closed. Findings 5 and 8 were contested.

**Target** · [Detailed implementation plan](../plan.md#detailed-implementation-plan), lines 511–1014 at review.

## 1. Advance the append position after a late insert

**Reviewers** · readiness-2-1, codebase-2-1, style-2-1 · Blocker as reported

**Scope** · [Slice 4, Load positions](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range), originally lines 898–902.

**Discrepancy and rationale** · Counting only preceding appends omits the
row consumed by a successful late insert. The next append can then be
skipped as an overlap.

**AI suggestion** · PROPOSE FIX · Approved and applied as a documentation correction.

**Decision** · Preserve the [mixed submission rule](../../../zdf/020_write_series/plan.md#process-a-mixed-submission-in-source-order).
Parquet submits rows in source order. Zdf places late rows and resumes
the bulk operation. [DFWriter::accept](../../../../zdf_db/src/ZdfDBTable.cc#L1344)
counts both appends and inserts in `outRows`. Parquet needs no timestamp
lookup or separate insertion path.

**Applied edit** · Count all preceding accepted rows for that key.
Finding 2 fixes the starting position at zero. The acceptance case
checks that after `[10, 5]`, the next submission `[20]` starts at 2
and produces `[5, 10, 20]`. The replay guarantee remains limited to
positional appends.

## 2. Start every Parquet load at zero

**Superseded by [Round 4 finding 2](../round_4/goldfish_review_report.md#2-distinguish-a-new-parquet-append-from-a-retry).** New loads append at the current extent. A retry uses the original position for each key.

**Reviewers** · readiness-2-2, codebase-2-4 · Blocker as reported

**Scope** · [Slice 1](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) and [slice 4](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range).

**Discrepancy and rationale** · A failed-row offset can skip rows in
blocks that never reached storage. The review assumed a Parquet load
could begin at an arbitrary destination position.

**AI suggestion** · PROPOSE FIX · Revised and applied.

**Decision and applied edit** · Each load starts at position zero per
key. After intervention a new process can repeat an append-only load
from the beginning with the same file and options. Zdf skips covered
positions per series. Remove the saved writer snapshot and restart
offset. Keep the original source coordinates for diagnostics. No caller
base or persistent import state is needed. Test interleaved keys,
different persisted ends and a repeated load. Direct Zdf range writes
still accept arbitrary destination positions.

## 3. Limit positional replay to known appends

**Reviewer** · codebase-2-2 · Blocker as reported

**Scope** · [Zdf range writes](../plan.md#zdf-range-writes) and [slice 3](../plan.md#3-append-ranges-by-position).

**Discrepancy and rationale** · Unequal ends can follow an append or an
insert. Appending at the tail cannot restore rows shifted by an insert.

**AI suggestion** · PROPOSE FIX · Approved and applied.

**Decision and applied edit** · The caller identifies the interrupted
operation. Replay only a known positional append. Withhold ordinary
access pending operational repair after an interrupted insert or if
the operation is unknown. Test reopening after only the timestamp block
of a rank-zero insert was persisted. The [Round 3 block saga](../plan.md#block-save-recovery)
recovers one block at a time. It cannot recover an interrupted frame insert.

## 4. Make the first migration checkpoint executable

**Reviewers** · readiness-2-3, style-2-2 · Major as reported

**Scope** · [Slice 1](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) and [slice 3](../plan.md#3-append-ranges-by-position).

**Discrepancy and rationale** · Removing the retry APIs before implementing
positional replay and migrating the [Parquet tests](../../../../zdf_pq/test/ZdfPqLoadTest.cc#L401)
would leave the first checkpoint unable to pass its unit suites.

**AI suggestion** · PROPOSE FIX · Approved and applied.

**Decision and applied edit** · Slice 1 implements positional overlap,
terminal failure and reopen behavior with the dependent caller, test and
documentation changes. Its unit tests exercise replay with unequal ends
and Parquet reload from zero. Slice 3 extends the bound loops and covers
mixed types, staggered rollovers, delayed failures and process restarts.

## 5. Limit frame publication requirements to dataframe writes

**Reviewers** · readiness-2-4, codebase-2-3 · Major as reported · Closed as contested

**Scope** · [Zdf range writes](../plan.md#zdf-range-writes) and [slice 3](../plan.md#3-append-ranges-by-position).

**Discrepancy and rationale** · The review asked how frame readers know
when an append is complete. Coordinating dataframe readers with
independent series writers falls outside the dataframe contract.

**AI suggestion** · CONTEST the need for additional synchronization.
[DFWriter::appendTuple](../../../../zdf_db/src/ZdfDBTable.cc#L972) writes in a fixed
order. [FollowCtrl::end](../../../../zdf_db/src/ZdfDBRead.cc#L709) already uses
the last component for projections that omit it.

**Decision** · Preserve the last series write as the trigger
for newly accepted frame rows. During positional replay the existing
repair guard protects unequal tails until the last required write aligns
them. A fully covered range sends no notification. [Independent series
repair](../../../../zdf_db/README.md#following-rows) emits no frame tuple.

## 6. Preserve read-only Arrow inspection

**Reviewers** · readiness-2-5, codebase-2-5 · Major as reported

**Scope** · [Slice 1, Arrow native batches and borrowed views](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet).

**Discrepancy and rationale** · The migration specified slicing and
retention but left out the existing read-only inspection behavior.

**AI suggestion** · PROPOSE FIX · Approved and applied.

**Applied edit** · Preserve read-only access to the schema, row count,
columns, typed values, nulls, strings, bytes and dictionaries. The
existing `own()` contract covers retention beyond callback return,
including copying borrowed string and byte payloads as needed.

## 7. Define batch reads, writes and admission

**Reviewer** · readiness-2-6 · Major as reported

**Scope** · [Zdf range reads](../plan.md#zdf-range-reads) and
[range writes](../plan.md#zdf-range-writes).

**Discrepancy and rationale** · The plan left the overloads, read limit
and distinction between rejection and admitted failure unspecified.

**AI suggestion** · PROPOSE FIX · Revised, approved and applied.

**Decision and applied edit** · Read the application-defined frame in
series order. The smallest column capacity bounds the batch. Use
`DFReadFn` for read completion. Remove `DFWriter::submit` and migrate
callers to `write(at, batch, first, count, done)`. Retain scalar writes.

Preserve the [existing admission pattern](../../../../zdf_db/src/ZdfDBTable.cc#L1287).
Rejection returns false without a callback or progress change. An
admitted write returns true and completes once, possibly inline.
Invalid layouts, short sources, overflow and gaps fail before mutation
with zero rows. Append errors report actual progress. A failed writer
accepts no further writes.

## 8. Keep purge outside the delayed-fill test

**Reviewer** · codebase-2-6 · Major as reported

**Scope** · [Slice 2, read acceptance](../plan.md#2-decode-dataframe-ranges-into-their-final-types).

**Discrepancy and rationale** · The delayed-fill test asked for a result
when an independent series reader purged data during a dataframe read.

**AI suggestion** · CONTEST · Accepted and closed.

**Decision and applied edit** · Dataframe reads need no synchronization
with an independent reader's [purge](../../../../zdf_db/README.md#retention-and-purge).
Keep the existing [range calculation](../../../../zdf_db/src/ZdfDBRead.cc#L408)
and [fill completion checks](../../../../zdf_db/src/ZdfDBRead.cc#L347).
Remove the concurrent purge case. Test a read started after a purge and
verify the effective start and `next`. No additional retention check or
purge-triggered restart is required.

## 9. Distinguish a decode batch from a page

**Reviewer** · style-2-3 · Nit as reported

**Scope** · [Slice 4, load validation](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range).

**Discrepancy and rationale** · The reader limit appeared under save
validation, where it could be mistaken for a page size limit.

**AI suggestion** · PROPOSE FIX · Approved and applied.

**Applied edit** · Decode at most 32 rows per batch, stopping at the
earliest page boundary across columns. The [revised load failure rule](../round_4/goldfish_review_report.md#14-choose-the-earliest-parquet-error-across-decoding-and-routing)
applies independently of these limits.

## 10. Replace the old missing-owner expectation

**Reviewer** · style-2-4 · Nit as reported

**Scope** · [Slice 1, Zf columns and reflection](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet).

**Discrepancy and rationale** · The [current test](../../../../zdf/test/ZdfTableTest.cc#L36)
expects an empty column when supplied backing has no owner.

**AI suggestion** · PROPOSE FIX · Approved and applied.

**Applied edit** · Specify subprocess abort tests for a missing owner,
length greater than capacity and a null pointer with nonzero capacity.
Keep the separate retention overflow case and valid empty construction.

## 11. Normalize signed temporal values on import

**Reviewer** · style-2-5 · Nit as reported

**Scope** · [Arrow conversions](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
and [Parquet timestamp decoding](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range).

**Discrepancy and rationale** · The two representations of −1 ns left
the expected imported fields and accepted native inputs unclear.

**AI suggestion** · PROPOSE FIX · Revised and applied per author direction.

**Decision and applied edit** · Normalize valid external durations and
timestamps during import. Preserve the signed total and represent −1 ns
as `(-1, 999999999)`. Reuse the [Arrow remainder adjustment](../../../../zdf_arrow/src/ZdfArrowConvert.cc#L180)
and [Parquet's existing constructor conversion](../../../../zu/src/ZuDateTime.hh#L390).
On export, accept both native duration representations through
`ZuTime::nanosecs()`. Require a normalized native instant. Test the
imported fields and the signed totals separately.

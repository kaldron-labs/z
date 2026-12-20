# Goldfish Annotated Review Report

Status: resolved

**Round 4 · All 20 findings resolved.** The author approved 15 fixes
as proposed or revised. Findings 10, 11 and 15 were contested or
previously settled. Finding 9 superseded findings 16 and 17.
No findings were escalated, declined or left open. The approved
behavior determines test coverage. Legacy tests may be replaced or deleted.

**Target** · [Detailed Implementation Plan](../plan.md#detailed-implementation-plan),
lines 679–1460 of the [verified revision](inputs.md). Lines 1–678 provided
context. All 56 text inputs matched their preflight digests. No attachments
were supplied. The reviewers used fresh contexts, read the full plan and
consulted all 55 context files, using relevant sections for large files.

| Reviewer | Standard | Status | Observations |
| --- | --- | --- | ---: |
| Implementation readiness | EGM Implementation Readiness Standard | Completed | 13 |
| Codebase details | EGM Implementation Readiness Standard | Completed | 13 |
| Style | EGM style criteria for clarity, precision and evidence | Completed | 8 |

All three reviewers completed on the first attempt. The 34 observations
below retain their original IDs and severity. A group takes the highest
reported severity. The proposed edits are for the plan only. No builds or
runtime tests were run for this review.

The author concluded the review on 2026-12-20 after Round 4. The loop
ended before two consecutive clean rounds. Round 4 raised blockers and
major findings, all resolved during the review. No fifth round ran.

[Previous decisions](../round_3/goldfish_review_report.md) stand unless
superseded below. Finding 2 revises the default Parquet load position,
finding 9 revises batch schema ownership and finding 14 revises Parquet
error reporting.

## Blockers

### 1. Select the adjustment mode when acquiring a writer

**readiness-4-1** · **codebase-4-2** · **style-4-1** (Major) ·
[Slice 1, lines 1006–1009 and 1022–1068](../plan.md#zdf-positional-writes-and-load-migration)

**Finding** · The UInt128 and timestamp tests require two modes. Neither
[writer acquisition](../../../../zdf_db/src/ZdfDBTable.hh#L155) nor
[WriteSeries](../../../../zdf/src/ZdfTypes.hh#L81) selects one. The loader
has [no such option](../../../../zdf_pq/src/ZdfPq.hh#L48). The frame
[identifies a primary timestamp](../../../../zdf_db/src/ZdfDBTable.cc#L179) but
the plan leaves requiredness of other timestamps implicit.

**Decision** · Revised, applied to the [plan](../plan.md#zdf-range-writes)
and closed. Rename `ExportMode` to `ConvMode`. Each `WriteSeries` has
its own `mode`, defaulting to `ConvMode::Clamp`. Check it at acquisition
and bind it for appends and typed inserts. Parquet load maps modes by
original footer slot and save binds them in output order. The primary
timestamp is required. Other timestamps are required unless the destination
field or type carries `Optional`. [Slice 1](../plan.md#zdf-positional-writes-and-load-migration)
covers defaults, mixed modes, invalid bindings, reordering and timestamp
requiredness.

### 2. Distinguish a new Parquet append from a retry

**readiness-4-2** · **codebase-4-1** ·
[Slice 4, lines 1272–1283 and 1369–1383](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · The [mixed fixture](../../../../zdf_pq/itest/zdfpqpersistencetest.cc#L645)
loads four base rows and five different late rows into the same keys in
two calls. In the reviewed plan both calls started at zero. The second call would skip
positions already occupied by different observations. A bad timestamp
could also fall in the skipped prefix. The [test helper](../../../../zdf_pq/itest/zdfpqpersistencetest.cc#L427)
equates output rows with new mutations.

**Decision** · Revised, applied to the [plan](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
and closed. `LoadOptions::positions` accepts frame keys and starting
offsets. Each omitted key defaults to its frame's `count()`. Resolve the
start once per key. The application retains the original positions for
retries and controls coordination. The loader keeps no import history.
This supersedes [Round 2 finding 2](../round_2/goldfish_review_report.md#2-start-every-parquet-load-at-zero).
Keep both files and their different field orders. The second load starts
at 2 for each key. Expect six AAPL and three MSFT rows. Test retries
separately at zero and nonzero positions, distinguishing `outRows` from
new mutations. Cover both explicit and omitted keys in one load.

### 3. Settle an abandoned block save exactly once

**readiness-4-3** · **codebase-4-3** · **style-4-2** (Major) ·
[Slice 3, lines 1170–1177 and 1196–1210](../plan.md#3-append-ranges-by-position)

**Finding** · [Store::close](../../../../zdf_db/src/ZdfDBStore.cc#L244)
invalidates a generation. The [save callback](../../../../zdf_db/src/ZdfDBColumn.hh#L1861)
releases a pin and decrements the count that [stop waits for](../../../../zdf_db/src/ZdfDBColumn.hh#L1909).
Zdb can [drop the continuation after admission](../../../../zdb/src/ZdbSaga.cc#L625).
[Abandoned compensation](../../../../zdb/src/ZdbSaga.cc#L441) also skips
the terminal callback while the DB can stay active. Waiting only for a
DB-down notification misses this case.

**Decision** · Revised, applied to [slice 3](../plan.md#3-append-ranges-by-position)
and closed. The move-only Zdf terminal callback owns the pending save
directly. Invocation only records the result, which defaults to failure.
The owner's destructor always handles cleanup on the series shard. Verify
one cleanup for success, failure and disposal without invocation, including
rejection, deactivation and abandoned compensation. A move transfers
ownership and the recorded result. The moved-from destructor does nothing.
Keep [Zdb's existing contract](../../../../zdb/README.md#submission-and-terminal-outcome)
and journal recovery unchanged.

## Major findings

### 4. Specify saga registration, table access and identifiers

**readiness-4-4** · **codebase-4-5** ·
[Slice 3, lines 1162–1175](../plan.md#3-append-ranges-by-position)

**Finding** · [Registration](../../../../zdb/src/ZdbSaga.cc#L470)
can run once. The [store](../../../../zdf_db/src/ZdfDBStore.cc#L113) currently
owns the typed tables. A [decoded saga](../../../../zdb/src/ZdbSaga.hh#L568)
has no live store capture, and the phase lookup is private.

**Decision** · Revised, applied to [slice 3](../plan.md#3-append-ranges-by-position)
and closed. Change the first parameter of `Store::init` to `ZdbSagaDB *` and add
`static void Store::addSagas(Zdb_::SagaDefs &)`.
After registering tables, the caller appends the Zdf definitions to its
application list and calls `db->sagas(ZuMv(defs))` once before start.
Use the saga DB's `final()` on teardown. Test one application definition
alongside all Zdf definitions.

Use the four [header table IDs](../../../../zdf_db/src/ZdfDBStore.cc#L127)
`zdf.blk_int`, `zdf.blk_decimal`, `zdf.blk_float` and `zdf.blk_bytes`
with suffix `.insert` or `.update` as the eight type IDs. Each executes
the named operation on its header then on `zdf.blk_data`.

Expose [`AnySaga::phaseTable`](../../../../zdb/src/ZdbSaga.hh#L266) as a
protected, exported accessor. Live and recovered Zdf sagas use the same
cached bindings. Zdf allocates IDs by incrementing one atomic counter
shared across series shards. Header compensation raises the counter to
at least the restored ID so a retained intent cannot collide with a new
save after restart. Keep the [submission API](../../../../zdb/src/Zdb.hh#L2772)
and positional replay rules unchanged.

### 5. Bound the queue of rolled blocks

**readiness-4-5** · [Slice 3, lines 1171–1175 and 1199–1203](../plan.md#3-append-ranges-by-position)

**Finding** · The reviewed plan held rolled blocks in Zdf until the
previous saga completed. That queue could grow over many turns.

**Decision** · Revised, applied to [slice 3](../plan.md#3-append-ranges-by-position)
and closed. Restore the December 9 block access pattern (`4af6577dc`).
Submit rolled blocks directly to Zdb. Restore `Blk::blkData` and clear
the cached reference on eviction. Delete `m_pendingSaves`, `m_afterSaves`,
`m_pendingRows` and the pending-row hash. Drop the proposed queue and cap.

At rollover, call `saveBlk()` then `pushBlk()`. On stop, finish the
encoder and save the tail. Restore `savedBlk()` completion for a stopping
writer. [Zdb drains its callbacks](../../../../zdb/src/Zdb.cc#L865) and
[streams backend writes](../../../../zdb/src/Zdb.cc#L2256).

### 6. Make crash fixtures observe the persisted state

**readiness-4-12** · **codebase-4-4** ·
[Slice 3, lines 1205–1217](../plan.md#3-append-ranges-by-position)
and [slice 4, lines 1379–1383](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · [Local commit](../../../../zdb/README.md#submission-and-terminal-outcome)
does not acknowledge a backing-store write. Existing
[hooks](../../../../zdf_db/src/ZdfDBColumn.hh#L1889) run before the mutations.
The terminal callback follows cleanup. Killing a process at either
callback cannot select all three journal states reliably.

**Decision** · Closed by deleting the proposed saga crash test.
Zdb owns saga recovery coverage. [Slice 3](../plan.md#3-append-ranges-by-position)
tests Zdf writer behavior and positional replay from complete blocks.
[Slice 4](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
tests retry from an existing prefix. Neither fixture needs a forced
process exit, journal inspection or additional SQLite linkage.

### 7. List the store callers and run each changed suite at its checkpoint

**readiness-4-13** · **codebase-4-6** · **codebase-4-13** ·
[Slice 2, lines 1122 and 1142–1150](../plan.md#2-decode-dataframe-ranges-into-their-final-types),
[slice 3, lines 1163–1167](../plan.md#3-append-ranges-by-position)
and [slice 5, lines 1441–1446](../plan.md#5-verify-interchange-and-cost)

**Finding** · “Zdf and ZdfPq test and integration fixtures” omits exact
paths and the new Arrow frame test. The [module selectors](../../../../docs/build.md#build-system)
do not imply dependency test suites. Slice 2 changes the Arrow test
but runs only Zdf.

**Decision** · Accepted, applied and closed. Slice 1 creates
`zdf_arrow/test/ZdfArrowFrameTest.cc`. [Slice 3](../plan.md#3-append-ranges-by-position)
lists it alongside all eleven existing store callers.

* `zdf/example/zdfexample.hh` and `packaging/tests/storage/df.cc`
* `zdf/test/ZdfFloatTest.cc`, `zdf/test/ZdfOpenFailureTest.cc`,
  `zdf/test/ZdfSeriesTest.cc`, `zdf/test/ZdfStoreTest.cc`,
  `zdf/test/ZdfTest.cc` and `zdf/test/ZdfWriteSeriesTest.cc`
* `zdf/itest/zdfpersistencetest.cc`, `zdf_pq/test/ZdfPqLoadTest.cc`
  and `zdf_pq/itest/zdfpqpersistencetest.cc`

The [checkpoints](../plan.md#5-verify-interchange-and-cost) include
`zdf_arrow-unit-tests` and CTest label `zdf_arrow-unit` at slices 2 and 3.
Slice 3 also covers the Parquet unit, integration and interop suites,
`zdf-examples` and the packaged `installed-df` test. The final combined
rerun remains in place.

### 8. Deliver completed ranges to live followers

**readiness-4-7** · **codebase-4-8** ·
[Slices 1–3, lines 1006–1011, 1047–1051, 1116–1118 and 1182–1184](../plan.md#zdf-positional-writes-and-load-migration)

**Finding** · The final series determines when a range is ready.
[The existing notification](../../../../zdf_db/src/ZdfDBTable.cc#L829) also carries
a staged tuple and direct payload pins. [FollowCtrl::append](../../../../zdf_db/src/ZdfDBRead.cc#L830)
consumes those values. A column loop has no such tuple to pass.

**Decision** · Revised, applied to the [plan](../plan.md#zdf-range-writes)
and closed. Use [`FollowCtrl::notify()`](../../../../zdf_db/src/ZdfDBRead.cc#L657)
after the last series advances the complete prefix and the writer clears
`m_writing`. Reuse the dispatch traversal and follower pump. Deliver
buffered rows first. Keep the scalar tuple path. Skip covered ranges and
frames without followers. [Slice 3](../plan.md#3-append-ranges-by-position)
checks tuple and batch delivery, adjusted values, labels, bytes, pause,
nested callbacks and partial completion.

### 9. Distinguish compiled metadata from batch object operations

**readiness-4-8** · **codebase-4-9** ·
[Slice 1, lines 798–822 and 896–902](../plan.md#column-metadata-lifetime)

**Finding** · The reviewed draft proposed copying a schema view by value. It also copies
function pointers. [ZfSchema<O>](../../../../zf/src/ZfStruct.hh#L4868)
allocates and destroys `O`. The [compiled fixture](../../../../zdf/test/ZdfTableTest.cc#L33)
reads a `Columns` instance. Applying its getters to a `ZfVBatch` would use
the wrong object layout. Reverting to a borrowed pointer would leave the
same issue.

**Decision** · Revised, applied and closed. The author confirmed the
[distinction between computed access and native spans](../batch_hypothesis.md#performance-constraint).
[`ZfVBatch`](../../../../zdf/src/ZdfTable.hh#L99) keeps only `rows` and
`columns`. Remove the proposed batch factory, schema member, tuple
operations and their tests. Bind physical spans directly by their
`ZfVArrayData` tags. Keep logical fields with the frame, Arrow binding
or Parquet context. This supersedes [Round 1 finding 1](../goldfish_review_report.md#1-build-the-batch-schema-incrementally--blocker)
and [Round 3 finding 13](../round_3/goldfish_review_report.md#13-specify-what-keeps-arrow-schema-descriptors-alive).
[Slice 1](../plan.md#column-metadata-lifetime) checks native ownership,
use of fresh storage and distinct logical types for byte spans.

### 10. Identify the direct dictionary producer's check

**readiness-4-9** · **codebase-4-10** ·
[Slice 1, lines 771–796 and 952–958](../plan.md#native-zf-columns)

**Finding** · [Array::indices](../../../../zdf_arrow/src/ZdfArrow.cc#L296)
currently checks input before publication. [ZfVArray](../../../../zdf/src/ZdfTable.hh#L57)
is directly populated. The plan assigns validation to producers but
does not identify the operation used by the direct-input test.

**Decision** · Closed as contested. Remove the negative test for
directly populated [native columns](../plan.md#native-zf-columns).
The producer supplies valid indices. A test of its own bounds check
would exercise only the fixture. No helper or consumer scan is needed.
Retain negative tests for [external imports](../plan.md#dictionary-indices-across-formats),
where the decoder checks indices before applying native null sentinels.

### 11. State the lifetime of caller-supplied batch headers

**readiness-4-10** ·
[Slice 1, lines 708–719, 1006–1011 and 1022–1045](../plan.md#zdf-positional-writes-and-load-migration)

**Finding** · The reviewer inferred from the raw pointer parameters
that Zdf needed to support stack-allocated batches.

**Decision** · Closed as contested. The author confirmed that the
allocation contract for `ZmObject` and `ZmPolymorph` excludes stack
allocation. [`ZfVBatch`](../../../../zdf/src/ZdfTable.hh#L99) derives
from `ZmObject`. [`ZmRef`](../../../../zm/src/ZmRef.hh#L71) deletes
the object on final release. A raw parameter does not change that
contract. Drop the proposed borrowing restriction and stack allocation
tests. The existing read and write completion rules stand.

### 12. Specify progress fields and which adjustments survive failure

**readiness-4-11** ·
[Slice 1, lines 1007 and 1081–1093](../plan.md#zdf-positional-writes-and-load-migration)
and [slice 4, lines 1321–1335](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · The reviewed plan already removed retry and recovery.
The [Parquet loader](../../../../zdf_pq/src/ZdfPq.cc#L557) also uses
`retryOffset` to decide whether to publish conversion outcomes for one
additional source row and `layout` to name the failing field.

**Decision on retry state** · Applied in [slice 1](../plan.md#zdf-positional-writes-and-load-migration).
Remove `retryOffset`, `retryable`, `rank`, `preRows`, `partial`, `key`,
`version` and `layout` from [`DFWriteContext`](../../../../zdf/src/ZdfTypes.hh#L123).
Keep `series` and the inherited I/O results. Use the loader's own bindings
for field names. The [progress rules](../plan.md#zdf-range-writes)
already specify the destination range, series ends and known failure
coordinates. Removing recovery state requires no new retry protocol.

**Decision on conversion totals** · Approved, applied and closed.
Remove the [extra row accounting](../../../../zdf_pq/src/ZdfPq.cc#L566).
On writer failure the [loader](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
publishes decode outcomes for exactly `outRows` rows and adds the
writer's actual per-value adjustments once. Finding 14 covers decode
and routing failures separately.

### 13. Give each dictionary version a definite lifetime

**codebase-4-11** · **style-4-3** ·
[Slice 1, lines 833–834, 866–873, 928–930 and 952–994](../plan.md#arrow-native-batches-and-borrowed-views)

**Finding** · The [reader](../../../../zdf_arrow/src/ZdfArrowDictionary.cc#L70)
replaces its current version. The [writer](../../../../zdf_arrow/src/ZdfArrowStream.cc#L322)
compares subsequent updates against retained labels. A column owner
can back the descriptors while the label bytes are borrowed. Reusing
those bytes at completion can change the writer's comparison baseline.

**Decision** · Revised, applied to [slice 1](../plan.md#arrow-dictionary-updates)
and closed. The Arrow IPC writer tracks the last emitted count for each dictionary
ID. Existing indices remain stable between resets. Emit only the new
suffix on growth. A producer explicitly requests whole-dictionary
replacement in a stream. Reject file resets and shrinkage without a
reset. Remove writer-side label retention and prefix comparisons.
Readers apply incoming bases and deltas. Retained batches and owned
slices keep immutable versions alive through `ZmRef`.
[Zdf writes](../plan.md#dictionary-indices-across-formats) never reset
a stored dictionary. They resolve incoming labels against the existing
Zdf dictionary and preserve all previously assigned codes.

### 14. Choose the earliest Parquet error across decoding and routing

**codebase-4-12** ·
[Slice 4, lines 1230 and 1321–1335](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · [decodeFailure](../../../../zdf_pq/src/ZdfPq.cc#L244)
handles a partial row outside normal routing. [Constant comparison](../../../../zdf_pq/src/ZdfPq.cc#L331)
uses mapped order and [pump](../../../../zdf_pq/src/ZdfPq.cc#L499)
currently consumes the whole mismatch row. A later decode error can mask
an earlier bad ID or constant, or an adjustment can be counted past
the actual error.

**Decision** · Revised, applied to [slice 4](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
and closed. Stop at the first error encountered during normal decoding,
routing or constant comparison. Report known source coordinates and
retain completed rows and their conversion counts. Never submit a
partial row. Remove the search for an earlier error and the associated
tests. This supersedes [Round 1 finding 13](../goldfish_review_report.md#13-discard-speculative-outcomes--major).
[Finding 12](#12-specify-progress-fields-and-which-adjustments-survive-failure)
covers writer failures separately.

### 15. Complete-frame visibility during an ordinary append

**readiness-4-6** · **codebase-4-7** ·
[Slice 1, lines 1006–1012 and 1081–1097](../plan.md#zdf-positional-writes-and-load-migration)
and [slice 2, lines 1116–1118](../plan.md#2-decode-dataframe-ranges-into-their-final-types)

**Finding** · Existing [count](../../../../zdf_db/src/ZdfDBTable.hh#L113),
[lookup](../../../../zdf_db/src/ZdfDBRead.cc#L141) and [projected reads](../../../../zdf_db/src/ZdfDBRead.cc#L407)
can observe a leading series before the final one advances.

**CONTEST · Settled** · This is the same scope and issue as
[Round 3 item 5](../round_3/goldfish_review_report.md#5-frame-visibility-during-a-dataframe-write).
The [frame delivery rule](../plan.md#zdf-range-writes) at lines 443–455
already bounds ordinary visibility by the final series in write order
and guards unequal replay tails. The implementation must observe that
bound for frame access. No synchronization with individual series writers
is required. Item 8 addresses the separate question of how followers obtain
values. No edit or reopened decision here.

## Nits

### 16. Separate return-value tests from assertion tests

**style-4-4** · [Slice 1, lines 704 and 737–742](../plan.md#native-zf-columns)

**Finding** · The file table groups foreign types with subprocess abort
cases. The registration contract returns null and leaves the field count
unchanged.

**Decision** · Closed as superseded by finding 9. Removing the proposed
registration API also removed its foreign-type test. The file table
lists the four abort cases.

### 17. Consolidate the opening-lifetime tests

**style-4-5** · [Slice 1, lines 896–902 and 986–990](../plan.md#arrow-native-batches-and-borrowed-views)

**Finding** · Both passages test release of the opening batch and metadata.

**Decision** · Closed as superseded by finding 9. The factory and
compiled-schema cases are gone. One passage covers layout release,
metadata overwrite, schema-only output, fresh storage and footer readback.

### 18. Correct two writer references and the counter assertion

**style-4-6** · [Slice 1, lines 1037–1039 and 1053–1059](../plan.md#zdf-positional-writes-and-load-migration)

**Finding** · The reacquisition link selects an unrelated test. The
UInt128 branch returns a conversion error. Row counters advance on success.

**Decision** · Applied and closed. The plan links to [writer reacquisition](../../../../zdf_db/test/ZdfWriteColumnTest.cc#L688),
describes the [UInt128 conversion error](../../../../zdf_db/src/ZdfDBTable.cc#L288)
and limits the zero-count assertion to the other adjustment counters.

### 19. State only the direct Parquet lookup rule in slice 4

**style-4-7** · [Slice 4, lines 1251–1257](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · The conditional typed-span sentence suggests a second
materialization path in a step that requires [direct lookup](../../../../zdf_pq/src/ZdfPqRead.cc#L976).

**Decision** · Applied and closed. Slice 4 describes direct dictionary
lookup and covers index 255. The [cross-format rule](../plan.md#dictionary-indices-across-formats)
still applies wherever a typed index span is materialized.

### 20. Retarget the Parquet source references

**style-4-8** · [Slice 4, lines 1245–1246, 1258, 1312–1315 and 1337–1352](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · Several links point to closing braces or neighboring code.

**Decision** · Applied and closed. The links now target [schema setup](../../../../zdf_pq/src/ZdfPqWrite.cc#L452),
[physical spans](../../../../zdf_pq/src/ZdfPqWrite.cc#L460),
[index packing](../../../../zdf_pq/src/ZdfPqWrite.cc#L715),
[page bound](../../../../zdf_pq/src/ZdfPqWrite.cc#L750),
[prepare bound](../../../../zdf_pq/src/ZdfPqWrite.cc#L602)
and [open](../../../../zdf_pq/src/ZdfPqWrite.cc#L506). The capacity link now points to
[ReadBatch::Size](../../../../zdf_db/src/ZdfDBRead.hh#L96).

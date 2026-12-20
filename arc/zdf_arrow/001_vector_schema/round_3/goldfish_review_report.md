# Round 3 · Implementation readiness and proposed edits

**Status** · Resolved. All 16 findings are closed.
This round did not meet the clean-round criterion.

**Decisions** · Findings 1–4 and 6–15 are applied and closed. Finding 5
repeats a settled decision. The exclusion of data migration and backward
compatibility supersedes finding 16.

**Target** · [Detailed Implementation Plan](../plan.md#detailed-implementation-plan),
lines 560–1141 of the [verified revision](inputs.md). Lines 1–559
provided design context. The three reviewers worked in fresh contexts.
All reported reading their personas, the full plan, the applicable
standard and all 45 context files. No reviewer failed or needed a retry.

| Reviewer | Status | Rubric | Observations |
| --- | --- | --- | ---: |
| Implementation readiness | Completed | EGM implementation readiness | 10 |
| Codebase details | Completed | EGM implementation readiness | 9 |
| Style | Completed | Clarity and precision | 5 |

The 24 observations are grouped into 16 items. Each ID gives the
reviewer, round and observation number. The headings use the highest
severity reported for each group. Lower ratings are identified beside
their IDs. Each proposed edit refers to the cited section. The decisions
from [Round 1](../goldfish_review_report.md) and [Round 2](../round_2/goldfish_review_report.md)
remain in force. This review covers the plan and source. No product
builds or runtime tests were run.

## 🔴 Blockers

### 1. State what must be true before replay

**codebase-3-1** · [Slice 3, lines 936–959](../plan.md#3-append-ranges-by-position)
and [slice 4, lines 1006–1010 and 1065–1068](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · The fixtures assume complete blocks. In this checkout
[saveHeader](../../../../zdf_db/src/ZdfDBColumn.hh#L1430) commits a header row,
then [saveBlk](../../../../zdf_db/src/ZdfDBColumn.hh#L1879) submits the payload
to a [different table](../../../../zdf_db/README.md#storage-and-caching). The payload
[has its own commit](../../../../zdf_db/src/ZdfDBColumn.hh#L1863). A guarantee
for one Zdb operation cannot by itself establish that both rows persisted
together. [Reopen](../../../../zdf_db/src/ZdfDBColumn.hh#L955) gets counts from
headers. [Missing data](../../../../zdf_db/src/ZdfDBColumn.hh#L1030) or a
[bad tail](../../../../zdf_db/src/ZdfDBColumn.hh#L1525) can fail writer preparation.

**PROPOSE FIX** · Revised, approved and closed. The author chose a
[one-shot block saga](../plan.md#block-save-recovery) over requiring
manual reconstruction of an incomplete block. Submit the header and
terminal payload operations through `ZdbSagaDB` with [deadline
`ZuTime{0}`](../../../../zdb/README.md#submission-and-terminal-outcome). Journal the block key and
the old header for updates. Keep the payload in the live context.
[Zdb recovery](../../../../zdb/src/Zdb.cc#L715) compensates a lone
header and retains a completed pair, even before journal cleanup.

**Applied edit** · [Slice 3](../plan.md#3-append-ranges-by-position)
covers registration, per-series save order, live failure and interruption
of both new and resumed blocks. [Slice 4](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
checks compensation before Parquet replay. Multi-block insert recovery
remains outside the positional append guarantee.

### 2. Complete the writer migration before removing the old API

**readiness-3-1** · **codebase-3-3** (Major) ·
[Slice 1, lines 570–574 and 820–882](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
and [slice 3, lines 927–944](../plan.md#3-append-ranges-by-position)

**Finding** · The first slice removes the old write path while “remaining
fixed-width encoders” are deferred. The [existing fixture](../../../../zdf_db/test/ZdfWriteColumnTest.cc#L100)
already combines time, integer and Boolean fields. [Parquet routing](../../../../zdf_pq/src/ZdfPq.cc#L126)
requires an indexed time field. The checkpoint from [Round 2 item 4](../round_2/goldfish_review_report.md#4-make-the-first-migration-checkpoint-executable)
still lacks an explicit path for those types.

**PROPOSE FIX** · Approved, applied and closed. This changes the order
of implementation and moves callers to the native API. Stored data is
outside the change. Keep doubles as the first example within slice 1.
Before its checkpoint, implement bound range writes for Boolean, signed
and unsigned integers through 128 bits within Zdf's limits, float,
decimal, duration and timestamp series. Migrate existing symbol, string
and byte inputs through the native batch binding while retaining their
current storage operations. Replace the [untyped rank overload](../../../../zdf_db/src/ZdfDBTable.hh#L446)
with `bool insertAt(Offset rank, const ZfVBatch *batch, Offset row, DoneFn done)`.
Keep the existing scalar overload. Move the writer file changes from
slice 3 into slice 1. Slice 3 adds the block sagas from finding 1 and
instruments and tests mixed ranges, rollover, delayed errors and restart.
No temporary row fallback.

### 3. Locate a late row before any series appends past it

**readiness-3-2** · **codebase-3-4** (Major) ·
[Slice 1, lines 839–862](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
and [slice 4, lines 1000–1010 and 1055–1063](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · The [earlier decision](../round_2/goldfish_review_report.md#1-advance-the-append-position-after-a-late-insert)
assigns ordering to Zdf and counts accepted rows. It does not say where
to stop the column loops. For timestamps `[10, 5, 20]` with time last in
frame order, another column could already have appended all three values
before the [late-row lookup](../../../../zdf_db/src/ZdfDBTable.cc#L1437) starts.

**PROPOSE FIX** · Approved as a clarification, applied and closed.
[Zdf range writes](../plan.md#zdf-range-writes) now explicitly preserve
the [existing mixed submission algorithm](../../../zdf/020_write_series/plan.md#process-a-mixed-submission-in-source-order).
Process the primary timestamp first on every write. Without one, lead
with the first indexed series. Keep the rest in declaration order.
Compare the adjusted timestamp with the tail during conversion. No
separate validation or ordering scan is allowed. Every column stops
before the same late row. For `[10, 5, 20]`, append
`10`, finish inserting `5`, then append `20`. Parquet counting and
positional replay remain unchanged.

### 4. Preserve exact Parquet adjustments on a failed save

**codebase-3-2** · **readiness-3-7** (Major) · **style-3-2** (Major) ·
[Slice 4, lines 1043–1053 and 1070–1073](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · “Use the existing per-cell outcomes” describes
[load](../../../../zdf_pq/src/ZdfPq.cc#L528). [Save](../../../../zdf_pq/src/ZdfPqWrite.cc#L514)
adds each column's adjustment immediately in row order. With column loops,
an adjustment at row 7 could be counted before another field fails at
row 2. A single column total cannot remove that adjustment selectively.

**PROPOSE FIX** · Revised, applied and closed. The example assumes a
failure inside valid series data. [Zdf validates stored values](../../../../zdf_db/src/ZdfDBColumn.hh#L1713).
Check constants and required timestamp coverage once at setup. Export
range adjustments succeed under `Clamp` or `Null`. Withdraw the mask
and the hypothetical row 2 failure test.

**Applied edit** · [Slice 4](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)
counts rows and adjustments after all columns finish each range, before
flushing a page. Keep per-cell outcomes for load only. Write directly
to the destination and remove temporary output, rename and `FailPublish`.
A page or I/O failure reports completed progress and may leave an
incomplete file. This revises [Round 1 item 14](../goldfish_review_report.md#14-allow-a-short-final-page--nit).

### 5. Frame visibility during a dataframe write

**readiness-3-3** · **codebase-3-6** (Major) ·
[Slice 1, lines 827–828 and 853–869](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
and [slice 3, lines 933–944](../plan.md#3-append-ranges-by-position)

**Finding** · [Count](../../../../zdf_db/src/ZdfDBTable.hh#L110) uses series zero.
Existing [typed reads](../../../../zdf_db/src/ZdfDBRead.cc#L408) use selected
ends and [followers](../../../../zdf_db/src/ZdfDBRead.cc#L709) include the last
series. Reviewers again asked how early projections avoid partial rows.

**CONTEST · Settled** · [Round 2 item 5](../round_2/goldfish_review_report.md#5-limit-frame-publication-requirements-to-dataframe-writes)
covers the same paths and question. The [frame delivery rule](../plan.md#zdf-range-writes)
already bounds ordinary visibility by the final series and guards
unequal replay tails. New [batch reads](../plan.md#zdf-range-reads)
use the whole frame. The implementation must honor that boundary for
existing frame access paths. No new synchronization, design decision
or proposed edit. Excluded from the open count.

## 🟡 Major findings

### 6. Retire insert retries separately

**style-3-1** · [Slice 1, lines 850–855](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Finding** · “Migrate callers” can include [retry after insertAt](../../../../zdf_db/test/ZdfWriteColumnTest.cc#L211)
and its [reacquisition fixture](../../../../zdf_db/test/ZdfWriteColumnTest.cc#L614).
The [restart rule](../plan.md#zdf-range-writes) already excludes those operations.

**PROPOSE FIX** · Approved, applied and closed. Slice 1 limits positional
replay to known appends. Delete the insert retry and reacquisition cases when switching
to the typed `insertAt`. Keep the invalid rank and ordering tests and
verify zero mutation. Keep the rank-zero interruption test. The
[block saga](../plan.md#block-save-recovery) cannot undo an insert
across multiple blocks or series. The caller still withholds replay after
an interrupted insert or an unknown operation.

### 7. Separate the failing input row from the complete prefix

**readiness-3-4** · **codebase-3-5** · [Slice 1, lines 825–832 and 857–867](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet),
[slice 3, lines 935–952](../plan.md#3-append-ranges-by-position)
and [slice 4, lines 1000–1004 and 1043–1050](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · The original example assumed a series could fail on
the sixth value because it exceeded the storage range.
[Import::accepted](../../../../zdf_pq/src/ZdfPq.cc#L557) currently advances
by `outRows` and associates the issue with that cursor. The
[cumulative counters](../../../../zdf_db/README.md#completion-and-retry)
also need a rule for covered positions.

**Decision applied** · Withdraw the sixth-value failure example.
The [batch writer](../plan.md#zdf-range-writes) adjusts a present
`UInt128Vec` value of 2^127 inline, increments `clamped` or `nulled` once and
continues. Required timestamps clamp to the nearer epoch endpoint in
both modes. Optional timestamps follow the selected policy. Count each
adjustment once. Preserve optional nulls and reject missing required
timestamps.

**PROPOSE FIX** · Approved, applied and closed. Keep the requested range and per-series ends.
Report a source position only when the operation identifies it.
Use `outRows` for complete progress. Remove the retry snapshot.

A delayed block save can fail after the source was released. Report
the known series and block without attributing the error to the current
input or [last submission](../../../../zdf_pq/src/ZdfPq.cc#L600).
Use the [existing unknown coordinates](../../../../zdf_pq/src/ZdfPq.hh#L33)
when necessary. Retain no batch or retry snapshot for diagnostics.

Count each position requiring a mutation once at first dispatch in
`rowsSubmitted()`. Advance `rowsCompleted()` for those positions when
complete and locally settled. Fully covered replay advances `outRows`
but neither cumulative counter. Preserve one error callback on the
first failure, one completion for an admitted input after release,
and observation of delayed save failure at stop without a second input
completion. Test a fully covered request, a late insert counted once
and failure after release.

### 8. Define the native dictionary boundary and Arrow index width

**readiness-3-5** · [Slice 1, lines 648–663, 701–724 and 770–790](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Finding** · The plan already assigns validation to the producer.
[Native indexes](../../../../zdf/src/ZdfTable.hh#L32) reserve a type-specific
null value, while [Arrow imports](../../../../zdf_arrow/src/ZdfArrowConvert.cc#L287)
use validity bits and normalize to signed Int32. The plan leaves the
output width and sentinel translation implicit when a producer supplies
a different width.

**Decision** · Revised, applied to the plan and closed. Delete forced
Int32 normalization. [Match dictionary index types](../plan.md#dictionary-indices-across-formats)
across all external formats. Arrow retains width and signedness in both
directions. Parquet uses the packed width of each dictionary data page.
Never clamp indices. Check source validity and dictionary bounds first.
A valid external index matching the native null sentinel becomes null.
Increment `Zdf::SeriesIOContext::nulled` once per occurrence. Source nulls add nothing.
Test all Arrow integer widths, sentinel collisions, nulls, slices and
Parquet's 8- to 9-bit boundary. Keep producer validation and the
empty-dictionary rule unchanged.

### 9. Keep wide Parquet save values until export policy runs

**readiness-3-6** · **codebase-3-7** ·
[Slice 4, lines 973, 987–990, 1027–1032 and 1055–1060](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

**Finding** · [Save setup](../../../../zdf_pq/src/ZdfPqWrite.cc#L448)
currently reads physical series values. Converting early to a declared
Int32 could reject `INT32_MAX + 1` before [Clamp or Null](../../../../zdf_pq/src/ZdfPqWrite.cc#L226)
runs. The [LIMIT fixture](../../../../zdf_pq/itest/zdfpqpersistencetest.cc#L248)
expects [1,027 adjustments in each mode](../../../../zdf_pq/itest/zdfpqpersistencetest.cc#L598).

**Decision** · Approved, applied to the plan and closed. Bind the exporter's native batch to the matching
physical spans in frame order. Keep integers as `int128_t`, decimal values and
epoch-relative timestamp offsets as `ZuDecimal`, and floats as doubles.
Bind the declared field, epoch and policy once per column. Apply
`Clamp` or `Null` before narrowing, including for repeated constants.
Reuse [32-row capacity](../../../../zdf_pq/src/ZdfPqWrite.cc#L415).
Reset lengths for each fill and encode only the returned rows.
No second conversion buffer or new public read mode is needed.
Verify LIMIT in both modes and check a short last fill. A successful
adjustment counts as an encoded value under finding 4.

### 10. Bind the scaled writer at block entry

**readiness-3-8** · [Slice 3, lines 931–937](../plan.md#3-append-ranges-by-position)

**Finding** · The plan assigns decoder changes to `ZdfScale.hh` but
[ScaledEncoder::write](../../../../zdf_db/src/ZdfDBScale.hh#L189) and
`writeTime` still select the working mode per value. This conflicts
with the [block-entry rule](../plan.md#select-once-operate-on-a-span).

**PROPOSE FIX** · Approved, applied and closed. [Slice 1](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)
includes `zdf/src/ZdfScale.hh` in the writer work approved in item 2.
On a new Auto block use the first value
and the existing null or price-quotient rule to choose Price or Raw.
Consume that value once. Enter the raw, price or nanosecond loop for
the remainder. Preserve per-value representability checks and the direct
timestamp offset path. Use the [decoded scale](../../../../zdf_db/src/ZdfDBScale.hh#L161)
on resume. Choose again on rollover. In slice 3 count mode choices
per block independently of calls and values.

### 11. Keep original Arrow names separate from generated field IDs

**readiness-3-9** · [Slice 1, lines 615–631, 718–720 and 740–757](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Finding** · [lookupName](../../../../zf/src/ZfStruct.hh#L4744) can
choose the first match or fall back to an internal ID. Unique generated
IDs alone cannot enforce the [name-mapping rule](../plan.md#one-native-representation-for-owned-columns).

**Decision** · Closed. [Round 4 finding 9](../round_4/goldfish_review_report.md#9-distinguish-compiled-metadata-from-batch-object-operations)
removes generated tuple field IDs from native batches. Preserve the original
names by ordinal. Test an empty name, duplicate `price` names and a unique
name. Require exactly one match when mapping by external name.

### 12. Report calendar overflow before a present instant becomes null

**readiness-3-10** · **codebase-3-9** ·
[Slice 1, lines 759–768 and 792–796](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Finding** · [Wire conversion](../../../../zdf_arrow/src/ZdfArrowConvert.cc#L168)
can produce valid seconds beyond the day range of
[ZuDateTime::init](../../../../zu/src/ZuDateTime.hh#L1229). It can
return a null instant for a present value. Negative remainder
normalization addresses a different case.

**Decision** · Approved, applied to the plan and closed. In the existing
conversion, check wire validity first.
If a present date or timestamp produces a [null instant](../../../../zu/src/ZuDateTime.hh#L1147),
report a row-specific conversion overflow before either
callback receives the batch. Preserve wire nulls. Test Date32 at
`INT32_MAX`, extreme seconds, the reserved day and its adjacent valid
day in both modes. Reuse the calendar conversion and its null result
without repeating Julian day arithmetic. Keep export range checks separate.

### 13. Specify what keeps Arrow schema descriptors alive

**codebase-3-8** · [Slice 1, lines 718–729](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

**Finding** · The reviewed binding assumed every schema owned dynamic
storage. [Compiled schemas](../../../../zf/src/ZfStruct.hh#L4695) use
static fields. [Tuple registration](../../../../zf/src/ZfTuple.cc#L234)
also permits type pointers owned elsewhere.

**Decision** · Closed and superseded by [Round 4 finding 9](../round_4/goldfish_review_report.md#9-distinguish-compiled-metadata-from-batch-object-operations).
The [Arrow binding](../plan.md#column-metadata-lifetime) owns its field
information and copies names and metadata bytes at open. Native batches
hold rows and column references only. Tuple registration and schema
ownership stay independent of native batch lifetime. Test native values
after reader close and writer completion after the opening inputs are released.

## 🟢 Nits

### 14. Give each delayed read case one expected outcome

**style-3-3** · [Slice 2, lines 916–921](../plan.md#2-decode-dataframe-ranges-into-their-final-types)

**Finding** · “Aligned results or zero publication” lets either result
pass a test for any fault. [Edit restart](../../../../zdf_db/src/ZdfDBRead.cc#L309)
and [short-fill failure](../../../../zdf_db/src/ZdfDBRead.cc#L347) have
different outcomes.

**PROPOSE FIX** · Approved, applied and closed. After a successful intervening insert require a
restarted aligned read. Require an error and zero publication for an
unexpected short fill, decoder failure or cancellation. Check one
completion and release of all reservations in each case.

### 15. Use the active build settings at the milestone

**style-3-4** · [Slice 5, lines 1108–1114](../plan.md#5-verify-interchange-compatibility-and-cost)

**Finding** · The local cache currently matches the text, but
[role selectors replace the profile selection](../../../../docs/build.md#build-system)
and may change before implementation.

**PROPOSE FIX** · Approved, applied and closed. Slice 5 records active
profile and role selectors at verification time. Check `Z_DF_TEST` and
enable missing suites with `zconfig.sh`, preserving effective selections.
Restore any changed settings after verification.

### 16. End the rollback step with the rollback action

**style-3-5** · [Slice 5, lines 1133–1139](../plan.md#5-verify-interchange-compatibility-and-cost)

**Finding** · The last sentence repeats the storage constraint in
[lines 565–566](../plan.md#detailed-implementation-plan) and discusses
a network service that no proposed change introduces.

**PROPOSE FIX** · Superseded and closed. The author excluded stored
data migration and backward compatibility. Removed the deployment and
downgrade checklist from slice 5. Same-version recovery and independent
Arrow and Parquet interchange tests remain in scope.

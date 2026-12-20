# Stage 9 · Implementation readiness · Round 2

**All 11 Round 2 findings are closed.** The [resolution record](goldfish_review_report.md) covers nine accepted fixes and two contested findings. The [first review and its decisions](../goldfish_review_report.md) are preserved.

The review covers [Detailed Implementation Plan](../plan.md#detailed-implementation-plan), lines 511–1014, at `b1e102c89` with the local ZfArray.hh comment change. Lines 1–510 provided design context. Each fresh reviewer read the plan and consulted all 42 approved workspace files and the saved [Parquet encoding specification](https://parquet.apache.org/docs/file-format/data-pages/encodings/). This was a document and source review. No product builds or tests ran.

| Reviewer | Status | Rubric | Observations |
| --- | --- | --- | --- |
| Implementation readiness | Completed | EGM implementation readiness | 6 |
| Codebase details | Completed | EGM implementation readiness | 6 |
| Style | Completed | Clarity and precision | 5 |

The report groups 17 observations by action and uses the highest reported severity for each. IDs identify reviewer, round and observation. The style reviewer rated finding 1 major, as did the codebase reviewer for finding 2. Other ratings match the groups below. Line numbers refer to the reviewed revision.

**Atomicity.** As specified in [Zdf range writes](../plan.md#zdf-range-writes), Zdb guarantees atomicity for one operation on one block. Each block write either takes effect in full or leaves the previous state intact. Separate operations on different blocks can have different outcomes. The examples below use only whole blocks. Zdf relies on the reopened series ends and has no durability or partial-block recovery work.

## 🔴 Blockers

### 1. Advance the append position after a late insert

**Closed.** The [approved documentation correction](goldfish_review_report.md) counts every accepted row for the key. Zdf retains responsibility for late inserts. The original observation follows.

**readiness-2-1** · **codebase-2-1** · **style-2-1** · [Slice 4, lines 898–902](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

For one empty key, append timestamp 10, then insert 5. [Inserting at rank](../../../../zdf_db/src/ZdfDBTable.cc#L1437) moves the frame end to 2. The plan counts only “preceding append rows” and submits 20 at position 1. The [overlap rule](../plan.md#zdf-range-writes) treats that position as already present. A successful load can silently lose 20.

Specify how each successful insertion advances the next append position for its key. Mark where a new replayable run begins and keep the insert outside automatic replay. Test `[10, 5, 20]` across a page boundary with another key interleaved. Require `[5, 10, 20]` exactly once, including after restarting the append run following the insert.

### 2. Make the original Parquet load positions available after restart

**Closed in Round 2.** [Round 4 finding 2](../round_4/goldfish_review_report.md#2-distinguish-a-new-parquet-append-from-a-retry) supersedes [the zero-start decision](goldfish_review_report.md#2-start-every-parquet-load-at-zero). A new load appends at the current extent and a retry uses the original positions.

**readiness-2-2** · **codebase-2-4** · [Slice 1, lines 767 and 779–785](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) · [Slice 4, lines 898–902](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

“Keep that base with the import coordinates across processes” leaves the producer and consumer of those coordinates unspecified. [LoadOptions](../../../../zdf_pq/src/ZdfPq.hh#L33) carries one issue with a writer snapshot. [Import::start](../../../../zdf_pq/src/ZdfPq.cc#L51) skips to the failed row and [accepted](../../../../zdf_pq/src/ZdfPq.cc#L557) clears restart state. A [deferred save error](../../../../zdf_pq/src/ZdfPq.cc#L597) records the last submitted coordinates without a writer snapshot. A process can exit before returning an issue. Even with one, resuming at the failure can leave a gap if earlier accepted rows were in a block that Zdb did not persist.

Define how a caller supplies the original destination base for each key and append run together with the source interval and version. Test interleaved keys with nonzero bases. For one key, let Zdb persist a block for one series and fail the block write for another after input release. A new process resubmits the original range. Verify that each series receives only its missing suffix without duplicates or a failed writer's context.

### 3. Distinguish an interrupted insert from an incomplete append

**Closed.** [Replay requires a known append](goldfish_review_report.md#3-limit-positional-replay-to-known-appends). Interrupted inserts and unknown operations require operational intervention.

**codebase-2-2** · [Slice 1, lines 779–785](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) · [Slice 3, lines 838–843](../plan.md#3-append-ranges-by-position)

[Reopening](../../../../zdf_db/src/ZdfDBStore.cc#L1101) marks unequal ends for repair. An [insert across series](../../../../zdf_db/src/ZdfDBTable.cc#L1121) can leave [the same state](../../../../zdf_db/src/ZdfDBTable.cc#L1201). Take one block per series with timestamps `[10, 20]` and values `[A, B]`. Suppose Zdb persists the timestamp block `[5, 10, 20]` and the value block write fails. The value block remains `[A, B]`. Appending the missing value at the tail would align the lengths while pairing the wrong values with the timestamps.

The plan excludes insertions from idempotent replay. Specify how the caller establishes that the interrupted operation was an append and what happens when that precondition is unknown. Test a failed rank-zero insertion followed by reopen. Keep the frame unavailable for ordinary use until the shifted rows are dealt with. This needs no automatic insert recovery or new Zdf durability protocol.

## 🟡 Major findings

### 4. Make the first migration checkpoint executable

**Closed.** [Slice 1 now includes the required behavior and migrations](goldfish_review_report.md#4-make-the-first-migration-checkpoint-executable).

**readiness-2-3** · **style-2-2** · [Slice 1, lines 762–796](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) · [Slice 3, lines 838–863](../plan.md#3-append-ranges-by-position)

Slice 1 removes retry and recovery, allows unequal ends and runs all four unit suites. Slice 3 assigns the per-series writes, terminal failure handling and store changes that make this possible. [Writer validation](../../../../zdf_db/src/ZdfDBTable.cc#L570) currently rejects unequal ends outside a one-row repair. The [Parquet restart test](../../../../zdf_pq/test/ZdfPqLoadTest.cc#L401) uses fields removed in slice 1, yet its file first appears in slice 4.

Put the minimum working positional write, failure and reopen behavior in the same slice as API removal and all dependent test migrations. Identify the additional loop work and fault coverage left for slice 3. Verify the first milestone independently with the old interfaces gone.

### 5. Define which rows a frame can expose while series ends differ

**Closed as contested.** [DFWriter uses the known final series write](goldfish_review_report.md#5-limit-frame-publication-requirements-to-dataframe-writes) to trigger readers. Dataframe readers need no synchronization with independent series writers.

**readiness-2-4** · **codebase-2-3** · [Slice 3, lines 838–855](../plan.md#3-append-ranges-by-position)

[Frame count](../../../../zdf_db/src/ZdfDBTable.hh#L110) follows series zero. [ReadJoin](../../../../zdf_db/src/ZdfDBRead.cc#L275) rejects frames flagged for repair, then [bounds a fill](../../../../zdf_db/src/ZdfDBRead.cc#L408) by selected series. [Series notifications](../../../../zdf_db/src/ZdfDBColumn.hh#L1744) can run inside a turn. [Followers](../../../../zdf_db/src/ZdfDBRead.cc#L709) use the last series as evidence of row completion. [Frame notification](../../../../zdf_db/src/ZdfDBTable.cc#L823) currently depends on writing the last series. If that series already covers the range, completing the other series can make a row visible without triggering that signal.

Specify what count, projected reads and live observers see during a turn, after failure and during repair. Define when newly complete rows trigger frame delivery, keeping per-series notifications separate. Test a leading first series and a leading last series with a reentrant single-column read and a live observer. Require no incomplete rows and one delivery per newly complete row.

### 6. Specify how callers inspect an Arrow view

**Closed.** [Preserve existing read-only inspection](goldfish_review_report.md#6-preserve-read-only-arrow-inspection). The `own()` contract is unchanged.

**readiness-2-5** · **codebase-2-5** · [Slice 1, lines 640 and 692–707](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

The plan defines `BatchView::slice` and `own` while removing the [column accessors](../../../../zdf_arrow/src/ZdfArrow.hh#L119) and [batch accessors](../../../../zdf_arrow/src/ZdfArrow.hh#L196). A subscriber needs a way to [read a value without copying](../plan.md#inspect-a-stream-or-send-its-columns-to-a-dataframe). The lifetime of the schema used to interpret a retained slice also needs an explicit rule.

Give the read-only signatures for schema, dimensions, column selection, nulls, typed values, text or bytes and indexed labels. State which backing and schema references survive `own()`. Inspect an aligned borrowed value in the callback, then verify an owned slice and its dictionary after the reader closes.

### 7. Define submission and rejection for the Zdf overloads

**Closed.** The [approved overloads and admission rules](goldfish_review_report.md#7-define-batch-reads-writes-and-admission) use frame order, destination capacities, `DFReadFn` and positional `write`.

**readiness-2-6** · [Slice 1, lines 762–785](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) · [Slice 2, lines 802–816](../plan.md#2-decode-projected-ranges-into-their-final-types)

The [read design](../plan.md#zdf-range-reads) refers to a request limit. [Existing read entry points](../../../../zdf_db/src/ZdfDBTable.hh#L124) have no such argument. For writes, [attempt](../../../../zdf_db/src/ZdfDBTable.cc#L1287) can reject before accepting a callback or report a refresh error after admission. Requiring input checks before mutation leaves the callback and writer state ambiguous.

Give the batch read and write signatures, including how to express a limit, selection, destination `at`, source `first, count` and input lifetime. Assign layout mismatch, short extents, overflow and gaps to their respective error paths. Test return value, callback count and writer state for rejection and admitted failure. Keep the terminal rule for append and save errors.

### 8. Specify what a purge means for an outstanding read

**Closed as contested.** [Test the retained boundary after a purge](goldfish_review_report.md#8-keep-purge-outside-the-delayed-fill-test). Concurrent purge coordination is outside the dataframe read contract.

**codebase-2-6** · [Slice 2, lines 802–803 and 818–830](../plan.md#2-decode-projected-ranges-into-their-final-types)

The delayed-fill test allows “aligned results or zero publication” without saying which interval survives a purge. [ReadJoin::stale](../../../../zdf_db/src/ZdfDBRead.cc#L309) compares starts and insert counts. A [purge](../../../../zdf_db/src/ZdfDBColumn.hh#L2020) can advance the [retained head](../../../../zdf_db/src/ZdfDBRead.cc#L42) independently after one column has filled while another is waiting.

Define the point at which the retained interval is fixed. If a purge overtaking the requested start invalidates the read, specify restart or failure and account for that change in the existing lookup and completion checks. If already filled rows remain valid, document that guarantee. Assert the precise interval, lengths and `next` or the specified error in the delayed-fill test.

## 🟢 Nits

### 9. Distinguish a decode batch from a page

**Closed.** [The decode limit now appears under load validation](goldfish_review_report.md#9-distinguish-a-decode-batch-from-a-page).

**style-2-3** · [Slice 4, lines 927–936](../plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

Move the reader limit under load validation. [Decode](../../../../zdf_pq/src/ZdfPqRead.cc#L657) at most 32 rows per batch, stopping at the earliest column page boundary. A [writer page](../../../../zdf_pq/src/ZdfPqWrite.cc#L136) can contain 1,024 rows. Keep the shared error-ordering rule separate.

### 10. Replace the old missing-owner expectation

**Closed.** [The plan now specifies subprocess abort tests](goldfish_review_report.md#10-replace-the-old-missing-owner-expectation).

**style-2-4** · [Slice 1, lines 536 and 593–598](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

The [existing test](../../../../zdf/test/ZdfTableTest.cc#L36) expects an empty column when the owner is absent. Replace that expectation with the planned subprocess abort test. Include length exceeding capacity and a null pointer with nonzero capacity.

### 11. Name the temporal type in the negative nanosecond tests

**Closed.** [Normalize valid external temporal values on import](goldfish_review_report.md#11-normalize-signed-temporal-values-on-import). The two native duration representations below concern export.

**style-2-5** · [Slice 1, lines 721–724 and 735–738](../plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

State that both `(0, -1)` and `(-1, 999999999)` encode −1 ns as durations. For instants, accept the second representation and reject the negative fraction in the first.

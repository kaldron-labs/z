# Zdf runtime schemas · Implementation readiness

**Stage 9, round 1 · 2026-12-14 · Changes needed before implementation**

The [detailed implementation plan](plan.md#detailed-implementation-plan) leaves one blocking question. How does an open know that a database failure has invalidated the work it is about to commit? A failed scan can look complete while deactivation is still queued. Resolve this before building the catalog upgrade path.

The three reviewers raised 21 findings. After merging overlaps, **1 blocker, 13 majors and 3 nits** remain. Each item uses the highest severity its reviewers assigned. The source IDs below preserve the original ratings where they differ. All line references to the plan refer to [arc/zdf/004_runtime/plan.md](plan.md), lines 542–921. Earlier sections supply context only.

## 🔴 Blocker

### 1. Stop pending opens before they act on failed queries

[Steps 5, 9 and 18](plan.md#detailed-implementation-plan) · lines 634–650, 713–719, 859–867 · “settle waiters once”

A failed [lookup](../../../zdb/src/Zdb.cc#L2171-L2179) deactivates the database before returning an empty result. The [create path](../../../zdf_db/src/ZdfDBStore.hh#L267-L294) can treat an empty result as permission to insert. A failed [scan](../../../zdb/src/Zdb.hh#L2411-L2423) queues deactivation and immediately sends the ordinary end marker. [Series opening](../../../zdf_db/src/ZdfDBColumn.hh#L659-L689) can accept that marker with an incomplete block index. An upgrade could then save a start row computed from a truncated history. Stopping new application requests alone leaves both continuations in flight.

Specify how the application invalidates active and queued Store requests, orders scan completion behind failure processing on the database worker, and checks that the same activation still owns the request before mutation or success. Define who drains waiters and releases the key exactly once. Keep Zdb’s public callbacks unchanged.

**Test** a failed catalog lookup and a failed block-index scan with separate database and shard workers. [FaultTbl](../../../zdf_db/test/ZdfColumnTest.cc#L73-L102) currently holds only `zdf.blk_data` lookups and returns a row or an ordinary miss. Extend it to inject an error event for each path. Include a queued open and a late completion. Require `downFn(db, true)`, no mutation based on the failed query, one failure per pending request, no restart and a clean drain. Test an ordinary miss separately.

*readiness-1-1 (Blocker), codebase-1-1 (Major), style-1-3 (Major, CALIBRATE)*

## 🟡 Major · Catalog and ownership

### 2. Check local acceptance of every mutation

[Steps 5 and 9](plan.md#detailed-implementation-plan) · lines 648–650, 715–719 · “Check the update callback before committing.”

A non-null callback row allows an attempt. [Commit can still fail](../../../zdb/src/Zdb.hh#L1587-L1594). [Abort restores transaction metadata](../../../zdb/src/Zdb.cc#L2438-L2484), leaving restoration of changed payload fields to the caller. The [existing component path](../../../zdf_db/src/ZdfDBStore.hh#L283-L291) ignores the return value.

Fail on a null callback row. Prepare changes before the callback and commit inside it. Advance to the next component only after each catalog or component commit succeeds locally. On a rejected update, restore the prior cached version, factory and starts. Test rejection at each step, no subsequent inserts, one queue release and a retry that sees the last accepted state. [Persistence proceeds asynchronously](../../../zdb/README.md#ordinary-operations).

*readiness-1-6, codebase-1-3, style-1-6 (Nit)*

### 3. Decide when an upgrade may replace an active layout

[Steps 6 and 9](plan.md#detailed-implementation-plan) · lines 652–661, 704–719 · “one active entry per key”

With 1.0 stored, a 1.1 find-only open can return the old layout. A 1.1 create can then request an extension while the first handle is still in use. Both callers obey the [one-version-per-run rule](plan.md#4-which-version-changes-preserve-history). Serializing opens only orders their callbacks.

Choose an admission rule, such as rejecting the upgrade while the old layout is in use. Test both queue orders and verify the catalog cannot change beneath a live handle. Include a retry after the old users drain.

*readiness-1-2*

### 4. Define who retains and stops shared operations

[Steps 6 and 16](plan.md#detailed-implementation-plan) · lines 652–661, 827–835 · “for the duration of the borrow”

A [direct series reference](../../../zdf_db/src/ZdfDBTable.hh#L399-L403) can outlive its frame handle. [Readers](../../../zdf_db/src/ZdfDBColumn.hh#L159) and [writers](../../../zdf_db/src/ZdfDBColumn.hh#L268-L273) use raw parent pointers. The existing [stop methods](../../../zdf_db/src/ZdfDBTable.hh#L961-L980) act on all components. Reusing those methods across handles could cancel another caller’s work.

Name the owner that retains the active entry until direct operations settle. Define how far each handle’s stop authority extends. Drop all frame handles during a direct write or held read, reopen the key and verify the writer stays exclusive, the pending operation settles once and the entry eventually retires. Test one handle stopping while another follows.

*codebase-1-4*

### 5. Detect malformed metadata that the scanner consumes in full

[Steps 5 and 7](plan.md#detailed-implementation-plan) · lines 642–646, 683–685 · “reject partial scans”

[Zf skips unknown keys](../../../zf/src/ZfStruct.cc#L338-L363) and can [report full consumption](../../../zf/src/ZfStruct.cc#L387-L395). An omitted [field type defaults to zero](../../../zf/src/ZfFactoryData.hh#L143-L168). Misspelling the type key on a later field could silently select the first type when [loading the descriptor](../../../zf/src/ZfFactoryData.cc#L358-L376).

Specify how to verify the integrity of the saved factory independently of the compatibility check for a caller’s factory. Include a fully consumed record with a misspelled type key, a valid type zero and an unchanged series count. Require both open modes to reject the record without changing it.

*codebase-1-2*

### 6. Set numeric limits before any column advances

[Step 10](plan.md#detailed-implementation-plan) · lines 721–731 · “under existing series rules”

[Factory loading](../../../zf/src/ZfFactoryData.cc#L375) copies precision to a [signed eight-bit field](../../../zf/src/ZfStruct.hh#L1257). The [block header](../../../zdf_db/src/ZdfDBBlk.hh#L39-L50) reserves five bits for precision. [Decimal conversion and rescaling](https://github.com/kaldron-labs/z/blob/f2f418fefa506c1309209f1faadd295d908ac3ab/zu/src/ZuFixed.hh#L86-L119) use `18 - ndp` and narrow the result. The [delta encoder](../../../zdf_db/src/ZdfDBCompress.hh#L455-L483) subtracts signed 64-bit values, including at the second delta level.

Define allowed scales, the unspecified-scale sentinel, rounding, signed and unsigned limits and overflow behavior for rescaling and both delta levels. Preserve existing null semantics. Exercise boundary values and an overflow in the last column. Require one error, unchanged tails and no live row.

*codebase-1-5*

## 🟡 Major · Runtime API and reads

### 7. Specify public types and rejection behavior

[Steps 1, 2, 4 and 16](plan.md#detailed-implementation-plan) · lines 565–568, 589–590, 613–629, 816–835 · “Complete the runtime selection API”

The [operation table](plan.md#detailed-implementation-plan) names methods but leaves callers guessing whether an invalid `followBy` returns an empty handle or a handle followed by an error. Give the C++ declarations for keys, indexes and missing indexes, typed series access, writer binding, selections, callbacks and controls. Define the return value, callback timing and count for invalid input, contention and asynchronous failure. Test those outcomes before any load starts.

*readiness-1-3*

### 8. Define seek and find on columns added later

[Steps 11 and 16](plan.md#detailed-implementation-plan) · lines 744–753, 829–830 · “Preserve … `seek`, `find`”

The [current wrappers](../../../zdf_db/src/ZdfDBTable.hh#L944-L959) forward offsets and controls to physical readers. For a column starting at 100, a frame seek to 98 crosses a historical null prefix. The [direct reader](../../../zdf_db/src/ZdfDBColumn.hh#L1446-L1463) already uses null or NaN to mark the end of history.

Define what the caller receives before the start, how it distinguishes historical nulls from completion, and which coordinates apply to repositioning, search results and `stop()`. Test seeking to 98, 100 and 101, including stopping and resuming.

*readiness-1-4*

### 9. Handle a missing match on a short search column

[Steps 11 and 16](plan.md#detailed-implementation-plan) · lines 752–753, 827–835 · “Map each indexed search result”

Suppose an unselected index ends at 100 and selected prices end at 102. A search with no match returns 100. [Batch lookup](../../../zdf_db/src/ZdfDBTable.hh#L783-L805) recognizes the captured end. The [follower](../../../zdf_db/src/ZdfDBTable.hh#L842-L846) can [start there](../../../zdf_db/src/ZdfDBTable.hh#L604-L610) and [replay](../../../zdf_db/src/ZdfDBTable.hh#L671-L689) prices 100 and 101 without a matching key.

Define the no-match result for both calls, including the continuation offset, catch-up signal and first eligible delivery after repair. Test an added index outside the selection, unequal ends and a retained head beyond the lookup result.

*codebase-1-6*

## 🟡 Major · Milestones and evidence

### 10. Make the migration checkpoints executable

[Milestone instructions](plan.md#detailed-implementation-plan) · lines 544–548, 613–621, 668–681, 721–742, 816–841 · “Removing the template breaks callers”

The first handoff already needs two-column validation, [timestamp reads](../../../zdf_db/test/ZdfDBStoreTest.cc#L310-L333), [replay and live delivery](../../../zdf_db/test/ZdfDBStoreTest.cc#L364-L407). The detailed writer and follower work appears in later milestones. Meanwhile, template removal leaves enabled callers unable to build.

List the minimum working writer, selection and follower operations due before the first handoff. Treat partial target builds as internal checkpoints within one buildable migration phase, or move caller migrations alongside template removal. Preserve the [deferred dependent build](../../../skills/build-and-test/SKILL.md) and the ban on compatibility shims.

*readiness-1-5*

### 11. Make the purge test advance the retained head

[Step 12](plan.md#detailed-implementation-plan) · lines 774–779 · “after a purge”

The 102-row fixture cannot reach the [512-block boundary](../../../zdf_db/src/ZdfDBColumn.hh#L366-L369) used by [purge](../../../zdf_db/src/ZdfDBColumn.hh#L1141-L1149). The test could pass without removing any data.

Use a separate nonzero-start fixture. Adapt the [existing retention test](../../../zdf_db/test/ZdfTest.cc#L455-L479) to force at least 513 blocks in one column. Assert that its physical `firstOffset()` advances, the other head stays fixed, the logical head includes the start, and purged rows never reappear as historical nulls.

*codebase-1-7*

### 12. Name the epochs that must agree

[Step 5](plan.md#detailed-implementation-plan) · lines 647–650 · “conflicting epochs”

A caller may propose a different epoch on reopen under the [open rules](plan.md#serialize-opens-and-recover-interrupted-creation). Require the stored time series to agree with the catalog. Use the saved epoch when only the caller’s proposal differs. Test both cases.

*style-1-1*

### 13. Scope the unchanged-storage assertions to validation

[Step 15](plan.md#detailed-implementation-plan) · lines 809–812 · “unchanged storage on rejected opens”

The handoff can be read as requiring rollback after every failure. [Interrupted creation](plan.md#serialize-opens-and-recover-interrupted-creation) preserves completed inserts and a [mid-row failure](plan.md#append-and-repair) may advance earlier columns. Require unchanged storage for incompatible opens and unchanged counts for failed conversions. Give interrupted creation and partial appends separate assertions for retry, repair and suppressed notifications.

*style-1-2 · CALIBRATE*

### 14. Measure peak storage and field lookup work separately

[Step 20](plan.md#detailed-implementation-plan) · lines 899–904 · “Compare tagged heap counts”

Two heap snapshots can show retained allocations. They cannot establish peak replay storage or count field searches. Check the [32-value batch limit](../../../zdf_db/src/ZdfDBTable.hh#L581-L582) per selected column during replay, compare live allocation counts after repeated drains, and count field-ID lookups before and after processing rows with a bound selection. Record the workload and pass criteria for each.

*style-1-4 · CALIBRATE*

## 🟢 Nits

| ID | Plan lines | Change |
| --- | --- | --- |
| readiness-1-7 | [859–862](plan.md#detailed-implementation-plan), 885–887, 912–914 | List exact repository-relative paths to create and modify in one place. Expand “affected test drivers” and include the phase index. |
| style-1-5 | [610–611](plan.md#detailed-implementation-plan) | Say that `openSeries` and `openTimeSeries` reject names **beginning** with `@df/`. Test a name containing it in the middle. |
| style-1-7 | [748–751](plan.md#detailed-implementation-plan) | Limit “output memory only” to the generated historical prefix. Preserve the rules for caller-supplied nulls. |

## Review record

| ID prefix | Independent reviewer | Rubric | Status |
| --- | --- | --- | --- |
| readiness | Implementation readiness | Implementation readiness standard | Completed · 7 findings |
| codebase | Codebase details | Implementation readiness standard | Completed · 7 findings |
| style | Technical copy editor | Clarity, precision and evidence | Completed · 7 findings |

All three reviewers received the same 42 linked workspace files in fresh contexts. No additional files were requested. No reviewers failed. Each ID ends with the round number and the reviewer’s finding number.

The plan passed all seven `scripts/zverify` checks. The review examined the plan and existing source. No C++ builds, runtime tests or fault injections were run. The test cases above are proposed acceptance checks. The plan and its approval status remain unchanged.

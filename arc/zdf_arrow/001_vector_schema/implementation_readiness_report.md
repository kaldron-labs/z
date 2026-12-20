# Stage 9 · Implementation readiness

**Hold implementation.** Three blockers, ten major findings and two editorial nits remain in the [Detailed Implementation Plan](plan.md#detailed-implementation-plan), lines 498–753. The first two blockers affect the public interfaces needed in slice 1. The third concerns the publication guarantee in slice 4.

Round 1 covered the working tree at `190bb7f65`, including the local ZfArray.hh edit. Three fresh reviewers completed their assignments with all 39 linked workspace files available. The implementation readiness and codebase details reviewers used the EGM implementation-readiness standard. The style reviewer checked clarity and evidence. No reviewer failed. The 17 observations below are grouped into 15 findings. Each ID records the reviewer, round and observation number. Proposed tests and changes remain unapproved.

## 🔴 Blockers

### 1. Specify how the writer acquires the schema owner

**readiness-1-1** · [Slice 1, lines 518–535](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet) and 572–589

A writer can bind before it receives a batch. [Write and recovery](../../../zdf_db/src/ZdfDBTable.hh#L152) take a raw schema pointer. [ZfVSchema](../../../zf/src/ZfStruct.hh#L4779) has no reference count of its own. The plan requires the writer to retain descriptor storage independently but gives it no way to acquire that owner. Cached pointers could expire between submissions.

Specify the owner type, descriptor inputs, factory signature and error result, batch member, write and recovery signatures, and supported schema object operations. Check the unconditional call through `copyFn` in [ZfVSchema::copy](../../../zf/src/ZfStruct.hh#L4803). Release the producer's schema reference and first batch, retry with new storage, then stop. Check both descriptor validity and final release.

### 2. Define what fixes the Arrow wire layout at open

**readiness-1-2** · [Slice 1, lines 541–562 and 579](plan.md#1-move-a-native-batch-through-arrow-zdf-and-parquet)

The [stream](../../../zdf_arrow/src/ZdfArrow.hh#L289) and [file](../../../zdf_arrow/src/ZdfArrow.hh#L324) writers open before the first write. A logical string field can have direct text or dictionary indexes. [RecordBatch::make](../../../zdf_arrow/src/ZdfArrow.cc#L399) checks that distinction today. Deriving the layout from physical columns at open requires those details to be available then, including for a reopened Zdf projection.

Give the exact open, write, callback, slice and selective-retention signatures. Specify which argument carries layout and optional Arrow metadata, when dictionary encoding becomes fixed and what a mismatch can emit. Exercise both layouts and submit an incompatible batch after open. Check sink output separately for the opening schema and the rejected record.

### 3. Close the final gap in Parquet export checks

**codebase-1-1** (blocker) and **style-1-2** (major, calibrate) · [Slice 4, lines 669 and 688](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

“A changed frame during save must still fail” overstates existing behavior. The [exporter](../../../zdf_pq/src/ZdfPqWrite.cc#L389) captures an end and checks starts, insertion counters and read progress. An append beyond that end need not shift the captured rows. Conversely, an insertion can occur after the last successful check. The [next read](../../../zdf_pq/src/ZdfPqWrite.cc#L415) then takes the end branch straight to [completion and rename](../../../zdf_pq/src/ZdfPqWrite.cc#L842).

Define which edits invalidate the snapshot and the last point at which they must be detected. Recheck the required invariants before publication. Use [saveAcrossEdit](../../../zdf_pq/src/ZdfPq.hh#L84) with a single fill to insert a row before the continuation. Require failure with the old destination intact. Test an append beyond the snapshot separately.

## 🟡 Major findings

### Slice 1 · Native batch migration

| ID and plan lines | Decision or test needed |
| --- | --- |
| **readiness-1-3** · 518, 523, 534–535 | Define how an ownerless supplied span, retention overflow and invalid dictionary indexes fail. The [constructor](../../../zdf/src/ZdfTable.hh#L67) silently empties the span today. [Retention](plan.md#retaining-borrowed-payloads) returns void and [ZtArray](../../../zt/src/ZtArray.hh#L1015) reserves the high bit of length and capacity. Separate caller preconditions from recoverable errors, specify validation when buffers change and test whether failure leaves descriptors and destination untouched. |
| **codebase-1-2** · 521–524 | Extending the accessor macro leaves [vector printing](../../../zf/src/ZfStruct.hh#L1606) untouched. [Schema defaults](../../../zf/src/ZfSchemaData.cc#L268) use scan and print. Specify a byte-preserving element mapping and text format for BoolVec. Round-trip a nonempty default containing `[0,2,254,255]` and verify raw bytes before truth conversion. |
| **codebase-1-3** · 543–547, 550–562 | [Arrow indexes](../../../zdf_arrow/src/ZdfArrow.cc#L296) can have no labels when every index is null. [ZfVArray](../../../zdf/src/ZdfTable.hh#L32) interprets a missing dictionary as direct storage. Define a representation that preserves dictionary identity, such as an immutable empty label column. Keep the wire distinction between a missing base and an empty base. Test the first all-null record, a later base, a delta without a base and replay of the retained record. |
| **codebase-1-4** · 541–545, 550–551 | Removing the Array constructors removes [value checks](../../../zdf_arrow/src/ZdfArrow.cc#L223) and [aggregate payload bounds](../../../zdf_arrow/src/ZdfArrow.cc#L265). Assign decimal coefficient, time fraction, UTF-8 including labels, and checked Int32 offset checks to the shared conversion or encoding loops. Submit malformed native input directly. Assert the failing row and no record or dictionary output for that batch. |
| **readiness-1-4** · 543, 545, 551, 694 | [Date and time-of-day inputs](../../../zdf_arrow/src/ZdfArrowWire.cc#L101) currently share Time and [export as timestamps](../../../zdf_arrow/src/ZdfArrowWire.cc#L259). After the duration split, preserving input normalization alone leaves the resulting vector type unclear. Specify the native type, epoch rules and export tag for Date32, Date64, Time32 and Time64. Verify values and tags with the independent peer. |

### Slice 2 · Projected reads

**readiness-1-5** · [Lines 574 and 606–617](plan.md#2-decode-projected-ranges-into-their-final-types)

The [column](../../../zdf/src/ZdfTable.hh#L57) has one span and [ReadJoin](../../../zdf_db/src/ZdfDBRead.cc#L223) is request-local. Keeping only the short span can shrink the next request. Restoring it after callback return can expose stale descriptors or overwrite an inline refill. Specify who holds full capacity across requests, when it is restored and how subscription reuse differs. Test a short descriptor prefix, a larger inline refill and a failed refill. Check exactly what `retain` can see at each step.

### Slice 3 · Retry and performance

**readiness-1-6** and **codebase-1-5** · [Lines 639 and 654–660](plan.md#3-append-a-guaranteed-common-range)

The [range eligibility rule](plan.md#zdf-range-writes) excludes armed faults. [Ordered dispatch](../../../zdf_db/src/ZdfDBTable.cc#L1365) alone decrements `skipWrites`. Prearming the failure could exercise 32 ordered rows and miss the transition under test. Arm it after the first range commits and before the next pump turn. Assert one 32-row range, an ordered failure on the second series of row 33, then both [recovery outcomes](plan.md#resume-a-partially-accepted-batch).

**readiness-1-7** · [Lines 638–641](plan.md#3-append-a-guaranteed-common-range), [699–706 and 738–745](plan.md#5-verify-interchange-compatibility-and-cost)

The ordered comparison is test-only and [WriterBench](../../../zdf_db/test/ZdfWriteColumnTest.cc#L351) is guarded by `Zdf_TEST`. Specify the ordinary build's behavior pending [question 1](plan.md#open-questions), how to select both paths with probes inactive, and how to reproduce the old Arrow baseline before slice 1 removes its API. Distinguish dispatch-count runs from latency runs. The numeric threshold can remain open if default enablement waits for that decision.

### Slice 4 · Parquet loops and error order

**codebase-1-6** · [Lines 667–669 and 683–688](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

A range callback can still select layout per value. The current [reader](../../../zdf_pq/src/ZdfPqRead.cc#L527) chooses width and decimal scale inside conversions, [binds per row group](../../../zdf_pq/src/ZdfPqRead.cc#L651) and [checks dictionary mode](../../../zdf_pq/src/ZdfPqRead.cc#L972) per cell. The [writer](../../../zdf_pq/src/ZdfPqWrite.cc#L254) selects integer width per value. Assign stable conversions to footer binding and encoding choices to page entry. Check selection counts across row groups and a dictionary-to-PLAIN transition.

**style-1-1** · [Lines 674–679](plan.md#4-load-and-save-runtime-parquet-layouts-by-range)

“Defer” could allow speculative diagnostics to appear later. The [reader](../../../zdf_pq/src/ZdfPqRead.cc#L685) records the first failing field and the [importer](../../../zdf_pq/src/ZdfPq.cc#L244) counts preceding cells on that row. Buffer outcomes until the earliest row and field are known. Discard later outcomes and verify exact totals and callback order with competing errors.

## 🟢 Editorial nits

- **style-1-3** · Lines 680–681. Distinguish a failed encode from a valid short final page of complete rows. The [peer fixture](../../../zdf_pq/interop/README.md) expects a one-row last group.
- **style-1-4** · Line 694. Say that the ZdfArrow driver uses native Zf columns and exchanges [Arrow IPC](../../../zdf_arrow/interop/README.md) with the independent peer. The peer never consumes Zf objects.

## Verification

All seven checks from `scripts/zverify arc/zdf_arrow/001_vector_schema/plan.md` passed. This was a document and source review. No build, runtime test, peer exchange or benchmark was run. The plan remains unchanged. Round 1 has open blockers and majors and does not count as a clean round.

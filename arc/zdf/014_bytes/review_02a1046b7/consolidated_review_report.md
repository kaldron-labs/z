# Phase 014 review against Zdf `02a1046b7`

**All ten findings are resolved in the plan.** The findings and line numbers below describe the 899-line draft reviewed against Zdf `02a1046b7`. The dispositions refer to the revised plan. Implementation and runtime verification remain pending.

The [earlier review](../goldfish_review_report.md) tracks the original twelve issues. After this review, the author adopted [per-value tags](../plan.md#block-capacity-and-append-order) and allowed any [write policy on reopen](../plan.md#standalone-series). References below to immutable compression settings, block codecs and ownership of raw fallback describe the earlier draft. The revised plan preserves callback-scoped borrowing and delivery pins.

## Resolution status

| Finding | Disposition in the plan |
| --- | --- |
| B1 | Resolved. [Delivery pins](../plan.md#pinning-direct-values) follow the callback or deferred batch until return or discard. |
| A1 | Resolved. [Writer dispatch](../plan.md#3-bind-direct-fields-to-dataframe-tuples) uses the concrete writer for symbol operations and excludes spans from numeric neighbor checks. |
| A2 | Resolved. [Read mappings](../plan.md#frame-reads-and-writes) accept either text representation. Writers and reopens retain strict checks. |
| A3 | Resolved. [Array callbacks](../plan.md#read-ownership) use one type per payload kind. Raw values shadow pinned bytes, including fallback. Encoded values decode directly into owned arrays. [Step 2](../plan.md#2-deliver-standalone-direct-series-with-optional-compression) covers moves, retention, cursors and heap IDs. |
| A4 | Resolved. [Standalone callers](../plan.md#standalone-series) share one handle and drain users before reopening. |
| A5 | Resolved. [Offline insertion](../plan.md#offline-insertion) prepares ordinary replacements before moves and streams larger implicit prefixes separately. |
| A6 | Resolved. [Resource limits](../plan.md#compatibility-and-resource-limits) distinguish retained headers, pending saves and pinned deliveries. |
| A7 | Resolved. [Pending saves](../plan.md#saving-and-loading-a-block) preserve record identity and expose the frozen framed block to readers through commit. |
| A8 | Resolved. [Index positions](../plan.md#block-index-and-persistence) retain all 64 bits. Only the owning shard [resolves codecs](../plan.md#store-configuration-and-codec-lifetime). The index no longer contains codec names. |
| N1 | Resolved. [Capacity](../plan.md#goals), [alternatives](../plan.md#alternatives-considered) and [verification](../plan.md#verification-plan) include the derivations, trade-offs and measurement baselines. |

## 🔴 Blocker at review time

### B1 · Keep direct bytes alive until the bulk callback returns

**Disposition.** Adopted [explicit delivery pins](../plan.md#pinning-direct-values) in the plan. Pin the actual block before borrowing from it. The reader or batch retains the reference and releases the pin on its shard after delivery or discard. A pending batch can span several calls, so cleanup follows batch state. The [partial batch journey](../plan.md#receive-a-partial-live-batch) and [step 3](../plan.md#3-bind-direct-fields-to-dataframe-tuples) specify the checks. Implementation and runtime verification remain pending.

**Original finding.** [Step 3](../plan.md#3-bind-direct-fields-to-dataframe-tuples), lines 765–770, requires staged spans “through the end of live notification”. Lines 790–794 describe projected tuple callbacks. [Read ownership](../plan.md#read-ownership) requires valid bytes through delivery. These boundaries differ.

1. Supply two slots to [`follow`](../../../../zdf_db/src/ZdfDBTable.hh#L132) and append one tuple whose getter returns temporary text.
2. [`FollowCtrl::append`](../../../../zdf_db/src/ZdfDBRead.cc#L506) assigns a span to slot zero and posts a flush. A span assignment copies a pointer and length. The writer finishes notification and releases its staging.
3. The subscriber first sees slot zero in the [batch callback](../../../../zdf_db/src/ZdfDBRead.cc#L482). Copying then already reads expired storage. A second append filling the batch inline can have the same problem with its first slot.

**Required change.** Keep the direct bulk path for `follow`, `followBy` and `followTime`. Bind deferred slots to bytes that Zdf owns through delivery. One option is to reference the actual appended block and keep it stable internally. If an internal callback receives only a borrowed view and must retain it, copy the payload before returning. A reference to an unrelated block cannot stabilize getter scratch. Keep the existing single evaluation and preflight of all direct fields.

Transfer backing references from [joined reads](../../../../zdf_db/src/ZdfDBRead.cc#L164) to the follower before read completion. [A synchronous load](../../../../zdf_db/src/ZdfDBRead.cc#L458) can finish while the outer pump is still running. A paused follower can wait even longer. Release references after last delivery or discard on seek, stop or failure, respecting an active callback. Reuse `ReadRange{filled, next}`. Do not attach an owner to the application result or construct tuples for batch delivery.

**Acceptance test.** Extend [ZdfFloatTest](../../../../zdf_db/test/ZdfFloatTest.cc#L190) and [ZdfTest](../../../../zdf_db/test/ZdfTest.cc#L747) with mixed symbols, direct text and binary. Reuse getter scratch across fields, overwrite input before the posted flush, and verify contents inside the callback. Cover a full batch spanning writes, a partial idle batch, pause across rollover, nested append, seek and cancellation before flush. Exercise caller capacity above 32. Require contiguous offsets, one caught-up event and no per-tuple dispatch. After return check only copies. Run these cases under Memcheck.

## 🟡 Major

### A1 · Separate symbol operations from span types

[Step 3](../plan.md#3-bind-direct-fields-to-dataframe-tuples), lines 751–783, asks for symbol-only label slots. [Writer startup](../../../../zdf_db/src/ZdfDBTable.cc#L363) and [insertion](../../../../zdf_db/src/ZdfDBTable.cc#L824) route every `ZuCSpan` to code operations. Direct text has that same value type. Dispatch by concrete writer and reserve dictionary operations for symbols. Exclude both span types from numeric neighbor instantiation. Exercise first append, middle insert and a later-added field through the private gap path.

### A2 · Separate read compatibility from storage identity

[Frame reads and writes](../plan.md#frame-reads-and-writes), lines 464–468, asks for logical value checks. [Mapping](../../../../zdf_db/src/ZdfDBTable.cc#L280) and [catalog open](../../../../zdf_db/src/ZdfDBStore.cc#L653) share [a codec equality check](../../../../zdf_db/src/ZdfDBTable.cc#L197). Allow a read destination with an unkeyed string to receive decoded symbol text. Preserve field type and other relevant constraints. Keep strict checks for writers and reopens. Test a smaller native schema, a runtime tuple schema, binary mismatch and a conflicting catalog reopen. Use `SeriesInfo::codec` for representation and `BlkBytes::codec` for a block's compression name.

### A3 · Specify how callers select owned results

**Disposition.** The stored tag selects ownership for each value. All write policies use the same `Zdf::CArray` or `Zdf::BArray` for callbacks and bulk slots. Calling `own()` before returning detaches a shadow and leaves an owned array in place. This removes the proposed ownership selector and its mismatch errors. Opening selects a policy for future writes independently of historical tags.

**Original finding.**

[Read ownership](../plan.md#read-ownership) and [step 2](../plan.md#2-deliver-standalone-direct-series-with-optional-compression), lines 673–679, keep one handle per type. [Reader callbacks](../../../../zdf_db/src/ZdfDBColumn.hh#L161) and [bulk destinations](../../../../zdf_db/src/ZdfDBColumn.hh#L581) currently use a single compile-time value type. Show callable forms for borrowed and owning seek, follow and read, which combinations are accepted, and how a mismatch fails before delivery. Preserve owning uncompressed values from compressed standalone series, including raw fallback and the unsaved tail. Cover cursor reuse, callback replacement and the error channel for each mismatch. Exclude both [directional searches](../../../../zdf_db/src/ZdfDBColumn.hh#L175) as well as find, locate and readVec for direct spans. A subscriber retaining a borrowed payload copies it **before returning**. Clarify that timing in Q8.

### A4 · Define one direct handle's lifetime across tail rewrites

[Standalone series](../plan.md#standalone-series), lines 171–181, and [Tail resume and offline edits](../plan.md#tail-resume-and-offline-edits) leave overlapping opens unspecified. [Independent opens](../../../../zdf_db/src/ZdfDBStore.hh#L159) can hold different indexes while a partial tail changes size and representation. Prefer the [symbol convention](../../../../zdf_db/README.md#symbol-column). Share the returned handle, drain users and release it before reopening. Verify a shared reader across a raw-to-encoded rewrite, then release and reopen. No registry is required under this convention.

### A5 · Distinguish prefix materialization from an ordinary splice

[Offline insertion](../plan.md#offline-insertion), lines 426–440, and [step 2](../plan.md#2-deliver-standalone-direct-series-with-optional-compression), lines 688–694, give packing rules without deriving the gap. Follow [the current calculation](../../../../zdf_db/src/ZdfDBTable.cc#L796). If the old start is 10 and the new rank is 6, a present value moves the start to 6, fills offsets 7–10 with four nulls and shifts the old first value to 11. Inserting null moves the start to 11 and keeps the prefix implicit. Stream large prefixes, which may exceed three blocks. Test both after reopening.

For an ordinary compressed splice, [successor moves](../../../../zdf_db/src/ZdfDBColumn.hh#L1066) can precede the final conversion. Prepare up to three output payloads before moving successors, or explicitly define conversion failure after a move. Test failure on the final conversion. The existing policy for backend failures still applies.

### A6 · Account for index, pending writes and batch memory separately

[Compatibility and resource limits](../plan.md#compatibility-and-resource-limits), lines 565–568, bounds read batches only. A million maximum-size values imply a million headers, about 24 MB at [today's size](../../../../zdf_db/src/ZdfDBBlk.hh#L165) before overhead. Opening scans those headers. At 65,536 direct values, caller spans can retain 256 MiB of payload blocks per field. Document smaller buffers, retention and producer pacing. Verify [delayed saves](../../../../zdf_db/src/ZdfDBColumn.hh#L1481) drain on stop before writer reacquisition. No new queue is necessary.

### A7 · Keep persisted identity and pending raw blocks through rollover

[Step 2](../plan.md#2-deliver-standalone-direct-series-with-optional-compression), lines 665–672 and 728–733, requires raw bytes to remain available while saving. [`saveBlk`](../../../../zdf_db/src/ZdfDBColumn.hh#L1481) decides insert or update from the payload row's state. A fresh compression buffer does not carry that identity. [`loadBlk`](../../../../zdf_db/src/ZdfDBColumn.hh#L1869) checks the current tail, then storage. After rollover, keeping the old allocation alive alone doesn't let a cold reader find it.

Keep the database row or an explicit update decision separate from conversion storage. Specify how a reader resolves an offset to pending raw data until publication, when that data retires, and what happens on failure. Delay the payload commit while resuming and rolling a partial tail. Read from a fresh cursor before and after commit, verify one header and payload per block, and repeat across representation changes.

### A8 · Retain two unresolved checks from the previous review

These are carryovers verified against this checkout. Neither is caused by the new subscription API.

- **Absolute block positions.** [Block index and persistence](../plan.md#block-index-and-persistence) reuses [an unsigned page mask](../../../../zdf_db/src/ZdfDBColumn.hh#L413). Complementing it at 32 bits clears the upper half of a 64-bit position at [append](../../../../zdf_db/src/ZdfDBColumn.hh#L1324), [index load](../../../../zdf_db/src/ZdfDBColumn.hh#L1343) and [purge](../../../../zdf_db/src/ZdfDBColumn.hh#L1636). Use a full-width mask and separately bound or widen [the retained count](../../../../zdf_db/src/ZdfDBColumn.hh#L532). Test a small retained window crossing 2³².
- **Shard ownership.** [Step 2](../plan.md#2-deliver-standalone-direct-series-with-optional-compression), lines 640–645 and 665–672, needs an explicit handoff between [the paged scan](../../../../zdf_db/src/ZdfDBColumn.hh#L784) and [the shard continuation](../../../../zdf_db/src/ZdfDBStore.hh#L298). Accumulate an owned canonical name across scan pages, reject conflicting names and compare with the shard's codec before publishing a handle. Test a nonempty name beyond the first page and an all-raw compressed series.

## 🟢 Nits

### N1 · Tighten examples and verification

- In [Goals](../plan.md#goals) derive 4,094 payload bytes and 2,048 empty entries from a 4,096-byte block. In step 2 name `ZdfSeries.hh` explicitly. In step 3 explain when `m_labels` ceases to select every frame requiring staging.
- In [Verification plan](../plan.md#verification-plan), use the [canonical name](../../../../zcomp/test/ZcompTestData.hh#L22) `Lz4` for the LZ4 example. Keep Zdf codec-independent. The verification matrix already covers all three plugins.
- Name [the three workloads](../../011_strings/index.md#storage-and-memory) and compare serialized record bytes in fresh stores. Report any backend file growth against a defined empty-store baseline.
- In [Alternatives Considered](../plan.md#alternatives-considered), cross-reference the recorded Q decisions and explain the operational cost of managing per-series codecs. Preserve the author's choices. These edits are editorial because the decisions and implementation paths are already identifiable.

## Traceability matrix

Each ID refers to a finding in the linked stage report. Repeated findings share one action. Severity reflects the consolidated impact.

| Source | Findings | Action |
| --- | --- | --- |
| [5 · Architecture](zoom_out_report.md) | Z1, I1 | B1 |
| 5 | Z2 | A2 |
| 5 | Z3 | A3 |
| 5 | I2 | A5 |
| 5 | I3 | A6 |
| [6 · Comprehension](comprehension_report.md) | C1, C2, C3, C4 | A3, A5, A2, N1 respectively |
| [7 · Critics](critic_report.md) | D1, D2, D3, D4 | A3, B1, A4, A6 respectively |
| 7 | S1, S3, F3 | N1 |
| 7 | S2, F1, F2 | A6, A3, A2 respectively |
| [8 · Recheck](intermediate_zoom_out_report.md) | M1, M2, M3, M4, M5 | A1, A4, A6, A5, B1 respectively |
| [9 · Readiness](implementation_readiness_report.md) | R1, K1 | B1 |
| 9 | R2, K3 | A3 |
| 9 | R3, K2 | A7 |
| 9 | R4, K4 | A1 |
| 9 | T1–T4 | N1 |
| [Prior review](../consolidated_review_report.md#traceability-matrix) | 04, 06 | A8 |

All ten reviewer assignments completed in fresh contexts. The review covered feature lines 1–573 and implementation lines 574–899. It compared the design with source and registered suites. No phase 014 implementation or runtime testing was performed.

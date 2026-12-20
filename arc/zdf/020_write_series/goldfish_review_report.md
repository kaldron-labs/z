# Goldfish Annotated Review Report

**Target** — [plan.md, lines 903–1238](plan.md#detailed-implementation-plan) • Stage 9 • Round 1

Status: resolved

All 26 observations were addressed in the plan. The
[readiness report](implementation_readiness_report.md#work-to-resolve)
groups them into 11 changes. The line numbers and discrepancies refer
to the reviewed revision. Each resolution links to the final plan.
The edits below record the review history. The plan governs implementation.

The author requested support for common non-string dictionaries.
[Writer and file checks](parquet_dictionaries.md) confirmed routine use.
Q16 and step 4 cover input. Step 5 adds the requested dictionary output.

## Findings and resolutions

### readiness-1-1 · Publish completed start changes before retry [egm-implementation-readiness] — Blocker

- **Affected scope** — [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1073–1077](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Discrepancy** — A successful insert into an implicit prefix can leave a stale series start when a later field fails.
- **Rationale** — In the [prefix case](examples.md#one-row-three-different-series-offsets), the start must move from 4 to 1 while the physical count grows from 2 to 6. [Apply](../../../zdf_db/src/ZdfDBTable.cc#L857) stages starts, [catalog save](../../../zdf_db/src/ZdfDBTable.cc#L792) follows all fields, and [finish](../../../zdf_db/src/ZdfDBTable.cc#L895) publishes them only on success. The old start yields 10. The retry rule permits 6 or 7.
- **Resolved in** — [Step 3](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Author clarification** — Staging start changes until the whole tuple succeeds causes the stale start. Removing that staging simplifies insertion and leaves the logical-end retry rule unchanged.
- **Review recommendation** — In step 3, remove the tuple-wide staging of starts in `DFWriter::Insert`. Update each affected series' start as part of completing its prefix edit. For an implicit null, advancing the start by one completes the edit. For a materialized gap, set the start to the insertion rank when the physical insert succeeds. Use the existing catalog update to persist the frame's current starts before reporting a retryable outcome. A later field failure leaves completed edits intact. Preserve the original error and use the storage failure path if the catalog update fails.
- **Verification** — Fail the following field after each kind of prefix edit. Check that the logical end is already 7, retry twice and reopen. Verify that the completed field was skipped and its logical end is still 7. Inject a catalog failure separately.

### readiness-1-2 · Restore a failed writer before ordinary admission [egm-implementation-readiness] — Blocker

- **Affected scope** — [1031–1039](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1053–1061](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1102–1107](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1119–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — Parquet releases the failed writer. The only specified retry entry point needs the original handle.
- **Rationale** — [Same-handle retry, line 716](plan.md#bulk-write-context) cannot restore the [saved snapshot, line 773](plan.md#load-parquet-columns) on a new writer. [DataFrame::write](../../../zdf_db/src/ZdfDBTable.cc#L343) checks equal ends before allocation.
- **Resolved in** — [Recovery](plan.md#stop-on-failure-and-resume-at-the-original-position), [Step 3](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Justification** — The loader has to identify the interrupted operation before an ordinary writer can be created.
- **Review recommendation** — Add a recovery overload for bulk writer acquisition taking the schema, bindings and retained `DFWriteContext` before the usual end check. Match the original frame key, schema version and layout, validate the failed group and row, rank and ends, and allow only the interrupted tuple first. On a new load rebase the input to the requested suffix. Carry the original rank and pre-row count through repeated failure. Exclude prior accepted rows from new totals. Test fresh load after releasing the original writer on partial append and insert, including a mismatched frame.

### readiness-1-3 · Migrate two remaining callers [egm-implementation-readiness] — Blocker

- **Affected scope** — [978–985](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1017–1022](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1146–1149](plan.md#5-apply-the-common-export-rules-to-parquet-saves), [1163–1172](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Discrepancy** — The listed files include the tests, but their specific standalone direct read and obsolete save calls survive the instructions.
- **Rationale** — [ZdfStoreTest](../../../zdf_db/test/ZdfDBStoreTest.cc#L1211) still supplies `CArray[1]` and calls `own()`. [ZdfPqLoadTest](../../../zdf_pq/test/ZdfPqLoadTest.cc#L252) uses a four-argument save and `SaveResult`. Each breaks a required unit target.
- **Resolved in** — [Step 2](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [Step 5](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Justification** — Both old interfaces disappear in the planned build. An explicit change at each call site protects the existing test coverage.
- **Review recommendation** — Add `zdf/test/ZdfStoreTest.cc` to step 2. Supply `ZuCSpan` slots, copy bytes during the callback and compare the owned bytes afterwards. In step 4 change the [frame read](../../../zdf_pq/test/ZdfPqLoadTest.cc#L120) to `DFReaderContext` and the [explicit epoch](../../../zdf_pq/test/ZdfPqLoadTest.cc#L274) to `ZuDateTime`. In step 5 pass an explicit mode to `save` and inspect `DFIOContext::error` for each unsupported field.

### codebase-1-1 · Make partial prefix edits observable to recovery [egm-codebase-details] — Blocker

- **Affected scope** — [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1072–1077](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Discrepancy** — A completed gap edit can be mistaken for an invalid logical end because starts are published only after the whole row.
- **Rationale** — [Insert::finish](../../../zdf_db/src/ZdfDBTable.cc#L900) installs staged starts only on success. The completed example column has six physical rows and needs start 1 before the next end check.
- **Resolved in** — [Step 3](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Justification** — An in-memory change alone would leave the next writer reading stale catalog coordinates.
- **Review recommendation** — Apply readiness-1-1 once. Check the catalog and in-memory starts before drain completion, after reopening and after a second interrupted attempt. Require an unchanged physical count for the implicit-null case.

### codebase-1-2 · Fix standalone span dispatch and lifetime [egm-codebase-details] — Blocker

- **Affected scope** — [978–993](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1017–1022](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Discrepancy** — With direct `ReadValue` changed to the span `Value`, standalone reads select the path that dereferences a null pin argument. A direct store test also retains the old slot type.
- **Rationale** — [Series::read](../../../zdf_db/src/ZdfDBColumn.hh#L649) passes null. [read_](../../../zdf_db/src/ZdfDBColumn.hh#L695) chooses `*pins` by type. The [caller](../../../zdf_db/test/ZdfDBStoreTest.cc#L1211) still uses `own()`.
- **Resolved in** — [Step 2](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Justification** — The old type distinction protected a pointer dereference. Standalone and joined reads need valid, explicit owners once their slot types converge.
- **Review recommendation** — Alongside readiness-1-3, change step 2 to select the delivery owner explicitly. For standalone reads the operation owns a bounded batch of bytes, offsets and validation pins through callback return or cancelled-fill drain. Joined reads supply the join’s owner. Remove dispatch by equality of slot types and test both paths with raw and compressed payloads.

### codebase-1-3 · Specify dictionary carriers and limits [egm-codebase-details] — Blocker

- **Affected scope** — [1084–1101](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1126–1134](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — The numeric dictionary requirement goes beyond the supported input encodings and the current test generator.
- **Rationale** — [readDictionary](../../../zdf_pq/src/ZdfPqRead.cc#L824) parses only text. The [fixture](../../../zdf_pq/test/ZdfPqTestData.hh#L299) generates dictionaries for the symbol column.
- **Resolved in** — [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Justification** — Both tested writers used numeric dictionaries by default. Fixed-width entries can share the PLAIN decoder.
- **Applied to plan** — [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time) specifies chunk-local storage, checked body sizes, resident limits, index validation, fallback, per-row outcomes and independent Apache input. This also addresses readiness-1-6.

### codebase-1-4 · Update the unsupported-field save call [egm-codebase-details] — Blocker

- **Affected scope** — [1131–1134](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1146–1168](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Discrepancy** — The load test’s unsupported-field scenario still requires the old save signature and result union.
- **Rationale** — [The call](../../../zdf_pq/test/ZdfPqLoadTest.cc#L252) omits the mode and extracts an exception from `SaveResult`.
- **Resolved in** — [Step 5](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Justification** — Updating the persistence driver alone leaves the unit target uncompilable.
- **Review recommendation** — Apply the step 5 part of readiness-1-3. Check the unsupported field and offset in the error for each mode in `zdf_pq/test/ZdfPqLoadTest.cc`.

### readiness-1-4 · Protect reads of a partially inserted frame [egm-implementation-readiness] — Major

- **Affected scope** — [994–1002](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Discrepancy** — A new or restarted historical join may observe stable but misaligned columns between a failed insertion and its repair.
- **Rationale** — [ReadJoin](../../../zdf_db/src/ZdfDBRead.cc#L238) clips to the shortest end. After a partial insert, D A B C and A B C can yield the tuple D/A. The starts and insertion counters can remain unchanged throughout this read.
- **Resolved in** — [Read guard](plan.md#deliver-aligned-values-to-readers), [Step 2](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Justification** — A second snapshot detects changes during a read. A partial insertion can stay unchanged for the entire read.
- **Review recommendation** — Block publication by dataframe joins, indexed reads, scans and historical replay during an unresolved partial insertion. On a failed edit fail pending undelivered joins and reject new joined reads with a repair-required error. Retain the guard after final stop and check alignment on reopen. Clear it only when all ends and starts are consistent. Preserve standalone series delivery. Test a pending join, new join during drain, abandoned writer, reopened frame and successful repair.

### readiness-1-5 · Specify bulk calls and local completion progress [egm-implementation-readiness] — Major

- **Affected scope** — [1031–1056](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1115–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — The plan names operations without defining their call shapes or how a producer learns which pending rows an insert settled.
- **Rationale** — [Successful inserts](../../../zdf_pq/src/ZdfPq.cc#L382) credit earlier pending appends. [Failed stop](../../../zdf_pq/src/ZdfPq.cc#L425) does not credit the remaining tail. The accepted count alone cannot reconstruct both outcomes.
- **Resolved in** — [Declarations](plan.md#writer-acquisition-and-completion), [callback heaps](plan.md#storage-and-callback-heaps), [bulk calls](plan.md#bind-fields-once-and-refresh-each-batch), [writer progress](plan.md#bulk-write-context), [step 3](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Justification** — A caller needs an observable boundary between successful processing and local save progress.
- **Review recommendation** — Add an API table specifying `WriteSeries{destination, sourceSlot}`, `DataFrame::write(schema, bindings, ready, error)` and the recovery overload in codebase-1-5, `submit(batch, first, count, done)`, `insertAt(rank, batch, row, done)`, `retry(batch, first, count, done)` and `stop(done)`. Return false on busy admission without a callback or context change. Each admitted attempt gets one completion after input release and, on failure, drain. Expose writer-level attempted and locally completed totals separately from accepted `outRows`. Advance attempts at mutation dispatch, credit pending accepted rows through each successful insert or clean stop, and count deltas once. Assert submitted/accepted/completed of 3/3/2 for append, late insert, append, failed stop.

### readiness-1-6 · Resolve the numeric dictionary profile conflict [egm-implementation-readiness] — Major

- **Affected scope** — [1084–1101](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1126–1134](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — The signed integer journey requires numeric dictionary input while the plan excludes a wider Parquet profile.
- **Rationale** — The [journey, line 344](plan.md#load-a-signed-64-bit-parquet-column) conflicts with the [scope, line 244](plan.md#non-goals). The [footer validator](../../../zdf_pq/src/ZdfPqRead.cc#L725) and [dictionary parser](../../../zdf_pq/src/ZdfPqRead.cc#L824) admit only string dictionaries.
- **Resolved in** — [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [Step 5](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Justification** — Rejecting numeric dictionaries would exclude ordinary PyArrow and DuckDB output.
- **Applied to plan** — Q16 narrows the [non-goal](plan.md#non-goals) to allow dictionary input and output for existing types. Retain the signed integer journey and compare [dictionary and PLAIN conversions](examples.md#count-dictionary-values-by-row). The [output cases](examples.md#choose-dictionary-output-per-column) cover per-chunk selection.

### readiness-1-7 · Define a bounded CString projection [egm-implementation-readiness] — Major

- **Affected scope** — [925–931](plan.md#1-align-native-fields-projections-and-the-serial-reference), [956–960](plan.md#1-align-native-fields-projections-and-the-serial-reference), [978–985](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Discrepancy** — A length-delimited UTF-8 span need not have a trailing zero and can contain embedded zeros.
- **Rationale** — The [CString setter](../../../zf/src/ZfStruct.hh#L2064) calls `strdup`. Supplying `span.data()` directly may read beyond the value or silently truncate it.
- **Resolved in** — [Step 1](plan.md#1-align-native-fields-projections-and-the-serial-reference)
- **Author decision** — Q17 removes `CString` support in both modules. Use `String` with explicit lengths. This eliminates the proposed terminator copy and preserves embedded zeros.

### readiness-1-8 · Update persisted type expectations and peer null checks [egm-implementation-readiness] — Major

- **Affected scope** — [1108–1114](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1163–1172](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Discrepancy** — The persistence and peer checks still assume the pre-conversion width or sentinel semantics.
- **Rationale** — [CODEC](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L351) and [AAPL](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L395) require `Int128` and use its getter. [verifyMixed](../../../zdf_pq/interop/zdfpqpeer.cc#L273) expects a present signed minimum after import.
- **Resolved in** — [Step 5](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Justification** — Typed accessors depend on the declared field code. Source null normalization must survive the independent wire check.
- **Review recommendation** — Require `Int64` for imported `trade_count` in both checks, dispatch `get<Int64>` and read timestamps through `DateTime`. Preserve the independently computed checksum where values remain exact. Keep the peer’s present INT64 minimum on input, expect absence after re-export and assert zero export overflows for that already normalized null.

### codebase-1-5 · Recover on a new handle [egm-codebase-details] — Major

- **Affected scope** — [1031–1045](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1053–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1102–1106](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1119–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — A copied context lacks an acquisition path for a second load after the original writer drains.
- **Rationale** — [Ordinary admission](../../../zdf_db/src/ZdfDBTable.cc#L341) occurs before writer construction. [Importer drain](../../../zdf_pq/src/ZdfPq.cc#L425) releases its handle.
- **Resolved in** — [Recovery](plan.md#stop-on-failure-and-resume-at-the-original-position), [Step 3](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Justification** — Validating frame and source identity before mutation keeps the special admission path specific to recovery.
- **Review recommendation** — Apply readiness-1-2. Specify `DataFrame::recover(schema, bindings, savedContext, ready, error)` on the selected frame shard. Match the saved source identity and frame before calling it. A fresh load reports suffix progress only.

### codebase-1-6 · Define the binding matrix and text projection [egm-codebase-details] — Major

- **Affected scope** — [925–931](plan.md#1-align-native-fields-projections-and-the-serial-reference), [956–960](plan.md#1-align-native-fields-projections-and-the-serial-reference), [1034–1045](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Discrepancy** — Catalog compatibility, write conversion and read projection require different checks. The new path also needs safe text termination.
- **Rationale** — [Mapping](../../../zdf_db/src/ZdfDBTable.cc#L272) uses [exact field compatibility](../../../zdf_db/src/ZdfDBTable.cc#L204). That rejects the [wider source example, line 142](examples.md#apply-native-nulls-before-widening). The [CString setter](../../../zf/src/ZfStruct.hh#L2071) requires a terminated value.
- **Resolved in** — [Step 1](plan.md#1-align-native-fields-projections-and-the-serial-reference)
- **Justification** — The implementation needs explicit conversion pairs while preserving frame-open validation.
- **Resolution** — The step 1 mapping table keeps catalog matching exact. Bind integer sources after sentinel and storage checks, apply the `UInt8Vec` to `Bool` rule and use `String` for text under Q17. Reject unsupported pairs before reading values.

### codebase-1-7 · Prevent mixed rows after a partial insert [egm-codebase-details] — Major

- **Affected scope** — [994–1008](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Discrepancy** — An inactive edit flag does not guarantee that the dataframe is aligned.
- **Rationale** — [Failure cleanup](../../../zdf_db/src/ZdfDBTable.cc#L895) lowers the flag. A [shortest-end read](../../../zdf_db/src/ZdfDBRead.cc#L237) can then combine values from different tuples if the writer remains recoverable.
- **Resolved in** — [Read guard](plan.md#deliver-aligned-values-to-readers), [Step 2](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Justification** — A guard shared by all projections prevents a failed insert from exposing a mixed tuple even after an edit flag clears.
- **Review recommendation** — Apply readiness-1-4. Verify a pending and a new read during the interval between partial failure and retry. Include a projection that omits the incomplete series.

### codebase-1-8 · Report local insert progress across a mixed batch [egm-codebase-details] — Major

- **Affected scope** — [1119–1139](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — `DFWriteContext` describes acceptance but lacks the local completion signal that the importer uses today.
- **Rationale** — [Insert completion](../../../zdf_pq/src/ZdfPq.cc#L396) and [stop completion](../../../zdf_pq/src/ZdfPq.cc#L425) credit pending work at different times.
- **Resolved in** — [Writer progress](plan.md#bulk-write-context), [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Justification** — The last pending append makes the three accounting fields independently testable.
- **Review recommendation** — Apply readiness-1-5. Test that an append after a successful insert remains outside `rowsCompleted` if the subsequent drain fails, even though `outRows` includes it.

### codebase-1-9 · Assert wire order, normalized types and failed publication [egm-codebase-details] — Major

- **Affected scope** — [1163–1178](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Discrepancy** — Existing peer checks sort the rows, assume a present minimum and omit the new publication failure case. Persistence checks still require `Int128`.
- **Rationale** — [checkOutput](../../../zdf_pq/interop/zdfpqpeer.cc#L264) can hide a permutation of equal-time rows. The [late fixture](../../../zdf_pq/interop/zdfpqpeer.cc#L55) reaches the older timestamp three times with counts 3, 8, 8. Each goes before the first equal key.
- **Resolved in** — [Step 5](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Justification** — The peer must detect reordered duplicates. A controlled publication failure tests cleanup after processing has finished.
- **Review recommendation** — Apply readiness-1-8 and style-1-5. Remove sorting from `checkOutput`. Require the three late counts in wire order 8, 8, 3. Add a test-only failure at publication after close in `zdf_pq/src/ZdfPqWrite.cc`, exercised by `zdf_pq/itest/zdfpqpersistencetest.cc`. Check the original destination bytes, absence of temporary output, one completion, the original error and unchanged processed counts.

### codebase-1-10 · Exercise installed compression plugins [egm-codebase-details] — Major

- **Affected scope** — [1219–1222](plan.md#verification-plan)
- **Discrepancy** — The verification procedure omits the plugin-enabled installed run.
- **Rationale** — The [consumer](../../../packaging/tests/storage/df_db.cc#L142) skips compressed cases with an empty path. The [test README, line 163](../../../zdf_db/test/README.md#direct-text-and-bytes) specifies two environments per discovery method.
- **Resolved in** — [Verification](plan.md#verification-plan)
- **Justification** — Both plugin discovery and raw operation require a separate process in each configuration.
- **Review recommendation** — Apply style-1-2 and readiness-1-9 as one replacement. Require all four runs to pass.

### codebase-1-11 · Make shard limit configuration reproducible [egm-codebase-details] — Major

- **Affected scope** — [986–993](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1199–1207](plan.md#verification-plan), [1227–1236](plan.md#verification-plan)
- **Discrepancy** — The two public limits lack configuration keys, ranges and a reproducible rule for choosing defaults. The build guidance leaves the timing environment ambiguous.
- **Rationale** — [StoreCf](../../../zdf_db/src/ZdfDBStore.cc#L60) and [Store::init](../../../zdf_db/src/ZdfDBStore.cc#L109) carry dictionary limits. The [reader rules](live_readers.md#resolution-3--bulk-string-and-bytes-reads) call for measured defaults. The selected build is Debug.
- **Resolved in** — [Step 2](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [Verification](plan.md#verification-plan)
- **Justification** — A named, reproducible workload makes a measured default testable without reconfiguring the build.
- **Review recommendation** — In step 2 propose `readBytes` in 1…UINT64_MAX and `readFills` in 1…UINT32_MAX per shard. Reuse the wide checked configuration parser and pass both through `Store::dbCf` and `Store::init`. With explicit test limits, measure peak charged bytes including descriptors and simultaneous fills for two concurrent 1,024-row reads of 32 distinct direct columns with 4,093-byte values, plus the narrow and cancellation cases. Use the maximum observed requirements as candidate defaults, record exact values and require success at the limit and a drained error one unit below. Apply style-1-6 for timing. The sizing inputs are proposals. No defaults have been measured.

### style-1-1 · Define historical consistency at the requested position [egm-style] — Major

- **Affected scope** — [1024–1027](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Discrepancy** — “Unchanged historical row identity” can require the row that occupied the position before insertion.
- **Rationale** — An insertion at position zero can replace the row there. The [historical join rule](live_readers.md#q4--historical-cursor-check) requires aligned fields from the post-edit position.
- **Resolved in** — [Step 2](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)
- **Justification** — CALIBRATE. The acceptance condition should check field alignment at the requested position.
- **Review recommendation** — Replace “unchanged historical row identity across the delayed join” with “all fields matching a fresh post-edit read at the requested position, repeating any affected keyed lookup”.

### style-1-2 · Run the installed plugins [egm-style] — Major

- **Affected scope** — [1218–1222](plan.md#verification-plan)
- **Discrepancy** — The proposed installed SDK runs leave `ZDF_LIBDIR` unset and then claim to verify plugin resolution.
- **Rationale** — The [consumer](../../../packaging/tests/storage/df_db.cc#L98) uses only Raw when [the variable is unset](../../../packaging/tests/storage/df_db.cc#L142). An installation missing every compression plugin could pass.
- **Resolved in** — [Verification](plan.md#verification-plan)
- **Justification** — CALIBRATE. The verification claim requires executing compressed paths.
- **Review recommendation** — Replace the SDK run instructions with “For both CMake discovery and pkg-config, build `df` and run `ctest -R '^installed-df$'` twice in separate processes. First unset `ZDF_LIBDIR` for Raw. Then set it to the installed plugin directory and verify compressed round trips. For pkg-config put the prefix’s pkg-config directory on `PKG_CONFIG_PATH`.” Follow the [SDK test instructions, line 163](../../../zdf_db/test/README.md#direct-text-and-bytes).

### readiness-1-9 · Use the SDK build target and CTest name [egm-implementation-readiness] — Nit

- **Affected scope** — [1218–1222](plan.md#verification-plan)
- **Discrepancy** — The verification text blurs the executable target and test name and omits the compressed run.
- **Rationale** — [Storage consumer CMake](../../../packaging/tests/storage/CMakeLists.txt#L13) distinguishes target `df` from test `installed-df`.
- **Resolved in** — [Verification](plan.md#verification-plan)
- **Justification** — Using the actual executable target lets both consumer configurations build before CTest starts.
- **Review recommendation** — Apply the SDK correction in style-1-2. Use `cmake --build <consumer-build> --target df`, then `ctest --test-dir <consumer-build> -R '^installed-df$' --no-tests=error` for each environment.

### style-1-3 · Count failures per attempt [egm-style] — Nit

- **Affected scope** — [1073–1076](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Discrepancy** — “One stop and error path” leaves callback cardinality unclear when a retry also fails.
- **Rationale** — [The lifecycle, line 711](plan.md#bulk-write-context) applies separately to each failed attempt.
- **Resolved in** — [Step 3](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)
- **Justification** — The second failure creates a second notification obligation.
- **Review recommendation** — Replace “one stop and error path” with “one stop per component and one dataframe error callback per failed attempt”.

### style-1-4 · Distinguish diagnostics from fatal events [egm-style] — Nit

- **Affected scope** — [1123–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Discrepancy** — “Return the first original event” could include an earlier nonfatal decimal diagnostic.
- **Rationale** — The [loader contract, line 768](plan.md#load-parquet-columns) separates conversion diagnostics from the first fatal exception.
- **Resolved in** — [Step 4](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
- **Justification** — A successful import may already have delivered nonfatal diagnostics.
- **Review recommendation** — Replace the final sentence with “After the final drain deliver one `LoadReport` with the first fatal exception in `DFIOContext::error` or `void` on success.”

### style-1-5 · Identify which failure tests are new [egm-style] — Nit

- **Affected scope** — [1167–1169](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Discrepancy** — “Retain” implies the invalid export mode and publication failure cases exist today.
- **Rationale** — The [native save fixture](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L447) tests an unsupported integer and an invalid codec. The new mode is absent.
- **Resolved in** — [Step 5](plan.md#5-apply-the-common-export-rules-to-parquet-saves)
- **Justification** — CALIBRATE. The implementer needs to know which fixtures to add.
- **Review recommendation** — Replace “Retain separate invalid mode, invalid codec and I/O failure tests proving a prior file survives” with “Keep the invalid codec test. Add invalid export mode and publication failure tests. Verify each preserves the prior destination byte for byte.”

### style-1-6 · Specify what the selected build can measure [egm-style] — Nit

- **Affected scope** — [1199–1201](plan.md#verification-plan), [1231–1236](plan.md#verification-plan)
- **Discrepancy** — The plan requests high-percentile timing and optimized comparisons without naming a percentile or separating Debug measurements from Release claims.
- **Rationale** — The [build constraints](../../../skills/build-and-test/SKILL.md) retain the selected configuration. [Testing guidance, line 122](../../../docs/testing.md#build-and-run) requires matching Release builds for performance comparisons.
- **Resolved in** — [Verification](plan.md#verification-plan)
- **Justification** — CALIBRATE. A named percentile and build scope make measurements reproducible.
- **Review recommendation** — Replace “high-percentile shard turn duration” with “p99 shard turn duration”. State “Collect functional, resource and diagnostic timing measurements in the selected Debug build. Defer speed claims to matching Release runs with compiler, CPU, affinity and heap tuning recorded.”

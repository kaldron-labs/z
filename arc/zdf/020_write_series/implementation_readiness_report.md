# Implementation readiness review

**Round 1 • 2026-12-18 • Stage 9 only**

**Final disposition** — All 11 groups of findings have been addressed
in the [implementation plan](plan.md#detailed-implementation-plan).
The register preserves the original assessment. This was a design
review. Implementation and runtime verification remain pending.

**Round 1 decision** — Resolve the blocking issues before implementation.
The [Detailed Implementation Plan](plan.md#detailed-implementation-plan)
covers lines 903–1238 of the reviewed revision. The most consequential
risk is a retry that rejects an already completed prefix edit. The
reviewers also found a missing path for restoring a writer, a null
pointer risk in standalone reads, incompatible dictionary requirements
and callers that would fail to compile.

Three independent reviewers used fresh contexts and the 27 linked
workspace files as their baseline. All completed. No builds ran.
The findings and line numbers below refer to the original reviewed
revision. After the review, [writer and file checks](parquet_dictionaries.md)
led to a [plan change](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)
for readiness-1-6 and codebase-1-3. The [annotated findings](goldfish_review_report.md)
record the changes and link to the corresponding implementation steps.

| Reviewer | Standard | Status | Blocker | Major | Nit |
| --- | --- | --- | ---: | ---: | ---: |
| Implementation readiness | EGM implementation readiness | Completed | 3 | 5 | 1 |
| Codebase details | EGM implementation readiness | Completed | 4 | 7 | 0 |
| Style | EGM style reviewer instructions | Completed | 0 | 2 | 4 |
| Total observations | | | 7 | 14 | 5 |

## Work to resolve

The rows below group overlapping observations. The register retains
each reviewer's severity. A group takes the highest reported severity.

| Priority | Work | Finding IDs |
| --- | --- | --- |
| Blocker | Publish completed prefix changes before recovery and handle a failed catalog update. | readiness-1-1, codebase-1-1 |
| Blocker | Allow a fresh loader to recover from a saved context before equal-end admission. | readiness-1-2, codebase-1-5 |
| Blocker | Give standalone span reads an owner and migrate the remaining direct caller. | readiness-1-3, codebase-1-2 |
| Blocker | Make the numeric dictionary test agree with the supported profile. | readiness-1-6, codebase-1-3 |
| Blocker | Migrate the save call and error checks in the loader unit suite. | readiness-1-3, codebase-1-4 |
| Major | Block torn reads during a failed insert and specify the post-edit read assertion. | readiness-1-4, codebase-1-7, style-1-1 |
| Major | Define bulk calls, local save progress and error notifications. | readiness-1-5, codebase-1-8, style-1-3, style-1-4 |
| Major | Separate binding from catalog matching and remove the need for terminated text under Q17. | readiness-1-7, codebase-1-6 |
| Major | Check imported types, nulls, equal-key order and failed publication. | readiness-1-8, codebase-1-9, style-1-5 |
| Major | Run the installed SDK consumer with plugins enabled as well as disabled. | readiness-1-9, codebase-1-10, style-1-2 |
| Major | Specify shard limit configuration, sizing and build-specific measurements. | codebase-1-11, style-1-6 |

## Finding register

### readiness-1-1 · Publish completed start changes before retry

**Blocker** · egm-implementation-readiness · [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1073–1077](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)

A successful insert into an implicit prefix can leave a stale series start when a later field fails.

In the [prefix case](examples.md#one-row-three-different-series-offsets), the start must move from 4 to 1 while the physical count grows from 2 to 6. [Apply](../../../zdf_db/src/ZdfDBTable.cc#L857) stages starts, [catalog save](../../../zdf_db/src/ZdfDBTable.cc#L792) follows all fields, and [finish](../../../zdf_db/src/ZdfDBTable.cc#L895) publishes them only on success. The old start yields 10. The retry rule permits 6 or 7.

### readiness-1-2 · Restore a failed writer before ordinary admission

**Blocker** · egm-implementation-readiness · [1031–1039](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1053–1061](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1102–1107](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1119–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

Parquet releases the failed writer. The only specified retry entry point needs the original handle.

[Same-handle retry, line 716](plan.md#bulk-write-context) cannot restore the [saved snapshot, line 773](plan.md#load-parquet-columns) on a new writer. [DataFrame::write](../../../zdf_db/src/ZdfDBTable.cc#L343) checks equal ends before allocation.

### readiness-1-3 · Migrate two remaining callers

**Blocker** · egm-implementation-readiness · [978–985](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1017–1022](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1146–1149](plan.md#5-apply-the-common-export-rules-to-parquet-saves), [1163–1172](plan.md#5-apply-the-common-export-rules-to-parquet-saves)

The listed files include the tests, but their specific standalone direct read and obsolete save calls survive the instructions.

[ZdfStoreTest](../../../zdf_db/test/ZdfDBStoreTest.cc#L1211) still supplies `CArray[1]` and calls `own()`. [ZdfPqLoadTest](../../../zdf_pq/test/ZdfPqLoadTest.cc#L252) uses a four-argument save and `SaveResult`. Each breaks a required unit target.

### codebase-1-1 · Make partial prefix edits observable to recovery

**Blocker** · egm-codebase-details · [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1072–1077](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)

A completed gap edit can be mistaken for an invalid logical end because starts are published only after the whole row.

[Insert::finish](../../../zdf_db/src/ZdfDBTable.cc#L900) installs staged starts only on success. The completed example column has six physical rows and needs start 1 before the next end check.

### codebase-1-2 · Fix standalone span dispatch and lifetime

**Blocker** · egm-codebase-details · [978–993](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1017–1022](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)

With direct `ReadValue` changed to the span `Value`, standalone reads select the path that dereferences a null pin argument. A direct store test also retains the old slot type.

[Series::read](../../../zdf_db/src/ZdfDBColumn.hh#L649) passes null. [read_](../../../zdf_db/src/ZdfDBColumn.hh#L695) chooses `*pins` by type. The [caller](../../../zdf_db/test/ZdfDBStoreTest.cc#L1211) still uses `own()`.

### codebase-1-3 · Specify dictionary carriers and limits

**Blocker** · egm-codebase-details · [1084–1101](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1126–1134](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

The numeric dictionary requirement goes beyond the supported input encodings and the current test generator.

[readDictionary](../../../zdf_pq/src/ZdfPqRead.cc#L824) parses only text. The [fixture](../../../zdf_pq/test/ZdfPqTestData.hh#L299) generates dictionaries for the symbol column.

### codebase-1-4 · Update the unsupported-field save call

**Blocker** · egm-codebase-details · [1131–1134](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1146–1168](plan.md#5-apply-the-common-export-rules-to-parquet-saves)

The load test’s unsupported-field scenario still requires the old save signature and result union.

[The call](../../../zdf_pq/test/ZdfPqLoadTest.cc#L252) omits the mode and extracts an exception from `SaveResult`.

### readiness-1-4 · Protect reads of a partially inserted frame

**Major** · egm-implementation-readiness · [994–1002](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)

A new or restarted historical join may observe stable but misaligned columns between a failed insertion and its repair.

[ReadJoin](../../../zdf_db/src/ZdfDBRead.cc#L238) clips to the shortest end. After a partial insert, D A B C and A B C can yield the tuple D/A. The starts and insertion counters can remain unchanged throughout this read.

### readiness-1-5 · Specify bulk calls and local completion progress

**Major** · egm-implementation-readiness · [1031–1056](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1115–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

The plan names operations without defining their call shapes or how a producer learns which pending rows an insert settled.

[Successful inserts](../../../zdf_pq/src/ZdfPq.cc#L382) credit earlier pending appends. [Failed stop](../../../zdf_pq/src/ZdfPq.cc#L425) does not credit the remaining tail. The accepted count alone cannot reconstruct both outcomes.

### readiness-1-6 · Resolve the numeric dictionary profile conflict

**Major** · egm-implementation-readiness · [1084–1101](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1126–1134](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

The signed integer journey requires numeric dictionary input while the plan excludes a wider Parquet profile.

The [journey, line 344](plan.md#load-a-signed-64-bit-parquet-column) conflicts with the [scope, line 244](plan.md#non-goals). The [footer validator](../../../zdf_pq/src/ZdfPqRead.cc#L725) and [dictionary parser](../../../zdf_pq/src/ZdfPqRead.cc#L824) admit only string dictionaries.

### readiness-1-7 · Define a bounded CString projection

**Final disposition** — Q17 removes `CString` from both modules.
The original risk below explains why `String` retains an explicit length.

**Major** · egm-implementation-readiness · [925–931](plan.md#1-align-native-fields-projections-and-the-serial-reference), [956–960](plan.md#1-align-native-fields-projections-and-the-serial-reference), [978–985](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)

A length-delimited UTF-8 span need not have a trailing zero and can contain embedded zeros.

The [CString setter](../../../zf/src/ZfStruct.hh#L2064) calls `strdup`. Supplying `span.data()` directly may read beyond the value or silently truncate it.

### readiness-1-8 · Update persisted type expectations and peer null checks

**Major** · egm-implementation-readiness · [1108–1114](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1163–1172](plan.md#5-apply-the-common-export-rules-to-parquet-saves)

The persistence and peer checks still assume the pre-conversion width or sentinel semantics.

[CODEC](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L351) and [AAPL](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L395) require `Int128` and use its getter. [verifyMixed](../../../zdf_pq/interop/zdfpqpeer.cc#L273) expects a present signed minimum after import.

### codebase-1-5 · Recover on a new handle

**Major** · egm-codebase-details · [1031–1045](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1053–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple), [1102–1106](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time), [1119–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

A copied context lacks an acquisition path for a second load after the original writer drains.

[Ordinary admission](../../../zdf_db/src/ZdfDBTable.cc#L341) occurs before writer construction. [Importer drain](../../../zdf_pq/src/ZdfPq.cc#L425) releases its handle.

### codebase-1-6 · Define the binding matrix and text projection

**Major** · egm-codebase-details · [925–931](plan.md#1-align-native-fields-projections-and-the-serial-reference), [956–960](plan.md#1-align-native-fields-projections-and-the-serial-reference), [1034–1045](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)

Catalog compatibility, write conversion and read projection require different checks. The new path also needs safe text termination.

[Mapping](../../../zdf_db/src/ZdfDBTable.cc#L272) uses [exact field compatibility](../../../zdf_db/src/ZdfDBTable.cc#L204). That rejects the [wider source example, line 142](examples.md#apply-native-nulls-before-widening). The [CString setter](../../../zf/src/ZfStruct.hh#L2071) requires a terminated value.

### codebase-1-7 · Prevent mixed rows after a partial insert

**Major** · egm-codebase-details · [994–1008](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1051–1062](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)

An inactive edit flag does not guarantee that the dataframe is aligned.

[Failure cleanup](../../../zdf_db/src/ZdfDBTable.cc#L895) lowers the flag. A [shortest-end read](../../../zdf_db/src/ZdfDBRead.cc#L237) can then combine values from different tuples if the writer remains recoverable.

### codebase-1-8 · Report local insert progress across a mixed batch

**Major** · egm-codebase-details · [1119–1139](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

`DFWriteContext` describes acceptance but lacks the local completion signal that the importer uses today.

[Insert completion](../../../zdf_pq/src/ZdfPq.cc#L396) and [stop completion](../../../zdf_pq/src/ZdfPq.cc#L425) credit pending work at different times.

### codebase-1-9 · Assert wire order, normalized types and failed publication

**Major** · egm-codebase-details · [1163–1178](plan.md#5-apply-the-common-export-rules-to-parquet-saves)

Existing peer checks sort the rows, assume a present minimum and omit the new publication failure case. Persistence checks still require `Int128`.

[checkOutput](../../../zdf_pq/interop/zdfpqpeer.cc#L264) can hide a permutation of equal-time rows. The [late fixture](../../../zdf_pq/interop/zdfpqpeer.cc#L55) reaches the older timestamp three times with counts 3, 8, 8. Each goes before the first equal key.

### codebase-1-10 · Exercise installed compression plugins

**Major** · egm-codebase-details · [1219–1222](plan.md#verification-plan)

The verification procedure omits the plugin-enabled installed run.

The [consumer](../../../packaging/tests/storage/df_db.cc#L142) skips compressed cases with an empty path. The [test README, line 163](../../../zdf_db/test/README.md#direct-text-and-bytes) specifies two environments per discovery method.

### codebase-1-11 · Make shard limit configuration reproducible

**Major** · egm-codebase-details · [986–993](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits), [1199–1207](plan.md#verification-plan), [1227–1236](plan.md#verification-plan)

The two public limits lack configuration keys, ranges and a reproducible rule for choosing defaults. The build guidance leaves the timing environment ambiguous.

[StoreCf](../../../zdf_db/src/ZdfDBStore.cc#L60) and [Store::init](../../../zdf_db/src/ZdfDBStore.cc#L109) carry dictionary limits. The [reader rules](live_readers.md#resolution-3--bulk-string-and-bytes-reads) call for measured defaults. The selected build is Debug.

### style-1-1 · Define historical consistency at the requested position

**Major** · egm-style · [1024–1027](plan.md#2-make-live-delivery-and-historical-reads-safe-across-edits)

“Unchanged historical row identity” can require the row that occupied the position before insertion.

An insertion at position zero can replace the row there. The [historical join rule](live_readers.md#q4--historical-cursor-check) requires aligned fields from the post-edit position.

### style-1-2 · Run the installed plugins

**Major** · egm-style · [1218–1222](plan.md#verification-plan)

The proposed installed SDK runs leave `ZDF_LIBDIR` unset and then claim to verify plugin resolution.

The [consumer](../../../packaging/tests/storage/df_db.cc#L98) uses only Raw when [the variable is unset](../../../packaging/tests/storage/df_db.cc#L142). An installation missing every compression plugin could pass.

### readiness-1-9 · Use the SDK build target and CTest name

**Nit** · egm-implementation-readiness · [1218–1222](plan.md#verification-plan)

The verification text blurs the executable target and test name and omits the compressed run.

[Storage consumer CMake](../../../packaging/tests/storage/CMakeLists.txt#L13) distinguishes target `df` from test `installed-df`.

### style-1-3 · Count failures per attempt

**Nit** · egm-style · [1073–1076](plan.md#3-submit-bound-columns-and-resume-a-failed-tuple)

“One stop and error path” leaves callback cardinality unclear when a retry also fails.

[The lifecycle, line 711](plan.md#bulk-write-context) applies separately to each failed attempt.

### style-1-4 · Distinguish diagnostics from fatal events

**Nit** · egm-style · [1123–1125](plan.md#4-decode-parquet-columns-and-feed-one-frame-at-a-time)

“Return the first original event” could include an earlier nonfatal decimal diagnostic.

The [loader contract, line 768](plan.md#load-parquet-columns) separates conversion diagnostics from the first fatal exception.

### style-1-5 · Identify which failure tests are new

**Nit** · egm-style · [1167–1169](plan.md#5-apply-the-common-export-rules-to-parquet-saves)

“Retain” implies the invalid export mode and publication failure cases exist today.

The [native save fixture](../../../zdf_pq/itest/zdfpqpersistencetest.cc#L447) tests an unsupported integer and an invalid codec. The new mode is absent.

### style-1-6 · Specify what the selected build can measure

**Nit** · egm-style · [1199–1201](plan.md#verification-plan), [1231–1236](plan.md#verification-plan)

The plan requests high-percentile timing and optimized comparisons without naming a percentile or separating Debug measurements from Release claims.

The [build constraints](../../../skills/build-and-test/SKILL.md) retain the selected configuration. [Testing guidance, line 122](../../../docs/testing.md#build-and-run) requires matching Release builds for performance comparisons.

## Reviewed revision

The SHA-256 of [plan.md](plan.md) was
`005a896745e59b934d587bd1adb5d2b7ce8987ddd4d8a356f6236c5a0d3836f7`.
The linked design decisions informed the review. Stages 5–8 were outside
the selected scope. The [resolution record](goldfish_review_report.md)
links the original blockers and major findings to the revised plan.

# Removal audit

Checked the [plan](plan.md) against the checkout, including untracked
ZdfArrow sources. Compared the affected code with the starting tree at
`91360692de`, local changes present on entry, and the historical block
access path at `4af6577dc`. The archive intentionally names old APIs.

## Reproducible checks

Run in the repository root. The first search found 156 lines in the
baseline. The three working-tree searches returned no matches.

```sh
p='\b(m_lastBlkData|pendingBlk|PendingParams|PendingCmp|PendingMap|PendingIndex|PendingRows|PendingState|m_pendingSaves|m_afterSaves|m_pendingRows|DFReadDoneFn|ExportMode|retryOffset|retryable|WriteLayout|WriteField|ZuVArray|indexReleases|FailPublish)\b|DFWriter::(submit|retry)\b|DataFrame::recover\b'
git grep -nE "$p" 91360692de -- zdf zdf_pq | wc -l
rg -n "$p" zdf zdf_pq zdf_arrow
rg -n 'pendingAdds|pendingFinds|pendingErases|pendingCompares|pendingIndices|indexReleases|test\.saves|m_temp\b|FailPublish' zdf zdf_pq zdf_arrow
rg 'ZdfArrow::(RecordBatch|Schema|Field|Array)\b|m_pendingSaves|m_pendingRows|m_afterSaves|DFReadDoneFn|DFWriter::(submit|retry)|DataFrame::recover|\bExportMode\b|\bFailPublish\b' --glob '!arc/**'
```

## Behavioral review

| Area | Removed | Replacement and remaining uses |
| --- | --- | --- |
| [Zf columns](../../../zdf/src/ZdfTable.hh) | Borrowed tuple-view construction, missing-owner success case | Owned capacity and checked published length. Missing owners abort in subprocess tests. Zf tuple reflection still supports vectors. |
| [Arrow API](../../../zdf_arrow/src/ZdfArrow.hh) | Public Schema, SchemaRef, Field, owned Array, Columns, RecordBatch, intermediate owned records | Field metadata, native columns and borrowed views. Wire names and the independent Apache peer still refer to RecordBatch. |
| [Arrow conversion](../../../zdf_arrow/src/ZdfArrowConvert.cc) | Fixed Int32 index conversion and per-row validity prepass | Typed index bindings and validity checks during conversion. |
| [Arrow dictionaries](../../../zdf_arrow/src/ZdfArrowDictionary.cc) | Preceding-field scans, linear dictionary lookups, temporary label collections, copying the prior label bytes on growth, comparing labels for every write | Bound slots, ID hash, stable label storage and [writer counts and resets](../../../zdf_arrow/src/ZdfArrowStream.cc). |
| [Zdf mapping](../../../zdf_db/src/ZdfDBTable.cc) | View union, vector getter, unused scalar getter row parameter, untyped batch arguments, per-row insert type switches | Typed ranges and bound validation, staging and edits. Scalar tuple getters remain. |
| [Zdf writer](../../../zdf_db/src/ZdfDBTable.hh) | Untyped submit, retry, recover, untyped rank, saved writer snapshot and layout, recovery and insert-retry tests, compatibility aliases | Native positional write, typed insertAt and ordinary acquisition for known appends. The series submit helper sends a block saga. |
| [Progress](../../../zdf/src/ZdfTypes.hh) | Context fields retryOffset, retryable, rank, preRows, partial, key, version, layout | at, position, block, series, ends and inherited I/O progress. Rank and pre-edit length are private to active edits. |
| [Series](../../../zdf_db/src/ZdfDBColumn.hh) | Separate last payload, pending row index and hash, direct-only pending lookup, series save counter, deferred edit slot | Indexed payload with matching eviction. Edits proceed directly to editSealed. Rolled saves submit immediately. Reader pending state tracks cold reads. |
| [Save probes](../../../zdf_db/test/ZdfOpenFailureTest.cc) | Pending-index instrumentation and intercepted save-count assertions | Check occupied owner slots, exactly one stop, pin balance, late failure and callback disposal. |
| [Parquet load](../../../zdf_pq/src/ZdfPq.cc) | Vector tuple factory, restart, saved writer, failed-row skip, extra failure outcome, writer-wide policy, dead restart fixture branches | Per-key positions, source ordinals, per-slot policies and accepted outcomes. The scalar benchmark control remains test-only. |
| [Parquet pages](../../../zdf_pq/src/ZdfPqRead.cc) | Per-cell decoder dispatch and duplicate expanded-size check | Bound ranges with page limits and expansion validation. |
| [Parquet output](../../../zdf_pq/src/ZdfPqWrite.cc) | Per-row encoder dispatch, temporary path, rename, cleanup, FailPublish and preservation tests | Bound ranges and direct destination writes. A failure may leave an incomplete output file. |

## Stop ordering

The baseline counter also delayed edits. Restoring tail-only completion
exposed a race when the tail succeeded first and a rollover failed later.
The writer now shares one `SaveDrain` object with its overlapping save
callbacks. Stop releases the writer's reference. The last release calls
`savedBlk()` on the series shard. This preserves a wait for outstanding
callbacks at stop. It adds no numeric save counter, deferred edit, queued
block or per-block lookup. A tail-only save needs no extra owner. The
reverse-order fixture exercises this difference from the historical path.

# Goldfish Annotated Review Report

**Target** [arc/zdf/004_runtime/plan.md](plan.md#detailed-implementation-plan), lines 690–1177, 2026-12-15 revision

**Status** Awaiting author decisions. No plan edits applied.

## Prioritized findings and suggestions

The [readiness report](implementation_readiness_report.md) is the source
of the findings and their severity. Each block below proposes the exact
text to insert or replace at the stated location. Overlapping findings
share one edit. The implementation steps retain their existing numbering.

### 1. Order open completion behind database failure · Blocker

* **Reviewers** readiness-2-1, codebase-2-1, style-2-2
* **Affected scope** [Steps 2 and 5](plan.md#milestone-1--create-write-and-reopen-by-key), lines 769–772 and 823–829, step 9 at 919–925 and step 18 at 1107–1115.
* **Discrepancy** Admission can stop while a pending lookup or scan still publishes state.
* **Rationale** A failed [select](../../../zdb/src/Zdb.hh#L2411-L2423) queues failure before sending ordinary completion. A partial index can produce an incorrect upgrade boundary.
* **AI suggestion** PROPOSE FIX
* **Justification** Ordering completion through [DB::run](../../../zdb/src/Zdb.hh#L2017-L2025) lets the application observe deactivation first. A distinct activation per run prevents late callbacks from joining a later run. This preserves the decision to keep Zdb unchanged.
* **Proposed edit** Append to step 2 and apply this rule throughout steps 5 and 9.

> Give each Store activation a shared cancellation flag. Capture that
> activation in all startup scans, opens, waiters and index loads.
> In the application down callback, invalidate it before posting any
> shard work. Post scan completion through `DB::run` behind any queued
> failure, then back to the owner shard. Check the captured activation
> before publishing a maximum ID or index, acting on a miss, committing
> a mutation or returning success. Keep partial results private.
> On each shard stop admission and settle the active requests and waiters
> once through the same exit path. Release claims without starting the
> next request. Late callbacks only release their outstanding references.
> Drain those references before `Store::final`.

Replace lines 1111–1115 in step 18.

> Extend `FaultTbl` to fail a startup ID scan, a catalog lookup and a
> block-index scan after one result. Run the database and shard on
> separate workers. Hold a second open and release a late callback.
> Check `downFn(db, true)`, one failure per pending request, no published
> partial index, no insert or changed start from the failed query, no
> restart and a clean drain. Test an ordinary miss separately. Leave
> Zdb's public callbacks and failure handling unchanged.

### 2. Reuse the existing Zf API · Major

* **Reviewers** readiness-2-6, codebase-2-2, style-2-1
* **Affected scope** [Milestone 1](plan.md#milestone-1--create-write-and-reopen-by-key), lines 713–742 and step 20 at 1139–1140.
* **Discrepancy** The plan asks for another span builder and preservation of formatting.
* **Rationale** The [typed builder](../../../zf/src/ZfTuple.hh#L372-L380) already delegates to the span builder. [Factory fields](../../../zf/src/ZfFactoryData.hh#L100-L135) carry storage precision without presentation settings.
* **AI suggestion** PROPOSE FIX
* **Justification** The application needs its original schema for native objects. Saving a tuple definition does not change that binding.
* **Proposed edit** Delete lines 1139–1140. Replace lines 713–742 with the following.

> **Verify the existing Zf conversion.** Use `ZfMkFactory(schema->fields)`
> for a portable definition of a native layout. The typed overload uses
> the same builder with the selected tuple facet. Finish the factory
> after any additions and before saving, publishing or allocating.
> Bind native rows to their original schema and runtime tuples to their
> actual factory. A key-only open uses the restored factory.
>
> Run `ZfTupleTest` to check typed and span conversion, shared nested
> schemas, aliases, constants, map ownership and runtime access after
> the source goes away. Verify the saved definition preserves storage
> precision and series roles. Omit presentation settings and native
> predicates from factory metadata. Verify application
> formatting changes leave an existing catalog untouched.

### 3. State the nested schema contract · Major

* **Reviewer** codebase-2-3
* **Affected scope** [Step 5](plan.md#milestone-1--create-write-and-reopen-by-key), lines 835–837. Item 2 replaces lines 730–734.
* **Discrepancy** A finished factory bypasses the conversion checks.
* **Rationale** The [manual builder](../../../zf/src/ZfTuple.cc#L90-L95) expects finished nested factories. The [serializer](../../../zf/src/ZfFactoryData.cc#L236-L258) relies on acyclic input.
* **AI suggestion** PROPOSE FIX
* **Justification** The DAG requirement applies to all supplied schemas. No duplicate traversal is required.
* **Proposed edit** Insert after the reference to schema comparison in step 5.

> Require a DAG of schemas. A supplied factory must already be finished
> with valid nested factories. During conversion Zf follows each
> `ZfVFieldUDT::schema` and reuses shared nested schemas. Route missing
> schema and cycle errors through the open failure path before mutation,
> including errors in non-series fields of the definition being saved.

### 4. Make the time fixtures compile · Major

* **Reviewer** Clang fixture probe
* **Affected scope** [Step 7](plan.md#milestone-1--create-write-and-reopen-by-key), lines 877–883 and step 17 at 1084–1088.
* **Discrepancy** Instantiating native schemas fails with the current date literals.
* **Rationale** The [constant getter](../../../zf/src/ZfStruct.hh#L2824-L2831) cannot implicitly convert those literals to `ZuTime`.
* **AI suggestion** PROPOSE FIX
* **Justification** Both builders restored the same seconds and zero nanoseconds from slot 1 with numeric defaults.
* **Proposed edit** Insert before line 877.

> In the migrated time fixtures use `Deflt<1546300800>` for 2019-01-01
> UTC in `ZdfStoreTest.cc` and `Deflt<1577836800>` for 2020-01-01 UTC
> when migrating `ZdfFloatTest.cc` in step 17. Check seconds and zero
> nanoseconds after restoring each factory. Cover an absent default,
> explicit Unix zero and the earliest of two declared defaults separately.

### 5. Reject malformed catalog records after a full scan · Major

* **Reviewer** Catalog probe, round 1 finding 5
* **Affected scope** [Steps 5 and 7](plan.md#milestone-1--create-write-and-reopen-by-key), lines 831–838 and 885–895.
* **Discrepancy** The scanner accepted 641 of 641 bytes after `type` became `xype`, silently changing the second field's sign.
* **Rationale** [Unknown keys are skipped](../../../zf/src/ZfStruct.cc#L338-L363). The field type index defaults to zero.
* **AI suggestion** PROPOSE FIX
* **Justification** The probe reproduced the valid bytes exactly after load. The malformed bytes differed on reprint. This checks the expected structure of text emitted by Zdf. It cannot detect a change to another valid canonical record. The check applies solely to catalog bytes, independently of how the application formats a row.
* **Proposed edit** Replace the first three lines of step 5's second paragraph through “saved by Zf” and keep the comparison on a hit.

> Save only native text that loads into a fresh factory at its final
> address and prints back byte for byte using the same Zf defaults.
> Apply that check on every catalog load. Require a nonempty full scan
> and a finished factory. Catch `ZeException` and fail before mutation.
> Verify stable reprinting across processes for maps, defaults, aliases
> and shared nested schemas. In step 7 corrupt the second field's
> `type` key to `xype` with type zero of the opposite sign. Require a
> key-only open to fail without writes.

### 6. Validate the actual output fields · Major

* **Reviewer** codebase-2-5
* **Affected scope** [Step 16](plan.md#milestone-3--read-and-follow-mixed-columns), lines 1062–1067 and step 13 at 1003–1006.
* **Discrepancy** A callable setter can do nothing.
* **Rationale** A [getter-only native field](../../../zf/src/ZfStruct.hh#L2459-L2461) has a setter while its portable copy is writable.
* **AI suggestion** PROPOSE FIX
* **Justification** The access decision depends on the destination and the direction of the operation.
* **Proposed edit** Add to step 4 after line 814 for use in steps 13 and 16.

> Before any output load, require `field->writable` for each selected
> destination on the bound object schema. A setter pointer alone is
> insufficient. Permit a getter-only source to supply a write. Test
> reading that column into a runtime tuple and rejecting the getter-only
> destination before I/O.

### 7. Check every local commit · Major

* **Reviewers** readiness-2-3, codebase-2-4
* **Affected scope** [Steps 5 and 9](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts), lines 839–843 and 919–925.
* **Discrepancy** A non-null callback row can still fail local commit.
* **Rationale** [Abort](../../../zdb/src/Zdb.cc#L2438-L2484) restores transaction metadata. The payload may retain the proposed changes.
* **AI suggestion** PROPOSE FIX
* **Justification** A retry through the cache must observe the same accepted state as a reopen.
* **Proposed edit** Replace “Check the update callback before committing” in step 9 and cross-reference this rule from step 5.

> For every catalog or component mutation require a callback row and
> a successful local `commit()` inside that callback. Preserve the old
> version, factory bytes and starts before changing an update row. Restore
> them on rejection while the row is retained. Stop further inserts and
> fail the open once. Keep earlier accepted inserts for retry. Inject
> rejection at each step and compare a cached retry and a fresh reopen.

### 8. Protect a live layout · Major

* **Reviewer** readiness-2-2
* **Affected scope** [Step 9](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts), lines 910–925 and step 6 at 845–855.
* **Discrepancy** Two callers requesting 1.1 can expose and then replace a stored 1.0 layout.
* **Rationale** Serializing opens does not retire users of a completed open.
* **AI suggestion** PROPOSE FIX
* **Justification** Rejecting a busy upgrade follows the [startup rule](plan.md#4-which-version-changes-preserve-history) and needs no live invalidation or waiting.
* **Proposed edit** Insert before line 919.

> On the owner shard reject a higher-minor catalog update while any
> handle, binding, row or operation still uses the old entry. Exclude
> the current open and queued requests from this user count. Apply the
> rule even when only the minor changes. After release allow an identical
> series list to advance the minor with unchanged starts. Test both
> orders of 1.1 find-only and create against stored 1.0. Retry the
> rejected upgrade after all old users drain.

### 9. Make object reads and ownership explicit in milestone 1 · Major

* **Reviewer** readiness-2-4
* **Affected scope** [Steps 4, 6 and 7](plan.md#milestone-1--create-write-and-reopen-by-key), lines 815–819, 845–855, 870–875 and step 16 at 1062–1071.
* **Discrepancy** The first handoff needs object delivery and safe destruction before the selection API is complete.
* **Rationale** A [tuple borrows its schema](../../../zf/src/ZfTuple.hh#L48-L69). Direct operations can outlive an application handle.
* **AI suggestion** PROPOSE FIX
* **Justification** One finite read contract supports all three processes without implementing projections early.
* **Proposed edit** Append to step 4.

> Implement full-row `binding.read(first, count, options, row, done)`
> in milestone 1. Use a checked half-open interval capped by the common
> end. Select masked or unmasked delivery and borrowed or owned results
> at setup. Use step 16's callback order and the same joined values.
> Report one final range or error through `done`. Borrowed rows expire
> on return. Give the owned result a move-only handle that frees through
> the allocating schema before releasing the owner. Retain the owner for
> every direct operation until completion. A handle may stop only its
> own operations. Test dropping all handles during a held direct read,
> reopening with a writer still busy and stopping one of two followers.

### 10. Define seek and find coordinates · Major

* **Reviewer** readiness-2-5
* **Affected scope** [Steps 11 and 16](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts), lines 956–965 and 1052–1060.
* **Discrepancy** A historical null could be mistaken for the end marker of a direct reader.
* **Rationale** [Reader callbacks](../../../zdf/src/ZdfSeries.hh#L1441-L1465) reserve null or NaN for completion.
* **AI suggestion** PROPOSE FIX
* **Justification** Seeking to the first available physical value preserves those callbacks. Joined reads still expose historical absence.
* **Proposed edit** Append to step 11.

> Frame `seek` and `find` visit stored values only. Clamp seek and
> reposition requests to the first retained value at or after the
> series start. Preserve `MaxOffset` as the current end. Translate all
> frame callback positions, search results and stop or resume offsets
> to logical rows. Direct series controls stay physical. For a column
> starting at 100, seek to 98, 100 and 101, then stop and resume.
> Expect first rows 100, 100 and 101 before any purge.

### 11. Register the persistence scenario · Major

* **Reviewer** codebase-2-6
* **Affected scope** [Steps 7 and 8](plan.md#milestone-1--create-write-and-reopen-by-key), lines 857–904, step 12 at 967–991 and step 20 at 1136–1152.
* **Discrepancy** The SQLite chain currently requires manual orchestration in the unit suite.
* **Rationale** The [module layout](../../../docs/build.md#module-layout) assigns end-to-end persistence to integration tests.
* **AI suggestion** PROPOSE FIX
* **Justification** Separating the TAP driver keeps the six unit tests independent of SQLite. The integration role should build even when the unit role is disabled.
* **Proposed edit** Add to step 7. In steps 8, 12, 15 and 20 build and run the corresponding driver scenarios. Replace the single-file restriction in step 20 with the three paths below.

> Keep isolated memory cases in `zdf/test/ZdfStoreTest.cc`. Put the
> SQLite modes and their ZuTest TAP driver in
> `zdf/itest/ZdfPersistenceTest.cc`. Register it in
> `zdf/itest/CMakeLists.txt` with the Zdf test support and ZdbSL target
> dependency. Use the same executable for each fresh process, pass its
> mode in `ZDF_TEST_PERSISTENCE` and share one disposable database per
> scenario. Build `ZdfPersistenceTest` alongside the other handoff
> targets and run the registered integration test at the final handoff.
> The other new source is `zdf/src/Zdf.cc`.

### 12. Distinguish an absent integer from zero · Major

* **Reviewer** style-2-3
* **Affected scope** [Step 17](plan.md#milestone-3--read-and-follow-mixed-columns), lines 1095–1102.
* **Discrepancy** Both fields of `X` are doubles.
* **Rationale** Floating point can represent absence with NaN. Integer zero needs the validity bit.
* **AI suggestion** PROPOSE FIX
* **Justification** A separate fixture keeps the native example unchanged.
* **Proposed edit** Replace lines 1099–1102 through “Repeat for external time.”

> In `ZdfStoreTest.cc` use a separate native type and its corresponding
> runtime tuple with an integer column starting at 100. Store zero at
> 100. Read rows 99 and 100 in both layouts. Require a clear validity
> bit at 99 and a set bit with zero at 100. Reject an unmasked range
> spanning the prefix before delivery. Repeat with an external timestamp
> starting at 100 and skip conversion at 99.

### 13. Bound numeric conversion and delta arithmetic · Major

* **Reviewer** codebase-1-5, retained in round 2
* **Affected scope** [Step 10](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts), lines 937–942.
* **Discrepancy** “Existing series rules” leaves narrowing and overflow unspecified.
* **Rationale** [ZuFixed](../../../zu/src/ZuFixed.hh#L86-L119) rescales using powers of ten. [Delta encoding](../../../zdf/src/ZdfCompress.hh#L455-L483) subtracts signed values.
* **AI suggestion** PROPOSE FIX
* **Justification** Checking intermediates before any append preserves the conversion failure guarantee.
* **Proposed edit** Replace the last sentence of the first paragraph of step 10.

> For fixed and decimal fields map only the unspecified scale to zero.
> Accept scales 0 through 18. Validate before narrowing, rescale with
> 128-bit intermediates and truncate toward zero when reducing scale.
> Preserve existing null semantics. Require non-null signed and unsigned
> inputs to fit their declared types and the signed 64-bit mantissa
> without colliding with `ZuFixedNull`. Check both delta levels against
> signed 64-bit bounds in wide arithmetic using the active block's bases.
> Include the reset bases on rollover. Test the limits, a negative
> fraction and last-column overflow. Require one error, unchanged tails
> and no notification on conversion failure.

### 14. Handle a short unmatched search index · Major

* **Reviewer** codebase-1-6, retained in round 2
* **Affected scope** [Steps 11 and 16](plan.md#milestone-3--read-and-follow-mixed-columns), lines 964–965 and 1052–1060.
* **Discrepancy** A follower can replay prices 100 and 101 when the unselected search index ends at 100 without a match.
* **Rationale** The [batch path](../../../zdf/src/Zdf.hh#L783-L805) recognizes the search end. The [replay loop](../../../zdf/src/Zdf.hh#L671-L689) can treat it as a match.
* **AI suggestion** PROPOSE FIX
* **Justification** Keeping a pending lower bound prevents delivery before the key qualifies.
* **Proposed edit** Append to step 16.

> Retain the match status separately from the translated offset. On
> no match return an empty batch with `next` at the index's captured
> logical end. A follower signals caught-up once and keeps the search
> pending. On repair notification or append, resume the lower-bound
> search from that end, respecting retention. Deliver only from the
> first qualifying retained row shared by the selection. Test a search
> ending at 100 with prices through 101, a repair below the key and a
> later match. Verify no early replay or second caught-up signal.

### 15. Make retention observable · Major

* **Reviewer** codebase-1-7, retained in round 2
* **Affected scope** [Step 12](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts), lines 989–991.
* **Discrepancy** The small version fixture cannot exercise block removal.
* **Rationale** The [retention boundary](../../../zdf/src/ZdfSeries.hh#L366-L369) is 512 blocks.
* **AI suggestion** PROPOSE FIX
* **Justification** Observing the actual head distinguishes purged values from historical absence.
* **Proposed edit** Replace “and after a purge” with the separate check below.

> In a separate retention case force at least 513 blocks in a column
> with a nonzero start. Follow the existing `ZdfTest.cc` purge fixture.
> Require its physical head to advance while another column's head
> stays fixed. Check the logical head equals the start plus the physical
> head and no purged value reappears as a historical null.

### 16. Distinguish stored and proposed epochs · Nit

* **Reviewer** style-2-4
* **Affected scope** [Steps 5 and 10](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts), lines 839–843 and 933–936.
* **Discrepancy** “Conflicting epochs” and “once” lack a comparison and a unit.
* **Rationale** Reopens use the saved origin. The provider belongs to a particular writer.
* **AI suggestion** PROPOSE FIX
* **Justification** These short edits restate the approved behavior at the implementation sites.
* **Proposed edit** Replace “conflicting epochs” with “stored time components whose epochs differ from the catalog. Ignore a different caller proposal on reopen”. Replace “invoke it once” with “invoke it once per attempted write after validating the binding”.

### 17. Separate peak storage from retained allocations · Nit

* **Reviewer** style-2-5
* **Affected scope** [Step 20](plan.md#milestone-3--read-and-follow-mixed-columns), lines 1153–1158.
* **Discrepancy** Two heap snapshots cannot measure a peak or count lookups.
* **Rationale** A replay buffer may have been freed by the final snapshot.
* **AI suggestion** PROPOSE FIX
* **Justification** Independent measurements give each requirement a reproducible pass condition.
* **Proposed edit** Replace the text from “Compare tagged heap counts” through “per row.”

> Measure peak replay capacity during delivery and require at most 32
> buffered values per selected column per subscriber. Compare live
> tagged allocations after warm-up and after repeated drains. Require
> no accumulated allocations. Count field-ID lookups after binding and
> require zero additional lookups through replay and live delivery.

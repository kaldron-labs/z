# Goldfish Annotated Review Report

Status: resolved

The [implementation readiness review](implementation_readiness_report.md)
covered the earlier draft. The [revised plan](plan.md#detailed-implementation-plan)
incorporates the decisions below. Step numbers refer to the revised plan.

The author settled all 17 items. The plan incorporates 15 fixes and
clarifications. Items 4 and 5 withdraw two proposed workarounds because
Zf handles those cases. No contested, escalated, declined or unaddressed
items remain. This review covers the plan only.

## Decisions

### 1. Order open completion behind database failure · Blocker

Readiness-2-1, codebase-2-1, style-2-2 · [Steps 2, 5, 9 and 18](plan.md#application-lifecycle-and-callers)

Zdb processes failure before terminal delivery for both
[lookup](../../../zdb/src/Zdb.cc#L2171-L2179) and
[scan](../../../zdb/src/Zdb.hh#L2424-L2442). The original race was fixed
in `69be93ef0`. Keep the application shutdown and failure tests. Remove
the proposed second cancellation mechanism.

### 2. Reuse the existing Zf API · Major

Readiness-2-6, codebase-2-2, style-2-1 · [Steps 4–5](plan.md#milestone-1--create-write-and-reopen-by-key)

Accept each layout through its schema. Compare ordered series directly.
[`ZfJSON::save(json, *schema)`](../../../zf/src/ZfJSON.hh#L1383-L1399)
encodes the [schema fields at the JSON root](../../../zf/src/ZfStruct.hh#L4963-L4969).
Check `handler.valid`, call `handler.load(factory)` and then call
[`factory.validate()`](../../../zf/src/ZfSchemaData.cc#L857-L865) once.
Propagate a validation error before inspecting the restored fields.
Keep the application's compiled schema for native access.

### 3. State the nested schema contract · Major

Codebase-2-3 · [Step 5](plan.md#compare-the-stored-series-and-the-supplied-schema)

The entire schema graph must be acyclic, including references from
ignored fields. Zf resolves nested definitions and type indexes during
validation. A failed validation consumes the pending data and leaves
the previous schema intact. Fail the open before mutation.

### 4. Keep the time literals · Major

Clang fixture probe · [Steps 7 and 17](plan.md#milestone-1--create-write-and-reopen-by-key)

Withdraw the conversion to numeric defaults. Zf supports the date
literals as of `7b00fdf0a`. Cover absent defaults, Unix zero and the
earliest default.

### 5. Reject malformed catalog records · Major

Catalog probe, round 1 finding 5 · [Steps 5 and 7](plan.md#milestone-1--create-write-and-reopen-by-key)

Withdraw the byte-for-byte reserialization check. Zf distinguishes a
[missing type index](../../../zf/src/ZfStruct.hh#L4731) from explicit
zero. Require one complete JSON object and successful validation. Test
missing root `fields`, invalid references and missing or misspelled type
keys. Separately reject a [valid but unfinished factory](../../../zf/src/ZfSchemaData.cc#L524-L529)
because it cannot allocate a tuple.

### 6. Validate the actual output fields · Major

Codebase-2-5 · [Steps 4 and 13](plan.md#bind-each-row-layout-once)

Check the destination's `field->writable` once before I/O. A native
getter-only field can supply an input. Its restored tuple field has a
working setter and can receive output.

### 7. Check each local commit · Major

Readiness-2-3, codebase-2-4 · [Step 5](plan.md#serialize-opens-and-recover-interrupted-creation)

Check the callback row and local commit result. On failure stop and
reacquire by key on retry. Zdb owns rollback and invalidation of retained
rows after an aborted update, addressed in `f8b87161e`.

### 8. Define version and catalog identity · Major

Readiness-2-2 · [Steps 1–3, 9 and 12](plan.md#4-which-version-changes-preserve-history)

Keep one row per namespace and name, one major per database and a
stable application version per run. A key-only minimum uses the full
`>=` comparison. For a supplied schema reject a different major or older
minor, accept matching series at either patch direction and persist a
compatible higher minor on open. Only appends write dataframe rows.

### 9. Exercise object reads and ownership in milestone 1 · Major

Readiness-2-4 · [Steps 4, 6 and 7](plan.md#deliver-objects-from-the-existing-read-path)

Include finite object reads in the first milestone. Use the bound
schema for construction, field access and destruction. Retain the
owner through outstanding operations and owned rows.

### 10. Define seek, find and end of history · Major

Readiness-2-5 · [Steps 11, 16 and 17](plan.md#read-and-follow-an-ordered-selection)

Use logical offsets in dataframe controls and physical offsets in series
controls. Seek includes the historical null prefix. Find searches stored
values. Series and dataframe subscriptions signal `caughtUp()` exactly
once. Finite reads complete with `ReadRange`.

### 11. Register the persistence scenario · Major

Codebase-2-6 · [Steps 7, 8 and 12](plan.md#milestone-1--create-write-and-reopen-by-key)

Register a TAP integration driver for SQLite. Run each phase in a fresh
process sharing only its scenario's database. Allow test programs and
fixtures to be reorganized.

### 12. Distinguish an absent integer from zero · Major

Style-2-3 · [Steps 11 and 17](plan.md#deliver-objects-from-the-existing-read-path)

Use each destination type's intrinsic null, including `ZuCmp<T>::null()`
for integers. Remove validity masks. Check null, zero and a nonzero
value in native and runtime objects.

### 13. Convert and append in one pass · Major

Codebase-1-5 · [Steps 10, 13 and 17](plan.md#append-and-repair)

Convert each field as the writer reaches it. Remove whole-row
prevalidation and staging. On failure report the field and offset,
suppress partial row delivery and repair any short series before resuming.

### 14. Handle a short unmatched search index · Major

Codebase-1-6 · [Steps 16 and 17](plan.md#read-and-follow-an-ordered-selection)

An unmatched finite read ends at the captured index end with zero rows.
Signal catch-up once and keep the subscription's lower bound pending
until a qualifying indexed row exists, even for an unselected index.

### 15. Make retention observable · Major

Codebase-1-7 · [Step 12](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts)

Generate at least 513 blocks. Require a physical head to advance after
purge, verify the translated logical head and check the next aligned
append. Purged values must never appear as historical nulls.

### 16. Check stored epochs on open · Nit

Style-2-4 · [Steps 5 and 13](plan.md#serialize-opens-and-recover-interrupted-creation)

On every open compare the epoch of each stored time series with the
dataframe epoch. Log a mismatch as a fatal internal error and fail the
open. Keep that check off the read and append paths.

### 17. Separate replay capacity from retained allocations · Nit

Style-2-5 · [Step 20](plan.md#milestone-3--read-and-follow-mixed-columns)

Inspect the replay buffer bound of 32 values per selected series per
subscriber and verify field-ID resolution finishes at binding. Compare
live tagged allocations after warm-up and after repeated drain cycles.
Heap snapshots alone cannot establish peak capacity or count lookups.

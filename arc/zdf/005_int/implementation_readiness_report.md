# Native integer series in Zdf

## Stage 9 implementation readiness

**Closed 2026-12-16.** The [plan](plan.md#detailed-implementation-plan)
is approved for implementation. Finding 1 was withdrawn and the plan
addresses findings 2–8. No findings remain open from this review.
The [phase index](index.md) records the completed codec and direct open
work. Implementation and verification of native integer series remain.

## Findings and dispositions

### 1. Withdrawn — standalone writer ownership

The application owns writer exclusivity across standalone handles.
[Store](../../../zdf_db/src/ZdfDBStore.hh) can create separate objects for
the same stored ID. [Series](../../../zdf_db/src/ZdfDBColumn.hh) controls
writer acquisition within each instance. The author confirmed that an
application opening the same series twice for writing is defective.
No cross-handle writer registry or duplicate-writer test is required.

The [caller contract](plan.md#decisions) also covers open ordering.
[Store::openDF_](../../../zdf_db/src/ZdfDBStore.cc) starts each request directly
on its owner shard. Callers wait for completion before reopening the same
key. They may open other keys concurrently. The active-frame map remains
responsible for reuse after a successful open. Standalone creation stays
direct and callers finish it before reopening the name.

### 2. Addressed in the plan — aborted purge updates

[Phase 1, steps 2 and 8](plan.md#1-share-metadata-across-the-existing-series)
cover [Zdb's invalidation of pinned rows](../../../zdb/README.md#ordinary-operations).
The old implementation borrows the name from the pinned row and unpins
it on destruction. The revision gives the series its own name, preserves
the head after failure and discards aborted metadata without unpinning it.
A fresh open restores purge capability. The test aborts an update at a
real retention boundary, checks cleanup and verifies recovery on reopen.

### 3. Addressed in the plan — unsigned conversion

[Phase 3, steps 2, 4 and 5](plan.md#3-route-every-scalar-integer-dataframe-field-through-integer-series)
check raw unsigned values before conversion to the signed column type.
This preserves the distinction between 2¹²⁷ and null. The reverse path
avoids converting the unsigned maximum to −2 in the existing
[projection check](../../../zdf_db/src/ZdfDBTable.cc). Tests cover both bindings,
an external timestamp slot, getter counts and a getter that stops the writer.

| Unsigned input | Expected result |
| --- | --- |
| 0 and 2¹²⁷−1 | Round-trip unchanged |
| 2¹²⁷ and 2¹²⁸−2 | Report the field and offset before any write or notification |
| 2¹²⁸−1 | Round-trip as null |

### 4. Addressed in the plan — mixed SQLite restart

[Phase 3, steps 8 and 9](plan.md#3-route-every-scalar-integer-dataframe-field-through-integer-series)
keep the existing [extension fixture](../../../zdf_db/itest/zdfpersistencetest.cc)
for its added 32-bit quantity. A separate fixture pairs a wide indexed
integer with decimal, time and float fields. It checks the first duplicate
at offset 4,095 across a block boundary, replay through 4,096, one live
delivery at 4,097 and a final cold read of the resumed data.

### 5. Addressed in the plan — series ID exhaustion

[Phase 1, steps 3 and 7](plan.md#1-share-metadata-across-the-existing-series)
replace the wrapping 32-bit successor calculation with a checked atomic
reservation of the next ID. The plan reserves zero and unsigned null.
Two shards compete for the last usable ID, 2³²−2, using distinct names.
The restart test verifies that existing opens succeed while creation
fails without reusing an ID.

### 6. Addressed in the plan — phase boundaries

Each [phase](plan.md#detailed-implementation-plan) lists its feature changes
by repository path and permits required audit repairs. The
[verification plan](plan.md#verification-plan) requires a clean
`skills/audit` review at every handoff. This includes fixing and rechecking
pre-existing findings in dependency headers.

### 7. Clarified — lookup and replay boundaries

[Phase 3, step 3](plan.md#3-route-every-scalar-integer-dataframe-field-through-integer-series)
distinguishes the per-lookup search limit from the replay limit captured
when a follower starts. A qualifying concurrent append is delivered once.

### 8. Clarified — verification environments

[Phase 3 acceptance](plan.md#3-route-every-scalar-integer-dataframe-field-through-integer-series)
assigns getter and rejection checks to memory tests and restart checks to
fresh SQLite processes. The single-pass condition applies to rows without
`UInt128` fields.

## Review record

The original review covered lines 298–494 of the plan in the working tree
at `dbf706663`, including uncommitted changes and 35 linked files.
The original plan's SHA-256 was
`782c8c0ab5b7d2e60bfb3757db27e79bb84ee43973b40a2afebb9b2a0ea98a21`.
The dispositions above track the revision against those findings.
No second independent review has run.

All three reviewers completed round 1 in fresh contexts. Implementation
readiness and codebase details used the EGM implementation readiness
standard. Style used its own rubric. No required reads failed.

| Finding | Reviewer IDs and original severity |
| --- | --- |
| 1 | `readiness-1-1`, `codebase-1-1` · Major |
| 2 | `codebase-1-2` · Major |
| 3 | `readiness-1-3`, `codebase-1-3`, `style-1-1` · Major |
| 4 | `readiness-1-4`, `codebase-1-4`, `style-1-2` · Major |
| 5 | `readiness-1-2` · Major |
| 6 | `codebase-1-5` · Major, `readiness-1-5` · Nit |
| 7 | `style-1-3` · Nit |
| 8 | `style-1-4` · Nit |

# Runtime dataframe schemas in Zdf

* **Author:** hrogers-kaldron
* **Date:** 2026-12-14

## Overview

Today [opening a dataframe](../../../zdf_db/README.md#opening-a-table)
requires a compiled row type. An importer that discovers columns in a file
cannot supply that type. The [goal](goal.md) is to let it build a
`ZfFactory`, write `ZfAnyTuple` rows and exit. A second process should need
only the namespace, name and version to inspect the columns, read history
and follow new rows. Neither process needs a C++ definition for that file.

## Analysis

The [scope decisions](decisions.md) establish the behavior. All seven
reviewers completed their reviews. The proposals below aim to resolve the
schema and choose typed operations once, so each append or read can use
the existing series codecs without searching for field names.

### Keeping versions and standalone series separate

[Store](../../../zdf_db/src/ZdfDBStore.hh#L87-L121) currently joins the frame
name and field ID with a slash, limits the result to 48 bytes and uses the
same lookup as standalone series. For example, a standalone series named
`foo.bar.1/price` could occupy the name intended for column `price` of
`foo.bar.1`. The catalog must isolate the underlying series as well as the
schema for each version.

**Proposal.** Keep all three key parts distinct. Derive each component's
storage key from the frame identity and the series position in the saved
schema. A retry can then locate each component even if creation stopped
before it acquired a numeric series ID. Reserve these keys so standalone
opens cannot claim them. Check for collisions, oversized keys and an
oversized factory record before creating anything.

### Competing opens and interrupted creation

Only creates with time columns currently enter the [open queue](../../../zdf_db/src/ZdfDBStore.hh#L173-L192).
[Zdb inserts](../../../zdb/README.md#ordinary-operations) can accept a duplicate key.
A [null lookup](../../../zdb/src/Zdb.cc#L2154-L2211) can also mean a failed
query or a shard mismatch.

**Proposal.** Route the full key to one stable shard and use the queue for
every open of that key. Wait for confirmed absence before creating. On a hit,
validate the catalog and all components before allowing any write. Share
active series state across handles so a second open cannot claim a second
writer. Release waiters on success and failure. Same-key opens must wait
for each other while unrelated frames can proceed.

**Decision after review.** Save the schema first, then retain the
[existing per-series retry behavior](../../../zdf_db/src/ZdfDBStore.hh#L221-L295).
If an insert fails, return failure and leave completed inserts in place.
Zdb accepts [local commits](../../../zdb/README.md#ordinary-operations)
before durable storage completes. Creation does not guarantee that all
records survive a crash together.

| State on reopen | Find only | Create if missing |
| --- | --- | --- |
| New identifier, no stored components | Fail | Save the supplied schema, then create its series |
| Matching schema, all series present | Open | Reuse existing series |
| Matching schema, some declared series absent | Fail without changes | Reuse existing series and create only the missing ones using the stored epoch |
| Supplied schema differs | Fail without changes | Fail without changes |

Keep the [epoch check](../../../zdf_db/src/ZdfDBStore.hh#L194-L219) on
create-if-missing opens. Conflicting time origins in existing series
must fail the open before any missing series is created.

For example, if the catalog lists `event, price, quantity` and creation
stopped after `price`, a compatible retry creates an empty `quantity`.
Omitting `quantity` from the supplied schema instead causes a mismatch.
Recovery restores the column structure only. If older columns already
contain data, their lengths can differ from the recreated column's length.
Zdf does not backfill values or require equal counts at open.

### Identifying the time index

**Decision after review.** A declared `Time` field with both `Series` and
`Index` identifies the primary time series. The writer takes its value
from the tuple. The factory already [saves](../../../zf/src/ZfFactoryData.cc#L304-L312)
and [restores](../../../zf/src/ZfFactoryData.cc#L355-L375) these properties.

Remove the [synthetic `_time` column](../../../zdf_db/src/ZdfDBTable.hh#L61-L92)
and the [separate event-time argument](../../../zdf_db/src/ZdfDBTable.hh#L238-L246).
The application supplies all timestamps in the tuple. For ingestion time
it can set a declared field to `Zm::now()` before calling `write(row)`.
Zdf derives the complete series list from the factory in declaration order.

The [CSV importer](../../../zdf_db/example/zdfimport.cc#L21-L28) currently
[passes `event` separately](../../../zdf_db/example/zdfimport.cc#L109-L113).
Update it to write both timestamps in one tuple. Declare `event` as
`Time` with `Series, Index` and `source` as `Time` with `Series`.
The stored columns are then `[event, source]` in that order.

### Mapping tuple fields to stored columns

**Proposal.** Retain the effective epoch and save the first finished
factory using [native print and scan](../../../zf/README.md#tuple-schemas-and-vector-ownership).
Reject malformed, partially consumed or unfinished results. Derive one
ordered series list from `ZfVSchema`. Reject ambiguous primary time
designations. Use this list for comparison, codec selection and ID lookup.

For example, suppose the first tuple contains `event, price, quantity`.
Another writer inserts an ignored `source` after `event`. The series keep
these zero-based positions.

| Series index | ID | First tuple slot | Second tuple slot | Read value |
| --- | --- | --- | --- | --- |
| 0 | `event` | 0 | 0 | `ZuFixed` relative to epoch |
| 1 | `price` | 1 | 2 | `double` |
| 2 | `quantity` | 2 | 3 | `ZuFixed` |

Bind each writer once to its actual input schema, recording slots, getters
and conversions. Check the row's schema before using the binding. This
costs space per writer but removes repeated ID searches and tuple copies.
Keep the restored factory alive with the frame. The input factory and
its children must stay at stable addresses until their last tuple and
writer release them. A series index belongs to one frame version.
The `Index` property separately identifies a column for ordered search.

### Missing values

**Decision after review.** Preserve the current handling of nulls on
open, write and read. The [seek and find callbacks](../../../zdf_db/README.md#reading-and-aligning-columns)
continue to signal the end of history with a null fixed-point value or a
floating-point NaN. Keep the existing rules for which values writers accept.
Do not infer a new storage constraint from `Required` or `optional`.

### Keeping mixed columns aligned

**Proposal.** Validate the selected indexes, output types and buffers
before starting any read. Reuse the [range join](../../../zdf_db/src/ZdfDBTable.hh#L485-L562)
and [follower](../../../zdf_db/src/ZdfDBTable.hh#L615-L704). For selection `[2, 1]`,
return quantity then price over the same retained offsets, with one
`filled` count and one `next` offset. Replay and live delivery should
produce one callback per complete row in that order. Bound temporary
storage by the batch size and selected columns for each subscriber.

Check conversions, including timestamps, before appending the first
column. [Writes remain sequential](../../../zdf_db/src/ZdfDBTable.hh#L248-L314).
If a component fails midway, stop the writer, report the offset and
failing column, and suppress the incomplete live row. Decide whether to
refuse further appends when component tails differ.

## Goals vs. Non-Goals

* **In scope.** Replace `DataFrame<O, TimeIndex>` and templated opens,
  persist factories in a new Zdf-owned Zdb table, support runtime writes,
  typed aligned reads and subscriptions, and update callers, tests and
  documentation. Compiled callers can use `ZfMkFactory<O>()` then `finish()`.
* **Out of scope.** Changes to null handling, Parquet import or export,
  legacy APIs, migration of old
  stores and inference from uncatalogued series. For a deployment that
  retains old binaries, separate stores would prevent accidental access
  because [Zdb permits unregistered tables](../../../zdb/README.md#persistent-schema-evolution).

## Alternatives Weighed

* A pending state or a recovery saga would add a separate protocol for
  interrupted creation. The agreed behavior lets the next compatible
  create-if-missing open complete the series list.
* Keeping automatic `_time` would add a column absent from the input tuple.
  Reopening would require extra metadata to reconstruct the column and
  restore the positions of every following series.
* Rejecting nullable schemas or reserved values under new validation
  rules would change existing behavior. The runtime migration keeps the
  current rules.
* Keeping the template behind a runtime adapter would still require an
  instantiation for each discovered row type.
* Comparing serialized factories would reject harmless field changes.
  Comparing unordered sets of IDs would accept a reordered series list
  and silently change the meaning of a cached index.
* Joining independent subscriptions in each application would make every
  caller handle partial appends, retention and the transition to live data.

## Key Decisions & Staging for Next Steps

**Confirmed.** The application supplies a namespace, name and version.
It may reuse a source version or assign one itself. Versions zero and one
are independent. Keep the original factory and stored epoch.
Reject changes to series count, order, IDs, logical types including width
and signedness, effective precision or codec, index or primary time roles,
or enum and flag meanings before modifying storage. Ignore non-series fields,
presentation, defaults and range constraints.

**Proposed implementation sequence.** Each milestone should include its tests and a
review against the [project constraints](../../../skills/project-constraints/SKILL.md)
and [guidelines](../../../docs/guidelines.md). Repair findings before moving on.

1. **Create and reopen.** Verify that both `ZfMkFactory` and a factory built at
   runtime preserve `Series` and `Index` on a `Time` field through save and reload.
   Verify that moving the designation to a different series fails under
   the same version. Reopen a frame with no time fields and confirm that
   its first declared series still has index zero.
   Add the catalog record in `ZdfSchema.hh` and
   its lifecycle and lookup in `ZdfStore.hh` and `ZdfStore.cc`. Start with
   a runtime frame that writes and reads one series in `Zdf.hh`. Use the
   [seed and reopen fixture](../../../zdf/test/README.md) to prove a
   second process can read it by key alone. Test independent versions,
   competing creates with and without time, failed lookup, interrupted
   creation and corrupt text. Interrupt creation after the catalog insert
   and again after one series. Verify that find-only and incompatible
   retries leave storage unchanged. A compatible create must complete
   the set once, preserve existing IDs and values, and allow a subsequent
   find-only open. Distinguish missing keys, storage failure
   and incompatibility. Include the key, first differing column and
   expected and supplied property in mismatch errors.
2. **Write compatible layouts.** Exercise the example above, compiled
   factories, time conversion and every comparison rule. Replace
   [same-version extension](../../../zdf_db/test/ZdfDBStoreTest.cc#L219-L245)
   and [competing creation](../../../zdf_db/test/ZdfDBStoreTest.cc#L433-L465)
   expectations. Adding a series must fail under the original identifier
   and succeed under a new version.
   Verify unchanged catalog bytes, component records and counts after
   rejection. Exercise writer contention and failed final-column conversion.
   Update `zdfimport.cc` and verify that reopening returns exactly
   `[event, source]` with both input timestamps intact.
3. **Read and follow mixed columns.** Adapt `ZdfTest`, `ZdfFloatTest` and
   `ZdfSeriesTest`. Cover wrong types, retention, ordered lookup, replay
   through live delivery, pause, reentrant stop and cancellation during a
   load. Measure open cost and allocations under repeated subscriptions.
   Update `zdfprojection.cc` and the Zdf guides.

Follow the [build and test constraints](../../../skills/build-and-test/SKILL.md).
Batch incremental builds and Zdf tests at these milestones in the current
configuration. Defer dependent builds to the final handoff. Reserve Valgrind
for corruption diagnosis and the final leak and corruption check.

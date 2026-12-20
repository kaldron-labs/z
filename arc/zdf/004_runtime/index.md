# Runtime dataframe schemas

The [goal](goal.md) is to let applications discover columns at runtime,
store rows and read them in a later process using only a namespace and
name. The [approved plan](plan.md) covers the runtime API, schema catalog,
column alignment, manual repair and application shutdown.

## Design decisions

* [Bind each row layout once](plan.md#bind-each-row-layout-once).
  A native application supplies its own schema and receives instances of
  its own type. A runtime reader uses the frame's restored factory to
  receive `ZfVTuple` rows. Each binding uses its own schema for allocation,
  access and destruction. An application can [bind a declared timestamp
  separately](plan.md#bind-an-external-timestamp).
* [Keep one history per namespace and name](plan.md#4-which-version-changes-preserve-history).
  A key-only open may specify a minimum version. A database has one
  major version. A compatible higher minor updates the saved version,
  schema JSON and column starts on open, even when the application
  appends no rows.
* [Read and follow a selection](plan.md#read-and-follow-an-ordered-selection).
  Rows before a column's start contain that type's null. Series and
  dataframe subscriptions signal `caughtUp()` once after replay.
  An interrupted append can leave unequal ends. The caller can
  [repair the short series](plan.md#append-and-repair) directly.

## Review and implementation

The runtime implementation follows the [approved plan](plan.md#detailed-implementation-plan).
The [resolution report](goldfish_review_report.md) records all 17 review
decisions.

| Steps | Milestone | Acceptance check |
| --- | --- | --- |
| 1–8 | [Create, write and reopen by key](plan.md#milestone-1--create-write-and-reopen-by-key) | Write native rows, load the catalog in another process and read and append runtime tuples. |
| 9–15 | [Upgrade between runs](plan.md#milestone-2--upgrade-between-runs-and-write-compatible-layouts) | Verify the saved schema and starts after an upgrade with no appends. Check alignment and repair. |
| 16–20 | [Read and follow mixed columns](plan.md#milestone-3--read-and-follow-mixed-columns) | Verify replay, live delivery, cancellation, shutdown and bounded storage. |

## Implementation status

The runtime frame, catalog and row bindings are implemented in
[Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh), [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) and
[ZdfStore.cc](../../../zdf_db/src/ZdfDBStore.cc). Column reads and subscriptions
are in [ZdfRead.cc](../../../zdf_db/src/ZdfDBRead.cc). The
[SQLite driver](../../../zdf_db/itest/zdfpersistencetest.cc) exercises the
catalog across process boundaries.

The full configured Clang Debug build and the explicit `zdf-examples`
and `ZdbSL` builds passed. The Zf suite passed 435 tests. The Zdf unit
suite passed 13 tests across seven executables, including the three
backend fault cases. The semantic-version test also passed. All 12
registered SQLite scenarios passed with fresh databases. The separate
oversized-catalog stress phase rejected the schema and left the catalog
unchanged.

Memcheck found no errors or definite or indirect losses in the affected
dataframe, floating-point, series, Store and Zf tuple tests, the four
examples, or the SQLite round trips, upgrades and interruption cases.
Both CSV import modes produced the documented timestamps. The oversized
stress phase was run natively.

The change audit found no violations in the edited files. `zverify`
reported existing findings in included dependency headers.

## Runtime measurements

A Clang Debug memory-store probe wrote 8,192 rows in two columns. Across
1,000 key-only opens per case, mean elapsed time was 8.923 µs with an
active frame and 167.769 µs for a cold open. All Zdf-tagged live
allocation counts matched after 20 warm-up cycles and a further 1,000
subscribe, replay, stop and drain cycles.

The follower allocates [32 values per selected series](../../../zdf_db/src/ZdfDBRead.hh)
and reuses that storage throughout replay. [Row bindings](../../../zdf_db/src/ZdfDBTable.cc)
select fields, slot indexes and conversion functions at setup. Append and
object delivery use those bound entries.

## Schema persistence check

With Zf revision `18201f86e`, a Clang Debug probe saved a native
two-column schema directly as JSON. Loading populated pending data.
[`factory.validate()`](../../../zf/src/ZfSchemaData.cc#L857-L865) published
both fields and the tuple allocator. Missing `fields` and a misspelled
type key failed validation. A failed replacement preserved the original
fields and allocator. An unfinished factory passed validation but lacked
an allocator. [Step 5](plan.md#milestone-1--create-write-and-reopen-by-key)
checks `allocFn` separately after validation succeeds.

## Background

The [concept brief](concepts_brief.md), [original scope decisions](decisions.md),
[first review](implementation_readiness_report_1.md) and
[second review](implementation_readiness_report.md) record earlier
versions of the design. Parquet import and export, legacy API support
and migration from uncatalogued stores remain out of scope.

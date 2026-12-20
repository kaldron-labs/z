# Zdf use of the Zdb storage contract

Audit of December 10–16, 2026 UTC. The comparison starts at `4af6577dc`,
the last first-parent revision before December 10, and ends at `c036ed5e9`.
It covers production Zdf, its examples and test backends, and related changes
on the Zdb side. The proposed Parquet importer and ordered insertion are plans.

## Repair disposition

1. Removed both catalog-size checks from `Store::Open`, including its
   synthetic replication message. Catalog creation and upgrades again submit
   the frame row through the typed Zdb table. The Zdf-specific rejection
   fixture and the corresponding Parquet planning requirement were removed.
2. A rejected block header or payload save now fails the owning writer,
   signals Zdb on its DB worker and drains every pending block save before
   the stop callback runs. Dataframe writers retain their error handler
   through that drain. A local save rejection invalidates the entire owning
   dataframe or standalone series, including retained column handles.
   Calling `Store::close()` from the Zdb down handler invalidates handles
   from the previous activation. Zdf discards an aborted payload without releasing
   its retired pins. A backing-store failure after local commit acceptance
   follows Zdb's existing application `downFn(db, true)` path.
3. Implemented the missing-component guard in `Store::Open::inspected(i, row)`.
   A same-minor `FindOnly` now fails before allocating an ID. A compatible
   schema-supplied `CreateIfMissing` can repair the frame at its stored
   starts. A higher-minor upgrade can still add a new suffix once all old
   components exist. Both interrupted-extension fixtures check rejected
   lookups, catalog contents and series counts, then repair the frame and
   verify the IDs, starts, historical values and a subsequent append.

## Findings at the audited revision

**1. Zdf duplicates Zdb replication framing to admit a catalog row.**
Commit `5aaecfc92` introduced `Store::Open::fits()`. Most opens take a cheap
size check. Near the 100 MiB Zdb I/O limit, Zdf serializes a candidate
`DB::Frame`, wraps it in `Zdb_::saveRecord` with synthetic replication
fields, calls `saveMsg` with the replication tag, and adds the Zdb header
size. The real commit serializes the row again inside `AnyRow::replicate()`,
which chooses a projection according to the row operation. This makes a
wire-format change in Zdb capable of changing which schemas Zdf admits.
The issue concerns frame creation and schema upgrades, including any future
Parquet catalog metadata. Ordinary series block writes bypass this code.
The original oversized fixture expands a field name until the JSON alone
exceeds the limit. It exercises the early rejection, while the narrow range
that enters the replica-message builder remains a separate case.
[Catalog admission](../../../zdf_db/src/ZdfDBStore.cc) ·
[Replication owner](../../../zdb/src/Zdb.cc)

**2. Block-save cleanup assumes a retained pin survives an aborted update.**
The save completion introduced in `119510e15` unconditionally unpins its
captured payload. Since `f8b87161e`, Zdb explicitly retires all pins on an
aborted update. In the existing-block path a rejected payload update can
therefore reach `unpin()` with no valid pin. The save failure is logged and
a stopping writer still takes the ordinary stop-completion path. The
metadata-row path in the same series already checks for `Aborted` before
unpinning. Apply the Zdb row-lifetime rule to the payload too, and report
the failed save to the writer while allowing stop to drain. This is Zdf
error handling using the existing Zdb contract.
[Save and stop callbacks](../../../zdf_db/src/ZdfDBColumn.hh) ·
[Aborted updates and commit acceptance](../../../zdb/README.md#ordinary-operations)

**3. A schema-supplied find-only open can create missing series.**
Since `5aaecfc92`, opening an existing, incomplete frame at its stored
version with a compatible schema can allocate series IDs and commit new
component rows even with `OpenMode::FindOnly`. The missing-component check
in `Store::Open::inspected()` tests for a supplied schema and an upgrade row.
The persistence test `recoverExtension` explicitly exercises this write.
Key-only lookup fails on the same incomplete frame. The recorded decision
reserves this form of repair for create-if-missing. The later plan also
permits a **requested higher-minor upgrade** through find-only on an existing
catalog entry. Resolve the same-version missing-component behavior explicitly
without conflating it with that upgrade. This is a Zdf API permission issue.
Zdb correctly executes the inserts Zdf requests.
[Recorded decision 13](../004_runtime/decisions.md) ·
[Upgrade acceptance cases](../004_runtime/plan.md) ·
[Store open](../../../zdf_db/src/ZdfDBStore.cc) ·
[Persistence scenarios](../../../zdf_db/itest/zdfpersistencetest.cc)

## Changes that respect the boundary

- The December 10 test-backend change (`f68a67fdb`) uses the in-memory store
  for unit tests. The SQLite module drives cross-process integration tests.
  Production Zdf depends on the Zdb component. The December 16 Zdf integer
  commit's edits to the Zdb headers are whitespace-only. Other commits in
  the window changed the backend interface for telemetry and shared schema
  metadata. I found no Zdf-specific backend operation in those changes.
  [Component dependencies](../../../cmake/ZComponents.cmake) ·
  [Backend interface](../../../zdb/src/ZdbStore.hh)
- Zdb owns scan failure and deactivation. The December 15 ordering fix
  (`69be93ef0`) processes the failure before delivering the terminal scan
  callback. It preserves the backend callback signature. Zdf checks activity
  before publishing its own index or admitting more work. The index stores
  Zdf block offsets and endpoints. Compressed payloads still use the Zdb row
  cache. [Scan investigation](../../zdb/008_scan_failure_ordering/index.md) ·
  [Zdf storage and caching](../../../zdf_db/README.md#storage-and-caching)
- Zdf reopens its schema, component IDs and column starts to reconstruct a
  frame. A compatible create-if-missing retry can populate absent components
  from the catalog. These are documented dataframe operations. I found no
  Zdf-owned redo journal, transaction manager, replication worker or direct
  SQL storage path in production. [Runtime decisions](../004_runtime/decisions.md) ·
  [Typed catalog](../../../zdf_db/src/ZdfDBSchema.hh)

The README's instruction to wait for writer stop before treating a block
as durable predates the audit window. Clarify it alongside finding 2.
Stop drains Zdf writer work. Zdb defines commit acceptance, persistence
and replication. [Writer documentation](../../../zdf_db/README.md#storage-and-caching) ·
[Zdb completion semantics](../../../zdb/README.md#ordinary-operations)

## Verification before repair

Compared committed diffs, followed the production and test call paths, and
checked the recorded scope decisions. The existing Linux debug build passed
the Zdf unit and SQLite integration suites, including both interrupted
extension scenarios in finding 3. The separate oversized-catalog SQLite
fixture also passed. It rejected the input before creating a catalog row.
The Zdf module passed 8,771 static checks.

Two temporary Linux debug probes exercised finding 2 on fresh SQLite
databases through Zdb's typed table API. Both seeded a partial integer
block, resumed its writer and appended one value.

| Injected condition before writer stop | Observed outcome |
| --- | --- |
| Abort a Zdb update of the payload row while the writer holds it pinned. | The process aborted in `AnyRow::unpin()` on the assertion `m_pinCount > 0`. |
| Remove the block header so the resumed save's header lookup misses. | Zdf logged `save block failed at offset 0`. The stop callback ran, `writer.failed()` returned false and the writer error callback was never invoked. |

These probes exercise failure handling under injected conditions. The
registered suites exercise normal operation and their own fault fixtures.

## Verification after repair

The Linux debug Zdf unit suite passed all 28 top-level tests across seven
programs. The SQLite integration suite passed all 17 scenarios, including
both interrupted-extension repairs and the higher-minor upgrade.
The failure and reopen test program passed 25 consecutive debug runs and
a separate run under AddressSanitizer with leak detection enabled.
The Zdf module passed all 8,771 static checks.

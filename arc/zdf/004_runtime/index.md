# Runtime dataframe schemas

The [goal](goal.md) is to let an application open and populate a dataframe
whose columns it discovers at runtime. A later process should be able to read
the same dataframe from its versioned name alone.

The [approved plan](plan.md) covers the runtime API, schema catalog, column
alignment, manual repair and application shutdown. The 2026-12-15 revision
lets callers [bind native records and runtime tuples](plan.md#bind-each-row-layout-once)
to the same stored frame. Its
[implementation milestones](plan.md#detailed-implementation-plan) cover
creation, upgrades between runs, mixed reads and subscriptions.

The [implementation readiness review](implementation_readiness_report.md)
covers the revised row bindings and the current Zf factory API. Pending
opens during database failure remain the blocker. The
[first review](implementation_readiness_report_1.md) covers the 2026-12-14
plan before the row binding revision.
The [proposed edits](goldfish_review_report.md) address the second review.
They await author approval.

The [concept brief](concepts_brief.md) records the independent review and
proposed next steps. The [scope decisions](decisions.md) record the
original requirements.
Parquet import and export, legacy API support and migration from
uncatalogued stores remain out of scope.

## Decisions since the brief

The catalog owns the portable definition. Each operation uses its bound
`ZfVSchema` for field access and row lifetime. A key-only reader can
use the saved factory. An application can keep a native type unchanged
and [bind a declared time series separately](plan.md#bind-an-external-timestamp).
Zf added the [field-span builder](../../../zf/src/ZfTuple.hh#L372-L380)
in `fe27566e3`. The current factory metadata keeps storage precision and
omits presentation settings. The [implementation plan](plan.md#detailed-implementation-plan)
still needs to reflect those changes.

| Concept brief | Approved plan |
| --- | --- |
| “Route the full key to one stable shard” | “Zdf keeps one history per namespace, name and major version.” Minor and patch releases share that shard and history. |
| “Reject changes to series count” | “Allow a higher minor to append series at startup.” Existing series must keep their positions and meanings. |
| “Keep the original factory and stored epoch.” | “Commit the new version, factory and starts together in the existing catalog row.” A minor upgrade preserves the epoch. |
| “Preserve the current handling of nulls on open, write and read.” | “Return nulls at offsets before each new series began.” An interrupted write still requires caller-supplied values. |
| “Distinguish missing keys, storage failure and incompatibility.” | “Keep the existing Zdb and Zdf failure contracts.” The application stops Zdf work when Zdb reports failure. |

The [version rules](plan.md#4-which-version-changes-preserve-history)
use 64-bit `ZuSemVer`. Older minors must upgrade. Any patch within the
same major and minor can open a matching series list. Versions stay fixed
during each run.

The [frame API](plan.md#open-a-dataframe-by-key) exposes the saved version
through `version()` and each series' first logical row through `start(index)`.
The catalog saves those starting rows so readers can distinguish historical
nulls from missing writes.

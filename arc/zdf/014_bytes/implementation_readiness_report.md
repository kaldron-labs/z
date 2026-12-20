# Phase 014 · Implementation readiness

**Not ready.** Stage 9 reviewed the [detailed plan](plan.md#detailed-implementation-plan),
lines 539–843, with the linked baseline. The current build tree cannot
run the specified suites. The reviewer IDs below distinguish independent
findings even where the reviewers agree.

## Implementation reviewer

| ID | Severity | Plan scope and finding |
| --- | --- | --- |
| R1 | Blocker | [Verification plan](plan.md#verification-plan), “configured Clang debug build”. Both suite selectors contain only `zcomp`. Add `zdf` and `zdf_pq` while preserving the current toolchain, flags and selections. Fail on empty test selections. |
| R2 | Major | Step 2, “Check each stored name during the scan”. [SQLite](../../../zdb_sl/src/ZdbSL.cc#L2076) can run the scan on its own worker. Carry an owned name across pages, reject inconsistent names and acquire or compare the codec on the owning shard in [openEnd](../../../zdf_db/src/ZdfDBStore.hh#L308). Test a cold read-only reopen with separate workers. |
| R3 | Major | Step 2, “Keep raw bytes available to active readers”. Specify cursor rebinding when tail buffers change. Preserve earlier spans across pending saves, resumed append and rollover. Test a paused reader and a retained range together. |
| R4 | Major | Step 2, “Expose the `StrSeries` and `ByteSeries` aliases”. Constrain `readVec`, numeric search APIs and the decoder search branch for direct types. Test their absence. |
| R5 | Major | Step 3, “Reserve label slots only for symbol codecs”. [Write](../../../zdf_db/src/ZdfDBTable.cc#L369) and [insert](../../../zdf_db/src/ZdfDBTable.cc#L837) choose code operations by text span type. Select by concrete symbol writer. Both direct spans must bypass numeric neighbor checks. |
| R6 | Major | Step 3, “Compare the restored codec with the supplied schema”. [DataFrame::Mapping](../../../zdf_db/src/ZdfDBTable.cc#L262) and catalog opens share a compatibility predicate. Decide whether a logical string projection omitting key metadata can read a symbol. Test separately from rejecting a representation change on reopen. |

## Codebase reviewer

| ID | Severity | Plan scope and finding |
| --- | --- | --- |
| K1 | Blocker | Verification, lines 799–803. The generated Ninja graph lacks all four test targets. Extend both selectors and require nonempty CTest runs. |
| K2 | Major | Step 2, lines 614–627 and 641–646. Exclude ownerless `readVec`, `lookup`, `find`, `Ctrl::findFwd`, `findRev` and [decoder search](../../../zdf_db/src/ZdfDBColumn.hh#L2060) for direct series. |
| K3 | Major | Step 2, lines 633–646. [blockEnd](../../../zdf_db/src/ZdfDBColumn.hh#L1629) may return an encoder pointer into different storage from the reader's. Test pending loads and paused readers through resumed append and rollover. |
| K4 | Major | Step 3, lines 706–721. Direct text would instantiate `writeCode` and `insertCode`. Binary would instantiate unsupported [numeric neighbors](../../../zdf_db/src/ZdfDBTable.cc#L777). Use compile-time dispatch by writer capability. |
| K5 | Major | Verification, “Report index and backend overhead separately”. [DictWrites::record](../../../zdf_db/test/ZdfOpenFailureTest.cc#L53) interprets integer headers and payloads and counts nested FlatBuffers. Specify direct-block accounting and either a reproducible backend measurement or an explicit exclusion. |

## Style reviewer

- **T1 · Major · CALIBRATE.** The [verification matrix](plan.md#verification-plan)
  says “Any valid value” can use raw storage with no plugin. Restrict those
  cases to new or entirely raw series. Retained compressed history still
  requires the matching plugin.
- **T2 · Nit · CALIBRATE.** Step 3 describes a projected failure as current
  behavior. The present label test covers every text span. Once label slots
  are reserved for symbols, direct-only frames need a separate staging test.
- **T3 · Nit · CALIBRATE.** Capture the baseline over the same files and
  identify the vendored compression header before comparing diagnostics.
- **T4 · Nit · DROP.** The detailed plan's introduction repeats the instruction
  to preserve the build configuration.

## Verification of the build finding

At review time `Z_TEST_MODULES` and `Z_INTEGRATION_MODULES` both contained
`zcomp`. Listing the selected suites with CTest returned **0 tests**.
The finding concerns the local verification prerequisite. It does not
establish a compilation or runtime failure in the proposed implementation.

# Implementation readiness review

This report preserves the original findings and line numbers. See the
[final decisions](goldfish_review_report.md) for the resolution of all
13 findings and the [approved plan](plan.md) for implementation.

## Round 1 preflight

**Target** [Detailed Implementation Plan](plan.md#detailed-implementation-plan),
lines 277–499. Lines 1–276 provide design context. Review only.

All 33 text inputs were readable. The target and the 32 linked files
listed below were checked before dispatch. No external links, images
or separate attachments were supplied.

<details>
<summary>Verified context files</summary>

- `arc/zdb/010_latched_failure/index.md`
- `arc/zdb/010_latched_failure/reopen.md`
- `arc/zdb/010_latched_failure/verify_plan.md`
- `docs/cpp.md`
- `docs/framework.md`
- `docs/guidelines.md`
- `docs/io.md`
- `docs/style.md`
- `docs/testing.md`
- `skills/audit/SKILL.md`
- `skills/build-and-test/SKILL.md`
- `zdb/README.md`
- `zdb/src/Zdb.cc`
- `zdb/src/Zdb.hh`
- `zdb/src/ZdbMemStore.cc`
- `zdb/src/ZdbMemStore.hh`
- `zdb/src/ZdbStore.hh`
- `zdb/test/README.md`
- `zdb/test/ZdbMockStore.hh`
- `zdb/test/ZdbRepairTest.hh`
- `zdb/test/ZdbSagaTest.cc`
- `zdb_pq/README.md`
- `zdb_pq/itest/zdbpqtest.cc`
- `zdb_pq/src/ZdbPQ.cc`
- `zdb_pq/src/ZdbPQ.hh`
- `zdb_pq/test/ZdbPQTest.cc`
- `zdb_sl/README.md`
- `zdb_sl/itest/zdbsltest.cc`
- `zdb_sl/src/ZdbSL.cc`
- `zdb_sl/src/ZdbSL.hh`
- `zi/src/ZiEventLoop.cc`
- `zm/src/ZmEngine.hh`

</details>

Three independent reviewers started with fresh conversation contexts.
The implementation readiness and codebase reviewers used the EGM
Implementation Readiness Standard. The style reviewer used its editorial
rubric. This review did not execute the planned runtime tests.

## Result

**Round 1 did not pass.** All three reviewers completed. No reviewers
failed. Two blockers, nine major findings and two nits are recorded below.
These are 13 reviewer observations, including overlapping reports of the
same problem. The [annotated report](goldfish_review_report.md) groups
the proposed repairs. The plan has not been edited.

### readiness-1-1 · Shutdown rejection can trigger failure

**Blocker** · `egm-implementation-readiness` · Core, memory store and restart, lines 286–293, 306–316, 374–382

[CommitResult](../../../zdb/src/ZdbStore.hh#L203) distinguishes success from an event. [AnyTable::committed](../../../zdb/src/Zdb.cc#L2301) treats every event as fatal.

A healthy stop racing a queued write can initiate failure handling. Filtering solely by stopping state would also hide a genuine commit failure during stop.

### codebase-1-1 · Election can lose the startup completion

**Blocker** · `egm-codebase-details` · Core, memory store and restart, lines 306–325, 349–356

[deactivate](../../../zdb/src/Zdb.cc#L1094) can change Electing to Inactive. [holdElection](../../../zdb/src/Zdb.cc#L993) then returns before [electionDone](../../../zdb/src/Zdb.cc#L1029).

The engine handles pending transitions once Zdb reports completion. An interrupted initial election can miss that call. The saga scan test exercises a different phase.

### readiness-1-2 · Opening tables and election lack a failure owner

**Major** · `egm-implementation-readiness` · Core, memory store and restart, lines 306–325, 345–356

[start_1](../../../zdb/src/Zdb.cc#L631) advances when opens succeed, while [deactivate](../../../zdb/src/Zdb.cc#L1072) rejects Initialized. Guarding activation alone leaves the completion unspecified.

A store-wide failure can race successful open results. An application up callback or a start waiter could outlive the failed attempt.

### readiness-1-3 · Delayed notifications can cross runs

**Major** · `egm-implementation-readiness` · PostgreSQL and final integration, lines 410–434, 444–454

[Loop::start](../../../zi/src/ZiEventLoop.cc#L72) installs the wake handler before backend startup completes. [Loop::stop](../../../zi/src/ZiEventLoop.cc#L133) queues completion before calling wake.

An off-thread notification cannot read owner state at detection. A queued notification may arrive behind stop and be classified using the next run’s state.

### readiness-1-4 · Disconnect does not guarantee detection

**Major** · `egm-implementation-readiness` · PostgreSQL and final integration, lines 456–467

[Store::disconnect](../../../zdb_pq/src/ZdbPQ.cc#L346) calls [Loop::disconnect](../../../zi/src/ZiEventLoop.cc#L457), which closes the descriptor.

A local close alone guarantees neither another readiness event nor a libpq call. The connection still reaches [PQfinish](../../../zdb_pq/src/ZdbPQ.cc#L304).

### codebase-1-2 · Repeated rejections can flood the DB thread

**Major** · `egm-codebase-details` · Core, memory store and restart, lines 286–293, 306–316

Every event from the [write callback](../../../zdb/src/Zdb.cc#L2295) currently logs and posts failure. The error return also bypasses normal buffer eviction.

The plan requires a completion per rejected write but leaves redundant failure dispatch and buffer retirement unspecified.

### codebase-1-3 · Loss during a size query can leave a callback pending

**Major** · `egm-codebase-details` · PostgreSQL and final integration, lines 444–454

[Store::failed](../../../zdb_pq/src/ZdbPQ.cc#L475) skips the startup and table-open size phases. Their ordinary completions depend on a final result boundary in [size_rcvd](../../../zdb_pq/src/ZdbPQ.cc#L1025) and [sizeOpen_rcvd](../../../zdb_pq/src/ZdbPQ.cc#L2461).

A dead connection may never provide that boundary. Treating the measurement as optional cannot settle the outstanding start or open operation.

### codebase-1-4 · Test controls and drain order are unspecified

**Major** · `egm-codebase-details` · PostgreSQL and final integration, lines 410–434, 456–467

The test plan names queued, sent and follow-up work but supplies no control point for setup errors or send counts. A wake error can be queued behind stop completion.

A timing-dependent test can pass without exercising the failing interval. A barrier taken only before loop shutdown misses notifications posted during shutdown.

### codebase-1-5 · File actions are implicit

**Major** · `egm-codebase-details` · Detailed Implementation Plan, lines 279–282, 496–499

Linked files mix implementation targets, references and archive outputs. The text does not label the individual file actions.

A reader cannot extract an explicit write list without interpreting which links are references.

### style-1-1 · “Each failed shard” implies a shard latch

**Major** · `egm-style` · Core, memory store and restart, lines 337–340

Failure is store-wide, but the reset instruction refers to failed shards.

Other shards can retain counters ahead of their durable state.

### style-1-2 · The acceptance test bans all sends

**Major** · `egm-style` · PostgreSQL and final integration, lines 436–442, 474–476

“No send after owner detection” is broader than the write guard.

A test could fail on legitimate control traffic needed to drain a connection.

### style-1-3 · SQLite fixture timing is ambiguous

**Nit** · `egm-style` · SQLite and the shared parameter-limit fixture, lines 393–405

The fixture limits writes to one table but acceptance checks a second table.

The hook can veto the wrong transaction if the second table is used too early.

### style-1-4 · Build trees and suites are conflated

**Nit** · `egm-style` · Handoff checks and archive, lines 488–492

“Rerun the three suites” refers to three build directories containing multiple suites.

A reader could run unit tests and omit integration coverage.

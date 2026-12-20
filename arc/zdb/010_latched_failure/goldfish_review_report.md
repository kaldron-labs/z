# Goldfish Annotated Review Report

The [implementation plan](plan.md#detailed-implementation-plan) was approved
on 2026-12-20. All 13 findings are closed. Runtime verification remains
pending. Line numbers refer to the [original review](implementation_readiness_report.md)
of the earlier draft.

## Findings and decisions

### readiness-1-1 · Shutdown rejection can trigger failure

**Blocker** · `egm-implementation-readiness` · Core, memory store and restart, lines 286–293, 306–316, 374–382

[CommitResult](../../../zdb/src/ZdbStore.hh#L203) distinguishes success from an event. [AnyTable::committed](../../../zdb/src/Zdb.cc#L2301) treats every event as fatal.

A healthy stop racing a queued write can initiate failure handling. Filtering solely by stopping state would also hide a genuine commit failure during stop.

**CONTEST · Closed.** The finding assumes a new write can enter after orderly
shutdown closes admission. The [application contract](../../../zdb/README.md)
requires producers to quiesce before stop. [DB::stop_1](../../../zdb/src/Zdb.cc#L889)
waits for table closes before requesting store stop. PostgreSQL checks
[admission](../../../zdb_pq/src/ZdbPQ.cc#L2892) separately from draining
[queued and sent work](../../../zdb_pq/src/ZdbPQ.cc#L283). A write already
accepted can finish during stop without a shutdown rejection. This ordering
rules out the proposed healthy-shutdown race under the stated contract.
Preserve genuine backend errors during drain. No new event category or
change to CommitResult is justified by this finding.

### codebase-1-1 · Election can lose the startup completion

**Blocker** · `egm-codebase-details` · Core, memory store and restart, lines 306–325, 349–356

[deactivate](../../../zdb/src/Zdb.cc#L1094) can change Electing to Inactive. [holdElection](../../../zdb/src/Zdb.cc#L993) then returns before [electionDone](../../../zdb/src/Zdb.cc#L1029).

The engine handles pending transitions once Zdb reports completion. An interrupted initial election can miss that call. The saga scan test exercises a different phase.

**Closed · Adopted in the plan.** [Slice 1](plan.md#1-core-memory-store-and-restart)
now requires one call to `electionDone()` after failure deactivates an
electing host. Engine startup and application activation are distinct.
Keep the existing engine result and test duplicate failure, a late timer
and a pending stop.

### readiness-1-2 · Opening tables and election lack a failure owner

**Major** · `egm-implementation-readiness` · Core, memory store and restart, lines 306–325, 345–356

[start_1](../../../zdb/src/Zdb.cc#L631) advances when opens succeed, while [deactivate](../../../zdb/src/Zdb.cc#L1072) rejects Initialized. Guarding activation alone leaves the completion unspecified.

A store-wide failure can race successful open results. An application up callback or a start waiter could outlive the failed attempt.

**Closed · Adopted in the plan.** The election portion is covered by
codebase-1-1. [Slice 1](plan.md#1-core-memory-store-and-restart) now
requires `DB::start_1` to call `startFailed()` if any open failed or
the DB latched failure before aggregate completion. The regression case
releases a successful final open after failure and verifies rollback
and retry.

### readiness-1-3 · Delayed notifications can cross runs

**Major** · `egm-implementation-readiness` · PostgreSQL and final integration, lines 410–434, 444–454

[Loop::start](../../../zi/src/ZiEventLoop.cc#L72) installs the wake handler before backend startup completes. [Loop::stop](../../../zi/src/ZiEventLoop.cc#L133) queues completion before calling wake.

An off-thread notification cannot read owner state at detection. A queued notification may arrive behind stop and be classified using the next run’s state.

**CONTEST · Closed.** The proposed per-run identity is unnecessary under the
[orderly teardown contract](../../../docs/io.md#teardown). No normal
execution path was found where an already queued notification overtakes
stop and affects a new run. The plan already requires notification drain
before stop completion. Apply that requirement after closing ingress.

* [Scheduler submission](../../../zm/src/ZmScheduler.cc#L329) publishes
  work before invoking the wake handler on the caller. Published overflow
  work also takes precedence over newer submissions. [run and push](../../../zm/src/ZmScheduler.hh#L426)
  defer work. An on-thread invoke would run inline and cannot drain a queue.
* [Store stop](../../../zdb_pq/src/ZdbPQ.cc#L268) closes admission and
  waits for queued and sent work. [Loop stop](../../../zi/src/ZiEventLoop.cc#L133)
  removes the wake handler, queues loop completion on the owner and then
  calls wake directly. That last call is on the store thread in this path.
  It is distinct from a concurrent producer's wake.
* The current [store completion](../../../zdb_pq/src/ZdbPQ.cc#L291)
  is inline in the loop callback. If the proposed implementation posts
  another notification from the last wake, that notification can be
  behind loop completion. An actual [wake error](../../../zi/src/ZiEventLoop.cc#L207)
  is exceptional. No such failure was observed. The existing design's
  [drain requirement](plan.md#stop-completion-and-restart) covers queued
  notifications by posting final store completion back to the same SID
  from the loop callback after producers have stopped. Apply the same
  ordering to [startup rollback](../../../zdb_pq/src/ZdbPQ.cc#L630)
  when it stops a running loop. No new lock, generation or scheduler
  change is needed. This does not restore progress to a broken wake device.

**Checks.** The existing clang-debug ZmSchedProgressTest passed. Two
socket cases in ZiEventLoopTest failed inside the sandbox. All five
passed outside it. A temporary one-worker probe used the existing debug
libraries. On the owner it queued a marker, called loop stop, then queued
a second marker before yielding. The loop stop callback posted a final
continuation on the same worker. All 100 runs observed first marker,
loop stop callback, second marker, final continuation. The probe tested
queue order, without injecting an OS failure or running a PostgreSQL
restart. A producer still able to post after the drain would violate the
precondition and would need separate evidence.

### readiness-1-4 · Disconnect does not guarantee detection

**Major** · `egm-implementation-readiness` · PostgreSQL and final integration, lines 456–467

[Store::disconnect](../../../zdb_pq/src/ZdbPQ.cc#L346) calls [Loop::disconnect](../../../zi/src/ZiEventLoop.cc#L457), which closes the descriptor.

A local close alone guarantees neither another readiness event nor a libpq call. The connection still reaches [PQfinish](../../../zdb_pq/src/ZdbPQ.cc#L304).

**Closed · Fixture-only repair.** [Slice 3](plan.md#3-postgresql-and-final-integration)
uses private fixture access to shut down the isolated socket and drive
receive processing on the store thread. The fixture leaves descriptor
ownership with libpq and waits for detection before testing rejection. Runtime verification remains
pending.

### codebase-1-2 · Repeated rejections can flood the DB thread

**Major** · `egm-codebase-details` · Core, memory store and restart, lines 286–293, 306–316

Every event from the [write callback](../../../zdb/src/Zdb.cc#L2295) currently logs and posts failure. The error return also bypasses normal buffer eviction.

The plan requires a completion per rejected write but leaves redundant failure dispatch and buffer retirement unspecified.

**CONTEST · Closed.** Repeated diagnostics and scheduler posts during
failure are an accepted cost. [DB::fail](../../../zdb/src/Zdb.cc#L1043)
protects the pending saga drain and [deactivate](../../../zdb/src/Zdb.cc#L1076)
returns for an inactive host. Keep the existing callback contract.
[Slice 1](plan.md#1-core-memory-store-and-restart) verifies one error
completion per write, a single application down notification, successful
stop and completion of pending callbacks. Runtime verification remains pending.

### codebase-1-3 · Loss during a size query can leave a callback pending

**Major** · `egm-codebase-details` · PostgreSQL and final integration, lines 444–454

[Store::failed](../../../zdb_pq/src/ZdbPQ.cc#L475) skips the startup and table-open size phases. Their ordinary completions depend on a final result boundary in [size_rcvd](../../../zdb_pq/src/ZdbPQ.cc#L1025) and [sizeOpen_rcvd](../../../zdb_pq/src/ZdbPQ.cc#L2461).

A dead connection may never provide that boundary. Treating the measurement as optional cannot settle the outstanding start or open operation.

**Closed · Reassessed against [slice 3](plan.md#3-postgresql-and-final-integration).**
The repair covers both exclusions introduced in `b95e16c3b`. A query
error on a live connection completes the affected start or open once.
A lost connection drains the pending operation without waiting for the
final result boundary. Neither a late result nor a missing measurement
can turn failure into success. The plan also removes the permission-denied
fallback and requires tests for both phases, cleanup and retry.
Implementation and runtime verification remain pending.

### codebase-1-4 · Test controls and drain order are unspecified

**Major** · `egm-codebase-details` · PostgreSQL and final integration, lines 410–434, 456–467

The test plan names queued, sent and follow-up work but supplies no control point for setup errors or send counts. A wake error can be queued behind stop completion.

A timing-dependent test can pass without exercising the failing interval. A barrier taken only before loop shutdown misses notifications posted during shutdown.

**Closed · Adopted in the plan.** [Slice 3](plan.md#3-postgresql-and-final-integration)
gives the fixture private access to stage and verify queued, sent and
follow-up writes on the store thread. Test-side tracing checks actual
write submissions. Legacy tests must follow the failure contract.
Production scheduling and error handling stay independent of test
expectations. Finding 4 covers shutdown ordering.

### codebase-1-5 · File actions are implicit

**Major** · `egm-codebase-details` · Detailed Implementation Plan, lines 279–282, 496–499

Linked files mix implementation targets, references and archive outputs. The text does not label the individual file actions.

A reader cannot extract an explicit write list without interpreting which links are references.

**CONTEST · Closed.** The [implementation plan](plan.md#detailed-implementation-plan)
identifies edits in each step and names the phase index as the record
of results. Other links provide context. A separate file list would
duplicate the steps and could drift as the plan changes.

### style-1-1 · “Each failed shard” implies a shard latch

**Major** · `egm-style` · Core, memory store and restart, lines 337–340

Failure is store-wide, but the reset instruction refers to failed shards.

Other shards can retain counters ahead of their durable state.

**Closed · Out of scope.** The [plan](plan.md#stop-completion-and-restart)
removes the reset instruction and associated tests. `clearFailed()` only
clears the DB latch. No shard visits, cache invalidation or position
resets are added.

### style-1-2 · The acceptance test bans all sends

**Minor** · `egm-style` · PostgreSQL and final integration, lines 436–442, 474–476

“No send after owner detection” is broader than the write guard.

A test could fail on legitimate control traffic needed to drain a connection.

**Closed · Downgraded to minor.** [Slice 3](plan.md#3-postgresql-and-final-integration)
already guarded write submissions. The acceptance criterion now counts
writes, including retries and journal-position updates, and excludes
flush and sync traffic.

### style-1-3 · SQLite fixture timing is ambiguous

**Nit** · `egm-style` · SQLite and the shared parameter-limit fixture, lines 393–405

The fixture limits writes to one table but acceptance checks a second table.

The hook can veto the wrong transaction if the second table is used too early.

**CONTEST · Closed.** [Verification](plan.md#verification) already places
the additional write after failure detection. [Slice 2](plan.md#2-sqlite-and-the-shared-parameter-limit-fixture)
isolates the hook to the first table until it vetoes write 2 and requires
that only write 1 persisted. No fixture change is needed.

### style-1-4 · Build trees and suites are conflated

**Nit** · `egm-style` · Handoff checks and archive, lines 488–492

“Rerun the three suites” refers to three build directories containing multiple suites.

A reader could run unit tests and omit integration coverage.

**Closed · Adopted in the plan.** The [handoff checks](plan.md#handoff-checks-and-archive)
name both registered CTest suites in each build tree and require all six
at the final milestone.

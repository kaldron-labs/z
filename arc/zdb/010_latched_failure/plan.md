# Latching write failures in Zdb

* **Author:** hrogers-kaldron
* **Status:** Approved for implementation
* **Date:** 2026-12-20

## Overview

Failure ends the current run. A store that detects failure immediately
stops executing writes. Once stop completes successfully, the same DB
and store can start again.
On the DB thread, Zdb latches failure and tells the active application to
stop work through its existing down callback. Store detection can precede
that callback, so the store must independently reject intervening writes.

The design assumes that a PostgreSQL failure affects the whole server.
Under Zdb's upstream operating invariants, a server that fails write 2
cannot independently commit writes 3 and 4 from the same pipeline. This
is a premise of the design. The latch cannot recall commands already sent.

## The Problem

[StoreTbl::write_](../../../zdb_sl/src/ZdbSL.cc#L2340) reports a SQLite
write error through the commit callback. On the normal write path,
[AnyTable::committed](../../../zdb/src/Zdb.cc#L2295) runs inline and posts
failure handling to the DB thread. The store can resume processing its queue
before that thread runs. If write 1 committed and write 2 failed, attempting
queued writes 3 and 4 risks leaving a journal with 1, 3, 4. Recovery uses
the [highest update number](../../../zdb/src/Zdb.cc#L2386) for each table
and shard and can skip the missing change.

On 2026-12-10, commit `b95e16c3b` (`[zdash] Overhaul telemetry browsing
and diagnostics`) introduced PostgreSQL size queries and exempted both
from normal failure handling. A failed query could then appear as a
successful start or table open with an unavailable size. The same commit
added the permission-denied fallback to the integration test.

## Goals

* Each store's detecting thread sets its own plain Boolean before calling
  out. The failure covers every table and shard in that store.
* Reject new and queued writes before further mutation or send. Give every
  rejected write with a pending callback exactly one error completion.
* Latch failure in `DB::fail()`, stop DB-thread write dispatch and use the
  existing application shutdown contract to stop new application writes.
* Clear each latch on its owning thread at successful stop completion.
  Permit restart with the same DB, store and table handles.
* Prove the store guard works while DB failure handling is delayed, and
  verify that the active application receives the failure notification.

## Non-Goals

* Invalidating caches, adding shard visits or changing UN, SN or
  replication positions during shutdown or restart.
* Handling independent PostgreSQL statement failures followed by successful
  commands already sent to the server.
* Changing PostgreSQL pipelining, sync points, transaction boundaries,
  persisted metadata, replay rules or failover selection.
* Repairing old gaps, retrying failed writes or inferring rollback from
  a lost acknowledgement.

## Technical Plan (Architecture)

### Ownership and notification

Keep one `bool m_failed` per store instance on its execution thread.
Never read it from a table shard or the DB thread. Set it at the point
of detection, before logging, issuing callbacks or returning to the queue.
A second failure cannot reopen admission. Keep the existing
[store interface](../../../zdb/src/ZdbStore.hh#L267).

```text
table shard     submit write
                     ↓
store thread    check store latch → attempt write → failure
                                                      ↓
                                    set store latch before callback
                                      ├─ CommitFn → committed()
                                      └─ FailFn   → storeFailed()
                                                      ↓ posted
DB thread                           DB::fail() → latch failure
                                               → deactivate(true)
                                               → downFn(db, true) if active
```

The two callback routes are alternatives. A write with a known error
returns it through its own `CommitFn`. An independent store failure uses
`FailFn`. Preserve the [local startup insert](../../../zdb/src/Zdb.hh#L1680)
callback, which returns failure directly to startup. Rejected operations
must release their buffers and complete their callers even when the first
failure has already initiated shutdown. Never advance a commit position
or send a success acknowledgement for a rejection.

### Store execution

| Store | Detection and enforcement |
| --- | --- |
| [SQLite](../../../zdb_sl/src/ZdbSL.cc#L2211) | Put the flag on `Store` in [ZdbSL.hh](../../../zdb_sl/src/ZdbSL.hh). Check at entry to `write_`, before the duplicate check and transaction. Latch before forwarding a write error, including a failed commit. Preserve transaction cleanup. |
| [Memory](../../../zdb/src/ZdbMemStore.cc#L150) | Put the flag on the shared store object accessible to all tables in [ZdbMemStore.hh](../../../zdb/src/ZdbMemStore.hh#L686). Check inside the posted write before loading or changing a row. Latch before update or delete error callbacks. Route simulated failure through the store thread before invoking `FailFn`. |
| [PostgreSQL](../../../zdb_pq/src/ZdbPQ.cc#L2883) | Put the flag on `Store` in [ZdbPQ.hh](../../../zdb_pq/src/ZdbPQ.hh). Check on admission and again when dequeuing a write for send, including retries and the follow-up that records a delete or skipped insert. Latch before `write_failed` delivers the error and before forwarding connection or event-loop failure. |

### PostgreSQL startup and runtime notifications

At [event-loop registration](../../../zdb_pq/src/ZdbPQ.cc#L174), separate
setup errors from runtime failures. During setup the loop can report the
same error through its failure handler and its start result. While the
backend's `StartFn` is pending, preserve the first setup diagnostic on the
store thread and let startup cleanup report it once through `StartFn`.
Do not enqueue or invoke the store's runtime `FailFn` for that error.
This decision must precede deferral so the error cannot reach a later run.

After successful backend startup, post runtime failure notifications to
the store thread, moving the exception into the posted work. Only the store thread may set the latch and forward the
failure through `FailFn`. If the loop detects failure on that thread,
set the latch immediately before posting notification so another send
cannot slip through. Off-thread callbacks must leave store state untouched.
Keep the store alive until posted notifications drain. A failure of the
[scheduler wake itself](../../../zi/src/ZiEventLoop.cc#L196) must not
recursively retry that same wake. Delivery while the wake mechanism is
broken remains a separate issue in the [review](verify_plan.md).

For PostgreSQL, distinguish unsent work in `m_queue` from commands in
`m_sent`. After failure, prevent queued writes from reaching libpq.
Keep stop processing runnable. A fatal consume, flush or sync error in
[recv](../../../zdb_pq/src/ZdbPQ.cc#L352) or
[send](../../../zdb_pq/src/ZdbPQ.cc#L511) must enter the failure path
even where the current branch only logs and returns. Ordinary backpressure
does not indicate failure.

Retain the correspondence between already sent commands and their results.
A terminal connection loss must complete outstanding work without waiting
for replies that cannot arrive. Retire each callback once, accounting for
the current command before draining queues. Do not invalidate a queue node
while its result handler or a nested notice callback is using it. Preserve
the existing stop completion and release table references before closing.
No new pipeline boundary or database write is required.

### Core admission and lifecycle

In [DB::fail](../../../zdb/src/Zdb.cc#L1043), latch on the DB thread
before the saga and deactivation branches. Preserve the existing handling
of duplicate failures during saga drain. Failure must remain observable
even when the host is already inactive.

[Deactivation](../../../zdb/src/Zdb.cc#L1085) clears `m_appActive` and
calls [downFn](../../../zdb/src/Zdb.cc#L1124) synchronously on the DB
thread if the application was active. On `downFn`, the application must
stop accepting new work, abandon all outstanding application work and
release all retained rows. After restart it must fetch rows anew.
Zdb still drains its own callbacks and releases its internal references.

Check the DB-owned latch before initiating further write-producing work
on the DB thread, including dispatch of inbound replication and recovery.
Preserve startup error propagation when the application has yet to become
active. Neither path can depend on receiving an application callback.

[Table shards](../../../zdb/src/Zdb.cc#L2256) submit directly. They never
read the DB thread's Boolean. Work already running or queued on a shard
can still reach the store after notification. The store's own latch rejects
it before execution. The application callback alone cannot cancel such
work or establish that a store has failed when only core has failed.

### Stop completion and restart

Initialize each latch to false. Keep it set through deactivation, late
successes, attempted reactivation and the start of shutdown. Only completed
cleanup clears it. Calling `start()` or receiving a heartbeat cannot clear
a failure. Keep stopped stores closed to writes until a new run opens them.

1. **Store thread.** Finish pending callbacks and close the backend before
   clearing the store latch, immediately before reporting successful stop.
   For [SQLite](../../../zdb_sl/src/ZdbSL.cc#L1037), include the already
   closed path and require successful connection close. For
   [PostgreSQL](../../../zdb_pq/src/ZdbPQ.cc#L287), finish event-loop
   shutdown, queued failure notifications and connection cleanup. For
   [memory](../../../zdb/src/ZdbMemStore.hh#L950), override the
   [inline default stop](../../../zdb/src/ZdbStore.hh#L282) to complete on
   the store thread after earlier work. Preserve stored rows and indexes.
2. **Shared DB completion.** [Normal stop](../../../zdb/src/Zdb.cc#L916)
   and [failed-start rollback](../../../zdb/src/Zdb.cc#L654) already
   stop the store and drain callbacks. Leave that ordering intact.
   At successful stop completion, call `DB::clearFailed()` on the DB
   thread before invoking the caller's completion. The helper clears
   only the DB latch. Preserve the latch on close failure.
3. **Engine completion.** Normal stop reports `stopped(ok)`. Startup
   rollback reports `started(false)` even if cleanup succeeded. Neither
   path needs another stop. [ZmEngine](../../../zm/src/ZmEngine.hh#L304)
   may dispatch a queued start or release the owner during completion.
   Do not access the DB afterward. A [backend start error](../../../zdb/src/Zdb.cc#L618)
   bypasses this drain because the backend unwinds its own start attempt.
   Keep that path and election handling separate.

### Verification

1. Commit 1, force a store failure at 2 and hold DB failure processing.
   Queue 3 and 4 before detection, then submit another write on a different
   table or shard after detection. Verify no later mutation, no false
   success and exactly one completion per request. Check SQLite after
   reopening and inspect memory before teardown.
2. For PostgreSQL, use connection loss with unsent work queued. Count
   write submissions after detection, including retries and journal-position
   updates. Verify stop completes with outstanding results. Do not simulate
   an isolated SQL error followed by successful server execution.
3. Trigger failure with an active application. Verify that the DB latch
   is set before the callback, that the application receives one
   `downFn(db, true)` and that duplicate failure does not repeat it.
   Have the application fixture release all retained rows and abandon
   outstanding work in `downFn`. Test DB-driven dispatch while
   inactive and failure before application activation.
4. After failure, deliver a late success and attempt reactivation. Verify
   no writes resume. Hold stop completion and queue a start. Release the
   drain and verify the same handles reopen, old callbacks cannot affect
   the new run and a new write commits. Test healthy restart and preserved
   memory data separately. Force a close error and
   verify the latch remains set.
5. Trigger event-loop failure from a submitting thread and from the store
   thread. Verify callback affinity, latch ordering and single notification.
6. Preserve [scanFail](../../../zdb/test/ZdbSagaTest.cc#L2029) with and
   without a pending stop. Verify one failed start followed by successful
   startup on the same DB. Run the two [parameter-limit write cases](../../../zdb/test/ZdbRepairTest.hh#L304)
   in separate runs, closing the direct test table before each stop.
   Confirm a second write in a failed run is rejected and the subsequent
   saga succeeds after restart.

## Alternatives Considered

### Rely on DB deactivation alone

This would reuse the existing callback path without changing the stores.
The author ruled it out because the store can return from the error callback
and execute queued writes before the DB thread processes failure. Even an
immediate application shutdown cannot withdraw those writes from the queue.

### Broadcast failure to every table shard

A local flag on each shard could suppress submissions once that shard
processed the notification. It would leave the same interval before
delivery and would still require a store latch. The author chose the
existing application contract instead. The active application stops
originating work on `downFn(db, true)`, and the DB thread stops dispatching
replication and recovery work. Neither requires a separate shard broadcast.

### Change PostgreSQL write ordering or recovery

Serializing writes would prevent sending ahead at the cost of waiting for
each result. Transactional batches would change which writes roll back
together. Persisting a recovery ceiling or replay window would let recovery
revisit earlier update numbers, but would require new durable metadata and
a way to replay changes safely over rows already modified or deleted.

The author excluded these changes because they address an independent
statement failure followed by successful commands on the same server.
The agreed failure model excludes that sequence. If that assumption changes,
the store latch alone cannot protect commands already sent.

### Keep failure latched for the lifetime of the instance

Clearing the latch at successful stop completion lets the same objects
restart. Clearing it at deactivation would expose queued work from the
failed run. See the [reopen evaluation](reopen.md).

## Detailed Implementation Plan

Implement the following slices in order. Each slice includes its tests.
Keep the existing public callback signatures, database schemas, wire
format, pipeline boundaries and engine FSM. Each step names the existing files to
edit alongside the required changes. Other links provide context. Update
the [phase index](index.md) with implementation and verification results.
No file creation or deletion is planned.

The failure contract determines production behavior. Update legacy tests
whose expectations conflict with it. Give a fixture narrow friend access
when it needs to simulate a failure or inspect internal state. Keep test
controls in the fixture and preserve the public API, production scheduling
and error handling. Record any scenario the fixture cannot establish as
unverified.

### 1. Core, memory store and restart

1. In [ZdbStore.hh](../../../zdb/src/ZdbStore.hh), document the contract
   on `StoreTbl::write`, `CommitFn`, `FailFn` and `Store::stop`. The
   detecting store sets its flag before delivering a write error or
   independent failure. Reject a subsequent write even if its UN looks
   like a duplicate. A rejection while already failed or closing must
   complete its callback without starting another store failure. Preserve
   the original error for the first failing request. A normal shutdown
   rejection does not itself indicate backend failure.

   Keep the existing `CommitFn` error result and `AnyTable::committed()`
   path for each write rejected after failure. Accept repeated diagnostics
   and DB failure posts during this drain. Do not add a rejection type,
   synchronization or suppression mechanism. Repeated calls must preserve
   pending saga completions and notify the active application only once.

2. In [ZdbMemStore.hh](../../../zdb/src/ZdbMemStore.hh), place the flag
   in the shared `Store__` base used by every table. Implement start and
   stop completion on its configured thread. Keep stopped admission closed
   independently of the failure flag. Route simulated failure to that
   thread, using direct execution when already there. Set the flag before
   calling the registered failure handler. In
   [ZdbMemStore.cc](../../../zdb/src/ZdbMemStore.cc), guard the posted
   write before decoding. Latch both missing-row error exits in update
   and delete. Preserve existing duplicate insert success, UN accounting
   and stored data across stop.

3. In [Zdb.hh](../../../zdb/src/Zdb.hh) declare the private DB flag and
   `DB::clearFailed()`. In [Zdb.cc](../../../zdb/src/Zdb.cc) set the flag
   on entry to `DB::fail()`. Preserve saga drain and startup continuations.
   A repeated call may still owe a lifecycle completion. Avoid an
   unconditional early return that would suppress it. Retain the existing
   active application check for a single down callback. Check the flag
   before inbound replication updates progress or dispatches to a shard,
   before starting recovery work, and before returning to active service.
   Keep control traffic and shutdown processing runnable. Shards keep
   their existing direct submissions. A core-only failure allows previously
   admitted work to finish on a healthy store.

   In the aggregate table-open completion in [DB::start_1](../../../zdb/src/Zdb.cc#L631),
   call `startFailed()` and return if `!ok || db->m_failed`. Let all
   outstanding opens complete before rollback. Only advance to the saga
   catalog or election if every open succeeded and the DB is still healthy.

   If failure interrupts an election, remember whether the host was
   `Electing` before [deactivate(true)](../../../zdb/src/Zdb.cc#L1059).
   Cancel the election timer on that path. After deactivation has set
   the host to `Inactive` and finished `setNext()`, call
   [electionDone()](../../../zdb/src/Zdb.cc#L1029) exactly once as the
   last action. A duplicate failure or late election callback must not
   complete the election again. Keep the failure latch set until stop.
   Preserve the existing engine result. For `Starting` and `StopPending`,
   `started(true)` completes engine startup without activating the
   application. For `Stopping` and `StartPending`, the helper resumes
   shutdown. Leave the saga rebuild failure path unchanged.

4. In `Zdb.hh` and `Zdb.cc`, call `clearFailed()` from the existing
   DB-thread completions in `stop_2()` and `startFailed()` when store
   stop succeeds. Carry stop success by value into those completions.
   Leave `drainShards()` unchanged. On close error keep admission closed,
   report unsuccessful stop and reject a new start before opening tables.
   Preserve each caller's existing engine transition as described in
   [stop completion and restart](#stop-completion-and-restart).

5. In [ZdbMockStore.hh](../../../zdb/test/ZdbMockStore.hh), extend the
   existing deferred work and callback controls to hold stop completion
   and inject one close error. Route injected write failure through the
   store owner before callback delivery. Keep a separate core-only case.
   In [ZdbSagaTest.cc](../../../zdb/test/ZdbSagaTest.cc), retain both
   `scanFail` variants and add the memory, lifecycle and restart
   cases in [Verification](#verification). Exercise a real missing-row
   error as well as the mock. Hold the DB thread with a deterministic
   barrier while the store processes 2, 3 and 4. Observe completions
   independently of the blocked DB thread. Release the barrier before
   waiting for shutdown. Verify initial failure, duplicate failure,
   simulated store failure and core-only failure separately.

   In the active DB backlog case, count each completion separately.
   Require one error completion for the failed write and for each
   rejected write, exactly one `downFn(db, true)` for the run and
   successful stop after all pending callbacks drain. Do not assert a
   single DB failure post.

   Hold the final table-open callback, deliver a store failure and wait
   for the DB thread to latch it. Release the callback with success.
   Verify one failed start, no catalog work, election or activation, and
   a successful retry after rollback on the same handles.

   Hold an initial multi-host election open and fail the DB, both with
   and without a pending stop. Repeat the failure and deliver a late
   election callback. Require one successful engine start completion,
   no `upFn`, no new write dispatch and one completion for each requested
   stop. In the case without a pending stop, verify the latch remains set
   until explicit stop. Verify restart on the same handles after stop.

6. Update [Zdb's README](../../../zdb/README.md) with the `downFn`
   obligations to abandon outstanding work and release all retained rows.
   Explain same-handle restart and distinguish down notification from
   completed stop. Document
   the new test cases in [the unit test guide](../../../zdb/test/README.md).

**Acceptance.** In the existing Zdb configuration, build and pass
`ZdbSagaTest`, the remaining Zdb unit suite and the Zdb integration suite,
including `zdbsagareptest`. Require the original failed-start callback
counts, no repeat activation before stop and successful queued restart.
Verify healthy restart separately.
Confirm ordinary writes add no allocation, lock,
cross-thread read of a plain flag or additional scheduler hop.

### 2. SQLite and the shared parameter-limit fixture

1. In [ZdbSL.hh](../../../zdb_sl/src/ZdbSL.hh), add the store-owned flag
   and owner-only access for `StoreTbl`. In [ZdbSL.cc](../../../zdb_sl/src/ZdbSL.cc),
   distinguish stopped, failed and writable states before `write_` checks
   idempotence. Latch invalid shard, input size and transaction errors
   before completing the callback. Keep exception handling scoped to
   backend operations so callback exceptions cannot invoke the callback
   twice. Preserve rollback and update row counts and maxima only after
   successful commit. Clear the flag after successful close, including
   the already closed case. Keep it set on close error.

2. In [ZdbRepairTest.hh](../../../zdb/test/ZdbRepairTest.hh), split
   `repairSize` so each invalid write is the first failure of its run.
   Keep the independent read size checks. After each original size error,
   submit a valid write and verify rejection exactly once. Close the
   direct store table, await DB stop, start the same handles and reopen
   the test table as needed. Run the successful saga on a clean run.
   This fixture is shared with PostgreSQL. Stage the shared
   rejection assertion with slice 3 so both implementations are ready.

3. Extend [zdbsltest.cc](../../../zdb_sl/itest/zdbsltest.cc) using its
   isolated database. Install a one-shot `sqlite3_commit_hook` on the
   store connection on its owning thread after write 1 commits. Veto
   the next commit, then allow all others so unintended execution of 3
   or 4 is observable. Restrict the fixture to the test table's writes
   during this interval. Remove the hook on the owner before close and
   keep its context alive through removal. Inspect persisted rows and
   reopen. Verify that the store accepts a new write after restart.
   Document rollback and reopen behavior in [the SQLite guide](../../../zdb_sl/README.md).

**Acceptance.** Build and pass `ZdbSLTest`, `zdbsltest`, `zdbsagatest`
and `zdbslrepltest` in the SQLite configuration. Require only 1 durable
before retry, no mutation in the second table, original size errors in
both runs, one error per rejection and successful restart after rollback.

### 3. PostgreSQL and final integration

1. In [ZdbPQ.hh](../../../zdb_pq/src/ZdbPQ.hh), add the store flag and
   private owner-thread failure and drain operations. Keep the existing
   startup and open phase flags separate. In [ZdbPQ.cc](../../../zdb_pq/src/ZdbPQ.cc),
   replace the copied event-loop failure handler with a store-thread
   continuation. On the store thread, classify a setup failure before
   posting. In particular, [loop creation](../../../zi/src/ZiEventLoop.cc#L68)
   and [socket registration](../../../zdb_pq/src/ZdbPQ.cc#L188) already
   report unsuccessful setup to their callers. For these paired reports,
   retain the original exception for the existing startup error path.
   Do not initiate cleanup from both handlers. If an error has no paired
   result while startup is pending, initiate startup cleanup once so the
   caller still receives a completion.

   In [start_failed_](../../../zdb_pq/src/ZdbPQ.cc#L648), finish backend
   cleanup and consume the diagnostic before releasing the pending
   `StartFn`. Leave no queued runtime notification or latched setup error
   for a retry. Preserve the existing failed start result in Zdb core.
   [Successful startup](../../../zdb_pq/src/ZdbPQ.cc#L657) enables normal
   runtime reporting. Move the exception and preserve store lifetime until
   notification completes. Latch immediately for an on-thread runtime error.
   Post off-thread
   notifications without mutating store state. For an error originating
   in the scheduler wake itself, enqueue without recursively waking the
   same failing descriptor. Delivery then depends on the owner resuming.
   This plan does not repair a permanently broken scheduler wake.

2. Guard the posted write, dequeue, retry and follow-up write paths.
   Distinguish a live connection under backpressure from a terminal send
   failure before requeuing `Again`. On a known bad connection, retain
   ownership of the current request, latch and complete it once. Route
   fatal consume, flush, sync and connection notice errors through the
   same owner-thread path. Preserve existing per-command sync. Do not
   send any new write, including a journal-position update, after failure.

3. Complete failure processing after the active libpq call and result
   dispatch have unwound. Use the existing queue nodes and per-operation
   failure continuations. For an intact connection, retire sent replies
   in order. On terminal loss, detach remaining work once and fail it
   without waiting for socket readiness. Skip callbacks already consumed,
   including the failed write whose buffer has moved. Resolve startup,
   open and stop continuations separately from ordinary queries. Ensure
   a queued stop reaches loop shutdown with empty queues. Clear failure only after loop shutdown,
   posted notifications and connection cleanup. Keep this work linear in
   outstanding requests with no new per-write allocation.

   Failure to execute a DB query is fatal, including a query issued for
   telemetry. Remove both `StartState::Size` and `OpenState::Size`
   exceptions in [Store::failed](../../../zdb_pq/src/ZdbPQ.cc#L475).
   Validate the combined `zdb.meta` and `zdb.mrd` result at startup and
   each relation's result at open. Require exactly one row and one
   non-null binary `int8` field of the expected width for each query.
   Query errors, permission denial, missing or malformed results and
   connection loss are fatal even when the connection remains usable
   after a query error. A measured value of zero is valid.

   In [size_rcvd](../../../zdb_pq/src/ZdbPQ.cc#L1025), fail startup through
   the existing failed-start path and complete `StartFn` once without
   a runtime `FailFn`. In [sizeOpen_rcvd](../../../zdb_pq/src/ZdbPQ.cc#L2461),
   latch failure before returning the error through `open_failed` once.
   Let the aggregate open result trigger DB startup rollback. Preserve
   runtime connection-loss reporting after backend startup. Never wait
   for another result on a lost connection or let a trailing result
   complete an already failed request. Reset measurement validity on each
   attempt, remove the optional `m_sizeUnavailable` and `m_sizeMissing`
   bookkeeping from the declarations, resets and `publishSize` guard.
   Balance `m_sizeOpening` once per open on either outcome. Invalidate
   the aggregate on failure so a later successful open or a queued
   publication cannot publish a partial size. Preserve the last complete
   observation and the existing growth accounting for successful writes.

4. In [ZdbPQTest.cc](../../../zdb_pq/test/ZdbPQTest.cc), test callback
   dispatch from both threads and terminal versus retryable send outcomes.
   Exercise the paired setup reports and an unpaired startup error.
   In [zdbpqtest.cc](../../../zdb_pq/itest/zdbpqtest.cc), force loop setup
   failure after connection creation. Require one failed `StartFn` with
   the original diagnostic, zero runtime `FailFn` calls and no activation.
   Immediately retry with the same handles, drain pending work and verify
   that the DB stays active.

   Exercise both size phases with query errors, invalid results and
   connection loss before the final response. Verify one error completion
   for each affected operation, no activation, no partial size publication
   and successful retry after cleanup. In [the size fixture](../../../zdb_pq/itest/zdbpqtest.cc#L641),
   remove the SQLSTATE `42501` fallback and both unavailable-size branches.
   Require the independent comparison query to succeed. Test denial in a
   separate startup attempt with restricted access, before the fixture
   assumes a successful start. Require a failed start and skip the growth
   write on that attempt. Retain size and growth assertions for a permitted
   connection and cover a valid zero measurement in the unit test.

   In [ZdbPQ.hh](../../../zdb_pq/src/ZdbPQ.hh#L1907), declare a test
   fixture as a friend of `Store`. Define it in `zdbpqtest.cc`. On the
   store thread, stage and assert each precondition before injecting
   failure. Exercise an unsent write in `m_queue`, a write awaiting a
   reply in `m_sent` and a queued journal-position follow-up. Use separate
   cases where needed. Drive the existing store paths without adding
   pauses or branches to production code.

   For runtime loss, have the fixture call `shutdown` in both directions
   on the isolated store socket. Check the result, leave the descriptor
   owned by libpq and drive `recv()` on the store thread. Leave
   `Store::disconnect` and the shared event loop unchanged.
   From the test driver, wait with a bounded timeout for one runtime
   `FailFn` before submitting a new write. Require rejection and one
   completion per outstanding operation. Verify stop completes without
   another server reply. Use test-side tracing at the libpq boundary
   to check for write submissions after detection. An empty queue alone
   cannot prove that no write was sent.
   Verify successful reopen without stale commands. Run the shared
   parameter-limit rejection checks in `ZdbRepairTest.hh` for both stores.
   Update [the PostgreSQL guide](../../../zdb_pq/README.md) with the
   server-wide assumption, required access to `pg_total_relation_size`
   and the limit on recalling already sent work.

**Acceptance.** Build and pass `ZdbPQTest`, `zdbpqtest`,
`zdbpqcontinuationtest` and `zdbpqsagatest` with the configured test
server. Require the startup callback counts and successful immediate
retry above. Once the store thread detects failure, require zero new
write submissions, including retries and journal-position updates.
Exclude flush and sync traffic from the write count. Verify no recursive
wake, one completion per operation, stop without another server reply
and a successful restart. A skipped database test leaves verification
pending.

### Handoff checks and archive

At each slice boundary, inspect the diff against the [engineering rules](../../../docs/guidelines.md),
[C++ rules](../../../docs/cpp.md), [style](../../../docs/style.md),
[framework](../../../docs/framework.md), [thread ownership](../../../docs/io.md)
and [audit checks](../../../skills/audit/SKILL.md). Repair findings and
rerun affected checks before proceeding. Follow the [test guide](../../../docs/testing.md)
and [build constraints](../../../skills/build-and-test/SKILL.md). Batch
incremental builds at these milestones. Run both registered CTest suites
in each affected build tree with failure output enabled.

| Build tree | Unit suite | Integration suite |
| --- | --- | --- |
| `build/zdb-saga-debug` | `zdb-unit` | `zdb-integration` |
| `build/zdb-sl-debug` | `zdb_sl-unit` | `zdb_sl-integration` |
| `build/db-pq-native` | `zdb_pq-unit` | `zdb_pq-integration` |

Rebuild dependents only at the final milestone. Rerun all six suites,
check the final diff and perform the final Valgrind leak and corruption
check on the failure and restart cases. Record actual pass, fail and
unavailable results. Never infer a pass from a missing fixture.

Record implementation and verification results in the [phase index](index.md).
The [review decisions](goldfish_review_report.md) close all 13 readiness
findings. The [plan review](verify_plan.md) and [reopen evaluation](reopen.md)
document the design history. No new build targets, public
store APIs or production schema changes are planned.

# Latched failure design review

Reviewed the draft of the [approved plan](plan.md) against [verify-plan](../../../skills/verify-plan/SKILL.md)
and the current implementation. This is a source review before Detailed
Implementation. The findings below informed the approved plan. The review accepts
the server-wide PostgreSQL failure assumption, failure until stop completes
and the application's existing down callback.

## High priority

### 1. The event-loop failure callback can run on the submitting thread

[Store execution](plan.md#store-execution) requires the PostgreSQL store thread
to set a plain Boolean before forwarding event-loop errors.
[Scheduler submission](../../../zm/src/ZmScheduler.cc#L329) invokes the
[wake function inline](../../../zm/src/ZmScheduler.hh#L596).
[ZiEventLoop](../../../zi/src/ZiEventLoop.cc#L72) installs a wake function
whose [OS wake failure](../../../zi/src/ZiEventLoop.cc#L196) calls
[the failure handler directly](../../../zi/src/ZiEventLoop.cc#L633).
Writing the store Boolean there can race the store thread. Posting back
through the same broken wake mechanism also needs a progress guarantee.

The approved plan posts loop failure notifications to the store thread
and latches immediately for on-thread detection. This resolves ownership.
One exceptional case remains. [run](../../../zm/src/ZmScheduler.hh#L426)
can reenter a failing wake, while push alone cannot wake an owner blocked
in [epoll_wait](../../../zi/src/ZiEventLoop.cc#L501). Verify this case
separately from connection failure. Do not promise bounded delivery from
a broken wake without a working way to resume the owner.

### 2. Restart and parameter-limit tests need different handling

* [ZdbSagaTest](../../../zdb/test/ZdbSagaTest.cc#L2065) explicitly fails
  the DB twice during recovery, then [requires the same DB to restart](../../../zdb/test/ZdbSagaTest.cc#L2088).
  The stop-completion reset now preserves this contract. Retain the
  deferred callback and duplicate-failure checks.
* [repairSize](../../../zdb/test/ZdbRepairTest.hh#L304) requires two
  distinct size errors on one store, then [continues into saga writes](../../../zdb/test/ZdbRepairTest.hh#L349).
  [SQLite](../../../zdb_sl/src/ZdbSL.cc#L2339) returns a commit error and
  [PostgreSQL](../../../zdb_pq/src/ZdbPQ.cc#L2566) invokes write_failed
  before sending. Both [SQLite](../../../zdb_sl/itest/zdbsagatest.cc#L856)
  and [PostgreSQL](../../../zdb_pq/itest/zdbsagatest.cc#L867) enable these
  checks. Under the plan's all-write-error rule, isolate each first-error
  case and the subsequent successful saga in separate runs. Verify the next
  write receives a latched rejection without executing. Preserve checks
  for both original error messages.

## Medium priority

### 3. Separate core-only failure from store failure in the acceptance tests

[Shard submissions](plan.md#core-admission-and-lifecycle) can already be queued when
[DB::fail](../../../zdb/src/Zdb.cc#L1043) runs independently of a store
error. The store has no evidence of that failure. Limit the no-mutation
assertion to a latched store. For core-only failure, verify no fresh DB
dispatch, including no [replication position update](../../../zdb/src/Zdb.cc#L2043)
before rejection, and no new application work after downFn. Explicitly
record the permitted outcome for previously admitted shard work.

The [mock failure hook](../../../zdb/test/ZdbMockStore.hh#L240) returns
before entering the memory store. Exercise a real memory-store error
and its simulated FailFn separately. Count mutations and callback results
per request across two tables. A mock-only test cannot prove the guard.

### 4. Define how PostgreSQL exits retries and drains callbacks

[sendPrepared](../../../zdb_pq/src/ZdbPQ.cc#L1438) maps every unsuccessful
send to Again. [send](../../../zdb_pq/src/ZdbPQ.cc#L555) puts that work
back at the head. Specify how a known broken connection exits this loop
so stop cannot remain behind the retried write. Cover a failed send before
the work enters m_sent, a notice during result processing, and a disconnect
with a queued stop. Test that no wake or callback is needed from a dead
connection and that every pending operation completes once.

## Scope, cost and verification

[DB::startFailed](../../../zdb/src/Zdb.cc#L647) already calls
[started(false)](../../../zdb/src/Zdb.cc#L659) after startup rollback.
The later [readiness review](goldfish_review_report.md) identified a
separate interrupted election path. The plan now uses `electionDone()`
after deactivation on that path and leaves the engine FSM unchanged.

The existing callbacks and store-wide m_failed name fit the interfaces.
Keep guards constant-time. A single pass over pending work on terminal loss
is justified by callback ownership. Avoid per-table scans, queue copies,
and new payload allocations. [committed](../../../zdb/src/Zdb.cc#L2300)
logs and posts DB failure for every error. The [readiness decision](goldfish_review_report.md)
accepts repeated posts and requires one completion per write and one
application down notification.
No replay, schema or pipeline changes are needed under the stated premise.

The [implementation plan](plan.md#detailed-implementation-plan) names the
affected fixtures and requires passing results per [slice](../../../skills/project-constraints/SKILL.md).
Use the [existing build configuration](../../../skills/build-and-test/SKILL.md)
and incremental milestones. Include ZdbSagaTest, memory replication and
saga integration, both store saga suites and a PostgreSQL disconnect test.
Require successful checks of ownership, shutdown, callback counts and
persisted state, then rebuild dependents at the final milestone. No builds
or runtime tests were performed for this document review.

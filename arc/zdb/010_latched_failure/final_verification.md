# Verification of the approved latched failure plan

Reviewed [plan.md](plan.md) against [verify-plan](../../../skills/verify-plan/SKILL.md)
and the source in this checkout. The approved plan now incorporates the
startup repair in finding 1. Finding 2 is outside the scope of this plan.
The [approved implementation steps](plan.md#detailed-implementation-plan)
and [readiness decisions](goldfish_review_report.md) supersede earlier
recommendations below.

## High priority

### 1. One startup failure reaches two different handlers

The [PostgreSQL plan](plan.md#3-postgresql-and-final-integration) posts
event-loop errors to the store thread. Consider a failure creating the
event loop after the PostgreSQL connection opens.

1. [Loop::start_](../../../zi/src/ZiEventLoop.cc#L87) calls
   [failed](../../../zi/src/ZiEventLoop.cc#L633) and returns false.
   [PostgreSQL registers](../../../zdb_pq/src/ZdbPQ.cc#L174) the handler
   that forwards this error through the store's FailFn.
   [DB::storeFailed](../../../zdb/src/Zdb.hh#L2144) posts DB::fail().
2. [Loop::start](../../../zi/src/ZiEventLoop.cc#L68) sees false and
   [completes StartFn with an error](../../../zi/src/ZiEventLoop.cc#L620).
   [PostgreSQL](../../../zdb_pq/src/ZdbPQ.cc#L184) calls
   [start_failed_](../../../zdb_pq/src/ZdbPQ.cc#L648) after cleanup.
   [DB::start_](../../../zdb/src/Zdb.cc#L618) reports started(false)
   directly, bypassing the proposed clearFailed helper.

This is one asynchronous failure notification and one required start
completion. Neither is a write callback. The two paths exist today.
The new latches introduce the risk. An early FailFn can set a DB latch
that this path never clears. A deferred notification can arrive after
cleanup and affect a retry.

**Adopted in the [plan](plan.md#postgresql-startup-and-runtime-notifications).**
Report this setup error through startup cleanup once. Preserve the original
diagnostic for `StartFn` and suppress a runtime `FailFn` for the paired
report. Leave no queued failure to reach the next run.

**Test.** Force loop setup failure after the connection opens. Require
one failed startup completion, zero runtime failure notifications and
no activation. Retry immediately with the same handles and verify that
the DB stays active after pending callbacks drain.

### 2. A peer can retain a recovery position beyond the durable data

**Out of scope.** The earlier draft proposed resetting recovery positions.
The [current plan](plan.md#non-goals) leaves those positions unchanged.
The following scenario records the original review concern.

[dbStateRefresh](../../../zdb/src/Zdb.cc#L2005) merges higher values
through [DBState::updateSN and update](../../../zdb/src/Zdb.hh#L258).
It cannot lower a previously published position.

There is also a second copy on a surviving peer. Suppose a follower
advertised next UN 5 before the store failed. On reopen its durable next
UN is 2. [Disconnect](../../../zdb/src/Zdb.cc#L1480) and
[association](../../../zdb/src/Zdb.cc#L1356) retain the peer's DBState.
[Heartbeat loading](../../../zdb/src/Zdb.hh#L318) replaces the SN but
merges table UNs by maximum. The peer can keep 5 even after receiving 2.
[repStart](../../../zdb/src/Zdb.cc#L1605) then starts at 5 or skips the
range entirely. A local restart test can pass despite this gap.

## Medium priority

### 3. A failed SQLite close leaves ownership unresolved

The [stop rules](plan.md#stop-completion-and-restart) keep failure latched
after close error. [SQLite stop](../../../zdb_sl/src/ZdbSL.cc#L1045)
retains the connection on error. [Store::final](../../../zdb_sl/src/ZdbSL.cc#L884)
does not close it. [ZmEngine::stopped(false)](../../../zm/src/ZmEngine.hh#L289)
can leave the engine stopped, where [another stop](../../../zm/src/ZmEngine.hh#L239)
does not call the backend. A queued start can still reach the start hook.

Specify how the store releases the connection on its owner thread even
when normal close fails. Keep restart rejected on incomplete cleanup.
Test with an outstanding SQLite statement, verify unsuccessful stop and
queued start rejection, then release the statement and check finalization
for leaks. The mock close error only checks control flow.

### 4. Rejected writes can multiply DB failure processing

[Slice 1](plan.md#1-core-memory-store-and-restart) requires one error
completion per rejection. [AnyTable::committed](../../../zdb/src/Zdb.cc#L2301)
logs and posts DB failure for every error, including subsequent rejections.
A guard inside DB::fail() cannot eliminate posts already queued. With a
blocked DB thread this can fill the same queue the test needs to drain.

The [readiness decision](goldfish_review_report.md) accepts repeated DB
failure posts. Require one completion per request and one application down
notification. Use a bounded test backlog and release the DB barrier before
waiting for any callback that depends on that thread.

## Scope, cost and verification

The plain owner-thread flags, existing downFn contract and unchanged row
layout fit the request. Keep DB::clearFailed as the single DB reset point.
No extra validation, row generation, pipeline serialization or replay
metadata is needed. Admission checks are constant time. Queue drainage
requires one visit per pending operation. Avoid new payload copies and
per-write allocations.

The earlier saga restart conflict is resolved by the per-run reset. The
separate parameter-limit runs preserve the original size checks. The
SQLite milestone requires rejection checks that the plan defers to the
PostgreSQL slice. Verify the SQLite rejection in zdbsltest at its own
milestone, then run the shared assertion on both stores at the final one.

This is a source and document review. No production code or runtime tests
were changed or executed. The review scenarios are hypothetical.

# Reopening a failed backend

The author chose explicit restart after stop completion. Failure ends the current run.

## Where reopening could run

[DB::up_](../../../zdb/src/Zdb.cc#L1118) delivers the application's activation
notification. On the saga path [recovery has already finished](../../../zdb/src/Zdb.cc#L740).
A follower may need a working store without ever becoming active. Triggering
recovery in this callback would be too late for both cases.

An explicit restart can reuse [store start and table open](../../../zdb/src/Zdb.cc#L618).
[ZmEngine::start](../../../zm/src/ZmEngine.hh#L145) returns success immediately
when running, so a failed running DB must finish stopping first. A failed
startup that already [rolled back](../../../zdb/src/Zdb.cc#L647) can proceed
directly to a new start. Clear the latches only after successful cleanup.

## Restart scope

On `downFn`, the application releases all retained rows and abandons
outstanding work. The existing stop and failed-start completions clear
the failure latches after successful store shutdown. Cache management,
shard scheduling and recovery positions retain their existing behavior.

[SQLite](../../../zdb_sl/src/ZdbSL.cc#L904) can reuse a live connection on
start, so complete close matters. [PostgreSQL](../../../zdb_pq/src/ZdbPQ.cc#L305)
must retire outstanding commands and close its connection. [Memory](../../../zdb/src/ZdbMemStore.hh#L954)
reopens retained table contents. It has no independent durable copy to reload.

## Test implications

* [Saga scan failure](../../../zdb/test/ZdbSagaTest.cc#L2065) injects DB
  failure during startup and already retries start on the same instance.
  The per-run policy preserves this test. It does not prove recovery
  after a failed data write.
* [Parameter limits](../../../zdb/test/ZdbRepairTest.hh#L304) submits
  two invalid writes directly to the store, then continues into a saga
  without a restart. No activation occurs between attempts. Under the
  all-write-error policy, isolate these cases in separate runs. Exempting
  pre-execution validation errors would be a separate policy change.

Explicit restart retains [registered allocator handles](../../../zdb/README.md#repair2-performance-fixture)
and avoids replacing the multiplexer. See the [stop and restart design](plan.md#stop-completion-and-restart).

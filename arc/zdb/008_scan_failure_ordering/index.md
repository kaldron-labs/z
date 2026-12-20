# Scan failure ordering investigation

2026-12-15 · Investigated and implemented the failed-scan ordering fix.

## Finding

Before this fix, in
[`Select<Tuple>::receive`](../../../zdb/src/Zdb.hh#L2408), the Event branch
queued `DB::fail()` and immediately called `fn(Result{}, 0)` on the store
callback path. A caller can act on the terminal marker before the DB worker
processes failure. Posting the caller's continuation to another shard does
not order it behind the DB worker.

[`AnyTable::retrieve`](../../../zdb/src/Zdb.cc#L2154) already establishes the
required ordering for lookup failures: retain the context, post to the DB
worker, call `fail()`, then post the null result to the lookup's shard.

[`Series::open`](../../../zdf_db/src/ZdfDBColumn.hh#L659) treats the scan's empty
result as normal completion. With no rows in the current page it marks the
series opened and posts its callback; with rows it issues the next page.
A failed page can therefore publish an incomplete index or continue scanning.
[`Series::count`](../../../zdf_db/src/ZdfDBColumn.hh#L472) derives its result from
the loaded tail. The common-end/catalog-upgrade mutation described in the
request belongs to planned Zdf runtime work, rather than the current
DataFrame constructor.

## Implemented Zdb change

The Event branch now queues failure processing and terminal delivery together:

```cpp
    // Invalidate the activation before releasing the failed scan.
    db->run([db, context = ZmRef(this)]() mutable {
      db->fail();
      context->fn(Result{}, 0);
    });
```

This retains the scan context until its callback completes, preserves the
public result type, and puts failure processing before terminal delivery.
Keep ordinary tuples and successful exhaustion on their existing paths.
Do not suppress the terminal callback: pending work must retire for drains
to complete. Do not call `fail()` directly on the store worker: it asserts
DB-worker affinity.

The failed terminal callback executes on the DB worker. This fits the
[documented callback contract](../../../zdb/README.md#queries-and-barriers):
callers cannot assume a shard or DB worker and must post owner-affine work.
`Select` has no caller-shard member, and the abstract store interface exposes
no callback-worker scheduling API. There is no need to add either for this fix.

During an active application's failure,
[`DB::deactivate`](../../../zdb/src/Zdb.cc#L1051) clears `m_appActive`,
invalidates saga execution and calls `downFn(db, true)` synchronously before
returning. The terminal callback follows those actions. During saga
recovery, `fail()` instead enters the existing recovery-failure/drain path;
the terminal callback must still retire the pending scan.

## Startup scope

The scan under discussion runs before the DB is fully open. Application
commits should not occur during this phase. A general commit fence or a new
application-wide cancellation protocol is outside this fix's scope.

The required sequence is failure processing, terminal scan delivery, then
retirement of the pending startup work. Failure must prevent startup from
publishing success or admitting application work. The empty terminal result
still serves to drain the scan; it does not reverse the startup failure.

The existing saga recovery path already has the relevant guard:
`DB::fail()` calls `sagaActivateFail()` while rebuilding, which increments
`m_sagaEpoch` and sets the saga state inactive. The scan continuations in
`SagaDB::sagaScanData()` and `sagaScanSteps()` retire pending work and check
the captured epoch and rebuilding state before advancing. Ordering the
terminal callback after `fail()` ensures those checks see the failed
startup. No application `downFn` notification is required before an
activation that never became application-active.

The current Zdf `Series::open` has no equivalent failure-state check and
can still mark its local index opened on an empty result. Its startup owner
must not interpret a local completion as overriding a failed overall open.
The proposed runtime upgrade must likewise stay inside that startup gate.
This is a startup-completion requirement, not a requirement to support
ordinary application commits while the DB is opening.

## Deferred regression checks

- With separate DB, store and shard workers, hold the DB worker while a
  backend delivers a scan Event. Assert no terminal callback can run before
  failure processing is released. Use explicit queue/semaphore handoffs,
  not sleeps. After release, require startup failure processing before
  terminal delivery; do not require downFn for a never-active startup. Release
  the backend callback's last context reference
  before the DB continuation executes to exercise retained-context lifetime.
- Exercise failure before any row and after a partial page, for keys and
  rows. Ordinary exhaustion must still complete normally without downFn.
- Run the existing `ZdbSagaTest` scanError and scanFail cases, including
  recovery failure, stop pending and restart, to verify drains still finish.
- At the startup owner, inject a failure before any scan row and after a
  partial page. Require failed open, no application activation/admission,
  no upgrade mutation derived from the partial index, and a clean drain.
  Successful exhaustion must still allow startup to finish.

Validation: traced the current failure, select, series-open, commit and store
paths and the existing fault-injection fixtures. Reviewed the final diff for
DB-worker affinity, context lifetime and callback drain behavior against the
repository rules. Updated the query documentation to state the ordering.
Builds and tests were not run, as requested. The cases above remain deferred
verification, not claimed test results.

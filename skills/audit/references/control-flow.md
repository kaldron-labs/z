# Algorithms, asynchronous work, contention, and scheduler liveness

## Algorithm and control flow
- Red Flag: near-identical repeated blocks.
  Problem: duplication hides divergent fixes and violates DRY.
  Fix: factor common code with templates, CRTP, or local helpers that preserve performance.
- Red Flag: mistakenly assuming that `ZmScheduler` `invoke` or `run` is blocking
  Problem: reading of results before work has been executed
  Fix: read results and execute followon code in a continuation of the posted function, not after the call to `run`/`invoke`
- Red Flag: carrying saga-step validity through local variables or continuation captures.
  Problem: a failed prerequisite can schedule needless work or reach a write path before the step fails.
  Fix: at the continuation that establishes each prerequisite, call `complete(false)` and return immediately; only schedule the next operation after success.
- Red Flag: polling, blocking manually
  Problem: inefficient, introduces stochastic delays
  Fix: use `ZmBlock` or (if not a good fit) `ZmSemaphore`
- Red Flag: tests relying on time intervals for completion of concurrent work
  Problem: non-deterministic, leads to "flaky" tests
  Fix: use `ZmBlock` or (if not a good fit) `ZmSemaphore`
- Red Flag: incorrect blocking using `ZmBlock` or `ZmSemaphore`
  Problem: risks deadlock, causes latency hiccups
  Fix: post work and use asynchronous continuations, do not block on synchronous returns
- Red Flag: container iterators whose lifetime extends beyond the logical traversal
  Problem: iterators may hold locks, pin container state, or obscure later code that mutates or clears the container
  Fix: limit iterator scope with a block; finish traversal before follow-on state changes, cleanup, callbacks, or cross-thread posts that do not require the iterator
- Red Flag: snapshotting a container count before iterating when the count is meant to describe traversed elements
  Problem: the snapshot can drift from actual iteration semantics and becomes wrong if filtering, tombstones, mutation, or callback side effects are introduced
  Fix: initialize the count to zero and increment it while successfully visiting each element
- Amber Flag: needless local aliases for member containers immediately before iteration
  Problem: aliases obscure ownership/lifetime and can hide stale snapshots or lock-holding iterator lifetimes
  Fix: iterate the member container directly unless the local variable transfers ownership or materially shortens a complex expression
- Amber Flag: redundant null checks on values obtained from iterator conditions such as `while (Ref ref = i.val())`
  Problem: the loop condition already proves the value is non-null, and the extra branch hides the traversal invariant
  Fix: remove the redundant check; if null values are valid elements, use an explicit loop shape that documents that invariant
- Amber Flag: algorithmic inefficiency, latency regression, throughput impairment, or avoidable work.
  Problem: small local costs often become system-level throughput or tail-latency limits.
  Fix: choose the lower-complexity or lower-allocation design and validate hot paths.
- Amber Flag: chained `if` statements that should be `switch`.
  Problem: intent and dispatch shape are harder for both readers and compilers to see.
  Fix: use `switch` when branching on one discrete value.
- Amber Flag: highly nested logic.
  Problem: state and error handling become difficult to audit.
  Fix: flatten control flow with early exits, helper functions, or clearer state transitions.
- Red Flag: hand-rolled hash functions, particularly using `ZuHash_FNV` directly and inappropriately
  Problem: redundant over-engineering
  Fix: use Z's built-in hash functions, e.g. `ZuSpan::hash`; XOR the `uint32_t` hash codes to hash together multiple data members.

## Unnecessary atomic operations, locking and copies
- Red Flag: diagnostic, statistics or telemetry data (e.g. counters) without any requirement for accuracy or stable reads are needlessly atomic or guarded by locks or snapshotted
  Problem: atomic operations and locking induce latency volatility
  Fix: use primitive types, do not guard with locks, permit unclean reads from other threads

## Liveness
- Red Flag: potentially long-running loops or container iterations in threads that service mixed workloads, particularly I/O threads
  Problem: under load, pending work in the scheduler queue will be starved by a looping turn that does not return to the scheduler
  Fix: cap the work performed in each turn - batch it and post continuations for the remainder

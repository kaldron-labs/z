# Zdf overhaul implementation plan

**Author** hrogers-kaldron\
**Status** Final\
**Date** 2026-12-11

Work in the order below. Each step includes its callers and tests. The [technical design](design.md) defines the API behavior and records the approved alternatives. The [epoch decision](historical_epoch.md) defines import and reopen behavior.

## 1. Writer acquisition and errors

**Modify** [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh), [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh), [ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc), [ZdfTest.cc](../../../zdf_db/test/ZdfTest.cc), and [ZdfFloatTest.cc](../../../zdf_db/test/ZdfFloatTest.cc).

- Change `ErrorFn` to take a `ZeException` by value. Update all reader and writer call sites, including error lambdas in the three test programs. Create errors where the series identity, operation and failing offset are known. Where storage returns an empty block reference, report the failed block lookup. Forward the event through the dataframe once.
- Factor writer acquisition into claiming a series writer slot and making the claimed writer ready. Both public writer-acquisition functions return `bool`. On the owning shard, a failed claim returns `false` synchronously and calls neither callback. Accepted requests may call the ready continuation inline or after a load. Document this on the public acquisition functions. Keep the ordinary scalar append and its existing block rollover path.
- Claim dataframe slots in field order before returning acceptance or starting work that can invoke application code. Track the exact acquired prefix. On busy, unwind that prefix via `stopWriting`. Handle stopping a claimed writer that has no encoder yet. Once accepted, track the outstanding preparations. On failure, end the attempt, stop its writers, and ignore stale completions. Coordinate cleanup with `WrRef`, whose destructor already stops its writer. Release references after the last outstanding callback can safely finish.
- **Checks.** `seriesBusy` holds a writer, attempts a second acquisition, verifies synchronous rejection and zero callbacks, and appends again with the original writer. `frameBusyPrefix` repeats with each field held in turn, verifies the busy owner survives, and reacquires the unwound prefix. `writerLoadFailure` verifies one structured error, no ready callback, and safe reacquisition after cleanup.

## 2. Bounded series reads and live subscriptions

**Modify** [ZdfTypes.hh](../../../zdf/src/ZdfTypes.hh) for the common read result, [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh) for cursor, delivery, and lifetime changes, and [ZdfSeriesTest.cc](../../../zdf_db/test/ZdfColumnTest.cc) for the reader contract.

- Give the result separate fields for number of values filled and next unread offset. Use the framework result union for success or `ZeException`. Accept a typed writable destination borrowed through completion. Share block lookup, pinning, decoding, and monotonic index search between the existing controls and the new operations.
- Capture the logical end at read entry. For an active block include its encoder offset exactly once, including across rollover. For a stopped writer use the synchronized block metadata. Handle an empty series or zero-capacity destination before dereferencing a block. Decode directly into the destination. At a cold block retain the cursor through the load, then resume on the owning shard. Every exit releases its pin and completes once.
- For `follow`, return the control handle before running the receiver. Track the next undelivered offset. Attach live delivery before calling the optional `caughtUp` method. Advance the cursor before each value callback so an append from the receiver is consumed in order. Keep numerical data and caught-up signaling separate. Preserve advanced position, pause, resume, and stop controls. A cold load that returns after cancellation may release resources but cannot deliver another value.
- Audit old error exits in `loadBlk`, `loaded`, `nextValue`, seek and find. Route each recoverable read failure through one completion or receiver error. Release the cursor and its block pin on both paths. Stopping during a pending load must suppress delivery even when the load subsequently fails. Distinguish explicit cancellation from failure.
- **Checks.** `boundedRead` covers empty, zero capacity, short, full, multi-block, and concurrent append to a captured range. `followHandoff` covers an empty tail, replay, a reentrant append from `caughtUp`, and a later ordinary append. `followControl` covers pause/resume and stop inside and outside delivery. `coldLoadCancel` and `coldLoadFailure` exercise pending loads, receiver lifetime, and exactly-once delivery of errors. Drive pending callbacks explicitly on the shard so the checks do not depend on sleep durations.

## 3. Dataframe projections and direct row delivery

**Modify** [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh), [ZdfTest.cc](../../../zdf_db/test/ZdfTest.cc), and [ZdfFloatTest.cc](../../../zdf_db/test/ZdfFloatTest.cc).

- Add typed single-field and multi-field `read` and `follow` entry points. Use the primary time series for dataframe time lookup. A secondary field’s time type alone conveys no ordering guarantee. Resolve a monotonic index lookup once and pass the matched row offset to the projection. Use the next unread offset only for continuation. Capture the common available range and smallest destination capacity before starting column reads. A failed read must join or cancel the other column reads before returning borrowed buffers to the caller.
- A dataframe subscription holds its field selection, one row cursor, receiver, and one registration in the dataframe’s live reader list. Use the existing typed series accessors for replay. A projected live reader receives one notification with the selected values for a row. An application can follow independent series when independent per-value delivery suits its work.
- In `DFWriter::write(row)`, keep the field loop and ordinary series notifications. After the last successful field append, visit the live dataframe readers directly, once each. Skip that visit if the loop fails. Earlier appends stand. Arrange traversal so that stopping a reader inside a callback cannot invalidate the remaining visits. Use each reader’s next offset when a callback appends again. A standalone series write runs its usual path. An application explicitly forwarding a series append to a dataframe reader does so inline.
- **Checks.** `matchedProjection` looks up sequence 20, reads its fixed and floating values, and resumes at the next row. `projectionBounds` uses unequal capacities and short columns. `rowNotify` records calls to two aggregate readers of different widths and an independent series subscriber. Assert one dataframe notification per reader per completed row, after the last field write, including when one series rolls over. `rowNotifyReentrant` appends and stops a reader inside delivery and checks offsets and counts for the other reader. `standaloneNotify` exercises ordinary and explicitly forwarded notifications separately. Exercise the existing writer failure exit and verify that it skips row notification.

## 4. Historical epochs and event-time writes

**Modify** [ZdfStore.hh](../../../zdf_db/src/ZdfDBStore.hh) for creation, [Zdf.hh](../../../zdf_db/src/ZdfDBTable.hh) for event-time writes, [ZdfSeries.hh](../../../zdf_db/src/ZdfDBColumn.hh) for time conversion, [ZdfSchema.hh](../../../zdf_db/src/ZdfDBSchema.hh) to describe the epoch as a time origin, and [ZdfStoreTest.cc](../../../zdf_db/test/ZdfDBStoreTest.cc) for round-trip tests.

- Exercise a frame containing only numeric fields through the ordinary open, append, read, and follow APIs without a timestamp or epoch argument. Use its sequence-number index in the projection example.
- Add the explicit-epoch creation form of `openDF`. Resolve the shared epoch before creating any time-series metadata. Inspect existing time columns on create-if-missing so a newly added field uses the same floor even when visited first. If all time fields are new, use the explicit epoch or resolve one frame-wide default by taking the earliest effective time-field default (using the existing fallback for an unspecified field default). Preserve explicit Unix time zero. If persisted epochs differ, fail the append-open before creating any missing fields or modifying existing metadata.
- Add the event-time row writer form for a frame with synthetic `_time`. Reuse the row loop, substituting the supplied time only for that synthetic field. Read ordinary time fields from the row. Derive time-field reader and writer types from the actual `TimeSeries` decoder so the synthetic index compiles and works even when field properties omit a delta flag.
- Apply the inclusive floor in the time-value write path for every time field. Reject values below the shared epoch before encoding and accept zero offsets and representable backward deltas above the floor. The importer reports the input row and field and checks representability before handing the row to the writer. Keep checked arithmetic out of unrelated numeric series paths.
- **Checks.** `historicalEpoch` compares absolute timestamps and stored offsets before and after reopen, using the same floor for primary and secondary columns. Include explicit Unix zero, an omitted epoch, synthetic event-time writes, and ordinary declared timestamps. `epochOnReopen` supplies a different candidate and creates a missing time field ordered first in the schema. Verify every column uses the original floor. Exercise legacy metadata with conflicting origins and verify the append-open reports the mismatch without mutating the store.
- **Ordering and bounds.** `timeFloor` accepts the floor and rejects one nanosecond below it for either role. `sourceTimestamps` crosses a block rollover and a later import with nondecreasing primary values, including equal adjacent values at distinct row offsets. Let secondary timestamps move backward to the floor and repeat. Look up by primary time and verify the projected pairs during replay, live following, and after reopen.

## 5. Examples, coverage and final verification

**Create under `zdf/example/`**

| File | Purpose and observable result |
| --- | --- |
| `zdfread.cc` | Append three samples and read two into a caller-owned buffer. Print the two values and the continuation offset. |
| `zdffollow.cc` | Follow a series through replay, caught-up, one live append and stop. Make the receiver lifetime and call order visible. |
| `zdfprojection.cc` | Locate a row by index, then follow price and quantity on one aggregate dataframe reader. Print both fields on one line per completed row. |
| `zdfimport.cc` | Use the public ZfCSV reader with a small ordered input. With an explicit floor, import in one pass. To infer the floor from a replayable file, take the minimum of all mapped time columns across all rows, then reopen the input and write each row once. Print reconstructed primary and secondary times. Empty input supplies no inferred epoch. |
| `zdfexample.hh` | Share memory-store startup and orderly shutdown across the four programs. Keep the public Zdf operations in each example’s own source. |
| `CMakeLists.txt` and `README.md` | Link the example executables to Zdf and ZdbMem, register them with the module example target, and give the commands, tiny inputs, and expected output for each. |

**Modify** [ZComponents.cmake](../../../cmake/ZComponents.cmake) to declare the example role’s `db_mem` dependency, following the existing database example role. **Create** `zdf/test/README.md` to map the named checks above to their test programs and document the memory and persistent backend runs. Extend the existing registered test executables so the module suite continues to exercise them through its normal entry point.

At each step, build the affected programs and run the named checks. Before handoff:

1. Run `make -C zdf test` with the default memory backend. Run the storage-backed cases on a disposable persistent backend, first with a fresh store and then after reopening it. Record the backend and any unverified cases. [Existing backend configuration](../../../zdf_db/test/ZdfTestCf.hh)
2. Build `zdf-examples` with the example role enabled. Run each program with its documented input and compare output. For the CSV example also exercise empty input, an invalid timestamp with its row and field, and a later secondary timestamp that is the minimum across the file. Verify identical reconstructed timestamps with explicit and inferred floors while the ingestion clock is years later.
3. Rebuild dependents and review the final diff for callback ownership, shard affinity, block pins, public-header installation, and hot-path allocation. Run the repository verifier over the changed files. Confirm that row notification count depends on the number of live dataframe readers and is independent of projection width. [Build and test guidance](../../../docs/build.md) · [Testing guide](../../../docs/testing.md)

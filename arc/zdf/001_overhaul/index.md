# Zdf overhaul

Zdf adopts `read` for a bounded range and `follow` for ordered replay and live appends. Implement these operations on `Series` and expose them for individual dataframe fields first. Multi-field projections follow, with the dataframe responsible for aligning observations by row offset.

Time columns are optional. All dataframes support row-offset reads and subscriptions. A frame can have several time columns and at most one primary time series. The primary supplies the monotonic time index. Secondary timestamps commonly come from the origin and can arrive out of order. All time columns in a dataframe share one epoch. It is the inclusive floor for every timestamp, including secondary timestamps and synthetic `_time`. Offsets from the epoch are nonnegative. Successive secondary values can have negative deltas. Historical imports can supply the creation epoch and the event time for a synthetic time index. [Historical epoch decision](historical_epoch.md)

The [technical design](design.md) records the approved architecture and alternatives. The [final implementation plan](plan.md) lists the changes and verification steps.

## Accepted decisions on writer acquisition and errors

1. `Zdf::ErrorFn` takes a `ZeException` by value. Its signature becomes `void(ZeException)` so the caller receives the cause of failure. [Error conventions](../../../docs/framework.md#errors-and-events)
2. `Series::write` and `DataFrame::write` return `bool`. If another writer already holds a required series, `write` returns `false` synchronously, without invoking either callback. A `true` return means acquisition was accepted. The ready callback delivers the writer, and `ErrorFn` reports failures such as a block load failing after acceptance. The dataframe must settle writer availability for all its series on the owning shard before returning `true`. [Series acquisition](../../../zdf_db/src/ZdfDBColumn.hh#L694) · [Dataframe acquisition](../../../zdf_db/src/ZdfDBTable.hh#L325)
3. If a series `write` fails during dataframe writer acquisition, `DataFrame::write` unwinds by calling `stopWriting` on each series this attempt already acquired. A busy series retains its existing writer. The same cleanup applies if an accepted acquisition later reports a failure through `ErrorFn`. [Series stopWriting](../../../zdf_db/src/ZdfDBColumn.hh#L760)

## Behavior before the overhaul

- DataFrame field `seek` and `find` return void and take a value callback plus an optional, payload-free error callback. A consumer can acquire a reader reference from inside its value callback. The floating-point fixture locates a sequence number, stops its reader, subtracts one from the returned offset to select the matching price, and installs another pair of callbacks. [Field entry points](../../../zdf_db/src/ZdfDBTable.hh#L350) · [Reader control](../../../zdf_db/src/ZdfDBColumn.hh#L138) · [Fixture](../../../zdf_db/test/ZdfFloatTest.cc#L146)
- After consuming history, the reader sends an empty fixed-point value or floating-point NaN through the value callback, then goes live if still reading. Returning false ends the current historical delivery loop. The live delivery path ignores that return value and inspects the reader state after the callback. Writers notify live readers inline on append. [Historical delivery](../../../zdf_db/src/ZdfDBColumn.hh#L1520) · [Live delivery](../../../zdf_db/src/ZdfDBColumn.hh#L1584) · [Writer notification](../../../zdf_db/src/ZdfDBColumn.hh#L876)
- `readVec` already collects decoded values but runs through the scalar callback and returns the vector without the filled count when history runs short. Block loads can complete asynchronously. Some failure paths set the reader's failed flag without invoking the application error callback. A new completion guarantee needs support inside the reader. [Vector adapter](../../../zdf_db/src/ZdfDBColumn.hh#L539) · [Block load](../../../zdf_db/src/ZdfDBColumn.hh#L1000) · [Load completion](../../../zdf_db/src/ZdfDBColumn.hh#L1424)

## Relevant precedents

| Library | Current API | Implication for Zdf |
| --- | --- | --- |
| NumPy | Arrays support direct iteration. The external loop in `nditer` gives consumers chunks. `np.append` allocates a result. [Iteration](https://numpy.org/doc/stable/reference/arrays.nditer.html) · [Append](https://numpy.org/doc/stable/reference/generated/numpy.append.html) | Decode a bounded range into a reusable destination and let application code loop over the filled portion. Compressed blocks require decoding before the values can be exposed as typed spans. |
| Polars | A lazy query can expose a batch iterator through `collect_batches` or invoke a consumer through `sink_batches`. Both APIs are marked unstable and operate on query results. [Batch iterator](https://docs.pola.rs/api/python/stable/reference/lazyframe/api/polars.LazyFrame.collect_batches.html) · [Batch sink](https://docs.pola.rs/api/python/stable/reference/lazyframe/api/polars.LazyFrame.sink_batches.html) | Let a caller choose a finite read or attach a consumer once. Zdf must define its own semantics for future appends, cancellation, and the transition to live delivery. |
| statsmodels | For state-space models, `MLEResults.extend` filters only the contiguous new observations using previous state. `append` produces results for the combined history. The caller supplies the observations. [Extend](https://www.statsmodels.org/stable/generated/statsmodels.tsa.statespace.mlemodel.MLEResults.extend.html) · [Append](https://www.statsmodels.org/stable/generated/statsmodels.tsa.statespace.mlemodel.MLEResults.append.html) | Give consumers an explicit next offset so an incremental statistic can resume after the last processed observation. Zdf already has incremental statistics. [Stats](../../../zdf_db/src/ZdfDBStats.hh#L58) |

## Accepted Series reader contract

The call sites below illustrate both operations on the owning shard.

```cpp
series->read(first, destination, onRead);
auto reader = series->follow(first, receiver);
```

**Finite read.** Capture the exclusive end offset on the shard at call time. Decode directly into the caller’s destination up to its capacity or the captured end. Complete exactly once with the filled count and next unread offset, or a `ZeException`. An empty or short read at the captured end succeeds. The caller keeps the destination alive through completion and can then iterate over its filled prefix.

**Follow.** Return a handle immediately on the shard so the caller can stop even during the first load. Register one receiver for the lifetime of the operation. Its value method receives observations, its optional `caughtUp` method marks the handoff to live, and its failure method receives a `ZeException`. A start-at-tail subscription waits for the first subsequent append even on an empty series. Establish live delivery before invoking `caughtUp` so an append from that method reaches the receiver. Deliver each offset once, in order, across the handoff. Deliver live appends immediately.

**Execution and errors.** Keep loading asynchronous, run delivery and control on the owning shard, and retain advanced pause, resume, seek and stop controls. Make stop suppress further receiver calls, with an asynchronous completion available when a caller needs to release borrowed state. Use Z's structured error convention for both startup and later failure. A cold-load failure needs to reach the same consumer as a seek failure. [Error conventions](../../../docs/framework.md#errors-and-events) · [Reader stop](../../../zdf_db/src/ZdfDBColumn.hh#L1273)

## Accepted DataFrame reader contract

**Single field.** Expose `df.read<Field>(...)` and `df.follow<Field>(...)` with the selected series’ completion, delivery, and cancellation semantics. Support starting at a row offset or locating the starting row by value on a monotonic index. [Field access](../../../zdf_db/src/ZdfDBTable.hh#L315)

**Projected read.** Resolve the starting row once and read the requested fields at the same offsets into typed column buffers. Complete once with a common row count and next unread offset, or a `ZeException`. For a lookup such as “price at sequence 20,” use the matched row offset for the price and reserve the next unread offset for resumption. [Cross-column lookup fixture](../../../zdf_db/test/ZdfFloatTest.cc#L146)

**Projected follow.** An application consuming several fields together can select them on one aggregate dataframe reader and receive one notification per completed row. The dataframe writer appends each series in field order. After the final append succeeds, it notifies each live dataframe reader directly once, including readers projecting a single field. A failed append ends the write without a dataframe notification. Earlier series appends stand. Each series can notify its own subscribers immediately. A standalone series write notifies a dataframe reader only when the application explicitly connects it, in which case delivery is immediate. [Frame write](../../../zdf_db/src/ZdfDBTable.hh#L217)

The first implementation checks would be a short read during concurrent append, catch-up followed by an append from the receiver, cancellation during a cold load, and error delivery exactly once. The comparison is based on source and API documentation. Latency and callback overhead require measurement once a prototype exists.

## Implementation and verification

Writer acquisition now claims the dataframe's series before preparing a
writer. Bounded reads and subscriptions use a shared block cursor.
Projected readers join column reads across their shared retained range and
receive one notification per completed row, including reentrant delivery.
Historical creation resolves a shared time origin before opening or
creating time columns. A per-shard, per-frame queue protects that decision
when create requests for the same frame arrive together.

- `make -C zdf test` passed all six test programs using the default memory backend.
- `ZdfSeriesTest`, `ZdfTest`, `ZdfFloatTest`, and `ZdfStoreTest` passed against
  disposable SQLite databases on first open and after reopening in another
  process. The memory fixture controls cold lookup cancellation and failure
  through the backing-store callback. [Test coverage and commands](../../../zdf/test/README.md)
- All four examples matched their documented output. The CSV checks included
  explicit and inferred epochs, a later source timestamp that determines
  the floor, empty input, invalid timestamps, a timestamp below the floor,
  and a final input record without a newline. [Example commands](../../../zdf_db/example/README.md)
- The installed-header Zdf consumer smoke test rebuilt and ran. [Consumer fixture](../../../packaging/tests/storage/df_db.cc)
- Memcheck reported zero errors and zero definite or indirect leaks in
  `ZdfSeriesTest`, `ZdfTest`, and `ZdfStoreTest`.
- The repository verifier passed on the changed Zdf sources, tests, examples,
  build declaration, and archive phase.
- The six-program Zdf suite also passed with AddressSanitizer and leak
  detection enabled.

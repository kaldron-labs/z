# Zdf series and dataframe overhaul

**Author** hrogers-kaldron\
**Status** Technical plan and alternatives approved\
**Date** 2026-12-11

The [implementation plan](plan.md) gives the change sequence, affected files, and acceptance checks.

## Overview

A caller that needs the last trading session’s prices should be able to read a bounded range and move on. A caller maintaining a rolling price statistic should be able to start at the same offset, replay history, and keep receiving prices as they arrive. Zdf will expose these operations as `read` and `follow` on a series, then on a dataframe field. When the caller selects several fields, the dataframe will align them by row offset. [Reader and writer decisions](index.md)

A dataframe can consist entirely of ordinary series. Row offsets align its columns for reads and subscriptions, and an ordered numeric field such as a sequence number can supply value-based lookup. These operations work without a clock or epoch. [Sequence-indexed frame](../../../zdf_db/test/ZdfFloatTest.cc#L75)

A frame can contain several time columns and has at most one primary time series. Only the primary carries the dataframe’s monotonic time guarantee and supplies its ordered time lookup. Secondary timestamps typically come from the originating system. They may repeat or move backward between consecutive rows. Looking up a row by primary time returns its secondary timestamps at that same row offset. Each time column uses a specialized `TimeSeries` with delta-encoded nanosecond offsets from the same dataframe epoch. Declaring a time field takes timestamps from the row. Independently, enabling `TimeIndex` adds the synthetic `_time` column. [Field selection](../../../zdf_db/src/ZdfDBTable.hh#L72) · [TimeSeries](../../../zdf_db/src/ZdfDBColumn.hh#L1149)

Historical imports also need control over two times. The **epoch** is a shared, inclusive lower bound: every primary and secondary timestamp must be at or after it. The **event time** is the instant recorded for one observation. A secondary timestamp can be earlier than the primary timestamp in the same row and earlier than its own preceding value, provided it stays at or above the epoch. [Historical epoch decision](historical_epoch.md)

## The Problem

Today, a reader that reaches the end of history receives a numeric sentinel through its value callback. Applications must interpret that signal even for a finite read. Finding the price at a given sequence number also takes two readers. The floating-point test stops the index reader, subtracts one from its next offset, and starts the price reader at the matching row. [Historical delivery](../../../zdf_db/src/ZdfDBColumn.hh) · [Cross-column lookup](../../../zdf_db/test/ZdfFloatTest.cc)

A dataframe acquires and writes its columns in sequence. A busy column can be discovered after earlier acquisitions, and a subscriber can observe a field while other fields in the row are still being written. The current error callback carries no cause. Historical loading has a separate issue: changing the encoding epoch alone still leaves the synthetic `_time` field reading the clock at ingestion. [Dataframe writer and time index](../../../zdf_db/src/ZdfDBTable.hh) · [Series acquisition](../../../zdf_db/src/ZdfDBColumn.hh)

## Goals

1. Complete each bounded read once, with a filled count and next unread offset or a `ZeException`. An append during the read cannot extend its captured end.
2. Give each follower an immediately usable cancellation handle. Deliver every requested observation once in offset order across the transition to live delivery, including an append made by the receiver’s optional `caughtUp` method.
3. Support lookup by offset or monotonic index value. A projected read returns a common row count across its column buffers. After the last series append succeeds, the dataframe writer sends one row notification directly to each live dataframe reader.
4. Return `false` synchronously from writer acquisition when any required series is busy. Release each series acquired by that attempt using `stopWriting`. Propagate failures through `ErrorFn(ZeException)` after acceptance and unwind partial acquisition on failure.
5. Resolve one epoch for all time-type series at dataframe creation. Support a caller-supplied historical floor and original event times for synthetic `_time`. Reuse the stored floor on reopen.
6. Extend the existing `zdf/test` programs to cover every public behavior in the overhaul. Map each contract to a named test and an observable result. Exercise empty and short reads, reads spanning stored blocks, appends during catch-up, cancellation during a load, row notification order across field appends and block rollover, busy acquisition and rollback, structured error delivery, and epoch round-trips after reopen. Check values, offsets, callback order and counts, and whether a subsequent caller can acquire each released writer. Run the suite through `make -C zdf test`. [Existing test programs](../../../zdf/test/CMakeLists.txt)
7. Add short, runnable C++ programs under `zdf/example` for someone learning the public API. Give each program one task: append and read back a bounded range, follow a series from history through a live append and stop, look up aligned dataframe fields, or import timestamped CSV rows with a historical epoch. Use small inputs and show the expected result. Keep the API calls and their order visible in one place, put test assertions and fault injection in the test suite, and include only the setup and error handling needed to run the example. Build the programs with the module’s example target and run each one against its documented input. [Repository example conventions](../../../docs/build.md#module-layout)

## Non-Goals

Historical ingestion covers creation and ordered append. Inserting older rows ahead of an existing tail would require a separate merge or rebuild. The existing series metadata and compressed block format already represent the adopted epoch contract. [Historical import scope](historical_epoch.md)

## Technical Plan

### Writer acquisition and failure

Separate acquiring the writer slot from preparing its encoder. On the series shard, `Series::write` checks and claims the slot before any load or user callback. A busy slot returns `false` immediately. Once accepted, the operation delivers the ready writer or reports a `ZeException`. A failure during later use also reaches that writer's error handler. Create the event at the point that knows the cause and move it through the dataframe layer. [Series writer](../../../zdf_db/src/ZdfDBColumn.hh) · [Dataframe writer](../../../zdf_db/src/ZdfDBTable.hh)

Use the same reservation operation for every column in `DataFrame::write`. Record the acquired prefix in field order. On busy, call `stopWriting` on exactly that prefix and return `false`. Begin preparing the column encoders only after all reservations succeed. On preparation failure, make the attempt terminal before unwinding all its reservations, and deliver one error. A reservation stopped before an encoder exists must release the slot safely. A late block load must check the identity of its acquisition before touching the slot, since another caller can already own it. A stale callback must never stop the replacement writer.

### Series reads and subscriptions

Use the series index to locate the first block and the existing decoder to walk it. Keep the cursor's next unread offset separate from the matched offset returned by an index lookup. The exclusive end used for a bounded read must include values already appended to the active encoder. Today `Series::count()` uses the last block header, which is synchronized when the encoder finishes a block. Capture the logical end on the owning shard before any asynchronous load. [Series count and decoder](../../../zdf_db/src/ZdfDBColumn.hh) · [Block metadata](../../../zdf_db/src/ZdfDBBlk.hh)

| Operation | Delivery on the owning shard | Completion or release |
| --- | --- | --- |
| Bounded `read` | Decode into the caller's typed destination until its capacity or the captured end is reached. Retain cursor state across cold block loads. | Deliver one result containing the filled count and next offset, or a `ZeException`. Release the block pin before completion. Only a successful result establishes a filled prefix. |
| `follow` | Return a cancellable handle before the first user delivery. Replay from the start offset, advance the cursor before invoking user code, and register for appends before invoking the optional `caughtUp` method. An append during delivery extends the work available to that cursor. | On stop or failure, detach the reader and suppress subsequent value delivery. Drain any outstanding load before signaling that borrowed receiver state can be released. |

Use the same decoder and block-loading path for both operations. Report caught-up as a control event so a numeric value never stands in for a change of state. On reentrant appends, finish the current delivery before calling that receiver again and drain from its next unread offset. This preserves order across `caughtUp`, value callbacks, pause/resume, and stop without accumulating a separate queue of values per follower.

```text
start offset or index match -> series cursor -> decoded observations
                                  |                  |
                             cold block load         +-> read: fill buffer, complete
                                  |                  |
                                  +-> resume cursor  +-> follow: replay, attach, caughtUp, live
```

### Dataframe projection and row visibility

A single-field read uses the field’s series decoder. A single-field dataframe follower also uses that decoder for replay and registers once with the dataframe for live delivery. A projected read resolves the starting offset once, captures the smallest logical end among the selected series, and fills each typed column buffer for the same range, bounded by the smallest destination capacity. Report success only after all columns have filled that range. If a column fails, finish or cancel outstanding work before completing with an error, so the caller can release all destinations at completion.

### Live notification path

An application that needs price and quantity together can select both fields on one aggregate dataframe reader. Its receiver gets one callback containing the two values for each completed row. Independent series readers remain useful when the application handles each stream separately.

A dataframe follower registers once with the dataframe, regardless of the number of fields it selects. A successful `DFWriter::write(row)` writes each series in field order, then traverses the dataframe’s live readers once on the owning shard. Each live reader receives one direct notification for that row and delivers its selected fields together. For a row with C columns and R live dataframe readers, this takes R reader notifications. The work of writing C values and projecting each reader’s selected fields is separate. With no live dataframe readers, the writer skips the traversal.

Column appends can still notify genuine series subscribers through the series’ existing reader list. Dataframe readers have no per-column subscriptions to collect or combine. In the ordinary standalone write, the writer visits only series readers. If the application explicitly connects a standalone write to a dataframe reader, dispatch that notification immediately on the shard. When the next projected row is complete, deliver it in that call. If a selected value is still missing, keep the reader at its next offset. A later explicit notification can deliver the completed row. [Series write notification](../../../zdf_db/src/ZdfDBColumn.hh#L876)

```text
DFWriter.write(row) -> append first series -> ... -> append last series
                    -> notify each live dataframe reader once

Series writer -> series subscribers
              -> explicitly connected dataframe reader, inline (when configured)
```

Each series uses its ordinary append path, including block rollover and immediate notification of its own subscribers. A series callback can therefore observe its field while the writer is still processing the row. The dataframe writer dispatches the row after its final series write succeeds. If a series write fails, stop the field loop, report the error, and skip the dataframe notification. Earlier series appends stand. [Frame append](../../../zdf_db/src/ZdfDBTable.hh#L217) · [Series append](../../../zdf_db/src/ZdfDBColumn.hh#L885)

### Historical import

Resolve the epoch once in `Store::openDF` and pass that value to every new time series. An explicit Unix epoch is valid. On reopen, use the common stored epoch, including for any newly created time field. Report inconsistent legacy metadata before opening the frame for append: applying a different origin to existing offsets changes the decoded timestamps. Add an event-time argument to the time-indexed dataframe row writer. It supplies the synthetic `_time` value while ordinary declared time fields continue to use their values from the row. [Store open path](../../../zdf_db/src/ZdfDBStore.hh) · [Historical epoch decision](historical_epoch.md)

For a CSV stream with a primary time index, preserve primary-time order across imports and carry each secondary timestamp through as supplied. An explicit floor allows a single-pass import. To infer a floor for a new frame from a replayable CSV, find the earliest timestamp across all imported time columns and rows. The first primary timestamp suffices only if the source guarantees it bounds every time column throughout the input. Check each timestamp against the floor before encoding, and check relative nanoseconds and deltas for representability. Report the offending input row on conversion failure. An empty stream supplies no inferred epoch.

### Tests and examples

Extend the series tests with explicit expected offsets, delivery order, completion counts, cancellation during cold load, and a reentrant append at catch-up. Exercise writer contention at the first, middle, and last dataframe field and reacquire each unwound series. The fixed- and floating-point frame tests should compare projected history with live delivery. Exercise a row where one series rolls over. Record series and dataframe callbacks and verify each dataframe reader receives one row notification after the final series append. The store tests should load historical rows, reopen with a different candidate epoch, and reconstruct the original timestamps. The [implementation plan](plan.md) maps these contracts to named checks. [Zdf tests](../../../zdf/test/CMakeLists.txt)

Verify the dispatch path as well as the observed rows. With multiple columns and two dataframe followers of different widths, count exactly two direct dataframe-reader notifications per successful append and zero per failed append. Verify that adding selected columns adds no series subscriptions or intermediate dataframe notifications. In a separate case, an ordinary standalone write produces zero dataframe notifications and an explicitly connected reader is notified before the write returns. Include a real series subscriber in the fixture to exercise both paths.

Build four standalone programs under `zdf/example`. Each should show a complete operation using only the public API: a bounded read after append, a follower that catches up and stops, a lookup across columns, and an ordered CSV import with original event times. Use tiny inputs with visible results, keep the main operation together, and exercise the programs through the module example target. [Module layout](../../../docs/build.md#module-layout)

## Alternatives Considered

### Prepare the entire row before appending

Preparing every encoder and reserving rollover space up front would let a writer reject a row before changing any series. Rejected by author: the required ordering is to write the series one by one and then notify the row. Transactional atomicity would add a preparation pass and change when series subscribers can observe values. The ordinary series append already handles rollover.

### Aggregate per-series notifications into a dataframe row

A projected follower could subscribe to each selected series and wait until all of them reach the same offset. This reuses the series delivery path and naturally observes independent column writes. During a normal dataframe append, however, a reader selecting four fields would receive four internal notifications to produce one row. It would also need a separate indication that the whole row succeeded if the writer failed on an unselected field. Rejected by author: the dataframe writer already knows when the row is complete and must notify each dataframe reader directly once. An application can still explicitly route a standalone series write to a dataframe reader for immediate notification.

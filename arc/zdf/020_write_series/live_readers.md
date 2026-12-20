# Live readers and out-of-order inserts

**Author** hrogers-kaldron · **Date** 2026-12-17 · **Status** Approved after independent review

These decisions refine [what followers see](concepts_brief.md#what-followers-see)
for individual and bulk writes in phase 020. Implementation is pending.
The [current insertion contract](../../../zdf_db/README.md#standalone-columns)
still requires exclusive access for inserts before the end.

## Delivery guarantee

While a reader is caught up and in `Live`, it receives every successful
in-order append exactly once. It skips every out-of-order insertion made
while it is live. It never backtracks or repeats an observation because an
insert moved that observation to a later offset. Two separate appends with
equal values are still two observations.

An insertion before the current end changes stored history without waking
live readers. An [insertion at the end](../../../zdf_db/src/ZdfDBColumn.hh#L1104)
is an ordinary append. A fresh historical read sees the inserted values
in their stored positions.

## Q1 · Series and dataframe readers

Restore the December 10 reader model (`c74f8efb7`) while retaining positional
insertion. In that revision, `DataFrame::seek<Field>()` and
`find<Field>()` delegated to the selected series. Each series notified its
own readers as the writer appended each field. Applications aligned fields
by offset.

Use that series notification path for live delivery. Keep the counters on
each series and each reader. A series callback can run before the writer
has finished the other fields. A later field can still fail.

## Q2 · The last series triggers tuple delivery

A reader that needs a complete dataframe tuple uses the last series in
the frame's append order as its trigger. Both the [field loop](../../../zdf_db/src/ZdfDBTable.cc#L547)
and the [prepared tuple loop](../../../zdf_db/src/ZdfDBTable.cc#L693) append in
increasing series order. Preserve that order for every row of a bulk write
and for [insertion at the tail](../../../zdf_db/src/ZdfDBTable.cc#L788). Even a
projection that omits the final series waits for it. A one-series frame
uses its only series.

Keep `follow()`, `followBy()` and `followTime()`.

1. Keep their selection and replay behavior. At the live boundary,
   use the final series to signal a completed row. Use the writer's
   logical row offset and the values for that append. For each field,
   `start + physical position` must equal the same logical row. Capture
   that row when the final field appends, even if its physical counter
   stayed unchanged because an earlier insertion moved only its start.
   Earlier fields cannot trigger the tuple callback. There is no dataframe insertion
   counter or second independent source of live notifications.
2. Scope the trigger to an append by the frame writer. An independent
   repair of the last series must not publish a tuple. A historical
   insert produces no trigger. If a field fails, discard any staged
   contribution for that row. A partial series write remains observable
   to individual series readers.
3. The last series can signal while the writer is still inside its
   append loop. Record that signal with the current write and deliver
   only once the writer has accepted the row and cleared its writing
   state. A stop before the final append prevents publication. If a
   series callback requests writer stop during a successful final append,
   finish the accepted row once and then drain the writer. A failed final
   append never qualifies. This requires unifying the [post-loop stop check](../../../zdf_db/src/ZdfDBTable.cc#L706)
   with the other write paths. Preserve the
   [completed-row guarantee](../../../zdf_db/README.md#writing-rows)
   without a second traversal of the same subscribers.
4. Keep the writer's prepared fields valid until tuple delivery. A
   direct value borrowed from an earlier scalar callback expires on
   return. Use the writer's stable row storage or copy into the batch.
   For buffered delivery, flush a preceding contiguous range before
   adding a row across an offset gap. A late insert alone never flushes
   a batch. Use the recorded append offsets for buffered observations.

Separate the next live position from the first undelivered batch slot.
Pause preserves a pending batch and settles the live position for later
replay. Resume delivers that batch first. Seek discards it. Stop discards
it and returns its first undelivered logical offset if present. Otherwise
return the settled position. Slots represent a contiguous range at capture
time. An offset reused after edits selects a position in the new history.

## Q3 · When readers skip positions

Use `inserted` for a public data member or `m_inserted` for private class
state on both the series and the reader. The counters live in memory.
Only one writer can operate on a series, so two writes cannot increment
the counter concurrently.

| Event | Action |
| --- | --- |
| Open a series | Set its counter to zero, including on reopen. |
| Open a reader | Copy the series counter into the reader. |
| Read history | Traverse history without applying the counter difference. |
| Enter or re-enter `Live` | Copy the current series counter so inserts during replay do not count again. |
| Successfully insert before the end | Add the number of physical positions inserted in this series. Leave readers asleep. |
| Reject or fail an insertion | Do not count it or advance readers. |
| Append in order | Leave the series counter unchanged and wake live readers. |
| Pause while live | Apply any pending shift before leaving `Live`. Resume as a historical reader. |
| Explicit seek into history | Use the requested position in the current series. Discard the old cursor. |

On notification, each live reader advances its next offset by
`series.inserted - reader.inserted`, then copies the series counter.
Resume decoding at the adjusted position before delivering the append.
The [reader state](../../../zdf_db/src/ZdfDBColumn.hh#L2173) determines whether to
skip. A previous `caughtUp()` callback alone does not establish that the
reader is still live. [Pausing](../../../zdf_db/src/ZdfDBColumn.hh#L220) takes it
out of that state.

For example, a reader with counter 10 that wakes with a series counter of
12 advances two positions and records 12. A reader opened after both
inserts starts at 12 and owes no adjustment for either insert.

### Example from the WriteSeries input

After receiving A, B and C, a live reader has next offset 3 and counter 0.
The writer inserts D, then E, both at rank 0. The series counter reaches 2.
The reader stays asleep with its counter at 0. Appending F wakes it.

| Stored offsets | 0 | 1 | 2 | 3 | 4 | 5 |
| --- | --- | --- | --- | --- | --- | --- |
| Stored values | E | D | A | B | C | F |

The reader adds `2 - 0` to 3, saves 2, and delivers F at offset 5.
Its next offset is now 6. Without the adjustment it would repeat B and C.
The live reader sees A B C F. A fresh historical read sees E D A B C F.
See the [single and bulk write example](examples.md#two-equal-timestamps-can-take-different-paths).

## Resolution 1 · Leaving Live before the next append

Use the same operation on the owning shard before live delivery and before
leaving `Live` with a position to preserve. Read the series counter once.
If it differs, add the difference to `m_next`, save the new counter and
discard the cached decoder, block pin and block number. Locate the block
from the adjusted offset only when another value is needed. A second call
with the same counter does nothing. There is no scan of readers on insert.

While live, `offset()` can report the adjusted position without consuming
the difference. Preserve an unmatched [indexed lower bound](../../../zdf_db/src/ZdfDBColumn.hh#L2379)
when replacing the decoder. A pending search only delivers qualifying
appends. An explicit reposition or pause ends the uninterrupted live
interval. For example, after reading A and pausing at 1, inserting X
before A leaves A at 1. Historical resume may see A again. A stopped
reader's saved offset has the same limitation after subsequent edits.

- On [pause](../../../zdf_db/src/ZdfDBColumn.hh#L220), settle the difference
  before changing state. Do the same when [stop](../../../zdf_db/src/ZdfDBColumn.hh#L2134)
  returns a resume offset. Neither operation delivers a value.
- An explicit seek replaces the position. Resolve its target against the
  current block index without using stale block bounds or adding an old
  difference to the new target.
- Historical reads never add the difference. If an edit invalidated the
  cached block, locate the saved historical offset again. On reaching the
  tail, sample the current counter and enter `Live` together on the shard.
  This applies on every transition, even if `caughtUp()` already ran.

Use the published edit as the boundary. A pause before publication puts
the reader in history for that edit. A pause after publication accounts
for it while the reader is still live. Defer block lookups and stale load
completions that would observe a partially moved index until the edit
settles. Resume those operations on the shard without holding the lock
across I/O. A failed edit that closes the series follows the existing error
path. Resuming a pending historical operation does not wake live readers.

## Resolution 2 · Columns with an implicit null prefix

Measure `m_inserted` in the same units as `m_next` using
[`Offset`](../../../zdf/src/ZdfTypes.hh#L62). Each series counts how far
the old physical tail moved due to successful inserts during this open.
Ordinary appends contribute zero. Use the [existing prefix calculation](../../../zdf_db/src/ZdfDBTable.cc#L857)
and [block displacement](../../../zdf_db/src/ZdfDBColumn.hh#L1253).

| Effect of one dataframe insertion | Change to series counter |
| --- | ---: |
| Insert one stored value before the physical end | 1 |
| Insert a null before the series starts, leaving it implicit | 0 |
| Store a value before the old start and materialize the intervening nulls | `1 + oldStart - rank` |

Stage `1 + edit.gap` while [updating the block index](../../../zdf_db/src/ZdfDBColumn.hh#L1406).
Writer preparation can still fail at this point. Publish the increment
once on successful [edit completion](../../../zdf_db/src/ZdfDBColumn.hh#L1443),
before clearing the edit flag or invoking the continuation. A failed
reload closes the affected handle without exposing a usable half-edit.
An implicit null only moves the catalog
start and bypasses that edit. Block splits and moves contribute nothing
extra. Never derive the difference from the number of blocks or from
total growth between notifications, which would also count appends.
For every successful frame insertion, the change in start plus the number
of inserted physical positions equals one logical row. Apply this identity
independently to each component. A failed frame with partial changes follows
the frame failure path. A new open starts with fresh counters.

## Direct String and Bytes callbacks

Change the per-value `seek` and `follow` interfaces for non-dictionary
series. [Today](../../../zdf_db/src/ZdfDBColumn.hh#L2440), a raw value shadows
block bytes and a compressed value transfers an owned array. Pinning a
block alone does not guarantee that its contents stay unchanged during
an [insertion update](../../../zdf_db/src/ZdfDBColumn.hh#L1365).

1. Allocate a [`ZtScratch` buffer](../../../zt/src/ZtScratch.hh#L36) for the value.
2. Hold the series lock while reading the entry and copying raw bytes or
   decompressing directly into the buffer.
3. Release the lock before calling application code. Pass a `ZuCSpan` for
   String or a `ZuBSpan` for Bytes. Share one copy or decompression among
   live readers receiving the same value in that dispatch.

Advance each recipient before its callback. Finish delivering the current
observation to eligible readers before reusing the buffer for another
append. Respect readers removed during the [notification traversal](../../../zdf_db/src/ZdfDBColumn.hh#L1621).
The span is valid for the duration of the callback. A reader that retains
the value must copy it before returning. Keep the scratch variable in scope
through delivery. Cleanup is automatic. Dictionary-backed strings are unchanged.

For example, replace a retained array's `own()` call with
`saved = Zdf::BArray{span.data(), span.length()}` inside the callback.
The [pointer and length constructor](../../../zt/src/ZtArray.hh#L777)
copies the bytes. Use `Zdf::CArray` for text. Migrate scalar and bulk
callers, examples and tests together without compatibility shims.

### Lock scope

Use one exclusive lock per series. On the writer side, acquire it only
while actually mutating a block for an out-of-order insertion. Release it
between mutations. Preparing replacement data, waiting for asynchronous I/O,
appending normally and invoking callbacks all stay outside the lock.
Out-of-order inserts are exceptional, so the same lock can cover all blocks.

## Resolution 3 · Bulk String and Bytes reads

**Q5** covers the lifetime of borrowed spans across a bulk read.

For a single synchronous delivery use `ZtScratch` as above. A bulk read
may collect values across asynchronous block loads. Give each outstanding
batch its own storage until the last callback using it returns. The caller
supplies slots of type `ZuSpan<ZuCSpan>` or `ZuSpan<ZuBSpan>`, matching the
[dataframe buffers](../../../zdf_db/src/ZdfDBRead.hh#L35). Migrate standalone
bulk callers from arrays of `CArray` or `BArray` to these span slots.

1. For each distinct direct series, keep a growable byte buffer and a
   table of offsets and lengths in heap-identified `ZtArray` storage.
   Grow on demand within the requested row capacity and the 4,093-byte
   limit per decoded value. Check size arithmetic. Empty spans represent
   nulls and need no payload. Repeated selections share one set of bytes.
2. Reserve space before taking the series lock. Read and copy or decode
   each entry directly into the batch under the same short lock as scalar
   delivery. Keep the [codec length checks](../../../zdf_db/src/ZdfDBColumn.cc#L57).
   For a live value already decoded into shared scratch, copy its span
   into any deferred batch before the synchronous call returns.
3. Record offsets while the buffer can grow. Form spans only when the
   batch is complete and the buffer is stable. Let the series completion
   or [dataframe join](../../../zdf_db/src/ZdfDBRead.cc#L191) own the storage.
   A posted delivery takes that ownership with it. Release or reuse the
   bytes only after callback return. A consumer retaining a span must copy.
4. On error, cancellation or discard, suppress delivery of partial data
   and release storage after outstanding fills settle. Preserve block
   failure reporting. A pin can still serve that check independently of
   where callback bytes live.

The caller can reuse finite read slots after the completion callback,
including error completion. Subscription slots remain valid through stop
completion. Report terminal errors only once outstanding fills can no
longer touch the slots. Bound the whole batch by the sum of per-column
limits across distinct selections. Check the combined byte and descriptor
sizes before filling, use the actual row count and grow only as needed.
Charge in-flight direct storage against a tunable shard budget
through delivery or cancellation. If the next reservation cannot fit,
report a read error with the series and position, drain outstanding fills
and release the charge. Keep sizing and the default budget for design
and measurement. Do not block the shard or silently drop a value.

This trades a copy of raw data and bounded batch storage for stable
views across edits. It avoids keeping a lock across a block load, retaining
a span into expired scratch, or allocating a separate buffer per value.
Use the same ownership rules for finite reads and deferred subscriptions.

## Q4 · Historical cursor check

Withdrawn as a separate consistency question. Check that a reader can
safely resume after an edit replaces or splits a block.
[Insertion can move blocks](../../../zdf_db/src/ZdfDBColumn.hh#L1243) while
[the reader caches a block number and decoder](../../../zdf_db/src/ZdfDBColumn.hh#L2355).
A stable callback value alone cannot establish the next decode position.
Keep this check separate from the live skip rule.

For a historical dataframe join, capture the participating series'
starts and insertion counts together before loading, including the index
for a keyed search. Defer new joins during an edit. Before releasing a
range to the caller, wait for any active frame edit to settle and compare
those coordinates again. If they changed, discard the undelivered range
and reread it from the requested historical position, including any
affected index lookup. Cancel on stop or failure. This prevents a join
from combining columns taken from opposite sides of a row insertion.

# 017 · Zdf public API review, December 10–16

Compared the public Zdf headers before December 10 (`94d419cce`) with
the December 16 implementation (`a59ccb610`), the phase decisions and
repository callers. The review covers the dataframe, series and store
interfaces. External applications may have additional callers.

The [read contract](../../../zdf_db/README.md#reading-rows-and-columns)
limits borrowing to callback execution. The separate owning tuple read
and its two wrapper classes were removed along with their dedicated
test cases.

## Naming follow-up

Both [series overloads](../../../zdf_db/src/ZdfDBColumn.hh#L609) now use
`locate()` for a single offset search, consistent with
[`DataFrame::locate()`](../../../zdf_db/src/ZdfDBTable.hh#L121). The callback
aliases are `LocateFn` and the result is `LocateResult`. The series
callback receives the result alone. The dataframe callback also receives
the captured end. `seek()` and `find()` still start readers.

[`DataFrame::key()`](../../../zdf_db/src/ZdfDBTable.hh#L94) now returns the
namespace and name as a `const FrameKey &`. Applications can pass it
directly to `openDF()`. The [length-prefixed encoding](../../../zdf_db/src/ZdfDBStore.cc#L211)
stays private to Zdf for shard routing, caching, component series names
and diagnostics.

## Direct dataframe operations

Applications call `read<T>()`, `follow<T>()` and `write<T>()` directly on
the dataframe. The default object is the dataframe's `ZfVTuple`.
The overloads taking `ZfVSchema *` support either native objects or runtime
tuples. The [reader and writer](../../../zdf_db/src/ZdfDBTable.hh) keep the mapping
private. Followers retain it through the delivery callback. Read schemas
select fields by ID. Writers still require a complete ordered match.
This replaces the public binding classes and their factory methods.

## Offline insertion

Inserting before the end requires exclusive access to the dataframe and
its series. The loader finishes reads and stops subscriptions first.
Zdf no longer counts reads, defers insertion until they finish, checks
frame edit flags in the read path or rewinds followers. The public
notification switch and frame edit queries were removed.

A [tail insertion](../../../zdf_db/src/ZdfDBColumn.hh#L990) uses the series
writer's append path. The dataframe writer validates ordered keys before
writing and [notifies followers](../../../zdf_db/src/ZdfDBTable.cc#L848) after the
tuple is complete. The callback can run inline. As with other appends,
stop the writer to drain local saves.

## Public API cleanup

[DataFrame::compatible()](../../../zdf_db/src/ZdfDBTable.hh#L324) is private.
[Catalog opens](../../../zdf_db/src/ZdfDBStore.cc#L653) and
[tuple mappings](../../../zdf_db/src/ZdfDBTable.cc#L280) share the comparison of field
IDs, types, codecs, time roles, index properties and enum or flags maps.

[DataFrame::locate()](../../../zdf_db/src/ZdfDBRead.cc#L98) remains public.
A file or recovery loader can find a logical insertion rank by an indexed
[sequence number](../../../zdf_db/test/ZdfFloatTest.cc#L198), even without
a timestamp. Zdf accounts for the series start. For a primary timestamp,
`locateTime()` accepts a `ZuTime`, as in
[Parquet import](../../../zdf_pq/src/ZdfPq.cc#L382). Either search returns
a rank for `insertAt()`. A loader with a known rank can insert directly.

`FrameWriter` is a value. Use `writer.write(tuple)` and `writer.stop()`.
The self-returning `operator->()` was removed.

## Standalone insertion

The [standalone writer](../../../zdf_db/src/ZdfDBColumn.hh#L346) exposes only
`insertAt(rank, value, done)`. The [`nullGap` argument](../../../zdf_db/src/ZdfDBColumn.hh#L360)
is private.
[Dataframe insertion](../../../zdf_db/src/ZdfDBTable.cc#L814) uses this argument
when a series added later receives a value inside its implicit null prefix.
The writer stores the new value followed by enough nulls to keep the old
values aligned with the other series. [Symbol insertion](../../../zdf_db/src/ZdfDBString.hh#L86)
uses the same private operation on dictionary codes.

## Bulk reads and subscriptions

Keep the public [bulk reads](../../../zdf_db/src/ZdfDBTable.hh#L117) alongside
tuple reads. Arrow interchange and [cuDF transfers](../009_cudf/analysis.md)
can supply destination buffers for selected series. [Zdf](../../../zdf_db/src/ZdfDBRead.cc#L164)
aligns their logical ranges and fills implicit null prefixes.

The [bulk subscription overloads](../../../zdf_db/src/ZdfDBTable.hh#L132) of
`follow`, `followBy` and `followTime` use the same `ReadSeries` spans as
finite reads. One subscription covers replay and live delivery. The
shortest destination span determines capacity.

- [Replay](../../../zdf_db/src/ZdfDBRead.cc#L450) loads directly into the
  subscriber's buffers. [Delivery](../../../zdf_db/src/ZdfDBRead.cc#L482)
  advances by the whole batch and reports a `ReadRange`. It skips tuple
  construction, field setters and per-tuple callbacks.
- At the captured replay end, the follower delivers the final batch and
  signals caught-up. Appends during replay and any backlog after a pause
  use the same bulk path.
- [Consecutive live writes](../../../zdf_db/src/ZdfDBRead.cc#L506) fill the
  destination spans directly. A full batch dispatches inline. A partial
  batch schedules a flush on the shard. The subscriber copies borrowed
  payloads during delivery and can pause to protect its own buffers
  through an asynchronous transfer.

[ZdfFloatTest](../../../zdf_db/test/ZdfFloatTest.cc#L190) covers indexed
replay, pause, append, resume, the live handoff, nested writes and stopping
before a pending flush. [ZdfTest](../../../zdf_db/test/ZdfTest.cc#L747) covers
timestamp replay with a later-added symbol series. Both passed in isolated
Clang test executables using the in-memory backend.

## Contracts worth revisiting

**Borrowed dictionary text.** The December 16 implementation stores stable
dictionary text for the life of the series. Some callers rely on that
implementation detail beyond callback return. Examples include
[the installed consumer](../../../packaging/tests/storage/df_db.cc#L46),
[the retention test](../../../zdf_db/test/ZdfColumnTest.cc#L1224),
[the subscription test](../../../zdf_db/test/ZdfTest.cc#L709) and
[the persistence test](../../../zdf_db/itest/zdfpersistencetest.cc#L1149).
Compare inside the callback or copy the text before returning. Test
storage identity within one callback when pointer identity matters.

## Deliberate additions

- [External timestamp binding](../004_runtime/plan.md#bind-an-external-timestamp)
  was an explicit revision to the initial timestamp decision. It supports
  a native object without a timestamp field.
- [Selected reads](../004_runtime/plan.md#read-and-follow-an-ordered-selection)
  allow a smaller destination schema. The selected follower uses the same
  field mapping to populate a runtime tuple.
- [Parquet export](../../../zdf_pq/src/ZdfPqWrite.cc#L337) uses
  `DataFrame::scan()` to propagate an error from tuple processing.

The initial review used source and history. The direct dataframe changes
received syntax-only checks before the bulk subscription work.

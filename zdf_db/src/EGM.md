# ZdfDB tables and time column

## Overview

Runtime tables and compressed field column backed by Zdb tables, with historical/live readers and incremental statistics.

## Interface

- `Store` opens named column and catalogued tables by namespace and name.
  `Table` reads and writes native objects and runtime rows directly.
  [ZdfDBStore.hh:Store] [ZdfDBTable.hh:Table] [ZdfDBTable.hh:Table::Mapping]
- `Series<Decoder>` exposes seek/find readers, writer acquisition, counts, and reader/writer shutdown. Reader `Ctrl` supports seek/find, callback replacement, pause, stop, and purge. `TimeColumn` converts epoch-relative nanoseconds to scale-18 decimal seconds. [ZdfDBColumn.hh:Column] [ZdfDBColumn.hh:Reader::Ctrl] [ZdfDBColumn.hh:TimeColumn]
- `IntDecoder` and `DecimalDecoder` pair with `IntEncoder` and `DecimalEncoder`
  for raw integers and scale-18 mantissas. `DeltaDecoder` and `DeltaEncoder`
  compose with either pair. `FloatDecoder` and `FloatEncoder` use XOR floating
  compression. `Blk` wraps packed metadata and cached payload rows.
  [ZdfDBCompress.hh:IntDecoder] [ZdfDBCompress.hh:DecimalDecoder] [ZdfDBBlk.hh:Blk]
- `Stats` supplies count/total/mean/population variance/deviation; `StatsTree` adds duplicate-aware order, rank, median, and extrema. [ZdfDBStats.hh:Stats] [ZdfDBStats.hh:StatsTree]
- Persistence uses eight tables. `zdf.frame` holds the catalog and `zdf.series`
  holds column identity and the retained head. `zdf.dict` holds immutable
  label bytes keyed by column ID and ascending UInt32 code. `zdf.blk_int`,
  `zdf.blk_decimal`, and `zdf.blk_float` hold typed block endpoints.
  `zdf.blk_bytes` holds offsets and counts for direct text and binary.
  `zdf.blk_data` holds the shared payloads.
  [ZdfDBSchema.hh] [ZdfDBStore.cc:Store::dbCf]
- `ColValue` and `ColBuffer` use matching integer, decimal and
  floating-point alternatives. Text and binary use `ZuCSpan`, `ZuBSpan`
  and buffers `ZuSpan<ZuCSpan>`, `ZuSpan<ZuBSpan>`.
  Readers validate keys and spans before dispatch. Projected followers
  populate a `ZfVTuple` in selection order
  using the declared field types for historical and live rows.
  [ZdfDBRead.cc:FollowCtrl::project] [ZdfDBRead.cc:Table::readBy]
- Bulk followers decode directly into caller-supplied spans and report
  one `ReadRange` per batch. Live writes fill those same spans. The
  subscriber keeps them alive through stop completion and copies borrowed
  text and binary data during delivery. Delivery pins hold the backing
  blocks during copying. Deferred delivery owns independent bytes. [ZdfDBRead.hh:BatchFn] [ZdfDBRead.cc:FollowCtrl::append]

- `WriteColumn` binds a native column slot to a destination and conversion
  mode. Each admission refreshes typed spans over owned storage.
  `Time` stores signed durations, `DateTime` stores epoch-relative instants
  and `Bool` maps non-null bytes to zero or one. [ZdfDBTable.cc:Table::Mapping]
- Zdf, ZdfArrow and ZdfPq use `TblIOContext` for row progress, errors and
  per-value adjustments. `+=` combines the four `ColIOContext` counters
  and leaves row counts and the error unchanged.
  [ZdfTypes.hh:TblIOContext]
- A writer owns its `TblWriteContext` through stop. A reader owns its
  `TblReaderContext` through completion. A retained follower exposes
  cumulative counts and the logical resume offset.
  [ZdfTypes.hh:TblIOContext] [ZdfDBTable.hh:TblWriter] [ZdfDBRead.hh:FollowCtrl]

## Invariants

- A failed bulk writer rejects further submissions. On positional replay
  each column appends from its own logical end. A partial historical
  insertion blocks joined reads and table writers on the open table.
  The guard is in memory. Only changes to column starts require a catalog
  update during insertion. [ZdfDBTable.cc:TblWriter::position] [ZdfDBTable.cc:TblWriter::Insert]
- The table caches the maximum logical column end. Historical projections
  fill implicit prefixes and suffixes with nulls and respect retained heads.
  Index lookups search only stored values.
  [ZdfDBTable.hh:Table::count] [ZdfDBStore.hh:Series<Decoder>::extended] [ZdfDBRead.cc:ReadJoin]
- Scalar and bulk writes and inserts lead with the indexed timestamp
  or, in its absence, the first indexed column. All other column retain
  declaration order. Frame followers use the last write in this order
  as the completion boundary. [ZdfDBTable.cc:Table::indexSeries] [ZdfDBTable.hh:Table::writeIndex] [ZdfDBRead.cc:FollowCtrl::liveEnd]
- Series append delivery can precede row acceptance. A table follower
  receives only completed appends. Historical insertions change live
  positions without producing appends. Historical joins recheck
  the table revision and retained heads before publishing aligned buffers.
  [ZdfDBColumn.hh:Reader] [ZdfDBRead.cc:ReadJoin] [ZdfDBRead.cc:FollowCtrl]
- Each shard charges direct payloads and outstanding fills. Joined
  fills share the join's storage. A standalone operation owns its
  delivery buffers until callback return or cancellation drain.
  [ZdfDBStore.hh:Store] [ZdfDBRead.cc:ReadJoin] [ZdfDBColumn.hh:Column]

- The store outlives opened tables and operation callbacks. A table owns
  its restored factory. Direct column references retain only the column.
  Callers must avoid reopening a table in a way that creates a duplicate
  live component column. Dataframe readers and writers retain the table
  during use. [ZdfDBTable.hh:Table] [ZdfDBColumn.hh:SeriesOwner]
- Shard-sensitive column operations assert invocation on their owner. Store dispatch forwards through Zdb: `run` posts; `invoke` can execute inline on the owning shard. Dispatch itself is not a completion barrier. [ZdfDBColumn.hh:Series::invoked] [ZdfDBStore.hh:Series<Decoder>::run] [ZdfDBStore.hh:Series<Decoder>::invoke]
- Block size/count limits are 4096; packed offsets use 47 bits and counts use 12 bits with count-minus-one encoding. Codec search callbacks must not skip beyond the offered run. [ZdfTypes.hh:BlkSize] [ZdfTypes.hh:MaxBlkCount] [ZdfDBBlk.hh:Blk::init] [ZdfDBCompress.hh:IntDecoder_::search]
- Value-based find requires monotonically increasing values. `readVec` requires positive length and sufficient caller storage. Historical callbacks can pause delivery by returning false; live notification ignores that return and uses explicit pause/stop controls. [ZdfDBColumn.hh:Reader::Ctrl] [ZdfDBColumn.hh:Series::readVec] [ZdfDBColumn.hh:Reader::nextValue] [ZdfDBColumn.hh:Reader::notifyValue]
- Only one writer is admitted per column. `stopWriting` invokes its callback
  immediately if no writer exists. Writer acquisition can call its continuation
  inline when resuming a partially filled block.
  [ZdfDBColumn.hh:Series::write] [ZdfDBColumn.hh:Series::stopWriting] [ZdfDBColumn.hh:Series::write_loadedBlk]
- A database has one schema major. Compatible higher minors persist schema
  JSON and starting offsets on open. Direct column use physical offsets and
  tables use logical offsets. [ZdfDBStore.cc:Store::Open] [ZdfDBRead.cc]
- Callers sequence opens of the same table key. Each request starts
  directly on its shard. Compatible reopens reuse the active table.
  [ZdfDBStore.cc:Store::openDF_] [ZdfDBStore.cc:Store::activeDF]
- A standalone shard and name pair selects one column across codecs.
  Opens reject reserved table names and stored types that differ from
  the requested type and predictor. The persistent type codes are 1–3 for
  integer, 4–6 for decimal, 7 for floating point, 8 for time, 9 for symbols,
  10 for direct text and 11 for direct binary. The integer and decimal
  triplets are plain, delta and delta-of-delta.
  [ZdfDBStore.hh:Store::openSeries_] [ZdfTypes.hh:ColType]
- Direct entries store a tag, little-endian UInt16 stored length and
  payload. Validate framing within the used length and count. Tags
  0–3 select raw, LZ4, Snappy and Zstandard. Skipping entries requires only
  their framing. Resolve plugins lazily on the owning shard. Standalone
  and table readers borrow spans through callback return. Direct
  inserts preserve the original tags of existing entries.
  [ZdfDBBytes.hh] [ZdfDBStore.hh:Store] [ZdfDBColumn.hh:Column]
- `StringSeries` owns a private integer column. Empty spans become the signed
  integer null. Each nonempty label gets its first-use code on local
  dictionary insert acceptance, before any referencing block can be saved.
  A failed later write cannot reclaim an accepted code. Zdb owns durability.
  [ZdfDBString.cc:SymColumn::Writer::commit] [ZdfDBSchema.hh:DB::Dict]
- Reopen scans grouped dictionary rows in code order before publishing
  the column on its shard. The hash owns immutable text. Indexed spans
  borrow the nodes until the column is released. Readers check codes
  while decoding and report an unknown code at the offending offset.
  The application handles UTF-8 validity and omits the BOM. Zdf performs
  no decoding or normalization of label bytes.
  [ZdfDBString.cc:SymColumn::load] [ZdfDBString.cc:SymColumn::decode]
- Followers capture a replay end at subscription and an index end at
  each lookup. An exhausted indexed search resumes at its captured end.
  [ZdfDBRead.cc:FollowCtrl::locate] [ZdfDBRead.cc:FollowCtrl::pump]
- Empty statistics return zero mean/variance; rank requires `0 <= n < 1`; median selects the upper middle for even counts. [ZdfDBStats.hh:Stats::mean] [ZdfDBStats.hh:Stats::var] [ZdfDBStats.hh:StatsTree::rank] [ZdfDBStats.hh:StatsTree::median]

## Side Effects

- Store configuration may replace configured threads and add table configuration. Opening scans column keys, advances the next ID, commits created records, and loads block indexes. [ZdfDBStore.cc:Store::dbCf] [ZdfDBStore.cc:Store::Open]
- Encoding mutates payload buffers and metadata. Appends notify live readers
  synchronously. Dataframe writers check `UInt128` fields and stage
  labels and direct inputs once before any column append. They validate
  all label budgets and direct lengths before submitting dictionary
  inserts or appending any column. Live direct spans borrow the
  current delivery's storage.
  A failure during append stops the writer and leaves earlier column advanced.
  [ZdfDBCompress.hh:IntEncoder_::write] [ZdfDBColumn.hh:Series::write_notify] [ZdfDBTable.cc:TblWriter::write]
- The block index retains a cached payload until matching eviction.
  Rollover and stop submit one-shot header and payload sagas. Zdb
  compensates an isolated header commit on recovery. The live completion
  owner releases its pin on the column shard, including callback disposal.
  A writer with overlapping saves shares stop ownership with the callbacks.
  The last release completes stop so earlier failures remain observable even
  when the tail settles first. Edits continue immediately after sealing.
  [ZdfDBColumn.hh:Series::saveBlk] [ZdfDBColumn.cc:BlockSave]
- Reader stop releases pins and registration and schedules completion.
  Purge advances the in-memory head after the metadata commit. A rejected
  update preserves the old head. An aborted metadata row requires releasing
  the handle and reopening before another purge. Physical blocks remain
  stored, and cache eviction clears only the cached payload reference.
  [ZdfDBColumn.hh:Reader::finishStop] [ZdfDBColumn.hh:Series::purge] [ZdfDBColumn.hh:Series::unloadBlkData]
- Statistics mutate accumulators; the duplicate-aware tree allocates and removes nodes. [ZdfDBStats.hh:Stats::add] [ZdfDBStats.hh:StatsTree::Alloc] [ZdfDBStatsTree.hh:stats_tree::erase]

## Verification

From the configured repository root, run `make -j8 && make -C zdf test`. The module target invokes unit and integration tests. The SQLite persistence driver is registered in [../itest/CMakeLists.txt].

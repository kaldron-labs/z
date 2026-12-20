# Zdf dataframes and time series

## Overview

Runtime dataframes and compressed field series backed by Zdb tables, with historical/live readers and incremental statistics.

## Interface

- `Store` opens named series and catalogued dataframes by namespace and name.
  `DataFrame` reads and writes native objects and runtime tuples directly.
  [ZdfStore.hh:Store] [Zdf.hh:DataFrame] [Zdf.hh:DataFrame::Mapping]
- `Series<Decoder>` exposes seek/find readers, writer acquisition, counts, and reader/writer shutdown. Reader `Ctrl` supports seek/find, callback replacement, pause, stop, and purge. `TimeSeries` converts epoch-relative nanoseconds to scale-18 decimal seconds. [ZdfSeries.hh:Series] [ZdfSeries.hh:Reader::Ctrl] [ZdfSeries.hh:TimeSeries]
- `IntDecoder` and `DecimalDecoder` pair with `IntEncoder` and `DecimalEncoder`
  for raw integers and scale-18 mantissas. `DeltaDecoder` and `DeltaEncoder`
  compose with either pair. `FloatDecoder` and `FloatEncoder` use XOR floating
  compression. `Blk` wraps packed metadata and cached payload rows.
  [ZdfCompress.hh:IntDecoder] [ZdfCompress.hh:DecimalDecoder] [ZdfBlk.hh:Blk]
- `Stats` supplies count/total/mean/population variance/deviation; `StatsTree` adds duplicate-aware order, rank, median, and extrema. [ZdfStats.hh:Stats] [ZdfStats.hh:StatsTree]
- Persistence uses eight tables. `zdf.frame` holds the catalog and `zdf.series`
  holds series identity and the retained head. `zdf.dict` holds immutable
  label bytes keyed by series ID and ascending UInt32 code. `zdf.blk_int`,
  `zdf.blk_decimal`, and `zdf.blk_float` hold typed block endpoints.
  `zdf.blk_bytes` holds offsets and counts for direct text and binary.
  `zdf.blk_data` holds the shared payloads.
  [ZdfSchema.hh] [ZdfStore.cc:Store::dbCf]
- `SeriesValue` and `SeriesBuffer` use matching integer, decimal and
  floating-point alternatives. Text and binary use `ZuCSpan`, `ZuBSpan`
  and buffers `ZuSpan<ZuCSpan>`, `ZuSpan<ZuBSpan>`.
  Readers validate keys and spans before dispatch. Projected followers
  populate a `ZfVTuple` in selection order
  using the declared field types for historical and live tuples.
  [ZdfRead.cc:FollowCtrl::project] [ZdfRead.cc:DataFrame::readBy]
- Bulk followers decode directly into caller-supplied spans and report
  one `ReadRange` per batch. Live writes fill those same spans. The
  subscriber keeps them alive through stop completion and copies borrowed
  text and binary data during delivery. Delivery pins hold the backing
  blocks during copying. Deferred delivery owns independent bytes. [ZdfRead.hh:BatchFn] [ZdfRead.cc:FollowCtrl::append]

- `WriteSeries` binds a native column slot to a destination and conversion
  mode. Each admission refreshes typed spans over owned storage.
  `Time` stores signed durations, `DateTime` stores epoch-relative instants
  and `Bool` maps non-null bytes to zero or one. [Zdf.cc:DataFrame::Mapping]
- Zdf, ZdfArrow and ZdfPq use `DFIOContext` for row progress, errors and
  per-value adjustments. `+=` combines the four `SeriesIOContext` counters
  and leaves row counts and the error unchanged.
  [ZdfTypes.hh:DFIOContext]
- A writer owns its `DFWriteContext` through stop. A reader owns its
  `DFReaderContext` through completion. A retained follower exposes
  cumulative counts and the logical resume offset.
  [ZdfTypes.hh:DFIOContext] [Zdf.hh:DFWriter] [ZdfRead.hh:FollowCtrl]

## Invariants

- A failed bulk writer rejects further submissions. On positional replay
  each series appends from its own logical end. A partial historical
  insertion blocks joined reads and dataframe writers on the open frame.
  The guard is in memory. Only changes to series starts require a catalog
  update during insertion. [Zdf.cc:DFWriter::position] [Zdf.cc:DFWriter::Insert]
- The frame caches the maximum logical series end. Historical projections
  fill implicit prefixes and suffixes with nulls and respect retained heads.
  Index lookups search only stored values.
  [Zdf.hh:DataFrame::count] [ZdfStore.hh:Series<Decoder>::extended] [ZdfRead.cc:ReadJoin]
- Scalar and bulk writes and inserts lead with the indexed timestamp
  or, in its absence, the first indexed series. All other series retain
  declaration order. Frame followers use the last write in this order
  as the completion boundary. [Zdf.cc:DataFrame::indexSeries] [Zdf.hh:DataFrame::writeIndex] [ZdfRead.cc:FollowCtrl::liveEnd]
- Series append delivery can precede tuple acceptance. A frame follower
  receives only completed appends. Historical insertions change live
  positions without producing appends. Historical joins recheck
  the frame revision and retained heads before publishing aligned buffers.
  [ZdfSeries.hh:Reader] [ZdfRead.cc:ReadJoin] [ZdfRead.cc:FollowCtrl]
- Each shard charges direct payloads and outstanding fills. Joined
  fills share the join's storage. A standalone operation owns its
  delivery buffers until callback return or cancellation drain.
  [ZdfStore.hh:Store] [ZdfRead.cc:ReadJoin] [ZdfSeries.hh:Series]

- The store outlives opened frames and operation callbacks. A frame owns
  its restored factory. Direct series references retain only the series.
  Callers must avoid reopening a frame in a way that creates a duplicate
  live component series. Dataframe readers and writers retain the frame
  during use. [Zdf.hh:DataFrame] [ZdfSeries.hh:SeriesOwner]
- Shard-sensitive series operations assert invocation on their owner. Store dispatch forwards through Zdb: `run` posts; `invoke` can execute inline on the owning shard. Dispatch itself is not a completion barrier. [ZdfSeries.hh:Series::invoked] [ZdfStore.hh:Series<Decoder>::run] [ZdfStore.hh:Series<Decoder>::invoke]
- Block size/count limits are 4096; packed offsets use 47 bits and counts use 12 bits with count-minus-one encoding. Codec search callbacks must not skip beyond the offered run. [ZdfTypes.hh:BlkSize] [ZdfTypes.hh:MaxBlkCount] [ZdfBlk.hh:Blk::init] [ZdfCompress.hh:IntDecoder_::search]
- Value-based find requires monotonically increasing values. `readVec` requires positive length and sufficient caller storage. Historical callbacks can pause delivery by returning false; live notification ignores that return and uses explicit pause/stop controls. [ZdfSeries.hh:Reader::Ctrl] [ZdfSeries.hh:Series::readVec] [ZdfSeries.hh:Reader::nextValue] [ZdfSeries.hh:Reader::notifyValue]
- Only one writer is admitted per series. `stopWriting` invokes its callback
  immediately if no writer exists. Writer acquisition can call its continuation
  inline when resuming a partially filled block.
  [ZdfSeries.hh:Series::write] [ZdfSeries.hh:Series::stopWriting] [ZdfSeries.hh:Series::write_loadedBlk]
- A database has one schema major. Compatible higher minors persist schema
  JSON and starting offsets on open. Direct series use physical offsets and
  dataframes use logical offsets. [ZdfStore.cc:Store::Open] [ZdfRead.cc]
- Callers sequence opens of the same dataframe key. Each request starts
  directly on its shard. Compatible reopens reuse the active frame.
  [ZdfStore.cc:Store::openDF_] [ZdfStore.cc:Store::activeDF]
- A standalone shard and name pair selects one series across codecs.
  Opens reject reserved dataframe names and stored types that differ from
  the requested type and predictor. The persistent type codes are 1–3 for
  integer, 4–6 for decimal, 7 for floating point, 8 for time, 9 for symbols,
  10 for direct text and 11 for direct binary. The integer and decimal
  triplets are plain, delta and delta-of-delta.
  [ZdfStore.hh:Store::openSeries_] [ZdfTypes.hh:SeriesType]
- Direct entries store a tag, little-endian UInt16 stored length and
  payload. Validate framing within the used length and count. Tags
  0–3 select raw, LZ4, Snappy and Zstandard. Skipping entries requires only
  their framing. Resolve plugins lazily on the owning shard. Standalone
  and dataframe readers borrow spans through callback return. Direct
  inserts preserve the original tags of existing entries.
  [ZdfBytes.hh] [ZdfStore.hh:Store] [ZdfSeries.hh:Series]
- `StringSeries` owns a private integer series. Empty spans become the signed
  integer null. Each nonempty label gets its first-use code on local
  dictionary insert acceptance, before any referencing block can be saved.
  A failed later write cannot reclaim an accepted code. Zdb owns durability.
  [ZdfString.cc:StringSeries::Writer::commit] [ZdfSchema.hh:DB::Dict]
- Reopen scans grouped dictionary rows in code order before publishing
  the series on its shard. The hash owns immutable text. Indexed spans
  borrow the nodes until the series is released. Readers check codes
  while decoding and report an unknown code at the offending offset.
  The application handles UTF-8 validity and omits the BOM. Zdf performs
  no decoding or normalization of label bytes.
  [ZdfString.cc:StringSeries::load] [ZdfString.cc:StringSeries::decode]
- Followers capture a replay end at subscription and an index end at
  each lookup. An exhausted indexed search resumes at its captured end.
  [ZdfRead.cc:FollowCtrl::locate] [ZdfRead.cc:FollowCtrl::pump]
- Empty statistics return zero mean/variance; rank requires `0 <= n < 1`; median selects the upper middle for even counts. [ZdfStats.hh:Stats::mean] [ZdfStats.hh:Stats::var] [ZdfStats.hh:StatsTree::rank] [ZdfStats.hh:StatsTree::median]

## Side Effects

- Store configuration may replace configured threads and add table configuration. Opening scans series keys, advances the next ID, commits created records, and loads block indexes. [ZdfStore.cc:Store::dbCf] [ZdfStore.cc:Store::Open]
- Encoding mutates payload buffers and metadata. Appends notify live readers
  synchronously. Dataframe writers check `UInt128` fields and stage
  labels and direct inputs once before any series append. They validate
  all label budgets and direct lengths before submitting dictionary
  inserts or appending any series. Live direct spans borrow the
  current delivery's storage.
  A failure during append stops the writer and leaves earlier series advanced.
  [ZdfCompress.hh:IntEncoder_::write] [ZdfSeries.hh:Series::write_notify] [Zdf.cc:DFWriter::write]
- The block index retains a cached payload until matching eviction.
  Rollover and stop submit one-shot header and payload sagas. Zdb
  compensates an isolated header commit on recovery. The live completion
  owner releases its pin on the series shard, including callback disposal.
  A writer with overlapping saves shares stop ownership with the callbacks.
  The last release completes stop so earlier failures remain observable even
  when the tail settles first. Edits continue immediately after sealing.
  [ZdfSeries.hh:Series::saveBlk] [ZdfSeries.cc:BlockSave]
- Reader stop releases pins and registration and schedules completion.
  Purge advances the in-memory head after the metadata commit. A rejected
  update preserves the old head. An aborted metadata row requires releasing
  the handle and reopening before another purge. Physical blocks remain
  stored, and cache eviction clears only the cached payload reference.
  [ZdfSeries.hh:Reader::finishStop] [ZdfSeries.hh:Series::purge] [ZdfSeries.hh:Series::unloadBlkData]
- Statistics mutate accumulators; the duplicate-aware tree allocates and removes nodes. [ZdfStats.hh:Stats::add] [ZdfStats.hh:StatsTree::Alloc] [ZdfStatsTree.hh:stats_tree::erase]

## Verification

From the configured repository root, run `make -j8 && make -C zdf test`. The module target invokes unit and integration tests. The SQLite persistence driver is registered in [../itest/CMakeLists.txt].

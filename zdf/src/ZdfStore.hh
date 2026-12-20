//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Frame backing data store

#ifndef ZdfStore_HH
#define ZdfStore_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZuPtr.hh>

#include <zof/ZmAtomic.hh>

#include <zof/ZmLHash.hh>
#include <zof/ZmList.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiPlatform.hh>

#include <zof/Zdb.hh>

#include <zof/ZdfTypes.hh>
#include <zof/ZdfSchema.hh>
#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfString.hh>
#include <zof/Zdf.hh>

namespace Zcomp { struct Codec; }

namespace Zdf {

// data store state
ZtEnumNS(ZdfAPI, StoreState, int8_t,
  Uninitialized, Initialized, Opening, Opened, OpenFailed);

using OpenFn = ZmFn<void(bool), ZmFnHeapID<"Zdf.Store.OpenFn">>;

class ZdfAPI Store {
friend class DataFrame;
template <typename> friend class Series;
public:
  Store();
  ~Store();

  static DictLimits dbCf(
    const ZfCf::AnyNode *, ZdbCf &dbCf);	// inject tables into dbCf
  static void addSagas(Zdb_::SagaDefs &);
  void init(ZdbSagaDB *, DictLimits, Zi::Path libdir = {});
  const Zi::Path &codecDir() const { return m_libdir; }
  void final();

  // dataframe threads (may be shared by app workloads)
  template <typename ...Args>
  void run(Shard shard, Args &&...args) const {
    m_db->shardRun(shard, ZuFwd<Args>(args)...);
  }
  template <typename ...Args>
  void invoke(Shard shard, Args &&...args) const {
    m_db->shardInvoke(shard, ZuFwd<Args>(args)...);
  }
  bool invoked(Shard shard) const { return m_db->shardInvoked(shard); }

  void open(OpenFn);	// recovers lastSeriesID
  void close();

  bool active() const {
    auto state = int(m_state);
    return state == StoreState::Opening || state == StoreState::Opened;
  }

  using OpenDFFn = ZmFn<void(ZmRef<DataFrame>), ZmFnHeapID<"Zdf.Store.OpenDFFn">>;
  template <typename Series_>
  using OpenSeriesFn = ZmFn<void(ZmRef<Series_>),
    ZmFnHeapID<"Zdf.Store.OpenSeriesFn">>;

  Shard shard(const FrameKey &) const;
  // Wait for the open callback before opening the same key again.
  void openDF(FrameKey, OpenDFFn);
  void openDF(FrameKey, ZuSemVer minimum, OpenDFFn);
  void openDF(
    FrameKey, ZuSemVer, ZfVSchema *,
    OpenMode::T, OpenEpoch, OpenDFFn);
  // The values object uses the supplied schema and is borrowed until completion.
  void openDF(
    FrameKey, ZuSemVer, ZfVSchema *,
    OpenMode::T, OpenEpoch, const void *values, OpenDFFn);
  void openDF(
    FrameKey key, ZuSemVer version, ZfVSchema *schema,
    OpenMode::T mode, OpenDFFn fn)
  {
    openDF(ZuMv(key), version, schema, mode, {}, ZuMv(fn));
  }

private:
  class Open;
  using Version = ZuUnion<void, ZuSemVer>;
  void openDF_(
    FrameKey, Version, ZfVSchema *,
    OpenMode::T, OpenEpoch, const void *values, OpenDFFn);

  using DFTask = ZmFn<void(), ZmFnHeapID<"Zdf.Store.DFTask">>;
  using DFActiveMap = ZmLHashKV<FrameString, DataFrame *,
    ZmLHashLocal<ZmLHashID<[] { return "Zdf.Store.DFActive"; }>>>;
  using DFActiveMaps =
    ZtArray<ZuPtr<DFActiveMap>, ZtArrayHeapID<"Zdf.Store.DFActiveMaps">>;

  ZmRef<DataFrame> activeDF(Shard, const FrameString &);
  void publishDF(DataFrame *);
  void retireDF(DataFrame *);
  bool admitting() const { return int(m_state) == StoreState::Opened; }
  void claimMajor(ZmRef<Open>);
  void commitMajor(unsigned major, bool ok);

  static bool reserved(ZuCSpan);

  SeriesID allocSeriesID();

  struct Codecs;
  ZuUnion<Zcomp::Codec *, ZeException> codec(Shard, uint8_t tag);

  template <typename Series>
  ZmRef<Series> makeSeries(ZdbRowRef<DB::Series> row, Compression::T compression)
  {
    if constexpr (Series::Direct)
      return new Series{this, ZuMv(row), compression};
    else
      return new Series{this, ZuMv(row)};
  }

  template <typename Series>
  void insertSeries(
    Shard shard, IDString name, ZuDateTime epoch, OpenSeriesFn<Series> fn,
    Compression::T compression = Compression::Raw)
  {
    auto id = allocSeriesID();
    if (!id) { fn(nullptr); return; }
    ZdbRowRef<DB::Series> row = new ZdbRow<DB::Series>{seriesTbl(), shard};
    seriesTbl()->insert(ZuMv(row), [
      this, id, generation = uint64_t(m_generation), name = ZuMv(name),
      epoch, compression, fn = ZuMv(fn)
    ](ZdbRow<DB::Series> *row) mutable {
      if (!row) { fn(nullptr); return; }
      new (row->ptr_()) DB::Series{
	.id = id,
	.name = ZuMv(name),
	.type = Series::Type,
	.epoch = epoch,
	.blkOffset = 0
      };
      if (!admitting() || generation != m_generation || !row->commit()) { fn(nullptr); return; }
      auto series = makeSeries<Series>(ZdbRowRef<DB::Series>{row}, compression);
      if constexpr (ZuIsSame<Series, SymSeries>{})
	series->open(ZuMv(fn), true);
      else
	series->open(ZuMv(fn));
    });
  }

  template <typename Series, bool Create>
  void openSeries_(
    Shard shard, IDString name, ZuDateTime epoch, OpenSeriesFn<Series> fn,
    Compression::T compression = Compression::Raw)
  {
    run(shard, [
      this, shard, name = ZuMv(name), epoch, compression, fn = ZuMv(fn)
    ]() mutable {
      if (!admitting() || reserved(name)) { fn(nullptr); return; }
      if constexpr (Series::Direct) {
	if (compression != Compression::Raw) {
	  auto result = codec(shard, compression);
	  if (result.type() == 1) {
	    ZiLogEvent(ZuMv(result.p<1>()));
	    fn(nullptr);
	    return;
	  }
	}
      }
      seriesTbl()->find<1>(shard, ZuFwdTuple(name), [
	this, shard, generation = uint64_t(m_generation), name, epoch, compression, fn = ZuMv(fn)
      ](ZdbRowRef<DB::Series> row) mutable {
	if (!admitting() || generation != m_generation) { fn(nullptr); return; }
	if (row) {
	  if (row->data().type != Series::Type) { fn(nullptr); return; }
	  auto series = makeSeries<Series>(ZuMv(row), compression);
	  series->open(ZuMv(fn));
	  return;
	}
	if constexpr (Create) {
	  insertSeries<Series>(shard, ZuMv(name), epoch, ZuMv(fn), compression);
	} else {
	  (void)shard;
	  (void)epoch;
	  fn(nullptr);
	}
      });
    });
  }
public:
  template <typename Decoder, bool Create, ZuIfT<!ZuIsSame<Decoder, TimeDecoder>{}, int> = 0>
  void openSeries(
    Shard shard, IDString name,
    OpenSeriesFn<Series<Decoder>> fn)
  {
    openSeries_<Series<Decoder>, Create>(
      shard, ZuMv(name), ZuDateTime{0}, ZuMv(fn));
  }
  template <bool Create>
  void openTimeSeries(
    Shard shard, IDString name, ZuDateTime epoch,
    OpenSeriesFn<TimeSeries> fn)
  {
    openSeries_<TimeSeries, Create>(
      shard, ZuMv(name), epoch, ZuMv(fn));
  }

  template <bool Create>
  void openSymSeries(
    Shard shard, IDString name, OpenSeriesFn<SymSeries> fn)
  {
    openSeries_<SymSeries, Create>(
      shard, ZuMv(name), ZuDateTime{0}, ZuMv(fn));
  }

  template <bool Create>
  void openStrSeries(
    Shard shard, IDString name, OpenSeriesFn<StrSeries> fn,
    Compression::T compression = Compression::Raw)
  {
    openSeries_<StrSeries, Create>(
      shard, ZuMv(name), ZuDateTime{0}, ZuMv(fn), compression);
  }

  template <bool Create>
  void openByteSeries(
    Shard shard, IDString name, OpenSeriesFn<ByteSeries> fn,
    Compression::T compression = Compression::Raw)
  {
    openSeries_<ByteSeries, Create>(
      shard, ZuMv(name), ZuDateTime{0}, ZuMv(fn), compression);
  }

  bool reserveRead(Shard, uint64_t bytes, unsigned fills);
  void releaseRead(Shard, uint64_t bytes, unsigned fills);

  DictLimits dictLimits() const { return m_dictLimits; }
  ZdbTable<DB::Dict> *dictTbl() const { return m_dictTbl; }
  ZdbTable<DB::Frame> *frameTbl() const { return m_frameTbl; }
  ZdbTable<DB::Series> *seriesTbl() const { return m_seriesTbl; }
  ZdbTable<DB::BlkInt> *blkIntTbl() const { return m_blkIntTbl; }
  ZdbTable<DB::BlkDecimal> *blkDecimalTbl() const { return m_blkDecimalTbl; }
  ZdbTable<DB::BlkFloat> *blkFloatTbl() const { return m_blkFloatTbl; }
  ZdbTable<DB::BlkBytes> *blkBytesTbl() const { return m_blkBytesTbl; }
  ZdbTable<DB::BlkData> *blkDataTbl() const { return m_blkDataTbl; }

private:
  void open_0();
  void open_1();
  void openEnd(DFTask);
  void opened(bool ok);

private:
  ZdbSagaDB			*m_db = nullptr;
  ZmAtomic<int>		m_state = StoreState::Uninitialized;
  struct ReadUsage {
    uint64_t	bytes = 0;
    unsigned	fills = 0;
  };
  using ReadShards = ZtArray<ReadUsage, ZtArrayHeapID<"Zdf.Store.ReadShards">>;
  ReadShards			m_readUsage;
  DictLimits			m_dictLimits;
  Zi::Path			m_libdir;
  ZuPtr<Codecs>			m_codecs;
  ZdbTblRef<DB::Dict>		m_dictTbl;
  ZdbTblRef<DB::Frame>		m_frameTbl;
  ZdbTblRef<DB::Series>		m_seriesTbl;
  ZdbTblRef<DB::BlkInt>		m_blkIntTbl;
  ZdbTblRef<DB::BlkDecimal>	m_blkDecimalTbl;
  ZdbTblRef<DB::BlkFloat>	m_blkFloatTbl;
  ZdbTblRef<DB::BlkBytes>	m_blkBytesTbl;
  ZdbTblRef<DB::BlkData>	m_blkDataTbl;
  ZmAtomic<uint64_t>		m_generation = 1;
  ZmAtomic<SeriesID>		m_lastSeriesID = 0;
  DFActiveMaps			m_dfActive;
  OpenFn			m_openFn;

  ZmAtomic<unsigned>		m_major = 0; // zero until the first catalog insert commits
  bool				m_majorPending = false; // DB worker
  ZmList<DFTask, ZmListHeapID<"Zdf.Store.MajorWaiters">> m_majorWaiters;
};

template <typename Decoder>
template <typename ...Args>
inline void Series<Decoder>::run(Args &&...args) const
{
  m_store->run(m_shard, ZuFwd<Args>(args)...);
}
template <typename Decoder>
template <typename ...Args>
inline void Series<Decoder>::invoke(Args &&...args) const
{
  m_store->invoke(m_shard, ZuFwd<Args>(args)...);
}
template <typename Decoder>
inline bool Series<Decoder>::invoked() const
{
  return m_store->invoked(m_shard);
}

template <typename Decoder>
inline void Series<Decoder>::extended(Offset end, bool inserted)
{
  // A frame insertion publishes its new extent once all starts have settled.
  if (!m_frameOwner || m_frameOwner->m_editing) return;
  if (inserted) ++m_frameOwner->m_revision;
  m_frameOwner->extend(m_frameOwner->start(m_frameIndex) + end);
}

template <typename Decoder>
inline bool Series<Decoder>::following() const
{
  return m_frameOwner && m_frameOwner->following();
}

template <typename Decoder>
inline ZuUnion<Zcomp::Codec *, ZeException> Series<Decoder>::codec(uint8_t tag) const
{
  return m_store->codec(m_shard, tag);
}
template <typename Decoder>
inline uint64_t Series<Decoder>::generation() const
{
  return m_store->m_generation;
}

template <typename Decoder>
inline bool Series<Decoder>::opened() const
{
  return m_generation && m_generation == generation();
}

template <typename Decoder>
inline void Series<Decoder>::saveFailed(BlkOffset blkOffset)
{
  if (m_writer) m_writer->m_failedBlk = blkOffset;
  saveFailed(error("save block failed", blkOffset));
}

template <typename Decoder>
inline void Series<Decoder>::saveFailed(ZeException event)
{
  ZiLogEvent(event);
  auto db = blkDataTbl()->db();
  db->run([db] { if (db->active()) db->fail(); });
  m_generation = 0;
  if (ZmRef<DataFrame> frame{m_frameOwner}) {
    frame->invalidate();
    failUsers(event);
    frame->failUsers(event);
  } else {
    failUsers(event);
  }
}

template <typename Decoder>
inline bool Series<Decoder>::admitting() const
{
  return opened() && m_store->admitting();
}

template <typename Decoder>
template <typename L>
void Series<Decoder>::openEnd(bool loaded, L fn)
{
  // Zdb delivers a failed scan's terminator only after deactivating on the DB worker.
  m_store->m_db->invoke([self = ZmRef(this), loaded, fn = ZuMv(fn)]() mutable {
    bool ok = loaded && self->m_store->m_db->active();
    self->run([self = ZuMv(self), ok, fn = ZuMv(fn)]() mutable {
      if (!ok || !self->admitting() || !self->dbSeries()) {
	fn(nullptr);
	return;
      }
      fn(ZuMv(self));
    });
  });
}

template <typename Decoder>
ZdbTable<DB::BlkData> *Series<Decoder>::blkDataTbl() const
{
  return m_store->blkDataTbl();
}
template <typename Decoder>
ZdbTable<DB::Series> *Series<Decoder>::seriesTbl() const
{
  return m_store->seriesTbl();
}
template <typename Decoder>
auto Series<Decoder>::blkTbl() const -> ZdbTable<DBBlk> *
{
  if constexpr (ZuIsSame<DBBlk, DB::BlkInt>{})
    return m_store->blkIntTbl();
  else if constexpr (ZuIsSame<DBBlk, DB::BlkDecimal>{})
    return m_store->blkDecimalTbl();
  else if constexpr (ZuIsSame<DBBlk, DB::BlkBytes>{})
    return m_store->blkBytesTbl();
  else
    return m_store->blkFloatTbl();
}

} // namespace Zdf

#endif /* ZdfStore_HH */

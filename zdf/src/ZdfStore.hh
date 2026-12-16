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

#include <zof/Zdb.hh>

#include <zof/ZdfTypes.hh>
#include <zof/ZdfSchema.hh>
#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>
#include <zof/Zdf.hh>

namespace Zdf {

// data store state
ZtEnumNS(ZdfAPI, StoreState, int8_t,
  Uninitialized, Initialized, Opening, Opened, OpenFailed);

using OpenFn = ZmFn<void(bool), ZmFnHeapID<"Zdf.Store.OpenFn">>;

class ZdfAPI Store {
friend class DataFrame;
public:
  Store() { }

  static void dbCf(
    const ZfCf::AnyNode *, ZdbCf &dbCf);	// inject tables into dbCf
  void init(Zdb *);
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

  void open(OpenFn);	// establishes nextSeriesID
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
  void openDF(FrameKey, OpenDFFn);
  void openDF(FrameKey, ZuSemVer minimum, OpenDFFn);
  void openDF(
    FrameKey, ZuSemVer, ZfVSchema *,
    OpenMode::T, OpenEpoch, OpenDFFn);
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
    OpenMode::T, OpenEpoch, OpenDFFn);

  using DFTask = ZmFn<void(), ZmFnHeapID<"Zdf.Store.DFTask">>;
  class DFOpen : public ZmHeap<DFOpen>, public ZmObject {
    friend ZuStringT<"Zdf.Store.DFOpen"> ZmHeapID(DFOpen *);

  public:
    void push(DFTask fn) { m_waiters.push(ZuMv(fn)); }
    DFTask shift() { return m_waiters.shiftVal(); }

  private:
    ZmList<DFTask, ZmListHeapID<"Zdf.Store.DFWaiters">> m_waiters;
  };
  using DFOpenMap = ZmLHashKV<FrameString, ZmRef<DFOpen>,
    ZmLHashLocal<ZmLHashID<[] { return "Zdf.Store.DFOpens"; }>>>;
  using DFActiveMap = ZmLHashKV<FrameString, DataFrame *,
    ZmLHashLocal<ZmLHashID<[] { return "Zdf.Store.DFActive"; }>>>;
  using DFOpenMaps = ZtArray<ZuPtr<DFOpenMap>, ZtArrayHeapID<"Zdf.Store.DFOpenMaps">>;
  using DFActiveMaps =
    ZtArray<ZuPtr<DFActiveMap>, ZtArrayHeapID<"Zdf.Store.DFActiveMaps">>;

  void queueDFOpen(Shard, const FrameString &, DFTask);
  void finishDFOpen(Shard, const FrameString &);
  ZmRef<DataFrame> activeDF(Shard, const FrameString &);
  void publishDF(DataFrame *);
  void retireDF(DataFrame *);
  bool admitting() const { return int(m_state) == StoreState::Opened; }
  void claimMajor(ZmRef<Open>);
  void commitMajor(unsigned major, bool ok);

  static bool reserved(ZuCSpan);

  template <typename Series>
  auto seriesTbl() const {
    if constexpr (Series::Decimal)
      return m_seriesDecimalTbl.ptr();
    else
      return m_seriesFloatTbl.ptr();
  }

  template <typename Series>
  void insertSeries(
    Shard shard, IDString name, ZuTime epoch, OpenSeriesFn<Series> fn)
  {
    using DBSeries = Series::DBSeries;
    auto table = seriesTbl<Series>();
    ZmRef<ZdbRow<DBSeries>> row = new ZdbRow<DBSeries>{table, shard};
    table->insert(ZuMv(row), [
      this, name = ZuMv(name), epoch, fn = ZuMv(fn)
    ](ZdbRow<DBSeries> *row) mutable {
      if (!row) { fn(nullptr); return; }
      new (row->ptr_()) DBSeries{
	.id = m_nextSeriesID++,
	.name = ZuMv(name),
	.epoch = epoch,
	.blkOffset = 0
      };
      if (!admitting() || !row->commit()) { fn(nullptr); return; }
      ZmRef<Series> series = new Series{this, ZmRef<ZdbRow<DBSeries>>{row}};
      series->open(ZuMv(fn));
    });
  }

  template <typename Series, bool Create>
  void openSeries_(
    Shard shard, IDString name, ZuTime epoch, OpenSeriesFn<Series> fn)
  {
    using DBSeries = Series::DBSeries;
    run(shard, [
      this, shard, name = ZuMv(name), epoch, fn = ZuMv(fn)
    ]() mutable {
      if (!admitting()) { fn(nullptr); return; }
      seriesTbl<Series>()->template find<1>(shard, ZuFwdTuple(name), [
	this, shard, name, epoch, fn = ZuMv(fn)
      ](ZdbRowRef<DBSeries> row) mutable {
	if (!admitting()) { fn(nullptr); return; }
	if (row) {
	  ZmRef<Series> series = new Series{this, ZuMv(row)};
	  series->open(ZuMv(fn));
	  return;
	}
	if constexpr (Create) insertSeries<Series>(shard, ZuMv(name), epoch, ZuMv(fn));
	else fn(nullptr);
      });
    });
  }
public:
  template <typename Decoder, bool Create>
  void openSeries(
    Shard shard, IDString name,
    OpenSeriesFn<Series<Decoder>> fn)
  {
    if (reserved(name)) {
      run(shard, [fn = ZuMv(fn)] { fn(nullptr); });
      return;
    }
    openSeries_<Series<Decoder>, Create>(
      shard, ZuMv(name), ZuTime{0}, ZuMv(fn));
  }
  template <bool Create>
  void openTimeSeries(
    Shard shard, IDString name, ZuTime epoch,
    OpenSeriesFn<TimeSeries> fn)
  {
    if (reserved(name)) {
      run(shard, [fn = ZuMv(fn)] { fn(nullptr); });
      return;
    }
    openSeries_<TimeSeries, Create>(
      shard, ZuMv(name), epoch, ZuMv(fn));
  }

  ZdbTable<DB::Frame> *frameTbl() const { return m_frameTbl; }
  ZdbTable<DB::SeriesDecimal> *seriesDecimalTbl() const { return m_seriesDecimalTbl; }
  ZdbTable<DB::SeriesFloat> *seriesFloatTbl() const { return m_seriesFloatTbl; }
  ZdbTable<DB::BlkDecimal> *blkDecimalTbl() const { return m_blkDecimalTbl; }
  ZdbTable<DB::BlkFloat> *blkFloatTbl() const { return m_blkFloatTbl; }
  ZdbTable<DB::BlkData> *blkDataTbl() const { return m_blkDataTbl; }

private:
  void open_0();
  void open_1();
  void open_2();
  void openEnd(DFTask);
  void opened(bool ok);

private:
  Zdb				*m_db = nullptr;
  ZmAtomic<int>	m_state = StoreState::Uninitialized;
  ZdbTblRef<DB::Frame>		m_frameTbl;
  ZdbTblRef<DB::SeriesDecimal>	m_seriesDecimalTbl;
  ZdbTblRef<DB::SeriesFloat>	m_seriesFloatTbl;
  ZdbTblRef<DB::BlkDecimal>	m_blkDecimalTbl;
  ZdbTblRef<DB::BlkFloat>	m_blkFloatTbl;
  ZdbTblRef<DB::BlkData>	m_blkDataTbl;
  ZmAtomic<uint32_t>		m_nextSeriesID = 1;
  DFOpenMaps			m_dfOpens;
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
inline bool Series<Decoder>::active() const
{
  return m_store->active();
}

template <typename Decoder>
ZdbTable<DB::BlkData> *Series<Decoder>::blkDataTbl() const
{
  return m_store->blkDataTbl();
}
template <typename Decoder>
auto Series<Decoder>::seriesTbl() const ->
ZuIf<Decimal, ZdbTable<DB::SeriesDecimal> *, ZdbTable<DB::SeriesFloat> *>
{
  if constexpr (Decimal)
    return m_store->seriesDecimalTbl();
  else
    return m_store->seriesFloatTbl();
}
template <typename Decoder>
auto Series<Decoder>::blkTbl() const ->
ZuIf<Decimal, ZdbTable<DB::BlkDecimal> *, ZdbTable<DB::BlkFloat> *>
{
  if constexpr (Decimal)
    return m_store->blkDecimalTbl();
  else
    return m_store->blkFloatTbl();
}

} // namespace Zdf

#endif /* ZdfStore_HH */

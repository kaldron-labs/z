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

  template <typename O, bool TimeIndex>
  using OpenDFFn = ZmFn<void(ZmRef<DataFrame<O, TimeIndex>>),
    ZmFnHeapID<"Zdf.Store.OpenDFFn">>;
  template <typename Series_>
  using OpenSeriesFn = ZmFn<void(ZmRef<Series_>),
    ZmFnHeapID<"Zdf.Store.OpenSeriesFn">>;

  // On creation, use the earliest effective time-field default.
  template <typename O, bool TimeIndex, bool Create>
  void openDF(Shard shard, IDString name, OpenDFFn<O, TimeIndex> fn) {
    openDF_<O, TimeIndex, Create>(shard, ZuMv(name), {}, ZuMv(fn));
  }

  // A supplied origin applies only when no time field already exists.
  template <typename O, bool TimeIndex, bool Create, ZuIfT<Create, int> = 0>
  void openDF(Shard shard, IDString name, ZuTime epoch, OpenDFFn<O, TimeIndex> fn) {
    openDF_<O, TimeIndex, Create>(shard, ZuMv(name), epoch, ZuMv(fn));
  }

private:
  template <typename Field>
  using IsTime = ZuBool<Field::Code == ZfFieldTC::Time>;

  static IDString seriesName(const IDString &name, ZuCSpan field) {
    IDString result;
    result << name << '/' << field;
    return result;
  }

  template <typename O, bool TimeIndex, bool Create>
  void openDF_(Shard shard, IDString name, ZuTime epoch, OpenDFFn<O, TimeIndex> fn) {
    using W = WrapType<O, TimeIndex>;
    using Fields = Zdf::Fields<W>;
    using TimeFields = ZuTypeGrep<IsTime, Fields>;

    run(shard, [this, shard, name = ZuMv(name), epoch, fn = ZuMv(fn)]() mutable {
      bool valid = true;
      ZuUnroll::all<Fields::N>([&name, &valid](auto I) {
	using Field = ZuType<I, Fields>;
	ZuCSpan id(Field::id());
	if (name.length() + id.length() + 1 <= IDSize_) return;
	ZiLOG(Error, "ZdfStore", ([name, id](auto &s) {
	  s << "Zdf series name \"" << name << '/' << id
	    << "\" too long (>" << IDSize_ << " bytes)";
	}));
	valid = false;
      });
      if (!valid) { fn(nullptr); return; }

      if constexpr (Create && TimeFields::N) {
	queueDFOpen(shard, name,
	  [this, shard, name, epoch, fn = ZuMv(fn)]() mutable {
	    resolveDFEpoch<W, TimeFields>(shard, name, epoch, ZuMv(fn));
	  });
      } else {
	openDFFields<W, Create>(shard, ZuMv(name), epoch, {}, ZuMv(fn));
      }
    });
  }

  template <typename W, typename TimeFields>
  void resolveDFEpoch(
    Shard shard, IDString name, ZuTime epoch, OpenDFFn<typename W::O, W::TimeIndex> fn)
  {
    auto done = [this, shard, name, fn = ZuMv(fn)](auto df) mutable {
      finishDFOpen(shard, name);
      fn(ZuMv(df));
    };
    auto next = [this, shard, name, epoch, done = ZuMv(done)](
      bool ok, ZuTime persisted
    ) mutable {
      if (!ok) { done(nullptr); return; }
      if (*persisted) epoch = persisted;
      if (!*epoch) {
	ZuUnroll::all<TimeFields::N>([&epoch](auto I) {
	  using Field = ZuType<I, TimeFields>;
	  using Deflt = ZuIf<
	    ZuIsConstructible<decltype(Field::deflt()), ZuTime>{}, ZuTime, ZuCSpan>;
	  ZuTime candidate{Deflt{Field::deflt()}};
	  if (!*candidate) candidate = DefltEpoch();
	  if (!*epoch || candidate < epoch) epoch = candidate;
	});
      }
      if (ZuDateTime{epoch}.as_time() != epoch) {
	ZiLOG(Error, "ZdfStore", ([name](auto &s) {
	  s << "Invalid time origin for dataframe " << name;
	}));
	done(nullptr);
	return;
      }
      openDFFields<W, true>(shard, ZuMv(name), epoch, {}, ZuMv(done));
    };
    findDFEpoch<TimeFields>(shard, ZuMv(name), {}, ZuMv(next));
  }

  using DFTask = ZmFn<void(), ZmFnHeapID<"Zdf.Store.DFTask">>;
  class DFOpen : public ZmHeap<DFOpen>, public ZmObject {
    friend ZuStringT<"Zdf.Store.DFOpen"> ZmHeapID(DFOpen *);

  public:
    void push(DFTask fn) { m_waiters.push(ZuMv(fn)); }
    DFTask shift() { return m_waiters.shiftVal(); }

  private:
    ZmList<DFTask, ZmListHeapID<"Zdf.Store.DFWaiters">> m_waiters;
  };
  using DFOpenMap = ZmLHashKV<IDString, ZmRef<DFOpen>,
    ZmLHashID<[] { return "Zdf.Store.DFOpens"; }>>;
  using DFOpenMaps = ZtArray<ZuPtr<DFOpenMap>, ZtArrayHeapID<"Zdf.Store.DFOpenMaps">>;

  // Hold the per-name claim through preflight and creation. An unrelated frame can open.
  template <typename L>
  void queueDFOpen(Shard shard, const IDString &name, L &&start) {
    auto &slot = m_dfOpens[shard];
    if (!slot) slot = new DFOpenMap{ZmHashParams{}.bits(2)};
    if (auto opens = slot->findVal(name)) {
      opens->push(ZuFwd<L>(start));
      return;
    }
    slot->add(name, ZmRef<DFOpen>{new DFOpen});
    start();
  }

  void finishDFOpen(Shard shard, const IDString &name) {
    auto &opens = m_dfOpens[shard];
    if (auto next = opens->findVal(name)->shift())
      run(shard, [next = ZuMv(next)] { next(); });
    else
      opens->del(name);
  }

  // Inspect metadata before opening or creating any series.
  template <typename Fields, unsigned I = 0, typename L>
  void findDFEpoch(Shard shard, IDString name, ZuTime epoch, L next) {
    if constexpr (I == Fields::N) {
      next(true, epoch);
    } else {
      using Field = ZuType<I, Fields>;
      auto key = seriesName(name, Field::id());
      m_seriesFixedTbl->template find<1>(shard, ZuMvTuple(key), [
	this, shard, name = ZuMv(name), epoch, next = ZuMv(next)
      ](ZdbRowRef<DB::SeriesFixed> row) mutable {
	if (row) {
	  ZuTime found = row->data().epoch.as_time();
	  if (!*found || (*epoch && found != epoch)) {
	    ZiLOG(Error, "ZdfStore", ([name, field = ZeString(Field::id())](auto &s) {
	      s << "Time origin mismatch in dataframe " << name << ", field " << field;
	    }));
	    next(false, {});
	    return;
	  }
	  epoch = found;
	}
	findDFEpoch<Fields, I + 1>(shard, ZuMv(name), epoch, ZuMv(next));
      });
    }
  }

  template <typename W, bool Create, unsigned I = 0>
  void openDFFields(
    Shard shard, IDString name, ZuTime epoch, SeriesRefs<W> seriesRefs,
    OpenDFFn<typename W::O, W::TimeIndex> fn)
  {
    if constexpr (I == SeriesRefs<W>::N) {
      using DF = DataFrame<typename W::O, W::TimeIndex>;
      fn(ZmRef<DF>{new DF{this, shard, ZuMv(name), ZuMv(seriesRefs)}});
    } else {
      using Field = ZuType<I, Fields<W>>;
      auto key = seriesName(name, Field::id());
      auto next = [
	this, shard, name = ZuMv(name), epoch, seriesRefs = ZuMv(seriesRefs), fn = ZuMv(fn)
      ](FieldSeriesRef<Field> series) mutable {
	if (!series) { fn(nullptr); return; }
	seriesRefs.template p<I>() = ZuMv(series);
	openDFFields<W, Create, I + 1>(shard, ZuMv(name), epoch, ZuMv(seriesRefs), ZuMv(fn));
      };
      if constexpr (IsTime<Field>{})
	openTimeSeries<Create>(shard, ZuMv(key), epoch, ZuMv(next));
      else
	openSeries<FieldDecoder<Field>, Create>(shard, ZuMv(key), ZuMv(next));
    }
  }

  // open series
  template <typename Series_, bool Create>
  void openSeries_(
    Shard shard, IDString name,
    ZuTime epoch,
    OpenSeriesFn<Series_> fn)
  {
    using Series = Series_;
    using DBSeries = Series::DBSeries;
    enum { Fixed = Series::Fixed };

    static auto seriesTbl = [](const Store *this_) {
      if constexpr (Fixed)
	return this_->m_seriesFixedTbl;
      else
	return this_->m_seriesFloatTbl;
    };

    run(shard, [
      this, shard, name = ZuMv(name), epoch, fn = ZuMv(fn)
    ]() mutable {
      auto findFn = [
	this, shard, name, epoch, fn = ZuMv(fn)
      ](ZdbRowRef<DBSeries> dbSeries) mutable {
	if (dbSeries) {
	  ZmRef<Series> series = new Series{this, ZuMv(dbSeries)};
	  series->open(ZuMv(fn));
	  return;
	}
	if (!Create) { fn(nullptr); return; }
	dbSeries = new ZdbRow<DBSeries>{seriesTbl(this), shard};
	new (dbSeries->ptr_()) DBSeries{
	  .id = m_nextSeriesID++,
	  .name = ZuMv(name),
	  .epoch = epoch,
	  .blkOffset = 0
	};
	auto insertFn = [
	  this, fn = ZuMv(fn)
	](ZdbRowRef<DBSeries> dbSeries) mutable {
	  if (!dbSeries) { fn(nullptr); return; }
	  dbSeries->commit();
	  ZmRef<Series> series = new Series{this, ZuMv(dbSeries)};
	  series->open(ZuMv(fn));
	};
	seriesTbl(this)->insert(dbSeries, ZuMv(insertFn));
      };
      seriesTbl(this)->template find<1>(shard, ZuMvTuple(name), ZuMv(findFn));
    });
  }
public:
  template <typename Decoder, bool Create>
  void openSeries(
    Shard shard, IDString name,
    OpenSeriesFn<Series<Decoder>> fn)
  {
    openSeries_<Series<Decoder>, Create>(
      shard, ZuMv(name), ZuTime{0}, ZuMv(fn));
  }
  template <bool Create>
  void openTimeSeries(
    Shard shard, IDString name, ZuTime epoch,
    OpenSeriesFn<TimeSeries> fn)
  {
    openSeries_<TimeSeries, Create>(
      shard, ZuMv(name), epoch, ZuMv(fn));
  }

  ZdbTable<DB::SeriesFixed> *seriesFixedTbl() const { return m_seriesFixedTbl; }
  ZdbTable<DB::SeriesFloat> *seriesFloatTbl() const { return m_seriesFloatTbl; }
  ZdbTable<DB::BlkFixed> *blkFixedTbl() const { return m_blkFixedTbl; }
  ZdbTable<DB::BlkFloat> *blkFloatTbl() const { return m_blkFloatTbl; }
  ZdbTable<DB::BlkData> *blkDataTbl() const { return m_blkDataTbl; }

private:
  void open_0();
  void open_1();
  void opened(bool ok);

private:
  Zdb				*m_db = nullptr;
  StoreState::T			m_state = StoreState::Uninitialized;
  ZdbTblRef<DB::SeriesFixed>	m_seriesFixedTbl;
  ZdbTblRef<DB::SeriesFloat>	m_seriesFloatTbl;
  ZdbTblRef<DB::BlkFixed>	m_blkFixedTbl;
  ZdbTblRef<DB::BlkFloat>	m_blkFloatTbl;
  ZdbTblRef<DB::BlkData>	m_blkDataTbl;
  ZmAtomic<uint32_t>		m_nextSeriesID = 1;
  DFOpenMaps			m_dfOpens;
  OpenFn			m_openFn;
};

template <typename O, bool TimeIndex>
template <typename ...Args>
inline void DataFrame<O, TimeIndex>::run(Args &&...args) const
{
  m_store->run(m_shard, ZuFwd<Args>(args)...);
}
template <typename O, bool TimeIndex>
template <typename ...Args>
inline void DataFrame<O, TimeIndex>::invoke(Args &&...args) const
{
  m_store->invoke(m_shard, ZuFwd<Args>(args)...);
}
template <typename O, bool TimeIndex>
inline bool DataFrame<O, TimeIndex>::invoked() const
{
  return m_store->invoked(m_shard);
}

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
ZdbTable<DB::BlkData> *Series<Decoder>::blkDataTbl() const
{
  return m_store->blkDataTbl();
}
template <typename Decoder>
auto Series<Decoder>::seriesTbl() const ->
ZuIf<Fixed, ZdbTable<DB::SeriesFixed> *, ZdbTable<DB::SeriesFloat> *>
{
  if constexpr (Fixed)
    return m_store->seriesFixedTbl();
  else
    return m_store->seriesFloatTbl();
}
template <typename Decoder>
auto Series<Decoder>::blkTbl() const ->
ZuIf<Fixed, ZdbTable<DB::BlkFixed> *, ZdbTable<DB::BlkFloat> *>
{
  if constexpr (Fixed)
    return m_store->blkFixedTbl();
  else
    return m_store->blkFloatTbl();
}

} // namespace Zdf

#endif /* ZdfStore_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfRead_HH
#define ZdfRead_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZuDecimal.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>
#include <zof/ZtArray.hh>
#include <zof/ZfArray.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfString.hh>

namespace Zdf {

class DataFrame;
class FollowCtrl;
class Store;

template <typename T>
bool readInteger(int128_t value, T &integer)
{
  if (ZuNull(value)) integer = ZuCmp<T>::null();
  else {
    if constexpr (ZuIsSame<T, uint128_t>{}) {
      if (value < 0) return false;
    } else if (value < int128_t(ZuCmp<T>::minimum()) ||
               value > int128_t(ZuCmp<T>::maximum()))
      return false;
    integer = T(value);
  }
  return true;
}

using SeriesValue = ZuUnion<ZuDecimal, double, int128_t, ZuCSpan, ZuBSpan>;
using SeriesBuffer = ZuUnion<
  ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>,
  ZuSpan<ZuCSpan>, ZuSpan<ZuBSpan>>;
using ReadSeries = ZuTuple<SeriesIndex, SeriesBuffer>;
using DFReadFn = ZmFn<
  void(const DFReaderContext &), ZmFnHeapID<"Zdf.Frame.ReadFn">>;
using ReadDoneFn = Reader<DecimalDecoder>::ReadDoneFn;

// Bind physical access once. Cursors can then change blocks or restart
// without dispatching on the series or destination representation.
struct ReadSource {
  struct State {
    Offset		  head;
    Offset		  count;
    bool		  editing;
  };
  using Inspect = State (*)(const void *, ReadJoin *);

  const void		*series;
  Inspect		inspect;

  State state(ReadJoin *join = nullptr) const { return inspect(series, join); }
  Offset retained(Offset start) const {
    auto n = state().head;
    return n ? start + n : 0;
  }
  Offset end(Offset start) const {
    auto n = state().count;
    return n < MaxOffset - start ? start + n : MaxOffset;
  }
};

struct ReadLookup : public ReadSource {
  using Done = ZmFn<void(Offset, LocateResult), ZmFnHeapID<"Zdf.Frame.LocateFn">>;
  using Search = void (*)(const void *, Offset, Offset, Offset, SeriesValue, Done);

  Search	search;
};

struct ReadColumn : public ReadSource {
  using Fill = void (*)(ReadJoin &, unsigned);
  using Store = void (*)(void *, Offset, const SeriesValue &);
  using Publish = void (*)(ZfVArray &, Offset);

  SeriesIndex		index;
  unsigned		primary;
  unsigned		slot = NoSeries;
  void			*data;
  Offset		capacity;
  Fill			fill = nullptr;
  Store			store = nullptr;
  Publish		publish = nullptr;
  ZmRef<ZfVArray>	column;
};
using ReadColumns = ZtArray<ReadColumn, ZtArrayHeapID<"Zdf.Read.Columns">>;

// One frame and one batch with fixed columns and storage. Use and release on
// the frame shard, with one read at a time. Borrow span values in the callback.
class ZdfAPI BoundRead : public ZmHeap<BoundRead>, public ZmObject {
friend inline ZuStringT<"Zdf.Read.Bound"> ZmHeapID(BoundRead *);
friend DataFrame;
friend struct ReadJoin;

  BoundRead(const DataFrame *, Store *, Offset end, ZmRef<ZfVBatch>, uint64_t charge);

public:
  ~BoundRead();
  void read(Offset first, DFReadFn);

private:
  bool bind();
  ZuSpan<const ReadColumn> columns() const { return m_columns; }
  unsigned runs() const { return m_runs; }

  ZmRef<const DataFrame>	m_frame;
  Store				*m_store;
  uint64_t			m_charge;
  Offset			m_end;
  ZmRef<ZfVBatch>		m_output;
  ReadColumns			m_columns;
  unsigned			m_runs = 0;
};

class DeliveryRuns {
public:
  void init(unsigned n) { m_runs.length(n); }
  DeliveryPins &operator [](unsigned i) { return m_runs[i]; }
  void clear() { for (auto &run : m_runs) run.clear(); }
  bool valid() const {
    for (const auto &run : m_runs) if (!run.valid()) return false;
    return true;
  }

private:
  ZtArray<DeliveryPins, ZtArrayHeapID<"Zdf.Read.DeliveryRuns">> m_runs;
};

// Retains cursors for historical reads. Tuple readers also need scratch buffers.
class ReadBatch {
friend class FollowCtrl;
  template <typename T>
  using Values = ZtArray<T, ZtArrayHeapID<"Zdf.ReadBatch">>;
  using Cursor = ZuUnion<void,
    ZmRef<Reader<DecimalDecoder>>,
    ZmRef<Reader<DeltaDecoder<DecimalDecoder>>>,
    ZmRef<Reader<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
    ZmRef<Reader<FloatDecoder>>,
    ZmRef<Reader<IntDecoder>>,
    ZmRef<Reader<DeltaDecoder<IntDecoder>>>,
    ZmRef<Reader<DeltaDecoder<DeltaDecoder<IntDecoder>>>>,
    ZmRef<SymSeries::Reader>,
    ZmRef<StrSeries::Reader>, ZmRef<ByteSeries::Reader>, ZmRef<TimeSeries::Reader>>;

public:
  enum { Size = 32 };

  ~ReadBatch() { null(); }

  template <typename ValueType>
  void init(ZuSpan<ReadSeries> selection, ValueType &&valueType) {
    initCursors(selection.length());
    uint64_t counts[SeriesValue::N]{};
    for (const auto &entry : selection) ++counts[valueType(entry.p<0>())];
    ZuUnroll::all<ZuMkSeq<SeriesValue::N>>([this, &counts](auto i) {
      if (counts[i]) m_values.p<i>().length(counts[i] * Size);
    });
    uint64_t offsets[SeriesValue::N]{};
    for (auto &entry : selection)
      ZuSwitch::dispatch<SeriesValue::N>(valueType(entry.p<0>()), [
	this, &entry, &offsets
      ](auto i) {
	using Span = SeriesBuffer::Type<i>;
	entry.p<1>() = Span{m_values.p<i>().data() + offsets[i], Size};
	offsets[i] += Size;
      });
  }

  static SeriesValue value(
    const ReadSeries &info, unsigned pos, ZuSpan<const SeriesValue> live)
  {
    if (live) return live[info.p<0>()];
    return info.p<1>().cdispatch([pos](auto, auto span) -> SeriesValue {
      return span[pos];
    });
  }

  static void resize(ZuSpan<ReadSeries> selection, unsigned length) {
    for (auto &entry : selection)
      entry.p<1>().dispatch([length](auto, auto &span) {
	span = ZuDecay<decltype(span)>{span.data(), length};
      });
  }

  template <typename Reader>
  ZmRef<Reader> *cursor(unsigned i) {
    auto &entry = m_cursors[i];
    if (!entry.template is<ZmRef<Reader>>()) entry = ZmRef<Reader>{};
    return &entry.template p<ZmRef<Reader>>();
  }

  void release() {
    for (auto &entry : m_cursors) {
      if (entry.type()) entry.cdispatch([](auto i, const auto &reader) {
	if constexpr (i != 0) if (reader && !reader->stopped()) reader->stop();
      });
      entry = {};
    }
  }

  void null() {
    release();
    m_cursors.null();
    m_values.all([](auto &values) { values.null(); });
  }

private:
  void initCursors(unsigned n) { m_cursors.length(n); }

  using Buffers = ZuTuple<
    Values<ZuDecimal>, Values<double>, Values<int128_t>,
    Values<ZuCSpan>, Values<ZuBSpan>>;
  Buffers		m_values;
  Values<Cursor>	m_cursors;
};

using TupleFn = ZmFn<
  void(FollowCtrl &, Offset, const ZfVTuple &), ZmFnHeapID<"Zdf.TupleFn">>;

using BatchFn = ZmFn<void(FollowCtrl &, ReadRange), ZmFnHeapID<"Zdf.BatchFn">>;

// Control operations and callbacks execute on the dataframe's shard.
class ZdfAPI FollowCtrl : public ZmHeap<FollowCtrl>, public ZmPolymorph {
friend DataFrame;
friend struct ReadJoin;
friend inline ZuStringT<"Zdf.Follower"> ZmHeapID(FollowCtrl *);

  using Selection = ZtArray<ReadSeries, ZtArrayHeapID<"Zdf.Follow.Selection">>;
  struct Gap { Offset first, end; };
  using Gaps = ZmList<Gap, ZmListHeapID<"Zdf.Follow.Gaps">>;

  using DeliverFn = ZmFn<
    void(FollowCtrl &, Offset, unsigned, ZuSpan<const SeriesValue>),
    ZmFnHeapID<"Zdf.DeliverFn">>;
  static DeliverFn project(DataFrame *, ZuSpan<const SeriesIndex>, TupleFn);

  FollowCtrl(DataFrame *, ZuSpan<const SeriesIndex>, DeliverFn);
  FollowCtrl(DataFrame *, ZuSpan<const ReadSeries>, BatchFn);

public:
  ~FollowCtrl() override;
  const DFReaderContext &context() const { return m_context; }
  Offset offset() const { return m_context.next; }
  bool stopped() const { return m_stopped; }
  bool paused() const { return m_paused; }
  void pause();
  void resume();
  void seek(Offset);
  Offset stop(StopFn = {});
  void notify();

private:
  bool reserve(uint64_t bytes);
  void start();
  void detach();
  void settle();
  void fail(ZeException);
  void pump();
  Offset liveEnd() const;
  void dropGap();
  void locate();
  void located(Offset, LocateResult);
  void load(Offset, Offset);
  void loaded(const DFReaderContext &);
  void onTuple(Offset, ZuSpan<const SeriesValue>, ZuSpan<const DirectSlot>);
  void deliver(Offset, unsigned, ZuSpan<const SeriesValue> = {});
  void append(Offset, ZuSpan<const SeriesValue>, ZuSpan<const DirectSlot>);
  void discard();
  void caughtUp();

  ZmRef<DataFrame>	m_frame;
  FollowCtrl		*m_prev = nullptr;
  FollowCtrl		*m_nextReader = nullptr;
  Selection		m_selection;
  ReadBatch		m_buffers;
  ReadColumns		m_columns;
  ReadLookup		m_lookup{};
  ReadSource		m_last{};
  unsigned		m_runs = 0;
  DeliveryRuns		m_pins;
  DeliverFn		m_deliver;
  BatchFn		m_batch;
  CaughtUpFn		m_caughtUpFn;
  ErrorFn		m_error;
  StopFn		m_stopFn;
  SeriesValue		m_key;
  DFReaderContext	m_context;
  Gaps			m_gaps;
  uint64_t		m_charge = 0;
  Offset		m_shift = 0;
  bool			m_live = false;
  bool			m_liveBatch = false;
  Offset		m_capacity = ReadBatch::Size;
  Offset		m_replayEnd = 0;
  Offset		m_searchEnd = MaxOffset;
  Offset		m_base = 0;
  Offset		m_buffered = 0;
  Offset		m_limit = 0;
  SeriesIndex		m_index = NoSeries;
  bool			m_impossible = false;
  bool			m_valid = false;
  bool			m_started = false;
  bool			m_matched = false;
  bool			m_linked = false;
  bool			m_stopped = false;
  bool			m_paused = false;
  bool			m_pending = false;
  bool			m_caughtUp = false;
  bool			m_pumping = false;
  bool			m_delivering = false;
  bool			m_notified = false;
  bool			m_flushPosted = false;
  bool			m_repositioned = false;
};

} // namespace Zdf

#endif /* ZdfRead_HH */

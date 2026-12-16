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
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>
#include <zof/ZtArray.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfString.hh>

namespace Zdf {

class DataFrame;
class FollowCtrl;
class RowBinding;

using ColumnValue = ZuUnion<ZuDecimal, double, int128_t, ZuCSpan>;
using ColumnBuffer = ZuUnion<
  ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>, ZuSpan<ZuCSpan>>;
using ReadColumn = ZuTuple<SeriesIndex, ColumnBuffer>;
using ReadDoneFn = Reader<DecimalDecoder>::ReadDoneFn;

// Owns the selected column storage for successive historical reads.
class ReadBatch {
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
    ZmRef<StringSeries::Reader>>;

public:
  enum { Size = 32 };

  ~ReadBatch() { null(); }

  template <typename ValueType>
  void init(ZuSpan<ReadColumn> selection, ValueType &&valueType) {
    m_cursors.length(selection.length());
    uint64_t counts[ColumnValue::N]{};
    for (const auto &entry : selection) ++counts[valueType(entry.p<0>())];
    ZuUnroll::all<ZuMkSeq<ColumnValue::N>>([this, &counts](auto i) {
      if (counts[i]) m_values.p<i>().length(counts[i] * Size);
    });
    uint64_t offsets[ColumnValue::N]{};
    for (auto &entry : selection)
      ZuSwitch::dispatch<ColumnValue::N>(valueType(entry.p<0>()), [
	this, &entry, &offsets
      ](auto i) {
	using Span = ColumnBuffer::Type<i>;
	entry.p<1>() = Span{m_values.p<i>().data() + offsets[i], Size};
	offsets[i] += Size;
      });
  }

  static void resize(ZuSpan<ReadColumn> selection, unsigned length) {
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
  using Buffers = ZuTuple<
    Values<ZuDecimal>, Values<double>, Values<int128_t>, Values<ZuCSpan>>;
  Buffers		m_values;
  Values<Cursor>	m_cursors;
};

// The view borrows the selected values for the duration of the callback.
class RowView {
friend FollowCtrl;
friend class RowBinding;

  RowView(ZuSpan<const ReadColumn> columns, unsigned row) :
    m_columns{columns}, m_row{row} { }
  RowView(ZuSpan<const ReadColumn> columns, ZuSpan<const ColumnValue> live) :
    m_columns{columns}, m_live{live} { }

public:
  unsigned size() const { return m_columns.length(); }
  // Matches the discriminants of ColumnValue and ColumnBuffer.
  unsigned type(unsigned i) const { return m_columns[i].p<1>().type(); }
  ZuDecimal decimal(unsigned i) const { return get<ZuDecimal>(i); }
  double floating(unsigned i) const { return get<double>(i); }
  int128_t integer(unsigned i) const { return get<int128_t>(i); }
  ZuCSpan string(unsigned i) const { return get<ZuCSpan>(i); }
  ColumnValue value(unsigned i) const {
    const auto &entry = m_columns[i];
    if (m_live) return m_live[entry.p<0>()];
    return entry.p<1>().cdispatch([row = m_row](auto, auto span) -> ColumnValue {
      return span[row];
    });
  }

private:
  template <typename T> T get(unsigned i) const {
    const auto &entry = m_columns[i];
    return m_live ? m_live[entry.p<0>()].p<T>() : entry.p<1>().p<ZuSpan<T>>()[m_row];
  }

  ZuSpan<const ReadColumn>	m_columns;
  ZuSpan<const ColumnValue>	m_live;
  unsigned			m_row = 0;
};

using RowFn = ZmFn<void(FollowCtrl &, Offset, RowView), ZmFnHeapID<"Zdf.RowFn">>;

// Control operations and callbacks execute on the dataframe's shard.
class ZdfAPI FollowCtrl : public ZmHeap<FollowCtrl>, public ZmPolymorph {
friend DataFrame;
friend class RowBinding;
friend inline ZuStringT<"Zdf.Follower"> ZmHeapID(FollowCtrl *);

  using Selection = ZtArray<ReadColumn, ZtArrayHeapID<"Zdf.Follow.Selection">>;

  FollowCtrl(
    DataFrame *, Offset, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn, ErrorFn,
    SeriesIndex index = SeriesIndex(-1), ColumnValue key = {}, bool impossible = false);

public:
  ~FollowCtrl() override;
  Offset offset() const { return m_next; }
  bool stopped() const { return m_stopped; }
  bool paused() const { return m_paused; }
  void pause();
  void resume();
  void seek(Offset);
  Offset stop(StopFn = {});
  void notify();

private:
  void start();
  void detach();
  void settle();
  void fail(ZeException);
  void pump();
  Offset end() const;
  void locate();
  void located(Offset, LookupResult);
  void load(Offset, Offset);
  void loaded(ReadResult);
  void onRow(Offset, ZuSpan<const ColumnValue>);
  void deliver(Offset, RowView);
  void caughtUp();

  ZmRef<DataFrame>	m_frame;
  FollowCtrl		*m_prev = nullptr;
  FollowCtrl		*m_nextReader = nullptr;
  Selection		m_selection;
  ReadBatch		m_buffers;
  RowFn			m_row;
  CaughtUpFn		m_caughtUpFn;
  ErrorFn		m_error;
  StopFn		m_stopFn;
  ColumnValue		m_key;
  Offset		m_next;
  Offset		m_replayEnd = 0;
  Offset		m_searchEnd = MaxOffset;
  Offset		m_base = 0;
  Offset		m_buffered = 0;
  Offset		m_limit = 0;
  SeriesIndex		m_index;
  bool			m_impossible;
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
  bool			m_repositioned = false;
};

} // namespace Zdf

#endif /* ZdfRead_HH */

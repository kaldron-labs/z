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
#include <zof/ZuTuple.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>
#include <zof/ZtArray.hh>
#include <zof/ZdfSeries.hh>

namespace Zdf {

class DataFrame;
class FollowCtrl;
class RowBinding;

using ColumnValue = ZuUnion<ZuDecimal, double>;
using ColumnBuffer = ZuUnion<ZuSpan<ZuDecimal>, ZuSpan<double>>;
using ReadColumn = ZuTuple<SeriesIndex, ColumnBuffer>;
using ReadDoneFn = Reader<Decoder>::ReadDoneFn;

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
  ZuDecimal decimal(unsigned i) const {
    return m_live ? m_live[m_columns[i].p<0>()].p<0>() :
      m_columns[i].p<1>().p<0>()[m_row];
  }
  double floating(unsigned i) const {
    return m_live ? m_live[m_columns[i].p<0>()].p<1>() :
      m_columns[i].p<1>().p<1>()[m_row];
  }
  ColumnValue value(unsigned i) const {
    if (type(i)) return floating(i);
    return decimal(i);
  }

private:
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

  enum { Batch = 32 };
  struct DecimalBuffer { ZuDecimal values[Batch]; };
  struct FloatBuffer { double values[Batch]; };
  using Buffer = ZuUnion<void, DecimalBuffer, FloatBuffer>;
  using Buffers = ZtArray<Buffer, ZtArrayHeapID<"Zdf.Follow.Buffer">>;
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
  Buffers		m_buffers;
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

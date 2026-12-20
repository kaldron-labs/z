//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfDBRead_HH
#define ZdfDBRead_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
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
#include <zof/ZdfTable.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZdfDBColumn.hh>
#include <zof/ZdfDBString.hh>

namespace ZdfDB {

using namespace Zdf;

class Table;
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

using ColValue = ZuUnion<ZuDecimal, double, int128_t, ZuCSpan, ZuBSpan>;
using ColBuffer = ZuUnion<
  ZuSpan<ZuDecimal>, ZuSpan<double>, ZuSpan<int128_t>,
  ZuSpan<ZuCSpan>, ZuSpan<ZuBSpan>>;
using ReadCol = ZuTuple<ColIndex, ColBuffer>;
using TblReadFn = ZmFn<
  void(const TblReaderContext &), ZmFnHeapID<"ZdfDB.Table.ReadFn">>;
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
  using Done = ZmFn<void(Offset, LocateResult), ZmFnHeapID<"ZdfDB.Table.LocateFn">>;
  using Search = void (*)(const void *, Offset, Offset, Offset, ColValue, Done);

  Search	search;
};

struct ReadColumn : public ReadSource {
  using Fill = void (*)(ReadJoin &, unsigned);
  using Store = void (*)(void *, Offset, const ColValue &);
  using Publish = void (*)(Zdf::VColumn &, Offset);

  ColIndex		index;
  unsigned		primary;
  unsigned		slot = NoCol;
  void			*data;
  Offset		capacity;
  Fill			fill = nullptr;
  Store			store = nullptr;
  Publish		publish = nullptr;
  ZmRef<Zdf::VColumn>	column;
};
using ReadColumns = ZtArray<ReadColumn, ZtArrayHeapID<"ZdfDB.Read.Columns">>;

// One frame and one batch with fixed columns and storage. Use and release on
// the frame shard, with one read at a time. Borrow span values in the callback.
class ZdfDBAPI BoundRead : public ZmHeap<BoundRead>, public ZmObject {
friend inline ZuStringT<"ZdfDB.Read.Bound"> ZmHeapID(BoundRead *);
friend Table;
friend struct ReadJoin;

  BoundRead(const Table *, Store *, Offset end, ZmRef<Zdf::Table>, uint64_t charge);

public:
  ~BoundRead();
  void read(Offset first, TblReadFn);

private:
  bool bind();
  ZuSpan<const ReadColumn> columns() const { return m_columns; }
  unsigned runs() const { return m_runs; }

  ZmRef<const Table>	m_table;
  Store				*m_store;
  uint64_t			m_charge;
  Offset			m_end;
  ZmRef<Zdf::Table>		m_output;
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
  ZtArray<DeliveryPins, ZtArrayHeapID<"ZdfDB.Read.DeliveryRuns">> m_runs;
};

// Retains cursors for historical reads. Tuple readers also need scratch buffers.
class ReadBatch {
friend class FollowCtrl;
  template <typename T>
  using Values = ZtArray<T, ZtArrayHeapID<"ZdfDB.ReadBatch">>;
  using Cursor = ZuUnion<void,
    ZmRef<Reader<DecimalDecoder>>,
    ZmRef<Reader<DeltaDecoder<DecimalDecoder>>>,
    ZmRef<Reader<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
    ZmRef<Reader<FloatDecoder>>,
    ZmRef<Reader<IntDecoder>>,
    ZmRef<Reader<DeltaDecoder<IntDecoder>>>,
    ZmRef<Reader<DeltaDecoder<DeltaDecoder<IntDecoder>>>>,
    ZmRef<SymColumn::Reader>,
    ZmRef<StrColumn::Reader>, ZmRef<ByteColumn::Reader>, ZmRef<TimeColumn::Reader>>;

public:
  enum { Size = ReadBatchSize };

  ~ReadBatch() { null(); }

  template <typename ValueType>
  void init(ZuSpan<ReadCol> selection, ValueType &&valueType) {
    initCursors(selection.length());
    uint64_t counts[ColValue::N]{};
    for (const auto &entry : selection) ++counts[valueType(entry.p<0>())];
    ZuUnroll::all<ZuMkSeq<ColValue::N>>([this, &counts](auto i) {
      if (counts[i]) m_values.p<i>().length(counts[i] * Size);
    });
    uint64_t offsets[ColValue::N]{};
    for (auto &entry : selection)
      ZuSwitch::dispatch<ColValue::N>(valueType(entry.p<0>()), [
	this, &entry, &offsets
      ](auto i) {
	using Span = ColBuffer::Type<i>;
	entry.p<1>() = Span{m_values.p<i>().data() + offsets[i], Size};
	offsets[i] += Size;
      });
  }

  static ColValue value(
    const ReadCol &info, unsigned pos, ZuSpan<const ColValue> live)
  {
    if (live) return live[info.p<0>()];
    return info.p<1>().cdispatch([pos](auto, auto span) -> ColValue {
      return span[pos];
    });
  }

  static void resize(ZuSpan<ReadCol> selection, unsigned length) {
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

using RowFn = ZmFn<
  void(FollowCtrl &, Offset, const ZfVTuple &), ZmFnHeapID<"ZdfDB.RowFn">>;

using BatchFn = ZmFn<void(FollowCtrl &, ReadRange), ZmFnHeapID<"ZdfDB.BatchFn">>;

// Control operations and callbacks execute on the dataframe's shard.
class ZdfDBAPI FollowCtrl : public ZmHeap<FollowCtrl>, public ZmPolymorph {
friend Table;
friend struct ReadJoin;
friend inline ZuStringT<"ZdfDB.Follower"> ZmHeapID(FollowCtrl *);

  using Selection = ZtArray<ReadCol, ZtArrayHeapID<"ZdfDB.Follow.Selection">>;
  struct Gap { Offset first, end; };
  using Gaps = ZmList<Gap, ZmListHeapID<"ZdfDB.Follow.Gaps">>;

  using DeliverFn = ZmFn<
    void(FollowCtrl &, Offset, unsigned, ZuSpan<const ColValue>),
    ZmFnHeapID<"ZdfDB.DeliverFn">>;
  static DeliverFn project(Table *, ZuSpan<const ColIndex>, RowFn);

  FollowCtrl(Table *, ZuSpan<const ColIndex>, DeliverFn);
  FollowCtrl(Table *, ZuSpan<const ReadCol>, BatchFn);

public:
  ~FollowCtrl() override;
  const TblReaderContext &context() const { return m_context; }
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
  void loaded(const TblReaderContext &);
  void onRow(Offset, ZuSpan<const ColValue>, ZuSpan<const DirectSlot>);
  void deliver(Offset, unsigned, ZuSpan<const ColValue> = {});
  void append(Offset, ZuSpan<const ColValue>, ZuSpan<const DirectSlot>);
  void discard();
  void caughtUp();

  ZmRef<Table>	m_table;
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
  ColValue		m_key;
  TblReaderContext	m_context;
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
  ColIndex		m_index = NoCol;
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

} // namespace ZdfDB

#endif /* ZdfDBRead_HH */

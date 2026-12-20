//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Runtime dataframes and tuple I/O

#ifndef ZdfDBTable_HH
#define ZdfDBTable_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <zof/ZuSemVer.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuUnroll.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtScratch.hh>

#include <zof/ZdfTable.hh>
#include <zof/ZfTuple.hh>

#include <zof/ZdfDBRead.hh>
#include <zof/ZdfDBColumn.hh>
#include <zof/ZdfDBString.hh>

namespace ZdfDB {

using namespace Zdf;

ZtEnumNS(ZdfDBAPI, Compression, uint8_t, Raw, Lz4, Snappy, Zstd);

class Table;
using OpenTblFn = ZmFn<void(ZmRef<Table>), ZmFnHeapID<"ZdfDB.Store.OpenTblFn">>;
class Store;
class TblWriter;
template <typename> class TableWriter;

class ZdfDBAPI Table : public ZmHeap<Table>, public ZmObject {
friend inline ZuStringT<"ZdfDB.Table"> ZmHeapID(Table *);
friend class Store;
friend class TblWriter;
friend class FollowCtrl;
friend struct ReadJoin;
template <typename> friend class Column;

public:
  struct Codec {
    using T = ColType::T;
    enum {
      Plain = ColType::Decimal, Delta = ColType::DecimalDelta,
      Delta2 = ColType::DecimalDelta2, Float = ColType::Float, Time = ColType::Time,
      Int = ColType::Int, IntDelta = ColType::IntDelta, IntDelta2 = ColType::IntDelta2,
      Sym = ColType::Sym, Str = ColType::Str, Bytes = ColType::Bytes
    };
  };

  using ColRef = ZuUnion<
    ZmRef<Column<DecimalDecoder>>,
    ZmRef<Column<DeltaDecoder<DecimalDecoder>>>,
    ZmRef<Column<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
    ZmRef<Column<FloatDecoder>>,
    ZmRef<TimeColumn>,
    ZmRef<Column<IntDecoder>>,
    ZmRef<Column<DeltaDecoder<IntDecoder>>>,
    ZmRef<Column<DeltaDecoder<DeltaDecoder<IntDecoder>>>>,
    ZmRef<SymColumn>, ZmRef<StrColumn>, ZmRef<ByteColumn>>;

  struct ColInfo {
    const ZfVField	*field = nullptr;
    unsigned		slot = 0;
    Codec::T		codec = Codec::Plain;
    bool		primary = false;
    ColRef		column;
    Offset		start = 0;

    bool indexed() const {
      return (field->props | field->type->props) & ZfVFieldProp::Index();
    }
    unsigned valueType() const;
    Offset end() const;
    Offset retained() const;
    Offset inserted() const;
    bool editing() const;
  };

  using ColList = ZtArray<ColInfo, ZtArrayHeapID<"ZdfDB.ColList">>;

  static Event describe(const ZfVSchema *, ColList &);

  ~Table();
#ifdef ZmObject_DEBUG
  bool deref(const void *referrer = nullptr) const;
#else
  bool deref() const;
#endif
  using TaskFn = ZmFn<void(), ZmFnHeapID<"ZdfDB.Table.Task">>;
  void run(TaskFn) const;
  void invoke(TaskFn) const;
  bool invoked() const;
  bool opened() const;
  Event reopenError() const;

  const TableKey &key() const { return m_key; }
  const ZfVTuple *constants() const { return m_constants; }
  const ZfVField *idField() const { return m_idField; }
  Shard shard() const { return m_shard; }
  ZuSemVer version() const { return m_version; }
  ZuDateTime epoch() const { return m_epoch; }
  ZfFactory *factory() { return &m_factory; }
  const ZfVSchema *schema() const { return &m_factory; }
  const ColList &columns() const { return m_series; }
  // The longest logical series determines the extent of every projection.
  Offset count() const {
    ZmAssert(invoked());
    return opened() ? m_count : MaxOffset;
  }
  Offset start(ColIndex index) const { return m_series[index].start; }
  ColIndex colIndex(ZuCSpan id) const;
  // A component reference retains the series independently of the frame.
  ColRef column(ColIndex i) const {
    return i < m_series.length() ? m_series[i].column : ColRef{};
  }
  template <typename S> ZmRef<S> column(ColIndex i) const {
    if (i >= m_series.length()) return {};
    const auto &entry = m_series[i].column;
    if (entry.template is<ZmRef<S>>()) return entry.template p<ZmRef<S>>();
    return {};
  }

  void read(Offset first, Zdf::Table *, TblReadFn) const;
  ZuUnion<ZmRef<BoundRead>, Event> bindRead(Offset end, ZmRef<Zdf::Table>) const;
  void readBy(ColIndex, ColValue, Zdf::Table *, TblReadFn) const;
  void readTime(ZuDateTime, Zdf::Table *, TblReadFn) const;
  void read(Offset first, ZuSpan<const ReadCol>, TblReadFn) const;
  void readBy(ColIndex, ColValue, ZuSpan<const ReadCol>, TblReadFn) const;
  void readTime(ZuDateTime, ZuSpan<const ReadCol>, TblReadFn) const;
  using LocateFn = ReadLookup::Done;
  void locate(ColIndex, ColValue, LocateFn) const;
  void locateTime(ZuDateTime, LocateFn) const;
  ZmRef<FollowCtrl> follow(
    Offset first, ZuSpan<const ColIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followBy(
    ColIndex, ColValue, ZuSpan<const ColIndex>,
    RowFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followTime(
    ZuDateTime, ZuSpan<const ColIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});

  // The subscriber supplies reusable buffers and keeps them alive through stop completion.
  ZmRef<FollowCtrl> follow(
    Offset first, ZuSpan<const ReadCol>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followBy(
    ColIndex, ColValue, ZuSpan<const ReadCol>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followTime(
    ZuDateTime, ZuSpan<const ReadCol>, BatchFn, CaughtUpFn = {}, ErrorFn = {});

  // An explicit schema describes the object passed through the void pointer.
  using ReadyFn = ZmFn<void(ZmRef<TblWriter>), ZmFnHeapID<"ZdfDB.Table.ReadyFn">>;
  using TimeFn = ZmFn<ZuDateTime(const void *), ZmFnHeapID<"ZdfDB.Table.TimeFn">>;
  using ObjectFn = ZmFn<void(Offset, ZuDateTime, const void *), ZmFnHeapID<"ZdfDB.Table.ObjectFn">>;
  using ScanFn = ZmFn<Event(Offset, ZuDateTime, const void *), ZmFnHeapID<"ZdfDB.Table.ScanFn">>;

  bool write(const Zdf::Table &, ZuSpan<const WriteColumn>, ReadyFn, ErrorFn);
  bool write(ZfVSchema *, ReadyFn, ErrorFn = {});
  bool write(ZfVSchema *, ColIndex, TimeFn, ReadyFn, ErrorFn);
  void scan(ZfVSchema *, Offset, Offset, ScanFn, TblReadFn);

private:
  template <typename O> struct Callbacks {
    using Ready = ZmFn<void(TableWriter<O>), ZmFnHeapID<"ZdfDB.Table.Ready">>;
    using Row = ZmFn<void(Offset, const O &), ZmFnHeapID<"ZdfDB.Table.Row">>;
    using Timed = ZmFn<void(Offset, ZuDateTime, const O &), ZmFnHeapID<"ZdfDB.Table.Timed">>;
    using Time = ZmFn<ZuDateTime(const O &), ZmFnHeapID<"ZdfDB.Table.Time">>;
  };

  template <typename O> ZfVSchema *objectSchema() {
    if constexpr (ZuIsSame<O, ZfVTuple>{}) return factory();
    else return ZfSchema<O>::instance();
  }

  template <typename O> static ReadyFn readyFn(
    ZfVSchema *schema, typename Callbacks<O>::Ready fn)
  {
    return [schema, fn = ZuMv(fn)](ZmRef<TblWriter> w) {
      fn(TableWriter<O>{ZuMv(w), schema});
    };
  }

  template <typename O> static ObjectFn rowFn(typename Callbacks<O>::Row fn) {
    if (!fn) return {};
    return [fn = ZuMv(fn)](Offset offset, ZuDateTime, const void *o) {
      fn(offset, *static_cast<const O *>(o));
    };
  }

  template <typename O> static ObjectFn timedFn(
    ColIndex external, typename Callbacks<O>::Timed fn)
  {
    if (external == NoCol || !fn) return {};
    return [fn = ZuMv(fn)](Offset offset, ZuDateTime time, const void *o) {
      fn(offset, time, *static_cast<const O *>(o));
    };
  }

public:
  // Typed operations default to the dataframe's runtime tuple layout.
  template <typename O = ZfVTuple>
  bool write(typename Callbacks<O>::Ready ready, ErrorFn error = {}) {
    auto schema = objectSchema<O>();
    return write(schema, readyFn<O>(schema, ZuMv(ready)), ZuMv(error));
  }
  template <typename O>
  bool write(ColIndex time, typename Callbacks<O>::Time provider,
    typename Callbacks<O>::Ready ready, ErrorFn error)
  {
    auto schema = objectSchema<O>();
    return write(schema, time, [provider = ZuMv(provider)](const void *o) {
      return provider(*static_cast<const O *>(o));
    }, readyFn<O>(schema, ZuMv(ready)), ZuMv(error));
  }

  void read(
    ZfVSchema *, Offset first, Offset count, ObjectFn,
    TblReadFn done, ColIndex external = NoCol);
  template <typename O = ZfVTuple>
  void read(
    Offset first, Offset count, typename Callbacks<O>::Row fn,
    TblReadFn done)
  {
    return read(objectSchema<O>(), first, count,
      rowFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void read(
    ColIndex external, Offset first, Offset count, typename Callbacks<O>::Timed fn,
    TblReadFn done)
  {
    return read(objectSchema<O>(), first, count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  void readBy(
    ZfVSchema *, ColIndex index, ColValue key, Offset count, ObjectFn,
    TblReadFn done, ColIndex external = NoCol);
  template <typename O = ZfVTuple>
  void readBy(
    ColIndex index, ColValue key, Offset count, typename Callbacks<O>::Row fn,
    TblReadFn done)
  {
    return readBy(objectSchema<O>(), index, ZuMv(key), count,
      rowFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void readBy(
    ColIndex external, ColIndex index, ColValue key, Offset count,
    typename Callbacks<O>::Timed fn, TblReadFn done)
  {
    return readBy(objectSchema<O>(), index, ZuMv(key), count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  void readTime(
    ZfVSchema *, ZuDateTime time, Offset count, ObjectFn,
    TblReadFn done, ColIndex external = NoCol);
  template <typename O = ZfVTuple>
  void readTime(
    ZuDateTime time, Offset count, typename Callbacks<O>::Row fn,
    TblReadFn done)
  {
    return readTime(objectSchema<O>(), time, count,
      rowFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void readTime(
    ColIndex external, ZuDateTime time, Offset count, typename Callbacks<O>::Timed fn,
    TblReadFn done)
  {
    return readTime(objectSchema<O>(), time, count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  ZmRef<FollowCtrl> follow(
    ZfVSchema *, Offset first, ObjectFn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {}, ColIndex external = NoCol);
  template <typename O = ZfVTuple>
  ZmRef<FollowCtrl> follow(
    Offset first, typename Callbacks<O>::Row fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return follow(objectSchema<O>(), first,
      rowFn<O>(ZuMv(fn)), ZuMv(caughtUp), ZuMv(error));
  }
  template <typename O>
  ZmRef<FollowCtrl> follow(
    ColIndex external, Offset first, typename Callbacks<O>::Timed fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return follow(objectSchema<O>(), first,
      timedFn<O>(external, ZuMv(fn)), ZuMv(caughtUp), ZuMv(error), external);
  }

  ZmRef<FollowCtrl> followBy(
    ZfVSchema *, ColIndex index, ColValue key, ObjectFn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {}, ColIndex external = NoCol);
  template <typename O = ZfVTuple>
  ZmRef<FollowCtrl> followBy(
    ColIndex index, ColValue key, typename Callbacks<O>::Row fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followBy(objectSchema<O>(), index, ZuMv(key),
      rowFn<O>(ZuMv(fn)), ZuMv(caughtUp), ZuMv(error));
  }
  template <typename O>
  ZmRef<FollowCtrl> followBy(
    ColIndex external, ColIndex index, ColValue key, typename Callbacks<O>::Timed fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followBy(objectSchema<O>(), index, ZuMv(key),
      timedFn<O>(external, ZuMv(fn)), ZuMv(caughtUp), ZuMv(error), external);
  }

  ZmRef<FollowCtrl> followTime(
    ZfVSchema *, ZuDateTime time, ObjectFn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {}, ColIndex external = NoCol);
  template <typename O = ZfVTuple>
  ZmRef<FollowCtrl> followTime(
    ZuDateTime time, typename Callbacks<O>::Row fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followTime(objectSchema<O>(), time,
      rowFn<O>(ZuMv(fn)), ZuMv(caughtUp), ZuMv(error));
  }
  template <typename O>
  ZmRef<FollowCtrl> followTime(
    ColIndex external, ZuDateTime time, typename Callbacks<O>::Timed fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followTime(objectSchema<O>(), time,
      timedFn<O>(external, ZuMv(fn)), ZuMv(caughtUp), ZuMv(error), external);
  }

private:
  static bool compatible(const ColInfo &, const ColInfo &);

  struct Mapping {
    struct Field {
      using Covers = bool (*)(const Zdf::VColumn &, Offset);
      using Range = Event (*)(TblWriter &, ColIndex, Offset, Offset &, ColValue *);
      using Indices = void (*)(const Zdf::VColumn &, Offset, unsigned, Offset *);
      using Get = Event (*)(
	const Field &, const ColInfo &, const void *, Offset, ColValue &);
      using Set = bool (*)(const Field &, void *, ColValue, ZuDateTime);
      const ZfVField		*field = nullptr;
      unsigned			slot = 0;
      Get			get = nullptr;
      Set			set = nullptr;
      Range			range = nullptr;
      Indices			indices = nullptr;
      ZmRef<const Zdf::VColumn>	column;
      Covers			covers = nullptr;
      Covers			labels = nullptr;
      bool			optional = false;
    };
    using Fields = ZtArray<Field, ZtArrayHeapID<"ZdfDB.Mapping.Fields">>;
    using Selection = ZtArray<ColIndex, ZtArrayHeapID<"ZdfDB.Mapping.Selection">>;

    ZmRef<Table>	m_df;
    ZfVSchema		*m_schema;
    Fields		m_fields;
    Selection		m_selection;
    uint64_t		m_columns = 0;
    Event		m_error;

    Mapping(Table *, ZfVSchema *, bool writing, ColIndex time);
    Mapping(Table *, const Zdf::Table &, ZuSpan<const WriteColumn>);
    Event refresh(const Zdf::Table *, Offset, Offset, ColIndex &);
    void release();
    Event populate(
      ZuSpan<const ReadCol>, unsigned, ZuSpan<const ColValue>, void *, ZuDateTime &) const;

    const Table &frame() const { return *m_df; }
    const Field &field(unsigned i) const { return m_fields[i]; }
    template <unsigned Code> static void bindField(Field &);
    template <unsigned Code>
    static Event get(
      const Field &, const ColInfo &, const void *, Offset, ColValue &);
  };
  class ReadContext;

  static FollowCtrl::DeliverFn deliverFn(Mapping &, ObjectFn);
  ZmRef<FollowCtrl> follow_(Offset, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followBy_(ColIndex, ColValue, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followTime_(ZuDateTime, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);

  Table(Store *, Shard, TableKey, TableString);
  using Waiting = ZtArray<TaskFn, ZtArrayHeapID<"ZdfDB.Read.Waiting">>;
  mutable Waiting	m_waiting;
  void readUntil(Offset, Offset, ZuSpan<const ReadCol>, TblReadFn, ReadBatch &) const;
  ColList &editColumn() { return m_series; }
  void metadata(ZuSemVer version, ZuDateTime epoch) { m_version = version; m_epoch = epoch; }
  void tableValues(const ZfVField *id, ZuPtr<ZfVTuple> values) {
    m_idField = id;
    m_constants = ZuMv(values);
  }
  void invalidate();
  using SaveStartsFn = ZmFn<void(bool), ZmFnHeapID<"ZdfDB.Table.SaveStarts">>;
  void extend(Offset end) { if (end > m_count) m_count = end; }
  void saveStarts(Starts, SaveStartsFn);
  void skipPadding(Offset first, Offset end);
  void edited(bool, Offset rank);
  bool needsRepair() const { return m_repair; }
  void editFailed(const Event &);
  void failUsers(const Event &);
  void indexColumns();
  // Move the primary series to the front without changing schema slots.
  static constexpr ColIndex writeIndex(unsigned pos, ColIndex first) {
    if (!pos) return first;
    return pos <= first ? pos - 1 : pos;
  }
  ColIndex writeIndex(unsigned pos) const { return writeIndex(pos, m_firstWrite); }
  ColIndex lastWrite() const { return writeIndex(m_series.length() - 1); }
  void notify(Offset, ZuSpan<const ColValue>, ZuSpan<const DirectSlot> = {});
  bool following() const { return m_readers; }
  struct Dispatch {
    Dispatch			*prev;
    FollowCtrl			*next;
    Offset			offset;
    ZuSpan<const ColValue>	tuple;
    ZuSpan<const DirectSlot>	data;
  };
  static void drain(Dispatch *);

  Store			*m_store;
  uint64_t		m_generation;
  Shard			m_shard;
  TableKey		m_key;
  TableString		m_encodedKey;
  ZuSemVer		m_version;
  ZuDateTime		m_epoch;
  ZfFactory		m_factory;
  ZuPtr<ZfVTuple>	m_constants;
  const ZfVField	*m_idField = nullptr;
  ColList		m_series;
  Offset		m_count = 0;
  Offset		m_revision = 0;
  using Slots = ZtArray<ColIndex, ZtArrayHeapID<"ZdfDB.ColSlots">>;
  Slots			m_slots;
  ColIndex		m_firstWrite = 0;
  FollowCtrl		*m_readers = nullptr;
  Dispatch		*m_dispatch = nullptr;
  bool			m_writing = false;
  bool			m_editing = false;
  bool			m_repair = false;
  bool			m_failed = false;
};

class ZdfDBAPI TblWriter : public ZmHeap<TblWriter>, public ZmObject {
friend inline ZuStringT<"ZdfDB.TblWriter"> ZmHeapID(TblWriter *);
friend Table;
template <typename> friend class TableWriter;

public:
  using DoneFn = ZmFn<void(const TblWriteContext &), ZmFnHeapID<"ZdfDB.TblWriter.DoneFn">>;
  bool write(Offset at, const Zdf::Table *, Offset first, Offset count, DoneFn);
  bool insertAt(Offset rank, const Zdf::Table *, Offset row, DoneFn);
  const TblWriteContext &context() const { return m_context; }
  Offset rowsSubmitted() const { return m_submitted; }
  Offset rowsCompleted() const { return m_completed; }

  using InsertFn = ZmFn<void(LocateResult), ZmFnHeapID<"ZdfDB.Insert.Row">>;
  bool write(const ZfVSchema *, const void *);
  void insertAt(Offset, const ZfVSchema *, const void *, InsertFn);
  bool stopped() const { return m_stopped; }
  bool failed() const { return m_failed; }
  void stop(StopFn = {});

private:
  class Insert;
  using WriterRef = ZuUnion<
    ZmRef<Writer<DecimalDecoder>>,
    ZmRef<Writer<DeltaDecoder<DecimalDecoder>>>,
    ZmRef<Writer<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
    ZmRef<Writer<FloatDecoder>>,
    ZmRef<Writer<IntDecoder>>,
    ZmRef<Writer<DeltaDecoder<IntDecoder>>>,
    ZmRef<Writer<DeltaDecoder<DeltaDecoder<IntDecoder>>>>,
    ZmRef<SymColumn::Writer>, ZmRef<StrColumn::Writer>, ZmRef<ByteColumn::Writer>,
    ZmRef<TimeColumn::Writer>>;
  using DirectInputs = ZtArray<BArray, ZtArrayHeapID<"ZdfDB.Writer.DirectInputs">>;
  struct BoundWriter {
    using Write = bool (*)(const WriterRef &, const ColValue &);
    using Edit = void (*)(Insert &, const Table::ColInfo &);
    using Stage = Event (*)(
	TblWriter &, ColIndex, unsigned, Offset, ColValue &, DirectInputs &);
    WriterRef	ref;
    Write	write;
    Edit	validate;
    Edit	apply;
    Stage	stage;
    unsigned	slot;
  };
  using Writers = ZtArray<BoundWriter, ZtArrayHeapID<"ZdfDB.Writers">>;
  using Values = ZtArray<ColValue, ZtArrayHeapID<"ZdfDB.Writer.Values">>;
  using DirectSlots = ZtArray<DirectSlot, ZtArrayHeapID<"ZdfDB.Writer.DirectSlots">>;
  struct DirectField {
    ColIndex	  index;
    ColValue	  (*bind)(const WriterRef &, DirectSlot &);
  };
  using DirectFields = ZtArray<DirectField, ZtArrayHeapID<"ZdfDB.Writer.DirectFields">>;
  struct Label {
    using Pending = SymColumn::Pending;
    Pending		  pending;
    unsigned		  index;
  };
  using Labels = ZtArray<Label, ZtArrayHeapID<"ZdfDB.Writer.Labels">>;

  TblWriter(Table::Mapping, Table::TimeFn, Table::ReadyFn, ErrorFn);
  bool start();
  void ready();
  void acquired();
  void drain();
  void drained();
  void complete();
  void close();
  template <typename W, typename T, bool Bool = false, bool Null = false>
  static Event range(TblWriter &, ColIndex, Offset, Offset &, ColValue *);
  template <typename W, typename T>
  static void bind(Table::Mapping::Field &, ConvMode::T);
  void progress();
  Event dispatch(ColIndex);
  void accept(bool inserted);
  bool attempt(Offset, const Zdf::Table *, Offset, Offset, DoneFn, bool);
  void pump();
  void position(unsigned &);
  void insert();
  void clearPosition();
  Offset beginRow(const ZfVSchema *, const void *);
  bool rejectRow(Event);
  bool finishAppend(Offset, Values &, Event);
  void fail(Event);
  void fail(ColIndex, Event);
  template <typename W>
  static Event stage(TblWriter &, ColIndex, unsigned, Offset, ColValue &, DirectInputs &);
  Event prepare(const void *, Offset, Values &, DirectInputs &);
  Event commitLabels();
  void clearLabels(Values * = nullptr);
  Event appendRow(Offset, const Values &);
  void bindDirect(Values &, DirectSlots &, Offset);

  static Event conversionError(const Table::ColInfo &, Offset, const char *);
  template <unsigned Code, typename T, typename Out>
  static Event convert(const Table::ColInfo &info, Offset offset, T raw, Out &value) {
    if constexpr (Code == ZfFieldTC::Bool)
      value = int128_t(bool(raw));
    else if constexpr (ZuIsSame<T, ZuDateTime>{}) {
      int64_t ns;
      if (!info.column.p<ZmRef<TimeColumn>>()->timeOffset(raw, ns))
	return conversionError(info, offset, "invalid timestamp offset");
      if constexpr (ZuIsSame<Out, int64_t>{}) value = ns;
      else value = TimeColumn::decimalOffset(ns);
    } else if constexpr (ZuIsSame<T, ZuTime>{})
      value = raw.as_decimal();
    else if constexpr (ZuIsSame<T, ZuDecimal>{}) {
      if (*raw && !ZuDecimal::valid(raw.value))
	return conversionError(info, offset, "decimal out of range");
      value = raw;
    } else if constexpr (ZuIsSame<T, double>{} ||
	ZuIsSame<T, ZuCSpan>{} || ZuIsSame<T, ZuBSpan>{})
      value = raw;
    else if (ZuNull(raw))
      value = ZuCmp<int128_t>::null();
    else {
      if constexpr (ZuIsSame<T, uint128_t>{})
	if (raw > uint128_t(ZuCmp<int128_t>::maximum()))
	  return conversionError(info, offset, "UInt128 exceeds the integer series range");
      value = int128_t(raw);
    }
    return {};
  }

  template <typename F>
  using IsColumn = ZuBool<bool(F::vprops() & ZfVFieldProp::Series())>;
  template <typename O>
  using Fields = ZuTypeGrep<IsColumn, ZuActiveFields<O>>;

  template <typename F>
  static constexpr auto props() { return F::vprops() | F::Type::vprops(); }

  template <typename F, typename D>
  using Predicted = ZuIf<bool(props<F>() & ZfVFieldProp::Delta2()),
    DeltaDecoder<DeltaDecoder<D>>, ZuIf<bool(props<F>() & ZfVFieldProp::Delta()),
      DeltaDecoder<D>, D>>;
  template <typename F>
  using NativeWriter = Writer<ZuIf<F::Code == ZfFieldTC::DateTime, TimeDecoder,
    ZuIf<F::Code == ZfFieldTC::Float, FloatDecoder,
      Predicted<F, ZuIf<(F::Code <= ZfFieldTC::UInt128), IntDecoder, DecimalDecoder>>>>>;
  template <typename F>
  using NativeValue = ZuIf<F::Code == ZfFieldTC::DateTime,
    int64_t, typename NativeWriter<F>::Value>;

  template <typename O>
  static constexpr bool fixedFields() {
    if constexpr (!ZfReflected<O>{}) return false;
    else if constexpr (!Fields<O>::N) return false;
    else return ZuUnroll::all<Fields<O>>(true, []<typename F>(bool ok) {
      return ok && F::Code >= ZfFieldTC::Bool && F::Code <= ZfFieldTC::DateTime;
    });
  }

  template <typename O>
  static constexpr unsigned firstField() {
    auto first = ZuUnroll::all<Fields<O>::N>(NoCol, [](auto i, unsigned prior) {
      using F = ZuType<i, Fields<O>>;
      if constexpr (bool(props<F>() & ZfVFieldProp::Index()))
	if (prior == NoCol || F::Code == ZfFieldTC::DateTime) return unsigned(i);
      return prior;
    });
    return first == NoCol ? 0 : first;
  }

  // A compatible schema can still use different predictors or a different index.
  template <typename O>
  bool bindNative(const ZfVSchema *schema) const {
    if (schema != ZfSchema<O>::instance() || m_timeFn || m_writers.length() != Fields<O>::N ||
	m_map.frame().writeIndex(0) != firstField<O>()) return false;
    return ZuUnroll::all<Fields<O>::N>(true, [this](auto i, bool ok) {
      using W = NativeWriter<ZuType<i, Fields<O>>>;
      return ok && m_writers[i].ref.template is<ZmRef<W>>();
    });
  }

  template <typename O>
  bool writeNative(const ZfVSchema *schema, const O &tuple) {
    ZmRef<TblWriter> self{this};
    auto offset = beginRow(schema, &tuple);
    if (offset == MaxOffset) return false;
    using List = Fields<O>;
    ZuTypeApply<ZuTuple, ZuTypeMap<NativeValue, List>> staged;
    auto &df = m_map.frame();
    Event error;
    // Evaluate every getter once before the first series can advance.
    ZuUnroll::all<List::N>([this, &df, &tuple, &staged, &error, offset](auto pos) {
      if (error || m_stopRequested || m_failed) return;
      constexpr auto i = Table::writeIndex(pos, firstField<O>());
      using F = ZuType<i, List>;
      m_colIndex = i;
      ZfFieldTC::Type<F::Code> raw = F::get(tuple);
      error = convert<F::Code>(df.columns()[i], offset, raw, staged.template p<i>());
    });
    if (error || m_stopRequested || m_failed) return rejectRow(ZuMv(error));
    m_colIndex = NoCol;
    if (!df.opened()) return rejectRow(df.reopenError());
    ZuUnroll::all<List::N>([this, &df, &staged, &error, offset](auto pos) {
      if (error || m_failed) return;
      constexpr auto i = Table::writeIndex(pos, firstField<O>());
      using F = ZuType<i, List>;
      using W = NativeWriter<F>;
      error = dispatch(i);
      if (error || m_failed) return;
      const auto &writer = m_writers[i].ref.template p<ZmRef<W>>();
      auto value = staged.template p<i>();
      bool ok;
      if constexpr (F::Code == ZfFieldTC::DateTime) ok = writer->writeTime(value);
      else ok = writer->write(value);
      if (!ok) error = conversionError(df.columns()[i], offset, "tuple append failed");
      else m_partial = true;
    });
    const bool notify = !error && !m_failed && df.following();
    auto values = ZtScratch(Values, notify ? List::N : 0);
    if (notify) ZuUnroll::all<List::N>([&values, &staged](auto i) {
      auto value = staged.template p<i>();
      if constexpr (ZuType<i, List>::Code == ZfFieldTC::DateTime)
	values.push(ColValue{TimeColumn::decimalOffset(value)});
      else values.push(ColValue{value});
    });
    return finishAppend(offset, values, ZuMv(error));
  }

  Table::Mapping	m_map;
  Table::TimeFn	m_timeFn;
  Table::ReadyFn	m_ready;
  ErrorFn		m_error;
  Writers		m_writers;
  TblWriteContext	m_context;
  ZmRef<TblWriter>	m_attempt;
  DoneFn		m_done;
  Values		m_values;
  ZuDecimal		m_tail;
  Offset		m_row = 0;
  Offset		m_rank = MaxOffset;
  Offset		m_preRows = 0;
  ZuDecimal		m_late;
  Offset		m_submitted = 0;
  Offset		m_accepted = 0;
  Offset		m_completed = 0;
  ColIndex		m_time = NoCol;
  ColIndex		m_colIndex = NoCol;
  bool			m_partial = false;
  bool			m_mutated = false;
  bool			m_dispatched = false;
  bool			m_waiting = false;
  bool			m_pumping = false;
  bool			m_draining = false;
  bool			m_drainFailed = false;
  bool			m_notifying = false;
  bool			m_explicit = false;
  Labels		m_labels;
  DirectFields		m_direct;
  DirectInputs		m_staging;
  unsigned		m_pending = 0;
  uint64_t		m_pendingStop = 0;
  StopFn		m_stopFn;
  bool			m_stopped = false;
  bool			m_inserting = false;
  bool			m_stopRequested = false;
  bool			m_failed = false;
};

template <typename Object> class TableWriter {
public:
  TableWriter(ZmRef<TblWriter> writer, const ZfVSchema *schema) :
    m_writer{ZuMv(writer)}, m_schema{schema}
  {
    if constexpr (TblWriter::fixedFields<Object>())
      m_native = m_writer && m_writer->bindNative<Object>(schema);
  }
  TableWriter() = default;
  TableWriter(TableWriter &&) = default;
  TableWriter &operator =(TableWriter &&w) {
    stop();
    m_writer = ZuMv(w.m_writer);
    m_schema = w.m_schema;
    m_native = w.m_native;
    return *this;
  }
  ~TableWriter() { stop(); }
  explicit operator bool() const { return bool(m_writer); }
  bool stopped() const { return !m_writer || m_writer->stopped(); }
  bool failed() const { return m_writer && m_writer->failed(); }

  bool write(const Object &tuple) {
    if (!m_writer) return false;
    if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
      return m_writer->write(tuple.schema, &tuple);
    else {
      if constexpr (TblWriter::fixedFields<Object>())
	if (m_native) return m_writer->writeNative(m_schema, tuple);
      return m_writer->write(m_schema, &tuple);
    }
  }
  void insertAt(Offset rank, const Object &tuple, TblWriter::InsertFn fn) {
    if (!m_writer) { fn(ZeEXCEPT(Error, "Zdf", "writer is closed")); return; }
    if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
      m_writer->insertAt(rank, tuple.schema, &tuple, ZuMv(fn));
    else
      m_writer->insertAt(rank, m_schema, &tuple, ZuMv(fn));
  }
  void stop(StopFn done = {}) {
    auto writer = ZuMv(m_writer);
    if (writer) writer->stop(ZuMv(done));
    else done();
  }

private:
  ZmRef<TblWriter>	m_writer;
  const ZfVSchema	*m_schema = nullptr;
  bool			m_native = false;
};

} // namespace ZdfDB

#endif /* ZdfDBTable_HH */

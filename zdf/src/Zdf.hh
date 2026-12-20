//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Runtime dataframes and tuple I/O

#ifndef Zdf_HH
#define Zdf_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZuSemVer.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuUnroll.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtScratch.hh>

#include <zof/ZfArray.hh>
#include <zof/ZfTuple.hh>

#include <zof/ZdfRead.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfString.hh>

namespace Zdf {

ZtEnumNS(ZdfAPI, Compression, uint8_t, Raw, Lz4, Snappy, Zstd);

class Store;
class DFWriter;
template <typename> class FrameWriter;

class ZdfAPI DataFrame : public ZmHeap<DataFrame>, public ZmObject {
friend inline ZuStringT<"Zdf.DataFrame"> ZmHeapID(DataFrame *);
friend class Store;
friend class DFWriter;
friend class FollowCtrl;
friend struct ReadJoin;
template <typename> friend class Series;

public:
  struct Codec {
    using T = SeriesType::T;
    enum {
      Plain = SeriesType::Decimal, Delta = SeriesType::DecimalDelta,
      Delta2 = SeriesType::DecimalDelta2, Float = SeriesType::Float, Time = SeriesType::Time,
      Int = SeriesType::Int, IntDelta = SeriesType::IntDelta, IntDelta2 = SeriesType::IntDelta2,
      Sym = SeriesType::Sym, Str = SeriesType::Str, Bytes = SeriesType::Bytes
    };
  };

  using SeriesRef = ZuUnion<
    ZmRef<Series<DecimalDecoder>>,
    ZmRef<Series<DeltaDecoder<DecimalDecoder>>>,
    ZmRef<Series<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
    ZmRef<Series<FloatDecoder>>,
    ZmRef<TimeSeries>,
    ZmRef<Series<IntDecoder>>,
    ZmRef<Series<DeltaDecoder<IntDecoder>>>,
    ZmRef<Series<DeltaDecoder<DeltaDecoder<IntDecoder>>>>,
    ZmRef<SymSeries>, ZmRef<StrSeries>, ZmRef<ByteSeries>>;

  struct SeriesInfo {
    const ZfVField	*field = nullptr;
    unsigned		slot = 0;
    Codec::T		codec = Codec::Plain;
    bool		primary = false;
    SeriesRef		series;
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

  using SeriesList = ZtArray<SeriesInfo, ZtArrayHeapID<"Zdf.SeriesList">>;

  static Event describe(const ZfVSchema *, SeriesList &);

  ~DataFrame();
#ifdef ZmObject_DEBUG
  bool deref(const void *referrer = nullptr) const;
#else
  bool deref() const;
#endif
  using TaskFn = ZmFn<void(), ZmFnHeapID<"Zdf.Frame.Task">>;
  void run(TaskFn) const;
  void invoke(TaskFn) const;
  bool invoked() const;
  bool opened() const;
  Event reopenError() const;

  const FrameKey &key() const { return m_key; }
  const ZfVTuple *constants() const { return m_constants; }
  const ZfVField *idField() const { return m_idField; }
  Shard shard() const { return m_shard; }
  ZuSemVer version() const { return m_version; }
  ZuDateTime epoch() const { return m_epoch; }
  ZfFactory *factory() { return &m_factory; }
  const ZfVSchema *schema() const { return &m_factory; }
  const SeriesList &seriesList() const { return m_series; }
  // The longest logical series determines the extent of every projection.
  Offset count() const {
    ZmAssert(invoked());
    return opened() ? m_count : MaxOffset;
  }
  Offset start(SeriesIndex index) const { return m_series[index].start; }
  SeriesIndex seriesIndex(ZuCSpan id) const;
  // A component reference retains the series independently of the frame.
  SeriesRef series(SeriesIndex i) const {
    return i < m_series.length() ? m_series[i].series : SeriesRef{};
  }
  template <typename S> ZmRef<S> series(SeriesIndex i) const {
    if (i >= m_series.length()) return {};
    const auto &entry = m_series[i].series;
    if (entry.template is<ZmRef<S>>()) return entry.template p<ZmRef<S>>();
    return {};
  }

  void read(Offset first, ZfVBatch *, DFReadFn) const;
  ZuUnion<ZmRef<BoundRead>, Event> bindRead(Offset end, ZmRef<ZfVBatch>) const;
  void readBy(SeriesIndex, SeriesValue, ZfVBatch *, DFReadFn) const;
  void readTime(ZuDateTime, ZfVBatch *, DFReadFn) const;
  void read(Offset first, ZuSpan<const ReadSeries>, DFReadFn) const;
  void readBy(SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, DFReadFn) const;
  void readTime(ZuDateTime, ZuSpan<const ReadSeries>, DFReadFn) const;
  using LocateFn = ReadLookup::Done;
  void locate(SeriesIndex, SeriesValue, LocateFn) const;
  void locateTime(ZuDateTime, LocateFn) const;
  ZmRef<FollowCtrl> follow(
    Offset first, ZuSpan<const SeriesIndex>, TupleFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followBy(
    SeriesIndex, SeriesValue, ZuSpan<const SeriesIndex>,
    TupleFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followTime(
    ZuDateTime, ZuSpan<const SeriesIndex>, TupleFn, CaughtUpFn = {}, ErrorFn = {});

  // The subscriber supplies reusable buffers and keeps them alive through stop completion.
  ZmRef<FollowCtrl> follow(
    Offset first, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followBy(
    SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followTime(
    ZuDateTime, ZuSpan<const ReadSeries>, BatchFn, CaughtUpFn = {}, ErrorFn = {});

  // An explicit schema describes the object passed through the void pointer.
  using ReadyFn = ZmFn<void(ZmRef<DFWriter>), ZmFnHeapID<"Zdf.Frame.ReadyFn">>;
  using TimeFn = ZmFn<ZuDateTime(const void *), ZmFnHeapID<"Zdf.Frame.TimeFn">>;
  using ObjectFn = ZmFn<void(Offset, ZuDateTime, const void *), ZmFnHeapID<"Zdf.Frame.ObjectFn">>;
  using ScanFn = ZmFn<Event(Offset, ZuDateTime, const void *), ZmFnHeapID<"Zdf.Frame.ScanFn">>;

  bool write(const ZfVBatch &, ZuSpan<const WriteSeries>, ReadyFn, ErrorFn);
  bool write(ZfVSchema *, ReadyFn, ErrorFn = {});
  bool write(ZfVSchema *, SeriesIndex, TimeFn, ReadyFn, ErrorFn);
  void scan(ZfVSchema *, Offset, Offset, ScanFn, DFReadFn);

private:
  template <typename O> struct Callbacks {
    using Ready = ZmFn<void(FrameWriter<O>), ZmFnHeapID<"Zdf.Frame.Ready">>;
    using Tuple = ZmFn<void(Offset, const O &), ZmFnHeapID<"Zdf.Frame.Tuple">>;
    using Timed = ZmFn<void(Offset, ZuDateTime, const O &), ZmFnHeapID<"Zdf.Frame.Timed">>;
    using Time = ZmFn<ZuDateTime(const O &), ZmFnHeapID<"Zdf.Frame.Time">>;
  };

  template <typename O> ZfVSchema *objectSchema() {
    if constexpr (ZuIsSame<O, ZfVTuple>{}) return factory();
    else return ZfSchema<O>::instance();
  }

  template <typename O> static ReadyFn readyFn(
    ZfVSchema *schema, typename Callbacks<O>::Ready fn)
  {
    return [schema, fn = ZuMv(fn)](ZmRef<DFWriter> w) {
      fn(FrameWriter<O>{ZuMv(w), schema});
    };
  }

  template <typename O> static ObjectFn tupleFn(typename Callbacks<O>::Tuple fn) {
    if (!fn) return {};
    return [fn = ZuMv(fn)](Offset offset, ZuDateTime, const void *o) {
      fn(offset, *static_cast<const O *>(o));
    };
  }

  template <typename O> static ObjectFn timedFn(
    SeriesIndex external, typename Callbacks<O>::Timed fn)
  {
    if (external == NoSeries || !fn) return {};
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
  bool write(SeriesIndex time, typename Callbacks<O>::Time provider,
    typename Callbacks<O>::Ready ready, ErrorFn error)
  {
    auto schema = objectSchema<O>();
    return write(schema, time, [provider = ZuMv(provider)](const void *o) {
      return provider(*static_cast<const O *>(o));
    }, readyFn<O>(schema, ZuMv(ready)), ZuMv(error));
  }

  void read(
    ZfVSchema *, Offset first, Offset count, ObjectFn,
    DFReadFn done, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  void read(
    Offset first, Offset count, typename Callbacks<O>::Tuple fn,
    DFReadFn done)
  {
    return read(objectSchema<O>(), first, count,
      tupleFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void read(
    SeriesIndex external, Offset first, Offset count, typename Callbacks<O>::Timed fn,
    DFReadFn done)
  {
    return read(objectSchema<O>(), first, count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  void readBy(
    ZfVSchema *, SeriesIndex index, SeriesValue key, Offset count, ObjectFn,
    DFReadFn done, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  void readBy(
    SeriesIndex index, SeriesValue key, Offset count, typename Callbacks<O>::Tuple fn,
    DFReadFn done)
  {
    return readBy(objectSchema<O>(), index, ZuMv(key), count,
      tupleFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void readBy(
    SeriesIndex external, SeriesIndex index, SeriesValue key, Offset count,
    typename Callbacks<O>::Timed fn, DFReadFn done)
  {
    return readBy(objectSchema<O>(), index, ZuMv(key), count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  void readTime(
    ZfVSchema *, ZuDateTime time, Offset count, ObjectFn,
    DFReadFn done, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  void readTime(
    ZuDateTime time, Offset count, typename Callbacks<O>::Tuple fn,
    DFReadFn done)
  {
    return readTime(objectSchema<O>(), time, count,
      tupleFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void readTime(
    SeriesIndex external, ZuDateTime time, Offset count, typename Callbacks<O>::Timed fn,
    DFReadFn done)
  {
    return readTime(objectSchema<O>(), time, count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  ZmRef<FollowCtrl> follow(
    ZfVSchema *, Offset first, ObjectFn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {}, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  ZmRef<FollowCtrl> follow(
    Offset first, typename Callbacks<O>::Tuple fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return follow(objectSchema<O>(), first,
      tupleFn<O>(ZuMv(fn)), ZuMv(caughtUp), ZuMv(error));
  }
  template <typename O>
  ZmRef<FollowCtrl> follow(
    SeriesIndex external, Offset first, typename Callbacks<O>::Timed fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return follow(objectSchema<O>(), first,
      timedFn<O>(external, ZuMv(fn)), ZuMv(caughtUp), ZuMv(error), external);
  }

  ZmRef<FollowCtrl> followBy(
    ZfVSchema *, SeriesIndex index, SeriesValue key, ObjectFn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {}, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  ZmRef<FollowCtrl> followBy(
    SeriesIndex index, SeriesValue key, typename Callbacks<O>::Tuple fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followBy(objectSchema<O>(), index, ZuMv(key),
      tupleFn<O>(ZuMv(fn)), ZuMv(caughtUp), ZuMv(error));
  }
  template <typename O>
  ZmRef<FollowCtrl> followBy(
    SeriesIndex external, SeriesIndex index, SeriesValue key, typename Callbacks<O>::Timed fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followBy(objectSchema<O>(), index, ZuMv(key),
      timedFn<O>(external, ZuMv(fn)), ZuMv(caughtUp), ZuMv(error), external);
  }

  ZmRef<FollowCtrl> followTime(
    ZfVSchema *, ZuDateTime time, ObjectFn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {}, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  ZmRef<FollowCtrl> followTime(
    ZuDateTime time, typename Callbacks<O>::Tuple fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followTime(objectSchema<O>(), time,
      tupleFn<O>(ZuMv(fn)), ZuMv(caughtUp), ZuMv(error));
  }
  template <typename O>
  ZmRef<FollowCtrl> followTime(
    SeriesIndex external, ZuDateTime time, typename Callbacks<O>::Timed fn,
    CaughtUpFn caughtUp = {}, ErrorFn error = {})
  {
    return followTime(objectSchema<O>(), time,
      timedFn<O>(external, ZuMv(fn)), ZuMv(caughtUp), ZuMv(error), external);
  }

private:
  static bool compatible(const SeriesInfo &, const SeriesInfo &);

  struct Mapping {
    struct Field {
      using Covers = bool (*)(const ZfVArray &, Offset);
      using Range = Event (*)(DFWriter &, SeriesIndex, Offset, Offset &, SeriesValue *);
      using Indices = void (*)(const ZfVArray &, Offset, unsigned, Offset *);
      using Get = Event (*)(
	const Field &, const SeriesInfo &, const void *, Offset, SeriesValue &);
      using Set = bool (*)(const Field &, void *, SeriesValue, ZuDateTime);
      const ZfVField		*field = nullptr;
      unsigned			slot = 0;
      Get			get = nullptr;
      Set			set = nullptr;
      Range			range = nullptr;
      Indices			indices = nullptr;
      ZmRef<const ZfVArray>	column;
      Covers			covers = nullptr;
      Covers			labels = nullptr;
      bool			optional = false;
    };
    using Fields = ZtArray<Field, ZtArrayHeapID<"Zdf.Mapping.Fields">>;
    using Selection = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.Mapping.Selection">>;

    ZmRef<DataFrame>	m_df;
    ZfVSchema		*m_schema;
    Fields		m_fields;
    Selection		m_selection;
    uint64_t		m_columns = 0;
    Event		m_error;

    Mapping(DataFrame *, ZfVSchema *, bool writing, SeriesIndex time);
    Mapping(DataFrame *, const ZfVBatch &, ZuSpan<const WriteSeries>);
    Event refresh(const ZfVBatch *, Offset, Offset, SeriesIndex &);
    void release();
    Event populate(
      ZuSpan<const ReadSeries>, unsigned, ZuSpan<const SeriesValue>, void *, ZuDateTime &) const;

    const DataFrame &frame() const { return *m_df; }
    const Field &field(unsigned i) const { return m_fields[i]; }
    template <unsigned Code> static void bindField(Field &);
    template <unsigned Code>
    static Event get(
      const Field &, const SeriesInfo &, const void *, Offset, SeriesValue &);
  };
  class ReadContext;

  static FollowCtrl::DeliverFn deliverFn(Mapping &, ObjectFn);
  ZmRef<FollowCtrl> follow_(Offset, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followBy_(SeriesIndex, SeriesValue, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followTime_(ZuDateTime, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);

  DataFrame(Store *, Shard, FrameKey, FrameString);
  using Waiting = ZtArray<TaskFn, ZtArrayHeapID<"Zdf.Read.Waiting">>;
  mutable Waiting	m_waiting;
  void readUntil(Offset, Offset, ZuSpan<const ReadSeries>, DFReadFn, ReadBatch &) const;
  SeriesList &editSeries() { return m_series; }
  void metadata(ZuSemVer version, ZuDateTime epoch) { m_version = version; m_epoch = epoch; }
  void frameValues(const ZfVField *id, ZuPtr<ZfVTuple> values) {
    m_idField = id;
    m_constants = ZuMv(values);
  }
  void invalidate();
  using SaveStartsFn = ZmFn<void(bool), ZmFnHeapID<"Zdf.Frame.SaveStarts">>;
  void extend(Offset end) { if (end > m_count) m_count = end; }
  void saveStarts(Starts, SaveStartsFn);
  void skipPadding(Offset first, Offset end);
  void edited(bool, Offset rank);
  bool needsRepair() const { return m_repair; }
  void editFailed(const Event &);
  void failUsers(const Event &);
  void indexSeries();
  // Move the primary series to the front without changing schema slots.
  static constexpr SeriesIndex writeIndex(unsigned pos, SeriesIndex first) {
    if (!pos) return first;
    return pos <= first ? pos - 1 : pos;
  }
  SeriesIndex writeIndex(unsigned pos) const { return writeIndex(pos, m_firstWrite); }
  SeriesIndex lastWrite() const { return writeIndex(m_series.length() - 1); }
  void notify(Offset, ZuSpan<const SeriesValue>, ZuSpan<const DirectSlot> = {});
  bool following() const { return m_readers; }
  struct Dispatch {
    Dispatch			*prev;
    FollowCtrl			*next;
    Offset			offset;
    ZuSpan<const SeriesValue>	tuple;
    ZuSpan<const DirectSlot>	data;
  };
  static void drain(Dispatch *);

  Store			*m_store;
  uint64_t		m_generation;
  Shard			m_shard;
  FrameKey		m_key;
  FrameString		m_encodedKey;
  ZuSemVer		m_version;
  ZuDateTime		m_epoch;
  ZfFactory		m_factory;
  ZuPtr<ZfVTuple>	m_constants;
  const ZfVField	*m_idField = nullptr;
  SeriesList		m_series;
  Offset		m_count = 0;
  Offset		m_revision = 0;
  using Slots = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.SeriesSlots">>;
  Slots			m_slots;
  SeriesIndex		m_firstWrite = 0;
  FollowCtrl		*m_readers = nullptr;
  Dispatch		*m_dispatch = nullptr;
  bool			m_writing = false;
  bool			m_editing = false;
  bool			m_repair = false;
  bool			m_failed = false;
};

class ZdfAPI DFWriter : public ZmHeap<DFWriter>, public ZmObject {
friend inline ZuStringT<"Zdf.DFWriter"> ZmHeapID(DFWriter *);
friend DataFrame;
template <typename> friend class FrameWriter;

public:
  using DoneFn = ZmFn<void(const DFWriteContext &), ZmFnHeapID<"Zdf.DFWriter.DoneFn">>;
  bool write(Offset at, const ZfVBatch *, Offset first, Offset count, DoneFn);
  bool insertAt(Offset rank, const ZfVBatch *, Offset row, DoneFn);
  const DFWriteContext &context() const { return m_context; }
  Offset rowsSubmitted() const { return m_submitted; }
  Offset rowsCompleted() const { return m_completed; }

  using InsertFn = ZmFn<void(LocateResult), ZmFnHeapID<"Zdf.Insert.Tuple">>;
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
    ZmRef<SymSeries::Writer>, ZmRef<StrSeries::Writer>, ZmRef<ByteSeries::Writer>,
    ZmRef<TimeSeries::Writer>>;
  using DirectInputs = ZtArray<BArray, ZtArrayHeapID<"Zdf.Writer.DirectInputs">>;
  struct BoundWriter {
    using Write = bool (*)(const WriterRef &, const SeriesValue &);
    using Edit = void (*)(Insert &, const DataFrame::SeriesInfo &);
    using Stage = Event (*)(
	DFWriter &, SeriesIndex, unsigned, Offset, SeriesValue &, DirectInputs &);
    WriterRef	ref;
    Write	write;
    Edit	validate;
    Edit	apply;
    Stage	stage;
    unsigned	slot;
  };
  using Writers = ZtArray<BoundWriter, ZtArrayHeapID<"Zdf.Writers">>;
  using Values = ZtArray<SeriesValue, ZtArrayHeapID<"Zdf.Writer.Values">>;
  using DirectSlots = ZtArray<DirectSlot, ZtArrayHeapID<"Zdf.Writer.DirectSlots">>;
  struct DirectField {
    SeriesIndex	  index;
    SeriesValue	  (*bind)(const WriterRef &, DirectSlot &);
  };
  using DirectFields = ZtArray<DirectField, ZtArrayHeapID<"Zdf.Writer.DirectFields">>;
  struct Label {
    using Pending = SymSeries::Pending;
    Pending		  pending;
    unsigned		  index;
  };
  using Labels = ZtArray<Label, ZtArrayHeapID<"Zdf.Writer.Labels">>;

  DFWriter(DataFrame::Mapping, DataFrame::TimeFn, DataFrame::ReadyFn, ErrorFn);
  bool start();
  void ready();
  void acquired();
  void drain();
  void drained();
  void complete();
  void close();
  template <typename W, typename T, bool Bool = false, bool Null = false>
  static Event range(DFWriter &, SeriesIndex, Offset, Offset &, SeriesValue *);
  template <typename W, typename T>
  static void bind(DataFrame::Mapping::Field &, ConvMode::T);
  void progress();
  Event dispatch(SeriesIndex);
  void accept(bool inserted);
  bool attempt(Offset, const ZfVBatch *, Offset, Offset, DoneFn, bool);
  void pump();
  void position(unsigned &);
  void insert();
  void clearPosition();
  Offset beginTuple(const ZfVSchema *, const void *);
  bool rejectTuple(Event);
  bool finishAppend(Offset, Values &, Event);
  void fail(Event);
  void fail(SeriesIndex, Event);
  template <typename W>
  static Event stage(DFWriter &, SeriesIndex, unsigned, Offset, SeriesValue &, DirectInputs &);
  Event prepare(const void *, Offset, Values &, DirectInputs &);
  Event commitLabels();
  void clearLabels(Values * = nullptr);
  Event appendTuple(Offset, const Values &);
  void bindDirect(Values &, DirectSlots &, Offset);

  static Event conversionError(const DataFrame::SeriesInfo &, Offset, const char *);
  template <unsigned Code, typename T, typename Out>
  static Event convert(const DataFrame::SeriesInfo &info, Offset offset, T raw, Out &value) {
    if constexpr (Code == ZfFieldTC::Bool)
      value = int128_t(bool(raw));
    else if constexpr (ZuIsSame<T, ZuDateTime>{}) {
      int64_t ns;
      if (!info.series.p<ZmRef<TimeSeries>>()->timeOffset(raw, ns))
	return conversionError(info, offset, "invalid timestamp offset");
      if constexpr (ZuIsSame<Out, int64_t>{}) value = ns;
      else value = TimeSeries::decimalOffset(ns);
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
  using IsSeries = ZuBool<bool(F::vprops() & ZfVFieldProp::Series())>;
  template <typename O>
  using Fields = ZuTypeGrep<IsSeries, ZuActiveFields<O>>;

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
    auto first = ZuUnroll::all<Fields<O>::N>(NoSeries, [](auto i, unsigned prior) {
      using F = ZuType<i, Fields<O>>;
      if constexpr (bool(props<F>() & ZfVFieldProp::Index()))
	if (prior == NoSeries || F::Code == ZfFieldTC::DateTime) return unsigned(i);
      return prior;
    });
    return first == NoSeries ? 0 : first;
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
    ZmRef<DFWriter> self{this};
    auto offset = beginTuple(schema, &tuple);
    if (offset == MaxOffset) return false;
    using List = Fields<O>;
    ZuTypeApply<ZuTuple, ZuTypeMap<NativeValue, List>> staged;
    auto &df = m_map.frame();
    Event error;
    // Evaluate every getter once before the first series can advance.
    ZuUnroll::all<List::N>([this, &df, &tuple, &staged, &error, offset](auto pos) {
      if (error || m_stopRequested || m_failed) return;
      constexpr auto i = DataFrame::writeIndex(pos, firstField<O>());
      using F = ZuType<i, List>;
      m_seriesIndex = i;
      ZfFieldTC::Type<F::Code> raw = F::get(tuple);
      error = convert<F::Code>(df.seriesList()[i], offset, raw, staged.template p<i>());
    });
    if (error || m_stopRequested || m_failed) return rejectTuple(ZuMv(error));
    m_seriesIndex = NoSeries;
    if (!df.opened()) return rejectTuple(df.reopenError());
    ZuUnroll::all<List::N>([this, &df, &staged, &error, offset](auto pos) {
      if (error || m_failed) return;
      constexpr auto i = DataFrame::writeIndex(pos, firstField<O>());
      using F = ZuType<i, List>;
      using W = NativeWriter<F>;
      error = dispatch(i);
      if (error || m_failed) return;
      const auto &writer = m_writers[i].ref.template p<ZmRef<W>>();
      auto value = staged.template p<i>();
      bool ok;
      if constexpr (F::Code == ZfFieldTC::DateTime) ok = writer->writeTime(value);
      else ok = writer->write(value);
      if (!ok) error = conversionError(df.seriesList()[i], offset, "tuple append failed");
      else m_partial = true;
    });
    const bool notify = !error && !m_failed && df.following();
    auto values = ZtScratch(Values, notify ? List::N : 0);
    if (notify) ZuUnroll::all<List::N>([&values, &staged](auto i) {
      auto value = staged.template p<i>();
      if constexpr (ZuType<i, List>::Code == ZfFieldTC::DateTime)
	values.push(SeriesValue{TimeSeries::decimalOffset(value)});
      else values.push(SeriesValue{value});
    });
    return finishAppend(offset, values, ZuMv(error));
  }

  DataFrame::Mapping	m_map;
  DataFrame::TimeFn	m_timeFn;
  DataFrame::ReadyFn	m_ready;
  ErrorFn		m_error;
  Writers		m_writers;
  DFWriteContext	m_context;
  ZmRef<DFWriter>	m_attempt;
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
  SeriesIndex		m_time = NoSeries;
  SeriesIndex		m_seriesIndex = NoSeries;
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

template <typename Object> class FrameWriter {
public:
  FrameWriter(ZmRef<DFWriter> writer, const ZfVSchema *schema) :
    m_writer{ZuMv(writer)}, m_schema{schema}
  {
    if constexpr (DFWriter::fixedFields<Object>())
      m_native = m_writer && m_writer->bindNative<Object>(schema);
  }
  FrameWriter() = default;
  FrameWriter(FrameWriter &&) = default;
  FrameWriter &operator =(FrameWriter &&w) {
    stop();
    m_writer = ZuMv(w.m_writer);
    m_schema = w.m_schema;
    m_native = w.m_native;
    return *this;
  }
  ~FrameWriter() { stop(); }
  explicit operator bool() const { return bool(m_writer); }
  bool stopped() const { return !m_writer || m_writer->stopped(); }
  bool failed() const { return m_writer && m_writer->failed(); }

  bool write(const Object &tuple) {
    if (!m_writer) return false;
    if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
      return m_writer->write(tuple.schema, &tuple);
    else {
      if constexpr (DFWriter::fixedFields<Object>())
	if (m_native) return m_writer->writeNative(m_schema, tuple);
      return m_writer->write(m_schema, &tuple);
    }
  }
  void insertAt(Offset rank, const Object &tuple, DFWriter::InsertFn fn) {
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
  ZmRef<DFWriter>	m_writer;
  const ZfVSchema	*m_schema = nullptr;
  bool			m_native = false;
};

} // namespace Zdf

#endif /* Zdf_HH */

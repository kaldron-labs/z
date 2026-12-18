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

#include <zof/ZmHeap.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>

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
  Offset count() const { return m_series[0].end(); }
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

  void read(Offset first, ZuSpan<const ReadSeries>, DFReadDoneFn) const;
  void readBy(SeriesIndex, SeriesValue, ZuSpan<const ReadSeries>, DFReadDoneFn) const;
  void readTime(ZuDateTime, ZuSpan<const ReadSeries>, DFReadDoneFn) const;
  using LocateFn = ZmFn<void(Offset, LocateResult), ZmFnHeapID<"Zdf.Frame.LocateFn">>;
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

  bool write(const ZfVSchema *, ZuSpan<const WriteSeries>, ReadyFn, ErrorFn);
  bool recover(
    const ZfVSchema *, ZuSpan<const WriteSeries>, const DFWriteContext &, ReadyFn, ErrorFn);
  bool write(ZfVSchema *, ReadyFn, ErrorFn = {});
  bool write(ZfVSchema *, SeriesIndex, TimeFn, ReadyFn, ErrorFn);
  void scan(ZfVSchema *, Offset, Offset, ScanFn, DFReadDoneFn);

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
    DFReadDoneFn done, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  void read(
    Offset first, Offset count, typename Callbacks<O>::Tuple fn,
    DFReadDoneFn done)
  {
    return read(objectSchema<O>(), first, count,
      tupleFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void read(
    SeriesIndex external, Offset first, Offset count, typename Callbacks<O>::Timed fn,
    DFReadDoneFn done)
  {
    return read(objectSchema<O>(), first, count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  void readBy(
    ZfVSchema *, SeriesIndex index, SeriesValue key, Offset count, ObjectFn,
    DFReadDoneFn done, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  void readBy(
    SeriesIndex index, SeriesValue key, Offset count, typename Callbacks<O>::Tuple fn,
    DFReadDoneFn done)
  {
    return readBy(objectSchema<O>(), index, ZuMv(key), count,
      tupleFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void readBy(
    SeriesIndex external, SeriesIndex index, SeriesValue key, Offset count,
    typename Callbacks<O>::Timed fn, DFReadDoneFn done)
  {
    return readBy(objectSchema<O>(), index, ZuMv(key), count,
      timedFn<O>(external, ZuMv(fn)), ZuMv(done), external);
  }

  void readTime(
    ZfVSchema *, ZuDateTime time, Offset count, ObjectFn,
    DFReadDoneFn done, SeriesIndex external = NoSeries);
  template <typename O = ZfVTuple>
  void readTime(
    ZuDateTime time, Offset count, typename Callbacks<O>::Tuple fn,
    DFReadDoneFn done)
  {
    return readTime(objectSchema<O>(), time, count,
      tupleFn<O>(ZuMv(fn)), ZuMv(done));
  }
  template <typename O>
  void readTime(
    SeriesIndex external, ZuDateTime time, Offset count, typename Callbacks<O>::Timed fn,
    DFReadDoneFn done)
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
    template <typename T> using Column = ZuVArray<T, false>;
    using View = ZuUnion<
      void, Column<ZuCSpan>, Column<ZuBSpan>,
      Column<int8_t>, Column<uint8_t>, Column<int16_t>, Column<uint16_t>,
      Column<int32_t>, Column<uint32_t>, Column<int64_t>, Column<uint64_t>,
      Column<int128_t>, Column<uint128_t>, Column<double>, Column<ZuDecimal>,
      Column<ZuTime>, Column<ZuDateTime>>;
    struct Field {
      using Refresh = Offset (*)(Field &, const void *);
      using Get = Event (*)(
	const Field &, const SeriesInfo &, const void *, Offset, Offset, SeriesValue &);
      using Set = bool (*)(const Field &, void *, SeriesValue, ZuDateTime);
      const ZfVField	*field = nullptr;
      unsigned		slot = 0;
      Get		get = nullptr;
      Set		set = nullptr;
      Refresh		refresh = nullptr;
      View		view;
    };
    using Fields = ZtArray<Field, ZtArrayHeapID<"Zdf.Mapping.Fields">>;
    using Selection = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.Mapping.Selection">>;

    ZmRef<DataFrame>	m_df;
    ZfVSchema		*m_schema;
    Fields		m_fields;
    Selection		m_selection;
    Event		m_error;

    Mapping(DataFrame *, ZfVSchema *, bool writing, SeriesIndex time);
    Mapping(DataFrame *, const ZfVSchema *, ZuSpan<const WriteSeries>, WriteLayout &);
    Event refresh(const void *, Offset, Offset, SeriesIndex &);
    void release();
    Event populate(
      ZuSpan<const ReadSeries>, unsigned, ZuSpan<const SeriesValue>, void *, ZuDateTime &) const;

    const DataFrame &frame() const { return *m_df; }
    const Field &field(unsigned i) const { return m_fields[i]; }
    template <unsigned Code> static void bindField(Field &);
    template <unsigned Code, bool Bool = false>
    static Event get(
      const Field &, const SeriesInfo &, const void *, Offset, Offset, SeriesValue &);
  };
  class ReadContext;

  static FollowCtrl::DeliverFn deliverFn(Mapping &, ObjectFn);
  ZmRef<FollowCtrl> follow_(Offset, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followBy_(SeriesIndex, SeriesValue, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followTime_(ZuDateTime, ZmRef<FollowCtrl>, CaughtUpFn, ErrorFn);

  DataFrame(Store *, Shard, FrameKey, FrameString);
  using Waiting = ZtArray<TaskFn, ZtArrayHeapID<"Zdf.Read.Waiting">>;
  mutable Waiting	m_waiting;
  void readUntil(Offset, Offset, ZuSpan<const ReadSeries>, DFReadDoneFn, ReadBatch &) const;
  SeriesList &editSeries() { return m_series; }
  void metadata(ZuSemVer version, ZuDateTime epoch) { m_version = version; m_epoch = epoch; }
  void frameValues(const ZfVField *id, ZuPtr<ZfVTuple> values) {
    m_idField = id;
    m_constants = ZuMv(values);
  }
  void invalidate();
  using SaveStartsFn = ZmFn<void(bool), ZmFnHeapID<"Zdf.Frame.SaveStarts">>;
  void saveStarts(Starts, SaveStartsFn);
  bool acquire(
    const ZfVSchema *, ZuSpan<const WriteSeries>, const DFWriteContext *, ReadyFn, ErrorFn);
  void edited(bool);
  bool needsRepair() const;
  void editFailed(const Event &);
  void failUsers(const Event &);
  void indexSeries();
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
  using Slots = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.SeriesSlots">>;
  Slots			m_slots;
  FollowCtrl		*m_readers = nullptr;
  Dispatch		*m_dispatch = nullptr;
  bool			m_writing = false;
  bool			m_editing = false;
  mutable bool		m_repair = false;
  bool			m_failed = false;
};

class ZdfAPI DFWriter : public ZmHeap<DFWriter>, public ZmObject {
friend inline ZuStringT<"Zdf.DFWriter"> ZmHeapID(DFWriter *);
friend DataFrame;
template <typename> friend class FrameWriter;

public:
  using DoneFn = ZmFn<void(const DFWriteContext &), ZmFnHeapID<"Zdf.DFWriter.DoneFn">>;
  bool submit(const void *, Offset first, Offset count, DoneFn);
  bool insertAt(Offset rank, const void *, Offset row, DoneFn);
  bool retry(const void *, Offset first, Offset count, DoneFn);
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
    ZmRef<SymSeries::Writer>, ZmRef<StrSeries::Writer>, ZmRef<ByteSeries::Writer>>;
  struct BoundWriter {
    using Write = bool (*)(const WriterRef &, const SeriesValue &);
    WriterRef	ref;
    Write	write;
    bool	completed = false;
  };
  using Writers = ZtArray<BoundWriter, ZtArrayHeapID<"Zdf.Writers">>;
  using Values = ZtArray<SeriesValue, ZtArrayHeapID<"Zdf.Writer.Values">>;
  using DirectInputs = ZtArray<BArray, ZtArrayHeapID<"Zdf.Writer.DirectInputs">>;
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
  bool valid() const;
  bool skip(SeriesIndex) const;
  Event dispatch(SeriesIndex);
  void accept(bool inserted);
  bool attempt(const void *, Offset, Offset, DoneFn, bool, Offset);
  void pump();
  void position();
  void insert();
  void clearPosition();
  bool append(Offset, Values &);
  void fail(Event);
  void fail(SeriesIndex, Event);
  Event prepare(const void *, Offset, Values &, DirectInputs &, Offset row = 0);
  Event commitLabels();
  void clearLabels(Values * = nullptr);
  Event appendTuple(Offset, const Values &);
  void bindDirect(Values &, DirectSlots &, Offset);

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
  Offset		m_source = 0;
  Offset		m_submitted = 0;
  Offset		m_accepted = 0;
  Offset		m_completed = 0;
  SeriesIndex		m_time = NoSeries;
  SeriesIndex		m_seriesIndex = NoSeries;
  bool			m_recover = false;
  bool			m_resume = false;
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
    m_writer{ZuMv(writer)}, m_schema{schema} { }
  FrameWriter() = default;
  FrameWriter(FrameWriter &&) = default;
  FrameWriter &operator =(FrameWriter &&w) {
    stop();
    m_writer = ZuMv(w.m_writer);
    m_schema = w.m_schema;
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
    else return m_writer->write(m_schema, &tuple);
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
};

} // namespace Zdf

#endif /* Zdf_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Runtime dataframes and row bindings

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

#include <zof/ZfTuple.hh>

#include <zof/ZdfRead.hh>
#include <zof/ZdfSeries.hh>
#include <zof/ZdfString.hh>

namespace Zdf {

class Store;
class RowBinding;
class DFWriter;

class ZdfAPI DataFrame : public ZmHeap<DataFrame>, public ZmObject {
friend inline ZuStringT<"Zdf.DataFrame"> ZmHeapID(DataFrame *);
friend class Store;
friend class RowBinding;
friend class DFWriter;
friend class FollowCtrl;
template <typename> friend class Series;

public:
  struct Codec {
    using T = SeriesType::T;
    enum {
      Plain = SeriesType::Decimal, Delta = SeriesType::DecimalDelta,
      Delta2 = SeriesType::DecimalDelta2, Float = SeriesType::Float, Time = SeriesType::Time,
      Int = SeriesType::Int, IntDelta = SeriesType::IntDelta, IntDelta2 = SeriesType::IntDelta2,
      String = SeriesType::String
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
    ZmRef<StringSeries>>;

  struct Column {
    const ZfVField	*field = nullptr;
    unsigned		slot = 0;
    Codec::T		codec = Codec::Plain;
    bool		primary = false;
    SeriesRef		series;
    Offset		start = 0;

    unsigned valueType() const;
    Offset end() const;
  };

  using Columns = ZtArray<Column, ZtArrayHeapID<"Zdf.Columns">>;

  static Event describe(const ZfVSchema *, Columns &);
  static bool compatible(const Column &, const Column &);

  ~DataFrame();
#ifdef ZmObject_DEBUG
  bool deref(const void *referrer = nullptr) const;
#else
  bool deref() const;
#endif
  void run(ZmFn<void()> fn) const;
  void invoke(ZmFn<void()> fn) const;
  bool invoked() const;
  bool opened() const;
  Event reopenError() const;

  const FrameString &key() const { return m_key; }
  const FrameKey &frameKey() const { return m_frameKey; }
  const ZfVTuple *constants() const { return m_constants; }
  const ZfVField *idField() const { return m_idField; }
  Shard shard() const { return m_shard; }
  ZuSemVer version() const { return m_version; }
  ZuTime epoch() const { return m_epoch; }
  ZfFactory *factory() { return &m_factory; }
  const ZfVSchema *schema() const { return &m_factory; }
  const Columns &columns() const { return m_columns; }
  Offset count() const { return m_editEnd == MaxOffset ? m_columns[0].end() : m_editEnd; }
  Offset start(SeriesIndex index) const { return m_columns[index].start; }
  SeriesIndex seriesIndex(ZuCSpan id) const;
  // A component reference retains the series independently of the frame.
  SeriesRef series(SeriesIndex i) const {
    return i < m_columns.length() ? m_columns[i].series : SeriesRef{};
  }
  template <typename S> ZmRef<S> series(SeriesIndex i) const {
    if (i >= m_columns.length()) return {};
    const auto &entry = m_columns[i].series;
    if (entry.template is<ZmRef<S>>()) return entry.template p<ZmRef<S>>();
    return {};
  }

  ZmRef<RowBinding> bind(ZfVSchema *schema);
  ZmRef<RowBinding> bindTime(ZfVSchema *schema, SeriesIndex index);
  ZmRef<RowBinding> project(ZfVSchema *schema);
  template <typename Schema> auto bind(Schema *schema);
  template <typename Schema> auto bindTime(Schema *schema, SeriesIndex index);
  template <typename Schema> auto project(Schema *schema);

  void read(Offset first, ZuSpan<const ReadColumn>, ReadDoneFn) const;
  void readBy(SeriesIndex, ColumnValue, ZuSpan<const ReadColumn>, ReadDoneFn) const;
  void readTime(ZuTime, ZuSpan<const ReadColumn>, ReadDoneFn) const;
  using FindFn = ZmFn<void(Offset, LookupResult)>;
  void locate(SeriesIndex, ColumnValue, FindFn) const;
  void locateTime(ZuTime, FindFn) const;
  ZmRef<FollowCtrl> follow(
    Offset first, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followBy(
    SeriesIndex, ColumnValue, ZuSpan<const SeriesIndex>,
    RowFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followTime(
    ZuTime, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});

private:
  DataFrame(Store *, Shard, FrameKey, FrameString);
  void readUntil(Offset, Offset, ZuSpan<const ReadColumn>, ReadDoneFn, ReadBatch &) const;
  Columns &editColumns() { return m_columns; }
  void metadata(ZuSemVer version, ZuTime epoch) { m_version = version; m_epoch = epoch; }
  void frameValues(const ZfVField *id, ZuPtr<ZfVTuple> values) {
    m_idField = id;
    m_constants = ZuMv(values);
  }
  void invalidate();
  void saveStarts(Starts, ZmFn<void(bool)>);
  void editFailed(const Event &);
  Event editingError() const;
  Event pinRead(ReadDoneFn &) const;
  void unpinRead() const;
  void inserted(Offset);
  void resumeReaders();
  void failUsers(const Event &);
  void indexColumns();
  void notify(Offset, ZuSpan<const ColumnValue>);
  bool following() const { return m_readers; }
  void appending(bool value) { m_appending = value; }
  struct Dispatch {
    Dispatch			*prev;
    FollowCtrl			*next;
    Offset			offset;
    ZuSpan<const ColumnValue>	row;
  };
  static void drain(Dispatch *);

  Store			*m_store;
  uint64_t		m_generation;
  Shard			m_shard;
  FrameKey		m_frameKey;
  FrameString		m_key;
  ZuSemVer		m_version;
  ZuTime		m_epoch;
  ZfFactory		m_factory;
  ZuPtr<ZfVTuple>	m_constants;
  const ZfVField	*m_idField = nullptr;
  Columns		m_columns;
  using Slots = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.SeriesSlots">>;
  Slots			m_slots;
  FollowCtrl		*m_readers = nullptr;
  Dispatch		*m_dispatch = nullptr;
  mutable unsigned	m_reads = 0;
  mutable ZmFn<void()>	m_editPending;
  Offset		m_editEnd = MaxOffset;
  bool			m_appending = false;
  bool			m_editMutating = false;
  bool			m_failed = false;
};

class OwnedObject {
public:
  OwnedObject() = default;
  OwnedObject(DataFrame *frame, ZfVSchema *schema) :
    m_frame{frame}, m_schema{schema}, m_object{schema->alloc()} { }
  OwnedObject(OwnedObject &&o) :
    m_frame{ZuMv(o.m_frame)}, m_schema{o.m_schema}, m_object{o.m_object} {
    o.m_object = nullptr;
  }
  OwnedObject &operator =(OwnedObject &&o) {
    if (this != &o) {
      if (m_object) m_schema->free(m_object);
      m_frame = ZuMv(o.m_frame);
      m_schema = o.m_schema;
      m_object = o.m_object;
      o.m_object = nullptr;
    }
    return *this;
  }
  ~OwnedObject() { if (m_object) m_schema->free(m_object); }
  void *ptr() const { return m_object; }

private:
  ZmRef<DataFrame>	m_frame;
  ZfVSchema		*m_schema = nullptr;
  void			*m_object = nullptr;
};

template <typename Object> class OwnedRow {
public:
  OwnedRow() = default;
  explicit OwnedRow(OwnedObject o) : m_object{ZuMv(o)} { }
  Object *ptr() const { return static_cast<Object *>(m_object.ptr()); }
  Object *operator ->() const { return ptr(); }
  Object &operator *() const { return *ptr(); }
  explicit operator bool() const { return bool(ptr()); }
private:
  OwnedObject	m_object;
};

class ZdfAPI RowBinding : public ZmHeap<RowBinding>, public ZmObject {
friend inline ZuStringT<"Zdf.RowBinding"> ZmHeapID(RowBinding *);
friend class DFWriter;

public:
  using RowFn = ZmFn<void(Offset, ZuTime, const void *)>;
  using ScanFn = ZmFn<Event(Offset, ZuTime, const void *)>;
  using OwnedFn = ZmFn<void(Offset, ZuTime, OwnedObject)>;
  using TimeFn = ZmFn<ZuTime(const void *)>;
  using ReadyFn = ZmFn<void(ZmRef<DFWriter>)>;

  RowBinding(DataFrame *, ZfVSchema *, bool project, SeriesIndex timeIndex, bool externalTime);
  bool valid() const { return !m_error; }
  bool write(TimeFn, ReadyFn, ErrorFn);
  void read(Offset, Offset, RowFn, ReadDoneFn);
  void scan(Offset, Offset, ScanFn, ReadDoneFn);
  void readOwned(Offset, Offset, OwnedFn, ReadDoneFn);
  void readBy(SeriesIndex, ColumnValue, Offset, RowFn, ReadDoneFn);
  void readTime(ZuTime, Offset, RowFn, ReadDoneFn);
  ZmRef<FollowCtrl> follow(Offset, RowFn, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followBy(SeriesIndex, ColumnValue, RowFn, CaughtUpFn, ErrorFn);
  ZmRef<FollowCtrl> followTime(ZuTime, RowFn, CaughtUpFn, ErrorFn);

private:
  struct Field {
    using Get = ColumnValue (*)(const Field &, const void *);
    using Set = bool (*)(const Field &, void *, ColumnValue, ZuTime);
    const ZfVField	*field = nullptr;
    unsigned		slot = 0;
    Get			get = nullptr;
    Set			set = nullptr;
    bool		readable = false;
  };
  using Fields = ZtArray<Field, ZtArrayHeapID<"Zdf.Binding.Fields">>;
  using Selection = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.Binding.Selection">>;
  using Positions = ZtArray<unsigned, ZtArrayHeapID<"Zdf.Binding.UInt128">>;

  const DataFrame &frame() const { return *m_df; }
  const Field &field(unsigned i) const { return m_fields[i]; }
  const Positions &checkedFields() const { return m_checkedFields; }
  template <unsigned Code> static void bindField(Field &);
  class ReadContext;
  using DecodeFn = ZmFn<Event(Offset, RowView)>;
  void read_(Offset first, Offset end, Offset count, DecodeFn, ReadDoneFn, bool pinned = false);
  DecodeFn decode(RowFn);
  Event populate(RowView, void *, ZuTime &) const;
  Event deliver(Offset, RowView, const RowFn &) const;

  ZmRef<DataFrame>	m_df;
  ZfVSchema		*m_schema;
  Fields		m_fields;
  Selection		m_selection;
  Positions		m_checkedFields;
  Event			m_error;
  SeriesIndex		m_timeIndex;
  bool			m_project;
  bool			m_writable = true;
  bool			m_readable = true;
};

class ZdfAPI DFWriter : public ZmHeap<DFWriter>, public ZmObject {
friend inline ZuStringT<"Zdf.DFWriter"> ZmHeapID(DFWriter *);
friend class RowBinding;
template <typename> friend class FrameWriter;

public:
  using InsertFn = ZmFn<void(LookupResult), ZmFnHeapID<"Zdf.Insert.Row">>;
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
    ZmRef<StringSeries::Writer>>;
  struct BoundWriter {
    using Write = bool (*)(const WriterRef &, const ColumnValue &);
    WriterRef	ref;
    Write	write;
  };
  using Writers = ZtArray<BoundWriter, ZtArrayHeapID<"Zdf.Writers">>;
  using CheckedValues = ZtArray<int128_t, ZtArrayHeapID<"Zdf.Writer.UInt128">>;

  using Values = ZtArray<ColumnValue, ZtArrayHeapID<"Zdf.Writer.Values">>;
  struct Label {
    using Pending = StringSeries::Pending;
    Pending		  pending;
    unsigned		  index;
  };
  using Labels = ZtArray<Label, ZtArrayHeapID<"Zdf.Writer.Labels">>;

  DFWriter(RowBinding *, RowBinding::TimeFn, RowBinding::ReadyFn, ErrorFn);
  bool start();
  void ready();
  void fail(Event);
  void fail(SeriesIndex, Event);
  Event prepare(const void *, Offset, Values &);
  Event commitLabels();
  void clearLabels(Values * = nullptr);
  Event appendRow(const void *, Offset, Values &);
  bool appendTime(unsigned, ZuTime, ColumnValue *);
  void appendError(unsigned, Offset);

  template <typename Field>
  using NativeSeries = ZuBool<bool(Field::vprops() & ZfVFieldProp::Series())>;

  template <typename Field>
  using NativeString = ZuBool<Field::Code == ZfFieldTC::String>;

  template <typename Field>
  static constexpr auto nativeProps() { return Field::vprops() | Field::Type::vprops(); }

  template <typename Field, typename Base>
  using NativeCodec = ZuIf<bool(nativeProps<Field>() & ZfVFieldProp::Delta2()),
    DeltaDecoder<DeltaDecoder<Base>>, ZuIf<bool(nativeProps<Field>() & ZfVFieldProp::Delta()),
      DeltaDecoder<Base>, Base>>;

  template <typename O>
  bool writeNative(const ZfVSchema *schema, const O &row) {
    using Fields = ZuTypeGrep<NativeSeries, ZuActiveFields<O>>;
    if constexpr (ZuTypeGrep<NativeString, Fields>::N)
      return write(schema, &row);
    else
      return writeNumeric<Fields>(schema, row);
  }

  template <typename Fields, typename O>
  bool writeNumeric(const ZfVSchema *schema, const O &row) {
    auto &df = *m_binding->m_df;
    ZmAssert(df.invoked());
    if (m_stopped || m_inserting || m_stopRequested || m_failed ||
	!df.opened() || df.m_appending || df.m_editEnd != MaxOffset ||
	df.m_readers || m_timeFn || m_binding->checkedFields())
      return write(schema, &row);

    namespace TC = ZfFieldTC;
    ZmRef<DFWriter> self{this};
    const auto offset = df.count();
    df.m_appending = true;
    bool ok = true;
    unsigned failed = NoSeries;
    ZuUnroll::all<Fields::N>([this, &row, &ok, &failed](auto i) {
      if (!ok) return;
      if (m_stopped) { ok = false; return; }
      using Field = ZuType<i, Fields>;
      if constexpr (Field::Code == TC::Time) {
	ok = appendTime(i, Field::get(row), nullptr);
      } else if constexpr (Field::Code >= TC::Int8 && Field::Code <= TC::Decimal) {
	auto raw = TC::VType<Field::Code>(Field::get(row));
	if (m_stopped) { ok = false; return; }
	const WriterRef &writer = m_writers[i].ref;
	if constexpr (Field::Code == TC::Float) {
	  ok = writer.p<ZmRef<Writer<FloatDecoder>>>()->write(raw);
	} else if constexpr (Field::Code == TC::Decimal) {
	  using Codec = NativeCodec<Field, DecimalDecoder>;
	  ok = writer.p<ZmRef<Writer<Codec>>>()->write(raw);
	} else {
	  using Codec = NativeCodec<Field, IntDecoder>;
	  auto value = ZuNull(raw) ? ZuCmp<int128_t>::null() : int128_t(raw);
	  ok = writer.p<ZmRef<Writer<Codec>>>()->write(value);
	}
      }
      if (!ok && !m_stopped) failed = i;
    });
    df.m_appending = false;
    if (failed != NoSeries) appendError(failed, offset);
    return ok;
  }

  ZmRef<RowBinding>	m_binding;
  RowBinding::TimeFn	m_timeFn;
  RowBinding::ReadyFn	m_ready;
  ErrorFn		m_error;
  Writers		m_writers;
  CheckedValues		m_checkedValues;
  Labels		m_labels;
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
    m_writer{ZuMv(writer)}, m_schema{schema} {
    if constexpr (ZfReflected<Object>{}) m_native = schema == ZfSchema<Object>::instance();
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
  FrameWriter *operator ->() { return this; }
  bool stopped() const { return !m_writer || m_writer->stopped(); }
  bool failed() const { return m_writer && m_writer->failed(); }

  bool write(const Object &row) {
    if (!m_writer) return false;
    if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
      return m_writer->write(row.schema, &row);
    else {
      if constexpr (ZfReflected<Object>{})
	if (m_native) return m_writer->writeNative(m_schema, row);
      return m_writer->write(m_schema, &row);
    }
  }
  void insertAt(Offset rank, const Object &row, DFWriter::InsertFn fn) {
    if (!m_writer) { fn(ZeEXCEPT(Error, "Zdf", "writer is closed")); return; }
    if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
      m_writer->insertAt(rank, row.schema, &row, ZuMv(fn));
    else
      m_writer->insertAt(rank, m_schema, &row, ZuMv(fn));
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

template <typename Object, bool Time = false> class Binding {
public:
  using Writer = FrameWriter<Object>;
  using ReadyFn = ZmFn<void(Writer)>;
  using TimeFn = ZmFn<ZuTime(const Object &)>;
  using OwnedFn = ZuIf<
    Time, ZmFn<void(Offset, ZuTime, OwnedRow<Object>)>,
    ZmFn<void(Offset, OwnedRow<Object>)>>;
  using RowFn = ZuIf<
    Time, ZmFn<void(Offset, ZuTime, const Object &)>,
    ZmFn<void(Offset, const Object &)>>;

  Binding(DataFrame *df, ZfVSchema *schema, bool project, SeriesIndex timeIndex) :
    m_binding{new RowBinding{df, schema, project, timeIndex, Time}}, m_schema{schema} { }
  explicit operator bool() const { return m_binding->valid(); }

  bool write(ReadyFn ready, ErrorFn error = {}) {
    return write_({}, ZuMv(ready), ZuMv(error));
  }
  bool write(TimeFn provider, ReadyFn ready, ErrorFn error) {
    return write_([provider = ZuMv(provider)](const void *o) {
      return provider(*static_cast<const Object *>(o));
    }, ZuMv(ready), ZuMv(error));
  }
  void read(Offset first, Offset count, RowFn row, ReadDoneFn done) {
    m_binding->read(first, count, wrap(ZuMv(row)), ZuMv(done));
  }
  void readOwned(Offset first, Offset count, OwnedFn row, ReadDoneFn done) {
    m_binding->readOwned(first, count, [row = ZuMv(row)](
      Offset offset, ZuTime time, OwnedObject o
    ) {
      if constexpr (Time) row(offset, time, OwnedRow<Object>{ZuMv(o)});
      else row(offset, OwnedRow<Object>{ZuMv(o)});
    }, ZuMv(done));
  }
  void readBy(SeriesIndex index, ColumnValue key, Offset count, RowFn row, ReadDoneFn done) {
    m_binding->readBy(index, ZuMv(key), count, wrap(ZuMv(row)), ZuMv(done));
  }
  void readTime(ZuTime time, Offset count, RowFn row, ReadDoneFn done) {
    m_binding->readTime(time, count, wrap(ZuMv(row)), ZuMv(done));
  }
  ZmRef<FollowCtrl> follow(
    Offset first, RowFn row, CaughtUpFn caughtUp = {}, ErrorFn error = {}) {
    return m_binding->follow(first, wrap(ZuMv(row)), ZuMv(caughtUp), ZuMv(error));
  }
  ZmRef<FollowCtrl> followBy(
    SeriesIndex index, ColumnValue value,
    RowFn row, CaughtUpFn caughtUp = {}, ErrorFn error = {}) {
    return m_binding->followBy(
      index, ZuMv(value), wrap(ZuMv(row)), ZuMv(caughtUp), ZuMv(error));
  }
  ZmRef<FollowCtrl> followTime(
    ZuTime time, RowFn row, CaughtUpFn caughtUp = {}, ErrorFn error = {}) {
    return m_binding->followTime(time, wrap(ZuMv(row)), ZuMv(caughtUp), ZuMv(error));
  }

private:
  bool write_(RowBinding::TimeFn provider, ReadyFn ready, ErrorFn error) {
    return m_binding->write(ZuMv(provider),
      [ready = ZuMv(ready), schema = m_schema](ZmRef<DFWriter> writer) {
	ready(Writer{ZuMv(writer), schema});
      }, ZuMv(error));
  }
  static RowBinding::RowFn wrap(RowFn fn) {
    return [fn = ZuMv(fn)](Offset offset, ZuTime time, const void *row) {
      const auto &o = *static_cast<const Object *>(row);
      if constexpr (Time) fn(offset, time, o);
      else fn(offset, o);
    };
  }
  ZmRef<RowBinding>	m_binding;
  ZfVSchema		*m_schema;
};

template <typename Schema> auto DataFrame::bind(Schema *schema) {
  return Binding<typename Schema::Object>{this, schema, false, ~SeriesIndex(0)};
}
template <typename Schema> auto DataFrame::bindTime(Schema *schema, SeriesIndex index) {
  return Binding<typename Schema::Object, true>{this, schema, false, index};
}
template <typename Schema> auto DataFrame::project(Schema *schema) {
  return Binding<typename Schema::Object>{this, schema, true, ~SeriesIndex(0)};
}

} // namespace Zdf

#endif /* Zdf_HH */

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

#include <zof/ZmHeap.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>

#include <zof/ZfTuple.hh>

#include <zof/ZdfRead.hh>
#include <zof/ZdfSeries.hh>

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

public:
  struct Codec {
    using T = SeriesType::T;
    enum {
      Plain = SeriesType::Decimal, Delta = SeriesType::DecimalDelta,
      Delta2 = SeriesType::DecimalDelta2, Float = SeriesType::Float, Time = SeriesType::Time,
      Int = SeriesType::Int, IntDelta = SeriesType::IntDelta, IntDelta2 = SeriesType::IntDelta2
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
    ZmRef<Series<DeltaDecoder<DeltaDecoder<IntDecoder>>>>>;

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

  const FrameString &key() const { return m_key; }
  Shard shard() const { return m_shard; }
  ZuSemVer version() const { return m_version; }
  ZuTime epoch() const { return m_epoch; }
  ZfFactory *factory() { return &m_factory; }
  const ZfVSchema *schema() const { return &m_factory; }
  const Columns &columns() const { return m_columns; }
  Offset count() const { return m_columns[0].end(); }
  Offset start(SeriesIndex index) const { return m_columns[index].start; }
  SeriesIndex seriesIndex(ZuCSpan id) const;
  class AnySeries : public SeriesRef {
  public:
    AnySeries(const DataFrame *df, const SeriesRef &series) : SeriesRef{series}, m_frame{df} { }
  private:
    ZmRef<const DataFrame>	m_frame;
  };
  AnySeries series(SeriesIndex i) const {
    return {this, i < m_columns.length() ? m_columns[i].series : SeriesRef{}};
  }

  template <typename S> struct SeriesHandle {
    ZmRef<const DataFrame>	frame;
    ZmRef<S>			ref;
    S *operator ->() const { return ref.ptr(); }
    explicit operator bool() const { return bool(ref); }
  };
  template <typename S> SeriesHandle<S> series(SeriesIndex i) const {
    if (i >= m_columns.length()) return {};
    const auto &entry = m_columns[i].series;
    if (entry.template is<ZmRef<S>>()) return {this, entry.template p<ZmRef<S>>()};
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
  ZmRef<FollowCtrl> follow(
    Offset first, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followBy(
    SeriesIndex, ColumnValue, ZuSpan<const SeriesIndex>,
    RowFn, CaughtUpFn = {}, ErrorFn = {});
  ZmRef<FollowCtrl> followTime(
    ZuTime, ZuSpan<const SeriesIndex>, RowFn, CaughtUpFn = {}, ErrorFn = {});

private:
  DataFrame(Store *, Shard, FrameString);
  void readUntil(Offset, Offset, ZuSpan<const ReadColumn>, ReadDoneFn) const;
  void locate(SeriesIndex, ColumnValue, ZmFn<void(Offset, LookupResult)>) const;
  void locateTime(ZuTime, ZmFn<void(Offset, LookupResult)>) const;
  Columns &editColumns() { return m_columns; }
  void metadata(ZuSemVer version, ZuTime epoch) { m_version = version; m_epoch = epoch; }
  void indexColumns();
  void notify(Offset, ZuSpan<const ColumnValue>);
  struct Dispatch {
    Dispatch			*prev;
    FollowCtrl			*next;
    Offset			offset;
    ZuSpan<const ColumnValue>	row;
  };
  static void drain(Dispatch *);

  Store			*m_store;
  Shard			m_shard;
  FrameString		m_key;
  ZuSemVer		m_version;
  ZuTime		m_epoch;
  ZfFactory		m_factory;
  Columns		m_columns;
  using Slots = ZtArray<SeriesIndex, ZtArrayHeapID<"Zdf.SeriesSlots">>;
  Slots			m_slots;
  FollowCtrl		*m_readers = nullptr;
  Dispatch		*m_dispatch = nullptr;
  bool			m_appending = false;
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
  using OwnedFn = ZmFn<void(Offset, ZuTime, OwnedObject)>;
  using TimeFn = ZmFn<ZuTime(const void *)>;
  using ReadyFn = ZmFn<void(ZmRef<DFWriter>)>;

  RowBinding(DataFrame *, ZfVSchema *, bool project, SeriesIndex timeIndex, bool externalTime);
  bool valid() const { return !m_error; }
  bool write(TimeFn, ReadyFn, ErrorFn);
  void read(Offset, Offset, RowFn, ReadDoneFn);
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

  const Positions &checkedFields() const { return m_checkedFields; }
  template <unsigned Code> static void bindField(Field &);
  class ReadContext;
  using DecodeFn = ZmFn<Event(Offset, RowView)>;
  void read_(Offset first, Offset end, Offset count, DecodeFn, ReadDoneFn);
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

public:
  bool write(const ZfVSchema *, const void *);
  bool stopped() const { return m_stopped; }
  bool failed() const { return m_failed; }
  void stop(StopFn = {});

private:
  using WriterRef = ZuUnion<
    ZmRef<Writer<DecimalDecoder>>,
    ZmRef<Writer<DeltaDecoder<DecimalDecoder>>>,
    ZmRef<Writer<DeltaDecoder<DeltaDecoder<DecimalDecoder>>>>,
    ZmRef<Writer<FloatDecoder>>,
    ZmRef<Writer<IntDecoder>>,
    ZmRef<Writer<DeltaDecoder<IntDecoder>>>,
    ZmRef<Writer<DeltaDecoder<DeltaDecoder<IntDecoder>>>>>;
  using Writers = ZtArray<WriterRef, ZtArrayHeapID<"Zdf.Writers">>;
  using CheckedValues = ZtArray<int128_t, ZtArrayHeapID<"Zdf.Writer.UInt128">>;

  DFWriter(RowBinding *, RowBinding::TimeFn, RowBinding::ReadyFn, ErrorFn);
  bool start();
  void ready();
  void fail(Event);
  void fail(SeriesIndex, Event);

  ZmRef<RowBinding>	m_binding;
  RowBinding::TimeFn	m_timeFn;
  RowBinding::ReadyFn	m_ready;
  ErrorFn		m_error;
  Writers		m_writers;
  CheckedValues		m_checkedValues;
  unsigned		m_pending = 0;
  uint64_t		m_pendingStop = 0;
  StopFn		m_stopFn;
  bool			m_stopped = false;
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
  FrameWriter *operator ->() { return this; }
  bool stopped() const { return !m_writer || m_writer->stopped(); }
  bool failed() const { return m_writer && m_writer->failed(); }

  bool write(const Object &row) {
    if (!m_writer) return false;
    if constexpr (ZuIsBase<Object, ZfVTuple>{} || ZuIsSame<Object, ZfVTuple>{})
      return m_writer->write(row.schema, &row);
    else
      return m_writer->write(m_schema, &row);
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

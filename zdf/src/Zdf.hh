//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Frame

// Data d;
// ...
// DataFrame df{Data::fields(), "d"};
// ...
// auto w = df.writer();
// ZuTime time{ZuTime::Now};
// w.write(&d);
// ...
// AnyReader index, reader;
// ...
// df.find(index, 0, df.nsecs(time));	// index time to offset // FIXME
// df.seek(reader, N, index.offset());	// seek reader to offset
// ...
// ZuFixed nsecs, value;
// index.read(nsecs);
// ZuTime then = df.time(nsecs);
// reader.read(value);

#ifndef Zdf_HH
#define Zdf_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuSeq.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuUnroll.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZdfTypes.hh>
#include <zof/ZdfSchema.hh>
#include <zof/ZdfCompress.hh>
#include <zof/ZdfSeries.hh>

namespace Zdf {

// wrapper for type together with time index flag
template <typename O_, bool TimeIndex_>
struct WrapType {
  using O = O_;
  enum { TimeIndex = TimeIndex_ };
};

// synthetic field returning time now, used if TimeIndex is set
using TimeType = ZfFieldType_Time<ZuTime, ZuTypeList<ZuFieldProp::NDP<9>>>;
template <typename O_>
struct TimeField_ {
  using O = O_;
  using T = ZuTime;
  using Props = ZuTypeList<
    ZuFieldProp::NDP<9>,
    ZuFieldProp::Synthetic,
    ZuFieldProp::Series>;
  enum { ReadOnly = 1 };
  static constexpr const auto &id() { return "_time"; }
  static ZuTime get(const O &) { return Zm::now(); }
  template <typename P> static void set(O &, P &&) { }
};
template <typename O>
using TimeField = ZfField_Time<TimeField_<O>>;

// Zdf data-frames are comprised of series fields
template <typename Field>
using FieldFilter = ZuTypeIn<ZuFieldProp::Series, typename Field::Props>;
template <typename O, bool TimeIndex>
struct Fields_ {
  using T = ZuTypeGrep<FieldFilter, ZuActiveFields<O>>;
};
// if the data-frame is time-indexed, unshift a TimeField onto the field list
template <typename O>
struct Fields_<O, true> {
  using T = Fields_<O, false>::T::template Unshift<TimeField<O>>;
};
template <typename W>
using Fields = Fields_<typename W::O, W::TimeIndex>::T;

// map a field to its Decoder type
template <typename Field, typename Props = Field::Props>
using FieldDecoderFlags = ZuUnsigned<
  ((Field::Type::Code == ZfFieldTC::Float) ? 4 : 0) |
  (ZuTypeIn<ZuFieldProp::Delta2, Props>{} ? 2 : 0) |
  (ZuTypeIn<ZuFieldProp::Delta, Props>{} ? 1 : 0)>;
template <typename Field, unsigned = FieldDecoderFlags<Field>{},
  bool = Field::Type::Code == ZfFieldTC::Time>
struct FieldDecoder_;
template <typename Field>
struct FieldDecoder_<Field, 0U, false> { using T = Decoder; };
template <typename Field>
struct FieldDecoder_<Field, 1U, false> { using T = DeltaDecoder<>; };
template <typename Field>
struct FieldDecoder_<Field, 2U, false> { using T = DeltaDecoder<DeltaDecoder<>>; };
template <typename Field>
struct FieldDecoder_<Field, 4U, false> { using T = FloatDecoder; };
template <typename Field, unsigned Flags>
struct FieldDecoder_<Field, Flags, true> { using T = TimeSeries::Decoder; };
template <typename Field>
using FieldDecoder = FieldDecoder_<Field>::T;

// map a field to corresponding Series / Reader
template <typename Field, bool = Field::Type::Code == ZfFieldTC::Time>
struct FieldSeries_ { using T = Series<FieldDecoder<Field>>; };
template <typename Field>
struct FieldSeries_<Field, true> { using T = TimeSeries; };
template <typename Field> using FieldSeries = FieldSeries_<Field>::T;
template <typename Field> using FieldSeriesRef = ZmRef<FieldSeries<Field>>;
template <typename Field> using FieldValue = typename FieldSeries<Field>::Value;
template <typename ...Fields> using DFColumns = ZuTuple<ZuSpan<FieldValue<Fields>>...>;
template <typename ...Fields> using DFValues = ZuTuple<FieldValue<Fields>...>;
template <typename Field>
using TimeIndexField = ZuBool<
  Field::Code == ZfFieldTC::Time &&
  (ZuTypeIn<ZuFieldProp::Index, typename Field::Props>{} ||
   ZuTypeIn<ZuFieldProp::Synthetic, typename Field::Props>{})>;
template <typename Field> using FieldReader = Reader<FieldDecoder<Field>>;
template <typename Field>
using FieldRdrCtrl = FieldReader<Field>::Ctrl;

// move-only ZmRef<Writer>-derived smart pointer,
// with a RAII dtor that calls writer->stop()
template <typename Decoder>
class WrRef : public ZmRef<Writer<Decoder>> {
  WrRef(const WrRef &) = delete;
  WrRef &operator =(const WrRef &) = delete;

public:
  using Writer = Zdf::Writer<Decoder>;
  using Ref = ZmRef<Writer>;

  using Ref::operator Writer *;
  using Ref::operator ->;

  WrRef() = default;
  WrRef(WrRef &&h) : Ref{ZuMv(h)} { }
  WrRef &operator =(WrRef &&h) {
    stop_();
    Ref::operator =(ZuMv(h));
    return *this;
  }
  template <typename Arg>
  WrRef(Arg &&arg) : Ref{ZuFwd<Arg>(arg)} { }
  template <typename Arg>
  WrRef &operator =(Arg &&arg) {
    stop_();
    Ref::operator =(ZuFwd<Arg>(arg));
    return *this;
  }
  ~WrRef() { stop_(); }

private:
  void stop_() {
    if (auto ptr = this->ptr_()) ptr->stop();
  }
};

// map a field to corresponding WrRef
template <typename Field> using FieldWrRef = WrRef<FieldDecoder<Field>>;

// tuples of series and writer references given object type wrapper
template <typename W>
using SeriesRefs = ZuTypeApply<ZuTuple, ZuTypeMap<FieldSeriesRef, Fields<W>>>;
template <typename W>
using WrRefTuple = ZuTypeApply<ZuTuple, ZuTypeMap<FieldWrRef, Fields<W>>>;

template <typename O, bool TimeIndex> class DataFrame;

template <
  typename Field,
  typename Props = Field::Props,
  bool HasNDP = ZuFieldProp::HasNDP<Props>{}>
struct GetNDP_ {
  using T = ZuFieldProp::GetNDP<Props>;
};
template <typename Field, typename Props>
struct GetNDP_<Field, Props, false> {
  using T = ZuUnsigned<0>;
};
template <typename Field>
using GetNDP = GetNDP_<Field>::T;

// data frame writer
template <typename W>
class DFWriter : public ZmHeap<DFWriter<W>>, public ZmObject {
friend inline ZuStringT<"Zdb.DFWriter"> ZmHeapID(DFWriter *);

public:
  using O = W::O;
  enum { TimeIndex = W::TimeIndex };
  using DataFrame = Zdf::DataFrame<O, TimeIndex>;

protected:
friend DataFrame;

  using Fields = Zdf::Fields<W>;
  using WrRefs = WrRefTuple<W>;

  DFWriter() = default;
  DFWriter(ZmRef<DataFrame> df, ErrorFn errorFn) :
    m_df{ZuMv(df)}, m_errorFn{ZuMv(errorFn)} { }

public:
  DFWriter(DFWriter &&) = default;
  DFWriter &operator =(DFWriter &&) = default;
  ~DFWriter() = default;

  DFWriter(const DFWriter &) = delete;
  DFWriter &operator =(const DFWriter &) = delete;

  bool stopped() const { return m_stopped; }
  bool failed() const { return m_failed; }

private:
  template <unsigned I>
  auto writer() const { return m_wrRefs.template p<I>().ptr(); }

  template <unsigned I, typename WrRef>
  void writer(WrRef wrRef) {
    m_wrRefs.template p<I>(ZuMv(wrRef));
  }

public:
  void write(const O &o) {
    if constexpr (TimeIndex)
      write_(o, Zm::now());
    else
      write_(o, ZuTime{});
  }
  template <bool Enabled = TimeIndex, ZuIfT<Enabled && TimeIndex, int> = 0>
  void write(const O &o, ZuTime eventTime) { write_(o, eventTime); }

private:
  void write_(const O &o, ZuTime eventTime) {
    using namespace ZfFieldTC;

    if (m_stopped) return;
    ZmRef<DFWriter> ref{this};

    typename DataFrame::RowValues row;
    const bool notify = m_df->hasReaders();
    const auto offset = notify ? m_df->count() : Offset{};
    const bool appending = m_df->appending(true);
    bool aligned = true;
    bool completed = false;
    ZuUnroll::all<WrRefs::N>([
      this, &o, eventTime, &row, notify, offset, &aligned, &completed
    ](auto I) {
      if (m_stopped) return;
      enum { J = I };
      using Field = ZuType<J, Fields>;
      const auto &field = m_df->template seriesRef<J>();
      if (notify && field->count() != offset) aligned = false;
      bool ok = true;
      auto append = [this, &field, &row, notify, &ok](auto value) {
	if (notify) {
	  if constexpr (Field::Code == Float)
	    row.template p<J>() = value;
	  else
	    row.template p<J>() = ZuFixed{int64_t(value), GetNDP<Field>{}};
	}
	ok = writer<J>()->write(value);
	if (!ok)
	  fail(field->error("row append failed", field->count()));
      };
      if constexpr (Field::Code == Time) {
	ZuTime time;
	if constexpr (TimeIndex && J == 0)
	  time = eventTime;
	else
	  time = Field::get(o);
	int64_t value;
	if (!field->timeOffset(time, value)) {
	  fail(field->error("timestamp outside the representable epoch range", field->count()));
	  return;
	}
	append(value);
      } else if constexpr (Field::Code == Fixed) {
	append(Field::get(o).adjust(GetNDP<Field>{}));
      } else if constexpr (Field::Code == Decimal) {
	append(ZuFixed{Field::get(o), GetNDP<Field>{}}.adjust(GetNDP<Field>{}));
      } else if constexpr (
	  Field::Code == Float ||
	  Field::Code == Int8 ||
	  Field::Code == UInt8 ||
	  Field::Code == Int16 ||
	  Field::Code == UInt16 ||
	  Field::Code == Int32 ||
	  Field::Code == UInt32 ||
	  Field::Code == Int64 ||
	  Field::Code == UInt64) {
	append(Field::get(o));
      } else {
	aligned = false;
      }
      if constexpr (J + 1 == WrRefs::N) completed = ok;
    });
    m_df->appending(appending);
    if (completed && m_df->hasReaders())
      m_df->notifyRow(offset, notify && aligned ? &row : nullptr);
  }

public:
  void stop() {
    if (ZuUnlikely(m_stopped)) return;
    m_stopped = true;
    m_wrRefs = {}; // causes individual Writer::stop()
    m_errorFn = ErrorFn{};
  }

  void fail() {
    fail(ZeEXCEPT(Error, "Zdf",
      ([name = m_df->name(), offset = m_df->count()](auto &s) {
	s << name << ": row append failed at offset " << offset;
      })));
  }

  void fail(ZeException error) {
    if (ZuUnlikely(m_stopped)) return;
    m_failed = m_stopped = true;
    auto errorFn = ZuMv(m_errorFn);
    ZuUnroll::all<WrRefs::N>([this](auto I) {
      if (auto *writer = m_wrRefs.template p<I>().ptr()) writer->stop();
    });
    errorFn(ZuMv(error));
  }

private:
  ZmRef<DataFrame>	m_df;
  ErrorFn		m_errorFn;
  WrRefs		m_wrRefs;
  bool			m_stopped = false;
  bool			m_failed = false;
};

class Store;

template <typename O_, bool TimeIndex_ = false>
class DataFrame : public ZmObject {
public:
  using O = O_;
  enum { TimeIndex = TimeIndex_ };
private:
  using W = WrapType<O, TimeIndex>;
public:
  using Writer = DFWriter<W>;
  using ReadDoneFn = Reader<Decoder>::ReadDoneFn;
  using WriteFn = ZmFn<void(ZmRef<Writer>),
    ZmFnHeapID<"Zdf.DataFrame.WriteFn">>;

private:
friend Store;
friend Writer;

  using Fields = Zdf::Fields<W>;
  using SeriesRefs = Zdf::SeriesRefs<W>;
  using WrRefs = WrRefTuple<W>;
  using RowValues = ZuTypeApply<DFValues, Fields>;
  using TimeFields = typename ZuTypeGrep<TimeIndexField, Fields>::template Push<void>;

  DataFrame(Store *store, Shard shard, IDString name, SeriesRefs seriesRefs) :
    m_store{store}, m_shard{shard}, m_name{ZuMv(name)},
    m_seriesRefs{ZuMv(seriesRefs)} { }

  template <unsigned I>
  const auto &seriesRef() const { return m_seriesRefs.template p<I>(); }

public:
  ~DataFrame() {
    while (m_readers) m_readers->stop();
  }

  Shard shard() const { return m_shard; }
  const IDString &name() const { return m_name; }

  // run/invoke on shard
  template <typename ...Args> void run(Args &&...args) const;
  template <typename ...Args> void invoke(Args &&...args) const;
  bool invoked() const;

  Offset count() const {
    return m_seriesRefs.template p<0>()->count();
  }

  template <typename Field>
  auto series() const {
    using I = ZuTypeIndex<Field, Fields>;
    return m_seriesRefs.template p<I{}>();
  }

  // A follower's controls are shard-affine. Stop detaches immediately and
  // completes after pending reads or lookup have released their buffers.
  class FollowCtrl : public ZmPolymorph {
  friend DataFrame;

    struct Link {
      FollowCtrl	*prev = nullptr;
      ZmRef<FollowCtrl>	next;
    };

  public:
    virtual ~FollowCtrl() = default;

    Offset offset() const { return m_next; }
    bool stopped() const { return !m_df; }
    bool paused() const { return m_paused; }
    void pause() { m_paused = true; }
    void resume() {
      ZmRef<FollowCtrl> ref{this};
      m_paused = false;
      if (m_df) pump();
    }
    Offset stop(StopFn fn = {}) {
      ZmRef<FollowCtrl> ref{this};
      if (auto df = m_df) {
	m_df = nullptr;
	df->unlink(this);
      }
      if (fn) m_stopFn = ZuMv(fn);
      settled();
      return m_next;
    }

    // Explicitly forward a standalone series write on this shard.
    void notify() {
      ZmRef<FollowCtrl> ref{this};
      if (m_df && !m_df->appending()) onRow(0, nullptr);
    }

  protected:
    FollowCtrl(DataFrame *df, Offset first) : m_df{df}, m_next{first} { }

    DataFrame *df() const { return m_df; }
    void offset(Offset next) { m_next = next; }
    bool pending() const { return m_pending; }
    void beginLoad() { m_pending = true; }
    void endLoad() {
      m_pending = false;
      settled();
    }
    void beginDelivery() { ++m_delivering; }
    void endDelivery() {
      --m_delivering;
      settled();
    }

  private:
    Link &link() { return m_link; }

    void settled() {
      if (!m_pending && !m_delivering && m_stopFn) {
	auto fn = ZuMv(m_stopFn);
	fn();
      }
    }

    virtual void pump() = 0;
    virtual void onRow(Offset, const RowValues *) = 0;

  private:
    DataFrame	*m_df;
    Link	m_link;
    Offset	m_next;
    StopFn	m_stopFn;
    unsigned	m_delivering = 0;
    bool	m_pending = false;
    bool	m_paused = false;
  };

private:
  template <typename ...Field>
  Offset available() const {
    Offset end = MaxOffset;
    auto bound = [this, &end]<typename F>() {
      auto count = this->template series<F>()->count();
      if (count < end) end = count;
    };
    (bound.template operator()<Field>(), ...);
    return end;
  }

  template <typename ...Field>
  Offset retained() const {
    Offset first = 0;
    auto bound = [this, &first]<typename F>() {
      auto head = this->template series<F>()->firstOffset();
      if (head > first) first = head;
    };
    (bound.template operator()<Field>(), ...);
    return first;
  }

  struct ReadJoin : public ZmPolymorph, public ZmHeap<ReadJoin> {
    friend inline ZuStringT<"Zdf.ReadJoin"> ZmHeapID(ReadJoin *);
    ZmRef<const DataFrame>	df;
    ReadDoneFn			fn;
    ReadRange			range;
    ZeException			error;
    unsigned			pending;

    ReadJoin(const DataFrame *df_, ReadDoneFn fn_, ReadRange range_, unsigned pending_) :
      df{df_}, fn{ZuMv(fn_)}, range{range_}, pending{pending_} { }

    void done(ReadResult result) {
      if (result.template is<ZeException>()) {
	if (!error) error = ZuMv(result).template p<ZeException>();
      } else {
	const auto &read = result.template p<ReadRange>();
	if ((read.filled != range.filled || read.next != range.next) && !error)
	  error = ZeEXCEPT(Error, "Zdf",
	    ([name = ZeString{df->name()}, first = range.next - range.filled](auto &s) {
	      s << name << " projected read changed range at offset " << first;
	    }));
      }
      if (--pending) return;
      if (!!error) fn(ReadResult{ZuMv(error)});
      else fn(ReadResult{range});
    }
  };

  template <typename ...Field>
  void read_(
    Offset first, Offset end, DFColumns<Field...> dest, ReadDoneFn fn) const
  {
    static_assert(sizeof...(Field));
    if (first == MaxOffset) first = end;
    Offset limit = first < end ? end - first : 0;
    ZuUnroll::all<sizeof...(Field)>([&dest, &limit](auto I) {
      const auto size = dest.template p<I>().length();
      if (size < limit) limit = size;
    });
    auto n = limit;
    if (!n) {
      fn(ReadResult{ReadRange{0, first}});
      return;
    }
    if constexpr (sizeof...(Field) == 1) {
      using F = ZuType<0, ZuTypeList<Field...>>;
      series<F>()->read(first, {dest.template p<0>().data(), n}, ZuMv(fn));
    } else {
      ZmRef<ReadJoin> join =
	new ReadJoin{this, ZuMv(fn), ReadRange{n, first + n}, sizeof...(Field)};
      ZuUnroll::all<sizeof...(Field)>([this, &dest, first, n, &join](auto I) {
	using F = ZuType<I, ZuTypeList<Field...>>;
	this->template series<F>()->read(first, {dest.template p<I>().data(), n},
	  {join, ZmFnPtr<&ReadJoin::done>{}});
      });
    }
  }

  template <typename Index>
  using CheckIndex = ZuIfT<
    Index::Code == ZfFieldTC::Time ?
      bool(ZuTypeIn<Index, ZuTypeHead<1, TimeFields>>{}) :
      bool(ZuTypeIn<ZuFieldProp::Index, typename Index::Props>{}), int>;

  template <typename Rx, typename = void>
  struct HasCaughtUp : public ZuFalse { };
  template <typename Rx>
  struct HasCaughtUp<Rx, decltype(ZuDeclVal<Rx &>().caughtUp(), void())> :
    public ZuTrue { };

  template <typename Rx, typename ...Field>
  class Follower : public ZmHeap<Follower<Rx, Field...>>, public FollowCtrl {
  friend inline ZuStringT<"Zdf.DFFollower"> ZmHeapID(Follower *);

    enum { Batch = 32 };
    template <typename T> struct Column { T values[Batch]; };

  public:
    Follower(DataFrame *df, Offset first, Offset end, Rx rx) :
      FollowCtrl{df, first}, m_end{end}, m_rx{ZuMv(rx)} { }

    void start(Offset first) {
      if (this->stopped()) return;
      this->offset(first);
      m_started = true;
      pump();
    }

    template <typename Index>
    void lookup(FieldValue<Index> key) {
      if (this->stopped()) return;
      this->beginLoad();
      this->df()->template series<Index>()->lookup(key,
	{ZmRef<Follower>{this}, ZmFnPtr<&Follower::located>{}});
    }

  private:
    void located(LookupResult result) {
      this->endLoad();
      if (this->stopped()) return;
      if (result.template is<ZeException>())
	fail(ZuMv(result).template p<ZeException>());
      else
	start(result.template p<Offset>());
    }

    void fail(ZeException error) {
      this->stop();
      m_rx.error(ZuMv(error));
    }

    void onRow(Offset offset, const RowValues *row) override {
      auto first = this->offset();
      auto end = row ? offset + 1 : this->df()->template available<Field...>();
      if (end > m_end) m_end = end;
      if (row && m_caughtUp && !this->paused() && !this->pending() && first == offset) {
	this->offset(offset + 1);
	this->beginDelivery();
	m_rx.value(*this, offset, row->template p<ZuTypeIndex<Field, Fields>{}>()...);
	this->endDelivery();
      } else {
	pump();
      }
    }

    template <auto ...I>
    void deliver(Offset first, ZuSeq<I...>) {
      this->offset(first + 1);
      this->beginDelivery();
      m_rx.value(*this, first, m_columns.template p<I>().values[first - m_base]...);
      this->endDelivery();
    }

    template <auto ...I>
    void load(Offset first, Offset count, ZuSeq<I...>) {
      this->beginLoad();
      m_base = first;
      m_limit = first + count;
      this->df()->template read_<Field...>(
	first, first + count,
	DFColumns<Field...>{
	  ZuSpan<FieldValue<Field>>{m_columns.template p<I>().values, count}...},
	{ZmRef<Follower>{this}, ZmFnPtr<&Follower::loaded>{}});
    }

    void loaded(ReadResult result) {
      this->endLoad();
      if (this->stopped()) return;
      if (result.template is<ZeException>()) {
	fail(ZuMv(result).template p<ZeException>());
	return;
      }
      const auto &read = result.template p<ReadRange>();
      m_buffered = read.next;
      if (m_buffered != m_limit || read.filled != m_limit - m_base) {
	fail(ZeEXCEPT(Error, "Zdf",
	  ([name = ZeString{this->df()->name()}, first = m_base](auto &s) {
	    s << name << " projected follow changed range at offset " << first;
	  })));
	return;
      }
      pump();
    }

    void pump() override {
      if (m_pumping || !m_started) return;
      m_pumping = true;
      while (!this->stopped() && !this->paused() && !this->pending()) {
	auto first = this->offset();
	if (first < m_buffered) {
	  deliver(first, ZuMkSeq<sizeof...(Field)>{});
	  continue;
	}
	if (first < m_end) {
	  auto retained = this->df()->template retained<Field...>();
	  if (first < retained) {
	    this->offset(retained);
	    continue;
	  }
	  auto n = m_end - first;
	  load(first, n < Batch ? n : Batch, ZuMkSeq<sizeof...(Field)>{});
	  continue;
	}
	if (!m_caughtUp) {
	  m_caughtUp = true;
	  if constexpr (HasCaughtUp<Rx>{}) {
	    this->beginDelivery();
	    m_rx.caughtUp();
	    this->endDelivery();
	  }
	  continue;
	}
	break;
      }
      m_pumping = false;
    }

  private:
    using Columns = ZuTuple<Column<FieldValue<Field>>...>;
    Offset	m_end;
    Offset	m_base = 0;
    Offset	m_limit = 0;
    Offset	m_buffered = 0;
    Rx		m_rx;
    Columns	m_columns;
    bool	m_started = false;
    bool	m_pumping = false;
    bool	m_caughtUp = false;
  };

  struct Dispatch {
    Dispatch		*prev;
    FollowCtrl		*next;
    Offset		offset;
    const RowValues	*row;
  };

  template <typename ...Field, typename Rx>
  auto makeFollower(Offset first, Offset end, Rx &&rx) {
    auto reader = ZmRef{new Follower<ZuDecay<Rx>, Field...>{this, first, end, ZuFwd<Rx>(rx)}};
    reader->link().next = ZuMv(m_readers);
    if (auto next = reader->link().next.ptr()) next->link().prev = reader.ptr();
    m_readers = reader;
    return reader;
  }

  void unlink(FollowCtrl *reader) {
    auto next = ZuMv(reader->link().next);
    auto prev = reader->link().prev;
    for (auto dispatch = m_dispatch; dispatch; dispatch = dispatch->prev)
      if (dispatch->next == reader) dispatch->next = next.ptr();
    if (next) next->link().prev = prev;
    if (prev) prev->link().next = ZuMv(next);
    else m_readers = ZuMv(next);
  }

  bool hasReaders() const { return m_readers; }
  bool appending() const { return m_appending; }
  bool appending(bool active) {
    bool prev = m_appending;
    m_appending = active;
    return prev;
  }

  static void drain(Dispatch *dispatch) {
    // Nested appends finish each older traversal before delivering their row.
    // The cursors advance before user code and unlink adjusts every cursor.
    if (dispatch->prev) drain(dispatch->prev);
    while (auto reader = dispatch->next) {
      ZmRef<FollowCtrl> ref{reader};
      dispatch->next = reader->link().next;
      reader->onRow(dispatch->offset, dispatch->row);
    }
  }

  void notifyRow(Offset offset, const RowValues *row) {
    Dispatch dispatch{m_dispatch, m_readers, offset, row};
    m_dispatch = &dispatch;
    drain(&dispatch);
    m_dispatch = dispatch.prev;
  }

public:
  // Destinations remain borrowed until the one completion callback.
  template <typename Field>
  void read(Offset first, ZuSpan<FieldValue<Field>> dest, ReadDoneFn fn) const {
    series<Field>()->read(first, dest, ZuMv(fn));
  }

  template <typename ...Field>
  void read(Offset first, DFColumns<Field...> dest, ReadDoneFn fn) const {
    auto head = retained<Field...>();
    if (first < head) first = head;
    read_<Field...>(first, available<Field...>(), dest, ZuMv(fn));
  }

  template <typename Index, typename ...Field, CheckIndex<Index> = 0>
  void readBy(FieldValue<Index> key, DFColumns<Field...> dest, ReadDoneFn fn) const {
    auto index = series<Index>();
    auto end = index->count();
    index->lookup(key, [
      df = ZmRef<const DataFrame>{this}, end, dest, fn = ZuMv(fn)
    ](LookupResult result) mutable {
      if (result.template is<ZeException>()) {
	fn(ReadResult{ZuMv(result).template p<ZeException>()});
	return;
      }
      auto first = result.template p<Offset>();
      if (first == end) {
	fn(ReadResult{ReadRange{0, first}});
	return;
      }
      auto head = df->template retained<Field...>();
      if (first < head) {
	fn(ReadResult{ReadRange{0, head}});
	return;
      }
      df->template read_<Field...>(first, df->template available<Field...>(), dest, ZuMv(fn));
    });
  }

  template <typename Index, typename Field, CheckIndex<Index> = 0>
  void readBy(FieldValue<Index> key, ZuSpan<FieldValue<Field>> dest, ReadDoneFn fn) const {
    readBy<Index, Field>(key, DFColumns<Field>{dest}, ZuMv(fn));
  }

  template <typename ...Field>
  void readTime(ZuTime time, DFColumns<Field...> dest, ReadDoneFn fn) const {
    using Index = ZuType<0, TimeFields>;
    auto index = series<Index>();
    int64_t key = 0;
    if (time < index->epoch() || index->timeOffset(time, key)) {
      readBy<Index, Field...>(ZuFixed{key, GetNDP<Index>{}}, dest, ZuMv(fn));
      return;
    }
    fn(ReadResult{ReadRange{0, index->count()}});
  }

  template <typename Field>
  void readTime(ZuTime time, ZuSpan<FieldValue<Field>> dest, ReadDoneFn fn) const {
    readTime<Field>(time, DFColumns<Field>{dest}, ZuMv(fn));
  }

  // Startup is posted so the handle is available before any Rx call.
  template <typename ...Field, typename Rx>
  ZmRef<FollowCtrl> follow(Offset first, Rx &&rx) {
    auto end = available<Field...>();
    if (first == MaxOffset) first = end;
    auto head = retained<Field...>();
    if (first < head) first = head;
    auto reader = makeFollower<Field...>(first, end, ZuFwd<Rx>(rx));
    run([reader, first]() { reader->start(first); });
    return reader;
  }

  template <typename Index, typename ...Field, typename Rx, CheckIndex<Index> = 0>
  ZmRef<FollowCtrl> followBy(FieldValue<Index> key, Rx &&rx) {
    auto reader = makeFollower<Field...>(0, available<Field...>(), ZuFwd<Rx>(rx));
    run([reader, key]() { reader->template lookup<Index>(key); });
    return reader;
  }

  template <typename ...Field, typename Rx>
  ZmRef<FollowCtrl> followTime(ZuTime time, Rx &&rx) {
    using Index = ZuType<0, TimeFields>;
    auto index = series<Index>();
    int64_t key = 0;
    if (time >= index->epoch() && !index->timeOffset(time, key))
      return follow<Field...>(MaxOffset, ZuFwd<Rx>(rx));
    return followBy<Index, Field...>(ZuFixed{key, GetNDP<Index>{}}, ZuFwd<Rx>(rx));
  }

private:
  class WriteContext :
    public ZmHeap<WriteContext>, public ZmObject {
    friend inline ZuStringT<"Zdf.DFWriteCtx"> ZmHeapID(WriteContext *);

  public:
    WriteContext(ZmRef<Writer> writer, WriteFn fn) :
      m_writer{ZuMv(writer)}, m_fn{ZuMv(fn)} { }

    bool stopped() const { return m_writer->stopped(); }

    void ready() {
      if (!--m_pending && !stopped()) {
	auto fn = ZuMv(m_fn);
	fn(ZuMv(m_writer));
      }
    }

    void fail(ZeException error) {
      m_writer->fail(ZuMv(error));
      ready();
    }

  private:
    ZmRef<Writer>	m_writer;
    WriteFn		m_fn;
    unsigned		m_pending = SeriesRefs::N;
  };

public:
  // On the owning shard, all slots are claimed in field order before any
  // ready work starts. A busy slot returns false without callbacks.
  // On acceptance the ready callback may run inline or after block loads.
  bool write(WriteFn fn, ErrorFn errorFn) {
    ZmAssert(invoked());

    ZmRef<Writer> writer = new Writer{ZmRef{this}, ZuMv(errorFn)};
    unsigned claimed = 0;
    ZuUnroll::all<SeriesRefs::N>([this, &writer, &claimed](auto I) {
      if (I != claimed) return;
      using Field = ZuType<I, Fields>;
      auto &series = m_seriesRefs.template p<I>();
      auto w = [&series] {
	if constexpr (Field::Code == ZfFieldTC::Float)
	  return series->claimWriter({});
	else
	  return series->claimWriter({}, GetNDP<Field>{});
      }();
      if (w) {
	writer->template writer<I>(ZuMv(w));
	++claimed;
      }
    });
    if (claimed != SeriesRefs::N) {
      ZuUnroll::all<SeriesRefs::N>([this, claimed](auto I) {
	if (I < claimed) m_seriesRefs.template p<I>()->stopWriting();
      });
      return false;
    }

    ZmRef<WriteContext> ctx = new WriteContext{writer, ZuMv(fn)};
    ZuUnroll::all<SeriesRefs::N>([this, &writer, &ctx](auto I) {
      if (ctx->stopped()) { ctx->ready(); return; }
      using Field = ZuType<I, Fields>;
      auto &series = m_seriesRefs.template p<I>();
      auto next = [
	ctx, series = series.ptr()
      ](ZmRef<typename FieldSeries<Field>::Writer> ready) {
	if (ready || ctx->stopped())
	  ctx->ready();
	else
	  ctx->fail(series->error("writer preparation canceled", series->count()));
      };
      auto error = [ctx](ZeException error) { ctx->fail(ZuMv(error)); };
      using Ref = ZmRef<typename FieldSeries<Field>::Writer>;
      Ref w{writer->template writer<I>()};
      if constexpr (Field::Code == ZfFieldTC::Float)
	series->prepareWriter(ZuMv(w), ZuMv(next), ZuMv(error));
      else
	series->prepareWriter(
	  ZuMv(w), ZuMv(next), ZuMv(error), GetNDP<Field>{});
    });
    return true;
  }

  template <typename Field>
  void seek(
    Offset offset,
    FieldReader<Field>::Fn readFn, ErrorFn errorFn = {}) const
  {
    using I = ZuTypeIndex<Field, Fields>;
    m_seriesRefs.template p<I{}>()->seek(offset, ZuMv(readFn), ZuMv(errorFn));
  }
  template <typename Field>
  void find(
    FieldSeries<Field>::Value value,
    FieldReader<Field>::Fn readFn, ErrorFn errorFn = {}) const
  {
    using I = ZuTypeIndex<Field, Fields>;
    m_seriesRefs.template p<I{}>()->find(value, ZuMv(readFn), ZuMv(errorFn));
  }

  void stopWriting(StopFn fn = {}) {
    ZuLambda{[this, fn = ZuMv(fn)](auto &&self, auto I) mutable {
      if constexpr (I >= SeriesRefs::N) {
	fn();
      } else {
	enum { J = I + 1 };
	auto next = [self = ZuMv(self)]() mutable {
	  ZuMv(self).template operator()(ZuUnsigned<J>{});
	};
	m_seriesRefs.template p<I>()->stopWriting(next);
      }
    }}(ZuUnsigned<0>{});
  }

  void stopReading() {
    while (m_readers) m_readers->stop();
    ZuUnroll::all<SeriesRefs::N>([this](auto I) {
      m_seriesRefs.template p<I>()->stopReading();
    });
  }

private:
  Store			*m_store = nullptr;
  Shard			m_shard;
  IDString		m_name;
  SeriesRefs		m_seriesRefs;
  ZmRef<FollowCtrl>	m_readers;
  Dispatch		*m_dispatch = nullptr;
  bool			m_appending = false;
};

} // namespace Zdf

#endif /* Zdf_HH */

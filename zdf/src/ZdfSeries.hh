//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Series
// - chunked into blocks
// - compressed (see ZdfCompress)
// - integer (int128_t), decimal (ZuDecimal) and floating point (double)
// - indexable (monotonically increasing, e.g. time series)
// - support archiving of old data with purge()
// - in-memory or file-backed (see ZdfMem / ZdfFile)

#ifndef ZdfSeries_HH
#define ZdfSeries_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuAssert.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuSort.hh>
#include <zof/ZuSearch.hh>

#include <zof/ZmRef.hh>
#include <zof/ZmPQueue.hh>

#include <zof/ZtEnum.hh>
#include <zof/ZmScratch.hh>

#include <zof/ZdfTypes.hh>
#include <zof/ZdfSchema.hh>
#include <zof/ZdfBlk.hh>

namespace Zdf {

template <typename> class Series;
class DataFrame;
class DFWriter;
class StringSeries;

// DataFrame supplies its own reference retirement. Keep the exact type
// while deferring construction and destruction until DataFrame is defined.
class ZdfAPI SeriesOwner {
public:
  explicit SeriesOwner(DataFrame *);
  ~SeriesOwner();

private:
  ZmRef<DataFrame>	m_frame;
};

namespace RdrState {
  ZtEnum(ZdfAPI, RdrState, int8_t,
    Stopped,	// seek / find completed
    Loading,	// read called, loading block data
    Reading,	// reading historical data
    Live,	// reading, waiting for live data
    Stopping);	// stopping while reading

  constexpr bool stopped(T v) { return v == Stopped; }
  constexpr bool reading(T v) { return v >= Loading; }
  constexpr bool live(T v) { return v == Live; }
}

// A reader owns one decoder and pin while positioned in a block. Cold loads
// hold a reader reference. Stop detaches immediately and joins the load before
// invoking the stop continuation.
using ErrorFn = ZmFn<void(ZeException), ZmFnHeapID<"Zdf.Series.ErrorFn">>;
using StopFn = ZmFn<void(), ZmFnHeapID<"Zdf.Series.StopFn">>;
using CaughtUpFn = ZmFn<void(), ZmFnHeapID<"Zdf.Series.CaughtUpFn">>;

template <typename Decoder> struct SeriesTraits;

template <> struct SeriesTraits<IntDecoder> {
  using Value = int128_t;
  using DBBlk = DB::BlkInt;
  static constexpr SeriesType::T Type = SeriesType::Int;
};

template <> struct SeriesTraits<DecimalDecoder> {
  using Value = ZuDecimal;
  using DBBlk = DB::BlkDecimal;
  static constexpr SeriesType::T Type = SeriesType::Decimal;
};

template <> struct SeriesTraits<FloatDecoder> {
  using Value = double;
  using DBBlk = DB::BlkFloat;
  static constexpr SeriesType::T Type = SeriesType::Float;
};

template <typename Base>
struct SeriesTraits<DeltaDecoder<Base>> : SeriesTraits<Base> {
  ZuAssert(
    SeriesTraits<Base>::Type == SeriesType::Int ||
    SeriesTraits<Base>::Type == SeriesType::IntDelta ||
    SeriesTraits<Base>::Type == SeriesType::Decimal ||
    SeriesTraits<Base>::Type == SeriesType::DecimalDelta);
  static constexpr SeriesType::T Type = SeriesTraits<Base>::Type + 1;
};

template <typename D>
using BlockDecoder = ZuIf<ZuIsSame<typename SeriesTraits<D>::Value, ZuDecimal>{},
  ScaledDecoder<D>, D>;

// The decoder determines the series value type.
template <typename Decoder_>
class Reader : public ZmObject {
public:
  using Decoder = Decoder_;
  using Series = Zdf::Series<Decoder>;
  using PValue = Decoder::Value; // primitive value
  using Value = SeriesTraits<Decoder>::Value;

private:
friend Series;
friend StringSeries;

  ZuAssert((!ZuIsSame<Offset, Value>{})); // ensure distinct
  using Target = ZuUnion<void, Offset, Value>;

public:
  virtual ~Reader() { }

  Reader() = delete;
  Reader(const Reader &) = delete;
  Reader &operator =(const Reader &) = delete;
  Reader(Reader &&) = delete;
  Reader &operator =(Reader &&) = delete;

  const Series *series() const { return m_series; }
  bool paused() const { return m_paused; }
  bool stopped() const { return RdrState::stopped(m_state); }
  bool reading() const { return RdrState::reading(m_state); }
  bool live() const { return m_state == RdrState::Live; }
  bool failed() const { return m_failed; }
  Offset offset() const { return m_next; }

  // the reader control interface is passed to the app's read callback
  class Ctrl;
friend Ctrl;
  class Ctrl {
  friend Reader;
  friend StringSeries;

    Ctrl(Reader &reader_) : reader{reader_} { }

  public:
    Reader &reader;

    // obtain reference to reader
    auto ref() const { return ZmRef<Reader>{&reader}; }

    // app's read callback
    using Fn = ZmFn<bool(Ctrl &, Value), ZmFnHeapID<"Zdf.Series.ReadFn">>;

    // update callback
    void fn(Fn fn) { reader.fn(ZuMv(fn)); }
    void errorFn(ErrorFn fn) { reader.errorFn(ZuMv(fn)); }

    // seek forward to offset
    void seekFwd(Offset offset);
    // seek reverse to offset
    void seekRev(Offset offset);

    // series must monotonically increase for find*() (e.g. time field of time series)

    // seek forward to >= value
    void findFwd(Value value);
    // seek backwards to >= value
    void findRev(Value value);

    // pause reading
    void pause();

    // stop reading
    Offset stop(StopFn = {});

    // purge historical data up to current read position
    void purge();
  };

  using Fn = Ctrl::Fn;

  // Pause or resume on the owning shard.
  void pause() {
    ZmAssert(m_series->invoked());
    m_paused = true;
    if (m_state == RdrState::Live) goHist();
  }
  void resume();

  using ReadDoneFn = ZmFn<void(ReadResult), ZmFnHeapID<"Zdf.Series.ReadDoneFn">>;
  using FollowEvent = ZuUnion<void, Value, ZeException>;
  using FollowFn = ZmFn<void(Ctrl &, FollowEvent),
    ZmFnHeapID<"Zdf.Series.FollowFn">>;

  // stop reading (called from outside callback, e.g. to stop a live reader)
  Offset stop(StopFn = {});

protected:
  Reader(const Series *series, Offset first) :
    m_owner{series->frameOwner()}, m_series{series}, m_next{first} { }

private:
  void seek(BlkOffset, Offset, Target = {});
  void fn(Fn fn) { m_fn = ZuMv(fn); }
  void errorFn(ErrorFn fn) { m_errorFn = ZuMv(fn); }

  void schedule();
  void start() { m_state = RdrState::Reading; m_series->addHistReader(this); }
  void goLive();
  void goHist();
  void detach();
  void unpin();

  bool loadBlk();
  void loaded(ZmRef<BlkData> data);
  void nextValue();
  void drain();
  void finishStop();
  void fail(ZeException e);
  void complete(ReadResult result);

  void read(ZuSpan<Value> dest, Offset end, ReadDoneFn doneFn, bool keep = false) {
    m_dest = dest;
    m_end = end;
    m_filled = 0;
    m_keep = keep;
    m_doneFn = ZuMv(doneFn);
    if (m_state == RdrState::Stopped) start();
    if (m_running) schedule();
    else nextValue();
  }
  void lookup(BlkOffset blkOffset, Value value, Offset end, ReadDoneFn doneFn) {
    m_blkOffset = blkOffset;
    m_target = value;
    m_end = end;
    m_doneFn = ZuMv(doneFn);
    start();
    nextValue();
  }
  void follow(FollowFn fn) {
    m_followFn = ZuMv(fn);
    start();
    schedule();
  }
  void subscribe(Fn fn, ErrorFn errorFn, CaughtUpFn caughtUp, bool paused) {
    m_fn = ZuMv(fn);
    m_errorFn = ZuMv(errorFn);
    m_caughtUpFn = ZuMv(caughtUp);
    m_paused = paused;
    start();
    schedule();
  }
  void subscribe(
    BlkOffset blkOffset, Value value, Fn fn, ErrorFn errorFn,
    CaughtUpFn caughtUp, bool paused
  ) {
    m_blkOffset = blkOffset;
    m_target = value;
    subscribe(ZuMv(fn), ZuMv(errorFn), ZuMv(caughtUp), paused);
  }
  void notify() {
    if (m_state == RdrState::Live) nextValue();
  }

private:
  SeriesOwner		m_owner;
  ZmRef<const Series>	m_series;
  Offset		m_next;
  Offset		m_end = MaxOffset;
  Offset		m_blkFirst = 0;
  Offset		m_blkEnd = 0;
  BlkOffset		m_blkOffset = MaxOffset;
  ZmRef<BlkData>	m_blkData;
  RdrState::T		m_state = RdrState::Stopped;
  Target		m_target;
  BlockDecoder<Decoder>	m_decoder;
  Fn			m_fn;
  ErrorFn		m_errorFn;
  CaughtUpFn		m_caughtUpFn;
  FollowFn		m_followFn;
  StopFn		m_stopFn;
  ReadDoneFn		m_doneFn;
  ZuSpan<Value>		m_dest;
  Offset		m_filled = 0;
  bool			m_paused = false;
  bool			m_failed = false;
  bool			m_running = false;
  bool			m_scheduled = false;
  bool			m_caughtUp = false;
  bool			m_pending = false;
  bool			m_reload = false;
  bool			m_sealed = false;
  bool			m_keep = false;
};

ZmListDeriveT((Decoder), ReaderList, Reader<Decoder>,
  (ZmListNode<Reader<Decoder>, ZmListHeapID<"Zdf.Reader">>));

template <typename Decoder>
using RdrNode = ReaderList<Decoder>::Node;

// utility function to cast Reader to RdrNode
template <typename Decoder>
inline auto node(Reader<Decoder> *ptr) {
  return static_cast<RdrNode<Decoder> *>(ptr);
}

// Writer main class
template <typename Decoder, typename PValue_ = Decoder::Value>
class Writer__ : public ZmObject {
friend class DFWriter;
friend StringSeries;
public:
  using Encoder = typename BlockDecoder<Decoder>::Encoder;
  using Series = Zdf::Series<Decoder>;
  using PValue = PValue_;
  using Value = SeriesTraits<Decoder>::Value;

private:
  friend Series;

protected:
  Writer__(Series *series, Offset offset, ErrorFn errorFn) :
    m_owner{series->frameOwner()}, m_series{series},
    m_offset{offset}, m_savedEnd{offset}, m_errorFn{ZuMv(errorFn)} { }
public:
  virtual ~Writer__() = default;

  Series *series() const { return m_series; }
  Offset offset() const { return m_offset; }
  const Encoder &encoder() const { return m_encoder; }
  bool failed() const { return m_failed; }

  // append value to series, notifying any live readers
  bool write(Value);

  // Insert on the owning shard. A busy writer returns false without callbacks.
  bool insertAt(
    Offset rank, Value value, typename Series::LookupFn fn,
    Offset nullGap = 0, bool notify = true);

  // stop writing (idempotent)
  void stop(StopFn fn = {});

protected:
  void finish(Blk *lastBlk, BlkData &data) {
    m_encoder.finish();
    lastBlk->sync(m_encoder, data);
  }

private:
  bool ready() const { return m_ready && !m_failed && !m_stopping && !m_inserting; }
  void stopped();

  void fail(ZeException error) {
    if (m_failed) return;
    m_failed = true;
    auto errorFn = ZuMv(m_errorFn);
    stop();
    errorFn(ZuMv(error));
  }

  void encoder(Encoder encoder) {
    m_encoder = ZuMv(encoder);
    m_ready = true;
  }
  bool writeTime(int64_t);

  SeriesOwner	m_owner;
  ZmRef<Series>	m_series;
  Offset	m_offset = 0;
  Offset	m_savedEnd = 0;
  Encoder	m_encoder;
  ErrorFn	m_errorFn;
  StopFn	m_stopFn;
  StopFn	m_afterSaves;
  bool		m_inserting = false;
  bool		m_failed = false;
  bool		m_stopping = false;
  bool		m_ready = false;
};
template <typename Decoder,
  typename PValue = Decoder::Value>
class Writer_ : public ZmHeap<Writer_<Decoder, PValue>>,
    public Writer__<Decoder, PValue> {
friend inline ZuStringT<"Zdf.Writer"> ZmHeapID(Writer_ *);

  using Base = Writer__<Decoder, PValue>;

protected:
  using Base::Base;

public:
  virtual ~Writer_() = default;
};
template <typename Decoder>
ZuDerive(Writer, (Writer_<Decoder>));

class Store;

// each IndexBlk contains Blk[512]
constexpr unsigned IndexBlkShift = 9;
constexpr unsigned IndexBlkSize = 1<<IndexBlkShift;
constexpr unsigned IndexBlkMask = ~((~0U)<<IndexBlkShift);

// the series index is a skiplist (ZmPQueue) of IndexBlks
struct IndexBlk_ : public ZuObject {
  Offset	offset;			// block offset
  Blk		blks[IndexBlkSize];

  IndexBlk_(Offset offset_) : offset{offset_} { }
};
struct IndexBlk_Fn {
  IndexBlk_	&indexBlk;

  using Key = Offset;
  static Key KeyAxor(const IndexBlk_ &indexBlk) { return indexBlk.offset; }

  ZuInline Offset key() const { return indexBlk.offset; }
  static constexpr uint64_t length() { return IndexBlkSize; }
};
ZmPQueueDerive(Index, IndexBlk_, ZmPQueueFn<IndexBlk_Fn,
  ZmPQueueNode<IndexBlk_, ZmPQueueStats<false,
    ZmPQueueOverlap<false, ZmPQueueBits<3, ZmPQueueLevels<3,
      ZmPQueueHeapID<"Zdf.IndexBlk">>>>>>>);
using IndexBlk = Index::Node;

template <typename Decoder_>
class Series : public ZmObject {
public:
  using Decoder = Decoder_;
  using Encoder = typename BlockDecoder<Decoder>::Encoder;
  using Reader = Zdf::Reader<Decoder>;
  using ReadFn = Reader::Fn;
  using ReadDoneFn = Reader::ReadDoneFn;
  using LookupFn = ZmFn<void(LookupResult), ZmFnHeapID<"Zdf.Series.LookupFn">>;
  using Writer = Zdf::Writer<Decoder>;
  using WriteFn = ZmFn<void(ZmRef<Writer>),
    ZmFnHeapID<"Zdf.Series.WriteFn">>;
  using PValue = Decoder::Value;
  using Value = SeriesTraits<Decoder>::Value;
  enum {
    Decimal = ZuIsSame<Value, ZuDecimal>{},
    Float = ZuIsSame<Value, double>{}
  };

private:
  static Value fromRaw(PValue value) {
    if constexpr (Decimal) return ZuDecimal{ZuDecimal::Unscaled{value}};
    else return value;
  }

  using ReaderList = Zdf::ReaderList<Decoder>;
  using RdrNode = Zdf::RdrNode<Decoder>;

protected:
  static constexpr int64_t NanoScale = 1000000000L;
  static bool validTimeOffset(ZuDecimal offset) {
    auto raw = offset.value;
    return raw >= 0 && raw <= int128_t(ZuCmp<int64_t>::maximum()) * NanoScale &&
      raw % NanoScale == 0;
  }

  using DBBlk = SeriesTraits<Decoder>::DBBlk;

private:
friend Store;
friend StringSeries;
friend DataFrame;
friend DFWriter;
template <typename> friend class Zdf::Reader;
template <typename, typename> friend class Writer__;

  void invalidate() { m_generation = 0; }
  bool editing() const { return m_editEnd != MaxOffset; }
  DataFrame *frameOwner() const { return m_frameOwner; }
  void frameOwner(DataFrame *owner) { m_frameOwner = owner; }

protected:
  Series(Store *store, ZdbRowRef<DB::Series> dbSeries, bool timeSeries = false) :
    m_store{store}, m_dbSeries{ZuMv(dbSeries)}, m_timeSeries{timeSeries}
  {
    m_dbSeries->pin();
    // these are immutable and frequently accessed, so cache them
    m_shard = m_dbSeries->shard();
    m_id = m_dbSeries->data().id;
    m_name = m_dbSeries->data().name;
  }

public:
  virtual ~Series() {
    if (!m_dbSeries) return;
    invoke([row = ZuMv(m_dbSeries)] {
      if (row->state() != ZdbRowState::Aborted) row->unpin();
    });
  }

  static constexpr SeriesType::T Type = SeriesTraits<Decoder>::Type;

  Store *store() const { return m_store; }
  bool opened() const;
  bool frameEditing() const;
  bool frameEditPending() const;
  // Access the metadata row on its owning shard.
  ZdbRow<DB::Series> *dbSeries() const {
    return m_dbSeries && m_dbSeries->state() != ZdbRowState::Aborted ? m_dbSeries.ptr() : nullptr;
  }
  unsigned shard() const { return m_shard; }
  SeriesID id() const { return m_id; }
  const IDString &name() const { return m_name; }

public:
  // run/invoke on shard
  template <typename ...Args> void run(Args &&...args) const;
  template <typename ...Args> void invoke(Args &&...args) const;
  bool invoked() const;

  // first blkOffset (will be non-zero following a purge())
  BlkOffset head() const {
    ZmAssert(invoked());

    return m_index.head();
  }

  // number of blocks in index
  unsigned blkCount() const {
    ZmAssert(invoked());

    return (m_lastBlkOffset + 1) - head();
  }

  // check if blk is last block in series
  bool lastBlk(const Blk *blk) const {
    ZmAssert(invoked());

    return blk == m_lastBlk;
  }

  // value count (length of series in #values)
  Offset count() const {
    ZmAssert(invoked());

    if (ZuUnlikely(!opened())) return MaxOffset;
    if (m_editEnd != MaxOffset) return m_editEnd;
    if (ZuUnlikely(!m_lastBlk)) return 0;
    return m_lastBlk->offset() + blockCount(m_lastBlk);
  }

  // First retained value offset. Purging advances this independently of count().
  Offset firstOffset() const {
    if (auto first = head()) {
      if (auto blk = block(first)) return blk->offset();
      return count();
    }
    return 0;
  }

  // length in bytes (compressed)
  // - estimated value - intentionally prone to mild overestimation
  // - will not return a value less than the actual value
  uint64_t length() const {
    ZmAssert(invoked());

    if (ZuUnlikely(!opened())) return MaxOffset;
    unsigned n = blkCount();
    if (ZuUnlikely(!n)) return 0;
    auto blk = m_lastBlk;
    if (ZuUnlikely(!blk)) return 0;
    unsigned size = m_lastBlkBytes;
    if (auto data = m_lastBlkData.ptr(); data && data->state() != ZdbRowState::Aborted)
      size = blockEnd(blk, data) - data->data().buf.data();
    return uint64_t(n - 1) * BlkSize + size;
  }

  // The writable destination remains borrowed until completion.
  void read(
    Offset first, ZuSpan<Value> dest, ReadDoneFn doneFn,
    ZmRef<Reader> *cursor = nullptr) const
  {
    ZmAssert(invoked());
    if (m_editEnd != MaxOffset || frameEditing()) {
      doneFn(error("series edit in progress", first));
      return;
    }
    if (!opened()) { doneFn(reopenError()); return; }
    const auto end = count();
    if (first == MaxOffset) first = end;
    if (!dest.length() || first >= end) {
      doneFn(ReadRange{0, first});
      return;
    }
    ZmRef<Reader> reader;
    if (cursor) {
      if (*cursor && !(*cursor)->stopped() && (*cursor)->offset() == first)
	reader = *cursor;
      else {
	if (*cursor) (*cursor)->stop();
	*cursor = reader = new RdrNode{this, first};
      }
    } else {
      reader = new RdrNode{this, first};
    }
    reader->read(dest, end, ZuMv(doneFn), cursor);
  }

  // Locate the first value >= target in a monotonic series.
  // An absent match returns the captured end.
  void lookup(Value value, LookupFn fn) const {
    lookup(0, value, ZuMv(fn));
  }

  void lookup(Offset first, Value value, LookupFn fn) const {
    ZmAssert(invoked());
    if (m_editEnd != MaxOffset || frameEditing()) {
      fn(error("series edit in progress", first));
      return;
    }
    if (!opened()) { fn(reopenError()); return; }
    Offset end = count();
    if (first >= end) {
      fn(end);
      return;
    }
    BlkOffset blkOffset;
    try {
      blkOffset = findBlk(head(), blkCount(), value);
      if (first && blkOffset <= m_lastBlkOffset) {
	auto firstBlk = seekBlk(head(), blkCount(), first);
	if (blkOffset < firstBlk) blkOffset = firstBlk;
      }
    } catch (const ZeException &e) {
      fn(e);
      return;
    }
    if (blkOffset > m_lastBlkOffset) {
      fn(end);
      return;
    }
    ZmRef<Reader> reader = new RdrNode{this, first};
    reader->lookup(blkOffset, value, end, [fn = ZuMv(fn)](ReadResult result) {
      if (result.template is<ReadRange>())
	fn(result.template p<ReadRange>().next);
      else
	fn(ZuMv(result.template p<ZeException>()));
    });
  }

  // The control handle is returned before any receiver method runs.
  template <typename Receiver>
  ZmRef<Reader> follow(Offset first, Receiver receiver) const {
    ZmAssert(invoked());
    if (first == MaxOffset) first = count();
    ZmRef<Reader> reader = new RdrNode{this, first};
    reader->follow([receiver = ZuMv(receiver)](
      typename Reader::Ctrl &ctrl, typename Reader::FollowEvent event
    ) mutable {
      if (event.template is<Value>()) {
	receiver.value(ctrl, event.template p<Value>());
      } else if (event.template is<ZeException>()) {
	receiver.error(ZuMv(event.template p<ZeException>()));
      } else {
	if constexpr (HasCaughtUp<Receiver>{}) receiver.caughtUp();
      }
    });
    return reader;
  }

  // Reader seek/find
  template <bool Paused = false>
  ZmRef<Reader> seek(
    Offset offset, ReadFn readFn, ErrorFn errorFn = {},
    CaughtUpFn caughtUp = {}
  ) const {
    ZmAssert(invoked());
    const auto end = count();
    if (offset > end) offset = end;
    ZmRef<Reader> reader = new RdrNode{this, offset};
    reader->subscribe(ZuMv(readFn), ZuMv(errorFn), ZuMv(caughtUp), Paused);
    return reader;
  }

  template <bool Paused = false>
  ZmRef<Reader> find(
    Value value, ReadFn readFn, ErrorFn errorFn = {},
    CaughtUpFn caughtUp = {}
  ) const {
    ZmAssert(invoked());
    auto end = count();
    ZmRef<Reader> reader = new RdrNode{this, Offset(0)};
    BlkOffset blkOffset = MaxOffset;
    if (m_editEnd != MaxOffset || frameEditing()) {
      reader->m_errorFn = ZuMv(errorFn);
      reader->start();
      run([reader, event = error("series edit in progress", end)]() mutable {
	reader->fail(ZuMv(event));
      });
      return reader;
    }
    try {
      blkOffset = opened() ? findBlk(head(), blkCount(), value) : MaxOffset;
    } catch (const ZeException &e) {
      reader->m_errorFn = ZuMv(errorFn);
      reader->start();
      run([reader, error = e]() mutable { reader->fail(ZuMv(error)); });
      return reader;
    }
    if (blkOffset > m_lastBlkOffset || !end) {
      reader->m_next = end;
      blkOffset = MaxOffset;
    }
    reader->subscribe(
      blkOffset, value, ZuMv(readFn), ZuMv(errorFn), ZuMv(caughtUp), Paused);
    return reader;
  }

  template <typename Vec, typename L>
  auto readVec(Vec vec, unsigned n, L &&l) {
    return [
      vec = ZuMv(vec), n, l = ZuFwd<L>(l), i = 0
    ](auto &rc, Value value) mutable -> bool {
      vec[i++] = value;
      if (i < n) return true;
      rc.stop();
      ZuMv(l)(ZuMv(vec));
      return false;
    };
  }

private:
  template <typename R, typename = void> struct HasCaughtUp : ZuFalse { };
  template <typename R>
  struct HasCaughtUp<R, decltype(ZuDeclVal<R &>().caughtUp(), void())> :
    ZuTrue { };

  void seekFwd(Reader *reader, BlkOffset blkOffset, Offset offset) const {
    seekReader(reader, blkOffset, m_lastBlkOffset, offset);
  }
  void seekRev(Reader *reader, BlkOffset blkOffset, Offset offset) const {
    seekReader(reader, head(), blkOffset, offset);
  }
  void seekReader(
    Reader *reader, BlkOffset first, BlkOffset last, Offset offset
  ) const {
    auto end = count();
    if (offset >= end || first == MaxOffset) {
      reader->seek(MaxOffset, offset == MaxOffset ? end : offset);
      return;
    }
    if (last == MaxOffset) last = m_lastBlkOffset;
    try {
      auto blkOffset = seekBlk(first, last + 1 - first, offset);
      reader->seek(blkOffset, offset);
    } catch (ZeException &e) {
      reader->fail(ZuMv(e));
    }
  }
  void findFwd(Reader *reader, BlkOffset blkOffset, Value value) const {
    findReader(reader, blkOffset, m_lastBlkOffset, value);
  }
  void findRev(Reader *reader, BlkOffset blkOffset, Value value) const {
    findReader(reader, head(), blkOffset, value);
  }
  void findReader(
    Reader *reader, BlkOffset first, BlkOffset last, Value value
  ) const {
    if (first == MaxOffset) first = head();
    if (last == MaxOffset) last = m_lastBlkOffset;
    try {
      auto blkOffset = findBlk(first, last + 1 - first, value);
      if (blkOffset > m_lastBlkOffset || !count())
	reader->seek(MaxOffset, count(), value);
      else
	reader->seek(blkOffset, 0, value);
    } catch (ZeException &e) {
      reader->fail(ZuMv(e));
    }
  }

  // open() - open series and query blk table to fill index
  uint64_t generation() const;
  bool admitting() const;
  template <typename L> void openEnd(bool loaded, L fn);

  void open(auto fn) {
    ZmAssert(invoked());

    m_generation = generation();
    auto row = dbSeries();
    if (!row) { fn(nullptr); return; }
    const auto &data = row->data();
    m_index.head(data.blkOffset);
    blkTbl()->template nextRows<0>(
      ZuFwdTuple(data.id, data.blkOffset), true, IndexBlkSize,
      ZuLambda{[
	this_ = ZmRef(this), fn = ZuMv(fn), rowRcvd = false, done = false
      ](auto &&self, auto result, unsigned) mutable {
	if (done) return;
	using Row = ZuStructTuple<DBBlk>;
	bool loaded = this_->admitting();
	if (loaded) {
	  if (result.template is<Row>()) {
	    if (this_->open_loadBlk(result.template p<Row>())) {
	      const_cast<bool &>(rowRcvd) = true; // clang needs const_cast
	      return;
	    }
	    loaded = false;
	  } else if (rowRcvd) {
	    const_cast<bool &>(rowRcvd) = false; // clang needs const_cast
	    this_->blkTbl()->template nextRows<0>(
	      ZuFwdTuple(this_->id(), this_->m_lastBlkOffset),
	      false, IndexBlkSize, ZuMv(self));
	    return;
	  }
	}
	const_cast<bool &>(done) = true; // clang needs const_cast
	auto series = ZuMv(this_);
	series->openEnd(loaded, ZuMv(fn));
      }});
  }

  // load an individual block header into the index during open
  template <typename Row>
  bool open_loadBlk(const Row &row) {
    BlkOffset blkOffset = row.template p<1>();
    auto blk = setBlk(blkOffset);
    if (!blk) return false;
    blk->init(row.template p<2>(), row.template p<4>(), row.template p<3>());
    m_lastBlk = blk;
    m_lastBlkOffset = blkOffset;
    return true;
  }

  ZdbTable<DB::BlkData> *blkDataTbl() const;
  ZdbTable<DB::Series> *seriesTbl() const;
  ZdbTable<DBBlk> *blkTbl() const;

  BlkData *newBlkData(BlkOffset blkOffset) const {
    return newBlkData(blkOffset, blkDataTbl());
  }
  BlkData *newBlkData(BlkOffset blkOffset, ZdbTable<DB::BlkData> *tbl) const {
    auto blkData = new BlkData(tbl, m_shard);
    new (blkData->ptr_()) DB::BlkData{
      .blkOffset = blkOffset,
      .seriesID = m_id,
    };
    return blkData;
  }

public:
  ZeException error(const char *op, Offset offset) const {
    return ZeEXCEPT(Error, "Zdf",
      ([name = IDString{name()}, id = id(), op, offset](auto &s) {
	s << name << " (series " << id << "): " << op << " at offset " << offset;
      }));
  }

  // On the owning shard, a busy writer slot returns false without callbacks.
  // On acceptance the ready callback may run inline or after a block load.
  bool write(WriteFn fn, ErrorFn errorFn) {
    if (!opened()) { errorFn(reopenError()); return true; }
    auto writer = claimWriter(ZuMv(errorFn));
    if (!writer) return false;
    auto failed = [writer](ZeException error) { writer->fail(ZuMv(error)); };
    prepareWriter(ZuMv(writer), [fn = ZuMv(fn)](ZmRef<Writer> ready) mutable {
      if (ready) fn(ZuMv(ready));
    }, ZuMv(failed));
    return true;
  }

private:
  ZmRef<Writer> claimWriter(ErrorFn errorFn) {
    ZmAssert(invoked());

    if (m_writer || !opened()) return {};
    auto offset = count();
    m_writer = new Writer{this, offset, ZuMv(errorFn)};
    return m_writer;
  }

  void prepareWriter(ZmRef<Writer> writer, WriteFn fn, ErrorFn errorFn) {
    if (!m_lastBlk) pushFirstBlk();
    if (m_lastBlkData) {
      write_loadedBlk(ZuMv(fn), ZuMv(errorFn));
    } else if (m_lastBlkEmpty) {
      m_lastBlkData = newBlkData(m_lastBlkOffset);
      write_loadedBlk(ZuMv(fn), ZuMv(errorFn));
    } else {
      auto blkOffset = m_lastBlkOffset;
      loadBlk(blkOffset, [
	this_ = ZmRef(this), writer = ZuMv(writer), fn = ZuMv(fn),
	errorFn = ZuMv(errorFn), blkOffset
      ](ZmRef<BlkData> blkData) mutable {
	if (this_->m_writer.ptr() != writer.ptr()) {
	  fn(ZmRef<Writer>{});
	} else if (!this_->opened()) {
	  errorFn(this_->reopenError());
	} else if (!blkData) {
	  errorFn(this_->error("writer block lookup failed", blkOffset));
	} else {
	  this_->m_lastBlkData = ZuMv(blkData);
	  this_->write_loadedBlk(ZuMv(fn), ZuMv(errorFn));
	}
      });
    }
  }

public:
  // stop all readers
  void stopReading() { eachReader([](auto &reader) { reader->stop(); }); }

private:
  template <typename Fn>
  void eachReader(Fn fn) {
    ZmAssert(invoked());

    unsigned n = m_histReaders.count_() + m_liveReaders.count_();
    if (!n) return;
    using RdrRef = ZmRef<RdrNode>;
    using RdrRefs = ZtArray<RdrRef, ZtArrayHeapID<"Zdf.RdrRefs">>;
    auto readers = ZmScratch(RdrRef, n, typename RdrRefs::VHeap);
    {
      auto i = m_histReaders.citer();
      while (RdrNode *reader = i()) {
	if (ZuUnlikely(readers.length() >= n)) break;
	readers.push(reader);
      }
    }
    {
      auto i = m_liveReaders.citer();
      while (RdrNode *reader = i()) {
	if (ZuUnlikely(readers.length() >= n)) break;
	readers.push(reader);
      }
    }
    readers.all(ZuMv(fn));
  }

public:
  // stop writer
  void stopWriting(StopFn fn = {}) {
    ZmAssert(invoked());

    if (m_writer) m_writer->stop(ZuMv(fn));
    else fn();
  }

  void editNotify() {
    auto rank = m_editRank;
    m_editRank = MaxOffset;
    if (rank == MaxOffset) {
      eachReader([](auto &reader) { reader->schedule(); });
      return;
    }
    auto event = error("insertion changed reader rank; reopen at insertion", rank);
    eachReader([rank, &event](auto &reader) {
      if (reader->m_end != MaxOffset || reader->offset() > rank)
	reader->fail(event);
      else
	reader->schedule();
    });
  }

private:
  struct Edit : public ZmHeap<Edit>, public ZmObject {
  friend inline ZuStringT<"Zdf.Series.Edit"> ZmHeapID(Edit *);
  friend inline ZuTrue ZmHeapSharded(Edit *);

    ZmRef<Writer>	writer;
    LookupFn		fn;
    Offset		rank;
    Value		value;
    Offset		gap;
    bool		notify;
    bool		empty = false;
    BlkOffset		target = 0;
    BlkOffset		next = 0;
    BlkOffset		shift = 0;
    BlkOffset		oldLast = 0;
    Offset		prefix = 0;
    Blk			left;
    Blk			right;
    ZmRef<BlkData>	leftData;
    ZmRef<BlkData>	rightData;

    Edit(ZmRef<Writer> writer_, LookupFn fn_, Offset rank_,
      Value value_, Offset gap_, bool notify_) :
      writer{ZuMv(writer_)}, fn{ZuMv(fn_)}, rank{rank_},
      value{value_}, gap{gap_}, notify{notify_} { }
  };

  using EditRef = ZmRef<Edit>;
  using SaveFn = ZmFn<void(bool), ZmFnHeapID<"Zdf.Series.SaveFn">>;

  static PValue raw(Value value) {
    if constexpr (Decimal) return value.value;
    else return value;
  }

  bool insertAt(
    Writer *writer, Offset rank, Value value, LookupFn fn,
    Offset nullGap, bool notify)
  {
    ZmAssert(invoked());
    if (!opened()) { fn(reopenError()); return true; }
    auto end = count();
    if (rank < firstOffset() || rank > end || end > Blk::OffsetMask ||
	nullGap >= Blk::OffsetMask - end || (nullGap && rank)) {
      fn(error("invalid insertion rank", rank));
      return true;
    }
    if constexpr (Decimal) {
      if (m_timeSeries ? !validTimeOffset(value) || nullGap :
	  *value && !ZuDecimal::valid(value.value)) {
	fn(error("invalid insertion value", rank));
	return true;
      }
    }
    EditRef edit = new Edit{ZmRef<Writer>{writer}, ZuMv(fn), rank, value, nullGap, notify};
    writer->m_inserting = true;
    run([this_ = ZmRef(this), edit = ZuMv(edit)]() mutable {
      this_->editStart(ZuMv(edit));
    });
    return true;
  }

  void editStart(EditRef edit) {
    if (!opened()) { editDone(edit, reopenError()); return; }
    auto &writer = *edit->writer;
    m_editEnd = count();
    if (edit->rank == m_editEnd && !edit->gap && !write_(&writer, edit->value)) {
      auto event = error("append during insertion failed", edit->rank);
      writer.fail(event);
      editDone(edit, ZuMv(event));
      return;
    }
    writer.m_afterSaves = [this, edit] { editSealed(edit); };
    writer.m_ready = false;
    stop(writer.m_encoder);
  }

  void editSealed(EditRef edit) {
    if (!opened()) { editDone(edit, reopenError()); return; }
    if (edit->rank == m_editEnd) {
      if (edit->gap) {
	edit->empty = true;
	edit->shift = edit->gap / MaxBlkCount + 1;
	m_lastBlkData = nullptr;
	editReplace(edit);
      } else {
	editResume(edit);
      }
      return;
    }
    // An empty rollover at the old tail has no backing row to move.
    if (m_lastBlkEmpty) {
      m_lastBlkData = nullptr;
      --m_lastBlkOffset;
      m_lastBlk = setBlk(m_lastBlkOffset);
      m_lastBlkEmpty = false;
    }
    edit->oldLast = m_lastBlkOffset;
    edit->next = edit->oldLast + 1;
    try {
      edit->target = seekBlk(head(), blkCount(), edit->rank);
    } catch (ZeException &e) {
      editResume(edit, ZuMv(e));
      return;
    }
    if (edit->gap) {
      // Each prefix block contains at most one present value and a null run.
      // Even delta-of-delta has at most three literals before the run.
      edit->shift = edit->gap / MaxBlkCount + 1;
      editMove(edit);
      return;
    }
    loadBlk(edit->target, [this, edit](ZmRef<BlkData> data) {
      if (!opened()) { editDone(edit, reopenError()); return; }
      if (!data || data->state() == ZdbRowState::Aborted) {
	editResume(edit, error("load insertion block failed", edit->rank));
	return;
      }
      const auto *blk = block(edit->target);
      if (!blk) { editResume(edit, error("missing insertion block", edit->rank)); return; }
      edit->left.offset(blk->offset());
      edit->leftData = newBlkData(edit->target);
      edit->rightData = newBlkData(edit->target + 1);
      const auto &buf = data->data().buf;
      data->pin();
      auto blocks = Blk::splice<BlockDecoder<Decoder>>(
	{buf.data(), buf.length()}, blk->count(), edit->rank - blk->offset(),
	raw(edit->value), edit->left, edit->leftData->data().buf,
	edit->right, edit->rightData->data().buf);
      data->unpin();
      if (!blocks) {
	editResume(edit, error("repack insertion block failed", edit->rank));
	return;
      }
      edit->shift = blocks - 1;
      editMove(edit);
    });
  }

  // Iterate tail-first so a dense destination key can safely replace its old row.
  void editMove(EditRef edit) {
    if (!opened()) { editDone(edit, reopenError()); return; }
    auto first = edit->target + !edit->gap;
    if (edit->next == first) {
      editReplace(edit);
      return;
    }
    auto src = --edit->next;
    auto dst = src + edit->shift;
    Blk header = *block(src);
    header.offset(header.offset() + edit->gap + 1);
    auto done = [this, edit, dst](bool ok) {
      if (!ok) { editSaveFailed(edit, dst); return; }
      run([this, edit] { editMove(edit); });
    };
    if (src == dst) {
      editSave(dst, false, ZuMv(header), {}, ZuMv(done));
    } else {
      loadBlk(src, [
	this, edit, dst, header = ZuMv(header), done = ZuMv(done)
      ](ZmRef<BlkData> data) mutable {
	if (!opened() || !data || data->state() == ZdbRowState::Aborted) {
	  editSaveFailed(edit, dst);
	  return;
	}
	editSave(dst, dst > edit->oldLast, ZuMv(header), data, ZuMv(done));
      });
    }
  }

  void editReplace(EditRef edit) {
    if (!opened()) { editDone(edit, reopenError()); return; }
    if (edit->gap) {
      auto offset = edit->prefix * MaxBlkCount;
      auto remaining = edit->gap + 1 - offset;
      unsigned count = remaining < MaxBlkCount ? remaining : MaxBlkCount;
      auto dst = edit->target + edit->prefix;
      ZmRef<BlkData> data = newBlkData(dst);
      Blk blk;
      blk.offset(offset);
      auto encoder = Blk::encoder<BlockDecoder<Decoder>>(*data, Scale::Auto);
      bool ok = encoder.write(offset ? ZuCmp<PValue>::null() : raw(edit->value));
      for (unsigned i = 1; ok && i < count; ++i)
	ok = encoder.write(ZuCmp<PValue>::null());
      if (!ok) { editSaveFailed(edit, dst); return; }
      encoder.finish();
      blk.sync(encoder, *data);
      editSave(dst, edit->empty || dst > edit->oldLast, ZuMv(blk), ZuMv(data), [
	this, edit, dst
      ](bool ok) {
	if (!ok) { editSaveFailed(edit, dst); return; }
	if (++edit->prefix == edit->shift)
	  editPublish(edit);
	else
	  run([this, edit] { editReplace(edit); });
      });
      return;
    }
    auto dst = edit->target;
    editSave(dst, false, edit->left, edit->leftData, [this, edit, dst](bool ok) {
      if (!ok) { editSaveFailed(edit, dst); return; }
      if (!edit->shift) { editPublish(edit); return; }
      auto right = dst + 1;
      editSave(right, right > edit->oldLast, edit->right, edit->rightData, [
	this, edit, right
      ](bool ok) {
	if (!ok) { editSaveFailed(edit, right); return; }
	editPublish(edit);
      });
    });
  }

  // A shift of value offsets alone updates just the header. Moving a dense
  // key copies its independently encoded payload to the new destination.
  void editSave(
    BlkOffset dst, bool insert, Blk header,
    ZmRef<BlkData> source, SaveFn fn)
  {
    auto saved = [this, dst, header, fn = ZuMv(fn)](bool ok) {
      if (ok) {
	auto *blk = setBlk(dst);
	blk->oc = header.oc;
	blk->endpoint = header.endpoint;
      }
      fn(ok);
    };
    auto payload = [
      this, dst, insert, source = ZuMv(source), saved = ZuMv(saved)
    ](bool ok) mutable {
      if (!ok || !opened() || !source) { saved(ok && opened()); return; }
      if (insert) {
	ZmRef<BlkData> row;
	if (source->state() == ZdbRowState::Undefined && source->data().blkOffset == dst) {
	  row = ZuMv(source);
	} else {
	  row = newBlkData(dst);
	  row->data().buf = source->data().buf;
	}
	blkDataTbl()->insert(ZuMv(row), [saved = ZuMv(saved)](BlkData *row) {
	  saved(row && row->commit());
	});
      } else {
	blkDataTbl()->template findUpd<0>(
	  shard(), ZuFwdTuple(id(), dst), [
	    this, source = ZuMv(source), saved = ZuMv(saved)
	  ](BlkData *row) {
	    if (!opened() || !row) { saved(false); return; }
	    row->data().buf = source->data().buf;
	    saved(bool(row->commit()));
	  });
      }
    };
    auto last = fromRaw(header.template last<PValue>());
    if (insert) {
      ZdbRowRef<DBBlk> dbBlk = new ZdbRow<DBBlk>{blkTbl(), m_shard};
      new (dbBlk->ptr_()) DBBlk{
	.blkOffset = dst, .offset = header.offset(), .last = last,
	.seriesID = id(), .count = header.count(),
      };
      blkTbl()->insert(ZuMv(dbBlk), [payload = ZuMv(payload)](ZdbRow<DBBlk> *row) mutable {
	payload(row && row->commit());
      });
    } else {
      blkTbl()->template findUpd<0>(
	shard(), ZuFwdTuple(id(), dst), [
	  this, offset = header.offset(), count = header.count(), last, payload = ZuMv(payload)
	](ZdbRow<DBBlk> *row) mutable {
	  if (!opened() || !row) { payload(false); return; }
	  row->data().offset = offset;
	  row->data().count = count;
	  row->data().last = last;
	  payload(bool(row->commit()));
	});
    }
  }

  void editPublish(EditRef edit) {
    m_lastBlkOffset = edit->empty ? edit->shift - 1 : edit->oldLast + edit->shift;
    m_lastBlk = setBlk(m_lastBlkOffset);
    m_lastBlkEmpty = false;
    m_lastBlkBytes = BlkSize; // These bytes are reloaded by prepareWriter().
    m_editRank = edit->rank;
    eachReader([](auto &reader) {
      reader->unpin();
      reader->m_blkOffset = MaxOffset;
      reader->m_reload = reader->m_pending;
    });
    editResume(edit);
  }

  void editSaveFailed(EditRef edit, BlkOffset blkOffset) {
    auto event = opened() ? error("save block failed", blkOffset) : reopenError();
    if (opened()) saveFailed(blkOffset);
    editDone(edit, ZuMv(event));
  }

  void editResume(EditRef edit, ZeException failure = {}) {
    auto &writer = *edit->writer;
    writer.m_savedEnd = m_lastBlk->offset() + m_lastBlk->count();
    LookupResult result = !failure ? LookupResult{edit->rank + 1} : LookupResult{ZuMv(failure)};
    if (writer.m_stopping) { editDone(edit, ZuMv(result)); return; }
    prepareWriter(edit->writer, [
      this, edit, result = ZuMv(result)
    ](ZmRef<Writer> ready) mutable {
      if (ready || (opened() && edit->writer->m_stopping))
	editDone(edit, ZuMv(result));
      else
	editDone(edit, reopenError());
    }, [this, edit](ZeException event) {
      if (m_editRank != MaxOffset || edit->rank == m_editEnd)
	editSaveFailed(edit, m_lastBlkOffset);
      else {
	edit->writer->fail(event);
	editDone(edit, ZuMv(event));
      }
    });
  }

  void editDone(EditRef edit, LookupResult result) {
    m_editEnd = MaxOffset;
    auto &writer = *edit->writer;
    bool stopping = writer.m_stopping;
    writer.m_inserting = false;
    if (opened() && edit->notify) editNotify();
    edit->fn(ZuMv(result));
    if (stopping) {
      if (writer.m_ready && writer.m_encoder)
	stop(writer.m_encoder);
      else
	savedBlk();
    }
  }

private:
  void write_loadedBlk(WriteFn fn, ErrorFn errorFn) {
    m_lastBlkData->pin();
    if (m_lastBlkEmpty) {
      write_newWriter(ZuMv(fn));
      return;
    }
    if (m_lastBlk->count() == MaxBlkCount ||
	(Float && m_lastBlkData->data().buf.length() > BlkSize - 3)) {
      write_rollover(ZuMv(fn));
      return;
    }
    // continue writing to partially-full last block
    auto decoder = Blk::decoder<BlockDecoder<Decoder>>(*m_lastBlkData);
    if (!decoder.seek(m_lastBlk->count())) {
      auto data = ZuMv(m_lastBlkData);
      data->unpin();
      errorFn(error("writer block decode failed", m_lastBlkOffset));
      return;
    }
    // construct encoder from decoder to continue writing block
    Encoder encoder{decoder, m_lastBlkData->data().buf.data() + BlkSize};
    if (!encoder) {
      write_rollover(ZuMv(fn));
      return;
    }
    m_writer->encoder(ZuMv(encoder));
    fn(ZmRef<Writer>{m_writer});
  }
  void write_rollover(WriteFn fn) {
    auto data = ZuMv(m_lastBlkData);
    data->unpin();
    pushBlk();
    write_newWriter(ZuMv(fn));
  }
  Encoder newEncoder() {
    return Blk::encoder<BlockDecoder<Decoder>>(
      *m_lastBlkData, m_timeSeries ? Scale::Nano : Scale::Auto);
  }
  void write_newWriter(WriteFn fn) {
    m_writer->encoder(newEncoder());
    // call async to constrain stack depth
    run([this_ = ZmRef(this), writer = m_writer, fn = ZuMv(fn)]() mutable {
      if (this_->m_writer.ptr() == writer.ptr() && !this_->opened() && !writer->m_inserting)
	writer->fail(this_->reopenError());
      fn(this_->m_writer.ptr() == writer.ptr() && !writer->m_stopping ?
	ZuMv(writer) : ZmRef<Writer>{});
    });
  }

  // add first block to series
  void pushFirstBlk() {
    m_lastBlkOffset = 0;
    IndexBlk *indexBlk = new IndexBlk{0};
    m_index.add(indexBlk);
    m_lastBlk = &indexBlk->blks[0];
    m_lastBlkEmpty = true;
    // m_lastBlk->offset(0); // redundant
    m_lastBlkData = newBlkData(m_lastBlkOffset);
  }
  // add subsequent block to series
  void pushBlk() {
    auto offset = m_lastBlk->offset() + m_lastBlk->count();
    ++m_lastBlkOffset;
    IndexBlk *indexBlk = m_index.find(m_lastBlkOffset);
    if (!indexBlk)
      m_index.add(indexBlk = new IndexBlk{m_lastBlkOffset & ~IndexBlkMask});
    m_lastBlk = &indexBlk->blks[m_lastBlkOffset - indexBlk->offset];
    m_lastBlk->offset(offset);
    m_lastBlkBytes = 0;
    m_lastBlkEmpty = true;
    m_lastBlkData = newBlkData(m_lastBlkOffset);
    m_lastBlkData->pin();
  }
  // get Blk from index
  const Blk *getBlk(BlkOffset blkOffset) const {
    ZmRef<IndexBlk> indexBlk = m_index.find(blkOffset);
    if (!indexBlk) return nullptr;
    return &indexBlk->blks[blkOffset - indexBlk->offset];
  }
  // set Blk in index
  Blk *setBlk(BlkOffset blkOffset) {
    if (ZuUnlikely(blkOffset < m_index.head())) return nullptr;
    ZmRef<IndexBlk> indexBlk = m_index.find(blkOffset);
    if (!indexBlk)
      m_index.add(indexBlk = new IndexBlk{blkOffset & ~IndexBlkMask});
    return &indexBlk->blks[blkOffset - indexBlk->offset];
  }

  // main write function
  bool write_(Writer *writer, Value value) {
    auto raw = [value] {
      if constexpr (Decimal) return value.value;
      else return value;
    }();
    return writeBlock(writer, [raw](Encoder &encoder) { return encoder.write(raw); });
  }
  template <typename Emit>
  bool writeBlock(Writer *writer, Emit emit) {
    auto offset = writer->encoder().offset();
    if (offset < MaxBlkCount && emit(writer->m_encoder)) {
      m_lastBlkEmpty = false;
      return true;
    }
    if (!offset) return false;
    if (hasAppended()) {
      writer->finish(m_lastBlk, *m_lastBlkData);
      saveBlk();
      if (ZuUnlikely(writer->failed())) return false;
    } else {
      // The first write after the resume marker did not fit.
      auto data = ZuMv(m_lastBlkData);
      data->unpin();
    }
    pushBlk();
    writer->encoder(newEncoder());
    m_lastBlkEmpty = !emit(writer->m_encoder);
    return !m_lastBlkEmpty;
  }
  // Callbacks may remove any reader or append during this traversal.
  void write_notify() {
    if (m_notifying) {
      m_notifyAgain = true;
      return;
    }
    m_notifying = true;
    do {
      m_notifyAgain = false;
      m_notifyNext = m_liveReaders.headNode();
      while (m_notifyNext) {
	ZmRef<RdrNode> reader = m_notifyNext;
	m_notifyNext = reader->next;
	reader->notify();
      }
    } while (m_notifyAgain);
    m_notifying = false;
  }
  // called from Writer_::write
  bool write(Writer *writer, Value value) {
    if (!canWrite()) return false;
    if constexpr (Decimal) {
      if (ZuUnlikely(m_timeSeries ?
	  !validTimeOffset(value) : *value && !ZuDecimal::valid(value.value))) {
	ZmRef<Writer> hold{writer};
	hold->fail(error(m_timeSeries ? "timestamp out of range" : "decimal out of range",
	  count()));
	return false;
      }
    }
    return wrote(writer, write_(writer, value));
  }

  bool writeTime(Writer *writer, int64_t offset) {
    ZmAssert(m_timeSeries && offset >= 0);
    if (!canWrite()) return false;
    return wrote(writer, writeBlock(writer, [offset](Encoder &encoder) {
      return encoder.writeTime(offset);
    }));
  }

  bool canWrite() {
    if (ZuUnlikely(!opened())) { failUsers(reopenError()); return false; }
    if (ZuUnlikely(m_lastBlkData->state() == ZdbRowState::Aborted)) {
      saveFailed(m_lastBlkOffset);
      return false;
    }
    return true;
  }

  bool wrote(Writer *writer, bool ok) {
    if (ok) {
      if (m_liveReaders.headNode()) write_notify();
    } else if (!writer->failed()) {
      writer->fail(error("append failed", count()));
    }
    return ok;
  }

  // called from Writer::stop
  void stop(Encoder &encoder) {
    if (ZuUnlikely(!opened())) {
      failUsers(reopenError());
      savedBlk();
      return;
    }
    auto &data = m_lastBlkData;
    if (ZuUnlikely(data->state() == ZdbRowState::Aborted)) {
      saveFailed(m_lastBlkOffset);
      savedBlk();
      return;
    }
    // A resumed encoder can have a reset marker without any new values.
    if (m_lastBlkEmpty || !hasAppended()) {
      encoder = {};
      data->unpin();
      if (!m_lastBlkEmpty) data = nullptr;
      savedBlk();
      return;
    }
    encoder.finish();
    m_lastBlk->sync(encoder, *data);
    encoder = {};
    saveBlk();
  }

  Event reopenError() const { return error("series requires reopening", m_lastBlkOffset); }
  void saveFailed(BlkOffset blkOffset);
  void saveFailed(Event);

  void failUsers(const Event &event) {
    if (auto writer = m_writer) {
      if (writer->encoder()) {
	writer->m_encoder = {};
	if (auto data = ZuMv(m_lastBlkData))
	  if (data->state() != ZdbRowState::Aborted) data->unpin();
      }
      writer->m_ready = false;
      writer->fail(event);
    }
    eachReader([&event](auto &reader) { reader->fail(event); });
  }

  // Save the captured block. A rollover can change m_lastBlk before callbacks finish.
  void saveBlk() {
    auto *blk = m_lastBlk;
    auto blkOffset = m_lastBlkOffset;
    auto blkData = ZuMv(m_lastBlkData);
    m_lastBlkBytes = blkData->data().buf.length();
    ++m_pendingSaves;
    auto done = [this_ = ZmRef(this), blkData, blkOffset](BlkData *row) {
      bool open = this_->opened();
      bool ok = open && row && row->commit();
      if (blkData->state() != ZdbRowState::Aborted) blkData->unpin();
      if (!open) this_->failUsers(this_->reopenError());
      else if (!ok) this_->saveFailed(blkOffset);
      --this_->m_pendingSaves;
      this_->savedBlk();
    };
    auto last = fromRaw(blk->template last<PValue>());

    if (blkData->state() == ZdbRowState::Undefined) {
      ZdbRowRef<DBBlk> dbBlk = new ZdbRow<DBBlk>{blkTbl(), m_shard};
      new (dbBlk->ptr_()) DBBlk{
	.blkOffset = blkOffset,
	.offset = blk->offset(),
	.last = last,
	.seriesID = id(),
	.count = blk->count(),
      };
      blkTbl()->insert(ZuMv(dbBlk), [
	this, tbl = blkDataTbl(), blkData = ZuMv(blkData), done = ZuMv(done)
      ](ZdbRow<DBBlk> *row) mutable {
	if (!opened() || !row || !row->commit()) { done(nullptr); return; }
	tbl->insert(ZuMv(blkData), ZuMv(done));
      });
    } else {
      blkTbl()->template findUpd<0>(
	shard(), ZuFwdTuple(id(), blkOffset), [
	  this, tbl = blkDataTbl(), blkData = ZuMv(blkData), done = ZuMv(done),
	  offset = blk->offset(), count = blk->count(), last
	](ZdbRow<DBBlk> *row) mutable {
	  if (!opened() || !row) { done(nullptr); return; }
	  auto &data = row->data();
	  data.offset = offset;
	  data.last = last;
	  data.count = count;
	  if (!row->commit()) { done(nullptr); return; }
	  tbl->template update<>(blkData, ZuMv(done));
	});
    }
  }
  void savedBlk() {
    if (m_pendingSaves || !m_writer) return;
    if (auto fn = ZuMv(m_writer->m_afterSaves)) {
      fn();
      return;
    }
    if (m_writer->m_stopping && !m_writer->m_inserting) {
      auto writer = ZuMv(m_writer);
      writer->stopped();
    }
  }

  // load block from data store
  template <typename L>
  void loadBlk(BlkOffset blkOffset, L &&l) const {
    blkDataTbl()->template find<0>(
      shard(), ZuFwdTuple(id(), blkOffset), ZuFwd<L>(l));
  }

  // Reader management
  void addHistReader(Reader *reader) const {
    m_histReaders.pushNode(node(reader));
  }
  void delHistReader(Reader *reader) const {
    m_histReaders.delNode(node(reader));
  }
  void addLiveReader(Reader *reader) const {
    m_liveReaders.pushNode(node(reader));
  }
  void delLiveReader(Reader *reader) const {
    auto n = node(reader);
    if (m_notifyNext == n) m_notifyNext = n->next;
    m_liveReaders.delNode(n);
  }

  bool hasAppended() const {
    return m_writer && m_writer->encoder() &&
      m_lastBlk->offset() + m_writer->encoder().offset() > m_writer->m_savedEnd;
  }

  unsigned blockCount(const Blk *blk) const {
    if (blk == m_lastBlk) {
      if (m_lastBlkEmpty) return 0;
      if (m_writer && m_writer->encoder()) return m_writer->encoder().offset();
    }
    return blk->count();
  }

  const Blk *block(BlkOffset blkOffset) const {
    return blkOffset == m_lastBlkOffset ? m_lastBlk : getBlk(blkOffset);
  }

  const uint8_t *blockEnd(const Blk *blk, const BlkData *data) const {
    if (blk == m_lastBlk && m_writer && m_writer->encoder()) {
      const auto &encoder = m_writer->encoder();
      if constexpr (Float)
	return encoder.pos() + bool(encoder.outBits());
      else
	return encoder.pos();
    }
    const auto &buf = data->data().buf;
    return buf.data() + buf.length();
  }

  ZeException readError(const char *operation, Offset offset) const {
    return ZeEXCEPT(Error, "Zdf", ([
      name = ZeString{name()}, id = id(), operation, offset
    ](auto &s) {
      s << name << " (series " << id << ") " << operation
	<< " failed at offset " << offset;
    }));
  }

  BlkOffset seekBlk(BlkOffset first, uint64_t n, Offset target) const {
    return first + ZuSearchPos(ZuSearch<false>(n, [this, first, target](auto i) {
      auto blk = block(first + i);
      if (ZuUnlikely(!blk)) throw readError("seek", target);
      return target >= blk->offset() + blockCount(blk) ? 1 : -1;
    }));
  }

  BlkOffset findBlk(BlkOffset first, uint64_t n, Value target) const {
    if (!m_lastBlk || !n) return m_lastBlkOffset + 1;
    if (first + n - 1 == m_lastBlkOffset && !blockCount(m_lastBlk)) --n;
    const bool appended = hasAppended();
    auto i = ZuSearchPos(ZuSearch<false>(n, [this, first, target, appended](auto i) {
      auto blk = block(first + i);
      if (ZuUnlikely(!blk)) throw readError("find", first + i);
      auto last = blk == m_lastBlk && appended ?
	m_writer->encoder().last() : blk->template last<PValue>();
      return fromRaw(last) < target ? 1 : -1;
    }));
    return i < n ? first + i : m_lastBlkOffset + 1;
  }

  // called from Reader::purge()
  // - purge index up to, but not including, blkOffset
  void purge(BlkOffset blkOffset) {
    if (!opened() || m_editEnd != MaxOffset || frameEditPending()) return;
    if (!dbSeries()) {
      m_dbSeries = nullptr;
      ZiLogEvent(error("purge requires reopening series", blkOffset));
      return;
    }
    if (ZuUnlikely(!m_lastBlkOffset)) return;
    // The upper bound is exclusive, so the final block can be the new head.
    if (ZuUnlikely(blkOffset > m_lastBlkOffset)) blkOffset = m_lastBlkOffset;
    blkOffset &= ~IndexBlkMask;
    if (blkOffset <= m_index.head()) return;
    bool committed = false;
    seriesTbl()->update(m_dbSeries, [blkOffset, &committed](ZdbRow<DB::Series> *row) {
      if (!row) return;
      row->data().blkOffset = blkOffset;
      committed = bool(row->commit());
    });
    if (committed) {
      m_index.head(blkOffset);
      return;
    }
    if (!dbSeries()) m_dbSeries = nullptr;
    ZiLogEvent(error("purge update failed", blkOffset));
  }

private:
  Store			*m_store = nullptr;
  DataFrame		*m_frameOwner = nullptr;
  ZdbRowRef<DB::Series>	m_dbSeries;
  Shard			m_shard;
  SeriesID		m_id;
  IDString		m_name;
  mutable Index		m_index;
  Blk			*m_lastBlk = nullptr;
  ZmRef<BlkData>	m_lastBlkData;
  BlkOffset		m_lastBlkOffset = 0;
  unsigned		m_lastBlkBytes = BlkSize;
  unsigned		m_pendingSaves = 0;
  Offset		m_editEnd = MaxOffset;
  Offset		m_editRank = MaxOffset;
  mutable ReaderList	m_liveReaders;
  mutable ReaderList	m_histReaders;
  mutable RdrNode	*m_notifyNext = nullptr;
  bool			m_notifying = false;
  bool			m_notifyAgain = false;
  ZmRef<Writer>		m_writer;
  bool			m_lastBlkEmpty = false;
  uint64_t		m_generation = 0;
  bool			m_timeSeries;
};

class TimeSeries : public Series<DeltaDecoder<DecimalDecoder>> {
  using Base = Series<DeltaDecoder<DecimalDecoder>>;

friend Store;

  TimeSeries(Store *store, ZdbRowRef<DB::Series> dbSeries) :
    Base{store, ZuMv(dbSeries), true}
  {
    m_epoch = this->dbSeries()->data().epoch.as_time();
  }

public:
  virtual ~TimeSeries() = default;

  static constexpr SeriesType::T Type = SeriesType::Time;

  ZuTime epoch() const { return m_epoch; }

  // The common time origin is inclusive. Any difference between two accepted
  // offsets is also representable by the signed delta encoder.
  bool timeOffset(ZuTime time, int64_t &offset) const {
    if (ZuUnlikely(!*time || !*m_epoch)) return false;
    auto ns = (int128_t(time.sec()) - m_epoch.sec()) * NanoScale +
      time.nsec() - m_epoch.nsec();
    if (ZuUnlikely(ns < 0 || ns > ZuCmp<int64_t>::maximum())) return false;
    offset = int64_t(ns);
    return true;
  }

  static ZuDecimal decimalOffset(int64_t offset) {
    return ZuDecimal{ZuDecimal::Unscaled{int128_t(offset) * NanoScale}};
  }

  ZuTime time(ZuDecimal offset) const {
    if (ZuUnlikely(!validTimeOffset(offset))) return {};
    return time(int64_t(offset.value / NanoScale));
  }

  ZuTime time(int64_t offset) const {
    return ZuTime{offset / NanoScale, offset % NanoScale} + m_epoch;
  }

private:
  ZuTime		m_epoch;
};

// Reader implementation

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::seekFwd(Offset offset)
{
  reader.series()->seekFwd(&reader, reader.m_blkOffset, offset);
}

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::seekRev(Offset offset)
{
  reader.series()->seekRev(&reader, reader.m_blkOffset, offset);
}

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::findFwd(Value value)
{
  reader.series()->findFwd(&reader, reader.m_blkOffset, value);
}

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::findRev(Value value)
{
  reader.series()->findRev(&reader, reader.m_blkOffset, value);
}

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::pause()
{
  reader.pause();
}

template <typename Decoder>
inline Offset Reader<Decoder>::Ctrl::stop(StopFn fn)
{
  return reader.stop(ZuMv(fn));
}

template <typename Decoder>
inline void Reader<Decoder>::schedule()
{
  if (m_scheduled) return;
  m_scheduled = true;
  m_series->run([reader = ZmRef(node(this))] {
    reader->m_scheduled = false;
    if (reader->m_state == RdrState::Stopping)
      reader->finishStop();
    else
      reader->nextValue();
  });
}

template <typename Decoder>
inline void Reader<Decoder>::seek(
  BlkOffset blkOffset, Offset offset, Target target)
{
  using namespace RdrState;
  if (m_state != Reading && m_state != Live) return;
  unpin();
  if (m_state == Live) goHist();
  m_blkOffset = blkOffset;
  m_next = offset;
  m_target = ZuMv(target);
  schedule();
}

template <typename Decoder>
inline void Reader<Decoder>::resume()
{
  ZmAssert(m_series->invoked());
  m_paused = false;
  if (m_state == RdrState::Reading || m_state == RdrState::Live) schedule();
}

template <typename Decoder>
inline void Reader<Decoder>::unpin()
{
  m_sealed = false;
  m_decoder = {};
  if (auto data = ZuMv(m_blkData))
    if (data->state() != ZdbRowState::Aborted) data->unpin();
}

template <typename Decoder>
inline void Reader<Decoder>::detach()
{
  using namespace RdrState;
  if (m_state == Live)
    m_series->delLiveReader(this);
  else if (m_state == Reading || m_state == Loading)
    m_series->delHistReader(this);
  unpin();
}

template <typename Decoder>
inline Offset Reader<Decoder>::stop(StopFn fn)
{
  ZmAssert(m_series->invoked());
  using namespace RdrState;

  auto offset = m_next;
  if (m_state == Stopped) {
    fn();
    return offset;
  }
  if (m_state == Stopping) {
    if (fn) {
      m_stopFn = [prev = ZuMv(m_stopFn), fn = ZuMv(fn)] {
	prev();
	fn();
      };
    }
    return offset;
  }
  auto self = ZmRef(node(this));
  detach();
  m_state = Stopping;
  m_stopFn = ZuMv(fn);
  m_fn = {};
  m_errorFn = {};
  m_caughtUpFn = {};
  m_followFn = {};
  m_dest = {};
  if (!m_pending) schedule();
  return offset;
}

template <typename Decoder>
inline void Reader<Decoder>::goLive()
{
  using namespace RdrState;
  if (m_state == Live) return;
  m_series->delHistReader(this);
  m_state = Live;
  m_series->addLiveReader(this);
}

template <typename Decoder>
inline void Reader<Decoder>::goHist()
{
  using namespace RdrState;
  m_series->delLiveReader(this);
  m_state = Reading;
  m_series->addHistReader(this);
}

template <typename Decoder>
inline bool Reader<Decoder>::loadBlk()
{
  using namespace RdrState;
  auto blk = m_series->block(m_blkOffset);
  if (!blk) {
    fail(m_series->readError("locate block", m_next));
    return false;
  }
  if (m_next < blk->offset()) m_next = blk->offset();
  if (m_blkOffset == m_series->m_lastBlkOffset && m_series->m_lastBlkData) {
    loaded(m_series->m_lastBlkData);
    return bool(m_blkData);
  }

  if (m_state == Live) goHist();
  m_pending = true;
  m_state = Loading;
  m_series->loadBlk(m_blkOffset,
    [reader = ZmRef(node(this))](ZmRef<BlkData> data) {
      reader->loaded(ZuMv(data));
    });
  return bool(m_blkData);
}

template <typename Decoder>
inline void Reader<Decoder>::loaded(ZmRef<BlkData> data)
{
  using namespace RdrState;
  m_pending = false;
  if (m_state == Stopped) return;
  if (m_state == Stopping) {
    schedule();
    return;
  }
  if (m_state == Loading) m_state = Reading;
  if (m_reload) {
    m_reload = false;
    nextValue();
    return;
  }
  auto blk = m_series->block(m_blkOffset);
  if (!m_series->opened()) { fail(m_series->reopenError()); return; }
  if (!blk || !data || data->state() == ZdbRowState::Aborted) {
    fail(m_series->readError("load block", m_next));
    return;
  }
  m_blkData = ZuMv(data);
  m_blkData->pin();
  m_blkFirst = blk->offset();
  m_blkEnd = m_blkFirst + m_series->blockCount(blk);
  m_sealed = m_blkOffset != m_series->m_lastBlkOffset;
  m_decoder = {
    m_blkData->data().buf.data(), m_series->blockEnd(blk, m_blkData)};
  nextValue();
}

template <typename Decoder>
inline void Reader<Decoder>::nextValue()
{
  using namespace RdrState;
  if (m_state != Reading && m_state != Live) return;
  if (!m_series->opened()) { fail(m_series->reopenError()); return; }
  if (m_series->m_editEnd != MaxOffset || m_series->frameEditing()) return;
  if (m_keep && !m_doneFn) return;
  if (m_running || m_scheduled || m_paused) return;
  m_running = true;
  drain();
  m_running = false;
}

template <typename Decoder>
inline void Reader<Decoder>::drain()
{
  using namespace RdrState;

  const bool finite = m_end != MaxOffset;
  Ctrl ctrl{*this};
  while ((m_state == Reading || m_state == Live) &&
      !m_paused && !m_scheduled) {
    if (!m_series->opened()) { fail(m_series->reopenError()); return; }
    auto end = m_series->count();
    if (m_end < end) end = m_end;
    if (finite && m_dest.length() && m_filled == m_dest.length()) {
      complete(ReadRange{m_filled, m_next});
      return;
    }
    if (m_next >= end) {
      if (finite) {
	auto next = m_target.template is<Value>() ? end : m_next;
	complete(ReadRange{m_filled, next});
	return;
      }
      if (m_state == Live) return;
      goLive();
      if (!m_caughtUp) {
	m_caughtUp = true;
	if (auto fn = m_followFn)
	  fn(ctrl, FollowEvent{});
	else if (auto caughtUp = ZuMv(m_caughtUpFn))
	  caughtUp();
      }
      continue;
    }

    if (m_blkOffset < m_series->head()) {
      unpin();
      m_blkOffset = MaxOffset;
    }
    if (m_blkOffset == MaxOffset) {
      try {
	m_blkOffset = m_series->seekBlk(
	  m_series->head(), m_series->blkCount(), m_next);
      } catch (ZeException &e) {
	fail(ZuMv(e));
	return;
      }
    }
    if (!m_blkData && !loadBlk()) return;
    if (ZuUnlikely(m_blkData->state() == ZdbRowState::Aborted)) {
      fail(m_series->readError("load block", m_next));
      return;
    }
    if (!m_sealed) {
      auto blk = m_series->block(m_blkOffset);
      if (ZuUnlikely(!blk)) { fail(m_series->readError("locate block", m_next)); return; }
      m_decoder.extend(m_series->blockEnd(blk, m_blkData));
      m_blkEnd = m_blkFirst + m_series->blockCount(blk);
      m_sealed = m_blkOffset != m_series->m_lastBlkOffset;
    }
    auto blockEnd = m_blkEnd;

    if (m_next >= blockEnd) {
      unpin();
      ++m_blkOffset;
      continue;
    }
    if (m_next < m_blkFirst) m_next = m_blkFirst;
    auto offset = m_blkFirst + m_decoder.offset();
    if (m_next > offset && !m_decoder.seek(m_next - offset)) {
      fail(m_series->readError("seek within block", m_next));
      return;
    }

    if (m_target.template is<Value>()) {
      auto value = m_target.template p<Value>();
      bool found = m_decoder.search(
	[value](PValue skip, unsigned rle) {
	  return Series::fromRaw(skip) < value ? rle : 0;
	});
      m_next = m_blkFirst + m_decoder.offset();
      if (found && m_next < blockEnd) {
	m_target = {};
	if (finite) {
	  complete(ReadRange{0, m_next < end ? m_next : end});
	  return;
	}
      } else {
	if (m_next < blockEnd) {
	  fail(m_series->readError("decode block", m_next));
	  return;
	}
	m_next = blockEnd;
	// Keep the lower bound pending across the transition to live.
	if (m_next < end) {
	  unpin();
	  ++m_blkOffset;
	}
	continue;
      }
    }

    if (m_dest.length()) {
      auto limit = blockEnd < end ? blockEnd : end;
      auto capacity = m_dest.length() - m_filled;
      if (limit - m_next > capacity) limit = m_next + capacity;
      while (m_next < limit) {
	PValue raw;
	if (ZuUnlikely(!m_decoder.read(raw))) {
	  fail(m_series->readError("decode block", m_next));
	  return;
	}
	m_dest[m_filled++] = Series::fromRaw(raw);
	++m_next;
      }
      continue;
    }

    PValue raw;
    if (!m_decoder.read(raw)) {
      fail(m_series->readError("decode block", m_next));
      return;
    }
    auto value = Series::fromRaw(raw);

    ++m_next;
    if (auto fn = m_followFn)
      fn(ctrl, value);
    else if (auto fn = m_fn)
      if (!fn(ctrl, value)) return;
  }
}

template <typename Decoder>
inline void Reader<Decoder>::finishStop()
{
  if (m_pending) return;
  m_state = RdrState::Stopped;
  m_paused = false;
  if (auto fn = ZuMv(m_doneFn))
    fn(m_series->readError("cancel read", m_next));
  auto fn = ZuMv(m_stopFn);
  fn();
}

template <typename Decoder>
inline void Reader<Decoder>::fail(ZeException e)
{
  if (m_state == RdrState::Stopped || m_state == RdrState::Stopping) return;
  auto self = ZmRef(node(this));
  m_failed = true;
  if (m_end != MaxOffset) {
    complete(ZuMv(e));
    return;
  }
  detach();
  m_state = RdrState::Stopped;
  m_fn = {};
  m_caughtUpFn = {};
  if (auto fn = ZuMv(m_followFn)) {
    Ctrl ctrl{*this};
    fn(ctrl, ZuMv(e));
  } else {
    auto errorFn = ZuMv(m_errorFn);
    errorFn(ZuMv(e));
  }
}

template <typename Decoder>
inline void Reader<Decoder>::complete(ReadResult result)
{
  auto self = ZmRef(node(this));
  if (!m_keep || result.type()) {
    detach();
    m_state = RdrState::Stopped;
  }
  m_dest = {};
  auto fn = ZuMv(m_doneFn);
  fn(ZuMv(result));
}

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::purge()
{
  const_cast<Series *>(reader.series())->purge(reader.m_blkOffset);
}

// Writer implementation

template <typename Decoder, typename PValue>
inline bool Writer__<Decoder, PValue>::write(Value value)
{
  if (ZuUnlikely(!ready())) return false;

  ZmRef<Writer__> hold{this};

  ZiAssert(m_series, "Zdf",
    (), "internal error - attempt to use closed Writer", return false);

  return m_series->write(static_cast<Writer<Decoder> *>(this), value);
}

template <typename Decoder, typename PValue>
inline bool Writer__<Decoder, PValue>::writeTime(int64_t offset)
{
  if (ZuUnlikely(!ready())) return false;
  ZmRef<Writer__> hold{this};
  return m_series->writeTime(static_cast<Writer<Decoder> *>(this), offset);
}

template <typename Decoder, typename PValue>
inline bool Writer__<Decoder, PValue>::insertAt(
  Offset rank, Value value, typename Series::LookupFn fn, Offset nullGap, bool notify)
{
  if (ZuUnlikely(!ready())) return false;
  return m_series->insertAt(
    static_cast<Writer<Decoder> *>(this), rank, value, ZuMv(fn), nullGap, notify);
}

template <typename Decoder, typename Value>
void Writer__<Decoder, Value>::stop(StopFn fn)
{
  if (!m_series) { fn(); return; }
  if (m_stopping) {
    if (fn) {
      if (m_stopFn)
	m_stopFn = [first = ZuMv(m_stopFn), next = ZuMv(fn)] {
	  first();
	  next();
	};
      else
	m_stopFn = ZuMv(fn);
    }
    return;
  }
  ZmRef<Writer__> hold{this};
  m_stopping = true;
  m_stopFn = ZuMv(fn);
  if (m_inserting) return;
  if (!m_ready) {
    m_series->savedBlk();
    return;
  }
  m_series->stop(m_encoder);
}

template <typename Decoder, typename Value>
void Writer__<Decoder, Value>::stopped() {
  auto series = ZuMv(m_series);
  m_errorFn = {};
  auto fn = ZuMv(m_stopFn);
  fn();
}

} // namespace Zdf

#endif /* ZdfSeries_HH */

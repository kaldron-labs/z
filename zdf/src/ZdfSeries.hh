//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Series
// - chunked into blocks
// - compressed (see ZdfCompress)
// - fixed (ZuFixed) and floating point (64bit double)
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
#include <zof/ZuFixed.hh>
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

// the decoder determines the value type (fixed or floating point)
template <typename Decoder_>
class Reader : public ZmObject {
public:
  using Decoder = Decoder_;
  using Series = Zdf::Series<Decoder>;
  using PValue = Decoder::Value; // primitive value
  enum { Fixed = ZuIsSame<PValue, int64_t>{} };
  using Value = ZuIf<Fixed, ZuFixed, double>;

private:
friend Series;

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
  NDP ndp() const { return m_ndp; }
  Offset offset() const { return m_next; }

  // the reader control interface is passed to the app's read callback
  class Ctrl;
friend Ctrl;
  class Ctrl {
  friend Reader;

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

  void read(ZuSpan<Value> dest, Offset end, ReadDoneFn doneFn) {
    m_dest = dest;
    m_end = end;
    m_doneFn = ZuMv(doneFn);
    start();
    nextValue();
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
  BlkOffset		m_blkOffset = MaxOffset;
  ZmRef<BlkData>	m_blkData;
  NDP			m_ndp = 0;
  RdrState::T		m_state = RdrState::Stopped;
  Target		m_target;
  Decoder		m_decoder;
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
public:
  using Encoder = Zdf::Encoder<Decoder>;
  using Series = Zdf::Series<Decoder>;
  using PValue = PValue_;

private:
  friend Series;

protected:
  Writer__(Series *series, Offset offset, ErrorFn errorFn) :
    m_owner{series->frameOwner()}, m_series{series},
    m_offset{offset}, m_errorFn{ZuMv(errorFn)} { }
public:
  virtual ~Writer__() = default;

  Series *series() const { return m_series; }
  Offset offset() const { return m_offset; }
  const Encoder &encoder() const { return m_encoder; }
  bool failed() const { return m_failed; }

  // append value to series, notifying any live readers
  bool write(PValue);

  // stop writing (idempotent)
  void stop(StopFn fn = {});

protected:
  template <typename ...NDP>
  void finish(Blk *lastBlk, NDP... ndp) {
    m_encoder.finish();
    lastBlk->sync(m_encoder, m_encoder.last(), ndp...);
  }

private:
  void stopped();

  void fail(ZeException error) {
    m_failed = true;
    auto errorFn = ZuMv(m_errorFn);
    stop();
    errorFn(ZuMv(error));
  }

  template <typename L> void encoder(L &&l) {
    m_encoder = ZuFwd<L>(l)();
    m_ready = true;
  }
  bool encode(PValue value) { return m_encoder.write(value); }

  SeriesOwner	m_owner;
  ZmRef<Series>	m_series;
  Offset	m_offset = 0;
  Encoder	m_encoder;
  ErrorFn	m_errorFn;
  StopFn	m_stopFn;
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
class Writer_<Decoder, int64_t> :
  public ZmHeap<Writer_<Decoder, int64_t>>,
  public Writer__<Decoder, int64_t>
{
friend inline ZuStringT<"Zdf.Writer"> ZmHeapID(Writer_ *);

  using Base = Writer__<Decoder, int64_t>;

public:
  using typename Base::Series;

private:
  friend Series;

protected:
  Writer_(Series *series, Offset offset, ErrorFn errorFn, NDP ndp) :
    Base{series, offset, ZuMv(errorFn)}, m_ndp{ndp} { }
public:
  virtual ~Writer_() = default;

  NDP ndp() const { return m_ndp; }

  void finish(Blk *lastBlk) {
    Base::finish(lastBlk, m_ndp);
  }

private:
  NDP		m_ndp;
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
  using Encoder = Zdf::Encoder<Decoder>;
  using Reader = Zdf::Reader<Decoder>;
  using ReadFn = Reader::Fn;
  using ReadDoneFn = Reader::ReadDoneFn;
  using LookupFn = ZmFn<void(LookupResult), ZmFnHeapID<"Zdf.Series.LookupFn">>;
  using Writer = Zdf::Writer<Decoder>;
  using WriteFn = ZmFn<void(ZmRef<Writer>),
    ZmFnHeapID<"Zdf.Series.WriteFn">>;
  using PValue = Decoder::Value;
  enum { Fixed = ZuIsSame<PValue, int64_t>{} };
  using Value = ZuIf<Fixed, ZuFixed, double>;

private:
  using ReaderList = Zdf::ReaderList<Decoder>;
  using RdrNode = Zdf::RdrNode<Decoder>;

protected:
  using DBSeries = ZuIf<Fixed, DB::SeriesFixed, DB::SeriesFloat>;
  using DBBlk = ZuIf<Fixed, DB::BlkFixed, DB::BlkFloat>;

private:
friend Store;
friend DataFrame;
friend DFWriter;
template <typename> friend class Zdf::Reader;
template <typename, typename> friend class Writer__;

  DataFrame *frameOwner() const { return m_frameOwner; }
  void frameOwner(DataFrame *owner) { m_frameOwner = owner; }

protected:
  Series(Store *store, ZdbRowRef<DBSeries> dbSeries, bool timeSeries = false) :
    m_store{store}, m_dbSeries{ZuMv(dbSeries)}, m_timeSeries{timeSeries}
  {
    m_dbSeries->pin();
    // these are immutable and frequently accessed, so cache them
    m_shard = m_dbSeries->shard();
    m_id = m_dbSeries->data().id;
    m_name = &m_dbSeries->data().name;
  }

public:
  virtual ~Series() { m_dbSeries->unpin(); }

  Store *store() const { return m_store; }
  bool opened() const { return m_opened; }
  ZdbRow<DBSeries> *dbSeries() const { return m_dbSeries; }
  unsigned shard() const { return m_shard; }
  SeriesID id() const { return m_id; }
  const IDString &name() const { return *m_name; }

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

    unsigned n = blkCount();
    if (ZuUnlikely(!n)) return 0;
    auto blk = lastBlk();
    if (ZuUnlikely(!blk)) return 0;
    unsigned size = m_lastBlkBytes;
    if (auto data = blk->blkData.ptr())
      size = blockEnd(blk, data) - data->data().buf.data();
    return (n - 1) * BlkSize + size;
  }

  // The writable destination remains borrowed until completion.
  void read(Offset first, ZuSpan<Value> dest, ReadDoneFn doneFn) const {
    ZmAssert(invoked());
    const auto end = count();
    if (first == MaxOffset) first = end;
    if (!dest.length() || first >= end) {
      doneFn(ReadRange{0, first});
      return;
    }
    ZmRef<Reader> reader = new RdrNode{this, first};
    reader->read(dest, end, ZuMv(doneFn));
  }

  // Locate the first value >= target in a monotonic series.
  // An absent match returns the captured end.
  void lookup(Value value, LookupFn fn) const {
    lookup(0, value, ZuMv(fn));
  }

  void lookup(Offset first, Value value, LookupFn fn) const {
    ZmAssert(invoked());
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
    try {
      blkOffset = findBlk(head(), blkCount(), value);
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
  bool active() const;

  void open(auto fn) {
    ZmAssert(invoked());

    m_index.head(m_dbSeries->data().blkOffset);
    const auto &data = m_dbSeries->data();
    blkTbl()->template nextRows<0>(
      ZuFwdTuple(data.id, data.blkOffset), true, IndexBlkSize,
      ZuLambda{[
	this_ = ZmRef(this), fn = ZuMv(fn), rowRcvd = false, done = false
      ](auto &&self, auto result, unsigned) mutable {
	if (done) return;
	using Row = ZuStructTuple<DBBlk>;
	if (result.template is<Row>()) { // fill index
	  if (!this_->open_loadBlk(result.template p<Row>())) goto opened;
	  const_cast<bool &>(rowRcvd) = true; // clang needs const_cast
	} else { // complete
	  if (!this_->active()) goto opened;
	  if (!rowRcvd) goto opened;
	  const_cast<bool &>(rowRcvd) = false; // clang needs const_cast
	  this_->blkTbl()->template nextRows<0>(
	    ZuFwdTuple(this_->m_dbSeries->data().id, this_->m_lastBlkOffset),
	    false, IndexBlkSize, ZuMv(self));
	}
	return;
      opened:
	const_cast<bool &>(done) = true; // clang needs const_cast
	// run open callback on the correct shard
	this_->run([this_ = ZuMv(this_), fn = ZuMv(fn)]() mutable {
	  if (!this_->active()) {
	    fn(nullptr);
	    return;
	  }
	  this_->m_opened = true;
	  fn(ZuMv(this_));
	});
      }});
  }

  // load an individual block header into the index during open
  template <typename Row>
  bool open_loadBlk(const Row &row) {
    BlkOffset blkOffset = row.template p<1>();
    auto blk = setBlk(blkOffset);
    if (!blk) return false;
    if constexpr (Fixed)
      blk->init(
	row.template p<2>(), row.template p<4>(),
	row.template p<5>(), row.template p<3>());
    else
      blk->init(
	row.template p<2>(), row.template p<4>(),
	row.template p<3>());
    m_lastBlk = blk;
    m_lastBlkOffset = blkOffset;
    return true;
  }

  ZdbTable<DB::BlkData> *blkDataTbl() const;
  ZuIf<Fixed, ZdbTable<DB::SeriesFixed> *, ZdbTable<DB::SeriesFloat> *>
  seriesTbl() const;
  ZuIf<Fixed, ZdbTable<DB::BlkFixed> *, ZdbTable<DB::BlkFloat> *>
  blkTbl() const;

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
      ([name = IDString{name()}, op, offset](auto &s) {
	s << name << ": " << op << " at offset " << offset;
      }));
  }

  // On the owning shard, a busy writer slot returns false without callbacks.
  // On acceptance the ready callback may run inline or after a block load.
  template <typename ...NDP, ZuIfT<sizeof...(NDP) == Fixed, int> = 0>
  bool write(WriteFn fn, ErrorFn errorFn, NDP... ndp) {
    auto writer = claimWriter(ZuMv(errorFn), ndp...);
    if (!writer) return false;
    auto failed = [writer](ZeException error) { writer->fail(ZuMv(error)); };
    prepareWriter(ZuMv(writer), [fn = ZuMv(fn)](ZmRef<Writer> ready) mutable {
      if (ready) fn(ZuMv(ready));
    }, ZuMv(failed), ndp...);
    return true;
  }

private:
  template <typename ...NDP, ZuIfT<sizeof...(NDP) == Fixed, int> = 0>
  ZmRef<Writer> claimWriter(ErrorFn errorFn, NDP... ndp) {
    ZmAssert(invoked());
    if constexpr (Fixed) ZuAssert(ZuTraits<NDP...>::IsIntegral);

    if (m_writer) return {};
    auto offset = count();
    m_writer = new Writer{this, offset, ZuMv(errorFn), ndp...};
    return m_writer;
  }

  template <typename ...NDP, ZuIfT<sizeof...(NDP) == Fixed, int> = 0>
  void prepareWriter(ZmRef<Writer> writer, WriteFn fn, ErrorFn errorFn, NDP... ndp) {
    if (!m_lastBlk) pushFirstBlk();
    if (m_lastBlk->blkData) {
      write_loadedBlk(ZuMv(fn), ZuMv(errorFn), ndp...);
    } else if (m_lastBlkEmpty) {
      m_lastBlk->blkData = newBlkData(m_lastBlkOffset);
      write_loadedBlk(ZuMv(fn), ZuMv(errorFn), ndp...);
    } else {
      auto blkOffset = m_lastBlkOffset;
      loadBlk(blkOffset, [
	this_ = ZmRef(this), writer = ZuMv(writer), fn = ZuMv(fn),
	errorFn = ZuMv(errorFn), blkOffset, ndp...
      ](ZmRef<BlkData> blkData) mutable {
	if (this_->m_writer.ptr() != writer.ptr()) {
	  fn(ZmRef<Writer>{});
	} else if (!blkData) {
	  errorFn(this_->error("writer block lookup failed", blkOffset));
	} else {
	  this_->m_lastBlk->blkData = ZuMv(blkData);
	  this_->write_loadedBlk(ZuMv(fn), ZuMv(errorFn), ndp...);
	}
      });
    }
  }

public:
  // stop all readers
  void stopReading() {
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
    readers.all([](auto &&reader) { reader->stop(); });
  }

  // stop writer
  void stopWriting(StopFn fn = {}) {
    ZmAssert(invoked());

    if (m_writer) m_writer->stop(ZuMv(fn));
    else fn();
  }

private:
  template <typename ...NDP, ZuIfT<sizeof...(NDP) == Fixed, int> = 0>
  void
  write_loadedBlk(WriteFn fn, ErrorFn errorFn, NDP... ndp) {
    m_lastBlk->blkData->pin();
    if (m_lastBlkEmpty) {
      write_newWriter(ZuMv(fn), ndp...);
      return;
    }
    bool newBlk = m_lastBlk->space() < 3;		// need >3 bytes' space
    if constexpr (Fixed)
      if (!newBlk && m_lastBlk->ndp() != (..., ndp))	// NDP must coincide
	newBlk = true;
    if (newBlk) {
      auto data = ZuMv(m_lastBlk->blkData);
      data->unpin();
      pushBlk();
      write_newWriter(ZuMv(fn), ndp...);
      return;
    }
    // continue writing to partially-full last block
    auto &buf = m_lastBlk->blkData->data().buf;
    Decoder decoder{buf.data(), buf.data() + buf.length()};
    if (!decoder.seek(m_lastBlk->count())) {
      auto data = ZuMv(m_lastBlk->blkData);
      data->unpin();
      errorFn(error("writer block decode failed", m_lastBlkOffset));
      return;
    }
    // construct encoder from decoder to continue writing block
    m_writer->encoder([&decoder, &buf]{
      return Encoder{decoder, buf.data() + BlkSize};
    });
    fn(ZmRef<Writer>{m_writer});
  }
  template <typename ...NDP, ZuIfT<sizeof...(NDP) == Fixed, int> = 0>
  void
  write_newWriter(WriteFn fn, NDP... ndp) {
    if constexpr (Fixed) m_lastBlk->ndp(ndp...);
    m_writer->encoder([this]{ return m_lastBlk->encoder<Decoder>(this); });
    // call async to constrain stack depth
    run([this_ = ZmRef(this), writer = m_writer, fn = ZuMv(fn)]() mutable {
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
    m_lastBlk->blkData = newBlkData(m_lastBlkOffset);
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
    m_lastBlk->blkData = newBlkData(m_lastBlkOffset);
    m_lastBlk->blkData->pin();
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

  // store the first value in a new series (used for subsequent searching)
  bool write_firstValue(Value value) {
    bool committed = false;
    seriesTbl()->template update<>(m_dbSeries, [value, &committed](ZdbRow<DBSeries> *row) {
      if (!row) return;
      auto &data = row->data();
      if constexpr (Fixed) {
	data.first = value.mantissa;
	data.ndp = value.ndp;
      } else {
	data.first = value;
      }
      committed = bool(row->commit());
    });
    return committed;
  }
  // main write function
  bool write_(Writer *writer, PValue value) {
    auto offset = writer->encoder().offset();
    if (ZuUnlikely(!(writer->offset() + offset))) {
      if constexpr (Fixed) {
	auto ndp = writer->ndp();
	if (!write_firstValue(ZuFixed{value, ndp})) return false;
	m_lastBlk->ndp(ndp);
      } else {
	if (!write_firstValue(value)) return false;
      }
    }
    if (offset < MaxBlkCount && writer->encode(value)) {
      m_lastBlkEmpty = false;
      return true;
    }
    if (!offset) return false;
    writer->finish(m_lastBlk);
    saveBlk();
    pushBlk();
    writer->encoder([this]() { return m_lastBlk->encoder<Decoder>(this); });
    if constexpr (Fixed) m_lastBlk->ndp(writer->ndp());
    m_lastBlkEmpty = !writer->encode(value);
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
  bool write(Writer *writer, PValue value) {
    if constexpr (ZuIsSame<Decoder, DeltaDecoder<>>{})
      if (ZuUnlikely(value < 0 && m_timeSeries)) {
	ZmRef<Writer> hold{writer};
	hold->fail(error("timestamp below epoch", count()));
	return false;
      }
    bool ok = write_(writer, value);
    if (ok) write_notify();
    else writer->fail(error("append failed", count()));
    return ok;
  }

  // called from Writer::stop
  template <typename ...NDP, ZuIfT<sizeof...(NDP) == Fixed, int> = 0>
  void
  stop(Encoder &encoder, NDP... ndp) {
    if (m_lastBlkEmpty) {
      encoder = {};
      m_lastBlk->blkData->unpin();
      savedBlk();
      return;
    }
    encoder.finish();
    m_lastBlk->sync(encoder, encoder.last(), ndp...);
    encoder = {};
    saveBlk(m_writer);
  }

  // Save the captured block. A rollover can change m_lastBlk before callbacks finish.
  void saveBlk(ZmRef<Writer> stopping = {}) {
    auto *blk = m_lastBlk;
    auto blkOffset = m_lastBlkOffset;
    auto blkData = ZuMv(blk->blkData);
    m_lastBlkBytes = blkData->data().buf.length();
    auto done = [
      this_ = ZmRef(this), stopping = ZuMv(stopping), blkData, blkOffset
    ](BlkData *row) {
      if (!row || !row->commit())
	ZiLogEvent(this_->error("save block failed", blkOffset));
      blkData->unpin();
      if (stopping && this_->m_writer.ptr() == stopping.ptr()) this_->savedBlk();
    };
    auto last = [blk] {
      if constexpr (Fixed) return blk->last.fixed;
      else return blk->last.float_;
    }();

    if (blkData->state() == ZdbRowState::Undefined) {
      ZdbRowRef<DBBlk> dbBlk = new ZdbRow<DBBlk>{blkTbl(), m_shard};
      new (dbBlk->ptr_()) DBBlk{
	.blkOffset = blkOffset,
	.offset = blk->offset(),
	.last = last,
	.seriesID = id(),
	.count = blk->count(),
      };
      if constexpr (Fixed) dbBlk->ptr()->ndp = blk->ndp();
      blkTbl()->insert(ZuMv(dbBlk), [
	tbl = blkDataTbl(), blkData = ZuMv(blkData), done = ZuMv(done)
      ](ZdbRow<DBBlk> *row) mutable {
	if (!row || !row->commit()) { done(nullptr); return; }
	tbl->insert(ZuMv(blkData), ZuMv(done));
      });
    } else {
      blkTbl()->template findUpd<0>(
	shard(), ZuFwdTuple(id(), blkOffset), [
	  tbl = blkDataTbl(), blkData = ZuMv(blkData), done = ZuMv(done),
	  offset = blk->offset(), count = blk->count(), ndp = blk->ndp(), last
	](ZdbRow<DBBlk> *row) mutable {
	  if (!row) { done(nullptr); return; }
	  auto &data = row->data();
	  data.offset = offset;
	  data.last = last;
	  data.count = count;
	  if constexpr (Fixed) data.ndp = ndp;
	  if (!row->commit()) { done(nullptr); return; }
	  tbl->template update<>(blkData, ZuMv(done));
	});
    }
  }
  void savedBlk() {
    if (m_writer && m_writer->m_stopping) {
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
      if constexpr (Fixed)
	return encoder.pos();
      else
	return encoder.pos() + bool(encoder.outBits());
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
    auto i = ZuSearchPos(ZuSearch<false>(n, [this, first, target](auto i) {
      auto blk = block(first + i);
      if (ZuUnlikely(!blk)) throw readError("find", first + i);
      PValue last;
      if (blk == m_lastBlk && m_writer && m_writer->encoder())
	last = m_writer->encoder().last();
      else if constexpr (Fixed)
	last = blk->last.fixed;
      else
	last = blk->last.float_;
      if constexpr (Fixed)
	return ZuFixed{last, blk->ndp()} < target ? 1 : -1;
      else
	return last < target ? 1 : -1;
    }));
    return i < n ? first + i : m_lastBlkOffset + 1;
  }

  // called from Reader::purge()
  // - purge index up to, but not including, blkOffset
  void purge(Reader *reader, BlkOffset blkOffset) {
    if (ZuUnlikely(!m_lastBlkOffset)) return;
    // The upper bound is exclusive, so the final block can be the new head.
    if (ZuUnlikely(blkOffset > m_lastBlkOffset)) blkOffset = m_lastBlkOffset;
    blkOffset &= ~IndexBlkMask;
    if (blkOffset <= m_index.head()) return;
    auto prevBlk = getBlk(blkOffset - 1);
    ZiAssert(prevBlk, "Zdf",
      (name = ZeString{name()}),
      name << " internal error - null prevBlk", return);
    seriesTbl()->template update<>(m_dbSeries,
      [this, prevBlk, blkOffset](ZdbRow<DBSeries> *row) {
	if (!row) {
	  ZiLogEvent(error("purge update failed", blkOffset));
	  return;
	}
	auto &data = row->data();
	if constexpr (Fixed) {
	  data.first = prevBlk->last.fixed;
	  data.ndp = prevBlk->ndp();
	} else {
	  data.first = prevBlk->last.float_;
	}
	data.blkOffset = blkOffset;
	if (row->commit()) m_index.head(blkOffset);
	else ZiLogEvent(error("purge commit failed", blkOffset));
      });
  }

private:
  Store			*m_store = nullptr;
  DataFrame		*m_frameOwner = nullptr;
  ZdbRowRef<DBSeries>	m_dbSeries;
  Shard			m_shard;
  SeriesID		m_id;
  const IDString	*m_name = nullptr;
  mutable Index		m_index;
  Blk			*m_lastBlk = nullptr;
  BlkOffset		m_lastBlkOffset = 0;
  unsigned		m_lastBlkBytes = BlkSize;
  mutable ReaderList	m_liveReaders;
  mutable ReaderList	m_histReaders;
  mutable RdrNode	*m_notifyNext = nullptr;
  bool			m_notifying = false;
  bool			m_notifyAgain = false;
  ZmRef<Writer>		m_writer;
  bool			m_lastBlkEmpty = false;
  bool			m_opened = false;
  bool			m_timeSeries;
};

class TimeSeries : public Series<DeltaDecoder<>> {
  using Base = Series<DeltaDecoder<>>;

friend Store;

  TimeSeries(Store *store, ZdbRowRef<Base::DBSeries> dbSeries) :
    Base{store, ZuMv(dbSeries), true}
  {
    m_epoch = this->dbSeries()->data().epoch.as_time();
  }

public:
  virtual ~TimeSeries() = default;

  ZuTime epoch() const { return m_epoch; }

private:
  static constexpr int64_t pow10_9 = 1000000000L;
public:
  // The common time origin is inclusive. Any difference between two accepted
  // offsets is also representable by the signed delta encoder.
  bool timeOffset(ZuTime time, int64_t &offset) const {
    if (ZuUnlikely(!*time || !*m_epoch)) return false;
    auto ns = (int128_t(time.sec()) - m_epoch.sec()) * pow10_9 +
      time.nsec() - m_epoch.nsec();
    if (ZuUnlikely(ns < 0 || ns > ZuCmp<int64_t>::maximum())) return false;
    offset = int64_t(ns);
    return true;
  }

  ZuTime time(int64_t offset) const {
    return ZuTime{offset / pow10_9, offset % pow10_9} + m_epoch;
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
  m_decoder = {};
  if (auto data = ZuMv(m_blkData)) data->unpin();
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
  if (blk->blkData) {
    loaded(blk->blkData);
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
  if (m_state == Stopping) {
    schedule();
    return;
  }
  if (m_state == Loading) m_state = Reading;
  auto blk = m_series->block(m_blkOffset);
  if (!blk || !data) {
    fail(m_series->readError("load block", m_next));
    return;
  }
  m_blkData = ZuMv(data);
  m_blkData->pin();
  m_blkFirst = blk->offset();
  m_ndp = blk->ndp();
  m_decoder = {
    m_blkData->data().buf.data(), m_series->blockEnd(blk, m_blkData)};
  nextValue();
}

template <typename Decoder>
inline void Reader<Decoder>::nextValue()
{
  using namespace RdrState;
  if (m_running || m_scheduled || m_paused) return;
  if (m_state != Reading && m_state != Live) return;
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
    auto blk = m_series->block(m_blkOffset);
    if (ZuUnlikely(!blk)) {
      fail(m_series->readError("locate block", m_next));
      return;
    }
    m_decoder.extend(m_series->blockEnd(blk, m_blkData));
    auto blockEnd = m_blkFirst + m_series->blockCount(blk);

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
	[value, ndp = m_ndp](PValue skip, unsigned rle) {
	  if constexpr (Fixed)
	    return ZuFixed{skip, ndp} < value ? rle : 0;
	  else
	    return skip < value ? rle : 0;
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

    PValue raw;
    if (!m_decoder.read(raw)) {
      fail(m_series->readError("decode block", m_next));
      return;
    }
    Value value;
    if constexpr (Fixed)
      value = ZuFixed{raw, m_ndp};
    else
      value = raw;

    ++m_next;
    if (m_dest.length())
      m_dest[m_filled++] = value;
    else if (auto fn = m_followFn)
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
  detach();
  m_state = RdrState::Stopped;
  m_dest = {};
  auto fn = ZuMv(m_doneFn);
  fn(ZuMv(result));
}

template <typename Decoder>
inline void Reader<Decoder>::Ctrl::purge()
{
  const_cast<Series *>(reader.series())->purge(&reader, reader.m_blkOffset);
}

// Writer implementation

template <typename Decoder, typename Value>
inline bool Writer__<Decoder, Value>::write(Value value)
{
  if (ZuUnlikely(m_failed || m_stopping || !m_ready)) return false;

  ZmRef<Writer__> hold{this};

  ZiAssert(m_series, "Zdf",
    (), "internal error - attempt to use closed Writer", return false);

  return m_series->write(static_cast<Writer<Decoder> *>(this), value);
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
  if (!m_ready) {
    m_series->savedBlk();
    return;
  }
  if constexpr (ZuIsSame<Value, int64_t>{}) {
    NDP ndp = static_cast<Writer<Decoder> *>(this)->ndp();
    m_series->stop(m_encoder, ndp);
  } else {
    m_series->stop(m_encoder);
  }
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

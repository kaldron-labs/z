//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZtScratch.hh>

#include <zof/ZdfStore.hh>

namespace Zdf {

using ReadSelection = ZtArray<ReadSeries, ZtArrayHeapID<"Zdf.ReadSelection">>;

static Event readError(const char *message) {
  return ZeEXCEPT(Error, "Zdf", ([message](auto &s) { s << message; }));
}

static Offset seriesEnd(const DataFrame::SeriesInfo &info) {
  return info.end();
}

bool DataFrame::needsRepair() const
{
  if (!m_repair) return false;
  if (m_writing || m_editing || !opened()) return true;
  // An interrupted creation can be completed by repairing a missing
  // component directly. Wait for every component writer to drain.
  auto end = count();
  for (const auto &info : m_series) {
    if (info.end() != end || info.series.cdispatch([](auto, const auto &s) {
      if (!s->opened()) return true;
      using Series = typename ZuDecay<decltype(s)>::T;
      if constexpr (ZuIsSame<Series, SymSeries>{}) return !!s->m_codes->m_writer;
      else return !!s->m_writer;
    })) return true;
  }
  m_repair = false;
  return false;
}

Offset DataFrame::SeriesInfo::retained() const {
  auto head = series.cdispatch([](auto, const auto &s) { return s->firstOffset(); });
  return head ? start + head : 0;
}

Offset DataFrame::SeriesInfo::inserted() const {
  return series.cdispatch([](auto, const auto &s) { return s->inserted(); });
}

bool DataFrame::SeriesInfo::editing() const {
  return series.cdispatch([](auto, const auto &s) { return s->editing(); });
}

static bool checkRead(const DataFrame &frame, ZuSpan<const ReadSeries> selection) {
  if (!selection.length()) return false;
  const auto &list = frame.seriesList();
  for (const auto &entry : selection) {
    auto index = entry.p<0>();
    const auto &buffer = entry.p<1>();
    if (index >= list.length() || buffer.type() != list[index].valueType())
      return false;
    if (!buffer.cdispatch([](auto, auto span) { return !span.length() || span.data(); }))
      return false;
  }
  return true;
}

static bool checkKey(const DataFrame &frame, SeriesIndex index, const SeriesValue &key) {
  const auto &list = frame.seriesList();
  if (index >= list.length()) return false;
  const auto &info = list[index];
  return (((info.field->props | info.field->type->props) & ZfVFieldProp::Index()) != 0) &&
    key.type() == info.valueType() &&
    key.cdispatch([](auto, auto value) {
      using Value = decltype(value);
      if constexpr (ZuIsSame<Value, ZuCSpan>{} || ZuIsSame<Value, ZuBSpan>{}) return false;
      else if constexpr (ZuIsSame<decltype(value), ZuDecimal>{})
	return ZuDecimal::valid(value.value);
      else return !ZuNull(value);
    });
}

static SeriesIndex timeIndex(const DataFrame &frame) {
  const auto &list = frame.seriesList();
  for (unsigned i = 0; i < list.length(); ++i)
    if (list[i].primary) return i;
  return NoSeries;
}

static bool timeKey(
  const DataFrame::SeriesInfo &info, ZuDateTime time, SeriesValue &key)
{
  auto &series = *info.series.p<ZmRef<TimeSeries>>();
  int64_t ns = 0;
  if (time < series.epoch() || series.timeOffset(time, ns)) {
    key = TimeSeries::decimalOffset(ns);
    return true;
  }
  return false;
}

// Exclude appends after the captured end from this search.
static void locateSeries(
  const DataFrame::SeriesInfo &info, Offset first, Offset end,
  SeriesValue key, DataFrame::LocateFn fn)
{
  info.series.cdispatch([&info, &key, &fn, first, end](auto, const auto &series) {
    using Series = typename ZuDecay<decltype(series)>::T;
    using Value = typename Series::Value;
    if constexpr (!ZuIsSame<Value, ZuCSpan>{} && !ZuIsSame<Value, ZuBSpan>{}) {
      auto start = info.start;
      auto floor = first > start ? first - start : 0;
      series->locate(floor, key.p<Value>(), [
	start, end, fn = ZuMv(fn)
      ](LocateResult result) mutable {
	if (!result.type()) {
	  auto offset = result.p<Offset>();
	  result.p<Offset>() = offset >= end - start ? end : start + offset;
	}
	fn(end, ZuMv(result));
      });
    }
  });
}

void DataFrame::locate(SeriesIndex index, SeriesValue key, LocateFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(0, reopenError()); return; }
  if (!checkKey(*this, index, key)) {
    fn(0, readError("invalid dataframe index or key"));
    return;
  }
  if (needsRepair()) { fn(0, readError("dataframe requires repair")); return; }
  if (m_editing) {
    m_waiting.push(TaskFn{[this, index, key, fn = ZuMv(fn)]() mutable {
      locate(index, key, ZuMv(fn));
    }});
    return;
  }
  const auto &info = seriesList()[index];
  locateSeries(info, 0, info.end(), key, [
    self = ZmRef{this}, index, key, start = info.start, inserted = info.inserted(),
    fn = ZuMv(fn)
  ](Offset end, LocateResult result) mutable {
    const auto &info = self->seriesList()[index];
    if (!self->opened() || self->m_editing || self->needsRepair() ||
	info.start != start || info.inserted() != inserted)
      self->locate(index, key, ZuMv(fn));
    else fn(end, ZuMv(result));
  });
}

void DataFrame::locateTime(ZuDateTime time, LocateFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(0, reopenError()); return; }
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time) {
    fn(0, readError("invalid dataframe time index or key"));
    return;
  }
  const auto &info = seriesList()[index];
  SeriesValue key;
  if (needsRepair()) { fn(0, readError("dataframe requires repair")); return; }
  if (m_editing) {
    m_waiting.push(TaskFn{[this, time, fn = ZuMv(fn)]() mutable {
      locateTime(time, ZuMv(fn));
    }});
    return;
  }
  if (!timeKey(info, time, key)) {
    auto end = seriesEnd(info);
    fn(end, end);
    return;
  }
  locate(index, ZuMv(key), ZuMv(fn));
}

void DirectSelection::init(const DataFrame &frame, ZuSpan<const ReadSeries> selection)
{
  const auto &list = frame.seriesList();
  auto direct = [&list](SeriesIndex i) {
    return list[i].series.cdispatch([](auto, const auto &series) {
      using Series = typename ZuDecay<decltype(series)>::T;
      return bool(Series::Direct);
    });
  };
  for (const auto &entry : selection)
    if (direct(entry.p<0>())) {
      m_entries.length(selection.length(), false);
      break;
    }
  if (!m_entries) return;
  using Slots = ZtArray<unsigned, ZtArrayHeapID<"Zdf.Read.DirectSlots">>;
  auto slots = ZtScratch(Slots, list.length());
  slots.length(list.length(), false);
  for (auto &slot : slots) slot = NoSeries;
  for (unsigned i = 0; i < selection.length(); ++i) {
    const auto &entry = selection[i];
    if (!direct(entry.p<0>())) {
      m_entries[i] = {i, NoSeries};
      continue;
    }
    auto &first = slots[entry.p<0>()];
    if (first == NoSeries) {
      first = i;
      m_entries[i] = {i, m_runs++};
    } else {
      m_entries[i] = m_entries[first];
    }
  }
}

static void readFailed(DFReadDoneFn &fn, Event error)
{
  DFReaderContext result;
  result.error = ZuMv(error);
  fn(result);
}

struct ReadJoin : public ZmHeap<ReadJoin>, public ZmPolymorph {
friend inline ZuStringT<"Zdf.ReadJoin"> ZmHeapID(ReadJoin *);

  struct Position {
    Offset			  start;
    Offset			  inserted;
  };

  ZmRef<const DataFrame>	frame;
  DFReadDoneFn			fn;
  DFReaderContext		progress;
  Event				error;
  Offset			request;
  Offset			limit;
  ReadSelection			selection;
  SeriesIndex			index;
  SeriesValue			key;
  unsigned			pending = 0;
  ReadBatch			*batch;
  DeliveryRuns			*receiver;
  DeliveryRuns			pins;
  DirectSelection		local;
  const DirectSelection		*bindings;
  using Positions = ZtArray<Position, ZtArrayHeapID<"Zdf.Read.Positions">>;
  Positions			positions;
  uint64_t			charge = 0;

  const DFReaderContext &context() const { return progress; }

  ReadJoin(
    const DataFrame *df, Offset first, Offset end, DFReadDoneFn done,
    ReadBatch *buffers, DeliveryRuns *runs, const DirectSelection *direct,
    SeriesIndex lookup, SeriesValue value)
  :
    frame{df}, fn{ZuMv(done)}, request{first}, limit{end},
    index{lookup}, key{value}, batch{buffers}, receiver{runs}, bindings{direct}
  { }

  ~ReadJoin() override {
    if (charge) frame->m_store->releaseRead(frame->shard(), charge, 0);
  }

  void fail(Event event) {
    pins.clear();
    progress.error = ZuMv(event);
    fn(context());
  }

  const DataFrame::SeriesInfo &input(unsigned i) const {
    return frame->seriesList()[i == selection.length() ? index : selection[i].p<0>()];
  }

  bool wait() {
    if (!frame->opened()) { fail(frame->reopenError()); return true; }
    if (frame->needsRepair()) { fail(readError("dataframe requires repair")); return true; }
    if (frame->m_editing) {
      frame->m_waiting.push(DataFrame::TaskFn{ZmRef{this}, ZmFnPtr<&ReadJoin::resume>{}});
      return true;
    }
    for (unsigned i = 0; i < positions.length(); ++i)
      if (input(i).editing()) {
	input(i).series.cdispatch([this](auto, const auto &series) {
	  series->afterEdit({ZmRef{this}, ZmFnPtr<&ReadJoin::resume>{}});
	});
	return true;
      }
    return false;
  }

  void resume() {
    if (wait()) return;
    if (batch && progress.inRows) batch->release();
    pins.clear();
    error = {};
    progress = {};
    for (unsigned i = 0; i < positions.length(); ++i) {
      const auto &info = input(i);
      positions[i] = {info.start, info.inserted()};
    }
    if (index == NoSeries) fill(request, limit);
    else {
      const auto &info = frame->seriesList()[index];
      locateSeries(info, 0, info.end(), key, {ZmRef{this}, ZmFnPtr<&ReadJoin::located>{}});
    }
  }

  bool stale() {
    if (wait()) return true;
    for (unsigned i = 0; i < positions.length(); ++i) {
      const auto &info = input(i);
      if (positions[i].start != info.start || positions[i].inserted != info.inserted()) {
	resume();
	return true;
      }
    }
    return false;
  }

  void located(Offset end, LocateResult result) {
    if (stale()) return;
    if (result.type()) { fail(ZuMv(result.p<1>())); return; }
    fill(result.p<0>(), end);
  }

  void complete() {
    if (--pending || stale()) return;
    if (!error && !pins.valid()) error = readError("dataframe read block save aborted");
    if (error) { fail(ZuMv(error)); return; }
    if (*bindings) for (unsigned i = 0; i < selection.length(); ++i) {
      auto primary = bindings->primary(i);
      if (primary == i) continue;
      selection[primary].p<1>().cdispatch([this, i](auto, auto src) {
	auto dest = selection[i].p<1>().p<decltype(src)>();
	if (src.data() == dest.data()) return;
	for (Offset j = 0; j < progress.inRows; ++j) dest[j] = src[j];
      });
    }
    if (receiver) *receiver = ZuMv(pins);
    progress.outRows = progress.inRows;
    progress.next += progress.outRows;
    fn(context());
    if (!receiver) pins.clear();
  }

  void done(Offset count, Offset next, ReadResult result) {
    if (result.type()) {
      if (!error) error = ZuMv(result.p<1>());
    } else {
      const auto &actual = result.p<0>();
      if (!error && (actual.filled != count || actual.next != next))
	error = ZeEXCEPT(Error, "Zdf", ([
	  name = ZeString{frame->m_encodedKey}, first = progress.next
	](auto &s) { s << name << " projected read changed range at offset " << first; }));
    }
    complete();
  }

  static void read(
    const DataFrame &frame, Offset first, Offset end,
    ZuSpan<const ReadSeries> selection, DFReadDoneFn fn,
    ReadBatch *batch = nullptr, DeliveryRuns *receiver = nullptr,
    const DirectSelection *bindings = nullptr, SeriesIndex index = NoSeries,
    SeriesValue key = {})
  {
    ZmRef<ReadJoin> join = new ReadJoin{
      &frame, first, end, ZuMv(fn), batch, receiver, bindings, index, key
    };
    auto n = uint64_t(selection.length());
    auto bytes = n * sizeof(ReadSeries) + (n + (index != NoSeries)) * sizeof(Position);
    if (!bindings) {
      for (const auto &entry : selection) {
	auto codec = frame.seriesList()[entry.p<0>()].codec;
	if (codec == DataFrame::Codec::Str || codec == DataFrame::Codec::Bytes) {
	  bytes += n * sizeof(DirectSelection::Entry);
	  break;
	}
      }
    }
    if (!frame.m_store->reserveRead(frame.shard(), bytes, 0)) {
      join->fail(readError("dataframe read descriptor limit exceeded"));
      return;
    }
    join->charge = bytes;
    join->selection = ReadSelection{selection};
    join->positions.length(n + (index != NoSeries));
    if (!bindings) {
      join->local.init(frame, selection);
      join->bindings = &join->local;
    }
    if (*join->bindings) {
      auto runs = join->bindings->runs();
      auto storage = uint64_t(runs) * sizeof(DeliveryPins);
      if (!frame.m_store->reserveRead(frame.shard(), storage, 0)) {
	join->fail(readError("dataframe read delivery limit exceeded"));
	return;
      }
      join->charge += storage;
      join->pins.init(runs);
    }
    join->resume();
  }

  void fill(Offset, Offset);
};

void ReadJoin::fill(Offset first, Offset end)
{
  auto head = Offset{0};
  auto capacity = MaxOffset;
  const auto &list = frame->seriesList();
  for (const auto &entry : selection) {
    const auto &info = list[entry.p<0>()];
    if (auto offset = info.retained(); offset > head) head = offset;
    if (auto offset = seriesEnd(info); offset < end) end = offset;
    auto length = entry.p<1>().cdispatch(
      [](auto, auto span) -> Offset { return span.length(); });
    if (length < capacity) capacity = length;
  }
  if (first == MaxOffset) first = end;
  else if (first < head) first = head;
  auto count = first < end ? end - first : 0;
  if (capacity < count) count = capacity;
  progress.next = first;
  progress.inRows = count;
  if (!count) { fn(context()); return; }

  pending = 1;
  for (unsigned i = 0; !error && i < selection.length(); ++i) {
    const auto &entry = selection[i];
    if (*bindings && bindings->primary(i) != i) continue;
    const auto &info = list[entry.p<0>()];
    info.series.cdispatch([this, &info, &entry, first, count, i](auto, const auto &series) {
      using Series = typename ZuDecay<decltype(series)>::T;
      using Value = typename Series::Value;
      auto dest = entry.p<1>().p<ZuSpan<Value>>();
      Offset prefix = first < info.start ? info.start - first : 0;
      if (prefix > count) prefix = count;
      for (Offset i = 0; i < prefix; ++i) dest[i] = ZuCmp<Value>::null();
      if (prefix == count) return;
      auto physical = first + prefix - info.start;
      auto length = count - prefix;
      auto cursor = batch ? batch->cursor<typename Series::Reader>(i) : nullptr;
      if constexpr (!Series::Direct) {
	if (!frame->m_store->reserveRead(frame->shard(), 0, 1)) {
	  error = ZeEXCEPT(Error, "Zdf", ([index = entry.p<0>(), first](auto &s) {
	    s << "read fill limit exceeded for series " << index << " at offset " << first;
	  }));
	  return;
	}
      }
      ++pending;
      ReadDoneFn callback = [
	join = ZmRef{this}, next = physical + length, length
      ](ReadResult result) {
	if constexpr (!Series::Direct)
	  join->frame->m_store->releaseRead(join->frame->shard(), 0, 1);
	join->done(length, next, ZuMv(result));
      };
      if constexpr (Series::Direct)
	series->readSpans(
	  physical, {dest.data() + prefix, length}, ZuMv(callback),
	  cursor, pins[bindings->slot(i)]);
      else
	series->read(physical, {dest.data() + prefix, length}, ZuMv(callback), cursor);
    });
  }
  complete();
}

void DataFrame::read(
  Offset first, ZuSpan<const ReadSeries> selection, DFReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { readFailed(fn, reopenError()); return; }
  if (!checkRead(*this, selection)) {
    readFailed(fn, readError("invalid dataframe read selection"));
    return;
  }
  ReadJoin::read(*this, first, MaxOffset, selection, ZuMv(fn));
}

void DataFrame::readUntil(
  Offset first, Offset end, ZuSpan<const ReadSeries> selection,
  DFReadDoneFn fn, ReadBatch &batch) const
{
  ZmAssert(invoked());
  ReadJoin::read(*this, first, end, selection, ZuMv(fn), &batch);
}

void DataFrame::readBy(
  SeriesIndex index, SeriesValue key,
  ZuSpan<const ReadSeries> selection, DFReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { readFailed(fn, reopenError()); return; }
  if (!checkRead(*this, selection) || !checkKey(*this, index, key)) {
    readFailed(fn, readError("invalid dataframe indexed read"));
    return;
  }
  ReadJoin::read(*this, 0, MaxOffset, selection, ZuMv(fn), nullptr, nullptr, nullptr,
    index, key);
}

void DataFrame::readTime(
  ZuDateTime time, ZuSpan<const ReadSeries> selection, DFReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { readFailed(fn, reopenError()); return; }
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time || !checkRead(*this, selection)) {
    readFailed(fn, readError("invalid dataframe time read"));
    return;
  }
  SeriesValue key;
  if (needsRepair()) { readFailed(fn, readError("dataframe requires repair")); return; }
  if (!timeKey(seriesList()[index], time, key)) {
    if (m_editing) {
      m_waiting.push(TaskFn{[this, index, fn = ZuMv(fn)]() mutable {
	DFReaderContext result;
	if (needsRepair()) result.error = readError("dataframe requires repair");
	else result.next = seriesList()[index].end();
	fn(result);
      }});
      return;
    }
    DFReaderContext result;
    result.next = seriesEnd(seriesList()[index]);
    fn(result);
    return;
  }
  readBy(index, ZuMv(key), selection, ZuMv(fn));
}

bool FollowCtrl::reserve(uint64_t bytes)
{
  if (!m_frame->m_store->reserveRead(m_frame->shard(), bytes, 0)) {
    m_context.error = readError("dataframe follow descriptor limit exceeded");
    return false;
  }
  m_charge += bytes;
  return true;
}

FollowCtrl::FollowCtrl(DataFrame *frame, ZuSpan<const SeriesIndex> selection, DeliverFn fn) :
  m_frame{frame}, m_deliver{ZuMv(fn)}
{
  if (!m_deliver || !selection.length()) return;
  const auto &list = frame->seriesList();
  for (auto i : selection)
    if (i >= list.length()) return;
  if (!reserve(selection.length() * (sizeof(ReadSeries) + sizeof(ReadBatch::Cursor)))) return;
  m_selection.size(selection.length());
  for (auto i : selection)
    m_selection.push(ReadSeries{i, SeriesBuffer{}});
  m_valid = true;
}

FollowCtrl::FollowCtrl(DataFrame *frame, ZuSpan<const ReadSeries> selection, BatchFn fn) :
  m_frame{frame}, m_batch{ZuMv(fn)}, m_capacity{MaxOffset}
{
  if (!m_batch || !checkRead(*frame, selection)) return;
  for (const auto &entry : selection) {
    auto n = entry.p<1>().cdispatch([](auto, auto span) { return span.length(); });
    if (!n) return;
    if (n < m_capacity) m_capacity = n;
  }
  if (!reserve(selection.length() * (sizeof(ReadSeries) + sizeof(ReadBatch::Cursor)))) return;
  m_selection = Selection{selection};
  m_valid = true;
}

FollowCtrl::~FollowCtrl() = default;

void FollowCtrl::pause() {
  if (m_frame) ZmAssert(m_frame->invoked());
  m_live = false;
  m_paused = true;
}

void FollowCtrl::resume() {
  if (!m_frame) return;
  ZmAssert(m_frame->invoked());
  ZmRef<FollowCtrl> hold{this};
  m_paused = false;
  pump();
}

void FollowCtrl::seek(Offset first) {
  if (!m_frame) return;
  ZmAssert(m_frame->invoked());
  ZmRef<FollowCtrl> hold{this};
  m_live = false;
  m_index = NoSeries;
  m_impossible = false;
  m_context.next = first == MaxOffset && m_valid ? end() : first;
  discard();
  m_repositioned = m_pending;
  pump();
}

Offset FollowCtrl::stop(StopFn fn) {
  ZmRef<FollowCtrl> hold{this};
  if (m_frame) ZmAssert(m_frame->invoked());
  if (fn) m_stopFn = ZuMv(fn);
  m_stopped = true;
  discard();
  detach();
  settle();
  return m_context.next;
}

void FollowCtrl::detach() {
  if (!m_linked) return;
  m_linked = false;
  for (auto dispatch = m_frame->m_dispatch; dispatch; dispatch = dispatch->prev)
    if (dispatch->next == this) dispatch->next = m_nextReader;
  if (m_nextReader) m_nextReader->m_prev = m_prev;
  if (m_prev) m_prev->m_nextReader = m_nextReader;
  else m_frame->m_readers = m_nextReader;
  m_prev = nullptr;
  m_nextReader = nullptr;
  auto linked = ZmRef<FollowCtrl>::acquire(this);
}

void FollowCtrl::discard() {
  m_buffered = m_shift = 0;
  m_liveBatch = false;
  // A callback can seek or stop while it still borrows the current batch.
  if (!m_delivering) m_pins.clear();
}

void FollowCtrl::settle() {
  if (!m_stopped || m_pending || m_delivering) return;
  auto frame = ZuMv(m_frame);
  m_selection.null();
  m_buffers.null();
  m_direct = {};
  m_pins = {};
  if (m_charge) {
    frame->m_store->releaseRead(frame->shard(), m_charge, 0);
    m_charge = 0;
  }
  m_deliver = {};
  m_batch = {};
  m_caughtUpFn = {};
  auto error = ZuMv(m_error);
  if (error && m_context.error.type()) error(m_context.error.p<1>());
  if (auto fn = ZuMv(m_stopFn)) fn();
}

void FollowCtrl::fail(ZeException error) {
  if (!m_context.error.type()) m_context.error = ZuMv(error);
  stop();
}

void FollowCtrl::notify() {
  if (!m_frame) return;
  ZmAssert(m_frame->invoked());
  if (m_frame->m_writing) return;
  if (m_delivering) {
    m_notified = true;
    return;
  }
  ZmRef<FollowCtrl> hold{this};
  pump();
}

void FollowCtrl::start() {
  if (m_stopped) return;
  auto &frame = *m_frame;
  ZmAssert(frame.invoked());
  const auto &list = frame.seriesList();
  if (!frame.opened()) { fail(frame.reopenError()); return; }
  if (!m_valid) {
    fail(readError("invalid dataframe follow selection or callback"));
    return;
  }
  uint64_t bytes = 0;
  bool direct = false;
  for (const auto &entry : m_selection) {
    const auto &info = list[entry.p<0>()];
    if (info.codec == DataFrame::Codec::Str || info.codec == DataFrame::Codec::Bytes)
      direct = true;
    if (!m_batch)
      bytes += ZuSwitch::dispatch<SeriesValue::N>(info.valueType(), [](auto i) {
	return ReadBatch::Size * sizeof(SeriesValue::Type<i>);
      });
  }
  if (direct) bytes += m_selection.length() * sizeof(DirectSelection::Entry);
  if (!reserve(bytes)) { stop(); return; }
  if (m_batch) m_buffers.initCursors(m_selection.length());
  else m_buffers.init(m_selection, [&list](SeriesIndex i) { return list[i].valueType(); });
  m_direct.init(frame, m_selection);
  if (!reserve(m_direct.runs() * sizeof(DeliveryPins))) { stop(); return; }
  m_pins.init(m_direct.runs());

  ref(); // the active list holds a reference until stop
  m_linked = true;
  m_nextReader = frame.m_readers;
  if (m_nextReader) m_nextReader->m_prev = this;
  frame.m_readers = this;

  m_started = true;
  pump();
}

Offset FollowCtrl::end() const {
  const auto &list = m_frame->seriesList();
  // Only the final component can establish a complete row, even when
  // the follower projects an earlier field and flushes after a failure.
  auto end = list[list.length() - 1].end();
  if (m_index != NoSeries && list[m_index].end() < end) end = list[m_index].end();
  for (const auto &entry : m_selection)
    if (auto offset = seriesEnd(list[entry.p<0>()]); offset < end) end = offset;
  return end;
}

void FollowCtrl::locate() {
  const auto &info = m_frame->seriesList()[m_index];
  m_searchEnd = info.end();
  m_pending = true;
  auto first = m_context.next == MaxOffset ? 0 : m_context.next;
  locateSeries(info, first, m_searchEnd, m_key,
    {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::located>{}});
}

void FollowCtrl::located(Offset, LocateResult result) {
  m_pending = false;
  if (m_stopped) {
    settle();
    return;
  }
  if (m_repositioned) {
    m_repositioned = false;
    pump();
    return;
  }
  if (result.type()) {
    fail(ZuMv(result.p<1>()));
    return;
  }
  m_context.next = result.p<0>();
  m_matched = m_context.next != m_searchEnd;
  pump();
}

void FollowCtrl::load(Offset first, Offset count) {
  m_live = false;
  m_pending = true;
  m_base = first;
  m_limit = first + count;
  ReadJoin::read(*m_frame, first, m_limit, m_selection,
    {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::loaded>{}}, &m_buffers, &m_pins, &m_direct);
}

void FollowCtrl::loaded(const DFReaderContext &result) {
  m_pending = false;
  if (m_stopped) {
    discard();
    settle();
    return;
  }
  if (m_repositioned) {
    discard();
    m_repositioned = false;
    pump();
    return;
  }
  if (result.error.type()) {
    m_context.inRows += result.inRows;
    fail(result.error.p<1>());
    return;
  }
  if (result.outRows != m_limit - m_base || result.next != m_limit) {
    fail(readError("projected dataframe follow changed range"));
    return;
  }
  m_buffered = result.next;
  if (m_batch) m_context.inRows += result.inRows;
  pump();
}

void FollowCtrl::deliver(Offset offset, unsigned pos, ZuSpan<const SeriesValue> live) {
  if (!m_pins.valid()) {
    fail(readError("dataframe follow block save aborted"));
    return;
  }
  m_delivering = true;
  if (m_batch) {
    if (m_liveBatch && m_direct) {
      for (unsigned i = 0; i < m_selection.length(); ++i) {
	auto slot = m_direct.slot(i);
	if (slot == NoSeries) continue;
	m_selection[i].p<1>().dispatch([this, slot](auto, auto span) {
	  using T = typename decltype(span)::T;
	  if constexpr (ZuIsSame<T, ZuCSpan>{} || ZuIsSame<T, ZuBSpan>{})
	    m_pins[slot].publish(span);
	});
      }
    }
    auto n = m_buffered - offset;
    m_context.next = m_buffered + m_shift;
    m_shift = 0;
    m_liveBatch = false;
    m_context.outRows += n;
    m_batch(*this, ReadRange{n, m_buffered});
  } else {
    m_context.next = offset + 1;
    ++m_context.inRows;
    ++m_context.outRows;
    m_deliver(*this, offset, pos, live);
  }
  m_delivering = false;
  if (m_context.next >= m_buffered) m_pins.clear();
  settle();
}

void FollowCtrl::caughtUp() {
  m_live = true;
  m_caughtUp = true;
  if (!m_caughtUpFn) return;
  m_delivering = true;
  m_caughtUpFn();
  m_delivering = false;
  settle();
}

// Fill the same buffers as replay and retain direct payloads for the posted flush.
void FollowCtrl::append(
  Offset offset, ZuSpan<const SeriesValue> tuple, ZuSpan<const DirectSlot> data)
{
  if (m_context.next >= m_buffered) m_base = m_buffered = m_context.next;
  m_liveBatch = true;
  ++m_context.inRows;
  auto pos = offset - m_base;
  for (unsigned i = 0; i < m_selection.length(); ++i) {
    auto &entry = m_selection[i];
    auto index = entry.p<0>();
    const auto &value = tuple[index];
    if (m_direct && m_direct.slot(i) != NoSeries) {
      if (m_direct.primary(i) != i) continue;
      auto &pins = m_pins[m_direct.slot(i)];
      ZuBSpan bytes = value.is<ZuBSpan>() ? value.p<ZuBSpan>() : ZuBSpan{value.p<ZuCSpan>()};
      if ((!pos && !pins.prepare(m_frame->m_store, m_frame->shard(), m_capacity)) ||
	  !pins.append(bytes)) {
	fail(ZeEXCEPT(Error, "Zdf", ([index, offset](auto &s) {
	  s << "read limit exceeded for series " << index << " at offset " << offset;
	})));
	return;
      }
      if (data && data[index].pin.row() && (!pins || data[index].first))
	pins.pin(data[index].pin.row());
      continue;
    }
    entry.p<1>().dispatch([pos, &value](auto, auto span) {
      span[pos] = value.p<typename decltype(span)::T>();
    });
  }
  ++m_buffered;
  if (m_buffered - m_base == m_capacity) {
    pump();
  } else if (!m_flushPosted) {
    m_flushPosted = true;
    m_frame->run({ZmRef{this}, [](FollowCtrl *self) {
      self->m_flushPosted = false;
      self->pump();
    }});
  }
}

void FollowCtrl::onTuple(
  Offset offset, ZuSpan<const SeriesValue> tuple, ZuSpan<const DirectSlot> data)
{
  if (m_stopped || m_paused || m_pending) return;
  if (!m_frame->opened()) { fail(m_frame->reopenError()); return; }
  if (m_delivering) {
    m_notified = true;
    return;
  }
  if (m_shift && m_liveBatch) {
    deliver(m_context.next, 0);
    if (m_stopped || m_paused || m_pending) return;
  }
  auto next = m_batch && m_buffered > m_context.next ? m_buffered : m_context.next;
  if (m_caughtUp && next == offset && !m_impossible &&
      (m_index == NoSeries ||
       (m_matched && offset < seriesEnd(m_frame->seriesList()[m_index])))) {
    if (data) {
      for (const auto &entry : m_selection) {
	auto row = data[entry.p<0>()].pin.row();
	if (row && row->state() == ZdbRowState::Aborted) {
	  fail(readError("dataframe follow block save aborted"));
	  return;
	}
      }
    }
    if (m_batch) { append(offset, tuple, data); return; }
    m_notified = false;
    deliver(offset, 0, tuple);
    if (!m_notified && m_context.next == offset + 1) return;
  }
  pump();
}

void FollowCtrl::pump() {
  if (m_stopped || !m_started) return;
  if (!m_frame->opened()) { fail(m_frame->reopenError()); return; }
  if (m_pumping || m_delivering) return;
  m_pumping = true;
  while (!m_stopped && !m_paused && !m_pending) {
    if (!m_frame->opened()) { fail(m_frame->reopenError()); break; }
    if (m_frame->needsRepair()) { fail(readError("dataframe requires repair")); break; }
    if (m_frame->m_editing) {
      m_frame->m_waiting.push(DataFrame::TaskFn{ZmRef{this}, ZmFnPtr<&FollowCtrl::pump>{}});
      break;
    }
    if (m_index != NoSeries && !m_matched) {
      if (m_impossible) {
	if (!m_caughtUp) caughtUp();
	break;
      }
      if (m_searchEnd == MaxOffset) {
	locate();
	continue;
      }
      if (!m_caughtUp) {
	caughtUp();
	continue;
      }
      m_live = true;
      if (seriesEnd(m_frame->seriesList()[m_index]) > m_searchEnd) {
	locate();
	continue;
      }
      break;
    }

    const auto &list = m_frame->seriesList();
    auto first = m_context.next;
    auto head = m_index == NoSeries ? 0 : list[m_index].retained();
    for (const auto &entry : m_selection)
      if (auto offset = list[entry.p<0>()].retained(); offset > head) head = offset;
    if (first < head) {
      first = m_context.next = head;
      // A bulk callback always starts at slot zero. Refill after a purge.
      if (m_batch || first >= m_buffered) discard();
    }
    if (first < m_buffered) {
      deliver(first, first - m_base);
      continue;
    }
    auto limit = m_caughtUp ? end() : m_replayEnd;
    if (first < limit) {
      auto count = limit - first;
      load(first, count < m_capacity ? count : m_capacity);
      continue;
    }
    m_buffers.release();
    if (m_caughtUp) { m_live = true; break; }
    caughtUp();
  }
  m_pumping = false;
}

void DataFrame::edited(bool success)
{
  for (auto reader = m_readers; reader; reader = reader->m_nextReader) {
    if (success && reader->m_live) {
      if (reader->m_liveBatch) ++reader->m_shift;
      else if (reader->m_context.next < MaxOffset) ++reader->m_context.next;
      if (reader->m_pending && !reader->m_matched) {
	// A delayed lower bound belongs to the old logical positions.
	reader->m_searchEnd = MaxOffset;
	reader->m_repositioned = true;
      } else if (reader->m_searchEnd != MaxOffset) ++reader->m_searchEnd;
    } else if (success && !reader->m_liveBatch) {
      // A callback can insert synchronously. Discard only the unread
      // suffix and keep the current tuple's payloads until it returns.
      if (reader->m_batch && reader->m_buffered > reader->m_context.next)
	reader->m_context.inRows -= reader->m_buffered - reader->m_context.next;
      reader->discard();
      if (reader->m_index != NoSeries && !reader->m_context.outRows) {
	reader->m_matched = false;
	reader->m_searchEnd = MaxOffset;
	reader->m_context.next = MaxOffset;
	reader->m_repositioned = reader->m_pending;
      }
    }
  }
  auto waiting = ZuMv(m_waiting);
  m_waiting.null();
  for (auto &entry : waiting) {
    auto resume = ZuMv(entry);
    resume();
  }
}

void DataFrame::drain(Dispatch *dispatch) {
  if (dispatch->prev) drain(dispatch->prev);
  while (auto reader = dispatch->next) {
    ZmRef<FollowCtrl> hold{reader};
    dispatch->next = reader->m_nextReader;
    reader->onTuple(dispatch->offset, dispatch->tuple, dispatch->data);
  }
}

void DataFrame::notify(
  Offset offset, ZuSpan<const SeriesValue> tuple, ZuSpan<const DirectSlot> data)
{
  Dispatch dispatch{m_dispatch, m_readers, offset, tuple, data};
  m_dispatch = &dispatch;
  drain(&dispatch);
  m_dispatch = dispatch.prev;
}

FollowCtrl::DeliverFn FollowCtrl::project(
  DataFrame *frame, ZuSpan<const SeriesIndex> selection, TupleFn fn)
{
  if (!fn || !selection) return {};
  // Keep the projected schema at a stable address for the reader and its tuples.
  auto schema = frame->factory()->newNested();
  auto &factory = schema->factory;
  for (auto index : selection) {
    if (index >= frame->seriesList().length()) return {};
    const auto &field = *frame->seriesList()[index].field;
    const auto &type = *field.type;
    auto dst = factory.addType(type.code, type.props, type.info);
    auto out = factory.addField(dst, field.id, field.props);
    if (!out) return {};
    out->ndp = field.ndp;
    out->keys = field.keys;
  }
  factory.finish();
  DataFrame::Mapping map{frame, &factory, false, NoSeries};
  if (map.m_error) return {};
  return [schema = ZuMv(schema), map = ZuMv(map), fn = ZuMv(fn)](
    FollowCtrl &ctrl, Offset offset, unsigned n, ZuSpan<const SeriesValue> live
  ) {
    auto tuple = ZfLocal(&schema->factory);
    ZuDateTime time;
    auto error = map.populate(ctrl.m_selection, n, live, tuple.ptr(), time);
    if (!!error) {
      --ctrl.m_context.outRows;
      ctrl.m_context.next = offset;
      ctrl.fail(ZuMv(error));
    } else fn(ctrl, offset, *tuple);
  };
}

ZmRef<FollowCtrl> DataFrame::follow(
  Offset first, ZuSpan<const SeriesIndex> selection,
  TupleFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return follow_(first,
    new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followBy(
  SeriesIndex index, SeriesValue key, ZuSpan<const SeriesIndex> selection,
  TupleFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followBy_(index, ZuMv(key),
    new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followTime(
  ZuDateTime time, ZuSpan<const SeriesIndex> selection,
  TupleFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followTime_(time,
    new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::follow(
  Offset first, ZuSpan<const ReadSeries> selection,
  BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return follow_(first, new FollowCtrl{this, selection, ZuMv(fn)}, ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followBy(
  SeriesIndex index, SeriesValue key, ZuSpan<const ReadSeries> selection,
  BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followBy_(index, ZuMv(key), new FollowCtrl{this, selection, ZuMv(fn)},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followTime(
  ZuDateTime time, ZuSpan<const ReadSeries> selection,
  BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followTime_(time, new FollowCtrl{this, selection, ZuMv(fn)},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::follow_(
  Offset first, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  ctrl->m_caughtUpFn = ZuMv(caughtUp);
  ctrl->m_error = ZuMv(error);
  if (ctrl->m_valid) {
    ctrl->m_replayEnd = ctrl->end();
    if (ctrl->m_index == NoSeries || ctrl->m_impossible)
      ctrl->m_context.next = first == MaxOffset ? ctrl->m_replayEnd : first;
  }
  run([ctrl]() { ctrl->start(); });
  return ctrl;
}

ZmRef<FollowCtrl> DataFrame::followBy_(
  SeriesIndex index, SeriesValue key, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  if (!checkKey(*this, index, key)) ctrl->m_valid = false;
  ctrl->m_index = index;
  ctrl->m_key = ZuMv(key);
  return follow_(0, ZuMv(ctrl), ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followTime_(
  ZuDateTime time, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time) ctrl->m_valid = false;
  else {
    ctrl->m_index = index;
    ctrl->m_impossible = !timeKey(seriesList()[index], time, ctrl->m_key);
  }
  auto first = ctrl->m_impossible ? MaxOffset : 0;
  return follow_(first, ZuMv(ctrl), ZuMv(caughtUp), ZuMv(error));
}

} // namespace Zdf

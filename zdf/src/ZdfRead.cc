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

static Offset retained(const DataFrame::SeriesInfo &info) {
  auto head = info.series.cdispatch(
    [](auto, const auto &series) { return series->firstOffset(); });
  return head ? info.start + head : 0;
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
  const DataFrame::SeriesInfo &info, ZuTime time, SeriesValue &key)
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
  const auto &info = seriesList()[index];
  locateSeries(info, 0, info.end(), ZuMv(key), ZuMv(fn));
}

void DataFrame::locateTime(ZuTime time, LocateFn fn) const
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

struct ReadJoin : public ZmHeap<ReadJoin>, public ZmObject {
friend inline ZuStringT<"Zdf.ReadJoin"> ZmHeapID(ReadJoin *);

  ZmRef<const DataFrame>	frame;
  ReadDoneFn			fn;
  Event				error;
  ReadRange			range;
  uint64_t			pending;
  struct Copy {
    SeriesBuffer		  source;
    SeriesBuffer		  dest;
  };
  using Copies = ZtArray<Copy, ZtArrayHeapID<"Zdf.Read.Copies">>;
  Copies			copies;
  DeliveryRuns			pins;
  DeliveryRuns			*receiver;

  ReadJoin(
    const DataFrame *frame_, ReadDoneFn fn_, ReadRange range_,
    uint64_t pending_, DeliveryRuns *receiver_)
  :
    frame{frame_}, fn{ZuMv(fn_)}, range{range_}, pending{pending_}, receiver{receiver_}
  { }

  void complete() {
    if (--pending) return;
    if (!error && !receiver && !pins.valid())
      error = readError("dataframe read block save aborted");
    if (error) {
      pins.clear();
      fn(ZuMv(error));
      return;
    }
    for (const auto &copy : copies)
      copy.source.cdispatch([&copy, count = range.filled](auto, auto src) {
	auto dest = copy.dest.p<decltype(src)>();
	if (src.data() == dest.data()) return;
	for (Offset i = 0; i < count; ++i) dest[i] = src[i];
      });
    // Replay may deliver after this completion returns.
    if (receiver) *receiver = ZuMv(pins);
    fn(range);
    pins.clear();
  }

  void done(Offset count, Offset next, ReadResult result) {
    if (result.type()) {
      if (!error) error = ZuMv(result.p<1>());
    } else {
      const auto &actual = result.p<0>();
      if (!error && (actual.filled != count || actual.next != next))
	error = ZeEXCEPT(Error, "Zdf", ([
	  key = ZeString{frame->m_encodedKey}, first = range.next - range.filled
	](auto &s) { s << key << " projected read changed range at offset " << first; }));
    }
    complete();
  }

  static void read(
    const DataFrame &frame, Offset first, Offset end,
    ZuSpan<const ReadSeries> selection, ReadDoneFn fn,
    ReadBatch *batch = nullptr, DeliveryRuns *receiver = nullptr,
    const DirectSelection *bindings = nullptr);
};

void ReadJoin::read(
  const DataFrame &frame, Offset first, Offset end,
  ZuSpan<const ReadSeries> selection, ReadDoneFn fn,
  ReadBatch *batch, DeliveryRuns *receiver, const DirectSelection *bindings)
{
  if (!frame.opened()) { fn(frame.reopenError()); return; }
  auto head = Offset{0};
  auto capacity = MaxOffset;
  const auto &list = frame.seriesList();
  for (const auto &entry : selection) {
    const auto &info = list[entry.p<0>()];
    if (auto offset = retained(info); offset > head) head = offset;
    if (auto offset = seriesEnd(info); offset < end) end = offset;
    auto length = entry.p<1>().cdispatch(
      [](auto, auto span) -> Offset { return span.length(); });
    if (length < capacity) capacity = length;
  }
  if (first == MaxOffset) first = end;
  else if (first < head) first = head;
  auto count = first < end ? end - first : 0;
  if (capacity < count) count = capacity;
  if (!count) {
    fn(ReadRange{0, first});
    return;
  }

  DirectSelection local;
  if (!bindings) {
    local.init(frame, selection);
    bindings = &local;
  }
  ZmRef<ReadJoin> join = new ReadJoin{
    &frame, ZuMv(fn), {count, first + count}, selection.length() + 1, receiver
  };
  if (*bindings) join->pins.init(bindings->runs());
  for (unsigned i = 0; i < selection.length(); ++i) {
    const auto &entry = selection[i];
    if (*bindings && bindings->primary(i) != i) {
      join->copies.push(Copy{selection[bindings->primary(i)].p<1>(), entry.p<1>()});
      join->complete();
      continue;
    }
    const auto &info = list[entry.p<0>()];
    info.series.cdispatch([
      &info, &entry, &join, first, count, batch, bindings, i
    ](auto, const auto &series) {
      using Series = typename ZuDecay<decltype(series)>::T;
      using Value = typename Series::Value;
      auto dest = entry.p<1>().p<ZuSpan<Value>>();
      Offset prefix = first < info.start ? info.start - first : 0;
      if (prefix > count) prefix = count;
      for (Offset i = 0; i < prefix; ++i)
	dest[i] = ZuCmp<Value>::null();
      if (prefix == count) {
	join->complete();
	return;
      }
      auto physical = first + prefix - info.start;
      auto length = count - prefix;
      auto cursor = batch ? batch->cursor<typename Series::Reader>(i) : nullptr;
      ReadDoneFn done = [join, next = physical + length, length](ReadResult result) {
	join->done(length, next, ZuMv(result));
      };
      if constexpr (Series::Direct)
	series->readSpans(
	  physical, {dest.data() + prefix, length}, ZuMv(done),
	  cursor, join->pins[bindings->slot(i)]);
      else
	series->read(physical, {dest.data() + prefix, length}, ZuMv(done), cursor);
    });
  }
  join->complete();
}

void DataFrame::read(
  Offset first, ZuSpan<const ReadSeries> selection, ReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!checkRead(*this, selection)) {
    fn(readError("invalid dataframe read selection"));
    return;
  }
  ReadJoin::read(*this, first, MaxOffset, selection, ZuMv(fn));
}

void DataFrame::readUntil(
  Offset first, Offset end, ZuSpan<const ReadSeries> selection,
  ReadDoneFn fn, ReadBatch &batch) const
{
  ZmAssert(invoked());
  ReadJoin::read(*this, first, end, selection, ZuMv(fn), &batch);
}

void DataFrame::readBy(
  SeriesIndex index, SeriesValue key,
  ZuSpan<const ReadSeries> selection, ReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(reopenError()); return; }
  if (!checkRead(*this, selection) || !checkKey(*this, index, key)) {
    fn(readError("invalid dataframe indexed read"));
    return;
  }
  const auto &info = seriesList()[index];
  locateSeries(info, 0, info.end(), ZuMv(key), [
    frame = ZmRef<const DataFrame>{this}, selection = ReadSelection{selection},
    fn = ZuMv(fn)
  ](Offset end, LocateResult result) mutable {
    if (result.type()) {
      fn(ZuMv(result.p<1>()));
      return;
    }
    auto first = result.p<0>();
    if (first == end) {
      fn(ReadRange{0, end});
      return;
    }
    ReadJoin::read(*frame, first, end, selection, ZuMv(fn));
  });
}

void DataFrame::readTime(
  ZuTime time, ZuSpan<const ReadSeries> selection, ReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(reopenError()); return; }
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time || !checkRead(*this, selection)) {
    fn(readError("invalid dataframe time read"));
    return;
  }
  SeriesValue key;
  if (!timeKey(seriesList()[index], time, key)) {
    fn(ReadRange{0, seriesEnd(seriesList()[index])});
    return;
  }
  readBy(index, ZuMv(key), selection, ZuMv(fn));
}

FollowCtrl::FollowCtrl(DataFrame *frame, ZuSpan<const SeriesIndex> selection, DeliverFn fn) :
  m_frame{frame}, m_deliver{ZuMv(fn)}
{
  if (!m_deliver || !selection.length()) return;
  const auto &list = frame->seriesList();
  for (auto i : selection)
    if (i >= list.length()) return;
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
  m_selection = Selection{selection};
  m_valid = true;
}

FollowCtrl::~FollowCtrl() = default;

void FollowCtrl::pause() {
  if (m_frame) ZmAssert(m_frame->invoked());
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
  m_index = NoSeries;
  m_impossible = false;
  m_next = first == MaxOffset && m_valid ? end() : first;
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
  return m_next;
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
  m_buffered = 0;
  // A callback can seek or stop while it still borrows the current batch.
  if (!m_delivering) m_pins.clear();
}

void FollowCtrl::settle() {
  if (!m_stopped || m_pending || m_delivering) return;
  auto frame = ZuMv(m_frame);
  m_selection.null();
  m_buffers.null();
  m_deliver = {};
  m_batch = {};
  m_caughtUpFn = {};
  m_error = {};
  if (auto fn = ZuMv(m_stopFn)) fn();
}

void FollowCtrl::fail(ZeException error) {
  auto fn = ZuMv(m_error);
  stop();
  if (fn) fn(ZuMv(error));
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
  if (m_batch) m_buffers.initCursors(m_selection.length());
  else m_buffers.init(m_selection, [&list](SeriesIndex i) { return list[i].valueType(); });
  m_direct.init(frame, m_selection);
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
  auto end = m_index == NoSeries ? MaxOffset : seriesEnd(list[m_index]);
  for (const auto &entry : m_selection)
    if (auto offset = seriesEnd(list[entry.p<0>()]); offset < end) end = offset;
  return end;
}

void FollowCtrl::locate() {
  const auto &info = m_frame->seriesList()[m_index];
  m_searchEnd = info.end();
  m_pending = true;
  locateSeries(info, m_next, m_searchEnd, m_key,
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
  m_next = result.p<0>();
  m_matched = m_next != m_searchEnd;
  pump();
}

void FollowCtrl::load(Offset first, Offset count) {
  m_pending = true;
  m_base = first;
  m_limit = first + count;
  ReadJoin::read(*m_frame, first, m_limit, m_selection,
    {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::loaded>{}}, &m_buffers, &m_pins, &m_direct);
}

void FollowCtrl::loaded(ReadResult result) {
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
  if (result.type()) {
    fail(ZuMv(result.p<1>()));
    return;
  }
  const auto &range = result.p<0>();
  if (range.filled != m_limit - m_base || range.next != m_limit) {
    fail(readError("projected dataframe follow changed range"));
    return;
  }
  m_buffered = range.next;
  pump();
}

void FollowCtrl::deliver(Offset offset, unsigned pos, ZuSpan<const SeriesValue> live) {
  if (!m_pins.valid()) {
    fail(readError("dataframe follow block save aborted"));
    return;
  }
  m_delivering = true;
  if (m_batch) {
    m_next = m_buffered;
    m_batch(*this, ReadRange{m_next - offset, m_next});
  } else {
    m_next = offset + 1;
    m_deliver(*this, offset, pos, live);
  }
  m_delivering = false;
  if (m_next >= m_buffered) m_pins.clear();
  settle();
}

void FollowCtrl::caughtUp() {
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
  if (m_next >= m_buffered) m_base = m_buffered = m_next;
  auto pos = offset - m_base;
  for (unsigned i = 0; i < m_selection.length(); ++i) {
    auto &entry = m_selection[i];
    auto index = entry.p<0>();
    if (data && data[index].pin.row() && m_direct.primary(i) == i) {
      // A batch can start partway through a block, even after a null prefix.
      auto &pins = m_pins[m_direct.slot(i)];
      if (!pins || data[index].first) pins.pin(data[index].pin.row());
    }
    const auto &value = tuple[index];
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
  auto next = m_batch && m_buffered > m_next ? m_buffered : m_next;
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
    if (!m_notified && m_next == offset + 1) return;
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
      if (seriesEnd(m_frame->seriesList()[m_index]) > m_searchEnd) {
	locate();
	continue;
      }
      break;
    }

    const auto &list = m_frame->seriesList();
    auto first = m_next;
    auto head = m_index == NoSeries ? 0 : retained(list[m_index]);
    for (const auto &entry : m_selection)
      if (auto offset = retained(list[entry.p<0>()]); offset > head) head = offset;
    if (first < head) {
      first = m_next = head;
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
    if (m_caughtUp) break;
    caughtUp();
  }
  m_pumping = false;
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
    ZuTime time;
    auto error = map.populate(ctrl.m_selection, n, live, tuple.ptr(), time);
    if (!!error) ctrl.fail(ZuMv(error));
    else fn(ctrl, offset, *tuple);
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
  ZuTime time, ZuSpan<const SeriesIndex> selection,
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
  ZuTime time, ZuSpan<const ReadSeries> selection,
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
    ctrl->m_next = first == MaxOffset ? ctrl->m_replayEnd : first;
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
  ZuTime time, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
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

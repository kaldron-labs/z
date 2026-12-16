//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZdfStore.hh>

namespace Zdf {

using ReadSelection = ZtArray<ReadColumn, ZtArrayHeapID<"Zdf.ReadSelection">>;

static Event readError(const char *message) {
  return ZeEXCEPT(Error, "Zdf", ([message](auto &s) { s << message; }));
}

static Offset seriesEnd(const DataFrame::Column &column) {
  return column.end();
}

static Offset retained(const DataFrame::Column &column) {
  auto head = column.series.cdispatch(
    [](auto, const auto &series) { return series->firstOffset(); });
  return head ? column.start + head : 0;
}

static bool checkRead(const DataFrame &frame, ZuSpan<const ReadColumn> selection) {
  if (!selection.length()) return false;
  const auto &columns = frame.columns();
  for (const auto &entry : selection) {
    auto index = entry.p<0>();
    const auto &buffer = entry.p<1>();
    if (index >= columns.length() || buffer.type() != columns[index].valueType())
      return false;
    if (!buffer.cdispatch([](auto, auto span) { return !span.length() || span.data(); }))
      return false;
  }
  return true;
}

static bool checkKey(const DataFrame &frame, SeriesIndex index, const ColumnValue &key) {
  const auto &columns = frame.columns();
  if (index >= columns.length()) return false;
  const auto &column = columns[index];
  return (((column.field->props | column.field->type->props) & ZfVFieldProp::Index()) != 0) &&
    key.type() == column.valueType() &&
    key.cdispatch([](auto, auto value) {
      if constexpr (ZuIsSame<decltype(value), ZuCSpan>{}) return false;
      else if constexpr (ZuIsSame<decltype(value), ZuDecimal>{})
	return ZuDecimal::valid(value.value);
      else return !ZuNull(value);
    });
}

static SeriesIndex timeIndex(const DataFrame &frame) {
  const auto &columns = frame.columns();
  for (unsigned i = 0; i < columns.length(); ++i)
    if (columns[i].primary) return i;
  return NoSeries;
}

static bool timeKey(
  const DataFrame::Column &column, ZuTime time, ColumnValue &key)
{
  auto &series = *column.series.p<ZmRef<TimeSeries>>();
  int64_t ns = 0;
  if (time < series.epoch() || series.timeOffset(time, ns)) {
    key = TimeSeries::decimalOffset(ns);
    return true;
  }
  return false;
}

// Keep appends after the captured end outside this lookup.
static void locateColumn(
  const DataFrame::Column &column, Offset first, Offset end,
  ColumnValue key, DataFrame::FindFn fn)
{
  column.series.cdispatch([&column, &key, &fn, first, end](auto, const auto &series) {
    using Series = typename ZuDecay<decltype(series)>::T;
    using Value = typename Series::Value;
    if constexpr (!ZuIsSame<Value, ZuCSpan>{}) {
      auto start = column.start;
      auto floor = first > start ? first - start : 0;
      series->lookup(floor, key.p<Value>(), [
	start, end, fn = ZuMv(fn)
      ](LookupResult result) mutable {
	if (!result.type()) {
	  auto offset = result.p<Offset>();
	  result.p<Offset>() = offset >= end - start ? end : start + offset;
	}
	fn(end, ZuMv(result));
      });
    }
  });
}

void DataFrame::locate(SeriesIndex index, ColumnValue key, FindFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(0, reopenError()); return; }
  if (m_editEnd != MaxOffset) { fn(0, editingError()); return; }
  if (!checkKey(*this, index, key)) {
    fn(0, readError("invalid dataframe index or key"));
    return;
  }
  const auto &column = columns()[index];
  ++m_reads;
  locateColumn(column, 0, column.end(), ZuMv(key), [
    self = ZmRef{this}, fn = ZuMv(fn)
  ](Offset end, LookupResult result) {
    self->unpinRead();
    fn(end, ZuMv(result));
  });
}

void DataFrame::locateTime(ZuTime time, FindFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(0, reopenError()); return; }
  if (m_editEnd != MaxOffset) { fn(0, editingError()); return; }
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time) {
    fn(0, readError("invalid dataframe time index or key"));
    return;
  }
  const auto &column = columns()[index];
  ColumnValue key;
  if (!timeKey(column, time, key)) {
    auto end = seriesEnd(column);
    fn(end, end);
    return;
  }
  locate(index, ZuMv(key), ZuMv(fn));
}

struct ReadJoin : public ZmHeap<ReadJoin>, public ZmObject {
friend inline ZuStringT<"Zdf.ReadJoin"> ZmHeapID(ReadJoin *);

  ZmRef<const DataFrame>	frame;
  ReadDoneFn			fn;
  Event				error;
  ReadRange			range;
  uint64_t			pending;

  ReadJoin(
    const DataFrame *frame_, ReadDoneFn fn_, ReadRange range_, uint64_t pending_)
  :
    frame{frame_}, fn{ZuMv(fn_)}, range{range_}, pending{pending_}
  { }

  void complete() {
    if (--pending) return;
    if (error) fn(ZuMv(error));
    else fn(range);
  }

  void done(Offset count, Offset next, ReadResult result) {
    if (result.type()) {
      if (!error) error = ZuMv(result.p<1>());
    } else {
      const auto &actual = result.p<0>();
      if (!error && (actual.filled != count || actual.next != next))
	error = ZeEXCEPT(Error, "Zdf", ([
	  key = ZeString{frame->key()}, first = range.next - range.filled
	](auto &s) { s << key << " projected read changed range at offset " << first; }));
    }
    complete();
  }
};

static void readRange(
  const DataFrame &frame, Offset first, Offset end,
  ZuSpan<const ReadColumn> selection, ReadDoneFn fn, ReadBatch *batch = nullptr)
{
  if (!frame.opened()) { fn(frame.reopenError()); return; }
  auto head = Offset{0};
  auto capacity = MaxOffset;
  const auto &columns = frame.columns();
  for (const auto &entry : selection) {
    const auto &column = columns[entry.p<0>()];
    if (auto offset = retained(column); offset > head) head = offset;
    if (auto offset = seriesEnd(column); offset < end) end = offset;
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

  ZmRef<ReadJoin> join =
    new ReadJoin{&frame, ZuMv(fn), {count, first + count}, selection.length() + 1};
  for (unsigned i = 0; i < selection.length(); ++i) {
    const auto &entry = selection[i];
    const auto &column = columns[entry.p<0>()];
    column.series.cdispatch([
      &column, &entry, &join, first, count, batch, i
    ](auto, const auto &series) {
      using Series = typename ZuDecay<decltype(series)>::T;
      using Value = typename Series::Value;
      auto dest = entry.p<1>().p<ZuSpan<Value>>();
      Offset prefix = first < column.start ? column.start - first : 0;
      if (prefix > count) prefix = count;
      for (Offset i = 0; i < prefix; ++i)
	dest[i] = ZuCmp<Value>::null();
      if (prefix == count) {
	join->complete();
	return;
      }
      auto physical = first + prefix - column.start;
      auto length = count - prefix;
      series->read(physical, {dest.data() + prefix, length}, [
	join, next = physical + length, length
      ](ReadResult result) {
	join->done(length, next, ZuMv(result));
      }, batch ? batch->cursor<typename Series::Reader>(i) : nullptr);
    });
  }
  join->complete();
}

void DataFrame::read(
  Offset first, ZuSpan<const ReadColumn> selection, ReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!checkRead(*this, selection)) {
    fn(readError("invalid dataframe read selection"));
    return;
  }
  if (auto error = pinRead(fn)) { fn(ZuMv(error)); return; }
  readRange(*this, first, MaxOffset, selection, ZuMv(fn));
}

void DataFrame::readUntil(
  Offset first, Offset end, ZuSpan<const ReadColumn> selection,
  ReadDoneFn fn, ReadBatch &batch) const
{
  ZmAssert(invoked());
  readRange(*this, first, end, selection, ZuMv(fn), &batch);
}

void DataFrame::readBy(
  SeriesIndex index, ColumnValue key,
  ZuSpan<const ReadColumn> selection, ReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(reopenError()); return; }
  if (!checkRead(*this, selection) || !checkKey(*this, index, key)) {
    fn(readError("invalid dataframe indexed read"));
    return;
  }
  if (auto error = pinRead(fn)) { fn(ZuMv(error)); return; }
  const auto &column = columns()[index];
  locateColumn(column, 0, column.end(), ZuMv(key), [
    frame = ZmRef<const DataFrame>{this}, selection = ReadSelection{selection},
    fn = ZuMv(fn)
  ](Offset end, LookupResult result) mutable {
    if (result.type()) {
      fn(ZuMv(result.p<1>()));
      return;
    }
    auto first = result.p<0>();
    if (first == end) {
      fn(ReadRange{0, end});
      return;
    }
    readRange(*frame, first, end, selection, ZuMv(fn));
  });
}

void DataFrame::readTime(
  ZuTime time, ZuSpan<const ReadColumn> selection, ReadDoneFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(reopenError()); return; }
  if (m_editEnd != MaxOffset) { fn(editingError()); return; }
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time || !checkRead(*this, selection)) {
    fn(readError("invalid dataframe time read"));
    return;
  }
  ColumnValue key;
  if (!timeKey(columns()[index], time, key)) {
    fn(ReadRange{0, seriesEnd(columns()[index])});
    return;
  }
  readBy(index, ZuMv(key), selection, ZuMv(fn));
}

Event DataFrame::editingError() const
{
  return readError("dataframe has an active read, append or positional insertion");
}

Event DataFrame::pinRead(ReadDoneFn &fn) const
{
  ZmAssert(invoked());
  if (m_editEnd != MaxOffset) return editingError();
  ++m_reads;
  fn = [self = ZmRef{this}, done = ZuMv(fn)](ReadResult result) {
    self->unpinRead();
    done(ZuMv(result));
  };
  return {};
}

void DataFrame::unpinRead() const
{
  if (!--m_reads && m_editPending) run(ZuMv(m_editPending));
}

FollowCtrl::FollowCtrl(
  DataFrame *frame, Offset first, ZuSpan<const SeriesIndex> selection,
  RowFn row, CaughtUpFn caughtUp, ErrorFn error,
  SeriesIndex index, ColumnValue key, bool impossible)
:
  m_frame{frame}, m_row{ZuMv(row)}, m_caughtUpFn{ZuMv(caughtUp)}, m_error{ZuMv(error)},
  m_key{ZuMv(key)}, m_next{first}, m_index{index}, m_impossible{impossible}
{
  if (!m_row || !selection.length()) return;
  const auto &columns = frame->columns();
  for (auto i : selection)
    if (i >= columns.length()) return;
  m_selection.size(selection.length());
  for (auto i : selection)
    m_selection.push(ReadColumn{i, ColumnBuffer{}});
  m_valid = true;
  m_replayEnd = end();
  if (m_next == MaxOffset) m_next = m_replayEnd;
  if (m_impossible) m_next = end();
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
  m_buffered = 0;
  m_repositioned = m_pending;
  pump();
}

Offset FollowCtrl::stop(StopFn fn) {
  ZmRef<FollowCtrl> hold{this};
  if (m_frame) ZmAssert(m_frame->invoked());
  if (fn) m_stopFn = ZuMv(fn);
  m_stopped = true;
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

void FollowCtrl::settle() {
  if (!m_stopped || m_pending || m_delivering) return;
  auto frame = ZuMv(m_frame);
  m_selection.null();
  m_buffers.null();
  m_row = {};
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
  if (m_frame->m_appending) return;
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
  const auto &columns = frame.columns();
  if (!frame.opened()) { fail(frame.reopenError()); return; }
  if (!m_valid) {
    fail(readError("invalid dataframe follow selection or row callback"));
    return;
  }
  m_buffers.init(m_selection, [&columns](SeriesIndex i) { return columns[i].valueType(); });

  ref(); // the active list holds a reference until stop
  m_linked = true;
  m_nextReader = frame.m_readers;
  if (m_nextReader) m_nextReader->m_prev = this;
  frame.m_readers = this;

  m_started = true;
  pump();
}

Offset FollowCtrl::end() const {
  if (m_frame->m_editEnd != MaxOffset) return m_frame->m_editEnd;
  const auto &columns = m_frame->columns();
  auto end = m_index == NoSeries ? MaxOffset : seriesEnd(columns[m_index]);
  for (const auto &entry : m_selection)
    if (auto offset = seriesEnd(columns[entry.p<0>()]); offset < end) end = offset;
  return end;
}

void FollowCtrl::locate() {
  const auto &column = m_frame->columns()[m_index];
  m_searchEnd = column.end();
  m_pending = true;
  ++m_frame->m_reads;
  locateColumn(column, m_next, m_searchEnd, m_key,
    {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::located>{}});
}

void FollowCtrl::located(Offset, LookupResult result) {
  m_frame->unpinRead();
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
  ++m_frame->m_reads;
  readRange(*m_frame, first, m_limit, m_selection,
    {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::loaded>{}}, &m_buffers);
}

void FollowCtrl::loaded(ReadResult result) {
  m_frame->unpinRead();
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
  const auto &range = result.p<0>();
  if (range.filled != m_limit - m_base || range.next != m_limit) {
    fail(readError("projected dataframe follow changed range"));
    return;
  }
  m_buffered = range.next;
  pump();
}

void FollowCtrl::deliver(Offset offset, RowView row) {
  m_next = offset + 1;
  m_delivering = true;
  m_row(*this, offset, row);
  m_delivering = false;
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

void FollowCtrl::onRow(Offset offset, ZuSpan<const ColumnValue> row) {
  if (m_stopped || m_paused || m_pending) return;
  if (!m_frame->opened()) { fail(m_frame->reopenError()); return; }
  if (m_delivering) {
    m_notified = true;
    return;
  }
  if (m_caughtUp && m_next == offset && !m_impossible &&
      (m_index == NoSeries || (m_matched && offset < seriesEnd(m_frame->columns()[m_index])))) {
    m_notified = false;
    deliver(offset, RowView{m_selection, row});
    if (!m_notified && m_next == offset + 1) return;
  }
  pump();
}

void FollowCtrl::pump() {
  if (m_stopped || !m_started) return;
  if (!m_frame->opened()) { fail(m_frame->reopenError()); return; }
  if (m_pumping || m_delivering) return;
  m_pumping = true;
  while (!m_stopped && !m_paused && !m_pending && m_frame->m_editEnd == MaxOffset) {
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
      if (seriesEnd(m_frame->columns()[m_index]) > m_searchEnd) {
	locate();
	continue;
      }
      break;
    }

    const auto &columns = m_frame->columns();
    auto first = m_next;
    auto head = m_index == NoSeries ? 0 : retained(columns[m_index]);
    for (const auto &entry : m_selection)
      if (auto offset = retained(columns[entry.p<0>()]); offset > head) head = offset;
    if (first < head) first = m_next = head;
    if (first < m_buffered) {
      deliver(first, RowView{m_selection, unsigned(first - m_base)});
      continue;
    }
    auto limit = m_caughtUp ? end() : m_replayEnd;
    if (first < limit) {
      auto count = limit - first;
      load(first, count < ReadBatch::Size ? count : ReadBatch::Size);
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
    reader->onRow(dispatch->offset, dispatch->row);
  }
}

void DataFrame::notify(Offset offset, ZuSpan<const ColumnValue> row) {
  Dispatch dispatch{m_dispatch, m_readers, offset, row};
  m_dispatch = &dispatch;
  drain(&dispatch);
  m_dispatch = dispatch.prev;
}

void DataFrame::inserted(Offset rank) {
  for (auto reader = m_readers; reader; reader = reader->m_nextReader) {
    reader->m_buffered = 0;
    if (reader->m_next > rank && !reader->m_impossible) {
      reader->m_next = rank;
      reader->m_matched = false;
    }
    if (!reader->m_caughtUp) reader->m_replayEnd = reader->end();
    if (reader->m_index != NoSeries && !reader->m_matched) reader->m_searchEnd = MaxOffset;
  }
}

void DataFrame::resumeReaders() {
  if (!m_readers) return;
  run([self = ZmRef{this}] {
    Dispatch dispatch{self->m_dispatch, self->m_readers, 0, {}};
    self->m_dispatch = &dispatch;
    while (auto reader = dispatch.next) {
      ZmRef<FollowCtrl> hold{reader};
      dispatch.next = reader->m_nextReader;
      reader->notify();
    }
    self->m_dispatch = dispatch.prev;
  });
}

ZmRef<FollowCtrl> DataFrame::follow(
  Offset first, ZuSpan<const SeriesIndex> selection,
  RowFn row, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  ZmRef<FollowCtrl> ctrl =
    new FollowCtrl{this, first, selection, ZuMv(row), ZuMv(caughtUp), ZuMv(error)};
  run([ctrl]() { ctrl->start(); });
  return ctrl;
}

ZmRef<FollowCtrl> DataFrame::followBy(
  SeriesIndex index, ColumnValue key, ZuSpan<const SeriesIndex> selection,
  RowFn row, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  if (!checkKey(*this, index, key))
    return follow(0, {}, ZuMv(row), ZuMv(caughtUp), ZuMv(error));
  ZmRef<FollowCtrl> ctrl = new FollowCtrl{
    this, 0, selection, ZuMv(row), ZuMv(caughtUp), ZuMv(error), index, ZuMv(key)};
  run([ctrl]() { ctrl->start(); });
  return ctrl;
}

ZmRef<FollowCtrl> DataFrame::followTime(
  ZuTime time, ZuSpan<const SeriesIndex> selection,
  RowFn row, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  auto index = timeIndex(*this);
  if (index == NoSeries || !*time)
    return follow(0, {}, ZuMv(row), ZuMv(caughtUp), ZuMv(error));
  ColumnValue key;
  bool impossible = !timeKey(columns()[index], time, key);
  ZmRef<FollowCtrl> ctrl = new FollowCtrl{
    this, 0, selection, ZuMv(row), ZuMv(caughtUp), ZuMv(error), index, ZuMv(key), impossible};
  run([ctrl]() { ctrl->start(); });
  return ctrl;
}

} // namespace Zdf

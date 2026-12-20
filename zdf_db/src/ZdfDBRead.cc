//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <float.h>

#include <zof/ZtScratch.hh>

#include <zof/ZdfDBStore.hh>

namespace ZdfDB {

using namespace Zdf;

static Event readError(const char *message) {
  return ZeEXCEPT(Error, "Zdf", ([message](auto &s) { s << message; }));
}

Offset Table::ColInfo::retained() const {
  auto head = column.cdispatch([](auto, const auto &s) { return s->firstOffset(); });
  return head ? start + head : 0;
}

Offset Table::ColInfo::inserted() const {
  return column.cdispatch([](auto, const auto &s) { return s->inserted(); });
}

bool Table::ColInfo::editing() const {
  return column.cdispatch([](auto, const auto &s) { return s->editing(); });
}

static bool checkRead(const Table &frame, ZuSpan<const ReadCol> selection) {
  if (!selection.length()) return false;
  const auto &list = frame.columns();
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

static bool checkKey(const Table &frame, ColIndex index, const ColValue &key) {
  const auto &list = frame.columns();
  if (index >= list.length()) return false;
  const auto &info = list[index];
  return info.indexed() && key.type() == info.valueType() &&
    key.cdispatch([](auto, auto value) {
      using Value = decltype(value);
      if constexpr (ZuIsSame<Value, ZuCSpan>{} || ZuIsSame<Value, ZuBSpan>{}) return false;
      else if constexpr (ZuIsSame<decltype(value), ZuDecimal>{})
	return ZuDecimal::valid(value.value);
      else return !ZuNull(value);
    });
}

static ColIndex timeIndex(const Table &frame) {
  const auto &list = frame.columns();
  for (unsigned i = 0; i < list.length(); ++i)
    if (list[i].primary) return i;
  return NoCol;
}

static bool timeKey(
  const Table::ColInfo &info, ZuDateTime time, ColValue &key)
{
  auto &series = *info.column.p<ZmRef<TimeColumn>>();
  int64_t ns = 0;
  if (time < series.epoch() || series.timeOffset(time, ns)) {
    key = TimeColumn::decimalOffset(ns);
    return true;
  }
  return false;
}

// Exclude appends after the captured end from this search.
template <typename Column>
static void searchColumn(
  const void *ptr, Offset start, Offset first, Offset end,
  ColValue key, Table::LocateFn fn)
{
  using Value = typename Column::Value;
  auto series = static_cast<const Column *>(ptr);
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

static void locateColumn(
  const Table::ColInfo &info, Offset first, Offset end,
  ColValue key, Table::LocateFn fn)
{
  info.column.cdispatch([&info, &key, &fn, first, end](auto, const auto &series) {
    using Column = typename ZuDecay<decltype(series)>::T;
    using Value = typename Column::Value;
    if constexpr (!ZuIsSame<Value, ZuCSpan>{} && !ZuIsSame<Value, ZuBSpan>{})
      searchColumn<Column>(series.ptr(), info.start, first, end, key, ZuMv(fn));
  });
}

void Table::locate(ColIndex index, ColValue key, LocateFn fn) const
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
  const auto &info = columns()[index];
  locateColumn(info, 0, info.end(), key, [
    self = ZmRef{this}, index, key, start = info.start, inserted = info.inserted(),
    fn = ZuMv(fn)
  ](Offset end, LocateResult result) mutable {
    const auto &info = self->columns()[index];
    if (!self->opened() || self->m_editing || self->needsRepair() ||
	info.start != start || info.inserted() != inserted)
      self->locate(index, key, ZuMv(fn));
    else fn(end, ZuMv(result));
  });
}

void Table::locateTime(ZuDateTime time, LocateFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { fn(0, reopenError()); return; }
  auto index = timeIndex(*this);
  if (index == NoCol || !*time) {
    fn(0, readError("invalid dataframe time index or key"));
    return;
  }
  const auto &info = columns()[index];
  ColValue key;
  if (needsRepair()) { fn(0, readError("dataframe requires repair")); return; }
  if (m_editing) {
    m_waiting.push(TaskFn{[this, time, fn = ZuMv(fn)]() mutable {
      locateTime(time, ZuMv(fn));
    }});
    return;
  }
  if (!timeKey(info, time, key)) {
    auto end = info.end();
    fn(end, end);
    return;
  }
  locate(index, ZuMv(key), ZuMv(fn));
}

static void clearOutput(Zdf::Table *output)
{
  if (!output) return;
  for (auto &column : output->columns)
    if (column && column->data.type() < Zdf::VColumnData::N)
      column->data.dispatch([](auto, auto &span) {
	span = ZuDecay<decltype(span)>{span.data(), 0};
      });
}

static void readFailed(TblReadFn &fn, Event error, Offset first = MaxOffset)
{
  TblReaderContext result;
  result.next = first;
  result.error = ZuMv(error);
  fn(result);
}

struct ReadJoin : public ZmHeap<ReadJoin>, public ZmPolymorph {
friend inline ZuStringT<"ZdfDB.ReadJoin"> ZmHeapID(ReadJoin *);

  struct Position {
    Offset			  start;
    Offset			  count;
  };

  ZmRef<const Table>	frame;
  TblReadFn			fn;
  TblReaderContext		progress;
  Event				error;
  Offset			request;
  Offset			limit;
  Offset			revision = 0;
  Offset			head = 0;
  Offset			end = MaxOffset;
  Offset			capacity = MaxOffset;
  Zdf::Table			*output = nullptr;
  ReadLookup			lookup{};
  ColIndex			index;
  ColValue			key;
  unsigned			pending = 0;
  ReadBatch			*batch;
  DeliveryRuns			*receiver;
  DeliveryRuns			pins;
  ZmRef<const BoundRead>	bound;
  ReadColumns			local;
  ZuSpan<const ReadColumn>	columns;
  unsigned			runs = 0;
  using Positions = ZtArray<Position, ZtArrayHeapID<"ZdfDB.Read.Positions">>;
  Positions			positions;
  uint64_t			charge = 0;

  const TblReaderContext &context() const { return progress; }

  ReadJoin(
    const Table *df, Offset first, Offset end, TblReadFn done,
    ReadBatch *buffers, DeliveryRuns *pins_,
    ColIndex index_, ColValue value)
  :
    frame{df}, fn{ZuMv(done)}, request{first}, limit{end},
    index{index_}, key{value}, batch{buffers}, receiver{pins_}
  { }

  ~ReadJoin() override {
    if (charge) frame->m_store->releaseRead(frame->shard(), charge, 0);
  }

  void fail(Event event) {
    pins.clear();
    if (!columns) clearOutput(output);
    progress.error = ZuMv(event);
    fn(context());
  }

  const Table::ColInfo &input(unsigned i) const {
    return frame->columns()[i == columns.length() ? index : columns[i].index];
  }

  template <typename Column>
  static void bindSource(ReadSource &source, const Column *series) {
    source.series = series;
    source.inspect = [](const void *ptr, ReadJoin *join) {
      auto series = static_cast<const Column *>(ptr);
      auto editing = series->editing();
      if (editing && join)
	series->afterEdit({ZmRef{join}, ZmFnPtr<&ReadJoin::resume>{}});
      return ReadSource::State{series->firstOffset(), series->count(), editing};
    };
  }

  static void bindLookup(const Table::ColInfo &info, ReadLookup &lookup) {
    info.column.cdispatch([&lookup](auto, const auto &series) {
      using Column = typename ZuDecay<decltype(series)>::T;
      using Value = typename Column::Value;
      if constexpr (!ZuIsSame<Value, ZuCSpan>{} && !ZuIsSame<Value, ZuBSpan>{}) {
	bindSource(lookup, series.ptr());
	lookup.search = searchColumn<Column>;
      }
    });
  }

  const ReadSource &source(unsigned i) const {
    if (i == columns.length()) return lookup;
    return columns[i];
  }

  bool wait(bool checking) {
    if (!frame->opened()) { fail(frame->reopenError()); return true; }
    if (frame->needsRepair()) { fail(readError("dataframe requires repair")); return true; }
    if (frame->m_editing) {
      frame->m_waiting.push(Table::TaskFn{ZmRef{this}, ZmFnPtr<&ReadJoin::resume>{}});
      return true;
    }
    if (checking && revision != frame->m_revision) {
      resume();
      return true;
    }
    if (!checking) {
      head = 0;
#ifdef Zdf_TEST
      if (auto test = testState()) head = test->readHead;
#endif
      revision = frame->m_revision;
      end = frame->count();
      if (limit < end) end = limit;
    }
    for (unsigned i = 0; i < positions.length(); ++i) {
      auto state = source(i).state(this);
      if (state.editing) return true;
      auto start = input(i).start;
      auto retained = state.head ? start + state.head : 0;
      if (checking) {
	if (retained > head) {
	  resume();
	  return true;
	}
      } else {
	positions[i] = {start, state.count};
	if (retained > head) head = retained;
      }
    }
    return false;
  }

  void resume() {
    if (wait(false)) return;
#ifdef Zdf_TEST
    if (progress.inRows) if (auto test = testState()) ++test->counts.readRestarts;
#endif
    if (batch && progress.inRows) batch->release();
    pins.clear();
    error = {};
    progress = {};
    if (index == NoCol) fill(request);
    else {
      auto [start, count] = positions[columns.length()];
      lookup.search(lookup.series, start, head, start + count, key,
	{ZmRef{this}, ZmFnPtr<&ReadJoin::located>{}});
    }
  }

  void located(Offset lookupEnd, LocateResult result) {
    if (wait(true)) return;
    if (result.type()) { fail(ZuMv(result.p<1>())); return; }
    // A miss at a short index's end must not select its implicit suffix.
    fill(result.p<0>() == lookupEnd ? MaxOffset : result.p<0>());
  }

  void complete() {
    if (--pending || wait(true)) return;
    if (!error && !pins.valid()) error = readError("dataframe read block save aborted");
    if (error) { fail(ZuMv(error)); return; }
    if (runs) for (unsigned i = 0; i < columns.length(); ++i) {
      const auto &column = columns[i];
      if (column.primary == i) continue;
      auto src = columns[column.primary].data;
      if (src != column.data)
	memcpy(column.data, src, progress.inRows * sizeof(ZuBSpan));
    }
    if (receiver) *receiver = ZuMv(pins);
    progress.outRows = progress.inRows;
    progress.next += progress.outRows;
    if (output) {
      for (const auto &column : columns) column.publish(*column.column, progress.outRows);
      output->rows = progress.outRows;
    }
    fn(context());
    if (!receiver) pins.clear();
  }

  void done(unsigned i, Offset physical, Offset count, ReadResult result) {
    if (!error && (result.type() || result.p<0>().filled != count ||
	result.p<0>().next != physical + count)) {
      error = ZeEXCEPT(Error, "Zdf", ([
	field = TableString{input(i).field->id}, i, first = progress.next,
	end = progress.next + progress.inRows, physical, count, result = ZuMv(result)
      ](auto &s) {
	s << field << " slot " << i << " range [" << first << ", " << end <<
	  ") physical " << physical << ": ";
	if (result.type()) {
	  const auto &cause = result.p<1>();
	  cause.l(s, cause);
	} else {
	  const auto &actual = result.p<0>();
	  s << "expected " << count << " next " << physical + count <<
	    ", received " << actual.filled << " next " << actual.next;
	}
      }));
    }
    complete();
  }

  template <typename Column, typename T, auto Convert = nullptr>
  static void launch(ReadJoin &join, unsigned i) {
    const auto &column = join.columns[i];
    auto series = static_cast<const Column *>(column.series);
    auto dest = static_cast<T *>(column.data);
    auto first = join.progress.next;
    auto count = join.progress.inRows;
    auto [start, stored] = join.positions[i];
    Offset prefix = first < start ? start - first : 0;
    if (prefix > count) prefix = count;
    for (Offset j = 0; j < prefix; ++j) dest[j] = ZuCmp<T>::null();
    if (prefix == count) return;
    auto physical = first + prefix - start;
    auto length = physical < stored ? stored - physical : 0;
    if (length > count - prefix) length = count - prefix;
    for (Offset j = prefix + length; j < count; ++j) dest[j] = ZuCmp<T>::null();
    if (!length) return;
    using Reader = typename Column::Reader;
    auto cursor = join.batch ? join.batch->cursor<Reader>(i) : nullptr;
    ++join.pending;
    if constexpr (!Column::Direct) {
      if (!join.frame->m_store->reserveRead(join.frame->shard(), 0, 1)) {
	join.done(i, physical, length, readError("read fill limit exceeded"));
	return;
      }
    }
    ReadDoneFn callback = [
      self = ZmRef{&join}, i, physical, length
    ](ReadResult result) {
      if constexpr (!Column::Direct)
	self->frame->m_store->releaseRead(self->frame->shard(), 0, 1);
      self->done(i, physical, length, ZuMv(result));
    };
    if constexpr (Column::Direct)
      series->readSpans(
	physical, {dest + prefix, length}, ZuMv(callback), cursor, join.pins[column.slot]);
    else if constexpr (ZuIsSame<T, typename Column::Value>{})
      series->read(physical, {dest + prefix, length}, ZuMv(callback), cursor);
    else {
      typename Reader::FixedDest target{
	dest + prefix, length, Reader::template decode<T, Convert>};
      if constexpr (ZuIsSame<T, float>{}) target.counts = &join.progress;
      series->read_(physical, target, ZuMv(callback), cursor, nullptr);
    }
  }

  template <typename Column, typename T>
  static ReadColumn::Fill resolve(int code) {
    using Value = typename Column::Value;
    if constexpr (ZuIsSame<T, Value>{}) return launch<Column, T>;
    else if constexpr (ZuIsSame<Value, int128_t>{} && ZuTraits<T>::IsIntegral &&
	ZuTraits<T>::IsPrimitive) {
      if (code == ZfFieldTC::Bool) {
	if constexpr (ZuIsSame<T, uint8_t>{})
	  return launch<Column, T, [](const Column *, int128_t value, T &out) {
	    out = ZuNull(value) ? ZuCmp<T>::null() : T(value != 0);
	    return true;
	  }>;
	return nullptr;
      }
      return launch<Column, T, [](const Column *, int128_t value, T &out) {
	return readInteger(value, out);
      }>;
    } else if constexpr (ZuIsSame<Value, double>{} && ZuIsSame<T, float>{}) {
      return launch<Column, T, [](ColIOContext &counts, double value, T &out) {
	if (ZuNull(value)) out = ZuCmp<T>::null();
	else {
	  if (value > FLT_MAX || value < -FLT_MAX) return false;
	  out = T(value);
	  if (double(out) != value) {
	    if (out == 0) ++counts.zeroed;
	    else ++counts.rounded;
	  }
	}
	return true;
      }>;
    } else if constexpr (ZuIsSame<Column, TimeColumn>{} && ZuIsSame<T, ZuDateTime>{}) {
      return launch<Column, T, [](const auto *series, ZuDecimal value, T &out) {
	out = static_cast<const TimeColumn *>(series)->time(value);
	return !*value || !!*out;
      }>;
    } else if constexpr (ZuIsSame<Value, ZuDecimal>{} && ZuIsSame<T, ZuTime>{} &&
	!ZuIsSame<Column, TimeColumn>{}) {
      if (code == ZfFieldTC::Time)
	return launch<Column, T, [](const Column *, ZuDecimal value, T &out) {
	  out = value;
	  return !*value || !!*out;
	}>;
    }
    return nullptr;
  }

  static bool bind(
    const Table &frame, ReadColumns &columns, unsigned &runs,
    ZuSpan<const ReadCol> selection, Zdf::Table *output)
  {
    const auto &list = frame.columns();
    auto n = output ? list.length() : selection.length();
    columns.length(n);
    for (unsigned i = 0; i < n; ++i) {
      auto &column = columns[i];
      column.index = output ? i : selection[i].p<0>();
      column.primary = i;
      const auto &info = list[column.index];
      if (output) {
	column.column = output->columns[i];
	if (!column.column || !column.column->owner || column.column->dictionary ||
	    column.column->data.type() >= Zdf::VColumnData::N)
	  return false;
      }
      info.column.cdispatch([&column, &info, output, selection, i](auto, const auto &series) {
	using Column = typename ZuDecay<decltype(series)>::T;
	using Value = typename Column::Value;
	bindSource(column, series.ptr());
	if (output) {
	  column.capacity = column.column->size;
	  column.column->data.cdispatch([&column, &info](auto, auto span) {
	    using T = typename decltype(span)::T;
	    if (span.length() || (column.capacity && !span.data()) ||
		column.capacity > INT64_MAX/sizeof(T))
	      return;
	    column.data = span.data();
	    column.fill = resolve<Column, T>(info.field->type->code);
	    column.publish = [](Zdf::VColumn &array, Offset n) {
	      auto &span = array.data.p<ZuSpan<T>>();
	      span = ZuSpan<T>{span.data(), n};
	    };
	  });
	} else {
	  auto span = selection[i].p<1>().p<ZuSpan<Value>>();
	  column.capacity = span.length();
	  column.data = span.data();
	  column.fill = launch<Column, Value>;
	  column.store = [](void *ptr, Offset pos, const ColValue &value) {
	    static_cast<Value *>(ptr)[pos] = value.p<Value>();
	  };
	}
      });
      if (!column.fill) return false;
#ifdef Zdf_TEST
      if (auto test = testState()) ++test->counts.readBindings;
#endif
      if (info.codec == Table::Codec::Str || info.codec == Table::Codec::Bytes)
	column.slot = runs++;
    }
    if (!output && runs > 1) {
      using Slots = ZtArray<unsigned, ZtArrayHeapID<"ZdfDB.Read.DirectSlots">>;
      auto slots = ZtScratch(Slots, list.length());
      slots.length(list.length(), false);
      for (auto &slot : slots) slot = NoCol;
      runs = 0;
      for (auto &column : columns) {
	if (column.slot == NoCol) continue;
	auto &first = slots[column.index];
	if (first == NoCol) {
	  first = column.primary;
	  column.slot = runs++;
	} else {
	  column.primary = first;
	  column.slot = columns[first].slot;
	}
      }
    }
    return true;
  }

  static void read(
    const Table &frame, Offset first, Offset end,
    ZuSpan<const ReadCol> selection, TblReadFn fn,
    ReadBatch *batch = nullptr, DeliveryRuns *receiver = nullptr,
    const FollowCtrl *follow = nullptr, ColIndex index = NoCol,
    ColValue key = {}, Zdf::Table *output = nullptr, const BoundRead *bound = nullptr)
  {
    ZmRef<ReadJoin> join = new ReadJoin{
      &frame, first, end, ZuMv(fn), batch, receiver, index, key
    };
    join->progress.next = first;
    join->output = output;
    if (bound) {
      join->bound = bound;
      join->columns = bound->columns();
      join->runs = bound->runs();
    }
    auto n = output ? frame.columns().length() : selection.length();
    auto bytes = (n + (index != NoCol)) * sizeof(Position);
    if (!follow && !bound) bytes += n * sizeof(ReadColumn);
    if (!frame.m_store->reserveRead(frame.shard(), bytes, 0)) {
      join->fail(readError("dataframe read descriptor limit exceeded"));
      return;
    }
    join->charge = bytes;
    if (follow) {
      join->columns = follow->m_columns;
      join->runs = follow->m_runs;
    } else if (!bound) {
      if (!bind(frame, join->local, join->runs, selection, output)) {
	join->fail(readError("incompatible dataframe destination"));
	return;
      }
      join->columns = join->local;
    }
    if (index != NoCol) bindLookup(frame.columns()[index], join->lookup);
    for (const auto &column : join->columns)
      if (column.capacity < join->capacity) join->capacity = column.capacity;
    join->positions.length(n + (index != NoCol));
    if (join->runs) {
      auto storage = uint64_t(join->runs) * sizeof(DeliveryPins);
      if (!frame.m_store->reserveRead(frame.shard(), storage, 0)) {
	join->fail(readError("dataframe read delivery limit exceeded"));
	return;
      }
      join->charge += storage;
      join->pins.init(join->runs);
    }
    join->resume();
  }

  void fill(Offset first) {
    if (first == MaxOffset) first = end;
    else if (first < head) first = head;
    auto count = first < end ? end - first : 0;
    if (capacity < count) count = capacity;
    progress.next = first;
    progress.inRows = count;
    pending = 1;
    if (count) for (unsigned i = 0; !error && i < columns.length(); ++i)
      if (columns[i].primary == i) columns[i].fill(*this, i);
    complete();
  }
};

BoundRead::BoundRead(
  const Table *frame, Store *store, Offset end, ZmRef<Zdf::Table> output, uint64_t charge)
:
  m_table{frame}, m_store{store}, m_charge{charge}, m_end{end}, m_output{ZuMv(output)}
{ }

BoundRead::~BoundRead()
{
  ZmAssert(m_table->invoked());
  m_store->releaseRead(m_table->shard(), m_charge, 0);
}

bool BoundRead::bind()
{
  return ReadJoin::bind(*m_table, m_columns, m_runs, {}, m_output.ptr());
}

void BoundRead::read(Offset first, TblReadFn fn)
{
  ZmAssert(m_table->invoked());
  m_output->rows = 0;
  auto remaining = first < m_end ? m_end - first : 0;
  for (const auto &column : m_columns) {
    auto &output = *column.column;
    output.size = remaining < column.capacity ? remaining : column.capacity;
    column.publish(output, 0);
  }
  ReadJoin::read(*m_table, first, m_end, {}, ZuMv(fn),
    nullptr, nullptr, nullptr, NoCol, {}, m_output.ptr(), this);
}

ZuUnion<ZmRef<BoundRead>, Event> Table::bindRead(Offset end, ZmRef<Zdf::Table> output) const
{
  ZmAssert(invoked());
  if (!opened()) return reopenError();
  if (!output || output->columns.length() != columns().length())
    return readError("invalid dataframe batch read");
  auto bytes = uint64_t(columns().length()) * sizeof(ReadColumn);
  if (!m_store->reserveRead(shard(), bytes, 0))
    return readError("dataframe read descriptor limit exceeded");
  ZmRef<BoundRead> bound = new BoundRead{this, m_store, end, ZuMv(output), bytes};
  if (!bound->bind()) return readError("incompatible dataframe destination");
  return bound;
}

static void readNative(
  const Table &frame, Offset first, Zdf::Table *output, TblReadFn fn,
  ColIndex index = NoCol, ColValue key = {}, bool valid = true)
{
  ZmAssert(frame.invoked());
  if (output) output->rows = 0;
  if (!frame.opened() || !output || !valid ||
      output->columns.length() != frame.columns().length() ||
      (index != NoCol && !checkKey(frame, index, key))) {
    clearOutput(output);
    readFailed(fn, frame.opened() ?
      readError("invalid dataframe batch read") : frame.reopenError(), first);
    return;
  }
  ReadJoin::read(frame, first, MaxOffset, {}, ZuMv(fn), nullptr, nullptr, nullptr,
    index, key, output);
}

void Table::read(Offset first, Zdf::Table *output, TblReadFn fn) const
{
  readNative(*this, first, output, ZuMv(fn));
}

void Table::readBy(
  ColIndex index, ColValue key, Zdf::Table *output, TblReadFn fn) const
{
  readNative(*this, 0, output, ZuMv(fn), index, key, index != NoCol);
}

void Table::readTime(ZuDateTime time, Zdf::Table *output, TblReadFn fn) const
{
  ZmAssert(invoked());
  auto index = timeIndex(*this);
  ColValue key;
  bool valid = index != NoCol && !!*time;
  if (valid && !timeKey(columns()[index], time, key))
    readNative(*this, MaxOffset, output, ZuMv(fn));
  else
    readNative(*this, 0, output, ZuMv(fn), index, key, valid);
}

void Table::read(
  Offset first, ZuSpan<const ReadCol> selection, TblReadFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { readFailed(fn, reopenError()); return; }
  if (!checkRead(*this, selection)) {
    readFailed(fn, readError("invalid dataframe read selection"));
    return;
  }
  ReadJoin::read(*this, first, MaxOffset, selection, ZuMv(fn));
}

void Table::readUntil(
  Offset first, Offset end, ZuSpan<const ReadCol> selection,
  TblReadFn fn, ReadBatch &batch) const
{
  ZmAssert(invoked());
  ReadJoin::read(*this, first, end, selection, ZuMv(fn), &batch);
}

void Table::readBy(
  ColIndex index, ColValue key,
  ZuSpan<const ReadCol> selection, TblReadFn fn) const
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

void Table::readTime(
  ZuDateTime time, ZuSpan<const ReadCol> selection, TblReadFn fn) const
{
  ZmAssert(invoked());
  if (!opened()) { readFailed(fn, reopenError()); return; }
  auto index = timeIndex(*this);
  if (index == NoCol || !*time || !checkRead(*this, selection)) {
    readFailed(fn, readError("invalid dataframe time read"));
    return;
  }
  ColValue key;
  if (!timeKey(columns()[index], time, key)) {
    // No representable timestamp can match. Avoid reserving a join.
    auto finish = [this, fn = ZuMv(fn)]() mutable {
      if (!opened()) { readFailed(fn, reopenError()); return; }
      if (needsRepair()) { readFailed(fn, readError("dataframe requires repair")); return; }
      TblReaderContext result;
      result.next = count();
      fn(result);
    };
    if (m_editing) m_waiting.push(TaskFn{ZuMv(finish)});
    else finish();
    return;
  }
  readBy(index, ZuMv(key), selection, ZuMv(fn));
}

bool FollowCtrl::reserve(uint64_t bytes)
{
  if (!m_table->m_store->reserveRead(m_table->shard(), bytes, 0)) {
    m_context.error = readError("dataframe follow descriptor limit exceeded");
    return false;
  }
  m_charge += bytes;
  return true;
}

FollowCtrl::FollowCtrl(Table *frame, ZuSpan<const ColIndex> selection, DeliverFn fn) :
  m_table{frame}, m_deliver{ZuMv(fn)}
{
  if (!m_deliver || !selection.length()) return;
  const auto &list = frame->columns();
  for (auto i : selection)
    if (i >= list.length()) return;
  if (!reserve(selection.length() * (sizeof(ReadCol) + sizeof(ReadBatch::Cursor)))) return;
  m_selection.size(selection.length());
  for (auto i : selection)
    m_selection.push(ReadCol{i, ColBuffer{}});
  m_valid = true;
}

FollowCtrl::FollowCtrl(Table *frame, ZuSpan<const ReadCol> selection, BatchFn fn) :
  m_table{frame}, m_batch{ZuMv(fn)}, m_capacity{MaxOffset}
{
  if (!m_batch || !checkRead(*frame, selection)) return;
  for (const auto &entry : selection) {
    auto n = entry.p<1>().cdispatch([](auto, auto span) { return span.length(); });
    if (!n) return;
    if (n < m_capacity) m_capacity = n;
  }
  if (!reserve(selection.length() * (sizeof(ReadCol) + sizeof(ReadBatch::Cursor)))) return;
  m_selection = Selection{selection};
  m_valid = true;
}

FollowCtrl::~FollowCtrl() = default;

void FollowCtrl::pause() {
  if (m_table) ZmAssert(m_table->invoked());
  m_live = false;
  m_paused = true;
}

void FollowCtrl::resume() {
  if (!m_table) return;
  ZmAssert(m_table->invoked());
  ZmRef<FollowCtrl> hold{this};
  m_paused = false;
  pump();
}

void FollowCtrl::seek(Offset first) {
  if (!m_table) return;
  ZmAssert(m_table->invoked());
  ZmRef<FollowCtrl> hold{this};
  m_live = false;
  m_index = NoCol;
  m_searchEnd = MaxOffset;
  m_impossible = false;
  while (!m_gaps.empty()) dropGap();
  m_replayEnd = m_table->count();
  m_context.next = first == MaxOffset && m_valid ? m_replayEnd : first;
  discard();
  m_repositioned = m_pending;
  pump();
}

Offset FollowCtrl::stop(StopFn fn) {
  ZmRef<FollowCtrl> hold{this};
  if (m_table) ZmAssert(m_table->invoked());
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
  for (auto dispatch = m_table->m_dispatch; dispatch; dispatch = dispatch->prev)
    if (dispatch->next == this) dispatch->next = m_nextReader;
  if (m_nextReader) m_nextReader->m_prev = m_prev;
  if (m_prev) m_prev->m_nextReader = m_nextReader;
  else m_table->m_readers = m_nextReader;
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
  auto frame = ZuMv(m_table);
  m_selection.null();
  m_buffers.null();
  m_columns.null();
  m_pins = {};
  m_gaps.clean();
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
  if (!m_table) return;
  ZmAssert(m_table->invoked());
  if (m_table->m_writing) return;
  if (m_delivering) {
    m_notified = true;
    return;
  }
  ZmRef<FollowCtrl> hold{this};
  pump();
}

void FollowCtrl::start() {
  if (m_stopped) return;
  auto &frame = *m_table;
  ZmAssert(frame.invoked());
  const auto &list = frame.columns();
  if (!frame.opened()) { fail(frame.reopenError()); return; }
  if (!m_valid) {
    fail(readError("invalid dataframe follow selection or callback"));
    return;
  }
  uint64_t bytes = 0;
  for (const auto &entry : m_selection) {
    const auto &info = list[entry.p<0>()];
    if (!m_batch)
      bytes += ZuSwitch::dispatch<ColValue::N>(info.valueType(), [](auto i) {
	return ReadBatch::Size * sizeof(ColValue::Type<i>);
      });
  }
  bytes += m_selection.length() * sizeof(ReadColumn);
  if (!reserve(bytes)) { stop(); return; }
  if (m_batch) m_buffers.initCursors(m_selection.length());
  else m_buffers.init(m_selection, [&list](ColIndex i) { return list[i].valueType(); });
  ReadJoin::bind(frame, m_columns, m_runs, m_selection, nullptr);
  if (m_index != NoCol) ReadJoin::bindLookup(list[m_index], m_lookup);
  list[frame.lastWrite()].column.cdispatch([this](auto, const auto &series) {
    ReadJoin::bindSource(m_last, series.ptr());
  });
  if (!reserve(m_runs * sizeof(DeliveryPins))) { stop(); return; }
  m_pins.init(m_runs);

  ref(); // the active list holds a reference until stop
  m_linked = true;
  m_nextReader = frame.m_readers;
  if (m_nextReader) m_nextReader->m_prev = this;
  frame.m_readers = this;

  m_started = true;
  pump();
}

Offset FollowCtrl::liveEnd() const {
  const auto &list = m_table->columns();
  // Only the final component can establish a complete row, even when
  // the follower projects an earlier field and flushes after a failure.
  auto end = m_last.end(list[m_table->lastWrite()].start);
  if (m_index != NoCol)
    if (auto n = m_lookup.end(list[m_index].start); n < end) end = n;
  for (const auto &column : m_columns)
    if (auto n = column.end(list[column.index].start); n < end) end = n;
  return end;
}

void FollowCtrl::dropGap() {
  m_gaps.shift();
  m_charge -= sizeof(Gaps::Node);
  m_table->m_store->releaseRead(m_table->shard(), sizeof(Gaps::Node), 0);
}

void FollowCtrl::locate() {
  const auto &info = m_table->columns()[m_index];
  m_searchEnd = m_lookup.end(info.start);
  m_pending = true;
  auto first = m_context.next == MaxOffset ? 0 : m_context.next;
  for (const auto &column : m_columns)
    if (auto head = column.retained(m_table->start(column.index)); head > first) first = head;
  m_lookup.search(m_lookup.series, info.start, first, m_searchEnd, m_key,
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
  while (!m_gaps.empty() && m_gaps.head().end <= m_context.next) dropGap();
  pump();
}

void FollowCtrl::load(Offset first, Offset count) {
  m_live = false;
  m_pending = true;
  m_base = first;
  m_limit = first + count;
  ReadJoin::read(*m_table, first, m_limit, m_selection,
    {ZmRef<FollowCtrl>{this}, ZmFnPtr<&FollowCtrl::loaded>{}}, &m_buffers, &m_pins, this);
}

void FollowCtrl::loaded(const TblReaderContext &result) {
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

void FollowCtrl::deliver(Offset offset, unsigned pos, ZuSpan<const ColValue> live) {
  if (!m_pins.valid()) {
    fail(readError("dataframe follow block save aborted"));
    return;
  }
  m_delivering = true;
  if (m_batch) {
    if (m_liveBatch && m_runs) {
      for (unsigned i = 0; i < m_selection.length(); ++i) {
	auto slot = m_columns[i].slot;
	if (slot == NoCol) continue;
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
  m_replayEnd = 0;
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
  Offset offset, ZuSpan<const ColValue> tuple, ZuSpan<const DirectSlot> data)
{
  if (m_context.next >= m_buffered) m_base = m_buffered = m_context.next;
  m_liveBatch = true;
  ++m_context.inRows;
  auto pos = offset - m_base;
  for (unsigned i = 0; i < m_selection.length(); ++i) {
    auto &entry = m_selection[i];
    auto index = entry.p<0>();
    const auto &value = tuple[index];
    if (m_columns[i].slot != NoCol) {
      if (m_columns[i].primary != i) continue;
      auto &pins = m_pins[m_columns[i].slot];
      ZuBSpan bytes = value.is<ZuBSpan>() ? value.p<ZuBSpan>() : ZuBSpan{value.p<ZuCSpan>()};
      if ((!pos && !pins.prepare(m_table->m_store, m_table->shard(), m_capacity)) ||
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
    m_columns[i].store(m_columns[i].data, pos, value);
  }
  ++m_buffered;
  if (m_buffered - m_base == m_capacity) {
    pump();
  } else if (!m_flushPosted) {
    m_flushPosted = true;
    m_table->run({ZmRef{this}, [](FollowCtrl *self) {
      self->m_flushPosted = false;
      self->pump();
    }});
  }
}

void FollowCtrl::onRow(
  Offset offset, ZuSpan<const ColValue> tuple, ZuSpan<const DirectSlot> data)
{
  if (m_stopped || m_paused || m_pending) return;
  if (!m_table->opened()) { fail(m_table->reopenError()); return; }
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
      (m_index == NoCol ||
       (m_matched && offset < m_lookup.end(m_table->start(m_index))))) {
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
  if (!m_table->opened()) { fail(m_table->reopenError()); return; }
  if (m_pumping || m_delivering) return;
  m_pumping = true;
  while (!m_stopped && !m_paused && !m_pending) {
    if (!m_table->opened()) { fail(m_table->reopenError()); break; }
    if (m_table->needsRepair()) { fail(readError("dataframe requires repair")); break; }
    if (m_table->m_editing) {
      m_table->m_waiting.push(Table::TaskFn{ZmRef{this}, ZmFnPtr<&FollowCtrl::pump>{}});
      break;
    }
    if (m_index != NoCol && !m_matched) {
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
      if (m_lookup.end(m_table->start(m_index)) > m_searchEnd) {
	locate();
	continue;
      }
      break;
    }

    const auto &list = m_table->columns();
    auto first = m_context.next;
    auto head = m_index == NoCol ? 0 : m_lookup.retained(list[m_index].start);
    for (const auto &column : m_columns)
      if (auto n = column.retained(list[column.index].start); n > head) head = n;
    if (first < head) {
      first = m_context.next = head;
      // A bulk callback always starts at slot zero. Refill after a purge.
      if (m_batch || first >= m_buffered) discard();
    }
    if (first < m_buffered) {
      deliver(first, first - m_base);
      continue;
    }
    auto limit = m_caughtUp && first >= m_replayEnd ? liveEnd() : m_replayEnd;
    // Drain accepted rows before crossing a gap that opened while behind.
    if (!m_gaps.empty()) {
      auto gap = m_gaps.head();
      if (first >= gap.first) {
	if (first < gap.end) m_context.next = gap.end;
	dropGap();
	continue;
      }
      if (gap.first < limit) limit = gap.first;
    }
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

// Filling a short series makes older rows readable without accepting
// them as new tuples. Preserve any earlier batch awaiting delivery.
void Table::skipPadding(Offset first, Offset end)
{
  for (auto reader = m_readers; reader; reader = reader->m_nextReader) {
    if (reader->m_impossible || end <= reader->m_replayEnd) continue;
    auto &next = reader->m_context.next;
    auto cursor = reader->m_liveBatch ? reader->m_buffered + reader->m_shift : next;
    auto from = first < reader->m_replayEnd ? reader->m_replayEnd : first;
    if (cursor < from || (reader->m_pending && !reader->m_matched &&
	reader->m_index != NoCol)) {
      // Only a lagging reader needs to remember the range. Its existing
      // read budget bounds the number of gaps held while paused.
      if (auto tail = reader->m_gaps.tailPtr(); tail && from <= tail->data().end) {
	auto &gap = tail->data();
	if (from < gap.first) gap.first = from;
	if (end > gap.end) gap.end = end;
	continue;
      }
      if (reader->reserve(sizeof(FollowCtrl::Gaps::Node)))
	reader->m_gaps.push(FollowCtrl::Gap{from, end});
      else {
	reader->m_paused = true;
	run([hold = ZmRef{reader}] { hold->stop(); });
      }
      continue;
    }
    if (cursor >= end) continue;
    if (reader->m_index != NoCol && !reader->m_matched) {
      // An unspecified suffix of the index still awaits its first real key.
      if (reader->m_lookup.end(start(reader->m_index)) < end) continue;
      reader->m_searchEnd = end;
    }
    if (reader->m_liveBatch) reader->m_shift += end - cursor;
    else next = end;
  }
}

void Table::edited(bool success, Offset rank)
{
  if (success) {
    ++m_count;
    ++m_revision;
  }
  for (auto reader = m_readers; reader; reader = reader->m_nextReader) {
    if (success && !reader->m_gaps.empty() && rank < reader->m_gaps.tail().end) {
      auto gaps = reader->m_gaps.iter();
      while (auto node = gaps()) {
	auto &gap = node->data();
	if (rank <= gap.first) ++gap.first;
	if (rank < gap.end) ++gap.end;
      }
    }
    if (success && reader->m_live) {
      // An implicit null inserted past an unmatched index leaves its
      // physical search cursor unchanged.
      if (!reader->m_matched && reader->m_searchEnd != MaxOffset &&
	  reader->m_lookup.end(start(reader->m_index)) == reader->m_searchEnd) continue;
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
      if (reader->m_index != NoCol && !reader->m_context.outRows) {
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

void Table::drain(Dispatch *dispatch) {
  if (dispatch->prev) drain(dispatch->prev);
  while (auto reader = dispatch->next) {
    ZmRef<FollowCtrl> hold{reader};
    dispatch->next = reader->m_nextReader;
    if (dispatch->tuple) reader->onRow(dispatch->offset, dispatch->tuple, dispatch->data);
    else reader->notify();
  }
}

void Table::notify(
  Offset offset, ZuSpan<const ColValue> tuple, ZuSpan<const DirectSlot> data)
{
  Dispatch dispatch{m_dispatch, m_readers, offset, tuple, data};
  m_dispatch = &dispatch;
  drain(&dispatch);
  m_dispatch = dispatch.prev;
}

FollowCtrl::DeliverFn FollowCtrl::project(
  Table *frame, ZuSpan<const ColIndex> selection, RowFn fn)
{
  if (!fn || !selection) return {};
  // Keep the projected schema at a stable address for the reader and its tuples.
  auto schema = frame->factory()->newNested();
  auto &factory = schema->factory;
  for (auto index : selection) {
    if (index >= frame->columns().length()) return {};
    const auto &field = *frame->columns()[index].field;
    const auto &type = *field.type;
    auto dst = factory.addType(type.code, type.props, type.info);
    auto out = factory.addField(dst, field.id, field.props);
    if (!out) return {};
    out->ndp = field.ndp;
    out->keys = field.keys;
  }
  factory.finish();
  Table::Mapping map{frame, &factory, false, NoCol};
  if (map.m_error) return {};
  return [schema = ZuMv(schema), map = ZuMv(map), fn = ZuMv(fn)](
    FollowCtrl &ctrl, Offset offset, unsigned n, ZuSpan<const ColValue> live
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

ZmRef<FollowCtrl> Table::follow(
  Offset first, ZuSpan<const ColIndex> selection,
  RowFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return follow_(first,
    new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::followBy(
  ColIndex index, ColValue key, ZuSpan<const ColIndex> selection,
  RowFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followBy_(index, ZuMv(key),
    new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::followTime(
  ZuDateTime time, ZuSpan<const ColIndex> selection,
  RowFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followTime_(time,
    new FollowCtrl{this, selection, FollowCtrl::project(this, selection, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::follow(
  Offset first, ZuSpan<const ReadCol> selection,
  BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return follow_(first, new FollowCtrl{this, selection, ZuMv(fn)}, ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::followBy(
  ColIndex index, ColValue key, ZuSpan<const ReadCol> selection,
  BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followBy_(index, ZuMv(key), new FollowCtrl{this, selection, ZuMv(fn)},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::followTime(
  ZuDateTime time, ZuSpan<const ReadCol> selection,
  BatchFn fn, CaughtUpFn caughtUp, ErrorFn error)
{
  return followTime_(time, new FollowCtrl{this, selection, ZuMv(fn)},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::follow_(
  Offset first, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  ctrl->m_caughtUpFn = ZuMv(caughtUp);
  ctrl->m_error = ZuMv(error);
  if (ctrl->m_valid) {
    ctrl->m_replayEnd = count();
    if (ctrl->m_index == NoCol || ctrl->m_impossible)
      ctrl->m_context.next = first == MaxOffset ? ctrl->m_replayEnd : first;
  }
  run([ctrl]() { ctrl->start(); });
  return ctrl;
}

ZmRef<FollowCtrl> Table::followBy_(
  ColIndex index, ColValue key, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  if (!checkKey(*this, index, key)) ctrl->m_valid = false;
  ctrl->m_index = index;
  ctrl->m_key = ZuMv(key);
  return follow_(0, ZuMv(ctrl), ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> Table::followTime_(
  ZuDateTime time, ZmRef<FollowCtrl> ctrl, CaughtUpFn caughtUp, ErrorFn error)
{
  ZmAssert(invoked());
  auto index = timeIndex(*this);
  if (index == NoCol || !*time) ctrl->m_valid = false;
  else {
    ctrl->m_index = index;
    ctrl->m_impossible = !timeKey(columns()[index], time, ctrl->m_key);
  }
  auto first = ctrl->m_impossible ? MaxOffset : 0;
  return follow_(first, ZuMv(ctrl), ZuMv(caughtUp), ZuMv(error));
}

} // namespace ZdfDB

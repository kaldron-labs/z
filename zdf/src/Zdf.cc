//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuSwitch.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZdfStore.hh>

namespace Zdf {

namespace TC = ZfFieldTC;
namespace Prop = ZfVFieldProp;

DataFrame::DataFrame(Store *store, Shard shard, FrameString key) :
  m_store{store}, m_shard{shard}, m_key{ZuMv(key)} { }

DataFrame::~DataFrame()
{
  for (const auto &column : m_columns)
    if (column.series.type() < SeriesRef::N)
      column.series.cdispatch([](auto, const auto &series) {
	if (series) series->frameOwner(nullptr);
      });
}

Offset DataFrame::Column::end() const
{
  return series.cdispatch([this](auto, const auto &s) {
    auto n = s->count();
    return n < MaxOffset - start ? start + n : MaxOffset;
  });
}

unsigned DataFrame::Column::valueType() const
{
  switch (codec) {
    case Codec::Int: case Codec::IntDelta: case Codec::IntDelta2:
      return ColumnValue::Index<int128_t>{};
    case Codec::Float:
      return ColumnValue::Index<double>{};
    default:
      return ColumnValue::Index<ZuDecimal>{};
  }
}

void DataFrame::indexColumns()
{
  m_slots.length(m_factory.fields.length());
  for (auto &index : m_slots) index = NoSeries;
  for (unsigned i = 0; i < m_columns.length(); ++i) m_slots[m_columns[i].slot] = i;
}

SeriesIndex DataFrame::seriesIndex(ZuCSpan id) const
{
  auto slot = m_factory.lookup(id);
  return slot >= 0 ? m_slots[slot] : NoSeries;
}

static Event fieldError(ZuCSpan field, const char *reason)
{
  return ZeEXCEPT(Error, "Zdf", ([id = FrameString{field}, reason](auto &s) {
    s << id << ": " << reason;
  }));
}

Event DataFrame::describe(const ZfVSchema *schema, Columns &columns)
{
  if (!schema || !schema->allocFn)
    return ZeEXCEPT(Error, "Zdf", "unfinished dataframe schema");
  bool haveTime = false;
  for (unsigned i = 0; i < schema->fields.length(); ++i) {
    auto field = schema->fields[i];
    if (!(field->props & Prop::Series())) continue;
    auto props = field->props | field->type->props;
    auto delta = bool(props & Prop::Delta());
    auto delta2 = bool(props & Prop::Delta2());
    if (delta && delta2) return fieldError(field->id, "conflicting delta codecs");
    Column column;
    column.field = field;
    column.slot = i;
    switch (field->type->code) {
      case TC::Int8: case TC::UInt8:
      case TC::Int16: case TC::UInt16:
      case TC::Int32: case TC::UInt32:
      case TC::Int64: case TC::UInt64:
      case TC::Int128: case TC::UInt128:
	column.codec = delta2 ? Codec::IntDelta2 : delta ? Codec::IntDelta : Codec::Int;
	break;
      case TC::Decimal:
	column.codec = delta2 ? Codec::Delta2 : delta ? Codec::Delta : Codec::Plain;
	break;
      case TC::Float:
	if (delta || delta2) return fieldError(field->id, "invalid floating-point codec");
	column.codec = Codec::Float;
	break;
      case TC::Time:
	if (delta2) return fieldError(field->id, "invalid time codec");
	column.codec = Codec::Time;
	column.primary = props & Prop::Index();
	if (column.primary && haveTime)
	  return fieldError(field->id, "duplicate primary timestamp");
	haveTime |= column.primary;
	break;
      default:
	return fieldError(field->id, "unsupported series type");
    }
    columns.push(ZuMv(column));
  }
  return columns ? Event{} : ZeEXCEPT(Error, "Zdf", "empty series list");
}

static bool sameMap(const ZfVFieldMap *a, const ZfVFieldMap *b)
{
  if (a == b) return true;
  if (!a || !b) return false;
  unsigned aCount = 0, bCount = 0;
  bool equal = true;
  b->all([&bCount](ZuCSpan, int) { ++bCount; });
  a->all([b, &aCount, &equal](ZuCSpan name, int value) {
    ++aCount;
    bool found = false;
    b->all([name, value, &found](ZuCSpan other, int ordinal) {
      found |= value == ordinal && name == other;
    });
    equal &= found;
  });
  return equal && aCount == bCount;
}

bool DataFrame::compatible(const Column &a, const Column &b)
{
  if (a.field->id != b.field->id || a.field->type->code != b.field->type->code ||
      a.codec != b.codec || a.primary != b.primary)
    return false;
  auto mask = Prop::Index() | Prop::Enum() | Prop::Flags();
  auto props = (a.field->props | a.field->type->props) & mask;
  if (props != ((b.field->props | b.field->type->props) & mask)) return false;
  if (props & Prop::Enum())
    return sameMap(a.field->type->info.enum_, b.field->type->info.enum_);
  if (props & Prop::Flags())
    return sameMap(a.field->type->info.flags, b.field->type->info.flags);
  return true;
}

ZmRef<RowBinding> DataFrame::bind(ZfVSchema *schema)
{
  return new RowBinding{this, schema, false, NoSeries, false};
}

ZmRef<RowBinding> DataFrame::bindTime(ZfVSchema *schema, SeriesIndex index)
{
  return new RowBinding{this, schema, false, index, true};
}

ZmRef<RowBinding> DataFrame::project(ZfVSchema *schema)
{
  return new RowBinding{this, schema, true, NoSeries, false};
}

template <unsigned Code> void RowBinding::bindField(Field &entry)
{
  if constexpr (Code == TC::Time || Code == TC::Float ||
      Code == TC::Decimal ||
      Code == TC::Int8 || Code == TC::UInt8 ||
      Code == TC::Int16 || Code == TC::UInt16 ||
      Code == TC::Int32 || Code == TC::UInt32 ||
      Code == TC::Int64 || Code == TC::UInt64 ||
      Code == TC::Int128 || Code == TC::UInt128) {
#define ZdfFieldGetter(code, type, fn) \
    if constexpr (Code == TC::code) entry.readable = bool(entry.field->get.get_.fn);
    ZfVField_Codes(ZdfFieldGetter)
#undef ZdfFieldGetter
    if constexpr (Code != TC::Time && Code != TC::UInt128)
      entry.get = [](const Field &f, const void *o) -> ColumnValue {
	auto value = f.field->get.get<Code>(o, f.slot);
	if constexpr (Code == TC::Decimal || Code == TC::Float)
	  return value;
	else
	  return ZuNull(value) ? ZuCmp<int128_t>::null() : int128_t(value);
      };
    entry.set = [](const Field &f, void *o, ColumnValue v, ZuTime time) {
      if constexpr (Code == TC::Time) {
	f.field->set.set<Code>(o, f.slot, time);
      } else if constexpr (Code == TC::Float) {
	f.field->set.set<Code>(o, f.slot, v.p<double>());
      } else if constexpr (Code == TC::Decimal) {
	f.field->set.set<Code>(o, f.slot, v.p<ZuDecimal>());
      } else {
	const auto value = v.p<int128_t>();
	using T = decltype(f.field->get.get<Code>(o, f.slot));
	T integer = ZuCmp<T>::null();
	if (!ZuNull(value)) {
	  if constexpr (Code == TC::UInt128) {
	    if (value < 0) return false;
	  } else if (value < int128_t(ZuCmp<T>::minimum()) ||
	             value > int128_t(ZuCmp<T>::maximum())) {
	    return false;
	  }
	  integer = T(value);
	}
	f.field->set.set<Code>(o, f.slot, integer);
      }
      return true;
    };
  }
}

RowBinding::RowBinding(
  DataFrame *df, ZfVSchema *schema, bool project, SeriesIndex time, bool externalTime
) :
  m_df{df}, m_schema{schema}, m_timeIndex{time}, m_project{project}
{
  const auto &columns = df->columns();
  DataFrame::Columns candidate;
  m_error = DataFrame::describe(schema, candidate);
  if (!!m_error) return;
  if ((externalTime && (time >= columns.length() || !columns[time].primary)) ||
      (!project && candidate.length() + externalTime != columns.length())) {
    m_error = ZeEXCEPT(Error, "Zdf", "invalid full row binding");
    return;
  }
  for (unsigned i = 0; i < candidate.length(); ++i) {
    const auto &c = candidate[i];
    auto index = project ? df->seriesIndex(c.field->id) :
      i + unsigned(time != NoSeries && i >= time);
    if (index >= columns.length() || !DataFrame::compatible(columns[index], c)) {
      m_error = fieldError(c.field->id, "incompatible bound field");
      return;
    }
    for (auto mapped : m_selection)
      if (mapped == index) {
	m_error = fieldError(c.field->id, "repeated output field");
	return;
      }
    Field field;
    field.field = c.field;
    field.slot = c.slot;
    ZuSwitch::dispatch<TC::N>(c.field->type->code, [&field](auto code) {
      bindField<code>(field);
    });
    if (i == time) {
      m_fields.push(Field{});
      m_selection.push(time);
    }
    m_writable &= c.field->writable;
    m_readable &= field.readable;
    if (c.field->type->code == TC::UInt128) m_checkedFields.push(m_fields.length());
    m_fields.push(field);
    m_selection.push(index);
  }
  if (time == candidate.length()) {
    m_fields.push(Field{});
    m_selection.push(time);
  }
}

bool RowBinding::write(TimeFn provider, ReadyFn ready, ErrorFn error)
{
  if (!!m_error || m_project || !m_readable ||
      (bool(provider) != (m_timeIndex != NoSeries))) {
    error(!!m_error ? m_error : ZeEXCEPT(Error, "Zdf", "invalid writer binding"));
    return true;
  }
  ZmAssert(m_df->invoked());
  const auto offset = m_df->count();
  for (const auto &column : m_df->columns()) {
    const auto end = column.end();
    if (end != offset || end == MaxOffset) {
      error(ZeEXCEPT(Error, "Zdf", ([
	key = m_df->key(), field = FrameString{column.field->id}, offset, end
      ](auto &s) {
	s << key << ": " << field << " ends at " << end << ", expected " << offset;
      })));
      return true;
    }
  }
  ZmRef<DFWriter> writer = new DFWriter{this, ZuMv(provider), ZuMv(ready), ZuMv(error)};
  return writer->start();
}

DFWriter::DFWriter(
  RowBinding *binding, RowBinding::TimeFn timeFn,
  RowBinding::ReadyFn ready, ErrorFn error) :
  m_binding{binding}, m_timeFn{ZuMv(timeFn)}, m_ready{ZuMv(ready)}, m_error{ZuMv(error)}
{
  m_checkedValues.length(binding->checkedFields().length(), false);
}

bool DFWriter::start()
{
  const auto &columns = m_binding->m_df->columns();
  for (unsigned j = 0; j < columns.length(); ++j) {
    const auto &column = columns[j];
    auto claimed = column.series.cdispatch([this, j](auto, const auto &s) {
      ErrorFn error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
      auto w = s->claimWriter(ZuMv(error));
      if (!w) return false;
      m_writers.push(WriterRef{ZuMv(w)});
      return true;
    });
    if (!claimed) {
      stop();
      return false;
    }
  }
  m_pending = m_writers.length();
  for (unsigned j = 0; j < columns.length() && !m_stopped; ++j) {
    const auto &column = columns[j];
    column.series.cdispatch([this, j](auto, const auto &s) {
      using Series = typename ZuDecay<decltype(s)>::T;
      using Writer = typename Series::Writer;
      auto next = [self = ZmRef{this}, j](const auto &w) {
	if (w) self->ready();
	else self->fail(j, ZeEXCEPT(Error, "Zdf", "writer preparation canceled"));
      };
      auto error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
      auto w = m_writers[j].p<ZmRef<Writer>>();
      s->prepareWriter(ZuMv(w), ZuMv(next), ZuMv(error));
    });
  }
  return true;
}

void DFWriter::ready()
{
  if (!m_stopped && !--m_pending) {
    auto fn = ZuMv(m_ready);
    fn(this);
  }
}

void DFWriter::stop(StopFn done)
{
  if (m_stopped) {
    if (!m_pendingStop) done();
    else if (done) {
      m_stopFn = [first = ZuMv(m_stopFn), next = ZuMv(done)] {
	first();
	next();
      };
    }
    return;
  }
  ZmRef<DFWriter> self{this};
  m_stopped = true;
  m_ready = {};
  m_error = {};
  auto writers = ZuMv(m_writers);
  m_pendingStop = writers.length();
  if (!m_pendingStop) { done(); return; }
  m_stopFn = ZuMv(done);
  for (auto &writer : writers)
    writer.cdispatch([self](auto, const auto &w) {
      w->stop([self] {
	if (!--self->m_pendingStop) {
	  auto fn = ZuMv(self->m_stopFn);
	  fn();
	}
      });
    });
}

void DFWriter::fail(Event event)
{
  if (m_stopped) return;
  m_failed = true;
  auto fn = ZuMv(m_error);
  stop();
  fn(ZuMv(event));
}

void DFWriter::fail(SeriesIndex index, Event event)
{
  if (m_stopped) return;
  const auto &df = *m_binding->m_df;
  const auto &column = df.columns()[index];
  fail(ZeEXCEPT(Error, "Zdf", ([
    key = df.key(), field = FrameString{column.field->id}, event = ZuMv(event)
  ](auto &s) {
    s << key << ": " << field << ": " << event;
  })));
}

bool DFWriter::write(const ZfVSchema *schema, const void *row)
{
  if (m_stopped) return false;
  ZmRef<DFWriter> self{this};
  if (schema != m_binding->m_schema || !row) {
    fail(ZeEXCEPT(Error, "Zdf", "row schema does not match writer binding"));
    return false;
  }
  auto df = m_binding->m_df.ptr();
  ZmAssert(df->invoked());
  if (df->m_appending) return false;
  const auto offset = df->count();
  auto external = m_timeFn ? m_timeFn(row) : ZuTime{};
  if (m_stopped) return false;
  const auto appending = df->m_appending;
  df->m_appending = true;
  const auto &checked = m_binding->checkedFields();
  for (unsigned j = 0; j < checked.length(); ++j) {
    const auto i = checked[j];
    const auto &f = m_binding->m_fields[i];
    const auto raw = f.field->get.get<TC::UInt128>(row, f.slot);
    if (m_stopped) {
      df->m_appending = appending;
      return false;
    }
    if (raw == ZuCmp<uint128_t>::null()) {
      m_checkedValues[j] = ZuCmp<int128_t>::null();
    } else if (raw > uint128_t(ZuCmp<int128_t>::maximum())) {
      df->m_appending = appending;
      fail(i, ZeEXCEPT(Error, "Zdf", ([offset](auto &s) {
	s << "UInt128 exceeds the integer series range at offset " << offset;
      })));
      return false;
    } else {
      m_checkedValues[j] = int128_t(raw);
    }
  }
  const bool notify = df->m_readers;
  using Values = ZtArray<ColumnValue, ZtArrayHeapID<"Zdf.Append.Values">>;
  auto rowValues = ZtScratch(Values, notify ? m_writers.length() : 0);
  bool ok = true;
  unsigned i = 0, j = 0;
  auto nextChecked = checked ? checked[0] : NoSeries;
  for (; i < m_binding->m_fields.length() && !m_stopped; ++i) {
    const auto &f = m_binding->m_fields[i];
    const auto &column = df->columns()[i];
    ColumnValue value;
    if (i == nextChecked) {
      value = m_checkedValues[j++];
      nextChecked = j < checked.length() ? checked[j] : NoSeries;
    } else if (column.codec == DataFrame::Codec::Time) {
      auto time = f.field ? f.field->get.get<TC::Time>(row, f.slot) : external;
      int64_t nsec;
      if (column.series.p<ZmRef<TimeSeries>>()->timeOffset(time, nsec))
	value = TimeSeries::decimalOffset(nsec);
      else ok = false;
    } else {
      value = f.get(f, row);
    }
    if (m_stopped) break;
    if (ok) {
      auto writer = m_writers[i];
      ok = writer.cdispatch([&value](auto, const auto &w) {
	using Writer = typename ZuDecay<decltype(w)>::T;
	return w->write(value.p<typename Writer::Value>());
      });
    }
    if (!ok) {
      df->m_appending = appending;
      fail(ZeEXCEPT(Error, "Zdf", ([
	key = df->key(), field = FrameString{column.field->id}, offset
      ](auto &s) {
	s << key << ": appending " << field << " failed at offset " << offset;
      })));
      return false;
    }
    if (notify) rowValues.push(ZuMv(value));
  }
  df->m_appending = appending;
  if (i != m_binding->m_fields.length()) return false;
  if (notify) df->notify(offset, rowValues);
  return true;
}

Event RowBinding::populate(RowView row, void *object, ZuTime &external) const
{
  for (unsigned i = 0; i < m_fields.length(); ++i) {
    const auto &field = m_fields[i];
    const auto &column = m_df->columns()[m_selection[i]];
    auto value = row.value(i);
    ZuTime time;
    if (column.codec == DataFrame::Codec::Time && *value.p<ZuDecimal>()) {
      time = column.series.p<ZmRef<TimeSeries>>()->time(value.p<ZuDecimal>());
      if (!*time) return fieldError(column.field->id, "invalid timestamp offset");
    }
    if (!field.field) external = time;
    else if (!field.set(field, object, ZuMv(value), time))
      return fieldError(field.field->id, "integer value outside the projected field range");
  }
  return {};
}

Event RowBinding::deliver(Offset offset, RowView row, const RowFn &fn) const
{
  auto object = ZfLocal(m_schema);
  ZuTime time;
  if (auto error = populate(row, object.ptr(), time); !!error) return error;
  fn(offset, time, object.ptr());
  return {};
}

class RowBinding::ReadContext : public ZmHeap<ReadContext>, public ZmObject {
friend inline ZuStringT<"Zdf.Binding.Read"> ZmHeapID(ReadContext *);

  using ReadColumns = ZtArray<ReadColumn, ZtArrayHeapID<"Zdf.Binding.Columns">>;

public:
  ReadContext(
    RowBinding *binding, Offset first, Offset end, Offset count,
    DecodeFn row, ReadDoneFn done
  ) :
    m_binding{binding}, m_next{first}, m_end{end}, m_left{count},
    m_row{ZuMv(row)}, m_done{ZuMv(done)}
  {
    m_columns.size(m_binding->m_selection.length());
    for (auto index : m_binding->m_selection) m_columns.push(ReadColumn{index, ColumnBuffer{}});
    m_batch.init(m_columns, [binding](SeriesIndex index) {
      return binding->m_df->columns()[index].valueType();
    });
  }

  void pump() {
    if (m_pumping) return;
    m_pumping = true;
    while (m_done && !m_pending) {
      auto &df = *m_binding->m_df;
      Offset available = m_next < m_end ? m_end - m_next : 0;
      if (available > m_left) available = m_left;
      unsigned n = available < ReadBatch::Size ? unsigned(available) : ReadBatch::Size;
      ReadBatch::resize(m_columns, n);
      m_pending = true;
      df.readUntil(m_next, m_end, m_columns, [self = ZmRef{this}, n](ReadResult result) {
	self->loaded(ZuMv(result), n);
      });
    }
    m_pumping = false;
  }

private:
  void loaded(ReadResult result, unsigned n) {
    if (result.type()) {
      auto fn = ZuMv(m_done);
      fn(ZuMv(result));
      return;
    }
    auto [filled, next] = result.p<0>();
    for (unsigned i = 0; i < filled; ++i)
      if (auto error = m_row(next - filled + i, RowView{m_columns, i}); !!error) {
	auto fn = ZuMv(m_done);
	fn(ZuMv(error));
	return;
      }
    m_next = next;
    m_filled += filled;
    m_left -= filled;
    if (filled < n || !m_left || !n || next >= m_end) {
      auto fn = ZuMv(m_done);
      fn(ReadRange{m_filled, next});
      return;
    }
    m_pending = false;
    pump();
  }

  ZmRef<RowBinding>	m_binding;
  Offset		m_next;
  Offset		m_end;
  Offset		m_left;
  Offset		m_filled = 0;
  DecodeFn		m_row;
  ReadDoneFn		m_done;
  ReadBatch		m_batch;
  ReadColumns		m_columns;
  bool			m_pending = false;
  bool			m_pumping = false;
};

RowBinding::DecodeFn RowBinding::decode(RowFn row)
{
  return [self = ZmRef{this}, row = ZuMv(row)](Offset offset, RowView values) {
    return self->deliver(offset, values, row);
  };
}

void RowBinding::read_(
  Offset first, Offset end, Offset count, DecodeFn row, ReadDoneFn done)
{
  if (!!m_error || !m_writable) {
    done(!!m_error ? m_error : ZeEXCEPT(Error, "Zdf", "row layout is not writable"));
    return;
  }
  for (auto index : m_selection) {
    auto tail = m_df->columns()[index].end();
    if (tail < end) end = tail;
  }
  if (first == MaxOffset) first = end;
  ZmRef<ReadContext> context =
    new ReadContext{this, first, end, count, ZuMv(row), ZuMv(done)};
  context->pump();
}

void RowBinding::read(Offset first, Offset count, RowFn row, ReadDoneFn done)
{
  read_(first, MaxOffset, count, decode(ZuMv(row)), ZuMv(done));
}

void RowBinding::readOwned(Offset first, Offset count, OwnedFn row, ReadDoneFn done)
{
  read_(first, MaxOffset, count, [
    self = ZmRef{this}, row = ZuMv(row)
  ](Offset offset, RowView values) {
    OwnedObject object{self->m_df, self->m_schema};
    ZuTime time;
    if (auto error = self->populate(values, object.ptr(), time); !!error) return error;
    row(offset, time, ZuMv(object));
    return Event{};
  }, ZuMv(done));
}

void RowBinding::readBy(
  SeriesIndex index, ColumnValue key, Offset count, RowFn row, ReadDoneFn done)
{
  if (!valid() || !m_writable) {
    read(0, 0, ZuMv(row), ZuMv(done));
    return;
  }
  m_df->locate(index, ZuMv(key), [
    self = ZmRef{this}, count, row = ZuMv(row), done = ZuMv(done)
  ](Offset end, LookupResult result) mutable {
    if (result.type()) { done(ZuMv(result.p<1>())); return; }
    const auto first = result.p<0>();
    if (first == end) { done(ReadRange{0, end}); return; }
    self->read_(first, end, count, self->decode(ZuMv(row)), ZuMv(done));
  });
}

void RowBinding::readTime(ZuTime time, Offset count, RowFn row, ReadDoneFn done)
{
  if (!valid() || !m_writable) {
    read(0, 0, ZuMv(row), ZuMv(done));
    return;
  }
  m_df->locateTime(time, [
    self = ZmRef{this}, count, row = ZuMv(row), done = ZuMv(done)
  ](Offset end, LookupResult result) mutable {
    if (result.type()) { done(ZuMv(result.p<1>())); return; }
    const auto first = result.p<0>();
    if (first == end) { done(ReadRange{0, end}); return; }
    self->read_(first, end, count, self->decode(ZuMv(row)), ZuMv(done));
  });
}

ZmRef<FollowCtrl> RowBinding::follow(
  Offset first, RowFn row, CaughtUpFn caughtUp, ErrorFn error)
{
  ZuSpan<const SeriesIndex> selection;
  if (valid() && m_writable) selection = m_selection;
  return m_df->follow(first, selection, [
    self = ZmRef{this}, row = ZuMv(row)
  ](FollowCtrl &ctrl, Offset offset, RowView view) {
    if (auto error = self->deliver(offset, view, row); !!error) ctrl.fail(ZuMv(error));
  }, ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> RowBinding::followBy(
  SeriesIndex index, ColumnValue value, RowFn row, CaughtUpFn caughtUp, ErrorFn error)
{
  ZuSpan<const SeriesIndex> selection;
  if (valid() && m_writable) selection = m_selection;
  return m_df->followBy(index, ZuMv(value), selection, [
    self = ZmRef{this}, row = ZuMv(row)
  ](FollowCtrl &ctrl, Offset offset, RowView view) {
    if (auto error = self->deliver(offset, view, row); !!error) ctrl.fail(ZuMv(error));
  }, ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> RowBinding::followTime(
  ZuTime time, RowFn row, CaughtUpFn caughtUp, ErrorFn error)
{
  ZuSpan<const SeriesIndex> selection;
  if (valid() && m_writable) selection = m_selection;
  return m_df->followTime(time, selection, [
    self = ZmRef{this}, row = ZuMv(row)
  ](FollowCtrl &ctrl, Offset offset, RowView view) {
    if (auto error = self->deliver(offset, view, row); !!error) ctrl.fail(ZuMv(error));
  }, ZuMv(caughtUp), ZuMv(error));
}

} // namespace Zdf

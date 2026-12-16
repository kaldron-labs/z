//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuSwitch.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZdfBlk.hh>
#include <zof/ZdfStore.hh>

namespace Zdf {

namespace TC = ZfFieldTC;
namespace Prop = ZfVFieldProp;

DataFrame::DataFrame(Store *store, Shard shard, FrameKey frameKey, FrameString key) :
  m_store{store}, m_generation{store->m_generation}, m_shard{shard},
  m_frameKey{ZuMv(frameKey)}, m_key{ZuMv(key)} { }

DataFrame::~DataFrame()
{
  for (const auto &column : m_columns)
    if (column.series.type() < SeriesRef::N)
      column.series.cdispatch([](auto, const auto &series) {
	if (series) series->frameOwner(nullptr);
      });
}

bool DataFrame::opened() const
{
  return !m_failed && m_generation == m_store->m_generation;
}

Event DataFrame::reopenError() const
{
  return ZeEXCEPT(Error, "Zdf", ([key = m_key](auto &s) { s << key << " requires reopening"; }));
}

void DataFrame::invalidate()
{
  m_failed = true;
  for (auto &column : m_columns)
    column.series.cdispatch([](auto, const auto &series) { series->invalidate(); });
}

void DataFrame::saveStarts(Starts starts, ZmFn<void(bool)> fn)
{
  auto table = m_store->frameTbl();
  table->find<0>(m_shard, ZuFwdTuple(m_frameKey.ns, m_frameKey.name), [
    self = ZmRef{this}, table, starts = ZuMv(starts), fn = ZuMv(fn)
  ](ZdbRowRef<DB::Frame> row) mutable {
    if (!row || !self->opened()) { fn(false); return; }
    table->update(ZuMv(row), [
      self, starts = ZuMv(starts), fn = ZuMv(fn)
    ](ZdbRow<DB::Frame> *row) mutable {
      if (!row || !self->opened()) { fn(false); return; }
      row->data().starts = ZuMv(starts);
      fn(row->commit());
    });
  });
}

void DataFrame::editFailed(const Event &event)
{
  if (!opened()) return;
  invalidate();
  auto db = m_store->frameTbl()->db();
  db->run([db] { if (db->active()) db->fail(); });
  failUsers(event);
}

void DataFrame::failUsers(const Event &event)
{
  for (auto &column : m_columns)
    column.series.cdispatch([&event](auto, const auto &series) { series->failUsers(event); });
  while (m_readers) {
    ZmRef<FollowCtrl> reader{m_readers};
    reader->fail(event);
  }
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
    case Codec::String:
      return ColumnValue::Index<ZuCSpan>{};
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
      case TC::String:
	if (delta || delta2 || (props & Prop::Index()))
	  return fieldError(field->id, "strings cannot use Index, Delta or Delta2");
	column.codec = Codec::String;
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
      Code == TC::Decimal || Code == TC::String ||
      Code == TC::Int8 || Code == TC::UInt8 ||
      Code == TC::Int16 || Code == TC::UInt16 ||
      Code == TC::Int32 || Code == TC::UInt32 ||
      Code == TC::Int64 || Code == TC::UInt64 ||
      Code == TC::Int128 || Code == TC::UInt128) {
#define ZdfFieldGetter(code, type, fn) \
    if constexpr (Code == TC::code) entry.readable = bool(entry.field->get.get_.fn);
    ZfVField_Codes(ZdfFieldGetter)
#undef ZdfFieldGetter
    if constexpr (Code != TC::Time && Code != TC::UInt128 && Code != TC::String)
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
      } else if constexpr (Code == TC::String) {
	f.field->set.set<Code>(o, f.slot, v.p<ZuCSpan>());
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
  if (!m_df->opened()) {
    error(m_df->reopenError());
    return true;
  }
  if (!!m_error || m_project || !m_readable ||
      (bool(provider) != (m_timeIndex != NoSeries))) {
    error(!!m_error ? m_error : ZeEXCEPT(Error, "Zdf", "invalid writer binding"));
    return true;
  }
  ZmAssert(m_df->invoked());
  if (m_df->m_editEnd != MaxOffset) return false;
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
  m_binding{binding}, m_timeFn{ZuMv(timeFn)}, m_ready{ZuMv(ready)}, m_error{ZuMv(error)} { }

bool DFWriter::start()
{
  const auto &columns = m_binding->m_df->columns();
  for (unsigned j = 0; j < columns.length(); ++j) {
    const auto &column = columns[j];
    auto claimed = column.series.cdispatch([this, j](auto, const auto &s) {
      ErrorFn error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
      auto w = s->claimWriter(ZuMv(error));
      if (!w) return false;
      using Ref = decltype(w);
      using Value = typename Ref::T::Value;
      if constexpr (ZuIsSame<Value, ZuCSpan>{}) m_labels.push(Label{{}, j});
      m_writers.push(BoundWriter{WriterRef{ZuMv(w)},
	[](const WriterRef &writer, const ColumnValue &value) {
	  if constexpr (ZuIsSame<Value, ZuCSpan>{})
	    return writer.p<Ref>()->writeCode(value.p<int128_t>());
	  else
	    return writer.p<Ref>()->write(value.p<Value>());
	}});
      return true;
    });
    if (!claimed) {
      stop();
      return false;
    }
  }
  if (!m_labels) m_checkedValues.length(m_binding->checkedFields().length(), false);
  m_pending = m_writers.length();
  for (unsigned j = 0; j < columns.length() && !m_stopped; ++j) {
    const auto &column = columns[j];
    column.series.cdispatch([this, j](auto, const auto &s) {
      using Series = typename ZuDecay<decltype(s)>::T;
      using Writer = typename Series::Writer;
      auto next = [self = ZmRef{this}, j](const auto &w) {
	if (w) self->ready();
	else if (!self->m_stopped)
	  self->fail(j, ZeEXCEPT(Error, "Zdf", "writer preparation canceled"));
      };
      auto error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
      auto w = m_writers[j].ref.p<ZmRef<Writer>>();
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
  if (m_inserting || m_stopRequested) {
    m_stopRequested = true;
    if (done) {
      m_stopFn = [first = ZuMv(m_stopFn), next = ZuMv(done)] {
	first();
	next();
      };
    }
    return;
  }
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
  auto writers = ZuMv(m_writers);
  m_pendingStop = writers.length();
  if (!m_pendingStop) { m_error = {}; done(); return; }
  m_stopFn = ZuMv(done);
  for (auto &writer : writers)
    writer.ref.cdispatch([self](auto, const auto &w) {
      w->stop([self] {
	if (!--self->m_pendingStop) {
	  self->m_error = {};
	  auto fn = ZuMv(self->m_stopFn);
	  fn();
	}
      });
    });
}

void DFWriter::fail(Event event)
{
  if (m_failed || (m_stopped && !m_pendingStop)) return;
  m_failed = true;
  auto fn = ZuMv(m_error);
  stop();
  fn(ZuMv(event));
}

void DFWriter::fail(SeriesIndex index, Event event)
{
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
  if (m_stopped || m_inserting || m_stopRequested || m_failed) return false;
  ZmRef<DFWriter> self{this};
  if (schema != m_binding->m_schema || !row) {
    fail(ZeEXCEPT(Error, "Zdf", "row schema does not match writer binding"));
    return false;
  }
  auto df = m_binding->m_df.ptr();
  ZmAssert(df->invoked());
  if (!df->opened()) { fail(df->reopenError()); return false; }
  if (df->m_appending || df->m_editEnd != MaxOffset) return false;
  const auto offset = df->count();
  if (m_labels) {
    df->appending(true);
    auto values = ZtScratch(Values, m_writers.length());
    auto error = appendRow(row, offset, values);
    const bool notify = !error && df->following();
    clearLabels(notify ? &values : nullptr);
    df->appending(false);
    if (error) {
      if (!m_stopped) fail(ZuMv(error));
      return false;
    }
    if (notify) df->notify(offset, values);
    return true;
  }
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
      if (m_stopped) break;
      if (!appendTime(i, time, notify ? &value : nullptr)) {
	df->m_appending = appending;
	appendError(i, offset);
	return false;
      }
      if (notify) rowValues.push(ZuMv(value));
      continue;
    } else {
      value = f.get(f, row);
    }
    if (m_stopped) break;
    if (ok) {
      // Writer::write holds its own reference across callbacks that can stop this writer.
      const auto &writer = m_writers[i];
      ok = writer.write(writer.ref, value);
    }
    if (!ok) {
      df->m_appending = appending;
      appendError(i, offset);
      return false;
    }
    if (notify) rowValues.push(ZuMv(value));
  }
  df->m_appending = appending;
  if (i != m_binding->m_fields.length()) return false;
  if (notify) df->notify(offset, rowValues);
  return true;
}

// Stage physical values for inserts and string-bearing appends. The label
// candidate must own a getter's temporary before evaluating the next field.
Event DFWriter::prepare(const void *row, Offset offset, Values &values)
{
  const auto &df = m_binding->frame();
  const auto &columns = df.columns();
  const auto external = m_timeFn ? m_timeFn(row) : ZuTime{};
  auto cancelled = [this] { return m_stopped || m_stopRequested || m_failed; };
  unsigned next = 0;
  for (unsigned i = 0, n = columns.length(); i < n && !cancelled(); ++i) {
    const auto &column = columns[i];
    const auto &f = m_binding->field(i);
    ColumnValue value;
    if (column.codec == DataFrame::Codec::Time) {
      auto time = f.field ? f.field->get.get<TC::Time>(row, f.slot) : external;
      int64_t nsec;
      if (!column.series.p<ZmRef<TimeSeries>>()->timeOffset(time, nsec))
	return fieldError(column.field->id, "invalid timestamp offset");
      value = TimeSeries::decimalOffset(nsec);
    } else if (f.field->type->code == TC::UInt128) {
      auto raw = f.field->get.get<TC::UInt128>(row, f.slot);
      if (raw == ZuCmp<uint128_t>::null()) value = ZuCmp<int128_t>::null();
      else if (raw <= uint128_t(ZuCmp<int128_t>::maximum())) value = int128_t(raw);
      else return ZeEXCEPT(Error, "Zdf", ([
	field = FrameString{column.field->id}, offset
      ](auto &s) {
	s << field << ": UInt128 exceeds the integer series range at offset " << offset;
      }));
    } else if (column.codec == DataFrame::Codec::String) {
      auto text = f.field->get.get<TC::String>(row, f.slot);
      if (cancelled()) break;
      auto &label = m_labels[next++].pending;
      const auto &writer = m_writers[i].ref.p<ZmRef<StringSeries::Writer>>();
      if (auto error = writer->prepare(text, label, offset))
	return ZeEXCEPT(Error, "Zdf", ([
	  field = FrameString{column.field->id}, error = ZuMv(error)
	](auto &s) {
	  s << field << ": " << error;
	}));
      value = label.code;
    } else if (m_inserting) {
      value = f.get(f, row);
      if (value.is<ZuDecimal>()) {
	auto decimal = value.p<ZuDecimal>();
	if (*decimal && !ZuDecimal::valid(decimal.value))
	  return fieldError(column.field->id, "decimal out of range");
      }
    }
    values.push(ZuMv(value));
  }
  if (cancelled()) return ZeEXCEPT(Error, "Zdf", "writer closed during row validation");
  if (!df.opened()) return df.reopenError();
  return {};
}

Event DFWriter::commitLabels()
{
  for (auto &label : m_labels) {
    const auto &writer = m_writers[label.index].ref.p<ZmRef<StringSeries::Writer>>();
    if (!writer->commit(label.pending)) {
      auto field = m_binding->frame().columns()[label.index].field;
      return fieldError(field->id, "dictionary insertion failed");
    }
  }
  return {};
}

void DFWriter::clearLabels(Values *values)
{
  // A live callback may append recursively. Give it this invocation's row
  // buffer with stable dictionary views and release the shared staging.
  for (auto &label : m_labels) {
    if (values) (*values)[label.index] = label.pending.text;
    label.pending = {};
  }
}

Event DFWriter::appendRow(const void *row, Offset offset, Values &values)
{
  if (auto error = prepare(row, offset, values)) return error;
  if (auto error = commitLabels()) return error;
  for (unsigned i = 0, n = values.length(); i < n; ++i) {
    if (m_stopped) return ZeEXCEPT(Error, "Zdf", "writer closed during append");
    // Unchecked numeric fields keep their ordinary getter and failure order.
    const auto &f = m_binding->field(i);
    auto &value = values[i];
    if (f.get) {
      value = f.get(f, row);
      if (m_stopped) return ZeEXCEPT(Error, "Zdf", "writer closed during append");
    }
    const auto &writer = m_writers[i];
    if (!writer.write(writer.ref, value)) {
      auto field = m_binding->frame().columns()[i].field;
      return fieldError(field->id, "row append failed");
    }
  }
  return {};
}

bool DFWriter::appendTime(unsigned i, ZuTime time, ColumnValue *value)
{
  if (m_stopped) return false;
  auto &column = m_binding->m_df->columns()[i];
  int64_t offset;
  if (!column.series.p<ZmRef<TimeSeries>>()->timeOffset(time, offset)) return false;
  if (value) *value = TimeSeries::decimalOffset(offset);
  using TimeWriter = Writer<DeltaDecoder<DecimalDecoder>>;
  return m_writers[i].ref.p<ZmRef<TimeWriter>>()->writeTime(offset);
}

void DFWriter::appendError(unsigned i, Offset offset)
{
  const auto &df = *m_binding->m_df;
  fail(ZeEXCEPT(Error, "Zdf", ([
    key = df.key(), field = FrameString{df.columns()[i].field->id}, offset
  ](auto &s) {
    s << key << ": appending " << field << " failed at offset " << offset;
  })));
}

class DFWriter::Insert : public ZmHeap<Insert>, public ZmPolymorph {
friend inline ZuStringT<"Zdf.Frame.Insert"> ZmHeapID(Insert *);

  template <typename T> struct Neighbors { T values[2]; };
  using Adjacent = ZuTuple<Neighbors<ZuDecimal>, Neighbors<double>, Neighbors<int128_t>>;
  enum { Validate, Apply, Catalog, Done };

public:
  Insert(DFWriter *writer, Offset rank, InsertFn fn) :
    m_writer{writer}, m_rank{rank}, m_fn{ZuMv(fn)} { }

  void start(const void *row) {
    m_values.size(frame().columns().length());
    if (auto error = m_writer->prepare(row, m_rank, m_values)) {
      finish(ZuMv(error));
      return;
    }
    auto &df = frame();
    if (df.m_reads)
      df.m_editPending = [self = ZmRef{this}] { self->pump(); };
    else if (df.m_dispatch)
      df.run([self = ZmRef{this}] { self->pump(); });
    else
      pump();
  }

private:
  DataFrame &frame() const { return *m_writer->m_binding->m_df; }
  static bool isNull(const ColumnValue &value) {
    return value.cdispatch([](auto, const auto &v) { return ZuNull(v); });
  }

  void pump() {
    if (m_pumping) return;
    m_pumping = true;
    const auto &columns = frame().columns();
    while (!m_pending && m_phase != Done) {
      if (!frame().opened()) { finish(frame().reopenError()); break; }
      if (m_phase == Validate) {
	if (m_column < columns.length()) {
	  validate(columns[m_column]);
	  continue;
	}
	if (auto error = m_writer->commitLabels()) {
	  finish(ZuMv(error));
	  break;
	}
	m_phase = Apply;
	frame().m_editMutating = true;
	m_column = 0;
      }
      if (m_phase == Apply && m_column < columns.length()) {
	apply(columns[m_column]);
	continue;
      }
      if (!m_starts) { finish(m_rank + 1); break; }
      m_phase = Catalog;
      m_pending = true;
      frame().saveStarts(m_starts, [
	self = ZmRef{this}
      ](bool saved) {
	if (saved) self->finish(self->m_rank + 1);
	else self->fail(ZeEXCEPT(Error, "Zdf", "saving inserted column starts failed"));
      });
    }
    m_pumping = false;
  }

  void validate(const DataFrame::Column &column) {
    const auto &value = m_values[m_column];
    auto inPrefix = m_rank < column.start;
    auto physical = inPrefix ? Offset{0} : m_rank - column.start;
    const auto ordered = (column.field->props | column.field->type->props) & Prop::Index();
    column.series.cdispatch([this, physical, ordered, inPrefix, &column, &value](
      auto, const auto &series
    ) {
      const auto head = series->firstOffset();
      if (physical < head) {
	finish(fieldError(column.field->id, "insertion precedes retained history"));
	return;
      }
      if (inPrefix) {
	if (isNull(value)) { ++m_column; return; }
	if (ordered || column.codec == DataFrame::Codec::Time) {
	  finish(fieldError(column.field->id, "insertion would create a gap in ordered values"));
	  return;
	}
      }
      using Value = typename ZuDecay<decltype(series)>::T::Value;
      if constexpr (ZuIsSame<Value, ZuCSpan>{}) {
	++m_column;
      } else if (!ordered) {
	++m_column;
      } else {
	const bool before = physical > head;
	const bool after = physical < series->count();
	const unsigned length = unsigned(before) + unsigned(after);
	if (!length) { ++m_column; return; }
	auto &neighbors = m_neighbors.template p<Neighbors<Value>>().values;
	m_pending = true;
	series->read(physical - before, {neighbors, length}, [
	  self = ZmRef{this}, before, after, length
	](ReadResult result) {
	  self->m_pending = false;
	  if (result.type()) { self->finish(ZuMv(result.p<1>())); return; }
	  const auto &neighbors = self->m_neighbors.template p<Neighbors<Value>>().values;
	  const auto &value = self->m_values[self->m_column].p<Value>();
	  if (result.p<0>().filled != length ||
	      (before && value < neighbors[0]) || (after && neighbors[before] < value)) {
	    const auto &column = self->frame().columns()[self->m_column];
	    self->finish(fieldError(column.field->id, "insertion violates index order"));
	    return;
	  }
	  ++self->m_column;
	  self->pump();
	});
      }
    });
  }

  void apply(const DataFrame::Column &column) {
    const auto &value = m_values[m_column];
    const bool inPrefix = m_rank < column.start;
    const bool implicit = inPrefix && isNull(value);
    if (inPrefix) {
      if (!m_starts) {
	m_starts.size(frame().columns().length());
	for (const auto &entry : frame().columns()) m_starts.push(entry.start);
      }
      m_starts[m_column] = implicit ? column.start + 1 : m_rank;
    }
    if (implicit) { ++m_column; return; }

    auto writer = m_writer->m_writers[m_column].ref;
    m_pending = true;
    writer.cdispatch([this, &column, &value, inPrefix](auto, const auto &w) {
      using Value = typename ZuDecay<decltype(w)>::T::Value;
      auto physical = inPrefix ? Offset{0} : m_rank - column.start;
      auto gap = inPrefix ? column.start - m_rank : Offset{0};
      using LookupFn = StringSeries::LookupFn;
      auto done = LookupFn{ZmRef{this}, [](Insert *self, LookupResult result) {
	self->m_pending = false;
	if (result.type()) { self->fail(ZuMv(result.p<1>())); return; }
	++self->m_changed;
	++self->m_column;
	self->pump();
      }};
      bool started;
      if constexpr (ZuIsSame<Value, ZuCSpan>{})
	started = w->insertCode(physical, value.p<int128_t>(), ZuMv(done), gap, false);
      else
	started = w->insertAt(physical, value.p<Value>(), ZuMv(done), gap, false);
      if (!started && m_pending)
	fail(fieldError(column.field->id, "insertion was rejected"));
    });
  }

  void fail(Event event) {
    if (m_changed || m_phase == Catalog) frame().editFailed(event);
    finish(ZuMv(event));
  }

  void finish(LookupResult result) {
    m_phase = Done;
    m_writer->clearLabels();
    auto &df = frame();
    bool inserted = !result.type();
    if (inserted && m_starts)
      for (unsigned i = 0; i < m_starts.length(); ++i)
	df.editColumns()[i].start = m_starts[i];
    df.m_editMutating = false;
    df.m_editEnd = MaxOffset;
    if (inserted) {
      df.inserted(m_rank);
      for (auto &column : df.columns())
	column.series.cdispatch([](auto, const auto &series) { series->editNotify(); });
    }
    df.resumeReaders();
    m_writer->m_inserting = false;
    auto fn = ZuMv(m_fn);
    fn(ZuMv(result));
    if (m_writer->m_stopRequested) {
      m_writer->m_stopRequested = false;
      m_writer->stop(ZuMv(m_writer->m_stopFn));
    }
  }

  ZmRef<DFWriter>	m_writer;
  Offset		m_rank;
  InsertFn		m_fn;
  Values		m_values;
  Starts		m_starts;
  Adjacent		m_neighbors;
  unsigned		m_column = 0;
  unsigned		m_changed = 0;
  unsigned		m_phase = Validate;
  bool			m_pending = false;
  bool			m_pumping = false;
};

void DFWriter::insertAt(Offset rank, const ZfVSchema *schema, const void *row, InsertFn fn)
{
  ZmRef<DFWriter> self{this};
  auto &df = *m_binding->m_df;
  ZmAssert(df.invoked());
  if (!df.opened()) { fn(df.reopenError()); return; }
  if (m_stopped || m_inserting || m_stopRequested || m_failed || m_pending ||
      schema != m_binding->m_schema || !row) {
    fn(ZeEXCEPT(Error, "Zdf", "invalid dataframe writer or row schema"));
    return;
  }
  if (df.m_appending || df.m_editEnd != MaxOffset) {
    fn(df.editingError());
    return;
  }
  auto end = df.count();
  // Every physical column, including a materialized prefix, fits in the
  // logical end. Check the block offset limit before registering any label.
  if (rank > end || end >= Blk::OffsetMask) {
    fn(ZeEXCEPT(Error, "Zdf", "dataframe insertion rank out of range"));
    return;
  }
  m_inserting = true;
  df.m_editEnd = end;
  ZmRef<Insert> insert = new Insert{this, rank, ZuMv(fn)};
  insert->start(row);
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
      }, m_batch);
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
    for (unsigned i = 0; i < filled; ++i) {
      if (!m_binding->m_df->opened()) break;
      if (auto error = m_row(next - filled + i, RowView{m_columns, i}); !!error) {
	auto fn = ZuMv(m_done);
	fn(ZuMv(error));
	return;
      }
    }
    if (!m_binding->m_df->opened()) {
      auto fn = ZuMv(m_done);
      fn(m_binding->m_df->reopenError());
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
  Offset first, Offset end, Offset count, DecodeFn row, ReadDoneFn done, bool pinned)
{
  if (!!m_error || !m_writable) {
    done(!!m_error ? m_error : ZeEXCEPT(Error, "Zdf", "row layout is not writable"));
    return;
  }
  if (!pinned)
    if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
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

void RowBinding::scan(Offset first, Offset count, ScanFn row, ReadDoneFn done)
{
  read_(first, MaxOffset, count, [
    self = ZmRef{this}, row = ZuMv(row)
  ](Offset offset, RowView values) {
    auto object = ZfLocal(self->m_schema);
    ZuTime time;
    if (auto error = self->populate(values, object.ptr(), time); !!error) return error;
    return row(offset, time, object.ptr());
  }, ZuMv(done));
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
  if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
  m_df->locate(index, ZuMv(key), [
    self = ZmRef{this}, count, row = ZuMv(row), done = ZuMv(done)
  ](Offset end, LookupResult result) mutable {
    if (result.type()) { done(ZuMv(result.p<1>())); return; }
    const auto first = result.p<0>();
    if (first == end) { done(ReadRange{0, end}); return; }
    self->read_(first, end, count, self->decode(ZuMv(row)), ZuMv(done), true);
  });
}

void RowBinding::readTime(ZuTime time, Offset count, RowFn row, ReadDoneFn done)
{
  if (!valid() || !m_writable) {
    read(0, 0, ZuMv(row), ZuMv(done));
    return;
  }
  if (auto error = m_df->pinRead(done)) { done(ZuMv(error)); return; }
  m_df->locateTime(time, [
    self = ZmRef{this}, count, row = ZuMv(row), done = ZuMv(done)
  ](Offset end, LookupResult result) mutable {
    if (result.type()) { done(ZuMv(result.p<1>())); return; }
    const auto first = result.p<0>();
    if (first == end) { done(ReadRange{0, end}); return; }
    self->read_(first, end, count, self->decode(ZuMv(row)), ZuMv(done), true);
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

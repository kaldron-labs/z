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

DataFrame::DataFrame(Store *store, Shard shard, FrameKey key, FrameString encodedKey) :
  m_store{store}, m_generation{store->m_generation}, m_shard{shard},
  m_key{ZuMv(key)}, m_encodedKey{ZuMv(encodedKey)} { }

DataFrame::~DataFrame()
{
  for (const auto &info : m_series)
    if (info.series.type() < SeriesRef::N)
      info.series.cdispatch([](auto, const auto &series) {
	if (series) series->frameOwner(nullptr);
      });
}

bool DataFrame::opened() const
{
  return !m_failed && m_generation == m_store->m_generation;
}

Event DataFrame::reopenError() const
{
  return ZeEXCEPT(Error, "Zdf", ([key = m_encodedKey](auto &s) {
    s << key << " requires reopening";
  }));
}

void DataFrame::invalidate()
{
  m_failed = true;
  for (auto &info : m_series)
    info.series.cdispatch([](auto, const auto &series) { series->invalidate(); });
}

void DataFrame::saveStarts(Starts starts, SaveStartsFn fn)
{
  auto table = m_store->frameTbl();
  table->find<0>(m_shard, ZuFwdTuple(m_key.ns, m_key.name), [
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
  for (auto &info : m_series)
    info.series.cdispatch([&event](auto, const auto &series) { series->failUsers(event); });
  while (m_readers) {
    ZmRef<FollowCtrl> reader{m_readers};
    reader->fail(event);
  }
}

Offset DataFrame::SeriesInfo::end() const
{
  return series.cdispatch([this](auto, const auto &s) {
    auto n = s->count();
    return n < MaxOffset - start ? start + n : MaxOffset;
  });
}

unsigned DataFrame::SeriesInfo::valueType() const
{
  switch (codec) {
    case Codec::Int: case Codec::IntDelta: case Codec::IntDelta2:
      return SeriesValue::Index<int128_t>{};
    case Codec::Sym: case Codec::Str:
      return SeriesValue::Index<ZuCSpan>{};
    case Codec::Bytes:
      return SeriesValue::Index<ZuBSpan>{};
    case Codec::Float:
      return SeriesValue::Index<double>{};
    default:
      return SeriesValue::Index<ZuDecimal>{};
  }
}

void DataFrame::indexSeries()
{
  m_slots.length(m_factory.fields.length());
  for (auto &index : m_slots) index = NoSeries;
  for (unsigned i = 0; i < m_series.length(); ++i) m_slots[m_series[i].slot] = i;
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

Event DataFrame::describe(const ZfVSchema *schema, SeriesList &list)
{
  if (!schema || !schema->allocFn)
    return ZeEXCEPT(Error, "Zdf", "unfinished dataframe schema");
  bool haveTime = false;
  for (unsigned i = 0; i < schema->fields.length(); ++i) {
    auto field = schema->fields[i];
    if (field->type->code == TC::CString || field->type->code == TC::CStringVec)
      return fieldError(field->id, "unsupported C string field");
    if (!(field->props & Prop::Series())) continue;
    auto props = field->props | field->type->props;
    auto delta = bool(props & Prop::Delta());
    auto delta2 = bool(props & Prop::Delta2());
    if (delta && delta2) return fieldError(field->id, "conflicting delta codecs");
    SeriesInfo info;
    info.field = field;
    info.slot = i;
    switch (field->type->code) {
      case TC::Bool:
      case TC::Int8: case TC::UInt8:
      case TC::Int16: case TC::UInt16:
      case TC::Int32: case TC::UInt32:
      case TC::Int64: case TC::UInt64:
      case TC::Int128: case TC::UInt128:
	info.codec = delta2 ? Codec::IntDelta2 : delta ? Codec::IntDelta : Codec::Int;
	break;
      case TC::Decimal: case TC::Time:
	info.codec = delta2 ? Codec::Delta2 : delta ? Codec::Delta : Codec::Plain;
	break;
      case TC::String:
	if (delta || delta2 || (props & Prop::Index()))
	  return fieldError(field->id, "strings cannot use Index, Delta or Delta2");
	info.codec = field->keys ? Codec::Sym : Codec::Str;
	break;
      case TC::Bytes:
	if (delta || delta2 || (props & Prop::Index()))
	  return fieldError(field->id, "bytes cannot use Index, Delta or Delta2");
	info.codec = Codec::Bytes;
	break;
      case TC::Float:
	if (delta || delta2) return fieldError(field->id, "invalid floating-point codec");
	info.codec = Codec::Float;
	break;
      case TC::DateTime:
	if (delta2) return fieldError(field->id, "invalid time codec");
	info.codec = Codec::Time;
	info.primary = props & Prop::Index();
	if (info.primary && haveTime)
	  return fieldError(field->id, "duplicate primary timestamp");
	haveTime |= info.primary;
	break;
      default:
	return fieldError(field->id, "unsupported series type");
    }
    list.push(ZuMv(info));
  }
  return list ? Event{} : ZeEXCEPT(Error, "Zdf", "empty series list");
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

bool DataFrame::compatible(const SeriesInfo &a, const SeriesInfo &b)
{
  if (a.field->id != b.field->id || a.field->type->code != b.field->type->code ||
      a.field->keys != b.field->keys || a.codec != b.codec || a.primary != b.primary)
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

static bool matches(int source, int destination)
{
  return source == destination ||
    (source >= TC::Int8 && source <= TC::UInt128 &&
     destination >= TC::Int8 && destination <= TC::UInt128);
}

static Event conversionError(
  const DataFrame::SeriesInfo &info, Offset offset, const char *reason)
{
  return ZeEXCEPT(Error, "Zdf", ([
    field = FrameString{info.field->id}, offset, reason
  ](auto &s) {
    s << field << ": " << reason << " at offset " << offset;
  }));
}

static Event instant(
  const DataFrame::SeriesInfo &info, ZuDateTime time, Offset offset, SeriesValue &value)
{
  int64_t nsec;
  if (!info.series.p<ZmRef<TimeSeries>>()->timeOffset(time, nsec))
    return conversionError(info, offset, "invalid timestamp offset");
  value = TimeSeries::decimalOffset(nsec);
  return {};
}

template <unsigned Code, bool Bool>
Event DataFrame::Mapping::get(
  const Field &f, const SeriesInfo &info, const void *tuple,
  Offset row, Offset offset, SeriesValue &value)
{
  auto raw = [](const Field &f, const void *tuple, Offset row) {
    if constexpr (TC::IsVec<Code>{}) {
      using T = TC::Type<TC::Elem<Code>{}>;
      return f.view.p<Column<T>>()[row].get();
    } else {
#ifdef Zdf_TEST
      if (auto test = testState()) ++test->counts.getters;
#endif
      return f.field->get.get<Code>(tuple, f.slot);
    }
  }(f, tuple, row);
  using T = decltype(raw);
  if constexpr (Bool || Code == TC::Bool)
    value = int128_t(bool(raw));
  else if constexpr (ZuIsSame<T, ZuDateTime>{})
    return instant(info, raw, offset, value);
  else if constexpr (ZuIsSame<T, ZuTime>{})
    value = raw.as_decimal();
  else if constexpr (ZuIsSame<T, ZuDecimal>{}) {
    if (*raw && !ZuDecimal::valid(raw.value))
      return conversionError(info, offset, "decimal out of range");
    value = raw;
  } else if constexpr (ZuIsSame<T, double>{} ||
      ZuIsSame<T, ZuCSpan>{} || ZuIsSame<T, ZuBSpan>{})
    value = raw;
  else if (ZuNull(raw))
    value = ZuCmp<int128_t>::null();
  else {
    if constexpr (ZuIsSame<T, uint128_t>{})
      if (raw > uint128_t(ZuCmp<int128_t>::maximum()))
	return conversionError(info, offset, "UInt128 exceeds the integer series range");
    value = int128_t(raw);
  }
  return {};
}

template <unsigned Code> void DataFrame::Mapping::bindField(Field &entry)
{
  if constexpr (Code >= TC::String && Code <= TC::DateTime) {
    if (entry.field->get.get_.null) entry.get = get<Code>;
    entry.set = [](const Field &f, void *o, SeriesValue v, ZuDateTime time) {
      if constexpr (Code == TC::DateTime) {
	f.field->set.set<Code>(o, f.slot, time);
      } else if constexpr (Code == TC::Time) {
	f.field->set.set<Code>(o, f.slot, ZuTime{v.p<ZuDecimal>()});
      } else if constexpr (Code == TC::Bool) {
	auto value = v.p<int128_t>();
	f.field->set.set<Code>(o, f.slot, !ZuNull(value) && value != 0);
      } else if constexpr (Code == TC::String) {
	f.field->set.set<Code>(o, f.slot, v.p<ZuCSpan>());
      } else if constexpr (Code == TC::Bytes) {
	f.field->set.set<Code>(o, f.slot, v.p<ZuBSpan>());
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

DataFrame::Mapping::Mapping(DataFrame *df, ZfVSchema *schema, bool writing, SeriesIndex time) :
  m_df{df}, m_schema{schema}
{
  const bool externalTime = time != NoSeries;
  const bool project = !writing && !externalTime && schema != df->schema();
  const auto &list = df->seriesList();
  DataFrame::SeriesList candidate;
  m_error = DataFrame::describe(schema, candidate);
  if (!!m_error) return;
  if ((externalTime && (time >= list.length() || !list[time].primary)) ||
      (!project && candidate.length() + externalTime != list.length())) {
    m_error = ZeEXCEPT(Error, "Zdf", "incompatible tuple schema");
    return;
  }
  // Positional bindings are distinct by construction.
  auto seen = ZtScratch(BArray, project && candidate.length() > 1 ? list.length() : 0);
  if (project && candidate.length() > 1) {
    seen.length(list.length(), false);
    memset(seen.data(), 0, seen.length());
  }
  for (unsigned i = 0; i < candidate.length(); ++i) {
    auto &c = candidate[i];
    auto index = project ? df->seriesIndex(c.field->id) :
      i + unsigned(time != NoSeries && i >= time);
    if (index >= list.length() || c.field->id != list[index].field->id ||
	!matches(c.field->type->code, list[index].field->type->code)) {
      m_error = fieldError(c.field->id, "incompatible tuple field");
      return;
    }
    if (seen && seen[index]++) {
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
      if (!writing) m_selection.push(time);
    }
    if (writing ? !field.get : !c.field->writable) {
      m_error = fieldError(
	c.field->id, writing ? "missing field getter" : "missing field setter");
      return;
    }
#ifdef Zdf_TEST
    if (auto test = testState(); writing && test) ++test->counts.bindings;
#endif
    m_fields.push(field);
    if (!writing) m_selection.push(index);
  }
  if (time == candidate.length()) {
    m_fields.push(Field{});
    if (!writing) m_selection.push(time);
  }
}

DataFrame::Mapping::Mapping(
  DataFrame *df, const ZfVSchema *schema,
  ZuSpan<const WriteSeries> bindings, WriteLayout &layout)
:
  m_df{df}, m_schema{nullptr}
{
  const auto &list = df->seriesList();
  if (!schema || !schema->allocFn || bindings.length() != list.length()) {
    m_error = ZeEXCEPT(Error, "Zdf", "unfinished schema or incomplete series bindings");
    return;
  }
  m_fields.length(list.length());
  layout.length(list.length());
  for (auto [i, slot] : bindings) {
    if (i >= list.length() || slot >= schema->fields.length()) {
      m_error = ZeEXCEPT(Error, "Zdf", "invalid series binding index");
      return;
    }
    auto &f = m_fields[i];
    if (f.field) {
      m_error = fieldError(list[i].field->id, "duplicate destination binding");
      return;
    }
    f.slot = slot;
    f.field = schema->fields[slot];
    auto source = f.field->type->code;
    auto destination = list[i].field->type->code;
    int element = -1;
    if (source >= TC::StringVec && source <= TC::DateTimeVec && f.field->get.get_.null)
      ZuSwitch::dispatch<TC::N>(source, [&f, &element, destination](auto code) {
	if constexpr (code >= TC::StringVec && code <= TC::DateTimeVec) {
	  constexpr unsigned scalar = TC::Elem<code>{};
	  element = scalar;
	  if (matches(scalar, destination)) f.get = get<code>;
	  if constexpr (code == TC::UInt8Vec)
	    if (destination == TC::Bool) f.get = get<code, true>;
	  f.refresh = [](Field &field, const void *batch) {
	    auto view = field.field->get.get<decltype(code){}>(batch, field.slot);
	    field.view = Column<TC::Type<scalar>>{view};
	    return view.length();
	  };
	}
      });
    if (!f.get) {
      m_error = ZeEXCEPT(Error, "Zdf", ([
	name = FrameString{list[i].field->id}, source, destination
      ](auto &s) {
	s << name << ": cannot bind " << TC::name(source) << " to " << TC::name(destination);
      }));
      return;
    }
    auto &descriptor = layout[i];
    descriptor.sourceSlot = slot;
    descriptor.element = element;
    descriptor.name.copy(f.field->id);
#ifdef Zdf_TEST
    if (auto test = testState()) ++test->counts.bindings;
#endif
  }
}

Event DataFrame::Mapping::refresh(
  const void *batch, Offset first, Offset count, SeriesIndex &failed)
{
  if (!count) return {};
  if (!batch) return ZeEXCEPT(Error, "Zdf", "missing batch");
  for (unsigned i = 0; i < m_fields.length(); ++i) {
    auto &f = m_fields[i];
#ifdef Zdf_TEST
    if (auto test = testState()) ++test->counts.getters;
#endif
    auto length = f.refresh(f, batch);
    if (first > length || count > length - first) {
      failed = i;
      return fieldError(f.field->id, "column does not cover submitted range");
    }
  }
  return {};
}

void DataFrame::Mapping::release()
{
  for (auto &f : m_fields) f.view.null();
}

bool DataFrame::write(ZfVSchema *schema, ReadyFn ready, ErrorFn error)
{
  return write(schema, NoSeries, {}, ZuMv(ready), ZuMv(error));
}

bool DataFrame::write(
  ZfVSchema *schema, SeriesIndex time, TimeFn provider, ReadyFn ready, ErrorFn error)
{
  ZmAssert(invoked());
  if (!opened()) { error(reopenError()); return true; }
  if (m_writing) return false;
  if (needsRepair()) { error(ZeEXCEPT(Error, "Zdf", "dataframe requires repair")); return true; }
  if (bool(provider) != (time != NoSeries)) {
    error(ZeEXCEPT(Error, "Zdf", "invalid external timestamp provider"));
    return true;
  }
  Mapping map{this, schema, true, time};
  if (map.m_error) { error(ZuMv(map.m_error)); return true; }
  const auto offset = count();
  for (const auto &info : seriesList()) {
    const auto end = info.end();
    if (end != offset || end == MaxOffset) {
      error(ZeEXCEPT(Error, "Zdf", ([
	key = m_encodedKey, field = FrameString{info.field->id}, offset, end
      ](auto &s) {
	s << key << ": " << field << " ends at " << end << ", expected " << offset;
      })));
      return true;
    }
  }
  ZmRef<DFWriter> writer = new DFWriter{ZuMv(map), ZuMv(provider), ZuMv(ready), ZuMv(error)};
  return writer->start();
}

bool DataFrame::write(
  const ZfVSchema *schema, ZuSpan<const WriteSeries> bindings, ReadyFn ready, ErrorFn error)
{
  return acquire(schema, bindings, nullptr, ZuMv(ready), ZuMv(error));
}

bool DataFrame::recover(
  const ZfVSchema *schema, ZuSpan<const WriteSeries> bindings,
  const DFWriteContext &saved, ReadyFn ready, ErrorFn error)
{
  return acquire(schema, bindings, &saved, ZuMv(ready), ZuMv(error));
}

bool DataFrame::acquire(
  const ZfVSchema *schema, ZuSpan<const WriteSeries> bindings,
  const DFWriteContext *saved, ReadyFn ready, ErrorFn error)
{
  ZmAssert(invoked());
  if (m_writing || !error || !ready) return false;
  if (!opened()) { error(reopenError()); return true; }
  WriteLayout layout;
  Mapping map{this, schema, bindings, layout};
  if (map.m_error) { error(ZuMv(map.m_error)); return true; }
  if (saved) {
    auto matches = [this, saved, &layout] {
      if (!saved->retryable || !saved->error.type() ||
	  saved->outRows >= saved->inRows || saved->retryOffset == MaxOffset ||
	  saved->key.ns != m_key.ns || saved->key.name != m_key.name ||
	  saved->version != m_version || saved->layout.length() != layout.length())
	return false;
      for (unsigned i = 0; i < layout.length(); ++i) {
	const auto &a = layout[i], &b = saved->layout[i];
	if (a.sourceSlot != b.sourceSlot || a.element != b.element || a.name != b.name)
	  return false;
      }
      return true;
    };
    if (!matches()) {
      error(ZeEXCEPT(Error, "Zdf", "invalid dataframe recovery context"));
      return true;
    }
  }
  ZmRef<DFWriter> writer = new DFWriter{ZuMv(map), {}, ZuMv(ready), ZuMv(error)};
  auto &ctx = writer->m_context;
  ctx.layout = ZuMv(layout);
  ctx.key = key();
  ctx.version = version();
  if (saved) {
    writer->m_recover = true;
    ctx.preRows = saved->preRows;
    ctx.rank = saved->rank;
    ctx.partial = saved->partial;
    ctx.retryable = true;
  }
  if (!writer->valid()) {
    writer->fail(ZeEXCEPT(Error, "Zdf", "unaligned dataframe or invalid recovery rank"));
    return true;
  }
  return writer->start();
}

bool DFWriter::valid() const
{
  const auto &df = m_map.frame();
  if (!df.opened()) return false;
  const bool positioned = m_context.rank != MaxOffset;
  if (!positioned && (m_context.partial || df.m_repair)) return false;
  auto n = positioned ? m_context.preRows : MaxOffset;
  if (positioned && (n >= MaxOffset - 1 || m_context.rank > n)) return false;
  for (const auto &info : df.seriesList()) {
    if (info.series.type() >= DataFrame::SeriesRef::N ||
	!info.series.cdispatch([](auto, const auto &s) { return s && s->opened(); }))
      return false;
    auto end = info.end();
    if (end == MaxOffset) return false;
    if (n == MaxOffset) n = end;
    if (end != n && !(positioned && end == n + 1)) return false;
  }
  return true;
}

bool DFWriter::skip(SeriesIndex i) const
{
  return m_resume && m_writers[i].completed;
}

DFWriter::DFWriter(
  DataFrame::Mapping map, DataFrame::TimeFn timeFn,
  DataFrame::ReadyFn ready, ErrorFn error) :
  m_map{ZuMv(map)}, m_timeFn{ZuMv(timeFn)}, m_ready{ZuMv(ready)}, m_error{ZuMv(error)} { }

bool DFWriter::start()
{
  const auto &list = m_map.m_df->seriesList();
  m_direct.length(0);
  m_labels.length(0);
  for (unsigned j = 0; j < list.length(); ++j) {
    const auto &info = list[j];
    if (m_context.layout && info.primary) m_time = j;
    auto claimed = info.series.cdispatch([this, j](auto, const auto &s) {
      ErrorFn error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
      auto w = s->claimWriter(ZuMv(error));
      if (!w) return false;
      using Ref = decltype(w);
      using Value = typename Ref::T::Value;
      if constexpr (ZuIsSame<typename Ref::T, SymSeries::Writer>{})
	m_labels.push(Label{{}, j});
      else if constexpr (Ref::T::Direct) {
	m_direct.push(DirectField{j, [](
	  const WriterRef &writer, DirectSlot &slot) -> SeriesValue
	{
	  return writer.p<Ref>()->written(slot);
	}});
      }
      m_writers.push(BoundWriter{WriterRef{ZuMv(w)},
	[](const WriterRef &writer, const SeriesValue &value) {
	  if constexpr (ZuIsSame<typename Ref::T, SymSeries::Writer>{})
	    return writer.p<Ref>()->writeCode(value.p<int128_t>());
	  else
	    return writer.p<Ref>()->write(value.p<Value>());
	}});
      return true;
    });
    if (!claimed) {
      if (!m_attempt) stop();
      return false;
    }
  }
  if (m_direct) m_staging.length(m_direct.length());
  if (m_context.layout) m_values.size(list.length());
  m_pending = m_writers.length();
  for (unsigned j = 0; j < list.length() && !m_stopped && !m_failed; ++j) {
    const auto &info = list[j];
    info.series.cdispatch([this, j](auto, const auto &s) {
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
  if (m_failed || m_stopped || --m_pending) return;
  auto &df = *m_map.m_df;
  if (m_time == NoSeries || ((m_recover || m_resume) && m_context.rank != MaxOffset)) {
    acquired();
    return;
  }
  auto series = df.series<TimeSeries>(m_time);
  m_tail = {};
  auto n = series->count();
  if (!n) { acquired(); return; }
  m_waiting = true;
  series->read(n - 1, {&m_tail, 1}, [self = ZmRef{this}](ReadResult result) {
    self->m_waiting = false;
    if (result.type()) self->fail(self->m_time, ZuMv(result.p<Event>()));
    else if (result.p<ReadRange>().filled != 1)
      self->fail(self->m_time, ZeEXCEPT(Error, "Zdf", "unable to read frame tail"));
    else self->acquired();
  });
}

void DFWriter::acquired()
{
  if (m_attempt) pump();
  else {
    auto fn = ZuMv(m_ready);
    fn(this);
  }
}

void DFWriter::stop(StopFn done)
{
  ZmRef<DFWriter> self{this};
  if (m_stopped) { done(); return; }
  if (done) {
    if (!m_stopFn) m_stopFn = ZuMv(done);
    else m_stopFn = [first = ZuMv(m_stopFn), next = ZuMv(done)] {
      first();
      next();
    };
  }
  m_stopRequested = true;
  if (!m_attempt && !m_inserting && !m_notifying && !m_map.frame().m_writing)
    drain();
}

void DFWriter::drain()
{
  if (m_draining || m_stopped) return;
  ZmRef<DFWriter> self{this};
  m_draining = true;
  m_pending = 0;
  m_ready = {};
  auto writers = ZuMv(m_writers);
  m_writers.null(); // moving a ZtArray leaves a shadow in the source
  m_pendingStop = writers.length();
  if (!m_pendingStop) { drained(); return; }
  for (auto &writer : writers)
    writer.ref.cdispatch([self](auto, const auto &w) {
      w->stop([self] {
	if (!--self->m_pendingStop) self->drained();
      });
    });
}

void DFWriter::drained()
{
#ifdef Zdf_TEST
  if (auto test = testState(); test && test->failStop && !m_attempt && !m_failed) {
    test->failStop = false;
    fail(NoSeries, ZeEXCEPT(Error, "Zdf", "injected stop failure"));
  }
#endif
  if (!m_drainFailed) m_completed = m_accepted;
  if (m_attempt) {
    // A retry can fail coverage before pump() takes control. Break a chain
    // of inline failures while m_attempt still retains the writer.
    m_map.frame().run({this, [](DFWriter *writer) {
      writer->m_draining = false;
      auto &ctx = writer->m_context;
      ctx.retryable = !writer->m_drainFailed && ctx.outRows < ctx.inRows && writer->valid();
      writer->complete();
    }});
  } else {
    m_draining = false;
    close();
  }
}

void DFWriter::close()
{
  m_stopped = true;
  m_error = {};
  auto fn = ZuMv(m_stopFn);
  fn();
}

void DFWriter::complete()
{
  auto self = ZuMv(m_attempt);
  auto fn = ZuMv(m_done);
  m_map.release();
  m_values.length(0);
  clearLabels();
  fn(m_context);
  if (m_stopRequested && !m_stopped && !m_attempt) drain();
}

void DFWriter::fail(Event event)
{
  if (m_stopped) return;
  if (m_failed) {
    if (m_attempt && !m_pumping && !m_waiting && !m_inserting) drain();
    return;
  }
  ZmRef<DFWriter> self{this};
  m_failed = true;
  m_context.error = event;
  m_context.series = m_seriesIndex;
  if (m_attempt && m_context.outRows < m_context.inRows)
    m_context.retryOffset = m_source;
  else m_stopRequested = true;
  auto fn = m_error;
  m_notifying = true;
  fn(ZuMv(event));
  m_notifying = false;
  if (!m_pumping && !m_waiting && !m_inserting && !m_map.frame().m_writing)
    drain();
}

void DFWriter::fail(SeriesIndex index, Event event)
{
  m_drainFailed = true;
  m_seriesIndex = index;
  fail(ZuMv(event));
}

bool DFWriter::write(const ZfVSchema *schema, const void *tuple)
{
  if (m_context.layout || m_stopped || m_inserting || m_stopRequested || m_failed)
    return false;
  ZmRef<DFWriter> self{this};
  if (schema != m_map.m_schema || !tuple) {
    fail(ZeEXCEPT(Error, "Zdf", "tuple schema does not match writer schema"));
    return false;
  }
  auto &df = *m_map.m_df;
  ZmAssert(df.invoked());
  if (!df.opened()) { fail(df.reopenError()); return false; }
  if (df.m_writing) return false;
  const auto offset = df.count();
  df.m_writing = true;
  auto values = ZtScratch(Values, m_writers.length());
  if (m_direct && !m_staging) m_staging.length(m_direct.length());
  if (auto error = prepare(tuple, offset, values, m_staging)) {
    clearLabels();
    df.m_writing = false;
    if (m_stopRequested || m_failed) drain();
    else fail(ZuMv(error));
    return false;
  }
  return append(offset, values);
}

bool DFWriter::append(Offset offset, Values &values)
{
  auto &df = *m_map.m_df;
  df.m_writing = true;
  const bool signal = !skip(values.length() - 1);
  auto error = appendTuple(offset, values);
  if (m_resume && !error && !m_failed)
    for (const auto &entry : df.seriesList())
      if (entry.end() != offset + 1) {
	error = fieldError(entry.field->id, "incomplete append repair");
	break;
      }
  const bool notify = !error && !m_failed && signal && df.following();
  auto data = ZtScratch(DirectSlots, notify && m_direct ? m_writers.length() : 0);
  if (notify && m_direct) bindDirect(values, data, offset);
  clearLabels(notify ? &values : nullptr);
  df.m_writing = false;
  if (error || m_failed) {
    if (!m_failed) fail(ZuMv(error));
    else if (!m_attempt) drain();
    return false;
  }
  const bool refresh = m_time != NoSeries && skip(m_time);
  if (m_time != NoSeries && !refresh) m_tail = values[m_time].p<ZuDecimal>();
  if (m_resume) df.m_repair = false;
  accept(false);
  if (notify) {
    // A nested append may need the same staging buffers.
    auto staging = ZuMv(m_staging);
    m_staging.null();
    const bool outer = m_notifying;
    m_notifying = true;
    df.notify(offset, values, data);
    m_notifying = outer;
    m_staging = ZuMv(staging);
  }
  if (refresh) {
    m_pending = 1;
    ready();
  }
  if (m_stopRequested && !m_attempt && !m_notifying) drain();
  return true;
}

Event DFWriter::prepare(
  const void *tuple, Offset offset, Values &values, DirectInputs &direct, Offset row)
{
  const auto &df = m_map.frame();
  const auto &list = df.seriesList();
  const auto external = m_timeFn ? m_timeFn(tuple) : ZuDateTime{};
  auto cancelled = [this] {
    return m_stopped || (m_stopRequested && !m_attempt) || m_failed;
  };
  unsigned next = 0, nextDirect = 0;
  for (unsigned i = 0, n = list.length(); i < n && !cancelled(); ++i) {
    const auto &info = list[i];
    const auto &f = m_map.field(i);
    SeriesValue value;
    m_seriesIndex = i;
    const bool completed = skip(i);
    if (completed && (m_context.rank < m_context.preRows || !df.following())) {
      if (info.codec == DataFrame::Codec::Sym) ++next;
      if (info.codec == DataFrame::Codec::Str || info.codec == DataFrame::Codec::Bytes)
	++nextDirect;
      values.push(ZuMv(value));
      continue;
    }
    auto error = f.get ? f.get(f, info, tuple, row, offset, value) :
      instant(info, external, offset, value);
    if (cancelled()) break;
    if (error) return error;
    if (info.codec == DataFrame::Codec::Sym) {
      auto &label = m_labels[next++].pending;
      if (completed) {
	values.push(ZuMv(value));
	continue;
      }
      auto text = value.p<ZuCSpan>();
      const auto &writer = m_writers[i].ref.p<ZmRef<SymSeries::Writer>>();
      if (auto error = writer->prepare(text, label, offset))
	return ZeEXCEPT(Error, "Zdf", ([
	  field = FrameString{info.field->id}, error = ZuMv(error)
	](auto &s) {
	  s << field << ": " << error;
	}));
      value = label.code;
    } else if (info.codec == DataFrame::Codec::Str || info.codec == DataFrame::Codec::Bytes) {
      const bool text = info.codec == DataFrame::Codec::Str;
      ZuBSpan bytes;
      if (text) {
	auto span = value.p<ZuCSpan>();
	bytes = {reinterpret_cast<const uint8_t *>(span.data()), span.length()};
      } else {
	bytes = value.p<ZuBSpan>();
      }
      if (bytes.length() > DirectMaxLength)
	return ZeEXCEPT(Error, "Zdf", ([
	  field = FrameString{info.field->id}, offset
	](auto &s) {
	  s << field << ": direct value exceeds " << unsigned(DirectMaxLength)
	    << " bytes at offset " << ZuBoxed(offset);
	}));
      auto &copy = direct[nextDirect++];
      if (bytes) {
#ifdef Zdf_TEST
	if (auto test = testState()) {
	  ++test->counts.stageCopies;
	  test->counts.stageBytes += bytes.length();
	  if (bytes.length() > copy.size()) ++test->counts.stageGrowth;
	}
#endif
	memcpy(copy.ensure(bytes.length()), bytes.data(), bytes.length());
      }
      copy.length(bytes.length(), false);
      if (text) value = ZuCSpan{reinterpret_cast<const char *>(copy.data()), copy.length()};
      else value = ZuBSpan{copy};
    }
    values.push(ZuMv(value));
  }
  if (cancelled()) return ZeEXCEPT(Error, "Zdf", "writer closed during tuple validation");
  m_seriesIndex = NoSeries;
  if (!df.opened()) return df.reopenError();
  return {};
}

Event DFWriter::commitLabels()
{
  for (auto &label : m_labels) {
    if (skip(label.index)) continue;
    m_seriesIndex = label.index;
    const auto &writer = m_writers[label.index].ref.p<ZmRef<SymSeries::Writer>>();
    if (!writer->commit(label.pending)) {
      auto field = m_map.frame().seriesList()[label.index].field;
      return fieldError(field->id, "dictionary insertion failed");
    }
  }
  return {};
}

void DFWriter::clearLabels(Values *values)
{
  // A live callback may append recursively. Give it this invocation's tuple
  // buffer with stable dictionary views and release the shared staging.
  for (auto &label : m_labels) {
    if (values && !skip(label.index)) (*values)[label.index] = label.pending.text;
    label.pending = {};
  }
}

Event DFWriter::appendTuple(Offset offset, const Values &values)
{
  if (auto error = commitLabels()) return error;
  for (unsigned i = 0, n = values.length(); i < n; ++i) {
    if (skip(i)) continue;
    if (auto error = dispatch(i)) return error;
    if (m_failed) return m_context.error.p<Event>();
    const auto &writer = m_writers[i];
    if (!writer.write(writer.ref, values[i])) {
      const auto field = m_map.frame().seriesList()[i].field;
      return ZeEXCEPT(Error, "Zdf", ([id = FrameString{field->id}, offset](auto &s) {
	s << id << ": tuple append failed at offset " << offset;
      }));
    }
    m_context.partial = true;
  }
  if (m_failed) return m_context.error.p<Event>();
  return {};
}

void DFWriter::bindDirect(Values &values, DirectSlots &data, Offset offset)
{
  const auto &list = m_map.frame().seriesList();
  data.length(values.length());
  for (const auto &field : m_direct) {
    auto i = field.index;
    if (offset >= list[i].start && !skip(i))
      field.bind(m_writers[i].ref, data[i]);
  }
}

class DFWriter::Insert : public ZmHeap<Insert>, public ZmPolymorph {
friend inline ZuStringT<"Zdf.Frame.Insert"> ZmHeapID(Insert *);

  template <typename T> struct Neighbors { T values[2]; };
  using Adjacent = ZuTuple<Neighbors<ZuDecimal>, Neighbors<double>, Neighbors<int128_t>>;
  enum { Validate, Apply, Catalog, Done };

public:
  Insert(DFWriter *writer, Offset rank, bool append, InsertFn fn) :
    m_writer{writer}, m_rank{rank}, m_fn{ZuMv(fn)}, m_append{append} { }

  void start(Values values) {
    m_values = ZuMv(values);
    pump();
  }

  void start(const void *tuple) {
    m_values.size(frame().seriesList().length());
    m_direct.length(m_writer->m_direct.length());
    if (auto error = m_writer->prepare(tuple, m_rank, m_values, m_direct)) {
      finish(ZuMv(error));
      return;
    }
    pump();
  }

private:
  DataFrame &frame() const { return *m_writer->m_map.m_df; }
  static bool isNull(const SeriesValue &value) {
    return value.cdispatch([](auto, const auto &v) { return ZuNull(v); });
  }

  void pump() {
    if (m_pumping) return;
    m_pumping = true;
    const auto &list = frame().seriesList();
    while (!m_pending && m_phase != Done) {
      if (!frame().opened()) { finish(frame().reopenError()); break; }
      if (m_index < list.length()) {
	if (m_writer->skip(m_index)) { ++m_index; continue; }
	m_writer->m_seriesIndex = m_index;
      }
      if (m_phase == Validate) {
	if (m_index < list.length()) {
	  validate(list[m_index]);
	  continue;
	}
	if (auto error = m_writer->commitLabels()) {
	  finish(ZuMv(error));
	  break;
	}
	m_phase = Apply;
	frame().m_writing = true;
	frame().m_editing = !m_append;
	m_index = 0;
	continue;
      }
      if (m_phase == Apply && m_index < list.length()) {
	apply(list[m_index]);
	continue;
      }
      finish(m_rank + 1);
    }
    m_pumping = false;
  }

  void validate(const DataFrame::SeriesInfo &info) {
    const auto &value = m_values[m_index];
    auto inPrefix = m_rank < info.start;
    auto physical = inPrefix ? Offset{0} : m_rank - info.start;
    const auto ordered = (info.field->props | info.field->type->props) & Prop::Index();
    info.series.cdispatch([this, physical, ordered, inPrefix, &info, &value](
      auto, const auto &series
    ) {
      const auto head = series->firstOffset();
      if (physical < head) {
	finish(fieldError(info.field->id, "insertion precedes retained history"));
	return;
      }
      if (inPrefix) {
	if (isNull(value)) { ++m_index; return; }
	if (ordered || info.codec == DataFrame::Codec::Time) {
	  finish(fieldError(info.field->id, "insertion would create a gap in ordered values"));
	  return;
	}
      }
      using Value = typename ZuDecay<decltype(series)>::T::Value;
      if constexpr (ZuIsSame<Value, ZuCSpan>{} || ZuIsSame<Value, ZuBSpan>{}) {
	++m_index;
      } else if (!ordered) {
	++m_index;
      } else {
	const bool before = physical > head;
	const bool after = physical < series->count();
	const unsigned length = unsigned(before) + unsigned(after);
	if (!length) { ++m_index; return; }
	auto &neighbors = m_neighbors.template p<Neighbors<Value>>().values;
	m_pending = true;
	series->read(physical - before, {neighbors, length}, [
	  self = ZmRef{this}, before, after, length
	](ReadResult result) {
	  self->m_pending = false;
	  if (result.type()) { self->finish(ZuMv(result.p<1>())); return; }
	  const auto &neighbors = self->m_neighbors.template p<Neighbors<Value>>().values;
	  const auto &value = self->m_values[self->m_index].p<Value>();
	  if (result.p<0>().filled != length ||
	      (before && value < neighbors[0]) || (after && neighbors[before] < value)) {
	    const auto &info = self->frame().seriesList()[self->m_index];
	    self->finish(fieldError(info.field->id, "insertion violates index order"));
	    return;
	  }
	  ++self->m_index;
	  self->pump();
	});
      }
    });
  }

  void apply(const DataFrame::SeriesInfo &info) {
    const auto &value = m_values[m_index];
    const bool inPrefix = m_rank < info.start;
    const bool implicit = inPrefix && isNull(value);
    if (auto error = m_writer->dispatch(m_index)) { fail(ZuMv(error)); return; }
    if (implicit) {
      ++frame().editSeries()[m_index++].start;
      m_startsChanged = m_writer->m_context.partial = true;
      return;
    }

    auto writer = m_writer->m_writers[m_index].ref;
    m_pending = true;
    writer.cdispatch([this, &info, &value, inPrefix](auto, const auto &w) {
      using W = typename ZuDecay<decltype(w)>::T;
      using Value = typename W::Value;
      auto physical = inPrefix ? Offset{0} : m_rank - info.start;
      auto gap = inPrefix ? info.start - m_rank : Offset{0};
      using LocateFn = SymSeries::LocateFn;
      auto done = LocateFn{ZmRef{this}, [](Insert *self, LocateResult result) {
	self->m_pending = false;
	if (result.type()) { self->fail(ZuMv(result.p<1>())); return; }
	auto &entry = self->frame().editSeries()[self->m_index];
	if (self->m_rank < entry.start) {
	  entry.start = self->m_rank;
	  self->m_startsChanged = true;
	}
	self->m_writer->m_context.partial = true;
	++self->m_index;
	self->pump();
      }};
      bool started;
      if constexpr (ZuIsSame<W, SymSeries::Writer>{})
	started = w->insertCode(physical, value.p<int128_t>(), ZuMv(done), gap);
      else
	started = w->insertAt_(physical, value.p<Value>(), ZuMv(done), gap);
      if (!started && m_pending)
	fail(fieldError(info.field->id, "insertion was rejected"));
    });
  }

  void fail(Event event) {
    m_pending = false;
    if (m_index < frame().seriesList().length()) m_writer->m_seriesIndex = m_index;
    finish(ZuMv(event));
  }

  void finish(LocateResult result) {
    auto &df = frame();
    if (m_startsChanged && m_phase != Catalog) {
      m_phase = Catalog;
      m_pending = true;
      Starts starts;
      starts.size(df.seriesList().length());
      for (const auto &entry : df.seriesList()) starts.push(entry.start);
      df.saveStarts(ZuMv(starts), [
	self = ZmRef{this}, result = ZuMv(result)
      ](bool saved) mutable {
	if (!saved) {
	  if (!result.type())
	    result = ZeEXCEPT(Error, "Zdf", "saving inserted series starts failed");
	  self->frame().editFailed(result.p<Event>());
	}
	self->finish(ZuMv(result));
      });
      return;
    }
    m_phase = Done;
    auto &w = *m_writer;
    if (w.m_resume && !result.type() && !w.m_failed)
      for (const auto &entry : df.seriesList())
	if (entry.end() != w.m_context.preRows + 1) {
	  result = fieldError(entry.field->id, "incomplete insertion repair");
	  break;
	}
    const bool success = !result.type() && !w.m_failed;
    const bool notify = m_append && success && df.following() && !w.skip(m_values.length() - 1);
    w.clearLabels(notify ? &m_values : nullptr);
    auto data = ZtScratch(DirectSlots, notify && w.m_direct ? m_values.length() : 0);
    if (notify && w.m_direct) w.bindDirect(m_values, data, m_rank);
    if (!success && w.m_context.partial && !m_append) df.m_repair = true;
    const bool refresh = w.m_resume && w.m_time != NoSeries;
    if (success) {
      if (m_append && w.m_time != NoSeries && !w.skip(w.m_time))
	w.m_tail = m_values[w.m_time].p<ZuDecimal>();
      w.accept(!m_append);
      df.m_repair = false;
    }
    df.m_writing = false;
    w.m_inserting = false;
    if (df.m_editing) {
      df.m_editing = false;
      df.edited(success);
    }
    if (notify) {
      w.m_notifying = true;
      df.notify(m_rank, m_values, data);
      w.m_notifying = false;
    }
    if (w.m_attempt) w.m_values = ZuMv(m_values);
    else if (!success && w.m_context.partial && !w.m_failed)
      w.fail(result.p<Event>());
    auto fn = ZuMv(m_fn);
    if (refresh && success) {
      w.m_waiting = false;
      w.m_pending = 1;
      w.ready();
    } else fn(ZuMv(result));
    if (w.m_stopRequested && !w.m_attempt && !w.m_inserting) w.drain();
  }

  ZmRef<DFWriter>	m_writer;
  Offset		m_rank;
  InsertFn		m_fn;
  Values		m_values;
  DirectInputs		m_direct;
  Adjacent		m_neighbors;
  unsigned		m_index = 0;
  bool			m_startsChanged = false;
  unsigned		m_phase = Validate;
  bool			m_append;
  bool			m_pending = false;
  bool			m_pumping = false;
};

void DFWriter::insertAt(Offset rank, const ZfVSchema *schema, const void *tuple, InsertFn fn)
{
  ZmRef<DFWriter> self{this};
  auto &df = *m_map.m_df;
  ZmAssert(df.invoked());
  if (!df.opened()) { fn(df.reopenError()); return; }
  if (m_context.layout || m_stopped || m_inserting || m_stopRequested || m_failed ||
      m_pending || df.m_writing ||
      schema != m_map.m_schema || !tuple) {
    fn(ZeEXCEPT(Error, "Zdf", "invalid dataframe writer or tuple schema"));
    return;
  }
  auto end = df.count();
  // Every physical series, including a materialized prefix, fits in the
  // logical end. Check the block offset limit before registering any label.
  if (rank > end || end >= Blk::OffsetMask) {
    fn(ZeEXCEPT(Error, "Zdf", "dataframe insertion rank out of range"));
    return;
  }
  clearPosition();
  m_inserting = true;
  ZmRef<Insert> insert = new Insert{this, rank, rank == end, ZuMv(fn)};
  insert->start(tuple);
}

bool DFWriter::submit(const void *batch, Offset first, Offset count, DoneFn done)
{
  return attempt(batch, first, count, ZuMv(done), false, MaxOffset);
}

bool DFWriter::insertAt(Offset rank, const void *batch, Offset row, DoneFn done)
{
  if (rank == MaxOffset) return false;
  return attempt(batch, row, 1, ZuMv(done), false, rank);
}

bool DFWriter::retry(const void *batch, Offset first, Offset count, DoneFn done)
{
  return attempt(batch, first, count, ZuMv(done), true, MaxOffset);
}

bool DFWriter::attempt(
  const void *batch, Offset first, Offset count, DoneFn done, bool resume, Offset rank)
{
  ZmAssert(m_map.frame().invoked());
  if (!done || !m_context.layout || m_attempt || m_stopRequested || m_stopped ||
      m_pending || m_draining || resume != m_context.retryable || (!resume && m_failed))
    return false;
  if (resume && (!count || !valid() ||
      (!m_recover && count != m_context.inRows - m_context.outRows))) return false;
  ZmRef<DFWriter> self{this};
  m_attempt = self;
  m_done = ZuMv(done);
  m_row = first;
  m_resume = resume;
  m_failed = false;
  m_seriesIndex = NoSeries;
  m_context.retryable = false;
  m_context.series = NoSeries;
  if (!resume || m_recover) {
    static_cast<DFIOContext &>(m_context) = {};
    m_context.inRows = count;
    m_source = first;
    // The saved rank may belong to an explicit end insertion that
    // failed ordered-neighbor validation. Recheck the missing fields.
    m_explicit = (resume ? m_context.rank : rank) != MaxOffset;
    if (!resume) {
      clearPosition();
      m_context.rank = rank;
      if (m_explicit) m_context.preRows = m_map.frame().count();
    }
  } else {
    m_context.error = {};
    m_source = m_context.retryOffset;
  }
  if (auto error = m_map.refresh(batch, first, count, m_seriesIndex)) {
    m_recover = false;
    fail(ZuMv(error));
    return true;
  }
  if (resume && !m_recover) {
    if (!start()) fail(ZeEXCEPT(Error, "Zdf", "component writer unavailable for retry"));
    return true;
  }
  m_recover = false;
  pump();
  return true;
}

void DFWriter::clearPosition()
{
  m_context.retryOffset = m_context.rank = m_context.preRows = MaxOffset;
  m_context.partial = false;
  m_context.series = NoSeries;
  m_seriesIndex = NoSeries;
  m_dispatched = false;
}

void DFWriter::accept(bool inserted)
{
  ++m_accepted;
  if (inserted) m_completed = m_accepted;
  if (m_attempt) {
    ++m_context.outRows;
    ++m_row;
    ++m_source;
  }
  clearPosition();
  m_explicit = false;
  m_resume = false;
}

Event DFWriter::dispatch(SeriesIndex i)
{
  m_seriesIndex = i;
  if (!m_dispatched) {
    ++m_submitted;
    m_dispatched = true;
  }
#ifdef Zdf_TEST
  if (auto test = testState(); test && test->failWrite == i) {
    if (test->skipWrites) { --test->skipWrites; return {}; }
    test->failWrite = NoSeries;
    return fieldError(m_map.frame().seriesList()[i].field->id, "injected write failure");
  }
#endif
  return {};
}

void DFWriter::pump()
{
  if (m_pumping) return;
  ZmRef<DFWriter> self{this};
  m_pumping = true;
  // A completion can submit its next batch inline. Keep draining that
  // batch in this loop, under the same turn limit and without recursion.
  unsigned left = 32;
  while (m_attempt && !m_waiting && !m_failed && !m_pending) {
    if (m_context.outRows == m_context.inRows) {
      if (!m_context.inRows && left) --left;
      complete();
      if (!left) break;
    } else if (left) {
      --left;
      position();
    } else break;
  }
  m_pumping = false;
  if (!m_attempt || m_waiting || m_pending) return;
  if (m_failed) { drain(); return; }
  m_waiting = true;
  m_map.frame().run({this, [](DFWriter *writer) {
    writer->m_waiting = false;
    writer->pump();
  }});
}

void DFWriter::position()
{
  auto &df = *m_map.m_df;
  if (!df.opened()) { fail(df.reopenError()); return; }
  auto &ctx = m_context;
  if (ctx.rank == MaxOffset) ctx.preRows = df.count();
  if (ctx.preRows >= Blk::OffsetMask || (ctx.rank != MaxOffset && ctx.rank > ctx.preRows)) {
    fail(ZeEXCEPT(Error, "Zdf", "dataframe insertion rank out of range"));
    return;
  }
  if (m_resume && ctx.rank != MaxOffset) {
    bool all = true;
    for (unsigned i = 0; i < m_writers.length(); ++i) {
      auto &w = m_writers[i];
      w.completed = df.seriesList()[i].end() == ctx.preRows + 1;
      all &= w.completed;
    }
    if (all) {
      if (!m_dispatched) ++m_submitted;
      accept(ctx.rank < ctx.preRows);
      if (df.m_repair) {
	df.m_repair = false;
	df.edited(true);
      }
      m_pending = 1;
      ready();
      return;
    }
  }
  m_values.length(0);
  if (auto error = prepare(nullptr, ctx.preRows, m_values, m_staging, m_row)) {
    fail(ZuMv(error));
    return;
  }
  if (ctx.rank == MaxOffset) {
    if (m_time != NoSeries && *m_tail && m_values[m_time].p<ZuDecimal>() < m_tail) {
      m_waiting = true;
      df.locate(m_time, m_values[m_time], {this, [](
	DFWriter *writer, Offset end, LocateResult result)
      {
	writer->m_waiting = false;
	if (result.type() || end != writer->m_context.preRows) {
	  writer->m_seriesIndex = writer->m_time;
	  writer->fail(result.type() ? ZuMv(result.p<Event>()) :
	    ZeEXCEPT(Error, "Zdf", "changed frame during lookup"));
	  return;
	}
	writer->m_context.rank = result.p<Offset>();
	writer->insert();
      }});
      return;
    }
    ctx.rank = ctx.preRows;
  }
  if (ctx.rank < ctx.preRows || m_explicit) insert();
  else append(ctx.rank, m_values);
}

void DFWriter::insert()
{
  m_inserting = m_waiting = true;
  auto rank = m_context.rank;
  ZmRef<Insert> edit = new Insert{this, rank, rank == m_context.preRows,
    {this, [](DFWriter *writer, LocateResult result) {
      writer->m_waiting = false;
      if (result.type()) {
	writer->fail(ZuMv(result.p<Event>()));
	return;
      }
      writer->pump();
    }}};
  edit->start(ZuMv(m_values));
}

Event DataFrame::Mapping::populate(
  ZuSpan<const ReadSeries> inputs, unsigned pos, ZuSpan<const SeriesValue> live,
  void *object, ZuDateTime &external) const
{
  for (unsigned i = 0; i < m_fields.length(); ++i) {
    const auto &field = m_fields[i];
    const auto &info = m_df->seriesList()[inputs[i].p<0>()];
    auto value = ReadBatch::value(inputs[i], pos, live);
    ZuDateTime time;
    if (info.codec == DataFrame::Codec::Time && *value.p<ZuDecimal>()) {
      time = info.series.p<ZmRef<TimeSeries>>()->time(value.p<ZuDecimal>());
      if (!*time) return fieldError(info.field->id, "invalid timestamp offset");
    }
    if (!field.field) external = time;
    else if (!field.set(field, object, ZuMv(value), time))
      return fieldError(field.field->id, "integer value outside the projected field range");
  }
  return {};
}

class DataFrame::ReadContext : public ZmHeap<ReadContext>, public ZmPolymorph {
friend inline ZuStringT<"Zdf.ReadContext"> ZmHeapID(ReadContext *);

  using ReadSet = ZtArray<ReadSeries, ZtArrayHeapID<"Zdf.ReadSet">>;

public:
  ReadContext(DataFrame *df, ZfVSchema *schema, SeriesIndex time, Offset count,
    ScanFn fn, DFReadDoneFn done) :
    m_map{df, schema, false, time}, m_left{count}, m_fn{ZuMv(fn)}, m_done{ZuMv(done)} { }

  const DFReaderContext &context() const { return m_context; }

  void finish(Event error = {}) {
    auto fn = ZuMv(m_done);
    if (error) m_context.error = ZuMv(error);
    fn(context());
  }

  bool validate() {
    if (!m_map.m_error && m_fn) return true;
    finish(!!m_map.m_error ? ZuMv(m_map.m_error) :
      ZeEXCEPT(Error, "Zdf", "missing tuple callback"));
    return false;
  }

  void lookup(SeriesIndex index, SeriesValue key) {
    m_index = index;
    m_key = key;
    m_pending = true;
    m_map.m_df->locate(index, key, {ZmRef{this}, ZmFnPtr<&ReadContext::located>{}});
  }

  void lookup(ZuDateTime time) {
    m_time = time;
    m_pending = true;
    m_map.m_df->locateTime(time, {ZmRef{this}, ZmFnPtr<&ReadContext::located>{}});
  }

  void located(Offset end, LocateResult result) {
    m_pending = false;
    if (result.type()) { finish(ZuMv(result.p<1>())); return; }
    auto first = result.p<0>();
    if (first == end) { m_context.next = end; finish(); return; }
    start(first, end);
  }

  void start(Offset first, Offset end = MaxOffset) {
    auto &frame = *m_map.m_df;
    if (!frame.opened()) { finish(frame.reopenError()); return; }
    if (frame.needsRepair()) {
      finish(ZeEXCEPT(Error, "Zdf", "dataframe requires repair"));
      return;
    }
    if (frame.m_editing) {
      frame.m_waiting.push(TaskFn{[self = ZmRef{this}, first, end] { self->start(first, end); }});
      return;
    }
    const auto &list = frame.seriesList();
    m_position = list[0].start + list[0].inserted();
    m_reads.size(m_map.m_selection.length());
    for (auto index : m_map.m_selection) {
      if (auto tail = list[index].end(); tail < end) end = tail;
      if (first < list[index].retained()) first = list[index].retained();
      m_reads.push(ReadSeries{index, SeriesBuffer{}});
    }
    m_context.next = first == MaxOffset ? end : first;
    m_end = end;
    m_context.inRows = m_context.next < end ? end - m_context.next : 0;
    if (m_context.inRows > m_left) m_context.inRows = m_left;
    m_batch.init(m_reads, [&list](SeriesIndex index) { return list[index].valueType(); });
    pump();
  }

private:
  void pump() {
    if (m_pumping) return;
    m_pumping = true;
    while (m_done && !m_pending) {
      auto &df = *m_map.m_df;
      Offset available = m_context.next < m_end ? m_end - m_context.next : 0;
      if (available > m_left) available = m_left;
      unsigned n = available < ReadBatch::Size ? unsigned(available) : ReadBatch::Size;
      ReadBatch::resize(m_reads, n);
      m_pending = true;
      df.readUntil(m_context.next, m_end, m_reads, [
	self = ZmRef{this}, n
      ](const DFReaderContext &result) {
	self->loaded(result, n);
      }, m_batch);
    }
    m_pumping = false;
  }

  void loaded(const DFReaderContext &result, unsigned n) {
    if (result.error.type()) {
      m_context.next = result.next;
      if (result.next == MaxOffset && !m_context.outRows) m_context.inRows = 0;
      finish(result.error.p<1>());
      return;
    }
    auto &frame = *m_map.m_df;
    const auto &anchor = frame.seriesList()[0];
    if (!m_context.outRows && (m_index != NoSeries || *m_time) &&
	m_position != anchor.start + anchor.inserted()) {
      m_pending = false;
      m_batch.null();
      m_reads.clear();
      m_context = {};
      if (m_index != NoSeries) lookup(m_index, m_key);
      else lookup(m_time);
      return;
    }
    m_position = anchor.start + anchor.inserted();
    m_context.next = result.next - result.outRows;
    for (unsigned i = 0; i < result.outRows; ++i) {
      if (!frame.opened()) { finish(frame.reopenError()); return; }
      if (frame.m_repair || frame.m_editing ||
	  m_position != anchor.start + anchor.inserted()) break;
      auto object = ZfLocal(m_map.m_schema);
      ZuDateTime time;
      auto error = m_map.populate(m_reads, i, {}, object.ptr(), time);
      if (!error) error = m_fn(m_context.next, time, object.ptr());
      if (error) { finish(ZuMv(error)); return; }
      ++m_context.next;
      ++m_context.outRows;
      --m_left;
    }
    if (!frame.opened()) { finish(frame.reopenError()); return; }
    if (m_context.next == result.next &&
	(result.outRows < n || !m_left || !n || result.next >= m_end)) {
      finish();
      return;
    }
    m_pending = false;
    pump();
  }

  Mapping		m_map;
  DFReaderContext	m_context;
  SeriesIndex		m_index = NoSeries;
  SeriesValue		m_key;
  ZuDateTime		m_time;
  Offset		m_position;
  Offset		m_end;
  Offset		m_left;
  ScanFn		m_fn;
  DFReadDoneFn		m_done;
  ReadBatch		m_batch;
  ReadSet		m_reads;
  bool			m_pending = false;
  bool			m_pumping = false;
};

static DataFrame::ScanFn scanFn(DataFrame::ObjectFn fn)
{
  if (!fn) return {};
  return [fn = ZuMv(fn)](Offset offset, ZuDateTime time, const void *object) {
    fn(offset, time, object);
    return Event{};
  };
}

void DataFrame::scan(
  ZfVSchema *schema, Offset first, Offset count, ScanFn fn, DFReadDoneFn done)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, NoSeries, count, ZuMv(fn), ZuMv(done)};
  if (reader->validate()) reader->start(first);
}

void DataFrame::read(
  ZfVSchema *schema, Offset first, Offset count, ObjectFn fn,
  DFReadDoneFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate()) reader->start(first);
}

void DataFrame::readBy(
  ZfVSchema *schema, SeriesIndex index, SeriesValue key, Offset count,
  ObjectFn fn, DFReadDoneFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate())
    reader->lookup(index, key);
}

void DataFrame::readTime(
  ZfVSchema *schema, ZuDateTime time, Offset count, ObjectFn fn,
  DFReadDoneFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate())
    reader->lookup(time);
}

FollowCtrl::DeliverFn DataFrame::deliverFn(Mapping &map, ObjectFn fn)
{
  if (!fn || map.m_error) return {};
  return [map = ZuMv(map), fn = ZuMv(fn)](
    FollowCtrl &ctrl, Offset offset, unsigned i, ZuSpan<const SeriesValue> live
  ) {
    auto object = ZfLocal(map.m_schema);
    ZuDateTime time;
    if (auto error = map.populate(ctrl.m_selection, i, live, object.ptr(), time); !!error) {
      --ctrl.m_context.outRows;
      ctrl.m_context.next = offset;
      ctrl.fail(ZuMv(error));
    } else
      fn(offset, time, object.ptr());
  };
}

ZmRef<FollowCtrl> DataFrame::follow(
  ZfVSchema *schema, Offset first, ObjectFn fn, CaughtUpFn caughtUp,
  ErrorFn error, SeriesIndex external)
{
  Mapping map{this, schema, false, external};
  auto selection = ZuMv(map.m_selection);
  return follow_(first, new FollowCtrl{this, selection, deliverFn(map, ZuMv(fn))},
    ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followBy(
  ZfVSchema *schema, SeriesIndex index, SeriesValue key, ObjectFn fn,
  CaughtUpFn caughtUp, ErrorFn error, SeriesIndex external)
{
  Mapping map{this, schema, false, external};
  auto selection = ZuMv(map.m_selection);
  return followBy_(index, ZuMv(key),
    new FollowCtrl{this, selection, deliverFn(map, ZuMv(fn))}, ZuMv(caughtUp), ZuMv(error));
}

ZmRef<FollowCtrl> DataFrame::followTime(
  ZfVSchema *schema, ZuDateTime time, ObjectFn fn, CaughtUpFn caughtUp,
  ErrorFn error, SeriesIndex external)
{
  Mapping map{this, schema, false, external};
  auto selection = ZuMv(map.m_selection);
  return followTime_(time,
    new FollowCtrl{this, selection, deliverFn(map, ZuMv(fn))}, ZuMv(caughtUp), ZuMv(error));
}

} // namespace Zdf

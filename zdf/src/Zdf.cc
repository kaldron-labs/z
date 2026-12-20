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
  SeriesIndex first = NoSeries;
  for (unsigned i = 0; i < m_series.length(); ++i) {
    const auto &info = m_series[i];
    m_slots[info.slot] = i;
    if (info.primary || (first == NoSeries && info.indexed())) first = i;
  }
  m_firstWrite = first == NoSeries ? 0 : first;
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

template <typename Base>
static bool sameMap(const Base *stored, const Base *given)
{
  if (stored == given) return true;
  if (!stored || !given) return false;
  // The catalog factory resolves both enums and flags to ZfVSchemaMapT.
  auto it = static_cast<const ZfVSchemaMapT<Base> *>(stored)->map.values();
  unsigned count = 0;
  bool equal = true;
  given->all([&it, &count, &equal](ZuCSpan name, int value) {
    if (!equal) return;
    auto node = it();
    // Compiled maps can enumerate in declaration order instead of ordinal order.
    if (!node || node->key() != value) {
      it.reset(value);
      node = it();
    }
    equal = node && node->key() == value && node->val() == name;
    ++count;
  });
  return equal && count == it.count();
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

Event DFWriter::conversionError(
  const DataFrame::SeriesInfo &info, Offset offset, const char *reason)
{
  return ZeEXCEPT(Error, "Zdf", ([
    field = FrameString{info.field->id}, offset, reason
  ](auto &s) {
    s << field << ": " << reason << " at offset " << offset;
  }));
}

template <unsigned Code>
Event DataFrame::Mapping::get(
  const Field &f, const SeriesInfo &info, const void *tuple,
  Offset offset, SeriesValue &value)
{
#ifdef Zdf_TEST
  if (auto test = testState()) ++test->counts.getters;
#endif
  return DFWriter::convert<Code>(info, offset, f.field->get.get<Code>(tuple, f.slot), value);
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
	T integer;
	if (!readInteger(value, integer)) return false;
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

template <typename W, typename T>
void DFWriter::bind(DataFrame::Mapping::Field &f, ConvMode::T mode)
{
  using V = typename W::Value;
  if constexpr (ZuTraits<T>::IsIntegral && ZuIsSame<V, int128_t>{}) {
    if (f.field->type->code == TC::Bool) {
      if constexpr (ZuIsSame<T, uint8_t>{}) f.range = range<W, T, true>;
    } else if constexpr (ZuIsSame<T, uint128_t>{}) {
      f.range = mode == ConvMode::Null ? range<W, T, false, true> : range<W, T>;
    } else f.range = range<W, T>;
  } else if constexpr (ZuIsSame<V, ZuDecimal>{}) {
    if constexpr (ZuIsSame<T, ZuDateTime>{}) {
      if (f.field->type->code == TC::DateTime)
	f.range = mode == ConvMode::Null ? range<W, T, false, true> : range<W, T>;
    } else if constexpr (ZuIsSame<T, ZuTime>{}) {
      if (f.field->type->code == TC::Time) f.range = range<W, T>;
    } else if constexpr (ZuIsSame<T, ZuDecimal>{}) {
      if (f.field->type->code == TC::Decimal) f.range = range<W, T>;
    }
  } else if constexpr (ZuIsSame<T, V>{} ||
      (ZuIsSame<V, double>{} && ZuIsSame<T, float>{}))
    f.range = range<W, T>;
}

template <typename T>
static bool covers(const ZfVArray &column, Offset rows)
{
  using Span = ZuSpan<T>;
  if (!column.owner || column.data.type() != ZfVArrayData::Index<Span>{}) return false;
  const auto &span = column.data.p<Span>();
  return span.length() >= rows && span.length() <= column.size &&
    (!column.size || span.data());
}

DataFrame::Mapping::Mapping(
  DataFrame *df, const ZfVBatch &layout, ZuSpan<const WriteSeries> bindings)
:
  m_df{df}, m_schema{nullptr}, m_columns{layout.columns.length()}
{
  const auto &list = df->seriesList();
  if (bindings.length() != list.length()) {
    m_error = ZeEXCEPT(Error, "Zdf", "incomplete series bindings");
    return;
  }
  m_fields.length(list.length());
  for (auto [i, slot, mode] : bindings) {
    if (i >= list.length() || slot >= layout.columns.length() || !layout.columns[slot] ||
	(mode != ConvMode::Clamp && mode != ConvMode::Null)) {
      m_error = ZeEXCEPT(Error, "Zdf", "invalid series binding");
      return;
    }
    auto &f = m_fields[i];
    if (f.field) {
      m_error = fieldError(list[i].field->id, "duplicate destination binding");
      return;
    }
    f.slot = slot;
    f.field = list[i].field;
    f.optional = !list[i].primary && ((f.field->props | f.field->type->props) & Prop::Optional());
    auto column = layout.columns[slot].ptr();
    if (column->data.type() < ZfVArrayData::N && column->dictionary) {
      column->data.cdispatch([&f]<typename I>(auto, ZuSpan<I>) {
	f.covers = covers<I>;
	if constexpr (ZuTraits<I>::IsIntegral)
	  f.indices = [](const ZfVArray &c, Offset first, unsigned n, Offset *slots) {
	    auto p = c.data.p<ZuSpan<I>>().data() + first;
	    for (unsigned j = 0; j < n; ++j)
	      slots[j] = ZuNull(p[j]) ? MaxOffset : Offset(p[j]);
	  };
      });
      if (!f.indices || column->dictionary->dictionary) {
	m_error = fieldError(f.field->id, "invalid dictionary representation");
	return;
      }
    }
    const auto &data = column->dictionary ? column->dictionary->data : column->data;
    if (data.type() < ZfVArrayData::N)
      list[i].series.cdispatch([&f, &data, mode](auto, const auto &series) {
	using W = typename ZuDecay<decltype(series)>::T::Writer;
	data.cdispatch([&f, mode]<typename T>(auto, ZuSpan<T>) {
	  if (f.indices) f.labels = covers<T>;
	  else f.covers = covers<T>;
	  DFWriter::bind<W, T>(f, mode);
	});
      });
    if (!f.range) {
      m_error = fieldError(f.field->id, "incompatible native column");
      return;
    }
#ifdef Zdf_TEST
    if (auto test = testState()) ++test->counts.bindings;
#endif
  }
}

Event DataFrame::Mapping::refresh(
  const ZfVBatch *batch, Offset first, Offset count, SeriesIndex &failed)
{
  if (!count && !batch) return {};
  if (!batch || batch->columns.length() != m_columns ||
      first > batch->rows || count > batch->rows - first)
    return ZeEXCEPT(Error, "Zdf", "invalid batch slice");
  for (unsigned i = 0; i < m_fields.length(); ++i) {
    auto &f = m_fields[i];
#ifdef Zdf_TEST
    if (auto test = testState()) ++test->counts.refreshes;
#endif
    f.column = batch->columns[f.slot];
    if (!f.column || !f.covers(*f.column, batch->rows) ||
	bool(f.indices) != bool(f.column->dictionary) ||
	(f.indices && (!f.labels(*f.column->dictionary, 0) ||
	  f.column->dictionary->dictionary))) {
      failed = i;
      return fieldError(f.field->id, "invalid native column or extent");
    }
  }
  return {};
}

void DataFrame::Mapping::release()
{
  for (auto &f : m_fields) f.column = nullptr;
}

template <typename W, typename T, bool Bool, bool Null>
Event DFWriter::range(
  DFWriter &self, SeriesIndex i, Offset at, Offset &stop, SeriesValue *out)
{
  const auto &f = self.m_map.field(i);
  const auto &info = self.m_map.frame().seriesList()[i];
  const auto &column = *f.column;
  auto &ctx = self.m_context;
  auto writer = self.m_writers[i].ref.p<ZmRef<W>>().ptr();
  auto first = self.m_row + (at - ctx.at - ctx.outRows);
  Offset slots[32];
  if (f.indices) f.indices(column, first, unsigned(stop - at), slots);
  auto data = (f.indices ? column.dictionary->data : column.data).p<ZuSpan<T>>().data();
  unsigned j = 0;
  auto loop = [
    &self, &info, &f, &ctx, &at, &stop, &j, &slots, i, out, data, first, writer
  ]<unsigned Mode>() -> Event {
    auto failed = [&info, &at, &stop](const char *reason, bool submitted = false) {
      stop = at + submitted;
      return conversionError(info, at, reason);
    };
    const TimeSeries *clock = nullptr;
    if constexpr (ZuIsSame<T, ZuDateTime>{}) clock = info.series.p<ZmRef<TimeSeries>>();
    while (at < stop) {
      auto index = f.indices ? slots[j] : first + j;
      T raw;
      if (index != MaxOffset) raw = data[index];
      else if constexpr (ZuTraits<T>::IsIntegral || ZuTraits<T>::IsFloatingPoint)
	raw = ZuCmp<T>::null();
      else raw = T{};
      typename W::Value value;
      int64_t ns = 0;
      if constexpr (ZuTraits<T>::IsIntegral) {
	if (ZuNull(raw)) value = ZuCmp<int128_t>::null();
	else if constexpr (Bool) value = int128_t(bool(raw));
	else if constexpr (ZuIsSame<T, uint128_t>{}) {
	  if (raw <= uint128_t(ZuCmp<int128_t>::maximum())) value = int128_t(raw);
	  else if constexpr (Null) { ++ctx.nulled; value = ZuCmp<int128_t>::null(); }
	  else { ++ctx.clamped; value = ZuCmp<int128_t>::maximum(); }
	} else value = int128_t(raw);
      } else if constexpr (ZuIsSame<T, ZuDateTime>{}) {
	if (!*raw) {
	  if (!f.optional) return failed("missing required timestamp");
	  value = {};
	} else if (clock->timeOffset(raw, ns)) value = TimeSeries::decimalOffset(ns);
	else if (Null && f.optional) { ++ctx.nulled; value = {}; }
	else {
	  ++ctx.clamped;
	  ns = raw < clock->epoch() ? 0 : INT64_MAX;
	  value = TimeSeries::decimalOffset(ns);
	}
	if (!out && i == self.m_time && *self.m_tail && value < self.m_tail) {
	  self.m_late = value;
	  stop = at;
	  return {};
	}
      } else if constexpr (ZuIsSame<T, ZuTime>{}) value = raw.as_decimal();
      else value = raw;
      if constexpr (ZuIsSame<T, ZuCSpan>{} || ZuIsSame<T, ZuBSpan>{}) {
	if (value.length() && !value.data())
	  return failed("invalid payload");
	if constexpr (!ZuIsSame<W, SymSeries::Writer>{})
	  if (value.length() > DirectMaxLength)
	    return failed("direct value exceeds block limit");
      }
      if (out) { *out = value; return {}; }
      bool ok;
      bool rebind = Mode == Scale::Auto;
      if constexpr (ZuIsSame<typename W::Value, ZuDecimal>{}) {
	if (*value && !ZuDecimal::valid(value.value))
	  return failed("decimal out of range");
	ok = writer->series()->template appendScaled<Mode>(writer, value, ns, rebind);
	if (ok && i == self.m_time) self.m_tail = value;
      } else ok = writer->write(value);
      if (!ok || self.m_failed) return failed("series append failed", true);
      ++ctx.ends[i];
      ++j;
      ++at;
#ifdef Zdf_TEST
      if (auto test = testState()) ++test->counts.appendValues;
#endif
      if (rebind) break;
    }
    return {};
  };
  if constexpr (!ZuIsSame<typename W::Value, ZuDecimal>{})
    return loop.template operator ()<Scale::Raw>();
  else if (out) return loop.template operator ()<Scale::Raw>();
  else while (at < stop) {
    Event error;
    switch (writer->encoder().scale()) {
      case Scale::Auto: error = loop.template operator ()<Scale::Auto>(); break;
      case Scale::Nano: error = loop.template operator ()<Scale::Nano>(); break;
      case Scale::Price: error = loop.template operator ()<Scale::Price>(); break;
      default: error = loop.template operator ()<Scale::Raw>(); break;
    }
    if (error) return error;
  }
  return {};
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
  const ZfVBatch &layout, ZuSpan<const WriteSeries> bindings, ReadyFn ready, ErrorFn error)
{
  ZmAssert(invoked());
  if (m_writing || !error || !ready) return false;
  if (!opened()) { error(reopenError()); return true; }
  if (needsRepair()) { error(ZeEXCEPT(Error, "Zdf", "dataframe requires repair")); return true; }
  Mapping map{this, layout, bindings};
  if (map.m_error) { error(ZuMv(map.m_error)); return true; }
  ZmRef<DFWriter> writer = new DFWriter{ZuMv(map), {}, ZuMv(ready), ZuMv(error)};
  return writer->start();
}

DFWriter::DFWriter(
  DataFrame::Mapping map, DataFrame::TimeFn timeFn,
  DataFrame::ReadyFn ready, ErrorFn error) :
  m_map{ZuMv(map)}, m_timeFn{ZuMv(timeFn)}, m_ready{ZuMv(ready)}, m_error{ZuMv(error)} { }

void DFWriter::ready()
{
  if (m_failed || m_stopped || --m_pending) return;
  auto &df = *m_map.m_df;
  if (m_time == NoSeries) {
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
  // Keep the references available for failure diagnostics through stop.
  m_pendingStop = m_writers.length() + 1;
  for (auto &writer : m_writers)
    writer.ref.cdispatch([self](auto, const auto &w) {
      w->stop([self] {
	if (!--self->m_pendingStop) self->drained();
      });
    });
  if (!--m_pendingStop) drained();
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
  m_draining = false;
  if (m_attempt) {
    m_stopped = true;
    complete();
  }
  close();
}

void DFWriter::close()
{
  m_stopped = true;
  m_writers.null();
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
    if (m_attempt && !m_pumping && !m_waiting && !m_inserting && !m_notifying) drain();
    return;
  }
  ZmRef<DFWriter> self{this};
  m_failed = true;
  m_context.error = event;
  m_context.series = m_seriesIndex;
  m_stopRequested = true;
  auto fn = m_error;
  m_notifying = true;
  fn(ZuMv(event));
  m_notifying = false;
  if (!m_pumping && !m_waiting && !m_inserting && !m_map.frame().m_writing)
    drain();
}

void DFWriter::fail(SeriesIndex index, Event event)
{
  if (!m_failed && index < m_writers.length())
    m_context.block = m_writers[index].ref.cdispatch([](auto, const auto &w) {
      if constexpr (ZuIsSame<typename ZuDecay<decltype(w)>::T, SymSeries::Writer>{})
	return w->physical()->m_failedBlk;
      else return w->m_failedBlk;
    });
  if (m_context.block != MaxOffset) m_context.position = MaxOffset;
  m_drainFailed = true;
  m_seriesIndex = index;
  fail(ZuMv(event));
}

Offset DFWriter::beginTuple(const ZfVSchema *schema, const void *tuple)
{
  if (!m_map.m_schema || m_stopped || m_inserting || m_stopRequested || m_failed)
    return MaxOffset;
  if (schema != m_map.m_schema || !tuple) {
    fail(ZeEXCEPT(Error, "Zdf", "tuple schema does not match writer schema"));
    return MaxOffset;
  }
  auto &df = *m_map.m_df;
  ZmAssert(df.invoked());
  if (!df.opened()) { fail(df.reopenError()); return MaxOffset; }
  if (df.m_writing) return MaxOffset;
  const auto offset = df.count();
  if (offset == MaxOffset) { fail(df.reopenError()); return MaxOffset; }
  df.m_writing = true;
  return offset;
}

bool DFWriter::rejectTuple(Event error)
{
  clearLabels();
  m_map.m_df->m_writing = false;
  if (m_stopRequested || m_failed) drain();
  else fail(ZuMv(error));
  return false;
}

bool DFWriter::write(const ZfVSchema *schema, const void *tuple)
{
  ZmRef<DFWriter> self{this};
  auto offset = beginTuple(schema, tuple);
  if (offset == MaxOffset) return false;
  auto values = ZtScratch(Values, m_writers.length());
  if (m_direct && !m_staging) m_staging.length(m_direct.length());
  if (auto error = prepare(tuple, offset, values, m_staging)) return rejectTuple(ZuMv(error));
  return finishAppend(offset, values, appendTuple(offset, values));
}

bool DFWriter::finishAppend(Offset offset, Values &values, Event error)
{
  auto &df = *m_map.m_df;
  const bool notify = !error && !m_failed && df.following();
  auto data = ZtScratch(DirectSlots, notify && m_direct ? m_writers.length() : 0);
  if (notify && m_direct) bindDirect(values, data, offset);
  clearLabels(notify ? &values : nullptr);
  df.m_writing = false;
  if (error || m_failed) {
    if (!m_failed) fail(ZuMv(error));
    else if (!m_attempt) drain();
    return false;
  }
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
  if (m_stopRequested && !m_attempt && !m_notifying) drain();
  return true;
}

template <typename W>
Event DFWriter::stage(
  DFWriter &self, SeriesIndex i, unsigned slot, Offset offset,
  SeriesValue &value, DirectInputs &direct)
{
  const auto &info = self.m_map.frame().seriesList()[i];
  if constexpr (ZuIsSame<W, SymSeries::Writer>{}) {
    auto &label = self.m_labels[slot].pending;
    auto text = value.p<ZuCSpan>();
    const auto &writer = self.m_writers[i].ref.p<ZmRef<SymSeries::Writer>>();
    if (auto error = writer->prepare(text, label, offset))
      return ZeEXCEPT(Error, "Zdf", ([
	field = FrameString{info.field->id}, error = ZuMv(error)
      ](auto &s) {
	s << field << ": " << error;
      }));
    value = label.code;
  } else {
    constexpr bool text = ZuIsSame<W, StrSeries::Writer>{};
    ZuBSpan bytes;
    if constexpr (text) {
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
    auto &copy = direct[slot];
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
    if constexpr (text)
      value = ZuCSpan{reinterpret_cast<const char *>(copy.data()), copy.length()};
    else
      value = ZuBSpan{copy};
  }
  return {};
}

Event DFWriter::prepare(
  const void *tuple, Offset offset, Values &values, DirectInputs &direct)
{
  const auto &df = m_map.frame();
  const auto &list = df.seriesList();
  const auto external = m_timeFn ? m_timeFn(tuple) : ZuDateTime{};
  auto cancelled = [this] {
    return m_stopped || (m_stopRequested && !m_attempt) || m_failed;
  };
  values.length(list.length());
  for (unsigned pos = 0, n = list.length(); pos < n && !cancelled(); ++pos) {
    auto i = df.writeIndex(pos);
    const auto &info = list[i];
    const auto &f = m_map.field(i);
    auto &value = values[i];
    m_seriesIndex = i;
    Event error;
    if (f.range) {
      if (i == m_time && *m_late) value = m_late;
      else {
	auto at = m_context.at + m_context.outRows;
	auto stop = at + 1;
	error = f.range(*this, i, at, stop, &value);
      }
    } else error = f.get ? f.get(f, info, tuple, offset, value) :
      convert<TC::DateTime>(info, offset, external, value);
    if (cancelled()) break;
    if (error) return error;
    const auto &writer = m_writers[i];
    if (writer.stage)
      if (auto e = writer.stage(*this, i, writer.slot, offset, value, direct)) return e;
  }
  if (cancelled()) return ZeEXCEPT(Error, "Zdf", "writer closed during tuple validation");
  m_seriesIndex = NoSeries;
  if (!df.opened()) return df.reopenError();
  return {};
}

Event DFWriter::commitLabels()
{
  for (auto &label : m_labels) {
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
    if (values) (*values)[label.index] = label.pending.text;
    label.pending = {};
  }
}

Event DFWriter::appendTuple(Offset offset, const Values &values)
{
  if (auto error = commitLabels()) return error;
  const auto &df = m_map.frame();
  for (unsigned pos = 0, n = values.length(); pos < n; ++pos) {
    auto i = df.writeIndex(pos);
    if (auto error = dispatch(i)) return error;
    if (m_failed) return m_context.error.p<Event>();
    const auto &writer = m_writers[i];
    if (!writer.write(writer.ref, values[i]))
      return conversionError(df.seriesList()[i], offset, "tuple append failed");
    m_partial = true;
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
    if (offset >= list[i].start)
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
  template <typename V>
  static bool isNull(const SeriesValue &value) {
    return ZuNull(value.p<V>());
  }

  void pump() {
    if (m_pumping) return;
    m_pumping = true;
    const auto &list = frame().seriesList();
    while (!m_pending && m_phase != Done) {
      if (!frame().opened()) { finish(frame().reopenError()); break; }
      m_index = frame().writeIndex(m_pos);
      if (m_index < list.length()) {
	m_writer->m_seriesIndex = m_index;
      }
      if (m_phase == Validate) {
	if (m_index < list.length()) {
	  m_writer->m_writers[m_index].validate(*this, list[m_index]);
	  continue;
	}
	if (auto error = m_writer->commitLabels()) {
	  finish(ZuMv(error));
	  break;
	}
	m_phase = Apply;
	frame().m_writing = true;
	frame().m_editing = !m_append;
	m_pos = 0;
	continue;
      }
      if (m_phase == Apply && m_index < list.length()) {
	m_writer->m_writers[m_index].apply(*this, list[m_index]);
	continue;
      }
      finish(m_rank + 1);
    }
    m_pumping = false;
  }

public:
  template <typename Ref>
  void validate(const DataFrame::SeriesInfo &info) {
    using Value = typename Ref::T::Value;
    using Stored = ZuIf<ZuIsSame<typename Ref::T, SymSeries>{}, int128_t, Value>;
    const auto &series = info.series.p<Ref>();
    const auto &value = m_values[m_index];
    auto inPrefix = m_rank < info.start;
    auto physical = inPrefix ? Offset{0} : m_rank - info.start;
    const auto ordered = info.indexed();
    const auto head = series->firstOffset();
    if (physical < head) {
      finish(fieldError(info.field->id, "insertion precedes retained history"));
      return;
    }
    if (inPrefix) {
      if (isNull<Stored>(value)) { ++m_pos; return; }
      if (ordered || info.codec == DataFrame::Codec::Time) {
	finish(fieldError(info.field->id, "insertion would create a gap in ordered values"));
	return;
      }
    }
    if constexpr (ZuIsSame<Value, ZuCSpan>{} || ZuIsSame<Value, ZuBSpan>{}) {
      ++m_pos;
    } else if (!ordered) {
      ++m_pos;
    } else {
      const auto end = series->count();
      if (physical >= end && !m_append && isNull<Stored>(value)) { ++m_pos; return; }
      if (physical > end) {
	finish(fieldError(info.field->id, "insertion would create a gap in ordered values"));
	return;
      }
      const bool before = physical > head;
      const bool after = physical < end;
      const unsigned length = unsigned(before) + unsigned(after);
      if (!length) { ++m_pos; return; }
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
	++self->m_pos;
	self->pump();
      });
    }
  }

  template <typename W>
  void apply(const DataFrame::SeriesInfo &info) {
    using Value = typename W::Value;
    using Stored = ZuIf<ZuIsSame<W, SymSeries::Writer>{}, int128_t, Value>;
    const auto &value = m_values[m_index];
    const bool inPrefix = m_rank < info.start;
    const auto end = m_writer->m_attempt ? m_writer->m_context.ends[m_index] : MaxOffset;
    const bool suffix = m_rank > end || (m_rank == end && !m_append);
    if (suffix && !m_append && isNull<Stored>(value)) { ++m_pos; return; }
    if (auto error = m_writer->dispatch(m_index)) { fail(ZuMv(error)); return; }
    if (inPrefix && isNull<Stored>(value)) {
      ++frame().editSeries()[m_index].start;
      ++m_pos;
      m_startsChanged = m_writer->m_partial = true;
      return;
    }

    auto w = m_writer->m_writers[m_index].ref.p<ZmRef<W>>();
    m_pending = true;
    auto physical = inPrefix ? Offset{0} : m_rank - info.start;
    auto gap = inPrefix ? info.start - m_rank : Offset{0};
    // At the frame tail only the padding is historical. Append the value
    // normally so live readers see it once and direct payloads stay pinned.
    m_padding = suffix && m_append;
    using LocateFn = SymSeries::LocateFn;
    auto done = LocateFn{ZmRef{this}, [](Insert *self, LocateResult result) {
      self->m_pending = false;
      if (result.type()) { self->fail(ZuMv(result.p<1>())); return; }
      auto &entry = self->frame().editSeries()[self->m_index];
      if (self->m_rank < entry.start) {
	entry.start = self->m_rank;
	self->m_startsChanged = true;
      }
      self->m_writer->m_partial = true;
      if (self->m_padding) {
	const auto &writer = self->m_writer->m_writers[self->m_index];
	if (!writer.write(writer.ref, self->m_values[self->m_index])) {
	  self->fail(fieldError(entry.field->id, "append after null padding failed"));
	  return;
	}
      }
      ++self->m_pos;
      self->pump();
    }};
    auto writer = [&w] {
      if constexpr (ZuIsSame<W, SymSeries::Writer>{}) return w->physical();
      else return w.ptr();
    }();
    bool started = writer->insertAt_(
      physical - m_padding, m_padding ? ZuCmp<Stored>::null() : value.p<Stored>(),
      ZuMv(done), gap, suffix);
    if (!started && m_pending)
      fail(fieldError(info.field->id, "insertion was rejected"));
  }

private:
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
    const bool success = !result.type() && !w.m_failed;
    const bool notify = m_append && success && df.following();
    w.clearLabels(notify ? &m_values : nullptr);
    auto data = ZtScratch(DirectSlots, notify && w.m_direct ? m_values.length() : 0);
    if (notify && w.m_direct) w.bindDirect(m_values, data, m_rank);
    if (!m_append && !success && w.m_partial) {
      df.m_repair = true;
      for (const auto &info : df.seriesList()) df.extend(info.end());
    }
    if (w.m_attempt && w.m_partial) {
      auto &ends = w.m_context.ends;
      if (success && w.m_time != NoSeries && m_rank >= ends[w.m_time])
	w.m_tail = m_values[w.m_time].p<ZuDecimal>();
      Offset first = m_rank;
      for (unsigned i = 0; i < ends.length(); ++i) {
	if (success && ends[i] > m_rank) ++ends[i];
	else {
	  auto old = ends[i];
	  ends[i] = df.seriesList()[i].end();
	  if (old < first && ends[i] > old) first = old;
	}
      }
      if (success && first < m_rank && df.following()) df.skipPadding(first, m_rank);
    }
    if (success) w.accept(!m_append);
    df.m_writing = false;
    w.m_inserting = false;
    if (df.m_editing) {
      df.m_editing = false;
      df.edited(success, m_rank);
    }
    if (notify) {
      w.m_notifying = true;
      df.notify(m_rank, m_values, data);
      w.m_notifying = false;
    }
    if (w.m_attempt) w.m_values = ZuMv(m_values);
    else if (!success && w.m_partial && !w.m_failed)
      w.fail(result.p<Event>());
    auto fn = ZuMv(m_fn);
    fn(ZuMv(result));
    if (w.m_stopRequested && !w.m_attempt && !w.m_inserting) w.drain();
  }

  ZmRef<DFWriter>	m_writer;
  Offset		m_rank;
  InsertFn		m_fn;
  Values		m_values;
  DirectInputs		m_direct;
  Adjacent		m_neighbors;
  unsigned		m_pos = 0;
  unsigned		m_index = 0;
  bool			m_startsChanged = false;
  unsigned		m_phase = Validate;
  bool			m_append;
  bool			m_padding = false;
  bool			m_pending = false;
  bool			m_pumping = false;
};

bool DFWriter::start()
{
  const auto &list = m_map.m_df->seriesList();
  m_direct.length(0);
  m_labels.length(0);
  for (unsigned j = 0; j < list.length(); ++j) {
    const auto &info = list[j];
    if (!m_map.m_schema && info.primary) m_time = j;
    auto claimed = info.series.cdispatch([this, j](auto, const auto &s) {
      ErrorFn error = [self = ZmRef{this}, j](Event e) { self->fail(j, ZuMv(e)); };
      auto w = s->claimWriter(ZuMv(error));
      if (!w) return false;
      using Ref = decltype(w);
      using Value = typename Ref::T::Value;
      BoundWriter::Stage stageFn = nullptr;
      unsigned slot = 0;
      if constexpr (ZuIsSame<typename Ref::T, SymSeries::Writer>{}) {
	stageFn = stage<typename Ref::T>;
	slot = m_labels.length();
	m_labels.push(Label{{}, j});
      } else if constexpr (Ref::T::Direct) {
	stageFn = stage<typename Ref::T>;
	slot = m_direct.length();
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
	},
	[](Insert &edit, const DataFrame::SeriesInfo &info) {
	  edit.validate<ZuDecay<decltype(s)>>(info);
	},
	[](Insert &edit, const DataFrame::SeriesInfo &info) {
	  edit.apply<typename Ref::T>(info);
	}, stageFn, slot});
      return true;
    });
    if (!claimed) {
      if (!m_attempt) stop();
      return false;
    }
  }
  if (m_direct) m_staging.length(m_direct.length());
  if (!m_map.m_schema) m_values.size(list.length());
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

void DFWriter::insertAt(Offset rank, const ZfVSchema *schema, const void *tuple, InsertFn fn)
{
  ZmRef<DFWriter> self{this};
  auto &df = *m_map.m_df;
  ZmAssert(df.invoked());
  if (!df.opened()) { fn(df.reopenError()); return; }
  if (!m_map.m_schema || m_stopped || m_inserting || m_stopRequested || m_failed ||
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

bool DFWriter::write(Offset at, const ZfVBatch *batch, Offset first, Offset count, DoneFn done)
{
  return attempt(at, batch, first, count, ZuMv(done), false);
}

bool DFWriter::insertAt(Offset rank, const ZfVBatch *batch, Offset row, DoneFn done)
{
  return attempt(rank, batch, row, 1, ZuMv(done), true);
}

bool DFWriter::attempt(
  Offset at, const ZfVBatch *batch, Offset first, Offset count, DoneFn done, bool edit)
{
  const auto &df = m_map.frame();
  ZmAssert(df.invoked());
  if (!done || m_map.m_schema || m_attempt || m_stopRequested || m_stopped ||
      m_pending || m_draining || m_failed || df.m_writing) return false;
  ZmRef<DFWriter> self{this};
  m_attempt = self;
  m_done = ZuMv(done);
  m_row = first;
  clearPosition();
  m_explicit = edit;
  m_mutated = false;
  auto &ctx = m_context;
  static_cast<DFIOContext &>(ctx) = {};
  ctx.at = at;
  ctx.inRows = count;
  if (!ctx.ends) {
    ctx.ends.size(df.seriesList().length());
    for (const auto &info : df.seriesList()) ctx.ends.push(info.end());
  }
  if (auto error = m_map.refresh(batch, first, count, m_seriesIndex)) {
    fail(ZuMv(error));
    return true;
  }
  if (count && (at > Blk::OffsetMask || count > Blk::OffsetMask - at)) {
    fail(ZeEXCEPT(Error, "Zdf", "destination range overflow"));
    return true;
  }
  if (edit) {
    m_rank = at;
    m_preRows = df.count();
    if (at > m_preRows || m_preRows >= Blk::OffsetMask) {
      fail(ZeEXCEPT(Error, "Zdf", "invalid insertion rank or incomplete frame"));
      return true;
    }
  } else if (count) {
    for (unsigned i = 0; i < ctx.ends.length(); ++i)
      if (ctx.ends[i] < at) {
	m_seriesIndex = i;
	ctx.position = at;
	fail(fieldError(df.seriesList()[i].field->id, "append gap"));
	return true;
      }
    progress();
  }
  pump();
  return true;
}

void DFWriter::progress()
{
  auto &ctx = m_context;
  auto end = ctx.at + ctx.inRows;
  for (auto n : ctx.ends) if (n < end) end = n;
  m_row += end - ctx.at - ctx.outRows;
  ctx.outRows = end - ctx.at;
}

void DFWriter::clearPosition()
{
  m_rank = MaxOffset;
  m_late = {};
  m_partial = false;
  m_seriesIndex = NoSeries;
  m_context.position = MaxOffset;
  m_dispatched = false;
}

void DFWriter::accept(bool inserted)
{
  ++m_accepted;
  if (inserted) m_completed = m_accepted;
  if (m_attempt) {
    ++m_context.outRows;
    ++m_row;
  }
  clearPosition();
  m_explicit = false;
}

Event DFWriter::dispatch(SeriesIndex i)
{
  m_seriesIndex = i;
  if (!m_dispatched) {
    ++m_submitted;
    m_dispatched = true;
  }
#ifdef Zdf_TEST
  if (auto test = testState()) {
    if (test->write) test->write(i);
    if (test->failWrite != i) return {};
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
      if (!m_mutated && left) --left;
      complete();
      if (!left) break;
    } else if (left) {
      position(left);
    } else break;
  }
  m_pumping = false;
  if (!m_attempt || m_waiting || m_pending) {
    if (!m_attempt && m_failed && !m_waiting && !m_pending) drain();
    return;
  }
  if (m_failed) { drain(); return; }
  m_waiting = true;
  m_map.frame().run({this, [](DFWriter *writer) {
    writer->m_waiting = false;
    writer->pump();
  }});
}

void DFWriter::position(unsigned &left)
{
  auto &df = *m_map.m_df;
  if (!df.opened()) { fail(df.reopenError()); return; }
  auto &ctx = m_context;
  auto at = ctx.at + ctx.outRows;
  m_mutated = true;
  if (!m_explicit) {
    auto remaining = ctx.inRows - ctx.outRows;
    auto stop = at + (remaining < left ? remaining : left);
    auto submittedFrom = stop;
    auto before = ctx.outRows;
    df.m_writing = true;
    Event error;
    for (unsigned pos = 0; pos < m_writers.length(); ++pos) {
      auto i = df.writeIndex(pos);
      auto start = ctx.ends[i];
      if (start >= stop) continue;
      m_dispatched = true;
      error = dispatch(i);
      if (error || m_failed) stop = start + 1;
      else {
#ifdef Zdf_TEST
	if (auto test = testState()) ++test->counts.appendCalls;
#endif
	error = m_map.field(i).range(*this, i, start, stop, nullptr);
      }
      // Earlier series have already submitted the suffix from submittedFrom.
      // On failure stop excludes any values that never reached a writer.
      if (start < submittedFrom) {
	m_submitted += (stop < submittedFrom ? stop : submittedFrom) - start;
	submittedFrom = start;
      }
      if (error || m_failed) {
	if (ctx.block == MaxOffset) ctx.position = ctx.ends[i];
	break;
      }
    }
    progress();
    auto accepted = ctx.outRows - before;
    m_accepted += accepted;
    left -= unsigned(accepted);
    df.m_writing = false;
    if (accepted && df.following()) df.notify(at, {});
    if (error || m_failed) {
      if (!m_failed) fail(ZuMv(error));
      return;
    }
    m_dispatched = false;
    if (!*m_late) return;
    m_preRows = df.count();
  }
  --left;
  ctx.position = ctx.at + ctx.outRows;
  if (auto error = prepare(nullptr, m_preRows, m_values, m_staging)) {
    fail(ZuMv(error));
    return;
  }
  if (m_explicit) { insert(); return; }
  m_waiting = true;
  df.locate(m_time, m_values[m_time], {this, [](
    DFWriter *writer, Offset end, LocateResult result)
  {
    writer->m_waiting = false;
    // locate() reports the timestamp series end, which can precede the frame end.
    if (result.type() || end != writer->m_context.ends[writer->m_time]) {
      writer->m_seriesIndex = writer->m_time;
      writer->fail(result.type() ? ZuMv(result.p<Event>()) :
	ZeEXCEPT(Error, "Zdf", "changed frame during lookup"));
      return;
    }
    writer->m_rank = result.p<Offset>();
    writer->insert();
  }});
}

void DFWriter::insert()
{
  m_inserting = m_waiting = true;
  auto rank = m_rank;
  ZmRef<Insert> edit = new Insert{this, rank, rank == m_preRows,
    {this, [](DFWriter *writer, LocateResult result) {
      writer->m_waiting = false;
      if (result.type()) {
	writer->fail(ZuMv(result.p<Event>()));
	return;
      }
      writer->m_context.position = MaxOffset;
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
    ScanFn fn, DFReadFn done) :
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

  LocateFn beginLookup() {
    m_pending = true;
    m_revision = m_map.m_df->m_revision;
    m_end = m_map.m_df->count();
    return {ZmRef{this}, ZmFnPtr<&ReadContext::located>{}};
  }

  void lookup(SeriesIndex index, SeriesValue key) {
    m_index = index;
    m_key = key;
    m_map.m_df->locate(index, key, beginLookup());
  }

  void lookup(ZuDateTime time) {
    m_time = time;
    m_map.m_df->locateTime(time, beginLookup());
  }

  void located(Offset end, LocateResult result) {
    m_pending = false;
    if (result.type()) { finish(ZuMv(result.p<1>())); return; }
    // A historical edit can restart the lookup. Ordinary appends must not
    // extend a finite read while the index block is loading.
    if (m_revision != m_map.m_df->m_revision) m_end = m_map.m_df->count();
    auto first = result.p<0>();
    if (first == end) { m_context.next = m_end; finish(); return; }
    start(first, end);
  }

  void start(Offset first, Offset lookupEnd = MaxOffset) {
    auto &frame = *m_map.m_df;
    if (!frame.opened()) { finish(frame.reopenError()); return; }
    if (frame.needsRepair()) {
      finish(ZeEXCEPT(Error, "Zdf", "dataframe requires repair"));
      return;
    }
    if (frame.m_editing) {
      frame.m_waiting.push(TaskFn{[self = ZmRef{this}, first, lookupEnd] {
	self->start(first, lookupEnd);
      }});
      return;
    }
    const auto &list = frame.seriesList();
    if (lookupEnd == MaxOffset) m_end = frame.count();
    m_revision = frame.m_revision;
    m_reads.size(m_map.m_selection.length());
    for (auto index : m_map.m_selection) {
      if (first < list[index].retained()) first = list[index].retained();
      m_reads.push(ReadSeries{index, SeriesBuffer{}});
    }
    // The retained range must still contain a physical key for a lookup.
    m_context.next = first >= lookupEnd ? m_end : first;
    m_context.inRows = m_context.next < m_end ? m_end - m_context.next : 0;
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
    if (!m_context.outRows && (m_index != NoSeries || *m_time) &&
	m_revision != frame.m_revision) {
      m_pending = false;
      m_batch.null();
      m_reads.clear();
      m_context = {};
      if (m_index != NoSeries) lookup(m_index, m_key);
      else lookup(m_time);
      return;
    }
    m_revision = frame.m_revision;
    m_context.next = result.next - result.outRows;
    for (unsigned i = 0; i < result.outRows; ++i) {
      if (!frame.opened()) { finish(frame.reopenError()); return; }
      if (frame.needsRepair() || frame.m_editing || m_revision != frame.m_revision) break;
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
  Offset		m_revision;
  Offset		m_end;
  Offset		m_left;
  ScanFn		m_fn;
  DFReadFn		m_done;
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
  ZfVSchema *schema, Offset first, Offset count, ScanFn fn, DFReadFn done)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, NoSeries, count, ZuMv(fn), ZuMv(done)};
  if (reader->validate()) reader->start(first);
}

void DataFrame::read(
  ZfVSchema *schema, Offset first, Offset count, ObjectFn fn,
  DFReadFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate()) reader->start(first);
}

void DataFrame::readBy(
  ZfVSchema *schema, SeriesIndex index, SeriesValue key, Offset count,
  ObjectFn fn, DFReadFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate())
    reader->lookup(index, key);
}

void DataFrame::readTime(
  ZfVSchema *schema, ZuDateTime time, Offset count, ObjectFn fn,
  DFReadFn done, SeriesIndex external)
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

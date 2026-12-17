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
    if (!(field->props & Prop::Series())) continue;
    auto props = field->props | field->type->props;
    auto delta = bool(props & Prop::Delta());
    auto delta2 = bool(props & Prop::Delta2());
    if (delta && delta2) return fieldError(field->id, "conflicting delta codecs");
    SeriesInfo info;
    info.field = field;
    info.slot = i;
    switch (field->type->code) {
      case TC::Int8: case TC::UInt8:
      case TC::Int16: case TC::UInt16:
      case TC::Int32: case TC::UInt32:
      case TC::Int64: case TC::UInt64:
      case TC::Int128: case TC::UInt128:
	info.codec = delta2 ? Codec::IntDelta2 : delta ? Codec::IntDelta : Codec::Int;
	break;
      case TC::Decimal:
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
      case TC::Time:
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

template <unsigned Code> void DataFrame::Mapping::bindField(Field &entry)
{
  if constexpr (Code == TC::Time || Code == TC::Float ||
      Code == TC::Decimal || Code == TC::String || Code == TC::Bytes ||
      Code == TC::Int8 || Code == TC::UInt8 ||
      Code == TC::Int16 || Code == TC::UInt16 ||
      Code == TC::Int32 || Code == TC::UInt32 ||
      Code == TC::Int64 || Code == TC::UInt64 ||
      Code == TC::Int128 || Code == TC::UInt128) {
#define ZdfFieldGetter(code, type, fn) \
    if constexpr (Code == TC::code) entry.readable = bool(entry.field->get.get_.fn);
    ZfVField_Codes(ZdfFieldGetter)
#undef ZdfFieldGetter
    if constexpr (Code != TC::Time && Code != TC::UInt128 &&
	Code != TC::String && Code != TC::Bytes)
      entry.get = [](const Field &f, const void *o) -> SeriesValue {
	auto value = f.field->get.get<Code>(o, f.slot);
	if constexpr (Code == TC::Decimal || Code == TC::Float)
	  return value;
	else
	  return ZuNull(value) ? ZuCmp<int128_t>::null() : int128_t(value);
      };
    entry.set = [](const Field &f, void *o, SeriesValue v, ZuTime time) {
      if constexpr (Code == TC::Time) {
	f.field->set.set<Code>(o, f.slot, time);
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
  for (unsigned i = 0; i < candidate.length(); ++i) {
    auto &c = candidate[i];
    auto index = project ? df->seriesIndex(c.field->id) :
      i + unsigned(time != NoSeries && i >= time);
    if (!writing && index < list.length() && c.field->type->code == TC::String &&
	list[index].field->type->code == TC::String) c.codec = list[index].codec;
    if (index >= list.length() || !DataFrame::compatible(list[index], c)) {
      m_error = fieldError(c.field->id, "incompatible tuple field");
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
      if (!writing) m_selection.push(time);
    }
    if (writing ? !field.readable : !c.field->writable) {
      m_error = fieldError(
	c.field->id, writing ? "missing field getter" : "missing field setter");
      return;
    }
    if (writing && c.field->type->code == TC::UInt128) m_checkedFields.push(m_fields.length());
    m_fields.push(field);
    if (!writing) m_selection.push(index);
  }
  if (time == candidate.length()) {
    m_fields.push(Field{});
    if (!writing) m_selection.push(time);
  }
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

DFWriter::DFWriter(
  DataFrame::Mapping map, DataFrame::TimeFn timeFn,
  DataFrame::ReadyFn ready, ErrorFn error) :
  m_map{ZuMv(map)}, m_timeFn{ZuMv(timeFn)}, m_ready{ZuMv(ready)}, m_error{ZuMv(error)} { }

bool DFWriter::start()
{
  const auto &list = m_map.m_df->seriesList();
  for (unsigned j = 0; j < list.length(); ++j) {
    const auto &info = list[j];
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
	  const WriterRef &writer, DeliveryPins &pins, BlkData *&row) -> SeriesValue
	{
	  return writer.p<Ref>()->written(pins, row);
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
      stop();
      return false;
    }
  }
  if (m_direct) m_staging.length(m_direct.length());
  else if (!m_labels) m_checkedValues.length(m_map.checkedFields().length(), false);
  m_pending = m_writers.length();
  for (unsigned j = 0; j < list.length() && !m_stopped; ++j) {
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
  const auto &df = *m_map.m_df;
  const auto &info = df.seriesList()[index];
  fail(ZeEXCEPT(Error, "Zdf", ([
    key = df.m_encodedKey, field = FrameString{info.field->id}, event = ZuMv(event)
  ](auto &s) {
    s << key << ": " << field << ": " << event;
  })));
}

bool DFWriter::write(const ZfVSchema *schema, const void *tuple)
{
  if (m_stopped || m_inserting || m_stopRequested || m_failed) return false;
  ZmRef<DFWriter> self{this};
  if (schema != m_map.m_schema || !tuple) {
    fail(ZeEXCEPT(Error, "Zdf", "tuple schema does not match writer schema"));
    return false;
  }
  auto df = m_map.m_df.ptr();
  ZmAssert(df->invoked());
  if (!df->opened()) { fail(df->reopenError()); return false; }
  if (df->m_writing) return false;
  const auto offset = df->count();
  if (m_labels || m_direct) {
    df->m_writing = true;
    auto values = ZtScratch(Values, m_writers.length());
    auto error = prepare(tuple, offset, values, m_staging);
    if (!error) error = appendTuple(offset, values);
    const bool notify = !error && df->following();
    DeliveryPins pins;
    auto data = ZtScratch(DirectSlots, notify && m_direct ? m_writers.length() : 0);
    if (notify && m_direct) bindDirect(values, pins, data, offset);
    clearLabels(notify ? &values : nullptr);
    df->m_writing = false;
    if (error) {
      if (!m_stopped) fail(ZuMv(error));
      return false;
    }
    if (notify) df->notify(offset, values, data);
    return true;
  }
  auto external = m_timeFn ? m_timeFn(tuple) : ZuTime{};
  if (m_stopped) return false;
  df->m_writing = true;
  const auto &checked = m_map.checkedFields();
  for (unsigned j = 0; j < checked.length(); ++j) {
    const auto i = checked[j];
    const auto &f = m_map.m_fields[i];
    const auto raw = f.field->get.get<TC::UInt128>(tuple, f.slot);
    if (m_stopped) {
      df->m_writing = false;
      return false;
    }
    if (raw == ZuCmp<uint128_t>::null()) {
      m_checkedValues[j] = ZuCmp<int128_t>::null();
    } else if (raw > uint128_t(ZuCmp<int128_t>::maximum())) {
      df->m_writing = false;
      fail(i, ZeEXCEPT(Error, "Zdf", ([offset](auto &s) {
	s << "UInt128 exceeds the integer series range at offset " << offset;
      })));
      return false;
    } else {
      m_checkedValues[j] = int128_t(raw);
    }
  }
  const bool notify = df->m_readers;
  auto tupleValues = ZtScratch(Values, notify ? m_writers.length() : 0);
  bool ok = true;
  unsigned i = 0, j = 0;
  auto nextChecked = checked ? checked[0] : NoSeries;
  for (; i < m_map.m_fields.length() && !m_stopped; ++i) {
    const auto &f = m_map.m_fields[i];
    const auto &info = df->seriesList()[i];
    SeriesValue value;
    if (i == nextChecked) {
      value = m_checkedValues[j++];
      nextChecked = j < checked.length() ? checked[j] : NoSeries;
    } else if (info.codec == DataFrame::Codec::Time) {
      auto time = f.field ? f.field->get.get<TC::Time>(tuple, f.slot) : external;
      if (m_stopped) break;
      if (!appendTime(i, time, notify ? &value : nullptr)) {
	df->m_writing = false;
	appendError(i, offset);
	return false;
      }
      if (notify) tupleValues.push(ZuMv(value));
      continue;
    } else {
      value = f.get(f, tuple);
    }
    if (m_stopped) break;
    if (ok) {
      // Writer::write holds its own reference across callbacks that can stop this writer.
      const auto &writer = m_writers[i];
      ok = writer.write(writer.ref, value);
    }
    if (!ok) {
      df->m_writing = false;
      appendError(i, offset);
      return false;
    }
    if (notify) tupleValues.push(ZuMv(value));
  }
  df->m_writing = false;
  if (i != m_map.m_fields.length()) return false;
  if (notify) df->notify(offset, tupleValues);
  return true;
}

// Reflected getters can reuse scratch on the next call.
Event DFWriter::prepare(const void *tuple, Offset offset, Values &values, DirectInputs &direct)
{
  const auto &df = m_map.frame();
  const auto &list = df.seriesList();
  const auto external = m_timeFn ? m_timeFn(tuple) : ZuTime{};
  auto cancelled = [this] { return m_stopped || m_stopRequested || m_failed; };
  unsigned next = 0, nextDirect = 0;
  for (unsigned i = 0, n = list.length(); i < n && !cancelled(); ++i) {
    const auto &info = list[i];
    const auto &f = m_map.field(i);
    SeriesValue value;
    if (info.codec == DataFrame::Codec::Time) {
      auto time = f.field ? f.field->get.get<TC::Time>(tuple, f.slot) : external;
      int64_t nsec;
      if (!info.series.p<ZmRef<TimeSeries>>()->timeOffset(time, nsec))
	return fieldError(info.field->id, "invalid timestamp offset");
      value = TimeSeries::decimalOffset(nsec);
    } else if (f.field->type->code == TC::UInt128) {
      auto raw = f.field->get.get<TC::UInt128>(tuple, f.slot);
      if (raw == ZuCmp<uint128_t>::null()) value = ZuCmp<int128_t>::null();
      else if (raw <= uint128_t(ZuCmp<int128_t>::maximum())) value = int128_t(raw);
      else return ZeEXCEPT(Error, "Zdf", ([
	field = FrameString{info.field->id}, offset
      ](auto &s) {
	s << field << ": UInt128 exceeds the integer series range at offset " << offset;
      }));
    } else if (info.codec == DataFrame::Codec::Sym) {
      auto text = f.field->get.get<TC::String>(tuple, f.slot);
      if (cancelled()) break;
      auto &label = m_labels[next++].pending;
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
	auto span = f.field->get.get<TC::String>(tuple, f.slot);
	bytes = {reinterpret_cast<const uint8_t *>(span.data()), span.length()};
      } else {
	bytes = f.field->get.get<TC::Bytes>(tuple, f.slot);
      }
      if (cancelled()) break;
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
    } else {
      value = f.get(f, tuple);
      if (value.is<ZuDecimal>()) {
	auto decimal = value.p<ZuDecimal>();
	if (*decimal && !ZuDecimal::valid(decimal.value))
	  return fieldError(info.field->id, "decimal out of range");
      }
    }
    values.push(ZuMv(value));
  }
  if (cancelled()) return ZeEXCEPT(Error, "Zdf", "writer closed during tuple validation");
  if (!df.opened()) return df.reopenError();
  return {};
}

Event DFWriter::commitLabels()
{
  for (auto &label : m_labels) {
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
  for (unsigned i = 0, n = values.length(); i < n; ++i) {
    if (m_stopped) return ZeEXCEPT(Error, "Zdf", "writer closed during append");
    const auto &writer = m_writers[i];
    if (!writer.write(writer.ref, values[i])) {
      const auto field = m_map.frame().seriesList()[i].field;
      return ZeEXCEPT(Error, "Zdf", ([id = FrameString{field->id}, offset](auto &s) {
	s << id << ": tuple append failed at offset " << offset;
      }));
    }
  }
  if (m_stopped) return ZeEXCEPT(Error, "Zdf", "writer closed during append");
  return {};
}

void DFWriter::bindDirect(Values &values, DeliveryPins &pins, DirectSlots &data, Offset offset)
{
  const auto &list = m_map.frame().seriesList();
  data.length(values.length(), false);
  for (auto &row : data) row = nullptr;
  for (const auto &field : m_direct) {
    auto i = field.index;
    if (offset >= list[i].start)
      values[i] = field.bind(m_writers[i].ref, pins, data[i]);
  }
}

bool DFWriter::appendTime(unsigned i, ZuTime time, SeriesValue *value)
{
  if (m_stopped) return false;
  auto &info = m_map.m_df->seriesList()[i];
  int64_t offset;
  if (!info.series.p<ZmRef<TimeSeries>>()->timeOffset(time, offset)) return false;
  if (value) *value = TimeSeries::decimalOffset(offset);
  using TimeWriter = Writer<DeltaDecoder<DecimalDecoder>>;
  return m_writers[i].ref.p<ZmRef<TimeWriter>>()->writeTime(offset);
}

void DFWriter::appendError(unsigned i, Offset offset)
{
  const auto &df = *m_map.m_df;
  fail(ZeEXCEPT(Error, "Zdf", ([
    key = df.m_encodedKey, field = FrameString{df.seriesList()[i].field->id}, offset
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
  Insert(DFWriter *writer, Offset rank, bool append, InsertFn fn) :
    m_writer{writer}, m_rank{rank}, m_fn{ZuMv(fn)}, m_append{append} { }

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
	m_index = 0;
      }
      if (m_phase == Apply && m_index < list.length()) {
	apply(list[m_index]);
	continue;
      }
      if (!m_starts) { finish(m_rank + 1); break; }
      m_phase = Catalog;
      m_pending = true;
      frame().saveStarts(m_starts, [
	self = ZmRef{this}
      ](bool saved) {
	if (saved) self->finish(self->m_rank + 1);
	else self->fail(ZeEXCEPT(Error, "Zdf", "saving inserted series starts failed"));
      });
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
    if (inPrefix) {
      if (!m_starts) {
	m_starts.size(frame().seriesList().length());
	for (const auto &entry : frame().seriesList()) m_starts.push(entry.start);
      }
      m_starts[m_index] = implicit ? info.start + 1 : m_rank;
    }
    if (implicit) { ++m_index; return; }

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
	++self->m_changed;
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
    if (m_changed || m_phase == Catalog) frame().editFailed(event);
    finish(ZuMv(event));
  }

  void finish(LocateResult result) {
    m_phase = Done;
    auto &df = frame();
    const bool notify = m_append && !result.type() && df.following();
    m_writer->clearLabels(notify ? &m_values : nullptr);
    if (!result.type() && m_starts)
      for (unsigned i = 0; i < m_starts.length(); ++i)
	df.editSeries()[i].start = m_starts[i];
    DeliveryPins pins;
    auto data = ZtScratch(DirectSlots, notify && m_writer->m_direct ? m_values.length() : 0);
    if (notify && m_writer->m_direct) m_writer->bindDirect(m_values, pins, data, m_rank);
    df.m_writing = false;
    m_writer->m_inserting = false;
    if (notify) df.notify(m_rank, m_values, data);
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
  DirectInputs		m_direct;
  Starts		m_starts;
  Adjacent		m_neighbors;
  unsigned		m_index = 0;
  unsigned		m_changed = 0;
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
  if (m_stopped || m_inserting || m_stopRequested || m_failed || m_pending || df.m_writing ||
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
  m_inserting = true;
  ZmRef<Insert> insert = new Insert{this, rank, rank == end, ZuMv(fn)};
  insert->start(tuple);
}

Event DataFrame::Mapping::populate(
  ZuSpan<const ReadSeries> inputs, unsigned pos, ZuSpan<const SeriesValue> live,
  void *object, ZuTime &external) const
{
  for (unsigned i = 0; i < m_fields.length(); ++i) {
    const auto &field = m_fields[i];
    const auto &info = m_df->seriesList()[inputs[i].p<0>()];
    auto value = ReadBatch::value(inputs[i], pos, live);
    ZuTime time;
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
    ScanFn fn, ReadDoneFn done) :
    m_map{df, schema, false, time}, m_left{count}, m_fn{ZuMv(fn)}, m_done{ZuMv(done)} { }

  bool validate() {
    if (!m_map.m_error && m_fn) return true;
    m_done(!!m_map.m_error ? ZuMv(m_map.m_error) :
      ZeEXCEPT(Error, "Zdf", "missing tuple callback"));
    return false;
  }

  void located(Offset end, LocateResult result) {
    if (result.type()) { m_done(ZuMv(result.p<1>())); return; }
    auto first = result.p<0>();
    if (first == end) { m_done(ReadRange{0, end}); return; }
    start(first, end);
  }

  void start(Offset first, Offset end = MaxOffset) {
    const auto &list = m_map.m_df->seriesList();
    m_reads.size(m_map.m_selection.length());
    for (auto index : m_map.m_selection) {
      if (auto tail = list[index].end(); tail < end) end = tail;
      m_reads.push(ReadSeries{index, SeriesBuffer{}});
    }
    m_next = first == MaxOffset ? end : first;
    m_end = end;
    m_batch.init(m_reads, [&list](SeriesIndex index) { return list[index].valueType(); });
    pump();
  }

private:
  void pump() {
    if (m_pumping) return;
    m_pumping = true;
    while (m_done && !m_pending) {
      auto &df = *m_map.m_df;
      Offset available = m_next < m_end ? m_end - m_next : 0;
      if (available > m_left) available = m_left;
      unsigned n = available < ReadBatch::Size ? unsigned(available) : ReadBatch::Size;
      ReadBatch::resize(m_reads, n);
      m_pending = true;
      df.readUntil(m_next, m_end, m_reads, [self = ZmRef{this}, n](ReadResult result) {
	self->loaded(ZuMv(result), n);
      }, m_batch);
    }
    m_pumping = false;
  }

  void loaded(ReadResult result, unsigned n) {
    if (result.type()) {
      auto fn = ZuMv(m_done);
      fn(ZuMv(result));
      return;
    }
    auto [filled, next] = result.p<0>();
    for (unsigned i = 0; i < filled; ++i) {
      if (!m_map.m_df->opened()) break;
      auto object = ZfLocal(m_map.m_schema);
      ZuTime time;
      auto error = m_map.populate(m_reads, i, {}, object.ptr(), time);
      if (!error) error = m_fn(next - filled + i, time, object.ptr());
      if (error) {
	auto fn = ZuMv(m_done);
	fn(ZuMv(error));
	return;
      }
    }
    if (!m_map.m_df->opened()) {
      auto fn = ZuMv(m_done);
      fn(m_map.m_df->reopenError());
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

  Mapping		m_map;
  Offset		m_next;
  Offset		m_end;
  Offset		m_left;
  Offset		m_filled = 0;
  ScanFn		m_fn;
  ReadDoneFn		m_done;
  ReadBatch		m_batch;
  ReadSet		m_reads;
  bool			m_pending = false;
  bool			m_pumping = false;
};

static DataFrame::ScanFn scanFn(DataFrame::ObjectFn fn)
{
  if (!fn) return {};
  return [fn = ZuMv(fn)](Offset offset, ZuTime time, const void *object) {
    fn(offset, time, object);
    return Event{};
  };
}

void DataFrame::scan(
  ZfVSchema *schema, Offset first, Offset count, ScanFn fn, ReadDoneFn done)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, NoSeries, count, ZuMv(fn), ZuMv(done)};
  if (reader->validate()) reader->start(first);
}

void DataFrame::read(
  ZfVSchema *schema, Offset first, Offset count, ObjectFn fn,
  ReadDoneFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate()) reader->start(first);
}

void DataFrame::readBy(
  ZfVSchema *schema, SeriesIndex index, SeriesValue key, Offset count,
  ObjectFn fn, ReadDoneFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate())
    locate(index, ZuMv(key), {reader, ZmFnPtr<&ReadContext::located>{}});
}

void DataFrame::readTime(
  ZfVSchema *schema, ZuTime time, Offset count, ObjectFn fn,
  ReadDoneFn done, SeriesIndex external)
{
  ZmAssert(invoked());
  ZmRef<ReadContext> reader =
    new ReadContext{this, schema, external, count, scanFn(ZuMv(fn)), ZuMv(done)};
  if (reader->validate())
    locateTime(time, {reader, ZmFnPtr<&ReadContext::located>{}});
}

FollowCtrl::DeliverFn DataFrame::deliverFn(Mapping &map, ObjectFn fn)
{
  if (!fn || map.m_error) return {};
  return [map = ZuMv(map), fn = ZuMv(fn)](
    FollowCtrl &ctrl, Offset offset, unsigned i, ZuSpan<const SeriesValue> live
  ) {
    auto object = ZfLocal(map.m_schema);
    ZuTime time;
    if (auto error = map.populate(ctrl.m_selection, i, live, object.ptr(), time); !!error)
      ctrl.fail(ZuMv(error));
    else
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
  ZfVSchema *schema, ZuTime time, ObjectFn fn, CaughtUpFn caughtUp,
  ErrorFn error, SeriesIndex external)
{
  Mapping map{this, schema, false, external};
  auto selection = ZuMv(map.m_selection);
  return followTime_(time,
    new FollowCtrl{this, selection, deliverFn(map, ZuMv(fn))}, ZuMv(caughtUp), ZuMv(error));
}

} // namespace Zdf

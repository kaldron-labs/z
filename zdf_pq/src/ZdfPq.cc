//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZdfPq.hh>

#include <zof/ZuSort.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZdfStore.hh>

#include "ZdfPqWire.hh"

namespace ZdfPq {

namespace TC = ZfFieldTC;
namespace Prop = ZfVFieldProp;
using namespace Zdf;

namespace Role { enum { Time, ID, Constant, Series }; }

struct Binding {
  unsigned	source;
  unsigned	role;
  unsigned	code;
};

class Import : public ZmHeap<Import>, public ZmObject {
friend inline ZuStringT<"ZdfPq.Import"> ZmHeapID(Import *);

  using Layout = ZtArray<Binding, ZtArrayHeapID<"ZdfPq.Layout">>;
  using Slots = ZtArray<unsigned, ZtArrayHeapID<"ZdfPq.ConstantSlots">>;

public:
  Import(Store &store, LoadOptions options, LoadFn done) :
    m_store{store}, m_options{ZuMv(options)}, m_done{ZuMv(done)} { }

  void start(const Zi::Path &path) {
    if (auto e = m_reader.open(path); !!e) { finish(ZuMv(e)); return; }
    if (auto e = map(); !!e) { finish(ZuMv(e)); return; }
    if (advance()) open();
  }

private:
  static Event error(ZuCSpan name, const char *why) {
    return ZeEXCEPT(Error, "ZdfPq", ([field = FrameString{name}, why](auto &s) {
      if (field) s << field << ": ";
      s << why;
    }));
  }

  static bool isSeries(const Binding &b) {
    return b.role == Role::Time || b.role == Role::Series;
  }

  static unsigned type(const Field &field, unsigned role) {
    switch (role) {
      case Role::ID:
	return field.logical == Logical::String ? TC::String : TC::N;
      case Role::Time:
	if (field.physical == Physical::Int64 &&
	    (field.logical == Logical::Timestamp || field.logical == Logical::None ||
	     (field.logical == Logical::Integer && field.bitWidth == 64 && field.isSigned)))
	  return TC::Time;
	return TC::N;
    }
    switch (field.logical) {
      case Logical::String: return role == Role::Constant ? TC::String : TC::N;
      case Logical::Decimal: return TC::Decimal;
      case Logical::Integer: return field.isSigned ? TC::Int128 : TC::UInt128;
      case Logical::None:
	switch (field.physical) {
	  case Physical::Int32: case Physical::Int64: return TC::Int128;
	  case Physical::Float: case Physical::Double: return TC::Float;
	}
    }
    return TC::N;
  }

  Event map() {
    auto fields = m_reader.fields();
    if (!m_options.id || !m_options.time || m_options.id == m_options.time)
      return error({}, "distinct ID and time fields are required");
    m_layout.size(fields.length());
    unsigned constants = 0;
    for (unsigned i = 0; i < fields.length(); ++i) {
      const auto &field = fields[i];
      unsigned role = Role::Series;
      if (field.name == m_options.id) {
	role = Role::ID;
	m_id = i;
      } else if (field.name == m_options.time) {
	role = Role::Time;
	m_time = i;
      } else {
	for (const auto &name : m_options.constants)
	  if (name == field.name) { role = Role::Constant; ++constants; break; }
      }
      auto code = type(field, role);
      if (code == TC::N) {
	m_row.field = field.name;
	return error(field.name, "unsupported field for its dataframe role");
      }
      m_layout.push(Binding{i, role, code});
    }
    if (m_id == Missing || m_time == Missing || constants != m_options.constants.length())
      return error({}, "missing or repeated ID, time or constant mapping");
    ZuSort(m_layout.data(), m_layout.length(), [fields](const Binding &l, const Binding &r) {
      if (l.role != r.role) return l.role < r.role ? -1 : 1;
      return ZuCmp<ZuCSpan>::cmp(fields[l.source].name, fields[r.source].name);
    });
    return {};
  }

  bool configure(const DataFrame *existing) {
    m_tuple = nullptr;
    m_schema = ZfFactory{};
    m_order.length(0);
    auto fields = m_reader.fields();
    if (existing) for (const auto field : existing->schema()->fields) {
      const Binding *input = nullptr;
      for (const auto &b : m_layout)
	if (fields[b.source].name == field->id) { input = &b; break; }
      if (!input) {
	finish(error(field->id, "stored field is missing"), field->id);
	return false;
      }
      auto props = field->props | field->type->props;
      bool series = props & Prop::Series();
      bool id = !series && (field->keys & 1);
      if ((props & (Prop::Enum() | Prop::Flags())) ||
	  input->code != field->type->code || series != isSeries(*input) ||
	  id != (input->role == Role::ID) ||
	  (input->role == Role::Time && !(props & Prop::Index()))) {
	finish(error(field->id, "incompatible stored field"), field->id);
	return false;
      }
      auto type = m_schema.addType(field->type->code, field->type->props);
      auto dest = m_schema.addField(type, field->id, field->props);
      dest->keys = field->keys;
      m_order.push(*input);
    }
    for (const auto &b : m_layout) {
      bool present = false;
      for (const auto &current : m_order)
	if (current.source == b.source) { present = true; break; }
      if (present) continue;
      auto type = m_schema.addType(b.code);
      ZfVFieldProp::T props = 0;
      if (isSeries(b)) props |= Prop::Series();
      if (b.role == Role::Time) props |= Prop::Index();
      auto dest = m_schema.addField(type, fields[b.source].name, props);
      if (b.role == Role::ID) dest->keys = 1;
      m_order.push(b);
    }
    m_schema.finish();
    m_tuple = ZuPtr<ZfVTuple>{static_cast<ZfVTuple *>(m_schema.alloc())};
    return true;
  }

  bool advance() {
    m_knownKey = false;
    auto next = m_reader.next(m_row);
    if (next.type()) { finish(ZuMv(next.p<Event>())); return false; }
    if (!next.p<bool>()) { finish(); return false; }
    const auto &id = m_row.cells[m_id];
    auto idName = m_reader.fields()[m_id].name;
    if (!id.is<ZuCSpan>() || !id.p<ZuCSpan>()) {
      finish(error(idName, "missing frame ID"), idName);
      return false;
    }
    if (m_key.name != id.p<ZuCSpan>()) m_key.name = FrameString{id.p<ZuCSpan>()};
    m_knownKey = true;
    const auto &time = m_row.cells[m_time];
    auto timeName = m_reader.fields()[m_time].name;
    if (!time.is<int128_t>()) {
      finish(error(timeName, "missing event time"), timeName);
      return false;
    }
    m_timeValue = ZuTime{ZuTime::Nano{int64_t(time.p<int128_t>())}};
    return true;
  }

  void open() {
    m_store.openDF(m_key, [self = ZmRef{this}](ZmRef<DataFrame> frame) mutable {
      if (!self->configure(frame.ptr())) return;
      if (frame && !self->validTime(*frame)) return;
      self->fill(false);
      if (frame) {
	self->bindConstants(*frame);
	if (!self->matchConstants(*frame)) return;
      }
      frame = nullptr;
      self->m_constantsFilled = true;
      auto epoch = self->m_options.epoch;
      if (!epoch.type()) epoch = ZuTime{int64_t(1577836800)};
      self->m_store.openDF(
	self->m_key, self->m_options.version, &self->m_schema,
	OpenMode::CreateIfMissing, epoch, self->m_tuple.ptr(),
	[self](ZmRef<DataFrame> df) { self->prepare(ZuMv(df)); });
    });
  }

  bool validTime(const DataFrame &frame) {
    auto index = frame.seriesIndex(m_options.time);
    auto time = frame.series<TimeSeries>(index);
    int64_t offset;
    if (time && time->timeOffset(m_timeValue, offset)) return true;
    finish(ZeEXCEPT(Error, "ZdfPq", ([
      time = m_timeValue, epoch = frame.epoch()
    ](auto &s) {
      s << "event time " << time << " is outside the frame offset range at epoch " << epoch;
    })), m_options.time);
    return false;
  }

  void fill(bool series) {
    auto fields = m_reader.fields();
    for (unsigned i = 0; i < m_order.length(); ++i) {
      const auto &b = m_order[i];
      if (series != isSeries(b)) continue;
      const auto &cell = m_row.cells[b.source];
      const auto &set = m_schema.fields[i]->set;
      switch (b.code) {
	case TC::Time:
	  set.set<TC::Time>(m_tuple.ptr(), i, m_timeValue);
	  break;
	case TC::String:
	  set.set<TC::String>(m_tuple.ptr(), i,
	    cell.is<ZuCSpan>() ? cell.p<ZuCSpan>() : ZuCSpan{});
	  break;
	case TC::Int128:
	  set.set<TC::Int128>(m_tuple.ptr(), i,
	    cell.is<int128_t>() ? cell.p<int128_t>() : ZuCmp<int128_t>::null());
	  break;
	case TC::UInt128:
	  set.set<TC::UInt128>(m_tuple.ptr(), i,
	    cell.is<int128_t>() ? uint128_t(cell.p<int128_t>()) : ZuCmp<uint128_t>::null());
	  break;
	case TC::Float:
	  set.set<TC::Float>(m_tuple.ptr(), i,
	    cell.is<double>() && !ZuNull(cell.p<double>()) ? cell.p<double>() :
	      ZuCmp<double>::null());
	  break;
	case TC::Decimal: {
	  ZuDecimal decimal;
	  if (cell.is<int128_t>()) {
	    decimal = ZuDecimal::fromScaled(cell.p<int128_t>(), fields[b.source].scale);
	    if (!*decimal) {
	      auto name = fields[b.source].name;
	      ++m_report.conversionErrors;
	      if (m_options.diagnostic)
		m_options.diagnostic(issue(
		  error(name, "decimal conversion lost range or precision"), name));
	    }
	  }
	  set.set<TC::Decimal>(m_tuple.ptr(), i, decimal);
	} break;
      }
    }
  }

  bool equal(const ZfVTuple *constants, unsigned i, unsigned j) const {
    const auto &field = *m_schema.fields[i];
    const auto &stored = *constants->schema->fields[j];
    return ZuSwitch::dispatch<TC::N>(field.type->code, [
      this, &field, &stored, i, j, constants
    ](auto code) {
      if constexpr (code == TC::String || code == TC::Int128 || code == TC::UInt128 ||
	  code == TC::Decimal || code == TC::Float) {
	auto a = field.get.get<code>(m_tuple.ptr(), i);
	auto b = stored.get.get<code>(constants, j);
	if constexpr (code == TC::String)
	  return a == b && bool(a.data()) == bool(b.data());
	else if constexpr (code == TC::Float)
	  return (ZuNull(a) && ZuNull(b)) ||
	    ZuPun<double, uint64_t>(a).out == ZuPun<double, uint64_t>(b).out;
	else
	  return (ZuNull(a) && ZuNull(b)) || a == b;
      } else {
	return false;
      }
    });
  }

  bool matchConstants(const DataFrame &frame) {
    auto constants = frame.constants();
    for (unsigned i = 0; i < m_order.length(); ++i) {
      if (m_order[i].role != Role::Constant) continue;
      auto slot = m_constSlots[i];
      if (slot != Missing && equal(constants, i, slot)) continue;
      auto name = m_schema.fields[i]->id;
      finish(error(name, "frame constant changed"), name);
      return false;
    }
    return true;
  }

  void bindConstants(const DataFrame &frame) {
    m_constSlots.length(0);
    const auto constants = frame.constants();
    for (unsigned i = 0; i < m_order.length(); ++i) {
      unsigned slot = Missing;
      if (m_order[i].role == Role::Constant && constants) {
	auto fields = constants->schema->fields;
	for (unsigned j = 0; j < fields.length(); ++j)
	  if (fields[j]->id == m_schema.fields[i]->id) { slot = j; break; }
      }
      m_constSlots.push(slot);
    }
  }

  void prepare(ZmRef<DataFrame> frame) {
    if (!frame) { finish(error({}, "cannot open compatible dataframe")); return; }
    m_frame = ZuMv(frame);
    bindConstants(*m_frame);
    if (!validTime(*m_frame) || !matchConstants(*m_frame)) return;
    auto binding = m_frame->bind(static_cast<ZfVSchema *>(&m_schema));
    if (!binding->write({}, [
      self = ZmRef{this}
    ](ZmRef<DFWriter> writer) { self->ready(ZuMv(writer)); }, [
      self = ZmRef{this}
    ](Event e) { self->writerError(ZuMv(e)); }))
      finish(error({}, "dataframe writer is already in use"));
  }

  void ready(ZmRef<DFWriter> writer) {
    m_writer = ZuMv(writer);
    m_tail = {};
    const auto end = m_frame->count();
    auto index = m_frame->seriesIndex(m_options.time);
    auto start = m_frame->start(index);
    if (end <= start) { pump(); return; }
    auto series = m_frame->series<TimeSeries>(index);
    series->read(end - start - 1, {&m_tailOffset, 1}, [
      self = ZmRef{this}, series
    ](ReadResult result) {
      if (result.type()) { self->finish(ZuMv(result.p<Event>())); return; }
      if (result.p<ReadRange>().filled != 1) {
	self->finish(error(self->m_options.time, "cannot read frame tail"), self->m_options.time);
	return;
      }
      self->m_tail = series->time(self->m_tailOffset);
      self->pump();
    });
  }

  void pump() {
    for (unsigned n = 0; n < Batch; ++n) {
      if (!!m_report.issue.event) { finish(); return; }
      if (!validTime(*m_frame)) return;
      if (!m_constantsFilled) fill(false);
      m_constantsFilled = false;
      if (!matchConstants(*m_frame)) return;
      fill(true);
      if (*m_tail && m_timeValue < m_tail) { late(); return; }
      ++m_report.rowsSubmitted;
      ++m_pending;
      m_sentGroup = m_row.group;
      m_sentRow = m_row.index;
      if (!m_writer->write(&m_schema, m_tuple.ptr())) {
	finish(error({}, "dataframe rejected row"));
	return;
      }
      m_tail = m_timeValue;
      if (!advance() || !sameFrame()) return;
    }
    m_frame->run([self = ZmRef{this}] { self->pump(); });
  }

  bool sameFrame() {
    if (m_frame->frameKey().name == m_key.name) return true;
    drain([self = ZmRef{this}] {
      if (!!self->m_report.issue.event) self->complete();
      else self->open();
    });
    return false;
  }

  void late() {
    m_frame->locateTime(m_timeValue, [
      self = ZmRef{this}
    ](Offset, LookupResult result) {
      if (result.type()) { self->finish(ZuMv(result.p<Event>())); return; }
      if (!!self->m_report.issue.event) { self->finish(); return; }
      ++self->m_report.rowsSubmitted;
      ++self->m_pending;
      self->m_sentGroup = self->m_row.group;
      self->m_sentRow = self->m_row.index;
      self->m_writer->insertAt(result.p<Offset>(), &self->m_schema, self->m_tuple.ptr(), [
	self
      ](LookupResult inserted) {
	if (inserted.type()) { self->finish(ZuMv(inserted.p<Event>())); return; }
	self->m_report.rowsCompleted += self->m_pending;
	self->m_pending = 0;
	if (self->advance() && self->sameFrame())
	  self->m_frame->run([self] { self->pump(); });
      });
    });
  }

  LoadIssue issue(Event event, ZuCSpan field) const {
    return {ZuMv(event), m_knownKey ? m_key : FrameKey{},
      FrameString{field ? field : m_row.field}, m_row.index, m_row.group};
  }

  void writerError(Event event) {
    if (!m_report.issue.event) {
      if (m_pending)
	m_report.issue = {ZuMv(event), m_frame->frameKey(), {}, m_sentRow, m_sentGroup};
      else
	m_report.issue = issue(ZuMv(event), {});
    }
    if (!m_writer) finish();
  }

  void finish(Event event = {}, ZuCSpan field = {}) {
    if (!!event && !m_report.issue.event) m_report.issue = issue(ZuMv(event), field);
    if (!m_writer) { complete(); return; }
    drain([self = ZmRef{this}] { self->complete(); });
  }

  void drain(ZmFn<void()> next) {
    auto writer = m_writer;
    writer->stop([self = ZmRef{this}, writer, next = ZuMv(next)] {
      if (writer->failed()) {
	if (!self->m_report.issue.event)
	  self->writerError(error({}, "dataframe writer failed during stop"));
      } else {
	self->m_report.rowsCompleted += self->m_pending;
      }
      self->m_pending = 0;
      self->m_writer = nullptr;
      self->m_frame = nullptr;
      next();
    });
  }

  void complete() {
    m_frame = nullptr;
    if (auto done = ZuMv(m_done)) done(ZuMv(m_report));
  }

  enum { Batch = 32, Missing = unsigned(-1) };
  Store			&m_store;
  LoadOptions		m_options;
  LoadFn		m_done;
  Reader		m_reader;
  Layout		m_layout;
  Layout		m_order;
  Slots			m_constSlots;
  ZfFactory		m_schema;
  ZuPtr<ZfVTuple>	m_tuple;
  Row			m_row{Missing, MaxOffset, {}, {}};
  FrameKey		m_key{m_options.nameSpace, {}};
  ZmRef<DataFrame>	m_frame;
  ZmRef<DFWriter>	m_writer;
  LoadReport		m_report;
  ZuTime		m_timeValue;
  ZuTime		m_tail;
  ZuDecimal		m_tailOffset;
  Offset		m_pending = 0;
  uint64_t		m_sentRow = MaxOffset;
  unsigned		m_sentGroup = Missing;
  unsigned		m_id = Missing;
  unsigned		m_time = Missing;
  bool			m_constantsFilled = false;
  bool			m_knownKey = false;
};

void load(Zi::Path path, Zdf::Store &store, LoadOptions options, LoadFn done)
{
  ZmRef<Import> job = new Import{store, ZuMv(options), ZuMv(done)};
  job->start(path);
}

} // namespace ZdfPq

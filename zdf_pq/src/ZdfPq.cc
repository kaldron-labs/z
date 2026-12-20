//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZdfPq.hh>

#include <zof/ZuSort.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZmHash.hh>
#include <zof/ZfTuple.hh>

#include "ZdfPqWire.hh"

#ifdef Zdf_TEST
#include <zof/ZmTime.hh>
#endif

namespace ZdfPq {

namespace TC = ZfFieldTC;
namespace Prop = ZfVFieldProp;
using namespace ZdfDB;

namespace Role { enum { Time, ID, Constant, Column }; }

struct Binding {
  using Compare = unsigned (*)(const Values &, unsigned, unsigned, const ZfVTuple *, unsigned);

  unsigned	source;
  unsigned	role;
  unsigned	code;
  Compare	compare = nullptr;
};

class Import : public ZmHeap<Import>, public ZmPolymorph {
friend inline ZuStringT<"ZdfPq.Import"> ZmHeapID(Import *);

  using Key = ZuTuple<TableString, TableString>;
  using Position = ZuUnion<void, Offset>;
  using CursorMap = ZmHashKV<Key, Position,
    ZmHashID<"ZdfPq.Cursors", ZmHashHeapID<"ZdfPq.Cursors.Node">>>;
  struct Cursors : public ZmHeap<Cursors>, public CursorMap {
  friend inline ZuStringT<"ZdfPq.Cursors"> ZmHeapID(Cursors *);
  };

  using Bindings = ZtArray<WriteColumn, ZtArrayHeapID<"ZdfPq.Bindings">>;
  using Layout = ZtArray<Binding, ZtArrayHeapID<"ZdfPq.Layout">>;
  using Slots = ZtArray<ZuTuple<unsigned, unsigned>,
    ZtArrayHeapID<"ZdfPq.ConstantSlots">>;

public:
  Import(Zi::Path codecDir, ResolveFn resolve, LoadOptions options, LoadFn done) :
    m_resolve{ZuMv(resolve)}, m_options{ZuMv(options)}, m_done{ZuMv(done)},
    m_reader{ZuMv(codecDir)} { }

#ifdef Zdf_TEST
  void probe(Test::Probe &p) { m_probe = &p; }
#endif

  void start(Zi::Path path) {
    m_path = ZuMv(path);
    if (auto e = m_reader.open(m_path); !!e) { finish(ZuMv(e)); return; }
    m_report.io.inRows = m_reader.rows();
    for (auto &entry : m_options.positions) {
#ifdef Zdf_TEST
      if (m_probe) ++m_probe->positions;
#endif
      Key key{ZuMv(entry.key.ns), ZuMv(entry.key.name)};
      auto &at = m_cursors->findAddPtr(ZuMv(key), Position{})->data().p<1>();
      if (at.type()) {
	finish(error({}, "duplicate starting position"));
	return;
      }
      at = entry.at;
    }
    if (auto e = map(); !!e) { finish(ZuMv(e)); return; }
    advance();
  }

private:
  static Event error(ZuCSpan name, const char *why) {
    return ZeEXCEPT(Error, "ZdfPq", ([field = TableString{name}, why](auto &s) {
      if (field) s << field << ": ";
      s << why;
    }));
  }

  static bool isColumn(const Binding &b) {
    return b.role == Role::Time || b.role == Role::Column;
  }

  template <unsigned Code>
  static constexpr bool supported() {
    return Code == TC::String || (Code >= TC::Int8 && Code <= TC::UInt64) ||
      Code == TC::Float || Code == TC::Decimal;
  }

  Event map() {
    auto fields = m_reader.fields();
    if (m_options.modes.length() && m_options.modes.length() != fields.length())
      return error({}, "expected one conversion mode per input field");
    for (auto mode : m_options.modes)
      if (mode != ConvMode::Clamp && mode != ConvMode::Null)
	return error({}, "invalid conversion mode");
    if (!m_options.id || !m_options.time || m_options.id == m_options.time)
      return error({}, "distinct ID and time fields are required");
    m_layout.size(fields.length());
    unsigned constants = 0;
    for (unsigned i = 0; i < fields.length(); ++i) {
      const auto &field = fields[i];
      unsigned role = Role::Column;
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
      bool valid = role != Role::Time || m_reader.time(i);
      unsigned code = field.code();
      if (!valid || (role == Role::ID && code != TC::String) ||
	  (role == Role::Column && code == TC::String) ||
	  (role != Role::Time && code == TC::DateTime)) {
	m_batch.field = field.name;
	return error(field.name, "unsupported field for its dataframe role");
      }
      auto binding = m_layout.push(Binding{i, role, code});
      if (role == Role::Constant)
	ZuSwitch::dispatch<TC::N>(code, [binding](auto type) {
	  if constexpr (supported<type>()) binding->compare = compare<type>;
	});
    }
    if (m_id == Missing || m_time == Missing || constants != m_options.constants.length())
      return error({}, "missing or repeated ID, time or constant mapping");
    ZuSort(m_layout.data(), m_layout.length(), [fields](const Binding &l, const Binding &r) {
      if (l.role != r.role) return l.role < r.role ? -1 : 1;
      return ZuCmp<ZuCSpan>::cmp(fields[l.source].name, fields[r.source].name);
    });
    for (unsigned i = 1; i < m_layout.length(); ++i) {
      auto &field = fields[m_layout[i].source];
      if (field.name == fields[m_layout[i - 1].source].name)
	return error(field.name, "ambiguous column name");
    }
    return {};
  }

  bool hasField(ZuCSpan name) const {
    for (const auto &field : m_reader.fields()) if (field.name == name) return true;
    return false;
  }

  bool configure(const ZdfDB::Table *existing, bool reuse) {
    m_row = nullptr;
    m_schema = ZfFactory{};
    auto fields = m_reader.fields();
    auto stored = existing ? existing->schema() : nullptr;
    unsigned n = stored ? stored->fields.length() : 0;
    m_order.length(n);
    unsigned matched = 0;
    for (const auto &b : m_layout) {
      int slot = stored ? stored->lookup(fields[b.source].name) : -1;
      if (slot < 0) m_order.push(b);
      else { m_order[slot] = b; ++matched; }
    }
    if (matched != n) {
      for (auto field : stored->fields)
	if (!hasField(field->id)) {
	  finish(error(field->id, "stored field is missing"), field->id);
	  return false;
	}
      finish(error({}, "incompatible stored layout"));
      return false;
    }
    for (unsigned i = 0; i < n; ++i) {
      const auto &input = m_order[i];
      auto field = stored->fields[i];
      auto props = field->props | field->type->props;
      bool series = props & Prop::Series();
      bool id = !series && (field->keys & 1);
      if ((props & (Prop::Enum() | Prop::Flags())) ||
	  input.code != field->type->code || series != isColumn(input) ||
	  id != (input.role == Role::ID) ||
	  (input.role == Role::Time && !(props & Prop::Index()))) {
	finish(error(field->id, "incompatible stored field"), field->id);
	return false;
      }
      if (reuse) continue;
      auto type = m_schema.addType(field->type->code, field->type->props);
      auto dest = m_schema.addField(type, field->id, field->props);
      dest->keys = field->keys;
    }
    for (unsigned i = n; i < m_order.length(); ++i) {
      const auto &b = m_order[i];
      auto type = m_schema.addType(b.code);
      ZfVFieldProp::T props = 0;
      if (isColumn(b)) props |= Prop::Series();
      if (b.role == Role::Time) props |= Prop::Index();
      auto dest = m_schema.addField(type, fields[b.source].name, props);
      if (b.role == Role::ID) dest->keys = 1;
#ifdef Zdf_TEST
      if (m_probe && m_probe->mode == Test::Direct) {
	if (b.role == Role::Time) dest->get.get_.dateTime = value<ZuDateTime>;
	if (b.role == Role::Column) dest->get.get_.int64 = value<int64_t>;
      }
#endif
    }
    if (!reuse) {
      m_schema.finish();
      m_row = ZuPtr<ZfVTuple>{static_cast<ZfVTuple *>(m_schema.alloc())};
    }
    m_bindings.length(0);
    for (unsigned i = 0; i < m_order.length(); ++i) {
      const auto &b = m_order[i];
      if (isColumn(b)) {
	ConvMode::T mode = m_options.modes.length() ?
	  m_options.modes[b.source] : ConvMode::T(ConvMode::Clamp);
	m_bindings.push(WriteColumn{unsigned(m_bindings.length()), b.source, mode});
	continue;
      }
      if (reuse) continue;
      ZuSwitch::dispatch<TC::N>(b.code, [this, i, &b](auto code) {
	if constexpr (supported<code>()) {
	  auto v = m_batch.columns[b.source].data<TC::Type<code>>()[m_first];
	  m_schema.fields[i]->set.set<code>(m_row.ptr(), i, v);
	}
      });
    }
    return true;
  }

  void advance() {
    if (!!m_failure) { drain(false); return; }
    if (m_first == m_batch.length) {
      m_knownKey = false;
#ifdef Zdf_TEST
      if (m_probe) m_begin = Zm::monotonicNS();
#endif
      m_first = 0;
      auto result = m_reader.next(m_batch);
      if (result.type()) { finish(ZuMv(result.p<Event>())); return; }
      if (!result.p<bool>()) { finish(); return; }
    }
    auto id = m_batch.columns[m_id].data<ZuCSpan>()[m_first];
    if (!id) {
      m_knownKey = false;
      finish(error(m_options.id, "missing frame ID"), m_options.id);
      return;
    }
    if (m_key.name != id) m_key.name = TableString{id};
    m_knownKey = true;
    if (m_writer) {
      if (m_table->key().name != m_key.name) { drain(true); return; }
      pump();
    } else {
      open();
    }
  }

  void open() {
    m_resolve(m_key, ZuSemVer{}, nullptr, OpenEpoch{}, nullptr,
      ZdfDB::OpenTblFn{ZmRef{this}, [](Import *self, ZmRef<ZdfDB::Table> table) {
	self->opened(ZuMv(table));
      }});
  }

  void opened(ZmRef<ZdfDB::Table> frame) {
    bool reuse = frame && frame->version() == m_options.version &&
      frame->schema()->fields.length() == m_layout.length();
#ifdef Zdf_TEST
    if (m_probe && m_probe->mode != Test::Bulk) reuse = false;
#endif
    if (!configure(frame.ptr(), reuse)) return;
    if (reuse) { prepare(ZuMv(frame)); return; }
    if (frame) {
      bindConstants(*frame);
      if (auto name = mismatch(*frame, m_first + 1)) {
	finish(error(name, "frame constant changed"), name);
	return;
      }
    }
    frame = nullptr;
    auto epoch = m_options.epoch;
    if (!epoch.type()) epoch = DefltEpoch();
    m_resolve(
      m_key, m_options.version, &m_schema, epoch, m_row.ptr(),
      ZdfDB::OpenTblFn{ZmRef{this}, [](Import *self, ZmRef<ZdfDB::Table> table) {
	self->prepare(ZuMv(table));
      }});
  }

  template <unsigned Code>
  static unsigned compare(
    const Values &column, unsigned first, unsigned end, const ZfVTuple *constants, unsigned slot)
  {
    if (slot == Missing) return first;
    auto v = constants->schema->fields[slot]->get.get<Code>(constants, slot);
    auto values = column.data<TC::Type<Code>>();
    for (; first < end; ++first) {
      auto a = values[first];
      if constexpr (Code == TC::Float) {
	if (ZuNull(a) && ZuNull(v)) continue;
	if (ZuPun<double, uint64_t>(a).out != ZuPun<double, uint64_t>(v).out) break;
      } else if constexpr (Code == TC::String) {
	if (a != v) break;
      } else if (!(ZuNull(a) && ZuNull(v)) && a != v) break;
    }
    return first;
  }

  ZuCSpan mismatch(const ZdfDB::Table &frame, unsigned end) {
    for (auto [i, slot] : m_constSlots) {
      auto row = m_order[i].compare(
	m_batch.columns[m_order[i].source], m_first, end, frame.constants(), slot);
      if (row == end) continue;
      m_first = row;
      return m_reader.fields()[m_order[i].source].name;
    }
    return {};
  }

  void bindConstants(const ZdfDB::Table &frame) {
    m_constSlots.length(0);
    const auto constants = frame.constants();
    for (unsigned i = 0; i < m_order.length(); ++i) {
      if (m_order[i].role != Role::Constant) continue;
      auto &name = m_reader.fields()[m_order[i].source].name;
      auto slot = constants ? constants->schema->lookup(name) : -1;
      m_constSlots.push(ZuTuple<unsigned, unsigned>{i, unsigned(slot)});
    }
  }

  void prepare(ZmRef<ZdfDB::Table> frame) {
    if (!frame) { finish(error({}, "cannot open compatible dataframe")); return; }
    m_table = ZuMv(frame);
    Key key{m_key.ns, m_key.name};
    auto &at = m_cursors->findAddPtr(ZuMv(key), Position{})->data().p<1>();
#ifdef Zdf_TEST
    if (m_probe) {
      ++m_probe->lookups;
      if (!at.type()) ++m_probe->defaults;
    }
#endif
    if (!at.type()) at = m_table->count();
    m_cursor = &at.p<Offset>();
    bindConstants(*m_table);
#ifdef Zdf_TEST
    if (m_probe && m_probe->follow) {
      ColIndex slot = 1;
      m_follow = m_table->follow(0, {&slot, 1},
	{this, [](Import *self, FollowCtrl &, Offset, const ZfVTuple &) {
	  ++self->m_probe->delivered;
	}},
	{ZmRef{this}, [](Import *self) {
	  self->m_table->run({ZmRef{self}, [](Import *job) { job->acquire(); }});
	}});
      if (!m_follow) finish(error({}, "cannot attach benchmark follower"));
      return;
    }
#endif
    acquire();
  }

  void acquire() {
    ZdfDB::Table::ReadyFn ready{ZmRef{this}, [](Import *self, ZmRef<TblWriter> writer) {
      self->m_writer = ZuMv(writer);
      self->pump();
    }};
    ErrorFn failed{ZmRef{this}, [](Import *self, Event e) {
      if (!self->m_writer) self->finish(ZuMv(e));
      else if (!self->m_failure) self->m_failure = ZuMv(e);
    }};
#ifdef Zdf_TEST
    if (m_probe && m_probe->mode != Test::Bulk) {
      if (!m_table->write(&m_schema, ZuMv(ready), ZuMv(failed)))
	finish(error({}, "scalar writer unavailable"));
      return;
    }
    if (m_probe && m_probe->bind) m_probe->bind(*m_table, m_bindings);
#endif
    auto admitted = m_table->write(*m_batch.native, m_bindings, ZuMv(ready), ZuMv(failed));
    if (!admitted) finish(error({}, "dataframe writer is already in use"));
  }

#ifdef Zdf_TEST
  // Scalar controls for the single-frame timestamp/int64 measurement.
  // Both consume the same decoded batches and use the same stop path.
  template <typename T>
  static T value(const void *p, unsigned i) {
    auto &job = *static_cast<const Import *>(p);
    return job.m_batch.columns[job.m_order[i].source].data<T>()[job.m_first];
  }

  void scalar() {
    if (!!m_failure) { drain(false); return; }
    auto writer = m_writer;
    const void *input = this;
    while (m_first < m_batch.length) {
      auto time = m_batch.columns[m_time].data<ZuDateTime>()[m_first];
      if (m_probe->mode == Test::Row) {
	input = m_row.ptr();
	for (unsigned i = 0; i < m_order.length(); ++i) {
	  auto &b = m_order[i];
	  if (!isColumn(b)) continue;
	  auto &set = m_schema.fields[i]->set;
	  if (b.role == Role::Time) set.set<TC::DateTime>(m_row.ptr(), i, time);
	  else set.set<TC::Int64>(m_row.ptr(), i, value<int64_t>(this, i));
	  ++m_probe->copies;
	}
      }
      outcomes(m_first);
      if (*m_tail && time < m_tail) {
	m_table->locateTime(time, [self = ZmRef{this}, input](Offset, LocateResult rank) {
	  if (rank.type()) { self->finish(ZuMv(rank.p<Event>())); return; }
	  self->m_writer->insertAt(rank.p<Offset>(), &self->m_schema, input, {
	    self, [](Import *job, LocateResult result) {
	      if (result.type()) { job->finish(ZuMv(result.p<Event>())); return; }
	      ++job->m_report.io.outRows;
	      ++job->m_first;
	      job->scalar();
	    }
	  });
	});
	return;
      }
      if (!writer->write(&m_schema, input)) {
	finish(!!m_failure ? ZuMv(m_failure) : error({}, "scalar rejection"));
	return;
      }
      m_tail = time;
      ++m_report.io.outRows;
      ++m_first;
    }
    nextBatch();
  }
#endif

  void nextBatch() {
#ifdef Zdf_TEST
    if (m_probe && m_probe->samples < Test::Probe::MaxSamples) {
      auto t = Zm::monotonicNS() - m_begin;
      m_probe->batches[m_probe->samples++] = t;
    }
#endif
    m_table->run({ZmRef{this}, [](Import *self) {
#ifdef Zdf_TEST
      // Exclude the initial caller and the final EOF/drain continuation.
      if (self->m_probe && self->m_report.io.outRows < self->m_report.io.inRows) {
	auto begin = Zm::monotonicNS();
	self->advance();
	auto elapsed = Zm::monotonicNS() - begin;
	if (self->m_done && self->m_probe->turnCount < Test::Probe::MaxSamples) {
	  auto &probe = *self->m_probe;
	  probe.turns[probe.turnCount++] = elapsed;
	}
	return;
      }
#endif
      self->advance();
    }});
  }

  // Look ahead for the end of this range without consuming any later
  // diagnostics. A failure in the prefix takes precedence.
  void pump() {
#ifdef Zdf_TEST
    if (m_probe && m_probe->mode != Test::Bulk) { scalar(); return; }
#endif
    if (!!m_failure) { drain(false); return; }
    unsigned end = m_first;
    auto ids = m_batch.columns[m_id].data<ZuCSpan>();
    while (end < m_batch.length && ids[end] == m_key.name) ++end;
    if (auto name = mismatch(*m_table, end)) {
      finish(error(name, "frame constant changed"), name);
      return;
    }
    TblWriter::DoneFn done{ZmRef{this}, [](Import *self, const TblWriteContext &result) {
      self->accepted(result);
    }};
    auto count = end - m_first;
    auto writer = m_writer;
    auto admitted = writer->write(
      *m_cursor, m_batch.native, m_first, count, ZuMv(done));
    if (!admitted) finish(error({}, "dataframe rejected submission"));
  }

  LoadIssue issue(Event e, ZuCSpan field, unsigned row) const {
    return {ZuMv(e), m_knownKey ? m_key : TableKey{}, TableString{field},
      m_batch.index + row, m_batch.group, m_path};
  }

  void outcomes(unsigned row) {
    for (unsigned i = 0; i < m_batch.columns.length(); ++i) {
      switch (m_batch.columns[i].outcomes[row]) {
	case Outcome::Nulled: {
	  ++m_report.io.nulled;
	  if (m_reader.fields()[i].logical != Logical::Decimal) break;
	  ++m_report.conversionErrors;
	  if (m_options.diagnostic) {
	    auto name = ZuCSpan{m_reader.fields()[i].name};
	    m_options.diagnostic(issue(error(name, "decimal overflow"), name, row));
	  }
	} break;
	case Outcome::Zeroed: ++m_report.io.zeroed; break;
	case Outcome::Rounded: ++m_report.io.rounded; break;
      }
    }
  }

  void progress() {
    auto submitted = m_writer->rowsSubmitted();
    auto completed = m_writer->rowsCompleted();
    m_report.rowsSubmitted += submitted - m_submitted;
    m_report.rowsCompleted += completed - m_completed;
    m_submitted = submitted;
    m_completed = completed;
  }

  void writerIssue(const TblWriteContext &result, Event e, unsigned first = Missing) {
    auto &issue = m_report.issue;
    issue.event = ZuMv(e);
    issue.key = m_table->key();
    issue.path = m_path;
    issue.block = result.block;
    if (result.column < m_bindings.length())
      issue.field = m_reader.fields()[m_bindings[result.column].sourceSlot].name;
    if (first != Missing && result.position != MaxOffset && result.position >= result.at &&
	result.position - result.at < result.inRows) {
      issue.group = m_batch.group;
      issue.row = m_batch.index + first + (result.position - result.at);
    }
  }

  void accepted(const TblWriteContext &result) {
    progress();
    auto &io = m_report.io;
    io.outRows += result.outRows;
    io += result;
    auto end = m_first + result.outRows;
    auto first = m_first;
    while (m_first < end) outcomes(m_first++);
    *m_cursor += result.outRows;
    if (result.error.type() || !!m_failure) {
      auto e = result.error.type() ? result.error.p<Event>() : ZuMv(m_failure);
      writerIssue(result, ZuMv(e), first);
      finish();
      return;
    }
    if (m_first == m_batch.length)
      nextBatch();
    else
      advance();
  }

  void finish(Event e = {}, ZuCSpan field = {}) {
    if (!!e && !m_report.issue.event)
      m_report.issue = issue(ZuMv(e), field ? field : m_batch.field, m_first);
    if (m_writer) drain(false);
    else complete();
  }

  void drain(bool more) {
    m_more = more;
    auto writer = m_writer;
    writer->stop({ZmRef{this}, [](Import *self) { self->drained(); }});
  }

  void drained() {
    progress();
    const auto &context = m_writer->context();
    if (!m_report.issue.event && (context.error.type() || !!m_failure)) {
      auto e = context.error.type() ? context.error.p<Event>() : ZuMv(m_failure);
      writerIssue(context, ZuMv(e));
    }
    m_submitted = m_completed = 0;
#ifdef Zdf_TEST
    if (m_follow) { m_follow->stop(); m_follow = nullptr; }
#endif
    m_writer = nullptr;
    m_table = nullptr;
    if (m_more && !m_report.issue.event) open();
    else complete();
  }

  void complete() {
    m_table = nullptr;
    if (!!m_report.issue.event) m_report.io.error = m_report.issue.event;
    if (auto done = ZuMv(m_done)) done(ZuMv(m_report));
  }

#ifdef Zdf_TEST
  Test::Probe		*m_probe = nullptr;
  ZmRef<FollowCtrl>	m_follow;
  ZuDateTime		m_tail;
  uint64_t		m_begin = 0;
#endif
  enum { Missing = unsigned(-1) };
  ResolveFn		m_resolve;
  LoadOptions		m_options;
  LoadFn		m_done;
  Reader		m_reader;
  Zi::Path		m_path;
  Layout		m_layout;
  Layout		m_order;
  Slots			m_constSlots;
  Bindings		m_bindings;
  ZmRef<Cursors>	m_cursors{new Cursors};
  Offset		*m_cursor = nullptr;
  ZfFactory		m_schema;
  ZuPtr<ZfVTuple>	m_row;
  Batch			m_batch{Missing, MaxOffset, 0, {}, {}, {}};
  TableKey		m_key{m_options.nameSpace, {}};
  ZmRef<ZdfDB::Table>	m_table;
  ZmRef<TblWriter>	m_writer;
  LoadReport		m_report;
  Event			m_failure;
  Offset		m_submitted = 0;
  Offset		m_completed = 0;
  unsigned		m_first = 0;
  unsigned		m_id = Missing;
  unsigned		m_time = Missing;
  bool			m_more = false;
  bool			m_knownKey = false;
};

void load(
  Zi::Path path, Zi::Path codecDir, ResolveFn resolve, LoadOptions options, LoadFn done)
{
  ZmRef<Import> job = new Import{ZuMv(codecDir), ZuMv(resolve), ZuMv(options), ZuMv(done)};
  job->start(ZuMv(path));
}

#ifdef Zdf_TEST
void Test::measure(
  Zi::Path path, Zi::Path codecDir, ResolveFn resolve,
  LoadOptions options, Probe &probe, LoadFn done)
{
  ZmRef<Import> job = new Import{ZuMv(codecDir), ZuMv(resolve), ZuMv(options), ZuMv(done)};
  job->probe(probe);
  job->start(ZuMv(path));
}
#endif

} // namespace ZdfPq

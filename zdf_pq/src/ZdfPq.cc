//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZdfPq.hh>

#include <zof/ZuSort.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZdfStore.hh>

#include "ZdfPqWire.hh"

#ifdef Zdf_TEST
#include <zof/ZmTime.hh>
#endif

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

class Import : public ZmHeap<Import>, public ZmPolymorph {
friend inline ZuStringT<"ZdfPq.Import"> ZmHeapID(Import *);

  using Bindings = ZtArray<WriteSeries, ZtArrayHeapID<"ZdfPq.Bindings">>;
  using Layout = ZtArray<Binding, ZtArrayHeapID<"ZdfPq.Layout">>;
  using Slots = ZtArray<ZuTuple<unsigned, unsigned>, ZtArrayHeapID<"ZdfPq.ConstantSlots">>;

public:
  Import(Store &store, LoadOptions options, LoadFn done) :
    m_store{store}, m_options{ZuMv(options)}, m_done{ZuMv(done)},
    m_reader{store.codecDir()} { }

#ifdef Zdf_TEST
  void probe(Test::Probe &p) { m_probe = &p; }
#endif

  void start(Zi::Path path) {
    m_path = ZuMv(path);
    if (auto e = m_reader.open(m_path); !!e) { finish(ZuMv(e)); return; }
    auto rows = m_reader.rows();
    if (m_options.restart.type()) {
      const auto &issue = m_options.restart.p<LoadIssue>();
      auto n = m_reader.rows(issue.group);
      if (m_path != issue.path || !issue.writer.type() ||
	  n == MaxOffset || issue.row >= n || issue.key.ns != m_key.ns ||
	  issue.writer.p<DFWriteContext>().version != m_options.version) {
	finish(error({}, "invalid restart source, coordinates or version"));
	return;
      }
      m_skip = issue.row;
      for (unsigned i = 0; i < issue.group; ++i) m_skip += m_reader.rows(i);
    }
    m_report.io.inRows = rows - m_skip;
    if (auto e = map(); !!e) { finish(ZuMv(e)); return; }
    advance();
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

  template <typename Vec>
  static Vec view(const void *p, unsigned slot, bool) {
    const auto &batch = *static_cast<const Batch *>(p);
    using T = Vec::T;
    return Vec{batch.columns[slot], batch.length, [](const void *src, uint64_t row) {
      return static_cast<const Values *>(src)->data<T>()[row];
    }};
  }

  // Keep the footer slot numbering, including unbound routing fields.
  bool addColumn(const Field &field, unsigned code) {
    ZfVFieldGet get{};
    unsigned vector;
    switch (code) {
#define ZdfPq_Column(Code, Fn) \
      case TC::Code: \
	vector = TC::Code##Vec; \
	get.get_.Fn##Vec = view<ZfStruct_::Code##Vec>; \
	break
      ZdfPq_Column(String, string);
      ZdfPq_Column(Int8, int8);
      ZdfPq_Column(UInt8, uint8);
      ZdfPq_Column(Int16, int16);
      ZdfPq_Column(UInt16, uint16);
      ZdfPq_Column(Int32, int32);
      ZdfPq_Column(UInt32, uint32);
      ZdfPq_Column(Int64, int64);
      ZdfPq_Column(UInt64, uint64);
      ZdfPq_Column(Float, float);
      ZdfPq_Column(Decimal, decimal);
      ZdfPq_Column(DateTime, dateTime);
#undef ZdfPq_Column
      default: return false;
    }
    auto f = m_vectors.addField(m_vectors.addType(vector), field.name);
    if (!f) return false;
    f->get = get;
    f->writable = false;
    f->set = {};
    return true;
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
      bool valid = role != Role::Time || m_reader.time(i);
      unsigned code = field.code();
      if (!valid || (role == Role::ID && code != TC::String) ||
	  (role == Role::Series && code == TC::String) ||
	  (role != Role::Time && code == TC::DateTime) || !addColumn(field, code)) {
	m_batch.field = field.name;
	return error(field.name, "unsupported field for its dataframe role");
      }
      m_layout.push(Binding{i, role, code});
    }
    if (m_id == Missing || m_time == Missing || constants != m_options.constants.length())
      return error({}, "missing or repeated ID, time or constant mapping");
    m_vectors.finish();
    ZuSort(m_layout.data(), m_layout.length(), [fields](const Binding &l, const Binding &r) {
      if (l.role != r.role) return l.role < r.role ? -1 : 1;
      return ZuCmp<ZuCSpan>::cmp(fields[l.source].name, fields[r.source].name);
    });
    return {};
  }

  template <unsigned Code>
  static constexpr bool supported() {
    return Code == TC::String || (Code >= TC::Int8 && Code <= TC::UInt64) ||
      Code == TC::Float || Code == TC::Decimal;
  }

  bool configure(const DataFrame *existing) {
    m_tuple = nullptr;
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
	if (m_vectors.lookup(field->id) < 0) {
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
	  input.code != field->type->code || series != isSeries(input) ||
	  id != (input.role == Role::ID) ||
	  (input.role == Role::Time && !(props & Prop::Index()))) {
	finish(error(field->id, "incompatible stored field"), field->id);
	return false;
      }
      auto type = m_schema.addType(field->type->code, field->type->props);
      auto dest = m_schema.addField(type, field->id, field->props);
      dest->keys = field->keys;
    }
    for (unsigned i = n; i < m_order.length(); ++i) {
      const auto &b = m_order[i];
      auto type = m_schema.addType(b.code);
      ZfVFieldProp::T props = 0;
      if (isSeries(b)) props |= Prop::Series();
      if (b.role == Role::Time) props |= Prop::Index();
      auto dest = m_schema.addField(type, fields[b.source].name, props);
      if (b.role == Role::ID) dest->keys = 1;
#ifdef Zdf_TEST
      if (m_probe && m_probe->mode == Test::Direct) {
	if (b.role == Role::Time) dest->get.get_.dateTime = value<ZuDateTime>;
	if (b.role == Role::Series) dest->get.get_.int64 = value<int64_t>;
      }
#endif
    }
    m_schema.finish();
    m_tuple = ZuPtr<ZfVTuple>{static_cast<ZfVTuple *>(m_schema.alloc())};
    m_bindings.length(0);
    for (unsigned i = 0; i < m_order.length(); ++i) {
      const auto &b = m_order[i];
      if (isSeries(b)) {
	m_bindings.push(WriteSeries{unsigned(m_bindings.length()), b.source});
	continue;
      }
      ZuSwitch::dispatch<TC::N>(b.code, [this, i, &b](auto code) {
	if constexpr (supported<code>()) {
	  auto v = m_batch.columns[b.source].data<TC::Type<code>>()[m_first];
	  m_schema.fields[i]->set.set<code>(m_tuple.ptr(), i, v);
	}
      });
    }
    return true;
  }

  void decodeFailure(Event e) {
    // Page setup failures have no decoded cells. A value failure can leave
    // a prefix even at the first row, before next() returns a valid batch.
    if (m_batch.decoded > m_id) {
      auto id = m_batch.columns[m_id].data<ZuCSpan>()[m_first];
      if (id) {
	m_knownKey = true;
	m_key.name = FrameString{id};
      }
    }
    if (!m_skip) outcomes(m_first, m_batch.decoded);
    finish(ZuMv(e));
  }

  void advance() {
    if (m_first == m_batch.length) {
      m_knownKey = false;
      if (!!m_batch.error) { decodeFailure(ZuMv(m_batch.error)); return; }
#ifdef Zdf_TEST
      if (m_probe) m_begin = Zm::monotonicNS();
#endif
      m_first = 0;
      auto result = m_reader.next(m_batch);
      if (result.type()) { decodeFailure(ZuMv(result.p<Event>())); return; }
      if (!result.p<bool>()) { finish(); return; }
      if (m_skip) {
	if (m_skip >= m_batch.length) {
	  m_skip -= m_batch.length;
	  m_first = m_batch.length;
	  m_store.run(0, [self = ZmRef{this}] { self->advance(); });
	  return;
	}
	m_first = unsigned(m_skip);
	m_skip = 0;
      }
    }
    auto id = m_batch.columns[m_id].data<ZuCSpan>()[m_first];
    if (!id) {
      m_knownKey = false;
      finish(error(m_options.id, "missing frame ID"), m_options.id);
      return;
    }
    if (m_key.name != id) m_key.name = FrameString{id};
    m_knownKey = true;
    if (m_writer) {
      if (m_frame->key().name != m_key.name) { drain(true); return; }
      pump();
    } else {
      if (m_options.restart.type() && m_options.restart.p<LoadIssue>().key.name != id) {
	finish(error(m_options.id, "restart frame ID changed"), m_options.id);
	return;
      }
      open();
    }
  }

  void open() {
    m_store.openDF(m_key, {ZmRef{this}, [](Import *self, ZmRef<DataFrame> frame) {
      self->opened(ZuMv(frame));
    }});
  }

  void opened(ZmRef<DataFrame> frame) {
    if (m_options.restart.type() && (!frame || frame->version() != m_options.version ||
	frame->schema()->fields.length() != m_layout.length())) {
      finish(error({}, "restart requires the original dataframe"));
      return;
    }
    if (!configure(frame.ptr())) return;
    if (frame) {
      bindConstants(*frame);
      if (auto name = mismatch(*frame, m_first)) {
	outcomes(m_first);
	finish(error(name, "frame constant changed"), name);
	return;
      }
    }
    if (m_options.restart.type()) { prepare(ZuMv(frame)); return; }
    frame = nullptr;
    auto epoch = m_options.epoch;
    if (!epoch.type()) epoch = DefltEpoch();
    m_store.openDF(
      m_key, m_options.version, &m_schema,
      OpenMode::CreateIfMissing, epoch, m_tuple.ptr(),
      {ZmRef{this}, [](Import *self, ZmRef<DataFrame> df) { self->prepare(ZuMv(df)); }});
  }

  ZuCSpan mismatch(const DataFrame &frame, unsigned row) const {
    auto constants = frame.constants();
    for (auto [i, slot] : m_constSlots) {
      const auto &b = m_order[i];
      if (slot != Missing && ZuSwitch::dispatch<TC::N>(b.code, [
	this, &b, row, slot, constants
      ](auto code) {
	if constexpr (supported<code>()) {
	  auto a = m_batch.columns[b.source].data<TC::Type<code>>()[row];
	  auto &get = constants->schema->fields[slot]->get;
	  auto v = get.get<code>(constants, slot);
	  if constexpr (code == TC::Float)
	    return (ZuNull(a) && ZuNull(v)) ||
	      ZuPun<double, uint64_t>(a).out == ZuPun<double, uint64_t>(v).out;
	  else if constexpr (code == TC::String)
	    return a == v;
	  else
	    return (ZuNull(a) && ZuNull(v)) || a == v;
	} else {
	  return false;
	}
      })) continue;
      return m_schema.fields[i]->id;
    }
    return {};
  }

  void bindConstants(const DataFrame &frame) {
    m_constSlots.length(0);
    const auto constants = frame.constants();
    for (unsigned i = 0; i < m_order.length(); ++i) {
      if (m_order[i].role != Role::Constant) continue;
      auto slot = constants ? constants->schema->lookup(m_schema.fields[i]->id) : -1;
      m_constSlots.push(ZuTuple<unsigned, unsigned>{i, unsigned(slot)});
    }
  }

  void prepare(ZmRef<DataFrame> frame) {
    if (!frame) { finish(error({}, "cannot open compatible dataframe")); return; }
    m_frame = ZuMv(frame);
    bindConstants(*m_frame);
#ifdef Zdf_TEST
    if (m_probe && m_probe->follow) {
      SeriesIndex slot = 1;
      m_follow = m_frame->follow(0, {&slot, 1},
	{this, [](Import *self, FollowCtrl &, Offset, const ZfVTuple &) {
	  ++self->m_probe->delivered;
	}},
	{ZmRef{this}, [](Import *self) {
	  self->m_frame->run({ZmRef{self}, [](Import *job) { job->acquire(); }});
	}});
      if (!m_follow) finish(error({}, "cannot attach benchmark follower"));
      return;
    }
#endif
    acquire();
  }

  void acquire() {
    DataFrame::ReadyFn ready{ZmRef{this}, [](Import *self, ZmRef<DFWriter> writer) {
      self->m_writer = ZuMv(writer);
      self->pump();
    }};
    ErrorFn failed{ZmRef{this}, [](Import *self, Event e) {
      if (!self->m_writer) self->finish(ZuMv(e));
      else if (!self->m_failure) self->m_failure = ZuMv(e);
    }};
#ifdef Zdf_TEST
    if (m_probe && m_probe->mode != Test::Bulk) {
      if (!m_frame->write(&m_schema, ZuMv(ready), ZuMv(failed)))
	finish(error({}, "scalar writer unavailable"));
      return;
    }
#endif
    auto admitted = m_options.restart.type() ?
      m_frame->recover(&m_vectors, m_bindings,
	m_options.restart.p<LoadIssue>().writer.p<DFWriteContext>(), ZuMv(ready), ZuMv(failed)) :
      m_frame->write(&m_vectors, m_bindings, ZuMv(ready), ZuMv(failed));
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
    if (!!m_failure) { finish(ZuMv(m_failure)); return; }
    auto writer = m_writer;
    const void *input = this;
    while (m_first < m_batch.length) {
      auto time = m_batch.columns[m_time].data<ZuDateTime>()[m_first];
      if (m_probe->mode == Test::Tuple) {
	input = m_tuple.ptr();
	for (unsigned i = 0; i < m_order.length(); ++i) {
	  auto &b = m_order[i];
	  if (!isSeries(b)) continue;
	  auto &set = m_schema.fields[i]->set;
	  if (b.role == Role::Time) set.set<TC::DateTime>(m_tuple.ptr(), i, time);
	  else set.set<TC::Int64>(m_tuple.ptr(), i, value<int64_t>(this, i));
	  ++m_probe->copies;
	}
      }
      outcomes(m_first);
      m_sentRow = m_batch.index + m_first;
      m_sentGroup = m_batch.group;
      if (*m_tail && time < m_tail) {
	m_frame->locateTime(time, [self = ZmRef{this}, input](Offset, LocateResult rank) {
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
    m_frame->run({ZmRef{this}, [](Import *self) {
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
    if (!!m_failure) { finish(ZuMv(m_failure)); return; }
    unsigned end = m_first;
    auto ids = m_batch.columns[m_id].data<ZuCSpan>();
    while (end < m_batch.length && ids[end] == m_key.name) {
      if (auto name = mismatch(*m_frame, end)) {
	if (end != m_first) break;
	outcomes(end);
	finish(error(name, "frame constant changed"), name);
	return;
      }
      ++end;
    }
    m_sentGroup = m_batch.group;
    m_sentRow = m_batch.index + end - 1;
    DFWriter::DoneFn done{ZmRef{this}, [](Import *self, const DFWriteContext &result) {
      self->accepted(result);
    }};
    auto count = end - m_first;
    auto writer = m_writer;
    auto admitted = m_options.restart.type() ?
      writer->retry(&m_batch, m_first, count, ZuMv(done)) :
      writer->submit(&m_batch, m_first, count, ZuMv(done));
    if (!admitted) finish(error({}, "dataframe rejected submission"));
  }

  LoadIssue issue(Event e, ZuCSpan field, unsigned row) const {
    return {ZuMv(e), m_knownKey ? m_key : FrameKey{}, FrameString{field},
      m_batch.index + row, m_batch.group, m_path, {}};
  }

  void outcomes(unsigned row) { outcomes(row, m_batch.columns.length()); }

  void outcomes(unsigned row, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
      switch (m_batch.columns[i].outcomes[row]) {
	case Outcome::Overflow: {
	  ++m_report.io.overflows;
	  if (m_reader.fields()[i].logical != Logical::Decimal) break;
	  ++m_report.conversionErrors;
	  if (m_options.diagnostic) {
	    auto name = ZuCSpan{m_reader.fields()[i].name};
	    m_options.diagnostic(issue(error(name, "decimal overflow"), name, row));
	  }
	} break;
	case Outcome::Underflow: ++m_report.io.underflows; break;
	case Outcome::Rounding: ++m_report.io.roundings; break;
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

  void accepted(const DFWriteContext &result) {
    progress();
    auto &io = m_report.io;
    io.outRows += result.outRows;
    io.overflows += result.overflows;
    io.underflows += result.underflows;
    io.roundings += result.roundings;
    auto end = m_first + result.outRows;
    while (m_first < end) outcomes(m_first++);
    m_options.restart = {};
    if (result.error.type() || !!m_failure) {
      if (result.retryOffset != MaxOffset && m_first < m_batch.length)
	outcomes(m_first);
      auto field = result.series < result.layout.length() ?
	ZuCSpan{result.layout[result.series].name} : ZuCSpan{};
      auto e = result.error.type() ? result.error.p<Event>() : ZuMv(m_failure);
      m_report.issue = issue(ZuMv(e), field, m_first);
      if (result.retryable) m_report.issue.writer = result;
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
      m_report.issue = {ZuMv(e), m_frame->key(), {}, m_sentRow, m_sentGroup, m_path, {}};
    }
    m_submitted = m_completed = 0;
#ifdef Zdf_TEST
    if (m_follow) { m_follow->stop(); m_follow = nullptr; }
#endif
    m_writer = nullptr;
    m_frame = nullptr;
    if (m_more && !m_report.issue.event) open();
    else complete();
  }

  void complete() {
    m_frame = nullptr;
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
  Store			&m_store;
  LoadOptions		m_options;
  LoadFn		m_done;
  Reader		m_reader;
  Zi::Path		m_path;
  Layout		m_layout;
  Layout		m_order;
  Slots			m_constSlots;
  Bindings		m_bindings;
  ZfFactory		m_vectors;
  ZfFactory		m_schema;
  ZuPtr<ZfVTuple>	m_tuple;
  Batch			m_batch{Missing, MaxOffset, 0, {}, {}, {}};
  FrameKey		m_key{m_options.nameSpace, {}};
  ZmRef<DataFrame>	m_frame;
  ZmRef<DFWriter>	m_writer;
  LoadReport		m_report;
  Event			m_failure;
  Offset		m_skip = 0;
  Offset		m_submitted = 0;
  Offset		m_completed = 0;
  uint64_t		m_sentRow = MaxOffset;
  unsigned		m_sentGroup = Missing;
  unsigned		m_first = 0;
  unsigned		m_id = Missing;
  unsigned		m_time = Missing;
  bool			m_more = false;
  bool			m_knownKey = false;
};

void load(Zi::Path path, Zdf::Store &store, LoadOptions options, LoadFn done)
{
  ZmRef<Import> job = new Import{store, ZuMv(options), ZuMv(done)};
  job->start(ZuMv(path));
}

#ifdef Zdf_TEST
void Test::measure(
  Zi::Path path, Store &store, LoadOptions options, Probe &probe, LoadFn done)
{
  ZmRef<Import> job = new Import{store, ZuMv(options), ZuMv(done)};
  job->probe(probe);
  job->start(ZuMv(path));
}
#endif

} // namespace ZdfPq

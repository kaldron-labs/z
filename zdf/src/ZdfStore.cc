//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Frame backing data store

#include <zof/ZfJSON.hh>

#include <zof/ZdfStore.hh>

namespace Zdf {

ZtEnumImplNS(StoreState);
ZtEnumImplNS(OpenMode);

namespace DB {

ZfStructImpl(Frame);
ZfStructImpl(Frame, FB);
ZfStructImpl(SeriesFixed);
ZfStructImpl(SeriesFixed, FB);
ZfStructImpl(SeriesFloat);
ZfStructImpl(SeriesFloat, FB);
ZfStructImpl(BlkFixed);
ZfStructImpl(BlkFixed, FB);
ZfStructImpl(BlkFloat);
ZfStructImpl(BlkFloat, FB);
ZfStructImpl(BlkData);
ZfStructImpl(BlkData, FB);

}

}

using namespace Zdf;

ZuDerive(StoreThread, (ZtString<ZtStringHeapID<"Zdf.Store.Thread">>));
ZuDerive(StoreThreads,
  (ZtArray<StoreThread, ZtArrayHeapID<"Zdf.Store.Threads">>));

struct StoreCf {
  StoreThreads threads;
};

ZfStruct(, (StoreCf, Cf),
  (threads, (Mutable),		StringVec));

void Store::dbCf(const ZfCf::AnyNode *cf, ZdbCf &dbCf)
{
  StoreCf config;
  ZfCf::handler<StoreCf>(cf).update(config);

  constexpr const char *tables[]{
    "zdf.frame",
    "zdf.series_fixed",
    "zdf.series_float",
    "zdf.blk_fixed",
    "zdf.blk_float",
    "zdf.blk_data"
  };

  if (config.threads) dbCf.threads = ZuMv(config.threads);

  // Register defaults for the fixed set of DataFrame tables during configuration.
  for (auto tblID: tables) dbCf.tableCf(tblID);
}

void Store::init(Zdb *db)
{
  ZiAssert(m_state == StoreState::Uninitialized, "Zdf",
    (state = m_state), "invalid state=" << state, return);

  m_db = db;
  m_dfOpens.length(db->nShards());
  m_dfActive.length(db->nShards());
  m_frameTbl = db->initTable<DB::Frame>("zdf.frame");
  m_seriesFixedTbl = db->initTable<DB::SeriesFixed>("zdf.series_fixed");
  m_seriesFloatTbl = db->initTable<DB::SeriesFloat>("zdf.series_float");
  m_blkFixedTbl = db->initTable<DB::BlkFixed>("zdf.blk_fixed");
  m_blkFloatTbl = db->initTable<DB::BlkFloat>("zdf.blk_float");
  m_blkDataTbl = db->initTable<DB::BlkData>("zdf.blk_data");

  m_state = StoreState::Initialized;
}

void Store::final()
{
  m_state = StoreState::Uninitialized;
  m_db = nullptr;
  m_dfOpens.null();
  m_dfActive.null();
  m_major = 0;
  m_frameTbl = nullptr;

  m_seriesFixedTbl = nullptr;
  m_seriesFloatTbl = nullptr;
  m_blkFixedTbl = nullptr;
  m_blkFloatTbl = nullptr;
  m_blkDataTbl = nullptr;
}

void Store::open(OpenFn fn)
{
  run(0, [this, fn = ZuMv(fn)]() mutable {
    int state = m_state;
    if (m_openFn || (state != StoreState::Initialized && state != StoreState::OpenFailed)) {
      fn(false);
      return;
    }
    m_state = StoreState::Opening;
    m_major = 0;
    m_nextSeriesID = 1;
    m_openFn = ZuMv(fn);
    open_0();
  });
}

void Store::close()
{
  m_state.cmpXch(StoreState::OpenFailed, StoreState::Opening);
  m_state.cmpXch(StoreState::OpenFailed, StoreState::Opened);
}

// Terminal scan delivery follows Zdb failure handling. Check activity on the
// database worker before continuing on the Store's startup shard.
void Store::openEnd(DFTask next)
{
  m_db->run([this, next = ZuMv(next)] {
    auto ok = m_db->active();
    run(0, [this, ok, next] {
      if (!ok || int(m_state) != StoreState::Opening) opened(false);
      else next();
    });
  });
}

void Store::open_0()
{
  m_seriesFixedTbl->selectKeys<0>(ZuTuple<>{}, 1, [this](auto max, unsigned) {
    using Key = ZuStructKeyT<DB::SeriesFixed>;
    if (max.template is<Key>())
      m_nextSeriesID.maximum(max.template p<Key>().template p<0>() + 1);
    else
      openEnd([this] { open_1(); });
  });
}

void Store::open_1()
{
  m_seriesFloatTbl->selectKeys<0>(ZuTuple<>{}, 1, [this](auto max, unsigned) {
    using Key = ZuStructKeyT<DB::SeriesFloat>;
    if (max.template is<Key>())
      m_nextSeriesID.maximum(max.template p<Key>().template p<0>() + 1);
    else
      openEnd([this] { open_2(); });
  });
}

void Store::open_2()
{
  // All catalog rows agree on the major, so one row across the DB suffices.
  using Row = ZdbTable<DB::Frame>::Tuple;
  m_frameTbl->selectRows<0>(ZuTuple<>{}, 1,
    [this, valid = true](auto result, unsigned) mutable {
      if (result.template is<Row>()) {
	auto packed = result.template p<Row>().template p<2>();
	valid = !(packed & ~ZuSemVer::ValueMask);
	if (valid) m_major = ZuSemVer{packed}.major() + 1;
      } else {
	openEnd([this, valid] { opened(valid); });
      }
    });
}

void Store::opened(bool ok)
{
  if (ok)
    ok = m_state.cmpXch(StoreState::Opened, StoreState::Opening) == StoreState::Opening;
  if (!ok) m_state = StoreState::OpenFailed;
  auto fn = ZuMv(m_openFn);
  fn(ok);
}

static constexpr char framePrefix[] = "@df/";

bool Store::reserved(ZuCSpan name)
{
  return name.prefix(ZuCSpan{framePrefix}) == sizeof(framePrefix) - 1;
}

static FrameString canonical(const FrameKey &key)
{
  FrameString name;
  name << framePrefix << ZuBoxed(key.ns.length()) << ':' << key.ns
    << ZuBoxed(key.name.length()) << ':' << key.name;
  return name;
}

static Shard route(const Zdb *db, ZuCSpan name)
{
  return ZuCharSpanHash::hash(name.data(), name.length()) & (db->nShards() - 1);
}

Shard Store::shard(const FrameKey &key) const { return route(m_db, canonical(key)); }

void Store::queueDFOpen(Shard shard, const FrameString &name, DFTask start)
{
  auto &slot = m_dfOpens[shard];
  if (!slot) slot = new DFOpenMap{ZmHashParams{}.bits(2)};
  if (auto opens = slot->findVal(name)) {
    opens->push(ZuMv(start));
    return;
  }
  slot->add(name, ZmRef<DFOpen>{new DFOpen});
  start();
}

void Store::finishDFOpen(Shard shard, const FrameString &name)
{
  auto &opens = m_dfOpens[shard];
  if (auto next = opens->findVal(name)->shift())
    run(shard, [next = ZuMv(next)] { next(); });
  else
    opens->del(name);
}

ZmRef<DataFrame> Store::activeDF(Shard shard, const FrameString &key)
{
  ZmRef<DataFrame> found;
  if (auto &frames = m_dfActive[shard])
    if (auto frame = frames->findVal(key))
      frame->withRef<DataFrame>([&found](auto ref) { found = ZuMv(ref); });
  return found;
}

void Store::publishDF(DataFrame *frame)
{
  frame->indexColumns();
  auto &frames = m_dfActive[frame->shard()];
  if (!frames) frames = new DFActiveMap{ZmHashParams{}.bits(2)};
  else frames->del(frame->key());
  frames->add(frame->key(), frame);
}

void Store::retireDF(DataFrame *frame)
{
  // Final release can run off-shard. Keep the object alive until removing
  // its weak entry on the owner. withRef() refuses to revive a zero count.
  invoke(frame->shard(), [this, frame] {
    if (auto &frames = m_dfActive[frame->shard()])
      if (frames->findVal(frame->key()) == frame) frames->del(frame->key());
    delete frame;
  });
}

#ifdef ZmObject_DEBUG
bool DataFrame::deref(const void *referrer) const
{
  if (ZmObject::deref(referrer)) m_store->retireDF(const_cast<DataFrame *>(this));
  return false;
}
#else
bool DataFrame::deref() const
{
  if (ZmObject::deref()) m_store->retireDF(const_cast<DataFrame *>(this));
  return false;
}
#endif

void DataFrame::run(ZmFn<void()> fn) const
{
  m_store->run(m_shard, [fn = ZuMv(fn)] { fn(); });
}
void DataFrame::invoke(ZmFn<void()> fn) const
{
  m_store->invoke(m_shard, [fn = ZuMv(fn)] { fn(); });
}
bool DataFrame::invoked() const { return m_store->invoked(m_shard); }

class Store::Open : public ZmHeap<Open>, public ZmObject {
friend ZuStringT<"Zdf.Store.Open"> ZmHeapID(Open *);

  using FrameRow = ZdbRow<DB::Frame>;
  using FrameRef = ZdbRowRef<DB::Frame>;
  using FixedRef = ZdbRowRef<DB::SeriesFixed>;
  using FloatRef = ZdbRowRef<DB::SeriesFloat>;
  using Codec = DataFrame::Codec;

public:
  Open(
    Store *store, Shard shard, FrameKey key, FrameString name,
    Version version, ZfVSchema *schema, OpenMode::T mode,
    OpenEpoch epoch, OpenDFFn fn
  ) :
    m_store{store}, m_shard{shard}, m_key{ZuMv(key)}, m_name{ZuMv(name)},
    m_version{version}, m_schema{schema}, m_mode{mode},
    m_epoch{epoch}, m_fn{ZuMv(fn)} { }

  void start()
  {
    if (!m_store->admitting()) { finish(); return; }
    if (m_schema) {
      if (!m_schema->allocFn) { fail("unfinished supplied schema"); return; }
      unsigned major = m_store->m_major;
      if (major && major != version().major() + 1) {
	fail("schema major differs from the database major");
	return;
      }
      if (auto error = DataFrame::describe(m_schema, m_supplied)) {
	ZiLogEvent(ZuMv(error));
	fail("invalid supplied series");
	return;
      }
    }
    if (auto frame = m_store->activeDF(m_shard, m_name)) {
      if (!accept(*frame)) return;
      if (m_schema && version().minor() > frame->version().minor()) {
	fail("cannot replace the schema of an active dataframe");
	return;
      }
      finish(ZuMv(frame));
      return;
    }
    m_store->m_frameTbl->find<0>(m_shard, ZuFwdTuple(m_key.ns, m_key.name),
      [self = ZmRef(this)](FrameRef row) mutable { self->found(ZuMv(row)); });
  }

  Shard shard() const { return m_shard; }
  ZuSemVer version() const { return m_version.p<ZuSemVer>(); }

  void insert(bool establish)
  {
    if (!m_store->admitting()) {
      if (establish) settleMajor(false);
      finish();
      return;
    }
    if (m_store->m_major && m_store->m_major != version().major() + 1) {
      fail("schema major differs from the database major");
      return;
    }
    auto table = m_store->m_frameTbl.ptr();
    ZmRef<FrameRow> row = new FrameRow{table, m_shard};
    table->insert(ZuMv(row), [this, establish](FrameRow *row) {
      bool ok = false;
      if (row) {
	new (row->ptr_()) DB::Frame{
	  .ns = ZuMv(m_key.ns),
	  .name = ZuMv(m_key.name),
	  .version = m_frame->version().value(),
	  .json = ZuMv(m_json),
	  .epoch = m_frame->epoch(),
	  .starts = ZuMv(m_starts)
	};
	ok = m_store->admitting() && row->commit();
      }
      if (establish) settleMajor(ok);
      if (!ok) { fail("catalog insert failed"); return; }
      create(0);
    });
  }

private:
  void found(FrameRef row);
  bool accept(const DataFrame &);
  bool compare(const DataFrame::Columns &, const DataFrame::Columns &, bool prefix);
  bool decode(ZuCSpan, DataFrame &);
  bool encode();
  bool validStarts(const Starts &) const;
  ZuTime proposedEpoch() const;
  FrameString component(SeriesIndex) const;
  bool epochMatches(const DB::SeriesFixed &);
  void inspect(SeriesIndex);
  void inspected(SeriesIndex, FixedRef, FloatRef);
  void inspected();
  template <typename Series> void open(SeriesIndex, ZdbRowRef<typename Series::DBSeries>);
  template <typename Series> void opened(SeriesIndex, bool creating, ZmRef<Series>);
  void step(SeriesIndex, bool creating);
  bool fits() const;
  void create(SeriesIndex);
  template <typename Series> void create(SeriesIndex);
  void settleMajor(bool);
  void fail(ZuCSpan);
  void finish(ZmRef<DataFrame> = {});

private:
  Store			*m_store;
  Shard			m_shard;
  FrameKey		m_key;
  FrameString		m_name;
  Version		m_version;
  ZfVSchema		*m_schema;
  OpenMode::T		m_mode;
  OpenEpoch		m_epoch;
  OpenDFFn		m_fn;
  ZmRef<DataFrame>	m_frame;
  FrameRef		m_row;
  FrameString		m_json;
  Starts		m_starts;
  DataFrame::Columns	m_supplied;
  unsigned		m_existing = 0;
};

void Store::Open::found(FrameRef row)
{
  if (!m_store->admitting()) { finish(); return; }
  m_frame = new DataFrame{m_store, m_shard, m_name};
  if (row) {
    const auto &entry = row->data();
    if (entry.version & ~ZuSemVer::ValueMask) {
      fail("invalid stored version");
      return;
    }
    ZuSemVer ver{entry.version};
    auto epoch = entry.epoch.as_time();
    if (!*epoch) { fail("invalid catalog epoch"); return; }
    m_frame->metadata(ver, epoch);
    if (!decode(entry.json, *m_frame) || !accept(*m_frame)) return;
    m_existing = m_frame->columns().length();
    if (!validStarts(entry.starts)) {
      fail("invalid catalog column starts");
      return;
    }
    if (m_schema && version().minor() > ver.minor()) {
      m_row = ZuMv(row);
      m_frame = new DataFrame{m_store, m_shard, m_name};
      m_frame->metadata(version(), epoch);
      if (!encode()) return;
    }
    for (unsigned i = 0; i < m_existing; ++i)
      m_frame->editColumns()[i].start = entry.starts[i];
  } else {
    if (!m_schema || m_mode != OpenMode::CreateIfMissing) {
      fail("dataframe does not exist");
      return;
    }
    auto epoch = proposedEpoch();
    if (!*epoch || ZuDateTime{epoch}.as_time() != epoch) {
      fail("invalid proposed epoch");
      return;
    }
    m_frame->metadata(version(), epoch);
    if (!encode()) return;
  }
  auto n = m_frame->columns().length();
  if (component(n - 1).length() > IDSize_) {
    fail("dataframe component name exceeds the storage limit");
    return;
  }
  inspect(0);
}

bool Store::Open::accept(const DataFrame &frame)
{
  auto ver = frame.version();
  if (!m_schema) {
    if (m_version.type() && ver < version()) {
      fail("stored version is below the minimum");
      return false;
    }
    return true;
  }
  if (version().major() != ver.major() || version().minor() < ver.minor()) {
    fail("incompatible stored version");
    return false;
  }
  return compare(frame.columns(), m_supplied, version().minor() > ver.minor());
}

bool Store::Open::compare(
  const DataFrame::Columns &stored, const DataFrame::Columns &given, bool prefix)
{
  namespace Prop = ZfVFieldProp;
  auto propMask = Prop::Index() | Prop::Enum() | Prop::Flags();
  auto n = stored.length() < given.length() ? stored.length() : given.length();
  for (unsigned i = 0; i < n; ++i) {
    const auto &l = stored[i];
    const auto &r = given[i];
    if (DataFrame::compatible(l, r)) continue;
    ZeString why;
    why << "incompatible series at " << ZuBoxed(i) << ", field " << l.field->id;
    auto property = [&why](const char *name, const auto &expected, const auto &supplied) {
      why << ", " << name << " expected " << expected << ", supplied " << supplied;
    };
    auto lProps = (l.field->props | l.field->type->props) & propMask;
    auto rProps = (r.field->props | r.field->type->props) & propMask;
    if (l.field->id != r.field->id)
      property("ID", l.field->id, r.field->id);
    else if (l.field->type->code != r.field->type->code)
      property("type", ZuBoxed(l.field->type->code), ZuBoxed(r.field->type->code));
    else if (l.codec != r.codec)
      property("codec", ZuBoxed(int(l.codec)), ZuBoxed(int(r.codec)));
    else if (l.ndp != r.ndp)
      property("precision", ZuBoxed(l.ndp), ZuBoxed(r.ndp));
    else if (l.primary != r.primary)
      property("primary time role", ZuBoxed(l.primary), ZuBoxed(r.primary));
    else if (lProps != rProps)
      property("index and map properties", ZuBoxed(lProps), ZuBoxed(rProps));
    else {
      auto map = [&why](const ZfVFieldMap *m) {
	bool first = true;
	why << '[';
	if (m) m->all([&why, &first](ZuCSpan name, int value) {
	  if (!first) why << ", ";
	  first = false;
	  why << name << '=' << ZuBoxed(value);
	});
	why << ']';
      };
      bool enum_ = lProps & Prop::Enum();
      why << (enum_ ? ", enum expected " : ", flags expected ");
      map(enum_ ? static_cast<const ZfVFieldMap *>(l.field->type->info.enum_) :
	l.field->type->info.flags);
      why << ", supplied ";
      map(enum_ ? static_cast<const ZfVFieldMap *>(r.field->type->info.enum_) :
	r.field->type->info.flags);
    }
    fail(why);
    return false;
  }
  if (stored.length() > given.length() || (!prefix && stored.length() != given.length())) {
    ZeString why;
    why << "series count expected " << ZuBoxed(stored.length())
      << ", supplied " << ZuBoxed(given.length());
    fail(why);
    return false;
  }
  return true;
}

bool Store::Open::decode(ZuCSpan json, DataFrame &frame)
{
  FrameString bytes{json};
  auto parsed = ZfJSON::scan(bytes);
  auto &doc = parsed.p<1>();
  if (!doc || parsed.p<0>() != bytes.length() ||
      doc->data<ZfJSON::AnyNode::Array>().length() != 1) {
    fail("invalid catalog JSON");
    return false;
  }
  auto handler = ZfJSON::handler<ZfFactory>((*doc)[0]);
  if (!handler.valid) { fail("invalid catalog schema object"); return false; }
  auto factory = frame.factory();
  handler.load(*factory);
  if (auto result = factory->validate(); result.type()) {
    ZiLogEvent(ZuMv(result.p<1>()));
    fail("invalid catalog schema");
    return false;
  }
  if (!factory->allocFn) { fail("unfinished catalog schema"); return false; }
  if (auto error = DataFrame::describe(factory, frame.editColumns())) {
    ZiLogEvent(ZuMv(error));
    fail("invalid catalog series");
    return false;
  }
  return true;
}

bool Store::Open::encode()
{
  ZfJSON::save(m_json, *m_schema);
  if (m_json.length() >= Zdb_::MaxBufSize) {
    fail("catalog JSON exceeds the storage buffer limit");
    return false;
  }
  return decode(m_json, *m_frame) && compare(m_supplied, m_frame->columns(), false);
}

bool Store::Open::validStarts(const Starts &starts) const
{
  if (starts.length() != m_existing || !starts.length() || starts[0]) return false;
  Offset previous = 0;
  for (auto start : starts) {
    if (start < previous || start == MaxOffset) return false;
    previous = start;
  }
  return true;
}

ZuTime Store::Open::proposedEpoch() const
{
  if (m_epoch.type()) return m_epoch.p<ZuTime>();
  ZuTime epoch;
  auto slot = ZfVField::cget(ZfVFieldConstant::Deflt);
  for (const auto &column : m_supplied) {
    if (column.codec != Codec::Time) continue;
    auto value = column.field->constant.get<ZfFieldTC::Time>(slot, column.slot);
    if (!*value) value = DefltEpoch();
    if (!*epoch || value < epoch) epoch = value;
  }
  return *epoch ? epoch : DefltEpoch();
}

FrameString Store::Open::component(SeriesIndex i) const
{
  FrameString name;
  name << m_name << '/' << ZuBoxed(i);
  return name;
}

bool Store::Open::epochMatches(const DB::SeriesFixed &series)
{
  auto found = series.epoch.as_time();
  auto expected = m_frame->epoch();
  if (found == expected) return true;
  ZiLOG(Fatal, "ZdfStore", ([key = m_name, id = series.id, found, expected](auto &s) {
    s << key << ": time series " << ZuBoxed(id) << " has epoch "
      << found << ", expected " << expected;
  }));
  finish();
  return false;
}

void Store::Open::inspect(SeriesIndex i)
{
  if (!m_store->admitting()) { finish(); return; }
  if (i == m_frame->columns().length()) { inspected(); return; }
  IDString name{component(i)};
  m_store->m_seriesFixedTbl->find<1>(m_shard, ZuFwdTuple(name), [
    self = ZmRef(this), i, name
  ](FixedRef fixed) mutable {
    if (!self->m_store->admitting()) { self->finish(); return; }
    self->m_store->m_seriesFloatTbl->find<1>(self->m_shard, ZuFwdTuple(name), [
      self, i, fixed = ZuMv(fixed)
    ](FloatRef floating) mutable {
      self->inspected(i, ZuMv(fixed), ZuMv(floating));
    });
  });
}

void Store::Open::inspected(SeriesIndex i, FixedRef fixed, FloatRef floating)
{
  if (!m_store->admitting()) { finish(); return; }
  auto &column = m_frame->columns()[i];
  if ((fixed && (i >= m_existing || column.codec == Codec::Float)) ||
      (floating && (i >= m_existing || column.codec != Codec::Float))) {
    fail("catalog component collides with a stored series");
    return;
  }
  if (fixed) {
    switch (column.codec) {
      case Codec::Time:
	if (epochMatches(fixed->data())) open<TimeSeries>(i, ZuMv(fixed));
	break;
      case Codec::Plain: open<Series<Decoder>>(i, ZuMv(fixed)); break;
      case Codec::Delta: open<Series<DeltaDecoder<>>>(i, ZuMv(fixed)); break;
      case Codec::Delta2:
	open<Series<DeltaDecoder<DeltaDecoder<>>>>(i, ZuMv(fixed));
	break;
      default: fail("invalid component codec"); break;
    }
    return;
  }
  if (floating) {
    open<Series<FloatDecoder>>(i, ZuMv(floating));
    return;
  }
  if (i < m_existing && (!m_schema || m_row)) {
    fail("missing stored component");
    return;
  }
  step(i + 1, false);
}

template <typename Series>
void Store::Open::open(SeriesIndex i, ZdbRowRef<typename Series::DBSeries> row)
{
  ZmRef<Series> series = new Series{m_store, ZuMv(row)};
  series->open([self = ZmRef(this), i](ZmRef<Series> series) mutable {
    self->opened(i, false, ZuMv(series));
  });
}

template <typename Series>
void Store::Open::opened(SeriesIndex i, bool creating, ZmRef<Series> series)
{
  if (!series || !m_store->admitting()) { fail("component open failed"); return; }
  auto &column = m_frame->editColumns()[i];
  if (series->count() >= MaxOffset - column.start) {
    fail("component offset exceeds the logical range");
    return;
  }
  series->frameOwner(m_frame);
  column.series = ZuMv(series);
  step(i + 1, creating);
}

void Store::Open::step(SeriesIndex i, bool creating)
{
  // Cached reads can complete inline. Keep stack depth fixed.
  m_store->run(m_shard, [self = ZmRef(this), i, creating] {
    if (creating) self->create(i);
    else self->inspect(i);
  });
}

void Store::Open::inspected()
{
  if (!m_json.length()) {
    create(0);
    return;
  }
  auto &columns = m_frame->editColumns();
  Offset next = 0;
  if (m_row && m_existing < columns.length()) {
    next = columns[0].end();
    for (unsigned i = 1; i < m_existing; ++i)
      if (columns[i].end() != next) {
	fail("stored columns require repair before adding a column");
	return;
      }
  }
  m_starts.size(columns.length());
  for (unsigned i = 0; i < columns.length(); ++i) {
    auto &column = columns[i];
    if (i >= m_existing) column.start = next;
    m_starts.push(column.start);
  }
  if (!fits()) {
    fail("catalog record exceeds the storage buffer limit");
    return;
  }
  if (!m_row) {
    if (m_store->m_major) insert(false);
    else m_store->claimMajor(this);
    return;
  }

  m_store->m_frameTbl->update(ZuMv(m_row), [this](FrameRow *row) {
    if (!row || !m_store->admitting()) { fail("catalog update failed"); return; }
    auto &entry = row->data();
    entry.version = m_frame->version().value();
    entry.json = ZuMv(m_json);
    entry.starts = ZuMv(m_starts);
    if (!row->commit()) { fail("catalog update failed"); return; }
    create(0);
  });
}

bool Store::Open::fits() const
{
  auto payload = uint64_t(m_json.length()) + m_key.ns.length() + m_key.name.length() +
    uint64_t(m_starts.length()) * sizeof(Offset);
  if (payload > Zdb_::MaxBufSize) return false;
  // The catalog metadata, alignment and replication envelope fit in this
  // allowance. Measure the encoded record only near the boundary.
  if (payload + 256 <= Zdb_::MaxBufSize) return true;
  DB::Frame row;
  row.ns -= m_key.ns;
  row.name -= m_key.name;
  row.version = m_frame->version().value();
  row.json -= m_json;
  row.epoch = m_frame->epoch();
  row.starts -= m_starts;
  Zfb::Buffer bytes;
  Zfb::ArrayStorage<Zfb::Wire::MaxAlign> storage{bytes};
  Zfb::Builder builder{storage, Zfb::Wire::MaxAlign};
  auto nested = builder.startNested();
  auto root = Zfb::save(builder, row);
  auto data = builder.endNested(nested, root);
  // Keep all envelope scalars present. Their values do not affect length.
  auto record = Zdb_::saveRecord(builder, m_store->m_frameTbl->id(), 1, 1, 1, 1, data);
  builder.finish(Zdb_::saveMsg(builder, record, Zdb_::Msg::Tag::Replication));
  return !builder.failed() && builder.size() + sizeof(Zdb_::Hdr) <= Zdb_::MaxBufSize;
}

void Store::Open::create(SeriesIndex i)
{
  if (!m_store->admitting()) { finish(); return; }
  auto &columns = m_frame->columns();
  while (i < columns.length()) {
    const auto &series = columns[i].series;
    if (!series.type() && !series.p<0>()) break;
    ++i;
  }
  if (i == columns.length()) {
    m_store->publishDF(m_frame);
    finish(ZuMv(m_frame));
    return;
  }

  switch (columns[i].codec) {
    case Codec::Plain: create<Series<Decoder>>(i); break;
    case Codec::Delta: create<Series<DeltaDecoder<>>>(i); break;
    case Codec::Delta2: create<Series<DeltaDecoder<DeltaDecoder<>>>>(i); break;
    case Codec::Float: create<Series<FloatDecoder>>(i); break;
    case Codec::Time: create<TimeSeries>(i); break;
  }
}

template <typename Series>
void Store::Open::create(SeriesIndex i)
{
  auto epoch = m_frame->columns()[i].codec == Codec::Time ? m_frame->epoch() : ZuTime{0};
  m_store->insertSeries<Series>(m_shard, IDString{component(i)}, epoch,
    [self = ZmRef(this), i](ZmRef<Series> series) mutable {
      self->opened(i, true, ZuMv(series));
    });
}

void Store::Open::settleMajor(bool ok)
{
  auto store = m_store;
  auto major = version().major();
  store->m_db->run([store, major, ok] { store->commitMajor(major, ok); });
}

void Store::Open::fail(ZuCSpan why)
{
  ZiLOG(Error, "ZdfStore", ([key = m_name, why = ZeString{why}](auto &s) {
    s << key << ": " << why;
  }));
  finish();
}

void Store::Open::finish(ZmRef<DataFrame> frame)
{
  auto fn = ZuMv(m_fn);
  m_store->finishDFOpen(m_shard, m_name);
  fn(ZuMv(frame));
}

void Store::claimMajor(ZmRef<Open> request)
{
  m_db->run([this, request = ZuMv(request)]() mutable {
    auto shard = request->shard();
    if (m_major || !admitting()) {
      run(shard, [request = ZuMv(request)] { request->insert(false); });
      return;
    }
    if (m_majorPending) {
      m_majorWaiters.push([this, request = ZuMv(request)]() mutable {
	claimMajor(ZuMv(request));
      });
      return;
    }
    m_majorPending = true;
    run(shard, [request = ZuMv(request)] { request->insert(true); });
  });
}

void Store::commitMajor(unsigned major, bool ok)
{
  if (ok) m_major = major + 1;
  m_majorPending = false;
  while (auto fn = m_majorWaiters.shiftVal()) fn();
}

void Store::openDF(FrameKey key, OpenDFFn fn)
{
  openDF_(ZuMv(key), {}, nullptr, OpenMode::FindOnly, {}, ZuMv(fn));
}

void Store::openDF(FrameKey key, ZuSemVer minimum, OpenDFFn fn)
{
  openDF_(ZuMv(key), minimum, nullptr, OpenMode::FindOnly, {}, ZuMv(fn));
}

void Store::openDF(
  FrameKey key, ZuSemVer version, ZfVSchema *schema,
  OpenMode::T mode, OpenEpoch epoch, OpenDFFn fn)
{
  openDF_(ZuMv(key), version, schema, mode, epoch, ZuMv(fn));
}

void Store::openDF_(
  FrameKey key, Version version, ZfVSchema *schema,
  OpenMode::T mode, OpenEpoch epoch, OpenDFFn fn)
{
  auto name = canonical(key);
  auto shard = route(m_db, name);
  run(shard, [
    this, shard, key = ZuMv(key), name = ZuMv(name),
    version, schema, mode, epoch, fn = ZuMv(fn)
  ]() mutable {
    if (!admitting() || name.length() + 2 > IDSize_) {
      fn(nullptr);
      return;
    }
    auto request = ZmRef<Open>{new Open{
      this, shard, ZuMv(key), name, version, schema, mode, epoch, ZuMv(fn)
    }};
    queueDFOpen(shard, name, [request = ZuMv(request)] { request->start(); });
  });
}

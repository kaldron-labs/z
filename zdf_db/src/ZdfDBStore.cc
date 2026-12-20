//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Frame backing data store

#include <charconv>

#include <zof/ZuSwitch.hh>

#include <zof/ZmHeap.hh>

#include <zof/ZtScratch.hh>

#include <zof/ZfJSON.hh>

#include <zof/ZiFile.hh>

#include <zof/Zcomp.hh>

#include <zof/ZdfDBStore.hh>
#include <zof/ZdfDBTest.hh>

namespace ZdfDB {

using namespace Zdf;

ZtEnumImplNS(StoreState);
ZtEnumImplNS(OpenMode);
ZtEnumImplNS(Compression);

namespace DB {

ZfStructImpl(Table);
ZfStructImpl(Table, FB);
ZfStructImpl(Column);
ZfStructImpl(Column, FB);
ZfStructImpl(Dict);
ZfStructImpl(Dict, FB);
ZfStructImpl(BlkInt);
ZfStructImpl(BlkInt, FB);
ZfStructImpl(BlkDecimal);
ZfStructImpl(BlkDecimal, FB);
ZfStructImpl(BlkFloat);
ZfStructImpl(BlkFloat, FB);
ZfStructImpl(BlkBytes);
ZfStructImpl(BlkBytes, FB);
ZfStructImpl(BlkData);
ZfStructImpl(BlkData, FB);

}

}

using namespace ZdfDB;

ZuDerive(StoreThread, (ZtString<ZtStringHeapID<"ZdfDB.Store.Thread">>));
ZuDerive(StoreThreads,
  (ZtArray<StoreThread, ZtArrayHeapID<"ZdfDB.Store.Threads">>));

struct StoreCf : DictLimits {
  StoreThreads threads;
};

// Scan wider than the destination so the range check sees the original magnitude.
// Twenty decimal digits cover UInt64 and cannot overflow the UInt128 scan.
using LimitFmt = ZfFieldFmt::NumberFmt<false, ZuFmt::Left<20>>;

ZfStruct(, (StoreCf, Cf),
  (threads,	(Mutable),							StringVec),
  (dictEntries,	(Mutable, NumberFmt<LimitFmt>, (Range<1U, UINT32_MAX>)),	UInt128),
  (readFills,	(Mutable, NumberFmt<LimitFmt>, (Range<1U, UINT32_MAX>)),	UInt128),
  (readBytes,	(Mutable, NumberFmt<LimitFmt>, (Range<1ULL, UINT64_MAX>)),	UInt128),
  (dictBytes,	(Mutable, NumberFmt<LimitFmt>, (Range<1ULL, UINT64_MAX>)),	UInt128));

DictLimits Store::dbCf(const ZfCf::AnyNode *cf, ZdbCf &dbCf)
{
  StoreCf config;
  ZfCf::handler<StoreCf>(cf).update(config);

  constexpr const char *tables[]{
    "zdf.frame",
    "zdf.series",
    "zdf.dict",
    "zdf.blk_int",
    "zdf.blk_decimal",
    "zdf.blk_float",
    "zdf.blk_bytes",
    "zdf.blk_data"
  };

  if (config.threads) dbCf.threads = ZuMv(config.threads);

  // Register defaults for the fixed set of DataFrame tables during configuration.
  for (auto tblID: tables) dbCf.tableCf(tblID);
  return config;
}

struct Store::Codecs : public ZmHeap<Codecs> {
friend inline ZuStringT<"ZdfDB.Store.Codecs"> ZmHeapID(Codecs *);

  struct ShardSlots {
    ZmRef<Zcomp::Codec>	  slots[Compression::N - 1];
  };

  ZtArray<ShardSlots, ZtArrayHeapID<"ZdfDB.Store.CodecShards">> shards;
};

Store::Store() = default;
Store::~Store() = default;

void Store::init(ZdbSagaDB *db, DictLimits limits, Zi::Path libdir)
{
  ZiAssert(m_state == StoreState::Uninitialized, "Zdf",
    (state = m_state), "invalid state=" << state, return);

  m_db = db;
  m_dictLimits = limits;
  m_readUsage.length(db->nShards());
  m_libdir = ZuMv(libdir);
  if (m_libdir) {
    m_libdir.own();
    m_codecs = new Codecs;
    m_codecs->shards.length(db->nShards());
  }
  m_tblActive.length(db->nShards());
  m_tblCatalog = db->initTable<DB::Table>("zdf.frame");
  m_colCatalog = db->initTable<DB::Column>("zdf.series");
  m_dictTbl = db->initTable<DB::Dict>("zdf.dict");
  m_blkIntTbl = db->initTable<DB::BlkInt>("zdf.blk_int");
  m_blkDecimalTbl = db->initTable<DB::BlkDecimal>("zdf.blk_decimal");
  m_blkFloatTbl = db->initTable<DB::BlkFloat>("zdf.blk_float");
  m_blkBytesTbl = db->initTable<DB::BlkBytes>("zdf.blk_bytes");
  m_blkDataTbl = db->initTable<DB::BlkData>("zdf.blk_data");

  m_state = StoreState::Initialized;
}

bool Store::reserveRead(Shard shard, uint64_t bytes, unsigned fills)
{
  auto &usage = m_readUsage[shard];
  auto byteLimit = m_dictLimits.readBytes;
  auto fillLimit = m_dictLimits.readFills;
#ifdef Zdf_TEST
  if (auto state = testState()) {
    if (state->readBytes) byteLimit = state->readBytes;
    if (state->readFills) fillLimit = state->readFills;
  }
#endif
  if (bytes > byteLimit - usage.bytes || fills > fillLimit - usage.fills) return false;
  usage.bytes += bytes;
  usage.fills += fills;
#ifdef Zdf_TEST
  if (auto state = testState()) {
    auto &counts = state->counts;
    counts.readBytes = usage.bytes;
    counts.readFills = usage.fills;
    if (usage.bytes > counts.peakReadBytes) counts.peakReadBytes = usage.bytes;
    if (usage.fills > counts.peakReadFills) counts.peakReadFills = usage.fills;
  }
#endif
  return true;
}

void Store::releaseRead(Shard shard, uint64_t bytes, unsigned fills)
{
  auto &usage = m_readUsage[shard];
  ZmAssert(bytes <= usage.bytes && fills <= usage.fills);
  usage.bytes -= bytes;
  usage.fills -= fills;
#ifdef Zdf_TEST
  if (auto state = testState()) {
    state->counts.readBytes = usage.bytes;
    state->counts.readFills = usage.fills;
  }
#endif
}

void Store::final()
{
  m_state = StoreState::Uninitialized;
  m_db = nullptr;
  m_tblActive.null();
  m_readUsage.null();
  m_codecs = nullptr;
  m_libdir.null();
  m_major = 0;
  m_tblCatalog = nullptr;

  m_colCatalog = nullptr;
  m_dictTbl = nullptr;
  m_blkIntTbl = nullptr;
  m_blkDecimalTbl = nullptr;
  m_blkFloatTbl = nullptr;
  m_blkBytesTbl = nullptr;
  m_blkDataTbl = nullptr;
}

ZuUnion<Zcomp::Codec *, ZeException> Store::codec(Shard shard, uint8_t tag)
{
  ZmAssert(invoked(shard));

  if (tag == Compression::Raw) return static_cast<Zcomp::Codec *>(nullptr);
  if (tag >= Compression::N)
    return ZeEXCEPT(Error, "Zdf.Store", ([tag](auto &s) {
      s << "invalid compression tag " << unsigned(tag);
    }));
  if (!m_codecs)
    return ZeEXCEPT(Error, "Zdf.Store", ([tag](auto &s) {
      s << "no plugin directory for compression " << Compression::name(tag);
    }));
  auto &slot = m_codecs->shards[shard].slots[tag - 1];
  if (slot) return slot.ptr();

  constexpr Zcomp::Kind::T kinds[]{Zcomp::Kind::Lz4, Zcomp::Kind::Snappy, Zcomp::Kind::Zstd};
  try {
    auto result = Zcomp::Codec::load(kinds[tag - 1], m_libdir);
    if (result.type()) return ZuMv(result.p<1>());
    auto instance = ZuMv(result.p<0>());
    slot = ZuMv(instance);
    return slot.ptr();
  } catch (const ZeException &e) {
    return e;
  }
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
    m_lastColID = 0;
    m_openFn = ZuMv(fn);
    open_0();
  });
}

void Store::close()
{
  m_state.cmpXch(StoreState::OpenFailed, StoreState::Opening);
  if (m_state.cmpXch(StoreState::OpenFailed, StoreState::Opened) == StoreState::Opened)
    ++m_generation;
}

// Terminal scan delivery follows Zdb failure handling. Check activity on the
// database worker before continuing on the Store's startup shard.
void Store::openEnd(TblTask next)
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
  m_colCatalog->selectKeys<0>(ZuTuple<>{}, 1, [this](auto max, unsigned) {
    using Key = ZuStructKeyT<DB::Column>;
    if (max.template is<Key>())
      m_lastColID = max.template p<Key>().template p<0>();
    else
      openEnd([this] { open_1(); });
  });
}

void Store::open_1()
{
  // All catalog rows agree on the major, so one row across the DB suffices.
  using Row = ZdbTable<DB::Table>::Tuple;
  m_tblCatalog->selectRows<0>(ZuTuple<>{}, 1,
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

ColID Store::allocColID()
{
  ColID last = m_lastColID;
  while (last < ZuCmp<ColID>::maximum()) {
    auto previous = m_lastColID.cmpXch(last + 1, last);
    if (previous == last) return last + 1;
    last = previous;
  }
  return 0;
}

static constexpr char framePrefix[] = "@df/";

bool Store::reserved(ZuCSpan name)
{
  return name.prefix(ZuCSpan{framePrefix}) == sizeof(framePrefix) - 1;
}

static TableString canonical(const TableKey &key)
{
  TableString name;
  name << framePrefix << ZuBoxed(key.ns.length()) << ':' << key.ns
    << ZuBoxed(key.name.length()) << ':' << key.name;
  return name;
}

static Shard route(const Zdb *db, ZuCSpan name)
{
  return ZuCharSpanHash::hash(name.data(), name.length()) & (db->nShards() - 1);
}

Shard Store::shard(const TableKey &key) const { return route(m_db, canonical(key)); }

ZmRef<ZdfDB::Table> Store::activeTbl(Shard shard, const TableString &key)
{
  ZmRef<ZdfDB::Table> found;
  if (auto &frames = m_tblActive[shard])
    if (auto frame = frames->findVal(key))
      frame->withRef<ZdfDB::Table>([&found](auto ref) { found = ZuMv(ref); });
  if (found && found->m_generation != m_generation) return {};
  return found;
}

void Store::publishTbl(ZdfDB::Table *frame)
{
  frame->indexColumns();
  auto &frames = m_tblActive[frame->shard()];
  if (!frames) frames = new TblActiveMap{ZmHashParams{}.bits(2)};
  else frames->del(frame->m_encodedKey);
  frames->add(frame->m_encodedKey, frame);
}

void Store::retireTbl(ZdfDB::Table *frame)
{
  // Final release can run off-shard. Keep the object alive until removing
  // its weak entry on the owner. withRef() refuses to revive a zero count.
  invoke(frame->shard(), [this, frame] {
    if (auto &frames = m_tblActive[frame->shard()])
      if (frames->findVal(frame->m_encodedKey) == frame) frames->del(frame->m_encodedKey);
    delete frame;
  });
}

#ifdef ZmObject_DEBUG
bool ZdfDB::Table::deref(const void *referrer) const
{
  if (ZmObject::deref(referrer)) m_store->retireTbl(const_cast<ZdfDB::Table *>(this));
  return false;
}
#else
bool ZdfDB::Table::deref() const
{
  if (ZmObject::deref()) m_store->retireTbl(const_cast<ZdfDB::Table *>(this));
  return false;
}
#endif

void ZdfDB::Table::run(TaskFn fn) const
{
  m_store->run(m_shard, [fn = ZuMv(fn)] { fn(); });
}
void ZdfDB::Table::invoke(TaskFn fn) const
{
  m_store->invoke(m_shard, [fn = ZuMv(fn)] { fn(); });
}
bool ZdfDB::Table::invoked() const { return m_store->invoked(m_shard); }

namespace TC = ZfFieldTC;
namespace Prop = ZfVFieldProp;

static bool valueField(const ZfVField &field)
{
  return !(field.props & Prop::Series());
}

static bool idField(const ZfVField &field)
{
  return valueField(field) && (field.keys & 1);
}

static bool hasIDField(const ZfVSchema &schema)
{
  for (auto field : schema.fields)
    if (idField(*field)) return true;
  return false;
}

static bool sameValueFields(const ZfVSchema &stored, const ZfVSchema &incoming)
{
  unsigned matched = 0;
  for (auto field : stored.fields) {
    if (!valueField(*field)) continue;
    auto index = incoming.lookup(field->id);
    if (index < 0) return false;
    auto other = incoming.fields[index];
    if (!valueField(*other) || field->type->code != other->type->code ||
	idField(*field) != idField(*other))
      return false;
    ++matched;
  }
  unsigned count = 0;
  for (auto field : incoming.fields)
    if (valueField(*field)) ++count;
  return matched == count;
}

template <unsigned Code>
inline constexpr bool TableValueCode =
  Code >= TC::String && Code <= TC::DateTime;

using TableTimeFormat = ZfProps<ZuFieldProp::JSON::Unix<ZfJSON::NSec, 0>>;

static bool saveValue(
  TableString &json, const ZfVField &field, unsigned slot, const void *tuple)
{
  return ZuSwitch::dispatch<TC::N>(field.type->code, [
    &json, &field, slot, tuple
  ](auto code) {
    if constexpr (!TableValueCode<code>) {
      return false;
    } else {
#define ZdfValueGet(code_, type, fn) \
      if constexpr (code == TC::code_) if (!field.get.get_.fn) return false;
      ZfVField_Codes(ZdfValueGet)
#undef ZdfValueGet
      auto value = field.get.get<code>(tuple, slot);
      if (code != TC::Bool && ZuNull(value)) {
	json << "null";
      } else if constexpr (code == TC::Float) {
	// JSON must round-trip all binary64 values, including signed zero.
	char buf[32];
	auto printed = std::to_chars(buf, buf + sizeof(buf), value);
	if (printed.ec != std::errc{}) return false;
	ZuCSpan text{buf, unsigned(printed.ptr - buf)};
	if (value == ZuCmp<double>::inf() || -value == ZuCmp<double>::inf())
	  ZfJSON::quote(json, text);
	else
	  json << text;
      } else if constexpr (code == TC::Decimal) {
	if (!ZuDecimal::valid(value.value)) return false;
	ZfJSON::saveValue<ZuFacet::JSON, ZfFieldFilter::Save, code, ZfProps<>>(json, value);
      } else if constexpr (code == TC::DateTime) {
	ZfJSON::saveValue<ZuFacet::JSON, ZfFieldFilter::Save, TC::Time, TableTimeFormat>(
	  json, value.as_time());
      } else if constexpr (code == TC::Time) {
	ZfJSON::saveValue<ZuFacet::JSON, ZfFieldFilter::Save, code, TableTimeFormat>(json, value);
      } else {
	ZfJSON::saveValue<ZuFacet::JSON, ZfFieldFilter::Save, code, ZfProps<>>(json, value);
      }
      return true;
    }
  });
}

static bool loadValue(
  ZfJSON::AnyNode *node, const ZfVField &field, unsigned slot, void *tuple)
{
  using Node = ZfJSON::AnyNode;
  return ZuSwitch::dispatch<TC::N>(field.type->code, [
    node, &field, slot, tuple
  ](auto code) {
    if constexpr (!TableValueCode<code>) {
      return false;
    } else {
      using Value = decltype(field.get.get<code>(tuple, slot));
      if (node->has<Node::Null>()) {
	field.set.set<code>(tuple, slot, ZuCmp<Value>::null());
	return true;
      }
      Value value;
      if constexpr (code == TC::Float) {
	ZuCSpan text;
	if (node->has<Node::Number>()) text = node->data<Node::Number>();
	else if (node->has<Node::String>()) text = node->data<Node::String>();
	else return false;
	if (!text.length()) return false;
	auto parsed = std::from_chars(text.data(), text.data() + text.length(), value);
	if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.length()) return false;
      } else {
	using Format = ZuIf<code == TC::Time || code == TC::DateTime, TableTimeFormat, ZfProps<>>;
	value = ZfJSON::loadValue<ZuFacet::JSON, ZfFieldFilter::Load, code, Format, Value>(node);
      }
      if (code != TC::Bool && ZuNull(value)) return false;
      field.set.set<code>(tuple, slot, value);
      return true;
    }
  });
}

static bool encodeValues(
  TableString &json, const ZfVSchema &layout, const ZfVSchema &input,
  ZuCSpan frameID, const void *tuple)
{
  bool first = true;
  bool haveID = false;
  json << '{';
  for (auto field : layout.fields) {
    if (!valueField(*field)) continue;
    auto slot = input.lookup(field->id);
    if (slot < 0) return false;
    auto supplied = input.fields[slot];
    if (idField(*field)) {
      if (haveID || field->type->code != TC::String || !frameID.length()) return false;
      haveID = true;
      if (tuple && (!supplied->get.get_.string ||
	  supplied->get.get<TC::String>(tuple, slot) != frameID))
	return false;
      continue;
    }
    if (!tuple) return false;
    if (!first) json << ',';
    first = false;
    ZfJSON::quote(json, field->id);
    json << ':';
    if (!saveValue(json, *supplied, slot, tuple)) return false;
  }
  json << '}';
  return true;
}

class Store::Open : public ZmHeap<Open>, public ZmObject {
friend ZuStringT<"ZdfDB.Store.Open"> ZmHeapID(Open *);

  using TableRow = ZdbRow<DB::Table>;
  using TableRef = ZdbRowRef<DB::Table>;
  using ColRef = ZdbRowRef<DB::Column>;
  using Codec = ZdfDB::Table::Codec;

public:
  Open(
    Store *store, Shard shard, TableKey key, TableString name,
    Version version, ZfVSchema *schema, OpenMode::T mode,
    OpenEpoch epoch, const void *values, OpenTblFn fn
  ) :
    m_store{store}, m_generation{store->m_generation}, m_shard{shard},
    m_key{ZuMv(key)}, m_name{ZuMv(name)},
    m_version{version}, m_schema{schema}, m_mode{mode},
    m_epoch{epoch}, m_values{values}, m_fn{ZuMv(fn)} { }

  void start()
  {
    if (m_schema) {
      if (!m_schema->allocFn) { fail("unfinished supplied schema"); return; }
      unsigned major = m_store->m_major;
      if (major && major != version().major() + 1) {
	fail("schema major differs from the database major");
	return;
      }
      if (auto error = ZdfDB::Table::describe(m_schema, m_supplied)) {
	ZiLogEvent(ZuMv(error));
	fail("invalid supplied series");
	return;
      }
    }
    if (auto frame = m_store->activeTbl(m_shard, m_name)) {
      if (!frame->opened()) { fail("dataframe requires reopening"); return; }
      if (!accept(*frame)) return;
      if (m_schema && version().minor() > frame->version().minor()) {
	fail("cannot replace the schema of an active dataframe");
	return;
      }
      finish(ZuMv(frame));
      return;
    }
    m_store->m_tblCatalog->find<0>(m_shard, ZuFwdTuple(m_key.ns, m_key.name),
      [self = ZmRef(this)](TableRef row) mutable { self->found(ZuMv(row)); });
  }

  Shard shard() const { return m_shard; }
  ZuSemVer version() const { return m_version.p<ZuSemVer>(); }

  void insert(bool establish)
  {
    if (!admitting()) {
      if (establish) settleMajor(false);
      finish();
      return;
    }
    if (m_store->m_major && m_store->m_major != version().major() + 1) {
      fail("schema major differs from the database major");
      return;
    }
    auto table = m_store->m_tblCatalog.ptr();
    ZmRef<TableRow> row = new TableRow{table, m_shard};
    table->insert(ZuMv(row), [this, establish](TableRow *row) {
      bool ok = false;
      if (row) {
	new (row->ptr_()) DB::Table{
	  .ns = ZuMv(m_key.ns),
	  .name = ZuMv(m_key.name),
	  .version = m_table->version().value(),
	  .json = ZuMv(m_json),
	  .epoch = m_table->epoch(),
	  .starts = ZuMv(m_starts)
	};
	ok = admitting() && row->commit();
      }
      if (establish) settleMajor(ok);
      if (!ok) { fail("catalog insert failed"); return; }
      create(0);
    });
  }

private:
  bool admitting() const {
    return m_store->admitting() && m_generation == m_store->m_generation;
  }
  void found(TableRef row);
  bool accept(const ZdfDB::Table &);
  bool compare(const ZdfDB::Table::ColList &, const ZdfDB::Table::ColList &, bool prefix);
  bool decode(ZuCSpan, ZdfDB::Table &, bool restore = false);
  bool decodeValues(ZfJSON::AnyNode *, ZdfDB::Table &);
  bool encode(const ZdfDB::Table *prior = nullptr);
  bool validStarts(const Starts &) const;
  ZuDateTime proposedEpoch() const;
  TableString component(ColIndex) const;
  bool epochMatches(const DB::Column &);
  void inspect(ColIndex);
  void inspected(ColIndex, ColRef);
  void inspected();
  template <typename L> void dispatchColumn(Codec::T, L);
  template <typename Column> void open(ColIndex, ColRef);
  template <typename Column> void opened(ColIndex, bool creating, ZmRef<Column>);
  void step(ColIndex, bool creating);
  void create(ColIndex);
  template <typename Column> void create(ColIndex);
  void settleMajor(bool);
  void fail(ZuCSpan);
  void finish(ZmRef<ZdfDB::Table> = {});

private:
  Store			*m_store;
  uint64_t		m_generation;
  Shard			m_shard;
  TableKey		m_key;
  TableString		m_name;
  Version		m_version;
  ZfVSchema		*m_schema;
  OpenMode::T		m_mode;
  OpenEpoch		m_epoch;
  const void		*m_values;
  OpenTblFn		m_fn;
  ZmRef<ZdfDB::Table>	m_table;
  TableRef		m_row;
  TableString		m_json;
  Starts		m_starts;
  ZdfDB::Table::ColList	m_supplied;
  unsigned		m_existing = 0;
};

void Store::Open::found(TableRef row)
{
  if (!admitting()) { finish(); return; }
  m_table = new ZdfDB::Table{m_store, m_shard, m_key, m_name};
  if (row) {
    const auto &entry = row->data();
    if (entry.version & ~ZuSemVer::ValueMask) {
      fail("invalid stored version");
      return;
    }
    ZuSemVer ver{entry.version};
    auto epoch = entry.epoch;
    if (!*epoch) { fail("invalid catalog epoch"); return; }
    m_table->metadata(ver, epoch);
    if (!decode(entry.json, *m_table, true) || !accept(*m_table)) return;
    m_existing = m_table->columns().length();
    if (!validStarts(entry.starts)) {
      fail("invalid catalog series starts");
      return;
    }
    if (m_schema && version().minor() > ver.minor()) {
      m_row = ZuMv(row);
      auto prior = ZuMv(m_table);
      m_table = new ZdfDB::Table{m_store, m_shard, m_key, m_name};
      m_table->metadata(version(), epoch);
      if (!encode(prior)) return;
    }
    for (unsigned i = 0; i < m_existing; ++i)
      m_table->editColumn()[i].start = entry.starts[i];
  } else {
    if (!m_schema || m_mode != OpenMode::CreateIfMissing) {
      fail("dataframe does not exist");
      return;
    }
    auto epoch = proposedEpoch();
    if (!*epoch) {
      fail("invalid proposed epoch");
      return;
    }
    m_table->metadata(version(), epoch);
    if (!encode()) return;
  }
  auto n = m_table->columns().length();
  if (component(n - 1).length() > IDSize_) {
    fail("dataframe component name exceeds the storage limit");
    return;
  }
  inspect(0);
}

bool Store::Open::accept(const ZdfDB::Table &frame)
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
  if (!compare(frame.columns(), m_supplied, version().minor() > ver.minor())) return false;
  if (m_values || frame.constants() || hasIDField(*m_schema)) {
    const auto &layout = *frame.schema();
    if (!sameValueFields(layout, *m_schema)) {
      fail("incompatible dataframe constant fields");
      return false;
    }
    if (m_values) {
      TableString incoming, stored;
      if (!encodeValues(incoming, layout, *m_schema, m_key.name, m_values) ||
	  !encodeValues(stored, layout, layout, m_key.name, frame.constants()) ||
	  incoming != stored) {
	fail("incompatible dataframe constant values");
	return false;
      }
    }
  }
  return true;
}

bool Store::Open::compare(
  const ZdfDB::Table::ColList &stored, const ZdfDB::Table::ColList &given, bool prefix)
{
  namespace Prop = ZfVFieldProp;
  auto propMask = Prop::Index() | Prop::Enum() | Prop::Flags();
  auto n = stored.length() < given.length() ? stored.length() : given.length();
  for (unsigned i = 0; i < n; ++i) {
    const auto &l = stored[i];
    const auto &r = given[i];
    if (ZdfDB::Table::compatible(l, r)) continue;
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

bool Store::Open::decode(ZuCSpan json, ZdfDB::Table &frame, bool restore)
{
  using Node = ZfJSON::AnyNode;
  TableString bytes{json};
  auto parsed = ZfJSON::scan(bytes);
  auto &roots = parsed.p<1>();
  if (!roots || parsed.p<0>() != bytes.length() || roots->data<Node::Array>().length() != 1) {
    fail("invalid catalog JSON");
    return false;
  }
  auto &doc = (*roots)[0];
  auto handler = ZfJSON::handler<ZfSchemaData>(doc);
  if (!handler.valid) { fail("invalid catalog schema object"); return false; }
  auto factory = frame.factory();
  ZmRef<ZfSchemaData> data = new ZfSchemaData{};
  handler.load(*data);
  if (auto result = factory->loadSchema(ZuMv(data)); result.type()) {
    ZiLogEvent(ZuMv(result.p<1>()));
    fail("invalid catalog schema");
    return false;
  }
  if (!factory->allocFn) { fail("unfinished catalog schema"); return false; }
  if (auto error = ZdfDB::Table::describe(factory, frame.editColumn())) {
    ZiLogEvent(ZuMv(error));
    fail("invalid catalog series");
    return false;
  }
  if (!restore) return true;
  Node *constants = nullptr;
  for (auto &entry : doc->data<Node::Object>()) {
    if (entry.p<0>() != "constants") continue;
    if (constants) { fail("duplicate frame constants object"); return false; }
    constants = entry.p<1>();
  }
  return !constants || decodeValues(constants, frame);
}

bool Store::Open::decodeValues(ZfJSON::AnyNode *doc, ZdfDB::Table &frame)
{
  using Node = ZfJSON::AnyNode;
  const auto &schema = *frame.schema();
  const ZfVField *id = nullptr;
  unsigned idSlot = 0;
  unsigned count = 0;
  for (unsigned slot = 0; slot < schema.fields.length(); ++slot) {
    auto field = schema.fields[slot];
    if (!valueField(*field)) continue;
    if (idField(*field)) {
      if (id || field->type->code != TC::String || !m_key.name.length()) {
	fail("invalid frame ID field");
	return false;
      }
      id = field;
      idSlot = slot;
    } else {
      ++count;
    }
  }
  if (!doc || !doc->has<Node::Object>() || doc->data<Node::Object>().length() != count) {
    fail("invalid frame constants object");
    return false;
  }
  if (!id && !count) return true;
  auto object = ZuPtr{static_cast<ZfVTuple *>(frame.factory()->alloc())};
  if (id) id->set.set<TC::String>(object.ptr(), idSlot, m_key.name);
  using Seen = ZtArray<uint8_t, ZtArrayHeapID<"ZdfDB.Constants.Seen">>;
  auto seen = ZtScratch(Seen, schema.fields.length());
  seen.length(schema.fields.length());
  for (auto &value : seen) value = 0;
  for (auto &value : doc->data<Node::Object>()) {
    auto slot = schema.lookup(value.p<0>());
    if (slot < 0 || seen[slot] || !valueField(*schema.fields[slot]) ||
	schema.fields[slot] == id ||
	!loadValue(value.p<1>(), *schema.fields[slot], slot, object.ptr())) {
      fail("invalid frame constant value");
      return false;
    }
    seen[slot] = 1;
  }
  frame.tableValues(id, ZuMv(object));
  return true;
}

bool Store::Open::encode(const ZdfDB::Table *prior)
{
  {
    ZmRef<ZfSchemaData> data;
    if (auto result = m_schema->saveSchema(data); result.type()) {
      ZiLogEvent(ZuMv(result.p<1>()));
      fail("cannot encode catalog schema");
      return false;
    }
    ZfJSON::save(m_json, *data);
  }
  if (!decode(m_json, *m_table)) return false;
  const ZfVSchema *input = m_schema;
  auto values = m_values;
  if (!values && prior && prior->constants()) {
    input = prior->schema();
    values = prior->constants();
  }
  if (!values && !hasIDField(*input)) return true;
  TableString constants;
  if (!encodeValues(constants, *m_table->schema(), *input, m_key.name, values)) {
    fail("invalid initial dataframe constants");
    return false;
  }
  m_json.length(m_json.length() - 1);
  m_json << ",\"constants\":" << constants << '}';
  auto parsed = ZfJSON::scan(constants);
  auto &roots = parsed.p<1>();
  if (!roots || parsed.p<0>() != constants.length() ||
      roots->data<ZfJSON::AnyNode::Array>().length() != 1) {
    fail("invalid initial dataframe constants JSON");
    return false;
  }
  return decodeValues((*roots)[0], *m_table);
}

bool Store::Open::validStarts(const Starts &starts) const
{
  if (starts.length() != m_existing || !starts.length() || starts[0]) return false;
  for (auto start : starts)
    if (start == MaxOffset) return false;
  return true;
}

ZuDateTime Store::Open::proposedEpoch() const
{
  if (m_epoch.type()) return m_epoch.p<ZuDateTime>();
  ZuDateTime epoch;
  auto slot = ZfVField::cget(ZfVFieldConstant::Deflt);
  for (const auto &info : m_supplied) {
    if (info.codec != Codec::Time) continue;
    auto value = info.field->constant.get<ZfFieldTC::DateTime>(slot, info.slot);
    if (!*value) value = DefltEpoch();
    if (!*epoch || value < epoch) epoch = value;
  }
  return *epoch ? epoch : DefltEpoch();
}

TableString Store::Open::component(ColIndex i) const
{
  TableString name;
  name << m_name << '/' << ZuBoxed(i);
  return name;
}

bool Store::Open::epochMatches(const DB::Column &series)
{
  auto found = series.epoch;
  auto expected = m_table->epoch();
  if (found == expected) return true;
  ZiLOG(Fatal, "ZdfDBStore", ([key = m_name, id = series.id, found, expected](auto &s) {
    s << key << ": time series " << ZuBoxed(id) << " has epoch "
      << found << ", expected " << expected;
  }));
  finish();
  return false;
}

void Store::Open::inspect(ColIndex i)
{
  if (!admitting()) { finish(); return; }
  if (i == m_table->columns().length()) { inspected(); return; }
  IDString name{component(i)};
  m_store->colCatalog()->find<1>(m_shard, ZuFwdTuple(name), [
    self = ZmRef(this), i
  ](ColRef row) {
    self->inspected(i, ZuMv(row));
  });
}

void Store::Open::inspected(ColIndex i, ColRef row)
{
  if (!admitting()) { finish(); return; }
  if (row) {
    auto codec = m_table->columns()[i].codec;
    if (i >= m_existing || row->data().type != codec) {
      fail("catalog component collides with a stored series");
      return;
    }
    if (codec != Codec::Time || epochMatches(row->data()))
      dispatchColumn(codec, [this, i, row = ZuMv(row)]<typename Column>() mutable {
	open<Column>(i, ZuMv(row));
      });
    return;
  }
  if (i < m_existing && (m_mode != OpenMode::CreateIfMissing || m_row)) {
    fail("missing stored component");
    return;
  }
  step(i + 1, false);
}

template <typename L>
void Store::Open::dispatchColumn(Codec::T codec, L fn)
{
  using IntDelta = DeltaDecoder<IntDecoder>;
  using DecimalDelta = DeltaDecoder<DecimalDecoder>;
  switch (codec) {
    case Codec::Int: fn.template operator()<Column<IntDecoder>>(); break;
    case Codec::IntDelta: fn.template operator()<Column<IntDelta>>(); break;
    case Codec::IntDelta2: fn.template operator()<Column<DeltaDecoder<IntDelta>>>(); break;
    case Codec::Plain: fn.template operator()<Column<DecimalDecoder>>(); break;
    case Codec::Delta: fn.template operator()<Column<DecimalDelta>>(); break;
    case Codec::Delta2: fn.template operator()<Column<DeltaDecoder<DecimalDelta>>>(); break;
    case Codec::Float: fn.template operator()<Column<FloatDecoder>>(); break;
    case Codec::Time: fn.template operator()<TimeColumn>(); break;
    case Codec::Sym: fn.template operator()<SymColumn>(); break;
    case Codec::Str: fn.template operator()<StrColumn>(); break;
    case Codec::Bytes: fn.template operator()<ByteColumn>(); break;
    default: fail("invalid component codec"); break;
  }
}

template <typename Column>
void Store::Open::open(ColIndex i, ColRef row)
{
  ZmRef<Column> series = new Column{m_store, ZuMv(row)};
  series->open([self = ZmRef(this), i](ZmRef<Column> series) mutable {
    self->opened(i, false, ZuMv(series));
  });
}

template <typename Column>
void Store::Open::opened(ColIndex i, bool creating, ZmRef<Column> series)
{
  if (!series || !admitting()) { fail("component open failed"); return; }
  auto &info = m_table->editColumn()[i];
  auto count = series->count();
  if (count >= MaxOffset - info.start) {
    fail("component offset exceeds the logical range");
    return;
  }
  m_table->extend(info.start + count);
  series->tableOwner(m_table, i);
  info.column = ZuMv(series);
  step(i + 1, creating);
}

void Store::Open::step(ColIndex i, bool creating)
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
  auto &list = m_table->editColumn();
  const auto next = m_table->count();
  m_starts.size(list.length());
  for (unsigned i = 0; i < list.length(); ++i) {
    auto &info = list[i];
    if (i >= m_existing) info.start = next;
    m_starts.push(info.start);
  }
  if (!m_row) {
    if (m_store->m_major) insert(false);
    else m_store->claimMajor(this);
    return;
  }

  m_store->m_tblCatalog->update(ZuMv(m_row), [this](TableRow *row) {
    if (!row || !admitting()) { fail("catalog update failed"); return; }
    auto &entry = row->data();
    entry.version = m_table->version().value();
    entry.json = ZuMv(m_json);
    entry.starts = ZuMv(m_starts);
    if (!row->commit()) { fail("catalog update failed"); return; }
    create(0);
  });
}

void Store::Open::create(ColIndex i)
{
  if (!admitting()) { finish(); return; }
  auto &list = m_table->columns();
  while (i < list.length()) {
    const auto &series = list[i].column;
    if (!series.type() && !series.p<0>()) break;
    ++i;
  }
  if (i == list.length()) {
    m_store->publishTbl(m_table);
    finish(ZuMv(m_table));
    return;
  }

  dispatchColumn(list[i].codec, [this, i]<typename Column>() {
    create<Column>(i);
  });
}

template <typename Column>
void Store::Open::create(ColIndex i)
{
  auto epoch = m_table->columns()[i].codec == Codec::Time ? m_table->epoch() : ZuDateTime{0};
  m_store->insertColumn<Column>(m_shard, IDString{component(i)}, epoch,
    [self = ZmRef(this), i](ZmRef<Column> series) mutable {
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
  ZiLOG(Error, "ZdfDBStore", ([key = m_name, why = ZeString{why}](auto &s) {
    s << key << ": " << why;
  }));
  finish();
}

void Store::Open::finish(ZmRef<ZdfDB::Table> frame)
{
  auto fn = ZuMv(m_fn);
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

void Store::openTbl(TableKey key, OpenTblFn fn)
{
  openTbl_(ZuMv(key), {}, nullptr, OpenMode::FindOnly, {}, nullptr, ZuMv(fn));
}

void Store::openTbl(TableKey key, ZuSemVer minimum, OpenTblFn fn)
{
  openTbl_(ZuMv(key), minimum, nullptr, OpenMode::FindOnly, {}, nullptr, ZuMv(fn));
}

void Store::openTbl(
  TableKey key, ZuSemVer version, ZfVSchema *schema,
  OpenMode::T mode, OpenEpoch epoch, OpenTblFn fn)
{
  openTbl_(ZuMv(key), version, schema, mode, epoch, nullptr, ZuMv(fn));
}

void Store::openTbl(
  TableKey key, ZuSemVer version, ZfVSchema *schema,
  OpenMode::T mode, OpenEpoch epoch, const void *values, OpenTblFn fn)
{
  openTbl_(ZuMv(key), version, schema, mode, epoch, values, ZuMv(fn));
}

void Store::openTbl_(
  TableKey key, Version version, ZfVSchema *schema,
  OpenMode::T mode, OpenEpoch epoch, const void *values, OpenTblFn fn)
{
  auto name = canonical(key);
  auto shard = route(m_db, name);
  run(shard, [
    this, shard, key = ZuMv(key), name = ZuMv(name),
    version, schema, mode, epoch, values, fn = ZuMv(fn)
  ]() mutable {
    if (!admitting() || name.length() + 2 > IDSize_ || (values && !schema)) {
      fn(nullptr);
      return;
    }
    auto request = ZmRef<Open>{new Open{
      this, shard, ZuMv(key), ZuMv(name), version, schema, mode, epoch, values, ZuMv(fn)
    }};
    request->start();
  });
}

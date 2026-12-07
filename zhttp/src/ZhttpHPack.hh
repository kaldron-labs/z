//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z HTTP/2 HPACK codec

#ifndef ZhttpHPack_HH
#define ZhttpHPack_HH

#ifndef ZhttpLib_HH
#include <zof/ZhttpLib.hh>
#endif

#include <zof/ZuPtr.hh>

#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmLHash.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtEnum.hh>

#include <zof/ZhttpCompression.hh>

namespace Zhttp {

namespace H2 {

struct Field {
  ZuBSpan	name;
  ZuBSpan	value;

  bool equals(const Field &field) const {
    return name == field.name && value == field.value;
  }
  int cmp(const Field &field) const {
    if (int i = name.cmp(field.name)) return i;
    return value.cmp(field.value);
  }
  friend bool operator ==(const Field &l, const Field &r) {
    return l.equals(r);
  }
  friend int operator <=>(const Field &l, const Field &r) {
    return l.cmp(r);
  }
  uint32_t hash() const { return name.hash() ^ value.hash(); }
};

struct DecodedField {
  ZuBSpan	name;
  ZuSpan<uint8_t> value;
};

#define Zhttp_HPack_(Key, Value) \
  StaticEntry<ZuStringT<Key>, ZuStringT<Value>>
#define Zhttp_HPack(KV) \
  ZuPP_Defer(Zhttp_HPack_)(ZuPP_Strip(KV))
#define ZhttpHPackTbl(...) \
  ZuTypeList<ZuPP_Eval_(ZuPP_MapComma(Zhttp_HPack, __VA_ARGS__))>

using HPackTbl = ZhttpHPackTbl(
  (":authority", ""), (":method", "GET"), (":method", "POST"),
  (":path", "/"), (":path", "/index.html"), (":scheme", "http"),
  (":scheme", "https"), (":status", "200"), (":status", "204"),
  (":status", "206"), (":status", "304"), (":status", "400"),
  (":status", "404"), (":status", "500"), ("accept-charset", ""),
  ("accept-encoding", "gzip, deflate"), ("accept-language", ""),
  ("accept-ranges", ""), ("accept", ""),
  ("access-control-allow-origin", ""), ("age", ""), ("allow", ""),
  ("authorization", ""), ("cache-control", ""),
  ("content-disposition", ""), ("content-encoding", ""),
  ("content-language", ""), ("content-length", ""),
  ("content-location", ""), ("content-range", ""),
  ("content-type", ""), ("cookie", ""), ("date", ""), ("etag", ""),
  ("expect", ""), ("expires", ""), ("from", ""), ("host", ""),
  ("if-match", ""), ("if-modified-since", ""), ("if-none-match", ""),
  ("if-range", ""), ("if-unmodified-since", ""), ("last-modified", ""),
  ("link", ""), ("location", ""), ("max-forwards", ""),
  ("proxy-authenticate", ""), ("proxy-authorization", ""),
  ("range", ""), ("referer", ""), ("refresh", ""), ("retry-after", ""),
  ("server", ""), ("set-cookie", ""), ("strict-transport-security", ""),
  ("transfer-encoding", ""), ("user-agent", ""), ("vary", ""),
  ("via", ""), ("www-authenticate", ""));

ZtEnumStruct(ZhttpAPI, HPackFailure, int8_t,
  None, Truncated, Integer, String, Index, Capacity, HeaderList);

using HPackString =
  ZtBArray<ZtArrayHeapID<"Zhttp.H2.HPack.String">>;

struct HPackEntry {
  HPackString	name;
  HPackString	value;
  uint32_t	size = 0;
};

using HPackEntries =
  ZtArray<HPackEntry, ZtArrayHeapID<"Zhttp.H2.HPack.Entries">>;
using HPackBytes =
  ZtArray<uint8_t, ZtArrayHeapID<"Zhttp.H2.HPack.Bytes",
    ZtArraySharded<true>>>;
ZuDerive(HPackScratch, HPackBytes);
using HPackNameSet = ZmHashKV<
  HPackString, bool,
  ZmHashLock<ZmNoLock,
    ZmHashHeapID<"Zhttp.H2.HPack.NeverIndex">>>;

ZtEnumStruct(ZhttpAPI, HPackSeedState, int8_t,
  Cold, Warm, Reserved, Frozen, Disabled);

struct HPackWarmEntry {
  ZuBSpan	name;
  ZuBSpan	value;
  ZuBSpan	incremental;
  ZuBSpan	fallback;
  uint32_t	size = 0;
};

using HPackWarmEntries =
  ZtArray<HPackWarmEntry, ZtArrayHeapID<"Zhttp.H2.HPack.Warm">>;

class ZhttpAPI HPackTable {
public:
  bool capacity(uint32_t);
  bool insert(ZuBSpan, ZuBSpan);
  bool lookup(uint64_t, Field &) const;
  void reset();

  uint32_t capacity() const { return m_capacity; }
  uint32_t used() const { return m_used; }
  unsigned count() const { return m_entries.length() - m_head; }

private:
  void evict_();
  void compact_();

  HPackEntries	m_entries;
  unsigned	m_head = 0;
  uint32_t	m_capacity = 0;
  uint32_t	m_used = 0;
};

struct HPackTxEntry {
  uint64_t	abs = 0;
  uint32_t	size = 0;
  HPackString	name;
  HPackString	value;
};

struct HPackTxExactEntry {
  uint64_t	abs = 0;
  Field		key;

  static Field KeyAxor(const HPackTxExactEntry &entry) {
    return entry.key;
  }
};

struct HPackTxNameEntry {
  uint64_t		abs = 0;
  Compression::NameView key;

  static Compression::NameView KeyAxor(
      const HPackTxNameEntry &entry) {
    return entry.key;
  }
};

using HPackTxEntries =
  ZtArray<HPackTxEntry, ZtArrayHeapID<"Zhttp.H2.HPack.TxEntries">>;
using HPackTxExact = ZmLHash<HPackTxExactEntry,
  ZmLHashKey<HPackTxExactEntry::KeyAxor,
    ZmLHashLocal<>>>;
using HPackTxNames = ZmLHash<HPackTxNameEntry,
  ZmLHashKey<HPackTxNameEntry::KeyAxor,
    ZmLHashLocal<>>>;

struct HPackTxExactHash : ZmHeap<HPackTxExactHash>, HPackTxExact {
friend inline ZuStringT<"Zhttp.HPack.Exact"> ZmHeapID(HPackTxExactHash *);
  using HPackTxExact::HPackTxExact;
};
struct HPackTxNameHash : ZmHeap<HPackTxNameHash>, HPackTxNames {
friend inline ZuStringT<"Zhttp.HPack.Names"> ZmHeapID(HPackTxNameHash *);
  using HPackTxNames::HPackTxNames;
};

class ZhttpAPI HPackTxTable {
public:
  bool init(uint32_t);
  void final();
  bool capacity(uint32_t);
  const HPackTxEntry *find(Field) const;
  const HPackTxEntry *findName(ZuBSpan) const;
  bool insert(Field);

  uint32_t capacity() const { return m_capacity; }
  uint32_t localCapacity() const { return m_localCapacity; }
  uint32_t used() const { return m_used; }
  uint64_t insertCount() const { return m_insertCount; }
  unsigned count() const { return m_entries.length() - m_head; }
  unsigned orderSlots() const { return m_entries.size(); }
  unsigned exactSlots() const { return m_exact ? m_exact->size() : 0; }
  unsigned nameSlots() const { return m_names ? m_names->size() : 0; }
  unsigned exactResized() const {
    return m_exact ? m_exact->resized() : 0;
  }
  unsigned nameResized() const {
    return m_names ? m_names->resized() : 0;
  }

private:
  const HPackTxEntry *findAbs_(uint64_t) const;
  bool dropOldest_();
  void compact_();
  void rebuild_();

  HPackTxEntries		m_entries;
  ZuPtr<HPackTxExactHash>	m_exact;
  ZuPtr<HPackTxNameHash>	m_names;
  unsigned			m_head = 0;
  uint64_t			m_insertCount = 0;
  uint32_t			m_capacity = 0;
  uint32_t			m_localCapacity = 0;
  uint32_t			m_used = 0;
};

class ZhttpAPI HPack {
public:
  static bool staticField(uint64_t, Field &);
  static int staticIndex(ZuBSpan, ZuBSpan);
  static int staticNameIndex(ZuBSpan);
};

ZtEnumStruct(ZhttpAPI, HPackRep, int8_t,
  Indexed, Incremental, NonIndexed, NeverIndexed);

struct HPackPlan {
  Field		field;
  uint64_t	index = 0;
  HPackRep::T	rep = HPackRep::NonIndexed;
};

struct HPackUpdates {
  uint64_t	generation = 0;
  uint32_t	first = 0;
  uint32_t	second = 0;
  uint8_t	count = 0;
};

class ZhttpAPI HPackDecoder {
public:
  bool init(uint32_t capacity, uint64_t maxHeaderListSize);
  void reset();
  void final();

  template <typename FieldFn>
  int process(ZuSpan<uint8_t> input, FieldFn &&field) {
    if (m_pending)
      return resume(input, ZuFwd<FieldFn>(field));
    unsigned offset = 0, n = input.length();
    while (offset < n) {
      unsigned before = offset;
      Decoded decoded;
      bool emitted = false;
      int state = decode_(input, offset, decoded, emitted);
      if (state < 0) return -1;
      if (!state) {
	for (unsigned i = before; i < n; ++i)
	  m_pending.push(input[i]);
	return 0;
      }
      if (emitted && !emit_(decoded, field)) return -1;
    }
    return 1;
  }

  template <typename FieldFn>
  int resume(ZuSpan<uint8_t> input, FieldFn &&field) {
    if (!m_pending)
      return process(input, ZuFwd<FieldFn>(field));
    for (unsigned i = 0, n = input.length(); i < n; ++i)
      m_pending.push(input[i]);
    while (m_pending) {
      unsigned offset = 0;
      Decoded decoded;
      bool emitted = false;
      int state = decode_(m_pending, offset, decoded, emitted);
      if (state < 0) return -1;
      if (!state) return 0;
      if (emitted && !emit_(decoded, field)) return -1;
      m_pending.shift(offset);
    }
    return 1;
  }

  bool finish();
  HPackFailure::T failure() const { return m_failure; }
  const HPackTable &table() const { return m_table; }

private:
  struct Decoded {
    ZuBSpan	name;
    ZuSpan<uint8_t> value;
    ZuBSpan	indexedValue;
    bool	huffman = false;
    bool	indexed = false;
    bool	indexing = false;
  };

  template <typename FieldFn>
  bool emit_(const Decoded &decoded, FieldFn &field) {
    if (!decoded.huffman && !decoded.indexed) {
      DecodedField value{decoded.name, decoded.value};
      if (!account_({value.name, value.value})) return false;
      if (decoded.indexing && !m_table.insert(value.name, value.value)) {
	fail_(HPackFailure::Capacity);
	return false;
      }
      field(value);
      return true;
    }
    ZuBSpan source = decoded.indexed ? decoded.indexedValue : decoded.value;
    uint64_t length_ = decoded.huffman ?
      Compression::Huffman::declen(source.length()) : source.length();
    if (length_ > UINT_MAX) return fail_(HPackFailure::String) >= 0;
    unsigned length = unsigned(length_);
    auto storage = ZtScratch(HPackScratch, length, length);
    if (decoded.huffman) {
      int64_t n = Compression::Huffman::decode(storage.span(), source);
      if (n < 0) return fail_(HPackFailure::String) >= 0;
      storage.length(uint64_t(n));
    } else
      storage = source;
    DecodedField value{decoded.name, storage.span()};
    if (!account_({value.name, value.value})) return false;
    if (decoded.indexing && !m_table.insert(value.name, value.value)) {
      fail_(HPackFailure::Capacity);
      return false;
    }
    field(value);
    return true;
  }

  int decode_(ZuSpan<uint8_t>, unsigned &, Decoded &, bool &);
  bool indexed_(uint64_t, Decoded &);
  template <unsigned Bits, bool Indexing>
  int literal_(ZuSpan<uint8_t>, unsigned &, Decoded &);
  template <unsigned Bits, uint8_t Huffman>
  int string_(ZuBSpan, unsigned &, HPackString &);
  template <unsigned Bits, uint8_t Huffman>
  int value_(ZuSpan<uint8_t>, unsigned &, ZuSpan<uint8_t> &, bool &);
  bool account_(Field);
  int fail_(HPackFailure::T);

  HPackTable	m_table;
  HPackBytes	m_pending;
  HPackString	m_name;
  uint64_t	m_maxHeaderListSize = 0;
  uint64_t	m_headerListSize = 0;
  uint32_t	m_maxCapacity = 0;
  HPackFailure::T m_failure = HPackFailure::None;
  bool		m_capacityAllowed = true;
};

class ZhttpAPI HPackEncoder {
public:
  HPackEncoder() : m_neverIndex{new HPackNameSet} { }

  bool init(uint32_t);
  void reset();
  void final();
  bool peerCapacity(uint32_t);
  template <typename Seeds>
  bool bind(const Seeds &plans) {
    using Plan = ZuDecay<decltype(plans[0])>;
    using Seed = ZuDecay<decltype(plans[0].entries[0])>;
    m_plans.length(0);
    m_plans.ensure(plans.length());
    uint32_t capacity = m_table.capacity();
    m_seedCapacity = capacity;
    if (!capacity || !plans.length()) {
      m_seedState = HPackSeedState::Disabled;
      return true;
    }
    for (unsigned p = 0, n = plans.length(); p < n; ++p) {
      const Plan &plan = plans[p];
      auto bound = new (m_plans.push()) BoundPlan();
      bound->seedData = plan.entries.data();
      bound->seedAt = [](const void *data, unsigned i) {
	const auto &seed = static_cast<const Seed *>(data)[i];
	return HPackWarmEntry{
	  seed.name, seed.value,
	  seed.incremental, seed.fallback, seed.size};
      };
      uint64_t total = 0;
      for (unsigned i = 0, l = plan.entries.length(); i < l; ++i)
	total += plan.entries[i].size;
      if (total > uint32_t(-1) ||
	  !bound->lookup.init(uint32_t(total)) ||
	  !bound->lookup.capacity(uint32_t(total)))
	return false;
      for (unsigned i = 0, l = plan.entries.length(); i < l; ++i)
	if (!bound->lookup.insert(
	      {plan.entries[i].name, plan.entries[i].value}))
	  return false;
      if (!bound->table.init(m_localCapacity) ||
	  !bound->table.capacity(capacity))
	return false;
      for (unsigned i = 0, l = plan.entries.length(); i < l; ++i) {
	auto seed = bound->seed(i);
	if (seed.size > capacity - bound->table.used()) break;
	if (!bound->table.insert({seed.name, seed.value})) return false;
	++bound->selected;
      }
      m_suppressed.ensure(bound->selected);
    }
    m_plan = nullptr;
    m_seedState = HPackSeedState::Warm;
    return true;
  }
  bool beginBlock(unsigned plan, bool &bootstrap);
  void commitBlock();
  void rollbackBlock();
  bool reserved() const { return m_seedState == HPackSeedState::Reserved; }
  HPackSeedState::T seedState() const { return m_seedState; }
  const HPackBytes &updateBytes() const { return m_updateBytes; }
  void commitUpdates();

  template <typename Bytes>
  int emitFixed(Bytes &out, Field field, bool bootstrap, bool never = false) {
    never |= neverIndexed(field.name);
    if (bootstrap && m_plan)
      if (auto entry = m_plan->lookup.find(field)) {
	if (never) {
	  if (entry->abs < m_plan->selected &&
	      !m_suppressed[unsigned(entry->abs)]) {
	    m_suppressed[unsigned(entry->abs)] = 1;
	    ++m_suppressedCount;
	  }
	  return emitLookup(out, field, true);
	}
	auto seed = m_plan->seed(unsigned(entry->abs));
	Compression::putBytes(
	  out, entry->abs < m_plan->selected ?
	    seed.incremental : seed.fallback);
	return int(out.length());
      }
    return emitLookup(out, field, never);
  }
  template <typename Bytes>
  int emitRuntime(Bytes &out, Field field, bool never = false) const {
    return emitLookup(out, field, never);
  }
  void neverIndex(ZuBSpan);
  bool neverIndexed(ZuBSpan) const;
  uint64_t nameIndex(ZuBSpan) const;
  HPackPlan plan(Field, bool never = false) const;
  HPackUpdates updates() const;
  void commit(const HPackPlan &);
  void commit(const HPackUpdates &);

  template <typename Bytes>
  int emit(Bytes &out, const HPackPlan &plan) const {
    switch (plan.rep) {
      case HPackRep::Indexed:
	return Compression::putPref(out, 0x80, 7, plan.index) < 0 ?
	  -1 : int(out.length());
      case HPackRep::Incremental:
      case HPackRep::NonIndexed:
      case HPackRep::NeverIndexed:
	break;
    }
    uint8_t prefix =
      plan.rep == HPackRep::Incremental ? 0x40 :
      plan.rep == HPackRep::NeverIndexed ? 0x10 : 0x00;
    unsigned bits = plan.rep == HPackRep::Incremental ? 6 : 4;
    if (Compression::putPref(out, prefix, bits, plan.index) < 0)
      return -1;
    if (!plan.index &&
	Compression::putString(out, 0, 7, plan.field.name) < 0)
      return -1;
    int n = Compression::putString(out, 0, 7, plan.field.value);
    return n < 0 ? -1 : int(out.length());
  }

  template <typename Bytes>
  int emit(Bytes &out, const HPackUpdates &updates) const {
    for (unsigned i = 0; i < updates.count; ++i)
      if (Compression::putPref(
	  out, 0x20, 5, i ? updates.second : updates.first) < 0)
	return -1;
    return int(out.length());
  }

  template <typename Bytes>
  int field(Bytes &out, Field field, bool never = false) {
    auto plan_ = plan({field.name, field.value}, never);
    if (emit(out, plan_) < 0) return -1;
    commit(plan_);
    return int(out.length());
  }

  const HPackTxTable &table() const { return m_table; }

private:
  struct BoundPlan {
    using SeedAt = HPackWarmEntry (*)(const void *, unsigned);

    HPackTxTable	lookup;
    HPackTxTable	table;
    const void		*seedData = nullptr;
    SeedAt		seedAt = nullptr;
    unsigned		selected = 0;

    HPackWarmEntry seed(unsigned i) const {
      return seedAt(seedData, i);
    }
  };
  using BoundPlans =
    ZtArray<BoundPlan, ZtArrayHeapID<"Zhttp.H2.HPack.BoundPlans">>;

  template <typename Bytes>
  int emitLookup(Bytes &out, Field field, bool never) const {
    never |= neverIndexed(field.name);
    if (!never) {
      int index = HPack::staticIndex(field.name, field.value);
      if (index > 0)
	return Compression::putPref(out, 0x80, 7, unsigned(index)) < 0 ?
	  -1 : int(out.length());
    }
    const auto &lookup = m_table;
    if (!never)
      if (auto entry = lookup.find(field)) {
	uint64_t index = 62 + lookup.insertCount() - entry->abs - 1;
	return Compression::putPref(out, 0x80, 7, index) < 0 ?
	  -1 : int(out.length());
      }
    uint64_t nameIndex = 0;
    int staticName = HPack::staticNameIndex(field.name);
    if (staticName > 0)
      nameIndex = unsigned(staticName);
    else if (auto entry = lookup.findName(field.name))
      nameIndex = 62 + lookup.insertCount() - entry->abs - 1;
    uint8_t prefix = never ? 0x10 : 0;
    if (Compression::putPref(out, prefix, 4, nameIndex) < 0 ||
	(!nameIndex && Compression::putString(out, 0, 7, field.name) < 0) ||
	Compression::putString(out, 0, 7, field.value) < 0)
      return -1;
    return int(out.length());
  }

  void detachNeverIndex();
  void pending_(uint32_t);
  void prepareUpdates();

  HPackTxTable	m_table;
  HPackBytes	m_updateBytes;
  ZmRef<HPackNameSet>	m_neverIndex;
  uint64_t	m_generation = 0;
  uint32_t	m_localCapacity = 0;
  uint32_t	m_peerCapacity = 4096;
  uint32_t	m_signalledCapacity = 4096;
  uint32_t	m_pendingMin = 0;
  uint32_t	m_pendingFinal = 0;
  using Suppressed =
    ZtArray<uint8_t, ZtArrayHeapID<"Zhttp.H2.HPack.Suppressed">>;
  Suppressed	m_suppressed;
  unsigned	m_suppressedCount = 0;
  BoundPlans	m_plans;
  BoundPlan	*m_plan = nullptr;
  uint32_t	m_seedCapacity = 0;
  HPackSeedState::T m_seedState = HPackSeedState::Cold;
  bool		m_pending = false;
};

} // namespace H2

} // namespace Zhttp

#endif /* ZhttpHPack_HH */

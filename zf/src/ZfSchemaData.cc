//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Save and restore schema descriptors.

#include <zof/ZfTuple.hh>

#include <zof/ZuIntrin.hh>
#include <zof/ZmLHash.hh>
#include <zof/ZePlatform.hh>

#define ZfVSchema_Impl(T) \
  ZfStructImpl(T) \
  ZfStructImpl(T, JSON)
ZfVSchema_Impl(ZfVSchemaEntry)
ZfVSchema_Impl(ZfVSchemaEnum)
ZfVSchema_Impl(ZfVSchemaFlags)
ZfVSchema_Impl(ZfVSchemaUDT)
ZfVSchema_Impl(ZfVSchemaFmt)
ZfVSchema_Impl(ZfVSchemaField)
ZfVSchema_Impl(ZfVSchemaType)
ZfVSchema_Impl(ZfSchemaStorage)
ZfVSchema_Impl(ZfSchemaRecord)
#undef ZfVSchema_Impl

ZfVSchemaMap::ZfVSchemaMap(const ZfVSchemaMap &src) : m_valid{src.m_valid}
{
  auto it = src.values();
  while (auto node = it()) (void)add(node->val(), node->key());
}

ZfVSchemaMap &ZfVSchemaMap::operator =(const ZfVSchemaMap &src)
{
  if (this != &src) *this = ZfVSchemaMap{src};
  return *this;
}

bool ZfVSchemaMap::add(ZuCSpan name, int value)
{
  if (m_names.find(name) || m_values.find(value)) {
    m_valid = false;
    return false;
  }
  auto node = m_names.add(ZfVSchemaString{name}, value);
  m_values.add(value, ZuCSpan{node->key()});
  return true;
}

ZfVSchemaEntries ZfVSchemaMap::entries() const
{
  ZfVSchemaEntries result;
  auto it = values();
  result.size(it.count());
  while (auto node = it()) result.push(ZfVSchemaEntry{node->val(), node->key()});
  return result;
}

void ZfVSchemaMap::entries(const ZfVSchemaEntries &entries)
{
  ZfVSchemaMap map;
  for (auto &entry : entries)
    if (!map.add(entry.name, entry.value)) break;
  *this = ZuMv(map);
}

ZuCSpan ZfVSchemaMap::name(int i) const
{
  if (auto node = m_values.find(i)) return node->val();
  return i < 0 ? ZuCSpan{} : ZuCSpan{"Unknown"};
}

int ZfVSchemaMap::value(ZuCSpan name) const
{
  if (auto node = m_names.find(name)) return node->val();
  return -1;
}

void ZfVSchemaFlags::print(uint128_t v, ZuVStream &out, const ZtVFmt &fmt) const
{
  auto it = map.values();
  bool first = true;
  while (auto node = it()) {
    auto i = unsigned(node->key());
    if (i >= 128 || !(v & (uint128_t(1)<<i))) continue;
    if (!first) out << fmt.flagsDelim;
    first = false;
    out << node->val();
  }
}

uint128_t ZfVSchemaFlags::scan(ZuCSpan s, const ZtVFmt &fmt) const
{
  uint128_t v = 0;
  auto delim = fmt.flagsDelim;
  while (s) {
    auto end = delim ? s.find(delim) : -1;
    auto key = s;
    if (end >= 0) key.trunc(end);
    key.trim();
    auto i = unsigned(map.value(key));
    if (i >= 128) break;
    v |= uint128_t(1)<<i;
    if (end < 0) break;
    s.offset(end + delim.length());
  }
  return v;
}

bool ZfSchemaData::validProps(int code, ZfVFieldProp::T props)
{
  using namespace ZfFieldTC;
  bool enum_ = props & ZfVFieldProp::Enum();
  bool flags = props & ZfVFieldProp::Flags();
  if (!enum_ && !flags) return true;
  return enum_ != flags && ((code >= Int8 && code <= UInt128) ||
    (code >= Int8Vec && code <= UInt128Vec));
}

int ZfSchemaData::Storage::match(const ZfVSchema *schema, ZuCSpan id)
{
  if (!schema->storage->ids) return -1;
  auto entry = schema->storage->ids->find(id);
  return entry ? int(entry->val()) : -1;
}

void ZfSchemaData::publish()
{
  auto &fieldPtrs = storage->fieldPtrs;
  // One allocation backs the field and key views. Keep gaps in key IDs.
  uint64_t mask = 0;
  size_t count = storage->fields.length();
  for (auto &field : storage->fields) {
    mask |= field.keys;
    count += Zu_popcnt64(field.keys);
  }
  fieldPtrs.size(count);
  for (auto &field : storage->fields) fieldPtrs.push(&field);
  fields = {fieldPtrs.data(), storage->fields.length()};
  if (mask) {
    unsigned n = 64 - ZuIntrin::clz(mask);
    for (unsigned i = 0; i < n; ++i) {
      auto start = fieldPtrs.length();
      for (auto field : fields)
	if (field->keys & (uint64_t(1)<<i)) fieldPtrs.push(field);
      storage->keyFields.push(ZfVFieldSpan{fieldPtrs.data() + start, fieldPtrs.length() - start});
    }
    keyFields = storage->keyFields;
  }
  storage->finished = true;
}

namespace ZfVSchema_ {

namespace Prop = ZfVFieldProp;
using namespace ZfFieldTC;

template <unsigned Code>
struct Values : public ZmHeap<Values<Code>>, public ZfVFieldConstant::Values {
friend inline ZuStringT<"ZfSchema.Values"> ZmHeapID(Values *);

  VType<Code>	data[ZfVFieldConstant::Maximum]{};

  static const void *ptr(const void *o, unsigned c) {
    auto base = static_cast<const ZfVFieldConstant::Values *>(o);
    return &static_cast<const Values *>(base)->data[c - 1];
  }
};

struct NestedValues : public ZmHeap<NestedValues>, public ZfVFieldConstant::Values {
friend inline ZuStringT<"ZfFactory.NestedValues"> ZmHeapID(NestedValues *);

  ZfFactory::Owners	items;

  static const ZfFactory::Owners &owners(const void *o) {
    auto base = static_cast<const ZfVFieldConstant::Values *>(o);
    return static_cast<const NestedValues *>(base)->items;
  }

  ZfSchemaResult init(ZfVFieldType *type, ZuCSpan text) {
    auto nested = type->info.udt->schema;
    // VecScan reports framing separately from an early stop by the visitor.
    bool valid = true;
    auto append = [this, nested, &valid](ZuCSpan &s) {
      s.trim();
      ZuPtr<ZfVTuple> tuple{static_cast<ZfVTuple *>(nested->alloc())};
      if (nested->scan(tuple.ptr_(), s) != int(s.length()))
	return valid = false;
      items.push(ZuMv(tuple));
      s.offset(s.length());
      return true;
    };
    mask = 1U<<ZfVFieldConstant::Deflt;
    if (type->code == UDT) {
      if (!append(text)) return ZeEXCEPT(Error, "ZfFactory", "invalid nested default");
      get.get_.udt = [](const void *o, unsigned) -> const void * {
	return owners(o)[0].ptr_();
      };
    } else {
      if (!ZfStruct_::VecScan::scan<true>(text, ZtVFmt{}, append) || !valid)
	return ZeEXCEPT(Error, "ZfFactory", "invalid nested vector default");
      get.get_.udtVec = [](const void *o, unsigned, bool) -> ZfStruct_::UDTVec {
	auto &items = owners(o);
	return {items, items.length(), [](const void *p, uint64_t i) -> const void * {
	  return (*static_cast<const ZfFactory::Owners *>(p))[i].ptr_();
	}};
      };
    }
    return {};
  }
};

static void printNested(const ZfVField &field, unsigned i, ZfVSchemaString &s)
{
  auto c = ZfVField::cget(ZfVFieldConstant::Deflt);
  if (field.type->code == UDT)
    field.constant.print<UDT>(s, c, i, &field, ZtVFmt{});
  else
    field.constant.print<UDTVec>(s, c, i, &field, ZtVFmt{});
}

template <typename Fn>
static void constants(const ZfVField &field, Fn fn)
{
  using namespace ZfVFieldConstant;
  if (!(field.props & (Prop::Deflt() | Prop::Range()))) return;
  ZuSwitch::dispatch<N>(field.type->code, [&field, &fn](auto code) {
    if constexpr (code != UDT && code != UDTVec) {
      auto each = [&field](auto value) {
	if (field.props & Prop::Deflt()) value(Deflt, &ZfSchemaData::Text::deflt);
	if (field.props & Prop::Range()) {
	  value(Minimum, &ZfSchemaData::Text::minimum);
	  value(Maximum, &ZfSchemaData::Text::maximum);
	}
      };
      fn(code, each);
    }
  });
}

// Metadata alone has no object layout for a nested default.
struct NestedText : public ZmHeap<NestedText>, public ZfVFieldConstant::Values {
friend inline ZuStringT<"ZfSchema.NestedText"> ZmHeapID(NestedText *);

  ZfVSchemaString	text;

  explicit NestedText(ZfVSchemaString &&s) : text{ZuMv(s)} { }
};

static ZfSchemaResult setConstants(
  ZfSchemaData::Field &field, const ZfVField *src, unsigned i, ZfSchemaData::Text *saved)
{
  if (field.type->code == UDT || field.type->code == UDTVec) {
    if (!(field.props & Prop::Deflt())) return {};
    if (field.type->info.udt->schema->allocFn) {
      ZfVSchemaString text;
      if (src) printNested(*src, i, text);
      auto values = new NestedValues{};
      field.text->values = values;
      auto result = values->init(field.type, src ? ZuCSpan{text} : ZuCSpan{saved->deflt});
      if (result.type()) return result;
    } else
      field.text->values = new NestedText{ZuMv(saved->deflt)};
    field.constant.values = field.text->values.ptr_();
    return {};
  }
  constants(field, [&field, src, i, saved](auto code, auto each) {
    using Access = ZfTupleAccess<code, Values<code>>;
    field.text->values = new Values<code>{};
    auto values = field.text->values.ptr_();
    values->get = Access::getFn();
    ZfVFieldSet set = Access::setFn();
    ZfVField plain{field.type, {}, 0};
    each([values, &set, src, saved, i, &plain, code](unsigned c, auto member) {
      if (src)
	set.set<code>(values, c, src->constant.get<code>(ZfVField::cget(c), i));
      else
	set.scan<code>(values, c, saved->*member, &plain, ZtVFmt{});
      values->mask |= 1U<<c;
    });
    field.constant.values = values;
  });
  return {};
}

static void saveConstants(const ZfVField &field, unsigned i, ZfSchemaData::Text &data)
{
  if (field.type->code == UDT || field.type->code == UDTVec) {
    if (field.props & Prop::Deflt()) {
      if (!field.type->info.udt->schema->allocFn && field.constant.values)
	data.deflt = static_cast<const NestedText *>(field.constant.values)->text;
      else
	printNested(field, i, data.deflt);
    }
    return;
  }
  constants(field, [&field, i, &data](auto code, auto each) {
    ZfVField plain{field.type, {}, 0};
    each([&field, &data, i, &plain, code](unsigned c, auto member) {
      field.constant.print<code>(data.*member, ZfVField::cget(c), i, &plain, ZtVFmt{});
    });
  });
}

// Addresses are used only while indexing the source. The descriptors own their strings.
ZmLHashKVDerive(Index, uintptr_t, unsigned, ZmLHashLocal<>);

// Two field bindings can describe the same child with different IDs or scan modes.
struct Binding : public ZmHeap<Binding>, public ZfSchemaData::Nested {
friend inline ZuStringT<"ZfSchema.Binding"> ZmHeapID(Binding *);

  ZmRef<Nested>	child;

  explicit Binding(const ZfVSchemaUDT &src) : Nested{src} {
    schemaIndex = src.schemaIndex;
    definition = src.definition;
  }
  explicit Binding(const ZmRef<Nested> &src) :
    Nested{static_cast<const ZfVFieldUDT &>(*src)}, child{src} { }
};

template <typename ChildFn>
static ZfSchemaResult collect(
  const ZfSchemaData &src, ZfSchemaData::Storage &schema, ChildFn child)
{
  auto storage = src.storage.ptr_();
  schema.finished = !storage || storage->finished;
  Index index;
  auto mapID = [&index](auto &ids, auto map, unsigned &i) -> ZfSchemaResult {
    auto key = uintptr_t(map);
    if (auto found = index.find(key)) {
      i = found->template p<1>();
      return {};
    }
    i = ids.count_();
    index.add(key, i);
    if (!ids.push(typename ZuDecay<decltype(ids)>::T{*map})->map.valid())
      return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
    return {};
  };
  auto nestedID = [&index, &child, &schema](
    const ZfVFieldUDT *udt, unsigned &i) -> ZfSchemaResult {
    auto key = uintptr_t(udt);
    if (auto found = index.find(key)) {
      i = found->p<1>();
      return {};
    }
    if (!udt || !udt->schema) return ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
    ZmRef<ZfSchemaData::Nested> nested;
    if (auto result = child(*udt, nested); result.type()) return result;
    i = schema.udts.length();
    index.add(key, i);
    schema.udts.push(ZuMv(nested));
    return {};
  };
  // Fields may refer to compiled descriptors outside the factory's type array.
  auto typeID = [&index, &schema, &mapID, &nestedID](
    const ZfVFieldType *type, unsigned &i) -> ZfSchemaResult {
    auto key = uintptr_t(type);
    if (auto found = index.find(key)) {
      i = found->p<1>();
      return {};
    }
    i = schema.types.length();
    index.add(key, i);
    ZfVSchemaType data{type->code, type->props};
    ZfSchemaResult result;
    if (type->props & Prop::Enum())
      result = mapID(schema.enums, type->info.enum_, data.infoIndex);
    else if (type->props & Prop::Flags())
      result = mapID(schema.flags, type->info.flags, data.infoIndex);
    else if (type->code == UDT || type->code == UDTVec)
      result = nestedID(type->info.udt, data.infoIndex);
    if (result.type()) return result;
    schema.types.push(data);
    return {};
  };
  auto addField = [&schema, &typeID](const ZfVField &f) {
    unsigned i;
    auto result = typeID(f.type, i);
    if (!result.type())
      schema.fields.push(ZfVSchemaField{f, i, unsigned(schema.fields.length())});
    return result;
  };
  if (storage) {
    // Preserve unused registrations and fields still under construction.
    unsigned i;
    auto enums = storage->enums.citer();
    while (auto map = enums()) {
      if (!map->map.valid()) return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
      auto result = mapID(schema.enums, static_cast<const ZfVFieldEnum *>(map), i);
      if (result.type()) return result;
    }
    auto flags = storage->flags.citer();
    while (auto map = flags()) {
      if (!map->map.valid()) return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
      auto result = mapID(schema.flags, static_cast<const ZfVFieldFlags *>(map), i);
      if (result.type()) return result;
    }
    for (auto &udt : storage->udts)
      if (auto result = nestedID(udt.ptr_(), i); result.type()) return result;
    schema.types.size(storage->types.length());
    for (auto &type : storage->types)
      if (auto result = typeID(&type, i); result.type()) return result;
    schema.fields.size(storage->fields.length());
    for (auto &field : storage->fields)
      if (auto result = addField(field); result.type()) return result;
  } else {
    schema.fields.size(src.fields.length());
    for (auto field : src.fields)
      if (auto result = addField(*field); result.type()) return result;
  }
  return {};
}

// Number completed definitions only. An active definition cannot refer to itself.
static ZfSchemaResult save(
  const ZfSchemaData &src, Index &seen, unsigned &next, ZmRef<ZfSchemaData::Storage> &data)
{
  auto key = uintptr_t(&src);
  seen.add(key, UINT_MAX);
  data = new ZfSchemaData::Storage{};
  auto result = collect(src, *data, [&seen, &next](
    const ZfVFieldUDT &udt, ZmRef<ZfSchemaData::Nested> &child) -> ZfSchemaResult {
    auto key = uintptr_t(static_cast<const ZfSchemaData *>(udt.schema));
    if (auto found = seen.find(key)) {
      auto i = found->p<1>();
      if (i == UINT_MAX) return ZeEXCEPT(Error, "ZfVSchema", "recursive nested schema");
      child = new Binding{ZfVSchemaUDT{udt, i}};
      return {};
    }
    ZmRef<ZfSchemaData::Storage> definition;
    auto result = save(*udt.schema, seen, next, definition);
    if (result.type()) return result;
    child = new Binding{ZfVSchemaUDT{udt, next - 1}};
    child->definition = ZuMv(definition);
    return {};
  });
  if (result.type()) return result;
  seen.del(key);
  seen.add(key, next++);
  return {};
}

ZuDerive(EnumPtrs, (ZtArray<ZfVFieldEnum *, ZtArrayHeapID<"ZfSchema.EnumPtrs">>));
ZuDerive(FlagPtrs, (ZtArray<ZfVFieldFlags *, ZtArrayHeapID<"ZfSchema.FlagPtrs">>));

struct Child : public ZmHeap<Child>, public ZfSchemaData::Nested {
friend inline ZuStringT<"ZfSchema.Child"> ZmHeapID(Child *);

  ZfVSchema	child;

  Child() : Nested{ZfVFieldUDT{.schema = &child}} {
    child.matcher = ZfSchemaData::Storage::match;
  }
};

static ZmRef<ZfSchemaData::Nested> bind(
  const ZmRef<ZfSchemaData::Nested> &child, const ZfVFieldUDT &udt, bool tuple)
{
  if (child->refCount() > 1 && child->id == udt.id &&
      (tuple || (child->bodyPrint == udt.bodyPrint && child->nativeScan == udt.nativeScan)))
    return child;
  ZmRef<ZfSchemaData::Nested> nested;
  if (child->refCount() == 1) nested = child;
  else nested = new Binding{child};
  nested->id = udt.id;
  if (!tuple) {
    nested->bodyPrint = udt.bodyPrint;
    nested->nativeScan = udt.nativeScan;
  }
  return nested;
}

template <typename Schema>
static ZfSchemaResult resolve(Schema &out)
{
  constexpr bool tuple = ZuIsSame<Schema, ZfFactory>{};
  auto &storage = *out.storage;
  EnumPtrs enums;
  FlagPtrs flags;
  storage.ids = new ZfSchemaData::Storage::Index{};
  enums.size(storage.enums.count_());
  flags.size(storage.flags.count_());
  auto e = storage.enums.citer();
  while (auto map = e()) {
    if (!map->map.valid()) return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
    enums.push(map);
  }
  auto f = storage.flags.citer();
  while (auto map = f()) {
    if (!map->map.valid()) return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
    flags.push(map);
  }
  for (auto &t : storage.types) {
    if (!ZfSchemaData::validProps(t.code, t.props))
      return ZeEXCEPT(Error, "ZfVSchema", "invalid type properties");
    ZfVFieldType::Info info{.null = nullptr};
    auto i = t.infoIndex;
    if (t.props & Prop::Enum()) {
      if (i >= enums.length()) return ZeEXCEPT(Error, "ZfVSchema", "invalid enum index");
      info.enum_ = enums[i];
    } else if (t.props & Prop::Flags()) {
      if (i >= flags.length()) return ZeEXCEPT(Error, "ZfVSchema", "invalid flags index");
      info.flags = flags[i];
    } else if (t.code == UDT || t.code == UDTVec) {
      if (i >= storage.udts.length()) return ZeEXCEPT(Error, "ZfVSchema", "invalid UDT index");
      info.udt = storage.udts[i].ptr_();
    }
    if (unsigned(t.code) >= N) return ZeEXCEPT(Error, "ZfVSchema", "invalid field type");
    t.info = info;
  }
  auto count = storage.fields.length();
  if constexpr (tuple) out.offsets.size(count);
  for (unsigned i = 0; i < count; ++i) {
    auto &f = storage.fields[i];
    if (f.typeIndex >= storage.types.length())
      return ZeEXCEPT(Error, "ZfVSchema", "invalid field type index");
    auto &type = storage.types[f.typeIndex];
    if ((f.props & (Prop::Enum() | Prop::Flags())) & ~type.props)
      return ZeEXCEPT(Error, "ZfVSchema", "missing field map");
    if (!f.id || storage.ids->find(f.id))
      return ZeEXCEPT(Error, "ZfVSchema", "invalid or duplicate field");
    f.type = &type;
    if constexpr (tuple) {
      f.props |= type.props | Prop::Mutable();
      f.props &= ~Prop::Synthetic();
      out.bind(&f);
    }
    if (auto result = f.restore(); result.type()) return result;
    storage.ids->add(f.id, i);
  }
  if (storage.finished) {
    if constexpr (tuple) out.finish();
    else out.publish();
  }
  return {};
}

template <typename Schema, typename Fn>
static ZfSchemaResult makeChild(Schema &root, ZmRef<ZfSchemaData::Nested> &child, Fn fn)
{
  if constexpr (ZuIsSame<Schema, ZfFactory>{}) {
    auto nested = root.newNested();
    auto result = fn(nested->factory);
    if (!result.type()) child = ZuMv(nested);
    return result;
  } else {
    ZmRef<Child> nested = new Child{};
    auto result = fn(static_cast<ZfSchemaData &>(nested->child));
    if (!result.type()) child = ZuMv(nested);
    return result;
  }
}

template <typename Schema>
static ZfSchemaResult load(
  Schema &out, ZmRef<ZfSchemaData::Storage> data, ZfSchemaData::UDTs &seen)
{
  if (!data) return ZeEXCEPT(Error, "ZfVSchema", "missing schema");
  for (auto &udt : data->udts) {
    if (!udt) return ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
    if (udt->definition) {
      if (!udt->definition->finished)
	return ZeEXCEPT(Error, "ZfVSchema", "unfinished nested schema");
      ZmRef<ZfSchemaData::Nested> nested;
      auto result = makeChild(out, nested, [&udt, &seen](auto &child) {
	return load(child, ZuMv(udt->definition), seen);
      });
      if (result.type()) return result;
      if (udt->schemaIndex != seen.length())
	return ZeEXCEPT(Error, "ZfVSchema", "invalid schema index");
      seen.push(ZuMv(nested));
    }
    if (udt->schemaIndex >= seen.length())
      return ZeEXCEPT(Error, "ZfVSchema", "invalid schema index");
    udt = bind(seen[udt->schemaIndex], *udt, ZuIsSame<Schema, ZfFactory>{});
  }
  out.storage = ZuMv(data);
  return resolve(out);
}

// Copy the live graph directly. Keep one owner per source schema, even when
// different field bindings use different names for it.
ZmLHashKVDerive(Children, const ZfSchemaData *, ZmRef<ZfSchemaData::Nested>, ZmLHashLocal<>);

template <typename Schema>
static ZfSchemaResult copy(Schema &out, const ZfSchemaData &src, Children &seen)
{
  seen.add(&src, ZmRef<ZfSchemaData::Nested>{});
  if (!out.storage) out.storage = new ZfSchemaData::Storage{};
  auto result = collect(src, *out.storage, [&out, &seen](
    const ZfVFieldUDT &udt, ZmRef<ZfSchemaData::Nested> &bound) -> ZfSchemaResult {
    auto child = static_cast<const ZfSchemaData *>(udt.schema);
    if (auto found = seen.find(child)) {
      auto &nested = found->p<1>();
      if (!nested) return ZeEXCEPT(Error, "ZfVSchema", "recursive nested schema");
      bound = bind(nested, udt, ZuIsSame<Schema, ZfFactory>{});
      return {};
    }
    if (child->storage && !child->storage->finished)
      return ZeEXCEPT(Error, "ZfVSchema", "unfinished nested schema");
    ZmRef<ZfSchemaData::Nested> nested;
    auto result = makeChild(out, nested, [child, &seen](auto &dst) {
      return copy(dst, *child, seen);
    });
    if (result.type()) return result;
    bound = bind(nested, udt, ZuIsSame<Schema, ZfFactory>{});
    seen.del(child);
    seen.add(child, ZuMv(nested));
    return {};
  });
  if (result.type()) return result;
  return resolve(out);
}

} // ZfVSchema_

// Destroy field values before releasing the nested schemas they borrow.
ZfFactory &ZfFactory::operator =(ZfFactory &&src)
{
  if (this != &src) {
    this->~ZfFactory();
    ::new (this) ZfFactory{ZuMv(src)};
  }
  return *this;
}

ZfSchemaData::Fmt::Fmt(SavedFmt &&f) :
  ZfVFieldFmt{ZtFmt::Default{}, {}, nullptr, f.timeFmt, f.timeUnit, f.timeNDP,
    f.bytesFmt, f.numberString},
  delim{ZuMv(f.flagsDelim)}
{
  flagsDelim = delim;
  number.hex(f.hex, f.upper).alt(f.alt).comma(f.comma).fp(f.ndp, f.trim);
  switch (f.just) {
    case ZuFmt::Just::Left: number.left(f.width, f.pad); break;
    case ZuFmt::Just::Right: number.right(f.width, f.pad); break;
    case ZuFmt::Just::Frac: number.frac(f.width, f.ndp, f.trim); break;
  }
}

ZfSchemaData::Field::Field(const ZfVField &src, unsigned index, unsigned slot) : Field{}
{
  fieldID(src.id);
  fieldName(src.name);
  typeIndex = index;
  keys = src.keys;
  group = src.group;
  descend = src.descend;
  props = src.props;
  ctor = src.ctor;
  ndp = src.ndp;
  writable = src.writable;
  save = src.save;
  boxed = src.boxed;
  const auto &f = *src.fmt;
  const auto &n = f.number;
  text->savedFmt() = {
    f.flagsDelim, n.justification(), n.width(), n.pad(), n.ndp(), n.trim(),
    n.comma(), f.timeFmt, f.timeUnit, f.timeNDP, f.bytesFmt,
    n.hex(), n.upper(), n.alt(), f.numberString};
  ZfVSchema_::saveConstants(src, slot, *text);
}

ZfSchemaResult ZfSchemaData::Field::seed(const ZfVField &src, unsigned i)
{
  if (!src.fmt->isDefault())
    fmt = new (text->format.new_<Fmt>()) Fmt{*src.fmt};
  return ZfVSchema_::setConstants(*this, &src, i, nullptr);
}

ZfSchemaResult ZfSchemaData::Field::restore()
{
  // A caller may retain a copy of the descriptors. Typed values borrow
  // this schema's children and must never be attached to another owner.
  if (text->refCount() > 1) {
    auto copy = new Text{};
    copy->id = id;
    copy->name = name;
    copy->deflt = text->deflt;
    copy->minimum = text->minimum;
    copy->maximum = text->maximum;
    copy->savedFmt() = text->savedFmt();
    text = copy;
    id = text->id;
    name = text->name;
  }
  if (text->savedFmt() != SavedFmt{}) {
    auto f = ZuMv(text->savedFmt());
    fmt = new (text->format.new_<Fmt>()) Fmt{ZuMv(f)};
  }
  auto result = ZfVSchema_::setConstants(*this, nullptr, 0, text.ptr_());
  if (result.type()) return result;
  text->deflt.null();
  text->minimum.null();
  text->maximum.null();
  return {};
}

ZfSchemaData::Storage::EnumArray ZfSchemaData::Storage::savedEnums() const
{
  EnumArray out{enums.count_()};
  auto i = enums.citer();
  while (auto map = i()) out.push(*map);
  return out;
}

void ZfSchemaData::Storage::savedEnums(EnumArray maps)
{
  enums = Enums{};
  for (auto &map : maps) enums.push(ZuMv(map));
}

ZfSchemaData::Storage::FlagArray ZfSchemaData::Storage::savedFlags() const
{
  FlagArray out{flags.count_()};
  auto i = flags.citer();
  while (auto map = i()) out.push(*map);
  return out;
}

void ZfSchemaData::Storage::savedFlags(FlagArray maps)
{
  flags = FlagMaps{};
  for (auto &map : maps) flags.push(ZuMv(map));
}

ZfSchemaData::Storage::UDTArray ZfSchemaData::Storage::savedUDTs() const
{
  UDTArray out{udts.length()};
  // collect() has validated each binding before serialization.
  for (auto &udt : udts) out.push(*udt);
  return out;
}

void ZfSchemaData::Storage::savedUDTs(UDTArray data)
{
  udts.null();
  udts.size(data.length());
  for (auto &udt : data) udts.push(new ZfVSchema_::Binding{udt});
}

ZfSchemaResult ZfSchemaData::assign(const ZfSchemaData &src)
{
  if (this == &src) return {};
  ZfSchemaData data;
  if (src.storage) {
    ZfVSchema_::Children seen;
    auto result = ZfVSchema_::copy(data, src, seen);
    if (result.type()) return result;
  } else {
    data.fields = src.fields;
    data.keyFields = src.keyFields;
  }
  storage = ZuMv(data.storage);
  fields = data.fields;
  keyFields = data.keyFields;
  return {};
}

ZfSchemaResult ZfVSchema::assign(const ZfSchemaData &)
{
  return ZeEXCEPT(Error, "ZfVSchema", "cannot replace compiled schema");
}

ZfSchemaResult ZfFactory::assign(const ZfSchemaData &src)
{
  if (this == &src) return {};
  ZfFactory root{allocFn_, freeFn_};
  ZfVSchema_::Children seen;
  auto result = ZfVSchema_::copy(root, src, seen);
  if (result.type()) return result;
  *this = ZuMv(root);
  return {};
}

ZuUnion<ZfSchemaRecord, ZeException> ZfSchemaData::saveSchema() const
{
  ZfVSchema_::Index seen;
  unsigned next = 0;
  Record record;
  auto result = ZfVSchema_::save(*this, seen, next, record.schema);
  if (result.type()) return ZuMv(result.p<1>());
  return ZuMv(record);
}

ZfSchemaResult ZfSchemaData::scanSchema(ZuCSpan input, const ZtVFmt &fmt)
{
  Record record;
  auto meta = ZfSchema<Record>::instance();
  if (meta->scan(&record, input, fmt) != int(input.length()))
    return ZeEXCEPT(Error, "ZfVSchema", "invalid schema text");
  return loadSchema(ZuMv(record));
}

ZfSchemaResult ZfSchemaData::loadSchema(Record &&record)
{
  ZfSchemaData root;
  UDTs seen;
  auto result = ZfVSchema_::load(root, ZuMv(record.schema), seen);
  if (result.type()) return result;
  storage = ZuMv(root.storage);
  fields = root.fields;
  keyFields = root.keyFields;
  return {};
}

ZfSchemaResult ZfVSchema::loadSchema(Record &&)
{
  return ZeEXCEPT(Error, "ZfVSchema", "cannot replace compiled schema");
}

ZfSchemaResult ZfFactory::loadSchema(Record &&record)
{
  ZfFactory root{allocFn_, freeFn_};
  UDTs seen;
  auto result = ZfVSchema_::load(root, ZuMv(record.schema), seen);
  if (result.type()) return result;
  *this = ZuMv(root);
  return {};
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Save and restore schema descriptors.

#include <zof/ZfTuple.hh>

#include <zof/ZuIntrin.hh>
#include <zof/ZePlatform.hh>

#define ZfSchemaData_Impl(T) \
  ZfStructImpl(T) \
  ZfStructImpl(T, JSON)
ZfSchemaData_Impl(ZfVSchemaEntry)
ZfSchemaData_Impl(ZfVSchemaEnum)
ZfSchemaData_Impl(ZfVSchemaFlags)
ZfSchemaData_Impl(ZfVSchemaUDT)
ZfSchemaData_Impl(ZfVSchemaFmt)
ZfSchemaData_Impl(ZfVSchemaField)
ZfSchemaData_Impl(ZfVSchemaType)
ZfSchemaData_Impl(ZfSchemaStorage)
ZfSchemaData_Impl(ZfSchemaData)
#undef ZfSchemaData_Impl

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

namespace Prop = ZfVFieldProp;
namespace TC = ZfFieldTC;

template <unsigned Code>
struct ZfSchemaData::Field::Values :
    public ZmHeap<Values<Code>>, public ZfVFieldConstant::Values {
friend inline ZuStringT<"ZfSchema.Values"> ZmHeapID(Values *);

  TC::VType<Code>	data[ZfVFieldConstant::Maximum]{};

  static const void *ptr(const void *o, unsigned c) {
    auto base = static_cast<const ZfVFieldConstant::Values *>(o);
    return &static_cast<const Values *>(base)->data[c - 1];
  }
};

struct ZfSchemaData::Field::NestedValues :
    public ZmHeap<NestedValues>, public ZfVFieldConstant::Values {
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
    if (type->code == TC::UDT) {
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

void ZfSchemaData::Field::printNested(const ZfVField &field, unsigned i, ZfVSchemaString &s)
{
  auto c = ZfVField::cget(ZfVFieldConstant::Deflt);
  if (field.type->code == TC::UDT)
    field.constant.print<TC::UDT>(s, c, i, &field, ZtVFmt{});
  else
    field.constant.print<TC::UDTVec>(s, c, i, &field, ZtVFmt{});
}

template <typename Fn>
void ZfSchemaData::Field::constants(const ZfVField &field, Fn fn)
{
  using namespace ZfVFieldConstant;
  if (!(field.props & (Prop::Deflt() | Prop::Range()))) return;
  ZuSwitch::dispatch<TC::N>(field.type->code, [&field, &fn](auto code) {
    if constexpr (code != TC::UDT && code != TC::UDTVec) {
      auto each = [&field](auto value) {
	if (field.props & Prop::Deflt()) value(Deflt, &Text::deflt);
	if (field.props & Prop::Range()) {
	  value(Minimum, &Text::minimum);
	  value(Maximum, &Text::maximum);
	}
      };
      fn(code, each);
    }
  });
}

// Metadata alone has no object layout for a nested default.
struct ZfSchemaData::Field::NestedText :
    public ZmHeap<NestedText>, public ZfVFieldConstant::Values {
friend inline ZuStringT<"ZfSchema.NestedText"> ZmHeapID(NestedText *);

  ZfVSchemaString	text;

  explicit NestedText(ZfVSchemaString &&s) : text{ZuMv(s)} { }
};

ZfSchemaResult ZfSchemaData::Field::setConstants(const ZfVField *src, unsigned i)
{
  if (type->code == TC::UDT || type->code == TC::UDTVec) {
    if (!(props & Prop::Deflt())) return {};
    if (type->info.udt->schema->allocFn) {
      ZfVSchemaString printed;
      if (src) printNested(*src, i, printed);
      auto values = new NestedValues{};
      text->values = values;
      auto result = values->init(type, src ? ZuCSpan{printed} : ZuCSpan{text->deflt});
      if (result.type()) return result;
    } else
      text->values = new NestedText{ZuMv(text->deflt)};
    constant.values = text->values.ptr_();
    return {};
  }
  constants(*this, [this, src, i](auto code, auto each) {
    using Access = ZfTupleAccess<code, Values<code>>;
    text->values = new Values<code>{};
    auto values = text->values.ptr_();
    values->get = Access::getFn();
    ZfVFieldSet set = Access::setFn();
    ZfVField plain{type, {}, 0};
    each([this, values, &set, src, i, &plain, code](unsigned c, auto member) {
      if (src)
	set.set<code>(values, c, src->constant.get<code>(ZfVField::cget(c), i));
      else
	set.scan<code>(values, c, (*text).*member, &plain, ZtVFmt{});
      values->mask |= 1U<<c;
    });
    constant.values = values;
  });
  return {};
}

void ZfSchemaData::Field::saveConstants(const ZfVField &field, unsigned i)
{
  if (field.type->code == TC::UDT || field.type->code == TC::UDTVec) {
    if (field.props & Prop::Deflt()) {
      if (!field.type->info.udt->schema->allocFn && field.constant.values)
	text->deflt = static_cast<const NestedText *>(field.constant.values)->text;
      else
	printNested(field, i, text->deflt);
    }
    return;
  }
  constants(field, [&field, i, this](auto code, auto each) {
    ZfVField plain{field.type, {}, 0};
    each([&field, this, i, &plain, code](unsigned c, auto member) {
      field.constant.print<code>((*text).*member, ZfVField::cget(c), i, &plain, ZtVFmt{});
    });
  });
}

// Two field bindings can describe the same child with different IDs or scan modes.
struct ZfSchemaData::Binding : public ZmHeap<Binding>, public Nested {
friend inline ZuStringT<"ZfSchema.Binding"> ZmHeapID(Binding *);

  ZmRef<Nested>	child;

  explicit Binding(const ZmRef<Nested> &src) :
    Nested{static_cast<const ZfVFieldUDT &>(*src)}, child{src} { }
};

// Traverse descriptors in the same order for a full graph and for individual
// reflected arrays. Only the requested arrays and their values are built.
template <typename Fn>
ZfSchemaResult ZfSchemaData::collect(Types *types, Fields *output, Fn emit) const
{
  SourceIndex index;
  unsigned nEnums = 0, nFlags = 0, nUDTs = 0, nTypes = 0;
  auto infoID = [&index, &emit](auto ptr, unsigned &count, unsigned &i) -> ZfSchemaResult {
    if (!ptr) return ZeEXCEPT(Error, "ZfVSchema", "missing type information");
    auto key = uintptr_t(ptr);
    if (auto found = index.find(key)) {
      i = found->template p<1>();
      return {};
    }
    i = count++;
    index.add(key, i);
    return emit(*ptr);
  };
  // Fields may refer to compiled descriptors outside the factory's type array.
  auto typeID = [&index, &infoID, &nTypes, &nEnums, &nFlags, &nUDTs, types](
    const ZfVFieldType *type, unsigned &i) -> ZfSchemaResult {
    auto key = uintptr_t(type);
    if (auto found = index.find(key)) {
      i = found->p<1>();
      return {};
    }
    i = nTypes++;
    index.add(key, i);
    Type data{type->code, type->props};
    ZfSchemaResult result;
    if (type->props & Prop::Enum())
      result = infoID(type->info.enum_, nEnums, data.infoIndex);
    else if (type->props & Prop::Flags())
      result = infoID(type->info.flags, nFlags, data.infoIndex);
    else if (type->code == TC::UDT || type->code == TC::UDTVec)
      result = infoID(type->info.udt, nUDTs, data.infoIndex);
    if (result.type()) return result;
    if (types) types->push(data);
    return {};
  };
  auto addField = [output, &typeID](const ZfVField &f) {
    unsigned i;
    auto result = typeID(f.type, i);
    if (output && !result.type())
      output->push(Field{f, i, unsigned(output->length())});
    return result;
  };
  if (storage) {
    // Preserve unused registrations and fields still under construction.
    unsigned i;
    auto enums = storage->enums.citer();
    while (auto map = enums()) {
      if (!map->map.valid()) return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
      auto result = infoID(static_cast<const ZfVFieldEnum *>(map), nEnums, i);
      if (result.type()) return result;
    }
    auto flags = storage->flags.citer();
    while (auto map = flags()) {
      if (!map->map.valid()) return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
      auto result = infoID(static_cast<const ZfVFieldFlags *>(map), nFlags, i);
      if (result.type()) return result;
    }
    for (auto &udt : storage->udts) {
      auto result = infoID(static_cast<const ZfVFieldUDT *>(udt.ptr_()), nUDTs, i);
      if (result.type()) return result;
    }
    if (types) types->size(storage->types.length());
    for (auto &type : storage->types)
      if (auto result = typeID(&type, i); result.type()) return result;
    if (output) output->size(storage->fields.length());
    for (auto &field : storage->fields)
      if (auto result = addField(field); result.type()) return result;
  } else {
    if (output) output->size(fields.length());
    for (auto field : fields)
      if (auto result = addField(*field); result.type()) return result;
  }
  return {};
}

template <typename Map>
ZfSchemaResult ZfSchemaData::appendMap(Storage &data, const Map &map)
{
  if constexpr (ZuIsSame<Map, ZfVFieldEnum>{}) {
    if (data.enums.push(ZfVSchemaEnum{map})->map.valid()) return {};
  } else {
    if (data.flags.push(ZfVSchemaFlags{map})->map.valid()) return {};
  }
  return ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
}

// Number completed definitions only. An active definition cannot refer to itself.
ZfSchemaResult ZfSchemaData::save(
  SourceIndex &seen, unsigned &next, Storage *data, Storage::UDTArray &definitions) const
{
  auto key = uintptr_t(this);
  seen.add(key, UINT_MAX);
  if (data) data->finished = isFinished();
  auto result = collect(data ? &data->types : nullptr, data ? &data->fields : nullptr,
    [&seen, &next, data, &definitions]<typename Info>(const Info &info) -> ZfSchemaResult {
      if constexpr (!ZuIsSame<Info, ZfVFieldUDT>{}) {
	if (data) return appendMap(*data, info);
      } else {
	if (!info.schema) return ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
	auto key = uintptr_t(static_cast<const ZfSchemaData *>(info.schema));
	if (auto found = seen.find(key)) {
	  auto i = found->template p<1>();
	  if (i == UINT_MAX) return ZeEXCEPT(Error, "ZfVSchema", "recursive nested schema");
	  definitions.push(UDT{info, i});
	  return {};
	}
	ZmRef<Storage> child = new Storage{};
	auto result = info.schema->save(seen, next, child.ptr_(), child->definitions);
	if (result.type()) return result;
	definitions.push(UDT{info, next - 1})->definition = ZuMv(child);
      }
      return {};
    });
  if (result.type()) return result;
  seen.del(key);
  seen.add(key, next++);
  return {};
}

struct ZfSchemaData::Child : public ZmHeap<Child>, public Nested {
friend inline ZuStringT<"ZfSchema.Child"> ZmHeapID(Child *);

  ZfVSchema	child;

  Child() : Nested{ZfVFieldUDT{.schema = &child}} {
    child.matcher = Storage::match;
  }
};

ZmRef<ZfSchemaData::Nested> ZfSchemaData::bindChild(
  const ZmRef<Nested> &child, const ZfVFieldUDT &udt, bool tuple)
{
  if (child->refCount() > 1 && child->id == udt.id &&
      (tuple || (child->bodyPrint == udt.bodyPrint && child->nativeScan == udt.nativeScan)))
    return child;
  ZmRef<Nested> nested;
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
ZfSchemaResult ZfSchemaData::resolve(Schema &out)
{
  constexpr bool tuple = ZuIsSame<Schema, ZfFactory>{};
  auto &storage = *out.storage;
  EnumPtrs enums;
  FlagPtrs flags;
  storage.ids = new Storage::Index{};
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
    if (!validProps(t.code, t.props))
      return ZeEXCEPT(Error, "ZfVSchema", "invalid type properties");
    ZfVFieldType::Info info{.null = nullptr};
    auto i = t.infoIndex;
    if (t.props & Prop::Enum()) {
      if (i >= enums.length()) return ZeEXCEPT(Error, "ZfVSchema", "invalid enum index");
      info.enum_ = enums[i];
    } else if (t.props & Prop::Flags()) {
      if (i >= flags.length()) return ZeEXCEPT(Error, "ZfVSchema", "invalid flags index");
      info.flags = flags[i];
    } else if (t.code == TC::UDT || t.code == TC::UDTVec) {
      if (i >= storage.udts.length()) return ZeEXCEPT(Error, "ZfVSchema", "invalid UDT index");
      info.udt = storage.udts[i].ptr_();
    }
    if (unsigned(t.code) >= TC::N) return ZeEXCEPT(Error, "ZfVSchema", "invalid field type");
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
ZfSchemaResult ZfSchemaData::makeChild(Schema &root, ZmRef<Nested> &child, Fn fn)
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
ZfSchemaResult ZfSchemaData::load(
  Schema &out, ZmRef<Storage> data, UDTs &seen)
{
  if (!data) return ZeEXCEPT(Error, "ZfVSchema", "missing fields");
  auto definitions = ZuMv(data->definitions);
  data->udts.size(definitions.length());
  for (auto &udt : definitions) {
    if (udt.definition) {
      if (!udt.definition->finished)
	return ZeEXCEPT(Error, "ZfVSchema", "unfinished nested schema");
      ZmRef<Nested> nested;
      auto result = makeChild(out, nested, [&udt, &seen](auto &child) {
	return load(child, ZuMv(udt.definition), seen);
      });
      if (result.type()) return result;
      if (udt.schemaIndex != seen.length())
	return ZeEXCEPT(Error, "ZfVSchema", "invalid schema index");
      seen.push(ZuMv(nested));
    }
    if (udt.schemaIndex >= seen.length())
      return ZeEXCEPT(Error, "ZfVSchema", "invalid schema index");
    data->udts.push(bindChild(seen[udt.schemaIndex], udt, ZuIsSame<Schema, ZfFactory>{}));
  }
  out.storage = ZuMv(data);
  return resolve(out);
}

// Copy the live graph directly. Keep one owner per source schema, even when
// different field bindings use different names for it.
template <typename Schema>
ZfSchemaResult ZfSchemaData::copyTo(Schema &out, ChildIndex &seen) const
{
  seen.add(this, ZmRef<Nested>{});
  if (!out.storage) out.storage = new Storage{};
  out.storage->finished = isFinished();
  auto result = collect(&out.storage->types, &out.storage->fields,
    [&out, &seen]<typename Info>(const Info &info) -> ZfSchemaResult {
      if constexpr (!ZuIsSame<Info, ZfVFieldUDT>{})
	return appendMap(*out.storage, info);
      else {
	auto child = static_cast<const ZfSchemaData *>(info.schema);
	if (!child) return ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
	constexpr bool tuple = ZuIsSame<Schema, ZfFactory>{};
	if (auto found = seen.find(child)) {
	  auto &nested = found->template p<1>();
	  if (!nested) return ZeEXCEPT(Error, "ZfVSchema", "recursive nested schema");
	  out.storage->udts.push(bindChild(nested, info, tuple));
	  return {};
	}
	if (child->storage && !child->storage->finished)
	  return ZeEXCEPT(Error, "ZfVSchema", "unfinished nested schema");
	ZmRef<Nested> nested;
	auto result = makeChild(out, nested, [child, &seen](auto &dst) {
	  return child->copyTo(dst, seen);
	});
	if (result.type()) return result;
	out.storage->udts.push(bindChild(nested, info, tuple));
	seen.del(child);
	seen.add(child, ZuMv(nested));
	return {};
      }
    });
  if (result.type()) return result;
  return resolve(out);
}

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
  saveConstants(src, slot);
}

ZfSchemaResult ZfSchemaData::Field::seed(const ZfVField &src, unsigned i)
{
  if (!src.fmt->isDefault())
    fmt = new (text->format.new_<Fmt>()) Fmt{*src.fmt};
  return setConstants(&src, i);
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
  auto result = setConstants(nullptr, 0);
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

ZfSchemaResult ZfSchemaData::assign(const ZfSchemaData &src)
{
  if (this == &src) return {};
  ZfSchemaData data;
  if (src.storage) {
    ChildIndex seen;
    auto result = src.copyTo(data, seen);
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
  ChildIndex seen;
  auto result = src.copyTo(root, seen);
  if (result.type()) return result;
  *this = ZuMv(root);
  return {};
}

ZfSchemaResult ZfSchemaData::saveSchema(ZmRef<Storage> &data) const
{
  SourceIndex seen;
  unsigned next = 0;
  data = new Storage{};
  return save(seen, next, data.ptr_(), data->definitions);
}

ZfSchemaData::Storage::EnumArray ZfSchemaData::savedEnums() const
{
  Storage::EnumArray maps;
  auto result = collect(nullptr, nullptr, [&maps]<typename Info>(const Info &info) {
    if constexpr (ZuIsSame<Info, ZfVFieldEnum>{}) maps.push(Enum{info});
    return ZfSchemaResult{};
  });
  if (result.type()) maps.null();
  return maps;
}

ZfSchemaData::Storage::FlagArray ZfSchemaData::savedFlags() const
{
  Storage::FlagArray maps;
  auto result = collect(nullptr, nullptr, [&maps]<typename Info>(const Info &info) {
    if constexpr (ZuIsSame<Info, ZfVFieldFlags>{}) maps.push(Flags{info});
    return ZfSchemaResult{};
  });
  if (result.type()) maps.null();
  return maps;
}

ZfSchemaData::Storage::UDTArray ZfSchemaData::savedUDTs() const
{
  SourceIndex seen;
  unsigned next = 0;
  Storage::UDTArray definitions;
  if (save(seen, next, nullptr, definitions).type()) definitions.null();
  return definitions;
}

ZfSchemaData::Types ZfSchemaData::savedTypes() const
{
  Types types;
  if (collect(&types, nullptr, [](const auto &) { return ZfSchemaResult{}; }).type())
    types.null();
  return types;
}

ZfSchemaData::Fields ZfSchemaData::savedFields() const
{
  Fields data;
  if (collect(nullptr, &data, [](const auto &) { return ZfSchemaResult{}; }).type())
    data.null();
  return data;
}

ZfSchemaData::Storage &ZfSchemaData::pending()
{
  if (!m_pending) m_pending = new Storage{};
  return *m_pending;
}

ZmRef<ZfSchemaData::Storage> ZfSchemaData::takePending()
{
  auto data = ZuMv(m_pending);
  if (!data || !data->haveFields) return nullptr;
  return data;
}

ZfSchemaResult ZfSchemaData::scanSchema(ZuCSpan input, const ZtVFmt &fmt)
{
  m_pending = nullptr;
  auto meta = ZfSchema<ZfSchemaData>::instance();
  if (meta->scan(this, input, fmt) != int(input.length())) {
    m_pending = nullptr;
    return ZeEXCEPT(Error, "ZfVSchema", "invalid schema text");
  }
  return {};
}

ZfSchemaResult ZfSchemaData::validate()
{
  auto data = takePending();
  ZfSchemaData root;
  UDTs seen;
  auto result = load(root, ZuMv(data), seen);
  if (result.type()) return result;
  storage = ZuMv(root.storage);
  fields = root.fields;
  keyFields = root.keyFields;
  return {};
}

ZfSchemaResult ZfVSchema::validate()
{
  (void)takePending();
  return ZeEXCEPT(Error, "ZfVSchema", "cannot replace compiled schema");
}

ZfSchemaResult ZfFactory::validate()
{
  auto data = takePending();
  ZfFactory root{allocFn_, freeFn_};
  UDTs seen;
  auto result = load(root, ZuMv(data), seen);
  if (result.type()) return result;
  *this = ZuMv(root);
  return {};
}

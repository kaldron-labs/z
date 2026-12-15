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
ZfVSchema_Impl(ZfSchemaData)
#undef ZfVSchema_Impl

ZfVSchemaMap::ZfVSchemaMap(const ZfVSchemaMap &src)
{
  auto it = src.values();
  while (auto node = it()) add(node->val(), node->key());
}

ZfVSchemaMap &ZfVSchemaMap::operator =(const ZfVSchemaMap &src)
{
  if (this != &src) *this = ZfVSchemaMap{src};
  return *this;
}

void ZfVSchemaMap::add(ZuCSpan name, int value)
{
  if (m_names.find(name) || m_values.find(value))
    throw ZeEXCEPT(Error, "ZfVSchema", "duplicate map entry");
  auto node = m_names.add(ZfVSchemaString{name}, value);
  m_values.add(value, ZuCSpan{node->key()});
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
  for (auto &entry : entries) map.add(entry.name, entry.value);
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

  NestedValues(ZfVFieldType *type, ZuCSpan text) {
    auto nested = type->info.udt->schema;
    auto append = [this, nested](ZuCSpan &s) {
      s.trim();
      ZuPtr<ZfVTuple> tuple{static_cast<ZfVTuple *>(nested->alloc())};
      if (nested->scan(tuple.ptr_(), s) != int(s.length()))
	throw ZeEXCEPT(Error, "ZfFactory", "invalid nested default");
      items.push(ZuMv(tuple));
      s.offset(s.length());
      return true;
    };
    mask = 1U<<ZfVFieldConstant::Deflt;
    if (type->code == UDT) {
      append(text);
      get.get_.udt = [](const void *o, unsigned) -> const void * {
	return owners(o)[0].ptr_();
      };
    } else {
      if (!ZfStruct_::VecScan::scan<true>(text, ZtVFmt{}, append))
	throw ZeEXCEPT(Error, "ZfFactory", "invalid nested vector default");
      get.get_.udtVec = [](const void *o, unsigned, bool) -> ZfStruct_::UDTVec {
	auto &items = owners(o);
	return {items, items.length(), [](const void *p, uint64_t i) -> const void * {
	  return (*static_cast<const ZfFactory::Owners *>(p))[i].ptr_();
	}};
      };
    }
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

static void setConstants(
  ZfSchemaData::Field &field, const ZfVField *src, unsigned i, ZfSchemaData::Text *saved)
{
  if (field.type->code == UDT || field.type->code == UDTVec) {
    if (!(field.props & Prop::Deflt())) return;
    if (field.type->info.udt->schema->allocFn) {
      ZfVSchemaString text;
      if (src) printNested(*src, i, text);
      field.text->values = new NestedValues{
	field.type, src ? ZuCSpan{text} : ZuCSpan{saved->deflt}};
    } else
      field.text->values = new NestedText{ZuMv(saved->deflt)};
    field.constant.values = field.text->values.ptr_();
    return;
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
static void collect(
  const ZfSchemaData &src, ZfSchemaData::Storage &schema, ChildFn child)
{
  auto storage = src.storage.ptr_();
  schema.finished = !storage || storage->finished;
  Index index;
  auto mapID = [&index](auto &ids, auto map) {
    auto key = uintptr_t(map);
    if (auto found = index.find(key)) return found->template p<1>();
    auto i = ids.count_();
    index.add(key, i);
    ids.push(typename ZuDecay<decltype(ids)>::T{*map});
    return i;
  };
  auto nestedID = [&index, &child, &schema](const ZfVFieldUDT *udt) {
    auto key = uintptr_t(udt);
    if (auto found = index.find(key)) return found->p<1>();
    auto i = unsigned(schema.udts.length());
    index.add(key, i);
    if (!udt || !udt->schema) throw ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
    schema.udts.push(child(*udt));
    return i;
  };
  // Fields may refer to compiled descriptors outside the factory's type array.
  auto typeID = [&index, &schema, &mapID, &nestedID](const ZfVFieldType *type) {
    auto key = uintptr_t(type);
    if (auto found = index.find(key)) return found->p<1>();
    auto i = unsigned(schema.types.length());
    index.add(key, i);
    ZfVSchemaType data{type->code, type->props};
    if (type->props & Prop::Enum()) data.infoIndex = mapID(schema.enums, type->info.enum_);
    else if (type->props & Prop::Flags()) data.infoIndex = mapID(schema.flags, type->info.flags);
    else if (type->code == UDT || type->code == UDTVec) data.infoIndex = nestedID(type->info.udt);
    schema.types.push(data);
    return i;
  };
  auto addField = [&schema, &typeID](const ZfVField &f) {
    schema.fields.push(ZfVSchemaField{f, typeID(f.type), unsigned(schema.fields.length())});
  };
  if (storage) {
    // Preserve unused registrations and fields still under construction.
    auto enums = storage->enums.citer();
    while (auto map = enums()) mapID(schema.enums, static_cast<const ZfVFieldEnum *>(map));
    auto flags = storage->flags.citer();
    while (auto map = flags()) mapID(schema.flags, static_cast<const ZfVFieldFlags *>(map));
    for (auto &udt : storage->udts) nestedID(udt.ptr_());
    schema.types.size(storage->types.length());
    for (auto &type : storage->types) typeID(&type);
    schema.fields.size(storage->fields.length());
    for (auto &field : storage->fields) addField(field);
  } else {
    schema.fields.size(src.fields.length());
    for (auto field : src.fields) addField(*field);
  }
}

// Number completed definitions only. An active definition cannot refer to itself.
static ZmRef<ZfSchemaData::Storage> save(const ZfSchemaData &src, Index &seen, unsigned &next)
{
  auto key = uintptr_t(&src);
  seen.add(key, UINT_MAX);
  ZmRef<ZfSchemaData::Storage> data = new ZfSchemaData::Storage{};
  collect(src, *data, [&seen, &next](const ZfVFieldUDT &udt) {
    auto key = uintptr_t(static_cast<const ZfSchemaData *>(udt.schema));
    if (auto found = seen.find(key)) {
      auto i = found->p<1>();
      if (i == UINT_MAX) throw ZeEXCEPT(Error, "ZfVSchema", "recursive nested schema");
      return new Binding{ZfVSchemaUDT{udt, i}};
    }
    auto definition = save(*udt.schema, seen, next);
    auto child = new Binding{ZfVSchemaUDT{udt, next - 1}};
    child->definition = ZuMv(definition);
    return child;
  });
  seen.del(key);
  seen.add(key, next++);
  return data;
}

template <typename Array>
static decltype(auto) at(Array &array, unsigned i)
{
  if (i >= array.length()) throw ZeEXCEPT(Error, "ZfVSchema", "invalid schema index");
  return array[i];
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
static void resolve(Schema &out)
{
  constexpr bool tuple = ZuIsSame<Schema, ZfFactory>{};
  auto &storage = *out.storage;
  EnumPtrs enums;
  FlagPtrs flags;
  storage.ids = new ZfSchemaData::Storage::Index{};
  enums.size(storage.enums.count_());
  flags.size(storage.flags.count_());
  auto e = storage.enums.citer();
  while (auto map = e()) enums.push(map);
  auto f = storage.flags.citer();
  while (auto map = f()) flags.push(map);
  for (auto &t : storage.types) {
    if (!ZfSchemaData::validProps(t.code, t.props))
      throw ZeEXCEPT(Error, "ZfVSchema", "invalid type properties");
    ZfVFieldType::Info info{.null = nullptr};
    if (t.props & Prop::Enum()) info.enum_ = at(enums, t.infoIndex);
    else if (t.props & Prop::Flags()) info.flags = at(flags, t.infoIndex);
    else if (t.code == UDT || t.code == UDTVec)
      info.udt = at(storage.udts, t.infoIndex).ptr_();
    if (unsigned(t.code) >= N) throw ZeEXCEPT(Error, "ZfVSchema", "invalid field type");
    t.info = info;
  }
  auto count = storage.fields.length();
  if constexpr (tuple) out.offsets.size(count);
  for (unsigned i = 0; i < count; ++i) {
    auto &f = storage.fields[i];
    auto &type = at(storage.types, f.typeIndex);
    if ((f.props & (Prop::Enum() | Prop::Flags())) & ~type.props)
      throw ZeEXCEPT(Error, "ZfVSchema", "missing field map");
    if (!f.id || storage.ids->find(f.id))
      throw ZeEXCEPT(Error, "ZfVSchema", "invalid or duplicate field");
    f.type = &type;
    if constexpr (tuple) {
      f.props |= type.props | Prop::Mutable();
      f.props &= ~Prop::Synthetic();
      out.bind(&f);
    }
    f.restore();
    storage.ids->add(f.id, i);
  }
  if (storage.finished) {
    if constexpr (tuple) out.finish();
    else out.publish();
  }
}

template <typename Schema, typename Fn>
static ZmRef<ZfSchemaData::Nested> makeChild(Schema &root, Fn fn)
{
  if constexpr (ZuIsSame<Schema, ZfFactory>{}) {
    auto nested = root.newNested();
    fn(nested->factory);
    return ZuMv(nested);
  } else {
    ZmRef<Child> nested = new Child{};
    fn(static_cast<ZfSchemaData &>(nested->child));
    return ZuMv(nested);
  }
}

template <typename Schema>
static void load(Schema &out, ZmRef<ZfSchemaData::Storage> data, ZfSchemaData::UDTs &seen)
{
  if (!data) throw ZeEXCEPT(Error, "ZfVSchema", "missing schema");
  for (auto &udt : data->udts) {
    if (!udt) throw ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
    if (udt->definition) {
      if (!udt->definition->finished)
	throw ZeEXCEPT(Error, "ZfVSchema", "unfinished nested schema");
      auto nested = makeChild(out, [&udt, &seen](auto &child) {
	load(child, ZuMv(udt->definition), seen);
      });
      if (udt->schemaIndex != seen.length())
	throw ZeEXCEPT(Error, "ZfVSchema", "invalid schema index");
      seen.push(ZuMv(nested));
    }
    udt = bind(at(seen, udt->schemaIndex), *udt, ZuIsSame<Schema, ZfFactory>{});
  }
  out.storage = ZuMv(data);
  resolve(out);
}

// Copy the live graph directly. Keep one owner per source schema, even when
// different field bindings use different names for it.
ZmLHashKVDerive(Children, const ZfSchemaData *, ZmRef<ZfSchemaData::Nested>, ZmLHashLocal<>);

template <typename Schema>
static void copy(Schema &out, const ZfSchemaData &src, Children &seen)
{
  seen.add(&src, ZmRef<ZfSchemaData::Nested>{});
  if (!out.storage) out.storage = new ZfSchemaData::Storage{};
  collect(src, *out.storage, [&out, &seen](const ZfVFieldUDT &udt) {
    auto child = static_cast<const ZfSchemaData *>(udt.schema);
    if (auto found = seen.find(child)) {
      auto &nested = found->p<1>();
      if (!nested) throw ZeEXCEPT(Error, "ZfVSchema", "recursive nested schema");
      return bind(nested, udt, ZuIsSame<Schema, ZfFactory>{});
    }
    if (child->storage && !child->storage->finished)
      throw ZeEXCEPT(Error, "ZfVSchema", "unfinished nested schema");
    auto nested = makeChild(out, [child, &seen](auto &dst) { copy(dst, *child, seen); });
    auto bound = bind(nested, udt, ZuIsSame<Schema, ZfFactory>{});
    seen.del(child);
    seen.add(child, ZuMv(nested));
    return bound;
  });
  resolve(out);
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

void ZfSchemaData::Field::seed(const ZfVField &src, unsigned i)
{
  if (!src.fmt->isDefault())
    fmt = new (text->format.new_<Fmt>()) Fmt{*src.fmt};
  ZfVSchema_::setConstants(*this, &src, i, nullptr);
}

void ZfSchemaData::Field::restore()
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
  ZfVSchema_::setConstants(*this, nullptr, 0, text.ptr_());
  text->deflt.null();
  text->minimum.null();
  text->maximum.null();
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
  for (auto &udt : udts) {
    if (!udt) throw ZeEXCEPT(Error, "ZfVSchema", "missing nested schema");
    out.push(*udt);
  }
  return out;
}

void ZfSchemaData::Storage::savedUDTs(UDTArray data)
{
  udts.null();
  udts.size(data.length());
  for (auto &udt : data) udts.push(new ZfVSchema_::Binding{udt});
}

ZfSchemaData::ZfSchemaData(const ZfSchemaData &src)
{
  if (src.storage) {
    ZfVSchema_::Children seen;
    ZfVSchema_::copy(*this, src, seen);
  } else {
    fields = src.fields;
    keyFields = src.keyFields;
  }
}

ZfSchemaData &ZfSchemaData::operator =(const ZfSchemaData &src)
{
  if (this == &src) return *this;
  ZfSchemaData data{src};
  storage = ZuMv(data.storage);
  fields = data.fields;
  keyFields = data.keyFields;
  return *this;
}

ZfVSchema &ZfVSchema::operator =(const ZfSchemaData &)
{
  throw ZeEXCEPT(Error, "ZfVSchema", "cannot replace compiled schema");
}

ZfFactory &ZfFactory::operator =(const ZfSchemaData &src)
{
  if (this == &src) return *this;
  ZfFactory root{allocFn_, freeFn_};
  ZfVSchema_::Children seen;
  ZfVSchema_::copy(root, src, seen);
  return *this = ZuMv(root);
}

ZmRef<ZfSchemaData::Storage> ZfSchemaData::saveSchema() const
{
  ZfVSchema_::Index seen;
  unsigned next = 0;
  return ZfVSchema_::save(*this, seen, next);
}

void ZfSchemaData::loadSchema(ZmRef<Storage> data)
{
  ZfSchemaData root;
  UDTs seen;
  ZfVSchema_::load(root, ZuMv(data), seen);
  storage = ZuMv(root.storage);
  fields = root.fields;
  keyFields = root.keyFields;
}

void ZfVSchema::loadSchema(ZmRef<Storage>)
{
  throw ZeEXCEPT(Error, "ZfVSchema", "cannot replace compiled schema");
}

void ZfFactory::loadSchema(ZmRef<Storage> data)
{
  ZfFactory root{allocFn_, freeFn_};
  UDTs seen;
  ZfVSchema_::load(root, ZuMv(data), seen);
  *this = ZuMv(root);
}

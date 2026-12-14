//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Convert factory metadata to and from portable schema records.

#include <zof/ZfTuple.hh>

#include <zof/ZuFmt.hh>
#include <zof/ZmLHash.hh>
#include <zof/ZePlatform.hh>

#define ZfFactory_Impl(T) \
  ZfStructImpl(T) \
  ZfStructImpl(T, JSON)
ZfFactory_Impl(ZfFactoryEntry)
ZfFactory_Impl(ZfFactoryEnum)
ZfFactory_Impl(ZfFactoryFlags)
ZfFactory_Impl(ZfFactoryFmt)
ZfFactory_Impl(ZfFactoryField)
ZfFactory_Impl(ZfFactoryType)
ZfFactory_Impl(ZfFactorySchema)
ZfFactory_Impl(ZfFactory)
#undef ZfFactory_Impl

ZfFactoryMap::ZfFactoryMap(const ZfFactoryMap &src)
{
  auto it = src.values();
  while (auto node = it()) add(node->val(), node->key());
}

ZfFactoryMap &ZfFactoryMap::operator =(const ZfFactoryMap &src)
{
  if (this != &src) *this = ZfFactoryMap{src};
  return *this;
}

void ZfFactoryMap::add(ZuCSpan name, int value)
{
  if (m_names.find(name) || m_values.find(value))
    throw ZeEXCEPT(Error, "ZfFactory", "duplicate map entry");
  auto node = m_names.add(ZtString<>{name}, value);
  m_values.add(value, ZuCSpan{node->key()});
}

ZfFactoryEntries ZfFactoryMap::entries() const
{
  ZfFactoryEntries result;
  auto it = values();
  result.size(it.count());
  while (auto node = it()) result.push(ZfFactoryEntry{node->val(), node->key()});
  return result;
}

void ZfFactoryMap::entries(const ZfFactoryEntries &entries)
{
  ZfFactoryMap map;
  for (auto &entry : entries) map.add(entry.name, entry.value);
  *this = ZuMv(map);
}

ZuCSpan ZfFactoryMap::name(int i) const
{
  if (auto node = m_values.find(i)) return node->val();
  return i < 0 ? ZuCSpan{} : ZuCSpan{"Unknown"};
}

int ZfFactoryMap::value(ZuCSpan name) const
{
  if (auto node = m_names.find(name)) return node->val();
  return -1;
}

void ZfFactoryFlags::print(uint128_t v, ZuVStream &out, const ZtVFmt &fmt) const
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

uint128_t ZfFactoryFlags::scan(ZuCSpan s, const ZtVFmt &fmt) const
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

namespace ZfFactoryData {

namespace Prop = ZfVFieldProp;
using namespace ZfFieldTC;

template <unsigned Code>
struct Values : public ZfVFieldConstant::Values, public ZmHeap<Values<Code>> {
friend inline ZuStringT<"ZfFactory.Values"> ZmHeapID(Values *);

  VType<Code>	data[ZfVFieldConstant::Maximum]{};

  static const void *ptr(const void *o, unsigned c) {
    auto base = static_cast<const ZfVFieldConstant::Values *>(o);
    return &static_cast<const Values *>(base)->data[c - 1];
  }
};

struct NestedValues : public ZfVFieldConstant::Values, public ZmHeap<NestedValues> {
friend inline ZuStringT<"ZfFactory.NestedValues"> ZmHeapID(NestedValues *);

  ZfFactory::Owners	items;

  static const ZfFactory::Owners &owners(const void *o) {
    auto base = static_cast<const ZfVFieldConstant::Values *>(o);
    return static_cast<const NestedValues *>(base)->items;
  }

  NestedValues(ZfVFieldType *type, ZuCSpan text) {
    auto child = static_cast<ZfFactory::UDT *>(type->info.udt)->schema;
    auto append = [this, child](ZuCSpan &s) {
      s.trim();
      ZuPtr<ZfAnyTuple> tuple{static_cast<ZfAnyTuple *>(child->alloc())};
      if (child->scan(tuple.ptr_(), s) != int(s.length()))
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

static void printNested(const ZfVField &field, unsigned i, ZtString<> &s)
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
	if (field.props & Prop::Deflt()) value(Deflt, &ZfFactoryField::deflt);
	if (field.props & Prop::Range()) {
	  value(Minimum, &ZfFactoryField::minimum);
	  value(Maximum, &ZfFactoryField::maximum);
	}
      };
      fn(code, each);
    }
  });
}

static void setConstants(
  ZfFactory::Field &field, const ZfVField *src, unsigned i, const ZfFactoryField *saved)
{
  if (field.type->code == UDT || field.type->code == UDTVec) {
    if (!(field.props & Prop::Deflt())) return;
    ZtString<> text;
    if (src) printNested(*src, i, text);
    field.values = new NestedValues{field.type, src ? ZuCSpan{text} : ZuCSpan{saved->deflt}};
    field.constant.values = field.values.ptr_();
    return;
  }
  constants(field, [&field, src, i, saved](auto code, auto each) {
    using Access = ZfTupleAccess<code, Values<code>>;
    field.values = new Values<code>{};
    auto values = field.values.ptr_();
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

static void saveConstants(const ZfVField &field, unsigned i, ZfFactoryField &data)
{
  if (field.type->code == UDT || field.type->code == UDTVec) {
    if (field.props & Prop::Deflt()) printNested(field, i, data.deflt);
    return;
  }
  constants(field, [&field, i, &data](auto code, auto each) {
    ZfVField plain{field.type, {}, 0};
    each([&field, &data, i, &plain, code](unsigned c, auto member) {
      field.constant.print<code>(data.*member, ZfVField::cget(c), i, &plain, ZtVFmt{});
    });
  });
}

static ZfFactoryFmt saveFmt(const ZfVFieldFmt &fmt)
{
  auto &n = fmt.number;
  return {
    fmt.flagsDelim, n.justification(), n.width(), n.pad(), n.ndp(), n.trim(),
    n.comma(), fmt.timeFmt, fmt.timeUnit, fmt.timeNDP, fmt.bytesFmt,
    n.hex(), n.upper(), n.alt(), fmt.numberString};
}

static void loadFmt(ZfFactory::FieldFmt &out, const ZfFactoryFmt &fmt)
{
  out.flagsDelim = fmt.flagsDelim;
  ZuVFmt n{ZuFmt::Default{}};
  n.hex(fmt.hex, fmt.upper).alt(fmt.alt).comma(fmt.comma).fp(fmt.ndp, fmt.trim);
  switch (fmt.just) {
    case ZuFmt::Just::Left: n.left(fmt.width, fmt.pad); break;
    case ZuFmt::Just::Right: n.right(fmt.width, fmt.pad); break;
    case ZuFmt::Just::Frac: n.frac(fmt.width, fmt.ndp, fmt.trim); break;
  }
  out.fmt = {n, out.flagsDelim, nullptr, fmt.timeFmt, fmt.timeUnit,
    fmt.timeNDP, uint8_t(fmt.bytesFmt), fmt.numberString};
}

// Addresses are used only while indexing the source. The records own their strings.
ZmLHashKVDerive(Index, uintptr_t, unsigned, ZmLHashLocal<>);

static unsigned save(const ZfFactory &factory, ZfFactorySchemas &schemas, Index &seen)
{
  if (auto found = seen.find(uintptr_t(&factory))) return found->p<1>();
  ZfFactorySchema schema;
  schema.finished = factory.allocFn;
  Index index;
  auto mapID = [&index](auto &ids, auto map) {
    auto key = uintptr_t(map);
    if (auto found = index.find(key)) return found->template p<1>();
    auto i = unsigned(ids.length());
    index.add(key, i);
    ids.push(*map);
    return i;
  };
  auto childID = [&index, &schemas, &seen, &schema](const ZfVFieldUDT *udt) {
    auto key = uintptr_t(udt);
    if (auto found = index.find(key)) return found->p<1>();
    auto i = unsigned(schema.udts.length());
    index.add(key, i);
    auto child = static_cast<const ZfFactory::UDT *>(udt)->schema;
    schema.udts.push(save(*child, schemas, seen));
    return i;
  };
  auto enums = factory.enums.citer();
  while (auto map = enums()) mapID(schema.enums, static_cast<const ZfVFieldEnum *>(map));
  auto flags = factory.flags.citer();
  while (auto map = flags()) mapID(schema.flags, static_cast<const ZfVFieldFlags *>(map));
  for (auto &udt : factory.udts) childID(udt.format.ptr_());

  // Fields may refer to compiled descriptors outside the factory's type array.
  auto typeID = [&index, &schema, &mapID, &childID](const ZfVFieldType *type) {
    auto key = uintptr_t(type);
    if (auto found = index.find(key)) return found->p<1>();
    auto i = unsigned(schema.types.length());
    index.add(key, i);
    ZfFactoryType data{type->code, type->props};
    if (type->props & Prop::Enum()) data.info = mapID(schema.enums, type->info.enum_);
    else if (type->props & Prop::Flags()) data.info = mapID(schema.flags, type->info.flags);
    else if (type->code == UDT || type->code == UDTVec) data.info = childID(type->info.udt);
    schema.types.push(data);
    return i;
  };
  schema.types.size(factory.types.length());
  for (auto &type : factory.types) typeID(&type);
  schema.fields.size(factory.fields_.length());
  for (auto &f : factory.fields_) {
    ZfFactoryField data{
      f.id, f.name, saveFmt(*f.fmt), {}, {}, {}, f.keys, f.group, f.descend,
      typeID(f.type), f.props, f.ctor, f.ndp, bool(f.writable), bool(f.save),
      bool(f.optional), bool(f.boxed), bool(f.hasNumberFmt), bool(f.hasTimeFmt)};
    saveConstants(f, schema.fields.length(), data);
    schema.fields.push(ZuMv(data));
  }
  auto i = unsigned(schemas.length());
  seen.add(uintptr_t(&factory), i);
  schemas.push(ZuMv(schema));
  return i;
}

template <typename Array>
static decltype(auto) at(Array &array, unsigned i)
{
  if (i >= array.length()) throw ZeEXCEPT(Error, "ZfFactory", "invalid schema index");
  return array[i];
}

ZuDerive(EnumPtrs, (ZtArray<ZfVFieldEnum *, ZtArrayHeapID<"ZfFactory.EnumPtrs">>));
ZuDerive(FlagPtrs, (ZtArray<ZfVFieldFlags *, ZtArrayHeapID<"ZfFactory.FlagPtrs">>));

static void load(
  ZfFactory &out, ZfFactorySchema &schema,
  ZfFactory::Formats &formats, const ZfFactory::UDTs &children)
{
  EnumPtrs enums;
  FlagPtrs flags;
  enums.size(schema.enums.length());
  flags.size(schema.flags.length());
  out.udts.size(schema.udts.length());
  for (auto &map : schema.enums) enums.push(out.addEnum(ZuMv(map)));
  for (auto &map : schema.flags) flags.push(out.addFlags(ZuMv(map)));
  for (auto i : schema.udts) out.udts.push(at(children, i));
  out.types.size(schema.types.length());
  for (auto &t : schema.types) {
    if (!ZfFactory::validProps(t.code, t.props))
      throw ZeEXCEPT(Error, "ZfFactory", "invalid type properties");
    ZfVFieldType::Info info{.null = nullptr};
    if (t.props & Prop::Enum()) info.enum_ = at(enums, t.info);
    else if (t.props & Prop::Flags()) info.flags = at(flags, t.info);
    else if (t.code == UDT || t.code == UDTVec)
      info.udt = at(out.udts, t.info).format.ptr_();
    if (!out.addType(t.code, t.props, info))
      throw ZeEXCEPT(Error, "ZfFactory", "invalid field type");
  }
  auto count = schema.fields.length();
  out.fields_.size(count);
  out.offsets.size(count);
  formats.size(count);
  for (auto &f : schema.fields) {
    auto &type = at(out.types, f.type);
    if ((f.props & (Prop::Enum() | Prop::Flags())) & ~type.props)
      throw ZeEXCEPT(Error, "ZfFactory", "missing field map");
    auto field = out.addField(&type, f.id, f.props);
    if (!field) throw ZeEXCEPT(Error, "ZfFactory", "invalid or duplicate field");
    auto fmt = new (formats.push()) ZfFactory::FieldFmt{};
    if (f.name != f.id) {
      fmt->name = f.name;
      field->name = fmt->name;
    }
    loadFmt(*fmt, f.fmt);
    field->fmt = &fmt->fmt;
    field->keys = f.keys;
    field->group = f.group;
    field->descend = f.descend;
    field->ctor = f.ctor;
    field->ndp = f.ndp;
    field->writable = f.writable;
    field->save = f.save;
    field->optional = f.optional;
    field->boxed = f.boxed;
    field->hasNumberFmt = f.hasNumberFmt;
    field->hasTimeFmt = f.hasTimeFmt;
    field->constants(f);
  }
  if (schema.finished) out.finish();
}

} // ZfFactoryData

// Destroy field values before releasing the child schemas they borrow.
ZfFactory &ZfFactory::operator =(ZfFactory &&src)
{
  if (this != &src) {
    this->~ZfFactory();
    ::new (this) ZfFactory{ZuMv(src)};
  }
  return *this;
}

void ZfFactory::Field::constants(const ZfVField &src, unsigned i)
{
  ZfFactoryData::setConstants(*this, &src, i, nullptr);
}

void ZfFactory::Field::constants(const ZfFactoryField &data)
{
  ZfFactoryData::setConstants(*this, nullptr, 0, &data);
}

ZfFactorySchemas ZfFactory::schemas() const
{
  ZfFactorySchemas data;
  ZfFactoryData::Index seen;
  ZfFactoryData::save(*this, data, seen);
  return data;
}

void ZfFactory::schemas(ZfFactorySchemas data)
{
  if (!data) throw ZeEXCEPT(Error, "ZfFactory", "missing root schema");
  ZfFactory root{allocFn_, freeFn_};
  UDTs children;
  auto n = data.length() - 1;
  children.size(n);
  for (unsigned i = 0; i < n; ++i) {
    if (!data[i].finished) throw ZeEXCEPT(Error, "ZfFactory", "unfinished child schema");
    Nested child{allocFn_, freeFn_};
    ZfFactoryData::load(*child.factory, data[i], child.format->fields, children);
    children.push(ZuMv(child));
  }
  ZfFactoryData::load(root, data[n], root.formats, children);
  *this = ZuMv(root);
}

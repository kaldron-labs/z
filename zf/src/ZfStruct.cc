
//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfStruct

#include <zof/ZfStruct.hh>

#include <zof/ZuIntrin.hh>

#include <zof/ZmAssert.hh>

ZtEnumImplNS(ZfFieldTC);
ZtEnumImplNS(ZfVFieldProp);

namespace ZfStruct_::Scan {

unsigned string(ZuSpan<char> dst, ZuCSpan &src)
{
  bool dblQuoted = false;
  bool sglQuoted = false;
  unsigned i = 0, j = 0;
  unsigned n = src.length();
  unsigned m = dst.length();

  while (i < n && j < m) {
    char c = src[i++];
    if (sglQuoted) {
      sglQuoted = false;
    } else {
      if (c == '\\') { sglQuoted = true; continue; }
      if (dblQuoted) {
	if (c == '"') { dblQuoted = false; continue; }
      } else {
	if (c == '"') { dblQuoted = true; continue; }
	if (isspace__(c)) { --i; break; }
      }
    }
    dst[j++] = c;
  }
  src.offset(i);
  return j;
}

unsigned strElem(
  ZuSpan<char> dst, ZuCSpan &src,
  ZuCSpan delim, ZuCSpan suffix)
{
  bool quoted = false;
  unsigned i = 0, j = 0;
  while (i < src.length() && j < dst.length()) {
    ZuCSpan tail{src.data() + i, src.length() - i};
    char c = tail[0];
    if (!quoted && (isspace__(c) ||
	(delim && tail.match(delim)) || (suffix && tail.match(suffix)))) break;
    ++i;
    if (c == '"') { quoted = !quoted; continue; }
    if (c == '\\') {
      if (i == src.length()) break;
      c = src[i++];
    }
    dst[j++] = c;
  }
  src.offset(i);
  return j;
}

} // ZfStruct_::Scan

void ZfTupleSchema::UDT::print(const void *o_, ZuVStream &out, const ZtVFmt &fmt)
{
  auto o = static_cast<const ZfTuple *>(o_);
  o->schema->print(out, o, fmt);
}

ZfVFieldType *ZfTupleSchema::addType(int code, ZfVFieldProp::T props)
{
  if (allocFn || unsigned(code) >= ZfFieldTC::N || code == ZfFieldTC::UDT ||
      (props & (ZfVFieldProp::Enum() | ZfVFieldProp::Flags()))) return nullptr;
  return pushType({code, props, {.null = nullptr}});
}

ZfVFieldType *ZfTupleSchema::addEnum(int code, ZfVFieldEnum map, ZfVFieldProp::T props)
{
  auto type = addType(code, props & ~ZfVFieldProp::Enum());
  if (!type) return nullptr;
  type->info.enumPtr = enums.push(ZuMv(map));
  type->props |= ZfVFieldProp::Enum();
  return type;
}

ZfVFieldType *ZfTupleSchema::addFlags(int code, ZfVFieldFlags map, ZfVFieldProp::T props)
{
  auto type = addType(code, props & ~ZfVFieldProp::Flags());
  if (!type) return nullptr;
  type->info.flagsPtr = flags.push(ZuMv(map));
  type->props |= ZfVFieldProp::Flags();
  return type;
}

ZfVFieldType *ZfTupleSchema::addUDT(ZfTupleSchema *schema, ZfVFieldProp::T props)
{
  ZmAssert_(schema && schema->allocFn);
  if (allocFn) return nullptr;
  return pushType({ZfFieldTC::UDT, props, {.udtPtr = udts.push(schema)}});
}

ZfVField *ZfTupleSchema::addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props)
{
  if (allocFn || !type || unsigned(type->code) >= ZfFieldTC::N || ids.find(id))
    return nullptr;
  size_t width = 0, alignment = 0;
  if (type->code == ZfFieldTC::UDT) {
    auto udt = type->info.udt();
    if (!udt || udt->print != UDT::print) return nullptr;
    // The child size includes padding for its own aligned payload.
    width = static_cast<UDT *>(udt)->schema->size;
    alignment = alignof(ZfTuple);
  }
  // Hash nodes keep the ID storage stable across bucket resizes.
  auto entry = ids.add(ID{id}, unsigned(fields_.length()));
  props |= type->props | ZfVFieldProp::Mutable();
  props &= ~ZfVFieldProp::Synthetic();
  auto field = new (fields_.push()) ZfVField{type, entry->key(), props};
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [field, &width, &alignment](auto I) {
    using Access = ZfStruct_::TupleAccess<I, ZfStruct_::Layout>;
    field->get = Access::getFn();
    field->set = Access::setFn();
    field->constant = Access::constantFn();
    if constexpr (I != ZfFieldTC::UDT) {
      using V = ZfFieldTC::VType<I>;
      width = sizeof(V);
      alignment = alignof(V);
    }
  });
  if (alignment > align) align = alignment;
  offset = (offset + alignment - 1) & ~(alignment - 1);
  offsets.push(offset);
  offset += width;
  return field;
}

void ZfTupleSchema::finish()
{
  if (allocFn) return;
  finishFields();
  // The heap already provides header alignment.
  size = sizeof(ZfTuple) + offset;
  if (align > alignof(ZfTuple)) size += align - alignof(ZfTuple);
  matcher = [](const ZfSchema *schema, ZuCSpan id) -> int {
    auto entry = static_cast<const ZfTupleSchema *>(schema)->ids.find(id);
    return entry ? int(entry->val()) : -1;
  };
  allocFn = [](ZfSchema *schema) -> void * {
    auto s = static_cast<ZfTupleSchema *>(schema);
    auto p = s->allocFn_(s->size);
    try {
      return s->construct(p);
    } catch (...) {
      s->freeFn_(p, s->size);
      throw;
    }
  };
  freeFn = [](void *obj) {
    auto o = static_cast<ZfTuple *>(obj);
    auto s = static_cast<ZfTupleSchema *>(o->schema);
    s->destroy(o, s->fields.length());
    s->freeFn_(o, s->size);
  };
}

// Fields can also reference externally owned, compiled types.
ZfVFieldType *ZfTupleSchema::pushType(ZfVFieldType type)
{
  auto base = reinterpret_cast<uintptr_t>(types.data());
  auto end = base + types.length() * sizeof(ZfVFieldType);
  auto result = types.push(type);
  auto next = reinterpret_cast<uintptr_t>(types.data());
  if (base && next != base)
    for (auto &field : fields_) {
      auto addr = reinterpret_cast<uintptr_t>(field.type);
      if (addr >= base && addr < end)
	field.type = reinterpret_cast<ZfVFieldType *>(next + (addr - base));
    }
  return result;
}

void ZfTupleSchema::finishFields()
{
  // One allocation backs the field and key views. Keep gaps in key IDs.
  uint64_t mask = 0;
  size_t count = fields_.length();
  for (auto &field : fields_) {
    mask |= field.keys;
    count += Zu_popcnt64(field.keys);
  }
  ptrs.size(count);
  for (auto &field : fields_) ptrs.push(&field);
  fields = {ptrs.data(), fields_.length()};
  if (!mask) return;
  unsigned n = 64 - ZuIntrin::clz(mask);
  for (unsigned i = 0; i < n; ++i) {
    auto start = ptrs.length();
    for (auto field : fields)
      if (field->keys & (uint64_t(1)<<i)) ptrs.push(field);
    keyFields_.push(ZfVFieldArray{ptrs.data() + start, ptrs.length() - start});
  }
  keyFields = keyFields_;
}

ZfTuple *ZfTupleSchema::construct(void *p)
{
  auto o = new (p) ZfTuple{this};
  unsigned i = 0;
  try {
    for (; i < fields.length(); ++i) init(ptr(o, i), fields[i]->type);
  } catch (...) {
    destroy(o, i);
    throw;
  }
  return o;
}

void ZfTupleSchema::init(void *p, const ZfVFieldType *type)
{
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [p, type](auto I) {
    if constexpr (I == ZfFieldTC::UDT)
      static_cast<UDT *>(type->info.udt())->schema->construct(p);
    else
      ::new (p) ZfFieldTC::VType<I>{};
  });
}

void ZfTupleSchema::final(void *p, const ZfVFieldType *type)
{
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [p, type](auto I) {
    if constexpr (I == ZfFieldTC::UDT) {
      auto child = static_cast<UDT *>(type->info.udt())->schema;
      child->destroy(static_cast<ZfTuple *>(p), child->fields.length());
    } else {
      using V = ZfFieldTC::VType<I>;
      static_cast<V *>(p)->~V();
    }
  });
}

void ZfTupleSchema::destroy(ZfTuple *o, unsigned n) const
{
  while (n) {
    --n;
    final(ptr(o, n), fields[n]->type);
  }
  o->~ZfTuple();
}

void ZfStruct_::Layout::assign(void *p, const void *v)
{
  auto dst = static_cast<ZfTuple *>(p);
  auto src = static_cast<const ZfTuple *>(v);
  if (dst->schema != src->schema) return;
  auto fields = dst->schema->fields;
  for (unsigned i = 0; i < fields.length(); ++i) {
    auto field = fields[i];
    ZuSwitch::dispatch<ZfFieldTC::N>(field->type->code, [field, dst, src, i](auto I) {
      field->set.set<I>(dst, i, field->get.get<I>(src, i));
    });
  }
}

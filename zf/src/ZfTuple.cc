
//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfTuple

#include <zof/ZfTuple.hh>

#include <zof/ZuIntrin.hh>
#include <zof/ZuSwitch.hh>

#include <zof/ZmAssert.hh>

void ZfTupleSchema::UDT::print(const void *o_, ZuVStream &out, const ZtVFmt &fmt)
{
  auto o = static_cast<const ZfAnyTuple *>(o_);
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
    alignment = alignof(ZfAnyTuple);
  }
  // Hash nodes keep the ID storage stable across bucket resizes.
  auto entry = ids.add(ID{id}, unsigned(fields_.length()));
  props |= type->props | ZfVFieldProp::Mutable();
  props &= ~ZfVFieldProp::Synthetic();
  auto field = new (fields_.push()) ZfVField{type, entry->key(), props};
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [field, &width, &alignment](auto I) {
    using Access = ZfTupleAccess<I, ZfAnyTuple>;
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
  size = sizeof(ZfAnyTuple) + offset;
  if (align > alignof(ZfAnyTuple)) size += align - alignof(ZfAnyTuple);
  matcher = [](const ZfAnySchema *schema, ZuCSpan id) -> int {
    auto entry = static_cast<const ZfTupleSchema *>(schema)->ids.find(id);
    return entry ? int(entry->val()) : -1;
  };
  allocFn = [](ZfAnySchema *schema) -> void * {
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
    auto o = static_cast<ZfAnyTuple *>(obj);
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
    keyFields_.push(ZfVFieldSpan{ptrs.data() + start, ptrs.length() - start});
  }
  keyFields = keyFields_;
}

ZfAnyTuple *ZfTupleSchema::construct(void *p)
{
  auto o = new (p) ZfAnyTuple{this};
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
      child->destroy(static_cast<ZfAnyTuple *>(p), child->fields.length());
    } else {
      using V = ZfFieldTC::VType<I>;
      static_cast<V *>(p)->~V();
    }
  });
}

void ZfTupleSchema::destroy(ZfAnyTuple *o, unsigned n) const
{
  while (n) {
    --n;
    final(ptr(o, n), fields[n]->type);
  }
  o->~ZfAnyTuple();
}

void ZfAnyTuple::assign(void *l_, const void *r_)
{
  auto l = static_cast<ZfAnyTuple *>(l_);
  auto r = static_cast<const ZfAnyTuple *>(r_);
  if (l->schema != r->schema) return;
  auto fields = l->schema->fields;
  for (unsigned i = 0; i < fields.length(); ++i) {
    auto field = fields[i];
    ZuSwitch::dispatch<ZfFieldTC::N>(field->type->code, [field, l, r, i](auto I) {
      field->set.set<I>(l, i, field->get.get<I>(r, i));
    });
  }
}

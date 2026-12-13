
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

static bool validType(int code, ZfVFieldProp::T props, ZfVFieldType::Info info)
{
  using namespace ZfFieldTC;
  bool enum_ = props & ZfVFieldProp::Enum();
  bool flags = props & ZfVFieldProp::Flags();
  if (enum_ || flags) {
    ZmAssert_(!enum_ || !flags);
    ZmAssert_((code >= Int8 && code <= UInt128) ||
      (code >= Int8Vec && code <= UInt128Vec));
    if (enum_) ZmAssert_(info.enum_);
    else ZmAssert_(info.flags);
  }
  if (code != UDT && code != UDTVec) return true;
  ZmAssert_(info.udt);
  return info.udt->print == ZfTupleSchema::UDT::print;
}

ZfVFieldType *ZfTupleSchema::addType(
  int code, ZfVFieldProp::T props, ZfVFieldType::Info info)
{
  if (allocFn || unsigned(code) >= ZfFieldTC::N || !validType(code, props, info))
    return nullptr;
  return pushType({code, props, info});
}

ZfVFieldEnum *ZfTupleSchema::addEnum(ZfVFieldEnum map)
{
  return allocFn ? nullptr : enums.push(ZuMv(map));
}

ZfVFieldFlags *ZfTupleSchema::addFlags(ZfVFieldFlags map)
{
  return allocFn ? nullptr : flags.push(ZuMv(map));
}

ZfVFieldUDT *ZfTupleSchema::addUDT(ZfTupleSchema *schema)
{
  if (allocFn) return nullptr;
  ZmAssert_(schema && schema->allocFn);
  return udts.push(schema);
}

ZfVField *ZfTupleSchema::addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props)
{
  if (allocFn || !type || unsigned(type->code) >= ZfFieldTC::N || ids.find(id))
    return nullptr;
  props |= type->props | ZfVFieldProp::Mutable();
  props &= ~ZfVFieldProp::Synthetic();
  if (!validType(type->code, props, type->info)) return nullptr;
  size_t width = 0, alignment = 0;
  if (type->code == ZfFieldTC::UDT) {
    // The child size includes padding for its own aligned payload.
    width = childSchema_(type)->size;
    alignment = alignof(ZfAnyTuple);
  }
  // Hash nodes keep the ID storage stable across bucket resizes.
  auto entry = ids.add(ID{id}, unsigned(fields_.length()));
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
    if constexpr (I == ZfFieldTC::UDT) {
      field->scanUDT = [](void *o, unsigned i, ZuCSpan body, const ZtVFmt &fmt) {
	auto tuple = static_cast<ZfAnyTuple *>(o);
	auto field = tuple->schema->fields[i];
	auto child = const_cast<void *>(field->get.get<ZfFieldTC::UDT>(o, i));
	childSchema_(field->type)->scanBody(child, body, fmt);
      };
    } else if constexpr (I == ZfFieldTC::UDTVec) {
      field->growUDT = growUDT;
      field->childSchema = [](const ZfVField *field) -> const ZfAnySchema * {
	return childSchema_(field->type);
      };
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
      return ::new (p) ZfAnyTuple{s, init};
    } catch (...) {
      s->freeFn_(p, s->size);
      throw;
    }
  };
  freeFn = [](void *obj) {
    auto o = static_cast<ZfAnyTuple *>(obj);
    auto s = static_cast<ZfTupleSchema *>(o->schema);
    auto size = s->size;
    o->~ZfAnyTuple();
    s->freeFn_(o, size);
  };
  final = [](void *obj) {
    auto o = static_cast<ZfAnyTuple *>(obj);
    auto s = static_cast<ZfTupleSchema *>(o->schema);
    s->finalFields(o, s->fields.length());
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

void ZfTupleSchema::init(void *p, const ZfVFieldType *type)
{
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [p, type](auto I) {
    if constexpr (I == ZfFieldTC::UDT)
      ::new (p) ZfAnyTuple{childSchema_(type), init};
    else
      ::new (p) ZfFieldTC::VType<I>{};
  });
}

void ZfTupleSchema::finalField(void *p, const ZfVFieldType *type)
{
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [p](auto I) {
    if constexpr (I == ZfFieldTC::UDT) {
      static_cast<ZfAnyTuple *>(p)->~ZfAnyTuple();
    } else {
      using V = ZfFieldTC::VType<I>;
      static_cast<V *>(p)->~V();
    }
  });
}

void ZfTupleSchema::finalFields(ZfAnyTuple *o, unsigned n) const
{
  while (n) {
    --n;
    finalField(ptr(o, n), fields[n]->type);
  }
}

ZuPtr<ZfAnyTuple> ZfTupleSchema::clone(ZfTupleSchema *child, const void *src_)
{
  auto src = static_cast<const ZfAnyTuple *>(src_);
  ZmAssert_(src && src->schema == child);
  ZuPtr<ZfAnyTuple> copy{static_cast<ZfAnyTuple *>(child->alloc())};
  ZfAnyTuple::assign(copy.ptr_(), src);
  return copy;
}

ZfStruct_::UDTVec ZfTupleSchema::getVec(const void *o_, unsigned i, bool writable)
{
  auto o = static_cast<const ZfAnyTuple *>(o_);
  auto schema = static_cast<const ZfTupleSchema *>(o->schema);
  auto &owners = *static_cast<const Owners *>(schema->ptr(o, i));
  auto get = [](const void *ptr, uint64_t i) -> const void * {
    return (*static_cast<const Owners *>(ptr))[i].ptr_();
  };
  if (!writable) return {owners, owners.length(), get};
  return {const_cast<Owners &>(owners), owners.length(), get,
    [](void *ptr, uint64_t i, const void *src, const void *context) -> uint64_t {
      auto &owners = *static_cast<Owners *>(ptr);
      auto n = owners.length();
      // Leave room for the owning array's capacity rounding and heap header.
      constexpr auto limit = (uint64_t(-1) >> 1) / sizeof(ZuPtr<ZfAnyTuple>);
      if (i >= limit) return n;
      auto child = static_cast<const UDT *>(context)->schema;
      auto copy = clone(child, src);
      if (i < n) {
	owners[i] = ZuMv(copy);
      } else {
	if (i > n) {
	  owners.ensure(i + 1);
	  try {
	    while (owners.length() < i) {
	      ZuPtr<ZfAnyTuple> gap{static_cast<ZfAnyTuple *>(child->alloc())};
	      owners.push(ZuMv(gap));
	    }
	  } catch (...) {
	    owners.length(n);
	    throw;
	  }
	}
	owners.push(ZuMv(copy));
      }
      return owners.length();
    }, schema->fields[i]->type->info.udt};
}

void ZfTupleSchema::setVec(void *o_, unsigned i, ZfStruct_::UDTVec view)
{
  auto o = static_cast<ZfAnyTuple *>(o_);
  auto schema = static_cast<ZfTupleSchema *>(o->schema);
  auto child = childSchema_(schema->fields[i]->type);
  Owners copy;
  copy.size(view.length());
  view.all([&copy, child](const void *src) { copy.push(clone(child, src)); });
  *static_cast<Owners *>(schema->ptr(o, i)) = ZuMv(copy);
}

void *ZfTupleSchema::growUDT(void *o_, unsigned field, uint64_t i)
{
  auto o = static_cast<ZfAnyTuple *>(o_);
  auto schema = static_cast<ZfTupleSchema *>(o->schema);
  auto &owners = *static_cast<Owners *>(schema->ptr(o, field));
  auto n = owners.length();
  ZmAssert_(i <= n);
  if (i == n) {
    auto child = childSchema_(schema->fields[field]->type);
    ZuPtr<ZfAnyTuple> value{static_cast<ZfAnyTuple *>(child->alloc())};
    owners.push(ZuMv(value));
  }
  return owners[i].ptr_();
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

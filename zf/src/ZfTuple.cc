
//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfTuple

#include <zof/ZfTuple.hh>

#include <zof/ZuIntrin.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmLHash.hh>

#include <zof/ZePlatform.hh>

ZfFactory::UDT::UDT(ZfFactory *s) :
  ZfVFieldUDT{
    .id = "ZfAnyTuple",
    .info = &typeid(ZfAnyTuple),
    .schema = s,
    .vecFn = ZfFactory::vecFn,
    .print = UDT::print,
    .scan = [](void (*)(void *, unsigned, const void *),
      void *o, unsigned i, ZuCSpan body, const ZtVFmt &fmt) {
      auto tuple = static_cast<ZfAnyTuple *>(o);
      auto field = tuple->schema->fields[i];
      auto nested = const_cast<void *>(field->get.get<ZfFieldTC::UDT>(o, i));
      field->type->info.udt->schema->scanBody(nested, body, fmt);
    },
    .nativeScan = false} { }

void ZfFactory::UDT::print(const void *o_, ZuVStream &out, const ZtVFmt &fmt)
{
  auto o = static_cast<const ZfAnyTuple *>(o_);
  o->schema->print(out, o, fmt);
}

bool ZfFactory::validProps(int code, ZfVFieldProp::T props)
{
  using namespace ZfFieldTC;
  bool enum_ = props & ZfVFieldProp::Enum();
  bool flags = props & ZfVFieldProp::Flags();
  if (!enum_ && !flags) return true;
  return enum_ != flags && ((code >= Int8 && code <= UInt128) ||
    (code >= Int8Vec && code <= UInt128Vec));
}

static bool validType(int code, ZfVFieldProp::T props, ZfVFieldType::Info info)
{
  using namespace ZfFieldTC;
  ZmAssert_(ZfFactory::validProps(code, props));
  if (props & ZfVFieldProp::Enum()) ZmAssert_(info.enum_);
  if (props & ZfVFieldProp::Flags()) ZmAssert_(info.flags);
  if (code != UDT && code != UDTVec) return true;
  ZmAssert_(info.udt);
  return info.udt->print == ZfFactory::UDT::print;
}

ZfVFieldType *ZfFactory::addType(
  int code, ZfVFieldProp::T props, ZfVFieldType::Info info)
{
  if (allocFn || unsigned(code) >= ZfFieldTC::N || !validType(code, props, info))
    return nullptr;
  return pushType({code, props, info});
}

ZfFactoryEnum *ZfFactory::addEnum(ZfFactoryEnum map)
{
  return allocFn ? nullptr : enums.push(ZuMv(map));
}

ZfFactoryFlags *ZfFactory::addFlags(ZfFactoryFlags map)
{
  return allocFn ? nullptr : flags.push(ZuMv(map));
}

ZfFactory::Nested::Nested(ZfFactory *schema) : format{new Format{schema}} { }

ZfFactory::Nested::Nested(AllocFn_ alloc, FreeFn_ free) :
  factory{new NestedSchema{alloc, free}}
{
  format = new Format{factory.ptr_()};
}

ZfVFieldUDT *ZfFactory::addUDT(ZfFactory *schema)
{
  if (allocFn) return nullptr;
  ZmAssert_(schema && schema->allocFn);
  return udts.push(Nested{schema})->format.ptr_();
}

ZmLHashKVDerive(NestedSchemas, const ZfVSchema *, ZfFactory::Nested, ZmLHashLocal<>);

static void mkFactory(
  ZfFactory &factory, ZfVFieldSpan fields, ZuUnion<void, NestedSchemas> &schemas)
{
  namespace Prop = ZfVFieldProp;
  unsigned n = fields.length();
  factory.types.size(n);
  factory.fields_.size(n);
  factory.offsets.size(n);
  factory.formats.size(n);
  for (unsigned i = 0; i < n; ++i) {
    auto src = fields[i];
    auto type = src->type;
    auto code = type->code;
    ZfVFieldType::Info info{.null = nullptr};
    if (code == ZfFieldTC::UDT || code == ZfFieldTC::UDTVec) {
      auto schema = type->info.udt ? type->info.udt->schema : nullptr;
      if (!schema) throw ZeEXCEPT(Error, "ZfFactory", "missing nested schema");
      auto seen = schemas.ptr<NestedSchemas>();
      if (!seen) seen = new (schemas.new_<NestedSchemas>()) NestedSchemas{};
      if (auto found = seen->find(schema)) {
	auto &nested = found->p<1>();
	if (!nested.factory->allocFn)
	  throw ZeEXCEPT(Error, "ZfFactory", "recursive nested schema");
	info.udt = factory.udts.push(nested)->format.ptr_();
      } else {
	ZfFactory::Nested nested{factory.allocFn_, factory.freeFn_};
	// An unfinished entry marks the current recursion path.
	seen->add(schema, nested);
	mkFactory(*nested.factory, schema->fields, schemas);
	nested.factory->finish();
	info.udt = factory.udts.push(ZuMv(nested))->format.ptr_();
      }
    } else if (type->props & Prop::Enum())
      info.enum_ = factory.addEnum(*type->info.enum_);
    else if (type->props & Prop::Flags())
      info.flags = factory.addFlags(*type->info.flags);
    auto dst = factory.addType(code, type->props, info);
    auto field = factory.addField(dst, src->id, src->props);
    if (!field) throw ZeEXCEPT(Error, "ZfFactory", "invalid or duplicate field");
    auto fmt = new (factory.formats.push()) ZfFactory::FieldFmt{};
    if (src->name != src->id) {
      fmt->name = src->name;
      field->name = fmt->name;
    }
    fmt->flagsDelim = src->fmt->flagsDelim;
    fmt->fmt = *src->fmt;
    fmt->fmt.flagsDelim = fmt->flagsDelim;
    // Native omission predicates expect the source object's layout.
    fmt->fmt.omit = nullptr;
    field->fmt = &fmt->fmt;
    field->keys = src->keys;
    field->group = src->group;
    field->descend = src->descend;
    field->ctor = src->ctor;
    field->ndp = src->ndp;
    field->save = src->save;
    field->optional = src->optional;
    field->boxed = src->boxed;
    field->hasNumberFmt = src->hasNumberFmt;
    field->hasTimeFmt = src->hasTimeFmt;
    field->constants(*src, i);
  }
}

ZfFactory ZfMkFactory(ZfVFieldSpan fields)
{
  ZfFactory factory;
  ZuUnion<void, NestedSchemas> schemas;
  mkFactory(factory, fields, schemas);
  return factory;
}

ZfFactory::Field *ZfFactory::addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props)
{
  if (allocFn || !type || unsigned(type->code) >= ZfFieldTC::N || !id || ids->find(id))
    return nullptr;
  props |= type->props | ZfVFieldProp::Mutable();
  props &= ~ZfVFieldProp::Synthetic();
  if (!validType(type->code, props, type->info)) return nullptr;
  size_t width = 0, alignment = 0;
  if (type->code == ZfFieldTC::UDT) {
    // The nested tuple size includes padding for its own aligned payload.
    width = type->info.udt->schema->size;
    alignment = alignof(ZfAnyTuple);
  }
  // Hash nodes keep the ID storage stable across bucket resizes.
  auto entry = ids->add(ID{id}, unsigned(fields_.length()));
  auto field = new (fields_.push()) Field{type, entry->key(), props};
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

template <typename Init>
void *ZfFactory::construct(void *dst, Init &&init)
{
  if (dst) return ::new (dst) ZfAnyTuple{this, ZuFwd<Init>(init)};
  auto p = allocFn_(size);
  try {
    return ::new (p) ZfAnyTuple{this, ZuFwd<Init>(init)};
  } catch (...) {
    freeFn_(p, size);
    throw;
  }
}

void ZfFactory::finish()
{
  if (allocFn) return;
  // One allocation backs the field and key views. Keep gaps in key IDs.
  uint64_t mask = 0;
  size_t count = fields_.length();
  for (auto &field : fields_) {
    mask |= field.keys;
    count += Zu_popcnt64(field.keys);
  }
  fieldPtrs.size(count);
  for (auto &field : fields_) fieldPtrs.push(&field);
  fields = {fieldPtrs.data(), fields_.length()};
  if (mask) {
    unsigned n = 64 - ZuIntrin::clz(mask);
    for (unsigned i = 0; i < n; ++i) {
      auto start = fieldPtrs.length();
      for (auto field : fields)
	if (field->keys & (uint64_t(1)<<i)) fieldPtrs.push(field);
      keyFields_.push(ZfVFieldSpan{fieldPtrs.data() + start, fieldPtrs.length() - start});
    }
    keyFields = keyFields_;
  }
  // The heap already provides header alignment.
  size = sizeof(ZfAnyTuple) + offset;
  if (align > alignof(ZfAnyTuple)) size += align - alignof(ZfAnyTuple);
  alignment = alignof(ZfAnyTuple);
  matcher = [](const ZfVSchema *schema, ZuCSpan id) -> int {
    auto entry = static_cast<const ZfFactory *>(schema)->ids->find(id);
    return entry ? int(entry->val()) : -1;
  };
  allocFn = [](ZfVSchema *schema, void *dst) -> void * {
    return static_cast<ZfFactory *>(schema)->construct(dst, init);
  };
  freeFn = [](void *obj) {
    auto o = static_cast<ZfAnyTuple *>(obj);
    auto s = static_cast<ZfFactory *>(o->schema);
    auto size = s->size;
    o->~ZfAnyTuple();
    s->freeFn_(o, size);
  };
  dtorFn = [](void *obj) {
    static_cast<ZfAnyTuple *>(obj)->~ZfAnyTuple();
  };
  finalTuple = [](void *obj) {
    auto o = static_cast<ZfAnyTuple *>(obj);
    auto s = static_cast<ZfFactory *>(o->schema);
    s->finalFields(o, s->fields.length());
  };
  copyFn = transfer<const void>;
  moveFn = transfer<void>;
}

// Fields can also reference externally owned, compiled types.
ZfVFieldType *ZfFactory::pushType(ZfVFieldType type)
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

void ZfFactory::init(void *p, const ZfVFieldType *type)
{
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [p, type](auto I) {
    if constexpr (I == ZfFieldTC::UDT)
      ::new (p) ZfAnyTuple{static_cast<ZfFactory *>(type->info.udt->schema), init};
    else
      ::new (p) ZfFieldTC::VType<I>{};
  });
}

void ZfFactory::finalField(void *p, const ZfVFieldType *type)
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

void ZfFactory::finalFields(ZfAnyTuple *o, unsigned n) const
{
  while (n) {
    --n;
    finalField(ptr(o, n), fields[n]->type);
  }
}

ZuPtr<ZfAnyTuple> ZfFactory::clone(const ZfVSchema *nested, const void *src_)
{
  auto src = static_cast<const ZfAnyTuple *>(src_);
  ZmAssert_(src && src->schema == nested);
  return src->copy();
}

static const void *ownerAt(const void *ptr, uint64_t i)
{
  return (*static_cast<const ZfFactory::Owners *>(ptr))[i].ptr_();
}

ZfStruct_::UDTVec ZfFactory::getVec(const void *o_, unsigned i, bool writable)
{
  auto o = static_cast<const ZfAnyTuple *>(o_);
  auto schema = static_cast<const ZfFactory *>(o->schema);
  auto &owners = *static_cast<const Owners *>(schema->ptr(o, i));
  if (!writable) return {owners, owners.length(), ownerAt};
  return {const_cast<Owners &>(owners), owners.length(), ownerAt,
    [](void *ptr, uint64_t i, const void *src, const void *context) -> uint64_t {
      auto &owners = *static_cast<Owners *>(ptr);
      auto n = owners.length();
      // Leave room for the owning array's capacity rounding and heap header.
      constexpr auto limit = (uint64_t(-1) >> 1) / sizeof(ZuPtr<ZfAnyTuple>);
      if (i >= limit) return n;
      auto nested = static_cast<const ZfVFieldUDT *>(context)->schema;
      auto copy = clone(nested, src);
      if (i < n) {
	owners[i] = ZuMv(copy);
      } else {
	if (i > n) {
	  owners.ensure(i + 1);
	  try {
	    while (owners.length() < i) {
	      ZuPtr<ZfAnyTuple> gap{static_cast<ZfAnyTuple *>(nested->alloc())};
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

void ZfFactory::setVec(void *o_, unsigned i, ZfStruct_::UDTVec view)
{
  auto o = static_cast<ZfAnyTuple *>(o_);
  auto schema = static_cast<ZfFactory *>(o->schema);
  auto nested = schema->fields[i]->type->info.udt->schema;
  *static_cast<Owners *>(schema->ptr(o, i)) = copyVec(nested, view);
}

ZfFactory::Owners ZfFactory::copyVec(const ZfVSchema *nested, ZfStruct_::UDTVec view)
{
  Owners copy;
  copy.size(view.length());
  view.all([&copy, nested](const void *src) { copy.push(clone(nested, src)); });
  return copy;
}

void *ZfFactory::vecFn(void *o_, unsigned field, uint64_t i)
{
  auto o = static_cast<ZfAnyTuple *>(o_);
  auto schema = static_cast<ZfFactory *>(o->schema);
  auto &owners = *static_cast<Owners *>(schema->ptr(o, field));
  auto n = owners.length();
  ZmAssert_(i <= n);
  if (i == n) {
    auto nested = schema->fields[field]->type->info.udt->schema;
    ZuPtr<ZfAnyTuple> value{static_cast<ZfAnyTuple *>(nested->alloc())};
    owners.push(ZuMv(value));
  }
  return owners[i].ptr_();
}

template <typename Src>
void ZfFactory::transferField(void *l, Src *r, const ZfVFieldType *type)
{
  constexpr bool Copy = ZuIsConst<Src>{};
  using Tuple = ZuIf<Copy, const ZfAnyTuple, ZfAnyTuple>;
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [l, r, type](auto I) {
    if constexpr (I == ZfFieldTC::UDT) {
      auto &nested = *static_cast<Tuple *>(r);
      if constexpr (Copy) nested.schema->copy(l, &nested);
      else nested.schema->move(l, &nested);
    } else if constexpr (Copy && I == ZfFieldTC::UDTVec) {
      const auto &owners = *static_cast<const Owners *>(r);
      auto copied = copyVec(type->info.udt->schema, {owners, owners.length(), ownerAt});
      ::new (l) Owners(ZuMv(copied));
    } else {
      using V = ZfFieldTC::VType<I>;
      if constexpr (Copy) {
	const auto &value = *static_cast<const V *>(r);
	::new (l) V(value);
      } else {
	auto &value = *static_cast<V *>(r);
	::new (l) V(ZuMv(value));
	// Moving Zt storage can leave a borrowed view in the source.
	if constexpr (I == ZfFieldTC::CString || I == ZfFieldTC::String ||
	    I == ZfFieldTC::Bytes || ZfFieldTC::IsVec<I>{})
	  value.null();
      }
    }
  });
}

template <typename Src>
void *ZfFactory::transfer(const ZfVSchema *expected, void *dst, Src *src_)
{
  using Tuple = ZuIf<ZuIsConst<Src>{}, const ZfAnyTuple, ZfAnyTuple>;
  auto src = static_cast<Tuple *>(src_);
  auto schema = static_cast<ZfFactory *>(src->schema);
  ZmAssert_(schema == expected);
  ZmAssert_(dst != src);
  return schema->construct(dst,
    [schema, src, i = 0U](void *p, const ZfVFieldType *type) mutable {
      transferField(p, schema->ptr(src, i++), type);
    });
}

ZfAnyTuple &ZfAnyTuple::operator =(const ZfAnyTuple &src)
{
  auto s = schema;
  ZmAssert_(s == src.schema);
  if (this == &src) return *this;
  s->dtorFn(this);
  s->copy(this, &src);
  return *ZuLaunder(this);
}

ZfAnyTuple &ZfAnyTuple::operator =(ZfAnyTuple &&src)
{
  auto s = schema;
  ZmAssert_(s == src.schema);
  if (this == &src) return *this;
  s->dtorFn(this);
  s->move(this, &src);
  return *ZuLaunder(this);
}

ZuPtr<ZfAnyTuple> ZfAnyTuple::copy() const
{
  ZmAssert_(schema->copyFn);
  return ZuPtr<ZfAnyTuple>{static_cast<ZfAnyTuple *>(schema->copy(this))};
}

ZuPtr<ZfAnyTuple> ZfAnyTuple::move()
{
  ZmAssert_(schema->moveFn);
  return ZuPtr<ZfAnyTuple>{static_cast<ZfAnyTuple *>(schema->move(this))};
}

void ZfAnyTuple::assign(void *dst, const void *src)
{
  *static_cast<ZfAnyTuple *>(dst) = *static_cast<const ZfAnyTuple *>(src);
}

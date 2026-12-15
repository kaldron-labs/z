
//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfTuple

#include <zof/ZfTuple.hh>

#include <zof/ZuSwitch.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmLHash.hh>

#include <zof/ZePlatform.hh>

ZfVFieldUDT ZfFactory::Borrowed::descriptor(ZfFactory *s)
{
  return {
    .id = "ZfVTuple",
    .info = &typeid(ZfVTuple),
    .schema = s,
    .vecFn = ZfFactory::vecFn,
    .print = Borrowed::print,
    .scan = [](void (*)(void *, unsigned, const void *),
      void *o, unsigned i, ZuCSpan body, const ZtVFmt &fmt) {
      auto tuple = static_cast<ZfVTuple *>(o);
      auto field = tuple->schema->fields[i];
      auto nested = const_cast<void *>(field->get.get<ZfFieldTC::UDT>(o, i));
      field->type->info.udt->schema->scanBody(nested, body, fmt);
    },
    .nativeScan = false};
}

void ZfFactory::Borrowed::print(const void *o_, ZuVStream &out, const ZtVFmt &fmt)
{
  auto o = static_cast<const ZfVTuple *>(o_);
  o->schema->print(out, o, fmt);
}

static bool validType(int code, ZfVFieldProp::T props, ZfVFieldType::Info info)
{
  using namespace ZfFieldTC;
  ZmAssert_(ZfFactory::validProps(code, props));
  if (props & ZfVFieldProp::Enum()) ZmAssert_(info.enum_);
  if (props & ZfVFieldProp::Flags()) ZmAssert_(info.flags);
  if (code != UDT && code != UDTVec) return true;
  ZmAssert_(info.udt);
  return info.udt->print == ZfFactory::Borrowed::print;
}

ZfVFieldType *ZfFactory::addType(
  int code, ZfVFieldProp::T props, ZfVFieldType::Info info)
{
  if (allocFn || unsigned(code) >= ZfFieldTC::N || !validType(code, props, info))
    return nullptr;
  return pushType({code, props, info});
}

ZfVSchemaEnum *ZfFactory::addEnum(ZfVSchemaEnum map)
{
  return allocFn || !map.map.valid() ? nullptr : storage->enums.push(ZuMv(map));
}

ZfVSchemaFlags *ZfFactory::addFlags(ZfVSchemaFlags map)
{
  return allocFn || !map.map.valid() ? nullptr : storage->flags.push(ZuMv(map));
}

ZfVFieldUDT *ZfFactory::addUDT(ZfFactory *schema)
{
  if (allocFn) return nullptr;
  ZmAssert_(schema && schema->allocFn);
  return storage->udts.push(ZmRef<Nested>{new Borrowed{schema}})->ptr_();
}

ZmRef<ZfFactory::NestedSchema> ZfFactory::newNested() const
{
  return new NestedSchema{allocFn_, freeFn_};
}

ZmLHashKVDerive(NestedSchemas,
  const ZfVSchema *, ZmRef<ZfFactory::NestedSchema>, ZmLHashLocal<>);

static ZfSchemaResult mkFactory(
  ZfFactory &factory, ZfVFieldSpan fields, ZuUnion<void, NestedSchemas> &schemas)
{
  namespace Prop = ZfVFieldProp;
  unsigned n = fields.length();
  factory.storage->types.size(n);
  factory.storage->fields.size(n);
  factory.offsets.size(n);
  for (unsigned i = 0; i < n; ++i) {
    auto src = fields[i];
    auto type = src->type;
    auto code = type->code;
    ZfVFieldType::Info info{.null = nullptr};
    if (code == ZfFieldTC::UDT || code == ZfFieldTC::UDTVec) {
      auto schema = type->info.udt ? type->info.udt->schema : nullptr;
      if (!schema) return ZeEXCEPT(Error, "ZfFactory", "missing nested schema");
      auto seen = schemas.ptr<NestedSchemas>();
      if (!seen) seen = new (schemas.new_<NestedSchemas>()) NestedSchemas{};
      if (auto found = seen->find(schema)) {
	auto &nested = found->p<1>();
	if (!nested->factory.allocFn)
	  return ZeEXCEPT(Error, "ZfFactory", "recursive nested schema");
	info.udt = factory.storage->udts.push(nested)->ptr_();
      } else {
	auto nested = factory.newNested();
	// An unfinished entry marks the current recursion path.
	seen->add(schema, nested);
	if (auto result = mkFactory(nested->factory, schema->fields, schemas); result.type())
	  return result;
	nested->factory.finish();
	info.udt = factory.storage->udts.push(ZuMv(nested))->ptr_();
      }
    } else if (type->props & Prop::Enum()) {
      info.enum_ = factory.addEnum(*type->info.enum_);
      if (!info.enum_) return ZeEXCEPT(Error, "ZfFactory", "duplicate enum entry");
    } else if (type->props & Prop::Flags()) {
      info.flags = factory.addFlags(*type->info.flags);
      if (!info.flags) return ZeEXCEPT(Error, "ZfFactory", "duplicate flags entry");
    }
    auto dst = factory.addType(code, type->props, info);
    auto field = factory.addField(dst, src->id, src->props);
    if (!field) return ZeEXCEPT(Error, "ZfFactory", "invalid or duplicate field");
    if (src->name != src->id) field->fieldName(src->name);
    field->keys = src->keys;
    field->group = src->group;
    field->descend = src->descend;
    field->ctor = src->ctor;
    field->ndp = src->ndp;
    field->save = src->save;
    field->boxed = src->boxed;
    if (auto result = field->seed(*src, i); result.type()) return result;
  }
  return {};
}

ZfSchemaResult ZfFactory::seed(ZfVFieldSpan fields)
{
  ZuUnion<void, NestedSchemas> schemas;
  return mkFactory(*this, fields, schemas);
}

ZfFactory::Field *ZfFactory::addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props)
{
  if (allocFn || !type || unsigned(type->code) >= ZfFieldTC::N)
    return nullptr;
  props |= type->props | ZfVFieldProp::Mutable();
  props &= ~ZfVFieldProp::Synthetic();
  if (!validType(type->code, props, type->info)) return nullptr;
  if (!storage->ids) storage->ids = new Storage::Index{};
  if (!id || storage->ids->find(id)) return nullptr;
  auto i = unsigned(storage->fields.length());
  auto field = storage->fields.push(Field{type, id, props});
  storage->ids->add(field->id, i);
  bind(field);
  return field;
}

void ZfFactory::bind(Field *field)
{
  auto type = field->type;
  size_t size = 0, alignment = 0;
  if (type->code == ZfFieldTC::UDT) {
    // The nested tuple size includes padding for its own aligned payload.
    size = type->info.udt->schema->size;
    alignment = alignof(ZfVTuple);
  }
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [field, &size, &alignment](auto I) {
    using Access = ZfTupleAccess<I, ZfVTuple>;
    field->get = Access::getFn();
    field->set = Access::setFn();
    field->writable = true;
    field->constant = Access::constantFn();
    if constexpr (I != ZfFieldTC::UDT) {
      using V = ZfFieldTC::VType<I>;
      size = sizeof(V);
      alignment = alignof(V);
    }
  });
  // During construction the schema size counts only the tuple payload.
  if (alignment > this->alignment) this->alignment = alignment;
  this->size = (this->size + alignment - 1) & ~(alignment - 1);
  offsets.push(this->size);
  this->size += size;
}

template <typename Init>
void *ZfFactory::construct(void *dst, Init &&init)
{
  if (dst) return ::new (dst) ZfVTuple{this, ZuFwd<Init>(init)};
  auto p = allocFn_(size);
  try {
    return ::new (p) ZfVTuple{this, ZuFwd<Init>(init)};
  } catch (...) {
    freeFn_(p, size);
    throw;
  }
}

void ZfFactory::finish()
{
  if (allocFn) return;
  publish();
  matcher = Storage::match;
  // A heap or inline header can precede a more strictly aligned payload.
  if (alignment < alignof(ZfVTuple)) alignment = alignof(ZfVTuple);
  size += sizeof(ZfVTuple) + alignment - alignof(ZfVTuple);
  allocFn = [](ZfVSchema *schema, void *dst) -> void * {
    return static_cast<ZfFactory *>(schema)->construct(dst, init);
  };
  freeFn = [](void *obj) {
    auto o = static_cast<ZfVTuple *>(obj);
    auto s = static_cast<ZfFactory *>(o->schema);
    auto size = s->size;
    o->~ZfVTuple();
    s->freeFn_(o, size);
  };
  dtorFn = [](void *obj) {
    static_cast<ZfVTuple *>(obj)->~ZfVTuple();
  };
  finalTuple = [](void *obj) {
    auto o = static_cast<ZfVTuple *>(obj);
    auto s = static_cast<ZfFactory *>(o->schema);
    s->finalFields(o, s->fields.length());
  };
  copyFn = transfer<const void>;
  moveFn = transfer<void>;
}

// Fields can also reference externally owned, compiled types.
ZfVFieldType *ZfFactory::pushType(Type type)
{
  auto &types = storage->types;
  auto base = reinterpret_cast<uintptr_t>(types.data());
  auto end = base + types.length() * sizeof(Type);
  auto result = types.push(type);
  auto next = reinterpret_cast<uintptr_t>(types.data());
  if (base && next != base)
    for (auto &field : storage->fields) {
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
      ::new (p) ZfVTuple{static_cast<ZfFactory *>(type->info.udt->schema), init};
    else
      ::new (p) ZfFieldTC::VType<I>{};
  });
}

void ZfFactory::finalField(void *p, const ZfVFieldType *type)
{
  ZuSwitch::dispatch<ZfFieldTC::N>(type->code, [p](auto I) {
    if constexpr (I == ZfFieldTC::UDT) {
      static_cast<ZfVTuple *>(p)->~ZfVTuple();
    } else {
      using V = ZfFieldTC::VType<I>;
      static_cast<V *>(p)->~V();
    }
  });
}

void ZfFactory::finalFields(ZfVTuple *o, unsigned n) const
{
  while (n) {
    --n;
    finalField(ptr(o, n), fields[n]->type);
  }
}

ZuPtr<ZfVTuple> ZfFactory::clone(const ZfVSchema *nested, const void *src_)
{
  auto src = static_cast<const ZfVTuple *>(src_);
  ZmAssert_(src && src->schema == nested);
  return src->copy();
}

static const void *ownerAt(const void *ptr, uint64_t i)
{
  return (*static_cast<const ZfFactory::Owners *>(ptr))[i].ptr_();
}

ZfStruct_::UDTVec ZfFactory::getVec(const void *o_, unsigned i, bool writable)
{
  auto o = static_cast<const ZfVTuple *>(o_);
  auto schema = static_cast<const ZfFactory *>(o->schema);
  auto &owners = *static_cast<const Owners *>(schema->ptr(o, i));
  if (!writable) return {owners, owners.length(), ownerAt};
  return {const_cast<Owners &>(owners), owners.length(), ownerAt,
    [](void *ptr, uint64_t i, const void *src, const void *context) -> uint64_t {
      auto &owners = *static_cast<Owners *>(ptr);
      auto n = owners.length();
      // Leave room for the owning array's capacity rounding and heap header.
      constexpr auto limit = (uint64_t(-1) >> 1) / sizeof(ZuPtr<ZfVTuple>);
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
	      ZuPtr<ZfVTuple> gap{static_cast<ZfVTuple *>(nested->alloc())};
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
  auto o = static_cast<ZfVTuple *>(o_);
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
  auto o = static_cast<ZfVTuple *>(o_);
  auto schema = static_cast<ZfFactory *>(o->schema);
  auto &owners = *static_cast<Owners *>(schema->ptr(o, field));
  auto n = owners.length();
  ZmAssert_(i <= n);
  if (i == n) {
    auto nested = schema->fields[field]->type->info.udt->schema;
    ZuPtr<ZfVTuple> value{static_cast<ZfVTuple *>(nested->alloc())};
    owners.push(ZuMv(value));
  }
  return owners[i].ptr_();
}

template <typename Src>
void ZfFactory::transferField(void *l, Src *r, const ZfVFieldType *type)
{
  constexpr bool Copy = ZuIsConst<Src>{};
  using Tuple = ZuIf<Copy, const ZfVTuple, ZfVTuple>;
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
  using Tuple = ZuIf<ZuIsConst<Src>{}, const ZfVTuple, ZfVTuple>;
  auto src = static_cast<Tuple *>(src_);
  auto schema = static_cast<ZfFactory *>(src->schema);
  ZmAssert_(schema == expected);
  ZmAssert_(dst != src);
  return schema->construct(dst,
    [schema, src, i = 0U](void *p, const ZfVFieldType *type) mutable {
      transferField(p, schema->ptr(src, i++), type);
    });
}

ZfVTuple &ZfVTuple::operator =(const ZfVTuple &src)
{
  auto s = schema;
  ZmAssert_(s == src.schema);
  if (this == &src) return *this;
  s->dtorFn(this);
  s->copy(this, &src);
  return *ZuLaunder(this);
}

ZfVTuple &ZfVTuple::operator =(ZfVTuple &&src)
{
  auto s = schema;
  ZmAssert_(s == src.schema);
  if (this == &src) return *this;
  s->dtorFn(this);
  s->move(this, &src);
  return *ZuLaunder(this);
}

ZuPtr<ZfVTuple> ZfVTuple::copy() const
{
  ZmAssert_(schema->copyFn);
  return ZuPtr<ZfVTuple>{static_cast<ZfVTuple *>(schema->copy(this))};
}

ZuPtr<ZfVTuple> ZfVTuple::move()
{
  ZmAssert_(schema->moveFn);
  return ZuPtr<ZfVTuple>{static_cast<ZfVTuple *>(schema->move(this))};
}

void ZfVTuple::assign(void *dst, const void *src)
{
  *static_cast<ZfVTuple *>(dst) = *static_cast<const ZfVTuple *>(src);
}

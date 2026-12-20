//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Writable tuples for typed and runtime schemas
// - ZfVTuple is a generic type-erased tuple with run-time varying size
//   - use `auto tuple = ZfLocal(schema)` to stack-allocate a value
//   - use `ZfLocalTupleCp(tuple)` and `ZfLocalTupleMv(tuple)` to stack-allocate
//     a value that is copied/moved from an existing tuple
//   - use `schema->alloc`, schema->move`, `schema->copy` for on-heap operations
// - ZfTuple<O, Facet> stores a writable value for each active field in the facet.
// - ZfFactory builds a tuple schema at runtime. Call finish() before alloc().
// - ZfMkFactory<O, Facet>() seeds an extensible factory from the typed tuple.

#ifndef ZfTuple_HH
#define ZfTuple_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <new>
#include <typeinfo>

#include <zof/ZuDerive.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuStruct.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuVStream.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtFmt.hh>

#include <zof/ZfStruct.hh>

// A tuple borrows its schema. Only heap tuples go to free().
struct ZfFactory;

struct ZfAPI ZfVTuple {
friend struct ZfFactory;
friend struct ZfTupleTest;
template <typename, typename> friend struct ZfTuple;

  ZfVSchema	*schema;

  ZfVTuple(const ZfVTuple &) = delete;
  ZfVTuple(ZfVTuple &&) = delete;
  // Assignment reconstructs the destination. A distinct source and its payload
  // must remain valid after destination destruction. Use the returned reference
  // to access a replaced typed tuple through its ZfVTuple base.
  ZfVTuple &operator =(const ZfVTuple &);
  ZfVTuple &operator =(ZfVTuple &&);

  // The schema supplies the storage for the complete tuple.
  ZuPtr<ZfVTuple> copy() const;
  ZuPtr<ZfVTuple> move();

  void operator delete(ZfVTuple *o, std::destroying_delete_t) noexcept {
    o->schema->free(o);
  }

  static const void *ptr(const ZfVTuple *, unsigned);
  static void assign(void *, const void *);

private:
  // Only the schema knows how to destroy the complete tuple in place.
  ~ZfVTuple() = default;
  explicit ZfVTuple(ZfVSchema *s) : schema{s} { }
  template <typename Init>
  ZfVTuple(ZfFactory *s, Init &&init);
};

// Use a stable tuple pointer expression, as ZfLocal also reads its schema.
#define ZfLocalTupleCp(t) ZfLocalCp((t)->schema, (t))
#define ZfLocalTupleMv(t) ZfLocalMv((t)->schema, (t))

namespace ZfFieldTC {
  template <> struct VType_<UDTVec, true> { using T = VArray<ZuPtr<ZfVTuple>>; };
}

template <unsigned Code, typename T_, typename Layout_>
struct ZfTupleField {
  using O = ZfVTuple;
  using T = T_;
  using Props = ZfProps<>;
  enum { ReadOnly = false };

  static T get(const void *o_, unsigned i) {
    auto o = static_cast<const ZfVTuple *>(o_);
    auto p = Layout_::ptr(o, i);
    if constexpr (Code == ZfFieldTC::UDT)
      return p;
    else {
      using Value = ZfFieldTC::VType<Code>;
      return *static_cast<const Value *>(p);
    }
  }
  static T getVec(const void *o_, unsigned i, bool writable) {
    auto o = static_cast<const ZfVTuple *>(o_);
    using Value = ZfFieldTC::VType<Code>;
    auto &value = *static_cast<const Value *>(Layout_::ptr(o, i));
    return ZfStruct_::vecView<T>(value, writable);
  }
  static void set(void *o_, unsigned i, T v) {
    auto o = static_cast<ZfVTuple *>(o_);
    auto p = const_cast<void *>(Layout_::ptr(o, i));
    if constexpr (Code == ZfFieldTC::UDT) {
      if (!v || p == v) return;
      if constexpr (ZuIsSame<Layout_, ZfVTuple>{})
	ZfVTuple::assign(p, v);
      else {
	using Value = Layout_::Type::T;
	*static_cast<Value *>(p) = *static_cast<const Value *>(v);
      }
    } else {
      using Value = ZfFieldTC::VType<Code>;
      auto &value = *static_cast<Value *>(p);
      if constexpr (ZfFieldTC::IsVec<Code>{}) {
	// The incoming view may itself refer to value.
	Value copy;
	copy.size(v.length());
	v.all([&copy](typename T::T elem) { copy.push(elem); });
	value = ZuMv(copy);
      } else {
	value = v;
      }
    }
  }
};

template <unsigned Code, typename Layout_> struct ZfTupleAccess;
#define ZfTuple_Access(code, type, fn) \
template <typename Layout_> \
struct ZfTupleAccess<ZfFieldTC::code, Layout_> { \
  using F = ZfTupleField<ZfFieldTC::code, type, Layout_>; \
  static ZfVFieldGet getFn() { \
    if constexpr (ZfFieldTC::IsVec<ZfFieldTC::code>{}) return {.get_ = {.fn = F::getVec}}; \
    else return {.get_ = {.fn = F::get}}; \
  } \
  static ZfVFieldSet setFn() { return {.set_ = {.fn = F::set}}; } \
  static ZfVFieldGet constantFn() { \
    if constexpr (ZfFieldTC::code == ZfFieldTC::UDT) \
      return {.get_ = {.udt = [](const void *, unsigned) -> const void * { return nullptr; }}}; \
    else if constexpr (ZfFieldTC::code == ZfFieldTC::UDTVec) { \
      return {.get_ = {.udtVec = [](const void *, unsigned, bool) { \
	return ZfStruct_::UDTVec{}; \
      }}}; \
    } else \
      return ZfField_##code<F>::constantFn(); \
  } \
};
ZfVField_Codes(ZfTuple_Access)
#undef ZfTuple_Access

// The typed tuple stores values in facet order. ZuTuple may reorder the
// physical storage, so address members through p<I>().
template <typename Fields> struct ZfTuple_;
template <typename Field, unsigned Code = Field::Code>
struct ZfTupleValue : public ZfFieldTC::VType_<Code> { };
template <typename Field>
struct ZfTupleValue<Field, ZfFieldTC::UDT> { using T = typename Field::Type::T; };
template <typename Field>
struct ZfTupleValue<Field, ZfFieldTC::UDTVec> {
  using T = ZfFieldTC::VArray<typename Field::Type::Elem>;
};
template <typename ...Fields>
struct ZfTuple_<ZuTypeList<Fields...>> {
  using T = ZuTuple<typename ZfTupleValue<Fields>::T...>;
};

template <typename O_, typename Facet = ZuDefaultFacet<O_>>
struct ZfTuple :
    public ZmHeap<ZfTuple<O_, Facet>>,
    public ZfVTuple,
    public ZfTuple_<ZuActiveFields<O_, Facet>>::T {
friend inline ZuStringT<"ZfTuple"> ZmHeapID(ZfTuple *);

  using Source = ZuActiveFields<O_, Facet>;
  using Values = ZfTuple_<Source>::T;
  using Values::operator =;
  using ZmHeap<ZfTuple>::operator delete;

  // Even computed source fields become writable values in the tuple.
  template <typename Prop>
  using KeepProp = ZuBool<!ZuIsSame<Prop, ZuFieldProp::Synthetic>{} &&
    !ZuIsSame<Prop, ZuFieldProp::Mutable>{}>;

  template <typename Field>
  struct Render {
    template <typename Base>
    struct Adapter : public Base {
      using O = ZfTuple;
      using T = ZuIf<Field::Code == ZfFieldTC::UDTVec,
	typename ZfTupleValue<Field>::T, typename Base::T>;
      using Props = ZuTypeGrep<KeepProp, typename Field::Props>::template Push<
	ZuFieldProp::Mutable>;
      enum { I = ZuTypeIndex<Field, Source>{}, ReadOnly = false };
      static decltype(auto) get(const O &o) { return o.template p<I>(); }
      static decltype(auto) get(O &o) { return o.template p<I>(); }
      template <typename V>
      static void set(O &o, V &&v) { o.template p<I>(ZuFwd<V>(v)); }
    };
    using Adapted = Field::template Adapt<Adapter>;
    struct T : public Adapted {
      using Access = ZfTupleAccess<Field::Code, T>;
      static const void *ptr(const ZfVTuple *o, unsigned) {
	return &T::get(*static_cast<const ZfTuple *>(o));
      }
      static ZfVFieldGet getFn() {
	if constexpr (Field::Code == ZfFieldTC::UDTVec) return Adapted::getFn();
	else return Access::getFn();
      }
      static ZfVFieldSet setFn() {
	if constexpr (Field::Code == ZfFieldTC::UDTVec) return Adapted::setFn();
	else return Access::setFn();
      }
    };
  };
  template <typename Field> using Map = Render<Field>::T;
  using Fields = ZuTypeMap<Map, Source>;
  using Schema = ZfSchema<ZfTuple, Facet>;
friend Fields ZuFields_(ZfTuple *, Facet *);
friend Facet ZuDefaultFacet_(ZfTuple *);
friend ZfTuple ZuStructured_(ZfTuple *);

  template <typename ...Args,
    ZuIfT<(sizeof...(Args) != 1) ||
      (!ZuIsSame<ZuDecay<Args>, ZfTuple>{} && ...), int> = 0,
    decltype(Values(ZuDeclVal<Args &&>()...), int()) = 0>
  ZfTuple(Args &&...args) :
    ZfVTuple{Schema::instance()}, Values(ZuFwd<Args>(args)...) { }

  ZfTuple(const ZfTuple &o) :
    ZfVTuple{Schema::instance()}, Values(static_cast<const Values &>(o)) { }
  ZfTuple(ZfTuple &&o) :
    ZfVTuple{Schema::instance()}, Values(ZuMv(static_cast<Values &>(o))) { }
  ZfTuple &operator =(const ZfTuple &o) {
    Values::operator =(static_cast<const Values &>(o));
    return *this;
  }
  ZfTuple &operator =(ZfTuple &&o) {
    Values::operator =(ZuMv(static_cast<Values &>(o)));
    return *this;
  }
};

// Registered metadata stays at a stable address. Consume type and field
// pointers immediately and publish views after finish().
struct ZfAPI ZfFactory : public ZfVSchema {
friend struct ZfVTuple;
friend struct ZfTupleTest;
template <unsigned, typename, typename> friend struct ZfTupleField;

  using Object = ZfVTuple;
  using Field = ZfSchemaData::Field;
  using Type = ZfSchemaData::Type;
  using AllocFn_ = void *(*)(size_t);
  using FreeFn_ = void (*)(const void *, size_t);
  using Heap = ZmVHeap<"ZfTuple">;
  using Owners = ZfFieldTC::VType<ZfFieldTC::UDTVec>;
  struct ZfAPI Borrowed : public ZmHeap<Borrowed>, public Nested {
friend inline ZuStringT<"ZfFactory.UDT"> ZmHeapID(Borrowed *);

    explicit Borrowed(ZfFactory *s) : Nested{descriptor(s)} { }
    static ZfVFieldUDT descriptor(ZfFactory *);
    static void print(const void *o, ZuVStream &out, const ZtVFmt &fmt);
  };
  struct NestedSchema;
  ZmRef<NestedSchema> newNested() const;
  ZuDerive(Offsets, (ZtArray<size_t, ZtArrayHeapID<"ZfSchema.Offsets">>));

  AllocFn_	allocFn_;
  FreeFn_	freeFn_;
  Offsets	offsets;

  template <typename VHeap = Heap>
  explicit ZfFactory(VHeap * = nullptr) :
    ZfFactory{VHeap::alloc, VHeap::free} { }
  ZfFactory(AllocFn_ alloc, FreeFn_ free) : ZfFactory{alloc, free, new ZfSchemaData{}} { }

  ZfFactory(ZfFactory &&) = default;
  ZfFactory &operator =(ZfFactory &&);

  [[nodiscard]] ZfSchemaResult assign(const ZfVSchema &) final;
  [[nodiscard]] ZfSchemaResult loadSchema(ZmRef<ZfSchemaData>) final;

  ZfVFieldType *addType(
    int code, ZfVFieldProp::T props = 0, ZfVFieldType::Info info = {.null = nullptr});
  ZfVSchemaEnum *addEnum(ZfVSchemaEnum map);
  ZfVSchemaFlags *addFlags(ZfVSchemaFlags map);
  // The finished nested schema must outlive this factory.
  ZfVFieldUDT *addUDT(ZfFactory *schema);

  Field *addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props = 0);

  void bind(Field *);
  void finish();

  const void *ptr(const ZfVTuple *o, unsigned i) const {
    auto base = (reinterpret_cast<uintptr_t>(o + 1) + alignment - 1) & ~(alignment - 1);
    return reinterpret_cast<const void *>(base + offsets[i]);
  }
  void *ptr(ZfVTuple *o, unsigned i) const {
    return const_cast<void *>(ptr(static_cast<const ZfVTuple *>(o), i));
  }

private:
  template <typename O, typename Facet> friend auto ZfMkFactory();
  ZfFactory(AllocFn_ alloc, FreeFn_ free, ZmRef<ZfSchemaData> owner) :
    allocFn_{alloc}, freeFn_{free}
  {
    data = ZuMv(owner);
  }
  ZfSchemaResult seed(ZfVFieldSpan);

  ZfVFieldType *pushType(Type type);

  static void init(void *p, const ZfVFieldType *type);
  static void finalField(void *p, const ZfVFieldType *type);
  void finalFields(ZfVTuple *o, unsigned n) const;
  template <typename Init>
  void *construct(void *dst, Init &&init);
  template <typename Src>
  static void transferField(void *dst, Src *src, const ZfVFieldType *type);
  template <typename Src>
  static void *transfer(const ZfVSchema *, void *dst, Src *src);

  static ZuPtr<ZfVTuple> clone(const ZfVSchema *nested, const void *src);
  static Owners copyVec(const ZfVSchema *, ZfStruct_::UDTVec);
  static void *vecFn(void *o, unsigned field, uint64_t i);
  static ZfStruct_::UDTVec getVec(const void *o, unsigned i, bool writable);
  static void setVec(void *o, unsigned i, ZfStruct_::UDTVec);
};

struct ZfFactory::NestedSchema :
    public ZmHeap<NestedSchema>, public Nested {
friend inline ZuStringT<"ZfFactory.NestedSchema"> ZmHeapID(NestedSchema *);

  ZfFactory	factory;

  NestedSchema(AllocFn_ alloc, FreeFn_ free, ZmRef<ZfSchemaData> owner = new ZfSchemaData{}) :
    Nested{Borrowed::descriptor(&factory)}, factory{alloc, free, ZuMv(owner)} { }
};

template <typename O, typename Facet = ZuFacet::Core>
[[nodiscard]] auto ZfMkFactory()
{
  using Result = ZuUnion<ZfFactory, ZeException>;
  ZfFactory factory;
  auto result = factory.seed(ZfVFields<ZfTuple<O, Facet>>());
  if (result.type()) return Result{ZuMv(result.template p<1>())};
  return Result{ZuMv(factory)};
}

template <>
struct ZfTupleField<ZfFieldTC::UDTVec, ZfStruct_::UDTVec, ZfVTuple> {
  static constexpr auto getVec = ZfFactory::getVec;
  static constexpr auto set = ZfFactory::setVec;
};

template <typename Init>
ZfVTuple::ZfVTuple(ZfFactory *s, Init &&init) : schema{s} {
  unsigned i = 0;
  try {
    for (; i < s->fields.length(); ++i) init(s->ptr(this, i), s->fields[i]->type);
  } catch (...) {
    s->finalFields(this, i);
    throw;
  }
}

inline const void *ZfVTuple::ptr(const ZfVTuple *o, unsigned i) {
  return static_cast<const ZfFactory *>(o->schema)->ptr(o, i);
}

#endif /* ZfTuple_HH */

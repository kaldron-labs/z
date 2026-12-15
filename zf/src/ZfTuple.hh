//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Writable tuples for typed and runtime schemas
//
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

#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtFmt.hh>
#include <zof/ZtString.hh>

#include <zof/ZfStruct.hh>
#include <zof/ZfFactoryData.hh>

// A tuple borrows its schema. Only heap tuples go to free().
struct ZfFactory;

struct ZfAPI ZfAnyTuple {
friend struct ZfFactory;
friend struct ZfTupleTest;
template <typename, typename> friend struct ZfTuple;

  ZfVSchema	*schema;

  ZfAnyTuple(const ZfAnyTuple &) = delete;
  ZfAnyTuple(ZfAnyTuple &&) = delete;
  // Assignment reconstructs the destination. A distinct source and its payload
  // must remain valid after destination destruction. Use the returned reference
  // to access a replaced typed tuple through its ZfAnyTuple base.
  ZfAnyTuple &operator =(const ZfAnyTuple &);
  ZfAnyTuple &operator =(ZfAnyTuple &&);
  ~ZfAnyTuple() { if (schema->finalTuple) schema->finalTuple(this); }

  // The schema supplies the storage for the complete tuple.
  ZuPtr<ZfAnyTuple> copy() const;
  ZuPtr<ZfAnyTuple> move();

  void operator delete(ZfAnyTuple *o, std::destroying_delete_t) noexcept {
    o->schema->free(o);
  }

  static const void *ptr(const ZfAnyTuple *, unsigned);
  static void assign(void *, const void *);

private:
  explicit ZfAnyTuple(ZfVSchema *s) : schema{s} { }
  template <typename Init>
  ZfAnyTuple(ZfFactory *s, Init &&init);
};

template <unsigned Code, typename T_, typename Layout_>
struct ZfTupleField {
  using O = ZfAnyTuple;
  using T = T_;
  using Props = ZfProps<>;
  enum { ReadOnly = false };

  static T get(const void *o_, unsigned i) {
    auto o = static_cast<const ZfAnyTuple *>(o_);
    auto p = Layout_::ptr(o, i);
    if constexpr (Code == ZfFieldTC::UDT)
      return p;
    else {
      using Value = ZfFieldTC::VType<Code>;
      return *static_cast<const Value *>(p);
    }
  }
  static T getVec(const void *o_, unsigned i, bool writable) {
    auto o = static_cast<const ZfAnyTuple *>(o_);
    using Value = ZfFieldTC::VType<Code>;
    auto &value = *static_cast<const Value *>(Layout_::ptr(o, i));
    return ZfStruct_::vecView<T>(value, writable);
  }
  static void set(void *o_, unsigned i, T v) {
    auto o = static_cast<ZfAnyTuple *>(o_);
    auto p = const_cast<void *>(Layout_::ptr(o, i));
    if constexpr (Code == ZfFieldTC::UDT) {
      if (!v || p == v) return;
      if constexpr (ZuIsSame<Layout_, ZfAnyTuple>{})
	ZfAnyTuple::assign(p, v);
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
    public ZfAnyTuple,
    public ZfTuple_<ZuActiveFields<O_, Facet>>::T,
    public ZmHeap<ZfTuple<O_, Facet>> {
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
      static const void *ptr(const ZfAnyTuple *o, unsigned) {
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
    ZfAnyTuple{Schema::instance()}, Values(ZuFwd<Args>(args)...) { }

  ZfTuple(const ZfTuple &o) :
    ZfAnyTuple{Schema::instance()}, Values(static_cast<const Values &>(o)) { }
  ZfTuple(ZfTuple &&o) :
    ZfAnyTuple{Schema::instance()}, Values(ZuMv(static_cast<Values &>(o))) { }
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
friend struct ZfAnyTuple;
friend struct ZfTupleTest;
template <unsigned, typename, typename> friend struct ZfTupleField;

  using Object = ZfAnyTuple;
  using AllocFn_ = void *(*)(size_t);
  using FreeFn_ = void (*)(const void *, size_t);
  using Heap = ZmVHeap<"ZfTuple">;
  using Owners = ZfFieldTC::VType<ZfFieldTC::UDTVec>;
  ZmListDerive(Enums, ZfFactoryEnum,
    ZmListNode<ZfFactoryEnum, ZmListHeapID<"ZfSchema.Enums">>);
  ZmListDerive(Flags, ZfFactoryFlags,
    ZmListNode<ZfFactoryFlags, ZmListHeapID<"ZfSchema.Flags">>);
  struct ZfAPI UDT : public ZfVFieldUDT {
    explicit UDT(ZfFactory *);

    static void print(const void *o, ZuVStream &out, const ZtVFmt &fmt);
  };
  ZuDerive(Types, (ZtArray<ZfVFieldType, ZtArrayHeapID<"ZfSchema.Types">>));
  ZuDerive(ID, (ZtString<ZtStringHeapID<"ZfSchema.ID">>));
  struct FieldFmt {
    ID		name;
    ID		flagsDelim;
    ZfVFieldFmt	fmt;
  };
  ZuDerive(Formats, (ZtArray<FieldFmt, ZtArrayHeapID<"ZfFactory.Formats">>));

  struct NestedSchema;
  struct Format : public UDT, public ZmObject, public ZmHeap<Format> {
friend inline ZuStringT<"ZfFactory.Format"> ZmHeapID(Format *);

    Formats	fields;

    using UDT::UDT;
  };
  // Manual registrations borrow a factory. Conversion and loading retain
  // a shared nested schema and its field formats.
  struct ZfAPI Nested {
    ZmRef<Format>	format;
    ZmRef<NestedSchema>	factory;

    Nested() = default;
    explicit Nested(ZfFactory *);
    Nested(AllocFn_, FreeFn_);
  };
  ZuDerive(UDTs, (ZtArray<Nested, ZtArrayHeapID<"ZfSchema.UDTs">>));
  ZmHashKVDerive(IDs, ZfFactory::ID, unsigned, ZmHashHeapID<"ZfSchema.IDs">);
  struct ZfAPI Field : public ZfVField {
    using ZfVField::ZfVField;
    ZuPtr<ZfVFieldConstant::Values> values;

    void constants(const ZfVField &, unsigned);
    void constants(const ZfFactoryField &);
  };
  ZuDerive(Fields, (ZtArray<Field, ZtArrayHeapID<"ZfSchema.Fields">>));
  ZuDerive(KeyFields, (ZtArray<ZfVFieldSpan, ZtArrayHeapID<"ZfSchema.KeyFields">>));
  ZuDerive(FieldPtrs, (ZtArray<const ZfVField *, ZtArrayHeapID<"ZfSchema.FieldPtrs">>));
  ZuDerive(Offsets, (ZtArray<size_t, ZtArrayHeapID<"ZfSchema.Offsets">>));

  AllocFn_	allocFn_;
  FreeFn_	freeFn_;
  Formats	formats;
  Enums		enums;
  Flags		flags;
  UDTs		udts;
  Types		types;
  ZuPtr<IDs>	ids{new IDs{ZmHashParams{16}}};
  Fields	fields_;
  KeyFields	keyFields_;
  FieldPtrs	fieldPtrs;
  Offsets	offsets;
  size_t	offset = 0;
  size_t	align = 1;

  template <typename VHeap = Heap>
  explicit ZfFactory(VHeap * = nullptr) :
    allocFn_{VHeap::alloc}, freeFn_{VHeap::free} { }
  ZfFactory(AllocFn_ alloc, FreeFn_ free) : allocFn_{alloc}, freeFn_{free} { }

  ZfFactory(ZfFactory &&) = default;
  ZfFactory &operator =(ZfFactory &&);

  ZfFactorySchemas schemas() const;
  void schemas(ZfFactorySchemas);

  static bool validProps(int, ZfVFieldProp::T);
  ZfVFieldType *addType(
    int code, ZfVFieldProp::T props = 0, ZfVFieldType::Info info = {.null = nullptr});
  ZfFactoryEnum *addEnum(ZfFactoryEnum map);
  ZfFactoryFlags *addFlags(ZfFactoryFlags map);
  // The finished nested schema must outlive this factory.
  ZfVFieldUDT *addUDT(ZfFactory *schema);

  Field *addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props = 0);

  void finish();

  const void *ptr(const ZfAnyTuple *o, unsigned i) const {
    auto base = (reinterpret_cast<uintptr_t>(o + 1) + align - 1) & ~(align - 1);
    return reinterpret_cast<const void *>(base + offsets[i]);
  }
  void *ptr(ZfAnyTuple *o, unsigned i) const {
    return const_cast<void *>(ptr(static_cast<const ZfAnyTuple *>(o), i));
  }

private:
  ZfVFieldType *pushType(ZfVFieldType type);

  static void init(void *p, const ZfVFieldType *type);
  static void finalField(void *p, const ZfVFieldType *type);
  void finalFields(ZfAnyTuple *o, unsigned n) const;
  template <typename Init>
  void *construct(void *dst, Init &&init);
  template <typename Src>
  static void transferField(void *dst, Src *src, const ZfVFieldType *type);
  template <typename Src>
  static void *transfer(const ZfVSchema *, void *dst, Src *src);

  static ZuPtr<ZfAnyTuple> clone(const ZfVSchema *nested, const void *src);
  static Owners copyVec(const ZfVSchema *, ZfStruct_::UDTVec);
  static void *vecFn(void *o, unsigned field, uint64_t i);
  static ZfStruct_::UDTVec getVec(const void *o, unsigned i, bool writable);
  static void setVec(void *o, unsigned i, ZfStruct_::UDTVec);
};

struct ZfFactory::NestedSchema : public ZfFactory, public ZmObject, public ZmHeap<NestedSchema> {
friend inline ZuStringT<"ZfFactory.NestedSchema"> ZmHeapID(NestedSchema *);

  using ZfFactory::ZfFactory;
};

ZfStruct(ZfAPI, (ZfFactory, JSON), ((schemas, Fn), (Mutable), UDTVec));

// Copy a complete schema in field order. The caller can extend it before finish().
ZfAPI ZfFactory ZfMkFactory(ZfVFieldSpan fields);

template <typename O, typename Facet = ZuFacet::Core>
ZfFactory ZfMkFactory()
{
  using Tuple = ZfTuple<O, Facet>;
  return ZfMkFactory(ZfVFields<Tuple>());
}

template <>
struct ZfTupleField<ZfFieldTC::UDTVec, ZfStruct_::UDTVec, ZfAnyTuple> {
  static constexpr auto getVec = ZfFactory::getVec;
  static constexpr auto set = ZfFactory::setVec;
};

template <typename Init>
ZfAnyTuple::ZfAnyTuple(ZfFactory *s, Init &&init) : schema{s} {
  unsigned i = 0;
  try {
    for (; i < s->fields.length(); ++i) init(s->ptr(this, i), s->fields[i]->type);
  } catch (...) {
    s->finalFields(this, i);
    throw;
  }
}

inline const void *ZfAnyTuple::ptr(const ZfAnyTuple *o, unsigned i) {
  return static_cast<const ZfFactory *>(o->schema)->ptr(o, i);
}

#endif /* ZfTuple_HH */

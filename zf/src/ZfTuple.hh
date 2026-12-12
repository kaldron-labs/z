//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Writable tuples for typed and runtime schemas
//
// - ZfTupleT<O, Facet> stores a writable value for each active field in the facet.
// - ZfTupleSchema builds a tuple schema at runtime. Call finish() before alloc().

#ifndef ZfTuple_HH
#define ZfTuple_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <typeinfo>

#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuStruct.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuVStream.hh>

#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtFmt.hh>
#include <zof/ZtString.hh>

#include <zof/ZfStruct.hh>

// A tuple borrows its schema. Only tuples returned by alloc() go to free().
struct ZfTuple {
  ZfSchema	*schema;
};

namespace ZfTuple_ {

struct ZfAPI Layout {
  static const void *ptr(const ZfTuple *, unsigned);
  static void assign(void *, const void *);
};

template <unsigned Code, typename View, typename Layout_>
struct TupleField {
  using O = ZfTuple;
  using T = View;
  using Props = ZfProps<>;
  enum { ReadOnly = false };

  static View get(const void *obj, unsigned i) {
    auto o = static_cast<const ZfTuple *>(obj);
    auto p = Layout_::ptr(o, i);
    if constexpr (Code == ZfFieldTC::UDT)
      return p;
    else {
      using Value = ZfFieldTC::VType<Code>;
      return *static_cast<const Value *>(p);
    }
  }
  static void set(void *obj, unsigned i, View v) {
    auto o = static_cast<ZfTuple *>(obj);
    auto p = const_cast<void *>(Layout_::ptr(o, i));
    if constexpr (Code == ZfFieldTC::UDT) {
      if (!v || p == v) return;
      if constexpr (ZuIsSame<Layout_, Layout>{})
	Layout::assign(p, v);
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
	v.all([&copy](typename View::T elem) { copy.push(elem); });
	value = ZuMv(copy);
      } else {
	value = v;
      }
    }
  }
};

// ZfVField_Codes uses unqualified vector view names.
using namespace ZfStruct_;

template <unsigned Code, typename Layout_> struct TupleAccess;
#define ZfTuple_Access(code, view, fn) \
template <typename Layout_> \
struct TupleAccess<ZfFieldTC::code, Layout_> { \
  using F = TupleField<ZfFieldTC::code, view, Layout_>; \
  static ZfVFieldGet getFn() { return {.get_ = {.fn = F::get}}; } \
  static ZfVFieldSet setFn() { return {.set_ = {.fn = F::set}}; } \
  static ZfVFieldGet constantFn() { \
    if constexpr (ZfFieldTC::code == ZfFieldTC::UDT) \
      return {.get_ = {.udt = [](const void *, unsigned) -> const void * { return nullptr; }}}; \
    else \
      return ZfField_##code<F>::constantFn(); \
  } \
};
ZfVField_Codes(ZfTuple_Access)
#undef ZfTuple_Access

} // ZfTuple_

// The typed tuple stores values in facet order. ZuTuple may reorder the
// physical storage, so address members through p<I>().
template <typename Fields> struct ZfTuple_T;
template <typename ...Fields>
struct ZfTuple_T<ZuTypeList<Fields...>> {
  template <typename Field>
  using VType = ZuIf<Field::Type::Code == ZfFieldTC::UDT,
    typename Field::Type, ZfFieldTC::VType_<Field::Type::Code>>::T;
  using T = ZuTuple<VType<Fields>...>;
};

template <typename O_, typename Facet = ZuFacet::Core>
struct ZfTupleT :
    public ZfTuple,
    public ZfTuple_T<ZuActiveFields<O_, Facet>>::T,
    public ZmHeap<ZfTupleT<O_, Facet>> {
friend inline ZuStringT<"ZfTuple"> ZmHeapID(ZfTupleT *);

  using Source = ZuActiveFields<O_, Facet>;
  using Values = ZfTuple_T<Source>::T;
  using Values::operator =;

  // Even computed source fields become writable values in the tuple.
  template <typename Prop>
  using KeepProp = ZuBool<!ZuIsSame<Prop, ZuFieldProp::Synthetic>{} &&
    !ZuIsSame<Prop, ZuFieldProp::Mutable>{}>;

  template <typename Field>
  struct Render {
    template <typename Base>
    struct Adapter : public Base {
      using O = ZfTupleT;
      using Props = ZuTypeGrep<KeepProp, typename Field::Props>::template Push<
	ZuFieldProp::Mutable>;
      enum { I = ZuTypeIndex<Field, Source>{}, ReadOnly = false };
      static decltype(auto) get(const O &o) { return o.template p<I>(); }
      static decltype(auto) get(O &o) { return o.template p<I>(); }
      template <typename V>
      static void set(O &o, V &&v) { o.template p<I>(ZuFwd<V>(v)); }
    };
    struct T : public Field::template Adapt<Adapter> {
      using Access = ZfTuple_::TupleAccess<Field::Code, T>;
      static const void *ptr(const ZfTuple *o, unsigned) {
	return &T::get(*static_cast<const ZfTupleT *>(o));
      }
      static ZfVFieldGet getFn() { return Access::getFn(); }
      static ZfVFieldSet setFn() { return Access::setFn(); }
    };
  };
  template <typename Field> using Map = Render<Field>::T;
  using Fields = ZuTypeMap<Map, Source>;
  friend Fields ZuFields_(ZfTupleT *, ZuFacet::Core *);
  friend ZfTupleT ZuStructured_(ZfTupleT *);

  template <typename ...Args,
    ZuIfT<(sizeof...(Args) != 1) ||
      (!ZuIsSame<ZuDecay<Args>, ZfTupleT>{} && ...), int> = 0,
    decltype(Values(ZuDeclVal<Args &&>()...), int()) = 0>
  ZfTupleT(Args &&...args) :
    ZfTuple{ZfSchemaT<ZfTupleT>::instance()}, Values(ZuFwd<Args>(args)...) { }
};

// Each add invalidates previously returned pointers. Only publish views
// after finish(), then keep the schema alive until the last tuple is freed.
struct ZfAPI ZfTupleSchema : public ZfSchema {
  using AllocFn_ = void *(*)(size_t);
  using FreeFn_ = void (*)(const void *, size_t);
  using Heap = ZmVHeap<"ZfTuple">;
  ZmListDerive(Enums, ZfVFieldEnum,
    ZmListNode<ZfVFieldEnum, ZmListHeapID<"ZfSchema.Enums">>);
  ZmListDerive(Flags, ZfVFieldFlags,
    ZmListNode<ZfVFieldFlags, ZmListHeapID<"ZfSchema.Flags">>);
  struct ZfAPI UDT : public ZfVFieldUDT {
    ZfTupleSchema	*schema;

    explicit UDT(ZfTupleSchema *s) :
      ZfVFieldUDT{"ZfTuple", &typeid(ZfTuple), UDT::print, nullptr}, schema{s} { }

    static void print(const void *o, ZuVStream &out, const ZtVFmt &fmt);
  };
  ZmListDerive(UDTs, UDT, ZmListNode<UDT, ZmListHeapID<"ZfSchema.UDTs">>);
  ZuDerive(Types, (ZtArray<ZfVFieldType, ZtArrayHeapID<"ZfSchema.Types">>));
  ZuDerive(ID, (ZtString<ZtStringHeapID<"ZfSchema.ID">>));
  ZmHashKVDerive(IDs, ZfTupleSchema::ID, unsigned, ZmHashHeapID<"ZfSchema.IDs">);
  ZuDerive(Fields, (ZtArray<ZfVField, ZtArrayHeapID<"ZfSchema.Fields">>));
  ZuDerive(Ptrs, (ZtArray<const ZfVField *, ZtArrayHeapID<"ZfSchema.Ptrs">>));
  ZuDerive(KeyFields, (ZtArray<ZfVFieldArray, ZtArrayHeapID<"ZfSchema.KeyFields">>));
  ZuDerive(Offsets, (ZtArray<size_t, ZtArrayHeapID<"ZfSchema.Offsets">>));

  AllocFn_	allocFn_;
  FreeFn_	freeFn_;
  Enums		enums;
  Flags		flags;
  UDTs		udts;
  Types		types;
  IDs		ids{ZmHashParams{16}};
  Fields	fields_;
  Ptrs		ptrs;
  KeyFields	keyFields_;
  Offsets	offsets;
  size_t	offset = 0;
  size_t	align = 1;

  template <typename VHeap = Heap>
  explicit ZfTupleSchema(VHeap * = nullptr) :
    allocFn_{VHeap::alloc}, freeFn_{VHeap::free} { }

  ZfVFieldType *addType(int code, ZfVFieldProp::T props = 0);
  ZfVFieldType *addEnum(int code, ZfVFieldEnum map, ZfVFieldProp::T props = 0);
  ZfVFieldType *addFlags(int code, ZfVFieldFlags map, ZfVFieldProp::T props = 0);
  // The caller must finish the child schema first and keep it alive for
  // the lifetime of this schema. Child tuples live inline in the parent.
  ZfVFieldType *addUDT(ZfTupleSchema *schema, ZfVFieldProp::T props = 0);

  ZfVField *addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props = 0);

  void finish();

  const void *ptr(const ZfTuple *o, unsigned i) const {
    auto base = (reinterpret_cast<uintptr_t>(o + 1) + align - 1) & ~(align - 1);
    return reinterpret_cast<const void *>(base + offsets[i]);
  }
  void *ptr(ZfTuple *o, unsigned i) const {
    return const_cast<void *>(ptr(static_cast<const ZfTuple *>(o), i));
  }

private:
  ZfVFieldType *pushType(ZfVFieldType type);

  void finishFields();

  ZfTuple *construct(void *p);
  static void init(void *p, const ZfVFieldType *type);
  static void final(void *p, const ZfVFieldType *type);
  void destroy(ZfTuple *o, unsigned n) const;
};

inline const void *ZfTuple_::Layout::ptr(const ZfTuple *o, unsigned i) {
  return static_cast<const ZfTupleSchema *>(o->schema)->ptr(o, i);
}

#endif /* ZfTuple_HH */

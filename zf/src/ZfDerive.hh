//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Bind reflected base fields to a derived object.

#ifndef ZfDerive_HH
#define ZfDerive_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <zof/ZuPP.hh>
#include <zof/ZuStruct.hh>
#include <zof/ZuTL.hh>

#include <zof/ZfStruct.hh>

namespace ZfDerive_ {
  // An exact Core registration wins over this template. Inherited
  // registrations lose because they require a pointer conversion.
  template <typename B>
  void ZfFieldMatcher_(B *, ZuFacet::Core *) = delete;

  template <typename B, typename = void>
  struct Registered : public ZuFalse { };
  template <typename B>
  struct Registered<B, decltype(ZfFieldMatcher_(
    ZuDeclVal<B *>(), ZuDeclVal<ZuFacet::Core *>()), void())> :
    public ZuTrue { };
}

template <typename D, typename B>
struct ZfDeriveBase_ {
  static_assert(!ZuIsSame<D, B>{} && ZuIsConvertible<D *, B *>{});
  static_assert(ZfDerive_::Registered<B>{});

  template <typename Base, bool = ZuFieldActive<Base>{}>
  struct Adapter_ : public Base {
    using O = D;
    using Orig = Base;

    static decltype(auto) get(const O &o) {
      return Orig::get(static_cast<const B &>(o));
    }
    static decltype(auto) get(O &o) {
      return Orig::get(static_cast<B &>(o));
    }
    static decltype(auto) get(O &&o) {
      return Orig::get(static_cast<B &&>(o));
    }
    template <typename V>
    static void set(O &o, V &&v) {
      Orig::set(static_cast<B &>(o), ZuFwd<V>(v));
    }
  };

  template <typename Base>
  struct Adapter_<Base, false> : public Base {
    using O = D;
    using Orig = Base;
  };
  template <typename Base> using Adapter = Adapter_<Base>;

  template <typename ...Field>
  using Map = ZuTypeList<typename Field::template Adapt<Adapter>...>;
  using Fields = ZuTypeApply<Map, ZuFields<B, ZuFacet::Core>>;
};

// Direct bases reject repeated registrations even for empty field lists.
template <typename D, typename Bases, typename Local>
struct ZfDeriveFields_;
template <typename D, typename ...B, typename Local>
struct ZfDeriveFields_<D, ZuTypeList<B...>, Local> : public ZfDeriveBase_<D, B>... {
  static_assert(sizeof...(B));
  using T = ZfUniqueFields<ZuTypeConcat<typename ZfDeriveBase_<D, B>::Fields..., Local>>;
};

// Exact object matches hide base registrations for unregistered facets.
#define ZfDerive_(API, O, Facets, Bases, ...) \
  __VA_OPT__(ZuPP_MapArg(ZfField_Decl, O, __VA_ARGS__)) \
  using ZfFields_##O = ZfDeriveFields_< \
    O, ZuTypeList<ZuPP_Strip(Bases)>, ZfStruct_Local(O, __VA_ARGS__)>::T; \
  ZuTypeList<> ZuFields_(O *, auto *); \
  ZuFalse ZfFieldMatcher_(O *, auto *); \
  ZfStruct_Register(API, O, Facets)

// ZfDerive(API, (Object, Facets...), (Bases...), LocalFields...)
#define ZfDerive(API, O_Facets, Bases, ...) \
  ZuPP_Eval(ZuPP_Defer(ZfDerive_)( \
    API, \
    ZuPP_Eval_(ZuStruct_Object(O_Facets)), \
    ZuPP_Eval_(ZuStruct_Facets(O_Facets)), \
    Bases __VA_OPT__(, __VA_ARGS__)))

#endif

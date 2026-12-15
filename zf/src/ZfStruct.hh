//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// metadata macro DSL for native structure reflection
//
// - ZfStruct extends ZuStruct compile-time reflection with field type codes,
//   defaults, bounds, printing and scanning
// - ZfField and ZfFieldType describe a field and its type at compile time
// - ZfVField and ZfVFieldType provide type-erased descriptors for runtime reflection
//
// ZfVSchema describes an object's fields, keys, lookup and lifetime operations.
// - ZfSchema<O, Facet>::instance() derives the schema from compile-time metadata.
//   Its alloc() default-constructs O and its setters respect read-only accessors.
//
// usage: ZfStruct(API, (Type[, Facets...]), Fields...)
//
// the parentheses around Type are optional if no facets are specified
//
// each field has compile-time properties, an extensible typelist of types
// that are injected into the ZuFieldProp namespace
//
// a Field is of the form:
// (Accessor, Props, Type)
//
// a simple Accessor is a bare field ID; compound accessors are parenthesized
// Props is a parenthesized property list, or empty; its position is required
//
// Example: ((id, Rd), (Keys<0>, Ctor<0>, Deflt<"default">), String)
// Meaning: Read-only string field named "id" with a default
//   value of "default" that is also the containing object's zeroth
//   constructor parameter
//
// ZfField Type  C/C++ Type
// ------------  ----------
// CString       char *
// String        <String>
// Bytes         <uint8_t[]>
// Bool          <Integral>
// Int<Size>     <Integral>
// UInt<Size>    <Integral>
// Float         <FloatingPoint>
// Fixed         ZuFixed
// Decimal       ZuDecimal
// Time          ZuTime
// DateTime      ZuDateTime
// UDT           <UDT>
//
// Range<Minimum, Maximum> is a field property specifying inclusive bounds
// for Int, UInt, Float, Fixed and Decimal fields
//
// *Vec          ZuSpan<T>
// CStringVec
// StringVec
// BytesVec
// Int<Size>Vec
// UInt<Size>Vec
// FloatVec
// FixedVec
// DecimalVec
// TimeVec
// DateTimeVec
//
// Runtime reflection uses type codes and function pointers for field access.
// A store adapter can use the same descriptors for different C++ object types
// without virtual field objects or RTTI dispatch. UDT metadata retains type_info.

// ZuField<O> is extended to provide:
//   Type	- ZfFieldType<...>
//   deflt()	- canonical default value
//   minimum()	- minimum value (for scalars)
//   maximum()	- maximum value ('')
//
// ZfField(O, ID) is the derived type inheriting from ZuField(O, ID)
//
// ZfFieldType is keyed on <Code, T, Props>, provides:
//   Code	- type code (ZfFieldTC)
//   T		- underlying type
//   Map	- map (if either Enum or Flags)
//   Props	- properties type list
//   Print	- Print<Fmt>{const T &} - compile-time formatted printing
//   vtype()	- ZfVFieldType * instance
//
// ZfVFieldType provides:
//   code	- ZfFieldTC
//   props	- ZfVFieldProp properties bitfield
//   info	- enum / flags / UDT metadata
//
// ZfVField{ZfField{}} instantiates ZfVField from ZfField
//
// ZfVField provides:
//   type	- ZfVFieldType * instance
//   id		- ZfField::id()
//   name	- serialized field name for this facet, defaults to id
//   fmt	- shared scalar or vector element formatting metadata
//   props	- ZfVFieldProp properties bitfield
//   keys	- ZfField::keys()
//   get	- ZfVFieldGet
//   set	- ZfVFieldSet
//   constant	- ZfVFieldConstant::Get for constants (default, minimum, maximum)
//   cget	- cast ZfVFieldConstant to const void * for ZfVFieldGet
//
// ZfVFieldGet provides:
//   get<Code>(const void *o, unsigned i)
//   print<Code>(auto &s, const void *o, unsigned i, const ZfVField *, const ZtVFmt &)
//
// ZfVFieldSet provides:
//   set<Code>(void *o, unsigned i, auto &&v)
//   scan<Code>(void *o, unsigned i, ZuCSpan s, const ZfVField *, const ZtVFmt &)
//
// ZfVFields<O>() returns the ZfVFieldSpan for O
// ZfVKeyFields<O>() returns the ZfVKeyFieldSpan for O
// ZfVKeyFields<O>()[KeyID] == ZfVFields<ZuStructKeyT<O, KeyID>>()

#ifndef ZfStruct_HH
#define ZfStruct_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <limits.h>
#include <stddef.h>
#include <string.h>

#include <new>
#include <typeinfo>

#include <zof/ZuCmp.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuInt.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuFixed.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuDateTime.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuBox.hh>
#include <zof/Zu_aton.hh>
#include <zof/ZuBase64.hh>
#include <zof/ZuStruct.hh>
#include <zof/ZuVArray.hh>
#include <zof/ZuID.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZuVStream.hh>
#include <zof/ZuMatcher.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmLHash.hh>
#include <zof/ZmList.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRBTree.hh>
#include <zof/ZmRef.hh>
#include <zof/ZmFn.hh>
#include <zof/ZmScratch.hh>
#include <zof/ZmStackAvail.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmSpecific.hh>
#include <zof/ZmHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtQuote.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtBytesFmt.hh>
#include <zof/ZtString.hh>
#include <zof/ZtRegex.hh>
#include <zof/ZtScanBool.hh>
#include <zof/ZtFmt.hh>

#include <zof/ZePlatform.hh>

// Optional, adapter-independent type defaults selected through ADL.
template <typename ...Props> using ZfProps = ZuTypeList<Props...>;
ZfProps<> ZfStruct_Props(...);

template <typename T>
using ZfTypeProps = decltype(ZfStruct_Props(ZuDeclVal<T *>()));

// T is the adapter's mapped type. Put use-site settings last for family lookup.
template <typename T, typename Props = ZfProps<>>
using ZfValueProps = ZuTypeConcat<ZfTypeProps<T>, Props>;

template <
  typename Fmt, typename T, typename Facet, typename Props,
  typename = void>
struct ZfValueHandler_ {
  using H = Fmt::template Handler<T, Facet>;
};
template <typename Fmt, typename T, typename Facet, typename Props>
struct ZfValueHandler_<Fmt, T, Facet, Props,
  decltype(ZuDeclVal<typename Fmt::template Handler<T, Facet, Props>>(), void())> {
  using H = Fmt::template Handler<T, Facet, Props>;
};
template <typename Fmt, typename T, typename Facet, typename Props>
using ZfValueHandler = ZfValueHandler_<Fmt, T, Facet, Props>::H;

namespace ZfFieldTC {

ZtEnum(ZfAPI, ZfFieldTC, int8_t,
  CString,	// C UTF-8 string (raw pointer), heap-allocated
  String,	// C++ contiguous UTF-8 string
  Bytes,	// byte array
  Bool,		// an integral type, interpreted as bool
  Int8,		// 8bit integer
  UInt8,	// 8bit unsigned integer
  Int16,	// 16bit integer
  UInt16,	// 16bit unsigned integer
  Int32,	// 32bit integer
  UInt32,	// 32bit unsigned integer
  Int64,	// 64bit integer
  UInt64,	// 64bit unsigned integer
  Int128,	// 128bit integer
  UInt128,	// 128bit unsigned integer
  Float,	// floating point type
  Fixed,	// ZuFixed
  Decimal,	// ZuDecimal
  Time,		// ZuTime
  DateTime,	// ZuDateTime - Julian date, seconds, nanoseconds
  UDT,		// generic udt type

  // XVec - vectors of X

  CStringVec,
  StringVec,
  BytesVec,
  Int8Vec,
  UInt8Vec,
  Int16Vec,
  UInt16Vec,
  Int32Vec,
  UInt32Vec,
  Int64Vec,
  UInt64Vec,
  Int128Vec,
  UInt128Vec,
  FloatVec,
  FixedVec,
  DecimalVec,
  TimeVec,
  DateTimeVec,
  UDTVec);

// canonical borrowed view type for each non-vector code
template <unsigned> struct Type_;
template <> struct Type_<CString> { using T = const char *; };
template <> struct Type_<String> { using T = ZuCSpan; };
template <> struct Type_<Bytes> { using T = ZuBSpan; };
template <> struct Type_<Bool> { using T = bool; };
template <> struct Type_<Int8> { using T = int8_t; };
template <> struct Type_<Int16> { using T = int16_t; };
template <> struct Type_<Int32> { using T = int32_t; };
template <> struct Type_<Int64> { using T = int64_t; };
template <> struct Type_<Int128> { using T = int128_t; };
template <> struct Type_<UInt8> { using T = uint8_t; };
template <> struct Type_<UInt16> { using T = uint16_t; };
template <> struct Type_<UInt32> { using T = uint32_t; };
template <> struct Type_<UInt64> { using T = uint64_t; };
template <> struct Type_<UInt128> { using T = uint128_t; };
template <> struct Type_<Float> { using T = double; };
template <> struct Type_<Fixed> { using T = ZuFixed; };
template <> struct Type_<Decimal> { using T = ZuDecimal; };
template <> struct Type_<Time> { using T = ZuTime; };
template <> struct Type_<DateTime> { using T = ZuDateTime; };
template <unsigned I> using Type = Type_<I>::T;

// map vector to element code
template <unsigned> struct Elem;
template <> struct Elem<CStringVec> : public ZuUnsigned<CString> { };
template <> struct Elem<StringVec> : public ZuUnsigned<String> { };
template <> struct Elem<BytesVec> : public ZuUnsigned<Bytes> { };
template <> struct Elem<Int8Vec> : public ZuUnsigned<Int8> { };
template <> struct Elem<UInt8Vec> : public ZuUnsigned<UInt8> { };
template <> struct Elem<Int16Vec> : public ZuUnsigned<Int16> { };
template <> struct Elem<UInt16Vec> : public ZuUnsigned<UInt16> { };
template <> struct Elem<Int32Vec> : public ZuUnsigned<Int32> { };
template <> struct Elem<UInt32Vec> : public ZuUnsigned<UInt32> { };
template <> struct Elem<Int64Vec> : public ZuUnsigned<Int64> { };
template <> struct Elem<UInt64Vec> : public ZuUnsigned<UInt64> { };
template <> struct Elem<Int128Vec> : public ZuUnsigned<Int128> { };
template <> struct Elem<UInt128Vec> : public ZuUnsigned<UInt128> { };
template <> struct Elem<FloatVec> : public ZuUnsigned<Float> { };
template <> struct Elem<FixedVec> : public ZuUnsigned<Fixed> { };
template <> struct Elem<DecimalVec> : public ZuUnsigned<Decimal> { };
template <> struct Elem<TimeVec> : public ZuUnsigned<Time> { };
template <> struct Elem<DateTimeVec> : public ZuUnsigned<DateTime> { };
template <> struct Elem<UDTVec> : public ZuUnsigned<UDT> { };

// Decoders need the concrete record or boxed integer type from the destination.
template <unsigned Code, typename Array,
  typename Actual = ZuDecay<decltype(ZuDeclVal<const Array &>()[0])>>
using LoadElem = ZuIf<Code == UDT ||
  (Code >= Int8 && Code <= UInt128 && bool(ZuIsBoxed<Actual>{})),
  ZuStrip_<Actual>, Type_<Code>>::T;

// test if type code is vector
template <unsigned, typename = void> struct IsVec : public ZuFalse { };
template <unsigned TC>
struct IsVec<TC, decltype(Elem<TC>{}, void())> : public ZuTrue { };

// Owned values reuse scalar types and map vectors through their element code.

ZuDerive(VString, (ZtString<ZtStringHeapID<"ZfStruct.VString">>));
template <typename T>
ZuDerive(VArray, (ZtArray<T, ZtArrayHeapID<"ZfStruct.VArray">>));

template <unsigned I, bool = IsVec<I>{}> struct VType_ : public Type_<I> { };
template <> struct VType_<CString> { using T = VString; };
template <> struct VType_<String> { using T = VArray<char>; };
template <> struct VType_<Bytes> { using T = VArray<uint8_t>; };
template <unsigned I> struct VType_<I, true> {
  using T = VArray<typename VType_<Elem<I>{}>::T>;
};
template <unsigned I> using VType = VType_<I>::T;

// A UDT has no storage layout determined by its type code alone.
// A UDT vector stores its elements out of line, so only the array header matters.
inline unsigned alignof_(unsigned i) {
  return ZuSwitch::dispatch<N>(i, [](auto I) -> unsigned {
    if constexpr (I == UDT)
      return 0;
    else if constexpr (I == UDTVec)
      return alignof(VArray<void *>);
    else
      return alignof(VType<I>);
  });
}
inline unsigned sizeof_(unsigned i) {
  return ZuSwitch::dispatch<N>(i, [](auto I) -> unsigned {
    if constexpr (I == UDT)
      return 0;
    else if constexpr (I == UDTVec)
      return sizeof(VArray<void *>);
    else
      return sizeof(VType<I>);
  });
}

}

namespace ZfFieldFmt {

// bytes format
using namespace ZtBytesFmt;

// number format
template <bool String_, typename Fmt_ = ZtFmt::Default>
struct NumberFmt {
  static constexpr bool String = String_;	// "1.234" instead of 1.234
  using Fmt = Fmt_;				// ZuFmt
};

// date/time format
enum { ISO = 0, FIX, CSV, Unix };
enum { Sec = 0, MSec, USec, NSec };
template <unsigned Fmt_, unsigned Unit_, int NDP_>
struct TimeFmt {
  static constexpr unsigned Fmt = Fmt_;	  // ISO | FIX | CSV | Unix
  static constexpr unsigned Unit = Unit_; // Sec | MSec | USec | NSec (Unix)
  static constexpr int NDP = NDP_;        // decimal places (FIX, Unix)
};

} // ZfFieldFmt

// extended compile-time field property list (see ZuFieldProp)
namespace ZuFieldProp {
  template <ZuString> struct Name { };
  template <uint8_t I> struct BytesFmt { };
  template <typename Fmt> struct NumberFmt { using T = Fmt; };
  template <typename Fmt> struct TimeFmt { using T = Fmt; };
  template <bool> struct Optional { };

  using Opt = Optional<true>;

  // GetName<Field> - ZuStringT
  // - gets the serialized name for the field
  // - the Field is passed because the value defaults to Field::id()
  template <
    typename Field,
    bool = HasValue<typename Field::Props, Name>{}>
  struct GetName_ {
    using T = ZuStringT<Field::id()>;
  };
  template <typename Field>
  struct GetName_<Field, true> {
    using T = GetValue<typename Field::Props, Name>;
  };
  template <typename Field>
  using GetName = GetName_<Field>::T;

  // Serialized field names for compile-time matching.
  template <typename> struct GetNames_;
  template <typename ...Field>
  struct GetNames_<ZuTypeList<Field...>> {
    using T = ZuTypeList<GetName<Field>...>;
  };
  template <typename O>
  struct GetNames_ : public GetNames_<ZuActiveFields<O>> { };
  template <typename U>
  using GetNames = GetNames_<U>::T;

  // GetBytesFmt - ZuConstant<uint8_t>
  template <typename Props, bool = HasValue<Props, BytesFmt>{}>
  struct GetBytesFmt_ {
    using T = ZuConstant<uint8_t, ZfFieldFmt::Base64>; // default
  };
  template <typename Props>
  struct GetBytesFmt_<Props, true> {
    using T = GetValue<Props, BytesFmt>;
  };
  template <typename Props>
  using GetBytesFmt = GetBytesFmt_<Props>::T;

  // GetNumberFmt - ZuFmt
  template <typename Props, bool = HasType<Props, NumberFmt>{}>
  struct GetNumberFmt_ {
    using T = ZfFieldFmt::NumberFmt<false, ZtFmt::Default>; // default
  };
  template <typename Props>
  struct GetNumberFmt_<Props, true> {
    using T = GetType<Props, NumberFmt>;
  };
  template <typename Props>
  using GetNumberFmt = GetNumberFmt_<Props>::T;

  // GetTimeFmt - ZfFieldFmt::TimeFmt::{Fmt,Unit,NDP}
  template <typename Props, bool = HasType<Props, TimeFmt>{}>
  struct GetTimeFmt_ { using T = ZfFieldFmt::TimeFmt<ZfFieldFmt::ISO, 0, 3>; };
  template <typename Props>
  struct GetTimeFmt_<Props, true> { using T = GetType<Props, TimeFmt>; };
  template <typename Props>
  using GetTimeFmt = GetTimeFmt_<Props>::T;

  // GetOptional
  template <
    typename Props,
    bool = HasValue<Props, Optional>{}>
  struct GetOptional_ {
    using T = ZuFalse; // default
  };
  template <typename Props>
  struct GetOptional_<Props, true> {
    using T = GetValue<Props, Optional>;
  };
  template <typename Props>
  using GetOptional = GetOptional_<Props>::T;

  // group key IDs
  template <unsigned ...KeyIDs> struct Group { };
  // descending key IDs
  template <unsigned ...KeyIDs> struct Descend { };

  struct Synthetic { };		// synthetic (implies read-only)
  struct Mutable { };		// include in updates (implies not read-only)
  struct Reset { };		// reset on update if missing (implies not required)
  struct Hidden { };		// do not print
  struct Hex { };		// print hex value
  struct Required { };		// required - do not default
  struct Series { };		// data series column
  struct Index { };		// - index (e.g. time, nonce, offset, seq#)
  struct Delta { };		// - first derivative
  struct Delta2 { };		// - second derivative

  template <typename Map> struct Enum { using T = Map; };	// enum
  template <typename Map> struct Flags { using T = Map; };	// flags

  template <auto Def> struct Deflt {
    static constexpr auto value = Def;
    static constexpr const auto &deflt() { return value; }
  };

  template <auto Min, auto Max> struct Range {
    static constexpr decltype(auto) minimum() { return (Min); }
    static constexpr decltype(auto) maximum() { return (Max); }
  };

  template <int8_t> struct NDP { }; // NDP for printing float/fixed/decimal

  // get group key IDs
  template <typename Props>
  using GetGroup = GetSeq<Props, Group>;
  // get descending key IDs
  template <typename Props>
  using GetDescend = GetSeq<Props, Descend>;

  // IsGroup<Props, KeyID> - is this field in the group part of key KeyID?
  template <typename Props, unsigned KeyID>
  struct IsGroup_ :
    public ZuTypeIn<ZuUnsigned<KeyID>, ZuSeqTL<GetGroup<Props>>> { };
  template <typename Props, unsigned KeyID>
  struct IsGroup :
    public ZuBool<
      bool(Key<Props, KeyID>{}) &&
      bool(IsGroup_<Props, KeyID>{})> { };

  // shorthand for accessing Enum / Flags maps
  template <typename Props> using HasEnum = HasType<Props, Enum>;
  template <typename Props> using GetEnum = GetType<Props, Enum>;

  template <typename Props> using HasFlags = HasType<Props, Flags>;
  template <typename Props> using GetFlags = GetType<Props, Flags>;

  template <typename> struct IsDeflt : public ZuFalse { };
  template <auto Def>
  struct IsDeflt<Deflt<Def>> : public ZuTrue { };
  template <typename Props>
  using Deflts = ZuTypeGrep<IsDeflt, Props>;
  template <typename Props>
  using HasDeflt = ZuBool<Deflts<Props>::N>;
  template <typename Props>
  using GetDeflt = ZuType<Deflts<Props>::N - 1, Deflts<Props>>;

  template <typename> struct IsRange : public ZuFalse { };
  template <auto Min, auto Max>
  struct IsRange<Range<Min, Max>> : public ZuTrue { };
  template <typename Props>
  using Ranges = ZuTypeGrep<IsRange, Props>;
  template <typename Props>
  using HasRange = ZuBool<Ranges<Props>::N>;
  template <typename Props>
  using GetRange = ZuType<Ranges<Props>::N - 1, Ranges<Props>>;

  template <typename Props>
  using HasNDP = HasValue<Props, NDP>;
  template <typename Props>
  using GetNDP = GetValue<Props, NDP>;
}
namespace ZfVFieldProp {
  using namespace ZuFieldProp;

  // default Ctor property to -1 for ZfVField
  template <typename Props, bool = HasValue<Props, Ctor>{}>
  struct GetCtor_ { using T = GetValue<Props, Ctor>; };
  template <typename Props>
  struct GetCtor_<Props, false> { using T = ZuInt<-1>; };
  template <typename Props> using GetCtor = GetCtor_<Props>::T;

  // default NDP to sentinel null for ZfVField
  template <typename Props, bool = HasValue<Props, NDP>{}>
  struct GetNDP_ { using T = GetValue<Props, NDP>; };
  template <typename Props>
  struct GetNDP_<Props, false> {
    using T = ZuConstant<int8_t, ZuCmp<int8_t>::null()>;
  };
  template <typename Props> using GetNDP = GetNDP_<Props>::T;
}

// type properties are a subset of field properties
template <typename Prop> struct ZfFieldType_Props : public ZuFalse { };
template <> struct ZfFieldType_Props<ZuFieldProp::Hidden> : public ZuTrue { };
template <> struct ZfFieldType_Props<ZuFieldProp::Hex> : public ZuTrue { };
template <typename Map>
struct ZfFieldType_Props<ZuFieldProp::Enum<Map>> : public ZuTrue { };
template <typename Map>
struct ZfFieldType_Props<ZuFieldProp::Flags<Map>> : public ZuTrue { };
template <auto I>
struct ZfFieldType_Props<ZuFieldProp::NDP<I>> : public ZuTrue { };

// ZfVFieldProp encodes field properties for runtime reflection
namespace ZfVFieldProp {
  ZtFlags(ZfAPI, ZfVFieldProp, uint16_t,
    Ctor,
    Synthetic,
    Mutable,
    Hidden,
    Hex,
    Required,
    Series,
    Index,
    Delta,
    Delta2,
    Enum,
    Flags,
    Range,
    Deflt,
    NDP,
    Optional);

  using V = T;

  template <V I> using Constant = ZuConstant<V, I>;

  template <typename> struct Value_ { using T = Constant<0>; }; // default

  template <auto I>
  struct Value_<Constant<I>> { using T = Constant<I>; }; // passthru

  template <typename U> using Value = Value_<U>::T;

  namespace _ = ZuFieldProp;

  template <auto I>
  struct Value_<_::Ctor<I>>               { using T = Constant<Ctor()>; };
  template <> struct Value_<_::Synthetic> { using T = Constant<Synthetic()>; };
  template <> struct Value_<_::Mutable>   { using T = Constant<Mutable()>; };
  template <> struct Value_<_::Hidden>    { using T = Constant<Hidden()>; };
  template <> struct Value_<_::Hex>       { using T = Constant<Hex()>; };
  template <> struct Value_<_::Required>  { using T = Constant<Required()>; };
  template <> struct Value_<_::Series>    { using T = Constant<Series()>; };
  template <> struct Value_<_::Index>     { using T = Constant<Index()>; };
  template <> struct Value_<_::Delta>     { using T = Constant<Delta()>; };
  template <> struct Value_<_::Delta2>    { using T = Constant<Delta2()>; };
  template <typename Map>
  struct Value_<_::Enum<Map>>             { using T = Constant<Enum()>; };
  template <typename Map>
  struct Value_<_::Flags<Map>>            { using T = Constant<Flags()>; };
  template <auto Def>
  struct Value_<_::Deflt<Def>>            { using T = Constant<Deflt()>; };
  template <auto Min, auto Max>
  struct Value_<_::Range<Min, Max>>       { using T = Constant<Range()>; };
  template <auto I>
  struct Value_<_::NDP<I>>                { using T = Constant<NDP()>; };

  template <> struct Value_<_::Opt>       { using T = Constant<Optional()>; };

  // Value<List>::N - return bitfield for property list
  template <typename ...> struct Or_;
  template <> struct Or_<> {
    using T = Constant<0>;
  };
  template <typename U> struct Or_<U> {
    using T = Value<U>;
  };
  template <typename L, typename R> struct Or_<L, R> {
    using T = Constant<V(Value<L>{}) | V(Value<R>{})>;
  };
  template <typename ...Props> using Or = Or_<Props...>::T;

  template <typename ...Props>
  struct Value_<ZuTypeList<Props...>> {
    using T = ZuTypeReduce<Or, ZuTypeList<Props...>>;
  };
}

// type is keyed on type-code, underlying type, type properties
template <typename Props>
struct ZfFieldType_ {
  static constexpr ZfVFieldProp::T vprops() {
    return ZfVFieldProp::Value<Props>{};
  }
};

template <int Code, typename T, typename Props>
struct ZfFieldType;

// deduced function to scan from a string
template <typename T, typename = void>
struct ZfFieldType_Scan {
  static auto fn() {
    using Fn = void (*)(void *, ZuCSpan, const ZtVFmt &);
    return static_cast<Fn>(nullptr);
  }
};
template <typename T>
struct ZfFieldType_Scan<T, decltype((ZuDeclVal<T &>() = ZuCSpan()), void())> {
  static auto fn() {
    return [](void *ptr, ZuCSpan s, const ZtVFmt &) {
      *static_cast<T *>(ptr) = s;
    };
  }
};

// deduced comparison function
template <typename T, typename = void>
struct ZfFieldType_Cmp {
  static auto fn() {
    using Fn = int (*)(const void *, const void *);
    return static_cast<Fn>(nullptr);
  }
};
template <typename T>
struct ZfFieldType_Cmp<T, decltype(&ZuCmp<T>::cmp, void())> {
  static auto fn() {
    return [](const void *p1, const void *p2) -> int {
      return ZuCmp<T>::cmp(
	  *static_cast<const T *>(p1), *static_cast<const T *>(p2));
    };
  }
};

// The runtime metadata caches depend on caller-defined types and properties.
// @z{push; disable: singleton_lookup}

// Compiled and runtime maps share lookup and enumeration by ordinal.
struct ZfVFieldMap {
  using Fn = ZmFn<void(ZuCSpan, int)>;

  virtual const char *id() const = 0;
  virtual void all(const Fn &) const = 0;
  virtual ~ZfVFieldMap() = default;
};

struct ZfVFieldEnum : public ZfVFieldMap {
  virtual ZuCSpan print(int) const = 0;
  virtual int scan(ZuCSpan) const = 0;
};

struct ZfVFieldFlags : public ZfVFieldMap {
  virtual void print(uint128_t, ZuVStream &, const ZtVFmt &) const = 0;
  virtual uint128_t scan(ZuCSpan, const ZtVFmt &) const = 0;
};

template <typename Map>
struct ZfVFieldEnum_ : public ZfVFieldEnum {
  const char *id() const final { return Map::id(); }
  void all(const Fn &fn) const final { Map::all(fn); }
  ZuCSpan print(int i) const final { return Map::v2s(i); }
  int scan(ZuCSpan s) const final { return Map::s2v(s); }

  static ZfVFieldEnum *instance() {
    return ZmSingleton<ZfVFieldEnum_>::instance();
  }
};

template <typename Map>
struct ZfVFieldFlags_ : public ZfVFieldFlags {
  const char *id() const final { return Map::id(); }
  void all(const Fn &fn) const final { Map::all(fn); }
  void print(uint128_t v, ZuVStream &s, const ZtVFmt &fmt) const final {
    s << typename Map::Print(v, fmt.flagsDelim);
  }
  uint128_t scan(ZuCSpan s, const ZtVFmt &fmt) const final {
    return typename Map::Scan{s, fmt.flagsDelim};
  }

  static ZfVFieldFlags *instance() {
    return ZmSingleton<ZfVFieldFlags_>::instance();
  }
};

using ZfVFieldPrint = void (*)(const void *, ZuVStream &, const ZtVFmt &);
using ZfVFieldScan = void (*)(
  void (*)(void *, unsigned, const void *), void *, unsigned, ZuCSpan, const ZtVFmt &);

struct ZfVSchema;
struct ZfVField;

inline ZuCSpan ZfVFieldTypeID(...) { return {}; }	// default

// ZfVFieldUDT describes a user-defined type at runtime
struct ZfVFieldUDT {
  using VecFn = void *(*)(void *, unsigned, uint64_t);
  using PrintVecFn = void (*)(const void *, ZuVStream &, const ZfVFieldUDT *, const ZtVFmt &);

  ZuID			id;	// ZfVFieldTypeID(T *);
  const std::type_info	*info;
  ZfVSchema		*schema = nullptr;	// borrowed, nested schemas form a DAG
  VecFn			vecFn = nullptr;	// access or create a mutable vector element
  PrintVecFn		printVec = nullptr;
  ZfVFieldPrint		print;
  ZfVFieldScan		scan;
  bool			bodyPrint = false;
  bool			nativeScan = true;	// scan parses a value and calls the setter
};

// ZfVFieldType describes a field type at runtime
struct ZfVFieldType {
  int			code;		// ZfFieldTC
  ZfVFieldProp::T	props;		// ZfVFieldProp

  union Info {
    void		  *null;
    ZfVFieldEnum	  *enum_;
    ZfVFieldFlags	  *flags;
    ZfVFieldUDT		  *udt;
  }			info;
};

// ZfVFieldConstant is used to retrieve field constants
namespace ZfVFieldConstant {
  enum { Null = 0, Deflt, Minimum, Maximum };
}

namespace ZfStruct_ {

// printing and string quoting
namespace Print {

// string and C string quoting
using namespace ZtQuote;

struct EscapedString {
  ZuCSpan v;
  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const EscapedString &print) {
    s << '"';
    for (char c : print.v) {
      if (ZuUnlikely(c == '"' || c == '\\')) s << '\\';
      s << c;
    }
    return s << '"';
  }
};

struct EscapedCString {
  const char *v;
  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const EscapedCString &print) {
    return s << EscapedString{print.v ? ZuCSpan{print.v} : ZuCSpan{}};
  }
};

// bytes printing (base64)
using Bytes = Base64;

} // Print

// string and string vector element scanning
namespace Scan {
  ZuInline static constexpr bool isspace__(char c) {
    return ((c >= '\t' && c <= '\r') || c == ' ');
  }

  ZfExtern unsigned string(ZuSpan<char> dst, ZuCSpan &src);

  ZfExtern unsigned strElem(
    ZuSpan<char> dst, ZuCSpan &src,
    ZuCSpan delim, ZuCSpan suffix);

  constexpr uint64_t recordLimit(uint64_t length) {
    return length > INT_MAX ? INT_MAX : length;
  }

  // Extract the body. A vector may return an incomplete prefix (zero).
  ZfExtern int vec(ZuCSpan &, const ZtVFmt &);
  ZfExtern bool elem(ZuCSpan &, const ZtVFmt &);
  ZfExtern bool udt(ZuCSpan &, const ZtVFmt &, ZuCSpan &);
} // Scan

// vector views for runtime reflection
ZuDerive(CStringVec, ZuVArray<const char *>);
ZuDerive(StringVec, ZuVArray<ZuCSpan>);
ZuDerive(BytesVec, ZuVArray<ZuBSpan>);
ZuDerive(Int8Vec, ZuVArray<int8_t>);
ZuDerive(UInt8Vec, ZuVArray<uint8_t>);
ZuDerive(Int16Vec, ZuVArray<int16_t>);
ZuDerive(UInt16Vec, ZuVArray<uint16_t>);
ZuDerive(Int32Vec, ZuVArray<int32_t>);
ZuDerive(UInt32Vec, ZuVArray<uint32_t>);
ZuDerive(Int64Vec, ZuVArray<int64_t>);
ZuDerive(UInt64Vec, ZuVArray<uint64_t>);
ZuDerive(Int128Vec, ZuVArray<int128_t>);
ZuDerive(UInt128Vec, ZuVArray<uint128_t>);
ZuDerive(FloatVec, ZuVArray<double>);
ZuDerive(FixedVec, ZuVArray<ZuFixed>);
ZuDerive(DecimalVec, ZuVArray<ZuDecimal>);
ZuDerive(TimeVec, ZuVArray<ZuTime>);
ZuDerive(DateTimeVec, ZuVArray<ZuDateTime>);
ZuDerive(UDTVec, ZuVArray<const void *>);

#define ZfVField_Codes(Fn) \
  Fn(CString, const char *, cstring) \
  Fn(String, ZuCSpan, string) \
  Fn(Bytes, ZuBSpan, bytes) \
  Fn(Bool, bool, bool_) \
  Fn(Int8, int8_t, int8) \
  Fn(UInt8, uint8_t, uint8) \
  Fn(Int16, int16_t, int16) \
  Fn(UInt16, uint16_t, uint16) \
  Fn(Int32, int32_t, int32) \
  Fn(UInt32, uint32_t, uint32) \
  Fn(Int64, int64_t, int64) \
  Fn(UInt64, uint64_t, uint64) \
  Fn(Int128, int128_t, int128) \
  Fn(UInt128, uint128_t, uint128) \
  Fn(Float, double, float_) \
  Fn(Fixed, ZuFixed, fixed) \
  Fn(Decimal, ZuDecimal, decimal) \
  Fn(Time, ZuTime, time) \
  Fn(DateTime, ZuDateTime, dateTime) \
  Fn(UDT, const void *, udt) \
  Fn(CStringVec, ZfStruct_::CStringVec, cstringVec) \
  Fn(StringVec, ZfStruct_::StringVec, stringVec) \
  Fn(BytesVec, ZfStruct_::BytesVec, bytesVec) \
  Fn(Int8Vec, ZfStruct_::Int8Vec, int8Vec) \
  Fn(UInt8Vec, ZfStruct_::UInt8Vec, uint8Vec) \
  Fn(Int16Vec, ZfStruct_::Int16Vec, int16Vec) \
  Fn(UInt16Vec, ZfStruct_::UInt16Vec, uint16Vec) \
  Fn(Int32Vec, ZfStruct_::Int32Vec, int32Vec) \
  Fn(UInt32Vec, ZfStruct_::UInt32Vec, uint32Vec) \
  Fn(Int64Vec, ZfStruct_::Int64Vec, int64Vec) \
  Fn(UInt64Vec, ZfStruct_::UInt64Vec, uint64Vec) \
  Fn(Int128Vec, ZfStruct_::Int128Vec, int128Vec) \
  Fn(UInt128Vec, ZfStruct_::UInt128Vec, uint128Vec) \
  Fn(FloatVec, ZfStruct_::FloatVec, floatVec) \
  Fn(FixedVec, ZfStruct_::FixedVec, fixedVec) \
  Fn(DecimalVec, ZfStruct_::DecimalVec, decimalVec) \
  Fn(TimeVec, ZfStruct_::TimeVec, timeVec) \
  Fn(DateTimeVec, ZfStruct_::DateTimeVec, dateTimeVec) \
  Fn(UDTVec, ZfStruct_::UDTVec, udtVec)

// type-erased field get/print
struct VGet {

  union {
    void		*null;

    const char *	(*cstring)(const void *, unsigned);	// CString
    ZuCSpan		(*string)(const void *, unsigned);	// String
    ZuBSpan		(*bytes)(const void *, unsigned);	// Bytes
    bool		(*bool_)(const void *, unsigned);	// Bool
    int8_t		(*int8)(const void *, unsigned);	// Int8
    uint8_t		(*uint8)(const void *, unsigned);	// UInt8
    int16_t		(*int16)(const void *, unsigned);	// Int16
    uint16_t		(*uint16)(const void *, unsigned);	// UInt16
    int32_t		(*int32)(const void *, unsigned);	// Int32
    uint32_t		(*uint32)(const void *, unsigned);	// UInt32
    int64_t		(*int64)(const void *, unsigned);	// Int64
    uint64_t		(*uint64)(const void *, unsigned);	// UInt64
    int128_t		(*int128)(const void *, unsigned);	// Int128
    uint128_t		(*uint128)(const void *, unsigned);	// UInt128
    int			(*enum_)(const void *, unsigned);	// Enum
    uint128_t		(*flags)(const void *, unsigned);	// Flags
    double		(*float_)(const void *, unsigned);	// Float
    ZuFixed		(*fixed)(const void *, unsigned);	// Fixed
    ZuDecimal		(*decimal)(const void *, unsigned);	// Decimal
    ZuTime		(*time)(const void *, unsigned);	// Time
    ZuDateTime		(*dateTime)(const void *, unsigned);	// DateTime
    const void *	(*udt)(const void *, unsigned);		// UDT

    CStringVec		(*cstringVec)(const void *, unsigned, bool);
    StringVec		(*stringVec)(const void *, unsigned, bool);
    BytesVec		(*bytesVec)(const void *, unsigned, bool);
    Int8Vec		(*int8Vec)(const void *, unsigned, bool);
    UInt8Vec		(*uint8Vec)(const void *, unsigned, bool);
    Int16Vec		(*int16Vec)(const void *, unsigned, bool);
    UInt16Vec		(*uint16Vec)(const void *, unsigned, bool);
    Int32Vec		(*int32Vec)(const void *, unsigned, bool);
    UInt32Vec		(*uint32Vec)(const void *, unsigned, bool);
    Int64Vec		(*int64Vec)(const void *, unsigned, bool);
    UInt64Vec		(*uint64Vec)(const void *, unsigned, bool);
    Int128Vec		(*int128Vec)(const void *, unsigned, bool);
    UInt128Vec		(*uint128Vec)(const void *, unsigned, bool);
    FloatVec		(*floatVec)(const void *, unsigned, bool);
    FixedVec		(*fixedVec)(const void *, unsigned, bool);
    DecimalVec		(*decimalVec)(const void *, unsigned, bool);
    TimeVec		(*timeVec)(const void *, unsigned, bool);
    DateTimeVec		(*dateTimeVec)(const void *, unsigned, bool);
    UDTVec		(*udtVec)(const void *, unsigned, bool);
  }		      get_;

  template <unsigned Code, typename O, ZuIfT<(Code < ZfFieldTC::N), int> = 0>
  auto get(O *o, unsigned i) const {
#define ZfVField_GetFn(code, type, fn) \
    if constexpr (Code == ZfFieldTC::code) return invoke(get_.fn, o, i);
    ZfVField_Codes(ZfVField_GetFn)
#undef ZfVField_GetFn
  }

  template <unsigned Code, ZuIfT<(Code < ZfFieldTC::N), int> = 0>
  auto get(decltype(nullptr), unsigned i) const {
    return get<Code>(static_cast<const void *>(nullptr), i);
  }

  template <
    unsigned Code, typename S,
    ZuIfT<(Code < ZfFieldTC::N), int> = 0>
  void print(S &, const void *, unsigned, const ZfVField *, const ZtVFmt &) const;

private:
  template <typename T, typename O>
  static T invoke(T (*fn)(const void *, unsigned), O *o, unsigned i) {
    return fn(o, i);
  }
  template <typename T, typename O>
  static T invoke(T (*fn)(const void *, unsigned, bool), O *o, unsigned i) {
    return fn(o, i, !ZuIsConst<O>{});
  }
};

// type-erased field set/scan
struct VSet {
  union {
    void	*null;

    void	(*cstring)(void *, unsigned, const char *);	// CString
    void	(*string)(void *, unsigned, ZuCSpan);		// String
    void	(*bytes)(void *, unsigned, ZuBSpan);		// Bytes
    void	(*bool_)(void *, unsigned, bool);		// Bool
    void	(*int8)(void *, unsigned, int8_t);		// Int8
    void	(*uint8)(void *, unsigned, uint8_t);		// UInt8
    void	(*int16)(void *, unsigned, int16_t);		// Int16
    void	(*uint16)(void *, unsigned, uint16_t);		// UInt16
    void	(*int32)(void *, unsigned, int32_t);		// Int32
    void	(*uint32)(void *, unsigned, uint32_t);		// UInt32
    void	(*int64)(void *, unsigned, int64_t);		// Int64
    void	(*uint64)(void *, unsigned, uint64_t);		// UInt64
    void	(*int128)(void *, unsigned, int128_t);		// Int128
    void	(*uint128)(void *, unsigned, uint128_t);	// UInt128
    void	(*float_)(void *, unsigned, double);		// Float
    void	(*fixed)(void *, unsigned, ZuFixed);		// Fixed
    void	(*decimal)(void *, unsigned, ZuDecimal);	// Decimal
    void	(*time)(void *, unsigned, ZuTime);		// Time
    void	(*dateTime)(void *, unsigned, ZuDateTime);	// DateTime
    void	(*udt)(void *, unsigned, const void *);		// UDT

    void	(*cstringVec)(void *, unsigned, CStringVec);
    void	(*stringVec)(void *, unsigned, StringVec);
    void	(*bytesVec)(void *, unsigned, BytesVec);
    void	(*int8Vec)(void *, unsigned, Int8Vec);
    void	(*uint8Vec)(void *, unsigned, UInt8Vec);
    void	(*int16Vec)(void *, unsigned, Int16Vec);
    void	(*uint16Vec)(void *, unsigned, UInt16Vec);
    void	(*int32Vec)(void *, unsigned, Int32Vec);
    void	(*uint32Vec)(void *, unsigned, UInt32Vec);
    void	(*int64Vec)(void *, unsigned, Int64Vec);
    void	(*uint64Vec)(void *, unsigned, UInt64Vec);
    void	(*int128Vec)(void *, unsigned, Int128Vec);
    void	(*uint128Vec)(void *, unsigned, UInt128Vec);
    void	(*floatVec)(void *, unsigned, FloatVec);
    void	(*fixedVec)(void *, unsigned, FixedVec);
    void	(*decimalVec)(void *, unsigned, DecimalVec);
    void	(*timeVec)(void *, unsigned, TimeVec);
    void	(*dateTimeVec)(void *, unsigned, DateTimeVec);
    void	(*udtVec)(void *, unsigned, UDTVec);
  }	      set_;

#define ZfVField_SetFn(code, type, fn) \
  template <unsigned Code, ZuIfT<Code == ZfFieldTC::code, int> = 0> \
  void set(void *o, unsigned i, type v) const { set_.fn(o, i, v); }

  ZfVField_Codes(ZfVField_SetFn)
#undef ZfVField_SetFn

  template <unsigned Code,
    ZuIfT<(Code < ZfFieldTC::N), int> = 0>
  void scan(void *, unsigned, ZuCSpan, const ZfVField *, const ZtVFmt &) const;
};

} // ZfStruct_

using ZfVFieldGet = ZfStruct_::VGet;
using ZfVFieldSet = ZfStruct_::VSet;

namespace ZfVFieldConstant {

// Factory fields own typed values for explicit defaults and range bounds.
// Other requests use the compiled getter for the field type.
struct Values {
  ZfVFieldGet	get;
  unsigned	mask = 0;

  virtual ~Values() = default;
};

struct Get : public ZfVFieldGet {
  const Values	*values = nullptr;

  Get() = default;
  Get(ZfVFieldGet fn) : ZfVFieldGet{fn} { }

  unsigned slot(const void *c) const {
    auto n = reinterpret_cast<uintptr_t>(c);
    return values && n <= Maximum && (values->mask & (1U<<n)) ? n : 0;
  }
  template <unsigned Code>
  auto get(const void *c, unsigned i) const {
    if (auto j = slot(c)) return values->get.get<Code>(values, j);
    return ZfVFieldGet::get<Code>(c, i);
  }
  template <unsigned Code, typename S>
  void print(S &s, const void *c, unsigned i, const ZfVField *field, const ZtVFmt &fmt) const {
    if (auto j = slot(c)) values->get.print<Code>(s, values, j, field, fmt);
    else ZfVFieldGet::print<Code>(s, c, i, field, fmt);
  }
};

} // ZfVFieldConstant

// ZfVField is the type-erased field descriptor for runtime reflection
// Skip has metadata only, including no ReadOnly/accessor contract. Select
// the non-writable field specialization without inspecting absent accessors.
template <typename Field, bool = ZuFieldActive<Field>{}>
struct ZfFieldWritable : public ZuFalse { };
template <typename Field>
struct ZfFieldWritable<Field, true> : public ZuBool<!Field::ReadOnly> { };

// standardized field filters
// - Load - fields used for constructing a new object (all non-read-only)
// - Ctor - fields passed to constructor (may include read-only fields)
// - Init - fields initialized post-construction
// - Save - fields used to fully persist an object
// - Upd - mutable fields that may be present in an update, and the primary key
// - Del - primary key fields

// ZfFieldFiltered<ZfFieldFilter::Load, Fields>;
namespace ZfFieldFilter {
  template <typename Field> using All = ZuFieldActive<Field>;

  template <typename Field>
  using Load = ZfFieldWritable<Field>;

  template <typename Field>
  using Ctor = ZuBool<ZuFieldActive<Field>{} &&
    ZuFieldProp::HasCtor<typename Field::Props>{}>;

  template <typename Field>
  using Init = ZuBool<
    ZfFieldWritable<Field>{} &&
    !ZuFieldProp::HasCtor<typename Field::Props>{}>;

  // Save is all fields that are either writable, used for constructing
  // the object, or part of a key (a key field can be synthetic)
  template <typename Field, typename = void>
  struct Save_ : public ZuBool<ZuFieldActive<Field>{} && (
    bool(Load<Field>{}) ||
    bool(Ctor<Field>{}) ||
    bool(ZuFieldProp::GetKeys<typename Field::Props>::N))> { };
  // Borrowed field adapters are read-only but retain the source field's
  // serialization membership. ReadOnly still governs load/set factories.
  template <typename Field>
  struct Save_<Field, decltype(Field::SourceSave, void())> :
    public ZuBool<ZuFieldActive<Field>{} && Field::SourceSave> { };
  template <typename Field> using Save = Save_<Field>;

  template <typename Field>
  using Upd = ZuBool<ZuFieldActive<Field>{} && (
    bool(ZuTypeIn<ZuFieldProp::Mutable, typename Field::Props>{}) ||
    bool(ZuFieldProp::Key<typename Field::Props, 0>{}))>;

  template <typename Field>
  using Del = ZuBool<ZuFieldActive<Field>{} &&
    bool(ZuFieldProp::Key<typename Field::Props, 0>{})>;
}

// Shared format metadata for fields with identical formatting.
struct ZfVFieldFmt {
  using Omit = bool (*)(const void *);

  ZuVFmt	number;
  ZuCSpan	flagsDelim;
  Omit		omit;
  unsigned	timeFmt;
  unsigned	timeUnit;
  int		timeNDP;
  uint8_t	bytesFmt;
  bool		numberString;

  bool defaultNumber() const {
    return number.justification() == ZuFmt::Just::None && !number.hex() &&
      !number.alt() && !number.comma() && number.ndp() == -ZuFmt::MaxNDP &&
      !number.trim();
  }
  bool defaultTime() const {
    return timeFmt == ZfFieldFmt::ISO && timeUnit == ZfFieldFmt::Sec && timeNDP == 3;
  }
  bool isDefault() const {
    return defaultNumber() && defaultTime() && !numberString &&
      bytesFmt == ZfFieldFmt::Base64 && flagsDelim == ZtFmt::Default::FlagsDelim();
  }

  template <typename Fmt, typename = void>
  struct FlagsDelim {
    static ZuCSpan get() { return ZtFmt::Default::FlagsDelim(); }
  };
  template <typename Fmt>
  struct FlagsDelim<Fmt, decltype(Fmt::FlagsDelim(), void())> {
    static ZuCSpan get() { return Fmt::FlagsDelim(); }
  };

  template <
    typename Number = ZfFieldFmt::NumberFmt<false>,
    typename Time = ZfFieldFmt::TimeFmt<ZfFieldFmt::ISO, ZfFieldFmt::Sec, 3>,
    uint8_t Bytes = ZfFieldFmt::Base64, Omit OmitFn = nullptr>
  static const ZfVFieldFmt *instance() {
    using Fmt = Number::Fmt;
    static const ZfVFieldFmt fmt{
      Fmt{}, FlagsDelim<Fmt>::get(),
      OmitFn, Time::Fmt, Time::Unit, Time::NDP, Bytes, Number::String};
    return &fmt;
  }
};

namespace ZfStruct_ {

template <typename T, bool = ZuTraits<T>::IsPointer>
struct FieldValue { using Type = T; };
template <typename T>
struct FieldValue<T, true> {
  using Pointee = ZuDecay<decltype(*ZuDeclVal<const T &>())>;
  using Type = ZuIf<ZuTraits<Pointee>::IsComposite, Pointee, T>;
};

template <typename Field>
constexpr bool fieldOptional()
{
  using Props = Field::Props;
  if constexpr (Field::Type::Code == ZfFieldTC::UDT) {
    using T = ZuDecay<decltype(Field::get(ZuDeclVal<const typename Field::O &>()))>;
    using Value = FieldValue<T>::Type;
    return ZuFieldProp::GetOptional<ZfValueProps<Value, Props>>{};
  } else
    return ZuFieldProp::GetOptional<Props>{};
}

template <typename T, typename = void>
struct Comparable : public ZuFalse { };
template <typename T>
struct Comparable<T, decltype(
  ZuDeclVal<const T &>() == ZuDeclVal<const T &>(), void())> : public ZuTrue { };

ZfExtern bool equalRecord(const ZfVSchema *, const void *, const void *);
template <typename T> bool equalUDT(const T &, const T &);

template <unsigned Code, typename L, typename R>
bool equalValue(const L &l, const R &r)
{
  using namespace ZfFieldTC;
  if constexpr (Code == CString || Code == String)
    return ZuCSpan{l} == ZuCSpan{r};
  else if constexpr (Code == Bytes)
    return ZuBSpan{l} == ZuBSpan{r};
  else if constexpr (Code == Float)
    return l == r || (ZuNull(l) && ZuNull(r));
  else if constexpr (Code == UDT && !Comparable<L>{})
    return equalUDT(l, r);
  else if constexpr (Code == Bool)
    return bool(l) == bool(r);
  else
    return l == r;
}

ZuFalse voidUnion(...);
template <typename ...Ts> ZuTrue voidUnion(const ZuUnion<void, Ts...> *);

// The caller checks whether the field is optional before testing omission.
template <typename Field, typename T>
bool omitField(const T &v)
{
  using namespace ZfFieldTC;
  enum { Code = Field::Type::Code };
  using Props = Field::Props;
  if constexpr (IsVec<Code>{}) {
    if constexpr (ZuTraits<T>::IsPointer)
      return !v || omitField<Field>(*v);
    else if constexpr (!ZuFieldProp::HasDeflt<Props>{})
      return !ZuTraits<T>::length(v);
    else {
      const auto &d = Field::deflt();
      auto n = ZuTraits<T>::length(v);
      if (n != d.length()) return false;
      for (uint64_t i = 0; i < n; ++i) {
	if constexpr (Code == ZfFieldTC::UDTVec) {
	  if (!equalValue<UDT>(v[i], d[i])) return false;
	} else if (!equalValue<Elem<Code>{}>(v[i], d[i].get())) return false;
      }
      return true;
    }
  } else if constexpr (Code == UDT && !ZuFieldProp::HasDeflt<Props>{}) {
    // A shim can compute a different value type from its declaration.
    if constexpr (!ZuIsSame<T, typename Field::T>{} || !ZuIsDefltConstructible<T>{})
      return ZuNull(v);
    else if constexpr (decltype(voidUnion(&v)){})
      return !v.type();
    else
      return equalValue<Code>(v, Field::deflt());
  } else
    return equalValue<Code>(v, Field::deflt());
}

template <typename Field, typename Facet, int Code = Field::Type::Code, typename = void>
struct UDTBindings : public ZuFalse { };
template <typename Field, typename Facet>
struct UDTBindings<Field, Facet, ZfFieldTC::UDT,
  decltype(Field::template scanUDTFn<Facet>(), void())> : public ZuTrue {
  static void bind(ZfVFieldUDT &udt) {
    if (udt.scan && udt.nativeScan) return;
    if (auto scan = Field::template scanUDTFn<Facet>()) {
      udt.scan = scan;
      udt.nativeScan = false;
    }
  }
};
template <typename Field, typename Facet>
struct UDTBindings<Field, Facet, ZfFieldTC::UDTVec,
  decltype(Field::template vecFn<Facet>(), void())> : public ZuTrue {
  static void bind(ZfVFieldUDT &udt) {
    udt.vecFn = Field::template vecFn<Facet>();
    if constexpr (Field::ByValue) {
      udt.printVec = Field::printVec;
      udt.scan = Field::template scanVec<Facet>;
      udt.nativeScan = false;
    }
  }
};

template <typename Field, typename Facet>
ZfVFieldType *fieldType()
{
  using Type = Field::Type;
  auto type = [] {
    if constexpr (Type::Code == ZfFieldTC::UDT || Type::Code == ZfFieldTC::UDTVec)
      return Type::template vtype<Facet>();
    else
      return Type::vtype();
  }();
  if constexpr (UDTBindings<Field, Facet>{}) {
    // Native callbacks depend on the field accessor, even for the same UDT.
    static ZfVFieldUDT udt = [type] {
      auto udt = *type->info.udt;
      UDTBindings<Field, Facet>::bind(udt);
      return udt;
    }();
    static ZfVFieldType bound{type->code, type->props, {.udt = &udt}};
    return &bound;
  } else
    return type;
}

} // ZfStruct_

struct ZfVField {
  ZfVFieldType		*type;
  ZuCSpan		id;
  ZuCSpan		name = id;
  uint64_t		keys;
  uint64_t		group;
  uint64_t		descend;

  ZfVFieldGet		get;
  ZfVFieldSet		set;

  ZfVFieldConstant::Get	constant;

  const ZfVFieldFmt	*fmt = ZfVFieldFmt::instance<>();

  ZfVFieldProp::T	props;
  int16_t		ctor;	// -1 if not a constructor parameter
  int8_t		ndp;	// defaults to sentinel null
  uint8_t		writable : 1 = true,
			save : 1 = true,
			boxed : 1 = false;	// scalar or vector element

  ZfVField() = default;
  ZfVField(ZfVFieldType *type_, ZuCSpan id_, ZfVFieldProp::T props_) :
    type{type_}, id{id_}, keys{}, group{}, descend{}, get{}, set{}, constant{},
    props{props_}, ctor{-1}, ndp{ZuCmp<int8_t>::null()} { }

  template <typename Field, typename Facet = ZuDefaultFacet<typename Field::O>>
  ZfVField(Field, Facet * = nullptr) :
    type{ZfStruct_::fieldType<Field, Facet>()},
    id{Field::id()},
    keys{ZuSeqBitmap<ZuFieldProp::GetKeys<typename Field::Props>>()},
    group{ZuSeqBitmap<ZuFieldProp::GetGroup<typename Field::Props>>()},
    descend{ZuSeqBitmap<ZuFieldProp::GetDescend<typename Field::Props>>()},
    get{Field::getFn()},
    set{Field::setFn()},
    constant{Field::constantFn()},
    props{Field::vprops()},
    ctor{ZfVFieldProp::GetCtor<typename Field::Props>{}},
    ndp{ZfVFieldProp::GetNDP<typename Field::Props>{}},
    writable{!Field::ReadOnly},
    save{ZfFieldFilter::Save<Field>{}} {
    using Props = Field::Props;
    if constexpr (ZuFieldProp::HasValue<Props, ZuFieldProp::Name>{})
      name = ZuFieldProp::GetName<Field>{}().cspan();
    bindFormat<Field>();
  }

  template <typename Field>
  void bindFormat() {
    using Props = Field::Props;
    using T = ZuDecay<decltype(Field::get(ZuDeclVal<const typename Field::O &>()))>;
    using namespace ZfFieldTC;
    enum { Code = Field::Type::Code };
    constexpr bool opt = ZfStruct_::fieldOptional<Field>();
    // A UDT may supply Optional as a type default, overridden at the use site.
    if constexpr (opt) props |= ZfVFieldProp::Optional();
    else props &= ~ZfVFieldProp::Optional();
    if constexpr (IsVec<Code>{})
      boxed = ZuIsBoxed<ZuDecay<decltype(ZuDeclVal<const T &>()[0])>>{};
    else
      boxed = ZuIsBoxed<T>{};

    constexpr ZfVFieldFmt::Omit omit = []() constexpr -> ZfVFieldFmt::Omit {
      if constexpr (opt) {
	return [](const void *o) {
	  return ZfStruct_::omitField<Field>(
	    Field::get(*static_cast<const typename Field::O *>(o)));
	};
      } else
	return nullptr;
    }();
    fmt = ZfVFieldFmt::instance<
      ZuFieldProp::GetNumberFmt<Props>, ZuFieldProp::GetTimeFmt<Props>,
      ZuFieldProp::GetBytesFmt<Props>{}, omit>();
  }

  // pseudo-pointer parameter to ZfVFieldGet::get() for the constant values,
  // - see ZfVFieldConstant
  static const void *cget(int c) {
    return reinterpret_cast<void *>(static_cast<uintptr_t>(c));
  }

  // need to de-conflict with print
  template <typename S> void print_(S &s) const {
    s << "id=" << id << " type=" << ZfFieldTC::name(type->code);
    s << " props=" << ZfVFieldProp::Map::Print(
      props & ~(ZfVFieldProp::Ctor() | ZfVFieldProp::NDP()));
    if (props & ZfVFieldProp::Ctor()) {
      if (props & ~(ZfVFieldProp::Ctor() | ZfVFieldProp::NDP())) s << '|';
      s << "Ctor(" << ctor << ')';
    }
    if (props & ZfVFieldProp::NDP()) {
      if (props & ~ZfVFieldProp::NDP()) s << '|';
      s << "NDP(" << int(ndp) << ')';
    }
    s << " keys=" << *reinterpret_cast<const ZuBitmap<64> *>(&keys);
    s << " group=" << *reinterpret_cast<const ZuBitmap<64> *>(&group);
    s << " descend=" << *reinterpret_cast<const ZuBitmap<64> *>(&descend);
  }
  friend ZuPrintLambda<[]() {
    return [](auto &s, const auto &v) { v.print_(s); };
  }> ZuPrintType(ZfVField *);
};

namespace ZfStruct_ {

template <typename S>
inline void printDelim(S &s, ZuCSpan delim, bool compact)
{
  s << delim;
  if (!compact) s << ' ';
}

template <typename S>
inline void printName(S &s, ZuCSpan name, bool quoteKeys)
{
  if (quoteKeys)
    s << Print::EscapedString{name};
  else
    s << name;
}

ZfExtern void printBytes(ZuVStream &, ZuBSpan, unsigned);
ZfExtern void printTime(ZuVStream &, const ZuDateTime &, const ZfVFieldFmt &);
ZfExtern int scanTime(ZuDateTime &, ZuCSpan, const ZfVFieldFmt &);
ZfExtern uint64_t scanBytes(ZuSpan<uint8_t>, ZuCSpan, unsigned);

inline ZtVFmt flagsFmt(const ZfVField *field, ZtVFmt fmt)
{
  if (field->fmt->flagsDelim != ZtFmt::Default::FlagsDelim())
    fmt.flagsDelim = field->fmt->flagsDelim;
  return fmt;
}

inline const ZuVFmt &numberFmt(const ZfVField *field, const ZtVFmt &fmt) {
  return field->fmt->defaultNumber() ? fmt.scalar : field->fmt->number;
}

template <typename S, typename T>
void printNumber(S &s, const T &v, const ZfVField *field, const ZtVFmt &fmt)
{
  bool quoted = field->fmt->numberString;
  if (quoted) s << '"';
  auto ndp = field->ndp;
  if (!field->fmt->defaultNumber())
    s << v.vfmt(field->fmt->number);
  else if (!ZuNull(ndp))
    s << v.vfmt(fmt.scalar).fp(ndp);
  else
    s << v.vfmt(fmt.scalar);
  if (quoted) s << '"';
}

template <typename S>
void printDateTime(S &s, const ZuDateTime &v, const ZfVField *field, const ZtVFmt &fmt)
{
  if (!field->fmt->defaultTime()) {
    ZuVStream stream{s};
    printTime(stream, v, *field->fmt);
  } else
    s << v.fmt(fmt.datePrint);
}

// VGet print functions
template <typename S, typename T>
inline void ZfVField_printInt_(
  S &s, const T &v, const ZfVField *field, const ZtVFmt &fmt)
{
  bool quoted = field->fmt->numberString;
  if (quoted) s << '"';
  if (ZuUnlikely(field->props & ZfVFieldProp::Enum())) {
    s << field->type->info.enum_->print(v);
  } else if (ZuUnlikely(field->props & ZfVFieldProp::Flags())) {
    ZuVStream stream{s};
    field->type->info.flags->print(v, stream, flagsFmt(field, fmt));
  } else if (field->props & ZfVFieldProp::Hex()) {
    s << v.vfmt(numberFmt(field, fmt)).hex();
  } else {
    s << v.vfmt(numberFmt(field, fmt));
  }
  if (quoted) s << '"';
}

template <typename S>
inline void ZfVField_printUDT_(
  S &s, const void *v, const ZfVFieldUDT *udt, const ZtVFmt &fmt)
{
  if (!udt->print || !v) return;
  ZuVStream stream{s};
  if (udt->bodyPrint) s << fmt.udtOpen;
  udt->print(v, stream, fmt);
  if (udt->bodyPrint) s << fmt.udtClose;
}

template <typename S>
inline void printUDTVec(
  S &s, UDTVec vec, const ZfVFieldUDT *udt, const ZtVFmt &fmt)
{
  s << fmt.vecOpen;
  for (uint64_t j = 0, n = vec.length(); j < n; ++j) {
    if (j) printDelim(s, fmt.vecDelim, fmt.compact);
    ZfVField_printUDT_(s, vec[j], udt, fmt);
  }
  s << fmt.vecClose;
}

template <unsigned Code, typename S, ZuIfT<(Code < ZfFieldTC::N), int>>
inline void
VGet::print(
  S &s, const void *o, unsigned i, const ZfVField *field,
  const ZtVFmt &fmt
) const {
  if constexpr (Code == ZfFieldTC::CString) {
    auto v = get_.cstring(o, i);
    s << Print::EscapedCString{v};
  } else if constexpr (Code == ZfFieldTC::String) {
    auto v = get_.string(o, i);
    s << Print::EscapedString{v};
  } else if constexpr (Code == ZfFieldTC::Bytes) {
    ZuVStream stream{s};
    printBytes(stream, get_.bytes(o, i), field->fmt->bytesFmt);
  } else if constexpr (Code == ZfFieldTC::Bool) {
    s << (get_.bool_(o, i) ? '1' : '0');
  }

#define ZfVField_printInt(width) \
  else if constexpr (Code == ZfFieldTC::Int##width) {  \
    ZuBox<int##width##_t> v = get_.int##width(o, i);  \
    ZfVField_printInt_(s, v, field, fmt);  \
  } \
  else if constexpr (Code == ZfFieldTC::UInt##width) {  \
    ZuBox<uint##width##_t> v = get_.uint##width(o, i);  \
    ZfVField_printInt_(s, v, field, fmt);  \
  }

  ZfVField_printInt(8)
  ZfVField_printInt(16)
  ZfVField_printInt(32)
  ZfVField_printInt(64)
  ZfVField_printInt(128)

  else if constexpr (Code == ZfFieldTC::Float) {
    printNumber(s, ZuBox<double>{get_.float_(o, i)}, field, fmt);
  } else if constexpr (Code == ZfFieldTC::Fixed) {
    printNumber(s, get_.fixed(o, i), field, fmt);
  } else if constexpr (Code == ZfFieldTC::Decimal) {
    printNumber(s, get_.decimal(o, i), field, fmt);
  } else if constexpr (Code == ZfFieldTC::Time) {
    printDateTime(s, ZuDateTime{get_.time(o, i)}, field, fmt);
  } else if constexpr (Code == ZfFieldTC::DateTime) {
    printDateTime(s, get_.dateTime(o, i), field, fmt);
  } else if constexpr (Code == ZfFieldTC::UDT) {
    ZfVField_printUDT_(s, get_.udt(o, i), field->type->info.udt, fmt);
  } else if constexpr (Code == ZfFieldTC::UDTVec) {
    auto udt = field->type->info.udt;
    if (udt->printVec && this == &field->get) {
      ZuVStream stream{s};
      udt->printVec(o, stream, udt, fmt);
    } else
      printUDTVec(s, get<Code>(o, i), udt, fmt);
  // ZuVArray::all visits the elements synchronously.
  // @z{push; disable: escaping_callback_borrow}
  } else if constexpr (Code == ZfFieldTC::CStringVec) {
    s << fmt.vecOpen;
    bool first = true;
    CStringVec vec{get<Code>(o, i)};
    vec.all([&s, &first, &fmt](const char *v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      s << Print::EscapedCString{v};
    });
    s << fmt.vecClose;
  } else if constexpr (Code == ZfFieldTC::StringVec) {
    s << fmt.vecOpen;
    bool first = true;
    StringVec vec{get<Code>(o, i)};
    vec.all([&s, &first, &fmt](ZuCSpan v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      s << Print::EscapedString{v};
    });
    s << fmt.vecClose;
  } else if constexpr (Code == ZfFieldTC::BytesVec) {
    s << fmt.vecOpen;
    bool first = true;
    BytesVec vec{get<Code>(o, i)};
    vec.all([&s, &fmt, &first, field](ZuBSpan v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      ZuVStream stream{s};
      printBytes(stream, v, field->fmt->bytesFmt);
    });
    s << fmt.vecClose;
  }

#define ZfVField_printIntVec(width) \
  else if constexpr (Code == ZfFieldTC::Int##width##Vec) {  \
    s << fmt.vecOpen;  \
    Int##width##Vec vec{get<Code>(o, i)};  \
    bool first = true;  \
    vec.all([&s, field, &fmt, &first](ZuBox<int##width##_t> v) {  \
      if (!first) \
	printDelim(s, fmt.vecDelim, fmt.compact); \
      else \
	first = false; \
      ZfVField_printInt_(s, v, field, fmt);  \
    });  \
    s << fmt.vecClose;  \
  } \
  else if constexpr (Code == ZfFieldTC::UInt##width##Vec) {  \
    s << fmt.vecOpen;  \
    UInt##width##Vec vec{get<Code>(o, i)};  \
    bool first = true;  \
    vec.all([&s, field, &fmt, &first](ZuBox<uint##width##_t> v) {  \
      if (!first) \
	printDelim(s, fmt.vecDelim, fmt.compact); \
      else \
	first = false; \
      ZfVField_printInt_(s, v, field, fmt);  \
    });  \
    s << fmt.vecClose;  \
  }
  ZfVField_printIntVec(8)
  ZfVField_printIntVec(16)
  ZfVField_printIntVec(32)
  ZfVField_printIntVec(64)
  ZfVField_printIntVec(128)

  else if constexpr (Code == ZfFieldTC::FloatVec) {
    s << fmt.vecOpen;
    FloatVec vec{get<Code>(o, i)};
    bool first = true;
    vec.all([&s, &fmt, &first, field](ZuBox<double> v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      printNumber(s, v, field, fmt);
    });
    s << fmt.vecClose;
  } else if constexpr (Code == ZfFieldTC::FixedVec) {
    s << fmt.vecOpen;
    FixedVec vec{get<Code>(o, i)};
    bool first = true;
    vec.all([&s, &fmt, &first, field](const ZuFixed &v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      printNumber(s, v, field, fmt);
    });
    s << fmt.vecClose;
  } else if constexpr (Code == ZfFieldTC::DecimalVec) {
    s << fmt.vecOpen;
    DecimalVec vec{get<Code>(o, i)};
    bool first = true;
    vec.all([&s, &fmt, &first, field](const ZuDecimal &v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      printNumber(s, v, field, fmt);
    });
    s << fmt.vecClose;
  } else if constexpr (Code == ZfFieldTC::TimeVec) {
    s << fmt.vecOpen;
    bool first = true;
    TimeVec vec{get<Code>(o, i)};
    vec.all([&s, &fmt, &first, field](const ZuTime &v_) {
      ZuDateTime v{v_};
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      printDateTime(s, v, field, fmt);
    });
    s << fmt.vecClose;
  } else if constexpr (Code == ZfFieldTC::DateTimeVec) {
    s << fmt.vecOpen;
    bool first = true;
    DateTimeVec vec{get<Code>(o, i)};
    vec.all([&s, &fmt, &first, field](const ZuDateTime &v) {
      if (!first)
	printDelim(s, fmt.vecDelim, fmt.compact);
      else
	first = false;
      printDateTime(s, v, field, fmt);
    });
    s << fmt.vecClose;
  }
  // @z{pop}
}

namespace VecScan {

ZfExtern void scanUDT(void *, unsigned, ZuCSpan, const ZfVField *, const ZtVFmt &);

// Validate the entire scope before visiting complete elements.
template <bool Framed = false, typename L>
inline bool scan(ZuCSpan s, const ZtVFmt &fmt, L &&l) {
  int complete = Scan::vec(s, fmt);
  if (complete < 0) return false;
  s.trim();
  while (s) {
    auto elem = s;
    bool next = Scan::elem(elem, fmt);
    if (!next && !complete && !Framed) break;
    auto length = elem.length();
    if (!l(elem) || !next) break;
    elem.trim();
    if (elem) break;
    s.offset(length + fmt.vecDelim.length());
    s.trim();
  }
  return true;
}

} // VecScan

inline ZuCSpan numberSpan(ZuCSpan s, const ZfVField *field)
{
  s.trim();
  if (field->fmt->numberString && s.length() >= 2 &&
      s[0] == '"' && s[s.length() - 1] == '"') {
    s.offset(1);
    s.trunc(s.length() - 1);
    s.trim();
  }
  return s;
}

template <typename T>
int scanNumber(T &v, ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt)
{
  auto delim = numberFmt(field, fmt).comma();
  if (!delim) return v.scan(s);
  if (s.length() > INT_MAX) return -1;
  auto buf = ZmScratch(char, unsigned(s.length()));
  for (char c : s) if (c != delim) buf.push(c);
  if (v.scan(ZuCSpan{buf}) != int(buf.length())) return -1;
  return int(s.length());
}

// VSet scan functions
template <typename T>
int ZfVField_scanGrouped_(ZuBox<T> &v, ZuCSpan s, char delim)
{
  if (!s) return -1;
  bool negative = ZuTraits<T>::IsSigned && s[0] == '-';
  uint64_t i = negative;
  typename Zu_aton::Unsigned<T>::T value = 0;
  for (auto n = s.length(); i < n; ++i) {
    char c = s[i];
    if (c >= '0' && c <= '9')
      value = value * 10 + (c - '0');
    else if (c != delim)
      break;
  }
  if (!i || (negative && i == 1 && s.length() > 1)) return -1;
  v = static_cast<T>(negative ? -value : value);
  return int(i);
}

template <typename T>
T ZfVField_scanInt_(ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt)
{
  s = numberSpan(s, field);
  if (ZuUnlikely(field->props & ZfVFieldProp::Enum()))
    return field->type->info.enum_->scan(s);
  if (ZuUnlikely(field->props & ZfVFieldProp::Flags()))
    return field->type->info.flags->scan(s, flagsFmt(field, fmt));
  if ((field->props & ZfVFieldProp::Hex()) || numberFmt(field, fmt).hex())
    return ZuBox<T>{ZuFmt::Hex<>{}, s};
  if (auto delim = numberFmt(field, fmt).comma()) {
    ZuBox<T> v;
    ZfVField_scanGrouped_<T>(v, s, delim);
    return v;
  }
  return ZuBox<T>{s};
}

template <typename T>
int ZfVField_scanIntVec_(
  ZuBox<T> &v, ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt)
{
  if (ZuUnlikely(field->props & ZfVFieldProp::Enum())) {
    auto v_ = field->type->info.enum_->scan(s);
    v = v_;
    if (v_ < 0) return -1;
    return int(s.length());
  }
  if (ZuUnlikely(field->props & ZfVFieldProp::Flags())) {
    auto v_ = field->type->info.flags->scan(s, flagsFmt(field, fmt));
    v = v_;
    if (!v_) return -1;
    return int(s.length());
  }
  if ((field->props & ZfVFieldProp::Hex()) || numberFmt(field, fmt).hex())
    return v.template scan<ZuFmt::Hex<>>(s);
  if (auto delim = numberFmt(field, fmt).comma()) return ZfVField_scanGrouped_<T>(v, s, delim);
  return v.scan(s);
}

template <unsigned Code, ZuIfT<(Code < ZfFieldTC::N), int>>
inline void
VSet::scan(
  void *o, unsigned i, ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt
) const {
  if (!field->writable) return;
  if constexpr (Code == ZfFieldTC::CString) {
    if (!s) {
      set_.cstring(o, i, nullptr);
      return;
    }
    unsigned n = s.length() + 1;
    auto buf = ZmScratch(char, n);
    buf.length(n);
    buf.length(Scan::string(buf, s));
    buf.push('\0');
    set_.cstring(o, i, buf.data());
  } else if constexpr (Code == ZfFieldTC::String) {
    if (!s) {
      set_.string(o, i, s);
      return;
    }
    unsigned n = s.length();
    auto buf = ZmScratch(char, n);
    buf.length(n);
    buf.length(Scan::string(buf, s));
    set_.string(o, i, buf);
  } else if constexpr (Code == ZfFieldTC::Bytes) {
    auto buf = ZtScratch(ZtBArray<>, s.length());
    buf.length(s.length());
    buf.length(scanBytes(buf, s, field->fmt->bytesFmt));
    set_.bytes(o, i, buf);
  } else if constexpr (Code == ZfFieldTC::Bool) {
    set_.bool_(o, i, ZtScanBool(s));
  }

#define ZfVField_scanInt(width) \
  else if constexpr (Code == ZfFieldTC::Int##width) {  \
    set_.int##width(o, i, ZfVField_scanInt_<int##width##_t>(s, field, fmt));  \
  } \
  else if constexpr (Code == ZfFieldTC::UInt##width) {  \
    set_.uint##width(o, i, ZfVField_scanInt_<uint##width##_t>(s, field, fmt));  \
  }

  ZfVField_scanInt(8)
  ZfVField_scanInt(16)
  ZfVField_scanInt(32)
  ZfVField_scanInt(64)
  ZfVField_scanInt(128)

  else if constexpr (Code == ZfFieldTC::Float) {
    ZuBox<double> v;
    scanNumber(v, numberSpan(s, field), field, fmt);
    set_.float_(o, i, v);
  } else if constexpr (Code == ZfFieldTC::Fixed) {
    ZuFixed v;
    scanNumber(v, numberSpan(s, field), field, fmt);
    set_.fixed(o, i, v);
  } else if constexpr (Code == ZfFieldTC::Decimal) {
    ZuDecimal v;
    scanNumber(v, numberSpan(s, field), field, fmt);
    set_.decimal(o, i, v);
  } else if constexpr (Code == ZfFieldTC::Time || Code == ZfFieldTC::DateTime) {
    ZuDateTime v;
    if (!field->fmt->defaultTime()) {
      s.trim();
      scanTime(v, s, *field->fmt);
    } else
      v.scan(fmt.dateScan, s);
    if constexpr (Code == ZfFieldTC::Time)
      set_.time(o, i, v.as_time());
    else
      set_.dateTime(o, i, v);
  } else if constexpr (Code == ZfFieldTC::UDT) {
    auto tail = s;
    tail.trim();
    bool wrapped = fmt.udtOpen && tail.match(fmt.udtOpen);
    ZuCSpan body = s;
    if (wrapped && !Scan::udt(tail, fmt, body)) return;
    auto udt = field->type->info.udt;
    if (udt->scan && (udt->nativeScan || wrapped))
      udt->scan(set_.udt, o, i, body, fmt);
  } else if constexpr (Code == ZfFieldTC::UDTVec) {
    VecScan::scanUDT(o, i, s, field, fmt);
  } else if constexpr (ZfFieldTC::IsVec<Code>{}) {
    enum { ElemCode = ZfFieldTC::Elem<Code>{} };
    using Elem = ZfFieldTC::Type<ElemCode>;
    using Elems = ZtArray<Elem, ZtArrayHeapID<"ZfStruct.Scan">>;
    auto elems = ZtScratch(Elems, 8);
    bool indexed = field->props & ZfVFieldProp::Mutable();
    using View = decltype(field->get.get<Code>(o, i));
    View view;
    if (indexed) {
      view = field->get.get<Code>(o, i);
      if (!view.writable()) return;
    }
    uint64_t j = 0;
    auto push = [&elems, &view, &j, indexed](Elem v) {
      if (indexed)
	view[j++] = v;
      else
	elems.push(v);
    };
    if constexpr (ElemCode == ZfFieldTC::CString || ElemCode == ZfFieldTC::String ||
	ElemCode == ZfFieldTC::Bytes) {
      // Keep all decoded spans alive until the field setter has copied them.
      if (ZuUnlikely(s.length() >= UINT_MAX)) return;
      unsigned size = s.length() + 1;
      auto buf = ZmScratch(char, size);
      buf.length(size);
      ZuSpan<char> dst{buf};
      if (!VecScan::scan(s, fmt, [&dst, &push, indexed, field](ZuCSpan &s) {
	static_cast<void>(field); // used only for bytes
	if constexpr (ElemCode == ZfFieldTC::Bytes) {
	  ZuSpan<uint8_t> bytes{dst};
	  auto len = scanBytes(bytes, s, field->fmt->bytesFmt);
	  if (!len && field->fmt->bytesFmt != ZtBytesFmt::Raw) return false;
	  push({bytes.data(), len});
	  if (!indexed) dst.offset(len);
	  s.offset(s.length());
	} else {
	  auto before = s.length();
	  unsigned n = Scan::strElem(dst, s, {}, {});
	  if (s.length() == before) return false;
	  if constexpr (ElemCode == ZfFieldTC::CString) {
	    dst[n] = 0;
	    push(dst.data());
	    if (!indexed) dst.offset(n + 1);
	  } else {
	    push(ZuCSpan{dst.data(), n});
	    if (!indexed) dst.offset(n);
	  }
	}
	return true;
      })) return;
      if (!indexed) set<Code>(o, i, static_cast<const Elems &>(elems));
    } else {
      if (!VecScan::scan(s, fmt, [&push, field, &fmt](ZuCSpan &s) {
	int n;
	if constexpr (ElemCode == ZfFieldTC::Time || ElemCode == ZfFieldTC::DateTime) {
	  ZuDateTime v;
	  n = field->fmt->defaultTime() ?
	    v.scan(fmt.dateScan, s) : scanTime(v, s, *field->fmt);
	  if (n <= 0) return false;
	  if constexpr (ElemCode == ZfFieldTC::Time)
	    push(v.as_time());
	  else
	    push(v);
	} else {
	  auto value = numberSpan(s, field);
	  if constexpr (ElemCode >= ZfFieldTC::Int8 && ElemCode <= ZfFieldTC::UInt128) {
	    ZuBox<Elem> v;
	    n = ZfVField_scanIntVec_<Elem>(v, value, field, fmt);
	    if (n <= 0) return false;
	    push(v.val());
	  } else {
	    ZuIf<ElemCode == ZfFieldTC::Float, ZuBox<double>, Elem> v;
	    n = scanNumber(v, value, field, fmt);
	    if (n <= 0) return false;
	    push(v);
	  }
	  if (field->fmt->numberString) n = s.length();
	}
	s.offset(n);
	return true;
      })) return;
      if (!indexed) set<Code>(o, i, static_cast<const Elems &>(elems));
    }
  }
}

} // ZfStruct_

// ZfField extends ZuField for compile-time reflection
template <typename Base_>
struct ZfField_ : public Base_ {
  using Base = Base_;
  using Orig = Base;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  static constexpr ZfVFieldProp::T vprops() {
    return ZfVFieldProp::Value<Props>{};
  }
};

// --- CString

template <typename T, typename Props>
struct ZfFieldType_CString;
template <typename Props_>
struct ZfFieldType_CString<char *, Props_> : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::CString };
  using T = char *;
  using Props = Props_;
  template <typename = ZtFmt::Default>
  using Print = ZfStruct_::Print::EscapedCString;
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::CString, T, Props> :
    public ZfFieldType_CString<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_CString;
template <typename Props>
struct ZfVFieldType_CString<char *, Props> : public ZfVFieldType {
  using T = char *;
  ZfVFieldType_CString() : ZfVFieldType{
    .code = ZfFieldTC::CString,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename Props>
ZfVFieldType *ZfFieldType_CString<char *, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_CString<char *, Props>>::instance();
}

template <auto Def, typename = void>
struct ZfFieldDefltFn : public ZuFalse { };
template <auto Def>
struct ZfFieldDefltFn<Def, decltype(Def(), void())> : public ZuTrue { };

template <typename Props, auto Def>
static constexpr decltype(auto) ZfFieldDeflt() {
  if constexpr (ZuFieldProp::HasDeflt<Props>{})
    return ZuFieldProp::GetDeflt<Props>::deflt();
  else if constexpr (ZfFieldDefltFn<Def>{})
    return Def();
  else
    return (Def);
};

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_CString : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_CString<Override<Base>>;
  using O = Base::O;
  using T = const char *;
  using Props = Base::Props;
  using Type =
    ZfFieldType_CString<char *, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.cstring = [](const void *o, unsigned) -> const char * {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.cstring = [](void *, unsigned, const char *) { }}};
  }
  static const char *deflt() {
    return ZfFieldDeflt<Props, static_cast<const char *>(nullptr)>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.cstring = [](const void *o, unsigned) -> const char * {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt: return deflt();
	default:    return nullptr;
      }
    }}};
  }
};
template <typename Base>
struct ZfField_CString<Base, false> :
    public ZfField_CString<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.cstring = [](void *o_, unsigned, const char *s) {
      O &o = *static_cast<O *>(o_);
      auto ptr = Base::get(o);
      Base::set(o, s ? strdup(s) : nullptr);
      if (ptr) ::free(ptr);
    }}};
  }
};

// --- String

template <typename T_, typename Props_>
struct ZfFieldType_String : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::String };
  using T = T_;
  using Props = Props_;
  template <typename = ZtFmt::Default>
  using Print = ZfStruct_::Print::EscapedString;
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::String, T, Props> :
    public ZfFieldType_String<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_String : public ZfVFieldType {
  ZfVFieldType_String() : ZfVFieldType{
    .code = ZfFieldTC::String,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_String<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_String<T, Props>>::instance();
}

template <typename Base, typename = void>
struct ZfField_String_Get {
  static ZfVFieldGet getFn() {
    using O = Base::O;
    return {.get_ = {.string = [](const void *o, unsigned) -> ZuCSpan {
      using T = decltype(Base::get(ZuDeclVal<const O &>()));
      using Char = decltype(ZuDeclVal<const T &>()[0]);
      if constexpr (ZuIsCRef<T>{} && sizeof(Char) == 1) {
	// field get returns a cref - elide the copy
	return Base::get(*static_cast<const O *>(o));
      } else if constexpr (sizeof(Char) == 1) {
	// field get returns a temporary - stash it
	using V = ZuDecay<T>;
	auto &v = ZmTLS<V, getFn>();
	v = Base::get(*static_cast<const O *>(o));
	return v;
      } else {
	// field get returns a wide string - copy it and stash it
	using String = ZtString<ZtStringHeapID_<ZmHeapID_<ZuDecay<T>>>>;
	auto &v = ZmTLS<String, getFn>();
	v = Base::get(*static_cast<const O *>(o));
	return v;
      }
    }}};
  }
};
template <typename Base>
struct ZfField_String_Get<Base,
    decltype(&Base::get(ZuDeclVal<const typename Base::O &>()), void())> {
  static ZfVFieldGet getFn() {
    using O = Base::O;
    // field get() returns a crvalue
    return {.get_ = {.string = [](const void *o, unsigned) -> ZuCSpan {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
};

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_String :
    public ZfField_<Base>,
    public ZfField_String_Get<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_String<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_String<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldSet setFn() {
    return {.set_ = {.string = [](void *, unsigned, ZuCSpan) { }}};
  }
  static constexpr ZuCSpan deflt() {
    return ZfFieldDeflt<Props, [] { return ZuCSpan{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.string = [](const void *o, unsigned) -> ZuCSpan {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt: return deflt();
	default:    return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_String<Base, false> :
    public ZfField_String<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.string = [](void *o, unsigned, ZuCSpan s) {
      Base::set(*static_cast<O *>(o), s);
    }}};
  }
};

// --- Bytes

template <typename T_, typename Props_>
struct ZfFieldType_Bytes : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::Bytes };
  using T = T_;
  using Props = Props_;
  template <typename = ZtFmt::Default>
  using Print = ZfStruct_::Print::Bytes;
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::Bytes, T, Props> :
    public ZfFieldType_Bytes<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_Bytes : public ZfVFieldType {
  ZfVFieldType_Bytes() : ZfVFieldType{
    .code = ZfFieldTC::Bytes,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_Bytes<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_Bytes<T, Props>>::instance();
}

template <typename Base, typename = void>
struct ZfField_Bytes_Get {
  static ZfVFieldGet getFn() {
    using O = Base::O;
    // field get() returns a temporary
    return {.get_ = {.bytes = [](const void *o, unsigned) -> ZuBSpan {
      auto &v = ZmTLS<ZtBArray, getFn>();
      v = Base::get(*static_cast<const O *>(o));
      return v;
    }}};
  }
};
template <typename Base>
struct ZfField_Bytes_Get<Base,
    decltype(&Base::get(ZuDeclVal<const typename Base::O &>()), void())> {
  static ZfVFieldGet getFn() {
    using O = Base::O;
    // field get() returns a crvalue
    return {.get_ = {.bytes = [](const void *o, unsigned) -> ZuBSpan {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
};
template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_Bytes :
    public ZfField_<Base>,
    public ZfField_Bytes_Get<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_Bytes<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_Bytes<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldSet setFn() {
    return {.set_ = {.bytes = [](void *, unsigned, ZuBSpan) { }}};
  }
  static constexpr ZuBSpan deflt() {
    return ZfFieldDeflt<Props, [] { return ZuBSpan{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.bytes = [](const void *o, unsigned) -> ZuBSpan {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt: return deflt();
	default:    return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_Bytes<Base, false> :
    public ZfField_Bytes<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.bytes = [](void *o, unsigned, ZuBSpan v) {
      Base::set(*static_cast<O *>(o), v);
    }}};
  }
};

// --- Bool

template <typename T_, typename Props_>
struct ZfFieldType_Bool : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::Bool };
  using T = T_;
  using Props = Props_;
  template <typename = ZtFmt::Default> struct Print {
    bool v;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      return s << (print.v ? '1' : '0');
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::Bool, T, Props> :
    public ZfFieldType_Bool<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_Bool : public ZfVFieldType {
  ZfVFieldType_Bool() : ZfVFieldType{
    .code = ZfFieldTC::Bool,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_Bool<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_Bool<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_Bool : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_Bool<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_Bool<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.bool_ = [](const void *o, unsigned) -> bool {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.bool_ = [](void *, unsigned, bool) { }}};
  }
  static constexpr bool deflt() {
    return ZfFieldDeflt<Props, false>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.bool_ = [](const void *o, unsigned) -> bool {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
	case Minimum: return false;
	case Maximum: return true;
	default:      return false;
      }
    }}};
  }
};
template <typename Base>
struct ZfField_Bool<Base, false> :
    public ZfField_Bool<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.bool_ = [](void *o, unsigned, bool v) {
      Base::set(*static_cast<O *>(o), v);
    }}};
  }
};

// --- {Int,UInt}{8,16,32,64,128}

template <typename Props, typename Fmt, typename B>
struct ZfFieldPrintInt {
  B	value;

  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const ZfFieldPrintInt &v) {
    using namespace ZuFieldProp;
    if constexpr (ZuFieldProp::HasEnum<Props>{})
      return s << GetEnum<Props>::v2s(v.value);
    else if constexpr (ZuFieldProp::HasFlags<Props>{})
      return s << typename GetFlags<Props>::Print(v.value, Fmt::FlagsDelim());
    else if constexpr (ZuTypeIn<ZuFieldProp::Hex, Props>{})
      return s << v.value.template hex<false, Fmt>();
    else
      return s << v.value.template fmt<Fmt>();
  }
};

// returns true if:
// - no range is specified
// - value was within range
// - value was already null;
// returns false and sets value to null if:
// - value was out of range
template <typename Props, typename T>
inline bool ZfFieldLimit(T &v) {
  if constexpr (!ZuFieldProp::HasRange<Props>{}) {
    return true;
  } else {
    if (ZuCmp<T>::null(v)) return true;
    using Range = ZuFieldProp::GetRange<Props>;
    if ((!ZuCmp<T>::null(Range::minimum()) && v < Range::minimum()) ||
	(!ZuCmp<T>::null(Range::maximum()) && v > Range::maximum())) {
      v = ZuCmp<T>::null();
      return false;
    }
    return true;
  }
}

template <typename Props, typename Fmt, typename B>
struct ZfFieldScanInt {
  B	value;

  using Result = ZuTuple<int, B>;

  ZfFieldScanInt() = default;
  ZfFieldScanInt(ZuCSpan s) { scan(s); }

  int scan(ZuCSpan s) {
    auto r = eov(s);
    value = r.template p<1>();
    return r.template p<0>();
  }
  static Result eov(ZuCSpan s) {
    using namespace ZuFieldProp;
    if constexpr (ZuFieldProp::HasEnum<Props>{}) {
      using Map = ZuFieldProp::GetEnum<Props>;
      auto i = Map::match(s);
      if (i < 0) return {-1, B{}};
      return validate({int(Map::v2s(i).length()), B{i}});
    } else if constexpr (ZuFieldProp::HasFlags<Props>{}) {
      using Map = ZuFieldProp::GetFlags<Props>;
      using Scan = Map::Scan;
      auto r = Scan::eov(s, Fmt::FlagsDelim());
      if (r.template p<0>() < 0) return {-1, B{}};
      return validate({r.template p<0>(), B{r.template p<1>().val()}});
    } else if constexpr (ZuTypeIn<ZuFieldProp::Hex, Props>{}) {
      // hex case is immaterial in scanning
      return validate(B::template eov<ZuFmt::Hex<false, Fmt>>(s));
    } else {
      return validate(B::template eov<Fmt>(s));
    }
  }
  static Result validate(Result r) {
    if constexpr (!ZuFieldProp::HasRange<Props>{}) {
      return r;
    } else {
      if (r.template p<0>() < 0) return r;
      using Range = ZuFieldProp::GetRange<Props>;
      if (r.template p<1>() < Range::minimum() ||
	  r.template p<1>() > Range::maximum())
	return {-1, B{}};
      return r;
    }
  }
};

template <typename T, typename Props, auto Min, auto Max>
struct ZfFieldRange {
  static constexpr T minimum() {
    if constexpr (ZuFieldProp::HasRange<Props>{})
      return ZuFieldProp::GetRange<Props>::minimum();
    else
      return Min();
  }
  static constexpr T maximum() {
    if constexpr (ZuFieldProp::HasRange<Props>{})
      return ZuFieldProp::GetRange<Props>::maximum();
    else
      return Max();
  }
};

#define ZfField_Int(Code_, Type_) \
template <typename T_, typename Props_> \
struct ZfFieldType_##Code_ : public ZfFieldType_<Props_> { \
  enum { Code = ZfFieldTC::Code_ }; \
  using T = T_; \
  using Props = Props_; \
  template <typename Fmt = ZtFmt::Default> struct Print { \
    ZuBox<T> v; \
    template <typename S> \
    friend inline decltype(auto) operator <<(S &s, const Print &print) { \
      return s << ZfFieldPrintInt<Props, Fmt, ZuBox<T>>(print.v); \
    } \
  }; \
  inline static ZfVFieldType *vtype(); \
}; \
template <typename T, typename Props> \
struct ZfFieldType<ZfFieldTC::Code_, T, Props> : \
    public ZfFieldType_##Code_<T, Props> { }; \
 \
template < \
  typename T, typename Props, \
  bool = ZuFieldProp::HasEnum<Props>{}, \
  bool = ZuFieldProp::HasFlags<Props>{}> \
struct ZfVFieldType_##Code_; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_<T, Props, false, false> : public ZfVFieldType { \
  ZfVFieldType_##Code_() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.null = nullptr} \
  } { } \
}; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_<T, Props, true, false> : public ZfVFieldType { \
  ZfVFieldType_##Code_() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.enum_ = ZfVFieldEnum_<ZuFieldProp::GetEnum<Props>>::instance()} \
  } { } \
}; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_<T, Props, false, true> : public ZfVFieldType { \
  ZfVFieldType_##Code_() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.flags = ZfVFieldFlags_<ZuFieldProp::GetFlags<Props>>::instance()} \
  } { } \
}; \
template <typename T, typename Props> \
ZfVFieldType *ZfFieldType_##Code_<T, Props>::vtype() { \
  return ZmSingleton<ZfVFieldType_##Code_<T, Props>>::instance(); \
} \
 \
template <typename T> \
struct ZfFieldType_##Code_##_Def { \
  static constexpr auto minimum() { return ZuCmp<T>::minimum(); } \
  static constexpr auto maximum() { return ZuCmp<T>::maximum(); } \
}; \
template <typename Base, bool = !ZfFieldWritable<Base>{}> \
struct ZfField_##Code_ : public ZfField_<Base> { \
  template <template <typename> class Override> \
  using Adapt = ZfField_##Code_<Override<Base>>; \
  using O = Base::O; \
  using T = Base::T; \
  using Props = Base::Props; \
  using Range = ZfFieldRange<T, Props, \
    ZfFieldType_##Code_##_Def<T>::minimum, \
    ZfFieldType_##Code_##_Def<T>::maximum>; \
  using Type = ZfFieldType_##Code_<T, ZuTypeGrep<ZfFieldType_Props, Props>>; \
  enum { Code = Type::Code }; \
  static ZfVFieldGet getFn() { \
    return {.get_ = {.Type_= [](const void *o, unsigned) -> Type_##_t { \
      return Base::get(*static_cast<const O *>(o)); \
    }}}; \
  } \
  static ZfVFieldSet setFn() { \
    return {.set_ = {.Type_= [](void *, unsigned, Type_##_t) { }}}; \
  } \
  static constexpr auto deflt() { \
    return ZfFieldDeflt<Props, [] { return ZuCmp<T>::null(); }>(); \
  } \
  static constexpr auto minimum() { return Range::minimum(); } \
  static constexpr auto maximum() { return Range::maximum(); } \
  static ZfVFieldGet constantFn() { \
    using namespace ZfVFieldConstant; \
    return {.get_ = {.Type_= [](const void *o, unsigned) -> Type_##_t { \
      switch (int(reinterpret_cast<uintptr_t>(o))) { \
	case Deflt:   return deflt(); \
	case Minimum: return minimum(); \
	case Maximum: return maximum(); \
	default:      return ZuCmp<Type_##_t>::null(); \
      } \
    }}}; \
  } \
}; \
template <typename Base> \
struct ZfField_##Code_<Base, false> : \
    public ZfField_##Code_<Base, true> { \
  using O = Base::O; \
  using T = Base::T; \
  static ZfVFieldSet setFn() { \
    return {.set_ = {.Type_= [](void *o, unsigned, Type_##_t v) { \
      Base::set(*static_cast<O *>(o), v); \
    }}}; \
  } \
};

ZfField_Int(Int8, int8);
ZfField_Int(UInt8, uint8);
ZfField_Int(Int16, int16);
ZfField_Int(UInt16, uint16);
ZfField_Int(Int32, int32);
ZfField_Int(UInt32, uint32);
ZfField_Int(Int64, int64);
ZfField_Int(UInt64, uint64);
ZfField_Int(Int128, int128);
ZfField_Int(UInt128, uint128);

// --- Float

template <typename T_, typename Props_>
struct ZfFieldType_Float : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::Float };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    ZuBox<ZuFPType<sizeof(T)>> v;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      if constexpr (ZuFieldProp::HasNDP<Props>{})
	return
	  s << print.v.template fp<ZuFieldProp::GetNDP<Props>{}, '\0', Fmt>();
      else
	return s << print.v.template fmt<Fmt>();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::Float, T, Props> :
    public ZfFieldType_Float<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_Float : public ZfVFieldType {
  ZfVFieldType_Float() : ZfVFieldType{
    .code = ZfFieldTC::Float,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_Float<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_Float<T, Props>>::instance();
}

template <typename T>
struct ZfField_Float_Def {
  static constexpr auto minimum() { return T{-ZuFP<ZuUnder<T>>::inf()}; }
  static constexpr auto maximum() { return T{ZuFP<ZuUnder<T>>::inf()}; }
};
template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_Float : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_Float<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Range = ZfFieldRange<T, Props,
    ZfField_Float_Def<T>::minimum, ZfField_Float_Def<T>::maximum>;
  using Type = ZfFieldType_Float<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.float_ = [](const void *o, unsigned) -> double {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.float_ = [](void *, unsigned, double) { }}};
  }
  static constexpr auto deflt() {
    return ZfFieldDeflt<Props, [] { return ZuCmp<T>::null(); }>();
  }
  static constexpr auto minimum() { return Range::minimum(); }
  static constexpr auto maximum() { return Range::maximum(); }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.float_ = [](const void *o, unsigned) -> double {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
	case Minimum: return minimum();
	case Maximum: return maximum();
	default:      return ZuCmp<double>::null();
      }
    }}};
  }
};
template <typename Base>
struct ZfField_Float<Base, false> :
    public ZfField_Float<Base, true> {
  using O = Base::O;
  using T = Base::T;
  static ZfVFieldSet setFn() {
    return {.set_ = {.float_ = [](void *o, unsigned, double v) {
      Base::set(*static_cast<O *>(o), v);
    }}};
  }
};

// --- Fixed

template <typename T_, typename Props_>
struct ZfFieldType_Fixed : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::Fixed };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    ZuFixed v;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      if constexpr (ZuFieldProp::HasNDP<Props>{})
	return
	  s << print.v.template fp<ZuFieldProp::GetNDP<Props>{}, '\0', Fmt>();
      else
	return s << print.v.template fmt<Fmt>();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::Fixed, T, Props> :
    public ZfFieldType_Fixed<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_Fixed : public ZfVFieldType {
  ZfVFieldType_Fixed() : ZfVFieldType{
    .code = ZfFieldTC::Fixed,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_Fixed<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_Fixed<T, Props>>::instance();
}

struct ZfField_Fixed_Def {
  static constexpr ZuFixed minimum() { return {ZuFixedMin, 0}; }
  static constexpr ZuFixed maximum() { return {ZuFixedMax, 0}; }
};
template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_Fixed : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_Fixed<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Range = ZfFieldRange<T, Props,
    ZfField_Fixed_Def::minimum, ZfField_Fixed_Def::maximum>;
  using Type = ZfFieldType_Fixed<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.fixed = [](const void *o, unsigned) -> ZuFixed {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.fixed = [](void *, unsigned, ZuFixed) { }}};
  }
  static constexpr auto deflt() {
    return ZfFieldDeflt<Props, ZuFixed{}>();
  }
  static constexpr auto minimum() { return Range::minimum(); }
  static constexpr auto maximum() { return Range::maximum(); }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.fixed = [](const void *o, unsigned) -> ZuFixed {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
	case Minimum: return minimum();
	case Maximum: return maximum();
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_Fixed<Base, false> :
    public ZfField_Fixed<Base, true> {
  using O = Base::O;
  using T = Base::T;
  static ZfVFieldSet setFn() {
    return {.set_ = {.fixed = [](void *o, unsigned, ZuFixed v) {
      Base::set(*static_cast<O *>(o), ZuMv(v));
    }}};
  }
};

// --- Decimal

template <typename T_, typename Props_>
struct ZfFieldType_Decimal : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::Decimal };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    ZuDecimal v;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      if constexpr (ZuFieldProp::HasNDP<Props>{})
	return
	  s << print.v.template fp<ZuFieldProp::GetNDP<Props>{}, '\0', Fmt>();
      else
	return s << print.v.template fmt<Fmt>();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::Decimal, T, Props> :
    public ZfFieldType_Decimal<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_Decimal : public ZfVFieldType {
  ZfVFieldType_Decimal() : ZfVFieldType{
    .code = ZfFieldTC::Decimal,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_Decimal<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_Decimal<T, Props>>::instance();
}

struct ZfField_Decimal_Def {
  static constexpr ZuDecimal minimum() {
    return {ZuDecimal::Unscaled{ZuDecimal::minimum()}};
  }
  static constexpr ZuDecimal maximum() {
    return {ZuDecimal::Unscaled{ZuDecimal::maximum()}};
  }
};
template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_Decimal : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_Decimal<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Range = ZfFieldRange<T, Props,
    ZfField_Decimal_Def::minimum, ZfField_Decimal_Def::maximum>;
  using Type = ZfFieldType_Decimal<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.decimal = [](const void *o, unsigned) -> ZuDecimal {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.decimal = [](void *, unsigned, ZuDecimal) { }}};
  }
  static constexpr auto deflt() {
    return ZfFieldDeflt<Props, ZuCmp<ZuDecimal>::null()>();
  }
  static constexpr auto minimum() { return Range::minimum(); }
  static constexpr auto maximum() { return Range::maximum(); }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.decimal = [](const void *o, unsigned) -> ZuDecimal {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
	case Minimum: return minimum();
	case Maximum: return maximum();
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_Decimal<Base, false> :
    public ZfField_Decimal<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.decimal = [](void *o, unsigned, ZuDecimal v) {
      Base::set(*static_cast<O *>(o), ZuMv(v));
    }}};
  }
};

// --- Time

template <typename T_, typename Props_>
struct ZfFieldType_Time : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::Time };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    ZuTime v;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      ZuDateTime v{print.v};
      return s << v.fmt(Fmt::DatePrint_());
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::Time, T, Props> :
    public ZfFieldType_Time<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_Time : public ZfVFieldType {
  ZfVFieldType_Time() : ZfVFieldType{
    .code = ZfFieldTC::Time,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_Time<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_Time<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_Time : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_Time<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_Time<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.time = [](const void *o, unsigned) -> ZuTime {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.time = [](void *, unsigned, ZuTime) { }}};
  }
  static constexpr auto deflt() {
    return ZfFieldDeflt<Props, [] { return ZuTime{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.time = [](const void *o, unsigned) -> ZuTime {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt: {
	  using Value = ZuIf<ZuIsConstructible<decltype(deflt()), ZuTime>{}, ZuTime, ZuCSpan>;
	  return ZuTime{Value{deflt()}};
	}
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_Time<Base, false> :
    public ZfField_Time<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.time = [](void *o, unsigned, ZuTime v) {
      Base::set(*static_cast<O *>(o), ZuMv(v));
    }}};
  }
};

// --- DateTime

template <typename T_, typename Props_>
struct ZfFieldType_DateTime : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::DateTime };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    ZuDateTime v;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      return s << print.v.fmt(Fmt::DatePrint_());
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::DateTime, T, Props> :
    public ZfFieldType_DateTime<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_DateTime : public ZfVFieldType {
  ZfVFieldType_DateTime() : ZfVFieldType{
    .code = ZfFieldTC::DateTime,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_DateTime<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_DateTime<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_DateTime : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_DateTime<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_DateTime<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.dateTime = [](const void *o, unsigned) -> ZuDateTime {
      return Base::get(*static_cast<const O *>(o));
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.dateTime = [](void *, unsigned, ZuDateTime) { }}};
  }
  static constexpr auto deflt() {
    return ZfFieldDeflt<Props, [] { return ZuDateTime{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.dateTime = [](const void *o, unsigned) -> ZuDateTime {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_DateTime<Base, false> :
    public ZfField_DateTime<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    return {.set_ = {.dateTime = [](void *o, unsigned, ZuDateTime v) {
      Base::set(*static_cast<O *>(o), ZuMv(v));
    }}};
  }
};

// --- UDT

template <typename O, typename Facet = ZuDefaultFacet<O>> struct ZfSchema;

template <typename Field, typename = void>
struct ZfReflectedField : public ZuFalse { };
template <typename Field>
struct ZfReflectedField<Field, decltype(Field::Type::Code, void())> : public ZuTrue { };

template <typename T, typename Facet = ZuDefaultFacet<T>>
using ZfReflected = ZuBool<!ZuIsSame<ZuStructured<T>, void>{} &&
  ZuTypeGrep<ZfReflectedField, ZuActiveFields<T, Facet>>::N == ZuActiveFields<T, Facet>::N>;

template <typename T, typename Facet>
using ZfReflectedWritable = ZuBool<ZfReflected<T, Facet>{} &&
  ZuTypeGrep<ZfFieldWritable, ZuActiveFields<T, Facet>>::N>;

struct ZfStructPrint : public ZuPrintDelegate {
  template <typename U>
  using Print_Filter =
    ZuBool<!ZuTypeIn<ZuFieldProp::Hidden, typename U::Props>{}>;
  template <typename Fmt = ZtFmt::Default, typename Facet = void, typename S, typename O>
  static void print(S &, const O &);
};

template <typename T, typename Fmt, typename = void>
struct ZfFieldType_UDT_HasFmt : public ZuFalse { };
template <typename T, typename Fmt>
struct ZfFieldType_UDT_HasFmt<T, Fmt,
  decltype(ZuDeclVal<const T &>().template fmt<Fmt>(), void())> :
    public ZuTrue { };

template <typename T_, typename Props_>
struct ZfFieldType_UDT : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::UDT };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default, typename Facet = ZuDefaultFacet<T>>
  struct Print {
    const T &v;

    template <typename S, typename U = T,
      typename = decltype(void(bool(ZfFieldType_UDT_HasFmt<U, Fmt>{})))>
    friend S &
    operator <<(S &s, const Print &print) {
      if constexpr (ZfFieldType_UDT_HasFmt<U, Fmt>{}) {
	s << Fmt::UDTOpen() << print.v.template fmt<Fmt>() << Fmt::UDTClose();
      } else if constexpr (ZfReflected<U, Facet>{}) {
	ZfStructPrint::print<Fmt, Facet>(s, print.v);
      } else {
	s << Fmt::UDTOpen() << print.v << Fmt::UDTClose();
      }
      return s;
    }
  };
  template <typename Facet = ZuDefaultFacet<T>>
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::UDT, T, Props> :
    public ZfFieldType_UDT<T, Props> { };

template <typename T, typename = void> struct ZfVFieldUDTStream : public ZuFalse { };
template <typename T> struct ZfVFieldUDTStream<T,
  decltype((ZuDeclVal<ZuVStream &>() << ZuDeclVal<const T &>()), void())> : public ZuTrue { };
template <typename T, typename = void> struct ZfVFieldUDTVFmt : public ZuFalse { };
template <typename T> struct ZfVFieldUDTVFmt<T, decltype(
    (ZuDeclVal<ZuVStream &>() <<
      ZuDeclVal<const T &>().vfmt(ZuDeclVal<const ZtVFmt &>())), void())> : public ZuTrue { };

template <typename T, typename = void>
struct ZfVFieldType_UDT_Scan {
  enum { Supported = false };
  static ZfVFieldScan scanFn() { return nullptr; }
};
template <typename T>
struct ZfVFieldType_UDT_Scan<
  T, ZuIfT<!ZuTraits<T>::IsArray,
    decltype((ZuDeclVal<T &>() = ZuCSpan()), void())>
> {
  enum { Supported = true };
  static auto scanFn() {
    return [](
      void (*set)(void *, unsigned, const void *), void *o, unsigned i,
      ZuCSpan s, const ZtVFmt &
    ) {
      if constexpr (ZuIsConstructible<ZuCSpan, T>{}) {
	T v{s};
	set(o, i, &v);
      } else {
	T v{};
	v = s;
	set(o, i, &v);
      }
    };
  }
};

template <typename T, typename Facet> ZfVFieldUDT *ZfVFieldUDTInfo();

template <typename T, typename Props, typename Facet>
struct ZfVFieldType_UDT : public ZfVFieldType {
  ZfVFieldType_UDT() : ZfVFieldType{
    .code = ZfFieldTC::UDT,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.udt = ZfVFieldUDTInfo<T, Facet>()}
  } { }
};
template <typename T, typename Props>
template <typename Facet>
ZfVFieldType *ZfFieldType_UDT<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_UDT<T, Props, Facet>>::instance();
}

template <typename T, typename = void>
struct ZfField_UDT_Null {
  static const void *value() { return nullptr; }
};
template <typename T>
struct ZfField_UDT_Null<T, decltype(T{}, void())> {
  static const void *value() {
    static T null_;
    return static_cast<const void *>(&null_);
  }
};
template <typename Base, typename = void>
struct ZfField_UDT_Get {
  enum { Address = false };
  static ZfVFieldGet getFn() {
    using O = Base::O;
    using T = Base::T;
    // field get() returns a temporary
    return {.get_ = {.udt = [](const void *o, unsigned) -> const void * {
      auto &v = ZmTLS<T, getFn>();
      v = Base::get(*static_cast<const O *>(o));
      return static_cast<const void *>(&v);
    }}};
  }
};
template <typename Base>
struct ZfField_UDT_Get<Base,
    decltype(&Base::get(ZuDeclVal<const typename Base::O &>()), void())> {
  enum { Address = true };
  static ZfVFieldGet getFn() {
    using O = Base::O;
    // field get() returns a reference to the stored value
    return {.get_ = {.udt = [](const void *o, unsigned) -> const void * {
      return static_cast<const void *>(&Base::get(*static_cast<const O *>(o)));
    }}};
  }
};
template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_UDT :
    public ZfField_<Base>,
    public ZfField_UDT_Get<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_UDT<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_UDT<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  enum { Code = Type::Code };
  static ZfVFieldSet setFn() {
    return {.set_ = {.udt = [](void *, unsigned, const void *) { }}};
  }
  static constexpr decltype(auto) deflt() {
    return ZfFieldDeflt<Props, [] {
      if constexpr (ZuIsDefltConstructible<T>{}) return T{};
    }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.udt = [](const void *o, unsigned) -> const void * {
      if constexpr (ZuIsSame<decltype(deflt()), T>{} ||
	  ZuIsConstructible<decltype(deflt()), T>{}) {
	switch (int(reinterpret_cast<uintptr_t>(o))) {
	  case Deflt: {
	    static T deflt_{deflt()};
	    return static_cast<const void *>(&deflt_);
	  }
	  default: return ZfField_UDT_Null<T>::value();
	}
      } else {
	return nullptr;
      }
    }}};
  }
};
template <typename Base>
struct ZfField_UDT<Base, false> :
    public ZfField_UDT<Base, true> {
  using O = Base::O;
  using T = Base::T;
  template <typename Facet> static ZfVFieldScan scanUDTFn();
  static ZfVFieldSet setFn() {
    return {.set_ = {.udt = [](void *o, unsigned, const void *p) {
      Base::set(*static_cast<O *>(o), *static_cast<const T *>(p));
    }}};
  }
};

namespace ZfStruct_ {

template <typename Vec>
Vec vecRO(Vec view) {
  view.readOnly();
  return view;
}

template <typename Vec, typename A>
Vec vecView(A &array, bool writable) {
  using T = ZuStrip<A>;
  if (writable) return Vec{const_cast<T &>(array)};
  return Vec{static_cast<const T &>(array)};
}

template <typename Vec, bool Write, typename A>
Vec vecBind(A &&value) {
  using T = ZuDecay<A>;
  if constexpr (ZuIs_<T, ZuVArray_::View>{}) {
    Vec view{ZuFwd<A>(value)};
    if constexpr (!Write) view.readOnly();
    return view;
  } else if constexpr (ZuTraits<T>::IsPointer) {
    if constexpr (Write)
      return value ? vecView<Vec>(*value, true) : Vec{};
    else
      return value ? Vec{static_cast<const ZuDecay<decltype(*value)> &>(*value)} : Vec{};
  } else {
    ZuAssert(ZuIsLRef<A>{});
    if constexpr (Write)
      return vecView<Vec>(value, true);
    else
      return Vec{static_cast<const T &>(value)};
  }
}

template <typename Field, typename = void>
struct BorrowedVec : public ZuFalse { };
template <typename Field>
struct BorrowedVec<Field, decltype(Field::SourceSave, void())> :
    public ZuBool<Field::ReadOnly> { };

template <typename Base, typename Vec>
Vec vecGet(const void *o, bool writable) {
  using O = Base::O;
  const auto &row = *static_cast<const O *>(o);
  if constexpr (BorrowedVec<Base>{}) {
    // Borrow the mapped row. Its accessor can return a short-lived wire view.
    const auto &array = Base::get(row);
    return {row, ZuTraits<ZuDecay<decltype(array)>>::length(array),
      [](const void *ptr, uint64_t i) -> typename Vec::R {
	return Base::get(*static_cast<const O *>(ptr))[i];
      }};
  } else {
    if constexpr (ZfFieldWritable<Base>{} &&
	ZuTypeIn<ZuFieldProp::Mutable, typename Base::Props>{})
      if (writable)
	return vecBind<Vec, true>(Base::get(const_cast<O &>(row)));
    return vecBind<Vec, false>(Base::get(row));
  }
}

template <typename Base, typename Vec>
void vecSet(void *o, Vec v) {
  using A = Base::T;
  using O = Base::O;
  using E = Vec::T;
  if constexpr (ZuVArray_::CanGrow<A, E>{}) {
    // The view can refer to the field that the setter is about to replace.
    A copy;
    if constexpr (ZuVArray_::InitLength<A>{}) copy.size(v.length());
    v.all([&copy](E value) { copy.push(value); });
    Base::set(*static_cast<O *>(o), ZuMv(copy));
  } else
    Base::set(*static_cast<O *>(o), ZuMv(v));
}

} // ZfStruct_

// --- CStringVec

template <typename T_, typename Props_>
struct ZfFieldType_CStringVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::CStringVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	s << ZfStruct_::Print::EscapedCString{print.vec[i]};
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::CStringVec, T, Props> :
    public ZfFieldType_CStringVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_CStringVec : public ZfVFieldType {
  ZfVFieldType_CStringVec() : ZfVFieldType{
    .code = ZfFieldTC::CStringVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_CStringVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_CStringVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_CStringVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_CStringVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Elem = ZuTraits<T>::Elem;
  using Props = Base::Props;
  using Type = ZfFieldType_CStringVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using CStringVec = ZfStruct_::CStringVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.cstringVec = [](const void *o, unsigned, bool writable) -> CStringVec {
      return ZfStruct_::vecGet<Base, CStringVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.cstringVec = [](void *, unsigned, CStringVec) { }}};
  }
  static constexpr CStringVec deflt() {
    return ZfFieldDeflt<Props, [] { return CStringVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.cstringVec = [](const void *o, unsigned, bool) -> CStringVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_CStringVec<Base, false> :
    public ZfField_CStringVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.cstringVec = [](void *o, unsigned, CStringVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- StringVec

template <typename T_, typename Props_>
struct ZfFieldType_StringVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::StringVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	s << ZfStruct_::Print::EscapedString{print.vec[i]};
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::StringVec, T, Props> :
    public ZfFieldType_StringVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_StringVec : public ZfVFieldType {
  ZfVFieldType_StringVec() : ZfVFieldType{
    .code = ZfFieldTC::StringVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_StringVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_StringVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_StringVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_StringVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_StringVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using StringVec = ZfStruct_::StringVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.stringVec = [](const void *o, unsigned, bool writable) -> StringVec {
      return ZfStruct_::vecGet<Base, StringVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.stringVec = [](void *, unsigned, StringVec) { }}};
  }
  static constexpr StringVec deflt() {
    return ZfFieldDeflt<Props, [] { return StringVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.stringVec = [](const void *o, unsigned, bool) -> StringVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_StringVec<Base, false> :
    public ZfField_StringVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.stringVec = [](void *o, unsigned, StringVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- BytesVec

template <typename T_, typename Props_>
struct ZfFieldType_BytesVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::BytesVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	s << ZfStruct_::Print::Bytes{print.vec[i]};
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::BytesVec, T, Props> :
    public ZfFieldType_BytesVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_BytesVec : public ZfVFieldType {
  ZfVFieldType_BytesVec() : ZfVFieldType{
    .code = ZfFieldTC::BytesVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_BytesVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_BytesVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_BytesVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_BytesVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_BytesVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using BytesVec = ZfStruct_::BytesVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.bytesVec = [](const void *o, unsigned, bool writable) -> BytesVec {
      return ZfStruct_::vecGet<Base, BytesVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.bytesVec = [](void *, unsigned, BytesVec) { }}};
  }
  static constexpr BytesVec deflt() {
    return ZfFieldDeflt<Props, [] { return BytesVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.bytesVec = [](const void *o, unsigned, bool) -> BytesVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_BytesVec<Base, false> :
    public ZfField_BytesVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.bytesVec = [](void *o, unsigned, BytesVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- {Int,UInt}{8,16,32,64,128}Vec

#define ZfField_IntVec(Code_, Type_) \
template <typename T_, typename Props_> \
struct ZfFieldType_##Code_##Vec : public ZfFieldType_<Props_> { \
  enum { Code = ZfFieldTC::Code_##Vec }; \
  using T = T_; \
  using Props = Props_; \
  template <typename Fmt = ZtFmt::Default> struct Print { \
    const T &vec; \
    template <typename S> \
    friend inline decltype(auto) operator <<(S &s, const Print &print) { \
      using Elem = ZuDecay<decltype(ZuDeclVal<const T &>()[0])>; \
      using B = ZuBox<Elem>; \
      s << Fmt::VecOpen(); \
      bool first = true; \
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) { \
	if (!first) \
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_); \
	else \
	  first = false; \
	s << ZfFieldPrintInt<Props, Fmt, B>(print.vec[i]); \
      } \
      return s << Fmt::VecClose(); \
    } \
  }; \
  inline static ZfVFieldType *vtype(); \
}; \
template <typename T, typename Props> \
struct ZfFieldType<ZfFieldTC::Code_##Vec, T, Props> : \
    public ZfFieldType_##Code_##Vec<T, Props> { }; \
 \
template < \
  typename T, typename Props, \
  bool = ZuFieldProp::HasEnum<Props>{}, \
  bool = ZuFieldProp::HasFlags<Props>{}> \
struct ZfVFieldType_##Code_##Vec; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_##Vec<T, Props, false, false> : \
  public ZfVFieldType \
{ \
  ZfVFieldType_##Code_##Vec() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_##Vec, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.null = nullptr} \
  } { } \
}; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_##Vec<T, Props, true, false> : \
  public ZfVFieldType \
{ \
  ZfVFieldType_##Code_##Vec() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_##Vec, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.enum_ = ZfVFieldEnum_<ZuFieldProp::GetEnum<Props>>::instance()} \
  } { } \
}; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_##Vec<T, Props, false, true> : \
  public ZfVFieldType \
{ \
  ZfVFieldType_##Code_##Vec() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_##Vec, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.flags = ZfVFieldFlags_<ZuFieldProp::GetFlags<Props>>::instance()} \
  } { } \
}; \
template <typename T, typename Props> \
ZfVFieldType *ZfFieldType_##Code_##Vec<T, Props>::vtype() { \
  return ZmSingleton<ZfVFieldType_##Code_##Vec<T, Props>>::instance(); \
} \
 \
template <typename Base, bool = !ZfFieldWritable<Base>{}> \
struct ZfField_##Code_##Vec : public ZfField_<Base> { \
  template <template <typename> class Override> \
  using Adapt = ZfField_##Code_##Vec<Override<Base>>; \
  using O = Base::O; \
  using T = Base::T; \
  using Props = Base::Props; \
  using Type = \
    ZfFieldType_##Code_##Vec<T, ZuTypeGrep<ZfFieldType_Props, Props>>; \
  using Code_##Vec = ZfStruct_::Code_##Vec; \
  enum { Code = Type::Code }; \
  static ZfVFieldGet getFn() { \
    return {.get_ = {.Type_##Vec = [](const void *o, unsigned, bool write) -> Code_##Vec { \
      return ZfStruct_::vecGet<Base, Code_##Vec>(o, write); \
    }}}; \
  } \
  static ZfVFieldSet setFn() { \
    using namespace ZfStruct_; \
    return {.set_ = {.Type_##Vec = [](void *, unsigned, Code_##Vec) { }}}; \
  } \
  static constexpr Code_##Vec deflt() { \
    return ZfFieldDeflt<Props, [] { return Code_##Vec{}; }>(); \
  } \
  static ZfVFieldGet constantFn() { \
    using namespace ZfVFieldConstant; \
    return {.get_ = {.Type_##Vec = [](const void *o, unsigned, bool) -> Code_##Vec { \
      switch (int(reinterpret_cast<uintptr_t>(o))) { \
	case Deflt:   return ZfStruct_::vecRO(deflt()); \
	default:      return {}; \
      } \
    }}}; \
  } \
}; \
template <typename Base> \
struct ZfField_##Code_##Vec<Base, false> : \
    public ZfField_##Code_##Vec<Base, true> { \
  using O = Base::O; \
  static ZfVFieldSet setFn() { \
    using namespace ZfStruct_; \
    return {.set_ = {.Type_##Vec = [](void *o, unsigned, Code_##Vec v) { \
      ZfStruct_::vecSet<Base>(o, ZuMv(v)); \
    }}}; \
  } \
};

ZfField_IntVec(Int8, int8);
ZfField_IntVec(UInt8, uint8);
ZfField_IntVec(Int16, int16);
ZfField_IntVec(UInt16, uint16);
ZfField_IntVec(Int32, int32);
ZfField_IntVec(UInt32, uint32);
ZfField_IntVec(Int64, int64);
ZfField_IntVec(UInt64, uint64);
ZfField_IntVec(Int128, int128);
ZfField_IntVec(UInt128, uint128);

// --- FloatVec

template <typename T_, typename Props_>
struct ZfFieldType_FloatVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::FloatVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	using Elem = ZuDecay<decltype(print.vec[i])>;
	ZuBox<Elem> v = print.vec[i];
	if constexpr (ZuFieldProp::HasNDP<Props>{})
	  s << v.template fp<ZuFieldProp::GetNDP<Props>{}, '\0', Fmt>();
	else
	  s << v.template fmt<Fmt>();
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::FloatVec, T, Props> :
    public ZfFieldType_FloatVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_FloatVec : public ZfVFieldType {
  ZfVFieldType_FloatVec() : ZfVFieldType{
    .code = ZfFieldTC::FloatVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_FloatVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_FloatVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_FloatVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_FloatVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_FloatVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using FloatVec = ZfStruct_::FloatVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.floatVec = [](const void *o, unsigned, bool writable) -> FloatVec {
      return ZfStruct_::vecGet<Base, FloatVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.floatVec = [](void *, unsigned, FloatVec) { }}};
  }
  static constexpr FloatVec deflt() {
    return ZfFieldDeflt<Props, [] { return FloatVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.floatVec = [](const void *o, unsigned, bool) -> FloatVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_FloatVec<Base, false> :
    public ZfField_FloatVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.floatVec = [](void *o, unsigned, FloatVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- FixedVec

template <typename T_, typename Props_>
struct ZfFieldType_FixedVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::FixedVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	s << print.vec[i].template fmt<Fmt>();
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::FixedVec, T, Props> :
    public ZfFieldType_FixedVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_FixedVec : public ZfVFieldType {
  ZfVFieldType_FixedVec() : ZfVFieldType{
    .code = ZfFieldTC::FixedVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_FixedVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_FixedVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_FixedVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_FixedVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_FixedVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using FixedVec = ZfStruct_::FixedVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.fixedVec = [](const void *o, unsigned, bool writable) -> FixedVec {
      return ZfStruct_::vecGet<Base, FixedVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.fixedVec = [](void *, unsigned, FixedVec) { }}};
  }
  static constexpr FixedVec deflt() {
    return ZfFieldDeflt<Props, [] { return FixedVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.fixedVec = [](const void *o, unsigned, bool) -> FixedVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_FixedVec<Base, false> :
    public ZfField_FixedVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.fixedVec = [](void *o, unsigned, FixedVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- DecimalVec

template <typename T_, typename Props_>
struct ZfFieldType_DecimalVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::DecimalVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	s << print.vec[i].template fmt<Fmt>();
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::DecimalVec, T, Props> :
    public ZfFieldType_DecimalVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_DecimalVec : public ZfVFieldType {
  ZfVFieldType_DecimalVec() : ZfVFieldType{
    .code = ZfFieldTC::DecimalVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_DecimalVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_DecimalVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_DecimalVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_DecimalVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_DecimalVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using DecimalVec = ZfStruct_::DecimalVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.decimalVec = [](const void *o, unsigned, bool writable) -> DecimalVec {
      return ZfStruct_::vecGet<Base, DecimalVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.decimalVec = [](void *, unsigned, DecimalVec) { }}};
  }
  static constexpr DecimalVec deflt() {
    return ZfFieldDeflt<Props, [] { return DecimalVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.decimalVec = [](const void *o, unsigned, bool) -> DecimalVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_DecimalVec<Base, false> :
    public ZfField_DecimalVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.decimalVec = [](void *o, unsigned, DecimalVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- TimeVec

template <typename T_, typename Props_>
struct ZfFieldType_TimeVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::TimeVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	ZuDateTime v{print.vec[i]};
	s << v.fmt(Fmt::DatePrint_());
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::TimeVec, T, Props> :
    public ZfFieldType_TimeVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_TimeVec : public ZfVFieldType {
  ZfVFieldType_TimeVec() : ZfVFieldType{
    .code = ZfFieldTC::TimeVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_TimeVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_TimeVec<T, Props>>::instance();
}

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_TimeVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_TimeVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_TimeVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using TimeVec = ZfStruct_::TimeVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.timeVec = [](const void *o, unsigned, bool writable) -> TimeVec {
      return ZfStruct_::vecGet<Base, TimeVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.timeVec = [](void *, unsigned, TimeVec) { }}};
  }
  static constexpr TimeVec deflt() {
    return ZfFieldDeflt<Props, [] { return TimeVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.timeVec = [](const void *o, unsigned, bool) -> TimeVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_TimeVec<Base, false> :
    public ZfField_TimeVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.timeVec = [](void *o, unsigned, TimeVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- DateTimeVec

template <typename T_, typename Props_>
struct ZfFieldType_DateTimeVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::DateTimeVec };
  using T = T_;
  using Props = Props_;
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &vec;
    template <typename S>
    friend inline decltype(auto) operator <<(S &s, const Print &print) {
      s << Fmt::VecOpen();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	else
	  first = false;
	ZuDateTime v{print.vec[i]};
	s << v.fmt(Fmt::DatePrint_());
      }
      return s << Fmt::VecClose();
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::DateTimeVec, T, Props> :
    public ZfFieldType_DateTimeVec<T, Props> { };

template <typename T, typename Props>
struct ZfVFieldType_DateTimeVec : public ZfVFieldType {
  ZfVFieldType_DateTimeVec() : ZfVFieldType{
    .code = ZfFieldTC::DateTimeVec,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.null = nullptr}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_DateTimeVec<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_DateTimeVec<T, Props>>::instance();
}

template <
  typename Base,
  bool = !ZfFieldWritable<Base>{}>
struct ZfField_DateTimeVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_DateTimeVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_DateTimeVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using DateTimeVec = ZfStruct_::DateTimeVec;
  enum { Code = Type::Code };
  static ZfVFieldGet getFn() {
    return {.get_ = {.dateTimeVec = [](const void *o, unsigned, bool writable) -> DateTimeVec {
      return ZfStruct_::vecGet<Base, DateTimeVec>(o, writable);
    }}};
  }
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.dateTimeVec = [](void *, unsigned, DateTimeVec) { }}};
  }
  static constexpr DateTimeVec deflt() {
    return ZfFieldDeflt<Props, [] { return DateTimeVec{}; }>();
  }
  static ZfVFieldGet constantFn() {
    using namespace ZfVFieldConstant;
    return {.get_ = {.dateTimeVec = [](const void *o, unsigned, bool) -> DateTimeVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return ZfStruct_::vecRO(deflt());
	default:      return {};
      }
    }}};
  }
};
template <typename Base>
struct ZfField_DateTimeVec<Base, false> :
    public ZfField_DateTimeVec<Base, true> {
  using O = Base::O;
  static ZfVFieldSet setFn() {
    using namespace ZfStruct_;
    return {.set_ = {.dateTimeVec = [](void *o, unsigned, DateTimeVec v) {
      ZfStruct_::vecSet<Base>(o, ZuMv(v));
    }}};
  }
};

// --- UDTVec

namespace ZfStruct_ {

template <typename A, ZuIfT<!ZuTraits<ZuDecay<A>>::IsPointer, int> = 0>
auto vecAddr(A &array) { return &array; }
template <typename A>
auto vecAddr(A *array) { return array; }

template <typename A>
const void *udtElem(const void *ptr, uint64_t i) {
  return &(*static_cast<const A *>(ptr))[i];
}

template <typename A>
UDTVec udtVec(const A &array) {
  return {array, ZuTraits<A>::length(array), udtElem<A>};
}

template <typename A, ZuIfT<!ZuIsConst<A>{}, int> = 0>
UDTVec udtVec(A &array) {
  using E = ZuTraits<A>::Elem;
  return {
    array, ZuTraits<A>::length(array), udtElem<A>,
    [](void *ptr, uint64_t i, const void *value) -> uint64_t {
      ZmAssert_(value);
      return ZuVArray_::write(*static_cast<A *>(ptr), i, E(*static_cast<const E *>(value)));
    }
  };
}

template <typename A>
A copyUDTVec(UDTVec view) {
  using E = ZuTraits<A>::Elem;
  A array;
  if constexpr (ZuVArray_::InitLength<A>{}) array.size(view.length());
  view.all([&array](const void *value) {
    ZmAssert_(value);
    array.push(*static_cast<const E *>(value));
  });
  return array;
}

template <typename A>
void *growUDTVec(A &array, uint64_t i) {
  using E = ZuTraits<A>::Elem;
  if (i >= ZuTraits<A>::length(array)) ZuVArray_::write(array, i, E{});
  return i < ZuTraits<A>::length(array) ? &array[i] : nullptr;
}

} // ZfStruct_

template <typename T_, typename Props_>
struct ZfFieldType_UDTVec : public ZfFieldType_<Props_> {
  enum { Code = ZfFieldTC::UDTVec };
  using T = T_;
  using Props = Props_;
  using Array = ZuDecay<decltype(*ZfStruct_::vecAddr(ZuDeclVal<T &>()))>;
  using Elem = ZuTraits<Array>::Elem;
  template <typename Fmt = ZtFmt::Default, typename Facet = ZuDefaultFacet<Elem>>
  struct Print {
    const T &vec;
    template <typename S>
    friend S &operator <<(S &s, const Print &print) {
      using ElemPrint = ZfFieldType_UDT<Elem, Props>::template Print<Fmt, Facet>;
      s << Fmt::VecOpen();
      if (auto ptr = ZfStruct_::vecAddr(print.vec))
	for (uint64_t i = 0, n = ZuTraits<Array>::length(*ptr); i < n; ++i) {
	  if (i) ZfStruct_::printDelim(s, Fmt::VecDelim(), Fmt::Compact_);
	  s << ElemPrint{(*ptr)[i]};
	}
      s << Fmt::VecClose();
      return s;
    }
  };
  template <typename Facet = ZuDefaultFacet<Elem>>
  static ZfVFieldType *vtype() {
    static ZfVFieldType type{
      .code = Code,
      .props = ZfVFieldProp::Value<Props>{},
      .info = {.udt = ZfVFieldUDTInfo<Elem, Facet>()}
    };
    return &type;
  }
};

template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::UDTVec, T, Props> :
    public ZfFieldType_UDTVec<T, Props> { };

template <typename Base, bool = !ZfFieldWritable<Base>{}>
struct ZfField_UDTVec : public ZfField_<Base> {
  template <template <typename> class Override>
  using Adapt = ZfField_UDTVec<Override<Base>>;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  using Type = ZfFieldType_UDTVec<T, ZuTypeGrep<ZfFieldType_Props, Props>>;
  using Array = Type::Array;
  using UDTVec = ZfStruct_::UDTVec;
  using Ret = decltype(Base::get(ZuDeclVal<const O &>()));
  enum { Code = Type::Code, ByValue = !ZuIsLRef<Ret>{} && !ZuTraits<T>::IsPointer };

  static ZfVFieldGet getFn() {
    if constexpr (ByValue)
      return {.get_ = {.udtVec = [](const void *o, unsigned, bool) -> UDTVec {
	auto &array = ZmTLS<Array, getFn>();
	array = Base::get(*static_cast<const O *>(o));
	return ZfStruct_::udtVec(static_cast<const Array &>(array));
      }}};
    else return {.get_ = {.udtVec = [](const void *o, unsigned, bool writable) -> UDTVec {
      if constexpr (ZfFieldWritable<Base>{} &&
	  ZuTypeIn<ZuFieldProp::Mutable, Props>{})
	if (writable) {
	  auto ptr = array(o);
	  return ptr ? ZfStruct_::udtVec(*ptr) : UDTVec{};
	}
      auto ptr = ZfStruct_::vecAddr(Base::get(*static_cast<const O *>(o)));
      return ptr ? ZfStruct_::udtVec(static_cast<const Array &>(*ptr)) : UDTVec{};
    }}};
  }
  static ZfVFieldSet setFn() {
    return {.set_ = {.udtVec = [](void *, unsigned, UDTVec) { }}};
  }
  static decltype(auto) deflt() {
    return ZfFieldDeflt<Props, [] { return Array{}; }>();
  }
  static ZfVFieldGet constantFn() {
    return {.get_ = {.udtVec = [](const void *o, unsigned, bool) -> UDTVec {
      if (reinterpret_cast<uintptr_t>(o) != ZfVFieldConstant::Deflt) return {};
      static const Array val{deflt()};
      return ZfStruct_::udtVec(val);
    }}};
  }

protected:
  static Array *array(const void *o) {
    return const_cast<Array *>(ZfStruct_::vecAddr(
      Base::get(*static_cast<O *>(const_cast<void *>(o)))));
  }
};

template <typename Base>
struct ZfField_UDTVec<Base, false> : public ZfField_UDTVec<Base, true> {
  using A = ZfField_UDTVec<Base, true>;
  using O = Base::O;
  using Array = A::Array;
  using Elem = ZuTraits<Array>::Elem;
  using Props = Base::Props;
  using UDTVec = ZfStruct_::UDTVec;
  static ZfVFieldSet setFn() {
    return {.set_ = {.udtVec = [](void *o, unsigned, UDTVec v) {
      Base::set(*static_cast<O *>(o), ZfStruct_::copyUDTVec<Array>(v));
    }}};
  }
  template <typename Facet>
  static ZfVFieldUDT::VecFn vecFn() {
    if constexpr (!A::ByValue && ZuTypeIn<ZuFieldProp::Mutable, Props>{} &&
	ZfReflectedWritable<Elem, Facet>{})
      return [](void *o, unsigned, uint64_t i) {
	auto ptr = A::array(o);
	return ptr ? ZfStruct_::growUDTVec(*ptr, i) : nullptr;
      };
    else
      return nullptr;
  }
  // A nested print can re-enter this accessor and overwrite its thread-local view.
  static void printVec(
    const void *o, ZuVStream &s, const ZfVFieldUDT *udt, const ZtVFmt &fmt) {
    const auto values = Base::get(*static_cast<const O *>(o));
    ZfStruct_::printUDTVec(s, ZfStruct_::udtVec(values), udt, fmt);
  }
  template <typename Facet>
  static void scanVec(
    void (*)(void *, unsigned, const void *), void *, unsigned, ZuCSpan, const ZtVFmt &);
};

#define ZfField_AxorID_(ID, ...) ID
#define ZfField_AxorID(Axor) \
  ZuPP_Defer(ZfField_AxorID_)(ZuPP_Strip(Axor))

#define ZfField(O, ID) ZfField_##O##_##ID

// get field index within fields
#define ZfFieldIndex(O, ID) (ZuTypeIndex<ZfField(O, ID), ZuActiveFields<O>>{})

// main structure declaration macros ZfStruct()
#define ZfField_Decl__(O, ID, Base, Type) \
  ZuField_Decl(O, Base) \
  using ZfField(O, ID) = ZfField_##Type<ZuField(O, ID)>;
#define ZfField_Decl_(O, Axor, Props, Type) \
  ZuPP_Defer(ZfField_Decl__)(O, \
      ZuPP_Eval_(ZfField_AxorID(Axor)), (Axor, Props), Type)
#define ZfField_Decl(O, Args) ZuPP_Defer(ZfField_Decl_)(O, ZuPP_Strip(Args))

#define ZfField_Type_(O, Axor, Props, Type) \
  ZuPP_Defer(ZfField)(O, ZuPP_Eval_(ZfField_AxorID(Axor)))
#define ZfField_Type(O, Args) ZuPP_Defer(ZfField_Type_)(O, ZuPP_Strip(Args))

// Keep matcher instantiation in ZfStructImpl without wrapping field typelists.
using ZfVFieldMatchFn = int (*)(ZuCSpan);
ZuFalse ZfFieldMatcher_(...); // default

template <typename O, typename Facet>
struct ZfFieldMatcher {
  using Keys = ZuFieldIDs<ZuActiveFields<O, Facet>>;
  static int match(ZuCSpan s) {
    static constexpr auto matcher = ZuMatcher<ZfFieldMatcher>();
    return matcher.match(s);
  }
};

#define ZfStruct_Render__(API, O, Facet) \
  ZfFields_##O ZuFields_(O *, ZuFacet::Facet *); \
  API ZfVFieldMatchFn ZfFieldMatcher_(O *, ZuFacet::Facet *);
#define ZfStruct_Render_(API_O, Facet) \
  ZuPP_Defer(ZfStruct_Render__)(ZuPP_Strip(API_O), Facet)
#define ZfStruct_Render(API_O, ...) \
  ZuPP_Eval_(ZuPP_MapArg(ZfStruct_Render_, API_O, __VA_ARGS__))

#define ZfStruct_(API, O, Facets, ...) \
  __VA_OPT__(ZuPP_MapArg(ZfField_Decl, O, __VA_ARGS__)) \
  using ZfFields_##O = ZuTypeList< \
    __VA_OPT__(ZuPP_MapArgComma(ZfField_Type, O, __VA_ARGS__))>; \
  O ZuStructured_(O *); \
  ZfStruct_Render((API, O), Core ZuPP_StripAppend(Facets))

#define ZfStruct(API, O_Facets, ...) \
  ZuPP_Eval(ZuPP_Defer(ZfStruct_)( \
    API, \
    ZuPP_Eval_(ZuStruct_Object(O_Facets)), \
    ZuPP_Eval_(ZuStruct_Facets(O_Facets)) \
    __VA_OPT__(, __VA_ARGS__)))

// render fields to a facet (ZfStruct layer)
// - optionally extends selected fields with additional properties
// - ZfStructRender(API, Object, Facet[, (FieldID[, Property...])...])
template <typename Field, typename AddedProps = ZuTypeList<>>
struct ZfFieldRender_ {
  template <typename Base>
  struct Adapter : public Base {
    using Props = Base::Props::template Push<AddedProps>;
  };

  struct Rendered : public Field::template Adapt<Adapter> {
    // Keep the original field identity for key and shim adapters.
    using Orig = Field::Orig;
    template <template <typename> class Override>
    using Adapt = Field::template Adapt<Override>;

    static constexpr ZfVFieldProp::T vprops() {
      return Field::vprops() | ZfVFieldProp::Value<AddedProps>{};
    }
  };
};
template <typename Field>
struct ZfFieldRender_<Field, ZuTypeList<>> { using Rendered = Field; };

#define ZfField_RenderDecl_(O, Facet, ID, ...) \
  struct ZfField(O##_##Facet, ID) : public ZfFieldRender_< \
    ZfField(O, ID) __VA_OPT__(, ZuField_Props_(__VA_ARGS__))>::Rendered { };
#define ZfField_RenderDecl(O_Facet, Args) \
  ZuPP_Defer(ZfField_RenderDecl_)(ZuPP_Strip(O_Facet), ZuPP_Strip(Args))

#define ZfField_RenderType_(O, Facet, ID, ...) ZfField(O##_##Facet, ID)
#define ZfField_RenderType(O_Facet, Args) \
  ZuPP_Defer(ZfField_RenderType_)(ZuPP_Strip(O_Facet), ZuPP_Strip(Args))

#define ZfStructRender(API, O, Facet, ...) \
  __VA_OPT__(ZuPP_Eval(ZuPP_MapArg(ZfField_RenderDecl, (O, Facet), __VA_ARGS__))) \
  using ZfFields_##O##_##Facet = ZuTypeList< \
    __VA_OPT__(ZuPP_Eval(ZuPP_MapArgComma(ZfField_RenderType, (O, Facet), __VA_ARGS__)))>; \
  ZfFields_##O##_##Facet ZuFields_(O *, ZuFacet::Facet *); \
  API ZfVFieldMatchFn ZfFieldMatcher_(O *, ZuFacet::Facet *)

// structure implementation code (lives in `.cc`)
// ZfStructImpl(Object[, Facet]); Facet defaults to Core
#define ZfStructImpl_(O, Facet) \
  ZfVFieldMatchFn ZfFieldMatcher_(O *, ZuFacet::Facet *) { \
    return ZfFieldMatcher<O, ZuFacet::Facet>::match; \
  }
#define ZfStructImpl_1(O) ZfStructImpl_(O, Core)
#define ZfStructImpl_2(O, Facet) ZfStructImpl_(O, Facet)
#define ZfStructImpl_N(_0, _1, Fn, ...) Fn
#define ZfStructImpl(...) \
  ZfStructImpl_N(__VA_ARGS__, \
    ZfStructImpl_2(__VA_ARGS__), ZfStructImpl_1(__VA_ARGS__))

namespace ZfStruct_ {

template <unsigned Code, typename S, typename T>
void printFormatted(S &s, const T &v, const ZfVField *field, const ZtVFmt &fmt)
{
  using namespace ZfFieldTC;
  if constexpr (IsVec<Code>{}) {
    s << fmt.vecOpen;
    for (uint64_t i = 0, n = ZuTraits<T>::length(v); i < n; ++i) {
      if (i) printDelim(s, fmt.vecDelim, fmt.compact);
      printFormatted<Elem<Code>{}>(s, v[i], field, fmt);
    }
    s << fmt.vecClose;
  } else if constexpr (Code == Bytes) {
    ZuVStream stream{s};
    printBytes(stream, ZuBSpan{v}, field->fmt->bytesFmt);
  } else if constexpr (Code >= Int8 && Code <= UInt128)
    ZfVField_printInt_(s, ZuBox<Type<Code>>{v}, field, fmt);
  else if constexpr (Code == Float)
    printNumber(s, ZuBox<double>{v}, field, fmt);
  else if constexpr (Code == Fixed || Code == Decimal)
    printNumber(s, Type<Code>{v}, field, fmt);
  else if constexpr (Code == Time || Code == DateTime)
    printDateTime(s, ZuDateTime{v}, field, fmt);
}

} // ZfStruct_

template <typename Field, typename Fmt, typename Facet>
struct ZfFieldPrint_ {
  using O = Field::O;
  const O &o;
  template <typename S>
  friend inline S &operator <<(S &s, const ZfFieldPrint_ &print) {
    using Props = Field::Props;
    enum { Code = Field::Type::Code };
    ZfStruct_::printName(s, ZuFieldProp::GetName<Field>{}().cspan(), Fmt::QuoteKeys_);
    ZfStruct_::printDelim(s, Fmt::KeyDelim(), Fmt::Compact_);
    constexpr unsigned ValueCode = [] {
      if constexpr (ZfFieldTC::IsVec<Code>{})
	return unsigned(ZfFieldTC::Elem<Code>{});
      else
	return unsigned(Code);
    }();
    using namespace ZfFieldTC;
    if constexpr (
	(ValueCode == Bytes && ZuFieldProp::HasValue<Props, ZuFieldProp::BytesFmt>{}) ||
	(ValueCode >= Int8 && ValueCode <= Decimal &&
	  ZuFieldProp::HasType<Props, ZuFieldProp::NumberFmt>{}) ||
	((ValueCode == Time || ValueCode == DateTime) &&
	  ZuFieldProp::HasType<Props, ZuFieldProp::TimeFmt>{})) {
      static const auto field = [] {
	ZfVField field{Field::Type::vtype(), Field::id(), Field::vprops()};
	field.ndp = ZfVFieldProp::GetNDP<Props>{};
	field.bindFormat<Field>();
	return field;
      }();
      ZfStruct_::printFormatted<Code>(s, Field::get(print.o), &field, Fmt{});
    } else if constexpr (Code == UDT || Code == UDTVec) {
      using Print = Field::Type::template Print<Fmt, Facet>;
      s << Print{Field::get(print.o)};
    } else {
      using Print = Field::Type::template Print<Fmt>;
      s << Print{Field::get(print.o)};
    }
    return s;
  }
};

template <typename Fmt, typename Facet_, typename S, typename O>
void ZfStructPrint::print(S &s, const O &o)
{
  using Facet = ZuIf<ZuIsSame<Facet_, void>{}, ZuDefaultFacet<O>, Facet_>;
  using Fields = ZuTypeGrep<Print_Filter, ZuActiveFields<O, Facet>>;
  s << Fmt::UDTOpen();
  bool first = true;
  ZuUnroll::all<Fields>([&s, &o, &first]<typename Field>() {
    if constexpr (ZfStruct_::fieldOptional<Field>())
      if (ZfStruct_::omitField<Field>(Field::get(o))) return;
    if (!first)
      ZfStruct_::printDelim(s, Fmt::KVDelim(), Fmt::Compact_);
    else
      first = false;
    s << ZfFieldPrint_<Field, Fmt, Facet>{o};
  });
  s << Fmt::UDTClose();
}

// runtime field descriptors

using ZfVFieldSpan = ZuSpan<const ZfVField *>;

template <typename O, typename VField, typename Facet = ZuDefaultFacet<O>>
class ZfVFieldFactory {
  using Fields = ZuActiveFields<O, Facet>;
  enum { N = Fields::N };

  template <unsigned ...I>
  ZfVFieldFactory(ZuSeq<I...>) :
    m_fields{VField{ZuType<I, Fields>{}, static_cast<Facet *>(nullptr)}...},
    m_ptrs{static_cast<const ZfVField *>(&m_fields[I])...} { }

public:
  static ZfVFieldFactory *instance() {
    return ZmSingleton<ZfVFieldFactory>::instance();
  }

  ZfVFieldFactory() : ZfVFieldFactory{ZuMkSeq<N>{}} { }

  ZfVFieldSpan fields() { return {m_ptrs, N}; }

private:
  const VField		m_fields[N];
  const ZfVField	*m_ptrs[N];
};
template <typename O, typename VField = ZfVField, typename Facet = ZuDefaultFacet<O>>
inline ZfVFieldSpan ZfVFields() {
  if constexpr (ZuActiveFields<O, Facet>::N)
    return ZfVFieldFactory<O, VField, Facet>::instance()->fields();
  else
    return {};
}

template <typename O, typename Facet = ZuDefaultFacet<O>>
inline ZfVFieldMatchFn ZfVFieldMatcher() {
  if constexpr (ZuIsSame<decltype(ZfFieldMatcher_(
      ZuDeclVal<O *>(), ZuDeclVal<Facet *>())), ZuFalse>{})
    return ZfFieldMatcher<O, Facet>::match;
  else
    return ZfFieldMatcher_(static_cast<O *>(nullptr),
	static_cast<Facet *>(nullptr));
}

// runtime key descriptors
// - each key is a ZuStructKeyT<O, KeyID>, i.e. a value tuple of a
//   subset of the values in the object itself, used to identify the
//   object as a primary or secondary key
// - each key tuple has its own field array, which is extracted and
//   transformed from the underlying object field array

using ZfVKeyFieldSpan = ZuSpan<const ZfVFieldSpan>;

template <typename O, typename VField, typename Facet = ZuDefaultFacet<O>>
struct ZfVKeyFields_ {
  ZfVKeyFieldSpan	keys;

  static ZfVKeyFields_ *instance() {
    return ZmSingleton<ZfVKeyFields_>::instance();
  }

  ZfVKeyFields_() {
    using KeyIDs = ZuStructKeyIDs_<ZuActiveFields<O, Facet>>::T;
    static ZfVFieldSpan data_[KeyIDs::N];
    ZuUnroll::all<KeyIDs>([](auto i) {
      using Fields = ZuTypeGrep<ZuStructKeyFilter<i>::template Filter, ZuActiveFields<O, Facet>>;
      if constexpr (Fields::N) data_[i] = ZfVFields<ZuStructKeyT<O, i>, VField, Facet>();
    });
    keys = {&data_[0], KeyIDs::N};
  }
};
template <typename O, typename VField = ZfVField, typename Facet = ZuDefaultFacet<O>>
inline ZfVKeyFieldSpan ZfVKeyFields() {
  using Keys = ZuTypeGrep<ZuStructKeyFilter<ZuStructKeyID::Union>::Filter,
    ZuActiveFields<O, Facet>>;
  if constexpr (Keys::N)
    return ZfVKeyFields_<O, VField, Facet>::instance()->keys;
  else
    return {};
}

// @z{pop}

namespace ZuFacet { struct JSON; }

ZuDerive(ZfVSchemaString, (ZtString<ZtStringHeapID<"ZfVSchema.String">>));

struct ZfVSchemaEntry {
  ZfVSchemaString	name;
  int			value = 0;
};
ZfStruct(ZfAPI, (ZfVSchemaEntry, JSON),
  (name,,	String),
  (value,,	Int32));

ZuDerive(ZfVSchemaEntries, (ZtArray<ZfVSchemaEntry, ZtArrayHeapID<"ZfVSchema.Entries">>));

// Only the name-to-ordinal map is serialized. Reverse lookups borrow its keys.
class ZfAPI ZfVSchemaMap {
  ZmRBTreeKVDerive(Names, ZfVSchemaString, int, ZmRBTreeHeapID<"ZfVSchema.Names">);
  ZmRBTreeKVDerive(Values, int, ZuCSpan, ZmRBTreeHeapID<"ZfVSchema.MapValues">);

public:
  ZfVSchemaMap() = default;
  ZfVSchemaMap(const ZfVSchemaMap &);
  ZfVSchemaMap &operator =(const ZfVSchemaMap &);
  ZfVSchemaMap(ZfVSchemaMap &&) = default;
  ZfVSchemaMap &operator =(ZfVSchemaMap &&) = default;

  [[nodiscard]] bool add(ZuCSpan, int);
  bool valid() const { return m_valid; }
  ZfVSchemaEntries entries() const;
  void entries(const ZfVSchemaEntries &);
  auto values() const { return m_values.citer(); }
  ZuCSpan name(int) const;
  int value(ZuCSpan) const;

private:
  Names		m_names;
  Values	m_values;
  // Reflected setters cannot return a result. Reject duplicates at resolution.
  bool		m_valid = true;
};

template <typename Base>
struct ZfVSchemaMapT : public Base {
  ZfVSchemaString	name;
  ZfVSchemaMap		map;

  ZfVSchemaMapT() = default;
  explicit ZfVSchemaMapT(ZuCSpan id) : name{id} { }
  ZfVSchemaMapT(const Base &src) : name{ZuCSpan{src.id()}} {
    src.all([this](ZuCSpan key, int i) { (void)map.add(key, i); });
  }
  const char *id() const final { return name.data(); }
  void all(const ZfVFieldMap::Fn &fn) const final {
    auto it = map.values();
    while (auto node = it()) fn(node->val(), node->key());
  }
};

// Compiled schemas borrow their views. Builders and loaded schemas own the
// backing descriptors and ID index together so that moves preserve addresses.
using ZfSchemaResult = ZuUnion<void, ZeException>;

struct ZfAPI ZfSchemaData {
  struct Enum : public ZfVSchemaMapT<ZfVFieldEnum> {
    using ZfVSchemaMapT::ZfVSchemaMapT;
    ZuCSpan print(int i) const final { return map.name(i); }
    int scan(ZuCSpan s) const final { return map.value(s); }
  };
  struct ZfAPI Flags : public ZfVSchemaMapT<ZfVFieldFlags> {
    using ZfVSchemaMapT::ZfVSchemaMapT;
    void print(uint128_t, ZuVStream &, const ZtVFmt &) const final;
    uint128_t scan(ZuCSpan, const ZtVFmt &) const final;
  };

  struct ZfAPI Storage;
  // The first reference defines a child. Later references use its index.
  struct UDT : public ZfVFieldUDT {
    unsigned		schemaIndex = 0;
    ZmRef<Storage>	definition;

    UDT() : ZfVFieldUDT{} { }
    UDT(const ZfVFieldUDT &src, unsigned index) :
      ZfVFieldUDT{.id = src.id, .bodyPrint = src.bodyPrint, .nativeScan = src.nativeScan},
      schemaIndex{index} { }
  };
  struct Type : public ZfVFieldType {
    unsigned	  infoIndex = 0;

    Type() : ZfVFieldType{-1, 0, {}} { }
    Type(int code, ZfVFieldProp::T props, Info info = {}) :
      ZfVFieldType{code, props, info} { }
  };

  struct SavedFmt {
    ZfVSchemaString	flagsDelim{ZtFmt::Default::FlagsDelim()};
    int			just = ZuFmt::Just::None;
    unsigned		width = 0;
    int			pad = 0;
    int			ndp = -ZuFmt::MaxNDP;
    int			trim = 0;
    int			comma = 0;
    unsigned		timeFmt = ZfFieldFmt::ISO;
    unsigned		timeUnit = ZfFieldFmt::Sec;
    int			timeNDP = 3;
    uint8_t		bytesFmt = ZfFieldFmt::Base64;
    bool		hex = false;
    bool		upper = false;
    bool		alt = false;
    bool		numberString = false;

    bool operator ==(const SavedFmt &) const = default;
  };
  struct Fmt : public ZfVFieldFmt {
    ZfVSchemaString	delim;

    explicit Fmt(const ZfVFieldFmt &src) : ZfVFieldFmt{src}, delim{src.flagsDelim} {
      flagsDelim = delim;
      omit = nullptr;	// The source accessor only works on its original object.
    }
    explicit Fmt(SavedFmt &&);
  };

  struct Text : public ZmHeap<Text>, public ZmObject {
friend inline ZuStringT<"ZfSchema.Text"> ZmHeapID(Text *);

    using Values = ZfVFieldConstant::Values;
    using Format = ZuUnion<SavedFmt, Fmt>;

    ZfVSchemaString	id;
    ZfVSchemaString	name;
    ZfVSchemaString	deflt;
    ZfVSchemaString	minimum;
    ZfVSchemaString	maximum;
    ZuPtr<Values>	values;

    // A record holds portable settings until it becomes a live field.
    Format		format;

    SavedFmt &savedFmt() { return format.p<SavedFmt>(); }
  };
  struct ZfAPI Field : public ZfVField {
    ZmRef<Text>	  text;
    unsigned	  typeIndex = UINT_MAX;

    Field() : ZfVField{nullptr, {}, 0}, text{new Text{}} { }
    Field(ZfVFieldType *type, ZuCSpan key, ZfVFieldProp::T props) :
      ZfVField{type, {}, props}, text{new Text{}}
    {
      fieldID(key);
      name = id;
    }
    Field(const ZfVField &, unsigned typeIndex, unsigned slot);

    ZfSchemaResult seed(const ZfVField &, unsigned);
    ZfSchemaResult restore();

    ZuCSpan fieldID() const { return id; }
    void fieldID(ZuCSpan s) { text->id = s; id = text->id; }
    ZuCSpan fieldName() const { return name; }
    void fieldName(ZuCSpan s) { text->name = s; name = text->name; }

    bool isWritable() const { return writable; }
    void isWritable(bool v) { writable = v; }
    bool isSaved() const { return save; }
    void isSaved(bool v) { save = v; }
    bool isBoxed() const { return boxed; }
    void isBoxed(bool v) { boxed = v; }

  private:
    template <unsigned> struct Values;
    struct NestedValues;
    struct NestedText;

    static void printNested(const ZfVField &, unsigned, ZfVSchemaString &);
    template <typename Fn> static void constants(const ZfVField &, Fn);
    void saveConstants(const ZfVField &, unsigned);
    ZfSchemaResult setConstants(const ZfVField *, unsigned);
  };

  ZmListDerive(Enums, Enum,
    ZmListNode<Enum, ZmListHeapID<"ZfSchema.Enums">>);
  ZmListDerive(FlagMaps, Flags,
    ZmListNode<Flags, ZmListHeapID<"ZfSchema.Flags">>);
  ZuDerive(Types, (ZtArray<Type, ZtArrayHeapID<"ZfSchema.Types">>));

  struct Nested : public ZmPolymorph, public ZfVFieldUDT {
    explicit Nested(ZfVFieldUDT desc) : ZfVFieldUDT{desc} { }
  };
  ZuDerive(UDTs, (ZtArray<ZmRef<Nested>, ZtArrayHeapID<"ZfSchema.UDTs">>));
  ZmHashKVDerive(IDs, ZuCSpan, unsigned, ZmHashHeapID<"ZfSchema.IDs">);
  ZuDerive(Fields, (ZtArray<Field, ZtArrayHeapID<"ZfSchema.Fields">>));
  ZuDerive(KeyFields, (ZtArray<ZfVFieldSpan, ZtArrayHeapID<"ZfSchema.KeyFields">>));
  ZuDerive(FieldPtrs, (ZtArray<const ZfVField *, ZtArrayHeapID<"ZfSchema.FieldPtrs">>));

  struct ZfAPI Storage : public ZmHeap<Storage>, public ZmObject {
friend inline ZuStringT<"ZfSchema.Storage"> ZmHeapID(Storage *);

    struct Index : public ZmHeap<Index>, public IDs {
friend inline ZuStringT<"ZfSchema.Index"> ZmHeapID(Index *);

      Index() : IDs{ZmHashParams{16}} { }
    };
    ZuDerive(EnumArray, (ZtArray<Enum, ZtArrayHeapID<"ZfSchema.EnumArray">>));
    ZuDerive(FlagArray, (ZtArray<Flags, ZtArrayHeapID<"ZfSchema.FlagArray">>));
    ZuDerive(UDTArray, (ZtArray<UDT, ZtArrayHeapID<"ZfSchema.UDTArray">>));

    Enums	  enums;
    FlagMaps	  flags;
    UDTArray	  definitions;	// consumed when binding the live UDTs
    UDTs	  udts;
    Types	  types;
    Fields	  fields;
    bool	  finished = false;
    bool	  haveFields = false;	// distinguishes a missing array from an empty one

    EnumArray savedEnums() const;
    void savedEnums(EnumArray);
    FlagArray savedFlags() const;
    void savedFlags(FlagArray);

    // Only live schemas need an ID index and the published views.
    ZuPtr<Index>  ids;
    KeyFields	  keyFields;
    FieldPtrs	  fieldPtrs;

    static int match(const ZfVSchema *, ZuCSpan);
  };
  ZmRef<Storage>	storage;
  ZfVFieldSpan		fields;
  ZfVKeyFieldSpan	keyFields;

  ZfSchemaData() = default;
  ZfSchemaData(ZfSchemaData &&) = default;
  virtual ~ZfSchemaData() = default;

  [[nodiscard]] virtual ZfSchemaResult assign(const ZfSchemaData &);
  // After a successful adapter load, consume the decoded fields and publish
  // the graph only if all schema references and field descriptors resolve.
  [[nodiscard]] virtual ZfSchemaResult validate();
  [[nodiscard]] ZfSchemaResult scanSchema(ZuCSpan, const ZtVFmt & = ZtVFmt{});
  template <typename S>
  [[nodiscard]] ZfSchemaResult printSchema(S &, const ZtVFmt & = ZtVFmt{}) const;

  static bool validProps(int, ZfVFieldProp::T);
  void publish();

private:
  friend struct ZfVSchema;
  friend struct ZuField(ZfSchemaData, enums);
  friend struct ZuField(ZfSchemaData, flags);
  friend struct ZuField(ZfSchemaData, udts);
  friend struct ZuField(ZfSchemaData, types);
  friend struct ZuField(ZfSchemaData, fields);
  friend struct ZuField(ZfSchemaData, finished);
  friend struct ZfTupleTest;
  friend struct ZfFactory;

  struct Binding;
  struct Child;
  // Source addresses are keys only while traversing a schema graph.
  ZmLHashKVDerive(SourceIndex, uintptr_t, unsigned, ZmLHashLocal<>);
  ZmLHashKVDerive(ChildIndex, const ZfSchemaData *, ZmRef<Nested>, ZmLHashLocal<>);
  ZuDerive(EnumPtrs, (ZtArray<ZfVFieldEnum *, ZtArrayHeapID<"ZfSchema.EnumPtrs">>));
  ZuDerive(FlagPtrs, (ZtArray<ZfVFieldFlags *, ZtArrayHeapID<"ZfSchema.FlagPtrs">>));

  template <typename Fn> ZfSchemaResult collect(Types *, Fields *, Fn) const;
  template <typename Map> static ZfSchemaResult appendMap(Storage &, const Map &);
  ZfSchemaResult save(SourceIndex &, unsigned &, Storage *, Storage::UDTArray &) const;
  static ZmRef<Nested> bindChild(const ZmRef<Nested> &, const ZfVFieldUDT &, bool);
  template <typename Schema, typename Fn>
  static ZfSchemaResult makeChild(Schema &, ZmRef<Nested> &, Fn);
  template <typename Schema> static ZfSchemaResult resolve(Schema &);
  template <typename Schema> static ZfSchemaResult load(Schema &, ZmRef<Storage>, UDTs &);
  template <typename Schema> ZfSchemaResult copyTo(Schema &, ChildIndex &) const;

  ZfSchemaResult saveSchema(ZmRef<Storage> &) const;
  Storage::EnumArray savedEnums() const;
  Storage::FlagArray savedFlags() const;
  Storage::UDTArray savedUDTs() const;
  Types savedTypes() const;
  Fields savedFields() const;
  bool isFinished() const { return !storage || storage->finished; }

  // The application calls validate() once after decoding the entire object.
  ZmRef<Storage> m_pending;

  Storage &pending();
  void savedEnums(Storage::EnumArray v) { pending().savedEnums(ZuMv(v)); }
  void savedFlags(Storage::FlagArray v) { pending().savedFlags(ZuMv(v)); }
  void savedUDTs(Storage::UDTArray v) { pending().definitions = ZuMv(v); }
  void savedTypes(Types v) { pending().types = ZuMv(v); }
  void savedFields(Fields v) {
    auto &data = pending();
    data.fields = ZuMv(v);
    data.haveFields = true;
  }
  void isFinished(bool v) { pending().finished = v; }
  ZmRef<Storage> takePending();

  ZfSchemaData(const ZfSchemaData &) = default;
  ZfSchemaData &operator =(const ZfSchemaData &) = default;
};

// ZfStruct uses unqualified names to form its field declarations.
using ZfSchemaStorage = ZfSchemaData::Storage;
using ZfVSchemaEnum = ZfSchemaData::Enum;
using ZfVSchemaFlags = ZfSchemaData::Flags;
using ZfVSchemaUDT = ZfSchemaData::UDT;
using ZfVSchemaType = ZfSchemaData::Type;
using ZfVSchemaFmt = ZfSchemaData::SavedFmt;
using ZfVSchemaField = ZfSchemaData::Field;

ZfStruct(ZfAPI, (ZfVSchemaEnum, JSON),
  (name, (Name<"id">),					String),
  ((map, AliasFn, map.entries, map.entries), (Mutable),	UDTVec));
ZfStruct(ZfAPI, (ZfVSchemaFlags, JSON),
  (name, (Name<"id">),					String),
  ((map, AliasFn, map.entries, map.entries), (Mutable),	UDTVec));

ZfStruct(ZfAPI, (ZfVSchemaUDT, JSON),
  (id,,					String),
  ((schema, Alias, schemaIndex),,	UInt32),
  (definition, (Opt, Mutable),		UDT),
  (bodyPrint,,				Bool),
  (nativeScan,,				Bool));

ZfStruct(ZfAPI, (ZfVSchemaType, JSON),
  (code,,			Int32),
  (props,,			UInt16),
  ((info, Alias, infoIndex),,	UInt32));

ZfStruct(ZfAPI, (ZfVSchemaFmt, JSON),
  (flagsDelim, (Opt, Deflt<"|"_z>),		String),
  (just, (Opt, Deflt<ZuFmt::Just::None>),	Int32),
  (width, (Opt, Deflt<0>),			UInt32),
  (pad, (Opt, Deflt<0>),			Int32),
  (ndp, (Opt, Deflt<-ZuFmt::MaxNDP>),		Int32),
  (trim, (Opt, Deflt<0>),			Int32),
  (comma, (Opt, Deflt<0>),			Int32),
  (timeFmt, (Opt, Deflt<ZfFieldFmt::ISO>),	UInt32),
  (timeUnit, (Opt, Deflt<ZfFieldFmt::Sec>),	UInt32),
  (timeNDP, (Opt, Deflt<3>),			Int32),
  (bytesFmt, (Opt, Deflt<ZfFieldFmt::Base64>),	UInt8),
  (hex, (Opt),					Bool),
  (upper, (Opt),				Bool),
  (alt, (Opt),					Bool),
  (numberString, (Opt),				Bool));

ZfStruct(ZfAPI, (ZfVSchemaField, JSON),
  ((id, AliasFn, fieldID, fieldID),,			String),
  ((name, AliasFn, fieldName, fieldName),,		String),
  ((fmt, Alias, text->savedFmt()), (Opt),		UDT),
  ((deflt, Alias, text->deflt), (Opt),			String),
  ((minimum, Alias, text->minimum), (Opt),		String),
  ((maximum, Alias, text->maximum), (Opt),		String),
  (keys, (Hex),						UInt64),
  (group, (Hex),					UInt64),
  (descend, (Hex),					UInt64),
  ((type, Alias, typeIndex),,				UInt32),
  (props,,						UInt16),
  (ctor,,						Int16),
  (ndp, (Opt),						Int8),
  ((writable, AliasFn, isWritable, isWritable),,	Bool),
  ((save, AliasFn, isSaved, isSaved),,			Bool),
  ((boxed, AliasFn, isBoxed, isBoxed),,			Bool));

ZfStruct(ZfAPI, (ZfSchemaStorage, JSON),
  ((enums, AliasFn, savedEnums, savedEnums), (Mutable),	UDTVec),
  ((flags, AliasFn, savedFlags, savedFlags), (Mutable),	UDTVec),
  ((udts, Alias, definitions), (Mutable),		UDTVec),
  (types, (Mutable),					UDTVec),
  (fields, (Mutable),					UDTVec),
  (finished,,						Bool));

ZfStruct(ZfAPI, (ZfSchemaData, JSON),
  ((enums, AliasFn, savedEnums, savedEnums), (Mutable),		UDTVec),
  ((flags, AliasFn, savedFlags, savedFlags), (Mutable),		UDTVec),
  ((udts, AliasFn, savedUDTs, savedUDTs), (Mutable),		UDTVec),
  ((types, AliasFn, savedTypes, savedTypes), (Mutable),		UDTVec),
  ((fields, AliasFn, savedFields, savedFields), (Mutable),	UDTVec),
  ((finished, AliasFn, isFinished, isFinished),,		Bool));

// Compiled schemas borrow all metadata from the field factories.
// Copy and move callbacks are present only for supported operations.
// Construction in supplied storage and destruction must complete without
// throwing. Constructors may omit noexcept, but must not throw regardless.
struct ZfAPI ZfVSchema : public ZfSchemaData {
  using Object = void;
  using AllocFn = void *(*)(ZfVSchema *, void *);
  using FreeFn = void (*)(void *);
  using FinalFn = void (*)(void *);
  // A destination supplies uninitialized storage. Null requests a new allocation.
  using CopyFn = void *(*)(const ZfVSchema *, void *, const void *);
  using MoveFn = void *(*)(const ZfVSchema *, void *, void *);
  using MatchFn = int (*)(const ZfVSchema *, ZuCSpan);

  AllocFn		allocFn = nullptr;
  FreeFn		freeFn = nullptr;
  FinalFn		dtorFn = nullptr;
  FinalFn		finalTuple = nullptr; // runtime tuple payload destruction
  CopyFn		copyFn = nullptr;
  MoveFn		moveFn = nullptr;
  MatchFn		matcher = nullptr;
  size_t		size = 0;
  size_t		alignment = 1;

  [[nodiscard]] ZfSchemaResult validate() override;
  [[nodiscard]] ZfSchemaResult assign(const ZfSchemaData &) override;

  void *alloc() { return allocFn(this, nullptr); }
  void free(void *o) const { if (o) freeFn(o); }
  void *copy(const void *o) const { return copy(nullptr, o); }
  void *move(void *o) const { return move(nullptr, o); }
  void *copy(void *l, const void *r) const { return copyFn(this, l, r); }
  void *move(void *l, void *r) const { return moveFn ? moveFn(this, l, r) : nullptr; }

  int lookup(ZuCSpan id) const { return matcher ? matcher(this, id) : -1; }
  int lookupName(ZuCSpan name) const {
    int i = lookup(name);
    if (i >= 0 && fields[i]->name == name) return i;
    for (unsigned j = 0, n = fields.length(); j < n; ++j)
      if (fields[j]->name == name) return j;
    return i;
  }

  template <typename S>
  void print(S &s, const void *o, const ZtVFmt &fmt = ZtVFmt{}) const {
    s << fmt.udtOpen;
    bool first = true;
    for (unsigned i = 0; i < fields.length(); ++i) {
      auto field = fields[i];
      if (field->props & ZfVFieldProp::Hidden()) continue;
      if ((field->props & ZfVFieldProp::Optional()) && omit(o, i)) continue;
      if (!first)
	ZfStruct_::printDelim(s, fmt.kvDelim, fmt.compact);
      else
	first = false;
      ZfStruct_::printName(s, field->name, fmt.quoteKeys);
      ZfStruct_::printDelim(s, fmt.keyDelim, fmt.compact);
      ZuSwitch::dispatch<ZfFieldTC::N>(field->type->code, [field, o, i, &s, &fmt](auto I) {
	field->get.print<I>(s, o, i, field, fmt);
      });
    }
    s << fmt.udtClose;
  }

  bool omit(const void *, unsigned) const;
  int scan(void *, ZuCSpan, const ZtVFmt & = ZtVFmt{}) const;
  void scanBody(void *, ZuCSpan, const ZtVFmt &) const;
};

// Owns an object constructed in the caller's stack storage or on the schema's heap.
template <typename Schema>
class ZfLocal_ {
  using Object = Schema::Object;

public:
  ZfLocal_(Schema *s, void *storage) :
    m_schema{s}, m_object{s->allocFn(s, storage)}, m_stack{bool(storage)} { }
  ZfLocal_(const Schema *s, void *storage, const void *r) :
    m_schema{s}, m_object{s->copy(storage, r)}, m_stack{bool(storage)} { }
  ZfLocal_(const Schema *s, void *storage, void *r) :
    m_schema{s}, m_object{s->move(storage, r)}, m_stack{bool(storage)} { }

  ~ZfLocal_() {
    if (!m_object) return;
    if (m_stack) m_schema->dtorFn(m_object);
    else m_schema->freeFn(m_object);
  }

  ZfLocal_(const ZfLocal_ &) = delete;
  ZfLocal_ &operator =(const ZfLocal_ &) = delete;
  ZfLocal_(ZfLocal_ &&) = delete;
  ZfLocal_ &operator =(ZfLocal_ &&) = delete;

  Object *ptr() const & { return static_cast<Object *>(m_object); }
  Object *ptr() const && = delete;
  operator Object *() const & { return ptr(); }
  operator Object *() const && = delete;

  template <typename T = Object, ZuIfT<ZuIsSame<T, Object>{} && !ZuIsSame<T, void>{}, int> = 0>
  T &operator *() const & { return *ptr(); }
  template <typename T = Object, ZuIfT<ZuIsSame<T, Object>{} && !ZuIsSame<T, void>{}, int> = 0>
  T &operator *() const && = delete;

  template <typename T = Object, ZuIfT<ZuIsSame<T, Object>{} && !ZuIsSame<T, void>{}, int> = 0>
  T *operator ->() const & { return ptr(); }
  template <typename T = Object, ZuIfT<ZuIsSame<T, Object>{} && !ZuIsSame<T, void>{}, int> = 0>
  T *operator ->() const && = delete;

private:
  const ZfVSchema	*m_schema;
  void			*m_object;
  bool			m_stack;
};

// ZuAlloca needs constant alignment. When the object type is erased,
// the schema supplies its alignment at run time.
inline void *ZfLocalPad_(void *p, size_t alignment) {
  auto addr = (reinterpret_cast<uintptr_t>(p) + alignment - 1) & ~(alignment - 1);
  return reinterpret_cast<void *>(addr);
}

// Use a stable schema expression, as it is evaluated for sizing and construction.
#define ZfLocalStorage_(s, O) \
  ((s)->size > (ZmStackAvail()>>1) ? nullptr : \
    ZuIsSame<O, void>{} && (s)->alignment > alignof(max_align_t) ? \
      ZfLocalPad_(ZuAlloca((s)->size + (s)->alignment - 1, 1), (s)->alignment) : \
      ZuAlloca((s)->size, alignof(ZuIf<ZuIsSame<O, void>{}, max_align_t, O>)))
#define ZfLocalMem_(s) ZfLocalStorage_(s, typename ZuDecay<decltype(*(s))>::Object)
#define ZfLocal(s) ZfLocal_{(s), ZfLocalMem_(s)}
#define ZfLocalCp(s, r) ZfLocal_{(s), ZfLocalMem_(s), static_cast<const void *>(r)}
#define ZfLocalMv(s, r) ZfLocal_{(s), ZfLocalMem_(s), static_cast<void *>(r)}

template <typename O, typename Facet>
struct ZfSchema : public ZfVSchema {
  using Object = O;

  ZfSchema() {
    allocFn = [](ZfVSchema *, void *dst) -> void * {
      return dst ? ::new (dst) O() : new O();
    };
    freeFn = [](void *o) { delete static_cast<O *>(o); };
    dtorFn = [](void *o) { static_cast<O *>(o)->~O(); };
    copyFn = []() -> CopyFn {
      if constexpr (ZuIsConstructible<const O &, O>{})
	return [](const ZfVSchema *, void *dst, const void *src) -> void * {
	  ZmAssert_(dst != src);
	  const auto &value = *static_cast<const O *>(src);
	  return dst ? ::new (dst) O(value) : new O(value);
	};
      else
	return nullptr;
    }();
    moveFn = []() -> MoveFn {
      if constexpr (ZuIsConstructible<O &&, O>{})
	return [](const ZfVSchema *, void *dst, void *src) -> void * {
	  ZmAssert_(dst != src);
	  auto &value = *static_cast<O *>(src);
	  return dst ? ::new (dst) O(ZuMv(value)) : new O(ZuMv(value));
	};
      else
	return nullptr;
    }();
    matcher = [](const ZfVSchema *, ZuCSpan id) -> int {
      return ZuMatcher<ZfFieldMatcher<O, Facet>>().exact(id);
    };
    fields = ZfVFields<O, ZfVField, Facet>();
    keyFields = ZfVKeyFields<O, ZfVField, Facet>();
    size = sizeof(O);
    alignment = alignof(O);
  }

  static ZfSchema *instance() { return ZmSingleton<ZfSchema>::instance(); }
};

template <typename S>
ZfSchemaResult ZfSchemaData::printSchema(S &s, const ZtVFmt &fmt) const
{
  ZmRef<Storage> data;
  auto result = saveSchema(data);
  if (result.type()) return result;
  ZfSchema<Storage>::instance()->print(s, data.ptr_(), fmt);
  return {};
}

template <typename T>
bool ZfStruct_::equalUDT(const T &l, const T &r)
{
  if constexpr (ZfReflected<T>{})
    return equalRecord(ZfSchema<T>::instance(), &l, &r);
  else
    return ZuNull(l) && ZuNull(r);
}

// A computed vector has no live elements to patch. Commit through its setter.
template <typename Base>
template <typename Facet>
void ZfField_UDTVec<Base, false>::scanVec(
  void (*)(void *, unsigned, const void *), void *o, unsigned,
  ZuCSpan s, const ZtVFmt &fmt)
{
  if constexpr (!ZfReflectedWritable<Elem, Facet>{}) return;
  auto schema = ZfVFieldUDTInfo<Elem, Facet>()->schema;
  Array values;
  bool valid = true;
  if (ZfStruct_::VecScan::scan<true>(s, fmt, [schema, &values, &valid, &fmt](ZuCSpan &s) {
    ZuCSpan body;
    if (!ZfStruct_::Scan::udt(s, fmt, body)) return valid = false;
    schema->scanBody(values.push(Elem{}), body, fmt);
    return true;
  }) && valid) Base::set(*static_cast<O *>(o), ZuMv(values));
}

template <typename T, typename Facet>
ZfVFieldUDT *ZfVFieldUDTInfo()
{
  constexpr bool reflected = ZfReflected<T, Facet>{};
  // References can be recursive. Resolve their target only when accessing a
  // value, after the enclosing schema has finished initializing.
  using Target = decltype(ZmRefType(static_cast<T *>(nullptr)));
  if constexpr (!reflected && !ZuIsSame<Target, void>{}) {
    if constexpr (ZfReflected<Target, Facet>{} && ZuIsDefltConstructible<Target>{} &&
	!ZuIsConst<Target>{}) {
      static ZfVFieldUDT ref{
	.id = ZfVFieldTypeID(static_cast<T *>(nullptr)),
	.info = &typeid(T),
	.print = [](const void *v, ZuVStream &s, const ZtVFmt &fmt) {
	  auto &value = *static_cast<const T *>(v);
	  if (value) ZfSchema<Target, Facet>::instance()->print(s, value.ptr_(), fmt);
	  else s << fmt.udtOpen << fmt.udtClose;
	},
	.scan = [](void (*set)(void *, unsigned, const void *), void *o, unsigned i,
	    ZuCSpan body, const ZtVFmt &fmt) {
	  T value = new Target{};
	  ZfSchema<Target, Facet>::instance()->scanBody(value.ptr_(), body, fmt);
	  set(o, i, &value);
	}};
      return &ref;
    }
  }
  static ZfVFieldUDT info{
    .id = ZfVFieldTypeID(static_cast<T *>(nullptr)),
    .info = &typeid(T),
    .schema = []() -> ZfVSchema * {
      if constexpr (reflected) return ZfSchema<T, Facet>::instance();
      return nullptr;
    }(),
    .print = [](const void *v_, ZuVStream &s, const ZtVFmt &fmt) {
      auto &v = *static_cast<const T *>(v_);
      if constexpr (reflected)
	info.schema->print(s, &v, fmt);
      else if constexpr (ZfVFieldUDTVFmt<T>{})
	s << v.vfmt(fmt);
      else if constexpr (ZfVFieldUDTStream<T>{})
	s << v;
    },
    .scan = ZfVFieldType_UDT_Scan<T>::scanFn(),
    .bodyPrint = !reflected && (ZfVFieldUDTVFmt<T>{} || ZfVFieldUDTStream<T>{}),
    .nativeScan = ZfVFieldType_UDT_Scan<T>::Supported
  };
  return &info;
}

template <typename Base>
template <typename Facet>
ZfVFieldScan ZfField_UDT<Base, false>::scanUDTFn()
{
  if constexpr (ZfField_UDT_Get<Base>::Address &&
      !ZfVFieldType_UDT_Scan<T>::Supported && ZfReflectedWritable<T, Facet>{}) {
    return [](void (*)(void *, unsigned, const void *),
      void *o, unsigned i, ZuCSpan body, const ZtVFmt &fmt) {
      auto record = const_cast<void *>(ZfField_UDT_Get<Base>::getFn().template get<
	ZfFieldTC::UDT>(o, i));
      ZfVFieldUDTInfo<T, Facet>()->schema->scanBody(record, body, fmt);
    };
  }
  return nullptr;
}

#endif /* ZfStruct_HH */

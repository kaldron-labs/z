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
// ZfSchema describes an object's fields, keys, lookup and lifetime operations.
// - ZfSchemaT<O, Facet>::instance() derives the schema from compile-time metadata.
//   Its alloc() default-constructs O and its setters respect read-only accessors.
// - ZfTupleT<O, Facet> stores a writable value for each active field in the facet.
// - ZfTupleSchema builds a tuple schema at runtime. Call finish() before alloc().
// In both cases the ZfTuple header holds a borrowed schema pointer.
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
//   props	- ZfVFieldProp properties bitfield
//   keys	- ZfField::keys()
//   get	- ZfVFieldGet
//   set	- ZfVFieldSet
//   constant	- ZfVFieldGet for constants (default, minimum, maximum)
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
// ZfVFields<O>() returns the ZfVFieldArray for O
// ZfVKeyFields<O>() returns the ZfVKeyFieldArray for O
// ZfVKeyFields<O>()[KeyID] == ZfVFields<ZuStructKeyT<O, KeyID>>()

#ifndef ZfStruct_HH
#define ZfStruct_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <string.h>

#include <typeinfo>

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
#include <zof/ZuBox.hh>
#include <zof/ZuBase64.hh>
#include <zof/ZuStruct.hh>
#include <zof/ZuVArray.hh>
#include <zof/ZuID.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuVStream.hh>
#include <zof/ZuMatcher.hh>

#include <zof/ZmScratch.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmList.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtQuote.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>
#include <zof/ZtRegex.hh>
#include <zof/ZtScanBool.hh>
#include <zof/ZtFmt.hh>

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
  DateTimeVec);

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
inline unsigned alignof_(unsigned i) {
  return ZuSwitch::dispatch<N>(i, [](auto I) -> unsigned {
    if constexpr (I == UDT)
      return 0;
    else
      return alignof(VType<I>);
  });
}
inline unsigned sizeof_(unsigned i) {
  return ZuSwitch::dispatch<N>(i, [](auto I) -> unsigned {
    if constexpr (I == UDT)
      return 0;
    else
      return sizeof(VType<I>);
  });
}

}

// extended compile-time field property list (see ZuFieldProp)
namespace ZuFieldProp {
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
    NDP);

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
  static constexpr ZfVFieldProp::T mprops() {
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

// ZfVFieldEnum describes an enum at runtime
struct ZfVFieldEnum {
  const char *	(*id)();
  ZuCSpan	(*print)(int);
  int		(*scan)(ZuCSpan);
};
template <typename Map>
struct ZfVFieldEnum_ : public ZfVFieldEnum {
  ZfVFieldEnum_() : ZfVFieldEnum{
    .id = []() -> const char * { return Map::id(); },
    .print = [](int i) -> ZuCSpan { return Map::v2s(i); },
    .scan = [](ZuCSpan s) -> int { return Map::s2v(s); }
  } { }

  static ZfVFieldEnum *instance() {
    return ZmSingleton<ZfVFieldEnum_>::instance();
  }
};

// ZfVFieldFlags describes flags at runtime
struct ZfVFieldFlags {
  const char *	(*id)();
  void		(*print)(uint128_t, ZuVStream &, const ZtVFmt &);
  uint128_t	(*scan)(ZuCSpan, const ZtVFmt &);
};
template <typename Map>
struct ZfVFieldFlags_ : public ZfVFieldFlags {
  ZfVFieldFlags_() : ZfVFieldFlags{
    .id = []() -> const char * { return Map::id(); },
    .print = [](uint128_t v, ZuVStream &s, const ZtVFmt &fmt) -> void {
      s << typename Map::Print(v, fmt.flagsDelim);
    },
    .scan = [](ZuCSpan s, const ZtVFmt &fmt) -> uint128_t {
      return typename Map::Scan{s, fmt.flagsDelim};
    }
  } { }

  static ZfVFieldFlags *instance() {
    return ZmSingleton<ZfVFieldFlags_>::instance();
  }
};

using ZfVFieldPrint = void (*)(const void *, ZuVStream &, const ZtVFmt &);
using ZfVFieldScan = void (*)(
  void (*)(void *, unsigned, const void *), void *, unsigned, ZuCSpan, const ZtVFmt &);

inline ZuCSpan ZfVFieldTypeID(...) { return {}; }	// default

// ZfVFieldUDT describes a user-defined type at runtime
struct ZfVFieldUDT {
  ZuID			id;	// ZfVFieldTypeID(T *);
  const std::type_info	*info;
  ZfVFieldPrint		print;
  ZfVFieldScan		scan;
};

// ZfVFieldType describes a field type at runtime
struct ZfVFieldType {
  int			code;		// ZfFieldTC
  ZfVFieldProp::T	props;		// ZfVFieldProp

  struct Info {
    union {
      void		*null;
      ZfVFieldEnum	*enumPtr;
      ZfVFieldFlags	*flagsPtr;
      ZfVFieldUDT	*udtPtr;
    };

    ZfVFieldEnum *enum_() const { return enumPtr; }
    ZfVFieldFlags *flags() const { return flagsPtr; }
    ZfVFieldUDT *udt() const { return udtPtr; }
  }			info;
};

// ZfVFieldConstant is used to retrieve field constants
namespace ZfVFieldConstant {
  enum { Null = 0, Deflt, Minimum, Maximum };
}

struct ZfVField;

namespace ZfStruct_ {

// printing and string quoting
namespace Print {

// string and C string quoting
using namespace ZtQuote;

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
  Fn(CStringVec, CStringVec, cstringVec) \
  Fn(StringVec, StringVec, stringVec) \
  Fn(BytesVec, BytesVec, bytesVec) \
  Fn(Int8Vec, Int8Vec, int8Vec) \
  Fn(UInt8Vec, UInt8Vec, uint8Vec) \
  Fn(Int16Vec, Int16Vec, int16Vec) \
  Fn(UInt16Vec, UInt16Vec, uint16Vec) \
  Fn(Int32Vec, Int32Vec, int32Vec) \
  Fn(UInt32Vec, UInt32Vec, uint32Vec) \
  Fn(Int64Vec, Int64Vec, int64Vec) \
  Fn(UInt64Vec, UInt64Vec, uint64Vec) \
  Fn(Int128Vec, Int128Vec, int128Vec) \
  Fn(UInt128Vec, UInt128Vec, uint128Vec) \
  Fn(FloatVec, FloatVec, floatVec) \
  Fn(FixedVec, FixedVec, fixedVec) \
  Fn(DecimalVec, DecimalVec, decimalVec) \
  Fn(TimeVec, TimeVec, timeVec) \
  Fn(DateTimeVec, DateTimeVec, dateTimeVec)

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

    CStringVec		(*cstringVec)(const void *, unsigned);
    StringVec		(*stringVec)(const void *, unsigned);
    BytesVec		(*bytesVec)(const void *, unsigned);
    Int8Vec		(*int8Vec)(const void *, unsigned);
    UInt8Vec		(*uint8Vec)(const void *, unsigned);
    Int16Vec		(*int16Vec)(const void *, unsigned);
    UInt16Vec		(*uint16Vec)(const void *, unsigned);
    Int32Vec		(*int32Vec)(const void *, unsigned);
    UInt32Vec		(*uint32Vec)(const void *, unsigned);
    Int64Vec		(*int64Vec)(const void *, unsigned);
    UInt64Vec		(*uint64Vec)(const void *, unsigned);
    Int128Vec		(*int128Vec)(const void *, unsigned);
    UInt128Vec		(*uint128Vec)(const void *, unsigned);
    FloatVec		(*floatVec)(const void *, unsigned);
    FixedVec		(*fixedVec)(const void *, unsigned);
    DecimalVec		(*decimalVec)(const void *, unsigned);
    TimeVec		(*timeVec)(const void *, unsigned);
    DateTimeVec		(*dateTimeVec)(const void *, unsigned);
  }		      get_;

  template <unsigned Code, ZuIfT<(Code < ZfFieldTC::N), int> = 0>
  auto get(const void *o, unsigned i) const {
#define ZfVField_GetFn(code, type, fn) \
    if constexpr (Code == ZfFieldTC::code) return get_.fn(o, i);
    ZfVField_Codes(ZfVField_GetFn)
#undef ZfVField_GetFn
  }

  template <
    unsigned Code, typename S,
    ZuIfT<(Code < ZfFieldTC::N), int> = 0>
  void print(S &, const void *, unsigned, const ZfVField *, const ZtVFmt &) const;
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

// ZfVField is the type-erased field descriptor for runtime reflection
struct ZfVField {
  ZfVFieldType		*type;
  ZuCSpan		id;
  ZfVFieldProp::T	props;
  uint64_t		keys;
  uint64_t		group;
  uint64_t		descend;
  int16_t		ctor;	// -1 if not a constructor parameter
  int8_t		ndp;	// defaults to sentinel null

  ZfVFieldGet		get;
  ZfVFieldSet		set;

  ZfVFieldGet		constant;

  ZfVField() = default;
  ZfVField(ZfVFieldType *type_, ZuCSpan id_, ZfVFieldProp::T props_) :
    type{type_}, id{id_}, props{props_}, keys{}, group{}, descend{},
    ctor{-1}, ndp{ZuCmp<int8_t>::null()}, get{}, set{}, constant{} { }

  template <typename Field>
  ZfVField(Field) :
    type{Field::Type::vtype()},
    id{Field::id()},
    props{Field::mprops()},
    keys{ZuSeqBitmap<ZuFieldProp::GetKeys<typename Field::Props>>()},
    group{ZuSeqBitmap<ZuFieldProp::GetGroup<typename Field::Props>>()},
    descend{ZuSeqBitmap<ZuFieldProp::GetDescend<typename Field::Props>>()},
    ctor{ZfVFieldProp::GetCtor<typename Field::Props>{}},
    ndp{ZfVFieldProp::GetNDP<typename Field::Props>{}},
    get{Field::getFn()},
    set{Field::setFn()},
    constant{Field::constantFn()} { }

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

// VGet print functions
template <typename S, typename T>
inline void ZfVField_printInt_(
  S &s, const T &v, const ZfVField *field, const ZtVFmt &fmt)
{
  if (ZuUnlikely(field->props & ZfVFieldProp::Enum())) {
    s << field->type->info.enum_()->print(v);
    return;
  }
  if (ZuUnlikely(field->props & ZfVFieldProp::Flags())) {
    ZuVStream s_{s};
    field->type->info.flags()->print(v, s_, fmt);
    return;
  }
  if (field->props & ZfVFieldProp::Hex()) {
    s << v.vfmt(fmt.scalar).hex();
    return;
  }
  s << v.vfmt(fmt.scalar);
}

template <unsigned Code, typename S, ZuIfT<(Code < ZfFieldTC::N), int>>
inline void
VGet::print(
  S &s, const void *o, unsigned i, const ZfVField *field,
  const ZtVFmt &fmt
) const {
  if constexpr (Code == ZfFieldTC::CString) {
    auto v = get_.cstring(o, i);
    s << Print::CString{v};
  } else if constexpr (Code == ZfFieldTC::String) {
    auto v = get_.string(o, i);
    s << Print::String{v};
  } else if constexpr (Code == ZfFieldTC::Bytes) {
    ZuBSpan v = get_.bytes(o, i);
    auto n = ZuBase64::enclen(v.length());
    auto buf = ZtScratch(ZtBArray<>, n);
    buf.length(n);
    buf.length(ZuBase64::encode(buf, v));
    s << ZuCSpan(buf);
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
    ZuBox<double> v = get_.float_(o, i);
    auto ndp = field->ndp;
    if (!ZuNull(ndp))
      s << v.vfmt(fmt.scalar).fp(ndp);
    else
      s << v.vfmt(fmt.scalar);
  } else if constexpr (Code == ZfFieldTC::Fixed) {
    ZuFixed v = get_.fixed(o, i);
    auto ndp = field->ndp;
    if (!ZuNull(ndp))
      s << v.vfmt(fmt.scalar).fp(ndp);
    else
      s << v.vfmt(fmt.scalar);
  } else if constexpr (Code == ZfFieldTC::Decimal) {
    ZuDecimal v = get_.decimal(o, i);
    auto ndp = field->ndp;
    if (!ZuNull(ndp))
      s << v.vfmt(fmt.scalar).fp(ndp);
    else
      s << v.vfmt(fmt.scalar);
  } else if constexpr (Code == ZfFieldTC::Time) {
    ZuDateTime v{get_.time(o, i)};
    s << v.fmt(fmt.datePrint);
  } else if constexpr (Code == ZfFieldTC::DateTime) {
    ZuDateTime v{get_.dateTime(o, i)};
    s << v.fmt(fmt.datePrint);
  } else if constexpr (Code == ZfFieldTC::UDT) {
    ZuVStream stream{s};
    if (auto print = field->type->info.udt()->print)
      if (auto v = get_.udt(o, i)) print(v, stream, fmt);
  // ZuVArray::all visits the elements synchronously.
  // @z{push; disable: escaping_callback_borrow}
  } else if constexpr (Code == ZfFieldTC::CStringVec) {
    s << fmt.vecPrefix;
    bool first = true;
    CStringVec vec{get_.cstringVec(o, i)};
    vec.all([&s, &first, &fmt](const char *v) {
      if (!first)
	s << fmt.vecDelim;
      else
	first = false;
      s << Print::CString{v};
    });
    s << fmt.vecSuffix;
  } else if constexpr (Code == ZfFieldTC::StringVec) {
    s << fmt.vecPrefix;
    bool first = true;
    StringVec vec{get_.stringVec(o, i)};
    vec.all([&s, &first, &fmt](ZuCSpan v) {
      if (!first)
	s << fmt.vecDelim;
      else
	first = false;
      s << Print::String{v};
    });
    s << fmt.vecSuffix;
  } else if constexpr (Code == ZfFieldTC::BytesVec) {
    s << fmt.vecPrefix;
    bool first = true;
    BytesVec vec{get_.bytesVec(o, i)};
    vec.all([&s, &fmt, &first](ZuBSpan v) {
      if (!first)
	s << fmt.vecDelim;
      else
	first = false;
      s << Print::Bytes{v};
    });
    s << fmt.vecSuffix;
  }

#define ZfVField_printIntVec(width) \
  else if constexpr (Code == ZfFieldTC::Int##width##Vec) {  \
    s << fmt.vecPrefix;  \
    Int##width##Vec vec{get_.int##width##Vec(o, i)};  \
    bool first = true;  \
    vec.all([&s, field, &fmt, &first](ZuBox<int##width##_t> v) {  \
      if (!first) \
	s << fmt.vecDelim; \
      else \
	first = false; \
      ZfVField_printInt_(s, v, field, fmt);  \
    });  \
    s << fmt.vecSuffix;  \
  } \
  else if constexpr (Code == ZfFieldTC::UInt##width##Vec) {  \
    s << fmt.vecPrefix;  \
    UInt##width##Vec vec{get_.uint##width##Vec(o, i)};  \
    bool first = true;  \
    vec.all([&s, field, &fmt, &first](ZuBox<uint##width##_t> v) {  \
      if (!first) \
	s << fmt.vecDelim; \
      else \
	first = false; \
      ZfVField_printInt_(s, v, field, fmt);  \
    });  \
    s << fmt.vecSuffix;  \
  }
  ZfVField_printIntVec(8)
  ZfVField_printIntVec(16)
  ZfVField_printIntVec(32)
  ZfVField_printIntVec(64)
  ZfVField_printIntVec(128)

  else if constexpr (Code == ZfFieldTC::FloatVec) {
    s << fmt.vecPrefix;
    FloatVec vec{get_.floatVec(o, i)};
    auto ndp = field->ndp;
    bool first = true;
    if (!ZuNull(ndp))
      vec.all([&s, &fmt, ndp, &first](ZuBox<double> v) {
	if (!first)
	  s << fmt.vecDelim;
	else
	  first = false;
	s << v.vfmt(fmt.scalar).fp(ndp);
      });
    else
      vec.all([&s, &first, &fmt](ZuBox<double> v) {
	if (!first)
	  s << fmt.vecDelim;
	else
	  first = false;
	s << v.vfmt(fmt.scalar);
      });
    s << fmt.vecSuffix;
  } else if constexpr (Code == ZfFieldTC::FixedVec) {
    s << fmt.vecPrefix;
    bool first = true;
    FixedVec vec{get_.fixedVec(o, i)};
    auto ndp = field->ndp;
    if (!ZuNull(ndp))
      vec.all([&s, &fmt, ndp, &first](const ZuFixed &v) {
	if (!first)
	  s << fmt.vecDelim;
	else
	  first = false;
	s << v.vfmt(fmt.scalar).fp(ndp);
      });
    else
      vec.all([&s, &first, &fmt](const ZuFixed &v) {
	if (!first)
	  s << fmt.vecDelim;
	else
	  first = false;
	s << v.vfmt(fmt.scalar);
      });
    s << fmt.vecSuffix;
  } else if constexpr (Code == ZfFieldTC::DecimalVec) {
    s << fmt.vecPrefix;
    DecimalVec vec{get_.decimalVec(o, i)};
    auto ndp = field->ndp;
    bool first = true;
    if (!ZuNull(ndp))
      vec.all([&s, &fmt, ndp, &first](const ZuDecimal &v) {
	if (!first)
	  s << fmt.vecDelim;
	else
	  first = false;
	s << v.vfmt(fmt.scalar).fp(ndp);
      });
    else
      vec.all([&s, &first, &fmt](const ZuDecimal &v) {
	if (!first)
	  s << fmt.vecDelim;
	else
	  first = false;
	s << v.vfmt(fmt.scalar);
      });
    s << fmt.vecSuffix;
  } else if constexpr (Code == ZfFieldTC::TimeVec) {
    s << fmt.vecPrefix;
    bool first = true;
    TimeVec vec{get_.timeVec(o, i)};
    vec.all([&s, &fmt, &first](const ZuTime &v_) {
      ZuDateTime v{v_};
      if (!first)
	s << fmt.vecDelim;
      else
	first = false;
      s << v.fmt(fmt.datePrint);
    });
    s << fmt.vecSuffix;
  } else if constexpr (Code == ZfFieldTC::DateTimeVec) {
    s << fmt.vecPrefix;
    bool first = true;
    DateTimeVec vec{get_.dateTimeVec(o, i)};
    vec.all([&s, &fmt, &first](const ZuDateTime &v) {
      if (!first)
	s << fmt.vecDelim;
      else
	first = false;
      s << v.fmt(fmt.datePrint);
    });
    s << fmt.vecSuffix;
  }
  // @z{pop}
}

namespace VecScan {

// A valid prefix starts a replacement vector, including an empty one.
// Accept a parsed prefix of the elements if the input ends early.
template <typename L>
inline bool scan(ZuCSpan s, const ZtVFmt &fmt, L &&l) {
  s.trim();
  if (!s.match(fmt.vecPrefix)) return false;
  s.offset(fmt.vecPrefix.length());
  s.trim();
  while (s && (!fmt.vecSuffix || !s.match(fmt.vecSuffix)) && l(s)) {
    s.trim();
    if (!s.match(fmt.vecDelim)) break;
    s.offset(fmt.vecDelim.length());
    s.trim();
  }
  return true;
}

} // VecScan

// VSet scan functions
template <typename T>
T ZfVField_scanInt_(ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt)
{
  if (ZuUnlikely(field->props & ZfVFieldProp::Enum()))
    return field->type->info.enum_()->scan(s);
  if (ZuUnlikely(field->props & ZfVFieldProp::Flags()))
    return field->type->info.flags()->scan(s, fmt);
  if (field->props & ZfVFieldProp::Hex())
    return ZuBox<T>{ZuFmt::Hex<>{}, s};
  return ZuBox<T>{s};
}

inline ZuCSpan ZfVField_scanVecElem(ZuCSpan s, const ZtVFmt &fmt)
{
  for (unsigned i = 0, n = s.length(); i < n; ++i) {
    ZuCSpan tail{s.data() + i, n - i};
    if ((fmt.vecDelim && tail.match(fmt.vecDelim)) ||
	(fmt.vecSuffix && tail.match(fmt.vecSuffix))) {
      s.trunc(i);
      break;
    }
  }
  return s;
}

template <typename T>
int ZfVField_scanIntVec_(
  T &v, ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt)
{
  if (ZuUnlikely(field->props & ZfVFieldProp::Enum())) {
    auto s_ = ZfVField_scanVecElem(s, fmt);
    auto v_ = field->type->info.enum_()->scan(s_);
    v = v_;
    if (v_ < 0) return -1;
    return int(s_.length());
  }
  if (ZuUnlikely(field->props & ZfVFieldProp::Flags())) {
    auto s_ = ZfVField_scanVecElem(s, fmt);
    auto v_ = field->type->info.flags()->scan(s_, fmt);
    v = v_;
    if (!v_) return -1;
    return int(s_.length());
  }
  if (field->props & ZfVFieldProp::Hex())
    return v.template scan<ZuFmt::Hex<>>(s);
  return v.scan(s);
}

template <unsigned Code, ZuIfT<(Code < ZfFieldTC::N), int>>
inline void
VSet::scan(
  void *o, unsigned i, ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt
) const {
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
    auto n = ZuBase64::declen(s.length());
    auto buf = ZtScratch(ZtBArray<>, n);
    buf.length(n);
    buf.length(ZuBase64::decode(buf, ZuBSpan{s}));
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
    set_.float_(o, i, ZuBox<double>{s});
  } else if constexpr (Code == ZfFieldTC::Fixed) {
    set_.fixed(o, i, ZuFixed{s});
  } else if constexpr (Code == ZfFieldTC::Decimal) {
    set_.decimal(o, i, ZuDecimal{s});
  } else if constexpr (Code == ZfFieldTC::Time) {
    set_.time(o, i, ZuDateTime{fmt.dateScan, s}.as_time());
  } else if constexpr (Code == ZfFieldTC::DateTime) {
    set_.dateTime(o, i, ZuDateTime{fmt.dateScan, s});
  } else if constexpr (Code == ZfFieldTC::UDT) {
    if (auto scan = field->type->info.udt()->scan) scan(set_.udt, o, i, s, fmt);
  } else if constexpr (ZfFieldTC::IsVec<Code>{}) {
    enum { ElemCode = ZfFieldTC::Elem<Code>{} };
    using Elem = ZfFieldTC::Type<ElemCode>;
    using Elems = ZtArray<Elem, ZtArrayHeapID<"ZfStruct.Scan">>;
    auto elems = ZtScratch(Elems, 8);
    if constexpr (ElemCode == ZfFieldTC::CString || ElemCode == ZfFieldTC::String ||
	ElemCode == ZfFieldTC::Bytes) {
      // Keep all decoded spans alive until the field setter has copied them.
      if (ZuUnlikely(s.length() >= UINT_MAX)) return;
      unsigned size = s.length() + 1;
      auto buf = ZmScratch(char, size);
      buf.length(size);
      ZuSpan<char> dst{buf};
      if (!VecScan::scan(s, fmt, [&dst, &elems, &fmt](ZuCSpan &s) {
	static_cast<void>(fmt); // used only for text elements
	if constexpr (ElemCode == ZfFieldTC::Bytes) {
	  unsigned n = 0;
	  while (n < s.length() && ZuBase64::is(s[n])) ++n;
	  if (!n) return false;
	  while (n < s.length() && s[n] == '=') ++n;
	  ZuSpan<uint8_t> bytes{dst};
	  auto len = ZuBase64::decode(bytes, ZuBSpan{s.data(), n});
	  elems.push(ZuBSpan{bytes.data(), len});
	  dst.offset(len);
	  s.offset(n);
	} else {
	  auto before = s.length();
	  unsigned n = Scan::strElem(dst, s, fmt.vecDelim, fmt.vecSuffix);
	  if (s.length() == before) return false;
	  if constexpr (ElemCode == ZfFieldTC::CString) {
	    dst[n] = 0;
	    elems.push(dst.data());
	    dst.offset(n + 1);
	  } else {
	    elems.push(ZuCSpan{dst.data(), n});
	    dst.offset(n);
	  }
	}
	return true;
      })) return;
      set<Code>(o, i, elems);
    } else {
      if (!VecScan::scan(s, fmt, [&elems, &field, &fmt](ZuCSpan &s) {
	static_cast<void>(field); // used only for integers
	static_cast<void>(fmt); // used only for dates, times, and integers
	int n;
	if constexpr (ElemCode == ZfFieldTC::Time || ElemCode == ZfFieldTC::DateTime) {
	  ZuDateTime v;
	  if ((n = v.scan(fmt.dateScan, s)) <= 0) return false;
	  if constexpr (ElemCode == ZfFieldTC::Time)
	    elems.push(v.as_time());
	  else
	    elems.push(v);
	} else if constexpr (ElemCode >= ZfFieldTC::Int8 && ElemCode <= ZfFieldTC::UInt128) {
	  ZuBox<Elem> v;
	  if ((n = ZfVField_scanIntVec_(v, s, field, fmt)) <= 0) return false;
	  elems.push(v.val());
	} else {
	  ZuIf<ElemCode == ZfFieldTC::Float, ZuBox<double>, Elem> v;
	  if ((n = v.scan(s)) <= 0) return false;
	  elems.push(v);
	}
	s.offset(n);
	return true;
      })) return;
      set<Code>(o, i, elems);
    }
  }
}

} // ZfStruct_

// Skip has metadata only, including no ReadOnly/accessor contract. Select
// the non-writable field specialization without inspecting absent accessors.
template <typename Field, bool = ZuFieldActive<Field>{}>
struct ZfFieldWritable : public ZuFalse { };
template <typename Field>
struct ZfFieldWritable<Field, true> : public ZuBool<!Field::ReadOnly> { };

// ZfField extends ZuField for compile-time reflection
template <typename Base_>
struct ZfField_ : public Base_ {
  using Base = Base_;
  using Orig = Base;
  using O = Base::O;
  using T = Base::T;
  using Props = Base::Props;
  static constexpr ZfVFieldProp::T mprops() {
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
  using Print = ZfStruct_::Print::CString;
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
  using Print = ZfStruct_::Print::String;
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
    .info = {.enumPtr = []() -> ZfVFieldEnum * { \
      return ZfVFieldEnum_<ZuFieldProp::GetEnum<Props>>::instance(); \
    }()} \
  } { } \
}; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_<T, Props, false, true> : public ZfVFieldType { \
  ZfVFieldType_##Code_() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.flagsPtr = []() -> ZfVFieldFlags * { \
      return ZfVFieldFlags_<ZuFieldProp::GetFlags<Props>>::instance(); \
    }()} \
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
	case Deflt:   return deflt();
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
  template <typename Fmt = ZtFmt::Default> struct Print {
    const T &v;

    template <typename S, typename U = T,
      typename = decltype(void(bool(ZfFieldType_UDT_HasFmt<U, Fmt>{})))>
    friend S &
    operator <<(S &s, const Print &print) {
      if constexpr (ZfFieldType_UDT_HasFmt<U, Fmt>{}) {
	s << print.v.template fmt<Fmt>();
      } else {
	s << print.v;
      }
      return s;
    }
  };
  inline static ZfVFieldType *vtype();
};
template <typename T, typename Props>
struct ZfFieldType<ZfFieldTC::UDT, T, Props> :
    public ZfFieldType_UDT<T, Props> { };

template <typename T, typename = void>
struct ZfVFieldType_UDT_Print {
  static auto printFn() {
    return [](const void *, ZuVStream &, const ZtVFmt &) { };
  }
};
template <typename T>
struct ZfVFieldType_UDT_Print<T,
  decltype((ZuDeclVal<ZuVStream &>() << ZuDeclVal<const T &>()), void())> {
  static auto printFn() {
    return [](const void *v, ZuVStream &s, const ZtVFmt &) {
      s << *reinterpret_cast<const T *>(v);
    };
  }
};
template <typename T, typename = void>
struct ZfVFieldType_UDT_Scan {
  static auto scanFn() {
    return [](
      void (*)(void *, unsigned, const void *), void *, unsigned,
      ZuCSpan, const ZtVFmt &) { };
  }
};
template <typename T>
struct ZfVFieldType_UDT_Scan<
  T, ZuIfT<!ZuTraits<T>::IsArray,
    decltype((ZuDeclVal<T &>() = ZuCSpan()), void())>
> {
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
template <typename T, typename Props>
struct ZfVFieldType_UDT : public ZfVFieldType {
  ZfVFieldType_UDT() : ZfVFieldType{
    .code = ZfFieldTC::UDT,
    .props = ZfVFieldProp::Value<Props>{},
    .info = {.udtPtr = []() -> ZfVFieldUDT * {
      static ZfVFieldUDT info{
	.id = ZfVFieldTypeID(static_cast<T *>(nullptr)),
	.info = &typeid(T),
	.print = ZfVFieldType_UDT_Print<T>::printFn(),
	.scan = ZfVFieldType_UDT_Scan<T>::scanFn()
      };
      return &info;
    }()}
  } { }
};
template <typename T, typename Props>
ZfVFieldType *ZfFieldType_UDT<T, Props>::vtype() {
  return ZmSingleton<ZfVFieldType_UDT<T, Props>>::instance();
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
  static ZfVFieldGet getFn() {
    using O = Base::O;
    // field get() returns a crvalue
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
      if constexpr (__is_constructible(T)) return T{};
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
  static ZfVFieldSet setFn() {
    return {.set_ = {.udt = [](void *o, unsigned, const void *p) {
      Base::set(*static_cast<O *>(o), *static_cast<const T *>(p));
    }}};
  }
};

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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	s << ZfStruct_::Print::CString{print.vec[i]};
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.cstringVec = [](const void *o, unsigned) -> CStringVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.cstringVec = [](const void *o, unsigned) -> CStringVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	s << ZfStruct_::Print::String{print.vec[i]};
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.stringVec = [](const void *o, unsigned) -> StringVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.stringVec = [](const void *o, unsigned) -> StringVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	s << ZfStruct_::Print::Bytes{print.vec[i]};
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.bytesVec = [](const void *o, unsigned) -> BytesVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.bytesVec = [](const void *o, unsigned) -> BytesVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix(); \
      bool first = true; \
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) { \
	if (!first) \
	  s << Fmt::VecDelim(); \
	else \
	  first = false; \
	s << ZfFieldPrintInt<Props, Fmt, B>(print.vec[i]); \
      } \
      return s << Fmt::VecSuffix(); \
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
    .info = {.enumPtr = []() -> ZfVFieldEnum * { \
      return ZfVFieldEnum_<ZuFieldProp::GetEnum<Props>>::instance(); \
    }()} \
  } { } \
}; \
template <typename T, typename Props> \
struct ZfVFieldType_##Code_##Vec<T, Props, false, true> : \
  public ZfVFieldType \
{ \
  ZfVFieldType_##Code_##Vec() : ZfVFieldType{ \
    .code = ZfFieldTC::Code_##Vec, \
    .props = ZfVFieldProp::Value<Props>{}, \
    .info = {.flagsPtr = []() -> ZfVFieldFlags * { \
      return ZfVFieldFlags_<ZuFieldProp::GetFlags<Props>>::instance(); \
    }()} \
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
    return {.get_ = {.Type_##Vec = [](const void *o, unsigned) -> Code_##Vec { \
      return Base::get(*static_cast<const O *>(o)); \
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
    return {.get_ = {.Type_##Vec = [](const void *o, unsigned) -> Code_##Vec { \
      switch (int(reinterpret_cast<uintptr_t>(o))) { \
	case Deflt:   return deflt(); \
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
      Base::set(*static_cast<O *>(o), ZuMv(v)); \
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	using Elem = ZuDecay<decltype(print.vec[i])>;
	ZuBox<Elem> v = print.vec[i];
	if constexpr (ZuFieldProp::HasNDP<Props>{})
	  s << v.template fp<ZuFieldProp::GetNDP<Props>{}, '\0', Fmt>();
	else
	  s << v.template fmt<Fmt>();
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.floatVec = [](const void *o, unsigned) -> FloatVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.floatVec = [](const void *o, unsigned) -> FloatVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	s << print.vec[i].template fmt<Fmt>();
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.fixedVec = [](const void *o, unsigned) -> FixedVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.fixedVec = [](const void *o, unsigned) -> FixedVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	s << print.vec[i].template fmt<Fmt>();
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.decimalVec = [](const void *o, unsigned) -> DecimalVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.decimalVec = [](const void *o, unsigned) -> DecimalVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	ZuDateTime v{print.vec[i]};
	s << v.fmt(Fmt::DatePrint_());
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.timeVec = [](const void *o, unsigned) -> TimeVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.timeVec = [](const void *o, unsigned) -> TimeVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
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
      s << Fmt::VecPrefix();
      bool first = true;
      for (unsigned i = 0, n = ZuTraits<T>::length(print.vec); i < n; i++) {
	if (!first)
	  s << Fmt::VecDelim();
	else
	  first = false;
	ZuDateTime v{print.vec[i]};
	s << v.fmt(Fmt::DatePrint_());
      }
      return s << Fmt::VecSuffix();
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
    return {.get_ = {.dateTimeVec = [](const void *o, unsigned) -> DateTimeVec {
      return Base::get(*static_cast<const O *>(o));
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
    return {.get_ = {.dateTimeVec = [](const void *o, unsigned) -> DateTimeVec {
      switch (int(reinterpret_cast<uintptr_t>(o))) {
	case Deflt:   return deflt();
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
      Base::set(*static_cast<O *>(o), ZuMv(v));
    }}};
  }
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
#define ZfField_RenderDecl__(O, ID, ...) \
  using Props_ = ZfField(O, ID)::Props; \
  using Props = Props_::template Push<ZuField_Props_(__VA_ARGS__)>;
#define ZfField_RenderDecl_(O, Facet, ID, ...) \
  struct ZfField(O##_##Facet, ID) : public ZfField(O, ID) { \
    __VA_OPT__(ZfField_RenderDecl__(O, ID, __VA_ARGS__)) \
  };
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

template <typename Field>
struct ZfFieldPrint_ {
  using O = Field::O;
  using Print = Field::Type::template Print<ZtFmt::Default>;
  const O &o;
  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const ZfFieldPrint_ &print) {
    return s << Field::id() << ':' << Print{Field::get(print.o)};
  }
};

struct ZfStructPrint : public ZuPrintDelegate {
  template <typename U>
  using Print_Filter =
    ZuBool<!ZuTypeIn<ZuFieldProp::Hidden, typename U::Props>{}>;
  template <typename S, typename O>
  static void print(S &s, const O &o) {
    using Fields = ZuTypeGrep<Print_Filter, ZuActiveFields<O>>;
    s << '{';
    ZuUnroll::all<Fields>([&s, &o]<typename Field>() {
      if constexpr (ZuTypeIndex<Field, Fields>{}) s << ',';
      s << ZfFieldPrint_<Field>{o};
    });
    s << '}';
  }
};

// runtime field descriptors

using ZfVFieldArray = ZuSpan<const ZfVField *>;

template <typename O, typename VField, typename Facet = ZuFacet::Core>
class ZfVFieldFactory {
  using Fields = ZuActiveFields<O, Facet>;
  enum { N = Fields::N };

  template <unsigned ...I>
  ZfVFieldFactory(ZuSeq<I...>) :
    m_fields{VField{ZuType<I, Fields>{}}...},
    m_ptrs{static_cast<const ZfVField *>(&m_fields[I])...} { }

public:
  static ZfVFieldFactory *instance() {
    return ZmSingleton<ZfVFieldFactory>::instance();
  }

  ZfVFieldFactory() : ZfVFieldFactory{ZuMkSeq<N>{}} { }

  ZfVFieldArray fields() { return {m_ptrs, N}; }

private:
  const VField		m_fields[N];
  const ZfVField	*m_ptrs[N];
};
template <typename O, typename VField = ZfVField, typename Facet = ZuFacet::Core>
inline ZfVFieldArray ZfVFields() {
  if constexpr (ZuActiveFields<O, Facet>::N)
    return ZfVFieldFactory<O, VField, Facet>::instance()->fields();
  else
    return {};
}

template <typename O, typename Facet = ZuFacet::Core>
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

using ZfVKeyFieldArray = ZuSpan<const ZfVFieldArray>;

template <typename O, typename VField, typename Facet = ZuFacet::Core>
struct ZfVKeyFields_ {
  ZfVKeyFieldArray	keys;

  static ZfVKeyFields_ *instance() {
    return ZmSingleton<ZfVKeyFields_>::instance();
  }

  ZfVKeyFields_() {
    using KeyIDs = ZuStructKeyIDs_<ZuActiveFields<O, Facet>>::T;
    static ZfVFieldArray data_[KeyIDs::N];
    ZuUnroll::all<KeyIDs>([](auto i) {
      using Fields = ZuTypeGrep<ZuStructKeyFilter<i>::template Filter, ZuActiveFields<O, Facet>>;
      if constexpr (Fields::N) data_[i] = ZfVFields<ZuStructKeyT<O, i>, VField, Facet>();
    });
    keys = {&data_[0], KeyIDs::N};
  }
};
template <typename O, typename VField = ZfVField, typename Facet = ZuFacet::Core>
inline ZfVKeyFieldArray ZfVKeyFields() {
  using Keys = ZuTypeGrep<ZuStructKeyFilter<ZuStructKeyID::Union>::Filter,
    ZuActiveFields<O, Facet>>;
  if constexpr (Keys::N)
    return ZfVKeyFields_<O, VField, Facet>::instance()->keys;
  else
    return {};
}

// @z{pop}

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

// A tuple borrows its schema. Only tuples returned by alloc() go to free().
struct ZfSchema;
struct ZfTuple {
  ZfSchema	*schema;
};

// Compiled schemas borrow all metadata from the field factories.
struct ZfSchema {
  using AllocFn = void *(*)(ZfSchema *);
  using FreeFn = void (*)(void *);
  using MatchFn = int (*)(const ZfSchema *, ZuCSpan);

  AllocFn		allocFn = nullptr;
  FreeFn		freeFn = nullptr;
  MatchFn		matcher = nullptr;
  ZfVFieldArray		fields;
  ZfVKeyFieldArray	keyFields;
  size_t		size = 0;

  void *alloc() { return allocFn(this); }
  void free(void *o) const { if (o) freeFn(o); }
  int lookup(ZuCSpan id) const { return matcher(this, id); }

  template <typename S>
  void print(S &out, const void *o, const ZtVFmt &fmt) const {
    out << '{';
    bool first = true;
    for (unsigned i = 0; i < fields.length(); ++i) {
      auto field = fields[i];
      if (field->props & ZfVFieldProp::Hidden()) continue;
      if (!first)
	out << ',';
      else
	first = false;
      out << field->id << ':';
      ZuSwitch::dispatch<ZfFieldTC::N>(field->type->code, [field, o, i, &out, &fmt](auto I) {
	field->get.print<I>(out, o, i, field, fmt);
      });
    }
    out << '}';
  }
};

template <typename O, typename Facet = ZuFacet::Core>
struct ZfSchemaT : public ZfSchema {
  ZfSchemaT() : ZfSchema{
    [](ZfSchema *) -> void * { return new O(); },
    [](void *o) { delete static_cast<O *>(o); },
    [](const ZfSchema *, ZuCSpan id) -> int {
      return ZuMatcher<ZfFieldMatcher<O, Facet>>().exact(id);
    },
    ZfVFields<O, ZfVField, Facet>(),
    ZfVKeyFields<O, ZfVField, Facet>(),
    sizeof(O)} { }

  static ZfSchemaT *instance() { return ZmSingleton<ZfSchemaT>::instance(); }
};

namespace ZfStruct_ {

struct Layout {
  static const void *ptr(const ZfTuple *, unsigned);
  static ZfAPI void assign(void *, const void *);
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
#undef ZfVField_Codes

} // ZfStruct_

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
      using Access = ZfStruct_::TupleAccess<Field::Code, T>;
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
struct ZfTupleSchema : public ZfSchema {
  using AllocFn_ = void *(*)(size_t);
  using FreeFn_ = void (*)(const void *, size_t);
  using Heap = ZmVHeap<"ZfTuple">;
  ZmListDerive(Enums, ZfVFieldEnum,
    ZmListNode<ZfVFieldEnum, ZmListHeapID<"ZfSchema.Enums">>);
  ZmListDerive(Flags, ZfVFieldFlags,
    ZmListNode<ZfVFieldFlags, ZmListHeapID<"ZfSchema.Flags">>);
  struct UDT : public ZfVFieldUDT {
    ZfTupleSchema	*schema;

    explicit UDT(ZfTupleSchema *s) :
      ZfVFieldUDT{"ZfTuple", &typeid(ZfTuple), UDT::print, nullptr}, schema{s} { }

    static ZfAPI void print(const void *o, ZuVStream &out, const ZtVFmt &fmt);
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

  ZfAPI ZfVFieldType *addType(int code, ZfVFieldProp::T props = 0);
  ZfAPI ZfVFieldType *addEnum(int code, ZfVFieldEnum map, ZfVFieldProp::T props = 0);
  ZfAPI ZfVFieldType *addFlags(int code, ZfVFieldFlags map, ZfVFieldProp::T props = 0);
  // The caller must finish the child schema first and keep it alive for
  // the lifetime of this schema. Child tuples live inline in the parent.
  ZfAPI ZfVFieldType *addUDT(ZfTupleSchema *schema, ZfVFieldProp::T props = 0);

  ZfAPI ZfVField *addField(ZfVFieldType *type, ZuCSpan id, ZfVFieldProp::T props = 0);

  ZfAPI void finish();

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

inline const void *ZfStruct_::Layout::ptr(const ZfTuple *o, unsigned i) {
  return static_cast<const ZfTupleSchema *>(o->schema)->ptr(o, i);
}

#endif /* ZfStruct_HH */

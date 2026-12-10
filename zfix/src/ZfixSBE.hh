//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixSBE_HH
#define ZfixSBE_HH

#include <zof/ZfixFmtLib.hh>

#include <float.h>
#include <limits.h>
#include <string.h>

#include <zof/ZuByteSwap.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZuUnroll.hh>

#include <zof/ZfStruct.hh>

ZuStructFacet(SBE);

namespace ZuFieldProp::SBE {
  template <uint16_t> struct ID { };
  template <unsigned> struct Offset { };
  template <unsigned> struct SinceVersion { };
  template <unsigned> struct BlockLength { };
  template <unsigned N> struct Count { ZuAssert(N > 0); };
  template <auto> struct Constant { };
  template <auto> struct Null { };
  template <bool> struct Optional { };
  using Opt = Optional<true>;
  struct NoNull { };

  template <typename Wire> struct Encoding { using T = Wire; };
  template <ZuString> struct CharacterEncoding { };
  template <uint64_t> struct ChoiceMask { };
  template <unsigned> struct HeaderField { };
  template <unsigned> struct ByteOrder { };

  struct IncLength { };
  struct ExcLength { };
  template <unsigned> struct PrefixLength { };
  template <uint64_t> struct EncodingID { };
}

namespace ZfixSBE {

namespace ByteOrder {
  enum { Little, Big };
}

namespace HeaderMember {
  enum { BlockLength, TemplateID, SchemaID, Version, NumGroups, NumVarData, N };
}

namespace Status {
  enum {
    OK, Truncated, Capacity, WrongSchema, WrongTemplate, UnsupportedLayout,
    Required, Range, Conversion, UnknownIdentity, WorkLimit, FrameLength, Encoding
  };
}

namespace Presence {
  enum { Absent, Null, Value };
}

struct Result {
  unsigned	status = Status::OK;
  uint64_t	offset = 0;
  uint64_t	extent = 0;

  explicit operator bool() const { return status == Status::OK; }
};

template <typename Wire> struct Value {
  unsigned	state = Presence::Absent;
  Wire		value{};

  explicit operator bool() const { return state == Presence::Value; }
};

struct HeaderValues {
  uint64_t	blockLength = 0;
  uint64_t	templateID = 0;
  uint64_t	schemaID = 0;
  uint64_t	version = 0;
  uint64_t	numGroups = 0;
  uint64_t	numVarData = 0;
};

struct FrameInfo {
  HeaderValues	header;
  uint64_t	length = 0;
};

struct Header4 {
  uint16_t	blockLength = 0;
  uint16_t	templateID = 0;
  uint16_t	schemaID = 0;
  uint16_t	version = 0;
};

ZfStruct(, (Header4, SBE),
  (blockLength, (SBE::HeaderField<HeaderMember::BlockLength>), UInt16),
  (templateID, (SBE::HeaderField<HeaderMember::TemplateID>), UInt16),
  (schemaID, (SBE::HeaderField<HeaderMember::SchemaID>), UInt16),
  (version, (SBE::HeaderField<HeaderMember::Version>), UInt16));

struct Header6 {
  uint16_t	blockLength = 0;
  uint16_t	templateID = 0;
  uint16_t	schemaID = 0;
  uint16_t	version = 0;
  uint16_t	numGroups = 0;
  uint16_t	numVarData = 0;
};

ZfStruct(, (Header6, SBE),
  (blockLength, (SBE::HeaderField<HeaderMember::BlockLength>), UInt16),
  (templateID, (SBE::HeaderField<HeaderMember::TemplateID>), UInt16),
  (schemaID, (SBE::HeaderField<HeaderMember::SchemaID>), UInt16),
  (version, (SBE::HeaderField<HeaderMember::Version>), UInt16),
  (numGroups, (SBE::HeaderField<HeaderMember::NumGroups>), UInt16),
  (numVarData, (SBE::HeaderField<HeaderMember::NumVarData>), UInt16));

// Standard SOFH prefix followed by the four-member little-endian SBE header.
#pragma pack(push, 1)
struct SOFH {
  using Props = ZfProps<ZuFieldProp::SBE::PrefixLength<6>>;
  friend Props ZfStruct_Props(SOFH *);

  ZuBigEndian<uint32_t>	length;
  ZuBigEndian<uint16_t>	encoding;
  ZuLittleEndian<uint16_t> blockLength;
  ZuLittleEndian<uint16_t> templateID;
  ZuLittleEndian<uint16_t> schemaID;
  ZuLittleEndian<uint16_t> version;
};
#pragma pack(pop)

ZfStruct(, (SOFH, SBE),
  (length, (SBE::IncLength, SBE::ByteOrder<ByteOrder::Big>, SBE::Encoding<uint32_t>), UDT),
  (encoding, (SBE::EncodingID<0xeb50>, SBE::ByteOrder<ByteOrder::Big>,
    SBE::Encoding<uint16_t>), UDT),
  (blockLength, (SBE::HeaderField<HeaderMember::BlockLength>, SBE::Encoding<uint16_t>), UDT),
  (templateID, (SBE::HeaderField<HeaderMember::TemplateID>, SBE::Encoding<uint16_t>), UDT),
  (schemaID, (SBE::HeaderField<HeaderMember::SchemaID>, SBE::Encoding<uint16_t>), UDT),
  (version, (SBE::HeaderField<HeaderMember::Version>, SBE::Encoding<uint16_t>), UDT));

template <
  unsigned Version_ = 0, unsigned Order_ = ByteOrder::Little,
  typename Header_ = Header4>
struct Schema {
  using Header = Header_;
  enum { Version = Version_, Order = Order_ };
  static_assert(Order == ByteOrder::Little || Order == ByteOrder::Big,
    "invalid SBE byte order");
};

template <
  typename Object_, uint16_t SchemaID_, uint16_t TemplateID_,
  typename Schema_ = Schema<>, typename Facet_ = ZuFacet::SBE>
struct MT {
  using Object = Object_;
  using Schema = Schema_;
  using Facet = Facet_;
  enum { SchemaID = SchemaID_, TemplateID = TemplateID_ };
  static constexpr uint32_t Key = (uint32_t(SchemaID) << 16) | TemplateID;
};

template <typename ...Entry> struct MTList {
  using Messages = ZuTypeList<Entry...>;
  template <typename E> using Contains = ZuTypeIn<E, Messages>;
  enum { N = sizeof...(Entry) };

  static_assert([] {
    constexpr uint32_t keys[] = {0, Entry::Key...};
    for (unsigned i = 1; i <= N; ++i)
      for (unsigned j = 1; j < i; ++j)
	if (keys[i] == keys[j]) return false;
    return true;
  }(), "duplicate SBE schema and template identity");

  static bool containsSchema(uint64_t schemaID) {
    return ((schemaID == Entry::SchemaID) || ...);
  }

  template <typename Fn>
  static bool dispatch(uint64_t schemaID, uint64_t templateID, Fn &&fn) {
    return ((schemaID == Entry::SchemaID && templateID == Entry::TemplateID &&
      (fn.template operator()<Entry>(), true)) || ...);
  }
};

// The ADL hook ZfixSBE_Fmt(T *) can return Scalar<Wire> for a native wrapper.
// A custom scalar format can also provide static bool load(Wire, T &) and
// static bool save(const T &, Wire &) to check representation at conversion.
template <typename Wire_> struct Scalar { using Wire = Wire_; };

namespace Detail {

namespace SBE = ZuFieldProp::SBE;

template <typename Props, template <auto> class Prop, auto Def>
constexpr auto getProp() {
  if constexpr (ZuFieldProp::HasValue<Props, Prop>{})
    return ZuFieldProp::GetValue<Props, Prop>{}();
  else
    return Def;
}

template <typename T> struct NativeScalar { using Type = ZuUnder<T>; };
template <typename T, typename P> struct NativeScalar<ZuBox__<T, P>> {
  using Type = typename ZuBox__<T, P>::T;
};
template <typename T> using NativeScalarT = NativeScalar<T>::Type;

template <unsigned Code, typename T,
  bool = (Code >= ZfFieldTC::Int8 && Code <= ZfFieldTC::UInt64)>
struct DeclaredWire { using Type = NativeScalarT<T>; };
template <unsigned Code, typename T>
struct DeclaredWire<Code, T, true> { using Type = ZfFieldTC::Type<Code>; };
template <typename T>
struct DeclaredWire<ZfFieldTC::Bool, T, false> { using Type = uint8_t; };

template <typename T, typename Wire, typename = void> struct Format {
  using Type = Scalar<Wire>;
};
template <typename T, typename Wire> struct Format<T, Wire,
    decltype(ZfixSBE_Fmt(ZuDeclVal<T *>()), void())> {
  using Type = decltype(ZfixSBE_Fmt(ZuDeclVal<T *>()));
};

template <typename Fmt, typename T, typename Facet, typename Props, typename = void>
struct Conversion { using Type = Fmt; };
template <typename Fmt, typename T, typename Facet, typename Props>
struct Conversion<Fmt, T, Facet, Props,
    decltype(ZuDeclVal<typename Fmt::template Handler<T, Facet, Props>>(), void())> {
  using Type = typename Fmt::template Handler<T, Facet, Props>;
};

template <typename Fmt, typename Props,
  bool = ZuFieldProp::HasType<Props, SBE::Encoding>{}>
struct WireType { using Type = Fmt::Wire; };
template <typename Fmt, typename Props>
struct WireType<Fmt, Props, true> {
  using Type = ZuFieldProp::GetType<Props, SBE::Encoding>;
};

template <typename T>
constexpr bool Primitive = ZuTraits<T>::IsPrimitive &&
  (((ZuTraits<T>::IsIntegral && !ZuIsSame<T, bool>{}) &&
    (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8)) ||
   ZuIsSame<T, float>{} || ZuIsSame<T, double>{});

template <typename T, typename V>
constexpr bool fits(V v) {
  if constexpr (ZuTraits<T>::IsFloatingPoint) {
    if constexpr (ZuTraits<V>::IsFloatingPoint)
      return sizeof(T) >= sizeof(V) || !__builtin_isfinite(v) ||
	v >= -FLT_MAX && v <= FLT_MAX;
    else
      return true;
  } else if constexpr (ZuTraits<V>::IsIntegral) {
    if constexpr (ZuIsSame<T, bool>{}) return v == 0 || v == 1;
    constexpr unsigned bits = sizeof(T) << 3;
    constexpr bool sign = ZuTraits<T>::IsSigned;
    constexpr int128_t hi = (int128_t(1) << (bits - sign)) - 1;
    constexpr int128_t lo = sign ? -hi - 1 : 0;
    return int128_t(v) >= lo && int128_t(v) <= hi;
  } else {
    return false;
  }
}

template <typename T, unsigned Order>
T read(const uint8_t *p) {
  if constexpr (sizeof(T) == 1) {
    return T(*p);
  } else {
    using Word = ZuIf<Order == ByteOrder::Big, ZuBigEndian<T>, ZuLittleEndian<T>>;
    Word word;
    memcpy(static_cast<void *>(&word), p, sizeof(word));
    return T(word);
  }
}

template <typename T, unsigned Order>
void write(uint8_t *p, T value) {
  if constexpr (sizeof(T) == 1) {
    *p = uint8_t(value);
  } else {
    using Word = ZuIf<Order == ByteOrder::Big, ZuBigEndian<T>, ZuLittleEndian<T>>;
    const Word word{value};
    memcpy(p, &word, sizeof(word));
  }
}

template <unsigned Code, typename T,
  bool = (Code >= ZfFieldTC::Int8Vec && Code <= ZfFieldTC::FloatVec)>
struct FieldWire : DeclaredWire<Code, T> { };
template <unsigned Code, typename T>
struct FieldWire<Code, T, true> :
  DeclaredWire<ZfFieldTC::Elem<Code>{}(), typename ZuTraits<T>::Elem> { };
template <typename T> struct FieldWire<ZfFieldTC::String, T> { using Type = char; };
template <typename T> struct FieldWire<ZfFieldTC::Bytes, T> { using Type = uint8_t; };

template <typename F, typename Facet, unsigned DefaultOrder> struct Field {
  using Native = ZuDecay<typename F::T>;
  using Fmt = Format<Native, typename FieldWire<F::Code, Native>::Type>::Type;
  using Props = ZfValueProps<Native, typename F::Props>;
  using Wire = WireType<Fmt, Props>::Type;
  using Convert = Conversion<Fmt, Native, Facet, Props>::Type;

  enum {
    Order = getProp<Props, SBE::ByteOrder, DefaultOrder>(),
    Optional = getProp<Props, SBE::Optional, false>(),
    NoNull = ZuTypeIn<SBE::NoNull, Props>{},
    Text = F::Code == ZfFieldTC::String,
    Octets = F::Code == ZfFieldTC::Bytes,
    Array = Text || Octets ||
      (F::Code >= ZfFieldTC::Int8Vec && F::Code <= ZfFieldTC::FloatVec),
    Constant = ZuFieldProp::HasValue<Props, SBE::Constant>{},
    Since = getProp<typename F::Props, SBE::SinceVersion, 0U>()
  };
  static constexpr auto CharacterEncoding = getProp<Props, SBE::CharacterEncoding,
    ZuString{"US-ASCII"}>();
  static constexpr auto ConstantValue = getProp<Props, SBE::Constant, 0>();
  static constexpr unsigned Count = [] {
    if constexpr (Text && Constant)
      return getProp<Props, SBE::Count, ConstantValue.length()>();
    else
      return getProp<Props, SBE::Count, 1U>();
  }();
  static constexpr uint64_t Width = Constant ? 0 : uint64_t(sizeof(Wire))*Count;
  static_assert(Primitive<Wire>, "SBE needs a primitive wire encoding");
  static_assert(Order == ByteOrder::Little || Order == ByteOrder::Big,
    "invalid SBE field byte order");
  static_assert(Array || Count == 1, "SBE fixed array requires an array field");
  static_assert(!Array || Text || !Constant, "SBE array constant requires text");
  static_assert(!Text || ZuIsSame<Wire, char>{}, "SBE text requires char encoding");
  static_assert(!Octets || ZuIsSame<Wire, uint8_t>{}, "SBE octets require uint8 encoding");
  static_assert(!Constant || !Optional, "SBE constant cannot be optional");
  static_assert(!NoNull || !Optional, "SBE optional field requires a null encoding");
  static_assert(!ZuFieldProp::HasValue<Props, SBE::Null>{} ||
    fits<Wire>(getProp<Props, SBE::Null, 0>()), "SBE null is outside wire width");
  static_assert(!Constant || Text || fits<Wire>(ConstantValue),
    "SBE constant is outside wire width");

  static constexpr Wire null() {
    if constexpr (ZuIsSame<Wire, char>{})
      return Wire(getProp<Props, SBE::Null, char(0)>());
    else if constexpr (ZuTraits<Wire>::IsFloatingPoint)
      return Wire(getProp<Props, SBE::Null, Wire(__builtin_nan(""))>());
    else
      return Wire(getProp<Props, SBE::Null, ZuCmp<Wire>::null()>());
  }
  static bool isNull(Wire v) {
    if constexpr (NoNull) return false;
    if constexpr (ZuTraits<Wire>::IsFloatingPoint) {
      if (__builtin_isnan(null())) return __builtin_isnan(v);
    }
    return v == null();
  }
  static bool valid(Wire v) {
    if constexpr (Text || ZuIsSame<Wire, char>{}) {
      if constexpr (Text) if (!v) return true;
      if constexpr (CharacterEncoding == ZuString{"US-ASCII"})
	return v >= 0x20 && v <= 0x7e;
      return true;
    } else if constexpr (ZuFieldProp::HasRange<Props>{}) {
      using Range = ZuFieldProp::GetRange<Props>;
      return v >= Range::minimum() && v <= Range::maximum();
    } else {
      return true;
    }
  }
  static bool validSlot(Wire v) {
    if constexpr (Text || Octets) return valid(v);
    return !isNull(v) && valid(v);
  }
  static bool nativeNull(const Native &v) {
    if constexpr (NoNull) return false;
    else if constexpr (Array) return !ZuTraits<Native>::length(v);
    else if constexpr (ZuIsBoxed<Native>{}) return !*v;
    else if constexpr (HasEmpty<Native>{}) return Convert::empty(v);
    else if constexpr (ZuTraits<Native>::IsPrimitive) return ZuCmp<Native>::null(v);
    else return false;
  }

  static Value<Wire> get(const uint8_t *p, uint64_t version, unsigned i = 0) {
    if (version < Since) return {};
    if constexpr (Text && Constant) {
      auto s = ZuCSpan(ConstantValue);
      return {Presence::Value, i < s.length() ? s[i] : char(0)};
    } else if constexpr (Constant) {
      return {Presence::Value, Wire(ConstantValue)};
    } else {
      Wire v = read<Wire, Order>(p + uint64_t(i)*sizeof(Wire));
      return {Optional && isNull(v) ? Presence::Null : Presence::Value, v};
    }
  }
  static bool loadArray(const uint8_t *p, uint64_t version, Native &to) {
    if (version < Since) {
      setAbsent(to);
    } else if constexpr (Text) {
      if constexpr (Constant) {
	return assignSpan(to, ZuCSpan(ConstantValue));
      } else {
	if constexpr (Optional)
	  if (isNull(read<Wire, Order>(p))) return assignSpan(to, ZuCSpan{});
	auto end = static_cast<const uint8_t *>(memchr(p, 0, Count));
	return assignSpan(to, ZuCSpan(reinterpret_cast<const char *>(p),
	  end ? uint64_t(end - p) : Count));
      }
    } else if constexpr (Octets) {
      auto n = Optional && isNull(*p) ? 0U : Count;
      return assignSpan(to, ZuBSpan(p, n));
    } else {
      using Elem = ZuDecay<typename ZuTraits<Native>::Elem>;
      using T = NativeScalarT<Elem>;
      if constexpr (HasLength<Native>{}) {
	to.length(Optional && isNull(read<Wire, Order>(p)) ? 0U : Count);
	if (!to.length()) return Optional;
	if (to.length() != Count) return false;
	for (unsigned i = 0; i < Count; ++i) {
	  auto v = get(p, version, i);
	  if (!fits<T>(v.value)) return false;
	  to[i] = v.state == Presence::Null ? Elem{} : Elem(T(v.value));
	}
      } else {
	return false;
      }
    }
    return true;
  }
  static bool load(Value<Wire> v, Native &to) {
    if (v.state == Presence::Absent) {
      setAbsent(to);
      return true;
    }
    if (v.state == Presence::Null) {
      if constexpr (ZuIsBoxed<Native>{}) to = Native{};
      else if constexpr (ZuTraits<Native>::IsPrimitive) to = ZuCmp<Native>::null();
      else if constexpr (HasLoadNull<Native>{}) return Convert::loadNull(to);
      else to = Native{};
      return true;
    }
    if (!mapped(v.value)) return false;
    if constexpr (decltype(hasLoad<Native>(0)){}) {
      return Convert::load(v.value, to);
    } else if constexpr (ZuIsBoxed<Native>{} || ZuTraits<Native>::IsPrimitive ||
      ZuTraits<Native>::IsEnum) {
      using T = NativeScalarT<Native>;
      if (!fits<T>(v.value)) return false;
      to = Native(T(v.value));
      return true;
    } else {
      to = Native(v.value);
      return true;
    }
  }

  template <bool Selected, typename O>
  static unsigned save(uint8_t *p, const O &o) {
    if constexpr (Constant) {
      return Status::OK;
    } else if constexpr (!Selected) {
      if constexpr (!Optional) return Status::Required;
      else {
	if constexpr (Array) memset(p, 0, Width);
	write<Wire, Order>(p, null());
	return Status::OK;
      }
    } else if constexpr (Array) {
      return saveArray(p, F::get(o));
    } else {
      Wire w;
      const auto &v = F::get(o);
      if ((Optional || ZuIsBoxed<Native>{} || HasEmpty<Native>{}) && nativeNull(v)) {
	if constexpr (!Optional) return Status::Required;
	w = null();
      } else {
	if constexpr (decltype(hasSave<Native>(0)){}) {
	  if (!Convert::save(v, w)) return Status::Conversion;
	} else if constexpr (ZuIsBoxed<Native>{} || ZuTraits<Native>::IsPrimitive ||
	  ZuTraits<Native>::IsEnum) {
	  using T = NativeScalarT<Native>;
	  if (!fits<Wire>(T(v))) return Status::Conversion;
	  w = Wire(T(v));
	} else {
	  w = Wire(v);
	}
	if (!validSlot(w)) return Status::Range;
	if (!mapped(w)) return Status::Conversion;
      }
      write<Wire, Order>(p, w);
      return Status::OK;
    }
  }

private:
  template <typename N, typename = void> struct HasLength : ZuFalse { };
  template <typename N> struct HasLength<N,
    decltype(ZuDeclVal<N &>().length(0), ZuDeclVal<N &>()[0] = ZuDeclVal<typename
      ZuTraits<N>::Elem>(), void())> : ZuTrue { };
  template <typename N, typename M = Convert, typename = void>
  struct HasEmpty : ZuFalse { };
  template <typename N, typename M> struct HasEmpty<N, M,
    decltype(bool(M::empty(ZuDeclVal<const N &>())), void())> : ZuTrue { };
  template <typename N, typename M = Convert, typename = void>
  struct HasLoadNull : ZuFalse { };
  template <typename N, typename M> struct HasLoadNull<N, M,
    decltype(bool(M::loadNull(ZuDeclVal<N &>())), void())> : ZuTrue { };

  static void setAbsent(Native &to) {
    if constexpr (ZuFieldProp::HasDeflt<Props>{})
      to = Native(ZuFieldProp::GetDeflt<Props>::deflt());
    else if constexpr (!ZuIsSame<decltype(F::deflt()), void>{})
      to = Native(F::deflt());
  }

  template <typename Span> static bool assignSpan(Native &to, Span data) {
    to = data;
    return ZuTraits<Native>::length(to) == data.length();
  }

  static bool mapped(Wire v) {
    if constexpr (ZuFieldProp::HasEnum<Props>{}) {
      using Map = ZuFieldProp::GetEnum<Props>;
      if (!fits<int>(v)) return false;
      auto name = Map::v2s(int(v));
      if (!name || Map::s2v(name) != int(v)) return false;
    }
    if constexpr (ZuFieldProp::HasValue<Props, SBE::ChoiceMask>{}) {
      static_assert(ZuTraits<Wire>::IsIntegral && !ZuTraits<Wire>::IsSigned,
	"SBE choices require an unsigned wire encoding");
      constexpr auto mask = getProp<Props, SBE::ChoiceMask, uint64_t(0)>();
      static_assert(fits<Wire>(mask), "SBE choice is outside wire width");
      return !(uint64_t(v) & ~mask);
    } else if constexpr (ZuFieldProp::HasFlags<Props>{}) {
      using Map = ZuFieldProp::GetFlags<Props>;
      constexpr unsigned bits = sizeof(Wire) << 3;
      constexpr unsigned names = Map::Names::N;
      static_assert(ZuTraits<Wire>::IsIntegral && !ZuTraits<Wire>::IsSigned && names <= bits,
	"SBE choices require an unsigned wire encoding that covers all declared bits");
      if constexpr (names < bits) return !(uint64_t(v) >> names);
    }
    return true;
  }

  static unsigned saveArray(uint8_t *p, const Native &from) {
    auto n = ZuTraits<Native>::length(from);
    if constexpr (Optional) {
      if (!n) {
	memset(p, 0, Width);
	write<Wire, Order>(p, null());
	return Status::OK;
      }
    }
    if (n > Count || (!Text && n != Count)) return Status::Range;
    auto data = ZuTraits<Native>::data(from);
    if constexpr (Text || Octets) {
      if constexpr (Text) {
	for (uint64_t i = 0; i < n; ++i)
	  if (!data[i] || !valid(data[i])) return Status::Range;
      }
      if constexpr (Optional) if (n && isNull(data[0])) return Status::Range;
      if (n) memmove(p, data, n);
      if constexpr (Text) memset(p + n, 0, Count - n);
    } else {
      using T = NativeScalarT<ZuDecay<typename ZuTraits<Native>::Elem>>;
      for (unsigned i = 0; i < Count; ++i) {
	auto v = T(data[i]);
	if (!fits<Wire>(v)) return Status::Conversion;
	auto w = Wire(v);
	if (!validSlot(w)) return Status::Range;
	write<Wire, Order>(p + uint64_t(i)*sizeof(Wire), w);
      }
    }
    return Status::OK;
  }

  template <typename N, typename M = Convert>
  static auto hasLoad(int) ->
    decltype(ZuBool<ZuIsConvertible<decltype(M::load(Wire{}, ZuDeclVal<N &>())),
      bool>{}>{});
  template <typename> static ZuFalse hasLoad(long);
  template <typename N, typename M = Convert>
  static auto hasSave(int) ->
    decltype(ZuBool<ZuIsConvertible<decltype(M::save(ZuDeclVal<const N &>(),
      ZuDeclVal<Wire &>())), bool>{}>{});
  template <typename> static ZuFalse hasSave(long);
};

template <
  typename O, typename Facet, unsigned Order,
  template <typename, typename, unsigned> class FieldCode = Field>
struct Layout {
  using Fields = ZuActiveFields<O, Facet>;

  struct Positions {
    uint64_t	offset[Fields::N ? Fields::N : 1]{};
    uint64_t	extent = 0;
    bool	overlap = false;
    bool	duplicate = false;
  };

  static constexpr Positions Positions_ = [] {
    Positions result;
    unsigned i = 0;
    int32_t ids[Fields::N ? Fields::N : 1]{};
    ZuUnroll::all<Fields>([&result, &i, &ids]<typename F>() {
      using Code = FieldCode<F, Facet, Order>;
      constexpr int32_t id = getProp<typename F::Props, SBE::ID, -1>();
      if constexpr (id >= 0)
	for (unsigned j = 0; j < i; ++j) if (ids[j] == id) result.duplicate = true;
      ids[i] = id;
      auto &at = result.offset[i++];
      if constexpr (ZuFieldProp::HasValue<typename F::Props, SBE::Offset>{})
	at = getProp<typename F::Props, SBE::Offset, 0U>();
      else
	at = result.extent;
      if constexpr (Code::Width) {
	if (at < result.extent) result.overlap = true;
	result.extent = at + Code::Width;
      }
    });
    return result;
  }();
  static constexpr uint64_t BlockLength =
    getProp<ZfTypeProps<O>, SBE::BlockLength, Positions_.extent>();
  static_assert(!Positions_.overlap, "SBE fixed field overlap");
  static_assert(!Positions_.duplicate, "duplicate SBE field identity");
  static_assert(BlockLength >= Positions_.extent, "SBE declared block length is too short");

  template <typename F> static consteval uint64_t offset() {
    constexpr unsigned i = ZuFieldNames<ZuFieldIDs<Fields>>::template index<F::id(), true>;
    static_assert(i < Fields::N, "SBE field does not belong to the selected facet");
    return Positions_.offset[i];
  }

  template <typename F> using Effective = ZuType<
    ZuFieldNames<ZuFieldIDs<Fields>>::template index<F::id(), true>, Fields>;
};

struct HeaderSlot {
  uint64_t	offset = 0;
  unsigned	width = 0;
  unsigned	order = 0;
};

struct FrameSlots {
  HeaderSlot	length;
  HeaderSlot	encoding;
  uint64_t	encodingID = 0;
  uint64_t	prefix = 0;
  bool		exclusive = false;
};

ZfixFmtAPI Result inspectFrame(ZuBSpan, uint64_t headerLength, uint64_t cap,
  const HeaderSlot *, const FrameSlots &, FrameInfo &);
ZfixFmtAPI Result stampFrame(ZuSpan<uint8_t>, uint64_t length, const FrameSlots &);

ZfixFmtAPI Result readHeader(
  ZuBSpan, uint64_t length, const HeaderSlot *, HeaderValues &);
ZfixFmtAPI Result writeHeader(
  ZuSpan<uint8_t>, uint64_t length, const HeaderSlot *, const HeaderValues &);

template <typename Schema> struct HeaderLayout :
    Layout<typename Schema::Header, ZuFacet::SBE, Schema::Order> {
  using Base = Layout<typename Schema::Header, ZuFacet::SBE, Schema::Order>;

  struct Slots {
    HeaderSlot	field[HeaderMember::N]{};
    bool		valid = true;
  };
  static constexpr Slots Slots_ = [] {
    Slots slots;
    ZuUnroll::all<typename Base::Fields>([&slots]<typename F>() {
      using Code = Field<F, ZuFacet::SBE, Schema::Order>;
      if constexpr (ZuFieldProp::HasValue<typename F::Props, SBE::HeaderField>{}) {
	constexpr unsigned role = getProp<typename F::Props, SBE::HeaderField, 0U>();
	static_assert(role < HeaderMember::N, "unknown SBE header role");
	static_assert(ZuTraits<typename Code::Wire>::IsIntegral &&
	  !ZuTraits<typename Code::Wire>::IsSigned && !Code::Optional &&
	  !Code::Constant && !Code::Since && Code::Count == 1,
	  "SBE header role requires an unversioned required unsigned scalar");
	auto &slot = slots.field[role];
	if (slot.width) slots.valid = false;
	slot = {Base::template offset<F>(), unsigned(Code::Width), Code::Order};
      }
    });
    for (unsigned i = 0; i <= HeaderMember::Version; ++i)
      if (!slots.field[i].width) slots.valid = false;
    return slots;
  }();
  static_assert(Slots_.valid, "missing or duplicate SBE header role");

  static consteval bool fits(unsigned role, uint64_t value) {
    unsigned width = Slots_.field[role].width;
    return width == 8 || value < (uint64_t(1) << (width << 3));
  }
};

} // Detail

template <typename Schema>
Result readHeader(ZuBSpan input, HeaderValues &header) {
  using Layout = Detail::HeaderLayout<Schema>;
  return Detail::readHeader(input, Layout::BlockLength, Layout::Slots_.field, header);
}

} // ZfixSBE

#include <zof/ZfixSBELayout.hh>

namespace ZfixSBE {

template <typename Entry, typename Facet = typename Entry::Facet>
class View : public RecordView<
    Detail::Record<typename Entry::Object, Facet, Entry::Schema::Order>> {
  using Record = Detail::Record<typename Entry::Object, Facet, Entry::Schema::Order>;
  using Base = RecordView<Record>;

public:
  View() = default;
  View(ZuBSpan input, Detail::RecordPosition pos, HeaderValues header) :
      Base{input, pos}, m_header{header} { }

  const HeaderValues &header() const { return m_header; }

private:
  HeaderValues	m_header;
};

template <typename Entry, typename Facet = typename Entry::Facet>
struct Handler {
  using Object = Entry::Object;
  using Schema = Entry::Schema;
  using Layout = Detail::Record<Object, Facet, Schema::Order>;
  using Header = Detail::HeaderLayout<Schema>;
  using View = ZfixSBE::View<Entry, Facet>;
  using ConstructResult = Layout::ConstructResult;

  static constexpr uint64_t HeaderLength = Header::BlockLength;
  static constexpr uint64_t BlockLength = Layout::BlockLength;
  static constexpr uint64_t EncodedLength = HeaderLength + BlockLength;
  static_assert(Header::fits(HeaderMember::BlockLength, BlockLength) &&
    Header::fits(HeaderMember::TemplateID, Entry::TemplateID) &&
    Header::fits(HeaderMember::SchemaID, Entry::SchemaID) &&
    Header::fits(HeaderMember::Version, Schema::Version), "SBE header field narrowing");

  static Result verify(ZuBSpan input, Limits limits = {}) {
    View decoded;
    return verify_(input, decoded, limits);
  }

  static Result verifyBlock(ZuBSpan input, const HeaderValues &header, View &decoded,
    Limits limits = {})
  {
    if (header.schemaID != Entry::SchemaID)
      return {Status::WrongSchema, Header::Slots_.field[HeaderMember::SchemaID].offset, 0};
    if (header.templateID != Entry::TemplateID)
      return {Status::WrongTemplate, Header::Slots_.field[HeaderMember::TemplateID].offset, 0};
    if (input.length() < HeaderLength)
      return {Status::Truncated, input.length(), 0};
    auto pos = position(header);
    Detail::Scan scan{input, limits, HeaderLength};
    Detail::SkipField skip;
    if (Layout::walk(scan, pos, 0, skip)) decoded = View{input, pos, header};
    return scan.result();
  }

  // The caller has already checked the complete message.
  static View view(ZuBSpan input) {
    HeaderValues header;
    if (!readHeader<Schema>(input, header) ||
      header.blockLength > input.length() - HeaderLength) return {};
    return View{input, position(header), header};
  }

  template <template <typename> class Filter = ZfFieldFilter::Load>
  static Result load(ZuBSpan input, Object &object, Limits limits = {}) {
    View decoded;
    auto result = verify_(input, decoded, limits);
    if (!result) return result;
    return Layout::template assign<Filter>(decoded, object, result);
  }

  static Result update(ZuBSpan input, Object &object, Limits limits = {}) {
    return load<ZfFieldFilter::Upd>(input, object, limits);
  }

  template <typename ...Args>
  static ConstructResult construct(ZuBSpan input, Args &&...args) {
    return construct(input, Limits{}, ZuFwd<Args>(args)...);
  }

  template <typename ...Args>
  static ConstructResult construct(ZuBSpan input, Limits limits, Args &&...args) {
    View decoded;
    auto result = verify_(input, decoded, limits);
    if (!result) return result;
    return Layout::construct(decoded, ZuFwd<Args>(args)...);
  }

  // Fixed values retain their slot widths for every native value. The
  // measurement checks structural counts and lengths; save checks conversion.
  template <template <typename> class Filter = ZfFieldFilter::Save>
  static Result size(const Object &object) {
    Detail::Output out{{}, HeaderLength, {}, true};
    Layout::template put<Filter>(out, object, Schema::Version);
    return out.result();
  }

  template <template <typename> class Filter = ZfFieldFilter::Save>
  static Result save(ZuSpan<uint8_t> output, const Object &object) {
    if (output.length() < EncodedLength)
      return {Status::Capacity, output.length(), 0};
    memset(output.data(), 0, HeaderLength);
    auto counts = Layout::counts(Schema::Version);
    auto result = Detail::writeHeader(output, HeaderLength, Header::Slots_.field,
      HeaderValues{BlockLength, Entry::TemplateID, Entry::SchemaID, Schema::Version,
	Header::Slots_.field[HeaderMember::NumGroups].width ? counts.groups : 0,
	Header::Slots_.field[HeaderMember::NumVarData].width ? counts.data : 0});
    if (!result) return result;
    Detail::Output out{output, HeaderLength};
    Layout::template put<Filter>(out, object, Schema::Version);
    return out.result();
  }

private:
  static Detail::RecordPosition position(const HeaderValues &header) {
    return {HeaderLength, header.blockLength, header.version,
      {header.numGroups, header.numVarData,
	bool(Header::Slots_.field[HeaderMember::NumGroups].width),
	bool(Header::Slots_.field[HeaderMember::NumVarData].width)},
      Schema::Version};
  }

  static Result verify_(ZuBSpan input, View &decoded, Limits limits) {
    HeaderValues header;
    auto result = readHeader<Schema>(input, header);
    return result ? verifyBlock(input, header, decoded, limits) : result;
  }
};

template <typename Schema, typename Catalog, typename Fn>
Result dispatch(ZuBSpan input, Fn &&fn, Limits limits = {}) {
  using Header = Detail::HeaderLayout<Schema>;
  HeaderValues header;
  auto result = readHeader<Schema>(input, header);
  if (!result) return result;
  bool found = Catalog::dispatch(header.schemaID, header.templateID,
    [input, &header, &result, &fn, limits]<typename Entry>() {
      using EntrySchema = Entry::Schema;
      static_assert(ZuIsSame<typename EntrySchema::Header, typename Schema::Header>{} &&
	EntrySchema::Order == Schema::Order, "incompatible SBE catalog header");
      View<Entry> decoded;
      result = Handler<Entry>::verifyBlock(input, header, decoded, limits);
      if (result) fn.template operator()<Entry>(decoded);
    });
  if (found) return result;
  unsigned role = Catalog::containsSchema(header.schemaID) ?
    HeaderMember::TemplateID : HeaderMember::SchemaID;
  return {Status::UnknownIdentity, Header::Slots_.field[role].offset, 0};
}

template <typename Schema, typename Catalog>
Result verifyCatalog(ZuBSpan input, Limits limits = {}) {
  return dispatch<Schema, Catalog>(input, []<typename Entry>(View<Entry>) {}, limits);
}

template <typename Entry, typename Facet = typename Entry::Facet>
Result verify(ZuBSpan input, Limits limits = {}) {
  return Handler<Entry, Facet>::verify(input, limits);
}

template <typename Entry, typename Facet = typename Entry::Facet>
auto view(ZuBSpan input) { return Handler<Entry, Facet>::view(input); }

template <
  typename Entry, typename Facet = typename Entry::Facet,
  template <typename> class Filter = ZfFieldFilter::Load>
Result load(ZuBSpan input, typename Entry::Object &object, Limits limits = {}) {
  return Handler<Entry, Facet>::template load<Filter>(input, object, limits);
}

template <typename Entry, typename Facet = typename Entry::Facet>
Result update(ZuBSpan input, typename Entry::Object &object, Limits limits = {}) {
  return Handler<Entry, Facet>::update(input, object, limits);
}

template <
  typename Entry, typename Facet = typename Entry::Facet,
  typename ...Args>
auto construct(ZuBSpan input, Args &&...args) {
  return Handler<Entry, Facet>::construct(input, ZuFwd<Args>(args)...);
}

template <
  typename Entry, typename Facet = typename Entry::Facet,
  template <typename> class Filter = ZfFieldFilter::Save>
Result encodedSize(const typename Entry::Object &object) {
  return Handler<Entry, Facet>::template size<Filter>(object);
}

template <
  typename Entry, typename Facet = typename Entry::Facet,
  template <typename> class Filter = ZfFieldFilter::Save>
Result save(ZuSpan<uint8_t> output, const typename Entry::Object &object) {
  return Handler<Entry, Facet>::template save<Filter>(output, object);
}

// A stream envelope surrounds the standalone SBE header and body. The
// native Header supplies the stack-copy size; metadata supplies wire offsets.
template <typename Header, unsigned Order = ByteOrder::Little>
struct StreamFrame {
  using HeaderType = Header;
  using Layout = Detail::HeaderLayout<Schema<0, Order, Header>>;
  static constexpr uint64_t HeaderLength = Layout::BlockLength;
  static constexpr uint64_t PrefixLength = Detail::getProp<ZfTypeProps<Header>,
    ZuFieldProp::SBE::PrefixLength, 0U>();

private:
  struct Slots {
    Detail::FrameSlots	frame;
    bool		valid = true;
  };

  static constexpr Slots Slots_ = [] {
    using namespace ZuFieldProp;
    Slots slots;
    slots.frame.prefix = PrefixLength;
    ZuUnroll::all<typename Layout::Fields>([&slots]<typename F>() {
      using Props = F::Props;
      constexpr bool inc = ZuTypeIn<SBE::IncLength, Props>{};
      constexpr bool exc = ZuTypeIn<SBE::ExcLength, Props>{};
      constexpr bool id = HasValue<Props, SBE::EncodingID>{};
      if constexpr (inc || exc || id) {
	using Code = Detail::Field<F, ZuFacet::SBE, Order>;
	using Wire = Code::Wire;
	static_assert(!(inc && exc) && !(id && (inc || exc)) &&
	  !HasValue<Props, SBE::HeaderField>{}, "contradictory SBE stream header role");
	static_assert(ZuTraits<Wire>::IsIntegral && !ZuTraits<Wire>::IsSigned &&
	  Code::Count == 1 && !Code::Optional && !Code::Constant && !Code::Since,
	  "SBE frame fields require an unversioned required unsigned scalar");
	constexpr auto offset = Layout::template offset<F>();
	static_assert(offset + Code::Width <= PrefixLength,
	  "SBE frame field lies outside the prefix");
	Detail::HeaderSlot slot{offset, unsigned(Code::Width), Code::Order};
	if constexpr (inc || exc) {
	  if (slots.frame.length.width) slots.valid = false;
	  slots.frame.length = slot;
	  slots.frame.exclusive = exc;
	} else {
	  if (slots.frame.encoding.width) slots.valid = false;
	  constexpr uint64_t encoding = Detail::getProp<Props, SBE::EncodingID, 0U>();
	  static_assert(Detail::fits<Wire>(encoding), "SBE encoding identifier narrowing");
	  slots.frame.encoding = slot;
	  slots.frame.encodingID = encoding;
	}
      }
    });
    if ((!PrefixLength && slots.frame.length.width) || PrefixLength >= HeaderLength)
      slots.valid = false;
    for (auto role : Layout::Slots_.field)
      if (role.width && role.offset < PrefixLength) slots.valid = false;
    return slots;
  }();

  static Result adjusted_(Result result) {
    if (!result) result.offset += PrefixLength;
    return result;
  }

public:
  static constexpr bool HasLength = Slots_.frame.length.width != 0;
  static_assert(Slots_.valid, "invalid or duplicate SBE stream header metadata");
  static_assert(HeaderLength == sizeof(Header), "SBE stream header size differs from layout");

  template <typename Entry, typename Facet = typename Entry::Facet>
  static consteval bool compatible() {
    using Codec = Handler<Entry, Facet>;
    using Bare = typename Codec::Header;
    if (HeaderLength - PrefixLength != Bare::BlockLength) return false;
    if (!HasLength && Codec::Layout::HasTail) return false;
    for (unsigned i = 0; i < HeaderMember::N; ++i) {
      auto frame = Layout::Slots_.field[i];
      auto bare = Bare::Slots_.field[i];
      if (frame.width != bare.width || (bare.width &&
	  (frame.offset != PrefixLength + bare.offset || frame.order != bare.order)))
	return false;
    }
    return true;
  }

  template <typename Catalog>
  static consteval bool compatibleCatalog() {
    bool compatible = true;
    ZuUnroll::all<typename Catalog::Messages>([&compatible]<typename Entry>() {
      compatible &= StreamFrame::template compatible<Entry>();
    });
    return compatible;
  }

  static Result inspect(ZuBSpan bytes, uint64_t cap, FrameInfo &info) {
    if (bytes.length() < HeaderLength) {
      info = {};
      return {Status::Truncated, bytes.length(), 0};
    }
    Header hdr;
    memcpy(static_cast<void *>(&hdr), bytes.data(), sizeof(hdr));
    return inspectHeader(hdr, cap, info);
  }

  static Result inspectHeader(const Header &hdr, uint64_t cap, FrameInfo &info) {
    return Detail::inspectFrame(
      {reinterpret_cast<const uint8_t *>(&hdr), sizeof(hdr)}, HeaderLength, cap,
      Layout::Slots_.field, Slots_.frame, info);
  }

  static ZuBSpan bare(ZuBSpan frame) {
    if (frame.length() < HeaderLength) return {};
    return {frame.data() + PrefixLength, frame.length() - PrefixLength};
  }

  static Result stamp(ZuSpan<uint8_t> frame, uint64_t length) {
    if (length < HeaderLength) return {Status::FrameLength, length, 0};
    return Detail::stampFrame(frame, length, Slots_.frame);
  }

  // The frame info belongs to these bytes and comes from checked inspection.
  // A callback sees only a complete known body with no trailing bytes.
  template <typename Catalog, typename Fn>
  static Result dispatch(ZuBSpan frame, const FrameInfo &info, Fn &&fn, Limits limits = {}) {
    static_assert(compatibleCatalog<Catalog>(),
      "incompatible SBE stream header or variable tail");
    if (frame.length() < HeaderLength || frame.length() != info.length)
      return {Status::FrameLength, frame.length(), 0};
    auto input = bare(frame);
    Result result;
    bool found = Catalog::dispatch(info.header.schemaID, info.header.templateID,
      [input, &info, &fn, &result, limits]<typename Entry>() {
	View<Entry> decoded;
	result = Handler<Entry>::verifyBlock(input, info.header, decoded, limits);
	if (!result) {
	  result.offset += PrefixLength;
	} else if (result.extent != input.length()) {
	  result = {Status::FrameLength, result.extent + PrefixLength, 0};
	} else {
	  result.extent += PrefixLength;
	  fn.template operator()<Entry>(decoded);
	}
      });
    if (found) return result;
    unsigned role = Catalog::containsSchema(info.header.schemaID) ?
      HeaderMember::TemplateID : HeaderMember::SchemaID;
    return {Status::UnknownIdentity, Layout::Slots_.field[role].offset, 0};
  }

  template <
    typename Entry, typename Facet = typename Entry::Facet,
    template <typename> class Filter = ZfFieldFilter::Save>
  static Result size(const typename Entry::Object &object) {
    static_assert(compatible<Entry, Facet>(), "incompatible SBE stream header or variable tail");
    auto result = encodedSize<Entry, Facet, Filter>(object);
    if (!result) return adjusted_(result);
    if (result.extent > UINT64_MAX - PrefixLength) return {Status::Range, 0, 0};
    result.extent += PrefixLength;
    if constexpr (HasLength && Slots_.frame.length.width < 8) {
      auto n = result.extent - (Slots_.frame.exclusive ? PrefixLength : 0);
      if (n >= (uint64_t(1) << (Slots_.frame.length.width << 3)))
	return {Status::Range, Slots_.frame.length.offset, 0};
    }
    return result;
  }

  template <
    typename Entry, typename Facet = typename Entry::Facet,
    template <typename> class Filter = ZfFieldFilter::Save>
  static Result save(ZuSpan<uint8_t> output, const typename Entry::Object &object) {
    static_assert(compatible<Entry, Facet>(), "incompatible SBE stream header or variable tail");
    if (output.length() < HeaderLength) return {Status::Capacity, output.length(), 0};
    auto result = ZfixSBE::save<Entry, Facet, Filter>(
      {output.data() + PrefixLength, output.length() - PrefixLength}, object);
    if (!result) return adjusted_(result);
    return stamp(output, result.extent + PrefixLength);
  }
};
} // ZfixSBE

#endif /* ZfixSBE_HH */

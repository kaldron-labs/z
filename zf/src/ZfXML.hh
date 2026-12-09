//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Typed XML mapping over the borrowing XML scan tree.

#ifndef ZfXML_HH
#define ZfXML_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <zof/ZuMatcher.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZtBuiltin.hh>
#include <zof/ZfJSON.hh>
#include <zof/ZfStruct.hh>
#include <zof/ZfXMLCore.hh>

ZuStructFacet(XML);

namespace ZuFieldProp::XML {

template <ZuString Local, ZuString URI = "">
struct Tag {
  static constexpr ZfXML::Name name{Local.cspan(), URI.cspan()};
};
template <ZuString Local, ZuString URI = "">
struct Attr : Tag<Local, URI> { };
template <ZuString Local, ZuString URI = "">
struct In : Tag<Local, URI> { };
template <ZuString Local, ZuString URI = "">
struct KeyAttr : Tag<Local, URI> { };
template <ZuString Local, ZuString URI = "">
struct Nested : Tag<Local, URI> { };

template <ZuString URI> struct NS { };
template <unsigned N> struct Index { };
struct Text { };
struct List { };
struct CDATA { };

template <bool> struct Optional { };
using Opt = Optional<true>;

template <bool Numeric> struct BoolFmt { };
using Bool_true_false = BoolFmt<false>;
using Bool_0_1 = BoolFmt<true>;

template <uint8_t Fmt> struct BytesFmt { };
using Base64 = BytesFmt<ZfJSON::Base64>;
using Base64URL = BytesFmt<ZfJSON::Base64URL>;
using Base32 = BytesFmt<ZfJSON::Base32>;
using Hex = BytesFmt<ZfJSON::Hex>;
using Raw = BytesFmt<ZfJSON::Raw>;

template <typename Fmt> struct NumberFmt { using T = Fmt; };
template <typename Fmt = ZtFmt::Default>
using Number = NumberFmt<ZfJSON::NumberFmt<false, Fmt>>;

template <typename Fmt> struct TimeFmt { using T = Fmt; };
template <uint8_t Unit, int8_t NDP>
using ISO = TimeFmt<ZfJSON::TimeFmt<ZfJSON::ISO, Unit, NDP>>;
template <uint8_t Unit, int8_t NDP>
using FIX = TimeFmt<ZfJSON::TimeFmt<ZfJSON::FIX, Unit, NDP>>;
template <uint8_t Unit, int8_t NDP>
using CSV = TimeFmt<ZfJSON::TimeFmt<ZfJSON::CSV, Unit, NDP>>;
template <uint8_t Unit, int8_t NDP>
using Unix = TimeFmt<ZfJSON::TimeFmt<ZfJSON::Unix, Unit, NDP>>;

} // ZuFieldProp::XML

namespace ZfXML {

namespace Prop = ZuFieldProp::XML;

using ZfJSON::Sec;
using ZfJSON::MSec;
using ZfJSON::USec;
using ZfJSON::NSec;

namespace Kind {
  enum { Tag, Array, Map, String, JSON, Union };
}

template <ZuString Local, ZuString URI = "">
struct AsTag {
  static constexpr Name name = Prop::Tag<Local, URI>::name;
  static constexpr unsigned kind = Kind::Tag;
};

template <
  ZuString Local, ZuString URI = "",
  typename ItemTag_ = Prop::Tag<"">, typename ElemProps_ = ZfProps<>>
struct AsArray : AsTag<Local, URI> {
  static constexpr unsigned kind = Kind::Array;
  using ItemTag = ItemTag_;
  using ElemProps = ElemProps_;
};

template <
  ZuString Local, ZuString URI = "",
  typename EntryTag_ = Prop::Tag<"entry">,
  typename KeyAttr_ = Prop::Attr<"key">, typename ValProps_ = ZfProps<>>
struct AsMap : AsTag<Local, URI> {
  static constexpr unsigned kind = Kind::Map;
  using EntryTag = EntryTag_;
  using KeyAttr = KeyAttr_;
  using ValProps = ValProps_;
};

struct AsString {
  static constexpr Name name{};
  static constexpr unsigned kind = Kind::String;
};

struct AsJSON : AsString {
  static constexpr unsigned kind = Kind::JSON;
};

struct AsUnion : AsString {
  static constexpr unsigned kind = Kind::Union;
};

template <typename ...Ts>
struct Union : ZuUnion<void, Ts...> {
  using ZuUnion<void, Ts...>::ZuUnion;
  friend AsUnion ZfXML_Fmt(Union *);

  template <typename T>
  bool has() const { return this->type() == typename Union::template Index<T>{}; }

  template <typename T>
  decltype(auto) data(this auto &&self) {
    return ZuFwd<decltype(self)>(self).template p<T>();
  }
};

struct DefaultStringFmt {
  template <typename T>
  struct Handler {
    template <typename S>
    static void save(S &sink, const T &value) { sink << value; }
    static T load(ZuCSpan text) { return T{text}; }
  };
};

} // ZfXML

ZfXML::AsString ZfXML_Fmt(...);
ZfXML::DefaultStringFmt ZfXML_StringFmt(...);

namespace ZfXML {

template <typename T, bool = ZfJSON::IsObjPtr<T>{}>
struct ValueType_ { using T_ = T; };
template <typename T>
struct ValueType_<T, true> {
  using T_ = ZuDecay<decltype(*ZuDeclVal<const T &>())>;
};
template <typename T>
using ValueType = ValueType_<ZuDecay<T>>::T_;

template <typename T>
using As = decltype(ZfXML_Fmt(ZuDeclVal<ValueType<T> *>()));
template <typename T>
using StringHandler = decltype(
  ZfXML_StringFmt(ZuDeclVal<ValueType<T> *>()))::template Handler<ValueType<T>>;

template <
  typename Props, template <auto> class Prop_, auto Default,
  bool = ZuFieldProp::HasValue<Props, Prop_>{}>
struct GetValue_ { using T = ZuConstant<decltype(Default), Default>; };
template <typename Props, template <auto> class Prop_, auto Default>
struct GetValue_<Props, Prop_, Default, true> {
  using T = ZuFieldProp::GetValue<Props, Prop_>;
};
template <typename Props, template <auto> class Prop_, auto Default>
using GetValue = GetValue_<Props, Prop_, Default>::T;

template <
  typename Props, template <typename> class Prop_, typename Default,
  bool = ZuFieldProp::HasType<Props, Prop_>{}>
struct GetType_ { using T = Default; };
template <typename Props, template <typename> class Prop_, typename Default>
struct GetType_<Props, Prop_, Default, true> {
  using T = ZuFieldProp::GetType<Props, Prop_>;
};
template <typename Props, template <typename> class Prop_, typename Default>
using GetType = GetType_<Props, Prop_, Default>::T;

template <typename Props>
using BytesFmt = GetValue<Props, Prop::BytesFmt, uint8_t(ZfJSON::Base64)>;
template <typename Props>
using BoolFmt = GetValue<Props, Prop::BoolFmt, false>;
template <typename Props>
using TimeFmt = GetType<Props, Prop::TimeFmt, ZfJSON::TimeFmt<ZfJSON::ISO, 0, 3>>;
template <typename Props>
using NumberFmt = GetType<Props, Prop::NumberFmt, ZfJSON::NumberFmt<false>>;

template <template <ZuString, ZuString> class Selector>
struct MatchSelector {
  template <typename> struct Is : ZuFalse { };
  template <ZuString Local, ZuString URI>
  struct Is<Selector<Local, URI>> : ZuTrue { };
};

template <typename Props, template <ZuString, ZuString> class Selector>
constexpr Name selector() {
  using Matches = ZuTypeGrep<MatchSelector<Selector>::template Is, Props>;
  if constexpr (Matches::N) return ZuType<Matches::N - 1, Matches>::name;
  return {};
}

template <typename T, typename Props>
using ValueProps = ZuTypeConcat<ZfTypeProps<ValueType<T>>, Props>;

template <typename Field>
struct FieldInfo {
  using T = Field::T;
  using Props = ValueProps<T, typename Field::Props>;

  static constexpr Name rawTag = selector<Props, Prop::Tag>();
  static constexpr Name rawAttr = selector<Props, Prop::Attr>();
  static constexpr Name rawNested = selector<Props, Prop::Nested>();
  static constexpr Name rawWrapper = selector<Props, Prop::In>();
  static constexpr Name rawKey = selector<Props, Prop::KeyAttr>();

  static constexpr bool text = ZuTypeIn<Prop::Text, Props>{};
  static constexpr bool nested = rawNested.local.length() != 0;
  static constexpr bool optional = GetValue<Props, Prop::Optional, false>{};
  static constexpr bool list = ZuTypeIn<Prop::List, Props>{};
  static constexpr bool cdata = ZuTypeIn<Prop::CDATA, Props>{};
  static constexpr bool child = nested || rawTag.local.length() || (!rawAttr.local && !text);
  static constexpr int index = GetValue<Props, Prop::Index, -1>{};

  static constexpr Name qualified(Name name) {
    constexpr unsigned count =
      unsigned(child) + unsigned(rawAttr.local.length() != 0) +
      unsigned(rawWrapper.local.length() != 0) + unsigned(rawKey.local.length() != 0);
    if constexpr (count == 1 && ZuFieldProp::HasValue<Props, Prop::NS>{})
      if (name.local.length() && !name.uri)
	name.uri = ZuFieldProp::GetValue<Props, Prop::NS>{}().cspan();
    return name;
  }

  static constexpr Name attr = qualified(rawAttr);
  static constexpr Name wrapper = qualified(rawWrapper);
  static constexpr Name key = qualified(rawKey);
  static constexpr Name tag = qualified([] {
    if constexpr (nested) return rawNested;
    if constexpr (rawTag.local.length()) return rawTag;
    if constexpr (!child) return Name{};
    if constexpr (Field::Type::Code == ZfFieldTC::UDT && (As<T>::name.local.length() != 0))
      return As<T>::name;
    return Name{ZuStringT<Field::id()>{}().cspan(), {}};
  }());
};

template <typename T>
constexpr unsigned valueCode() {
  using namespace ZfFieldTC;
  if constexpr (ZuIsBoxed<T>{}) return valueCode<ZuDecay<decltype(ZuDeclVal<T>().val())>>();
  else if constexpr (ZuTraits<T>::IsCString) return CString;
  else if constexpr (ZuTraits<T>::IsString) return String;
  else if constexpr (ZuTraits<T>::IsSpan &&
      ZuIsSame<ZuStrip<typename ZuTraits<T>::Elem>, uint8_t>{}) return Bytes;
  else if constexpr (ZuTraits<T>::IsBool) return Bool;
  else if constexpr (ZuTraits<T>::IsFloatingPoint) return Float;
  else if constexpr (ZuTraits<T>::IsIntegral) {
    constexpr bool sign = ZuTraits<T>::IsSigned;
    if constexpr (sizeof(T) == 1) return sign ? Int8 : UInt8;
    if constexpr (sizeof(T) == 2) return sign ? Int16 : UInt16;
    if constexpr (sizeof(T) == 4) return sign ? Int32 : UInt32;
    if constexpr (sizeof(T) == 8) return sign ? Int64 : UInt64;
    return sign ? Int128 : UInt128;
  } else if constexpr (ZuIsSame<T, ZuFixed>{}) return Fixed;
  else if constexpr (ZuIsSame<T, ZuDecimal>{}) return Decimal;
  else if constexpr (ZuIsSame<T, ZuTime>{}) return Time;
  else if constexpr (ZuIsSame<T, ZuDateTime>{}) return DateTime;
  return UDT;
}

template <typename T>
inline constexpr unsigned ValueCode = valueCode<T>();

struct LoadError {
  enum { Location, CharacterData, Boolean, Binary, JSON, MapKey };
  unsigned code;
};

inline constexpr char NilURI[] = "http://www.w3.org/2001/XMLSchema-instance";

struct Location {
  const Node		*node = nullptr;
  const Attribute	*attr = nullptr;

  bool nil() const {
    if (!node || attr) return false;
    auto marker = node->attr({"nil", NilURI});
    if (!marker) return false;
    ZuCSpan value = marker->text();
    if (!value.data()) throw LoadError{LoadError::CharacterData};
    if (value != "true" && value != "1") return false;
    for (const auto &content : node->content)
      if (content.child || content.value.length()) throw LoadError{LoadError::Location};
    return true;
  }

  ZuSpan<char> text(bool terminate = false) const {
    auto value = attr ? attr->text(terminate) : node->text(terminate);
    if (!value.data()) throw LoadError{LoadError::CharacterData};
    return value;
  }
};

template <typename Props>
using ScalarProps = ZuTypeConcat<Props, ZfProps<
  ZuFieldProp::JSON::NumberFmt<NumberFmt<Props>>,
  ZuFieldProp::JSON::TimeFmt<TimeFmt<Props>>>>;

template <unsigned Fmt>
ZuBSpan decodeBytes(ZuSpan<char> text) {
  ZuSpan<uint8_t> bytes{text};
  if constexpr (Fmt == ZfJSON::Raw) return bytes;
  if (!bytes) return bytes;
  auto digits = bytes.length();
  if constexpr (Fmt == ZfJSON::Hex) {
    if (digits % 2) throw LoadError{LoadError::Binary};
  } else {
    while (digits && bytes[digits - 1] == '=') --digits;
    if (!digits) throw LoadError{LoadError::Binary};
    if constexpr (Fmt == ZfJSON::Base32) {
      auto remainder = digits % 8;
      if (remainder == 1 || remainder == 3 || remainder == 6)
	throw LoadError{LoadError::Binary};
      if (digits != bytes.length() && bytes.length() % 8)
	throw LoadError{LoadError::Binary};
    } else {
      if (digits % 4 == 1 || (digits != bytes.length() && bytes.length() % 4))
	throw LoadError{LoadError::Binary};
    }
  }
  uint64_t length = 0, expected = 0;
  if constexpr (Fmt == ZfJSON::Hex) {
    length = ZuHex::decode(bytes, bytes);
    expected = digits / 2;
  } else if constexpr (Fmt == ZfJSON::Base32) {
    length = ZuBase32::decode(bytes, bytes);
    expected = (digits / 8) * 5 + ((digits % 8) * 5) / 8;
  } else {
    if constexpr (Fmt == ZfJSON::Base64) length = ZuBase64::decode(bytes, bytes);
    else length = ZuBase64URL::decode(bytes, bytes);
    expected = (digits / 4) * 3 + ((digits % 4) * 3) / 4;
  }
  if (length != expected) throw LoadError{LoadError::Binary};
  return {bytes.data(), length};
}

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename T>
T loadScalar(ZuSpan<char> text) {
  using namespace ZfFieldTC;
  if constexpr (Code == CString) {
    return text.data();
  } else if constexpr (Code == String) {
    return T(text);
  } else if constexpr (Code == Bytes) {
    return T(decodeBytes<BytesFmt<Props>{}>(text));
  } else if constexpr (Code == Bool) {
    ZuCSpan value{text};
    if (value == "true" || value == "1") return true;
    if (value == "false" || value == "0") return false;
    throw LoadError{LoadError::Boolean};
  } else {
    ZfJSON::Node<ZfJSON::AnyNode::String> node{text};
    return ZfJSON::loadValue_<Facet, Filter, Code, ScalarProps<Props>, T>(&node);
  }
}

template <typename O, typename Facet> class ObjectReader;

template <template <typename> class Filter> struct FilterTag { };

template <template <typename> class Filter>
inline constexpr bool Updating =
  ZuIsSame<FilterTag<Filter>, FilterTag<ZfFieldFilter::Upd>>{};

template <typename Facet, typename T, template <typename> class Filter>
bool loadObject(const Node *, T &);

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename T>
T loadValue(Location location);

template <typename Facet, typename T>
auto jsonHandler(Location location) {
  auto &cache = location.attr ? location.attr->typed() : location.node->typed();
  if (!cache.jsonScanned) {
    cache.jsonScanned = true;
    auto text = location.text();
    auto result = ZfJSON::scan(text);
    auto consumed = result.template p<0>();
    if (consumed < 0) throw LoadError{LoadError::JSON};
    while (uint64_t(consumed) < text.length() && whitespace(text[consumed]))
      ++consumed;
    if (uint64_t(consumed) != text.length()) throw LoadError{LoadError::JSON};
    cache.json = ZuMv(result.template p<1>());
  }
  auto root = cache.json.ptr();
  if (!root || root->data<ZfJSON::NodeArray>().length() != 1)
    throw LoadError{LoadError::JSON};
  typename ZfJSON::As<T>::template Handler<T, Facet> reader{(*root)[0].ptr()};
  if (!reader.valid) throw LoadError{LoadError::JSON};
  return reader;
}

template <unsigned N>
consteval auto keyString(ZuCSpan name) {
  ZuString<N + 1> key{};
  for (unsigned i = 0; i < N; ++i) key[i] = name[i];
  return key;
}

template <typename T>
using NamedAlternative = ZuBool<[] {
  if constexpr (ZuIsSame<T, void>{}) return false;
  else return As<T>::name.local.length() != 0;
}()>;

template <typename T>
using AlternativeKey = ZuStringT<keyString<As<T>::name.local.length()>(
  As<T>::name.local)>;

template <typename O>
struct AlternativeNames {
  using Types = ZuTypeGrep<NamedAlternative, typename O::Types>;
  using Keys = ZuTypeUnique<ZuTypeMap<AlternativeKey, Types>>;
};

template <typename O>
unsigned alternative(Name name) {
  using Names = AlternativeNames<O>;
  using Keys = Names::Keys;
  using Types = O::Types;
  unsigned index = Types::N;
  if constexpr (Keys::N) {
    constexpr auto matcher = ZuMatcher<Names>();
    int local = matcher.exact(name.local);
    if (local >= 0)
      ZuSwitch::dispatch<Keys::N>(local, [name, &index](auto i) {
	using Key = ZuType<i(), Keys>;
	ZuUnroll::all<typename Names::Types>([name, &index]<typename T>() {
	  if constexpr (ZuIsSame<Key, AlternativeKey<T>>{})
	    if (As<T>::name.uri == name.uri) index = ZuTypeIndex<T, Types>{};
	});
      });
  }
  return index;
}

template <typename O, typename Facet>
O loadUnion(const Node *node) {
  using Types = typename O::Types;
  auto index = alternative<O>(node->name);
  if (index >= Types::N) {
    const Node *match = nullptr;
    for (const auto &content : node->content) {
      auto child = content.child.ptr();
      if (!child) continue;
      auto candidate = alternative<O>(child->name);
      if (candidate == Types::N) continue;
      if (match) throw LoadError{LoadError::Location};
      match = child;
      index = candidate;
    }
    if (!match) throw LoadError{LoadError::Location};
    node = match;
  }
  return ZuSwitch::dispatch<Types::N>(index, [node](auto i) -> O {
    using T = ZuType<i(), Types>;
    if constexpr (!ZuIsSame<T, void>{})
      return O{loadValue<Facet, ZfFieldFilter::Load, ZfFieldTC::UDT,
	ZfTypeProps<ValueType<T>>, T>({node})};
    else
      return O{};
  });
}

template <typename Facet, typename O, bool Update>
void loadArray(const Node *node, O &object) {
  using Format = As<O>;
  using T = ZuDecay<decltype(ZuDeclVal<const O &>()[0])>;
  using Props = ValueProps<T, typename Format::ElemProps>;
  constexpr unsigned code = ValueCode<T>;
  constexpr Name tag = Format::ItemTag::name.local.length() ?
    Format::ItemTag::name : As<T>::name;
  if constexpr (!Update) object.clear();
  uint64_t i = 0;
  for (const auto &content : node->content) {
    auto child = content.child.ptr();
    if (!child) continue;
    if constexpr (As<T>::kind == Kind::Union) {
      using Alternative = ValueType<T>;
      if (alternative<Alternative>(child->name) >= Alternative::Types::N) continue;
    } else {
      if (child->name != tag) continue;
    }
    if constexpr (Update) {
      if (i == ZuTraits<O>::length(object)) break;
      if constexpr (code == ZfFieldTC::UDT) {
	if (loadObject<Facet, T, ZfFieldFilter::Upd>(child, object[i])) {
	  ++i;
	  continue;
	}
      }
      object[i++] = loadValue<Facet, ZfFieldFilter::Load, code, Props, T>({child});
    } else {
      object.push(loadValue<Facet, ZfFieldFilter::Load, code, Props, T>({child}));
    }
  }
}

template <typename Facet, typename O, bool Update>
void loadMap(const Node *node, O &object) {
  using Format = As<O>;
  using Key = O::Key;
  using Val = O::Val;
  using Props = ValueProps<Val, typename Format::ValProps>;
  if constexpr (!Update) object.clean();
  for (const auto &content : node->content) {
    auto child = content.child.ptr();
    if (!child || child->name != Format::EntryTag::name) continue;
    auto attr = child->attr(Format::KeyAttr::name);
    if (!attr) throw LoadError{LoadError::MapKey};
    auto key = loadValue<Facet, ZfFieldFilter::Load, ValueCode<Key>,
      ZfTypeProps<ValueType<Key>>, Key>({child, attr});
    auto value = loadValue<Facet, ZfFieldFilter::Load, ValueCode<Val>, Props, Val>({child});
    if constexpr (Update) object.del(key);
    object.add(ZuMv(key), ZuMv(value));
  }
}

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename T>
T loadValue(Location location) {
  if (location.nil()) return ZuCmp<T>::null();
  if constexpr (Code == ZfFieldTC::UDT) {
    using O = ValueType<T>;
    if constexpr (ZfJSON::IsObjPtr<T>{} && As<T>::kind == Kind::Tag) {
      return T{ObjectReader<O, Facet>{location.node}.alloc()};
    } else {
      auto construct = [location]() -> O {
        if constexpr (As<T>::kind == Kind::Tag) {
	  return ObjectReader<O, Facet>{location.node}.ctor();
        } else if constexpr (As<T>::kind == Kind::Array) {
	  O object;
	  loadArray<Facet, O, false>(location.node, object);
	  return object;
        } else if constexpr (As<T>::kind == Kind::Map) {
	  O object;
	  loadMap<Facet, O, false>(location.node, object);
	  return object;
        } else if constexpr (As<T>::kind == Kind::Union) {
	  return loadUnion<O, Facet>(location.node);
        } else if constexpr (As<T>::kind == Kind::JSON) {
	  return jsonHandler<Facet, O>(location).ctor();
        } else {
	  return StringHandler<O>::load(location.text());
        }
      };
      if constexpr (ZfJSON::IsObjPtr<T>{}) return T{new O(construct())};
      else return construct();
    }
  } else if constexpr (Code == ZfFieldTC::Bytes &&
      BytesFmt<Props>{} != ZfJSON::Raw) {
    constexpr unsigned fmt = BytesFmt<Props>{};
    auto &cache = location.attr ? location.attr->typed() : location.node->typed();
    if (cache.binaryFmt < 0) {
      cache.binaryFmt = fmt;
      auto text = location.text();
      auto bytes = decodeBytes<fmt>(text);
      cache.binary = {text.data(), bytes.length()};
    }
    if (cache.binaryFmt != fmt || !cache.binary.data()) throw LoadError{LoadError::Binary};
    return T{ZuBSpan{cache.binary}};
  } else if constexpr (ZfFieldTC::IsVec<Code>{}) {
    using Elem = ZuDecay<decltype(ZuDeclVal<const T &>()[0])>;
    constexpr unsigned elemCode = ZfFieldTC::Elem<Code>{};
    auto text = location.text();
    T values;
    for (uint64_t i = 0, end = text.length(); i < end;) {
      while (i < end && whitespace(text[i])) ++i;
      if (i == end) break;
      auto start = i;
      while (i < end && !whitespace(text[i])) ++i;
      auto count = i - start;
      if constexpr (elemCode == ZfFieldTC::CString) {
	if (i == end) location.text(true);
	else text[i++] = 0;
      }
      values.push(loadScalar<Facet, Filter, elemCode, Props, Elem>(
	{text.data() + start, count}));
    }
    return values;
  } else {
    return loadScalar<Facet, Filter, Code, Props, T>(
      location.text(Code == ZfFieldTC::CString));
  }
}

template <typename Facet, typename T, template <typename> class Filter>
bool loadObject(const Node *node, T &object) {
  constexpr bool update = Updating<Filter>;
  if constexpr (ZfJSON::IsObjPtr<T>{}) {
    if (!object) return false;
    return loadObject<Facet, ValueType<T>, Filter>(node, *object);
  } else if constexpr (As<T>::kind == Kind::Tag) {
    ObjectReader<T, Facet> reader{node};
    reader.template assign<Filter>(object);
  } else if constexpr (As<T>::kind == Kind::Array) {
    loadArray<Facet, T, update>(node, object);
  } else if constexpr (As<T>::kind == Kind::Map) {
    loadMap<Facet, T, update>(node, object);
  } else if constexpr (As<T>::kind == Kind::Union) {
    object = loadUnion<T, Facet>(node);
  } else {
    return false;
  }
  return true;
}


namespace Role {
  enum { Wrapper, Child, Attr };
}

template <typename Field, unsigned R>
constexpr Name fieldName() {
  using Info = FieldInfo<Field>;
  if constexpr (R == Role::Wrapper) return Info::wrapper;
  if constexpr (R == Role::Child) return Info::tag;
  if constexpr (R == Role::Attr)
    if constexpr (!Info::child) return Info::attr;
  return {};
}

template <typename O, typename Facet>
class ObjectReader {
  using Fields = ZuActiveFields<O, Facet>;
  template <typename Field>
  using CtorIndex = ZuFieldProp::GetCtor<typename Field::Props>;
  using CtorFields = ZuTypeSort<CtorIndex, ZuTypeGrep<ZfFieldFilter::Ctor, Fields>>;
  using InitFields = ZuTypeGrep<ZfFieldFilter::Init, Fields>;

  struct Slot {
    Location	location;
    unsigned	seen = 0;
  };
  template <typename Field>
  static constexpr bool Repeated = ZfFieldTC::IsVec<Field::Type::Code>{} &&
    FieldInfo<Field>::child && !FieldInfo<Field>::list &&
    !FieldInfo<Field>::attr.local.length() && FieldInfo<Field>::index < 0 &&
    !FieldInfo<Field>::key.local.length();

  struct RepeatedSlot : Slot {
    ZtBuiltin<ZtArray<Location>, 2> locations;
  };
  template <typename Field>
  using FieldSlot = ZuIf<Repeated<Field>, RepeatedSlot, Slot>;

  ZuTypeApply<ZuTuple, ZuTypeMap<FieldSlot, Fields>> m_lookup;
  bool m_valid;

  template <unsigned R>
  struct Names {
    template <typename Field>
    using Key = ZuStringT<keyString<fieldName<Field, R>().local.length()>(
      fieldName<Field, R>().local)>;
    template <typename Field>
    using Named = ZuBool<(fieldName<Field, R>().local.length() != 0)>;
    using Keys = ZuTypeUnique<ZuTypeMap<Key, ZuTypeGrep<Named, Fields>>>;
  };

  template <unsigned R, typename Fn>
  static void dispatch(Name name, Fn &&fn) {
    constexpr auto matcher = ZuMatcher<Names<R>>();
    using Keys = Names<R>::Keys;
    if constexpr (Keys::N) {
      int index = matcher.exact(name.local);
      if (index >= 0)
	ZuSwitch::dispatch<Keys::N>(index, [name, &fn](auto i) {
	  using Key = ZuType<i(), Keys>;
	  ZuUnroll::all<Fields>([name, &fn]<typename Field>() {
	    if constexpr (ZuIsSame<Key, typename Names<R>::template Key<Field>>{})
	      if (fieldName<Field, R>().uri == name.uri)
		fn.template operator()<Field>();
	  });
	});
    }
  }

  template <typename Field>
  auto &slot(this auto &self) {
    return self.m_lookup.template p<ZuTypeIndex<Field, Fields>{}>();
  }

  template <typename Field>
  void select(Location location) {
    auto &entry = slot<Field>();
    if constexpr (Repeated<Field>) {
      if (!entry.location.node) entry.location = location;
      entry.locations.push(location);
    } else {
      if (entry.location.node) m_valid = false;
      else entry.location = location;
    }
  }

  void index(const Node *node, Name wrapper) {
    ZuUnroll::all<Fields>([this, node, wrapper]<typename Field>() {
      using Info = FieldInfo<Field>;
      if constexpr (!Info::child && !Info::attr.local)
	if (Info::wrapper == wrapper) this->template select<Field>({node});
    });
    for (const auto &attr : node->attrs)
      dispatch<Role::Attr>(attr.name, [this, node, wrapper, &attr]<typename Field>() {
	if (FieldInfo<Field>::wrapper == wrapper)
	  this->template select<Field>({node, &attr});
      });

    for (const auto &content : node->content) {
      auto child = content.child.ptr();
      if (!child) continue;
      dispatch<Role::Child>(child->name, [this, child, wrapper]<typename Field>() {
	using Info = FieldInfo<Field>;
	if (Info::wrapper != wrapper) return;
	if constexpr (Info::key.local.length()) {
	  auto key = child->attr(Info::key);
	  if (!key || key->text() != ZuStringT<Field::id()>{}().cspan()) return;
	}
	if constexpr (Info::index >= 0)
	  if (this->template slot<Field>().seen++ != unsigned(Info::index)) return;
	if constexpr (Info::attr.local.length()) {
	  auto attr = child->attr(Info::attr);
	  if (attr) this->template select<Field>({child, attr});
	} else {
	  this->template select<Field>({child});
	}
      });
      if (!wrapper.local) {
	bool matched = false;
	dispatch<Role::Wrapper>(child->name, [&matched]<typename>() { matched = true; });
	if (matched) index(child, child->name);
      }
    }
  }

public:
  explicit ObjectReader(const Node *node) : m_valid{bool(node)} {
    if (node) index(node, {});
  }

  bool valid() const { return m_valid; }

  template <typename Field>
  Location location() const { return slot<Field>().location; }

  template <template <typename> class Filter, typename Field>
  Field::T read() const {
    using Info = FieldInfo<Field>;
    using T = Field::T;
    constexpr unsigned code = Field::Type::Code;
    auto loc = location<Field>();
    if (!loc.node) {
      if constexpr (ZfFieldTC::IsVec<code>{}) return T{};
      else return T{Field::deflt()};
    }
    if constexpr (Repeated<Field>) {
      constexpr unsigned elemCode = ZfFieldTC::Elem<code>{};
      using Elem = ZuDecay<decltype(ZuDeclVal<const T &>()[0])>;
      T values;
      for (auto item : slot<Field>().locations)
	values.push(loadValue<Facet, Filter, elemCode, typename Info::Props, Elem>(item));
      return values;
    } else if constexpr (Info::nested) {
      auto inner = loc.node->inner;
      if (loc.nil()) return ZuCmp<T>::null();
      if constexpr (code == ZfFieldTC::Bytes) return T{ZuBSpan{inner}};
      else if constexpr (code == ZfFieldTC::CString) {
	inner.data()[inner.length()] = 0;
	return inner.data();
      } else return T{inner};
    } else {
      return loadValue<Facet, Filter, code, typename Info::Props, T>(loc);
    }
  }

  template <
    template <typename> class Filter, typename Selected, bool Init = false>
  void set(O &object) const {
    if (!m_valid) throw LoadError{LoadError::Location};
    ZuUnroll::all<Selected>([this, &object]<typename Field>() {
      using Props = Field::Props;
      auto loc = this->template location<Field>();
      constexpr bool updating = Updating<Filter>;
      constexpr bool reset = ZuTypeIn<ZuFieldProp::Reset, Props>{};
      constexpr bool deflt = ZuFieldProp::HasDeflt<Props>{};
      if (!loc.node && !(reset || (!updating && deflt))) return;
      if constexpr (!Init && Field::Type::Code == ZfFieldTC::UDT) {
	using T = Field::T;
	using Ref = decltype(Field::get(object));
	if constexpr (ZuIsSame<Ref, T &>{}) {
	  if (loc.node && !loc.nil()) {
	    if constexpr (As<T>::kind == Kind::JSON) {
	      auto &member = Field::get(object);
	      auto assignJSON = [loc](ValueType<T> &value) {
		auto handler = jsonHandler<Facet, ValueType<T>>(loc);
		if constexpr (updating) handler.update(value);
		else handler.load(value);
	      };
	      if constexpr (ZfJSON::IsObjPtr<T>{}) {
		if (member) {
		  assignJSON(*member);
		  return;
		}
	      } else {
		assignJSON(member);
		return;
	      }
	    } else if (loadObject<Facet, T, Filter>(loc.node, Field::get(object))) {
	      return;
	    }
	  }
	}
      }
      Field::set(object, this->template read<Filter, Field>());
    });
  }

  template <template <typename> class Filter>
  void assign(O &object) const {
    set<Filter, ZuTypeGrep<Filter, Fields>>(object);
  }

  template <typename ...Field, typename ...Args>
  O construct(ZuTypeList<Field...>, Args &&...args) const {
    return O(ZuFwd<Args>(args)..., read<ZfFieldFilter::Load, Field>()...);
  }

  template <typename ...Field, typename ...Args>
  O *constructAt(void *storage, ZuTypeList<Field...>, Args &&...args) const {
    if (storage)
      return new (storage) O(ZuFwd<Args>(args)...,
	read<ZfFieldFilter::Load, Field>()...);
    return new O(ZuFwd<Args>(args)..., read<ZfFieldFilter::Load, Field>()...);
  }

  template <typename ...Args>
  O ctor(Args &&...args) const {
    if (!m_valid) throw LoadError{LoadError::Location};
    if constexpr (!InitFields::N) {
      return construct(CtorFields{}, ZuFwd<Args>(args)...);
    } else {
      O object = construct(CtorFields{}, ZuFwd<Args>(args)...);
      set<ZfFieldFilter::Load, InitFields, true>(object);
      return object;
    }
  }

  template <typename ...Args>
  O *alloc(Args &&...args) const {
    if (!m_valid) throw LoadError{LoadError::Location};
    ZuPtr<O> object{constructAt(nullptr, CtorFields{}, ZuFwd<Args>(args)...)};
    set<ZfFieldFilter::Load, InitFields, true>(*object);
    return ZuMv(object).release();
  }

  template <typename ...Args>
  void new_(void *storage, Args &&...args) const {
    if (!m_valid) throw LoadError{LoadError::Location};
    auto object = constructAt(storage, CtorFields{}, ZuFwd<Args>(args)...);
    try {
      set<ZfFieldFilter::Load, InitFields, true>(*object);
    } catch (...) {
      object->~O();
      throw;
    }
  }
};

template <typename O, typename Facet, bool = As<O>::kind == Kind::Tag>
class DocumentReader {
public:
  const Node	*node;
  bool		valid;

  explicit DocumentReader(const Node *node_) :
    node{node_}, valid{matches(node_)} { }

  static bool matches(const Node *node) {
    if (!node) return false;
    if constexpr (As<O>::kind == Kind::Union)
      return alternative<O>(node->name) < O::Types::N;
    else
      return As<O>::name.local.length() && node->name == As<O>::name;
  }

  explicit operator bool() const { return valid; }

  bool load(O &object) const {
    if (!valid) return false;
    try {
      return loadObject<Facet, O, ZfFieldFilter::Load>(node, object);
    } catch (LoadError) {
      return false;
    }
  }

  bool update(O &object) const {
    if (!valid) return false;
    try {
      return loadObject<Facet, O, ZfFieldFilter::Upd>(node, object);
    } catch (LoadError) {
      return false;
    }
  }

  template <typename ...Args>
  O ctor(Args &&...args) const {
    if (!valid) throw LoadError{LoadError::Location};
    O object(ZuFwd<Args>(args)...);
    loadObject<Facet, O, ZfFieldFilter::Load>(node, object);
    return object;
  }

  template <typename ...Args>
  O *alloc(Args &&...args) const {
    return new O(ctor(ZuFwd<Args>(args)...));
  }

  template <typename ...Args>
  void new_(void *storage, Args &&...args) const {
    new (storage) O(ctor(ZuFwd<Args>(args)...));
  }
};

template <typename O, typename Facet>
class DocumentReader<O, Facet, true> : public ObjectReader<O, Facet> {
  using Base = ObjectReader<O, Facet>;
public:
  bool valid;

  explicit DocumentReader(const Node *node) :
    Base{node && node->name == As<O>::name ? node : nullptr},
    valid{Base::valid()} { }

  explicit operator bool() const { return valid; }

  bool load(O &object) const {
    try {
      this->template assign<ZfFieldFilter::Load>(object);
      return true;
    } catch (LoadError) {
      return false;
    }
  }

  bool update(O &object) const {
    try {
      this->template assign<ZfFieldFilter::Upd>(object);
      return true;
    } catch (LoadError) {
      return false;
    }
  }
};

template <typename O, typename Facet = ZuFacet::XML>
auto handler(const Node *root) {
  return DocumentReader<O, Facet>{root};
}

} // ZfXML

#include <zof/ZfXMLWriter.hh>

#endif /* ZfXML_HH */

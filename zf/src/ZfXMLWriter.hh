//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// typed ZfXML writer traversal, included by ZfXML.hh

#ifndef ZfXMLWriter_HH
#define ZfXMLWriter_HH

#include <zof/ZmFn.hh>
#include <zof/ZtBuiltin.hh>
#include <zof/ZtString.hh>

namespace ZfXML {

struct Prefix {
  ZuCSpan	uri;
  ZuCSpan	prefix;
};

struct WriterOptions {
  ZuSpan<const Prefix>	prefixes;
  unsigned		indent = 0;
  bool			declaration = false;
  bool			emptyElement = true;
};

namespace Write_ {

class Element;

class ZfAPI Writer {
public:
  Writer(const Emit &emit, const WriterOptions &options) :
    m_emit{emit}, m_options{options} { }

  void begin() const;

  void put(ZuCSpan s) const { if (s.length()) m_emit(s); }
  void put(ZuCSpan s, int mode) const;

  void line(unsigned depth) const;

  bool emptyElement() const { return m_options.emptyElement; }

  struct Binding {
    ZuCSpan	uri;
    ZuCSpan	prefix;
    unsigned	generated;
  };

  Binding prefix(Name, bool attr);
  void qualify(const Binding &);
  void name(const Binding &, ZuCSpan local) const;

  auto depth() const { return m_depth; }
  void push() { ++m_depth; }
  void pop() { --m_depth; }
  auto bindings() const { return m_bindings.length(); }
  void bindings(uint64_t n) { m_bindings.length(n); }

private:
  bool availablePrefix(const Prefix &) const;

  static bool hasPrefix(const Binding &binding) {
    return binding.generated || binding.prefix.length();
  }

  void putPrefix(const Binding &) const;

  using Bindings = ZtBuiltin<
    ZtArray<Binding, ZtArrayHeapID<"ZfXML.WriteBindings">>, 8>;

  const Emit		&m_emit;
  const WriterOptions	&m_options;
  Bindings		m_bindings;
  unsigned		m_depth = 0;
  unsigned		m_nextPrefix = 0;
};

class ZfAPI Element {
public:
  Element(Writer &, Element *parent, Name, bool mixed);
  ~Element();

  Element(const Element &) = delete;
  Element &operator =(const Element &) = delete;

  void declare(Name name) {
    if (name.uri.length()) m_writer.qualify(m_writer.prefix(name, true));
  }

  template <typename L>
  void attr(Name name, bool declarations, L &&emit) {
    if (declarations) {
      declare(name);
      return;
    }
    m_writer.put(" ");
    m_writer.name(m_writer.prefix(name, true), name.local);
    m_writer.put("=\"");
    ZuFwd<L>(emit)([this](ZuCSpan s) { m_writer.put(s, Escape::Attr); });
    m_writer.put("\"");
  }

  void literalAttr(Name name, bool declarations, ZuCSpan value) {
    attr(name, declarations, [value](auto put) { put(value); });
  }

  void text(ZuCSpan, int mode);
  void raw(ZuCSpan);

private:
  void content();
  void child();

  Writer		&m_writer;
  Name			m_name;
  Writer::Binding	m_binding;
  uint64_t		m_bindings;
  bool			m_mixed;
  bool			m_content = false;
  bool			m_children = false;
};

constexpr Name nilName() {
  return {"nil", NilURI};
}

using FormatBuf = ZtString<
  ZtStringBuiltin<128, ZtStringHeapID<"ZfXML.WriteValue">>>;

namespace Presence { enum { Omit, Null, Value }; }

template <unsigned Code, typename Props, bool Optional, typename T>
int presence(const T &v) {
  if constexpr (Code == ZfFieldTC::CString || Code == ZfFieldTC::String) {
    if constexpr (Optional) {
      ZuCSpan s{v};
      // A span can distinguish an absent value from a zero-length present view.
      if constexpr (
	  ZuIsSame<T, ZuCSpan>{} || ZuIsSame<T, ZuSpan<char>>{} ||
	  Code == ZfFieldTC::CString) {
	if (!s.data()) return Presence::Omit;
      } else {
	if (!s.length()) return Presence::Omit;
      }
    }
  } else if constexpr (Code == ZfFieldTC::Bytes) {
    if constexpr (Optional)
      if (!ZuBSpan(v).length()) return Presence::Omit;
  } else if constexpr (
      Code >= ZfFieldTC::Int8 && Code <= ZfFieldTC::UInt128) {
    if constexpr (Optional || !ZuIsBoxed<T>{}) {
      bool null;
      if constexpr (ZuFieldProp::HasEnum<Props>{}) null = v < 0;
      else null = ZuNull(v);
      if (null) return Optional ? Presence::Omit : Presence::Null;
    }
  } else if constexpr (
      Code == ZfFieldTC::Float || Code == ZfFieldTC::Fixed ||
      Code == ZfFieldTC::Decimal || Code == ZfFieldTC::Time ||
      Code == ZfFieldTC::DateTime) {
    if (ZuNull(v)) return Optional ? Presence::Omit : Presence::Null;
  } else if constexpr (Code == ZfFieldTC::UDT) {
    if constexpr (Optional) {
      if (ZuNull(v)) return Presence::Omit;
    } else if constexpr (ZfJSON::IsObjPtr<T>{}) {
      if (!v) return Presence::Null;
    }
    if constexpr (As<T>::kind == Kind::Union) {
      if constexpr (ZfJSON::IsObjPtr<T>{}) {
	if (!v->type()) return Optional ? Presence::Omit : Presence::Null;
      } else {
	if (!v.type()) return Optional ? Presence::Omit : Presence::Null;
      }
    }
  }
  return Presence::Value;
}

template <typename T>
decltype(auto) object(const T &v) {
  if constexpr (ZfJSON::IsObjPtr<T>{}) return *v;
  else return (v);
}

template <typename Encoder, typename Put>
void encodeBytes(ZuBSpan bytes, Put &put) {
  auto n = Encoder::enclen(bytes.length());
  auto buf = ZtScratch(ZtBArray<>, n);
  buf.length(n);
  buf.length(Encoder::encode(buf, bytes));
  put(ZuCSpan(buf));
}

template <typename Fmt, typename S, typename T>
void time(S &s, const T &value) {
  if constexpr (Fmt::Fmt == ZfJSON::Unix) {
    ZuTime v;
    if constexpr (ZuIsSame<T, ZuDateTime>{}) v = value.as_time();
    else v = ZuTime(value);
    constexpr unsigned scale =
      Fmt::Unit == ZfJSON::Sec ? 1 :
      Fmt::Unit == ZfJSON::MSec ? 1000 :
      Fmt::Unit == ZfJSON::USec ? 1000000 : 1000000000;
    constexpr unsigned den = 1000000000/scale;
    constexpr unsigned ndp = Fmt::Unit == ZfJSON::Sec ? 9 :
      Fmt::Unit == ZfJSON::MSec ? 6 : Fmt::Unit == ZfJSON::USec ? 3 : 0;
    int128_t ticks = int128_t(v.sec()) * 1000000000 + v.nsec();
    if constexpr (Fmt::NDP && ndp) {
      if (ticks < 0) { s << '-'; ticks = -ticks; }
      s << ZuBoxed(ticks/den) << '.' <<
	ZuBoxed(uint64_t(ticks % den)).template fmt<ZuFmt::Frac<ndp, Fmt::NDP>>();
    } else {
      if (ticks < 0) ticks -= den - 1;
      s << ZuBoxed(ticks/den);
    }
  } else {
    ZuDateTime dt{value};
    if constexpr (Fmt::Fmt == ZfJSON::CSV)
      s << dt.fmt(ZmTLS<ZuDateTimeFmt::CSV>());
    else if constexpr (Fmt::Fmt == ZfJSON::FIX)
      s << dt.fmt(ZmTLS<ZuDateTimeFmt::FIX<Fmt::NDP>>());
    else
      s << dt.fmt(ZmTLS<ZuDateTimeFmt::ISO>());
  }
}

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename T, typename Put>
void lexical(const T &v, Put &&put) {
  if constexpr (Code == ZfFieldTC::String || Code == ZfFieldTC::CString) {
    put(ZuCSpan(v));
  } else if constexpr (Code == ZfFieldTC::Bytes) {
    constexpr unsigned Fmt = BytesFmt<Props>{};
    ZuBSpan bytes{v};
    if constexpr (Fmt == ZfJSON::Base64) encodeBytes<ZuBase64>(bytes, put);
    else if constexpr (Fmt == ZfJSON::Base64URL) encodeBytes<ZuBase64URL>(bytes, put);
    else if constexpr (Fmt == ZfJSON::Base32) encodeBytes<ZuBase32>(bytes, put);
    else if constexpr (Fmt == ZfJSON::Hex) encodeBytes<ZuHex>(bytes, put);
    else put(ZuCSpan(bytes));
  } else if constexpr (Code == ZfFieldTC::Bool) {
    if constexpr (BoolFmt<Props>{}) put(v ? "1" : "0");
    else put(v ? "true" : "false");
  } else {
    FormatBuf s;
    if constexpr (Code >= ZfFieldTC::Int8 && Code <= ZfFieldTC::UInt128) {
      using Fmt = typename NumberFmt<Props>::Fmt;
      if constexpr (ZuIsBoxed<T>{})
	s << ZfFieldPrintInt<Props, Fmt, T>(v);
      else {
	using B = ZuBox<ZfFieldTC::Type<Code>>;
	s << ZfFieldPrintInt<Props, Fmt, B>(B{v});
      }
    } else if constexpr (Code == ZfFieldTC::Float) {
      using Fmt = typename NumberFmt<Props>::Fmt;
      double f = v;
      if (f < 0) { s << '-'; f = -f; }
      if (f == ZuCmp<double>::inf()) s << "Infinity";
      else {
	int e = 0;
	if (f && (f < 1.0e-9 || f >= 1.0e18)) {
	  e = int(floor(log10(f)));
	  f *= pow(10, -e);
	  if (f >= 10.0) { f /= 10.0; ++e; }
	}
	s << ZuBoxed(f).template fmt<Fmt>();
	if (e) { s << 'e'; if (e > 0) s << '+'; s << e; }
      }
    } else if constexpr (Code == ZfFieldTC::Fixed) {
      s << ZuFixed(v).template fmt<typename NumberFmt<Props>::Fmt>();
    } else if constexpr (Code == ZfFieldTC::Decimal) {
      s << ZuDecimal(v).template fmt<typename NumberFmt<Props>::Fmt>();
    } else if constexpr (Code == ZfFieldTC::Time || Code == ZfFieldTC::DateTime) {
      time<TimeFmt<Props>>(s, v);
    } else if constexpr (Code == ZfFieldTC::UDT) {
      using O = ZuDecay<decltype(object(v))>;
      if constexpr (As<O>::kind == Kind::String)
	StringHandler<O>::save(s, object(v));
      else if constexpr (As<O>::kind == Kind::JSON)
	ZfJSON::As<O>::template Handler<O, Facet>::template save<Filter>(s, object(v));
      else
	ZuAssert(As<O>::kind == Kind::String || As<O>::kind == Kind::JSON);
    }
    put(ZuCSpan(s));
  }
}

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename V, typename Put>
void list(const V &v, Put &&put) {
  using T = ZuDecay<V>;
  constexpr unsigned Elem = ZfFieldTC::Elem<Code>{};
  for (unsigned i = 0, n = ZuTraits<T>::length(v); i < n; ++i) {
    if (i) put(" ");
    lexical<Facet, Filter, Elem, Props>(v[i], [&put](ZuCSpan s) {
      ZmAssert_(s.length());
      for (char c: s) ZmAssert_(!whitespace(c));
      put(s);
    });
  }
}

struct NoAttr {
  void operator ()(Element &, bool) const { }
};

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename T, typename Extra = NoAttr>
void element(
  Writer &, Element *, Name, const T &, int state = Presence::Value,
  const Extra & = {});

template <typename Facet, template <typename> class Filter, typename V>
void unionValue(Writer &writer, Element *parent, const V &v) {
  v.dispatch([&writer, parent](auto, const auto &item) {
    using T = ZuDecay<decltype(item)>;
    using Props = ZfTypeProps<ValueType<T>>;
    constexpr auto name = As<T>::name;
    ZuAssert(name.local.length());
    auto state = presence<ZfFieldTC::UDT, Props, false>(item);
    element<Facet, Filter, ZfFieldTC::UDT, Props>(
      writer, parent, name, item, state);
  });
}

template <typename Facet, template <typename> class Filter, typename O>
void arrayContent(Writer &writer, Element &scope, const O &o) {
  using Fmt = As<O>;
  using T = ZuDecay<decltype(o[0])>;
  constexpr unsigned Code = ValueCode<T>;
  using Props = ValueProps<T, typename Fmt::ElemProps>;
  for (unsigned i = 0, n = ZuTraits<O>::length(o); i < n; ++i) {
    auto &&item = o[i];
    if constexpr (Code == ZfFieldTC::UDT && As<T>::kind == Kind::Union) {
      if constexpr (ZfJSON::IsObjPtr<T>{}) {
	if (item) unionValue<Facet, Filter>(writer, &scope, *item);
      } else {
	unionValue<Facet, Filter>(writer, &scope, item);
      }
    } else {
      constexpr Name name = [] {
	if constexpr (Fmt::ItemTag::name.local.length()) return Fmt::ItemTag::name;
	else return As<T>::name;
      }();
      ZuAssert(name.local.length());
      auto state = presence<Code, Props, false>(item);
      element<Facet, Filter, Code, Props>(writer, &scope, name, item, state);
    }
  }
}

template <typename Facet, template <typename> class Filter, typename O>
void mapContent(Writer &writer, Element &scope, const O &o) {
  using Fmt = As<O>;
  using T = typename O::Val;
  constexpr unsigned Code = ValueCode<T>;
  using Props = ValueProps<T, typename Fmt::ValProps>;
  auto iterator = o.citer();
  while (auto entry = iterator()) {
    const auto &v = entry->val();
    auto key = [entry](Element &elem, bool declarations) {
      elem.attr(Fmt::KeyAttr::name, declarations, [entry](auto put) {
	using K = ZuDecay<decltype(entry->key())>;
	lexical<Facet, Filter, ValueCode<K>, ValueProps<K, ZfProps<>>>(entry->key(), put);
      });
    };
    auto state = presence<Code, Props, false>(v);
    element<Facet, Filter, Code, Props>(
      writer, &scope, Fmt::EntryTag::name, v, state, key);
  }
}

template <typename Field>
constexpr bool directChildren() {
  using Info = FieldInfo<Field>;
  if constexpr (Field::Type::Code == ZfFieldTC::UDT && !Info::list) {
    constexpr auto kind = As<typename Info::T>::kind;
    return kind == Kind::Array || kind == Kind::Map || kind == Kind::Union;
  }
  return false;
}

template <
  typename Facet, template <typename> class Filter,
  typename Field, typename T, typename Put>
void fieldLexical(const T &v, Put &&put) {
  using Info = FieldInfo<Field>;
  constexpr unsigned Code = Field::Type::Code;
  using Props = typename Info::Props;
  if constexpr (Info::list)
    list<Facet, Filter, Code, Props>(v, ZuFwd<Put>(put));
  else if constexpr (!ZfFieldTC::IsVec<Code>{})
    lexical<Facet, Filter, Code, Props>(v, ZuFwd<Put>(put));
}

template <
  typename Facet, template <typename> class Filter,
  typename Field, typename V>
void fieldContent(Writer &writer, Element &scope, const V &v) {
  using Info = FieldInfo<Field>;
  if constexpr (Info::nested) {
    if constexpr (Field::Type::Code == ZfFieldTC::Bytes) scope.raw(ZuCSpan(ZuBSpan(v)));
    else scope.raw(ZuCSpan(v));
  } else if constexpr (directChildren<Field>()) {
    constexpr auto kind = As<V>::kind;
    const auto &o = object(v);
    if constexpr (kind == Kind::Array) arrayContent<Facet, Filter>(writer, scope, o);
    else if constexpr (kind == Kind::Map) mapContent<Facet, Filter>(writer, scope, o);
    else unionValue<Facet, Filter>(writer, &scope, o);
  } else if constexpr (Info::list && Info::cdata) {
    FormatBuf tokens;
    fieldLexical<Facet, Filter, Field>(v, [&tokens](ZuCSpan s) { tokens << s; });
    scope.text(tokens, Escape::CDATA);
  } else {
    fieldLexical<Facet, Filter, Field>(v, [&scope](ZuCSpan s) {
      scope.text(s, Info::cdata ? Escape::CDATA : Escape::Text);
    });
  }
}

template <
  typename Facet, template <typename> class Filter,
  typename Field, typename O>
void fieldElement(Writer &writer, Element &parent, const O &o, int state) {
  using Info = FieldInfo<Field>;
  using Props = typename Info::Props;
  constexpr unsigned Code = Field::Type::Code;
  auto &&v = Field::get(o);

  auto key = [](Element &elem, bool declarations) {
    if constexpr (Info::key.local.length())
      elem.literalAttr(Info::key, declarations, ZuStringT<Field::id()>{}().cspan());
  };

  if constexpr (Info::attr.local.length()) {
    Element elem{writer, &parent, Info::tag, false};
    for (bool declarations: {true, false}) {
      key(elem, declarations);
      elem.attr(Info::attr, declarations, [&v](auto put) {
	fieldLexical<Facet, Filter, Field>(v, put);
      });
    }
  } else if constexpr (Info::nested || Info::list) {
    Element elem{writer, &parent, Info::tag, true};
    for (bool declarations: {true, false}) {
      key(elem, declarations);
      if (state == Presence::Null) elem.literalAttr(nilName(), declarations, "true");
    }
    if (state == Presence::Value) fieldContent<Facet, Filter, Field>(writer, elem, v);
  } else if constexpr (ZfFieldTC::IsVec<Code>{}) {
    using V = ZuDecay<decltype(v)>;
    constexpr unsigned Elem = ZfFieldTC::Elem<Code>{};
    for (unsigned i = 0, n = ZuTraits<V>::length(v); i < n; ++i)
      element<Facet, Filter, Elem, Props>(
	writer, &parent, Info::tag, v[i], presence<Elem, Props, false>(v[i]), key);
  } else {
    element<Facet, Filter, Code, Props>(writer, &parent, Info::tag, v, state, key);
  }
}

template <
  typename Facet, template <typename> class Filter,
  typename O, typename Fields = ZuTypeGrep<Filter, ZuFields<O, Facet>>>
class Object {
public:
  Object(Writer &writer, const O &o) : m_writer{writer}, m_o{o} {
    ZuUnroll::all<Fields>([this]<typename Field>() {
      using Info = FieldInfo<Field>;
      constexpr unsigned Code = Field::Type::Code;
      int state = presence<Code, typename Info::Props, Info::optional>(Field::get(m_o));
      if constexpr (Info::attr.local.length())
	if (state == Presence::Null) state = Presence::Omit;
      m_state[ZuTypeIndex<Field, Fields>{}] = state;
    });
  }

  template <typename Extra>
  void save(Element *parent, Name name, const Extra &extra) {
    Element elem{m_writer, parent, name, mixed<Root>()};
    for (bool declarations: {true, false}) {
      extra(elem, declarations);
      attributes<Root>(elem, declarations);
    }
    body<Root>(elem);
  }

private:
  enum { Root = Fields::N };

  template <typename Field>
  static consteval unsigned group() {
    constexpr auto name = FieldInfo<Field>::wrapper;
    if constexpr (!name.local.length()) return Root;
    unsigned first = Root;
    ZuUnroll::all<Fields>([&first]<typename Other>() {
      if constexpr (FieldInfo<Other>::wrapper == FieldInfo<Field>::wrapper)
	if (first == Root) first = ZuTypeIndex<Other, Fields>{};
    });
    return first;
  }

  template <unsigned Scope>
  bool mixed() const {
    bool found = false;
    ZuUnroll::all<Fields>([this, &found]<typename Field>() {
      using Info = FieldInfo<Field>;
      if constexpr (group<Field>() == Scope &&
	  !Info::child && !Info::attr.local.length() && !directChildren<Field>())
	if (m_state[ZuTypeIndex<Field, Fields>{}] == Presence::Value) found = true;
    });
    return found;
  }

  template <unsigned Scope>
  void attributes(Element &scope, bool declarations) const {
    ZuUnroll::all<Fields>([this, &scope, declarations]<typename Field>() {
      using Info = FieldInfo<Field>;
      if constexpr (group<Field>() == Scope && !Info::child) {
	auto state = m_state[ZuTypeIndex<Field, Fields>{}];
	if (state == Presence::Omit) return;
	if constexpr (Info::attr.local.length()) {
	  scope.attr(Info::attr, declarations, [this](auto put) {
	    fieldLexical<Facet, Filter, Field>(Field::get(m_o), put);
	  });
	} else if (state == Presence::Null) {
	  scope.literalAttr(nilName(), declarations, "true");
	}
      }
    });
  }

  template <unsigned Scope>
  void body(Element &scope) const {
    bool written[Fields::N ? Fields::N : 1]{};
    ZuUnroll::all<Fields>([this, &scope, &written]<typename Field>() {
      using Info = FieldInfo<Field>;
      constexpr unsigned I = ZuTypeIndex<Field, Fields>{};
      constexpr unsigned Group = group<Field>();
      auto state = m_state[I];
      if (state == Presence::Omit) return;
      if constexpr (Group != Scope) {
	if constexpr (Scope == Root) {
	  if (written[Group]) return;
	  // Write each wrapper at the first retained field in its group.
	  Element child{m_writer, &scope, Info::wrapper, mixed<Group>()};
	  for (bool declarations: {true, false}) attributes<Group>(child, declarations);
	  body<Group>(child);
	  written[Group] = true;
	}
      } else if constexpr (Info::child) {
	if constexpr (Info::index < 0)
	  fieldElement<Facet, Filter, Field>(m_writer, scope, m_o, state);
	else
	  indexed<Field>(scope, written);
      } else if constexpr (!Info::attr.local.length()) {
	if (state == Presence::Value)
	  fieldContent<Facet, Filter, Field>(m_writer, scope, Field::get(m_o));
      }
    });
  }

  template <typename Field>
  void indexed(Element &scope, bool *written) const {
    using Info = FieldInfo<Field>;
    unsigned selected = Fields::N;
    int index = 0;
    ZuUnroll::all<Fields>(
      [this, written, &selected, &index]<typename Other>() {
	using OtherInfo = FieldInfo<Other>;
	if constexpr (OtherInfo::index >= 0 && OtherInfo::tag == Info::tag &&
	    group<Other>() == group<Field>()) {
	  constexpr unsigned I = ZuTypeIndex<Other, Fields>{};
	  if (written[I] || m_state[I] == Presence::Omit ||
	      (selected != Fields::N && index <= OtherInfo::index)) return;
	  selected = I;
	  index = OtherInfo::index;
	}
      });
    if (selected == Fields::N) return;
    ZuSwitch::dispatch<Fields::N>(selected, [this, &scope](auto i) {
      using Other = ZuType<i, Fields>;
      if constexpr (FieldInfo<Other>::index >= 0)
	fieldElement<Facet, Filter, Other>(m_writer, scope, m_o, m_state[i]);
    });
    written[selected] = true;
  }

  Writer	&m_writer;
  const O	&m_o;
  int		m_state[Fields::N ? Fields::N : 1];
};

template <
  typename Facet, template <typename> class Filter,
  unsigned Code, typename Props, typename T, typename Extra>
void element(
  Writer &writer, Element *parent, Name name, const T &v, int state,
  const Extra &extra)
{
  if (state == Presence::Null) {
    Element elem{writer, parent, name, false};
    for (bool declarations: {true, false}) {
      extra(elem, declarations);
      elem.literalAttr(nilName(), declarations, "true");
    }
    return;
  }
  if constexpr (Code == ZfFieldTC::UDT && As<T>::kind == Kind::Tag) {
    using O = ValueType<T>;
    Object<Facet, Filter, O>{writer, object(v)}.save(parent, name, extra);
  } else {
    constexpr auto kind = As<T>::kind;
    constexpr bool structured = Code == ZfFieldTC::UDT &&
      (kind == Kind::Array || kind == Kind::Map || kind == Kind::Union);
    Element elem{writer, parent, name, !structured};
    for (bool declarations: {true, false}) extra(elem, declarations);
    if constexpr (Code == ZfFieldTC::UDT && kind == Kind::Array)
      arrayContent<Facet, Filter>(writer, elem, object(v));
    else if constexpr (Code == ZfFieldTC::UDT && kind == Kind::Map)
      mapContent<Facet, Filter>(writer, elem, object(v));
    else if constexpr (Code == ZfFieldTC::UDT && kind == Kind::Union)
      unionValue<Facet, Filter>(writer, &elem, object(v));
    else {
      lexical<Facet, Filter, Code, Props>(v, [&elem](ZuCSpan s) {
	constexpr bool cdata = ZuTypeIn<Prop::CDATA, Props>{};
	elem.text(s, cdata ? Escape::CDATA : Escape::Text);
      });
    }
  }
}

} // Write_

template <
  typename Facet = ZuFacet::XML, template <typename> class Filter = ZfFieldFilter::Save,
  typename S, typename O>
S &save(S &sink, const O &o, const WriterOptions &options = {}) {
  const Emit emit{&sink, [](S *sink, ZuCSpan s) { *sink << s; }};
  Write_::Writer writer{emit, options};
  writer.begin();
  using T = ZuDecay<O>;
  using Fmt = As<T>;
  if constexpr (Fmt::kind == Kind::Union) {
    Write_::unionValue<Facet, Filter>(writer, nullptr, Write_::object(o));
  } else {
    ZuAssert(Fmt::name.local.length());
    using Props = ZfTypeProps<ValueType<T>>;
    auto state = Write_::presence<ZfFieldTC::UDT, Props, false>(o);
    Write_::element<Facet, Filter, ZfFieldTC::UDT, Props>(
      writer, nullptr, Fmt::name, o, state);
  }
  return sink;
}

template <typename Facet = ZuFacet::XML, typename S, typename O>
S &saveUpd(S &sink, const O &o, const WriterOptions &options = {}) {
  return save<Facet, ZfFieldFilter::Upd>(sink, o, options);
}

template <typename Facet = ZuFacet::XML, typename S, typename O>
S &saveDel(S &sink, const O &o, const WriterOptions &options = {}) {
  return save<Facet, ZfFieldFilter::Del>(sink, o, options);
}

} // ZfXML

#endif /* ZfXMLWriter_HH */

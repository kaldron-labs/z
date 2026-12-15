//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZmRBTree.hh>
#include <zof/ZfXML.hh>

#include "ZfMapTest.hh"

using namespace ZuTestUtil;

template <typename T> using TestArray = ZtArray<T, ZtArrayHeapID<"ZfXMLTest.Array">>;

ZuDerive(XMLString, (ZtString<ZtStringHeapID<"ZfXML.Test">>));
ZuDerive(XMLBytes, (ZtArray<uint8_t, ZtArrayHeapID<"ZfXML.Test">>));
ZuStructFacet(XMLCustom);

struct Children {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Children *);
};
ZfStruct(, (Children, XML),
  (bar,	(Mutable),	String),
  (baz,	(Mutable),	UInt32));

struct Attributes {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Attributes *);
};
ZfStruct(, (Attributes, XML),
  (bar,	(Mutable, XML::Attr<"bar">),	String),
  (baz,	(Mutable, XML::Attr<"baz">),	UInt32));

struct AttrText {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(AttrText *);
};
ZfStruct(, (AttrText, XML),
  (bar,	(Mutable, XML::Attr<"bar">),	String),
  (baz,	(Mutable, XML::Text),		UInt32));

struct ChildAttrs {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(ChildAttrs *);
};
ZfStruct(, (ChildAttrs, XML),
  (bar,	(Mutable, XML::Tag<"bar">, XML::Attr<"id">),	String),
  (baz,	(Mutable, XML::Tag<"baz">, XML::Attr<"value">),	UInt32));

struct AttrChild {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(AttrChild *);
};
ZfStruct(, (AttrChild, XML),
  (bar,	(Mutable, XML::Attr<"bar">),	String),
  (baz,	(Mutable),			UInt32));

struct TextChild {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(TextChild *);
};
ZfStruct(, (TextChild, XML),
  (bar,	(Mutable, XML::Text),	String),
  (baz,	(Mutable),		UInt32));

struct Keyed {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Keyed *);
};
ZfStruct(, (Keyed, XML),
  (baz,	(Mutable, XML::Tag<"field">, XML::KeyAttr<"name">),	UInt32),
  (bar,	(Mutable, XML::Tag<"field">, XML::KeyAttr<"name">),	String));

struct Indexed {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Indexed *);
};
ZfStruct(, (Indexed, XML),
  (bar,	(Mutable, XML::Tag<"value">, XML::Index<0>),	String),
  (baz,	(Mutable, XML::Tag<"value">, XML::Index<1>),	UInt32));

struct Wrapped {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Wrapped *);
};
ZfStruct(, (Wrapped, XML),
  (bar,	(Mutable, XML::In<"details">),	String),
  (baz,	(Mutable, XML::In<"details">),	UInt32));

struct Qualified {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Qualified *);
};
ZfStruct(, (Qualified, XML),
  (bar,	(Mutable, XML::Attr<"bar">),			String),
  (baz,	(Mutable, (XML::Attr<"bar", "urn:quote">)),	UInt32));

struct NSShorthand {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(NSShorthand *);
};
ZfStruct(, (NSShorthand, XML),
  (bar,	(Mutable, XML::Attr<"bar">),				String),
  (baz,	(Mutable, XML::Attr<"bar">, XML::NS<"urn:quote">),	UInt32));

struct Shared {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Shared *);
};
ZfStruct(, (Shared, XML),
  (bar,	(Mutable, XML::In<"entry">, XML::Attr<"id">),	String),
  (baz,	(Mutable, XML::In<"entry">, XML::Text),		UInt32));

struct QualifiedChild {
  XMLString	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(QualifiedChild *);
};
ZfStruct(, (QualifiedChild, XML),
  (bar,	(Mutable, (XML::Tag<"bar", "urn:elem">), (XML::Attr<"id", "urn:attr">)),	String),
  (baz,	(Mutable),									UInt32));

static ZuSpan<char> writable(XMLString &input)
{
  return {input.ensure(input.length() + 1), input.length()};
}

template <typename O, typename Facet = ZuFacet::XML>
static bool load(XMLString &input, O &value)
{
  auto parsed = ZfXML::scan(writable(input));
  if (parsed.p<0>() != input.length() || !parsed.p<1>()) return false;
  auto h = ZfXML::handler<O, Facet>(parsed.p<1>().ptr());
  return h && h.load(value);
}

template <typename O>
static XMLString render(const O &value, ZfXML::WriterOptions options = {})
{
  XMLString output;
  ZfXML::save(output, value, options);
  return output;
}

template <typename O>
static void pair(ZuCSpan wire, ZuCSpan expected, ZfXML::WriterOptions options = {})
{
  ZuTestScope(pair);
  XMLString input{wire};
  O value;
  ZuCheck(load(input, value), return);
  ZuCheck(value.bar == "hello");
  ZuCheck(value.baz == 42);
  ZuCheck(render(value, options) == expected);
}

static void fieldLocations()
{
  ZuTestScope(fieldLocations);
  ZuTestCall((pair<Children>), "<foo><baz>42</baz><bar>hello</bar></foo>",
    "<foo><bar>hello</bar><baz>42</baz></foo>");
  ZuTestCall((pair<Attributes>), "<foo baz='42' bar='hello'></foo>",
    "<foo bar=\"hello\" baz=\"42\"/>");
  ZfXML::WriterOptions longTags;
  longTags.emptyElement = false;
  ZuTestCall((pair<Attributes>), "<foo bar='hello' baz='42'/>",
    "<foo bar=\"hello\" baz=\"42\"></foo>", longTags);
  ZuTestCall((pair<AttrText>), "<foo bar='hello'>42</foo>", "<foo bar=\"hello\">42</foo>");
  ZuTestCall((pair<ChildAttrs>), "<foo><baz value='42'/><bar id='hello'/></foo>",
    "<foo><bar id=\"hello\"/><baz value=\"42\"/></foo>");
  ZuTestCall((pair<AttrChild>), "<foo bar='hello'><baz>42</baz></foo>",
    "<foo bar=\"hello\"><baz>42</baz></foo>");

  XMLString escaped{"<foo><bar>A&amp;B</bar><baz>42</baz></foo>"};
  Children child;
  ZuCheck(load(escaped, child), return);
  ZuCheck(child.bar == "A&B");
  ZuCheck(render(child) == "<foo><bar>A&amp;B</bar><baz>42</baz></foo>");

  XMLString truncated{"<foo><bar>a</bar>"};
  auto bad = ZfXML::scan(writable(truncated));
  ZuCheck(bad.p<0>() < 0 && !bad.p<1>());
}

static void selection()
{
  ZuTestScope(selection);
  ZuTestCall((pair<TextChild>), "<foo>he<baz>42</baz>llo</foo>", "<foo>hello<baz>42</baz></foo>");
  ZuTestCall((pair<Keyed>),
    "<foo><field name='bar'>hello</field><field name='baz'>42</field></foo>",
    "<foo><field name=\"baz\">42</field><field name=\"bar\">hello</field></foo>");
  ZuTestCall((pair<Keyed>),
    "<foo><field name='baz'>42</field><field name='bar'>hello</field></foo>",
    "<foo><field name=\"baz\">42</field><field name=\"bar\">hello</field></foo>");
  ZuTestCall((pair<Indexed>), "<foo><value>hello</value><other/><value>42</value></foo>",
    "<foo><value>hello</value><value>42</value></foo>");
  XMLString swapped{"<foo><value>42</value><value>17</value></foo>"};
  Indexed indexed;
  ZuCheck(load(swapped, indexed), return);
  ZuCheck(indexed.bar == "42" && indexed.baz == 17);
  ZuTestCall((pair<Wrapped>), "<foo><details><baz>42</baz><bar>hello</bar></details></foo>",
    "<foo><details><bar>hello</bar><baz>42</baz></details></foo>");
  ZuTestCall((pair<Shared>), "<foo><entry id='hello'>42</entry></foo>",
    "<foo><entry id=\"hello\">42</entry></foo>");
}

static void qualified()
{
  ZuTestScope(qualified);
  constexpr char input[] = "<foo bar='hello' p:bar='42' xmlns:p='urn:quote'/>";
  constexpr char expected[] = "<foo xmlns:q=\"urn:quote\" bar=\"hello\" q:bar=\"42\"/>";
  const ZfXML::Prefix prefs[] = {{"urn:quote", "q"}};
  ZfXML::WriterOptions options;
  options.prefixes = prefs;
  ZuTestCall((pair<Qualified>), input, expected, options);
  ZuTestCall((pair<NSShorthand>), input, expected, options);

  XMLString wire{
    "<foo><other xmlns='urn:other'><baz>3</baz></other>"
    "<e:bar a:id='hello' xmlns:e='urn:elem' xmlns:a='urn:attr'/><baz>42</baz></foo>"};
  QualifiedChild obj;
  ZuCheck(load(wire, obj), return);
  ZuCheck(obj.bar == "hello" && obj.baz == 42);

  wire = "<foo><bar xmlns='urn:elem' a:id='hello' xmlns:a='urn:wrong'/><baz>42</baz></foo>";
  obj.bar = "unchanged";
  ZuCheck(load(wire, obj), return);
  ZuCheck(obj.bar == "unchanged" && obj.baz == 42);

  wire = "<foo xmlns:e='urn:elem' xmlns:a='urn:attr'>"
    "<other xmlns:e='urn:wrong'><e:bar a:id='ignore'/></other>"
    "<e:bar a:id='hello'/><baz>42</baz></foo>";
  ZuCheck(load(wire, obj), return);
  ZuCheck(obj.bar == "hello" && obj.baz == 42);

  wire = "<foo><other xmlns:e='urn:wrong'/><e:bar a:id='hello'/>"
    "<baz>42</baz></foo>";
  ZuCheck(!load(wire, obj));
}

struct Currency {
  ZuCSpan	value;

  Currency() = default;
  Currency(ZuCSpan value_) : value{value_} { }

  friend ZfXML::AsString ZfXML_Fmt(Currency *);

  template <typename S>
  friend S &operator <<(S &s, const Currency &v) {
    return s << v.value;
  }
};
struct CcyDoc {
  Currency	value;

  friend ZfXML::AsTag<"ccy"> ZfXML_Fmt(CcyDoc *);
};
ZfStruct(, (CcyDoc, XML), (value, (Mutable, XML::Text), UDT));

struct Party : public ZmObject {
  unsigned	id = 0;

  using Props = ZfProps<
    ZuFieldProp::XML::Opt, ZuFieldProp::Name<"ignored">,
    ZuFieldProp::XML::Index<2>, ZuFieldProp::XML::KeyAttr<"ignored">>;
  friend Props ZfStruct_Props(Party *);
  friend ZfXML::AsTag<"party", "urn:party"> ZfXML_Fmt(Party *);
};
ZfStruct(, (Party, XML),
  (id, (Mutable, XML::Attr<"id">), UInt32));

struct Order {
  ZmRef<Party>	buyer;
  ZmRef<Party>	seller;
  ZmRef<Party>	contact;

  friend ZfXML::AsTag<"order"> ZfXML_Fmt(Order *);
};
ZfStruct(, (Order, XML),
  (buyer,	(Mutable, XML::Tag<"buyer">),				UDT),
  (seller,	(Mutable, XML::Tag<"seller">, XML::Optional<false>),	UDT),
  (contact,	(Mutable),						UDT));

struct PartialWrapper {
  ZuCSpan	bar;
  unsigned	baz = 0;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(PartialWrapper *);
};
ZfStruct(, (PartialWrapper, XML),
  (bar,	(Mutable, XML::In<"details">, XML::Opt),		String),
  (baz,	(XML::In<"details">),					UInt32));

static void userTypes()
{
  ZuTestScope(userTypes);
  XMLString ccy{"<ccy>USD</ccy>"};
  CcyDoc scalar;
  ZuCheck(load(ccy, scalar), return);
  ZuCheck(scalar.value.value == "USD");
  ZuCheck(render(scalar) == "<ccy>USD</ccy>");

  XMLString input{
    "<order><seller id='8'/><p:party xmlns:p='urn:party' id='9'/><buyer id='7'/></order>"};
  Order order;
  ZuCheck(load(input, order), return);
  ZuCheck(order.buyer && order.seller && order.contact, return);
  ZuCheck(order.buyer->id == 7 && order.seller->id == 8 && order.contact->id == 9);

  const ZfXML::Prefix prefs[] = {
    {"urn:party", "p"}, {"http://www.w3.org/2001/XMLSchema-instance", "xsi"}};
  ZfXML::WriterOptions options;
  options.prefixes = prefs;
  ZuCheck(render(*order.contact, options) == "<p:party xmlns:p=\"urn:party\" id=\"9\"/>");
  ZuCheck(render(order, options) ==
    "<order><buyer id=\"7\"/><seller id=\"8\"/>"
      "<p:party xmlns:p=\"urn:party\" id=\"9\"/></order>");
  ZuCheck(render(Order{}, options) ==
    "<order><seller xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" xsi:nil=\"true\"/>"
      "</order>");

  XMLString updated;
  ZfXML::saveUpd(updated, PartialWrapper{{}, 42});
  ZuCheck(updated == "<foo/>");
}

struct Presence {
  ZuCSpan	bar;
  unsigned	number = 9;
  unsigned	reset = 9;
  unsigned	idValue = 0;

  Presence() = default;
  Presence(ZuCSpan bar_, unsigned id_) : bar{bar_}, idValue{id_} { }

  unsigned id() const { return idValue; }

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(Presence *);
};
ZfStruct(, (Presence, XML, JSON),
  ((id, RdFn),	(Ctor<1>, Keys<0>, XML::Attr<"id">),	UInt32),
  (bar,		(Ctor<0>, Mutable),			String),
  (number,	(Mutable),				UInt32),
  (reset,	(Mutable, Reset, Deflt<3>),		UInt32));

static void presence()
{
  ZuTestScopeRT(presence);
  struct Example {
    ZuCSpan	xml;
    ZuCSpan	json;
    const char	*updatedBar;
  };
  const Example cases[] = {
    {"<foo id='7'/>", "{\"id\":7}", "prior"},
    {"<foo id='7' xmlns:n='http://www.w3.org/2001/XMLSchema-instance'>"
      "<bar n:nil='1'/><number n:nil='true'/></foo>",
      "{\"id\":7,\"bar\":null,\"number\":null}", nullptr},
    {"<foo id='7'><bar></bar></foo>", "{\"id\":7,\"bar\":\"\"}", ""},
    {"<foo id='7'><bar> </bar></foo>", "{\"id\":7,\"bar\":\" \"}", " "},
    {"<foo id='7'><bar nil='true'>value</bar></foo>",
      "{\"id\":7,\"bar\":\"value\"}", "value"}
  };
  for (const auto &example : cases) {
    XMLString xml{example.xml}, json{example.json};
    auto xp = ZfXML::scan(writable(xml));
    auto jp = ZfJSON::scan(writable(json));
    ZuCheckRT(xp.p<0>() == xml.length() && xp.p<1>(), return);
    ZuCheckRT(jp.p<0>() == json.length() && jp.p<1>(), return);
    auto x = ZfXML::handler<Presence>(xp.p<1>().ptr());
    auto j = ZfJSON::handler<Presence>((*jp.p<1>())[0]);
    ZuCheckRT(x && j.valid, return);
    auto xc = x.ctor(), jc = j.ctor();
    ZuCheckRT(xc.id() == jc.id() && xc.id() == 7 && xc.bar == jc.bar);
    ZuCheckRT(bool(xc.bar.data()) == bool(jc.bar.data()));
    Presence xl{"prior", 8}, jl{"prior", 8};
    ZuCheckRT(x.load(xl), return);
    j.load(jl);
    ZuCheckRT(xl.id() == jl.id() && xl.id() == 8);
    ZuCheckRT(xl.bar == jl.bar && xl.number == jl.number && xl.reset == jl.reset);
    Presence xu{"prior", 8}, ju{"prior", 8};
    ZuCheckRT(x.update(xu), return);
    j.update(ju);
    ZuCheckRT(xu.bar == ju.bar && xu.number == ju.number);
    ZuCheckRT(xu.bar == ZuCSpan{example.updatedBar});
    ZuCheckRT(bool(xu.bar.data()) == bool(example.updatedBar));
    ZuCheckRT(xu.reset == 3 && xu.reset == ju.reset);
  }

  XMLString output;
  ZfXML::saveDel(output, Presence{"test", 42});
  ZuCheckRT(output == "<foo id=\"42\"/>");
}

struct MaybeText {
  ZuCSpan	bar;

  friend ZfXML::AsTag<"foo"> ZfXML_Fmt(MaybeText *);
};
ZfStruct(, (MaybeText, XML), (bar, (Mutable, XML::Opt), String));

static void emptyText()
{
  ZuTestScope(emptyText);
  XMLString input{"<foo/>"};
  MaybeText value;
  ZuCheck(load(input, value), return);
  ZuCheck(!value.bar.data());
  ZuCheck(render(value) == "<foo/>");
  input = "<foo><bar/></foo>";
  ZuCheck(load(input, value), return);
  ZuCheck(value.bar.data() && !value.bar.length());
  ZuCheck(render(value) == "<foo><bar/></foo>");
  input = "<foo><bar> </bar></foo>";
  ZuCheck(load(input, value), return);
  ZuCheck(value.bar == " ");
  ZuCheck(render(value) == "<foo><bar> </bar></foo>");
}

struct SaveNulls {
  XMLString	text;
  unsigned	attr = ZuCmp<unsigned>::null();
  unsigned	element = ZuCmp<unsigned>::null();
  unsigned	optional = ZuCmp<unsigned>::null();

  friend ZfXML::AsTag<"states"> ZfXML_Fmt(SaveNulls *);
};
ZfStruct(, (SaveNulls, XML, JSON),
  (text,	(Mutable),			String),
  (attr,	(Mutable, XML::Attr<"attr">),	UInt32),
  (element,	(Mutable),			UInt32),
  (optional,	(Mutable, XML::Opt, JSON::Opt),	UInt32));

static void saveNulls()
{
  ZuTestScope(saveNulls);
  SaveNulls states;
  XMLString json;
  ZfJSON::save(json, states);
  ZuCheck(json == "{\"text\":\"\",\"attr\":null,\"element\":null}");
  const ZfXML::Prefix prefs[] = {{"http://www.w3.org/2001/XMLSchema-instance", "xsi"}};
  ZfXML::WriterOptions options;
  options.prefixes = prefs;
  ZuCheck(render(states, options) ==
    "<states><text/><element xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\""
      " xsi:nil=\"true\"/></states>");
}

struct Repeated {
  TestArray<int>	value;

  friend ZfXML::AsTag<"repeated"> ZfXML_Fmt(Repeated *);
};
ZfStruct(, (Repeated, XML), (value, (Mutable), Int32Vec));

static void repeated()
{
  ZuTestScope(repeated);
  XMLString input{
    "<repeated><value>1</value><other/><value>2</value><value>3</value></repeated>"};
  Repeated result;
  ZuCheck(load(input, result), return);
  ZuCheck(result.value.length() == 3, return);
  ZuCheck(result.value[0] == 1 && result.value[1] == 2 && result.value[2] == 3);
  ZuCheck(render(result) ==
    "<repeated><value>1</value><value>2</value><value>3</value></repeated>");
}

struct Level {
  unsigned	px = 0;

  friend ZfXML::AsTag<"level"> ZfXML_Fmt(Level *);
};
ZfStruct(, (Level, XML), (px, (Mutable, XML::Attr<"px">), UInt32));

using Levels = TestArray<Level>;
struct Book : public Levels {
  friend ZfXML::AsArray<"book"> ZfXML_Fmt(Book *);
};
struct Bids : public Levels {
  friend ZfXML::AsArray<"bids"> ZfXML_Fmt(Bids *);
};
struct WrappedBook {
  Book	levels;

  friend ZfXML::AsTag<"book"> ZfXML_Fmt(WrappedBook *);
};
ZfStruct(, (WrappedBook, XML), (levels, (Mutable, XML::Tag<"levels">), UDT));

struct Prices : public TestArray<int> {
  friend ZfXML::AsArray<"prices", "", ZuFieldProp::XML::Tag<"price">> ZfXML_Fmt(Prices *);
};

using RatesBase = ZfMapTest<"ZfXML.Rates",
  ZmRBTreeKV<XMLString, int, ZmRBTreeUnique<true>>>;
struct Rates : public RatesBase {
  friend ZfXML::AsMap<"rates"> ZfXML_Fmt(Rates *);
};
struct NamedRates : public RatesBase {
  friend ZfXML::AsMap<"rates", "", ZuFieldProp::XML::Tag<"rate">,
    ZuFieldProp::XML::Attr<"ccy">> ZfXML_Fmt(NamedRates *);
};
struct QualifiedRates : public RatesBase {
  friend ZfXML::AsMap<"rates", "", ZuFieldProp::XML::Tag<"rate", "urn:rate">,
    ZuFieldProp::XML::Attr<"ccy", "urn:ccy">> ZfXML_Fmt(QualifiedRates *);
};

struct TypeDecl {
  XMLString	name;

  friend ZfXML::AsTag<"type"> ZfXML_Fmt(TypeDecl *);
};
ZfStruct(, (TypeDecl, XML), (name, (Mutable, XML::Attr<"name">), String));

struct CompositeDecl {
  XMLString	name;

  friend ZfXML::AsTag<"composite"> ZfXML_Fmt(CompositeDecl *);
};
ZfStruct(, (CompositeDecl, XML), (name, (Mutable, XML::Attr<"name">), String));

struct Types : public TestArray<ZfXML::Union<TypeDecl, CompositeDecl>> {
  friend ZfXML::AsArray<"types"> ZfXML_Fmt(Types *);
};

static void arrays()
{
  ZuTestScope(arrays);
  XMLString input{"<book><level px='41'/><skip/><level px='42'/></book>"};
  Book book;
  Bids bids;
  ZuCheck(load(input, book), return);
  ZuCheck(book.length() == 2, return);
  ZuCheck(book[0].px == 41 && book[1].px == 42);
  ZuCheck(render(book) == "<book><level px=\"41\"/><level px=\"42\"/></book>");
  ZuCheck(!load(input, bids));

  bids.push(book[0]);
  auto output = render(bids);
  ZuCheck(output == "<bids><level px=\"41\"/></bids>");
  ZuCheck(!load(output, book));
  Bids reloaded;
  ZuCheck(load(output, reloaded), return);
  ZuCheck(reloaded.length() == 1 && reloaded[0].px == 41);

  input = "<book xmlns='urn:unknown'/>";
  ZuCheck(!load(input, book));
  input = "<book/>";
  ZuCheck(load(input, book), return);
  ZuCheck(!book.length() && render(book) == "<book/>");
  input = "<book><levels/></book>";
  WrappedBook wrapper;
  ZuCheck(load(input, wrapper), return);
  ZuCheck(!wrapper.levels.length() && render(wrapper) == "<book><levels/></book>");

  const ZuCSpan pricesWire = "<prices><price>41</price><price>42</price></prices>";
  input = pricesWire;
  Prices prices;
  ZuCheck(load(input, prices), return);
  ZuCheck(prices.length() == 2 && prices[0] == 41 && prices[1] == 42);
  ZuCheck(render(prices) == pricesWire);

  const ZuCSpan typesWire =
    "<types><type name=\"A\"/><composite name=\"B\"/><type name=\"C\"/></types>";
  input = typesWire;
  Types types;
  ZuCheck(load(input, types), return);
  ZuCheck(types.length() == 3, return);
  ZuCheck(types[0].has<TypeDecl>() && types[0].data<TypeDecl>().name == "A");
  ZuCheck(types[1].has<CompositeDecl>() && types[1].data<CompositeDecl>().name == "B");
  ZuCheck(types[2].has<TypeDecl>() && types[2].data<TypeDecl>().name == "C");
  ZuCheck(render(types) == typesWire);
}

template <typename Map>
static void rates(ZuCSpan wire, ZuCSpan expected, ZfXML::WriterOptions options = {})
{
  ZuTestScope(rates);
  XMLString input{wire};
  Map map;
  ZuCheck(load(input, map), return);
  ZuCheck(map.findVal("EUR") == 42 && map.findVal("USD") == 41);
  auto output = render(map, options);
  ZuCheck(output == expected);
  Map copy;
  ZuCheck(load(output, copy), return);
  ZuCheck(copy.findVal("EUR") == 42 && copy.findVal("USD") == 41);
  input = "<prices/>";
  ZuCheck(!load(input, copy));
  input = "<rates xmlns='urn:wrong'/>";
  ZuCheck(!load(input, copy));
}

static void maps()
{
  ZuTestScope(maps);
  ZuTestCall((rates<Rates>),
    "<rates><entry key='USD'>41</entry><entry key='EUR'>42</entry></rates>",
    "<rates><entry key=\"EUR\">42</entry><entry key=\"USD\">41</entry></rates>");
  ZuTestCall((rates<NamedRates>),
    "<rates><rate ccy='EUR'>42</rate><rate ccy='USD'>41</rate></rates>",
    "<rates><rate ccy=\"EUR\">42</rate><rate ccy=\"USD\">41</rate></rates>");
  const ZfXML::Prefix prefs[] = {{"urn:rate", "r"}, {"urn:ccy", "c"}};
  ZfXML::WriterOptions options;
  options.prefixes = prefs;
  ZuTestCall((rates<QualifiedRates>),
    "<rates xmlns:k='urn:ccy' xmlns:p='urn:rate'>"
      "<p:rate k:ccy='EUR'>42</p:rate><p:rate k:ccy='USD'>41</p:rate></rates>",
    "<rates><r:rate xmlns:r=\"urn:rate\" xmlns:c=\"urn:ccy\" c:ccy=\"EUR\">42</r:rate>"
      "<r:rate xmlns:r=\"urn:rate\" xmlns:c=\"urn:ccy\" c:ccy=\"USD\">41</r:rate></rates>",
    options);
}

struct Codecs {
  XMLBytes	default64;
  XMLBytes	base64;
  XMLBytes	baseURL;
  XMLBytes	base32;
  XMLBytes	byteHex;
  XMLBytes	raw;
  unsigned	number = 0;

  friend ZfXML::AsTag<"codecs"> ZfXML_Fmt(Codecs *);
};
ZfStruct(, (Codecs, XML),
  (default64,	(Mutable),					Bytes),
  (base64,	(Mutable, XML::Base64),				Bytes),
  (baseURL,	(Mutable, XML::Base64URL),			Bytes),
  (base32,	(Mutable, XML::Base32),				Bytes),
  (byteHex,	(Mutable, XML::Attr<"hex">, XML::Hex),		Bytes),
  (raw,		(Mutable, XML::Raw),				Bytes),
  (number,	(Mutable, Hex),					UInt32));

static void codecs()
{
  ZuTestScope(codecs);
  const uint8_t bytes[] = {0xfb, 0xff, 0x3e};
  Codecs value;
  value.default64 = value.base64 = value.baseURL = value.base32 = value.byteHex = ZuBSpan{bytes};
  value.raw = ZuBSpan{"A&B"};
  value.number = 0xabcdef;
  auto output = render(value);
  ZuCheck(output.find("<default64>+/8+</default64>") >= 0);
  ZuCheck(output.find("<base64>+/8+</base64>") >= 0);
  ZuCheck(output.find("<baseURL>-_8-</baseURL>") >= 0);
  ZuCheck(output.find("<base32>7P7T4===</base32>") >= 0);
  ZuCheck(output.find(" hex=\"fbff3e\"") >= 0 || output.find(" hex=\"FBFF3E\"") >= 0);
  ZuCheck(output.find("<raw>A&amp;B</raw>") >= 0);
  ZuCheck(output.find("<number>abcdef</number>") >= 0 ||
    output.find("<number>ABCDEF</number>") >= 0);

  Codecs copy;
  ZuCheck(load(output, copy), return);
  ZuCheck(copy.default64 == ZuBSpan{bytes} && copy.base64 == ZuBSpan{bytes});
  ZuCheck(copy.baseURL == ZuBSpan{bytes} && copy.base32 == ZuBSpan{bytes});
  ZuCheck(copy.byteHex == ZuBSpan{bytes} && copy.raw == ZuBSpan{"A&B"});
  ZuCheck(copy.number == 0xabcdef);
}

struct Formatted {
  XMLString		attr;
  XMLString		text;
  XMLString		cdata;
  TestArray<int>	list;
  ZuTime		time;
  bool			active = false;
  bool			valid = false;

  friend ZfXML::AsTag<"formatted"> ZfXML_Fmt(Formatted *);
};
ZfStruct(, (Formatted, XML),
  (attr,	(Mutable, XML::Attr<"attr">),			String),
  (text,	(Mutable, XML::Text),				String),
  (cdata,	(Mutable, XML::CDATA),				String),
  (list,	(Mutable, XML::Attr<"list">, XML::List),	Int32Vec),
  (time,	(Mutable, (XML::Unix<ZfXML::MSec, 0>)),		Time),
  (active,	(Mutable, XML::Attr<"active">, XML::Bool_0_1),	Bool),
  (valid,	(Mutable),					Bool));

static void formatted()
{
  ZuTestScope(formatted);
  XMLString input{
    "<formatted attr='a&#x9;b' active='true' list=' &#x9;1  2\r\n3 '>"
      "a&#xD;b<cdata><![CDATA[a]]]]><![CDATA[>b]]>&#xD;c</cdata>"
      "<time>1500</time><valid>0</valid></formatted>"};
  Formatted v;
  ZuCheck(load(input, v), return);
  ZuCheck(v.attr == "a\tb" && v.text == "a\rb" && v.cdata == "a]]>b\rc");
  ZuCheck(v.list.length() == 3 && v.list[0] == 1 && v.list[1] == 2 && v.list[2] == 3);
  ZuCheck((v.time == ZuTime{1, 500000000}));
  ZuCheck(v.active && !v.valid);

  ZfXML::WriterOptions options;
  options.indent = 2;
  options.declaration = true;
  auto output = render(v, options);
  ZuCheck(output.find("<?xml ") == 0);
  ZuCheck(output.find("attr=\"a&#x9;b\"") >= 0);
  ZuCheck(output.find("list=\"1 2 3\"") >= 0);
  ZuCheck(output.find("active=\"1\"") >= 0);
  ZuCheck(output.find(">a&#xD;b<cdata>") >= 0);
  ZuCheck(output.find("<![CDATA[a]]]]><![CDATA[>b]]>&#xD;<![CDATA[c]]>") >= 0);
  ZuCheck(output.find("<time>1500</time><valid>false</valid>") >= 0);
  Formatted copy;
  ZuCheck(load(output, copy), return);
  ZuCheck(v.attr == copy.attr && v.text == copy.text && v.cdata == copy.cdata);
  ZuCheck(v.active == copy.active && v.valid == copy.valid && v.time == copy.time);
  input = "<formatted active='false' list=''><valid>1</valid></formatted>";
  ZuCheck(load(input, copy), return);
  ZuCheck(!copy.active && copy.valid && !copy.list.length());
}

struct TimeUnits {
  ZuTime	seconds;
  ZuTime	millis;
  ZuTime	micros;
  ZuTime	nanos;

  friend ZfXML::AsTag<"times"> ZfXML_Fmt(TimeUnits *);
};
ZfStruct(, (TimeUnits, XML),
  (seconds,	(Mutable, (XML::Unix<ZfXML::Sec, 0>)),	Time),
  (millis,	(Mutable, (XML::Unix<ZfXML::MSec, 0>)),	Time),
  (micros,	(Mutable, (XML::Unix<ZfXML::USec, 0>)),	Time),
  (nanos,	(Mutable, (XML::Unix<ZfXML::NSec, 0>)),	Time));

static void timeUnits()
{
  ZuTestScope(timeUnits);
  constexpr char wire[] =
    "<times><seconds>2</seconds><millis>2123</millis>"
      "<micros>2123456</micros><nanos>2123456789</nanos></times>";
  XMLString input{wire};
  TimeUnits time;
  ZuCheck(load(input, time), return);
  ZuCheck(time.seconds == ZuTime{2});
  ZuCheck((time.millis == ZuTime{2, 123000000}));
  ZuCheck((time.micros == ZuTime{2, 123456000}));
  ZuCheck((time.nanos == ZuTime{2, 123456789}));
  ZuCheck(render(time) == wire);
}

struct Borrowed {
  ZuCSpan	text;
  ZuBSpan	bytes;
  ZuCSpan	fragment;
  ZuBSpan	raw;

  friend ZfXML::AsTag<"borrow"> ZfXML_Fmt(Borrowed *);
};
ZfStruct(, (Borrowed, XML),
  (text,	(Mutable),			String),
  (bytes,	(Mutable),			Bytes),
  (fragment,	(Mutable, XML::Nested<"part">),	String),
  (raw,		(Mutable, XML::Nested<"raw">),	Bytes));

struct Owned {
  XMLString	text;
  XMLBytes	bytes;
  XMLString	fragment;
  XMLBytes	raw;

  friend ZfXML::AsTag<"borrow"> ZfXML_Fmt(Owned *);
};
ZfStruct(, (Owned, XML),
  (text,	(Mutable),			String),
  (bytes,	(Mutable),			Bytes),
  (fragment,	(Mutable, XML::Nested<"part">),	String),
  (raw,		(Mutable, XML::Nested<"raw">),	Bytes));

struct Rebound {
  ZuCSpan	binding;
  ZuCSpan	fragment;

  friend ZfXML::AsTag<"borrow"> ZfXML_Fmt(Rebound *);
};
ZfStruct(, (Rebound, XML),
  (binding, (Mutable, (XML::Attr<"binding", "urn:rebound">)),	String),
  (fragment, (Mutable, XML::Nested<"part">),			String));

static bool sourceContains(const XMLString &source, const void *value)
{
  const auto addr = reinterpret_cast<uintptr_t>(value);
  const auto start = reinterpret_cast<uintptr_t>(source.data());
  return addr >= start && addr - start < source.length();
}

static void lifetime()
{
  ZuTestScope(lifetime);
  constexpr char wire[] =
    "<borrow xmlns:q='urn:original'><text>A &amp; B</text><bytes>AAEC</bytes>"
      "<part>before <q:item>A &amp; B</q:item> after</part><raw><q:n/></raw></borrow>";
  constexpr char expected[] =
    "<borrow><text>A &amp; B</text><bytes>AAEC</bytes>"
      "<part>before <q:item>A &amp; B</q:item> after</part><raw><q:n/></raw></borrow>";
  const uint8_t bytes[] = {0, 1, 2};

  XMLString input{wire};
  Borrowed borrowed;
  ZuCheck(load(input, borrowed), return);
  ZuCheck(borrowed.text == "A & B" && sourceContains(input, borrowed.text.data()));
  ZuCheck(borrowed.bytes == ZuBSpan{bytes} && sourceContains(input, borrowed.bytes.data()));
  ZuCheck(borrowed.fragment == "before <q:item>A &amp; B</q:item> after" &&
    sourceContains(input, borrowed.fragment.data()));
  ZuCheck(borrowed.raw == ZuBSpan{"<q:n/>"} && sourceContains(input, borrowed.raw.data()));
  ZuCheck(render(borrowed) == expected);

  const ZfXML::Prefix prefs[] = {{"urn:rebound", "q"}};
  ZfXML::WriterOptions options;
  options.prefixes = prefs;
  ZuCheck(render(Rebound{"rebound", borrowed.fragment}, options) ==
    "<borrow xmlns:q=\"urn:rebound\" q:binding=\"rebound\">"
      "<part>before <q:item>A &amp; B</q:item> after</part></borrow>");

  Owned owned;
  {
    XMLString source{wire};
    ZuCheck(load(source, owned), return);
    ZuCheck(!sourceContains(source, owned.text.data()));
    ZuCheck(!sourceContains(source, owned.bytes.data()));
    ZuCheck(!sourceContains(source, owned.fragment.data()));
    ZuCheck(!sourceContains(source, owned.raw.data()));
  }
  ZuCheck(owned.text == "A & B" && owned.bytes == ZuBSpan{bytes});
  ZuCheck(owned.fragment == "before <q:item>A &amp; B</q:item> after");
  ZuCheck(owned.raw == ZuBSpan{"<q:n/>"});
  ZuCheck(render(owned) == expected);
}

struct Payload {
  ZuCSpan	borrowed;
  XMLString	owned;
  unsigned	number = 0;

  friend ZfXML::AsJSON ZfXML_Fmt(Payload *);
};
ZfStruct(, (Payload, XML),
  (borrowed,	(Mutable),	String),
  (owned,	(Mutable),	String),
  (number,	,		UInt32));
ZfStructRender(, Payload, XMLCustom,
  (borrowed,	Name<"bar">),
  (owned,	Name<"text">),
  (number,	Name<"baz">));

struct EscapedJSON {
  Payload	payload;

  friend ZfXML::AsTag<"envelope"> ZfXML_Fmt(EscapedJSON *);
};
ZfStruct(, (EscapedJSON, XML, XMLCustom),
  (payload, (Mutable), UDT));

struct CDATAJSON {
  Payload	payload;

  friend ZfXML::AsTag<"envelope"> ZfXML_Fmt(CDATAJSON *);
};
ZfStruct(, (CDATAJSON, XML, XMLCustom),
  (payload, (Mutable, XML::CDATA), UDT));

struct AttrJSON {
  Payload	payload;

  friend ZfXML::AsTag<"envelope"> ZfXML_Fmt(AttrJSON *);
};
ZfStruct(, (AttrJSON, XML, XMLCustom),
  (payload, (Mutable, XML::Attr<"payload">), UDT));

struct PlainJSON {
  XMLString	payload;

  friend ZfXML::AsTag<"envelope"> ZfXML_Fmt(PlainJSON *);
};
ZfStruct(, (PlainJSON, XML), (payload, (Mutable), String));

struct RootJSON {
  Payload	payload;

  friend ZfXML::AsTag<"payload"> ZfXML_Fmt(RootJSON *);
};
ZfStruct(, (RootJSON, XML, XMLCustom), (payload, (Mutable, XML::Text), UDT));

template <typename O>
static void typedJSON(ZuCSpan wire, ZuCSpan expected)
{
  ZuTestScope(typedJSON);
  XMLString output;
  O doc;
  {
    XMLString input{wire};
    ZuCheck((load<O, ZuFacet::XMLCustom>(input, doc)), return);
    ZuCheck(doc.payload.borrowed == "A&B" && doc.payload.owned == "owned");
    ZuCheck(doc.payload.number == 42);
    ZuCheck(sourceContains(input, doc.payload.borrowed.data()));
    ZuCheck(!sourceContains(input, doc.payload.owned.data()));
    ZfXML::save<ZuFacet::XMLCustom>(output, doc);
    ZuCheck(output == expected);

    XMLString update;
    ZfXML::saveUpd<ZuFacet::XMLCustom>(update, doc);
    ZuCheck(update.find("baz") < 0);
    O copy;
    copy.payload.number = 71;
    ZuCheck((load<O, ZuFacet::XMLCustom>(update, copy)), return);
    ZuCheck(copy.payload.borrowed == "A&B" && copy.payload.number == 71);
  }
  ZuCheck(doc.payload.owned == "owned");
  O copy;
  ZuCheck((load<O, ZuFacet::XMLCustom>(output, copy)), return);
  ZuCheck(copy.payload.borrowed == "A&B" && copy.payload.owned == "owned" &&
    copy.payload.number == 42);
}

static void embeddedJSON()
{
  ZuTestScope(embeddedJSON);
  constexpr char escaped[] =
    R"(<envelope><payload>{"bar":"A&amp;B","text":"owned","baz":42}</payload></envelope>)";
  constexpr char cdata[] =
    R"(<envelope><payload><![CDATA[{"bar":"A&B","text":"owned","baz":42}]]>)"
    "</payload></envelope>";
  constexpr char attr[] =
    "<envelope payload=\"{&quot;bar&quot;:&quot;A&amp;B&quot;,&quot;text&quot;:&quot;owned&quot;,"
      "&quot;baz&quot;:42}\"/>";
  constexpr char root[] = R"(<payload>{"bar":"A&amp;B","text":"owned","baz":42}</payload>)";
  ZuTestCall((typedJSON<EscapedJSON>), escaped, escaped);
  ZuTestCall((typedJSON<CDATAJSON>), cdata, cdata);
  ZuTestCall((typedJSON<AttrJSON>), attr, attr);
  ZuTestCall((typedJSON<RootJSON>), root, root);

  XMLString input{escaped};
  PlainJSON plain;
  ZuCheck(load(input, plain), return);
  ZuCheck(plain.payload == R"({"bar":"A&B","text":"owned","baz":42})");
  ZuCheck(render(plain) == escaped);

  XMLString constructorInput{root};
  auto cp = ZfXML::scan(writable(constructorInput));
  ZuCheck(cp.p<0>() == constructorInput.length() && cp.p<1>(), return);
  auto ctor = ZfXML::handler<RootJSON, ZuFacet::XMLCustom>(cp.p<1>().ptr());
  ZuCheck(bool(ctor), return);
  auto constructed = ctor.ctor();
  ZuCheck(constructed.payload.borrowed == "A&B" && constructed.payload.owned == "owned" &&
    constructed.payload.number == 42);

  XMLString updateInput{R"(<payload>{"bar":"new&amp;borrowed"}</payload>)"};
  auto up = ZfXML::scan(writable(updateInput));
  ZuCheck(up.p<0>() == updateInput.length() && up.p<1>(), return);
  auto update = ZfXML::handler<RootJSON, ZuFacet::XMLCustom>(up.p<1>().ptr());
  ZuCheck(update && update.update(constructed), return);
  ZuCheck(constructed.payload.borrowed == "new&borrowed" &&
    constructed.payload.owned == "owned" && constructed.payload.number == 42);

  constexpr char malformed[] = "<envelope><payload>{broken</payload></envelope>";
  input = malformed;
  EscapedJSON typed;
  ZuCheck(!load(input, typed));
  input = "<envelope><payload>[]</payload></envelope>";
  ZuCheck(!load(input, typed));
  input = malformed;
  ZuCheck(load(input, plain), return);
  ZuCheck(plain.payload == "{broken");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(fieldLocations);
  ZuTestCall(selection);
  ZuTestCall(qualified);
  ZuTestCall(userTypes);
  ZuTestCall(presence);
  ZuTestCall(emptyText);
  ZuTestCall(saveNulls);
  ZuTestCall(repeated);
  ZuTestCall(arrays);
  ZuTestCall(maps);
  ZuTestCall(codecs);
  ZuTestCall(formatted);
  ZuTestCall(timeUnits);
  ZuTestCall(lifetime);
  ZuTestCall(embeddedJSON);
}

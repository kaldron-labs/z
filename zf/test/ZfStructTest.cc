//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <limits.h>

#include <zof/ZuID.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmDemangle.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmLHash.hh>
#include <zof/ZmRBTree.hh>

#include <zof/ZfStruct.hh>
#include <zof/ZfDerive.hh>
#include <zof/ZfTuple.hh>
#include <zof/ZfCBOR.hh>
#include <zof/ZfJSON.hh>

#include "ZfMapTest.hh"

using namespace ZuTestUtil;

using TestText = ZtString<ZtStringHeapID<"ZfStructTest.Text">>;
template <typename T> using TestArray = ZtArray<T, ZtArrayHeapID<"ZfStructTest.Array">>;

ZuAssert((ZuIs_<decltype(ZfJSON::AnyNode::type), int8_t>{}));

struct FieldBase { int value; };
ZfStruct(, FieldBase, (value,, Int32));
ZfStructImpl(FieldBase);
ZuStructFacet(NoFields);
ZfStructRender(, FieldBase, NoFields);
ZfStructImpl(FieldBase, NoFields);
ZuAssert((ZuFields<FieldBase, ZuFacet::NoFields>::N == 0));
struct FieldDerived : public FieldBase { };
struct FieldShim : public ZuStructShim<FieldShim, FieldBase> {
  int value() const { return 0; }
};
struct Plain { int value; };
ZuStruct(Plain, (value));

namespace FieldLookup {
struct Untagged { };
struct Tagged {
  friend ZuFields<FieldBase> ZuFields_(Tagged *, ZuFacet::Core *);
};
struct Derived : public Tagged { };
}

ZuAssert((ZuIsSame<ZuFields<FieldBase>, ZuTypeList<ZfField(FieldBase, value)>>{}));
ZuAssert((ZuIsSame<ZuFields<FieldDerived>, ZuFields<FieldBase>>{}));
ZuAssert((ZuIsSame<ZuFields<FieldLookup::Untagged>, ZuTypeList<>>{}));
ZuAssert((ZuIsSame<ZuFields<FieldLookup::Tagged>, ZuFields<FieldBase>>{}));
ZuAssert((ZuIsSame<ZuFields<FieldLookup::Derived>, ZuFields<FieldBase>>{}));

struct Empty { };
ZfStruct(, Empty);
ZfStructImpl(Empty);

struct Attrs {
  int	plain = 1;
  int	required = 2;
  int	value = 3;

  int fn() const { return value; }
  void fn(int v) { value = v; }
  int read() const { return value; }
  int readProps() const { return value; }
};

ZfStruct(, (Attrs, JSON),
  (plain,,							Int32),
  (required, (Ctor<0>, Required, (Keys<0, 1>)),			Int32),
  ((fn, Fn),,							Int32),
  ((read, RdFn),,						Int32),
  ((readProps, RdFn), (Ctor<1>, Name<"readFn">),		Int32),
  ((alias, Alias, value),,					Int32),
  ((aliasRd, AliasRd, value),,					Int32),
  ((aliasFn, AliasFn, fn, fn),,					Int32),
  ((aliasRdFn, AliasRdFn, fn),,					Int32),
  ((lambda, Lambda,
    ([](const Attrs &o) { return o.value; }),
    ([](Attrs &o, int v) { o.value = v; })),,		Int32),
  ((lambdaRd, LambdaRd,
    ([](const Attrs &o) { return o.value; })),,		Int32));

ZfStructImpl(Attrs);
ZfStructImpl(Attrs, JSON);

ZuAssert((ZuIsSame<ZfField(Attrs, plain)::Props, ZuTypeList<>>{}));
ZuAssert((ZuIsSame<ZfField(Attrs, read)::Props, ZuTypeList<>>{}));
ZuAssert(ZfFieldIndex(Attrs, required) == 1);
ZuAssert(ZfFieldIndex(Attrs, lambdaRd) == 10);
ZuAssert(ZuFieldProp::GetCtor<ZfField(Attrs, required)::Props>{} == 0);
ZuAssert((ZuTypeIn<ZuFieldProp::Required, ZfField(Attrs, required)::Props>{}));
ZuAssert((ZuFieldProp::Key<ZfField(Attrs, required)::Props, 0>{}));
ZuAssert((ZuFieldProp::Key<ZfField(Attrs, required)::Props, 1>{}));

ZuStructFacet(Shared);
ZuStructFacet(OnlyB);
ZuStructFacet(Bar);
ZuStructFacet(Custom);
ZuStructFacet(Complete);
ZuStructFacet(Subset);
ZuStructFacet(Selected);

namespace Inherit {

struct A { int foo; };
struct B { int bar; };
ZfStruct(, (A, Shared), (foo,, Int32));
ZfStruct(, (B, Shared, OnlyB), (bar, (Keys<0>, Deflt<7>), Int32));
ZfStructImpl(A);
ZfStructImpl(A, Shared);
ZfStructImpl(B);
ZfStructImpl(B, Shared);
ZfStructImpl(B, OnlyB);

struct Single : public A { int bar; };
ZfDerive(, Single, A, (bar,, Int32));
ZfStructImpl(Single);

struct C : public A, public B { int bah; };
ZfDerive(, (C, JSON), (A, B), (bah,, Int32));
ZfStructImpl(C);
ZfStructImpl(C, JSON);
ZfStructRender(, C, Bar, bar);
ZfStructImpl(C, Bar);

ZuTypeList<ZfField(C, bah)> ZuFields_(C *, ZuFacet::Custom *);
ZfStructImpl(C, Custom);

struct Descriptor : public ZfVField {
  template <typename Field>
  Descriptor(Field field, ZuFacet::Custom *facet) : ZfVField{field, facet} { }
};

struct Reverse : public A, public B, public Empty { };
ZfDerive(, Reverse, (Empty, B, A));
ZfStructImpl(Reverse);

struct Third : public C { };
ZfDerive(, Third, C);
ZfStructImpl(Third);

struct Access : public Attrs { };
ZfDerive(, Access, Attrs);
ZfStructImpl(Access);

struct Source { int value; };
ZfStruct(, Source,
  ((original, Lambda,
    ([](const auto &o) { return o.value; }),
    ([](auto &o, int v) { o.value = v; })),,	Int32));
ZfStructImpl(Source);
struct Shadow : public Source { int value; };
ZfDerive(, Shadow, Source, (value,, Int32));
ZfStructImpl(Shadow);

using Prefix = ZuTypeList<ZfField(C, bar)>;
ZfStructRenderWith(, C, Complete, (ZuTypeConcat<Prefix, ZuTypeList<ZfField(C, foo)>>));
ZfStructImpl(C, Complete);
ZfStructRenderWith(, C, Subset, Prefix, (bah, Hidden));
ZfStructImpl(C, Subset);
ZfStructRenderWith(, C, Selected, ZuTypeList<>, bah, foo);
ZfStructImpl(C, Selected);
ZfStructRenderWith(, C, NoFields, ZuTypeList<>);
ZfStructImpl(C, NoFields);

ZuAssert((ZuIsSame<ZuFieldIDs<Single>, ZuStringTL<"foo", "bar">>{}));
ZuAssert((ZuIsSame<ZuFieldIDs<Reverse>, ZuStringTL<"bar", "foo">>{}));
ZuAssert((ZuIsSame<ZuFieldIDs<C>, ZuStringTL<"foo", "bar", "bah">>{}));
ZuAssert((ZuIsSame<ZuFields<C>, ZuFields<C, ZuFacet::JSON>>{}));
ZuAssert((ZuIsSame<ZuFields<C, ZuFacet::Shared>, ZuTypeList<>>{}));
ZuAssert((ZuIsSame<ZuFields<C, ZuFacet::OnlyB>, ZuTypeList<>>{}));
ZuAssert((ZuIsSame<ZuFields<C, ZuFacet::NoFields>, ZuTypeList<>>{}));
ZuAssert((ZuIsSame<ZfField(C_Complete, foo), ZfField(C, foo)>{}));
ZuAssert((ZuIsSame<ZfField(C_Subset, bar), ZfField(C, bar)>{}));
ZuAssert((ZuIsSame<ZfField(C_Subset, bah)::Orig, ZfField(C, bah)::Orig>{}));
ZuAssert((ZuTypeIn<ZuFieldProp::Hidden, ZfField(C_Subset, bah)::Props>{}));
ZuAssert((ZuIsSame<ZfField(C, bar)::Props, ZfField(B, bar)::Props>{}));
ZuAssert((ZuIsSame<ZfField(C, bar)::O, C>{}));
ZuAssert((ZuIsSame<ZfField(Third, bar)::O, Third>{}));
ZuAssert(ZfField(C, bar)::deflt() == 7);
ZuAssert(ZfFieldIndex(C, foo) == 0);
ZuAssert(ZfFieldIndex(C, bar)() == 1);
ZuAssert(decltype(ZfFieldIndex(C, bah))::V == 2);
ZuAssert(ZfField(Access, read)::ReadOnly);
ZuAssert(ZuFieldProp::GetCtor<ZfField(Access, required)::Props>{} == 0);

using Bar = ZfField(C, bar);
ZuAssert((ZuIsSame<decltype(Bar::get(ZuDeclVal<C &>())), int &>{}));
ZuAssert((ZuIsSame<decltype(Bar::get(ZuDeclVal<const C &>())), const int &>{}));
ZuAssert((ZuIsSame<decltype(Bar::get(ZuDeclVal<C &&>())), int &&>{}));

} // Inherit

ZuAssert((ZuIsSame<Inherit::ZfField(C, bar), ZuType<1, ZuFields<Inherit::C>>>{}));
ZuAssert((ZuIsSame<
  Inherit::ZfField(C_Bar, bar), ZuType<0, ZuFields<Inherit::C, ZuFacet::Bar>>>{}));
ZuAssert((ZuIsSame<decltype(ZfFieldIndex(Inherit::C, bar)), ZuUnsigned<1>>{}));

static void inheritance()
{
  ZuTestScope(inheritance);
  using namespace Inherit;
  using ZfFieldTC::Int32;

  Single single{{1}, 2};
  ZuCheck(ZfField(Single, foo)::get(single) == 1 && ZfField(Single, bar)::get(single) == 2);
  C row{{11}, {22}, 33};
  auto fields = ZfVFields<C>();
  ZuCheck(fields.length() == 3 && fields.data() == ZfVFields<C>().data());
  ZuCheck(ZfVFieldMatcher<C>()("bar") == 1 && ZfVFieldMatcher<C>()("unknown") < 0);
  ZuCheck(Bar::get(row) == 22 && fields[1]->get.get<Int32>(&row, 1) == 22);
  fields[1]->set.set<Int32>(&row, 1, 44);
  ZuCheck(row.foo == 11 && row.bar == 44 && row.bah == 33);
  ZuCheck(ZuStructKey(row).p<0>() == 44);
  TestText json;
  ZfJSON::save(json, row);
  ZuCheck(json == "{\"foo\":11,\"bar\":44,\"bah\":33}");
  auto scan = ZfJSON::scan(json);
  auto handler = ZfJSON::handler<C>((*scan.p<1>())[0]);
  ZuCheck(handler.valid);
  C loaded{};
  handler.load(loaded);
  ZuCheck(loaded.foo == 11 && loaded.bar == 44 && loaded.bah == 33);

  Third third{row};
  ZfField(Third, bar)::set(third, 55);
  ZuCheck(third.foo == 11 && third.bar == 55 && third.bah == 33);
  Access access;
  ZfField(Access, fn)::set(access, 10);
  ZuCheck(ZfField(Access, lambda)::get(access) == 10);
  auto read = ZfVFields<Access>()[ZfFieldIndex(Access, read)];
  read->set.set<Int32>(&access, ZfFieldIndex(Access, read), 11);
  ZuCheck(!read->writable && access.value == 10);
  Shadow shadow{{12}, 13};
  ZuCheck(ZfField(Shadow, original)::get(shadow) == 12);
  ZfField(Shadow, original)::set(shadow, 14);
  ZuCheck(shadow.Source::value == 14 && shadow.value == 13);
}

static void derivedFacets()
{
  ZuTestScope(derivedFacets);
  using namespace Inherit;
  using ZfFieldTC::Int32;

  ZuCheck((ZfVFieldMatcher<A, ZuFacet::Shared>()("foo") == 0));
  ZuCheck((ZfVFieldMatcher<B, ZuFacet::Shared>()("bar") == 0));
  ZuCheck((ZfVFieldMatcher<B, ZuFacet::OnlyB>()("bar") == 0));
  ZuCheck((!ZfVFields<C, ZfVField, ZuFacet::Shared>().length()));
  ZuCheck((!ZfVFields<C, ZfVField, ZuFacet::OnlyB>().length()));
  ZuCheck((ZfVFieldMatcher<C, ZuFacet::Shared>()("foo") < 0));
  ZuCheck((ZfVFieldMatcher<C, ZuFacet::OnlyB>()("bar") < 0));
  auto custom = ZfVFields<C, Descriptor, ZuFacet::Custom>();
  ZuCheck((custom.data() == ZfVFields<C, Descriptor, ZuFacet::Custom>().data()));
  ZuCheck((custom[0]->id == "bah" && ZfVFieldMatcher<C, ZuFacet::Custom>()("bah") == 0));

  C row{{1}, {2}, 3};
  auto bar = ZfSchema<C, ZuFacet::Bar>::instance();
  ZuCheck(bar->fields.length() == 1 && bar->lookup("bar") == 0);
  bar->fields[0]->set.set<Int32>(&row, 0, 4);
  ZuCheck(row.foo == 1 && row.bar == 4 && row.bah == 3);
  auto complete = ZfSchema<C, ZuFacet::Complete>::instance();
  ZuCheck(complete->fields.length() == 2 && complete->lookup("bar") == 0 &&
    complete->lookup("foo") == 1 && complete->lookup("bah") < 0);
  auto subset = ZfSchema<C, ZuFacet::Subset>::instance();
  ZuCheck(subset->fields.length() == 2 && subset->lookup("bar") == 0 &&
    subset->lookup("bah") == 1 && subset->lookup("foo") < 0);
  subset->fields[0]->set.set<Int32>(&row, 0, 5);
  ZuCheck(row.foo == 1 && row.bar == 5 && row.bah == 3);
  ZuCheck(subset->fields[1]->props & ZfVFieldProp::Hidden());
  ZuCheck(!(ZfVFields<C>()[2]->props & ZfVFieldProp::Hidden()));
  auto selected = ZfVFieldMatcher<C, ZuFacet::Selected>();
  ZuCheck(selected("bah") == 0 && selected("foo") == 1 && selected("bar") < 0);
  ZuCheck((ZfVFieldMatcher<C, ZuFacet::NoFields>()("bar") < 0));
  ZfTuple<C, ZuFacet::Subset> tuple{row.bar, row.bah};
  tuple.schema->fields[0]->set.set<Int32>(&tuple, 0, 6);
  ZuCheck(tuple.p<0>() == 6 && tuple.p<1>() == 3 && row.bar == 5);
}

ZtEnumNS(, Values, int8_t, High, Low, Normal);

namespace Flags {
  ZtFlags(, Flags, uint8_t, Bit0, Bit1, Bit2);
}

ZtEnumImplNS(Values);
ZtEnumImplNS(Flags);

ZuStructFacet(FieldFlags);
ZfStructRender(, Attrs, FieldFlags,
  (plain, Enum<Values::Map>, Name<"label">), (required, Hidden));
ZfStructImpl(Attrs, FieldFlags);

ZuStructFacet(Bah);

struct Price : public ZmHeap<Price>, public ZmObject {
  using Props = ZfProps<ZuFieldProp::Opt, ZuFieldProp::CBOR::Tag<60000>>;

  int	value = 0;

  friend ZuStringT<"ZfStructTest.Price"> ZmHeapID(Price *);
  friend Props ZfStruct_Props(Price *);
  Price() = default;
  explicit Price(int value_) : value{value_} { }
};
ZfStruct(, (Price, JSON), (value, (Ctor<0>, Mutable), Int32));
ZfStructRender(, Price, Bah, (value, Name<"cents">));

struct OldPrice : public Price { };
struct NewPrice : public Price {
  friend ZfProps<ZuFieldProp::Optional<false>> ZfStruct_Props(NewPrice *);
  struct Fmt {
    template <typename O, typename Facet>
    using Handler = ZfJSON::AsObject::Handler<O, Facet>;
  };
  friend Fmt ZfJSON_Fmt(NewPrice *);
};

struct Invoice {
  ZmRef<Price>	bid;
  ZmRef<Price>	ask;
};
ZfStruct(, (Invoice, JSON),
  (bid,	(Ctor<0>, Mutable),			UDT),
  (ask,	(Ctor<1>, Optional<false>),		UDT));
ZfStructRender(, Invoice, Bah, (bid, CBOR::Tag<60001>), ask);

struct Quote {
  ZmRef<Price>	head;
  ZmRef<Price>	middle;
  ZmRef<Price>	tail;
  int		left = 1;
  int		right = 2;
};
ZfStruct(, (Quote, JSON),
  (head,,	UDT),
  (left,,	Int32),
  (middle,,	UDT),
  (right,,	Int32),
  (tail,,	UDT));

using PriceArray = TestArray<ZmRef<Price>>;
struct HexArray : public TestArray<unsigned> {
  ZuDerive_(HexArray, TestArray<unsigned>);
  friend ZfJSON::AsArray<ZfFieldTC::UInt32, ZfProps<ZuFieldProp::Hex>>
    ZfJSON_Fmt(HexArray *);
};
struct QuoteArrays {
  PriceArray	prices;
  HexArray	hex;
};
ZfStruct(, (QuoteArrays, JSON),
  (prices,,				UDTVec),
  (hex,	(Name<"codes">),		UDT));

using BidProps = ZfValueProps<Price, ZfField(Invoice_Bah, bid)::Props>;
using AskProps = ZfValueProps<Price, ZfField(Invoice_Bah, ask)::Props>;
ZuAssert((ZuIsSame<ZfTypeProps<Plain>, ZfProps<>>{}));
ZuAssert((ZuIsSame<ZfJSON::As<Plain>, ZfJSON::AsDeflt>{}));
ZuAssert((ZuIsSame<ZfTypeProps<Price>, Price::Props>{}));
ZuAssert((ZuIsSame<ZfJSON::As<Price>, ZfJSON::AsDeflt>{}));
ZuAssert((ZuIsSame<ZfTypeProps<OldPrice>, Price::Props>{}));
ZuAssert((ZuIsSame<ZfTypeProps<NewPrice>, ZfProps<ZuFieldProp::Optional<false>>>{}));
ZuAssert((ZuIsSame<ZfJSON::As<NewPrice>, NewPrice::Fmt>{}));
ZuAssert((ZuIsSame<
  ZfValueHandler<NewPrice::Fmt, NewPrice, ZuFacet::Bah, Price::Props>,
  NewPrice::Fmt::Handler<NewPrice, ZuFacet::Bah>>{}));
ZuAssert((ZuIsSame<ZfTypeProps<HexArray>, ZfProps<>>{}));
ZuAssert((!ZuIsSame<ZfJSON::As<HexArray>, ZfJSON::AsDeflt>{}));
ZuAssert(ZuFieldProp::GetOptional<BidProps>{});
ZuAssert(!ZuFieldProp::GetOptional<AskProps>{});
ZuAssert(ZuFieldProp::CBOR::GetTag<BidProps>{} == 60001);
ZuAssert(ZuFieldProp::CBOR::GetTag<AskProps>{} == 60000);

struct Nested {
  int i1 = 0, i2 = 0;

  friend ZfStructPrint ZuPrintType(Nested *);
};

#define Nested_Fields(macro, ...) macro( \
  (i1, (Ctor<0>),	Int32), \
  (i2, (Ctor<1>),	Int32) __VA_OPT__(, __VA_ARGS__))

#define Nested_Struct(...) ZfStruct(, (Nested, JSON, Bah) __VA_OPT__(, __VA_ARGS__))

Nested_Fields(Nested_Struct);

struct Foo {
  const char			*string = nullptr;
  TestArray<uint8_t>		bytes;
  ZuID				id = "goodbye";
  int				int_ = 0;
  int				int_ranged = 42;
  unsigned			hex = 0xdeadbeef;
  int				enum_ = Values::Normal;
  uint128_t			daFlags = Flags::Bit1();
  double			float_ = ZuCmp<double>::null();
  double			float_ranged = 0.42;
  ZuDecimal			fixed;
  ZuDecimal			decimal;
  ZuTime			time_;
  Nested			nested;
  TestArray<TestArray<uint8_t>>	bytesVec;

  friend ZfStructPrint ZuPrintType(Foo *);
};

#define FooFloatFields \
  (float_,		(Ctor<8>),						Float), \
  (float_ranged,	(Ctor<9>, (Range<0.0, 1>), Deflt<0.42>),		Float)

ZfStruct(, (Foo, JSON),
  ((string, Rd),	(Ctor<0>, Deflt<"hello \"world\""_z>),			CString),
  (bytes,		(Ctor<1>, Deflt<"bytes"_z>),				Bytes),
  (id,		(Ctor<2>, Mutable, Deflt<"goodbye"_z>),				String),
  (int_,		(Ctor<3>),						Int32),
  (int_ranged,	(Ctor<4>, (Range<0, 100>), Deflt<42>),				Int32),
  (hex,		(Ctor<5>, Hex, Deflt<0xdeadbeef>),				UInt32),
  (enum_,		(Ctor<6>, Enum<Values::Map>, Deflt<Values::Normal>),	Int32),
  (daFlags,		(Ctor<7>, Flags<Flags::Map>, Deflt<Flags::Bit1()>),	UInt128),
  FooFloatFields,
  (fixed,		(Ctor<10>, (Range<ZuDecimal{0}, ZuDecimal{1}>)),	Decimal),
  (decimal,		(Ctor<11>, (Range<ZuDecimal{0}, ZuDecimal{1}>)),	Decimal),
  (time_,		(Ctor<12>),						Time),
  (nested,		(Ctor<13>),						UDT),
  (bytesVec,		(Ctor<14>),						BytesVec));

ZfStructRender(, Foo, Bah,
  string,
  (bytes,	Name<"bytes-BAH">, JSON::Raw),
  id,
  (int_,	Name<"int-BAH">, JSON::Number<ZuFmt::Right<9>>),
  int_ranged, hex,
  (enum_,	Name<"enum-BAH">),
  daFlags,
  (float_,	Name<"float-BAH">, JSON::Number<ZuFmt::FP<4>>),
  float_ranged, fixed, decimal, time_, nested, bytesVec);

ZfStructImpl(Nested);
ZfStructImpl(Nested, JSON);
ZfStructImpl(Nested, Bah);
ZfStructImpl(Foo);
ZfStructImpl(Foo, JSON);
ZfStructImpl(Foo, Bah);

using IntField = ZfField(Foo, int_);
using IntRangeField = ZfField(Foo, int_ranged);
using FloatRangeField = ZfField(Foo, float_ranged);
using IntRange = ZuFieldProp::GetRange<IntRangeField::Props>;
using FloatRange = ZuFieldProp::GetRange<FloatRangeField::Props>;

ZuAssert(!ZuFieldProp::HasRange<IntField::Props>{});
ZuAssert(ZuFieldProp::HasRange<IntRangeField::Props>{});
ZuAssert(IntRange::minimum() == 0);
ZuAssert(IntRange::maximum() == 100);
ZuAssert(FloatRange::minimum() == 0.0);
ZuAssert(FloatRange::maximum() == 1);
ZuAssert(IntField::minimum() == ZuCmp<int>::minimum());
ZuAssert(IntField::maximum() == ZuCmp<int>::maximum());
ZuAssert(IntRangeField::minimum() == 0);
ZuAssert(IntRangeField::maximum() == 100);
ZuAssert(FloatRangeField::minimum() == 0.0);
ZuAssert(FloatRangeField::maximum() == 1);

using BoxInt = ZuNBox0(int);

struct BoxFoo {
  BoxInt		value;
  TestArray<BoxInt>	values;
};

ZfStruct(, (BoxFoo, JSON),
  (value,	(Ctor<0>, JSON::String<>),	Int32),
  (values,	(Ctor<1>, JSON::String<>),	Int32Vec));

template <typename T, typename = void>
struct MinMax {
  template <typename S>
  friend inline S &operator <<(S &s, const MinMax &) { return s; }
};
template <typename T>
struct MinMax<T, decltype(T::minimum(), void())> {
  template <typename S>
  friend inline S &operator <<(S &s, const MinMax &m) {
    using Print = T::Type::template Print<>;
    s << " minimum=" << Print{T::minimum()}
      << " maximum=" << Print{T::maximum()};
    return s;
  }
};

template <typename Fields, typename O>
void print(const O &o) {
  if (verbose) std::cerr << o;
}

struct Baz {
  Baz() = default;
  Baz(const Baz &) = default;
  Baz(Baz &&) = default;
  Baz &operator =(const Baz &) = default;
  Baz &operator =(Baz &&) = default;
  Baz(ZuCSpan s) { }
  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const Baz &baz) {
    return s << "baz!";
  }
  friend ZfJSON::AsString ZfJSON_Fmt(Baz *);
};
using BazArray = TestArray<Baz>;
struct Bazz {
  Baz		baz;
  BazArray	bazArray;
};
ZfStruct(, Bazz,
  (baz, (Ctor<0>),		UDT),
  (bazArray, (Ctor<1>),		UDTVec));

struct OptFoo {
  const char	*head = nullptr;
  const char	*req = "";
  const char	*mid = nullptr;
  const char	*tail = "tail";
};
ZfStruct(, (OptFoo, JSON),
  (head,	(Ctor<0>, Opt),	CString),
  (req,	(Ctor<1>),		CString),
  (mid,	(Ctor<2>, Opt),		CString),
  (tail,	(Ctor<3>),	CString));

struct JSONUpdate {
  int	required;
  int	kept;
  int	reset;
};
ZfStruct(, (JSONUpdate, JSON),
  (required, (Ctor<0>, Mutable, Required),		Int32),
  (kept,     (Ctor<1>, Mutable, Deflt<2>),		Int32),
  (reset,    (Ctor<2>, Mutable, Reset, Deflt<3>),	Int32));

struct FmtInt {
  uint128_t value = 0;
};
using FmtIntFormat = ZuFmt::Hex<false, ZuFmt::Right<32>>;
ZfStruct(, (FmtInt, JSON),
  (value, (Ctor<0>, JSON::String<FmtIntFormat>),	UInt128));

ZuDerive(MapKey, (ZtString<ZtStringHeapID<"ZfTest.MapKey">>));

using IntHash =
  ZfMapTest<"ZfTest.JSON.IntHash", ZmHashKV<MapKey, int>>;
using IntHashRef = ZmRef<IntHash>;
inline ZfJSON::AsMap<ZfFieldTC::Int32> ZfJSON_Fmt(IntHash *);

using IntLHash =
  ZfMapTest<"ZfTest.JSON.IntLHash", ZmLHashKV<MapKey, int>>;
using IntLHashRef = ZmRef<IntLHash>;
inline ZfJSON::AsMap<ZfFieldTC::Int32> ZfJSON_Fmt(IntLHash *);

using IntTree_ =
  ZmRBTreeKV<MapKey, int, ZmRBTreeUnique<true>>;
using IntTree = ZfMapTest<
  "ZfTest.JSON.IntTree", ZfRefMapTest<IntTree_>>;
using IntTreeRef = ZmRef<IntTree>;
inline ZfJSON::AsMap<ZfFieldTC::Int32> ZfJSON_Fmt(IntTree *);

struct MapObj {
  int	fixed = 0;
  int	mutable_ = 0;
};
ZfStruct(, (MapObj, JSON, Bah),
  (fixed,	(Ctor<0>),		Int32),
  (mutable_,	(Ctor<1>, Mutable),	Int32));

using ObjHash =
  ZfMapTest<"ZfTest.JSON.ObjHash", ZmHashKV<MapKey, MapObj>>;
using ObjHashRef = ZmRef<ObjHash>;
inline ZfJSON::AsMap<ZfFieldTC::UDT> ZfJSON_Fmt(ObjHash *);

struct IntArray : public TestArray<int> {
  ZuDerive_(IntArray, TestArray<int>);
  friend ZfJSON::AsArray<ZfFieldTC::Int32> ZfJSON_Fmt(IntArray *);
};
using ArrayHash =
  ZfMapTest<"ZfTest.JSON.ArrayHash", ZmHashKV<MapKey, IntArray>>;
using ArrayHashRef = ZmRef<ArrayHash>;
inline ZfJSON::AsMap<ZfFieldTC::UDT> ZfJSON_Fmt(ArrayHash *);

struct MapText {
  TestText value;

  MapText() = default;
  MapText(ZuCSpan value_) : value{value_} { }

  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const MapText &v) {
    return s << v.value;
  }
  friend ZfJSON::AsString ZfJSON_Fmt(MapText *);
};
using TextHash =
  ZfMapTest<"ZfTest.JSON.TextHash", ZmHashKV<MapKey, MapText>>;
using TextHashRef = ZmRef<TextHash>;
inline ZfJSON::AsMap<ZfFieldTC::UDT> ZfJSON_Fmt(TextHash *);

using MapHash =
  ZfMapTest<"ZfTest.JSON.MapHash", ZmHashKV<MapKey, IntTreeRef>>;
using MapHashRef = ZmRef<MapHash>;
inline ZfJSON::AsMap<ZfFieldTC::UDT> ZfJSON_Fmt(MapHash *);

using HexMapProps = ZuTypeList<ZuFieldProp::Hex>;
using HexHash =
  ZfMapTest<"ZfTest.JSON.HexHash", ZmHashKV<MapKey, unsigned>>;
using HexHashRef = ZmRef<HexHash>;
inline ZfJSON::AsMap<ZfFieldTC::UInt32, HexMapProps>
  ZfJSON_Fmt(HexHash *);

using BoolHash =
  ZfMapTest<"ZfTest.JSON.BoolHash", ZmHashKV<MapKey, bool>>;
using BoolHashRef = ZmRef<BoolHash>;
inline ZfJSON::AsMap<ZfFieldTC::Bool> ZfJSON_Fmt(BoolHash *);

using StringHash = ZfMapTest<
  "ZfTest.JSON.StringHash", ZmHashKV<MapKey, TestText>>;
using StringHashRef = ZmRef<StringHash>;
inline ZfJSON::AsMap<ZfFieldTC::String> ZfJSON_Fmt(StringHash *);

using BytesHash = ZfMapTest<
  "ZfTest.JSON.BytesHash", ZmHashKV<MapKey, TestArray<uint8_t>>>;
using BytesHashRef = ZmRef<BytesHash>;
inline ZfJSON::AsMap<ZfFieldTC::Bytes> ZfJSON_Fmt(BytesHash *);

struct MapHolder {
  IntTreeRef map;
};
ZfStruct(, (MapHolder, JSON),
  (map, (Ctor<0>, Mutable),	UDT));

ZuAssert((ZuIsSame<IntHash::Key, MapKey>{}));
ZuAssert((ZuIsSame<IntHash::Val, int>{}));
ZuAssert(ZuTraits<IntHash::Key>::IsString);
ZuAssert((ZuIsSame<
  ZmHeapID_<IntHash>, ZuStringT<"ZfTest.JSON.IntHash">>{}));

struct UnionA { int foo; };
struct UnionB { int bar; };
ZfStruct(, (UnionA, JSON), (foo, (Ctor<0>, Mutable), Int32));
ZfStruct(, (UnionB, JSON), (bar, (Ctor<0>, Mutable), Int32));
struct UnionArray : public TestArray<int> {
  ZuDerive_(UnionArray, TestArray<int>)
  friend ZfJSON::AsArray<ZfFieldTC::Int32> ZfJSON_Fmt(UnionArray *);
};
struct UnionHolder {
  ZfJSON::Union<UnionA, UnionB, UnionArray, MapText>	u;
};
ZfStruct(, (UnionHolder, JSON), (u, (Ctor<0>, Mutable), UDT));

using JSONValue = ZfJSON::Union<>;
using JSONValueVec = TestArray<JSONValue>;
struct JSONValueReply { JSONValueVec items; };
ZfStruct(, (JSONValueReply, JSON), (items, (Required), UDTVec));

struct FormatFields {
  TestArray<uint8_t>	bytes;
  TestArray<ZuBox<int>>	values;
  ZuTime		time;
  uint32_t		flags = Flags::Bit1();
};

static constexpr ZuCSpan flagsPlus() { return "+"; }

ZfStruct(, (FormatFields, JSON),
  (bytes, (Name<"data">, BytesFmt<ZfFieldFmt::Base64URL>, Opt),		Bytes),
  (values, (JSON::String<ZuFmt::Right<9>>),				Int32Vec),
  (time, ((JSON::Unix<ZfJSON::MSec, 2>)),				Time),
  (flags, (Flags<Flags::Map>, JSON::Number<ZtFmt::Flags<flagsPlus>>),	UInt32));

static void fieldFormats()
{
  ZuTestScope(fieldFormats);
  const auto fields = ZfVFields<FormatFields>();
  FormatFields row;
  auto bytes = fields[0];
  ZuCheck(bytes->id == "bytes" && bytes->name == "data");
  ZuCheck(bytes->fmt->bytesFmt == ZfFieldFmt::Base64URL &&
    (bytes->props & ZfVFieldProp::Optional()));
  ZuCheck(bytes->fmt->omit && bytes->fmt->omit(&row));
  row.bytes.push(0);
  ZuCheck(!bytes->fmt->omit(&row));
  auto values = fields[1];
  ZuCheck(values->boxed && !(values->props & ZfVFieldProp::Optional()) &&
    values->fmt->numberString);
  ZuCheck(values->fmt->number.width() == 9);
  auto time = fields[2];
  ZuCheck(time->fmt->timeFmt == ZfFieldFmt::Unix);
  ZuCheck(time->fmt->timeUnit == ZfFieldFmt::MSec && time->fmt->timeNDP == 2);
  ZuCheck(fields[3]->fmt->flagsDelim == "+");

  auto plain = ZfVFields<Attrs>();
  ZuCheck(plain[0]->fmt == plain[1]->fmt);
  ZuCheck(plain[0]->save && !plain[ZfFieldIndex(Attrs, read)]->save);
  ZuCheck(plain[ZfFieldIndex(Attrs, readProps)]->save);
  auto prices = ZfSchema<Price, ZuFacet::Bah>::instance();
  ZuCheck(!prices->copyFn && !prices->moveFn);
  auto rendered = ZfSchema<Invoice, ZuFacet::Bah>::instance();
  Invoice input{new Price{17}, new Price{19}}, copy;
  TestText amounts;
  rendered->print(amounts, &input);
  ZuCheck(amounts == "{bid: {cents: 17}, ask: {cents: 19}}", log_(amounts));
  ZuCheck(rendered->scan(&copy, amounts) == int(amounts.length()));
  ZuCheck(copy.bid && copy.bid->value == 17 && copy.ask && copy.ask->value == 19);

  auto invoice = ZfVFields<Invoice>();
  Invoice empty;
  ZuCheck((invoice[0]->props & ZfVFieldProp::Optional()) && invoice[0]->fmt->omit(&empty));
  ZuCheck(!(invoice[1]->props & ZfVFieldProp::Optional()) && !invoice[1]->fmt->omit);

  using Fmt = ZtFmt::QuoteKeys<ZtFmt::Compact<ZtFmt::Flags<flagsPlus>>>;
  auto schema = ZfSchema<FormatFields>::instance();
  row.bytes[0] = 0xff;
  row.values.push(42);
  row.time = ZuTime{-1, 998750000};
  row.flags |= Flags::Bit2();
  TestText text, typed;
  schema->print(text, &row, Fmt{});
  ZfStructPrint::print<Fmt>(typed, row);
  ZuCheck(text == typed);
  ZuCheck(text == "{\"data\":_w,\"values\":[\"000000042\"],"
    "\"time\":-1.25,\"flags\":Bit1+Bit2}", log_(text));
  FormatFields restored;
  ZtVFmt scanFmt;
  scanFmt.flagsDelim = "+";
  ZuCheck(schema->scan(&restored, text, scanFmt) == int(text.length()));
  ZuCheck(restored.bytes == row.bytes && restored.values == row.values);
  ZuCheck(restored.time == row.time, log_(restored.time));
  ZuCheck(restored.flags == row.flags, log_(restored.flags));
  row.bytes.length(0);
  text.null();
  schema->print(text, &row, Fmt{});
  ZuCheck(!ZuCSpan{text}.match("{\"data\""));
}

static void facetProps()
{
  ZuTestScope(facetProps);
  auto native = ZfSchema<Attrs>::instance();
  auto facet = ZfSchema<Attrs, ZuFacet::FieldFlags>::instance();
  auto plain = native->fields[ZfFieldIndex(Attrs, plain)];
  ZuCheck(plain->name == "plain" && plain->name.data() == plain->id.data());
  ZuCheck(native->fields[ZfFieldIndex(Attrs, readProps)]->name == "readFn");
  ZuCheck(facet->fields[0]->id == "plain" && facet->fields[0]->name == "label");
  ZuCheck(facet->lookup("plain") == 0 && facet->lookup("label") == -1);
  auto coreRequired = native->fields[ZfFieldIndex(Attrs, required)];
  ZuCheck(facet->fields[1]->props == (coreRequired->props | ZfVFieldProp::Hidden()));
  ZuCheck(facet->fields[0]->props & ZfVFieldProp::Enum());
  Attrs row;
  row.plain = Values::Low;
  TestText text;
  facet->print(text, &row);
  ZuCheck(text == "{label: Low}");
  ZuCSpan input = "{plain:High}";
  ZuCheck(facet->scan(&row, input) == int(input.length()));
  ZuCheck(row.plain == Values::High);
}

static void schemas()
{
  ZuTestScope(schemas);
  using namespace ZfFieldTC;
  auto native = ZfSchema<Attrs>::instance();
  auto obj = static_cast<Attrs *>(native->alloc());
  constexpr unsigned i = ZfFieldIndex(Attrs, read);
  ZuCheck(native->lookup("read") == int(i));
  native->fields[i]->set.set<Int32>(obj, i, 7);
  ZuCheck(obj->read() == 3);
  native->free(obj);

  ZfTuple<Attrs> tuple;
  ZuCheck(tuple.schema == ZfSchema<ZfTuple<Attrs>>::instance());
  auto read = tuple.schema->fields[i];
  ZuCheck(read->props & ZfVFieldProp::Mutable());
  read->set.set<Int32>(&tuple, i, 7);
  ZuCheck(tuple.p<i>() == 7);

  ZfFactory child;
  auto nameType = child.addType(String);
  ZuCheck(!child.addField(nameType, {}));
  child.addField(nameType, "name");
  child.addField(child.addType(UInt128), "id");
  child.finish();
  ZuCheck(child.fields[0]->name == "name");
  ZuCheck(child.fields[0]->name.data() == child.fields[0]->id.data());
  ZfFactory parent;
  parent.addField(parent.addType(Int32), "a")->keys = 1;
  parent.addField(native->fields[i]->type, "b")->keys = 1 | (uint64_t(1)<<63);
  parent.addField(parent.addType(UDT, 0, {.udt = parent.addUDT(&child)}), "child");
  // Grow the type array after fields have captured both owned and compiled types.
  for (unsigned j = 0; j < 64; ++j) parent.addType(UInt64);
  ZuCheck(!parent.fields.length());
  parent.finish();
  ZuCheck(parent.lookup("child") == 2 && parent.lookup("missing") == -1);
  ZuCheck(parent.fields[0]->type->code == Int32);
  ZuCheck(parent.fields[1]->type == native->fields[i]->type);
  ZuCheck(parent.keyFields.length() == 64);
  ZuCheck(parent.keyFields[0].length() == 2 && !parent.keyFields[1].length());
  ZuCheck(parent.keyFields[63][0] == parent.fields[1]);

  auto row = static_cast<ZfVTuple *>(parent.alloc());
  ZuCheck(row->schema == &parent);
  auto fields = parent.fields;
  fields[0]->set.set<Int32>(row, 0, 12);
  fields[1]->set.set<Int32>(row, 1, 34);
  ZuCheck(fields[0]->get.get<Int32>(row, 0) == 12);
  ZuCheck(fields[1]->get.get<Int32>(row, 1) == 34);
  auto source = child.alloc();
  child.fields[0]->set.set<String>(source, 0, "test");
  child.fields[1]->set.set<UInt128>(source, 1, 56);
  fields[2]->set.set<UDT>(row, 2, source);
  child.free(source);
  auto nested = static_cast<const ZfVTuple *>(fields[2]->get.get<UDT>(row, 2));
  ZuCheck(nested == parent.ptr(row, 2) && nested->schema == &child);
  ZuCheck(!(reinterpret_cast<uintptr_t>(child.ptr(nested, 1)) % alignof(uint128_t)));
  ZuCheck(child.fields[0]->get.get<String>(nested, 0) == "test");
  ZuCheck(child.fields[1]->get.get<UInt128>(nested, 1) == 56);
  TestText text;
  parent.print(text, row, ZtVFmt{});
  ZuCheck(text == "{a: 12, b: 34, child: {name: \"test\", id: 56}}");
  parent.free(row);
}

struct RecordItem {
  int v = 0;
  friend ZfStructPrint ZuPrintType(RecordItem *);
};
ZfStruct(, RecordItem, (v,, Int32));
ZfStructImpl(RecordItem);

struct Record {
  int			id = 0;
  TestArray<RecordItem>	items;
  friend ZfStructPrint ZuPrintType(Record *);
};
ZfStruct(, Record,
  (id,,			Int32),
  (items, (Mutable),	UDTVec));
ZfStructImpl(Record);

struct RecordText {
  Record	record;
  TestText	text;
  int		hidden = -1;
  friend ZfStructPrint ZuPrintType(RecordText *);
};
ZfStruct(, RecordText,
  (record,,		UDT),
  (text,,		String),
  (hidden, (Hidden),	Int32));
ZfStructImpl(RecordText);

struct AppFmt : public ZtFmt::Default {
  static constexpr ZuCSpan UDTOpen() { return "<"; }
  static constexpr ZuCSpan UDTClose() { return ">"; }
  static constexpr ZuCSpan KeyDelim() { return "="; }
  static constexpr ZuCSpan KVDelim() { return ";"; }
  static constexpr ZuCSpan VecOpen() { return "("; }
  static constexpr ZuCSpan VecClose() { return ")"; }
  static constexpr ZuCSpan VecDelim() { return ";"; }
};

struct RuntimeFmt {
  ZuCSpan	udtOpen;
  ZuCSpan	udtClose;
  ZuCSpan	keyDelim;
  ZuCSpan	kvDelim;
  ZuCSpan	vecOpen;
  ZuCSpan	vecClose;
  ZuCSpan	vecDelim;

  operator ZtVFmt() const {
    ZtVFmt fmt;
    fmt.udtOpen = udtOpen;
    fmt.udtClose = udtClose;
    fmt.keyDelim = keyDelim;
    fmt.kvDelim = kvDelim;
    fmt.vecOpen = vecOpen;
    fmt.vecClose = vecClose;
    fmt.vecDelim = vecDelim;
    return fmt;
  }
};

struct GroupedFmt : public ZtFmt::Comma<> {
  static constexpr ZuCSpan KVDelim() { return ";"; }
};

struct GroupedRecord { int id = 0, count = 0; };
ZfStruct(, GroupedRecord,
  (id,,		Int32),
  (count,,	Int32));
ZfStructImpl(GroupedRecord);

struct CustomBody {
  template <typename Fmt> ZuCSpan fmt() const { return Fmt::FlagsDelim(); }

  template <typename S>
  friend decltype(auto) operator <<(S &s, const CustomBody &v) {
    return s << v.fmt<ZtFmt::Default>();
  }
};

struct CustomRecord { CustomBody body; };
ZfStruct(, CustomRecord, (body,, UDT));
ZfStructImpl(CustomRecord);

struct CustomFmt : public AppFmt {
  static constexpr ZuCSpan FlagsDelim() { return "+"; }
};

static bool checkRecord(const Record &row)
{
  return row.id == 7 && row.items.length() == 2 &&
    row.items[0].v == 1 && row.items[1].v == 2;
}

template <typename Fmt>
static void recordRoundTrip(const Record &src, const Fmt &fmt, ZuCSpan expected)
{
  ZuTestScope(recordRoundTrip);
  auto schema = ZfSchema<Record>::instance();
  TestText out;
  schema->print(out, &src, fmt);
  ZuCheck(out == expected);

  Record dst;
  ZuCheck(schema->scan(&dst, out, fmt) == int(out.length()));
  ZuCheck(checkRecord(dst));
  TestText again;
  schema->print(again, &dst, fmt);
  ZuCheck(again == expected);
}

static void records()
{
  ZuTestScope(records);
  Record src{7, {{1}, {2}}};
  constexpr char deflt[] = "{id: 7, items: [{v: 1}, {v: 2}]}";
  constexpr char compact[] = "{id:7,items:[{v:1},{v:2}]}";
  constexpr char app[] = "<id= 7; items= (<v= 1>; <v= 2>)>";
  const RuntimeFmt runtime{"(", ")", "=>", ";;", "[", "]", "|"};
  const RuntimeFmt multi{"<{", "}>", "::", "&&", "<<", ">>", "**"};

  TestText direct;
  ZfStructPrint::print<AppFmt>(direct, src);
  ZuCheck(direct == app);
  direct.null();
  ZfStructPrint::print<ZtFmt::Compact<>>(direct, src);
  ZuCheck(direct == compact);
  direct.null();
  direct << src;
  ZuCheck(direct == deflt);
  direct.null();
  ZfStructPrint::print<CustomFmt>(direct, CustomRecord{});
  ZuCheck(direct == "<body= <+>>");

  ZuTestCall(recordRoundTrip, src, AppFmt{}, app);
  ZuTestCall(recordRoundTrip, src, runtime, "(id=> 7;; items=> [(v=> 1)| (v=> 2)])");
  ZuTestCall(recordRoundTrip, src, multi, "<{id:: 7&& items:: <<<{v:: 1}>** <{v:: 2}>>>}>");
  ZuTestCall(recordRoundTrip, src, ZtVFmt{}, deflt);
  ZuTestCall(recordRoundTrip, src, ZtFmt::Compact<>{}, compact);
  ZtVFmt compactRuntime = runtime;
  compactRuntime.compact = true;
  ZuTestCall(recordRoundTrip, src, compactRuntime, "(id=>7;;items=>[(v=>1)|(v=>2)])");

  auto schema = ZfSchema<RecordText>::instance();
  RecordText quoted{src, "é,=>;;\"\\[)}", 47};
  TestText out;
  schema->print(out, &quoted, runtime);
  ZuCheck(out == "(record=> (id=> 7;; items=> [(v=> 1)| (v=> 2)]);; "
    "text=> \"é,=>;;\\\"\\\\[)}\")");

  TestText joined;
  joined << " \t" << out << out;
  RecordText dst;
  int n = schema->scan(&dst, joined, runtime);
  ZuCheck(n == int(out.length() + 2));
  ZuCheck(checkRecord(dst.record));
  ZuCheck(dst.text == quoted.text && dst.hidden == -1);
  ZuCSpan remaining{joined};
  remaining.offset(out.length() + 2);
  RecordText second;
  ZuCheck(schema->scan(&second, remaining, runtime) == int(out.length()));
  ZuCheck(checkRecord(second.record));
  ZuCheck(second.text == quoted.text);
  TestText again;
  schema->print(again, &dst, runtime);
  ZuCheck(again == out);

  auto record = ZfSchema<Record>::instance();
  Record next;
  ZuCheck(record->scan(&next, "  {id:7}{id:8}", ZtVFmt{}) == 8);
  ZuCheck(next.id == 7);
  ZuCheck(record->scan(&next, "{id:1}", AppFmt{}) < 0 && next.id == 7);
  ZuCheck(record->scan(&next, "id:1", ZtVFmt{}) < 0 && next.id == 7);

  auto emptySchema = ZfSchema<Empty>::instance();
  Empty empty;
  out.null();
  emptySchema->print(out, &empty, multi);
  ZuCheck(out == "<{}>");
  ZuCheck(emptySchema->scan(&empty, out, multi) == 4);

  auto groupSchema = ZfSchema<GroupedRecord>::instance();
  GroupedRecord grouped{1234567, 2}, groupCopy;
  out.null();
  groupSchema->print(out, &grouped, GroupedFmt{});
  ZuCheck(out == "{id: 1,234,567; count: 2}");
  ZuCheck(groupSchema->scan(&groupCopy, out, GroupedFmt{}) == int(out.length()));
  ZuCheck(groupCopy.id == grouped.id && groupCopy.count == grouped.count);
}

static void recordScopes()
{
  ZuTestScopeRT(recordScopes);
  auto schema = ZfSchema<Record>::instance();
  const RuntimeFmt fmt{"<{", "}>", "::", "&&", "<<", ">>", "**"};
  constexpr char text[] = "<{id::7}>trailing";
  ZuAssert(ZfStruct_::Scan::recordLimit(INT_MAX) == INT_MAX);
  ZuAssert(ZfStruct_::Scan::recordLimit(uint64_t{INT_MAX} + 1) == INT_MAX);

  Record dst;
  enum { end = sizeof("<{id::7}>") - 1 };
  ZuCheckRT(schema->scan(&dst, {text, end}, fmt) == end && dst.id == 7);
  dst.id = 2;
  ZuCheckRT(schema->scan(&dst, {text, end - 1}, fmt) < 0 && dst.id == 2);
  for (auto malformed : {"{id:7,unknown:{{]}}}", "{id:7,unknown:{[{}}}}",
      "{id:7,items:[{v:1}, {v:2}]"})
    ZuCheckRT(schema->scan(&dst, malformed, ZtVFmt{}) < 0 &&
      dst.id == 2 && !dst.items.length());

  constexpr char escaped[] = "{unknown:\\[\\}\\\",id:7}";
  ZuCheckRT(schema->scan(&dst, escaped, ZtVFmt{}) == int(sizeof(escaped) - 1));
  ZuCheckRT(dst.id == 7);
  dst.id = 2;

  for (bool mixed : {false, true}) {
    for (unsigned depth : {128U, 129U}) {
      TestText nested{"{id:7,unknown:"};
      for (unsigned i = 1; i < depth; ++i) nested << (mixed && (i & 1) ? '[' : '{');
      for (unsigned i = depth - 1; i; --i) nested << (mixed && (i & 1) ? ']' : '}');
      nested << '}';
      int n = schema->scan(&dst, nested, ZtVFmt{});
      if (depth == 128)
	ZuCheckRT(n == int(nested.length()) && dst.id == 7);
      else
	ZuCheckRT(n < 0 && dst.id == 2);
      dst.id = 2;
    }
  }

  TestText siblings{"{unknown:\""};
  for (unsigned i = 0; i < 129; ++i) siblings << "{[";
  siblings << "\",items:[";
  for (unsigned i = 0; i < 129; ++i) {
    if (i) siblings << ',';
    siblings << "{v:" << i << '}';
  }
  siblings << "],id:7}";
  ZuCheckRT(schema->scan(&dst, siblings, ZtVFmt{}) == int(siblings.length()));
  ZuCheckRT(dst.id == 7 && dst.items.length() == 129);
  if (dst.items.length() == 129)
    for (unsigned i = 0; i < 129; ++i) ZuCheckRT(dst.items[i].v == int(i));
}

struct ScanChild {
  int		a_ = 1, b_ = 2;
  int		hidden = 3;
  int		aWrites = 0, bWrites = 0;
  inline static unsigned copies = 0;

  ScanChild() = default;
  ScanChild(const ScanChild &v) { *this = v; }
  ScanChild &operator =(const ScanChild &v) {
    ++copies;
    a_ = v.a_;
    b_ = v.b_;
    hidden = v.hidden;
    aWrites = v.aWrites;
    bWrites = v.bWrites;
    return *this;
  }
  int a() const { return a_; }
  void a(int v) { a_ = v; ++aWrites; }
  int b() const { return b_; }
  void b(int v) { b_ = v; ++bWrites; }

  friend ZfStructPrint ZuPrintType(ScanChild *);
};
ZfStruct(, ScanChild,
  ((a, Fn),,		Int32),
  ((b, Fn),,		Int32),
  (hidden, (Hidden),	Int32));
ZfStructImpl(ScanChild);

struct ScanParent {
  ScanChild	child_;
  ScanChild	readonly;
  ScanChild	value_;
  unsigned	wholeWrites = 0;

  const ScanChild &child() const { return child_; }
  void child(const ScanChild &v) { child_ = v; ++wholeWrites; }
  ScanChild value() const { return value_; }
  void value(const ScanChild &v) { value_ = v; ++wholeWrites; }
};
ZfStruct(, ScanParent,
  ((child, Fn),,		UDT),
  ((readonly, Rd),,		UDT),
  ((value, Fn),,		UDT));
ZfStructImpl(ScanParent);

static void scanInPlace()
{
  ZuTestScope(scanInPlace);
  ScanParent dst;
  auto schema = ZfSchema<ScanParent>::instance();
  auto child = schema->fields[0];
  auto address = child->get.get<ZfFieldTC::UDT>(&dst, 0);
  ZuCheck(address == &dst.child_);

  ScanChild::copies = 0;
  ZuCSpan partial = "{child:{a:7},readonly:{a:8},value:{a:9}}";
  ZuCheck(schema->scan(&dst, partial, ZtVFmt{}) == int(partial.length()));
  ZuCheck(child->get.get<ZfFieldTC::UDT>(&dst, 0) == address);
  ZuCheck(dst.child_.a() == 7 && dst.child_.b() == 2 && dst.child_.hidden == 3);
  ZuCheck(dst.child_.aWrites == 1 && dst.child_.bWrites == 0);
  ZuCheck(dst.readonly.a() == 1 && dst.readonly.aWrites == 0);
  ZuCheck(dst.value_.a() == 1 && dst.value_.aWrites == 0);
  ZuCheck(dst.wholeWrites == 0 && ScanChild::copies == 0);

  ZuCSpan empty = "{child:{}}";
  ZuCheck(schema->scan(&dst, empty, ZtVFmt{}) == int(empty.length()));
  ZuCheck(dst.child_.a() == 7 && dst.child_.b() == 2 && dst.child_.hidden == 3);
  ZuCheck(dst.child_.aWrites == 1 && dst.child_.bWrites == 0);
  ZuCheck(dst.wholeWrites == 0 && ScanChild::copies == 0);
}

struct JSONWideNumbers {
  ZuDecimal	quoted;
  ZuDecimal	number;
};

ZfStruct(, (JSONWideNumbers, JSON),
  (quoted, (Ctor<0>, JSON::String<>),	Decimal),
  (number, (Ctor<1>),			Decimal));

static void wideNumbers()
{
  ZuTestScope(wideNumbers);
  auto max = ZfJSON::eov_Decimal("99999999999999999999999999999999999999e-18");
  ZuCheck(max.p<1>().value == ZuDecimal::maximum());
  auto min = ZfJSON::eov_Decimal("-99999999999999999999.999999999999999999");
  ZuCheck(min.p<1>().value == ZuDecimal::minimum());
  auto overflow = ZfJSON::eov_Decimal("100000000000000000000");
  ZuCheck(overflow.p<0>() < 0 && !*overflow.p<1>());
  auto lastDigit = ZfJSON::eov_Decimal("0.00000000000000000001e2");
  ZuCheck(lastDigit.p<1>().value == 1);
  auto subUnit = ZfJSON::eov_Decimal("0.00000000000000000001e1");
  ZuCheck(subUnit.p<1>().value == 0);
  auto longCoefficient = ZfJSON::eov_Decimal("999999999999999999999999999999999999990e-19");
  ZuCheck(longCoefficient.p<1>().value == ZuDecimal::maximum());
  auto zero = ZfJSON::eov_Decimal("0e99999999999999999999999999");
  ZuCheck(zero.p<1>().value == 0);

  auto integer = ZfJSON::eov_Scaled("340282366920938463463374607431768211454",
    0, ZuCmp<uint128_t>::maximum(), 0);
  ZuCheck(integer.p<1>() == ZuCmp<uint128_t>::maximum());
  auto unsignedNegative = ZfJSON::eov_Scaled("-1", 0, ZuCmp<uint128_t>::maximum(), 0);
  ZuCheck(unsignedNegative.p<0>() < 0);
  auto narrowOverflow = ZfJSON::eov_Scaled("2.56e2", 0, ZuCmp<uint8_t>::maximum(), 0);
  ZuCheck(narrowOverflow.p<0>() < 0);

  char input[] = "{\"quoted\":\"1e19\",\"number\":0.00000000000000000001e2}";
  auto parsed = ZfJSON::scan(input);
  auto values = ZfJSON::handler<JSONWideNumbers>((*parsed.p<1>())[0]).ctor();
  ZuCheck(values.quoted == ZuDecimal{"10000000000000000000"});
  ZuCheck(values.number.value == 1);

  auto nullTimestamp = ZfJSON::loadUnixTime<ZuTime, ZfJSON::MSec>("NaN");
  ZuCheck(!*nullTimestamp);
  auto overflowTime = ZfJSON::loadUnixTime<ZuTime, ZfJSON::Sec>("1e19");
  ZuCheck(!*overflowTime);
  auto overflowDate = ZfJSON::loadUnixTime<ZuDateTime, ZfJSON::Sec>("1e18");
  ZuCheck(!*overflowDate);
  auto milli = ZfJSON::loadUnixTime<ZuTime, ZfJSON::MSec>("-1.25");
  ZuCheck(milli.sec() == -1 && milli.nsec() == 998750000);
  auto nano = ZfJSON::loadUnixTime<ZuTime, ZfJSON::NSec>("9223372036854775807999999999");
  ZuCheck(nano.sec() == INT64_MAX && nano.nsec() == 999999999);
}

static void codeLayout()
{
  ZuTestScopeRT(codeLayout);
  using namespace ZfFieldTC;
  constexpr unsigned codes[] = {
    CString, String, Bytes, Bool, Int8, UInt8, Int16, UInt16, Int32, UInt32,
    Int64, UInt64, Int128, UInt128, Float, Decimal, Time, DateTime, UDT,
    CStringVec, StringVec, BytesVec, Int8Vec, UInt8Vec, Int16Vec, UInt16Vec,
    Int32Vec, UInt32Vec, Int64Vec, UInt64Vec, Int128Vec, UInt128Vec, FloatVec,
    DecimalVec, TimeVec, DateTimeVec, UDTVec, BoolVec};
  ZuAssert(sizeof(codes) / sizeof(*codes) == N);
  ZuAssert(UDTVec == DateTimeVec + 1);
  ZuAssert(Elem<UDTVec>{} == UDT);

  ZfFactory child, row;
  child.finish();
  ZfVFieldType::Info udt{.udt = row.addUDT(&child)};
  for (unsigned i = 0; i < N; ++i) {
    ZuCheckRT(codes[i] == i);
    auto type = i == UDT || i == UDTVec ? row.addType(i, 0, udt) : row.addType(i);
    TestText id;
    id << i;
    auto field = row.addField(type, id);
    ZuCheckRT(field);
    if (!field) return;
  }
  row.finish();
  auto tuple = static_cast<ZfVTuple *>(row.alloc());
  for (unsigned i = 0; i < N; ++i) {
    auto field = row.fields[i];
    ZuSwitch::dispatch<N>(i, [field](auto code) {
      auto value = field->constant.get<code>(ZfVField::cget(ZfVFieldConstant::Deflt), 0);
      if constexpr (IsVec<code>{})
	ZuCheckRT(!value.length());
      else
	static_cast<void>(value);
    });
    if (i == UDT) {
      ZuCheckRT(!sizeof_(i) && !alignof_(i));
    } else {
      auto align = alignof_(i);
      ZuCheckRT(align && sizeof_(i));
      if (align) ZuCheckRT(!(reinterpret_cast<uintptr_t>(row.ptr(tuple, i)) % align));
    }
  }
  ZuCheckRT(sizeof_(UDTVec) == sizeof(VType<UDTVec>));
  ZuCheckRT(alignof_(UDTVec) == alignof(VType<UDTVec>));
  row.free(tuple);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(inheritance);
  ZuTestCall(derivedFacets);
  ZuTestCall(fieldFormats);
  ZuTestCall(facetProps);
  ZuTestCall(schemas);
  ZuTestCall(records);
  ZuTestCall(recordScopes);
  ZuTestCall(scanInPlace);
  ZuTestCall(codeLayout);
  ZuTestCall(wideNumbers);
  {
    TestText json;
    ZfJSON::AsObject::Handler<FieldBase, ZuFacet::NoFields>::save<ZfFieldFilter::Save>(
      json, FieldBase{9});
    ZuCheck(json == "{}");
  }

  {
    Attrs o;
    auto fields = ZfVFields<Attrs>();
    ZuCheck(fields.length() == 11);
    ZuCheck(ZuCSpan{fields[0]->id} == "plain");
    ZuCheck(ZuCSpan{fields[10]->id} == "lambdaRd");
    ZuCheck(!fields[0]->props);
    ZuCheck(fields[1]->props & ZfVFieldProp::Required());
    ZuCheck(ZfField(Attrs, read)::get(o) == 3);
    ZuCheck(ZfField(Attrs, readProps)::get(o) == 3);
    ZfField(Attrs, fn)::set(o, 4);
    ZuCheck(o.value == 4);
    ZfField(Attrs, alias)::set(o, 5);
    ZuCheck(ZfField(Attrs, aliasRd)::get(o) == 5);
    ZfField(Attrs, aliasFn)::set(o, 6);
    ZuCheck(ZfField(Attrs, aliasRdFn)::get(o) == 6);
    ZfField(Attrs, lambda)::set(o, 7);
    ZuCheck(ZfField(Attrs, lambdaRd)::get(o) == 7);
    TestText json;
    ZfJSON::save(json, o);
    log("accessors JSON: ", json);
    ZuCheck(json ==
      "{\"plain\":1,\"required\":2,\"fn\":7,\"readFn\":7,"
      "\"alias\":7,\"aliasFn\":7,\"lambda\":7}");
  }

  {
    ZuCSpan value{"éX中Y🎵Z\n\1\"\\/"};
    TestText escaped;
    ZfJSON::quote(escaped, value);
    ZuCheck(escaped == "\"\\u00e9X\\u4e2dY\\ud83c\\udfb5Z\\n\\u0001\\\"\\\\/\"");
    escaped.null();
    ZfJSON::quote(escaped, ZuCSpan{"\0\x1f", 2});
    ZuCheck(escaped == "\"\\u0000\\u001f\"");
  }

  {
    char source[] = "{\"items\":[{\"id\":\"1\",\"name\":\"zum\"}]}";
    auto parsed = ZfJSON::scan(source);
    ZuCheck(parsed.p<0>() == sizeof(source) - 1 && parsed.p<1>() &&
      parsed.p<1>()->has<ZfJSON::AnyNode::Array>());
    auto &roots = parsed.p<1>()->data<ZfJSON::AnyNode::Array>();
    auto valueHandler = ZfJSON::handler<JSONValueReply>(roots[0]);
    ZuCheck(roots.length() == 1 && valueHandler.valid);
    JSONValueVec values;
    values.push(JSONValue{static_cast<const ZfJSON::AnyNode *>(roots[0].ptr())});
    TestText encoded;
    ZfJSON::save(encoded, JSONValueReply{ZuMv(values)});
    ZuCheck(encoded ==
      "{\"items\":[{\"items\":[{\"id\":\"1\",\"name\":\"zum\"}]}]}");

    char first[] = "{\"kty\":\"EC\",\"kid\":\"one\"}";
    char second[] = "{\"kty\":\"EC\",\"kid\":\"two\"}";
    auto firstParsed = ZfJSON::scan(first);
    auto secondParsed = ZfJSON::scan(second);
    JSONValueVec jwks;
    jwks.push(JSONValue{static_cast<const ZfJSON::AnyNode *>(
      (*firstParsed.p<1>())[0].ptr())});
    jwks.push(JSONValue{static_cast<const ZfJSON::AnyNode *>(
      (*secondParsed.p<1>())[0].ptr())});
    encoded.length_(0);
    ZfJSON::save(encoded, JSONValueReply{ZuMv(jwks)});
    ZuCheck(encoded == "{\"items\":[{\"kty\":\"EC\",\"kid\":\"one\"},"
      "{\"kty\":\"EC\",\"kid\":\"two\"}]}");

    char duplicate[] = "{\"id\":1,\"id\":2}";
    auto duplicateParsed = ZfJSON::scan(duplicate);
    auto duplicateHandler = ZfJSON::handler<Foo>(
      (*duplicateParsed.p<1>())[0]);
    ZuCheck(duplicateParsed.p<1>() && !duplicateHandler.valid);
    char unknown[] = "{\"id\":1,\"unknown\":1,\"unknown\":2}";
    auto unknownParsed = ZfJSON::scan(unknown);
    ZuCheck(unknownParsed.p<1>() && ZfJSON::handler<Foo>(
      (*unknownParsed.p<1>())[0]).valid);
  }

  using Fields = ZuFields<Foo>;

  ZuCheck(Fields::N > 0);

  ZtVFmt fmt;
  ZfVFieldSpan fields{ZfVFields<Foo>()};
  ZuCheck(fields.length() > 0);
  ZuCheck(ZfVFieldMatcher<Foo>()("int_") == ZfFieldIndex(Foo, int_));
  ZuCheck(ZfVFieldMatcher<Foo>()("int_ranged.x") ==
      ZfFieldIndex(Foo, int_ranged));
  ZuCheck(ZfVFieldMatcher<Foo>()("unknown") < 0);
  ZuCheck((ZfVFieldMatcher<Foo, ZuFacet::Bah>()("int_") ==
      ZuTypeIndex<ZfField(Foo_Bah, int_), ZuFields<Foo, ZuFacet::Bah>>{}));
  ZuCheck(ZfVFieldMatcher<Empty>()("unknown") < 0);
  ZuCheck(ZfVFieldMatcher<FieldBase>()("value") == 0);
  ZuCheck(ZfVFieldMatcher<FieldDerived>() == ZfVFieldMatcher<FieldBase>());
  ZuCheck(ZfVFieldMatcher<FieldShim>()("value") == 0);
  ZuCheck(ZfVFieldMatcher<Plain>()("value") == 0);
  ZuCheck(ZfVFieldMatcher<Plain>()("unknown") < 0);
  ZuCheck(ZfVFieldMatcher<FieldLookup::Untagged>()("value") < 0);
  ZuCheck((ZfVFieldMatcher<FieldBase, ZuFacet::Bah>()("value") < 0));
  ZuCheck(ZfVFields<FieldShim>().length() == 1);

  {
    auto intField = fields[ZfFieldIndex(Foo, int_)];
    constexpr unsigned intIndex = ZfFieldIndex(Foo, int_ranged);
    auto intRangeField = fields[intIndex];
    constexpr unsigned floatIndex = ZfFieldIndex(Foo, float_ranged);
    auto floatRangeField = fields[floatIndex];
    ZuCheck(!(intField->props & ZfVFieldProp::Range()));
    ZuCheck(intRangeField->props & ZfVFieldProp::Range());
    ZuCheck(floatRangeField->props & ZfVFieldProp::Range());
    ZuCheck(!(intRangeField->type->props & ZfVFieldProp::Range()));
    ZuCheck(intRangeField->constant.get<ZfFieldTC::Int32>(
	ZfVField::cget(ZfVFieldConstant::Minimum), intIndex) == 0);
    ZuCheck(intRangeField->constant.get<ZfFieldTC::Int32>(
	ZfVField::cget(ZfVFieldConstant::Maximum), intIndex) == 100);
    ZuCheck(floatRangeField->constant.get<ZfFieldTC::Float>(
	ZfVField::cget(ZfVFieldConstant::Minimum), floatIndex) == 0.0);
    ZuCheck(floatRangeField->constant.get<ZfFieldTC::Float>(
	ZfVField::cget(ZfVFieldConstant::Maximum), floatIndex) == 1.0);
  }

  auto vprint = [&fmt, fields](auto &s, unsigned i, int constant) {
    const auto &field = *fields[i];
    using namespace ZfFieldTC;
    ZuSwitch::dispatch<ZfFieldTC::N>(field.type->code,
	[&s, i, constant, &field, &fmt](auto Code) {
      field.constant.print<Code>(s, ZfVField::cget(constant), i, &field, fmt);
    });
  };

  if (verbose) {
    std::cerr << "Foo schema (compile-time)\n";
    ZuUnroll::all<Fields>([]<typename Field>() {
      std::cerr << "  " << Field::id()
	<< ' ' << ZfFieldTC::name(Field::Type::Code)
	<< " deflt=" << typename Field::Type::template Print<>{Field::deflt()}
	<< MinMax<Field>{}
	<< (Field::Type::Code == ZfFieldTC::Bytes ? "" : "\n");
    });
    std::cerr << '\n';

    std::cerr << "Foo schema (run-time)\n";
    for (unsigned i = 0, n = fields.length(); i < n; i++) {
      std::cerr << "  " << fields[i]->id;
      auto type = fields[i]->type;
      std::cerr << ' ' << ZfFieldTC::name(type->code);
      if (type->code == ZfFieldTC::UDT) {
	std::cerr << " udt=" << ZmDemangle_{type->info.udt->info->name()};
      } else if (type->props & ZfVFieldProp::Enum()) {
	std::cerr << " enum=" << type->info.enum_->id();
      } else if (type->props & ZfVFieldProp::Flags()) {
	std::cerr << " flags=" << type->info.flags->id();
      }
      std::cerr << " deflt=";
      vprint(std::cerr, i, ZfVFieldConstant::Deflt);
      using namespace ZfFieldTC;
      switch (type->code) {
	case Int32:
	case UInt32:
	case Float:
	case Decimal:
	  std::cerr << " minimum=";
	  vprint(std::cerr, i, ZfVFieldConstant::Minimum);
	  std::cerr << " maximum=";
	  vprint(std::cerr, i, ZfVFieldConstant::Maximum);
	  break;
	case Bytes:
	  continue;
      }
      std::cerr << '\n';
    }
    std::cerr << '\n';
  }

  {
    Foo foo;

    char cow[] = "{ id : \"\\ud83d\\uDC04\" }";
    auto scan = ZfJSON::scan(cow);
    ZuCheck(scan.p<0>() >= 0);
    if (scan.p<0>() < 0) return 1;
    using Handler = ZfJSON::As<Foo>::template Handler<Foo, ZuFacet::JSON>;
    ZuCheck((Handler::UpdFields::N));
    auto handler = ZfJSON::handler<Foo, ZuFacet::JSON>((*scan.p<1>())[0]);
    ZuCheck(handler.valid);
    handler.update(foo);

    foo.bytesVec = { "xxx", "yyyy", "zzzzz" };

    print<ZuFields_JSON<Foo>>(foo);
    if (verbose) std::cerr << '\n';

    TestText out;
    out << foo;
    ZuCheck(out == "{string: \"\", bytes: , id: \"\xf0\x9f\x90\x84\", int_: 0, "
      "int_ranged: 42, hex: deadbeef, enum_: Normal, daFlags: Bit1, float_: nan, "
      "float_ranged: 0.42, fixed: nan, decimal: nan, time_: , "
      "nested: {i1: 0, i2: 0}, bytesVec: [eHh4, eXl5eQ==, enp6eno=]}");
  }

  {
    Foo foo;

    foo.bytesVec = { "x\xffxx", "y\x80yyy", "z\x00zzzz" };
    foo.time_ = Zm::now();

    TestText json, json2, json3;

    ZfJSON::save<ZuFacet::Bah>(json, foo);

    json2 = json;

    auto scan = ZfJSON::scan(json); // mutates json (unquotes strings, etc.)
    ZuCheck(scan.p<0>() >= 0);
    if (scan.p<0>() < 0) return 1;

    auto handler = ZfJSON::handler<Foo, ZuFacet::Bah>((*scan.p<1>())[0]);
    ZuCheck(handler.valid);
    auto bar = handler.ctor();

    ZfJSON::save<ZuFacet::Bah>(json3, bar);

    log("JSON: ", json2);

    ZuCheck(json2 == json3);
  }

  {
    // malformed input should be rejected
    char bad[] = "{ id : \"x\" ";
    auto scan = ZfJSON::scan(bad);
    ZuCheck(scan.p<0>() < 0);
  }

  {
    char first[] = "{\"id\":\"one\"}";
    char second[] = "{\"id\":\"two\"}";
    auto scan = ZfJSON::scan(first);
    ZuCheck(scan.p<0>() == sizeof(first) - 1);
    auto next = ZfJSON::scan(ZuMv(scan.p<1>()), second);
    ZuCheck(next.p<0>() == sizeof(second) - 1);
    ZuCheck(next.p<1>()->data<ZfJSON::NodeArray>().length() == 2);
    auto oneHandler = ZfJSON::handler<Foo>((*next.p<1>())[0]);
    auto twoHandler = ZfJSON::handler<Foo>((*next.p<1>())[1]);
    ZuCheck(oneHandler.valid && twoHandler.valid);
    auto one = oneHandler.ctor();
    auto two = twoHandler.ctor();
    ZuCheck(one.id == "one");
    ZuCheck(two.id == "two");
  }

  {
    char wrong_[] = "{\"nested\":42}";
    auto wrongScan = ZfJSON::scan(wrong_);
    ZuCheck(wrongScan.p<0>() >= 0);
    auto wrongHandler = ZfJSON::handler<Foo>((*wrongScan.p<1>())[0]);
    ZuCheck(wrongHandler.valid);
    auto wrong = wrongHandler.ctor();

    char null_[] = "{\"nested\":null}";
    auto nullScan = ZfJSON::scan(null_);
    ZuCheck(nullScan.p<0>() >= 0);
    auto nullHandler = ZfJSON::handler<Foo>((*nullScan.p<1>())[0]);
    ZuCheck(nullHandler.valid);
    auto null = nullHandler.ctor();

    ZuCheck(wrong.nested.i1 == null.nested.i1);
    ZuCheck(wrong.nested.i2 == null.nested.i2);

    char object_[] = "{\"nested\":{}}";
    auto objectScan = ZfJSON::scan(object_);
    ZuCheck(objectScan.p<0>() >= 0);
    auto objectHandler = ZfJSON::handler<Foo>((*objectScan.p<1>())[0]);
    ZuCheck(objectHandler.valid);
    auto object = objectHandler.ctor();
    ZuCheck(object.nested.i1 == ZuCmp<int>::null());
    ZuCheck(object.nested.i2 == ZuCmp<int>::null());
  }

  {
    char unknown_[] = "{\"int_ranged-junk\":99}";
    auto unknownScan = ZfJSON::scan(unknown_);
    ZuCheck(unknownScan.p<0>() >= 0);
    auto unknownHandler = ZfJSON::handler<Foo>((*unknownScan.p<1>())[0]);
    ZuCheck(unknownHandler.valid);
    auto unknown = unknownHandler.ctor();
    ZuCheck(unknown.int_ranged == 42);

    char minimum_[] = "{\"int_ranged\":0}";
    auto minimumScan = ZfJSON::scan(minimum_);
    ZuCheck(minimumScan.p<0>() >= 0);
    auto minimumHandler = ZfJSON::handler<Foo>((*minimumScan.p<1>())[0]);
    ZuCheck(minimumHandler.valid);
    auto minimum = minimumHandler.ctor();
    ZuCheck(minimum.int_ranged == 0);

    char maximum_[] = "{\"int_ranged\":\"100tail\"}";
    auto maximumScan = ZfJSON::scan(maximum_);
    ZuCheck(maximumScan.p<0>() >= 0);
    auto maximumHandler = ZfJSON::handler<Foo>((*maximumScan.p<1>())[0]);
    ZuCheck(maximumHandler.valid);
    auto maximum = maximumHandler.ctor();
    ZuCheck(maximum.int_ranged == 100);

    char below_[] = "{\"int_ranged\":-1}";
    auto belowScan = ZfJSON::scan(below_);
    ZuCheck(belowScan.p<0>() >= 0);
    auto belowHandler = ZfJSON::handler<Foo>((*belowScan.p<1>())[0]);
    ZuCheck(belowHandler.valid);
    auto below = belowHandler.ctor();
    ZuCheck(below.int_ranged == ZuCmp<int>::null());

    char above_[] = "{\"int_ranged\":\"101\"}";
    auto aboveScan = ZfJSON::scan(above_);
    ZuCheck(aboveScan.p<0>() >= 0);
    auto aboveHandler = ZfJSON::handler<Foo>((*aboveScan.p<1>())[0]);
    ZuCheck(aboveHandler.valid);
    auto above = aboveHandler.ctor();
    ZuCheck(above.int_ranged == ZuCmp<int>::null());
  }

  {
    char outside_[] =
      "{\"float_ranged\":1.1,\"fixed\":\"-0.1\",\"decimal\":1.1}";
    auto scan = ZfJSON::scan(outside_);
    ZuCheck(scan.p<0>() >= 0);
    auto outsideHandler = ZfJSON::handler<Foo>((*scan.p<1>())[0]);
    ZuCheck(outsideHandler.valid);
    auto outside = outsideHandler.ctor();
    ZuCheck(ZuCmp<double>::null(outside.float_ranged));
    ZuCheck(ZuCmp<ZuDecimal>::null(outside.fixed));
    ZuCheck(ZuCmp<ZuDecimal>::null(outside.decimal));
  }

  {
    // missing fields should preserve defaults on update
    Foo foo;
    char partial[] = "{\"int_\":7}";
    auto scan = ZfJSON::scan(partial);
    ZuCheck(scan.p<0>() >= 0);
    if (scan.p<0>() >= 0) {
      auto handler = ZfJSON::handler<Foo, ZuFacet::JSON>((*scan.p<1>())[0]);
      ZuCheck(handler.valid);
      handler.update(foo);
      ZuCheck(foo.int_ == 0);
      ZuCheck(foo.int_ranged == 42);
      ZuCheck(foo.enum_ == Values::Normal);
    }
  }

  {
    char missing_[] = "{\"kept\":5}";
    auto missingScan = ZfJSON::scan(missing_);
    const auto &missing = (*missingScan.p<1>())[0];
    auto missingHandler = ZfJSON::handler<JSONUpdate>(missing);
    ZuCheck(missingHandler.valid);
    auto missingValue = missingHandler.ctor();
    ZuCheck(ZuNull(missingValue.required));
    ZuCheck(missingValue.kept == 5);
    ZuCheck(missingValue.reset == 3);

    JSONUpdate loaded{1, 2, 8};
    missingHandler.load(loaded);
    ZuCheck(loaded.required == 1);
    ZuCheck(loaded.kept == 5);
    ZuCheck(loaded.reset == 3);

    loaded.reset = 8;
    char update_[] = "{\"required\":4}";
    auto updateScan = ZfJSON::scan(update_);
    auto updateHandler = ZfJSON::handler<JSONUpdate>((*updateScan.p<1>())[0]);
    ZuCheck(updateHandler.valid);
    updateHandler.update(loaded);
    ZuCheck(loaded.required == 4);
    ZuCheck(loaded.kept == 5);
    ZuCheck(loaded.reset == 3);

    char reset_[] = "{\"reset\":6}";
    auto resetScan = ZfJSON::scan(reset_);
    auto resetHandler = ZfJSON::handler<JSONUpdate>((*resetScan.p<1>())[0]);
    ZuCheck(resetHandler.valid);
    resetHandler.update(loaded);
    ZuCheck(loaded.required == 4);
    ZuCheck(loaded.kept == 5);
    ZuCheck(loaded.reset == 6);
  }

  {
    Invoice invoice;
    TestText json;
    ZfJSON::save(json, invoice);
    ZuCheck(json == "{\"ask\":null}");

    char input[] = "{\"bid\":{\"cents\":42},\"ask\":null}";
    auto parsed = ZfJSON::scan(input);
    auto handler = ZfJSON::handler<Invoice, ZuFacet::Bah>((*parsed.p<1>())[0]);
    ZuCheck(handler.valid);
    auto constructed = handler.ctor();
    ZuCheck(constructed.bid && constructed.bid->value == 42 && !constructed.ask);

    invoice.ask = new Price{7};
    handler.load(invoice);
    ZuCheck(invoice.bid && invoice.bid->value == 42 && !invoice.ask);
    invoice.bid = new Price{12};
    invoice.ask = new Price{7};
    handler.update(invoice);
    ZuCheck(invoice.bid && invoice.bid->value == 42 && invoice.ask && invoice.ask->value == 7);
    json.length(0);
    ZfJSON::saveUpd<ZuFacet::Bah>(json, invoice);
    ZuCheck(json == "{\"bid\":{\"cents\":42}}");

    json.length(0);
    ZfJSON::save<ZuFacet::Bah>(json, invoice.bid);
    ZuCheck(json == "{\"cents\":42}");
    json.length(0);
    ZfJSON::save(json, Quote{});
    ZuCheck(json == "{\"left\":1,\"right\":2}");

    QuoteArrays arrays;
    arrays.prices = {ZmRef(new Price{8}), nullptr};
    arrays.hex = {0x2a};
    json.length(0);
    ZfJSON::save(json, arrays);
    ZuCheck(json == "{\"prices\":[{\"value\":8},null],\"codes\":[\"2a\"]}");
    char arrayInput[] = "{\"prices\":[{\"value\":9},null],\"codes\":[\"2b\"]}";
    auto arrayParse = ZfJSON::scan(arrayInput);
    auto arrayHandler = ZfJSON::handler<QuoteArrays>((*arrayParse.p<1>())[0]);
    ZuCheck(arrayHandler.valid);
    arrayHandler.load(arrays);
    ZuCheck(arrays.prices.length() == 2 && arrays.prices[0] &&
      arrays.prices[0]->value == 9 && !arrays.prices[1]);
    ZuCheck(arrays.hex.length() == 1 && arrays.hex[0] == 0x2b);
  }

  {
    OptFoo opt;
    TestText json;

    ZfJSON::save(json, opt);
    ZuCheck(json == "{\"req\":\"\",\"tail\":\"tail\"}");
    {
      auto scan = ZfJSON::scan(json);
      ZuCheck(scan.p<0>() >= 0);
      if (scan.p<0>() >= 0) {
	auto handler = ZfJSON::handler<OptFoo>((*scan.p<1>())[0]);
	ZuCheck(handler.valid);
	auto in = handler.ctor();
	ZuCheck(!in.head);
	ZuCheck(!in.req[0]);
	ZuCheck(!in.mid);
	ZuCheck(!strcmp(in.tail, "tail"));
      }
    }

    json.length(0);
    opt.head = "head";
    opt.mid = "mid";
    ZfJSON::save(json, opt);
    ZuCheck(json ==
	"{\"head\":\"head\",\"req\":\"\",\"mid\":\"mid\",\"tail\":\"tail\"}");

    json.length(0);
    opt.head = nullptr;
    ZfJSON::save(json, opt);
    ZuCheck(json == "{\"req\":\"\",\"mid\":\"mid\",\"tail\":\"tail\"}");
  }

  {
    BoxFoo box;
    box.values = {BoxInt{0}, BoxInt{7}};

    using Field = ZfField(BoxFoo, value);
    TestText printed;
    printed << Field::Type::template Print<>{box.value};
    ZuCheck(!printed);

    TestText json;
    ZfJSON::save(json, box);
    ZuCheck(json == "{\"value\":\"\",\"values\":[\"\",\"7\"]}");

    auto scan = ZfJSON::scan(json);
    ZuCheck(scan.p<0>() >= 0);
    if (scan.p<0>() >= 0) {
      auto handler = ZfJSON::handler<BoxFoo>((*scan.p<1>())[0]);
      ZuCheck(handler.valid);
      auto copy = handler.ctor();
      ZuCheck(!*copy.value);
      ZuCheck(copy.value.val() == 0);
      ZuCheck(copy.values.length() == 2);
      ZuCheck(!*copy.values[0]);
      ZuCheck(copy.values[0].val() == 0);
      ZuCheck(copy.values[1].val() == 7);
    }
  }

  {
    FmtInt value{uint128_t{0xabcdef}};
    TestText json;
    ZfJSON::save(json, value);
    ZuCheck(json ==
      "{\"value\":\"00000000000000000000000000abcdef\"}");
    auto scan = ZfJSON::scan(json);
    FmtInt loaded;
    auto handler = ZfJSON::handler<FmtInt>((*scan.p<1>())[0]);
    ZuCheck(handler.valid);
    handler.load(loaded);
    ZuCheck(loaded.value == value.value);
  }

  {
    char json_[] = "{\"q\\\"\\\\\xf0\x9f\x90\x84\":7}";
    ZuCSpan expected{"{\"q\\\"\\\\\\ud83d\\udc04\":7}"};
    auto scan = ZfJSON::scan(json_);
    ZuCheck(scan.p<0>() >= 0);
    auto mapHandler = ZfJSON::handler<IntTree>((*scan.p<1>())[0]);
    ZuCheck(mapHandler.valid);
    auto map = ZmRef(mapHandler.alloc());
    ZuCheck(map);
    ZuCheck(map->count_() == 1);
    ZuCheck(map->findVal("q\"\\\xf0\x9f\x90\x84") == 7);

    TestText json;
    ZfJSON::save(json, map);
    ZuCheck(json == expected);

    alignas(IntTree) uint8_t storage[sizeof(IntTree)];
    mapHandler.new_(storage);
    auto placed = reinterpret_cast<IntTree *>(storage);
    ZuCheck(placed);
    ZuCheck(placed->findVal("q\"\\\xf0\x9f\x90\x84") == 7);
    placed->~IntTree();
  }

  {
    IntTreeRef map = new IntTree{};
    map->add("old", 1);
    auto ptr = map.ptr();

    char load_[] = "{\"loaded\":2}";
    auto loadScan = ZfJSON::scan(load_);
    auto loadHandler = ZfJSON::handler<IntTree>((*loadScan.p<1>())[0]);
    ZuCheck(loadHandler.valid);
    loadHandler.load(*map);
    ZuCheck(map.ptr() == ptr);
    ZuCheck(map->count_() == 1);
    ZuCheck(map->findVal("loaded") == 2);
    ZuCheck(ZuNull(map->findVal("old")));

    map->add("kept", 3);
    char update_[] = "{\"loaded\":4,\"added\":5}";
    auto updateScan = ZfJSON::scan(update_);
    auto updateHandler = ZfJSON::handler<IntTree>((*updateScan.p<1>())[0]);
    ZuCheck(updateHandler.valid);
    updateHandler.update(*map);
    ZuCheck(map.ptr() == ptr);
    ZuCheck(map->count_() == 3);
    ZuCheck(map->findVal("loaded") == 4);
    ZuCheck(map->findVal("kept") == 3);
    ZuCheck(map->findVal("added") == 5);

    auto loadedNull = ZmRef(new IntTree());
    loadHandler.load(*loadedNull);
    ZuCheck(loadedNull);
    ZuCheck(loadedNull->findVal("loaded") == 2);
    auto updatedNull = ZmRef(new IntTree());
    updateHandler.update(*updatedNull);
    ZuCheck(updatedNull);
    ZuCheck(updatedNull->findVal("loaded") == 4);
    ZuCheck(updatedNull->findVal("added") == 5);

    char wrong_[] = "[1]";
    auto wrongScan = ZfJSON::scan(wrong_);
    auto wrongHandler = ZfJSON::handler<IntTree>((*wrongScan.p<1>())[0]);
    ZuCheck(!wrongHandler.valid);

    TestText json;
    ZfJSON::save(json, map);
    ZuCheck(json == "{\"added\":5,\"kept\":3,\"loaded\":4}");
  }

  {
    char hash_[] = "{\"a\":1,\"b\":2}";
    auto hashScan = ZfJSON::scan(hash_);
    auto hashHandler = ZfJSON::handler<IntHash>((*hashScan.p<1>())[0]);
    ZuCheck(hashHandler.valid);
    auto hash = ZmRef(hashHandler.alloc());
    ZuCheck(hash);
    ZuCheck(hash->count_() == 2);
    ZuCheck(hash->findVal("a") == 1);
    ZuCheck(hash->findVal("b") == 2);

    auto hashPtr = hash.ptr();
    char hashUpdate_[] = "{\"a\":3,\"c\":4}";
    auto hashUpdateScan = ZfJSON::scan(hashUpdate_);
    auto hashUpdateHandler = ZfJSON::handler<IntHash>(
      (*hashUpdateScan.p<1>())[0]);
    ZuCheck(hashUpdateHandler.valid);
    hashUpdateHandler.update(*hash);
    ZuCheck(hash.ptr() == hashPtr);
    ZuCheck(hash->findVal("a") == 3);
    ZuCheck(hash->findVal("b") == 2);
    ZuCheck(hash->findVal("c") == 4);

    char lhash_[] = "{\"a\":1,\"b\":2}";
    auto lhashScan = ZfJSON::scan(lhash_);
    auto lhashHandler = ZfJSON::handler<IntLHash>((*lhashScan.p<1>())[0]);
    ZuCheck(lhashHandler.valid);
    auto lhash = ZmRef(lhashHandler.alloc());
    ZuCheck(lhash);
    ZuCheck(lhash->count_() == 2);
    ZuCheck(lhash->findVal("a") == 1);
    ZuCheck(lhash->findVal("b") == 2);

    auto lhashPtr = lhash.ptr();
    char lhashLoad_[] = "{\"c\":4}";
    auto lhashLoadScan = ZfJSON::scan(lhashLoad_);
    auto lhashLoadHandler = ZfJSON::handler<IntLHash>(
      (*lhashLoadScan.p<1>())[0]);
    ZuCheck(lhashLoadHandler.valid);
    lhashLoadHandler.load(*lhash);
    ZuCheck(lhash.ptr() == lhashPtr);
    ZuCheck(lhash->count_() == 1);
    ZuCheck(lhash->findVal("c") == 4);

    char duplicate_[] = "{\"a\":1,\"a\":2}";
    auto duplicateScan = ZfJSON::scan(duplicate_);
    auto duplicateHandler = ZfJSON::handler<IntHash>(
      (*duplicateScan.p<1>())[0]);
    ZuCheck(duplicateHandler.valid);
    auto duplicate = ZmRef(duplicateHandler.alloc());
    ZuCheck(duplicate->count_() == 2);
  }

  {
    BoolHashRef bools = new BoolHash{};
    bools->add("yes", true);
    StringHashRef strings = new StringHash{};
    strings->add("text", "hello");
    BytesHashRef bytes = new BytesHash{};
    bytes->add("bytes", ZuBSpan{"x"});
    HexHashRef hex = new HexHash{};
    hex->add("hex", 0x2a);

    TestText json;
    ZfJSON::save(json, bools);
    ZuCheck(json == "{\"yes\":true}");
    json.length(0);
    ZfJSON::save(json, strings);
    ZuCheck(json == "{\"text\":\"hello\"}");
    json.length(0);
    ZfJSON::save(json, bytes);
    ZuCheck(json == "{\"bytes\":\"eA==\"}");
    json.length(0);
    ZfJSON::save(json, hex);
    ZuCheck(json == "{\"hex\":\"2a\"}");

    char wrong_[] = "{\"bad\":\"x\"}";
    auto wrongScan = ZfJSON::scan(wrong_);
    auto wrongHandler = ZfJSON::handler<IntHash>((*wrongScan.p<1>())[0]);
    ZuCheck(wrongHandler.valid);
    auto wrong = ZmRef(wrongHandler.alloc());
    ZuCheck(ZuNull(wrong->findVal("bad")));
  }

  {
    ObjHashRef objects = new ObjHash{};
    objects->add("object", MapObj{1, 2});
    ArrayHashRef arrays = new ArrayHash{};
    arrays->add("array", IntArray{1, 2});
    TextHashRef strings = new TextHash{};
    strings->add("string", MapText{"hello"});
    IntTreeRef inner = new IntTree{};
    inner->add("value", 7);
    MapHashRef maps = new MapHash{};
    maps->add("map", inner);

    TestText json;
    ZfJSON::save(json, objects);
    ZuCheck(json ==
	"{\"object\":{\"fixed\":1,\"mutable_\":2}}");
    json.length(0);
    ZfJSON::saveUpd(json, objects);
    ZuCheck(json == "{\"object\":{\"mutable_\":2}}");
    json.length(0);
    ZfJSON::save<ZuFacet::Bah>(json, objects);
    ZuCheck(json ==
	"{\"object\":{\"fixed\":1,\"mutable_\":2}}");
    json.length(0);
    ZfJSON::save(json, arrays);
    ZuCheck(json == "{\"array\":[1,2]}");
    json.length(0);
    ZfJSON::save(json, strings);
    ZuCheck(json == "{\"string\":\"hello\"}");
    json.length(0);
    ZfJSON::save(json, maps);
    ZuCheck(json == "{\"map\":{\"value\":7}}");

    char object_[] =
      "{\"object\":{\"fixed\":3,\"mutable_\":4}}";
    auto objectScan = ZfJSON::scan(object_);
    auto objectHandler = ZfJSON::handler<ObjHash>((*objectScan.p<1>())[0]);
    ZuCheck(objectHandler.valid);
    auto loadedObjects = ZmRef(objectHandler.alloc());
    auto object = loadedObjects->findVal("object");
    ZuCheck(object.fixed == 3);
    ZuCheck(object.mutable_ == 4);

    char array_[] = "{\"array\":[3,4]}";
    auto arrayScan = ZfJSON::scan(array_);
    auto arrayHandler = ZfJSON::handler<ArrayHash>((*arrayScan.p<1>())[0]);
    ZuCheck(arrayHandler.valid);
    auto loadedArrays = ZmRef(arrayHandler.alloc());
    auto array = loadedArrays->findVal("array");
    ZuCheck(array.length() == 2);
    ZuCheck(array[0] == 3);
    ZuCheck(array[1] == 4);

    char string_[] = "{\"string\":\"world\"}";
    auto stringScan = ZfJSON::scan(string_);
    auto stringHandler = ZfJSON::handler<TextHash>((*stringScan.p<1>())[0]);
    ZuCheck(stringHandler.valid);
    auto loadedStrings = ZmRef(stringHandler.alloc());
    ZuCheck(loadedStrings->findVal("string").value == "world");

    char map_[] = "{\"map\":{\"value\":9}}";
    auto mapScan = ZfJSON::scan(map_);
    auto mapHandler = ZfJSON::handler<MapHash>((*mapScan.p<1>())[0]);
    ZuCheck(mapHandler.valid);
    auto loadedMaps = ZmRef(mapHandler.alloc());
    ZuCheck(loadedMaps->findVal("map")->findVal("value") == 9);
  }

  {
    IntTreeRef map = new IntTree{};
    map->add("value", 7);
    MapHolder holder{map};
    TestText json;
    ZfJSON::save(json, holder);
    ZuCheck(json == "{\"map\":{\"value\":7}}");

    char holder_[] = "{\"map\":{\"value\":8}}";
    auto holderScan = ZfJSON::scan(holder_);
    auto handler = ZfJSON::handler<MapHolder>((*holderScan.p<1>())[0]);
    ZuCheck(handler.valid);
    auto loaded = handler.ctor();
    ZuCheck(loaded.map);
    ZuCheck(loaded.map->findVal("value") == 8);

    char null_[] = "{\"map\":null}";
    auto nullScan = ZfJSON::scan(null_);
    auto nullHandler = ZfJSON::handler<MapHolder>((*nullScan.p<1>())[0]);
    ZuCheck(nullHandler.valid);
    auto null = nullHandler.ctor();
    ZuCheck(!null.map);
  }

  {
    TestText json, json2, json3;
    UnionHolder holder;
    holder.u = UnionA{ .foo = 42 };
    ZfJSON::save(json, holder);
    json3 = json;
    auto scan = ZuMv((*(ZfJSON::scan(json3).p<1>()))[0]);
    auto handler = ZfJSON::handler<UnionHolder>(scan);
    ZuCheck(handler.valid);
    auto loaded = handler.ctor();
    auto node = loaded.u.p<const ZfJSON::AnyNode *>();
    auto nodeHandler = ZfJSON::handler<UnionA>(node);
    ZuCheck(nodeHandler.valid);
    loaded.u = nodeHandler.ctor();
    ZfJSON::save(json2, loaded);
    ZuCheck(json == json2);

    char arrayJSON[] = "{\"u\":[1,2,3]}";
    auto arrayScan = ZfJSON::scan(arrayJSON);
    auto arrayHandler = ZfJSON::handler<UnionHolder>((*arrayScan.p<1>())[0]);
    ZuCheck(arrayHandler.valid);
    auto arrayHolder = arrayHandler.ctor();
    ZuCheck((arrayHolder.u.is<const ZfJSON::AnyNode *>()));
    auto arrayNode = arrayHolder.u.p<const ZfJSON::AnyNode *>();
    ZuCheck(arrayNode && arrayNode->has<ZfJSON::AnyNode::Array>());
    auto arrayNodeHandler = ZfJSON::handler<UnionArray>(arrayNode);
    ZuCheck(arrayNodeHandler.valid);
    arrayHolder.u = arrayNodeHandler.ctor();
    ZuCheck(arrayHolder.u.p<UnionArray>().length() == 3);
    ZuCheck(arrayHolder.u.p<UnionArray>()[1] == 2);
    json.length_(0);
    ZfJSON::save(json, arrayHolder);
    ZuCheck(json == "{\"u\":[1,2,3]}");

    char scalarJSON[] = "{\"u\":\"text\"}";
    auto scalarScan = ZfJSON::scan(scalarJSON);
    auto scalarHandler = ZfJSON::handler<UnionHolder>(
      (*scalarScan.p<1>())[0]);
    ZuCheck(scalarHandler.valid);
    auto scalarHolder = scalarHandler.ctor();
    ZuCheck((scalarHolder.u.is<const ZfJSON::AnyNode *>()));
    auto scalarNode = scalarHolder.u.p<const ZfJSON::AnyNode *>();
    ZuCheck(scalarNode && scalarNode->has<ZfJSON::AnyNode::String>());
    auto scalarNodeHandler = ZfJSON::handler<MapText>(scalarNode);
    ZuCheck(scalarNodeHandler.valid);
    scalarHolder.u = scalarNodeHandler.ctor();
    ZuCheck(scalarHolder.u.p<MapText>().value == "text");
    json.length_(0);
    ZfJSON::save(json, scalarHolder);
    ZuCheck(json == "{\"u\":\"text\"}");

    char nullJSON[] = "{\"u\":null}";
    auto nullScan = ZfJSON::scan(nullJSON);
    auto nullHandler = ZfJSON::handler<UnionHolder>((*nullScan.p<1>())[0]);
    ZuCheck(nullHandler.valid);
    auto nullHolder = nullHandler.ctor();
    ZuCheck((nullHolder.u.is<const ZfJSON::AnyNode *>()));
    auto nullNode = nullHolder.u.p<const ZfJSON::AnyNode *>();
    ZuCheck(nullNode && nullNode->has<ZfJSON::AnyNode::Null>());
    using UnionHandler = ZfJSON::As<decltype(nullHolder.u)>::
      Handler<decltype(nullHolder.u), ZuFacet::JSON>;
    ZuCheck(!UnionHandler{nullptr}.valid);

    char numberJSON[] = "{\"u\":42}";
    auto numberScan = ZfJSON::scan(numberJSON);
    auto numberHandler = ZfJSON::handler<UnionHolder>(
      (*numberScan.p<1>())[0]);
    ZuCheck(numberHandler.valid);
    auto numberHolder = numberHandler.ctor();
    auto numberNode = numberHolder.u.p<const ZfJSON::AnyNode *>();
    ZuCheck(numberNode && numberNode->has<ZfJSON::AnyNode::Number>());
    char boolJSON[] = "{\"u\":true}";
    auto boolScan = ZfJSON::scan(boolJSON);
    auto boolHandler = ZfJSON::handler<UnionHolder>((*boolScan.p<1>())[0]);
    ZuCheck(boolHandler.valid);
    auto boolHolder = boolHandler.ctor();
    auto boolNode = boolHolder.u.p<const ZfJSON::AnyNode *>();
    ZuCheck(boolNode && boolNode->has<ZfJSON::AnyNode::True>());

    UnionHolder empty;
    json.length_(0);
    ZfJSON::save(json, empty);
    ZuCheck(json == "{\"u\":null}");
  }

  return 0;
}

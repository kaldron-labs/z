//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZuID.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuUnroll.hh>

#include <zof/ZmTime.hh>

#include <zof/ZfStruct.hh>
#include <zof/ZfASN1.hh>
#include <zof/ZtHexDump.hh>

using namespace ZuTestUtil;

using TestText = ZtString<ZtStringHeapID<"ZfASN1Test.Text">>;
template <typename T> using TestArray = ZtArray<T, ZtArrayHeapID<"ZfASN1Test.Array">>;

ZuStructFacet(Bah);
ZuStructFacet(SmallASN1);
ZfASN1Config(SmallASN1, (
  ZfASN1_StashSize<1, ZfASN1_OIDSize<1, ZfASN1_VecSize<1>>>));

struct Foo {
  ZuCSpan			string;
  TestArray<TestArray<uint8_t>>	bytesVec;
  ZuDateTime			t;
  int32_t			iv[4] = { 1, 3, 101, 112 };

  friend ZfStructPrint ZuPrintType(Foo *);
};

ZfStruct(, Foo,
  ((string, Rd),	(Ctor<0>, Deflt<"hello \"world\""_z>),	String),
  (bytesVec,		(Ctor<1>),				BytesVec),
  (t,		(Ctor<2>, NDP<3>),				DateTime),
  ((iv, Lambda,
    ([](const auto &_) { return ZuSpan(_.iv); }),
    ([](auto &_, auto v) {
      unsigned n = sizeof(_.iv) / sizeof(_.iv[0]);
      for (unsigned i = 0; i < n; i++) _.iv[i] = v[i];
    })),,							Int32Vec)
  );

using namespace ZfASN1::Encoding;

ZfStructRender(, Foo, Bah,
  (string, (ASN1::Fmt<3, tagU(), set_(0), tag(0)>)),
  bytesVec, t,
  (iv,     ASN1::Type<OID>));

ZuStructReflect(Foo, ZuFacet::SmallASN1, ZuFacet::Bah);

struct TaggedNumber {
  int32_t	value;

  using Props = ZfProps<ZuFieldProp::ASN1::Fmt<9, tag(2)>, ZuFieldProp::ASN1::Type<Set>>;
friend Props ZfStruct_Props(TaggedNumber *);
};

struct TaggedFields {
  TaggedNumber	first, second, plain, grouped;
};

ZuDerive(TaggedValues, (ZtArray<TaggedNumber, ZtArrayHeapID<"ZfASN1Test.Tagged">>));
struct TaggedArray : public TaggedValues {
  ZuDerive_(TaggedArray, TaggedValues);
friend ZfASN1::AsArray<ZfFieldTC::UDT> ZfASN1_Fmt(TaggedArray *);
};

ZfStruct(, (TaggedNumber, ASN1), (value, (Mutable), Int32));
struct Batch { TaggedValues values; };
ZfStruct(, (Batch, ASN1), (values, (Mutable), UDTVec));

ZfStruct(, TaggedFields,
  (first, (Mutable),	UDT),
  (second, (Mutable),	UDT),
  (plain, (Mutable),	UDT),
  (grouped, (Mutable),	UDT));
ZfStructRender(, TaggedFields, ASN1,
  (first, ASN1::Fmt<0>),
  (second, (ASN1::Fmt<1, tag(4)>)),
  (plain, (ASN1::Fmt<2, tagU()>)),
  (grouped, (ASN1::Fmt<3, tagI(1), set_(1)>)));

ZuDerive(TextValues, (ZtArray<ZuCSpan, ZtArrayHeapID<"ZfASN1Test.Text">>));
struct TextArray : public TextValues {
  ZuDerive_(TextArray, TextValues);
  using Props = ZfProps<ZuFieldProp::ASN1::ElemType<PrintableString>>;
friend Props ZfStruct_Props(TextArray *);
friend ZfASN1::AsArray<ZfFieldTC::String> ZfASN1_Fmt(TextArray *);
};
struct TextPair {
  TextArray	first, second;
};
ZfStruct(, (TextPair, ASN1),
  (first, (Mutable),						UDT),
  (second, (Mutable, ASN1::ElemType<ZfASN1::UTF8String>),	UDT));

void roundTrip()
{
  ZuTestScope(roundTrip);

  Foo foo;
  foo.string = "hello world";
  foo.t = Zm::now();
  foo.bytesVec = { "xxx", "yyyy", "zzzzz" };

  TestText asn1;
  ZfASN1::save<ZuFacet::Bah>(asn1, foo);
  log("asn1:", ZtHexDump_{asn1.span()});

  TestText small;
  ZfASN1::save<ZuFacet::SmallASN1>(small, foo);
  ZuCheck(small == asn1);
  auto copy = ZfASN1::handler<Foo, ZuFacet::SmallASN1>(small).ctor();
  ZuCheck(copy.string == foo.string);
  ZuCheck(copy.bytesVec.length() == foo.bytesVec.length());
  for (unsigned i = 0; i < foo.bytesVec.length(); i++)
    ZuCheck(copy.bytesVec[i] == foo.bytesVec[i]);
  for (unsigned i = 0; i < 4; i++) ZuCheck(copy.iv[i] == foo.iv[i]);

  Foo bar = ZfASN1::handler<Foo, ZuFacet::Bah>(asn1).ctor();
  log(bar);
  ZuCheck(bar.string == foo.string);
  ZuCheck(bar.bytesVec.length() == foo.bytesVec.length());

  ZuPtr<Foo> allocated =
    ZfASN1::handler<Foo, ZuFacet::Bah>(asn1).alloc();
  ZuCheck(allocated->string == foo.string);
  ZuCheck(allocated->bytesVec.length() == foo.bytesVec.length());
  ZuCheck(allocated->t == bar.t);
  ZuCheck(allocated->iv[0] == foo.iv[0]);
  ZuCheck(allocated->iv[3] == foo.iv[3]);

  char intsASN[] = { 0x02, 0x01, 0x2a };
  using Ints = TestArray<int32_t>;
  using IntsHandler =
    ZfASN1::AsArray<ZfFieldTC::Int32>::Handler<Ints, ZuFacet::Bah>;
  ZuPtr<Ints> ints =
    IntsHandler{ZuFalse{}, ZuSpan<char>{intsASN, sizeof(intsASN)}}.alloc();
  ZuCheck(ints->length() == 1);
  ZuCheck((*ints)[0] == 42);

  TestText asn2;
  ZfASN1::save<ZuFacet::Bah>(asn2, bar);
  log("asn2:", ZtHexDump_{asn2.span()});
  ZuCheck(asn1 == asn2);
}

static void typeProps()
{
  ZuTestScope(typeProps);
  char tagged[] = {'\xa2', 5, 0x31, 3, 0x02, 1, 42};
  auto value = ZfASN1::handler<TaggedNumber>({tagged, sizeof(tagged)}).ctor();
  ZuCheck(value.value == 42);
  TestText out;
  ZfASN1::save(out, value);
  ZuCheck(ZuCSpan(out) == ZuCSpan(tagged, sizeof(tagged)));

  char siblings[] = {
    0x30, 28,
    '\xa2', 5, 0x31, 3, 0x02, 1, 42,
    '\xa4', 5, 0x31, 3, 0x02, 1, 43,
    0x31, 3, 0x02, 1, 44,
    '\xa1', 7, '\xa2', 5, 0x31, 3, 0x02, 1, 45};
  auto fields = ZfASN1::handler<TaggedFields>({siblings, sizeof(siblings)}).ctor();
  ZuCheck(fields.first.value == 42 && fields.second.value == 43);
  ZuCheck(fields.plain.value == 44 && fields.grouped.value == 45);
  out.length(0);
  ZfASN1::save(out, fields);
  ZuCheck(ZuCSpan(out) == ZuCSpan(siblings, sizeof(siblings)));

  char elements[] = {
    0x30, 14, '\xa2', 5, 0x31, 3, 0x02, 1, 42, '\xa2', 5, 0x31, 3, 0x02, 1, 43};
  auto array = ZfASN1::handler<TaggedArray>({elements, sizeof(elements)}).ctor();
  ZuCheck(array.length() == 2 && array[0].value == 42 && array[1].value == 43);
  out.length(0);
  ZfASN1::save(out, array);
  ZuCheck(ZuCSpan(out) == ZuCSpan(elements, sizeof(elements)));

  char batch[] = {
    0x30, 16, 0x30, 14, '\xa2', 5, 0x31, 3, 0x02, 1, 42, '\xa2', 5, 0x31, 3, 0x02, 1, 43};
  auto decoded = ZfASN1::handler<Batch>({batch, sizeof(batch)}).ctor();
  ZuCheck(decoded.values.length() == 2 &&
    decoded.values[0].value == 42 && decoded.values[1].value == 43);
  out.length(0);
  ZfASN1::save(out, decoded);
  ZuCheck(ZuCSpan(out) == ZuCSpan(batch, sizeof(batch)));

  char texts[] = {0x30, 10, 0x30, 3, 0x13, 1, 'a', 0x30, 3, 0x0c, 1, 'b'};
  auto lists = ZfASN1::handler<TextPair>({texts, sizeof(texts)}).ctor();
  ZuCheck(lists.first.length() == 1 && lists.first[0] == "a");
  ZuCheck(lists.second.length() == 1 && lists.second[0] == "b");
  out.length(0);
  ZfASN1::save(out, lists);
  ZuCheck(ZuCSpan(out) == ZuCSpan(texts, sizeof(texts)));
}

struct DecimalText {
  ZuDecimal	value;
  ZuDecimal	price;
};

ZfStruct(, (DecimalText, ASN1),
  (value, (Ctor<0>, ASN1::Type<PrintableString>),		Decimal),
  (price, (Ctor<1>, ASN1::Type<PrintableString>, NDP<2>),	Decimal));

static void decimalText()
{
  ZuTestScope(decimalText);
  DecimalText value{
    ZuDecimal::Unscaled{ZuDecimal::minimum()}, ZuDecimal{"-0.129"}};
  TestText out;
  ZfASN1::save(out, value);
  auto decoded = ZfASN1::handler<DecimalText>(out).ctor();
  ZuCheck(decoded.value == value.value);
  ZuCheck(decoded.price == ZuDecimal{"-0.12"});
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(roundTrip);
  ZuTestCall(typeProps);
  ZuTestCall(decimalText);
  return 0;
}

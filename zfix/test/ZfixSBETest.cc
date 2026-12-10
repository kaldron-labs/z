//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>
#include <zof/ZfixSBE.hh>

#if defined(ZfixLib_HH) || defined(ZiLib_HH) || defined(ZtcpLib_HH)
#error standalone SBE codec acquired a session or networking dependency
#endif

using namespace ZuTestUtil;
using namespace ZuFieldProp;
using namespace ZfixSBE;

struct Quote {
  using Props = ZfProps<SBE::BlockLength<12>>;
  friend Props ZfStruct_Props(Quote *);

  uint32_t	instrument = 0;
  uint16_t	bidSize = UINT16_MAX;
  uint16_t	marker = 0xa7;
  uint16_t	quantity = 7;
};

ZfStruct(, (Quote, SBE),
  (instrument,	(SBE::ID<48>, Keys<0>),				UInt32),
  (bidSize,	(SBE::ID<134>, SBE::Offset<6>, SBE::Opt),	UInt16),
  (marker,	(SBE::ID<135>, SBE::Constant<0xa7>),		UInt16),
  (quantity,	(SBE::ID<136>, SBE::Offset<8>, SBE::SinceVersion<1>,
		  Mutable, Deflt<7>),				UInt16));
ZfStructImpl(Quote);
ZfStructImpl(Quote, SBE);

ZuStructFacet(Adjusted);
ZfStructRender(, Quote, Adjusted,
  instrument, bidSize, marker, (quantity, Deflt<11>));
ZfStructImpl(Quote, Adjusted);
using LittleQuote = MT<Quote, 7, 42, Schema<1>>;
using BigQuote = MT<Quote, 7, 42, Schema<1, ByteOrder::Big>>;
using CountedQuote = MT<Quote, 7, 42, Schema<1, ByteOrder::Little, Header6>>;
using OtherQuote = MT<Quote, 8, 42, Schema<1>>;
using AdjustedQuote = MT<Quote, 7, 42, Schema<1>, ZuFacet::Adjusted>;
using Quotes = MTList<LittleQuote, OtherQuote>;

struct MixedHeader {
  uint8_t	blockLength = 0;
  uint32_t	templateID = 0;
  uint16_t	schemaID = 0;
  uint8_t	version = 0;
  uint8_t	numGroups = 0;
  uint16_t	numVarData = 0;
};

ZfStruct(, (MixedHeader, SBE),
  (blockLength,	(SBE::HeaderField<HeaderMember::BlockLength>),		UInt8),
  (templateID,	(SBE::HeaderField<HeaderMember::TemplateID>),		UInt32),
  (schemaID,	(SBE::HeaderField<HeaderMember::SchemaID>),		UInt16),
  (version,	(SBE::HeaderField<HeaderMember::Version>),		UInt8),
  (numGroups,	(SBE::HeaderField<HeaderMember::NumGroups>),		UInt8),
  (numVarData,	(SBE::HeaderField<HeaderMember::NumVarData>),		UInt16));
ZfStructImpl(MixedHeader);
ZfStructImpl(MixedHeader, SBE);
using MixedQuote = MT<Quote, 7, 0xfe2a, Schema<1, ByteOrder::Little, MixedHeader>>;

class Ordered {
public:
  Ordered(uint16_t prefix, uint32_t serial) : m_prefix{prefix}, m_serial{serial} { }

  uint16_t prefix() const { return m_prefix; }
  void prefix(uint16_t prefix) { m_prefix = prefix; }
  uint32_t serial() const { return m_serial; }
  uint16_t value() const { return m_value; }
  void value(uint16_t value) { m_value = value; }

private:
  uint16_t	m_prefix;
  uint16_t	m_value = 0;
  uint32_t	m_serial;
};

ZfStruct(, (Ordered, SBE),
  ((serial, RdFn),	(SBE::ID<1>, Ctor<1>),	UInt32),
  ((prefix, Fn),		(SBE::ID<2>, Ctor<0>),	UInt16),
  ((value, Fn),		(SBE::ID<3>),		UInt16));
ZuStructFacet(Alternate);
ZfStructRender(, Ordered, Alternate,
  prefix, (serial, SBE::Offset<4>), value);
ZfStructImpl(Ordered);
ZfStructImpl(Ordered, SBE);
ZfStructImpl(Ordered, Alternate);
using OrderedMessage = MT<Ordered, 9, 5>;
using AlternateMessage = MT<Ordered, 9, 6, Schema<>, ZuFacet::Alternate>;

struct Scalars {
  int8_t	sign8 = -71;
  int16_t	sign16 = -129;
  uint32_t	uint32 = 0xfedcba98;
  int64_t	sign64 = -0x0102030405060708;
  float		single = 255.678F;
  double	pair = 255.678;
  float		missing = __builtin_nanf("");
  int8_t	letter = 'A';
};

ZfStruct(, (Scalars, SBE),
  (sign8,	,				Int8),
  (sign16,	,				Int16),
  (uint32,	,				UInt32),
  (sign64,	,				Int64),
  (single,	,				Float),
  (pair,	,				Float),
  (missing,	(SBE::Opt),			Float),
  (letter,	(SBE::Encoding<char>),		Int8));
using ScalarMessage = MT<Scalars, 10, 1>;

ZtEnumNS(, Side, int8_t, Buy, Sell);
ZtEnumImplNS(Side);
struct FixedValues {
  ZuCSpan		symbol;
  ZtString<>		mic;
  ZuBSpan		token;
  ZtArray<uint8_t>	owned;
  ZtArray<int16_t>	values;
  uint8_t		side = 0;
  uint8_t		flags = 0;
};

ZfStruct(, (FixedValues, SBE),
  (symbol,	(SBE::Count<6>),					String),
  (mic,		(SBE::Constant<ZuString{"XEUR"}>),			String),
  (token,	(SBE::Count<3>),					Bytes),
  (owned,	(SBE::Count<3>),					Bytes),
  (values,	(SBE::Count<2>, SBE::ByteOrder<ByteOrder::Big>),		Int16Vec),
  (side,	,							UInt8),
  (flags,	,							UInt8));
ZuStructFacet(Closed);
ZfStructRender(, FixedValues, Closed, symbol, mic, token, owned, values,
  (side, Enum<Side::Map>), (flags, SBE::ChoiceMask<0x81>));
using FixedMessage = MT<FixedValues, 10, 2>;
using ClosedMessage = MT<FixedValues, 10, 2, Schema<>, ZuFacet::Closed>;

struct OptionalText {
  ZuCSpan	text;
};
ZfStruct(, (OptionalText, SBE), (text, (SBE::Count<3>, SBE::Opt, SBE::Null<'?'>), String));
using TextMessage = MT<OptionalText, 10, 3>;

static constexpr uint8_t LittleWire[] = {
  0x0c, 0x00, 0x2a, 0x00, 0x07, 0x00, 0x01, 0x00,
  0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0xff, 0xff, 0x33, 0x12, 0x00, 0x00
};
static constexpr uint8_t BigWire[] = {
  0x00, 0x0c, 0x00, 0x2a, 0x00, 0x07, 0x00, 0x01,
  0x01, 0x02, 0x03, 0x04, 0x00, 0x00, 0xff, 0xff, 0x12, 0x33, 0x00, 0x00
};

template <typename Entry>
static void checkWire(ZuBSpan golden)
{
  ZuTestScope(checkWire);
  Quote quote{.instrument = 0x01020304, .quantity = 0x1233};
  alignas(8) uint8_t storage[sizeof(LittleWire) + 1];
  for (auto &octet : storage) octet = 0xd7;
  ZuSpan<uint8_t> bytes{storage + 1, sizeof(LittleWire)};
  auto written = save<Entry>(bytes, quote);
  ZuCheck(written && written.extent == golden.length());
  ZuCheck(ZuBSpan{bytes} == golden && storage[0] == 0xd7);

  auto checked = verify<Entry>(bytes);
  ZuCheck(checked && checked.extent == bytes.length());
  auto values = view<Entry>(bytes);
  auto instrument = values.template get<ZfField(Quote, instrument)>();
  auto bidSize = values.template get<ZfField(Quote, bidSize)>();
  auto marker = values.template get<ZfField(Quote, marker)>();
  ZuCheck(instrument.state == Presence::Value && instrument.value == quote.instrument);
  ZuCheck(bidSize.state == Presence::Null);
  ZuCheck(marker.state == Presence::Value && marker.value == quote.marker);

  Quote loaded;
  loaded.bidSize = 3;
  loaded.marker = 0;
  auto read = load<Entry>(bytes, loaded);
  ZuCheck(read && loaded.instrument == quote.instrument && loaded.bidSize == UINT16_MAX &&
    loaded.marker == quote.marker && loaded.quantity == quote.quantity);

  quote.bidSize = 0;
  auto zero = save<Entry>(bytes, quote);
  ZuCheck(zero && bytes[14] == 0 && bytes[15] == 0);
  bidSize = view<Entry>(bytes).template get<ZfField(Quote, bidSize)>();
  ZuCheck(bidSize.state == Presence::Value && bidSize.value == 0);

  auto filtered = save<Entry, typename Entry::Facet, ZfFieldFilter::Upd>(bytes, quote);
  ZuCheck(filtered && filtered.extent == golden.length() && ZuBSpan{bytes} == golden);
  auto shortWrite = save<Entry>({storage + 1, sizeof(LittleWire) - 1}, quote);
  ZuCheck(!shortWrite);
}

static void widthAndCounts()
{
  ZuTestScope(widthAndCounts);
  Quote quote{.instrument = 0x01020304, .quantity = 0x1233};
  constexpr uint8_t counted[] = {
    0x0c, 0x00, 0x2a, 0x00, 0x07, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0xff, 0xff, 0x33, 0x12, 0x00, 0x00
  };
  constexpr uint8_t mixed[] = {
    0x0c, 0x2a, 0xfe, 0x00, 0x00, 0x07, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0xff, 0xff, 0x33, 0x12, 0x00, 0x00
  };
  uint8_t countedOut[sizeof(counted)], mixedOut[sizeof(mixed)];
  auto a = save<CountedQuote>(countedOut, quote), b = save<MixedQuote>(mixedOut, quote);
  ZuCheck(a && a.extent == sizeof(counted) && ZuBSpan{countedOut} == ZuBSpan{counted});
  ZuCheck(b && b.extent == sizeof(mixed) && ZuBSpan{mixedOut} == ZuBSpan{mixed});
  ZuCheck(verify<CountedQuote>(counted) && verify<MixedQuote>(mixed));
  mixedOut[4] = 1;
  auto wideID = verify<MixedQuote>(mixedOut);
  ZuCheck(!wideID && wideID.status == Status::WrongTemplate);
}

static void construction()
{
  ZuTestScope(construction);
  Ordered value{0x1516, 0x01020304};
  value.value(0xf1);
  constexpr uint8_t ordered[] = {
    0x08, 0x00, 0x05, 0x00, 0x09, 0x00, 0x00, 0x00,
    0x04, 0x03, 0x02, 0x01, 0x16, 0x15, 0xf1, 0x00
  };
  constexpr uint8_t alternate[] = {
    0x0a, 0x00, 0x06, 0x00, 0x09, 0x00, 0x00, 0x00,
    0x16, 0x15, 0x00, 0x00, 0x04, 0x03, 0x02, 0x01, 0xf1, 0x00
  };
  uint8_t originalOut[sizeof(ordered)], alternateOut[sizeof(alternate)];
  auto original = save<OrderedMessage>(originalOut, value);
  auto custom = save<AlternateMessage>(alternateOut, value);
  ZuCheck(original && ZuBSpan{originalOut} == ZuBSpan{ordered});
  ZuCheck(custom && ZuBSpan{alternateOut} == ZuBSpan{alternate});
  auto decoded = construct<AlternateMessage>(alternate);
  ZuCheck(decoded.is<Ordered>());
  if (decoded.is<Ordered>()) {
    const auto &got = decoded.p<Ordered>();
    ZuCheck(got.serial() == value.serial() && got.prefix() == value.prefix() &&
      got.value() == value.value());
  }
  Ordered existing{0, 0xabcdef};
  ZuCheck(load<OrderedMessage>(ordered, existing) && existing.prefix() == 0x1516 &&
    existing.serial() == 0xabcdef && existing.value() == 0xf1);
}

static void versionAndBounds()
{
  ZuTestScope(versionAndBounds);
  auto headerShort = verify<LittleQuote>({LittleWire, 7});
  auto blockShort = verify<LittleQuote>({LittleWire, sizeof(LittleWire) - 1});
  ZuCheck(!headerShort && headerShort.offset <= 7);
  ZuCheck(!blockShort && blockShort.offset <= sizeof(LittleWire) - 1);
  uint8_t older[sizeof(LittleWire)];
  for (unsigned i = 0; i < sizeof(older); ++i) older[i] = LittleWire[i];
  older[6] = 0;
  older[16] = 0xef;
  older[17] = 0xbe;
  auto checked = verify<LittleQuote>(older);
  ZuCheck(checked && checked.extent == sizeof(older));
  auto quantity = view<LittleQuote>(older).get<ZfField(Quote, quantity)>();
  ZuCheck(quantity.state == Presence::Absent);
  Quote value{.bidSize = 4, .quantity = 9};
  ZuCheck(update<LittleQuote>(older, value) && value.instrument == 0x01020304 &&
    value.bidSize == 4 && value.quantity == 7);
  ZuCheck(update<AdjustedQuote>(older, value) && value.quantity == 11);
}

static void catalog()
{
  ZuTestScope(catalog);
  unsigned selected = 0;
  auto visit = [&selected]<typename Entry>() { selected = Entry::SchemaID; };
  ZuCheck(Quotes::dispatch(7, 42, visit) && selected == 7);
  ZuCheck(Quotes::dispatch(8, 42, visit) && selected == 8);
  ZuCheck(!Quotes::dispatch(8, 43, visit) && selected == 8);

  auto visitWire = [&selected]<typename Entry>(auto values) {
    auto instrument = values.template get<ZfField(Quote, instrument)>();
    selected = instrument.value == 0x01020304 ? Entry::SchemaID : 0;
  };
  auto checked = dispatch<Schema<1>, Quotes>(LittleWire, visitWire);
  ZuCheck(checked && checked.extent == sizeof(LittleWire) && selected == 7);
  uint8_t bytes[sizeof(LittleWire)];
  for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = LittleWire[i];
  bytes[4] = 8;
  ZuCheck((dispatch<Schema<1>, Quotes>(bytes, visitWire) && selected == 8));
  bytes[4] = 9;
  auto unknown = verifyCatalog<Schema<1>, Quotes>(bytes);
  ZuCheck(!unknown && unknown.status == Status::UnknownIdentity);
}

static void scalarEncodings()
{
  ZuTestScope(scalarEncodings);
  constexpr uint8_t golden[] = {
    0x20, 0x00, 0x01, 0x00, 0x0a, 0x00, 0x00, 0x00,
    0xb9, 0x7f, 0xff, 0x98, 0xba, 0xdc, 0xfe,
    0xf8, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe,
    0x91, 0xad, 0x7f, 0x43, 0x04, 0x56, 0x0e, 0x2d, 0xb2, 0xf5, 0x6f, 0x40,
    0x00, 0x00, 0xc0, 0x7f, 0x41
  };
  uint8_t output[sizeof(golden)];
  Scalars original;
  auto written = save<ScalarMessage>(output, original);
  ZuCheck(written && written.extent == sizeof(golden) && ZuBSpan(output) == ZuBSpan(golden));
  auto values = view<ScalarMessage>(golden);
  auto missing = values.get<ZfField(Scalars, missing)>();
  ZuCheck(missing.state == Presence::Null && __builtin_isnan(missing.value));
  Scalars decoded{};
  decoded.sign8 = 0;
  decoded.pair = 0;
  decoded.missing = 5;
  ZuCheck(load<ScalarMessage>(golden, decoded) && decoded.sign8 == original.sign8 &&
    decoded.sign16 == original.sign16 && decoded.uint32 == original.uint32 &&
    decoded.sign64 == original.sign64 && decoded.single == original.single &&
    decoded.pair == original.pair && __builtin_isnan(decoded.missing) && decoded.letter == 'A');
  original.letter = 0x1f;
  ZuCheck(save<ScalarMessage>(output, original).status == Status::Range);
}

static void fixedArrays()
{
  ZuTestScope(fixedArrays);
  const uint8_t raw[] = {0, 0xff, 4};
  const int16_t numbers[] = {-2, 0x0102};
  constexpr uint8_t golden[] = {
    0x12, 0x00, 0x02, 0x00, 0x0a, 0x00, 0x00, 0x00,
    'M', 'S', 'F', 'T', 0x00, 0x00, 0x00, 0xff, 0x04, 0x00, 0xff, 0x04,
    0xff, 0xfe, 0x01, 0x02, 0x7e, 0x82
  };
  FixedValues original{
    .symbol = "MSFT", .token = ZuBSpan(raw), .owned = ZuBSpan(raw),
    .values = ZuSpan<const int16_t>(numbers), .side = 0x7e, .flags = 0x82
  };
  uint8_t output[sizeof(golden)];
  auto written = save<FixedMessage>(output, original);
  ZuCheck(written && written.extent == sizeof(golden) && ZuBSpan(output) == ZuBSpan(golden));
  auto values = view<FixedMessage>(output);
  auto token = values.get<ZfField(FixedValues, token)>(1);
  auto number = values.get<ZfField(FixedValues, values)>(1);
  auto mic = values.get<ZfField(FixedValues, mic)>(3);
  ZuCheck(token && token.value == 0xff && number && number.value == 0x0102 &&
    mic && mic.value == 'R');
  FixedValues decoded;
  ZuCheck(bool(load<FixedMessage>(output, decoded)));
  ZuCheck(decoded.symbol == "MSFT" &&
    decoded.symbol.data() == reinterpret_cast<char *>(output+8));
  ZuCheck(decoded.mic == "XEUR" && decoded.token.data() == output+14 && decoded.token == raw);
  ZuCheck(decoded.owned.data() != output+17 && ZuBSpan(decoded.owned) == ZuBSpan(raw) &&
    decoded.values.length() == 2 && decoded.values[0] == -2 && decoded.values[1] == 0x0102);
  ZuCheck(decoded.side == 0x7e && decoded.flags == 0x82);
  ZuCheck(verify<ClosedMessage>(output) &&
    load<ClosedMessage>(output, decoded).status == Status::Conversion);
  output[24] = Side::Sell;
  ZuCheck(load<ClosedMessage>(output, decoded).status == Status::Conversion);
  output[25] = 0x81;
  ZuCheck(load<ClosedMessage>(output, decoded) && decoded.side == Side::Sell &&
    decoded.flags == 0x81);
  output[17] = 7;
  ZuCheck(decoded.owned[0] == 0);
  original.token = ZuBSpan(raw, 2);
  ZuCheck(save<FixedMessage>(output, original).status == Status::Range);

  constexpr uint8_t emptyText[] = {3, 0, 3, 0, 10, 0, 0, 0, '?', 0, 0};
  OptionalText text{.text = "ABC"};
  ZuCheck(load<TextMessage>(emptyText, text) && !text.text);
  uint8_t textOutput[sizeof(emptyText)];
  ZuCheck(save<TextMessage>(textOutput, text) && ZuBSpan(textOutput) == ZuBSpan(emptyText));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall((checkWire<LittleQuote>), ZuBSpan{LittleWire});
  ZuTestCall((checkWire<BigQuote>), ZuBSpan{BigWire});
  ZuTestCall(widthAndCounts);
  ZuTestCall(construction);
  ZuTestCall(versionAndBounds);
  ZuTestCall(catalog);
  ZuTestCall(scalarEncodings);
  ZuTestCall(fixedArrays);
  return 0;
}

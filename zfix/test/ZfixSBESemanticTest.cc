//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZfixSBETime.hh>

#if defined(ZfixLib_HH) || defined(ZiLib_HH) || defined(ZtcpLib_HH)
#error standalone SBE semantic encodings acquired a session or networking dependency
#endif

using namespace ZuTestUtil;
using namespace ZuFieldProp;
using namespace ZfixSBE;

struct Values {
  Decimal				decimal{12345, -2};
  Decimal32<-2>				decimal32{12345};
  Decimal64<INT8_MIN>			decimal64{INT64_MAX};
  MonthYear				monthYear{2014, 6, UINT8_MAX, 3};
  UTCTimestamp<TimeUnit::Wire, 86400>	timestamp{1001, TimeUnit::Millisecond};
  UTCTimeOnly<>				time{37479123456000};
  TZTimestamp<TimeUnit::Wire>		zonedStamp{1379406600000000000, -6, 0};
  TZTimeOnly<>				zonedTime{510000000000, -6, 0};
  UTCDateOnly<>				utcDate{20000};
  LocalMktDate<86400>			localDate{1};
  FixedPrice				price{ZuDecimal{12345, 2}};
  FixedPrice				overridePrice{ZuDecimal{12345, 2}};
};

ZfStruct(, (Values, SBE),
  (decimal,	(SBE::ID<1>, SBE::Opt),					UDT),
  (decimal32,	(SBE::ID<2>),					UDT),
  (decimal64,	(SBE::ID<3>, SBE::Opt),				UDT),
  (monthYear,	(SBE::ID<4>, SBE::Opt),					UDT),
  (timestamp,	(SBE::ID<5>),					UDT),
  (time,	(SBE::ID<6>),					UDT),
  (zonedStamp,	(SBE::ID<7>),					UDT),
  (zonedTime,	(SBE::ID<8>),					UDT),
  (utcDate,	(SBE::ID<9>),					UDT),
  (localDate,	(SBE::ID<10>),					UDT),
  (price,	(SBE::ID<11>),					UDT),
  (overridePrice, (SBE::ID<12>, SBE::Exponent<-3>, SBE::Encoding<int32_t>), UDT));

using ValuesLE = MT<Values, 7, 42>;
using ValuesBE = MT<Values, 7, 42, Schema<0, ByteOrder::Big>>;

static constexpr uint8_t ValuesWireLE[] = {
  0x50, 0x00, 0x2a, 0x00, 0x07, 0x00, 0x00, 0x00,
  0x39, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfe,
  0x39, 0x30, 0x00, 0x00,
  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f,
  0xde, 0x07, 0x06, 0xff, 0x03,
  0xe9, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
  0x00, 0x10, 0xd7, 0x49, 0x16, 0x22, 0x00, 0x00,
  0x00, 0x50, 0xd4, 0x89, 0xfe, 0xa2, 0x24, 0x13, 0x09, 0xfa, 0x00,
  0x00, 0x6c, 0x5e, 0xbe, 0x76, 0x00, 0x00, 0x00, 0xfa, 0x00,
  0x20, 0x4e,
  0x01, 0x00,
  0x39, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x3a, 0xe2, 0x01, 0x00
};

static constexpr uint8_t ValuesWireBE[] = {
  0x00, 0x50, 0x00, 0x2a, 0x00, 0x07, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x39, 0xfe,
  0x00, 0x00, 0x30, 0x39,
  0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
  0x07, 0xde, 0x06, 0xff, 0x03,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0xe9, 0x03,
  0x00, 0x00, 0x22, 0x16, 0x49, 0xd7, 0x10, 0x00,
  0x13, 0x24, 0xa2, 0xfe, 0x89, 0xd4, 0x50, 0x00, 0x09, 0xfa, 0x00,
  0x00, 0x00, 0x00, 0x76, 0xbe, 0x5e, 0x6c, 0x00, 0xfa, 0x00,
  0x4e, 0x20,
  0x00, 0x01,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x39,
  0x00, 0x01, 0xe2, 0x3a
};

template <typename Entry>
static void wire(ZuBSpan golden)
{
  ZuTestScope(wire);
  alignas(8) uint8_t storage[sizeof(ValuesWireLE) + 1]{};
  ZuSpan<uint8_t> bytes{storage + 1, sizeof(ValuesWireLE)};
  Values values;
  ZuCheck(bool(save<Entry>(bytes, values)));
  ZuCheck(ZuBSpan{bytes} == golden);
  ZuCheck(bool(verify<Entry>(bytes)));
  auto viewed = view<Entry>(bytes);
  auto decimal = viewed.template get<ZfField(Values, decimal)>();
  auto clock = viewed.template get<ZfField(Values, time)>();
  auto month = viewed.template get<ZfField(Values, monthYear)>();
  auto exponent = decimal.value.template get<ZfField(Decimal, exponent)>();
  auto unit = clock.value.template get<UTCTimeOnly<>::UnitField>();
  auto day = month.value.template get<ZfField(MonthYear, day)>();
  ZuCheck(decimal && exponent && exponent.value == -2);
  ZuCheck(clock && unit && unit.value == TimeUnit::Nanosecond);
  ZuCheck(month && day.state == Presence::Null);

  Values decoded;
  decoded.decimal = {};
  decoded.decimal32 = {};
  decoded.decimal64 = {};
  decoded.monthYear = {};
  decoded.timestamp = {};
  decoded.time = {};
  decoded.time.unit = TimeUnit::Second;
  decoded.zonedStamp = {};
  decoded.zonedTime = {};
  decoded.utcDate = {};
  decoded.localDate = {};
  decoded.price = {};
  decoded.overridePrice = {};
  ZuCheck(bool(load<Entry>(bytes, decoded)));
  ZuCheck(decoded.decimal.mantissa == 12345 && decoded.decimal.exponent == -2);
  ZuCheck(decoded.decimal32.mantissa == 12345 && Decimal32<-2>::Exponent == -2);
  ZuCheck(decoded.decimal64.mantissa == INT64_MAX);
  ZuCheck(decoded.monthYear.year == 2014 && decoded.monthYear.month == 6 &&
    decoded.monthYear.day == UINT8_MAX && decoded.monthYear.week == 3);
  ZuCheck(decoded.timestamp.time == 1001 && decoded.timestamp.unit == TimeUnit::Millisecond);
  ZuCheck(decoded.time.time == 37479123456000 && decoded.time.unit == TimeUnit::Nanosecond);
  ZuCheck(decoded.zonedStamp.time == 1379406600000000000 &&
    decoded.zonedStamp.unit == TimeUnit::Nanosecond &&
    decoded.zonedStamp.timezoneHour == -6 && decoded.zonedStamp.timezoneMinute == 0);
  ZuCheck(decoded.zonedTime.time == 510000000000 &&
    decoded.zonedTime.timezoneHour == -6 && decoded.zonedTime.timezoneMinute == 0);
  ZuCheck(decoded.utcDate.days == 20000 && decoded.localDate.days == 1);
  ZuCheck(decoded.price.value == ZuDecimal(12345, 2));
  ZuCheck(decoded.overridePrice.value == ZuDecimal(12345, 2));

  values.decimal.exponent = INT8_MIN;
  values.decimal64 = {};
  values.monthYear.day = 17;
  values.monthYear.week = UINT8_MAX;
  ZuCheck(bool(save<Entry>(bytes, values)));
  ZuCheck(bytes[16] == 0x80);
  ZuCheck(bool(load<Entry>(bytes, decoded)));
  ZuCheck(decoded.decimal.mantissa == 12345 && decoded.decimal.exponent == INT8_MIN);
  ZuCheck(decoded.decimal64.mantissa == INT64_MIN);
  ZuCheck(decoded.monthYear.day == 17 && decoded.monthYear.week == UINT8_MAX);
  ZuCheck(!decoded.decimal.toDecimal(decoded.price.value));
  ZuCheck(!Decimal64<INT8_MIN>{INT64_MAX}.toDecimal(decoded.price.value));

  memset(bytes.data() + 8, 0, 8);
  bytes[Entry::Schema::Order == ByteOrder::Little ? 15 : 8] = 0x80;
  bytes[16] = 0x7f;
  bytes[29] = bytes[30] = 0xff;
  bytes[31] = 0;
  ZuCheck(bool(verify<Entry>(bytes)));
  viewed = view<Entry>(bytes);
  ZuCheck(viewed.template get<ZfField(Values, decimal)>().state == Presence::Null);
  ZuCheck(viewed.template get<ZfField(Values, monthYear)>().state == Presence::Null);
  ZuCheck(bool(load<Entry>(bytes, decoded)));
  ZuCheck(decoded.decimal.mantissa == INT64_MIN && decoded.decimal.exponent == INT8_MIN);
  ZuCheck(decoded.monthYear.year == UINT16_MAX && decoded.monthYear.day == UINT8_MAX &&
    decoded.monthYear.week == UINT8_MAX);

  values.decimal = {};
  values.monthYear = {};
  ZuCheck(bool(save<Entry>(bytes, values)));
  ZuCheck(bytes[Entry::Schema::Order == ByteOrder::Little ? 15 : 8] == 0x80);
  ZuCheck(bytes[16] == 0x80);
  ZuCheck(bytes[29] == 0xff && bytes[30] == 0xff && bytes[31] == 0 &&
    bytes[32] == 0xff && bytes[33] == 0xff);
  ZuCheck(bool(verify<Entry>(bytes)));
}

struct LargePrice {
  FixedPrice	price;
};

ZfStruct(, (LargePrice, SBE),
  (price, (SBE::ID<1>, SBE::Exponent<127>), UDT));

using LargePriceMT = MT<LargePrice, 7, 43>;

struct Alternate {
  TZTimeOnly<TimeUnit::Second>	time;
  MonthYear			monthYear;
  Decimal			decimal;
};

ZuStructFacet(SBEAlternate);
ZfStruct(, (Alternate, SBEAlternate),
  (time, (SBE::ID<1>),		UDT),
  (monthYear, (SBE::ID<2>),	UDT),
  (decimal, (SBE::ID<3>),	UDT));
using AlternateMT = MT<Alternate, 7, 44, Schema<>, ZuFacet::SBEAlternate>;

static void customFacet()
{
  ZuTestScope(customFacet);
  constexpr uint8_t golden[] = {
    0x18, 0x00, 0x2c, 0x00, 0x07, 0x00, 0x00, 0x00,
    0xfe, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfa, 0x1e,
    0xde, 0x07, 0x06, 0xff, 0x03,
    0x39, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfe
  };
  Alternate value{{510, -6, 30}, {2014, 6, UINT8_MAX, 3}, {12345, -2}};
  uint8_t bytes[sizeof(golden)];
  ZuCheck(bool(save<AlternateMT>(bytes, value)));
  ZuCheck(ZuBSpan{bytes} == ZuBSpan{golden});
  Alternate decoded;
  ZuCheck(bool(load<AlternateMT>(bytes, decoded)));
  ZuCheck(decoded.time.timezoneMinute == 30 && decoded.monthYear.week == 3 &&
    decoded.decimal.mantissa == 12345);
}

struct OptionalPrice : public FixedPrice {
  friend ZfProps<SBE::Opt> ZfStruct_Props(OptionalPrice *);
};

struct PricePair {
  OptionalPrice	required;
  OptionalPrice	optional;
};
ZfStruct(, (PricePair, SBEAlternate),
  (required,	(SBE::Optional<false>),	UDT),
  (optional,,				UDT));

struct PriceRow { PricePair prices; };
ZfStruct(, (PriceRow, SBEAlternate), (prices, (SBE::Inline), UDT));

struct PriceRows { ZtArray<PriceRow> rows; };
ZfStruct(, (PriceRows, SBEAlternate), (rows, (SBE::Group<PriceRow>), UDTVec));
using PriceRowsMT = MT<PriceRows, 7, 45, Schema<>, ZuFacet::SBEAlternate>;

static void nestedFacetOverride()
{
  ZuTestScope(nestedFacetOverride);
  constexpr uint8_t golden[] = {
    0, 0, 45, 0, 7, 0, 0, 0, 16, 0, 1, 0,
    0x39, 0x30, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0x80
  };
  PriceRows values;
  values.rows.push(PriceRow{});
  values.rows[0].prices.required.value = ZuDecimal{12345, 2};
  uint8_t bytes[sizeof(golden)];
  auto saved = save<PriceRowsMT>(bytes, values);
  ZuCheck(saved && saved.extent == sizeof(golden) && ZuBSpan{bytes} == ZuBSpan{golden});

  PriceRows decoded;
  auto loaded = load<PriceRowsMT>(bytes, decoded);
  ZuCheck(loaded && decoded.rows.length() == 1, (return));
  ZuCheck(decoded.rows[0].prices.required.value == ZuDecimal(12345, 2) &&
    decoded.rows[0].prices.optional.value.value == ZuDecimal::null());
  memcpy(bytes + 12, bytes + 20, 8);
  auto rejected = load<PriceRowsMT>(bytes, decoded);
  ZuCheck(rejected.status == Status::Range && rejected.offset == 12);

  values.rows[0].prices.required = {};
  rejected = save<PriceRowsMT>(bytes, values);
  ZuCheck(rejected.status == Status::Required && rejected.offset == 12);
}

static void nativeConversions()
{
  ZuTestScope(nativeConversions);
  ZuDecimal decimal;
  ZuCheck((Decimal{12345, -2}.toDecimal(decimal) && decimal == ZuDecimal(12345, 2)));
  ZuCheck((Decimal{100, -20}.toDecimal(decimal) &&
    decimal.value == 1));
  ZuCheck((!Decimal{99, -20}.toDecimal(decimal) && decimal.value == 1));
  ZuCheck((Decimal{0, 127}.toDecimal(decimal) && decimal.value == 0));
  ZuCheck((!Decimal{1, 127}.toDecimal(decimal) && decimal.value == 0));
  ZuCheck((Decimal{9, 19}.toDecimal(decimal) &&
    decimal == ZuDecimal{"90000000000000000000"}));
  ZuCheck((!Decimal{10, 19}.toDecimal(decimal) &&
    decimal == ZuDecimal{"90000000000000000000"}));
  ZuCheck(Decimal{}.toDecimal(decimal) && decimal.value == ZuDecimal::null());

  ZuTime time;
  ZuCheck((UTCTimestamp<TimeUnit::Wire, 86400>{1001, TimeUnit::Millisecond}.toTime(time) &&
    time.sec() == 86401 && time.nsec() == 1000000));
  ZuCheck((!UTCTimestamp<TimeUnit::Second>{UINT64_MAX - 1}.toTime(time) &&
    time.sec() == 86401));
  ZuCheck((!UTCTimeOnly<TimeUnit::Wire>{1, 5}.toTime(time)));
  ZuCheck((TZTimeOnly<TimeUnit::Second>{510, -6, 30}.toUTC(time) &&
    time.sec() == 23910 && time.nsec() == 0));
  ZuCheck((TZTimeOnly<TimeUnit::Second>{510, 5, 30}.toUTC(time) && time.sec() == -19290));
  ZuCheck((UTCDateOnly<>{20000}.toTime(time) && time.sec() == 1728000000));
  ZuCheck((LocalMktDate<86400>{1}.toTime(time) && time.sec() == 172800));
  ZuCheck((!UTCDateOnly<0, uint64_t>{UINT64_MAX - 1}.toTime(time)));
  ZuCheck(UTCTimestamp<>{}.toTime(time) && !*time);

  constexpr uint8_t large[] = {
    0x08, 0x00, 0x2b, 0x00, 0x07, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
  };
  LargePrice decoded;
  ZuCheck(bool(verify<LargePriceMT>(large)));
  auto result = load<LargePriceMT>(large, decoded);
  ZuCheck(result.status == Status::Conversion && result.offset == 8);

  uint8_t bytes[sizeof(ValuesWireLE)];
  Values values;
  values.overridePrice.value = ZuDecimal{2147483648, 3};
  result = save<ValuesLE>(bytes, values);
  ZuCheck(result.status == Status::Conversion && result.offset == 84);
  values.overridePrice.value = ZuDecimal{123456, 4};
  result = save<ValuesLE>(bytes, values);
  ZuCheck(result.status == Status::Conversion && result.offset == 84);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall((wire<ValuesLE>), ZuBSpan{ValuesWireLE});
  ZuTestCall((wire<ValuesBE>), ZuBSpan{ValuesWireBE});
  ZuTestCall(customFacet);
  ZuTestCall(nestedFacetOverride);
  ZuTestCall(nativeConversions);
  return 0;
}

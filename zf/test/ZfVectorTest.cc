//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZfCf.hh>
#include <zof/ZfCSV.hh>
#include <zof/ZfTuple.hh>

using namespace ZuTestUtil;

namespace VectorTest {

struct Row {
  using Bytes = ZtArray<uint8_t>;

  int128_t		i = 0;
  uint128_t		u = 0;
  ZtArray<ZtString<>>	cstrings, strings;
  ZtArray<Bytes>	bytes;
  ZtArray<int8_t>	i8;
  ZtArray<uint8_t>	u8;
  ZtArray<int16_t>	i16;
  ZtArray<uint16_t>	u16;
  ZtArray<int32_t>	i32;
  ZtArray<uint32_t>	u32;
  ZtArray<int64_t>	i64;
  ZtArray<uint64_t>	u64;
  ZtArray<int128_t>	i128;
  ZtArray<uint128_t>	u128;
  ZtArray<double>	reals;
  ZtArray<ZuFixed>	fixed;
  ZtArray<ZuDecimal>	decimal;
  ZtArray<ZuTime>	time;
  ZtArray<ZuDateTime>	dateTime;

  const auto &names() const { return cstrings; }
  void names(const auto &v) {
    cstrings.length(0);
    for (unsigned i = 0; i < v.length(); ++i)
      cstrings.push(static_cast<const char *>(v[i]));
  }
};

ZfStruct(, (Row, Cf, CSV),
  (i,,			Int128),
  (u,,			UInt128),
  ((names, Fn),,	CStringVec),
  (strings,,		StringVec),
  (bytes,,		BytesVec),
  (i8,,			Int8Vec),
  (u8,,			UInt8Vec),
  (i16,,		Int16Vec),
  (u16,,		UInt16Vec),
  (i32,,		Int32Vec),
  (u32,,		UInt32Vec),
  (i64,,		Int64Vec),
  (u64,,		UInt64Vec),
  (i128,,		Int128Vec),
  (u128,,		UInt128Vec),
  (reals,,		FloatVec),
  (fixed,,		FixedVec),
  (decimal,,		DecimalVec),
  (time,,		TimeVec),
  (dateTime,,		DateTimeVec));

static Row values()
{
  Row r;
  r.i = -(int128_t(1)<<100) - 1;
  r.u = (uint128_t(1)<<127) + 1;
  r.cstrings = {"one", "two, three"};
  r.strings = {"a;b", "", "a\"b"};
  r.bytes = {{0xff}, {0, 0xff}, {0x81, 2, 3}};
  r.i8 = {-12, 34};
  r.u8 = {12, 234, 2, 3, 4, 5, 6, 7, 8, 9};
  r.i16 = {-1234, 56};		r.u16 = {12, 54321};
  r.i32 = {-123456, 78};	r.u32 = {12, 3456789012U};
  r.i64 = {-(int64_t(1)<<56), 9};
  r.u64 = {7, uint64_t(1)<<63};
  r.i128 = {r.i, 7};		r.u128 = {7, r.u};
  r.reals = {-1.25, 4.5};
  r.fixed = {ZuFixed{-2.5}, ZuFixed{3.75}};
  r.decimal = {ZuDecimal{"-3.125"}, ZuDecimal{"4.25"}};
  r.time = {ZuTime{1710000000, 125000000}, ZuTime{1710003600, 250000000}};
  r.dateTime = {ZuDateTime{r.time[1]}, ZuDateTime{r.time[0]}};
  return r;
}

static void check(const Row &r, const Row &expected)
{
  ZuTestScopeRT(check);
  ZuUnroll::all<ZuActiveFields<Row>>([&r, &expected]<typename Field>() {
    ZuCheckRT(Field::get(r) == Field::get(expected), log_(Field::id()));
  });
}

struct Fmt : ZtFmt::Default {
  static constexpr ZuCSpan VecDelim() { return ", "; }
};

static void fields()
{
  ZuTestScopeRT(fields);
  Row src = values(), dst;
  ZfTupleSchema schema;
  for (auto field : ZfVFields<Row>())
    schema.addField(schema.addType(field->type->code), field->id);
  schema.finish();
  auto tuple = schema.alloc();
  ZtVFmt fmt{Fmt{}};
  ZuUnroll::all<ZuActiveFields<Row>>([&src, &dst, &fmt, &schema, tuple]<typename Field>() {
    constexpr unsigned code = Field::Code;
    constexpr unsigned i = ZuTypeIndex<Field, ZuActiveFields<Row>>{};
    ZfVField field{Field{}};
    ZtString<> text;
    field.get.print<code>(text, &src, i, &field, fmt);
    using Print = Field::Type::template Print<Fmt>;
    ZtString<> typed;
    typed << Print{Field::get(src)};
    ZuCheckRT(text == typed, log_(Field::id(), " ", text, " / ", typed));
    if constexpr (code == ZfFieldTC::Int128)
      ZuCheckRT(text == "-1267650600228229401496703205377");
    if constexpr (code == ZfFieldTC::UInt128)
      ZuCheckRT(text == "170141183460469231731687303715884105729");
    field.set.scan<code>(&dst, i, text, &field, fmt);
    ZuCheckRT(Field::get(dst) == Field::get(src), log_(Field::id(), " ", text));
    auto slot = schema.fields[i];
    slot->set.set<code>(tuple, i, field.get.get<code>(&dst, i));
    if constexpr (ZfFieldTC::IsVec<code>{}) {
      field.set.scan<code>(&dst, i, "[]", &field, fmt);
      ZuCheckRT(!Field::get(dst).length(), log_(Field::id()));
      // Assign from a view of the tuple's own storage.
      slot->set.set<code>(tuple, i, slot->get.get<code>(tuple, i));
    }
    ZtString<> stored;
    slot->get.print<code>(stored, tuple, i, slot, fmt);
    ZuCheckRT(stored == typed, log_(Field::id(), " ", stored, " / ", typed));
  });
  schema.free(tuple);
}

static void cf()
{
  ZuTestScopeRT(cf);
  Row src = values(), dst;
  for (unsigned i = 0; i < 2; ++i) {
    ZtString<> text;
    ZfCf::save(text, src);
    auto parsed = ZfCf::scan(text, {}, {});
    ZuCheckRT(parsed.p<0>() == int(text.length()));
    if (parsed.p<0>() < 0) return;
    ZfCf::handler<Row>(parsed.p<1>()).load(dst);
    ZuTestCallRT(check, dst, src);
    src = Row{};
  }
}

static void csv()
{
  ZuTestScopeRT(csv);
  Row src = values(), empty;
  ZtString<> text;
  auto writer = ZfCSV::write<Row>(text);
  ZuCheckRT(writer(src));
  ZuCheckRT(writer(empty));
  unsigned count = 0;
  Row dst;
  auto reader = ZfCSV::reader<Row>();
  auto load = [&count, &dst, &src, &empty](const auto &row) {
    for (unsigned i = 0; i < 2; ++i) {
      row.load(dst);
      ZuTestCallRT(check, dst, count ? empty : src);
    }
    ++count;
  };
  auto consumed = reader.process(text.span(), load);
  ZuCheckRT(consumed == int(text.length()));
  ZuCheckRT(count == 2);
}

} // VectorTest

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(VectorTest::fields);
  ZuTestCall(VectorTest::cf);
  ZuTestCall(VectorTest::csv);
}

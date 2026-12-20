//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <alloca.h>
#include <string.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmStackAvail.hh>
#include <zof/ZmThread.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtString.hh>
#include <zof/ZfbReflect.hh>
#include <zof/ZdbPQ.hh>

static auto localBufAllocator()
{
  static Zi::IOBufBuiltinAllocator<
    Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize, ZiIOBuf_Align,
    ZuStringT<"Zdb.PQTest">, ZiIOBuf_DefltVHMaxSize> storage;
  return &storage;
}

using namespace ZuTestUtil;

struct AlignedRow { ZuBSpan data; };
ZfStruct(, (AlignedRow, FB), (data, (FB::Align<32>), Bytes));
Zfb::AsTable<"test.AlignedRow"> ZfbFmt(AlignedRow *);

struct FloatRow {
  float real;
  ZtArray<float> values;
  ZtArray<const char *> names;
};
ZfStruct(, (FloatRow, FB),
  (real, (Ctor<0>, Deflt<1.5>), Float),
  (values, (Ctor<1>), FloatVec),
  (names, (Ctor<2>), CStringVec));
Zfb::AsTable<"test.FloatRow"> ZfbFmt(FloatRow *);

struct BoundRow {
  ZuCSpan text;
  ZuBSpan bytes;
  ZtArray<int8_t> a;
  ZtArray<int8_t> b;
};
ZfStruct(, (BoundRow, FB),
  (text,, String), (bytes,, Bytes), (a,, Int8Vec), (b,, Int8Vec));
Zfb::AsTable<"test.BoundRow"> ZfbFmt(BoundRow *);

static void paramPlanning()
{
  ZuTestScope(paramPlanning);
  namespace R = Zfb::Reflect;
  auto schemaBytes = ZtScratch(Zfb::Buffer, 0);
  Zfb::saveSchema<BoundRow>(schemaBytes);
  auto schema = Zdb_::Schema::from<BoundRow>(schemaBytes);
  auto native = ZfVFields<BoundRow>();
  auto fields = ZtScratch(ZdbPQ::XFields, 4);
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("text"), 0},
    "text", native[0], ZdbPQ::Value::Index<ZdbPQ::String>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("bytes"), 1},
    "bytes", native[1], ZdbPQ::Value::Index<ZdbPQ::Bytes>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("a"), 2},
    "a", native[2], ZdbPQ::Value::Index<ZdbPQ::Int8Vec>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("b"), 3},
    "b", native[3], ZdbPQ::Value::Index<ZdbPQ::Int8Vec>{}});
  const uint8_t byte[] = {1};
  BoundRow row{"x", byte, {1}, {1}};
  Zfb::IOBuilder<> input{localBufAllocator()->allocBuf()};
  input.finish(Zfb::save(input, row));
  auto source = input.buf();
  Zfb::TableView table{Zfb::root(source->cspan())};
  auto parts = ZtScratch(ZdbPQ::VarBufParts, 2);
  auto plan = [&parts, &fields, table]() {
    parts.length(0);
    return ZdbPQ::planTuple(parts, 4, fields, fields, table);
  };
  ZuCheck(plan() == 2 * ZdbPQ::vecSize(1, 1));
  // Synthetic wire length words exercise planning only, never verification or encoding.
  auto length = [&fields, table](unsigned i, unsigned n) {
    auto p = const_cast<uint8_t *>(Zfb::follow(R::address(table, fields[i])));
    Zfb::write<uint32_t>(p, n);
  };
  enum { Limit = Zdb_::MaxBufSize };
  length(0, Limit + 1);
  ZuCheck(plan() == UINT_MAX && !parts.length());
  length(0, 1);
  length(1, Limit + 1);
  ZuCheck(plan() == UINT_MAX && !parts.length());
  length(1, 1);
  unsigned n = (Limit - sizeof(ZdbPQ::VecHdr))/(sizeof(ZdbPQ::VecElem) + 1);
  length(2, n + 1);
  ZuCheck(plan() == UINT_MAX && !parts.length());
  length(2, n);
  length(3, n);
  ZuCheck(plan() == UINT_MAX && parts.length() == 1);
  length(2, 1);
  length(3, 1);
  ZuCheck(plan() == 2 * ZdbPQ::vecSize(1, 1));
}

static void floatWire()
{
  ZuTestScopeRT(floatWire);
  auto schemaBytes = ZtScratch(Zfb::Buffer, 0);
  Zfb::saveSchema<FloatRow>(schemaBytes);
  auto schema = Zdb_::Schema::from<FloatRow>(schemaBytes);
  auto native = ZfVFields<FloatRow>();
  auto fields = ZtScratch(ZdbPQ::XFields, 3);
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("real"), 0},
    "real", native[0], ZdbPQ::Value::Index<ZdbPQ::Float>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("values"), 1},
    "values", native[1], ZdbPQ::Value::Index<ZdbPQ::FloatVec>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("names"), 2},
    "names", native[2], ZdbPQ::Value::Index<ZdbPQ::StringVec>{}});
  ZuCheckRT(fields[0].float32 && fields[1].float32 && !fields[2].float32);
  memset(schemaBytes.data(), 0, schemaBytes.length());
  ZdbPQ::OIDs oids;
  oids.init(ZdbPQ::Value::Index<ZdbPQ::Float>{}, 701);
  oids.init(ZdbPQ::Value::Index<ZdbPQ::String>{}, 25);
  for (float real: {1.5f, -2.5f}) {
    FloatRow row{real, {-0.0f, 1.25f, -2.5f},
      {"", "short", "a CStringVec element longer than builtin string storage"}};
    Zfb::IOBuilder<> input{localBufAllocator()->allocBuf()};
    input.finish(Zfb::save(input, row));
    auto source = input.buf();
    Zfb::TableView fbo{Zfb::root(source->cspan())};
    auto parts = ZtScratch(ZdbPQ::VarBufParts, 2);
    unsigned size = ZdbPQ::planTuple(parts, 3, fields, fields, fbo);
    ZuCheckRT(size != UINT_MAX,
      log_("plan Float32 and CStringVec parameters"));
    if (size == UINT_MAX) continue;
    auto bytes = ZtScratch(ZdbPQ::VarBuf, size, size);
    auto values = ZtScratch(ZdbPQ::Tuple, 3);
    ZdbPQ::loadTuple(values, bytes.span(), parts.cspan(), oids,
      3, fields, fields, fbo);
    ZuCheckRT(double(values[0].p<ZdbPQ::Float>().v) == real,
      log_("Float32 scalar widens including omitted default"));
    ZuCheckRT(values[1].p<ZdbPQ::FloatVec>().v.length() == ZdbPQ::vecSize(3, 8),
      log_("Float32 vector uses double-width postgres encoding"));
    ZtString<> printed;
    printed << values[2];
    ZuCheckRT(printed == "[\"\",\"short\","
      "\"a CStringVec element longer than builtin string storage\"]",
      log_("PostgreSQL vector diagnostics print every element"));
    ZdbPQ::Builder output{localBufAllocator()->allocBuf()};
    output.finish(ZdbPQ::saveTuple(output, fields, fields, 2, values));
    auto dest = output.buf();
    ZuCheckRT(dest && Zfb::verify<FloatRow>(dest->cspan()),
      log_("Float32 result wire layout"));
    if (!dest) continue;
    auto view = Zfb::view<FloatRow>(dest->cspan());
    ZuCheckRT(view.get<ZfField(FloatRow, real)>() == real,
      log_("Float32 scalar round trip"));
    auto reals = view.get<ZfField(FloatRow, values)>();
    ZuCheckRT(reals.length() == 3 && reals[0] == 0 &&
      reals[1] == 1.25f && reals[2] == -2.5f,
      log_("Float32 vector stride round trip"));
    auto names = view.get<ZfField(FloatRow, names)>();
    ZuCheckRT(names.length() == 3 && ZuCSpan{names[0]} == "" && ZuCSpan{names[1]} == "short" &&
      ZuCSpan{names[2]} == "a CStringVec element longer than builtin string storage",
      log_("CStringVec borrowed input round trip"));
  }
}

static void fieldAlignment()
{
  ZuTestScope(fieldAlignment);
  auto bytes = ZtScratch(Zfb::Buffer, 0);
  Zfb::saveSchema<AlignedRow>(bytes);
  auto schema = Zdb_::Schema::from<AlignedRow>(bytes);
  Zdb_::XField field{schema.view, schema.field("data"), ZfFieldIndex(AlignedRow, data)};
  ZuCHECK(field.align == 32 && field.bufAlign == 32, "resolve forced alignment");
  auto fields = ZtScratch(ZdbPQ::XFields, 1);
  fields.push(ZdbPQ::XField{
    field, "data", nullptr, ZdbPQ::Value::Index<ZdbPQ::Bytes>{}});
  auto values = ZtScratch(ZdbPQ::Tuple, 1);
  ZuBSpan data{"alignment"};
  values.push(ZdbPQ::Value{data});
  ZdbPQ::Builder builder{localBufAllocator()->allocBuf()};
  builder.finish(ZdbPQ::saveTuple(builder, fields, fields, 1, values));
  auto buf = builder.buf();
  ZuCHECK(buf && Zfb::verify<AlignedRow>(buf->cspan()), "aligned store output");
  if (!buf) return;
  auto result = Zfb::view<AlignedRow>(buf->cspan()).get<ZfField(AlignedRow, data)>();
  ZuCHECK(result == data, "preserve bytes");
  ZuCHECK(!(uintptr_t(result.data()) & (field.align - 1)), "cached alignment reaches writer");
}

static void vectorLayout()
{
  ZuTestScope(vectorLayout);
  ZuCHECK(ZdbPQ::vecSize(0, 8) == sizeof(ZdbPQ::VecHdr),
      "empty vector header size");
  ZuCHECK(ZdbPQ::vecSize(3, 8) ==
      sizeof(ZdbPQ::VecHdr) + 3 * (sizeof(ZdbPQ::VecElem) + 8),
      "decimal vector wire size");
}

template <typename P>
static ZuBSpan wire(const ZdbPQ::Value &value)
{
  constexpr unsigned I = ZdbPQ::Value::Index<P>{};
  return ZuBSpan{ZuCSpan{value.data<I>(), value.length<I>()}};
}

template <typename P, typename T>
static bool wireRoundTrip(T input, ZuBSpan expected)
{
  constexpr unsigned I = ZdbPQ::Value::Index<P>{};
  ZdbPQ::Value param{P{input}}, result;
  auto bytes = wire<P>(param);
  return bytes == expected &&
    result.load<I>(reinterpret_cast<const char *>(expected.data()), expected.length()) &&
    T(result.p<P>().v) == input &&
    !result.load<I>(reinterpret_cast<const char *>(expected.data()), expected.length() - 1);
}

template <typename P, typename T>
static bool unsignedWire(T input)
{
  uint8_t bytes[sizeof(T)];
  for (unsigned i = 0; i < sizeof(T); ++i)
    bytes[i] = uint8_t(input >> ((sizeof(T) - i - 1)<<3));
  return wireRoundTrip<P>(input, bytes);
}

static void scalarWire()
{
  ZuTestScope(scalarWire);
  using namespace ZdbPQ;
  ZuCHECK(unsignedWire<UInt8>(uint8_t(0xff)), "unsigned 8-bit maximum");
  ZuCHECK(unsignedWire<UInt16>(uint16_t(0xabcd)), "unsigned 16-bit byte order");
  ZuCHECK(unsignedWire<UInt32>(uint32_t(0xfedcba98)), "unsigned 32-bit byte order");
  ZuCHECK(unsignedWire<UInt64>(uint64_t(0x0123456789abcdef)), "unsigned 64-bit byte order");
  ZuCHECK(unsignedWire<UInt128>(~uint128_t(0)), "unsigned 128-bit maximum");
  constexpr auto Min = int128_t(uint128_t(1)<<127);
  constexpr auto Max = int128_t(~(uint128_t(1)<<127));
#if ZdbPQ_USE_PGXS
  uint8_t min8[] = {0x80}, zero8[] = {0}, max8[] = {0x7f};
  uint8_t min128[16] = {0x80}, zero128[16] = {}, max128[16];
  memset(max128, 0xff, sizeof(max128));
  max128[0] = 0x7f;
#else
  uint8_t min8[] = {0}, zero8[] = {0x80}, max8[] = {0xff};
  uint8_t min128[16] = {}, zero128[16] = {0x80}, max128[16];
  memset(max128, 0xff, sizeof(max128));
#endif
  ZuCHECK(wireRoundTrip<Int8>(int8_t(-128), min8), "signed 8-bit minimum");
  ZuCHECK(wireRoundTrip<Int8>(int8_t(0), zero8), "signed 8-bit zero");
  ZuCHECK(wireRoundTrip<Int8>(int8_t(127), max8), "signed 8-bit maximum");
  ZuCHECK(wireRoundTrip<Int128>(Min, min128), "signed 128-bit minimum");
  ZuCHECK(wireRoundTrip<Int128>(int128_t(0), zero128), "signed 128-bit zero");
  ZuCHECK(wireRoundTrip<Int128>(Max, max128), "signed 128-bit maximum");
  ZuCHECK(wireRoundTrip<Decimal>(ZuDecimal::null(), min128), "Decimal sentinel");
  uint8_t unit[16] = {};
  unit[0] = zero128[0];
  unit[15] = 1;
  ZuCHECK(wireRoundTrip<Decimal>(int128_t(1), unit), "Decimal unit at scale 10^18");
#if !ZdbPQ_USE_PGXS
  Value a{Int128{Min}}, b{Int128{0}}, c{Int128{Max}};
  ZuCHECK(wire<Int128>(a) < wire<Int128>(b) && wire<Int128>(b) < wire<Int128>(c),
    "portable signed byte order");
#endif
}

struct CodecRow {
  using Times = ZtArray<ZuTime, ZtArrayHeapID<"ZdbPQ.Test.Times">>;
  ZuDecimal	decimal;
  ZuDateTime	date;
  Times		times;
  ZtBitmap	bitmap;
};
ZfStruct(, (CodecRow, FB),
  (decimal,, Decimal), (date,, DateTime), (times,, TimeVec), (bitmap,, UDT));
Zfb::AsTable<"test.CodecRow"> ZfbFmt(CodecRow *);

static void codecTuple()
{
  ZuTestScopeRT(codecTuple);
  using namespace ZdbPQ;
  auto schemaBytes = ZtScratch(Zfb::Buffer, 0);
  Zfb::saveSchema<CodecRow>(schemaBytes);
  auto schema = Zdb_::Schema::from<CodecRow>(schemaBytes);
  auto native = ZfVFields<CodecRow>();
  auto fields = ZtScratch(XFields, 4);
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("decimal"), 0},
    "decimal", native[0], Value::Index<Decimal>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("date"), 1},
    "date", native[1], Value::Index<DateTime>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("times"), 2},
    "times", native[2], Value::Index<TimeVec>{}});
  fields.push(ZdbPQ::XField{
    Zdb_::XField{schema.view, schema.field("bitmap"), 3},
    "bitmap", native[3], Value::Index<Bitmap>{}});
  OIDs oids;
  oids.init(Value::Index<Time>{}, 17);
  {
    // The first projected parameter is the second native field. Make its
    // default depend on the index so a projection ordinal cannot pass.
    auto date = *native[1];
    date.constant.get_.dateTime = [](const void *, unsigned i) {
      return ZuDateTime{ZuTime{100 + i, 0}};
    };
    fields[1].vfield = &date;
    auto projection = ZtScratch(XFieldIxs, 1);
    projection.push(1);
    auto params = ZtScratch(Tuple, 1);
    loadTuple(params, {}, {}, oids, 1, fields, projection, {});
    auto value = Native<DateTime>::load(params[0].p<Value::Index<DateTime>{}>());
    ZuCheckRT(value.as_time().sec() == 101);
    fields[1].vfield = native[1];
  }
  Value prior;
  for (unsigned pass = 0; pass < 4; ++pass) {
    auto decimal = pass == 0 ? ZuDecimal{"1.2"} : pass == 1 ? ZuDecimal{"1.200"} :
      pass == 2 ? ZuDecimal{"99999999999999999999.999999999999999999"} : ZuDecimal{};
    auto instant = pass == 0 ? ZuTime{-1, 999999999} : pass == 1 ? ZuTime{0, 1} : ZuTime{};
    CodecRow row{decimal, ZuDateTime{instant}, {}, {}};
    if (pass < 3) row.times = {ZuTime{-1, -1}, ZuTime{0, 1000000000}, ZuTime{}};
    if (pass < 3) {
      row.bitmap.data.length(3);
      row.bitmap.data[0] = 1;
      row.bitmap.data[1] = 0x100;
      row.bitmap.data[2] = 0;
    }
    Zfb::IOBuilder<> input{localBufAllocator()->allocBuf()};
    input.finish(Zfb::save(input, row));
    auto source = input.buf();
    Zfb::TableView fbo{Zfb::root(source->cspan())};
    auto parts = ZtScratch(VarBufParts, 2);
    unsigned size = planTuple(parts, 4, fields, fields, fbo);
    ZuCheckRT(size == vecSize(row.times.length(), sizeof(Time)) +
      (row.bitmap.data.length() + BitmapHdrWords) * sizeof(BitmapWord),
      log_("tuple plans the vector and bitmap widths"));
    if (size == UINT_MAX) continue;
    auto bytes = ZtScratch(VarBuf, size, size);
    auto params = ZtScratch(Tuple, 4);
    loadTuple(params, bytes.span(), parts.cspan(), oids, 4, fields, fields, fbo);
    if (pass == 0) prior = params[0];
    if (pass == 1)
      ZuCheckRT(wire<Decimal>(prior) == wire<Decimal>(params[0]),
	log_("equivalent decimal spellings use equal keys"));
    if (pass < 2) {
      uint8_t expected[16] = {};
      if (pass == 0) {
	memset(expected, 0xff, 8);
	expected[12] = 0x3b;
	expected[13] = 0x9a;
	expected[14] = 0xc9;
	expected[15] = 0xff;
      } else {
	expected[15] = 1;
      }
#if !ZdbPQ_USE_PGXS
      expected[0] ^= 0x80;
      expected[8] ^= 0x80;
#endif
      ZuCheckRT(wire<DateTime>(params[1]) == ZuBSpan{expected},
	log_("exact timestamp bytes on either side of the epoch"));
    }
    constexpr unsigned BitmapIx = Value::Index<Bitmap>{};
    ZuCheckRT(params[3].data<BitmapIx>() != nullptr, log_("empty bitmap is a binary parameter"));
    auto words = wire<Bitmap>(params[3]);
    if (pass < 3) {
      uint8_t expected[24] = {};
      expected[7] = 1;
      expected[14] = 1;
      ZuBSpan bitmap{words.data() + BitmapHdrWords * sizeof(BitmapWord), sizeof(expected)};
      ZuCheckRT(bitmap == ZuBSpan{expected}, log_("big-endian bitmap words keep trailing zero"));
    }
    auto results = ZtScratch(Tuple, 4);
    for (unsigned i = 0; i < 4; ++i) {
      Value value;
      auto ok = ZuSwitch::dispatch<Value::N>(fields[i].type,
	[&value, &param = params[i]](auto I) {
	  return value.load<I>(param.data<I>(), param.length<I>());
	});
      ZuCheckRT(ok, log_("load tuple result"));
      if (!ok) return;
      results.push(ZuMv(value));
    }
    Builder output{localBufAllocator()->allocBuf()};
    output.finish(saveTuple(output, fields, fields, 2, results));
    auto dest = output.buf();
    ZuCheckRT(dest && Zfb::verify<CodecRow>(dest->cspan()), log_("verify tuple result"));
    if (!dest) continue;
    auto view = Zfb::view<CodecRow>(dest->cspan());
    auto resultDecimal = view.get<ZfField(CodecRow, decimal)>();
    ZuCheckRT(resultDecimal == decimal,
      log_("decimal conversion matches native PQ behavior"));
    auto resultTime = view.get<ZfField(CodecRow, date)>().as_time();
    ZuCheckRT(resultTime.sec() == instant.sec() && resultTime.nsec() == instant.nsec(),
      log_("DateTime retains PQ time representation"));
    auto times = view.get<ZfField(CodecRow, times)>();
    ZuCheckRT(times.length() == row.times.length(), log_("time vector length"));
    if (times.length() == row.times.length())
      for (unsigned i = 0; i < times.length(); ++i)
	ZuCheckRT(times[i].sec() == row.times[i].sec() && times[i].nsec() == row.times[i].nsec(),
	  log_("time vector preserves noncanonical components and sentinel"));
    auto bitmap = view.get<ZfField(CodecRow, bitmap)>();
    ZuCheckRT(bitmap.data.cspan() == row.bitmap.data.cspan(),
      log_("bitmap round trip retains all words"));
  }
}

static void malformedWire()
{
  ZuTestScope(malformedWire);
  using namespace ZdbPQ;
  Value value;
  constexpr unsigned I = Value::Index<Int8Vec>{};
  uint8_t empty[] = {0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 17};
  ZuCHECK(value.load<I>(reinterpret_cast<const char *>(empty), sizeof(empty)),
    "server empty vector has a 12-byte header");
  const uint8_t one[] = {0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 17,
    0, 0, 0, 1,  0, 0, 0, 1,  0, 0, 0, 1,  0x42};
  auto load = [&value](ZuBSpan bytes) {
    return value.load<I>(reinterpret_cast<const char *>(bytes.data()), bytes.length());
  };
  ZuCHECK(load(one), "one decimal-width element");
  for (unsigned n = 0; n < sizeof(one); ++n)
    ZuCHECK(!load(ZuBSpan{one, n}), "truncated vector rejected");
  uint8_t bad[sizeof(one)];
  memcpy(bad, one, sizeof(one));
  bad[3] = 2;
  ZuCHECK(!load(bad), "multidimensional vector rejected");
  memcpy(bad, one, sizeof(one));
  bad[19] = 2;
  ZuCHECK(!load(bad), "unexpected lower bound rejected");
  memcpy(bad, one, sizeof(one));
  bad[23] = 0;
  ZuCHECK(!load(bad), "wrong decimal element width rejected");
  memset(bad + 20, 0xff, 4);
  ZuCHECK(!load(bad), "SQL null element rejected");
  ZuCHECK(!value.load<Value::Index<Bitmap>{}>("0", 1), "unaligned bitmap rejected");
}

static void paramBounds()
{
  ZuTestScopeRT(paramBounds);
  auto rejected = [](auto fn) { return fn() == UINT_MAX; };
  enum { Limit = Zdb_::MaxBufSize };
  ZuCheckRT(ZdbPQ::sizeAdd(0, Limit) == unsigned(Limit));
  ZuCheckRT(rejected([] { return ZdbPQ::sizeAdd(0, uint64_t(Limit) + 1); }));
  ZuCheckRT(ZdbPQ::sizeAdd(Limit - 1, 1) == unsigned(Limit));
  ZuCheckRT(rejected([] { return ZdbPQ::sizeAdd(Limit, 1); }));
  ZuCheckRT(rejected([] { return ZdbPQ::sizeAdd(UINT64_MAX, 1); }));
  ZuCheckRT(rejected([] { return ZdbPQ::sizeAdd(1, UINT64_MAX); }));
  // Distinct decimal-width postgres array encodings, without allocating payloads.
  for (unsigned width: {1U, 2U, 4U, 8U, 12U, 16U}) {
    unsigned n = (Limit - sizeof(ZdbPQ::VecHdr))/(sizeof(ZdbPQ::VecElem) + width);
    ZuCheckRT(ZdbPQ::vecSize(n, width) ==
      sizeof(ZdbPQ::VecHdr) + n * (sizeof(ZdbPQ::VecElem) + width));
    ZuCheckRT(rejected([n, width] { return ZdbPQ::vecSize(n + 1, width); }));
  }
  ZuCheckRT(rejected([] { return ZdbPQ::vecSize(UINT_MAX, UINT_MAX); }));
  ZuCheckRT(ZdbPQ::vecVarSize(2, [](unsigned i) { return i + 1; }) ==
    sizeof(ZdbPQ::VecHdr) + 2 * sizeof(ZdbPQ::VecElem) + 3);
  unsigned head = sizeof(ZdbPQ::VecHdr) + sizeof(ZdbPQ::VecElem);
  ZuCheckRT(ZdbPQ::vecVarSize(1, [head](unsigned) { return Limit - head; }) ==
    unsigned(Limit));
  ZuCheckRT(rejected([head] {
    return ZdbPQ::vecVarSize(1, [head](unsigned) { return uint64_t(Limit) - head + 1; });
  }));
  ZuCheckRT(rejected([] {
    return ZdbPQ::vecVarSize(2, [](unsigned) { return unsigned(Limit)/2; });
  }));
  ZuCheckRT(rejected([] {
    return ZdbPQ::vecVarSize(1, [](unsigned) { return UINT64_MAX; });
  }));
}

static void paramLayout()
{
  ZuTestScopeRT(paramLayout);
  for (unsigned n : {0U, 1U, 32U, Zdb_::maxFields() + 4}) {
    for (bool types : {false, true}) {
      auto words = ZdbPQ::ParamLayout::words(n, types);
      auto buf = ZmScratch(
	uintptr_t, words, ZdbPQ::QueryParams::VHeap);
      ZdbPQ::ParamLayout layout(buf.data(), n, types);
      if (!n) {
	ZuCheckRT(!layout.oids && !layout.values &&
	    !layout.lengths && !layout.formats,
	  log_("zero parameter layout"));
	continue;
      }
      ZuCheckRT(bool(layout.oids) == types,
        log_("optional OID region"));
      ZuCheckRT(layout.values && layout.lengths && layout.formats,
        log_("parameter regions"));
      ZuCheckRT(reinterpret_cast<uintptr_t>(layout.values) %
	  alignof(const char *) == 0,
        log_("value alignment"));
      ZuCheckRT(reinterpret_cast<uintptr_t>(layout.lengths) %
	  alignof(int) == 0,
        log_("length alignment"));
      ZuCheckRT(reinterpret_cast<uintptr_t>(layout.formats) %
	  alignof(int) == 0,
        log_("format alignment"));
    }
  }
}

static void paramFallback()
{
  ZuTestScope(paramFallback);
  bool queryHeap = false, prepHeap = false;
  bool resultHeap = false, offsetHeap = false;
  ZmThread thread{[
      &queryHeap, &prepHeap, &resultHeap, &offsetHeap]() {
    unsigned avail = ZmStackAvail();
    if (avail > 4096) {
      auto pad = static_cast<volatile uint8_t *>(alloca(avail - 4096));
      pad[0] = 0;
    }
    unsigned n = Zdb_::maxFields() + 4;
    auto self = ZmSelf();
    auto stack = reinterpret_cast<uint8_t *>(self->stackAddr());
    auto end = stack + self->stackSize();
    auto outside = [stack, end](const void *ptr_) {
      auto ptr = reinterpret_cast<const uint8_t *>(ptr_);
      return ptr < stack || ptr >= end;
    };
    unsigned queryWords = ZdbPQ::ParamLayout::words(n, true);
    auto query = ZmScratch(
      uintptr_t, queryWords, ZdbPQ::QueryParams::VHeap);
    queryHeap = outside(query.data());
    unsigned prepWords = ZdbPQ::ParamLayout::words(n, false);
    auto prep = ZmScratch(
      uintptr_t, prepWords, ZdbPQ::PrepParams::VHeap);
    prepHeap = outside(prep.data());
    auto result = ZmScratch(
      ZdbPQ::Value, n, ZdbPQ::ResultTuple::VHeap);
    resultHeap = outside(result.data());
    auto offsets = ZmScratch(
      ZdbPQ::SavedOffset, n, ZdbPQ::SavedOffsets::VHeap);
    offsetHeap = outside(offsets.data());
  }, ZmThreadParams{}.name("pqScratch").stackSize(64U<<10)};
  ZuCHECK(!thread.join(), "scratch worker");
  ZuCHECK(queryHeap, "query parameter fallback");
  ZuCHECK(prepHeap, "prepared parameter fallback");
  ZuCHECK(resultHeap, "result tuple fallback");
  ZuCHECK(offsetHeap, "saved offset fallback");
}

static ZdbPQ::XFields testFields(unsigned n)
{
  ZdbPQ::XFields fields;
  fields.size(n);
  for (unsigned i = 0; i < n; i++) {
    ZdbPQ::IDString id;
    id << char('a' + i);
    fields.push(ZdbPQ::XField{{}, ZuMv(id), nullptr, 0});
  }
  return fields;
}

static ZdbPQ::XKey testKey(unsigned n, uint64_t descending)
{
  ZdbPQ::XKey key;
  key.fields.size(n);
  unsigned count = 0;
  for (unsigned i = 0; i < n; i++) {
    bool descend = descending & (uint64_t(1) << i);
    count += descend;
    key.fields.push(ZdbPQ::XKeyField{
      ZdbPQ::XFieldIx(i), uint8_t(descend)});
  }
  key.descending = count;
  key.direction = !count ? ZdbPQ::XKey::Ascending :
    count == n ? ZdbPQ::XKey::Descending : ZdbPQ::XKey::Mixed;
  return key;
}

static void continuationSQL()
{
  ZuTestScope(continuationSQL);
  auto fields = testFields(3);
  auto param = [](ZdbPQ::SQLString &sql, unsigned i) {
    sql << '$' << (i + 1) << "::int8";
  };
  {
    auto key = testKey(3, 0);
    ZdbPQ::SQLString sql;
    ZdbPQ::continuation(sql, fields, key, 0, false, param);
    ZuCHECK(sql == "(\"a\",\"b\",\"c\")>("
      "$1::int8,$2::int8,$3::int8)", "ascending continuation");
  }
  {
    auto key = testKey(3, 7);
    ZdbPQ::SQLString sql;
    ZdbPQ::continuation(sql, fields, key, 1, true, param);
    ZuCHECK(sql == "(\"b\",\"c\")<=("
      "$2::int8,$3::int8)", "descending continuation");
  }
  {
    auto key = testKey(3, 2);
    ZdbPQ::SQLString sql;
    ZdbPQ::continuation(sql, fields, key, 0, true, param);
    ZuCHECK(sql == "\"a\">=$1::int8 AND ("
      "\"a\">$1::int8 OR (\"a\"=$1::int8 AND ("
      "\"b\"<$2::int8 OR (\"b\"=$2::int8 AND ("
      "\"c\">=$3::int8)))))", "mixed continuation");
  }
}

static void continuationGrowth()
{
  ZuTestScopeRT(continuationGrowth);
  unsigned prior = 0;
  auto param = [](ZdbPQ::SQLString &sql, unsigned i) {
    sql << '$' << (i + 1) << "::int8";
  };
  for (unsigned n = 2; n <= 8; n++) {
    auto fields = testFields(n);
    auto key = testKey(n, 0x2aa);
    ZdbPQ::SQLString sql;
    ZdbPQ::continuation(sql, fields, key, 0, false, param);
    unsigned length = sql.length();
    if (prior)
      ZuCheckRT(length - prior < 50,
        log_("linear continuation growth"));
    prior = length;
  }
}

static void continuationCombinations()
{
  ZuTestScopeRT(continuationCombinations);
  auto param = [](ZdbPQ::SQLString &sql, unsigned i) {
    sql << '$' << (i + 1) << "::int8";
  };
  for (unsigned n = 1; n <= 4; n++) {
    auto fields = testFields(n);
    for (uint64_t mask = 0; mask < (uint64_t(1) << n); mask++) {
      auto key = testKey(n, mask);
      for (unsigned begin = 0; begin <= n; begin++)
	for (bool inclusive : {false, true}) {
	  ZdbPQ::SQLString sql;
	  ZdbPQ::continuation(
	    sql, fields, key, begin, inclusive, param);
	  unsigned opens = 0, closes = 0, params = 0;
	  for (char c : ZuCSpan{sql}) {
	    opens += c == '(';
	    closes += c == ')';
	    params += c == '$';
	  }
	  ZuCheckRT(opens == closes,
	    log_("balanced continuation expression"));
	  unsigned m = n - begin;
	  unsigned expected = begin == n ? 0 :
	    key.direction == ZdbPQ::XKey::Mixed ?
	    2 * m : m;
	  ZuCheckRT(params == expected,
	    log_("linear parameter references"));
	}
    }
  }
}

static void catalogMatching()
{
  ZuTestScope(catalogMatching);
  auto fields = testFields(2);
  auto key = testKey(2, 2);
  key.fields[1].flags |= ZdbPQ::XKeyField::IndexDesc;
  ZdbPQ::IndexRow valid{
    .indexID = "table_0",
    .fieldID = "a",
    .oid = 20,
    .field = 1,
    .nKey = 2,
    .nTotal = 2,
    .unique = true,
    .descending = false
  };
  auto matches = [&fields, &key](const ZdbPQ::IndexRow &row,
      bool oidMatch = true) {
    ZdbPQ::IndexMatch match;
    return ZdbPQ::matchIndex(
      match, "table_0", fields, key, 0, row, oidMatch);
  };
  ZuCHECK(matches(valid), "valid first catalog row");
  {
    ZdbPQ::IndexMatch match;
    ZuCHECK(ZdbPQ::matchIndex(
	match, "table_0", fields, key, 0, valid, true), "first field");
    auto second = valid;
    second.fieldID = "b";
    second.field = 2;
    second.descending = true;
    ZuCHECK(ZdbPQ::matchIndex(
	match, "table_0", fields, key, 0, second, true), "second field");
    ZuCHECK(match.next == 2, "complete index");
    ZuCHECK(!ZdbPQ::matchIndex(
	match, "table_0", fields, key, 0, second, true), "duplicate row");
  }
  {
    ZdbPQ::IndexMatch missing;
    ZuCHECK(ZuNull(missing.next), "missing index sentinel");
  }
#define Mismatch(member, value, label) do { \
    auto row = valid; \
    row.member = value; \
    ZuCHECK(!matches(row), label); \
  } while (false)
  Mismatch(indexID, ZuCSpan{"table_1"}, "index name mismatch");
  Mismatch(unique, false, "uniqueness mismatch");
  Mismatch(nKey, 1U, "key field count mismatch");
  Mismatch(nTotal, 3U, "included field mismatch");
  Mismatch(field, 2U, "ordinal gap");
  Mismatch(fieldID, ZuCSpan{"b"}, "field name mismatch");
  Mismatch(descending, true, "direction mismatch");
#undef Mismatch
  ZuCHECK(!matches(valid, false), "OID type mismatch");
}

static void catalogScale()
{
  ZuTestScopeRT(catalogScale);
  auto fields = testFields(1);
  auto key = testKey(1, 0);
  for (unsigned i = 0; i < Zdb_::maxKeys(); i++) {
    ZdbPQ::IDString id;
    id << "table_" << ZuBoxed(i);
    ZdbPQ::IndexRow row{
      .indexID = id,
      .fieldID = "a",
      .oid = 20,
      .field = 1,
      .nKey = 1,
      .nTotal = 1,
      .unique = !i,
      .descending = false
    };
    ZdbPQ::IndexMatch match;
    ZuCheckRT(ZdbPQ::matchIndex(
	match, id, fields, key, Zdb_::KeyID(i), row, true),
      log_("maximum-key catalog match"));
  }
}

static void ipOffset()
{
  ZuTestScopeRT(ipOffset);
  for (ZiIP ip : {ZiIP{"192.0.2.1"}, ZiIP{"2001:db8::1"}}) {
    ZdbPQ::IP packed;
    ZuCheckRT(packed.ziIP(ip),
      log_("pack IP"));
    constexpr unsigned I = ZdbPQ::Value::Index<ZdbPQ::IP>{};
    ZdbPQ::Value value{packed};
    ZdbPQ::Builder fbb{localBufAllocator()->allocBuf()};
    ZdbPQ::SavedOffset saved;
    ZdbPQ::Offsets offsets{&saved};
    ZdbPQ::saveOffset<I>(fbb, offsets, {}, value);
    auto value_ = offsets.shift();
    ZuCheckRT(value_.offset != 0,
      log_("saved IP offset"));
    ZuCheckRT(value_.ipType == ip.type(),
      log_("saved IP discriminator"));
  }
}

namespace ZdbPQ {

struct FailureUnitTest {
  static ZmRef<Store> fixture(ZiMultiplex *mx) {
    auto cf = ZfCf::scan("thread: 3, connect: unused", {}, new ZfCf::Defines{});
    auto iface = ZdbStore();
    auto store = ZmRef<Store>{static_cast<Store *>(iface)};
    if (!iface->init(cf.p<1>().ptr(), mx, 1, {}).is<Zdb_::InitData>()) Zm::exit(1);
    return store;
  }

  // The scheduler barriers retire callbacks before their captured state.
  // @z{push; disable: escaping_callback_borrow}
  static void loopFailure() {
    ZuTestScopeRT(loopFailure);
    ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) { s.nThreads(3); })
      .rxThread(1).txThread(2)};
    bool started = mx.start();
    ZuCheckRT(started);
    if (!started) return;
    ZuGuard stopMx{[&mx] { mx.stop(); }};

    enum { Submitter, Owner, Send };
    for (auto source : {Submitter, Owner, Send}) {
      auto store = fixture(&mx);
      ZmSemaphore entered, release, done;
      unsigned callbacks = 0, wakes = 0;
      uint64_t generation = 0;
      bool latchOrder = false, notifiedOnOwner = false;
      store->run([
	store = store.ptr(), source, &mx, &generation, &callbacks,
	&notifiedOnOwner, &done, &latchOrder, &wakes, &entered, &release
      ]() {
	generation = store->m_loopGeneration;
	// The invalid option creates a PGconn without any socket or server.
	store->m_conn = PQconnectStart("zdbpq_invalid_connection_option=1");
	if (!store->m_conn) Zm::exit(1);
	store->m_failFn = [store, &mx, &callbacks, &notifiedOnOwner, &done](ZeException) {
	  ++callbacks;
	  notifiedOnOwner = mx.invoked(3) && store->m_failed;
	  done.post();
	};
	if (source == Send) {
	  store->m_startState.phase(StartState::Size);
	  store->m_queue.push(Work::Task{Work::Start{}});
	  store->send();
	  latchOrder = store->m_failed && store->m_terminal && !callbacks &&
	    store->m_queue.count_() == 1;
	} else if (source == Owner) {
	  store->loopFailed(generation, ZeEXCEPT(Fatal, "ZdbPQTest", "owner loop failure"));
	  latchOrder = store->m_failed && !callbacks;
	  store->loopFailed(generation, ZeEXCEPT(Fatal, "ZdbPQTest", "duplicate owner failure"));
	} else {
	  mx.wakeFn(3, [&wakes] { ++wakes; });
	  entered.post();
	  release.wait();
	  latchOrder = !store->m_failed && !callbacks;
	}
      });
      if (source == Submitter) {
	entered.wait();
	store->loopFailed(generation, ZeEXCEPT(Fatal, "ZdbPQTest", "scheduler wake failure"));
	store->loopFailed(generation, ZeEXCEPT(Fatal, "ZdbPQTest", "duplicate wake failure"));
	release.post();
      }
      if (done.timedwait(Zm::now() + ZuTime{10})) Zm::exit(1);
      ZmBlock<>{}([store = store.ptr(), &mx, &latchOrder](auto wake) {
	mx.push([store, &mx, &latchOrder, wake = ZuMv(wake)]() mutable {
	  mx.wakeFn(3, {});
	  latchOrder &= !store->m_queue.count_() && !store->m_sent.count_();
	  PQfinish(store->m_conn);
	  store->m_conn = nullptr;
	  wake();
	}, 3);
      });
      store->final();
      ZuCheckRT(latchOrder && notifiedOnOwner && callbacks == 1 && wakes == 0);
    }
  }

  static void startupFailures() {
    ZuTestScopeRT(startupFailures);
    ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) { s.nThreads(3); })
      .rxThread(1).txThread(2)};
    bool running = mx.start();
    ZuCheckRT(running);
    if (!running) return;
    ZuGuard stopMx{[&mx] { mx.stop(); }};
    for (bool paired : {true, false}) {
      auto store = fixture(&mx);
      unsigned starts = 0, runtime = 0;
      bool original = false, closed = false;
      ZmSemaphore ready, loopReady;
      store->run([
	store = store.ptr(), &mx, paired, &runtime, &starts,
	&original, &closed, &ready, &loopReady
      ]() {
	store->m_conn = PQconnectStart("zdbpq_invalid_connection_option=1");
	if (!store->m_conn) Zm::exit(1);
	store->m_eventLoop.init(&mx, 3, {});
	store->m_failFn = [&runtime](ZeException) { ++runtime; };
	store->m_startFn = [store, &starts, &original, &closed, &ready](
	    Zdb_::StartResult result) {
	  ++starts;
	  if (result.is<Zdb_::Event>()) {
	    ZtString<> diagnostic;
	    diagnostic << result.p<Zdb_::Event>();
	    original = strstr(diagnostic.data(), "original startup diagnostic");
	  }
	  closed = !store->m_conn && !store->m_failed && !store->m_startError;
	  ready.post();
	};
	auto originalError = [] {
	  return ZeEXCEPT(Fatal, "ZdbPQTest", "original startup diagnostic");
	};
	if (paired) {
	  store->m_loopSetup = true;
	  store->loopFailed(store->m_loopGeneration, originalError());
	  store->loopFailed(store->m_loopGeneration,
	    ZeEXCEPT(Fatal, "ZdbPQTest", "duplicate setup error"));
	  store->start_failed(false, ZeEXCEPT(Fatal, "ZdbPQTest", "generic start error"));
	} else {
	  store->m_eventLoop.start(
	    [store, originalError, &loopReady](ZiEvent::StartResult result) {
	      if (result.is<ZeException>()) Zm::exit(1);
	      store->loopFailed(store->m_loopGeneration, originalError());
	      loopReady.post();
	    });
	}
      });
      if (!paired) {
	if (loopReady.timedwait(Zm::now() + ZuTime{10})) Zm::exit(1);
	store->run([] {});
      }
      if (ready.timedwait(Zm::now() + ZuTime{10})) Zm::exit(1);
      ZmBlock<>{}([store = store.ptr()](auto wake) { store->run(ZuMv(wake)); });
      store->final();
      ZuCheckRT(starts == 1 && !runtime && original && closed);
    }
  }

  // @z{pop}

  static void sizeResult() {
    ZuTestScopeRT(sizeResult);
    auto measure = [](ExecStatusType status, int oid, int format, int columns,
	int rows, unsigned valueBytes, bool null) {
      auto res = PQmakeEmptyPGresult(nullptr, status);
      if (!res) Zm::exit(1);
      ZuGuard clear{[res] { PQclear(res); }};
      PGresAttDesc attr[2]{};
      for (int i = 0; i < columns; ++i) {
	attr[i].typid = oid;
	attr[i].typlen = sizeof(uint64_t);
	attr[i].format = format;
      }
      if (!PQsetResultAttrs(res, columns, attr)) Zm::exit(1);
      char zero[sizeof(uint64_t)]{};
      if (null) valueBytes = 0;
      for (int i = 0; i < rows; ++i)
	for (int j = 0; j < columns; ++j)
	  if (!PQsetvalue(res, i, j, null ? nullptr : zero, valueBytes)) Zm::exit(1);
      uint64_t bytes = 1;
      return Store::loadSize(res, bytes) && !bytes;
    };
    constexpr unsigned width = sizeof(uint64_t);
    ZuCheckRT(measure(PGRES_TUPLES_OK, 20, 1, 1, 1, width, false),
      log_("zero is a valid binary int8 size"));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 20, 1, 1, 0, width, false));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 20, 1, 1, 2, width, false));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 20, 1, 2, 1, width, false));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 20, 1, 1, 1, width, true));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 20, 1, 1, 1, width - 1, false));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 20, 0, 1, 1, width, false));
    ZuCheckRT(!measure(PGRES_TUPLES_OK, 17, 1, 1, 1, width, false));
  }
};

} // ZdbPQ

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(paramPlanning);
  ZuTestCall(floatWire);
  ZuTestCall(fieldAlignment);
  ZuTestCall(vectorLayout);
  ZuTestCall(scalarWire);
  ZuTestCall(codecTuple);
  ZuTestCall(malformedWire);
  ZuTestCall(paramBounds);
  ZuTestCall(paramLayout);
  ZuTestCall(paramFallback);
  ZuTestCall(continuationSQL);
  ZuTestCall(continuationGrowth);
  ZuTestCall(continuationCombinations);
  ZuTestCall(catalogMatching);
  ZuTestCall(catalogScale);
  ZuTestCall(ipOffset);
  ZuTestCall(ZdbPQ::FailureUnitTest::sizeResult);
  ZuTestCall(ZdbPQ::FailureUnitTest::loopFailure);
  ZuTestCall(ZdbPQ::FailureUnitTest::startupFailures);
  return 0;
}

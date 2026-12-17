//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>

#include <zof/Zfb.hh>

#include "ZarrowTest.hh"

using namespace ZuTestUtil;
using namespace ZarrowTest;

using Maker = Zfb::Builder<Zfb::ArrayStorage<8>>;

static void frame(Bytes &out, Maker &builder, unsigned header, int tag, ZuBSpan data)
{
  auto t = builder.startTable();
  builder.field<int16_t>(t, 0, 4, 0);
  builder.field<uint8_t>(t, 1, tag, 0);
  builder.fieldOffset(t, 2, header);
  uint64_t padded = (data.length() + 7) & ~uint64_t(7);
  builder.field<int64_t>(t, 3, padded, 0);
  auto flat = builder.finish(builder.endTable(t));
  uint64_t metadata = (flat.length() + 7) & ~uint64_t(7);
  auto start = out.length();
  out.length(start + 8 + metadata + padded);
  auto p = out.data() + start;
  memset(p, 0, 8 + metadata + padded);
  Zfb::write<uint32_t>(p, UINT32_MAX);
  Zfb::write<uint32_t>(p + 4, metadata);
  memcpy(p + 8, flat.data(), flat.length());
  if (data) memcpy(p + 8 + metadata, data.data(), data.length());
}

static Result<> fixture(
  RecordBatch &saved, int tag, int bits, int unit, int64_t rows, ZuBSpan values)
{
  Bytes out;
  {
    Zfb::Buffer metadata;
    Zfb::ArrayStorage<8> storage{metadata};
    Maker builder{storage};
    auto t = builder.startTable();
    switch (tag) {
      case 2: builder.field<int32_t>(t, 0, bits, 0); break;
      case 7:
	builder.field<int32_t>(t, 0, 38, 0);
	builder.field<int32_t>(t, 1, unit, 0);
	builder.field<int32_t>(t, 2, bits, 128);
	break;
      case 9:
	builder.field<int32_t>(t, 1, bits, 32);
	// Time has the same default unit as Date and Duration.
	[[fallthrough]];
      case 8: case 18: builder.field<int16_t>(t, 0, unit, 1); break;
      default: builder.field<int16_t>(t, 0, unit, 0); break;
    }
    auto type = builder.endTable(t);
    auto name = builder.string("value");
    t = builder.startTable();
    builder.fieldOffset(t, 0, name);
    builder.field<uint8_t>(t, 2, tag, 0);
    builder.fieldOffset(t, 3, type);
    Zfb::Offset field = builder.endTable(t);
    auto fields = builder.offsets({&field, 1});
    t = builder.startTable();
    builder.fieldOffset(t, 1, fields);
    frame(out, builder, builder.endTable(t), 1, {});
  }
  {
    Zfb::Buffer metadata;
    Zfb::ArrayStorage<8> storage{metadata};
    Maker builder{storage};
    auto nodes = builder.vector(1, 16, 8, [rows](uint8_t *p) {
      Zfb::write<int64_t>(p, rows);
      Zfb::write<int64_t>(p + 8, 0);
    });
    auto buffers = builder.vector(2, 16, 8, [values](uint8_t *p) {
      memset(p, 0, 32);
      Zfb::write<int64_t>(p + 24, values.length());
    });
    auto node = builder.startTable();
    builder.field<int64_t>(node, 0, rows, 0);
    builder.fieldOffset(node, 1, nodes);
    builder.fieldOffset(node, 2, buffers);
    frame(out, builder, builder.endTable(node), 3, values);
  }
  StreamReader reader{{}, [&saved](RecordBatch batch) {
    batch.own();
    saved = ZuMv(batch);
  }, {}};
  auto result = reader.feed(Buffer{out});
  if (result.is<ZeException>()) return result;
  return reader.finish();
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  Field fields[] = {{"b", ZfFieldTC::Bool}, {"f", ZfFieldTC::Float},
    {"d", ZfFieldTC::Decimal}, {"t", ZfFieldTC::Time}, {"bytes", ZfFieldTC::Bytes}};
  auto schema = take(Schema::make(fields));
  uint8_t bits[] = {0, 1, ZuCmp<uint8_t>::null()};
  double floats[] = {-0.0, HUGE_VAL, ZuCmp<double>::null()};
  ZuDecimal decimals[] = {ZuDecimal{1}, ZuDecimal{-2}, {}};
  ZuTime times[] = {{-1, 900000000}, {0, 0}, {}};
  uint8_t invalidUTF8[] = {0, 0xff};
  ZuBSpan bytes[] = {invalidUTF8, {}, {invalidUTF8 + 1, 1}};
  Columns columns;
  columns.push(take(Array::fixed(ZfFieldTC::Bool, 3, Buffer::copy(raw(bits)))));
  columns.push(take(Array::fixed(ZfFieldTC::Float, 3, Buffer::copy(raw(floats)))));
  columns.push(take(Array::fixed(ZfFieldTC::Decimal, 3, Buffer::copy(raw(decimals)))));
  columns.push(take(Array::fixed(ZfFieldTC::Time, 3, Buffer::copy(raw(times)))));
  columns.push(take(Array::copy(ZfFieldTC::Bytes, bytes)));
  invalidUTF8[1] = 1;
  bytes[0] = {};
  Bytes image;
  StreamWriter writer{collect(image)};
  ZuCHECK(ok(writer.open(schema, Compression::Plain, {})));
  ZuCHECK(ok(writer.write(take(RecordBatch::make(schema, 3, ZuMv(columns))), {})));
  ZuCHECK(ok(writer.finish({})));

  RecordBatch saved;
  StreamReader reader{{}, [&saved](RecordBatch batch) {
    batch.own();
    saved = ZuMv(batch);
  }, {}};
  ZuCHECK(ok(reader.feed(Buffer{image})));
  ZuCHECK(saved.rows() == 3);
  if (!saved.rows()) return 1;
  auto out = saved.columns();
  ZuCHECK(!out[0].null(0) && out[0].values<uint8_t>()[1] == 1 && out[0].null(2));
  ZuCHECK(signbit(out[1].values<double>()[0]) && isinf(out[1].values<double>()[1]));
  ZuCHECK(out[1].null(2) && out[2].null(2) && out[3].null(2));
  ZuCHECK(out[2].values<ZuDecimal>()[1] == ZuDecimal{-2});
  ZuCHECK(out[3].values<ZuTime>()[0].sec() == -1 &&
    out[3].values<ZuTime>()[0].nsec() == 900000000);
  ZuCHECK(out[4].bytes(0).length() == 2 && out[4].bytes(0)[1] == 0xff && out[4].null(1));
  Field unsupported[] = {{"x", ZfFieldTC::Int128}};
  ZuCHECK(Schema::make(unsupported).is<ZeException>());

  KeyValue extension[] = {{"ARROW:extension:name", "test.customint"}};
  Field extended[] = {{"x", ZfFieldTC::Int32, false, false, extension}};
  ZuCHECK(Schema::make(extended).is<ZeException>());

  constexpr uint32_t padded[] = {42, 0};
  ZuCHECK(ok(fixture(saved, 2, 32, 0, 1, raw(padded))));
  ZuCHECK(saved.rows() == 1 && saved.columns()[0].values<uint32_t>()[0] == 42);
  ZuCHECK(fixture(saved, 2, 32, 0, 3, raw(padded)).is<ZeException>());

  constexpr uint8_t aligned[64] = {42};
  ZuCHECK(ok(fixture(saved, 2, 32, 0, 1, aligned)));
  constexpr uint8_t oversized[72] = {42};
  ZuCHECK(fixture(saved, 2, 32, 0, 1, oversized).is<ZeException>());

  constexpr uint8_t unsigned8[] = {0, 255};
  ZuCHECK(ok(fixture(saved, 2, 8, 0, 2, unsigned8)));
  ZuCHECK(saved.rows() == 2 && !saved.columns()[0].null(0) && saved.columns()[0].null(1));

  constexpr uint16_t half[] = {0x8000, 0x7c00, 0x7e00};
  ZuCHECK(ok(fixture(saved, 3, 16, 0, 3, raw(half))));
  auto widened = saved.columns()[0].values<double>();
  ZuCHECK(widened.length() == 3 && signbit(widened[0]) && isinf(widened[1]) &&
    ZuCmp<double>::null(widened[2]));

  constexpr int32_t coefficients[] = {12345, -12345};
  ZuCHECK(ok(fixture(saved, 7, 32, 2, 2, raw(coefficients))));
  auto normal = saved.columns()[0].values<ZuDecimal>();
  ZuCHECK(normal.length() == 2 && normal[0].value == int128_t(12345)*10000000000000000LL &&
    normal[1].value == -normal[0].value);
  uint8_t wide[32] = {};
  wide[24] = 1; // 2^192
  ZuCHECK(ok(fixture(saved, 7, 256, 58, 1, wide)));
  ZuCHECK(saved.columns()[0].values<ZuDecimal>()[0].value == 627710173538668076LL);
  ZuCHECK(ok(fixture(saved, 7, 256, 0, 1, wide)));
  ZuCHECK(saved.columns()[0].null(0));
  ZuCHECK(ok(fixture(saved, 7, 256, INT32_MAX, 1, wide)));
  ZuCHECK(saved.columns()[0].values<ZuDecimal>()[0].value == 0);

  constexpr int32_t date[] = {-1, 0};
  ZuCHECK(ok(fixture(saved, 8, 32, 0, 2, raw(date))));
  ZuCHECK(saved.columns()[0].values<ZuTime>()[0].sec() == -86400);
  constexpr int64_t badDate[] = {-1};
  ZuCHECK(fixture(saved, 8, 64, 1, 1, raw(badDate)).is<ZeException>());
  constexpr int32_t time[] = {86399999};
  ZuCHECK(ok(fixture(saved, 9, 32, 1, 1, raw(time))));
  ZuCHECK(saved.columns()[0].values<ZuTime>()[0] == ZuTime(86399, 999000000));
  constexpr int64_t timestamp[] = {-1};
  ZuCHECK(ok(fixture(saved, 10, 64, 3, 1, raw(timestamp))));
  ZuCHECK(saved.columns()[0].values<ZuTime>()[0] == ZuTime(-1, 999999999));
  constexpr int64_t duration[] = {INT64_MAX};
  ZuCHECK(fixture(saved, 18, 64, 1, 1, raw(duration)).is<ZeException>());

}

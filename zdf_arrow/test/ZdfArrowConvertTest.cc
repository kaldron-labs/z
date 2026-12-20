//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>

#include <zof/Zfb.hh>

#include "ZdfArrowTest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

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

static bool agreement = true;

static Result<> fixture(
  BatchView &saved, int tag, int bits, int unit, int64_t rows, ZuBSpan values,
  Zdf::TblIOContext *counts = nullptr, ZuBSpan bitmap = {}, uint64_t nulls = 0)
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
    auto nodes = builder.vector(1, 16, 8, [rows, nulls](uint8_t *p) {
      Zfb::write<int64_t>(p, rows);
      Zfb::write<int64_t>(p + 8, nulls);
    });
    auto buffers = builder.vector(2, 16, 8, [values, bitmap](uint8_t *p) {
      memset(p, 0, 32);
      Zfb::write<int64_t>(p + 8, bitmap.length());
      Zfb::write<int64_t>(p + 16, bitmap ? 8 : 0);
      Zfb::write<int64_t>(p + 24, values.length());
    });
    auto node = builder.startTable();
    builder.field<int64_t>(node, 0, rows, 0);
    builder.fieldOffset(node, 1, nodes);
    builder.fieldOffset(node, 2, buffers);
    Bytes payload;
    if (bitmap) {
      payload.length(8);
      memset(payload.data(), 0, 8);
      memcpy(payload.data(), bitmap.data(), bitmap.length());
    }
    payload.append(values.data(), values.length());
    frame(out, builder, builder.endTable(node), 3, payload);
  }
  StreamReader reader{{}, [&saved](const BatchView &batch) {
    saved = take(batch.own());
  }, {}};
  Batch native;
  StreamReader owned{{}, [&native](Batch batch) { native = ZuMv(batch); }, {}};
  auto first = owned.feed(Buffer{out});
  saved = BatchView{};
  probe() = {};
  auto result = reader.feed(Buffer{out});
  if (first.is<ZeException>() != result.is<ZeException>()) agreement = false;
  else if (result.is<ZeException>()) {
    ZeLogBuf a, b;
    auto &e = first.p<ZeException>();
    auto &f = result.p<ZeException>();
    e.l(a, e);
    f.l(b, f);
    agreement &= !native && !saved.rows() && ZuCSpan{a} == ZuCSpan{b};
  } else if (native && saved.rows() == native->rows && saved.columns().length() == 1) {
    auto view = saved.columns()[0].values();
    native->columns[0]->data.dispatch([view](auto, auto span) {
      agreement &= view.length() == sizeof(*span.data())*span.length() &&
	!memcmp(view.data(), span.data(), view.length());
    });
  } else agreement = false;
  if (result.is<ZeException>()) return result;
  if (counts) *counts = reader.context();
  return reader.finish();
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  FieldMeta fields[] = {{"b", ZfFieldTC::BoolVec}, {"f", ZfFieldTC::FloatVec},
    {"d", ZfFieldTC::DecimalVec}, {"t", ZfFieldTC::TimeVec}, {"bytes", ZfFieldTC::BytesVec}};

  uint8_t bits[] = {0, 1, ZuCmp<uint8_t>::null()};
  double floats[] = {-0.0, HUGE_VAL, ZuCmp<double>::null()};
  ZuDecimal decimals[] = {ZuDecimal{1}, ZuDecimal{-2}, {}};
  ZuTime times[] = {{-1, 900000000}, {0, 0}, {}};
  uint8_t invalidUTF8[] = {0, 0xff};
  ZuBSpan bytes[] = {invalidUTF8, {}, {invalidUTF8 + 1, 1}};
  auto input = batch(3, column(bits), column(floats), column(decimals),
    column(times), column(bytes));
  Bytes image;
  StreamWriter writer{collect(image)};
  ZuCHECK(ok(writer.open(*input, {fields}, Compression::Plain, {})));
  ZuCHECK(ok(writer.write(input, {})));
  ZuCHECK(ok(writer.finish({})));

  BatchView saved;
  StreamReader reader{{}, [&saved](const BatchView &batch) {
    saved = take(batch.own());
  }, {}};
  ZuCHECK(ok(reader.feed(Buffer{image})));
  auto counts = reader.context();
  ZuCHECK(!counts.rounded && !counts.clamped && !counts.nulled && !counts.zeroed);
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
  FieldMeta unsupported[] = {{"x", ZfFieldTC::Int128Vec}};
  int128_t number[] = {1};
  StreamWriter reject{collect(image)};
  ZuCHECK(reject.open(*batch(1, column(number)), {unsupported}, -1, {}).is<ZeException>());
  KeyValue extension[] = {{"ARROW:extension:name", "test.customint"}};
  FieldMeta extended[] = {{"x", ZfFieldTC::Int32Vec, extension}};
  int32_t scalar[] = {1};
  ZuCHECK(reject.open(*batch(1, column(scalar)), {extended}, -1, {}).is<ZeException>());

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
  ZuCHECK(ok(fixture(saved, 7, 256, 58, 1, wide, &counts)));
  ZuCHECK(counts.rounded == 1 && !counts.zeroed && !counts.nulled && !counts.clamped);
  ZuCHECK(saved.columns()[0].values<ZuDecimal>()[0].value == 627710173538668076LL);
  ZuCHECK(ok(fixture(saved, 7, 256, 0, 1, wide, &counts)));
  ZuCHECK(counts.nulled == 1 && !counts.rounded && !counts.zeroed && !counts.clamped);
  ZuCHECK(saved.columns()[0].null(0));
  ZuCHECK(ok(fixture(saved, 7, 256, INT32_MAX, 1, wide, &counts)));
  ZuCHECK(counts.zeroed == 1 && !counts.rounded && !counts.nulled && !counts.clamped);
  ZuCHECK(saved.columns()[0].values<ZuDecimal>()[0].value == 0);
  constexpr int32_t mixed[] = {0, 100, 101, -101, 1, -1};
  ZuCHECK(ok(fixture(saved, 7, 32, 20, 6, raw(mixed), &counts)));
  ZuCHECK(counts.inRows == 6 && counts.outRows == 6 && !counts.error.type());
  ZuCHECK(counts.rounded == 2 && counts.zeroed == 2 && !counts.nulled && !counts.clamped);

  constexpr int32_t date[] = {-1, 0};
  ZuCHECK(ok(fixture(saved, 8, 32, 0, 2, raw(date))));
  ZuCHECK(saved.columns()[0].values<ZuDateTime>()[0].as_time().sec() == -86400);
  constexpr int64_t badDate[] = {-1};
  ZuCHECK(fixture(saved, 8, 64, 1, 1, raw(badDate)).is<ZeException>());
  constexpr int32_t time[] = {86399999};
  ZuCHECK(ok(fixture(saved, 9, 32, 1, 1, raw(time))));
  ZuCHECK(saved.columns()[0].values<ZuDateTime>()[0].as_time() == ZuTime(86399, 999000000));
  constexpr int64_t timestamp[] = {-1};
  ZuCHECK(ok(fixture(saved, 10, 64, 3, 1, raw(timestamp))));
  ZuCHECK(saved.columns()[0].values<ZuDateTime>()[0].as_time() == ZuTime(-1, 999999999));
  ZuCHECK(ok(fixture(saved, 18, 64, 3, 1, raw(timestamp))));
  ZuCHECK(saved.columns()[0].values<ZuTime>()[0] == ZuTime(-1, 999999999));
  constexpr int64_t duration[] = {INT64_MAX};
  ZuCHECK(ok(fixture(saved, 18, 64, 1, 1, raw(duration))));
  ZuTime elapsed[] = {{0, -1}};
  ZuDateTime stamp[] = {{-1, 999999999}};
  FieldMeta temporal[] = {{"duration", ZfFieldTC::TimeVec}, {"instant", ZfFieldTC::DateTimeVec}};
  auto timed = batch(1, column(elapsed), column(stamp));
  Bytes encoded;
  StreamWriter clock{collect(encoded)};
  ZuCHECK(ok(clock.open(*timed, {temporal}, -1, {})));
  auto size = encoded.length();
  ZuTime overflow[] = {saved.columns()[0].values<ZuTime>()[0]};
  ZuDateTime bad[] = {{0, -1}};
  ZuCHECK(clock.write(batch(1, column(overflow), column(stamp)), {}).is<ZeException>());
  ZuCHECK(clock.write(batch(1, column(elapsed), column(bad)), {}).is<ZeException>());
  ZuCHECK(size == encoded.length() && ok(clock.write(timed, {})) && ok(clock.finish({})));
  Batch result;
  StreamReader timesIn{{}, [&result](Batch data) { result = ZuMv(data); }, {}};
  ZuCHECK(ok(timesIn.feed(Buffer{encoded})) && result &&
    values<ZuTime>(result, 0)[0] == ZuTime(-1, 999999999) &&
    values<ZuDateTime>(result, 1)[0].as_time() == ZuTime(-1, 999999999));

  ZuDecimal invalid[] = {ZuDecimal{0}};
  invalid[0].value = ZuDecimal::maximum() + 1;
  uint8_t zero[] = {0};
  ZuBSpan huge[] = {zero, {zero, INT32_MAX}};
  FieldMeta checks[] = {{"coefficient", ZfFieldTC::DecimalVec}, {"body", ZfFieldTC::BytesVec}};
  auto malformed = batch(1, column(invalid), column(huge));
  Bytes errors;
  StreamWriter strict{collect(errors)};
  ZuCHECK(ok(strict.open(*malformed, {checks}, -1, {})));
  ZuCHECK(strict.write(malformed, {}).is<ZeException>());
  ZuCHECK(strict.write(batch(2, column(decimals), column(huge)), {}).is<ZeException>());
  ZuCHECK(fixture(saved, 10, 64, 0, 1, raw(duration)).is<ZeException>());
  constexpr int32_t extreme[] = {INT32_MAX};
  ZuCHECK(fixture(saved, 8, 32, 0, 1, raw(extreme)).is<ZeException>());
  constexpr int64_t reserved[] = {(int64_t(INT32_MIN) - 2440588)*86400};
  constexpr int64_t adjacent[] = {reserved[0] + 86400};
  ZuCHECK(fixture(saved, 10, 64, 0, 1, raw(reserved)).is<ZeException>());
  ZuCHECK(ok(fixture(saved, 10, 64, 0, 1, raw(adjacent))));
  uint8_t absent[] = {0};
  ZuCHECK(ok(fixture(saved, 10, 64, 0, 1, raw(reserved), nullptr, absent, 1)));
  ZuCHECK(saved.columns()[0].null(0));

  uint8_t inputBytes[256];
  for (unsigned i = 0; i < 256; ++i) inputBytes[i] = i;
  auto octets = batch(256, column(inputBytes), column(inputBytes));
  FieldMeta pair[] = {{"bool", ZfFieldTC::BoolVec}, {"number", ZfFieldTC::UInt8Vec}};
  Bytes wire;
  StreamWriter pack{collect(wire)};
  ZuCHECK(ok(pack.open(*octets, {pair}, -1, {})) &&
    ok(pack.write(octets, {})) && ok(pack.finish({})));
  Batch unpacked;
  StreamReader unpack{{}, [&unpacked](Batch batch) { unpacked = ZuMv(batch); }, {}};
  ZuCHECK(ok(unpack.feed(Buffer{wire})) && unpacked && unpacked->rows == 256);
  if (!unpacked) return 1;
  bool correct = true;
  for (unsigned i = 0; i < 256; ++i)
    correct &= values<uint8_t>(unpacked, 0)[i] == (i && i < 255 ? 1 : i) &&
      values<uint8_t>(unpacked, 1)[i] == i && values<uint8_t>(octets, 0)[i] == i;
  ZuCHECK(correct);

  uint32_t nine[9] = {};
  uint8_t all[] = {255, 1}, paddedBits[] = {255, 255}, last[] = {255, 254};
  ZuCHECK(ok(fixture(saved, 2, 32, 0, 9, raw(nine))) && !probe().presence);
  ZuCHECK(ok(fixture(saved, 2, 32, 0, 9, raw(nine), nullptr, all)) && !probe().presence);
  ZuCHECK(ok(fixture(saved, 2, 32, 0, 9, raw(nine), nullptr, paddedBits)));
  ZuCHECK(ok(fixture(saved, 2, 32, 0, 9, raw(nine), nullptr, last, 1)));
  ZuCHECK(saved.columns()[0].null(8));
  ZuCHECK(fixture(saved, 2, 32, 0, 9, raw(nine), nullptr, {}, 1).is<ZeException>());
  ZuCHECK(fixture(saved, 2, 32, 0, 9, raw(nine), nullptr, last).is<ZeException>());
  ZuCHECK(fixture(saved, 2, 32, 0, 9, raw(nine), nullptr, all, 1).is<ZeException>());
  ZuCHECK(ok(fixture(saved, 3, 32, 1, 9, raw(nine), nullptr, last, 1)));
  ZuCHECK((!instrumented || probe().presence == 9) && saved.columns()[0].null(8));
  ZuCHECK(agreement);
}

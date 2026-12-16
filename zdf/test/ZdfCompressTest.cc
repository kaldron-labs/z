//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZdfCompress.hh>
#include <zof/ZdfScale.hh>

using namespace ZuTestUtil;

template <typename Decoder>
static bool roundTrip() {
  using Encoder = Decoder::Encoder;

  uint8_t p[4096], n[4096];
  for (int128_t i = 0; i < 127; i++) {
    int128_t j = 1; j <<= i;
    {
      Encoder pw{p, p + 4096};
      Encoder nw{n, n + 4096};
      for (int128_t k = 0; k < 10; k++) {
	for (unsigned l = 0; l < 10; l++) if (!pw.write(j + k)) return false;
	if (!pw.write(j + k + 1)) return false;
	if (!pw.write(j + k + 2)) return false;
	if (!pw.write(j + k + 4)) return false;
	if (!pw.write(j + k + 8)) return false;
	if (!pw.write(j + k * k)) return false;
	if (!nw.write(-(j + k))) return false;
	if (!nw.write(-(j + k + 1))) return false;
	if (!nw.write(-(j + k + 2))) return false;
	if (!nw.write(-(j + k + 4))) return false;
	if (!nw.write(-(j + k + 8))) return false;
	if (!nw.write(-(j + k * k))) return false;
      }
    }
    {
      Decoder pr{p, p + 4096};
      Decoder nr{n, n + 4096};
      int128_t v;
      for (int128_t k = 0; k < 10; k++) {
	for (unsigned l = 0; l < 10; l++) {
	  if (!pr.read(v) || v != (j + k)) return false;
	}
	if (!pr.read(v) || v != (j + k + 1)) return false;
	if (!pr.read(v) || v != (j + k + 2)) return false;
	if (!pr.read(v) || v != (j + k + 4)) return false;
	if (!pr.read(v) || v != (j + k + 8)) return false;
	if (!pr.read(v) || v != (j + k * k)) return false;
	if (!nr.read(v) || v != (-(j + k))) return false;
	if (!nr.read(v) || v != (-(j + k + 1))) return false;
	if (!nr.read(v) || v != (-(j + k + 2))) return false;
	if (!nr.read(v) || v != (-(j + k + 4))) return false;
	if (!nr.read(v) || v != (-(j + k + 8))) return false;
	if (!nr.read(v) || v != (-(j + k * k))) return false;
      }
    }
  }
  return true;
}

template <typename Decoder>
static bool fullWidth() {
  using Encoder = Decoder::Encoder;
  constexpr uint8_t payload[] = {
    0xef, 0xcd, 0xab, 0x89, 0x67, 0x45, 0x23, 0x01,
    0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0x0e
  };
  constexpr int128_t magnitude =
    (int128_t(0x0edcba9876543210ULL)<<64) | 0x0123456789abcdefULL;
  uint8_t buffer[18];
  auto start = buffer + 1;
  for (unsigned sign : {0u, 0x40u}) {
    int128_t value = sign ? ~magnitude : magnitude;
    memset(buffer, 0xa5, sizeof(buffer));
    Encoder shortWrite{start, start + 16};
    if (shortWrite.write(value) || shortWrite.pos() != start ||
	shortWrite.offset() || shortWrite.last()) return false;
    for (auto byte : buffer) if (byte != 0xa5) return false;

    Encoder write{start, start + 17};
    if (!write.write(value) || write.pos() != start + 17 ||
	*start != (0x3f | sign) ||
	memcmp(start + 1, payload, sizeof(payload))) return false;

    Decoder read{start, start + 16};
    int128_t out;
    if (read.read(out) || read.pos() != start || read.offset()) return false;
    read.extend(start + 17);
    if (!read.read(out) || out != value) return false;

    Encoder fullResume{read, start + 17};
    if (fullResume || fullResume.write(value)) return false;
  }
  return buffer[0] == 0xa5;
}

template <typename Encoder>
static bool shortForms(const unsigned (&bits)[6], const unsigned (&bytes)[6]) {
  using Decoder = Encoder::Decoder;
  uint8_t buffer[12];
  constexpr uint8_t prefixes[] = { 0x00, 0x20, 0x30, 0x38, 0x3c, 0x3e };
  for (unsigned i = 0; i < sizeof(bits)/sizeof(bits[0]); ++i) {
    auto end = buffer + 1 + bytes[i];
    unsigned headBits = bits[i] - (bytes[i]<<3);
    const int128_t bound = int128_t(1)<<bits[i];
    for (auto magnitude : {int128_t(1)<<(i ? bits[i - 1] : 0), bound - 1}) {
      for (unsigned sign : {0u, 0x40u}) {
	int128_t value = sign ? ~magnitude : magnitude;
	memset(buffer, 0xa5, sizeof(buffer));
	Encoder shortWrite{buffer, end - 1};
	if (shortWrite.write(value) || shortWrite.pos() != buffer ||
	    shortWrite.offset() || shortWrite.last()) return false;
	for (auto byte : buffer) if (byte != 0xa5) return false;

	Encoder write{buffer, end};
	if (!write.write(value) || write.pos() != end) return false;
	unsigned first = prefixes[i] | sign | (unsigned(magnitude) & ((1u<<headBits) - 1));
	if (buffer[0] != first) return false;
	for (unsigned j = 0; j < bytes[i]; ++j)
	  if (buffer[j + 1] != uint8_t(magnitude>>(headBits + (j<<3)))) return false;
	Decoder read{buffer, end - 1};
	int128_t out;
	if (read.read(out) || read.pos() != buffer || read.offset()) return false;
	read.extend(end);
	if (!read.read(out) || out != value || read.pos() != end) return false;
      }
    }
  }
  return true;
}

template <typename Decoder>
static bool retryWrite() {
  uint8_t buffer[17];
  typename Decoder::Encoder write{buffer, buffer + sizeof(buffer)};
  if (!write.write(0) || !write.write(0)) return false;
  if (write.write(int128_t(1)<<100) || write.pos() != buffer + 1 ||
      write.offset() != 2 || write.last() != 0) return false;
  return write.write(0) && buffer[0] == 0x83 && write.pos() == buffer + 1;
}

template <typename Decoder>
static bool skipWrappedRun() {
  constexpr auto step = int128_t(1)<<126;
  constexpr int128_t values[] = {
    step, int128_t(uint128_t(1)<<127), -step, 0, step, int128_t(uint128_t(1)<<127), -step, 0, step
  };
  uint8_t buffer[32];
  typename Decoder::Encoder write{buffer, buffer + sizeof(buffer)};
  for (auto value : values) if (!write.write(value)) return false;
  Decoder read{buffer, write.pos()};
  int128_t out;
  return read.seek(6) && read.read(out) && out == -step &&
    read.seek(1) && read.read(out) && out == step;
}

template <typename Decoder>
static bool resume() {
  using Encoder = Decoder::Encoder;
  constexpr auto half = int128_t(1)<<126;
  constexpr auto bound = int128_t(10000000000000000000ULL) *
    10000000000000000000ULL - 1;
  constexpr int128_t values[] = {
    -bound, bound, -half, half, -half, half, -bound,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, bound
  };
  uint8_t buffer[512];
  constexpr unsigned split = 7;
  constexpr auto count = sizeof(values)/sizeof(values[0]);
  Encoder write{buffer, buffer + sizeof(buffer)};
  for (unsigned i = 0; i < split; ++i)
    if (!write.write(values[i])) return false;
  auto marker = write.pos();
  Decoder old{buffer, marker};
  if (!old.seek(split)) return false;
  Encoder append{old, buffer + sizeof(buffer)};
  if (!append || *marker != 0x80 || append.offset() != split)
    return false;
  for (unsigned i = split; i < count; ++i)
    if (!append.write(values[i])) return false;

  Decoder read{buffer, append.pos()};
  int128_t out;
  for (auto value : values)
    if (!read.read(out) || out != value) return false;
  if (read.read(out)) return false;

  read = Decoder{buffer, append.pos()};
  if (!read.seek(split + 7) || !read.skip()) return false;
  if (!read.search([](int128_t value, unsigned run) {
    return value == 0 ? run : 0u;
  })) return false;
  return read.offset() == count - 1 && read.read(out) && out == bound;
}

template <typename Decoder>
static void testCodec() {
  ZuTestScope(testCodec);
  using Delta = Zdf::DeltaDecoder<Decoder>;
  using Delta2 = Zdf::DeltaDecoder<Delta>;
  ZuCHECK(fullWidth<Decoder>(), "17-byte integer prefix, byte order and bounds");
  ZuCHECK(retryWrite<Decoder>(), "integer retry preserves active run");
  ZuCHECK(retryWrite<Delta>(), "delta retry preserves active run");
  ZuCHECK(retryWrite<Delta2>(), "delta-of-delta retry preserves active run");
  ZuCHECK(skipWrappedRun<Delta>(), "delta seek wraps repeated-run multiplication");
  ZuCHECK(resume<Decoder>(), "integer resume, seek and search");
  ZuCHECK(resume<Delta>(), "delta resume, seek and search");
  ZuCHECK(resume<Delta2>(), "delta-of-delta resume, seek and search");
  ZuCHECK(roundTrip<Decoder>(), "integer codec round trip");
  ZuCHECK(roundTrip<Delta>(), "delta codec round trip");
  ZuCHECK(roundTrip<Delta2>(), "delta-of-delta codec round trip");
}

template <typename D, int Mode>
static bool scaledBlocks() {
  using namespace Zdf;
  using Decoder = ScaledDecoder<D>;
  using Encoder = typename Decoder::Encoder;
  constexpr int64_t Factor = Mode == Scale::Nano ? 1000000000LL : 1000000000000LL;
  constexpr unsigned Count = 128;
  int128_t values[Count];
  for (unsigned i = 0; i < Count; ++i)
    values[i] = int128_t(123450000LL + 7919*i)*Factor;

  uint8_t raw[4096], compact[4096];
  typename D::Encoder original{raw, raw + sizeof(raw)};
  Encoder first{compact, compact + sizeof(compact), Mode};
  for (unsigned i = 0; i < Count; ++i) {
    if (!original.write(values[i]) || !first.write(values[i])) return false;
  }
  if (first.pos() - compact >= original.pos() - raw || compact[0] != Scale::Tag)
    return false;
  Decoder legacy{raw, original.pos()};
  for (auto expected : values) {
    int128_t found;
    if (!legacy.read(found) || found != expected) return false;
  }
  Decoder reader{compact, first.pos()};
  if (!reader.seek(Count)) return false;
  Encoder resumed{reader, compact + sizeof(compact)};
  const int128_t tail = Mode == Scale::Nano ? int128_t(7)*Factor : ZuDecimal::minimum();
  if (!resumed.write(tail) || resumed.last() != tail) return false;
  if constexpr (Mode == Scale::Price) {
    if (!resumed.write(ZuDecimal::null()) || !resumed.write(-1) ||
	!resumed.write(ZuDecimal::maximum())) return false;
  }
  reader = Decoder{compact, resumed.pos()};
  for (auto expected : values) {
    int128_t found;
    if (!reader.read(found) || found != expected) return false;
  }
  int128_t found;
  if (!reader.read(found) || found != tail) return false;
  if constexpr (Mode == Scale::Price) {
    for (auto expected : {ZuDecimal::null(), int128_t(-1), ZuDecimal::maximum()})
      if (!reader.read(found) || found != expected) return false;
  }
  return !reader.read(found);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  using namespace Zdf;
  ZuCHECK(shortForms<IntEncoder>({5, 12, 19, 34, 57, 88}, {0, 1, 2, 4, 7, 11}),
    "integer prefixes and payloads");
  ZuCHECK(shortForms<DecimalEncoder>({5, 36, 51, 58, 65, 88}, {0, 4, 6, 7, 8, 11}),
    "decimal prefixes and payloads");
  ZuTestCall((testCodec<IntDecoder>));
  ZuTestCall((testCodec<DecimalDecoder>));
  using DecimalDelta = DeltaDecoder<DecimalDecoder>;
  ZuCHECK((scaledBlocks<DecimalDecoder, Scale::Price>()), "scaled plain decimal blocks");
  ZuCHECK((scaledBlocks<DecimalDelta, Scale::Price>()), "scaled delta decimal blocks");
  ZuCHECK((scaledBlocks<DeltaDecoder<DecimalDelta>, Scale::Price>()),
    "scaled delta-of-delta blocks");
  ZuCHECK((scaledBlocks<DecimalDelta, Scale::Nano>()), "compact nanosecond blocks");
  return 0;
}

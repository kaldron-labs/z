//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZiFile.hh>

#include <zof/Zcomp.hh>

#include <zof/ZdfDBTable.hh>
#include <zof/ZdfDBBytes.hh>

#include <zof/ZdfDBCompress.hh>
#include <zof/ZdfDBScale.hh>
#include <zof/ZdfDBTest.hh>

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
  using Delta = ZdfDB::DeltaDecoder<Decoder>;
  using Delta2 = ZdfDB::DeltaDecoder<Delta>;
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
  using namespace ZdfDB;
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

template <unsigned Mode>
static bool autoScale(int128_t first)
{
  using namespace ZdfDB;
  using Decoder = ScaledDecoder<DeltaDecoder<DecimalDecoder>>;
  uint8_t bytes[128];
  auto end = bytes + sizeof(bytes);
  Decoder::Encoder write{bytes, end, Scale::Auto};
  constexpr int128_t price = 12000000000000LL;
  if (!write.append<Scale::Auto>(first, 0) || write.scale() != Mode ||
      !write.append<Mode>(price, 0)) return false;
  write.finish();
  Decoder reader{bytes, write.pos()};
  if (reader.scale() != Mode || !reader.seek(2)) return false;
  Decoder::Encoder resumed{reader, end};
  if (resumed.scale() != Mode || !resumed.append<Mode>(-1, 0) ||
      !resumed.append<Mode>(ZuDecimal::null(), 0)) return false;
  resumed.finish();
  reader = Decoder{bytes, resumed.pos()};
  for (auto expected : {first, price, int128_t(-1), ZuDecimal::null()}) {
    int128_t value;
    if (!reader.read(value) || value != expected) return false;
  }
  return reader.offset() == 4;
}

static bool scaleChoices()
{
  using namespace ZdfDB;
#ifdef Zdf_TEST
  TestState probes;
  testState() = &probes;
#endif
  bool ok = autoScale<Scale::Price>(ZuDecimal::null()) &&
    autoScale<Scale::Price>(3000000000000LL) && autoScale<Scale::Raw>(1);
#ifdef Zdf_TEST
  testState() = nullptr;
  ok &= probes.counts.scaleChoices == 3;
#endif
  return ok;
}

static bool nanoOffsets()
{
  using namespace ZdfDB;
  using Decoder = ScaledDecoder<DeltaDecoder<DecimalDecoder>>;
  uint8_t bytes[128];
  Decoder::Encoder writer{bytes, bytes + sizeof(bytes), Scale::Nano};
  auto null = ZuDecimal::null();
  auto limit = TimeColumn::decimalOffset(INT64_MAX).value;
  if (!writer.append<Scale::Nano>(0, 0) ||
      !writer.append<Scale::Nano>(null, 0) ||
      !writer.append<Scale::Nano>(limit, INT64_MAX) ||
      !writer.write(null)) return false;
  writer.finish();
  Decoder reader{bytes, writer.pos()};
  for (auto expected : {int128_t(0), null, limit, null}) {
    int128_t value;
    if (!reader.read(value) || value != expected) return false;
  }
  return reader.offset() == 4;
}

static bool indexEndpoints()
{
  using namespace ZdfDB;
  ColBlk<TimeDecoder> time;
  for (auto ns : {int64_t(0), int64_t(1), int64_t(INT64_MAX)}) {
    auto value = TimeColumn::decimalOffset(ns);
    time.init(0, 1, value);
    if (time.last<int128_t>() != value.value) return false;
  }
  time.init(0, 1, ZuDecimal::null());
  if (time.last<int128_t>() != ZuDecimal::null()) return false;
  ColBlk<FloatDecoder> price;
  price.init(0, 1, -0.0);
  return ZuPun<double, uint64_t>(price.last<double>()).out == (uint64_t(1)<<63);
}

static bool directFraming()
{
  using namespace ZdfDB;
  static_assert(Compression::Raw == 0 && Compression::Lz4 == 1 &&
    Compression::Snappy == 2 && Compression::Zstd == DirectMaxTag);
  static_assert(DirectMaxLength == 4093 && DirectMaxCount == 1365);

  uint8_t storage[BlkSize + 1];
  auto data = storage + 1;
  ZuSpan<uint8_t> output{data, BlkSize};
  uint8_t input[DirectMaxLength + 1];
  memset(input, 0x9a, sizeof(input));
  input[0] = 0;
  auto n = encodeDirect(0, nullptr, {input, DirectMaxLength}, output);
  if (n != BlkSize || data[0] || data[1] != 0xfd || data[2] != 0x0f ||
      memcmp(data + 3, input, DirectMaxLength) ||
      !ByteDecoder::validate(output, 1) || ByteDecoder::validate(output, 2)) return false;
  BArray oversized(65536, 65536, false);
  if (encodeDirect(0, nullptr, input, output) ||
      encodeDirect(0, nullptr, oversized, output)) return false;

  uint8_t nullFrame[DirectPrefix];
  if (encodeDirect(Compression::Lz4, nullptr, {}, nullFrame) != DirectPrefix ||
      nullFrame[0] || nullFrame[1] || nullFrame[2]) return false;
  DirectEncoder encoder{data, data + BlkSize};
  for (unsigned i = 0; i < DirectMaxCount; ++i)
    if (!encoder.write(nullFrame)) return false;
  if (encoder.write(nullFrame) || encoder.offset() != DirectMaxCount ||
      encoder.pos() != data + BlkSize - 1) return false;

  auto used = ZuBSpan{data, BlkSize - 1};
  if (!ByteDecoder::validate(used, DirectMaxCount) ||
      ByteDecoder::validate(used, DirectMaxCount - 1) ||
      ByteDecoder::validate(output, DirectMaxCount)) return false;
  ByteDecoder decoder{data, encoder.pos()};
  DirectEntry entry;
  if (!decoder.seek(DirectMaxCount - 1) || !decoder.read(entry) ||
      entry.tag || entry.payload || decoder.read(entry)) return false;

  constexpr unsigned Last = DirectMaxCount - 1;
  ByteDecoder cursor;
  if (ByteDecoder::check(used, DirectMaxCount, Last, cursor) != MaxBlkCount ||
      cursor.offset() != Last || cursor.pos() != data + Last * DirectPrefix ||
      cursor.next().payload || cursor.pos() != encoder.pos()) return false;
  if (ByteDecoder::check(output, DirectMaxCount, Last, cursor) != DirectMaxCount)
    return false;
  data[Last * DirectPrefix] = DirectMaxTag + 1;
  if (ByteDecoder::check(used, DirectMaxCount, 0, cursor) != Last) return false;
  data[Last * DirectPrefix] = Compression::Snappy;
  if (ByteDecoder::check(used, DirectMaxCount, 0, cursor) != Last) return false;
  data[Last * DirectPrefix] = 0;
  if (ByteDecoder::check({data, used.length() - 1}, DirectMaxCount, 0, cursor) != Last)
    return false;

  data[0] = DirectMaxTag + 1;
  if (ByteDecoder::validate(used, DirectMaxCount)) return false;
  data[0] = Compression::Snappy;
  if (ByteDecoder::validate(used, DirectMaxCount)) return false;
  data[0] = 0;
  data[1] = 0xff;
  data[2] = 0xff;
  if (ByteDecoder::validate(used, DirectMaxCount) ||
      ByteDecoder::validate({data, 2}, 1)) return false;

  memcpy(data, nullFrame, DirectPrefix);
  ByteDecoder head{data, data + DirectPrefix};
  if (!head.read(entry) || entry.payload) return false;
  DirectEncoder resume{head, data + BlkSize};
  uint8_t zeroFrame[DirectPrefix + 1];
  if (encodeDirect(0, nullptr, {input, 1}, zeroFrame) != sizeof(zeroFrame) ||
      !resume.write(zeroFrame) || resume.offset() != 2 ||
      resume.pos() != data + DirectPrefix + sizeof(zeroFrame)) return false;
  head.extend(resume.pos());
  return head.read(entry) && !entry.tag && entry.payload.length() == 1 &&
    !entry.payload[0] && !head.read(entry) &&
    ByteDecoder::validate({data, uint64_t(resume.pos() - data)}, 2);
}

struct DirectTestCodec : Zcomp::Codec {
  int64_t	encodeBound = 8;
  int64_t	encoded = 0;
  int64_t	decodeBound = 8;
  int64_t	decoded = 0;
  unsigned	encodeCalls = 0;
  uint8_t	*decodeDst = nullptr;
  uint64_t	decodeCapacity = 0;

  Zcomp::Kind::T kind() const noexcept override { return Zcomp::Kind::Lz4; }
  ZeException init() override { return {}; }
  void final() override { }

  int64_t compressLen(uint64_t) const noexcept override { return encodeBound; }
  int64_t decompressLen(ZuBSpan) const noexcept override { return decodeBound; }

  int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    ++encodeCalls;
    if (dst.data() == src.data()) return Zcomp::Error::Invalid;
    if (encoded > 0 && uint64_t(encoded) <= dst.length())
      memset(dst.data(), 0x41, encoded);
    return encoded;
  }

  int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    decodeDst = dst.data();
    decodeCapacity = dst.length();
    if (dst.data() == src.data()) return Zcomp::Error::Invalid;
    if (decoded > 0 && uint64_t(decoded) <= dst.length())
      memset(dst.data(), 0x42, decoded);
    return decoded;
  }
};

static bool directConversion()
{
  using namespace ZdfDB;
  DirectTestCodec codec;
  constexpr uint8_t input[] = {0, 0x81, 0x82, 0x83};
  uint8_t wire[BlkSize];
  DirectEntry entry;
  constexpr auto tag = Compression::Lz4;
  for (auto length : {0, -1, 9, 4, 5, 3}) {
    codec.encoded = length;
    auto n = encodeDirect(tag, &codec, input, wire);
    if (length <= 0 || length > codec.encodeBound) {
      if (n) return false;
      continue;
    }
    ByteDecoder decoder{wire, wire + n};
    if (!decoder.read(entry) || decoder.pos() != wire + n) return false;
    if (length < sizeof(input)) {
      if (entry.tag != tag || entry.payload.length() != unsigned(length) ||
	  entry.payload[0] != 0x41) return false;
    } else {
      if (entry.tag || entry.payload != ZuBSpan{input}) return false;
      uint8_t raw[sizeof(input)];
      if (decodeDirect(nullptr, entry, raw) != sizeof(input) ||
	  ZuBSpan{raw} != entry.payload ||
	  decodeDirect(nullptr, entry, {raw, sizeof(raw) - 1}) >= 0)
	return false;
    }
  }

  codec.encodeBound = 0;
  if (encodeDirect(tag, &codec, input, wire) ||
      encodeDirect(DirectMaxTag + 1, &codec, input, wire) || codec.encodeCalls != 6)
    return false;

  DirectEncoder shortBlock{wire + 12, wire + 13};
  DirectEncoder emptyBlock{wire + 12, wire + BlkSize};
  ZuBSpan framed{wire, DirectPrefix + entry.payload.length()};
  if (shortBlock.write(framed) || !emptyBlock.write(framed) || codec.encodeCalls != 6)
    return false;

  uint8_t decoded[DirectMaxLength];
  if (decodeDirect(nullptr, entry, decoded) >= 0 ||
      decodeDirect(&codec, {tag, {}}, decoded) >= 0 ||
      decodeDirect(&codec, {DirectMaxTag + 1, entry.payload}, decoded) >= 0)
    return false;
  for (auto length : {0, -1, 3, 4094}) {
    codec.decoded = length;
    if (decodeDirect(&codec, entry, decoded) >= 0) return false;
  }
  codec.decodeBound = 16384;
  codec.decoded = DirectMaxLength;
  if (decodeDirect(&codec, entry, decoded) != DirectMaxLength ||
      codec.decodeCapacity != DirectMaxLength ||
      codec.decodeDst != decoded || decoded[0] != 'B') return false;
  codec.decodeBound = Zcomp::Error::Invalid;
  if (decodeDirect(&codec, entry, decoded) >= 0) return false;
  codec.decodeBound = 0;
  return decodeDirect(&codec, entry, decoded) < 0;
}

static bool directPlugin(uint8_t tag, Zcomp::Codec &codec)
{
  using namespace ZdfDB;
  uint8_t input[DirectMaxLength];
  uint8_t wire[BlkSize];
  memset(input, 0xa5, sizeof(input));
  auto n = encodeDirect(tag, &codec, input, wire);
  if (n <= DirectPrefix || n >= BlkSize) return false;

  ByteDecoder decoder{wire, wire + n};
  DirectEntry entry;
  if (!decoder.read(entry) || entry.tag != tag || decoder.pos() != wire + n)
    return false;
  for (auto c : input) if (c != 0xa5) return false;
  uint8_t decoded[DirectMaxLength];
  if (decodeDirect(&codec, entry, decoded) != sizeof(input) || ZuBSpan{decoded} != ZuBSpan{input})
    return false;

  auto payload = entry.payload;
  wire[n] = 0;
  if (decodeDirect(&codec, {tag, {payload.data(), payload.length() + 1}}, decoded) >= 0 ||
      decodeDirect(&codec, {tag, {payload.data(), payload.length() - 1}}, decoded) >= 0)
    return false;

  uint32_t x = 0xbecaf629;
  for (auto &c : input) {
    x ^= x<<13;
    x ^= x>>17;
    x ^= x<<5;
    c = uint8_t(x);
  }
  for (unsigned len : {1u, 4u, unsigned(DirectMaxLength)}) {
    auto value = ZuBSpan{input, len};
    n = encodeDirect(tag, &codec, value, wire);
    if (n != DirectPrefix + len) return false;
    ByteDecoder raw{wire, wire + n};
    if (!raw.read(entry) || entry.tag || entry.payload != value) return false;
  }
  return true;
}

static bool directPlugins()
{
  using namespace ZdfDB;
  auto libdir = getenv("ZDF_LIBDIR");
  if (!libdir || !*libdir) return false;
#ifdef _WIN32
  constexpr const wchar_t *files[] = {
    L"Zcomp_lz4.dll", L"Zcomp_snappy.dll", L"Zcomp_zstd.dll"};
#else
  constexpr const char *files[] = {
    "libZcomp_lz4.so", "libZcomp_snappy.so", "libZcomp_zstd.so"};
#endif
  using Ref = ZmRef<Zcomp::Codec>;
  for (unsigned i = 0; i < DirectMaxTag; ++i) {
    auto loaded = Zcomp::Codec::load(ZiFile::append(Zi::Path{libdir}, files[i]));
    if (!loaded.is<Ref>()) return false;
    auto &codec = loaded.p<Ref>();
    bool ok = directPlugin(i + 1, *codec);
    codec->final();
    if (!ok) return false;
  }
  return true;
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  using namespace ZdfDB;
  ZuCHECK(directFraming(), "direct entry framing and block limits");
  ZuCHECK(directConversion(), "direct conversion sizing, fallback and decoded ownership");
  ZuCHECK(directPlugins(), "direct compression with LZ4, Snappy and Zstandard");
  ZuCHECK(shortForms<IntEncoder>({5, 12, 19, 34, 57, 88}, {0, 1, 2, 4, 7, 11}),
    "integer prefixes and payloads");
  ZuCHECK(shortForms<DecimalEncoder>({5, 36, 51, 58, 65, 88}, {0, 4, 6, 7, 8, 11}),
    "decimal prefixes and payloads");
  ZuTestCall((testCodec<IntDecoder>));
  ZuTestCall((testCodec<DecimalDecoder>));
  ZuCHECK(scaleChoices(), "one scale choice per new block, preserved across resume");
  ZuCHECK(nanoOffsets(), "direct nanosecond offsets preserve nulls and both limits");
  ZuCHECK(indexEndpoints(), "compact block indexes preserve timestamps and signed zero");
  using DecimalDelta = DeltaDecoder<DecimalDecoder>;
  ZuCHECK((scaledBlocks<DecimalDecoder, Scale::Price>()), "scaled plain decimal blocks");
  ZuCHECK((scaledBlocks<DecimalDelta, Scale::Price>()), "scaled delta decimal blocks");
  ZuCHECK((scaledBlocks<DeltaDecoder<DecimalDelta>, Scale::Price>()),
    "scaled delta-of-delta blocks");
  ZuCHECK((scaledBlocks<DecimalDelta, Scale::Nano>()), "compact nanosecond blocks");
  return 0;
}

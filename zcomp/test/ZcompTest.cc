//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/ZuTestUtil.hh>

#include "ZcompTestData.hh"

using namespace ZuTestUtil;
using namespace Zcomp;
using ZcompTest::Bytes;

extern "C" Codec *ZcompPlugin();

static void roundTrip(Codec &codec, unsigned n, bool random)
{
  ZuTestScopeRT(roundTrip);
  Bytes input(n + 2, n + 2);
  Bytes output(n + 9, n + 9);
  ZuSpan<uint8_t> plain{input.data() + 1, n};
  ZcompTest::fill(plain, random);
  Bytes original{plain.data(), plain.length()};
  auto bound = codec.compressLen(n);
  ZuCheckRT(bound > 0, log_("encoder bound for ", n, " bytes"));
  if (bound <= 0) return;
  auto capacity = unsigned(bound);
  Bytes encoded(capacity + 3, capacity + 3);
  auto wire = encoded.data() + 1;
  ZuCheckRT(codec.compress({wire, capacity - 1}, plain) == Error::Capacity,
    log_("one byte below encoder requirement"));

  memset(encoded.data(), 0x9c, encoded.length());
  auto count = codec.compress({wire, capacity}, plain);
  ZuCheckRT(count > 0 && count <= bound, log_("encoded count for ", n, " bytes"));
  if (count <= 0 || count > bound) return;
  ZuCheckRT(encoded[0] == 0x9c && encoded[capacity + 1] == 0x9c &&
    ZuBSpan{plain} == ZuBSpan{original}, log_("encoder guards and input"));
  ZuBSpan frame{wire, uint64_t(count)};
  auto decodedBound = codec.decompressLen(frame);
  ZuCheckRT(decodedBound >= n, log_("decoder bound for ", n, " bytes"));
  if (n)
    ZuCheckRT(codec.decompress({output.data() + 1, n - 1}, frame) == Error::Capacity,
      log_("one byte short of actual output"));

  memset(output.data(), 0xab, output.length());
  auto written = codec.decompress({output.data() + 1, n}, frame);
  ZuCheckRT(written == n && !memcmp(output.data() + 1, input.data() + 1, n) &&
    output[0] == 0xab && output[n + 1] == 0xab,
    log_("exact capacity, bytes and guards after retry"));
  ZuCheckRT(codec.decompress({output.data() + 1, n + 7}, frame) == n &&
    !memcmp(output.data() + 1, input.data() + 1, n), log_("oversized destination"));
  ZuCheckRT(codec.decompress({output.data() + 1, n + 7}, {wire, uint64_t(count - 1)}) ==
    Error::Invalid, log_("truncated representation"));
  wire[count] = 0;
  ZuCheckRT(codec.decompress({output.data() + 1, n + 7}, {wire, uint64_t(count + 1)}) ==
    Error::Invalid, log_("trailing byte"));
}

static void testSnappy(Codec &codec)
{
  ZuTestScope(testSnappy);
  constexpr uint8_t Empty[] = {0};
  constexpr uint8_t A[] = {1, 0, 'A'};
  constexpr uint8_t Wrong[] = {0, 0, 'A'};
  constexpr uint8_t Short[] = {2, 0, 'A'};
  constexpr uint8_t Literal[] = {1, 0xfc, 0xff, 0xff, 0xff, 0xff};
  constexpr uint8_t Malformed[] = {0xff, 0xff, 0xff, 0xff, 0x10};
  uint8_t dst[2];
  ZuCHECK(codec.decompress({}, Empty) == 0);
  ZuCHECK(codec.decompress(dst, A) == 1 && dst[0] == 'A');
  ZuCHECK(codec.decompress(dst, Wrong) == Error::Invalid);
  ZuCHECK(codec.decompress(dst, Short) == Error::Invalid);
  ZuCHECK(codec.decompress(dst, Literal) == Error::Invalid);
  ZuCHECK(codec.decompressLen(Malformed) == Error::Invalid);
}

static void testZstd(Codec &codec)
{
  ZuTestScope(testZstd);
  // Single segment, one final raw block containing 'A'.
  uint8_t frame[] = {0x28, 0xb5, 0x2f, 0xfd, 0x20, 1, 9, 0, 0, 'A'};
  uint8_t dst[2];
  ZuCHECK(codec.decompress(dst, frame) == 1 && dst[0] == 'A');
  frame[5] = 0;
  ZuCHECK(codec.decompress(dst, frame) == Error::Invalid);
  frame[5] = 2;
  ZuCHECK(codec.decompress(dst, frame) == Error::Invalid);
}

#if Zcomp_TEST_KIND == 1
static void rawLz4(Codec &codec, unsigned length, bool random)
{
  ZuTestScopeRT(rawLz4);
  Bytes input(length, length);
  ZcompTest::fill(input, random);
  auto bound = codec.compressBlockLen(length);
  ZuCheckRT(bound > 0);
  if (bound <= 0) return;
  Bytes encoded(bound, bound);
  auto count = codec.compressBlock(encoded, input);
  ZuCheckRT(count > 0 && count <= bound);
  if (count <= 0 || count > bound) return;
  encoded.length(count);
  Bytes output(length + 2, length + 2);
  memset(output.data(), 0xaa, output.length());
  auto got = codec.decompressBlock({output.data() + 1, length}, encoded);
  ZuCheckRT(got == length && output[0] == 0xaa && output[length + 1] == 0xaa);
  ZuCheckRT((ZuBSpan{output.data() + 1, length} == ZuBSpan{input}));
  if (length)
    ZuCheckRT(codec.decompressBlock({output.data() + 1, length - 1}, encoded) ==
      Error::Capacity);
  ZuCheckRT(codec.decompressBlock(output, {encoded.data(), uint64_t(count - 1)}) ==
    Error::Invalid);
}
#endif

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZmRef<Codec> codec = ZcompPlugin();
  ZuCHECK(codec, "codec created");
  if (!codec) return 1;
  auto error = codec->init();
  ZuCHECK(!error, "codec initialized");
  if (error) return 1;
  ZuCHECK(codec->kind() == ZcompTest::Kinds[Zcomp_TEST_KIND]);
  constexpr auto TooLarge = uint64_t(UINT32_MAX) + 1;
  uint8_t byte = 0;
  ZuCHECK(codec->compressLen(UINT32_MAX) == Error::Overflow);
  ZuCHECK(codec->compressLen(TooLarge) == Error::Overflow);
  ZuCHECK(codec->compress({&byte, TooLarge}, {}) == Error::Overflow);
  ZuCHECK(codec->compress({}, {&byte, TooLarge}) == Error::Overflow);
  ZuCHECK(codec->decompress({&byte, TooLarge}, {}) == Error::Overflow);
  ZuCHECK(codec->decompress({}, {&byte, TooLarge}) == Error::Overflow);
  ZuCHECK(codec->decompressLen({&byte, TooLarge}) == Error::Overflow);
  ZuCHECK(codec->decompressLen({}) == Error::Invalid);
  ZuCHECK(codec->decompress({}, {}) == Error::Invalid);
  constexpr unsigned Sizes[] = {
    0, 1, 127, 128, 16383, 16384, 32767, 32768, 32769, 65536, 65537, 262145
  };
  {
    ZuTestRT(roundTrips);
    for (auto n : Sizes) {
      ZuTestCallRT(roundTrip, *codec, n, false);
      ZuTestCallRT(roundTrip, *codec, n, true);
    }
  }
#if Zcomp_TEST_KIND == 0
  ZuTestCall(testSnappy, *codec);
#elif Zcomp_TEST_KIND == 1
  ZuTestCall(rawLz4, *codec, 0, false);
  ZuTestCall(rawLz4, *codec, 262145, false);
  ZuTestCall(rawLz4, *codec, 262145, true);
#elif Zcomp_TEST_KIND == 2
  ZuTestCall(testZstd, *codec);
#endif
}

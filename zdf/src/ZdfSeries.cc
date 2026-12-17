//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmAlloc.hh>

#include <zof/Zcomp.hh>

#include <zof/Zdf.hh>
#include <zof/ZdfBytes.hh>

namespace Zdf {

ZtEnumImplNS(RdrState);

SeriesOwner::SeriesOwner(DataFrame *frame) : m_frame{frame} { }

SeriesOwner::~SeriesOwner() = default;

unsigned directBound(Zcomp::Codec &codec, ZuBSpan input)
{
  auto bound = codec.compressLen(input.length());
  return bound > 0 && uint64_t(bound) <= UINT32_MAX ? unsigned(bound) : 0;
}

bool compressDirect(
  Zcomp::Codec &codec, DirectEntry &entry, uint8_t tag, ZuSpan<uint8_t> scratch)
{
#ifdef Zdf_TEST
  if (auto test = testState()) ++test->counts.compressions;
#endif
  auto written = codec.compress(scratch, entry.payload);
  if (written <= 0 || uint64_t(written) > scratch.length()) return false;
  if (uint64_t(written) < entry.payload.length())
    entry = {tag, {scratch.data(), uint64_t(written)}};
  return true;
}

unsigned encodeDirect(
  uint8_t tag, Zcomp::Codec *codec,
  ZuBSpan input, ZuSpan<uint8_t> output)
{
  if (tag > DirectMaxTag || input.length() > DirectMaxLength) return 0;
  DirectEntry entry{0, input};
  if (!tag || !input) return frameDirect(entry, output);
  if (!codec) return 0;
  auto bound = directBound(*codec, input);
  if (!bound) return 0;
  auto scratch = ZmAlloc(uint8_t, bound, BArray::VHeap);
  return compressDirect(*codec, entry, tag, {scratch.data, bound})
    ? frameDirect(entry, output) : 0;
}

template <typename Decoder, typename Array>
static bool decodeDirect_(Zcomp::Codec *codec, DirectEntry entry, Array &output)
{
  auto payload = entry.payload;
  if (payload.length() > DirectMaxLength || entry.tag > DirectMaxTag) return false;
  if (!entry.tag) {
    output -= Decoder::span(entry);
    return true;
  }
  if (!codec || !payload) return false;

  auto estimate = codec->decompressLen(payload);
  if (estimate <= 0) return false;
  auto capacity = uint64_t(estimate < DirectMaxLength ? estimate : DirectMaxLength);
  Array decoded(0, capacity, false);
  auto written = codec->decompress(
    {reinterpret_cast<uint8_t *>(decoded.data()), capacity}, payload);
  if (written <= 0 || uint64_t(written) > capacity ||
      uint64_t(written) <= payload.length()) return false;
  decoded.length(written);
  output = ZuMv(decoded);
  return true;
}

bool decodeDirect(Zcomp::Codec *codec, DirectEntry entry, CArray &output)
{
  return decodeDirect_<StrDecoder>(codec, entry, output);
}

bool decodeDirect(Zcomp::Codec *codec, DirectEntry entry, BArray &output)
{
  return decodeDirect_<ByteDecoder>(codec, entry, output);
}

} // namespace Zdf

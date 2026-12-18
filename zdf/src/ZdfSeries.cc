//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmAlloc.hh>

#include <zof/Zcomp.hh>

#include <zof/Zdf.hh>
#include <zof/ZdfBytes.hh>
#include <zof/ZdfStore.hh>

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

int decodeDirect(Zcomp::Codec *codec, DirectEntry entry, ZuSpan<uint8_t> output)
{
  auto payload = entry.payload;
  if (payload.length() > DirectMaxLength || entry.tag > DirectMaxTag) return -1;
  if (!entry.tag) {
    if (output.length() < payload.length()) return -1;
    if (payload) memcpy(output.data(), payload.data(), payload.length());
    return payload.length();
  }
  if (!codec || !payload) return -1;
  auto estimate = codec->decompressLen(payload);
  if (estimate <= 0) return -1;
  auto capacity = uint64_t(estimate < DirectMaxLength ? estimate : DirectMaxLength);
  if (capacity > output.length()) capacity = output.length();
  if (capacity <= payload.length()) return -1;
  auto written = codec->decompress({output.data(), capacity}, payload);
  if (written <= 0 || uint64_t(written) > capacity ||
      uint64_t(written) <= payload.length()) return -1;
  return written;
}

DeliveryPins &DeliveryPins::operator =(DeliveryPins &&src)
{
  clear();
  m_pins = ZuMv(src.m_pins);
  m_offsets = ZuMv(src.m_offsets);
  m_bytes = ZuMv(src.m_bytes);
  m_store = src.m_store;
  m_charge = src.m_charge;
  m_shard = src.m_shard;
  m_fill = src.m_fill;
  src.m_pins.null();
  src.m_offsets.null();
  src.m_bytes.null();
  src.m_store = nullptr;
  return *this;
}

void DeliveryPins::clear()
{
  m_pins.null();
  m_offsets.null();
  m_bytes.null();
  if (m_store) m_store->releaseRead(m_shard, m_charge, m_fill);
  m_store = nullptr;
}

void DeliveryPins::filled()
{
  if (m_store && m_fill) {
    m_store->releaseRead(m_shard, 0, 1);
    m_fill = false;
  }
}

bool DeliveryPins::prepare(Store *store, unsigned shard, Offset rows, bool fill)
{
  clear();
  if (rows > INT64_MAX/DirectMaxLength) return false;
  auto charge = rows * (sizeof(Offset) + sizeof(DeliveryPin));
  if (!store->reserveRead(shard, charge, fill)) return false;
  m_store = store;
  m_shard = shard;
  m_charge = charge;
  m_fill = fill;
  m_offsets.size(rows);
  m_pins.size(rows);
  return true;
}

bool DeliveryPins::reserve(unsigned size)
{
  if (size > DirectMaxLength || m_offsets.length() >= m_offsets.size()) return false;
  auto needed = m_bytes.length() + size;
  auto capacity = m_bytes.size();
  if (needed <= capacity) return true;
  auto limit = m_offsets.size() * DirectMaxLength;
  auto target = capacity<<1;
  if (target < needed) target = needed;
  if (target > limit) target = limit;
  if (!m_store->reserveRead(m_shard, target - capacity, 0)) {
    if (target == needed || !m_store->reserveRead(m_shard, needed - capacity, 0))
      return false;
    target = needed;
  }
  m_charge += target - capacity;
  m_bytes.size(target);
  return true;
}

} // namespace Zdf

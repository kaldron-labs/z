//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Series Block

#ifndef ZdfBlk_HH
#define ZdfBlk_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZmAlloc.hh>

#include <zof/ZdfTypes.hh>
#include <zof/ZdfCompress.hh>
#include <zof/ZdfScale.hh>
#include <zof/ZdfSchema.hh>

namespace Zdf {

using BlkData = ZdbRow<DB::BlkData>;

// all of US equities trades since 2003 is ~350B rows
// 47bits handles 140T rows for a single series, more than enough

struct Last {
  uint64_t	lo = 0;
  uint64_t	hi = 0;

  void set(int128_t value) {
    lo = uint64_t(value);
    hi = uint64_t(uint128_t(value)>>64);
  }
  int128_t integer() const { return int128_t((uint128_t(hi)<<64) | lo); }
};

struct Blk {
  Last			endpoint;		// last value in block
  uint64_t		oc = 0;			// offset/count, high five bits unused

  static constexpr uint64_t OffsetMask = (uint64_t(1)<<47) - 1;
  enum { CountShift = 47 };
  static constexpr uint64_t CountMask = 0xfff;

  ZuAssert(CountMask + 1 >= MaxBlkCount);

  template <typename Value>
  void init(uint64_t offset_, uint64_t count_, Value last_) {
    ZmAssert(offset_ <= OffsetMask);
    ZmAssert(count_ > 0 && count_ <= MaxBlkCount);
    oc = offset_ | ((count_ - 1)<<CountShift);
    if constexpr (ZuIsSame<Value, ZuDecimal>{})
      endpoint.set(last_.value);
    else if constexpr (ZuIsSame<Value, int128_t>{})
      endpoint.set(last_);
    else
      endpoint.lo = ZuPun<double, uint64_t>(last_).out;
  }

  template <typename PValue>
  PValue last() const {
    if constexpr (ZuIsSame<PValue, int128_t>{})
      return endpoint.integer();
    else
      return ZuPun<uint64_t, double>(endpoint.lo).out;
  }

  ZuInline uint64_t offset() const { return oc & OffsetMask; }
  ZuInline BlkCount count() const {
    return ((oc>>CountShift) & CountMask) + 1;
  }

  ZuInline void offset(uint64_t offset_) {
    ZmAssert(offset_ <= OffsetMask);
    oc = (oc & ~OffsetMask) | offset_;
  }

  template <typename Decoder>
  static Decoder decoder(const BlkData &data) {
    const auto &buf = data.data().buf;
    auto start = buf.data();
    return Decoder{start, start + buf.length()};
  }

  template <typename Decoder>
  static typename Decoder::Encoder encoder(BlkData &data, unsigned scale = Scale::Raw) {
    auto &buf = data.data().buf;
    auto start = buf.data();
    if constexpr (IsScaledDecoder<Decoder>{}) return {start, start + BlkSize, scale};
    else return {start, start + BlkSize};
  }

  template <typename Encoder>
  void sync(const Encoder &encoder, BlkData &data) {
    init(offset(), encoder.offset(), encoder.last());
    auto &buf = data.data().buf;
    buf.length(encoder.pos() - buf.data());
  }

  // Repack a logical insertion, retaining restart markers for Chimp.
  template <typename Decoder>
  static unsigned splice(
    ZuBSpan bytes, unsigned count, unsigned rank, typename Decoder::Value value,
    Blk &left, DB::BlkDataBuf &leftBuf, Blk &right, DB::BlkDataBuf &rightBuf)
  {
    if (!count || count > MaxBlkCount || rank > count ||
	!bytes.length() || bytes.length() > BlkSize) return 0;
    using Value = typename Decoder::Value;
    using Encoder = typename Decoder::Encoder;
    constexpr bool Float = ZuIsSame<Decoder, FloatDecoder>{};
    auto values = ZmAlloc(Value, count);
    auto resets = ZmAlloc(bool, Float ? count : 0U);
    Decoder decoder{bytes.data(), bytes.data() + bytes.length()};
    if (!decoder.pos()) return 0;
    unsigned mid = 0;
    for (unsigned i = 0; i < count; ++i) {
      if (decoder.pos() - bytes.data() < bytes.length() / 2) mid = i + 1;
      if (!decoder.read(values[i])) return 0;
      if constexpr (Float) resets[i] = decoder.resetRead();
    }
    unsigned scale = Scale::Raw;
    if constexpr (IsScaledDecoder<Decoder>{}) scale = decoder.scale();
    auto pack = [
      &values, &resets, rank, value, scale
    ](unsigned first, unsigned end, Blk &out, DB::BlkDataBuf &buf) {
      static_cast<void>(resets);
      if (end - first > MaxBlkCount) return false;
      Encoder encoder = [&buf, scale] {
	static_cast<void>(scale);
	if constexpr (IsScaledDecoder<Decoder>{})
	  return Encoder{buf.data(), buf.data() + BlkSize, scale};
	else
	  return Encoder{buf.data(), buf.data() + BlkSize};
      }();
      for (unsigned i = first; i < end; ++i) {
	if (i == rank) {
	  if (!encoder.write(value)) return false;
	} else {
	  auto index = i - (i > rank);
	  if constexpr (Float)
	    if (i != first && resets[index] && !encoder.reset()) return false;
	  if (!encoder.write(values[index])) return false;
	}
      }
      encoder.finish();
      buf.length(encoder.pos() - buf.data());
      out.init(out.offset(), encoder.offset(), encoder.last());
      return true;
    };
    const unsigned end = count + 1;
    if (count < MaxBlkCount && bytes.length() < BlkSize &&
	pack(0, end, left, leftBuf)) return 1;
    // An interior cut restarts the predictor. A byte-balanced cut leaves
    // room for the inserted code, the changed neighbors and the restart.
    mid += rank < mid;
    auto cut = !mid ? 1 : mid >= end ? end - 1 : mid;
    right.offset(left.offset() + cut);
    return pack(0, cut, left, leftBuf) && pack(cut, end, right, rightBuf) ? 2 : 0;
  }
};

ZuAssert(sizeof(Blk) == 24);

} // namespace Zdf

#endif /* ZdfBlk_HH */

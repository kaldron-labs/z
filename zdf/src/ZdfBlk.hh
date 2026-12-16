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

#include <zof/ZdfTypes.hh>
#include <zof/ZdfCompress.hh>
#include <zof/ZdfSchema.hh>

namespace Zdf {

using BlkData = ZdbRow<DB::BlkData>;

// all of US equities trades since 2003 is ~350B rows
// 47bits handles 140T rows for a single series, more than enough

union Last {
  int128_t	integer;	// unscaled integer or decimal mantissa
  double	float_;
};

struct Blk {
  Last			endpoint{.integer = 0};	// last value in block
  uint64_t		oc = 0;			// offset/count, high five bits unused
  ZmRef<BlkData>	blkData;		// active writer's data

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
      endpoint.integer = last_.value;
    else if constexpr (ZuIsSame<Value, int128_t>{})
      endpoint.integer = last_;
    else
      endpoint.float_ = last_;
  }

  template <typename PValue>
  PValue last() const {
    if constexpr (ZuIsSame<PValue, int128_t>{})
      return endpoint.integer;
    else
      return endpoint.float_;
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
  Decoder decoder() const {
    ZiAssert(blkData, "Zdf", (), "blkData not loaded", return {});
    const auto &buf = blkData->data().buf;
    auto start = buf.data();
    return Decoder{start, start + buf.length()};
  }

  template <typename Decoder>
  typename Decoder::Encoder encoder() {
    ZiAssert(blkData, "Zdf", (), "blkData not instantiated", return {});
    auto &buf = blkData->data().buf;
    auto start = buf.data();
    return {start, start + BlkSize};
  }

  template <typename Encoder>
  void sync(const Encoder &encoder) {
    init(offset(), encoder.offset(), encoder.last());
    ZiAssert(blkData, "Zdf", (), "blkData not loaded", return);
    auto &buf = blkData->data().buf;
    buf.length(encoder.pos() - buf.data());
  }

  unsigned space() const {
    ZiAssert(blkData, "Zdf", (), "blkData not loaded", return 0);
    const auto &buf = blkData->data().buf;
    return BlkSize - buf.length();
  }
};

} // namespace Zdf

#endif /* ZdfBlk_HH */

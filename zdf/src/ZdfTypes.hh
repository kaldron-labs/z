//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Zdf vocabulary types

#ifndef ZdfTypes_HH
#define ZdfTypes_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZuDateTime.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuUnion.hh>
#include <zof/ZuSemVer.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZdbTypes.hh>

namespace Zdf {

constexpr unsigned IDSize = Zdb_::IDSize;
constexpr unsigned IDSize_ = Zdb_::IDSize_;
using IDString = Zdb_::IDString;

enum { BlkSize = 0x1000 };		// 4K bytes
enum { MaxBlkCount = 0x1000 };		// 4K values (i.e. 1 per byte)

using Shard = uint8_t;			// shard

using SeriesIndex = unsigned;

using SeriesID = uint32_t;		// series ID

namespace SeriesType {
  using T = uint8_t;
  enum {
    Int = 1, IntDelta = 2, IntDelta2 = 3,
    Decimal = 4, DecimalDelta = 5, DecimalDelta2 = 6,
    Float = 7, Time = 8, Sym = 9, Str = 10, Bytes = 11
  };
}

struct DictLimits {
  uint32_t	dictEntries = 65536;
  uint64_t	dictBytes = 4194304;
  uint64_t	readBytes = 269297152;
  uint32_t	readFills = 64;
};

ZuDerive(DictString, (ZtString<ZtStringHeapID<"Zdf.Dict.String">>));
using CArray = ZtArray<char, ZtArrayHeapID<"Zdf.CArray">>;
using BArray = ZtArray<uint8_t, ZtArrayHeapID<"Zdf.BArray">>;

using BlkOffset = uint64_t;		// block offset
using Offset = uint64_t;		// value offset
constexpr Offset MaxOffset = ~Offset(0);
constexpr SeriesIndex NoSeries = ~SeriesIndex(0);

ZuDerive(FrameString, (ZtString<ZtStringHeapID<"Zdf.Frame.String">>));
ZuDerive(Starts, (ZtArray<Offset, ZtArrayHeapID<"Zdf.Frame.Starts">>));

struct FrameKey {
  FrameString	ns;
  FrameString	name;
};

ZtEnumNS(ZdfAPI, OpenMode, int8_t, FindOnly, CreateIfMissing);

using OpenEpoch = ZuUnion<void, ZuDateTime>;
ZtEnumNS(ZdfAPI, ConvMode, int8_t, Clamp, Null);

struct WriteSeries {
  SeriesIndex	destination;
  unsigned	sourceSlot;
  ConvMode::T	mode = ConvMode::Clamp;
};

struct SeriesIOContext {
  uint64_t			rounded = 0;
  uint64_t			clamped = 0;
  uint64_t			nulled = 0;
  uint64_t			zeroed = 0;

  SeriesIOContext &operator +=(const SeriesIOContext &v) {
    rounded += v.rounded;
    clamped += v.clamped;
    nulled += v.nulled;
    zeroed += v.zeroed;
    return *this;
  }
};

struct DFIOContext : public SeriesIOContext {
  uint64_t			inRows = 0;
  uint64_t			outRows = 0;
  ZuUnion<void, ZeException>	error;

  DFIOContext &operator +=(const SeriesIOContext &v) {
    SeriesIOContext::operator +=(v);
    return *this;
  }
};

struct DFReaderContext : public DFIOContext {
  Offset	next = MaxOffset;
};

struct DFWriteContext : public DFIOContext {
  Offset	at = 0;
  Offset	position = MaxOffset;
  BlkOffset	block = MaxOffset;
  SeriesIndex	series = NoSeries;
  Starts	ends;
};

struct ReadRange {
  Offset	filled;
  Offset	next;
};

using ReadResult = ZuUnion<ReadRange, ZeException>;
using LocateResult = ZuUnion<Offset, ZeException>;

using Float0 = ZuBox0(double);

using BlkCount = uint16_t;		// count of values within a block

using Event = ZeException;			// monomorphic ZeEvent

inline ZuDateTime DefltEpoch() { return {2020, 1, 1}; }	// default epoch

} // namespace Zdf

#endif /* ZdfTypes_HH */

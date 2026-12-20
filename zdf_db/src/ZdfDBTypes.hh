//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Zdf vocabulary types

#ifndef ZdfDBTypes_HH
#define ZdfDBTypes_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <zof/ZdbTypes.hh>
#include <zof/ZdfTypes.hh>

namespace ZdfDB {

using namespace Zdf;

constexpr unsigned IDSize = Zdb_::IDSize;
constexpr unsigned IDSize_ = Zdb_::IDSize_;
using IDString = Zdb_::IDString;

enum { BlkSize = 0x1000 };		// 4K bytes
enum { MaxBlkCount = 0x1000 };		// 4K values (i.e. 1 per byte)

using Shard = uint8_t;			// shard

using ColID = uint32_t;		// series ID

namespace ColType {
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

ZuDerive(DictString, (ZtString<ZtStringHeapID<"ZdfDB.Dict.String">>));
using CArray = ZtArray<char, ZtArrayHeapID<"ZdfDB.CArray">>;
using BArray = ZtArray<uint8_t, ZtArrayHeapID<"ZdfDB.BArray">>;

ZtEnumNS(ZdfDBAPI, OpenMode, int8_t, FindOnly, CreateIfMissing);

struct ReadRange {
  Offset	filled;
  Offset	next;
};

using ReadResult = ZuUnion<ReadRange, ZeException>;
using LocateResult = ZuUnion<Offset, ZeException>;

using Float0 = ZuBox0(double);

using BlkCount = uint16_t;		// count of values within a block

} // namespace ZdfDB

#endif /* ZdfDBTypes_HH */

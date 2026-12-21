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

#include <zof/ZtEnum.hh>

namespace Zdf {

using ColIndex = unsigned;
inline constexpr unsigned ReadBatchSize = 32;

using BlkOffset = uint64_t;		// block offset
using Offset = uint64_t;		// value offset
constexpr Offset MaxOffset = ~Offset(0);
constexpr ColIndex NoCol = ~ColIndex(0);

ZuDerive(TableString, (ZtString<ZtStringHeapID<"Zdf.Table.String">>));
ZuDerive(Starts, (ZtArray<Offset, ZtArrayHeapID<"Zdf.Table.Starts">>));

struct TableKey {
  TableString	ns;	// namespace
  TableString	name;
};

using OpenEpoch = ZuUnion<void, ZuDateTime>;
ZtEnumNS(ZdfAPI, ConvMode, int8_t, Clamp, Null);

struct WriteColumn {
  ColIndex	destination;
  unsigned	sourceSlot;
  ConvMode::T	mode = ConvMode::Clamp;
};

struct ColIOContext {
  uint64_t	rounded = 0;
  uint64_t	clamped = 0;
  uint64_t	nulled = 0;
  uint64_t	zeroed = 0;

  ColIOContext &operator +=(const ColIOContext &v) {
    rounded += v.rounded;
    clamped += v.clamped;
    nulled += v.nulled;
    zeroed += v.zeroed;
    return *this;
  }
};

struct TblIOContext : public ColIOContext {
  uint64_t			inRows = 0;
  uint64_t			outRows = 0;
  ZuUnion<void, ZeException>	error;

  TblIOContext &operator +=(const ColIOContext &v) {
    ColIOContext::operator +=(v);
    return *this;
  }
};

struct TblReaderContext : public TblIOContext {
  Offset	next = MaxOffset;
};

struct TblWriteContext : public TblIOContext {
  Offset	at = 0;
  Offset	position = MaxOffset;
  BlkOffset	block = MaxOffset;
  ColIndex	column = NoCol;
  Starts	ends;
};

using Event = ZeException;			// monomorphic ZeEvent

inline ZuDateTime DefltEpoch() { return {2020, 1, 1}; }	// default epoch

} // namespace Zdf

#endif /* ZdfTypes_HH */

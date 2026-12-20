//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Frame library - DB schema

#ifndef ZdfSchema_HH
#define ZdfSchema_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/Zfb.hh>

#include <zof/Zdb.hh>

#include <zof/ZdfTypes.hh>


namespace Zdf { struct BlkCache; }

namespace Zdf::DB {

struct Frame {
friend ZfStructPrint ZuPrintType(Frame *);
friend Zfb::AsTable<"Zdf.DB.fbs.Frame"> ZfbFmt(Frame *);

  FrameString	ns;
  FrameString	name;
  uint64_t	version;
  FrameString	json;		// schema and any additional frame constants
  ZuDateTime	epoch;
  Starts	starts;
};

ZfStruct(ZdfAPI, (Frame, FB),
  (ns,		(Ctor<0>, Keys<0>),	String),
  (name,	(Ctor<1>, Keys<0>),	String),
  (version,	(Ctor<2>, Mutable),	UInt64),
  (json,	(Ctor<3>, Mutable),	String),
  (epoch,	(Ctor<4>),		DateTime),
  (starts,	(Ctor<5>, Mutable),	UInt64Vec));

struct Series {
friend ZfStructPrint ZuPrintType(Series *);
friend Zfb::AsTable<"Zdf.DB.fbs.Series"> ZfbFmt(Series *);

  SeriesID	id;		// 1-based
  IDString	name;
  SeriesType::T	type;
  ZuDateTime	epoch;		// time origin for a time series
  BlkOffset	blkOffset;	// first retained block
};

ZfStruct(ZdfAPI, (Series, FB),
  (id,		(Ctor<0>, Keys<0>, Descend<0>),	UInt32),
  (name,	(Ctor<1>, Keys<1>),		String),
  (type,	(Ctor<2>),			UInt8),
  (epoch,	(Ctor<3>),			DateTime),
  (blkOffset,	(Ctor<4>, Mutable),		UInt64));

struct Dict {
friend ZfStructPrint ZuPrintType(Dict *);
friend Zfb::AsTable<"Zdf.DB.fbs.Dict"> ZfbFmt(Dict *);

  SeriesID	seriesID;
  uint32_t	code;
  DictString	text;
};

ZfStruct(ZdfAPI, (Dict, FB),
  (seriesID,	(Ctor<0>, Keys<0>, Group<0>),	UInt32),
  (code,	(Ctor<1>, Keys<0>),		UInt32),
  (text,	(Ctor<2>),			String));

struct BlkInt {
friend ZfStructPrint ZuPrintType(BlkInt *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkInt"> ZfbFmt(BlkInt *);

  BlkOffset	blkOffset;
  Offset	offset;
  int128_t	last;
  SeriesID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfAPI, (BlkInt, FB),
  (seriesID,	(Ctor<3>, Keys<0>, Group<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>),		UInt64),
  (offset,	(Ctor<1>, Mutable),		UInt64),
  (last,	(Ctor<2>, Mutable),		Int128),
  (count,	(Ctor<4>, Mutable),		UInt16));

struct BlkDecimal {
friend ZfStructPrint ZuPrintType(BlkDecimal *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkDecimal"> ZfbFmt(BlkDecimal *);

  BlkOffset	blkOffset;
  Offset	offset;
  ZuDecimal	last;
  SeriesID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfAPI, (BlkDecimal, FB),
  (seriesID,	(Ctor<3>, Keys<0>, Group<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>),		UInt64),
  (offset,	(Ctor<1>, Mutable),		UInt64),
  (last,	(Ctor<2>, Mutable),		Decimal),
  (count,	(Ctor<4>, Mutable),		UInt16));

struct BlkFloat {
friend ZfStructPrint ZuPrintType(BlkFloat *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkFloat"> ZfbFmt(BlkFloat *);

  BlkOffset	blkOffset;
  Offset	offset;
  Float0	last;
  SeriesID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfAPI, (BlkFloat, FB),
  (seriesID,	(Ctor<3>, Keys<0>, Group<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>),		UInt64),
  (offset,	(Ctor<1>, Mutable),		UInt64),
  (last,	(Ctor<2>, Mutable),		Float),
  (count,	(Ctor<4>, Mutable),		UInt16));

struct BlkBytes {
friend ZfStructPrint ZuPrintType(BlkBytes *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkBytes"> ZfbFmt(BlkBytes *);

  BlkOffset	blkOffset;
  Offset	offset;
  SeriesID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfAPI, (BlkBytes, FB),
  (seriesID,	(Ctor<2>, Keys<0>, Group<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>),		UInt64),
  (offset,	(Ctor<1>, Mutable),		UInt64),
  (count,	(Ctor<3>, Mutable),		UInt16));

using BlkDataBuf = ZuArray<uint8_t, BlkSize>;

struct BlkDataTable_Row;
struct BlkDataEvict {
  static void evict(BlkDataTable_Row *);
};

struct BlkData {
friend BlkDataEvict ZdbEvictHook(BlkData *);
friend ZfStructPrint ZuPrintType(BlkData *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkData"> ZfbFmt(BlkData *);

  BlkOffset		blkOffset;
  SeriesID		seriesID;
  BlkDataBuf		buf;
  BlkCache		*blk = nullptr;	// shard-local, outside the wire schema
};

ZfStruct(ZdfAPI, (BlkData, FB),
  (seriesID,	(Ctor<1>, Keys<0>, Group<0>, Descend<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>, Descend<0>),			UInt64),
  (buf,		(Mutable),					Bytes));

ZdbTableDerive(FrameTable, Frame);
ZdbTableDerive(SeriesTable, Series);
ZdbTableDerive(DictTable, Dict);
ZdbTableDerive(BlkIntTable, BlkInt);
ZdbTableDerive(BlkDecimalTable, BlkDecimal);
ZdbTableDerive(BlkFloatTable, BlkFloat);
ZdbTableDerive(BlkBytesTable, BlkBytes);
ZdbTableDerive(BlkDataTable, BlkData);

} // Zdf::DB

#endif /* ZdfSchema_HH */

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


namespace Zdf::DB {

struct Frame {
friend ZfStructPrint ZuPrintType(Frame *);
friend Zfb::AsTable<"Zdf.DB.fbs.Frame"> ZfbFmt(Frame *);

  FrameString	ns;
  FrameString	name;
  uint64_t	version;
  FrameString	json;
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

struct SeriesDecimal {
friend ZfStructPrint ZuPrintType(SeriesDecimal *);
friend Zfb::AsTable<"Zdf.DB.fbs.SeriesDecimal"> ZfbFmt(SeriesDecimal *);

  SeriesID	id;		// 1-based
  IDString	name;
  ZuDecimal	first;		// first value in series
  ZuDateTime	epoch;		// time origin for a time series
  BlkOffset	blkOffset;	// first block
};

ZfStruct(ZdfAPI, (SeriesDecimal, FB),
  (id,		(Ctor<0>, Keys<0>, Descend<0>),	UInt32),
  (name,	(Ctor<1>, Keys<1>),		String),
  (first,	(Ctor<2>, Mutable),		Decimal),
  (epoch,	(Ctor<3>),			DateTime),
  (blkOffset,	(Ctor<4>, Mutable),		UInt64));

struct SeriesFloat {
friend ZfStructPrint ZuPrintType(SeriesFloat *);
friend Zfb::AsTable<"Zdf.DB.fbs.SeriesFloat"> ZfbFmt(SeriesFloat *);

  SeriesID	id;		// 1-based
  IDString	name;
  Float0	first;		// first value in series
  ZuDateTime	epoch;		// intentionally denormalized
  BlkOffset	blkOffset;	// first block
};

ZfStruct(ZdfAPI, (SeriesFloat, FB),
  (id,		(Ctor<0>, Keys<0>, Descend<0>),	UInt32),
  (name,	(Ctor<1>, Keys<1>),		String),
  (first,	(Ctor<2>, Mutable),		Float),
  (epoch,	(Ctor<3>),			DateTime),
  (blkOffset,	(Ctor<4>, Mutable),		UInt64));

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

using BlkDataBuf = ZuArray<uint8_t, BlkSize>;

struct BlkData {
friend ZfStructPrint ZuPrintType(BlkData *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkData"> ZfbFmt(BlkData *);

  BlkOffset		blkOffset;
  SeriesID		seriesID;
  BlkDataBuf		buf;
};

ZfStruct(ZdfAPI, (BlkData, FB),
  (seriesID,	(Ctor<1>, Keys<0>, Group<0>, Descend<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>, Descend<0>),			UInt64),
  (buf,		(Mutable),					Bytes));

ZdbTableDerive(FrameTable, Frame);
ZdbTableDerive(SeriesDecimalTable, SeriesDecimal);
ZdbTableDerive(SeriesFloatTable, SeriesFloat);
ZdbTableDerive(BlkDecimalTable, BlkDecimal);
ZdbTableDerive(BlkFloatTable, BlkFloat);
ZdbTableDerive(BlkDataTable, BlkData);

} // Zdf::DB

#endif /* ZdfSchema_HH */

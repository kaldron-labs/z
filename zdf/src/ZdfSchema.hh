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

struct SeriesFixed {
friend ZfStructPrint ZuPrintType(SeriesFixed *);
friend Zfb::AsTable<"Zdf.DB.fbs.SeriesFixed"> ZfbFmt(SeriesFixed *);

  SeriesID	id;		// 1-based
  IDString	name;
  Fixed0	first;		// first value in series
  ZuDateTime	epoch;		// time origin for a time series
  BlkOffset	blkOffset;	// first block
  NDP		ndp;		// NDP of first value in series
};

ZfStruct(ZdfAPI, (SeriesFixed, FB),
  (id,		(Ctor<0>, Keys<0>, Descend<0>),	UInt32),
  (name,	(Ctor<1>, Keys<1>),		String),
  (first,	(Ctor<2>, Mutable),		Int64),
  (ndp,		(Ctor<5>, Mutable),		UInt8),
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

struct BlkFixed {
friend ZfStructPrint ZuPrintType(BlkFixed *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkFixed"> ZfbFmt(BlkFixed *);

  BlkOffset	blkOffset;
  Offset	offset;
  Fixed0	last;
  SeriesID	seriesID;
  BlkCount	count;
  NDP		ndp;
};

ZfStruct(ZdfAPI, (BlkFixed, FB),
  (seriesID,	(Ctor<3>, Keys<0>, Group<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>),		UInt64),
  (offset,	(Ctor<1>, Mutable),		UInt64),
  (last,	(Ctor<2>, Mutable),		Int64),
  (count,	(Ctor<4>, Mutable),		UInt16),
  (ndp,		(Ctor<5>, Mutable),		UInt8));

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
ZdbTableDerive(SeriesFixedTable, SeriesFixed);
ZdbTableDerive(SeriesFloatTable, SeriesFloat);
ZdbTableDerive(BlkFixedTable, BlkFixed);
ZdbTableDerive(BlkFloatTable, BlkFloat);
ZdbTableDerive(BlkDataTable, BlkData);

} // Zdf::DB

#endif /* ZdfSchema_HH */

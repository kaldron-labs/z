//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Data Frame library - DB schema

#ifndef ZdfDBSchema_HH
#define ZdfDBSchema_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <zof/Zfb.hh>

#include <zof/Zdb.hh>

#include <zof/ZdfDBTypes.hh>

namespace ZdfDB { struct BlkCache; }

namespace ZdfDB::DB {

using namespace Zdf;

struct Table {
friend ZfStructPrint ZuPrintType(Table *);
friend Zfb::AsTable<"Zdf.DB.fbs.Frame"> ZfbFmt(Table *);

  TableString	ns;
  TableString	name;
  uint64_t	version;
  TableString	json;		// schema and any additional frame constants
  ZuDateTime	epoch;
  Starts	starts;
};

ZfStruct(ZdfDBAPI, (Table, FB),
  (ns,		(Ctor<0>, Keys<0>),	String),
  (name,	(Ctor<1>, Keys<0>),	String),
  (version,	(Ctor<2>, Mutable),	UInt64),
  (json,	(Ctor<3>, Mutable),	String),
  (epoch,	(Ctor<4>),		DateTime),
  (starts,	(Ctor<5>, Mutable),	UInt64Vec));

struct Column {
friend ZfStructPrint ZuPrintType(Column *);
friend Zfb::AsTable<"Zdf.DB.fbs.Series"> ZfbFmt(Column *);

  ColID	id;		// 1-based
  IDString	name;
  ColType::T	type;
  ZuDateTime	epoch;		// time origin for a time series
  BlkOffset	blkOffset;	// first retained block
};

ZfStruct(ZdfDBAPI, (Column, FB),
  (id,		(Ctor<0>, Keys<0>, Descend<0>),	UInt32),
  (name,	(Ctor<1>, Keys<1>),		String),
  (type,	(Ctor<2>),			UInt8),
  (epoch,	(Ctor<3>),			DateTime),
  (blkOffset,	(Ctor<4>, Mutable),		UInt64));

struct Dict {
friend ZfStructPrint ZuPrintType(Dict *);
friend Zfb::AsTable<"Zdf.DB.fbs.Dict"> ZfbFmt(Dict *);

  ColID	seriesID;
  uint32_t	code;
  DictString	text;
};

ZfStruct(ZdfDBAPI, (Dict, FB),
  (seriesID,	(Ctor<0>, Keys<0>, Group<0>),	UInt32),
  (code,	(Ctor<1>, Keys<0>),		UInt32),
  (text,	(Ctor<2>),			String));

struct BlkInt {
friend ZfStructPrint ZuPrintType(BlkInt *);
friend Zfb::AsTable<"Zdf.DB.fbs.BlkInt"> ZfbFmt(BlkInt *);

  BlkOffset	blkOffset;
  Offset	offset;
  int128_t	last;
  ColID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfDBAPI, (BlkInt, FB),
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
  ColID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfDBAPI, (BlkDecimal, FB),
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
  ColID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfDBAPI, (BlkFloat, FB),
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
  ColID	seriesID;
  BlkCount	count;
};

ZfStruct(ZdfDBAPI, (BlkBytes, FB),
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
  ColID		seriesID;
  BlkDataBuf		buf;
  BlkCache		*blk = nullptr;	// shard-local, outside the wire schema
};

ZfStruct(ZdfDBAPI, (BlkData, FB),
  (seriesID,	(Ctor<1>, Keys<0>, Group<0>, Descend<0>),	UInt32),
  (blkOffset,	(Ctor<0>, Keys<0>, Descend<0>),			UInt64),
  (buf,		(Mutable),					Bytes));

ZdbTableDerive(TableCatalog, (ZdfDB::DB::Table));
ZdbTableDerive(ColumnCatalog, (ZdfDB::DB::Column));
ZdbTableDerive(DictTable, Dict);
ZdbTableDerive(BlkIntTable, BlkInt);
ZdbTableDerive(BlkDecimalTable, BlkDecimal);
ZdbTableDerive(BlkFloatTable, BlkFloat);
ZdbTableDerive(BlkBytesTable, BlkBytes);
ZdbTableDerive(BlkDataTable, BlkData);

} // ZdfDB::DB

#endif /* ZdfDBSchema_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic database table telemetry

#ifndef ZtcDBTable_HH
#define ZtcDBTable_HH

#ifndef ZdbLib_HH
#include <zof/ZdbLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>

#include <zof/ZfStruct.hh>

#include <zof/Zfb.hh>

#include <zof/ZtcTypes.hh>
#include <zof/ZtcRAGMap.hh>


namespace Ztc {

namespace RAG { Zfb::AsEnum<"Ztc.fbs.RAG"> ZfbFmt(Map *); }

ZtEnumNS(ZdbAPI, DBCacheMode, int8_t, Normal, All);
namespace DBCacheMode { Zfb::AsEnum<"Ztc.fbs.DBCacheMode"> ZfbFmt(Map *); }

using DBTableID =
  ZtString<ZtStringHeapID<"Ztc.DBTableID">>;

// display sequence:
//   dbID, id, cacheMode, cacheSize, count, cacheLoads, cacheMisses, cacheEvictions, rag
struct DBTableTelemetry {
friend ZfStructPrint ZuPrintType(DBTableTelemetry *);
friend Zfb::AsTable<"Ztc.fbs.DBTableTelemetry"> ZfbFmt(DBTableTelemetry *);

  ZuID			dbID;		// primary key
  DBTableID		id;		// primary key
  uint64_t		count = 0;
  uint64_t		cacheLoads = 0;
  uint64_t		cacheMisses = 0;
  uint64_t		cacheEvictions = 0;
  uint32_t		cacheSize = 0;
  DBCacheMode::T	cacheMode = -1;

  RAG::T rag() const {
    uint64_t total = cacheLoads + cacheMisses;
    if (!total) return RAG::Off;
    if (cacheMisses * 10 > (total<<3)) return RAG::Red;
    if ((cacheMisses<<1) > total) return RAG::Amber;
    return RAG::Green;
  }
  void rag(RAG::T) { } // unused
};
ZfStruct(ZdbAPI, (DBTableTelemetry, FB),
  (dbID,		(Ctor<0>, Keys<0>),			String),
  (id,			(Ctor<1>, Keys<0>),			String),
  (cacheMode,		(Ctor<7>, Enum<DBCacheMode::Map>),	Int8),
  (cacheSize,		(Ctor<6>),				UInt32),
  (count,		(Ctor<2>, Mutable, Series, Delta),	UInt64),
  (cacheLoads,		(Ctor<3>, Mutable, Series, Delta),	UInt64),
  (cacheMisses,		(Ctor<4>, Mutable, Series, Delta),	UInt64),
  (cacheEvictions,	(Ctor<5>, Mutable, Series, Delta),	UInt64),
  ((rag, RdFn),		(Synthetic, Series, Enum<RAG::Map>),	Int8));

struct DBTable {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, ZuCSpan>));
  virtual TelKey telKey() const = 0;
  virtual void telemetry(DBTableTelemetry &) const = 0;
};

} // Ztc

#endif /* ZtcDBTable_HH */

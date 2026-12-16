//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic database host telemetry

#ifndef ZtcDBHost_HH
#define ZtcDBHost_HH

#ifndef ZdbLib_HH
#include <zof/ZdbLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZiIP.hh>

#include <zof/ZfStruct.hh>

#include <zof/Zfb.hh>

#include <zof/ZtcTypes.hh>
#include <zof/ZtcRAGMap.hh>


namespace Ztc {

namespace RAG { Zfb::AsEnum<"Ztc.fbs.RAG"> ZfbFmt(Map *); }

ZtEnumNS(ZdbAPI, DBHostState, int8_t,
  Instantiated,
  Initialized,
  Electing,
  Active,
  Inactive,
  Stopping);
namespace DBHostState { Zfb::AsEnum<"Ztc.fbs.DBHostState"> ZfbFmt(Map *); }

// display sequence: ip, dbID, id, priority, state, voted, port, rag
struct DBHostTelemetry {
friend ZfStructPrint ZuPrintType(DBHostTelemetry *);
friend Zfb::AsTable<"Ztc.fbs.DBHostTelemetry"> ZfbFmt(DBHostTelemetry *);

  ZuID			dbID;		// primary key
  ZuID			id;		// primary key
  ZiIP			ip;
  uint32_t		priority = 0;
  uint16_t		port = 0;
  DBHostState::T	state = DBHostState::Instantiated;
  uint8_t		voted = 0;

  RAG::T rag() const {
    switch (state) {
      case DBHostState::Instantiated: return RAG::Off;
      case DBHostState::Active: return RAG::Green;
      case DBHostState::Initialized:
      case DBHostState::Electing:
      case DBHostState::Inactive:
      case DBHostState::Stopping: return RAG::Amber;
      default: return RAG::Off;
    }
  }
  void rag(RAG::T) { } // unused
};
ZfStruct(ZdbAPI, (DBHostTelemetry, FB),
  (ip,		(Ctor<2>),					UDT),
  (dbID,	(Ctor<0>, Keys<0>),				String),
  (id,		(Ctor<1>, Keys<0>),				String),
  (priority,	(Ctor<3>),					UInt32),
  (state,	(Ctor<5>, Mutable, Enum<DBHostState::Map>),	Int8),
  (voted,	(Ctor<6>, Mutable, Series),			Bool),
  (port,	(Ctor<4>),					UInt16),
  ((rag, RdFn),	(Synthetic, Series, Enum<RAG::Map>),		Int8));

struct DBHost {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, ZuCSpan>));
  virtual TelKey telKey() const = 0;
  virtual void telemetry(DBHostTelemetry &) const = 0;
};


} // Ztc

#endif /* ZtcDBHost_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic database telemetry

#ifndef ZtcDB_HH
#define ZtcDB_HH

#ifndef ZdbLib_HH
#include <zof/ZdbLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include <zof/ZmFn_.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmRWLock.hh>

#include <zof/ZfStruct.hh>

#include <zof/Zfb.hh>

#include <zof/ZdbTypes.hh>

#include <zof/ZtcDBTable.hh>
#include <zof/ZtcDBHost.hh>
#include <zof/ZtcRAGMap.hh>
#include <zof/ZtcTypes.hh>


namespace Ztc {

namespace RAG { Zfb::AsEnum<"Ztc.fbs.RAG"> ZfbFmt(Map *); }

using DBString = Zdb_::String;
using DBThreads = Zdb_::Threads;
using DBSIDs = Zdb_::SIDs;

struct DBMgr;

// display sequence:
//   thread, threads, nShards, self, leader, prev, next, nCxns, heartbeatFreq,
//   heartbeatTimeout, reconnectFreq, electionTimeout, nTables, nHosts, nPeers,
//   state, active, recovering, replicating, rag, nRows, sizeBytes, sizeTime, sizeBasis
struct DBTelemetry {
friend ZfStructPrint ZuPrintType(DBTelemetry *);
friend Zfb::AsTable<"Ztc.fbs.DBTelemetry"> ZfbFmt(DBTelemetry *);

  ZuID			thread;
  ZuID			self;
  ZuID			leader;
  ZuID			prev;
  ZuID			next;
  DBThreads		threads;
  uint64_t		nRows = UINT64_MAX;
  uint64_t		sizeBytes = 0;
  uint64_t		sizeTime = 0;
  uint32_t		nShards = 0;
  uint32_t		nCxns = 0;
  uint32_t		heartbeatFreq = 0;
  uint32_t		heartbeatTimeout = 0;
  uint32_t		reconnectFreq = 0;
  uint32_t		electionTimeout = 0;
  uint16_t		nTables = 0;
  uint8_t		nHosts = 0;
  uint8_t		nPeers = 0;
  DBHostState::T	state = -1;
  uint8_t		active = 0;
  uint8_t		recovering = 0;
  uint8_t		replicating = 0;
  uint8_t		sizeBasis = 0;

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
ZfStruct(ZdbAPI, (DBTelemetry, FB),
  (thread,		(Ctor<0>),					String),
  (threads,		(Ctor<5>),					StringVec),
  (nShards,		(Ctor<9>),					UInt32),
  (self,		(Ctor<1>, Keys<0>),				String),
  (leader,		(Ctor<2>, Mutable),				String),
  (prev,		(Ctor<3>, Mutable),				String),
  (next,		(Ctor<4>, Mutable),				String),
  (nCxns,		(Ctor<10>, Mutable, Series),			UInt32),
  (heartbeatFreq,	(Ctor<11>),					UInt32),
  (heartbeatTimeout,	(Ctor<12>),					UInt32),
  (reconnectFreq,	(Ctor<13>),					UInt32),
  (electionTimeout,	(Ctor<14>),					UInt32),
  (nTables,		(Ctor<15>),					UInt16),
  (nHosts,		(Ctor<16>),					UInt8),
  (nPeers,		(Ctor<17>),					UInt8),
  (state,		(Ctor<18>, Mutable, Enum<DBHostState::Map>),	Int8),
  (active,		(Ctor<19>, Mutable),				UInt8),
  (recovering,		(Ctor<20>, Mutable),				UInt8),
  (replicating,		(Ctor<21>, Mutable),				UInt8),
  ((rag, RdFn),		(Synthetic, Series, Enum<RAG::Map>),		Int8),
  (nRows,		(Ctor<6>, Mutable, Deflt<UINT64_MAX>),		UInt64),
  (sizeBytes,		(Ctor<7>, Mutable, Deflt<0>),			UInt64),
  (sizeTime,		(Ctor<8>, Mutable, Deflt<0>),			UInt64),
  (sizeBasis,		(Ctor<22>, Mutable, Deflt<0>),			UInt8));

struct ZdbAPI DB {
  using AllDBTablesFn = ZmFn<void(DBTable *), AllFnHeapID>;
  using AllDBHostsFn = ZmFn<void(DBHost *), AllFnHeapID>;

  ZuDerive(TelKey, (ZuTuple<ZuCSpan>));
  virtual TelKey telKey() const = 0;
  virtual void telemetry(DBTelemetry &data) const = 0;
  virtual bool start() = 0;
  virtual bool stop() = 0;
  virtual unsigned allDBTables(AllDBTablesFn fn) const = 0;
  virtual unsigned allDBHosts(AllDBHostsFn fn) const = 0;

protected:
  static void hostAdded_(DBHost *);
  static void hostDeleted_(DBHost *);
  static void tableAdded_(DBTable *);
  static void tableDeleted_(DBTable *);
};

struct ZdbAPI DBMgr {
private:
  using WatchLock = ZmRWLock;
  using WatchGuard = ZmGuard<WatchLock>;

  static WatchLock &watchLock_();

public:
  using AllFn = ZmFn<void(DB *), AllFnHeapID>;
  using CaptureFn =
    ZmFn<void(ZuSpan<const DBTelemetry>), AllFnHeapID>;
  using AddFn = ZmFn<void(DB *), WatchFnHeapID>;
  using DelFn = ZmFn<void(DB *), WatchFnHeapID>;
  using AddHostFn = ZmFn<void(DBHost *), WatchFnHeapID>;
  using DelHostFn = ZmFn<void(DBHost *), WatchFnHeapID>;
  using AddTableFn = ZmFn<void(DBTable *), WatchFnHeapID>;
  using DelTableFn = ZmFn<void(DBTable *), WatchFnHeapID>;

  static void add(DB *);
  static void del(DB *);
  static unsigned all(AllFn fn);
  static void capture(CaptureFn fn);
  template <typename L> static void guard(L &&l) {
    WatchGuard guard(watchLock_());
    ZuFwd<L>(l)();
  }
  static void watch(
    AddFn, DelFn,
    AddHostFn, DelHostFn,
    AddTableFn, DelTableFn);
  static void unwatch();

private:
  friend struct DB;
  static void hostAdded_(DBHost *);
  static void hostDeleted_(DBHost *);
  static void tableAdded_(DBTable *);
  static void tableDeleted_(DBTable *);
};

} // Ztc

#endif /* ZtcDB_HH */

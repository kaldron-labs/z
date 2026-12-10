//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZmHash telemetry

#ifndef ZtcHash_HH
#define ZtcHash_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuID.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTuple.hh>
#include <zof/ZuVStream.hh>

#include <zof/ZmFn_.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmPLock.hh>

#include <zof/ZtcTypes.hh>

namespace Ztc {

// display sequence:
//   id, addr, logicalID, indexID, primary, shadow, linear, bits, cBits,
//   loadFactor, nodeSize, count, maxCount, effLoadFactor, resized, rag
// derived display fields:
//   slots = 1<<bits
//   locks = 1<<cBits
struct HashTelemetry {
  ZuID		id;		// primary key
  uint64_t	logicalID = 0;	// zero is absent on older records
  uintptr_t	addr = 9;	// primary key
  double	loadFactor = 0.0; // (double)N / 16.0
  double	effLoadFactor = 0.0; // graphable (*)
  uint64_t	count = 0;	// graphable (*)
  uint64_t	maxCount = 0;	// graphable (*)
  uint32_t	nodeSize = 0;
  uint32_t	indexID = 0;
  uint32_t	resized = 0;	// dynamic
  uint8_t	bits = 0;
  uint8_t	cBits = 0;
  uint8_t	linear = 0;
  uint8_t	shadow = 0;
  bool		primary = false;

  RAG::T rag() const {
    if (resized) return RAG::Red;
    if (effLoadFactor >= loadFactor * 0.8) return RAG::Amber;
    return RAG::Green;
  }
  void rag(RAG::T) { }
};

// Note: ZtStruct metadata declaration is deferred

struct Hash {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, uintptr_t>));
  static ZmAPI uint64_t nextID();
  virtual TelKey telKey() const = 0;
  virtual void telemetry(HashTelemetry &) const = 0;
};

struct ZmAPI HashMgr {
private:
  using WatchLock = ZmPLock;
  using WatchGuard = ZmGuard<WatchLock>;

public:
  using MatchFn = ZmFn<bool(Hash *), AllFnHeapID>;
  using CaptureFn =
    ZmFn<void(ZuSpan<const HashTelemetry>, uint64_t), AllFnHeapID>;

private:
  static WatchLock &watchLock_();

public:
  using AllFn = ZmFn<void(Hash *), AllFnHeapID>;
  using AddFn = ZmFn<void(Hash *), WatchFnHeapID>;
  using DelFn = ZmFn<void(Hash *), WatchFnHeapID>;

  static unsigned all(AllFn);
  static void capture(MatchFn, CaptureFn);
  template <typename L> static void guard(L &&l) {
    WatchGuard guard(watchLock_());
    ZuFwd<L>(l)();
  }
  static void watch(AddFn, DelFn);
  static void unwatch();
};

// Hash CSV

ZmExtern void HashCSV_print(ZuVStream);
struct HashCSV {
  template <typename S>
  void print(S &s) const { HashCSV_print(s); }
  friend ZuPrintFn ZuPrintType(HashCSV *);
};
static HashCSV hashCSV() { return HashCSV(); }

// Tune only bits: retain grown sizes, otherwise size from maxCount/headroom.
// Load the resulting configuration with ZiHashTune::init or ZiHashTune::load.
ZmExtern void HashTuneCSV_print(ZuVStream, double headroom);
struct HashTuneCSV {
  double headroom;
  HashTuneCSV(double headroom_) : headroom{headroom_} { }
  template <typename S>
  void print(S &s) const { HashTuneCSV_print(s, headroom); }
  friend ZuPrintFn ZuPrintType(HashTuneCSV *);
};
static HashTuneCSV hashTuneCSV(double headroom = 0.05) {
  return HashTuneCSV(headroom);
}

} // Ztc

#endif /* ZtcHash_HH */

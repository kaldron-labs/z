//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Shard-local probes for instrumented Zdf builds.

#ifndef ZdfDBTest_HH
#define ZdfDBTest_HH

#ifdef Zdf_TEST

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <zof/ZmFn.hh>
#include <zof/ZdfDBTypes.hh>

namespace ZdfDB {

using namespace Zdf;

using TestSaveDone = ZmFn<void(bool), ZmFnHeapID<"ZdfDB.Test.SaveDone">>;
using TestSaveFn = ZmFn<void(BlkOffset, TestSaveDone), ZmFnHeapID<"ZdfDB.Test.Save">>;

using TestReadFn = ZmFn<void(), ZmFnHeapID<"ZdfDB.Test.Read">>;
using TestHoldReadFn = ZmFn<void(TestReadFn), ZmFnHeapID<"ZdfDB.Test.HoldRead">>;
using TestWriteFn = ZmFn<void(ColIndex), ZmFnHeapID<"ZdfDB.Test.Write">>;

struct TestCounts {
  uint64_t	readBindings = 0;
  uint64_t	readSegments = 0;
  uint64_t	readValues = 0;
  uint64_t	readRestarts = 0;
  uint64_t	bindings = 0;
  uint64_t	getters = 0;
  uint64_t	refreshes = 0;
  uint64_t	appendCalls = 0;
  uint64_t	appendValues = 0;
  uint64_t	scaleChoices = 0;
  uint64_t	readBytes = 0;
  uint64_t	peakReadBytes = 0;
  unsigned	readFills = 0;
  unsigned	peakReadFills = 0;
  uint64_t	pins = 0;
  uint64_t	unpins = 0;
  uint64_t	abortedReleases = 0;
  uint64_t	checkedFrames = 0;
  uint64_t	trustedFrames = 0;
  uint64_t	appendCopies = 0;
  uint64_t	appendBytes = 0;
  uint64_t	placementRetries = 0;
  uint64_t	stageCopies = 0;
  uint64_t	stageBytes = 0;
  uint64_t	stageGrowth = 0;
  uint64_t	compressions = 0;
  uint64_t	saveUnpins = 0;
};

struct TestState {
  Offset		readHead = 0;
  bool			shortRead = false;
  bool			failDecode = false;
  TestCounts		counts;
  TestSaveFn		save;
  TestHoldReadFn	holdRead;
  TestHoldReadFn	holdLookup;
  TestWriteFn		write;
  uint64_t		readBytes = 0;
  unsigned		readFills = 0;
  ColIndex		failWrite = NoCol;
  unsigned		skipWrites = 0;
  bool			failStop = false;
};

// Bind and clear this on the series shard. The state must outlive held saves.
ZdfDBAPI TestState *&testState();

} // namespace ZdfDB

#endif
#endif /* ZdfDBTest_HH */

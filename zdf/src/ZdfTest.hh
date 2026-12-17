//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Shard-local probes for instrumented Zdf builds.

#ifndef ZdfTest_HH
#define ZdfTest_HH

#ifdef Zdf_TEST

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <zof/ZmFn.hh>
#include <zof/ZdfTypes.hh>

namespace Zdf {

namespace TestSaveStage { enum { Header, Payload }; }

using TestSaveDone = ZmFn<void(bool), ZmFnHeapID<"Zdf.Test.SaveDone">>;
using TestSaveFn = ZmFn<void(BlkOffset, unsigned, TestSaveDone), ZmFnHeapID<"Zdf.Test.Save">>;

struct TestCounts {
  uint64_t	pinCompares = 0;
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
  uint64_t	pendingAdds = 0;
  uint64_t	pendingFinds = 0;
  uint64_t	pendingErases = 0;
  uint64_t	pendingCompares = 0;
  uint64_t	pendingIndices = 0;
  uint64_t	indexReleases = 0;
  uint64_t	saveUnpins = 0;
};

struct TestState {
  TestCounts	counts;
  TestSaveFn	save;
};

// Bind and clear this on the series shard. The state must outlive held saves.
ZdfAPI TestState *&testState();

} // namespace Zdf

#endif
#endif /* ZdfTest_HH */

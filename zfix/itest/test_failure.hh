//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef test_failure_HH
#define test_failure_HH

#include <zof/ZuTestUtil.hh>

#include "../util/io_failure.hh"

// Worker callbacks record failures for the owning thread's TAP assertions.
#define ZfixTest_FAIL(state, ...) do { \
  const ZeAnyEvent &event = ZeEVENT(Error, "zfix", Zfix::printIOFailure); \
  ZuTestUtil::log_("# ", event __VA_OPT__(, ' ',) __VA_ARGS__); \
  (state).markFailed(); \
} while (0)

#endif /* test_failure_HH */

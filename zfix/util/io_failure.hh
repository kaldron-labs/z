//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef io_failure_HH
#define io_failure_HH

#include <zof/ZuBox.hh>
#include <zof/ZePlatform.hh>
#include <zof/ZiLog.hh>

namespace Zfix {

  inline constexpr auto printIOFailure = [](auto &s, const ZeEventInfo &info) {
    s << '"' << Ze::file(info.file) << "\":" << ZuBoxed(info.line) << " I/O failure";
  };

}

// Log on the failing thread before waking the waiting fixture or load driver.
#define Zfix_IO_FAIL(state) do { \
  ZiLOG(Error, "zfix", Zfix::printIOFailure); \
  (state).markFailed(); \
} while (0)

#endif /* io_failure_HH */

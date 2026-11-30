//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// assertions

#include <stdio.h>
#include <assert.h>

#include <zof/ZuBox.hh>
#include <zof/ZuTime.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmPlatform.hh>
#include <zof/ZmTrap.hh>
#include <zof/ZmScratch.hh>

#ifdef _WIN32
#define snprintf _snprintf
#endif

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4996)
#endif

[[noreturn]] void ZmAssert_fail(
    const char *expr, const char *file, unsigned line, const char *fn)
{
  auto buf = ZmScratch(char, 16384);

  if (fn)
    buf << '"' << file << "\":" << line <<
      ' ' << fn << " Assertion '" << expr << "' failed";
  else
    buf << '"' << file << "\":" << line <<
      " Assertion '" << expr << "' failed";

  ZmTrap::log(buf);
  ::abort();
}

#ifdef _MSC_VER
#pragma warning(pop)
#endif

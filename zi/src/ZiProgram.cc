//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// current program

#include <zof/ZiProgram.hh>

#ifndef _WIN32

#ifdef linux
extern "C" {
  extern char *program_invocation_short_name; // @z{suppress: identifier_length}
}
#endif

Zi::Name ZiProgram::name()
{
#ifdef linux
  return program_invocation_short_name;
#else
  return {};
#endif
}

#else /* !_WIN32 */

Zi::Path ZiProgram::cmdLine()
{
  return GetCommandLine();
}

Zi::Name ZiProgram::name()
{
  return name(cmdLine());
}

Zi::Name ZiProgram::name(const Zi::Path &cmdLine_)
{
  auto cmdLine = cmdLine_.cspan();
  if (!cmdLine) return {};

  bool quoted = cmdLine[0] == L'"';
  if (quoted) cmdLine.offset(1);
  auto delimiter = quoted ? L'"' : L' ';
  auto n = cmdLine.find([delimiter](wchar_t c) { return c == delimiter; });
  if (n >= 0) cmdLine.trunc(n);
  return Zi::Name{cmdLine};
}

#endif /* !_WIN32 */

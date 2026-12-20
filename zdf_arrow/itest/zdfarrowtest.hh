//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdfarrowtest_HH
#define zdfarrowtest_HH

#ifdef _WIN32
#include <process.h>
#else
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZiFile.hh>

#include "../test/ZdfArrowTest.hh"

namespace ZdfArrowTest {

inline Options plugins()
{
  Options options;
  if (auto p = getenv("ZDF_ARROW_LZ4_MODULE")) options.lz4 = Zi::Path{p};
  if (auto p = getenv("ZDF_ARROW_ZSTD_MODULE")) options.zstd = Zi::Path{p};
  return options;
}

template <typename ...Args> bool launch(const char *exec, Args ...args)
{
  const char *argv[] = {exec, args..., nullptr};
#ifdef _WIN32
  return _spawnv(_P_WAIT, exec, argv) == 0;
#else
  auto pid = fork();
  if (pid < 0) return false;
  if (!pid) {
    execv(exec, const_cast<char *const *>(argv));
    _exit(127);
  }
  int status;
  pid_t result;
  do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
  return result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

} // ZdfArrowTest

#endif /* zdfarrowtest_HH */

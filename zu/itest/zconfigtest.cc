//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zlib/ZuTestUtil.hh>
using namespace ZuTestUtil;

static void fixtures()
{
  ZuTestScope(fixtures);
  for (auto suite : {"cli", "sdk", "cross", "deps", "tui", "installer"}) {
    auto pid = fork();
    if (!pid) {
      execl("/bin/sh", "sh", ZCONFIG_FIXTURES, suite, nullptr);
      _exit(127);
    }
    int status = 0;
    pid_t waited = -1;
    if (pid > 0)
      do waited = waitpid(pid, &status, 0); while (waited < 0 && errno == EINTR);
    ZuCHECK(pid > 0 && waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0, suite);
  }
}

int main()
{
  ZuTestMain();
  ZuTestCall(fixtures);
}

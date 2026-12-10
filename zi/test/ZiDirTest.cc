//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZiDir.hh>
#include <zof/ZiFile.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

namespace ZiDirTest_ {
Zi::Path testRoot;
Zi::Path entryPath;

void initPaths(const Zi::Path &fixture)
{
  testRoot = fixture;
  entryPath = ZiFile::append(testRoot, "entry.txt");
}

void cleanupDir()
{
  ZiFile::remove(entryPath);
  ZiFile::rmdir(testRoot);
}

bool setupDir()
{
  cleanupDir();
  if (ZiFile::mkdir(testRoot) != Zi::OK) {
    log_("mkdir failed: ", testRoot);
    return false;
  }

  ZiFile f;
  if (f.open(entryPath, ZiFile::Write | ZiFile::GC) != Zi::OK) {
    log_("open failed: ", f.error());
    return false;
  }
  if (f.write("x", 1) != Zi::OK) {
    log_("write failed: ", f.error());
    return false;
  }
  f.close();
  return true;
}

void testOpenReadAndEOF()
{
  ZuTestScopeRT(testOpenReadAndEOF);

  ZuCheckRT(setupDir(), return);

  ZiDir dir;
  ZuCheckRT(dir.open(testRoot) == Zi::OK);

  bool sawFile = false;
  bool sawDot = false;
  bool sawDotDot = false;

  Zi::Path name;
  for (;;) {
    int rc = dir.read(name);
    if (rc == Zi::EndOfFile) break;
    ZuCheckRT(rc == Zi::OK);
    if (rc != Zi::OK) break;

    if (name == "entry.txt") sawFile = true;
    if (name == ".") sawDot = true;
    if (name == "..") sawDotDot = true;
  }

  ZuCheckRT(sawFile);
  ZuCheckRT(sawDot);
  ZuCheckRT(sawDotDot);

  // Stable EOF after iteration completes.
  ZuCheckRT(dir.read(name) == Zi::EndOfFile);
  dir.close();
}

void testReadBeforeOpenFails()
{
  ZuTestScope(testReadBeforeOpenFails);

  ZiDir dir;
  Zi::Path name;
  ZuCheck(dir.read(name) == Zi::IOError);
}

void testOpenNondirectoryFails()
{
  ZuTestScope(testOpenNondirectoryFails);

  bool ready = setupDir();
  ZuCheck(ready);
  if (!ready) return;

  ZiDir dir;
  ZuCheck(dir.open(entryPath) == Zi::IOError);
  dir.close();
}

#ifndef _WIN32
static int fixtureFailureChild()
{
  ZiTestDir owned;
  if (owned.init("../invalid") != Zi::IOError || owned.path()) return 2;
  if (owned.init("ZiDirTest-child") != Zi::OK) return 3;
  const auto &path = owned.path();
  if (::write(STDOUT_FILENO, path.data(), path.length()) != int(path.length())) return 4;
  auto missing = ZiFile::append(path, "missing/child");
  ZiFile file;
  if (file.open(missing, ZiFile::Write | ZiFile::GC) == Zi::OK) return 5;
  if (::geteuid()) {
    if (::chmod(path, 0) < 0) return 6;
    int result = owned.close();
    if (::chmod(path, 0700) < 0) return 7;
    if (result != Zi::IOError) return 8;
  }
  return 1; // Simulated fixture setup failure unwinds the owner.
}
#endif

void testFixtureFailure(const char *self)
{
  ZuTestScopeRT(testFixtureFailure);
#ifndef _WIN32
  int pipeFD[2];
  ZuCheckRT(!::pipe(pipeFD), return);
  pid_t pid = ::fork();
  if (!pid) {
    ::close(pipeFD[0]);
    if (::dup2(pipeFD[1], STDOUT_FILENO) < 0) _exit(126);
    if (pipeFD[1] != STDOUT_FILENO) ::close(pipeFD[1]);
    ::execlp(self, self, "--fixture-failure", static_cast<char *>(nullptr));
    _exit(127);
  }
  ::close(pipeFD[1]);
  if (pid < 0) {
    ::close(pipeFD[0]);
    ZuCheckRT(false);
    return;
  }

  char buf[PATH_MAX];
  int n;
  do n = ::read(pipeFD[0], buf, sizeof(buf)); while (n < 0 && errno == EINTR);
  ::close(pipeFD[0]);
  int status;
  pid_t reaped;
  do reaped = ::waitpid(pid, &status, 0); while (reaped < 0 && errno == EINTR);
  ZuCheckRT(reaped == pid && WIFEXITED(status) && WEXITSTATUS(status) == 1);
  ZuCheckRT(n > 0, return);
  Zi::Path path{buf, unsigned(n)};
  ZuCheckRT(!ZiStat{path}.exists());
#else
  ZiTestDir owned;
  ZuCheckRT(owned.init("../invalid") == Zi::IOError);
  ZuCheckRT(!owned.path());
#endif
}

} // ZiDirTest_

using namespace ZiDirTest_;

int main(int argc, char **argv)
{
  ZiTest::init("ZiDirTest");
#ifndef _WIN32
  if (argc == 2 && !::strcmp(argv[1], "--fixture-failure"))
    return fixtureFailureChild();
#endif
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZiDirTest-dir") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  ZmTrap::trap();

  initPaths(fixture.path());
  parse(argc, argv);
  ZuTestCall(testOpenReadAndEOF);
  ZuTestCall(testReadBeforeOpenFails);
  ZuTestCall(testOpenNondirectoryFails);
  ZuTestCall(testFixtureFailure, argv[0]);
  ZuCheck(fixture.close() == Zi::OK);
  return 0;
}

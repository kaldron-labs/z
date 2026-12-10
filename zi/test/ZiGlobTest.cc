//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZiGlob.hh>
#include <zof/ZiFile.hh>

#include <zof/ZiLog.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

static Zi::Path testRoot;
static Zi::Path subdirPath;
static Zi::Path alphaPath;
static Zi::Path betaPath;

static void initPaths(const Zi::Path &fixture)
{
  testRoot = fixture;
  subdirPath = ZiFile::append(testRoot, "subdir");
  alphaPath = ZiFile::append(testRoot, "alpha.txt");
  betaPath = ZiFile::append(testRoot, "beta.log");

}

static void cleanupTmpDir()
{
  ZiFile::remove(alphaPath);
  ZiFile::remove(betaPath);
  ZiFile::rmdir(subdirPath);
  ZiFile::rmdir(testRoot);
}

static bool makeFile(const Zi::Path &path, ZuCSpan contents)
{
  ZiFile f;
  if (f.open(path, ZiFile::Write | ZiFile::GC) != Zi::OK) {
    log_("open(", path, ") failed: ", f.error());
    return false;
  }
  if (f.write(contents.data(), contents.length()) != Zi::OK) {
    log_("write(", path, ") failed: ", f.error());
    return false;
  }
  f.close();
  return true;
}

static void setupFixtures()
{
  cleanupTmpDir();
  if (ZiFile::mkdir(testRoot) != Zi::OK) {
    log_("mkdir root failed: ", testRoot);
    ZiLog::stop();
    Zm::exit(1);
  }
  if (ZiFile::mkdir(subdirPath) != Zi::OK) {
    log_("mkdir subdir failed: ", subdirPath);
    ZiLog::stop();
    Zm::exit(1);
  }
  if (!makeFile(alphaPath, "alpha") || !makeFile(betaPath, "beta"))
    Zm::exit(1);
}

static void testGlobIterate()
{
  ZuTestScope(testGlobIterate);

  setupFixtures();

  Zi::Path prefix = ZiFile::append(testRoot, "");
  ZiGlob g;
  ZuCheck(g.init(prefix));

  bool sawAlpha = false;
  bool sawBeta = false;
  bool sawSubdir = false;
  unsigned count = 0;

  while (auto entry = g.iterate(true, false)) {
    ++count;
    ZtString<> name;
    name << entry->name;
    if (name == "alpha.txt") sawAlpha = true;
    if (name == "beta.log") sawBeta = true;
    if (name == "subdir" && entry->isdir) sawSubdir = true;
  }

  ZuCheck(sawAlpha);
  ZuCheck(sawBeta);
  ZuCheck(sawSubdir);
  ZuCheck(count >= 3);
}

static void testPrefixWrapReverse()
{
  ZuTestScope(testPrefixWrapReverse);

  setupFixtures();

  {
    ZiGlob g;
    Zi::Path pfx = ZiFile::append(testRoot, "a");
    ZuCheck(g.init(pfx));
    auto entry = g.iterate(true, false);
    ZuCheck(entry);
    ZuCheck(entry && entry->name == "alpha.txt");
    ZuCheck(!g.iterate(true, false));
    g.reset();
    auto again = g.iterate(true, false);
    ZuCheck(again);
    ZuCheck(again && again->name == "alpha.txt");
  }

  {
    ZiGlob g;
    Zi::Path pfx = ZiFile::append(testRoot, "b");
    ZuCheck(g.init(pfx));
    auto entry = g.iterate(true, false);
    ZuCheck(entry);
    ZuCheck(entry && entry->name == "beta.log");
  }

  {
    ZiGlob g;
    Zi::Path pfx = ZiFile::append(testRoot, "");
    ZuCheck(g.init(pfx));
    ZuCheck(g.iterate(true, true));
    ZuCheck(g.iterate(true, true));
    ZuCheck(g.iterate(false, true));
  }
}


int main(int argc, char **argv)
{
  ZiTest::init("ZiGlobTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZiGlobTest-glob") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  ZmTrap::trap();

  initPaths(fixture.path());
  parse(argc, argv);
  ZuTestCall(testGlobIterate);
  ZuTestCall(testPrefixWrapReverse);
  ZuCheck(fixture.close() == Zi::OK);
  return 0;
}

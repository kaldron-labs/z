//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>
#include <zof/ZmTrap.hh>
#include <zof/ZiFile.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

enum { TestAge = 3 }; // exercise bounded rotation with a short history

static Zi::Path basePath;
static Zi::Path testRoot;

static Zi::Path rotated(unsigned i)
{
  Zi::Path path;
  path << basePath << '.' << ZuBox<unsigned>(i);
  return path;
}

static void initPaths(const Zi::Path &fixture)
{
  testRoot = fixture;
  basePath = ZiFile::append(testRoot, "file");
}

static void cleanupAge()
{
  ZiFile::remove(basePath);
  for (unsigned i = 0; i <= 8; i++)
    ZiFile::remove(rotated(i));
}

static bool writeBase(const char *s)
{
  ZiFile f;
  if (f.open(basePath, ZiFile::Write | ZiFile::GC) != Zi::OK) {
    log_("open(age) failed: ", f.error());
    return false;
  }
  if (f.write(s, static_cast<unsigned>(::strlen(s))) != Zi::OK) {
    log_("write(age) failed: ", f.error());
    return false;
  }
  f.close();
  return true;
}

static bool writePath(const Zi::Path &path, const char *s)
{
  ZiFile f;
  if (f.open(path, ZiFile::Write | ZiFile::GC) != Zi::OK) return false;
  return f.write(s, static_cast<unsigned>(::strlen(s))) == Zi::OK;
}

static ZtString<> readPath(const Zi::Path &path)
{
  ZiFile f;
  if (f.open(path, ZiFile::ReadOnly, 0777) != Zi::OK) {
    log_("open(", path, ") failed: ", f.error());
    return {};
  }
  char buf[128];
  int n = f.read(buf, sizeof(buf));
  if (n < 0) {
    log_("read(", path, ") failed: ", f.error());
    return {};
  }
  ZtString<> out;
  out << ZuCSpan(buf, static_cast<unsigned>(n));
  f.close();
  return out;
}

static void testAgeRotationBounded()
{
  ZuTestScopeRT(testAgeRotationBounded);

  cleanupAge();

  ZuCheckRT(writeBase("A"), return);
  ZiFile::age(basePath, TestAge);

  ZuCheckRT(writeBase("B"), return);
  ZiFile::age(basePath, TestAge);

  ZuCheckRT(writeBase("C"), return);
  ZiFile::age(basePath, TestAge);

  ZuCheckRT(writeBase("D"), return);
  ZiFile::age(basePath, TestAge);

  ZuCheckRT(!ZiStat{basePath}.exists());
  ZuCheckRT(ZiStat{rotated(1)}.exists());
  ZuCheckRT(ZiStat{rotated(2)}.exists());
  ZuCheckRT(ZiStat{rotated(3)}.exists());
  ZuCheckRT(!ZiStat{rotated(4)}.exists());

  ZuCheckRT(readPath(rotated(1)) == "D");
  ZuCheckRT(readPath(rotated(2)) == "C");
  ZuCheckRT(readPath(rotated(3)) == "B");

  cleanupAge();
}

static void testTreeAgeAndRemoval()
{
  ZuTestScope(testTreeAgeAndRemoval);

  Zi::Path tree = ZiFile::append(testRoot, "tree");
  Zi::Path child = ZiFile::append(tree, "child");
  Zi::Path archived;
  archived << tree << ".1";

  ZuCheck(ZiFile::mkdir(tree) == Zi::OK);
  ZuCheck(writePath(child, "old"));
  ZiFile::ageTree(tree, TestAge);
  ZuCheck(!ZiStat{tree}.exists());
  ZuCheck(ZiStat{ZiFile::append(archived, "child")}.exists());

  ZuCheck(ZiFile::mkdir(tree) == Zi::OK);
  ZuCheck(writePath(child, "new"));
  ZiFile::ageTree(tree, TestAge);
  ZuCheck(readPath(ZiFile::append(archived, "child")) == "new");
  ZuCheck(ZiFile::removeTree(archived) == Zi::OK);
  ZuCheck(!ZiStat{archived}.exists());
  Zi::Path archived2;
  archived2 << tree << ".2";
  ZuCheck(ZiFile::removeTree(archived2) == Zi::OK);
}

static void testTreeDoesNotFollowSymlink()
{
  ZuTestScope(testTreeDoesNotFollowSymlink);
#ifndef _WIN32
  Zi::Path tree = ZiFile::append(testRoot, "links");
  Zi::Path target = ZiFile::append(testRoot, "target");
  Zi::Path link = ZiFile::append(tree, "link");
  ZuCheck(ZiFile::mkdir(tree) == Zi::OK);
  ZuCheck(writePath(target, "target"));
  ZuCheck(!::symlink(target, link));
  ZuCheck(ZiFile::removeTree(tree) == Zi::OK);
  ZuCheck(ZiStat{target}.exists());
  ZuCheck(ZiFile::remove(target) == Zi::OK);
#else
  ZuCheck(true);
#endif
}

static void testTreeRemovalError()
{
  ZuTestScope(testTreeRemovalError);
#ifndef _WIN32
  Zi::Path tree = ZiFile::append(testRoot, "unreadable");
  Zi::Path child = ZiFile::append(tree, "child");
  ZuCheck(ZiFile::mkdir(tree) == Zi::OK);
  ZuCheck(writePath(child, "child"));
  ZuCheck(!::chmod(tree, 0));
  ZeError error;
  ZuCheck(ZiFile::removeTree(tree, &error) == Zi::IOError);
  ZuCheck(!!error);
  ZuCheck(!::chmod(tree, 0700));
  ZuCheck(ZiFile::removeTree(tree) == Zi::OK);
#else
  ZuCheck(true);
#endif
}


int main(int argc, char **argv)
{
  ZiTest::init("ZiFileAgeTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZiFileAgeTest-age") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  ZmTrap::trap();

  initPaths(fixture.path());
  parse(argc, argv);
  ZuTestCall(testAgeRotationBounded);
  ZuTestCall(testTreeAgeAndRemoval);
  ZuTestCall(testTreeDoesNotFollowSymlink);
  ZuTestCall(testTreeRemovalError);
  ZuCheck(fixture.close() == Zi::OK);
  return 0;
}

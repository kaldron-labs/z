//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <cstdint>
#include <stdlib.h>
#include <string.h>

#include <zof/ZuArray.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZmTrap.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiFileTxStream.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

static Zi::Path testRoot;
static Zi::Path fooPath;
static Zi::Path barPath;
static Zi::Path bazPath;
static Zi::Path copyPath;
static Zi::Path renamedPath;
static Zi::Path testDir;
static Zi::Path childPath;
static Zi::Path linkPath;

static void initPaths(const Zi::Path &fixture)
{
  testRoot = fixture;

  fooPath = ZiFile::append(testRoot, "foo");
  barPath = ZiFile::append(testRoot, "bar");
  bazPath = ZiFile::append(testRoot, "baz");
  copyPath = ZiFile::append(testRoot, "copy");
  renamedPath = ZiFile::append(testRoot, "renamed");
  testDir = ZiFile::append(testRoot, "dir");
  childPath = ZiFile::append(testDir, "child.txt");
  linkPath = ZiFile::append(testDir, "link.txt");

}

static void cleanupFiles()
{
  ZiFile::remove(linkPath);
  ZiFile::remove(childPath);
  ZiFile::remove(fooPath);
  ZiFile::remove(barPath);
  ZiFile::remove(bazPath);
  ZiFile::remove(copyPath);
  ZiFile::remove(renamedPath);
  ZiFile::rmdir(testDir);
}

static Zi::Path path(const char *s)
{
#ifndef _WIN32
  return s;
#else
  Zi::Path out;
  while (*s) out << wchar_t(*s++);
  return out;
#endif
}

static bool makeSymlink(const Zi::Path &target, const Zi::Path &link)
{
#ifndef _WIN32
  return ::symlink(target, link) == 0;
#else
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2 // @z{suppress: identifier_length}
#endif
  return CreateSymbolicLinkW(
    link, target, SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0 ||
    CreateSymbolicLinkW(link, target, 0) != 0;
#endif
}

static void testWriteReadAndBlockSize()
{
  ZuTestScope(testWriteReadAndBlockSize);

  cleanupFiles();

  ZtString<> hw = "Hello World\n";
  {
    ZiFile f;
    ZuCHECK(f.open(fooPath, ZiFile::Write, 0666) == Zi::OK,
      "open(foo) failed: ", f.error());

    ZuCHECK(f.write(hw.data(), hw.length()) == Zi::OK,
      "write(foo) failed: ", f.error());
    ZuCheck(f.offset() == static_cast<ZiFile::Offset>(hw.length()));

    ZiFile g;
    g.init(f.handle(), 0);
    ZuCheck(f.blkSize() > 0);
    ZuCheck(g.blkSize() == f.blkSize());

    f.close();
  }

  {
    ZiFile f;
    char buf[1024];
    ZuCHECK(f.open(fooPath, ZiFile::ReadOnly, 0777) == Zi::OK,
      "open(foo) for read failed: ", f.error());

    int i = f.read(buf, sizeof(buf) - 1);
    ZuCHECK(i >= 0, "read(foo) failed: ", f.error());
    ZuCheck(f.offset() == i);
    buf[i] = 0;

    ZtString<> got;
    got << ZuCSpan(buf, i);
    ZuCheck(got == hw);

    f.close();
  }
}

static void testSparseReadDefaultsToZero()
{
  ZuTestScope(testSparseReadDefaultsToZero);

  ZiFile::remove(barPath);

  ZiFile f;
  ZuCHECK(f.open(barPath, ZiFile::Create | ZiFile::Truncate, 0666) == Zi::OK,
    "open(bar) failed: ", f.error());

  uint32_t u = 1;
  ZuCHECK(f.pwrite(4, &u, sizeof(u)) == Zi::OK,
    "pwrite(bar) failed: ", f.error());
  ZuCheck(f.offset() == 0);

  u = 0xffffffffU;
  int n = f.pread(0, &u, sizeof(u));
  ZuCHECK(n >= static_cast<int>(sizeof(u)),
    "pread(bar) failed: ", f.error());
  ZuCheck(f.offset() == 0);
  ZuCheck(u == 0);

  f.close();
}

static void testVectoredIO()
{
  ZuTestScope(testVectoredIO);

  ZiFile::remove(bazPath);

  ZiFile f;
  ZuCHECK(f.open(bazPath, ZiFile::Create | ZiFile::Truncate, 0666) == Zi::OK,
    "open(baz) failed: ", f.error());

  const char *a = "alpha";
  const char *b = "beta";
  ZiVec wv[2];
  ZiVec_init(wv[0], const_cast<char *>(a), 5);
  ZiVec_init(wv[1], const_cast<char *>(b), 4);
  ZuCHECK(f.writev(wv, 2) == Zi::OK, "writev failed: ", f.error());
  ZuCheck(f.offset() == 9);

  const char *x = "ZZ";
  const char *y = "YY";
  ZiVec pwv[2];
  ZiVec_init(pwv[0], const_cast<char *>(x), 2);
  ZiVec_init(pwv[1], const_cast<char *>(y), 2);
  ZuCHECK(f.pwritev(2, pwv, 2) == Zi::OK, "pwritev failed: ", f.error());
  ZuCheck(f.offset() == 9);

  char out1[8] = {0};
  char out2[8] = {0};
  ZiVec rv[2];
  ZiVec_init(rv[0], out1, 4);
  ZiVec_init(rv[1], out2, 5);
  ZuCHECK(f.preadv(0, rv, 2) == Zi::OK, "preadv failed: ", f.error());
  ZuCheck(f.offset() == 9);

  ZtString<> got;
  got << ZuCSpan(out1, 4) << ZuCSpan(out2, 5);
  ZuCheck(got == "alZZYYeta");

  memset(out1, 0, sizeof(out1));
  memset(out2, 0, sizeof(out2));
  ZuCHECK(f.seek(0) == Zi::OK, "seek(baz) failed: ", f.error());
  ZuCHECK(f.readv(rv, 2) == Zi::OK, "readv failed: ", f.error());
  ZuCheck(f.offset() == 9);
  got = {};
  got << ZuCSpan(out1, 4) << ZuCSpan(out2, 5);
  ZuCheck(got == "alZZYYeta");

  f.close();
}

static void testSeekSizeTruncateSync()
{
  ZuTestScope(testSeekSizeTruncateSync);

  ZiFile::remove(fooPath);

  ZiFile f;
  ZuCHECK(f.open(fooPath, ZiFile::Write, 0666) == Zi::OK,
    "open failed: ", f.error());
  ZuCHECK(f.write("0123456789", 10) == Zi::OK, "write failed: ", f.error());
  ZuCheck(f.offset() == 10);

  ZuCheck(f.size() >= 10);
  ZuCheck(f.offset() == 10);

  ZuCHECK(f.seek(4) == Zi::OK, "seek failed: ", f.error());
  ZuCheck(f.offset() == 4);

  ZuCHECK(f.truncate(6) == Zi::OK, "truncate failed: ", f.error());
  ZuCheck(f.size() == 6);

  ZuCHECK(f.sync() == Zi::OK, "sync failed: ", f.error());
  f.close();

  ZiFile r;
  ZuCHECK(r.open(fooPath, ZiFile::ReadOnly, 0777) == Zi::OK,
    "open read failed: ", r.error());
  char buf[32];
  int n = r.read(buf, sizeof(buf));
  ZuCHECK(n == 6, "read expected 6 got ", n);
  r.close();
}

static void testMMapSpans()
{
  ZuTestScope(testMMapSpans);

  cleanupFiles();

  ZuCSpan data{"mapped"};
  ZiMMapFile file;
  ZuCHECK(file.mmap(
      fooPath, ZiFile::Create | ZiFile::Truncate | ZiFile::GC,
      data.length()) == Zi::OK, "mmap failed: ", file.error());

  auto span = file.span();
  ZuCheck(span.data() == file.addr());
  ZuCheck(span.length() == data.length());
  memcpy(span.data(), data.data(), data.length());

  const ZiMMapFile &cfile = file;
  ZuBSpan cspan = cfile.cspan();
  ZuCheck(cspan.data() == file.addr());
  ZuCheck(cspan.length() == data.length());
  ZuCheck(!memcmp(cspan.data(), data.data(), data.length()));

  file.close();
}

static void testMetadataAndPathHelpers()
{
  ZuTestScope(testMetadataAndPathHelpers);

  cleanupFiles();

  Zi::Path cwd = ZiFile::cwd();
  ZuCheck(!!cwd);
  ZuCheck(ZiStat{cwd}.isdir());

  ZuCHECK(ZiFile::mkdir(testDir) == Zi::OK, "mkdir failed");
  ZiStat dirStat{testDir};
  ZuCheck(dirStat.exists());
  ZuCheck(dirStat.isdir());

  {
    ZiFile f;
    ZuCHECK(f.open(fooPath, ZiFile::Write, 0666) == Zi::OK, "open failed: ", f.error());
    ZuCHECK(f.write("content", 7) == Zi::OK, "write failed: ", f.error());
    f.close();
  }

  ZiStat stat{fooPath};
  ZuCheck(stat.exists());
  ZuCheck(!stat.isdir());
  ZuCheck(stat.size() == 7);
  ZuCheck(!!stat.mtime());

  ZuCHECK(ZiFile::rename(fooPath, renamedPath) == Zi::OK, "rename failed");
  ZuCheck(stat.exists());
  ZuCheck(stat.size() == 7);
  ZuCheck(!ZiStat{fooPath}.exists());
  ZuCheck(ZiStat{renamedPath}.exists());

  ZiStat copyStat{copyPath};
  ZuCHECK(ZiFile::copy(renamedPath, copyPath) == Zi::OK, "copy failed");
  ZuCheck(copyStat.exists());
  auto canonical = ZiFile::canonical(
    ZiFile::append(ZiFile::dirname(copyPath), path("./copy")));
  ZuCheck(!!canonical);
  ZuCheck(ZiFile::absolute(canonical));
  ZuCheck(ZiFile::leafname(canonical) == path("copy"));

  ZiFile f;
  ZuCHECK(f.open(copyPath, ZiFile::ReadOnly, 0777) == Zi::OK, "open copy failed: ", f.error());
  char buf[16] = {0};
  int n = f.read(buf, sizeof(buf));
  ZuCHECK(n == 7, "copy read length mismatch");
  ZtString<> got;
  got << ZuCSpan(buf, 7);
  ZuCheck(got == "content");
  f.close();

  Zi::Path joined = ZiFile::append(testDir, "joined.txt");
  ZuCheck(ZiFile::leafname(joined) == "joined.txt");
  ZuCheck(ZiFile::dirname(joined) == testDir);
  ZuCheck(ZiFile::absolute(joined));

  Zi::Path absPath = ZiFile::append(cwd, "ZiFileTest.abs");
  ZuCheck(ZiFile::absolute(absPath));

  ZuCHECK(ZiFile::rmdir(testDir) == Zi::OK, "rmdir failed");
  ZiStat missing{testDir};
  ZuCheck(!missing.isdir());
  ZuCheck(!!missing.error());
}

static void testNegativeOpen()
{
  ZuTestScope(testNegativeOpen);

  ZiFile f;
  ZuCheck(f.open(ZiFile::append(testRoot, "does-not-exist"),
    ZiFile::ReadOnly, 0777) == Zi::IOError);
}

static void testTxStream()
{
  ZuTestScope(testTxStream);

  cleanupFiles();
  ZiFile file;
  ZuCHECK(file.open(fooPath, ZiFile::Write | ZiFile::GC) == Zi::OK,
    "open failed: ", file.error());

  using Stream = ZiFileTxStream<ZiFileTxBufSize<8>>;
  ZuAssert(Stream::maxSize == 8);
  ZuAssert(
    ZiFileTxStream<ZiFileTxBufSize<(16<<10)>>::maxSize == (16<<10));
  {
    Stream stream{file};
    stream << ZuCSpan{"12345678"};
    ZuCheck(file.size() == 0);

    stream << 'A';
    ZuCheck(file.size() == 8);

    stream << ZuCSpan{"0123456789"};
    ZuCheck(file.size() == 19);

    stream << 'x' << '7';
  }
  ZuCheck(file.size() == 21);
  file.close();
  ZuCHECK(file.open(fooPath, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    "reopen failed: ", file.error());

  char buf[24] = {};
  auto n = file.read(buf, sizeof(buf));
  ZuCheck(n == 21);
  ZuCSpan output{buf, unsigned(n)};
  ZuCheck(output == "12345678A0123456789x7");
}

struct FileBigPrint;
struct FileBigPrintFn : ZuPrintBuffer {
  static unsigned length(const FileBigPrint &) { return 32; }
  static unsigned print(char *, unsigned, const FileBigPrint &) { ZmAssert(false); return 0; }
};
struct FileBigPrint { friend FileBigPrintFn ZuPrintType(FileBigPrint *); };

static void testTxFailures()
{
  ZuTestScopeRT(testTxFailures);
  cleanupFiles();
  ZiFile file;
  ZuCheckRT(file.open(fooPath, ZiFile::Write | ZiFile::GC) == Zi::OK);
  using Stream = ZiFileTxStream<ZiFileTxBufSize<8>>;
  {
    Stream stream{file};
    stream << "prefix" << FileBigPrint{} << "ignored";
    ZuCheckRT(stream.failed() && !file.error());
    ZuCheckRT(!stream.flush());
    ZuCheckRT(file.size() == 6);
    ZuCheckRT(!stream.flush());
    ZuCheckRT(file.size() == 6);
  }
  file.close();

  Stream failed{file};
  failed << "lost";
  ZuCheckRT(!failed.flush() && failed.failed() && file.error());
  ZuCheckRT(file.open(barPath, ZiFile::Write | ZiFile::GC) == Zi::OK);
  failed << "ignored";
  ZuCheckRT(!failed.flush() && file.size() == 0);
  file.close();

  Stream rollover{file};
  rollover << "12345678" << 'x';
  ZuCheckRT(rollover.failed() && !rollover.flush());
  Stream direct{file};
  direct << "prefix" << "0123456789";
  ZuCheckRT(direct.failed() && !direct.flush());

#ifndef _WIN32
  ZiFile full{"/dev/full", ZiFile::Write | ZiFile::GC};
  if (full) {
    Stream output{full};
    output << "0123456789";
    ZuCheckRT(output.failed() && !output.flush());
  }
#endif
}

static void testOpenAtNoFollowAndStat()
{
  ZuTestScope(testOpenAtNoFollowAndStat);

  cleanupFiles();
  ZuCHECK(ZiFile::mkdir(testDir) == Zi::OK, "mkdir(dir) failed");

  {
    ZiFile f;
    ZuCHECK(f.open(childPath, ZiFile::Write, 0666) == Zi::OK,
      "open child failed: ", f.error());
    ZuCHECK(f.write("child", 5) == Zi::OK, "write child failed: ", f.error());
  }

  ZiFile dir;
  ZuCHECK(dir.open(testDir,
      ZiFile::ReadOnly | ZiFile::Directory | ZiFile::GC) == Zi::OK,
    "open directory failed: ", dir.error());

  auto dirStat = dir.fstat();
  ZuCHECK(!!dirStat, "directory fstat failed: ", dirStat.error());
  ZuCheck(dirStat.isdir());

  ZiFile file;
  ZuCHECK(file.openAt(dir, path("child.txt"),
      ZiFile::ReadOnly | ZiFile::NoFollow | ZiFile::GC) == Zi::OK,
    "openAt child failed: ", file.error());

  auto fileStat = file.fstat();
  ZuCHECK(!!fileStat, "file fstat failed: ", fileStat.error());
  ZuCheck(!fileStat.isdir());
  ZuCheck(fileStat.size() == 5);
  ZuCheck(!!fileStat.mtime());

  char buf[8] = {0};
  int n = file.read(buf, 5);
  ZuCHECK(n == 5, "file read length mismatch: ", n);
  ZuCheck(ZuCSpan(buf, 5) == "child");

  ZiFile dup;
  ZuCHECK(dup.dup(file, ZiFile::GC) == Zi::OK, "dup failed: ", dup.error());
  file.close();
  n = dup.pread(0, buf, 5);
  ZuCHECK(n == 5, "dup read length mismatch: ", n);
  ZuCheck(ZuCSpan(buf, 5) == "child");

  ZiFile bad;
  ZuCheck(bad.openAt(dir, path("nested/name"), ZiFile::ReadOnly) == Zi::IOError);
  ZuCheck(bad.openAt(dir, childPath, ZiFile::ReadOnly) == Zi::IOError);

  if (makeSymlink(childPath, linkPath)) {
    ZiFile link;
    ZuCheck(link.openAt(dir, path("link.txt"),
	ZiFile::ReadOnly | ZiFile::NoFollow | ZiFile::GC) == Zi::IOError);
    ZiFile::remove(linkPath);
  }
}

static void testModeAndTmpDir()
{
  ZuTestScope(testModeAndTmpDir);

  cleanupFiles();
  ZiFile file;
  ZuCHECK(file.open(fooPath,
      ZiFile::WriteOnly | ZiFile::Create | ZiFile::Exclusive |
      ZiFile::NoFollow | ZiFile::Unpublished | ZiFile::GC, 0) == Zi::OK,
    "exclusive mode-0 open failed: ", file.error());
  ZuCHECK(file.write("123", 3) == Zi::OK, "write failed: ", file.error());

  ZiFile unpublished;
  ZuCheck(unpublished.open(fooPath,
	ZiFile::ReadOnly | ZiFile::NoFollow | ZiFile::GC) == Zi::IOError);

#ifndef _WIN32
  struct stat stat;
  ZuCheck(!::stat(fooPath, &stat) && (stat.st_mode & 0777) == 0);
#endif

  ZuCHECK(file.mode(0644) == Zi::OK, "mode(0644) failed: ", file.error());
  ZiFile read;
  ZuCHECK(read.open(fooPath, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    "published read open failed: ", read.error());
  ZuCArray<3> buf;
  ZuCheck(read.read(buf.data(), buf.size()) == int(buf.size()));
  ZuCheck((ZuCSpan{buf.data(), buf.size()} == "123"));

#ifndef _WIN32
  ZuCheck(!::stat(fooPath, &stat) && (stat.st_mode & 0777) == 0644);
#endif
  auto tmp = ZiFile::tmpDir();
  ZuCheck(ZiFile::absolute(tmp));
  ZuCheck(ZiStat{tmp}.isdir());
}

static void testFormattedStream()
{
  ZuTestScope(testFormattedStream);
  cleanupFiles();
  bool written = false;
  try {
    ZiFile file{fooPath, ZiFile::Write | ZiFile::GC};
    ZiFileTxStream<> stream{file};
    stream << "value=" << ZuBoxed(uint64_t{105}) << "\n";
    written = stream.flush();
  } catch (const ZeError &error) {
    log_("formatted write: ", error);
  }
  ZuCheck(written);
  ZiFile file{fooPath, ZiFile::ReadOnly | ZiFile::GC};
  ZuCArray<10> data;
  ZuCheck(file.read(data.data(), data.size()) == int(data.size()));
  ZuCheck((ZuCSpan{data.data(), data.size()} == "value=105\n"));
}


int main(int argc, char **argv)
{
  ZiTest::init("ZiFileTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZiFileTest-files") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  ZmTrap::trap();

  initPaths(fixture.path());
  parse(argc, argv);
  ZuTestCall(testWriteReadAndBlockSize);
  ZuTestCall(testSparseReadDefaultsToZero);
  ZuTestCall(testVectoredIO);
  ZuTestCall(testSeekSizeTruncateSync);
  ZuTestCall(testMMapSpans);
  ZuTestCall(testMetadataAndPathHelpers);
  ZuTestCall(testNegativeOpen);
  ZuTestCall(testTxStream);
  ZuTestCall(testTxFailures);
  ZuTestCall(testOpenAtNoFollowAndStat);
  ZuTestCall(testModeAndTmpDir);
  ZuTestCall(testFormattedStream);
  ZuCheck(fixture.close() == Zi::OK);
  return 0;
}

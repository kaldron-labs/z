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

#include "ZiTestResidue.hh"

using namespace ZuTestUtil;

static Zi::Path g_root;
static Zi::Path g_foo;
static Zi::Path g_bar;
static Zi::Path g_baz;
static Zi::Path g_copy;
static Zi::Path g_renamed;
static Zi::Path g_dir;
static Zi::Path g_child;
static Zi::Path g_link;

static void initPaths()
{
  g_root = ZiTestResidue::dir("files");

  g_foo = ZiFile::append(g_root, "foo");
  g_bar = ZiFile::append(g_root, "bar");
  g_baz = ZiFile::append(g_root, "baz");
  g_copy = ZiFile::append(g_root, "copy");
  g_renamed = ZiFile::append(g_root, "renamed");
  g_dir = ZiFile::append(g_root, "dir");
  g_child = ZiFile::append(g_dir, "child.txt");
  g_link = ZiFile::append(g_dir, "link.txt");

}

static void cleanupFiles()
{
  ZiFile::remove(g_link);
  ZiFile::remove(g_child);
  ZiFile::remove(g_foo);
  ZiFile::remove(g_bar);
  ZiFile::remove(g_baz);
  ZiFile::remove(g_copy);
  ZiFile::remove(g_renamed);
  ZiFile::rmdir(g_dir);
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
    ZuCHECK(f.open(g_foo, ZiFile::Write, 0666) == Zi::OK,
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
    ZuCHECK(f.open(g_foo, ZiFile::ReadOnly, 0777) == Zi::OK,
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

  ZiFile::remove(g_bar);

  ZiFile f;
  ZuCHECK(f.open(g_bar, ZiFile::Create | ZiFile::Truncate, 0666) == Zi::OK,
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

  ZiFile::remove(g_baz);

  ZiFile f;
  ZuCHECK(f.open(g_baz, ZiFile::Create | ZiFile::Truncate, 0666) == Zi::OK,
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

  ZiFile::remove(g_foo);

  ZiFile f;
  ZuCHECK(f.open(g_foo, ZiFile::Write, 0666) == Zi::OK,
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
  ZuCHECK(r.open(g_foo, ZiFile::ReadOnly, 0777) == Zi::OK,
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
      g_foo, ZiFile::Create | ZiFile::Truncate | ZiFile::GC,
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

  ZuCHECK(ZiFile::mkdir(g_dir) == Zi::OK, "mkdir failed");
  ZiStat dirStat{g_dir};
  ZuCheck(dirStat.exists());
  ZuCheck(dirStat.isdir());

  {
    ZiFile f;
    ZuCHECK(f.open(g_foo, ZiFile::Write, 0666) == Zi::OK, "open failed: ", f.error());
    ZuCHECK(f.write("content", 7) == Zi::OK, "write failed: ", f.error());
    f.close();
  }

  ZiStat stat{g_foo};
  ZuCheck(stat.exists());
  ZuCheck(!stat.isdir());
  ZuCheck(stat.size() == 7);
  ZuCheck(!!stat.mtime());

  ZuCHECK(ZiFile::rename(g_foo, g_renamed) == Zi::OK, "rename failed");
  ZuCheck(stat.exists());
  ZuCheck(stat.size() == 7);
  ZuCheck(!ZiStat{g_foo}.exists());
  ZuCheck(ZiStat{g_renamed}.exists());

  ZiStat copyStat{g_copy};
  ZuCHECK(ZiFile::copy(g_renamed, g_copy) == Zi::OK, "copy failed");
  ZuCheck(copyStat.exists());
  auto canonical = ZiFile::canonical(
    ZiFile::append(ZiFile::dirname(g_copy), path("./copy")));
  ZuCheck(!!canonical);
  ZuCheck(ZiFile::absolute(canonical));
  ZuCheck(ZiFile::leafname(canonical) == path("copy"));

  ZiFile f;
  ZuCHECK(f.open(g_copy, ZiFile::ReadOnly, 0777) == Zi::OK, "open copy failed: ", f.error());
  char buf[16] = {0};
  int n = f.read(buf, sizeof(buf));
  ZuCHECK(n == 7, "copy read length mismatch");
  ZtString<> got;
  got << ZuCSpan(buf, 7);
  ZuCheck(got == "content");
  f.close();

  Zi::Path joined = ZiFile::append(g_dir, "joined.txt");
  ZuCheck(ZiFile::leafname(joined) == "joined.txt");
  ZuCheck(ZiFile::dirname(joined) == g_dir);
  ZuCheck(ZiFile::absolute(joined));

  Zi::Path absPath = ZiFile::append(cwd, "ZiFileTest.abs");
  ZuCheck(ZiFile::absolute(absPath));

  ZuCHECK(ZiFile::rmdir(g_dir) == Zi::OK, "rmdir failed");
  ZiStat missing{g_dir};
  ZuCheck(!missing.isdir());
  ZuCheck(!!missing.error());
}

static void testNegativeOpen()
{
  ZuTestScope(testNegativeOpen);

  ZiFile f;
  ZuCheck(f.open(ZiFile::append(g_root, "does-not-exist"),
    ZiFile::ReadOnly, 0777) == Zi::IOError);
}

static void testTxStream()
{
  ZuTestScope(testTxStream);

  cleanupFiles();
  ZiFile file;
  ZuCHECK(file.open(g_foo, ZiFile::Write | ZiFile::GC) == Zi::OK,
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
  ZuCHECK(file.open(g_foo, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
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
  ZuCheckRT(file.open(g_foo, ZiFile::Write | ZiFile::GC) == Zi::OK);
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
  ZuCheckRT(file.open(g_bar, ZiFile::Write | ZiFile::GC) == Zi::OK);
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
  ZuCHECK(ZiFile::mkdir(g_dir) == Zi::OK, "mkdir(dir) failed");

  {
    ZiFile f;
    ZuCHECK(f.open(g_child, ZiFile::Write, 0666) == Zi::OK,
      "open child failed: ", f.error());
    ZuCHECK(f.write("child", 5) == Zi::OK, "write child failed: ", f.error());
  }

  ZiFile dir;
  ZuCHECK(dir.open(g_dir,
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
  ZuCheck(bad.openAt(dir, g_child, ZiFile::ReadOnly) == Zi::IOError);

  if (makeSymlink(g_child, g_link)) {
    ZiFile link;
    ZuCheck(link.openAt(dir, path("link.txt"),
	ZiFile::ReadOnly | ZiFile::NoFollow | ZiFile::GC) == Zi::IOError);
    ZiFile::remove(g_link);
  }
}

static void testModeAndTmpDir()
{
  ZuTestScope(testModeAndTmpDir);

  cleanupFiles();
  ZiFile file;
  ZuCHECK(file.open(g_foo,
      ZiFile::WriteOnly | ZiFile::Create | ZiFile::Exclusive |
      ZiFile::NoFollow | ZiFile::Unpublished | ZiFile::GC, 0) == Zi::OK,
    "exclusive mode-0 open failed: ", file.error());
  ZuCHECK(file.write("123", 3) == Zi::OK, "write failed: ", file.error());

  ZiFile unpublished;
  ZuCheck(unpublished.open(g_foo,
	ZiFile::ReadOnly | ZiFile::NoFollow | ZiFile::GC) == Zi::IOError);

#ifndef _WIN32
  struct stat stat;
  ZuCheck(!::stat(g_foo, &stat) && (stat.st_mode & 0777) == 0);
#endif

  ZuCHECK(file.mode(0644) == Zi::OK, "mode(0644) failed: ", file.error());
  ZiFile read;
  ZuCHECK(read.open(g_foo, ZiFile::ReadOnly | ZiFile::GC) == Zi::OK,
    "published read open failed: ", read.error());
  ZuCArray<3> buf;
  ZuCheck(read.read(buf.data(), buf.size()) == int(buf.size()));
  ZuCheck((ZuCSpan{buf.data(), buf.size()} == "123"));

#ifndef _WIN32
  ZuCheck(!::stat(g_foo, &stat) && (stat.st_mode & 0777) == 0644);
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
    ZiFile file{g_foo, ZiFile::Write | ZiFile::GC};
    ZiFileTxStream<> stream{file};
    stream << "value=" << ZuBoxed(uint64_t{105}) << "\n";
    written = stream.flush();
  } catch (const ZeError &error) {
    log_("formatted write: ", error);
  }
  ZuCheck(written);
  ZiFile file{g_foo, ZiFile::ReadOnly | ZiFile::GC};
  ZuCArray<10> data;
  ZuCheck(file.read(data.data(), data.size()) == int(data.size()));
  ZuCheck((ZuCSpan{data.data(), data.size()} == "value=105\n"));
}


int main(int argc, char **argv)
{
  ZiTestResidue::init("ZiFileTest");
  ZmTrap::sigintFn(&ZiTestResidue::cleanup);
  ZmTrap::trap();

  initPaths();
  parse(argc, argv);
  ZuTestMain();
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
  return 0;
}

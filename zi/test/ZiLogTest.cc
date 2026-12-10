//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <string.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmScratch.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZiLog.hh>
#include <zof/ZiCSV.hh>
#include <zof/ZiFile.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

struct LogCsvRow {
  ZuCArray<64>	component;
  ZuCArray<512>	msg;
};
ZfStruct(, LogCsvRow,
  (component, (Ctor<6>),	String),
  (msg,       (Ctor<7>),	String));


static Zi::Path testRoot;
static Zi::Path logPath;
static Zi::Path logPath1;
static Zi::Path logPath2;
static Zi::Path csvPath;
static Zi::Path csvPath1;

static bool contains(const ZtString<> &s, const char *needle)
{
  ZuCSpan span{s};
  return ::memmem(span.data(), span.length(), needle, ::strlen(needle));
}

static void initPaths(const Zi::Path &fixture)
{
  testRoot = fixture;
  logPath = ZiFile::append(testRoot, "ZiLogTest.log");
  csvPath = ZiFile::append(testRoot, "ZiLogTest.csv");

  logPath1 = {};
  logPath1 << logPath << ".1";
  logPath2 = {};
  logPath2 << logPath << ".2";

  csvPath1 = {};
  csvPath1 << csvPath << ".1";

}

static void resetArtifacts()
{
  ZiFile::remove(logPath);
  ZiFile::remove(logPath1);
  ZiFile::remove(logPath2);
  ZiFile::remove(csvPath);
  ZiFile::remove(csvPath1);
}

static void configure(ZmRef<ZiSink> sink)
{
  ZiLog::stop();
  ZiLog::init("ZiLogTest");
  ZiLog::level(0);
  ZiLog::sink(ZuMv(sink));
}

static ZtString<> readFile(const Zi::Path &path)
{
  ZiFile f;
  if (f.open(path, ZiFile::ReadOnly | ZiFile::GC) != Zi::OK) {
    log_("open(", path, ") failed: ", f.error());
    ZiLog::stop();
    Zm::exit(1);
  }

  unsigned n = f.size();
  auto buf = ZmScratch(char, n + 1);
  int r = f.read(buf.data(), n);
  if (r < 0) {
    log_("read(", path, ") failed: ", f.error());
    ZiLog::stop();
    Zm::exit(1);
  }

  buf.length(r);
  ZtString<> out;
  out << buf;
  return out;
}

static void testFileSinkWritesAndAges()
{
  ZuTestScope(testFileSinkWritesAndAges);

  resetArtifacts();

  configure(ZiLog::fileSink(ZiSinkOptions{}.path(logPath).age(2)));
  ZiLog::start();
  ZiLOG(Info, "ZiLogFile", "file sink line one");
  ZiLOG(Error, "ZiLogFile", "file sink line two");
  ZiLog::stop();

  auto text = readFile(logPath);
  ZuCheck(contains(text, "ZiLogFile"));
  ZuCheck(contains(text, "file sink line one"));
  ZuCheck(contains(text, "file sink line two"));

  ZiLog::age();
  ZuCheck(ZiStat{logPath1}.exists());
}

static void testCsvSinkWritesAndParses()
{
  ZuTestScope(testCsvSinkWritesAndParses);

  resetArtifacts();

  configure(ZiLog::csvSink(ZiSinkOptions{}.path(csvPath).age(2)));
  ZiLog::start();
  ZiLOG(Info, "ZiLogCsv", "csv,message");
  ZiLOG(Warning, "ZiLogCsv", "second message");
  ZiLog::stop();

  auto text = readFile(csvPath);
  ZuCheck(contains(text, "component"));
  ZuCheck(contains(text, "msg"));
  ZuCheck(contains(text, "csv,message"));

  auto reader = ZiCSV::reader<LogCsvRow>();
  unsigned rows = 0;
  bool sawQuoted = false;
  auto r = reader.readFile(csvPath, [&rows, &sawQuoted](const auto &scan) {
    auto row = scan.ctor();
    ++rows;
    if (row.component == "ZiLogCsv" && row.msg == "csv,message")
      sawQuoted = true;
  });
  ZuCheck(!r.template is<ZeException>());
  ZuCheck(rows == 2);
  ZuCheck(sawQuoted);

  ZiLog::age();
  ZuCheck(ZiStat{csvPath1}.exists());
}

// Stopping the logger drains pending callbacks before clearing the test sink.
// @z{push; disable: escaping_callback_borrow}
static void testLambdaSinkReceivesEvents()
{
  ZuTestScope(testLambdaSinkReceivesEvents);

  resetArtifacts();

  unsigned calls = 0;
  int8_t severity = -1;
  ZeString component;
  ZtString<> msg;

  configure(ZiLog::lambdaSink([&calls, &severity, &component, &msg](
      ZeLogBuf &buf, const ZeEventInfo &info) {
    ++calls;
    severity = info.severity;
    component = info.component;
    msg = {};
    msg << ZuCSpan{buf};
  }));

  ZiLog::start();
  ZiLOG(Warning, "ZiLogLambda", "lambda sink message");
  ZiLog::stop();
  ZiLog::sink(ZmRef<ZiSink>{});

  ZuCheck(calls == 1);
  ZuCheck(severity == Ze::Warning);
  ZuCheck(component == "ZiLogLambda");
  ZuCheck(contains(msg, "lambda sink message"));
}
// @z{pop}


// Stopping the logger drains pending callbacks before clearing the test sink.
// @z{push; disable: escaping_callback_borrow}
static void testOverflowStop()
{
  ZuTestScope(testOverflowStop);
  ZmSemaphore entered, release;
  unsigned calls = 0;
  configure(ZiLog::lambdaSink([&calls, &entered, &release](
      ZeLogBuf &, const ZeEventInfo &) {
    if (++calls == 1) {
      // Model a blocking sink on the dedicated logger, not a scheduler shard.
      entered.post();
      release.wait();
    }
  }));
  enum { RingBytes = 4096, Count = RingBytes/sizeof(uintptr_t) + 1 };
  ZiLog::ringBufSize(RingBytes);
  ZiLog::start();
  ZiLOG(Info, "ZiLogOverflow", "enter sink");
  entered.wait();
  // Even the invocation pointers exceed the ring while its reader is held.
  for (unsigned i = 0; i < Count; ++i)
    ZiLOG(Info, "ZiLogOverflow", "queued event");
  release.post();
  ZiLog::stop();
  ZiLog::sink(ZmRef<ZiSink>{});
  ZuCheck(calls == Count + 1);
  ZiLog::ringBufSize(1U<<20);
}
// @z{pop}

int main(int argc, char **argv)
{
  ZiTest::init("ZiLogTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZiLogTest-log") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  ZmTrap::trap();

  initPaths(fixture.path());
  parse(argc, argv);
  ZuTestCall(testFileSinkWritesAndAges);
  ZuTestCall(testCsvSinkWritesAndParses);
  ZuTestCall(testLambdaSinkReceivesEvents);
  ZuTestCall(testOverflowStop);
  ZiLog::stop();
  ZuCheck(fixture.close() == Zi::OK);
  return 0;
}

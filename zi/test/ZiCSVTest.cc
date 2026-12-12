//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmScratch.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZiCSV.hh>
#include <zof/ZiFile.hh>

#include <zof/ZiLog.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

ZuStructFacet(ShortCSV);
ZfCSVConfig(ShortCSV, ZfCSV_MaxRowLen<16>);

struct CSVRow {
  ZuCArray<64>	text;
  int32_t	id = 0;
};

ZfStruct(, CSVRow,
  (text, (Ctor<0>),	String),
  (id,   (Ctor<1>),	Int32));
ZuStructReflect(CSVRow, ZuFacet::ShortCSV, ZuFacet::Core);

namespace ZiCSVTest_ {
Zi::Path csvPath;
Zi::Path filteredPath;
Zi::Path overflowPath;
Zi::Path appendPath;

bool contains(const ZtString<> &s, const char *needle)
{
  ZuCSpan span{s};
  return ::memmem(span.data(), span.length(), needle, ::strlen(needle));
}

void initPaths(const Zi::Path &fixture)
{
  auto root = fixture;
  csvPath = ZiFile::append(root, "rows.csv");
  filteredPath = ZiFile::append(root, "filtered.csv");
  overflowPath = ZiFile::append(root, "overflow.csv");
  appendPath = ZiFile::append(root, "append.csv");

}

ZtString<> readFile(const Zi::Path &path)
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

void testRoundTrip()
{
  ZuTestScope(testRoundTrip);

  unsigned i = 0;
  auto w = ZiCSV::writeFile<CSVRow>(csvPath, ZiCSV::Replace, [&i](auto emit) {
    CSVRow row;
    switch (i++) {
      case 0:
	row.text = "alpha";
	row.id = 1;
	emit(row);
	return true;
      case 1:
	row.text = "beta";
	row.id = 2;
	emit(row);
	return true;
      default:
	return false;
    }
  });
  ZuCheck(!w.template is<ZeException>());

  auto reader = ZiCSV::reader<CSVRow>();
  unsigned count = 0;
  auto r = reader.readFile(csvPath, [&count](const auto &scan) {
    CSVRow row = scan.ctor();
    if (!count) {
      ZuCheck(row.text == "alpha");
      ZuCheck(row.id == 1);
    } else if (count == 1) {
      ZuCheck(row.text == "beta");
      ZuCheck(row.id == 2);
    }
    ++count;
  });
  ZuCheck(!r.template is<ZeException>());
  ZuCheck(count == 2);
}

void testFinalRow()
{
  ZuTestScope(testFinalRow);

  auto write = [](ZuCSpan data) {
    ZiFile file;
    return file.open(csvPath, ZiFile::Write | ZiFile::GC) == Zi::OK &&
      file.write(data.data(), data.length()) == Zi::OK;
  };
  unsigned rows = 0;
  CSVRow last;
  auto read = [&rows, &last](const auto &scan) {
    last = scan.ctor();
    ++rows;
  };
  ZuCheck(write("text,id\nalpha,1\nbeta,2"));
  auto result = ZiCSV::reader<CSVRow>().readFile(csvPath, read);
  ZuCheck(!result.is<ZeException>());
  ZuCheck(rows == 2);
  ZuCheck(last.text == "beta" && last.id == 2);

  rows = 0;
  ZuCheck(write("text,id\n\"unfinished,1"));
  auto malformed = ZiCSV::reader<CSVRow>().readFile(csvPath, read);
  ZuCheck(malformed.is<ZeException>());
  ZuCheck(!rows);
}

void testFilteredColumns()
{
  ZuTestScope(testFilteredColumns);

  unsigned i = 0;
  auto w = ZiCSV::writeFile<CSVRow>({
      ZfFieldIndex(CSVRow, text)
    }, filteredPath, ZiCSV::Replace, [&i](auto emit) {
      CSVRow row;
      switch (i++) {
	case 0:
	  row.text = "alpha";
	  row.id = 1;
	  emit(row);
	  return true;
	case 1:
	  row.text = "beta";
	  row.id = 2;
	  emit(row);
	  return true;
	default:
	  return false;
      }
    });
  ZuCheck(!w.template is<ZeException>());

  auto text = readFile(filteredPath);
  ZuCheck(contains(text, "alpha"));
  ZuCheck(contains(text, "beta"));
  ZuCheck(!contains(text, ",1"));
  ZuCheck(!contains(text, ",2"));
}

void testOverflowMissingFile()
{
  ZuTestScope(testOverflowMissingFile);

  unsigned i = 0;
  auto w = ZiCSV::writeFile<CSVRow, ZuFacet::ShortCSV>(
      overflowPath, ZiCSV::Replace, [&i](auto emit) {
    if (i++) return false;
    CSVRow row;
    row.text = "this is a row that is intentionally too long";
    row.id = 7;
    emit(row);
    return true;
  });
  ZuCheck(w.template is<ZeException>());

  {
    auto writer = ZiCSV::writeFile<CSVRow>(overflowPath, ZiCSV::Replace);
    CSVRow row;
    row.text = "this row exceeds the configured read capacity";
    row.id = 7;
    ZuCheck(writer(row));
  }
  auto bounded = ZiCSV::reader<CSVRow, ZuFacet::ShortCSV>();
  unsigned rows = 0;
  auto overflow = bounded.readFile(overflowPath,
    [&rows](const auto &) { ++rows; });
  ZuCheck(overflow.template is<ZeException>());
  ZuCheck(!rows);

  auto reader = ZiCSV::reader<CSVRow>();
  auto r = reader.readFile(ZiFile::append(ZiFile::dirname(csvPath), "missing.csv"),
      [](const auto &) {
      });
  ZuCheck(r.template is<ZeException>());
}

void testAppend()
{
  ZuTestScope(testAppend);

  {
    auto w = ZiCSV::writeFile<CSVRow>(appendPath, ZiCSV::Replace);
    CSVRow row;
    row.text = "alpha";
    row.id = 1;
    ZuCheck(w(row));
  }
  {
    auto w = ZiCSV::writeFile<CSVRow>({
	ZfFieldIndex(CSVRow, id),
	ZfFieldIndex(CSVRow, text)
      }, appendPath, ZiCSV::Append);
    CSVRow row;
    row.text = "beta";
    row.id = 2;
    ZuCheck(w(row));
  }

  auto text = readFile(appendPath);
  ZuCheck(contains(text, "text,id\n"));
  ZuCheck(contains(text, "\"alpha\",1\n"));
  ZuCheck(contains(text, "\"beta\",2\n"));

  {
    auto w = ZiCSV::writeFile<CSVRow>({
	ZfFieldIndex(CSVRow, text)
      }, appendPath, ZiCSV::Append);
    ZuCheck(!w);
    ZuCheck(w.error);
  }
}

} // ZiCSVTest_

using namespace ZiCSVTest_;

int main(int argc, char **argv)
{
  ZiTest::init("ZiCSVTest");
  ZuTestMain();
  ZiTestDir fixture;
  bool ready = fixture.init("ZiCSVTest-csv") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return 1;
  ZmTrap::trap();

  initPaths(fixture.path());
  parse(argc, argv);
  ZuTestCall(testRoundTrip);
  ZuTestCall(testFilteredColumns);
  ZuTestCall(testOverflowMissingFile);
  ZuTestCall(testAppend);
  ZuTestCall(testFinalRow);
  ZuCheck(fixture.close() == Zi::OK);
  return 0;
}

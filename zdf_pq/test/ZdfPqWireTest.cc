//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"
#include "ZdfPqTestData.hh"

using namespace ZuTestUtil;
using namespace ZdfPqTest;

static bool matches(const ZdfPq::Row &row, unsigned group, unsigned index)
{
  if (row.group != group || row.index != index || row.cells.length() != Fields) return false;
  const auto &cells = row.cells;
  if (!cells[Symbol].is<ZuCSpan>() || cells[Symbol].p<ZuCSpan>() != symbol(group) ||
      !cells[Time].is<int128_t>() || cells[Time].p<int128_t>() != timestamp(group, index))
    return false;
  if (!valid(Signal, index))
    return !(cells[Price].type() || cells[Fraction].type() ||
      cells[Count].type() || cells[Signal].type());
  return
    cells[Price].is<int128_t>() && cells[Price].p<int128_t>() == Prices[index] &&
    cells[Fraction].is<int128_t>() && cells[Fraction].p<int128_t>() == Fractions[index] &&
    cells[Count].is<int128_t>() && cells[Count].p<int128_t>() == Counts[index] &&
    cells[Signal].is<double>() &&
      ZuPun<double, uint64_t>(cells[Signal].p<double>()).out == SignalBits[index];
}

static void decode(const Zi::Path &path, int fixture)
{
  using namespace ZdfPq;
  ZuTestScopeRT(decode);

  bool written = writeFixture(path, fixture);
  ZuCheckRT(written);
  if (!written) return;
  Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}};
  auto error = reader.open(path);
  ZuCheckRT(!error, log_(error));
  if (!!error) return;

  const auto fields = reader.fields();
  ZuCheckRT(fields.length() == Fields);
  if (fields.length() != Fields) return;
  for (unsigned i = 0; i < Fields; ++i) {
    ZuCheckRT(fields[i].name == Meta[i].name && fields[i].physical == Meta[i].physical);
    ZuCheckRT(fields[i].optional == (i != Time));
  }
  ZuCheckRT(fields[Symbol].logical == Logical::String);
  ZuCheckRT(fields[Price].logical == Logical::Decimal && fields[Price].width == 16 &&
    fields[Price].precision == 38 && fields[Price].scale == 12);
  ZuCheckRT(fields[Fraction].logical == Logical::Decimal && fields[Fraction].scale == 20);

  Row row;
  for (unsigned group = 0; group < Groups; ++group) {
    for (unsigned index = 0; index < Rows; ++index) {
      auto result = reader.next(row);
      if (result.is<ZeException>()) {
	ZuCheckRT(false, log_(result.p<ZeException>()));
	return;
      }
      ZuCheckRT(result.p<bool>() && matches(row, group, index), log_("row ", group, ':', index));
    }
  }
  auto end = reader.next(row);
  ZuCheckRT(end.is<bool>() && !end.p<bool>());
}

static void dictionaryBudget(const Zi::Path &path)
{
  ZuTestScopeRT(dictionaryBudget);
  bool written = writeFixture(path, Good);
  ZuCheckRT(written);
  if (!written) return;

  // The first column retains one length-prefixed string, its span and the
  // data page containing definition levels and dictionary indices.
  auto bytes = unsigned(sizeof(uint32_t) + symbol(0).length() + sizeof(ZuCSpan) +
    values(Symbol, 0, 0, Rows, Good).length());
  auto check = [&path](unsigned budget, ZuCSpan field) {
    ZdfPq::Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}, budget};
    auto error = reader.open(path);
    ZuCheckRT(!error, log_(error));
    if (!!error) return;
    ZdfPq::Row row;
    auto result = reader.next(row);
    ZuCheckRT(result.is<ZeException>() && row.field == field,
      log_("budget ", budget, " exhausted at ", row.field));
  };
  check(bytes - 1, "symbol");
  check(bytes, "timestamp"); // An exact fit reaches the next column.
}

static void rejectFooter(const Zi::Path &path, int fault)
{
  ZuTestScopeRT(rejectFooter);
  bool written = writeFixture(path, fault);
  ZuCheckRT(written);
  if (!written) return;
  ZdfPq::Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}};
  auto error = reader.open(path);
  ZuCheckRT(!!error, log_("footer fault ", fault));
}

static void rejectPage(const Zi::Path &path, int fault, ZuCSpan field)
{
  ZuTestScopeRT(rejectPage);
  bool written = writeFixture(path, fault);
  ZuCheckRT(written);
  if (!written) return;
  ZdfPq::Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}};
  auto error = reader.open(path);
  ZuCheckRT(!error, log_(error));
  if (!!error) return;
  ZdfPq::Row row;
  auto result = reader.next(row);
  ZuCheckRT(result.is<ZeException>(), log_("page fault ", fault));
  ZuCheckRT(row.field == field && row.group == 0 && row.index == 0,
    log_("expected page location for ", field, " got ",
      row.field, ' ', row.group, ':', row.index));
}

static void requireCodecDir(const Zi::Path &path)
{
  ZuTestScopeRT(requireCodecDir);
  bool written = writeFixture(path, Mixed);
  ZuCheckRT(written);
  if (!written) return;
  ZdfPq::Reader reader{Zi::Path{}};
  auto error = reader.open(path);
  ZuCheckRT(!error, log_(error));
  if (error) return;
  ZdfPq::Row row;
  auto result = reader.next(row);
  ZuCheckRT(result.is<ZeException>() && row.field == "symbol" && row.group == 0);
  if (result.is<ZeException>()) {
    auto message = ZeString{} << result.p<ZeException>();
    ZuCheckRT(ZuCSpan{message}.find("codec directory is not configured") >= 0);
  }
}

static void exercise()
{
  ZuTestScopeRT(exercise);
  ZuCheckRT(ZdfPq::validPageSize(64U<<20));
  ZuCheckRT(!ZdfPq::validPageSize((64U<<20) + 1));
  ZiTestDir dir;
  bool ready = dir.init("ZdfPqWire") == Zi::OK;
  ZuCheckRT(ready);
  if (!ready) return;
  auto path = ZiFile::append(dir.path(), "observations.parquet");
  ZuTestCallRT(decode, path, Good);
  ZuTestCallRT(decode, path, Mixed);
  ZuTestCallRT(requireCodecDir, path);
  ZuTestCallRT(dictionaryBudget, path);
  ZuTestCallRT(rejectFooter, path, Repeated);
  ZuTestCallRT(rejectFooter, path, BadCodec);
  ZuTestCallRT(rejectFooter, path, BadFooter);
  ZuTestCallRT(rejectPage, path, BadDictionary, "symbol");
  ZuTestCallRT(rejectPage, path, BadLevels, "signal");
  ZuTestCallRT(rejectPage, path, BadCompression, "signal");
  ZuTestCallRT(rejectPage, path, ShortSnappy, "symbol");
  ZuTestCallRT(rejectPage, path, WrongPrefix, "symbol");
  ZuTestCallRT(rejectPage, path, BadEncoding, "signal");
  ZuCheckRT(dir.close() == Zi::OK);
}

int main(int argc, char **argv)
{
  ZiTest::init("ZdfPqWireTest");
  parse(argc, argv);
  ZuTestMain();

  ZuTestCall(exercise);
  return 0;
}

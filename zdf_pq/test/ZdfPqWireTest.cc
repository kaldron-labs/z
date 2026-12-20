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

static bool matches(const ZdfPq::Batch &batch, unsigned row)
{
  using namespace ZdfPq;
  const auto &columns = batch.columns;
  unsigned index = batch.index + row;
  if (columns[Symbol].data<ZuCSpan>()[row] != symbol(batch.group) ||
      columns[Time].data<ZuDateTime>()[row].as_time().nanosecs() !=
	timestamp(batch.group, index)) return false;
  if (!valid(Signal, index)) {
    for (unsigned i = Price; i < Fields; ++i)
      if (columns[i].outcomes[row] != Outcome::Null) return false;
    return !*columns[Price].data<ZuDecimal>()[row] &&
      !*columns[Fraction].data<ZuDecimal>()[row] &&
      ZuNull(columns[Count].data<int64_t>()[row]) &&
      ZuNull(columns[Signal].data<double>()[row]);
  }
  return
    columns[Price].data<ZuDecimal>()[row].value ==
      (index == 1 ? ZuDecimal::null() : Prices[index] * pow10(6)) &&
    columns[Price].outcomes[row] == (index == 1 ? Outcome::Nulled : Outcome::Exact) &&
    columns[Fraction].data<ZuDecimal>()[row].value == Fractions[index]/100 &&
    columns[Fraction].outcomes[row] == (index == 1 ? Outcome::Rounded : Outcome::Exact) &&
    columns[Count].data<int64_t>()[row] == Counts[index] &&
    ZuPun<double, uint64_t>(columns[Signal].data<double>()[row]).out == SignalBits[index];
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

  ZuCheckRT(reader.rows() == Groups * Rows && reader.rows(Groups) == UINT64_MAX);
  ZuCheckRT(!reader.time(Price) && reader.time(Time));
  Batch row;
  for (unsigned group = 0; group < Groups; ++group) {
    ZuCheckRT(reader.rows(group) == Rows);
    for (unsigned index = 0; index < Rows; index += 2) {
      auto result = reader.next(row);
      if (result.is<ZeException>()) {
	ZuCheckRT(false, log_(result.p<ZeException>()));
	return;
      }
      ZuCheckRT(result.p<bool>() && row.group == group && row.index == index &&
	row.columns.length() == Fields && row.length == 2);
      for (unsigned i = 0; i < row.length; ++i)
	ZuCheckRT(matches(row, i), log_("row ", group, ':', index + i));
    }
  }
#ifdef Zdf_TEST
  auto counts = reader.counts();
  ZuCheckRT(counts.bindings == Fields && counts.pages == Groups * (Fields + 1));
  ZuCheckRT(counts.ranges == Groups * Fields * 2);
#endif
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
    ZdfPq::Batch row;
    auto result = reader.next(row);
    ZuCheckRT(result.is<ZeException>() && row.field == field,
      log_("budget ", budget, " exhausted at ", row.field));
  };
  check(bytes - 1, "symbol");
  check(bytes, "timestamp"); // An exact fit reaches the next column.
}

static void growthBudget(const Zi::Path &path)
{
  ZuTestScopeRT(growthBudget);
  bool written = writeFixture(path, Growing);
  ZuCheckRT(written);
  if (!written) return;
  unsigned bytes = sizeof(uint32_t) + symbol(0).length() + sizeof(ZuCSpan);
  for (unsigned i = 0; i < Signal; ++i) bytes += values(i, 0, 0, Rows, Growing).length();
  bytes += values(Signal, 0, 1, Rows - 1, Growing).length();
  for (auto limit : {bytes - 1, bytes}) {
    ZdfPq::Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}, limit};
    auto error = reader.open(path);
    ZuCheckRT(!error, log_(error));
    if (error) return;
    ZuCheckRT(reader.time(Time));
    ZdfPq::Batch batch;
    auto first = reader.next(batch);
    ZuCheckRT(!first.type() && first.p<bool>() && batch.length == 1);
    auto next = reader.next(batch);
    if (limit < bytes) {
      ZuCheckRT(next.type() && batch.field == "signal");
    } else {
      ZuCheckRT(!next.type() && next.p<bool>() && batch.length == Rows - 1);
      for (unsigned row = 0; row < batch.length; ++row) ZuCheckRT(matches(batch, row));
    }
  }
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
  ZdfPq::Batch row;
  auto result = reader.next(row);
  ZuCheckRT(result.is<ZeException>(), log_("page fault ", fault));
  ZuCheckRT(row.field == field && row.group == 0 && row.index == 0,
    log_("expected page location for ", field, " got ",
      row.field, ' ', row.group, ':', row.index));
}

static void invalidValue(const Zi::Path &path, int fault, unsigned length)
{
  ZuTestScopeRT(invalidValue);
  ZuCheckRT(writeFixture(path, fault));
  ZdfPq::Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}};
  auto error = reader.open(path);
  ZuCheckRT(!error, log_(error));
  if (error) return;
  ZdfPq::Batch batch;
  auto result = reader.next(batch);
  ZuCheckRT(result.is<ZeException>() && !batch.length &&
    batch.index == length && !batch.group && batch.field == "trade_count");
}

static void laterPage(const Zi::Path &path, int fault)
{
  ZuTestScopeRT(laterPage);
  ZuCheckRT(writeFixture(path, fault));
  ZdfPq::Reader reader{Zi::Path{getenv("ZDF_LIBDIR")}};
  auto error = reader.open(path);
  ZuCheckRT(!error, log_(error));
  if (error) return;
  ZdfPq::Batch batch;
  auto first = reader.next(batch);
  ZuCheckRT(first.is<bool>() && first.p<bool>() && batch.length == 2);
  auto second = reader.next(batch);
  ZuCheckRT(batch.index == (fault == LongRun ? 3 : 2) && !batch.group &&
    batch.field == "trade_count");
  ZuCheckRT(second.is<ZeException>() && !batch.length);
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
  ZdfPq::Batch row;
  auto result = reader.next(row);
  ZuCheckRT(result.is<ZeException>() && row.field == "symbol" && row.group == 0);
  if (result.is<ZeException>()) {
    auto message = ZeString{} << result.p<ZeException>();
    ZuCheckRT(ZuCSpan{message}.find("codec directory is not configured") >= 0);
  }
}

template <typename T>
static bool carrier(
  const Zi::Path &path, Carrier spec, T value, unsigned outcome = ZdfPq::Outcome::Exact)
{
  using namespace ZdfPq;
  for (unsigned dict = 0; dict < 2; ++dict) {
    if (!writeCarrier(path, spec, dict)) return false;
    Reader reader{{}};
    if (auto e = reader.open(path)) return false;
    Batch batch;
    for (unsigned i = 0; i < 39; i += BatchRows) {
      auto result = reader.next(batch);
      if (result.type() || !result.p<bool>() || batch.index != i ||
	  batch.length != (i ? 7 : unsigned(BatchRows))) return false;
      const auto &column = batch.columns[0];
      if (!column.values.is<Block<T>>()) return false;
      for (unsigned j = 0; j < batch.length; ++j) {
	if (column.outcomes[j] != outcome) return false;
	auto actual = column.data<T>()[j];
	if constexpr (ZuIs_<T, ZuDecimal>{}) {
	  if (actual.value != value.value) return false;
	} else if constexpr (ZuIs_<T, double>{}) {
	  if (ZuPun<double, uint64_t>(actual).out != ZuPun<double, uint64_t>(value).out)
	    return false;
	} else if (actual != value) return false;
      }
    }
  }
  return true;
}

static void carriers(const Zi::Path &path)
{
  using namespace ZdfPq;
  ZuTestScopeRT(carriers);
  for (bool dictionary : {false, true}) {
    ZuCheckRT(writeCarrier(path, {Physical::Int32, 11, 4, 0, 256}, dictionary));
    Reader reader{{}};
    ZuCheckRT(!reader.open(path));
    Batch batch;
    ZuCheckRT(reader.next(batch).is<ZeException>() && !batch.length && !batch.index);

    ZuCheckRT(writeCarrier(path, {Physical::Int64, -1, 8, 0, -1}, dictionary));
    Reader time{{}};
    ZuCheckRT(!time.open(path) && time.time(0));
    auto result = time.next(batch);
    ZuCheckRT(result.is<bool>() && result.p<bool>());
    if (batch.length) {
      auto instant = batch.columns[0].data<ZuDateTime>()[0];
      ZuCheckRT(instant.as_time_t() == -1 && instant.nsec() == 999999999);
      ZuCheckRT(batch.native && batch.native->rows == BatchRows &&
	batch.native->columns[0]->size == BatchRows && batch.native->columns[0]->owner);
    }
  }
  ZuCheckRT(carrier(path, {Physical::Int32, 15, 4, 0, -128}, int8_t(-128)));
  ZuCheckRT(carrier(path, {Physical::Int32, 11, 4, 0, 255}, uint8_t(255)));
  ZuCheckRT(carrier(path, {Physical::Int32, 16, 4, 0, -32768}, int16_t(-32768)));
  ZuCheckRT(carrier(path, {Physical::Int32, 12, 4, 0, 65535}, uint16_t(65535)));
  ZuCheckRT(carrier(path, {Physical::Int32, -1, 4, 0, INT32_MIN}, int32_t(INT32_MIN)));
  ZuCheckRT(carrier(path, {Physical::Int32, 13, 4, 0, UINT32_MAX}, uint32_t(UINT32_MAX)));
  ZuCheckRT(carrier(path, {Physical::Int64, 18, 8, 0, INT64_MIN}, int64_t(INT64_MIN)));
  ZuCheckRT(carrier(path, {Physical::Int64, 14, 8, 0, UINT64_MAX}, uint64_t(UINT64_MAX)));
  ZuCheckRT(carrier(path, {Physical::Float, -1, 4, 0, 0x80000000}, -0.0));
  ZuCheckRT(carrier(path, {Physical::Int32, 5, 4, 2, 123}, ZuDecimal{123, 2}));
  ZuCheckRT(carrier(path, {Physical::Int64, 5, 8, 2, -123}, ZuDecimal{-123, 2}));
  ZuCheckRT(carrier(path, {Physical::Fixed, 5, 1, 2, -99}, ZuDecimal{-99, 2}));
  ZuCheckRT(carrier(path, {Physical::Fixed, 5, 2, 4, 1234}, ZuDecimal{1234, 4}));
  for (int sign : {-1, 1}) {
    ZuCheckRT(carrier(path, {Physical::Fixed, 5, 16, 20, sign},
      ZuDecimal{0}, Outcome::Zeroed));
    ZuCheckRT(carrier(path, {Physical::Fixed, 5, 16, 20, sign * 199},
      ZuDecimal{sign, 18}, Outcome::Rounded));
    ZuCheckRT(carrier(path, {Physical::Fixed, 5, 16, 18, sign * ZuDecimal::maximum()},
      ZuDecimal{ZuDecimal::Unscaled{sign * ZuDecimal::maximum()}}));
    ZuCheckRT(carrier(path, {Physical::Fixed, 5, 16, 17, sign * pow10(37)},
      ZuDecimal{}, Outcome::Nulled));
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
  ZuTestCallRT(carriers, path);
  ZuTestCallRT(decode, path, Good);
  ZuTestCallRT(decode, path, Mixed);
  ZuTestCallRT(decode, path, Numeric);
  ZuTestCallRT(decode, path, Legacy);
  ZuTestCallRT(invalidValue, path, BadIndex, 1);
  ZuTestCallRT(invalidValue, path, ShortRun, 1);
  ZuTestCallRT(rejectPage, path, BadLength, "trade_count");
  ZuTestCallRT(rejectPage, path, BadWidth, "trade_count");
  ZuTestCallRT(rejectPage, path, NoDictionary, "trade_count");
  ZuTestCallRT(rejectPage, path, DuplicateDictionary, "trade_count");
  ZuTestCallRT(laterPage, path, LateDictionary);
  ZuTestCallRT(laterPage, path, LongRun);
  ZuTestCallRT(requireCodecDir, path);
  ZuTestCallRT(dictionaryBudget, path);
  ZuTestCallRT(growthBudget, path);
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

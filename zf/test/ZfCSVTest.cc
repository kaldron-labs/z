//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <cstring>

#include <zof/ZuTestUtil.hh>

#include <zof/ZuBase32.hh>
#include <zof/ZuBase64.hh>
#include <zof/ZuHex.hh>
#include <zof/ZuPtr.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZfCSV.hh>
#include <zof/ZtQuote.hh>
#include <zof/ZtScanBool.hh>
#include <zof/ZtBytesFmt.hh>

using namespace ZuTestUtil;

using TestText = ZtString<ZtStringHeapID<"ZfCSVTest.Text">>;
template <typename T> using TestArray = ZtArray<T, ZtArrayHeapID<"ZfCSVTest.Array">>;

ZuStructFacet(ShortCSV);
ZfCSVConfig(ShortCSV, ZfCSV_MaxRowLen<8>);

struct TimeRow {
  ZuDateTime	date;
  ZuTime	fix;
  ZuTime	sec;
  ZuDateTime	ms;
  ZuTime	us;
  ZuTime	ns;
};

ZfStruct(, (TimeRow, CSV),
  (date, (Ctor<0>),					DateTime),
  (fix,  (Ctor<1>, CSV::FIX<3>),			Time),
  (sec,  (Ctor<2>, (CSV::Unix<ZfCSV::Sec, 9>)),		Time),
  (ms,   (Ctor<3>, (CSV::Unix<ZfCSV::MSec, 6>)),	DateTime),
  (us,   (Ctor<4>, (CSV::Unix<ZfCSV::USec, 3>)),	Time),
  (ns,   (Ctor<5>, CSV::Unix<ZfCSV::NSec>),		Time));

struct CSVTime {
  ZuTime time;
};

ZfStruct(, (CSVTime, CSV), (time, (Ctor<0>, CSV::ISO), Time));

struct RangeData {
  int value = 42;
};

ZfStruct(, (RangeData, CSV),
  (value, (Ctor<0>, (Range<0, 100>), Deflt<42>),	Int32));

struct RealRange {
  double	float_ = 0.5;
  ZuDecimal	fixed;
  ZuDecimal	decimal;
};

ZfStruct(, (RealRange, CSV),
  (float_, (Ctor<0>, (Range<0.0, 1.0>), Deflt<0.5>),		Float),
  (fixed, (Ctor<1>,
      (Range<ZuDecimal{0}, ZuDecimal{1}>)),			Decimal),
  (decimal, (Ctor<2>,
      (Range<ZuDecimal{0}, ZuDecimal{1}>)),			Decimal));

struct CSVText {
  ZuCArray<8> text;
};

ZfStruct(, (CSVText, CSV),
  (text, (Ctor<0>),	String));
ZuStructReflect(CSVText, ZuFacet::ShortCSV, ZuFacet::CSV);

struct CSVInit {
  int value = 0;
};

ZfStruct(, (CSVInit, CSV),
  (value, (Mutable),		Int32));

struct CellFormat {
  template <typename O>
  struct Handler {
    template <typename S>
    static void save(S &s, const O &o) {
      if (o.text) s << ZfCSV::Quote::String{o.text};
    }

    static O load(ZuCSpan text) { return O{text}; }
  };
};

struct Cell {
  ZuCArray<8>	text;

  friend CellFormat ZfCSV_StringFmt(Cell *);
  friend ZfProps<ZuFieldProp::CSV::ID<"ignored">> ZfStruct_Props(Cell *);
};

struct CellRow {
  int	first;
  Cell	cell;
  int	last;
};

ZfStruct(, (CellRow, CSV),
  (first, (Ctor<0>),			Int32),
  (cell, (Ctor<1>, CSV::ID<"value">),	UDT),
  (last, (Ctor<2>),			Int32));

static void testUDTCell()
{
  ZuTestScope(testUDTCell);
  TestText out;
  auto writer = ZfCSV::write<CellRow>(out);
  ZuCheck(writer(CellRow{11, {}, 22}));
  ZuCheck(writer(CellRow{33, Cell{"a,b"}, 44}));
  ZuCheck(out == "first,value,last\n11,,22\n33,\"a,b\",44\n");

  char input[] = "first,value,last\n55,,66\n77,\"c,d\",88\n";
  auto reader = ZfCSV::reader<CellRow>();
  unsigned rows = 0;
  reader.read(input, [&rows](const auto &row) {
    auto value = row.ctor();
    if (!rows) {
      ZuCheck(value.first == 55 && !value.cell.text && value.last == 66);
    } else {
      ZuCheck(value.first == 77 && value.cell.text == "c,d" && value.last == 88);
    }
    ++rows;
  });
  ZuCheck(rows == 2);
}

void testReaderConsumptionAndInit()
{
  ZuTestScope(testReaderConsumptionAndInit);
  char csv[] = "value\n17\n23";
  auto reader = ZfCSV::reader<CSVInit>();
  unsigned rows = 0;
  auto emit = [&rows](const auto &scan) {
    auto value = scan.ctor();
    ZuCheck(value.value == 17);
    ZuPtr<CSVInit> allocated = scan.alloc();
    ZuCheck(allocated->value == 17);
    CSVInit loaded;
    scan.load(loaded);
    ZuCheck(loaded.value == 17);
    loaded.value = 0;
    scan.update(loaded);
    ZuCheck(loaded.value == 17);
    alignas(CSVInit) unsigned char storage[sizeof(CSVInit)];
    scan.new_(storage);
    auto placed = reinterpret_cast<CSVInit *>(storage);
    ZuCheck(placed->value == 17);
    placed->~CSVInit();
    ++rows;
  };
  ZuCheck(reader.process({csv, sizeof(csv) - 1}, emit) == 9);
  ZuCheck(rows == 1);
  char rest[] = "23\n";
  auto last = [&rows](const auto &scan) {
    ZuCheck(scan.ctor().value == 23);
    ++rows;
  };
  // Exhausting a span must return bytes consumed rather than subtracting null.
  ZuCheck(reader.process({rest, sizeof(rest) - 1}, last) == sizeof(rest) - 1);
  ZuCheck(rows == 2);
}

void testHeaderSplitAndUnquote()
{
  ZuTestScope(testHeaderSplitAndUnquote);

  char line[] = "id,\"display,name\",state\r\n";
  ZfCSV::Header header;
  auto n = ZfCSV::split(ZuSpan<char>(line, sizeof(line) - 1), header);

  ZuCheck(n > 0);
  ZuCheck(header.length() == 3);
  ZuCheck(header[0] == "id");

  ZuSpan<char> display = header[1];
  ZfCSV::unquote(display);
  ZuCheck(display == "display,name");

  // unquote() should be idempotent when called repeatedly.
  ZfCSV::unquote(display);
  ZuCheck(display == "display,name");
}

void testRowSplitArrays()
{
  ZuTestScope(testRowSplitArrays);

  char rowLine[] = "a,={1;\"two\";3},=@{\"x\";\"y\"},\"z,z\"\n";
  auto row = ZmScratch(ZfCSV::Cell, 4);
  uint64_t length;
  auto n = ZfCSV::split(
    ZuSpan<char>(rowLine, sizeof(rowLine) - 1),
    ZuSpan(row.data(), row.size()), length);
  row.template length<false>(length);

  ZuCheck(n > 0);
  ZuCheck(row.length() == 4);

  ZuCheck(row[0].is<ZuSpan<char>>());
  ZuCheck(row[1].is<ZfCSV::ArrayCell>());
  ZuCheck(row[2].is<ZfCSV::ArrayCell>());
  ZuCheck(row[3].is<ZuSpan<char>>());

  ZuSpan<char> c0 = row[0].p<ZuSpan<char>>();
  ZuCheck(c0 == "a");

  auto a1 = row[1].p<ZfCSV::ArrayCell>();
  ZuCheck(a1.length() == 3);
  ZuSpan<char> a11 = a1[1];
  ZfCSV::unquote(a11);
  ZuCheck(a11 == "two");

  auto a2 = row[2].p<ZfCSV::ArrayCell>();
  ZuCheck(a2.length() == 2);
  ZuSpan<char> a20 = a2[0];
  ZfCSV::unquote(a20);
  ZuCheck(a20 == "x");

  ZuSpan<char> c3 = row[3].p<ZuSpan<char>>();
  ZfCSV::unquote(c3);
  ZuCheck(c3 == "z,z");

  char bad[] = "\"unterminated\n";
  auto malformed = ZmScratch(ZfCSV::Cell, 1);
  ZuCheck(ZfCSV::split(
    ZuSpan<char>(bad, sizeof(bad) - 1),
    ZuSpan(malformed.data(), malformed.size()), length) == -1);
  malformed.template length<false>(length);
}

void testQuoteAndCodecWrappers()
{
  ZuTestScope(testQuoteAndCodecWrappers);

  TestText quoted;
  quoted << ZtQuote::CString{"a\"b"};
  ZuCheck(quoted == "\"a\\\"b\"");

  quoted.null();
  quoted << ZtQuote::String{ZuCSpan{"x\"y"}};
  ZuCheck(quoted == "\"x\\\"y\"");

  uint8_t raw[] = { 0x01, 0x02, 0x7f, 0xff };
  ZuBSpan input(raw, sizeof(raw));

  TestText b64;
  b64 << ZtQuote::Base64{input};
  TestArray<uint8_t> d64;
  d64.length(ZuBase64::declen(b64.length()));
  auto l64 = ZuBase64::decode(
    ZuSpan<uint8_t>{d64}, b64.cspan());
  ZuCheck(l64 == sizeof(raw));
  ZuCheck(!std::memcmp(d64.data(), raw, sizeof(raw)));

  TestText b32;
  b32 << ZtQuote::Base32{input};
  TestArray<uint8_t> d32;
  d32.length(ZuBase32::declen(b32.length()));
  auto l32 = ZuBase32::decode(
    ZuSpan<uint8_t>{d32}, b32.cspan());
  ZuCheck(l32 == sizeof(raw));
  ZuCheck(!std::memcmp(d32.data(), raw, sizeof(raw)));

  TestText hex;
  hex << ZtQuote::Hex{input};
  TestArray<uint8_t> dhex;
  dhex.length(ZuHex::declen(hex.length()));
  auto lhex = ZuHex::decode(
    ZuSpan<uint8_t>{dhex}, hex.cspan());
  ZuCheck(lhex == sizeof(raw));
  ZuCheck(!std::memcmp(dhex.data(), raw, sizeof(raw)));
}

void testScanBoolAndBytesFmt()
{
  ZuTestScope(testScanBoolAndBytesFmt);

  ZuCheck(ZtScanBool("YES"));
  ZuCheck(ZtScanBool("TrUe"));
  ZuCheck(!ZtScanBool("off"));

  bool threw = false;
  try {
    (void)ZtScanBool<true>("off");
  } catch (const ZtBadBool &) {
    threw = true;
  }
  ZuCheck(threw);

  ZuCheck(ZtBytesFmt::Base64 == ZfCSV::Base64);
  ZuCheck(ZtBytesFmt::Base64URL == ZfCSV::Base64URL);
  ZuCheck(ZtBytesFmt::Base32 == ZfCSV::Base32);
  ZuCheck(ZtBytesFmt::Hex == ZfCSV::Hex);
  ZuCheck(ZtBytesFmt::Raw == ZfCSV::Raw);
}

void testWriterBoundaries()
{
  ZuTestScope(testWriterBoundaries);

  {
    TestText out;
    auto writer = ZfCSV::write<CSVText, ZuFacet::ShortCSV>(out);
    CSVText row{"1234"};
    ZuCheck(writer(row));
    ZuCheck(!writer.overflow);
    ZuCheck(out == "text\n\"1234\"\n");
  }
  {
    TestText out;
    auto writer = ZfCSV::write<CSVText, ZuFacet::ShortCSV>(out);
    CSVText row{"12345"};
    ZuCheck(writer(row));
    ZuCheck(!writer.overflow);
    ZuCheck(out == "text\n\"12345\"\n");
  }
  {
    TestText out;
    auto writer = ZfCSV::write<CSVText, ZuFacet::ShortCSV>(out);
    CSVText row{"123456"};
    ZuCheck(!writer(row));
    ZuCheck(writer.overflow);
    ZuCheck(out == "text\n");
  }
}

void testWriterHeaderMatch()
{
  ZuTestScope(testWriterHeaderMatch);
  ZfCSV::Writer<RealRange, ZuFacet::CSV> writer;
  char reordered[] = "decimal,float_,fixed\n";
  ZfCSV::Header header;
  ZuCheck(ZfCSV::split(ZuSpan<char>{reordered, sizeof(reordered) - 1},
    header) > 0);
  ZuCheck(writer.matchHdr(header));
  ZuCheck(writer.columns[0] == 2 && writer.columns[1] == 0 &&
    writer.columns[2] == 1);

  char repeated[] = "decimal,decimal,fixed\n";
  ZuCheck(ZfCSV::split(ZuSpan<char>{repeated, sizeof(repeated) - 1},
    header) > 0);
  ZuCheck(!writer.matchHdr(header));

  ZuCheck(writer.columns[0] == 2 && writer.columns[1] == 0 &&
    writer.columns[2] == 1);

  char unknown[] = "decimal,unknown,fixed\n";
  ZuCheck(ZfCSV::split(ZuSpan<char>{unknown, sizeof(unknown) - 1},
    header) > 0);
  ZuCheck(!writer.matchHdr(header));

  unsigned invalid[] = {3};
  ZfCSV::Writer<RealRange, ZuFacet::CSV> invalidWriter{
    ZfCSV::Columns{invalid, 1}};
  char one[] = "float_\n";
  ZuCheck(ZfCSV::split(ZuSpan<char>{one, sizeof(one) - 1}, header) > 0);
  ZuCheck(!invalidWriter.matchHdr(header));
}

static void testPullLimit()
{
  ZuTestScope(testPullLimit);
  TestText out;
  unsigned n = 0;
  auto result = ZfCSV::write<CSVText, ZuFacet::ShortCSV>(out,
    [&n](auto emit) {
      if (n++) return false;
      emit(CSVText{"123456"});
      return true;
    });
  ZuCheck(result.template is<bool>());
  ZuCheck(result.template p<bool>());
  ZuCheck(out == "text\n");
}

void testIntegerRange()
{
  ZuTestScope(testIntegerRange);

  char csv[] = "value\n101\n";
  auto reader = ZfCSV::reader<RangeData>();
  RangeData value;
  unsigned rows = 0;
  reader.read({csv, sizeof(csv) - 1}, [&value, &rows](const auto &row) {
    ZuPtr<RangeData> allocated = row.alloc();
    value = *allocated;
    ++rows;
  });
  ZuCheck(rows == 1);
  ZuCheck(value.value == ZuCmp<int>::null());

  char unknownCSV[] = "value-junk\n99\n";
  auto unknownReader = ZfCSV::reader<RangeData>();
  RangeData unknown;
  rows = 0;
  unknownReader.read(
    {unknownCSV, sizeof(unknownCSV) - 1}, [&unknown, &rows](const auto &row) {
      ZuPtr<RangeData> allocated = row.alloc();
      unknown = *allocated;
      ++rows;
    });
  ZuCheck(rows == 1);
  ZuCheck(unknown.value == 42);
}

void testTimeFmt()
{
  ZuTestScope(testTimeFmt);

  char csv[] = "date,fix,sec,ms,us,ns\n"
    "1970/01/01 00:00:00,19700101-00:00:00.123,-0.000000001,"
    "-1234.000001,1000001.002,1700000000123456789\n"
    ",bad,9223372036854775808,1x,2.1234,1.5\n";
  TestText out;
  auto writer = ZfCSV::write<TimeRow>(out);
  unsigned rows = 0;
  ZfCSV::reader<TimeRow>().read({csv, sizeof(csv) - 1}, [&rows, &writer](const auto &row) {
    auto v = row.ctor();
    if (!rows++) {
      ZuCheck(v.date.as_time() == ZuTime(0));
      ZuCheck(v.fix == ZuTime(0, 123000000));
      ZuCheck(v.sec == ZuTime(-1, 999999999));
      ZuCheck(v.ms.as_time() == ZuTime(-2, 765999999));
      ZuCheck(v.us == ZuTime(1, 1002));
      ZuCheck(v.ns == ZuTime(1700000000, 123456789));
      ZuCheck(writer(v));
    } else {
      ZuCheck(!*v.date && !*v.fix && !*v.sec && !*v.ms && !*v.us && !*v.ns);
    }
  });
  ZuCheck(rows == 2);
  ZuCheck(out == "date,fix,sec,ms,us,ns\n"
    "1970/01/01 00:00:00,19700101-00:00:00.123,-0.000000001,"
    "-1234.000001,1000001.002,1700000000123456789\n");
}

void testUnixPrecision()
{
  ZuTestScope(testUnixPrecision);

  using Fmt = ZfCSV::UnixFmt<ZfCSV::MSec, 2>;
  TestText out;
  Fmt::save(out, ZuTime{});
  ZuCheck(!out);
  Fmt::save(out, ZuTime{0, 1234567});
  ZuCheck(out == "1.23");
  out.null();
  Fmt::save(out, ZuTime{-1, 999999999});
  ZuCheck(out == "0.00");
  ZuCheck(Fmt::load<ZuTime>("000001.234567") == ZuTime(0, 1234567));
  ZuCheck(!*Fmt::load<ZuTime>("-9223372036854775807000.000001"));
  ZuCheck(!*Fmt::load<ZuTime>(""));
}

void testISOTime()
{
  ZuTestScope(testISOTime);

  char csv[] = "time\n1970-01-01T00:00:00.000000001Z\n1970-01-01T00:00:00Zjunk\n";
  TestText out;
  auto writer = ZfCSV::write<CSVTime>(out);
  unsigned rows = 0;
  ZfCSV::reader<CSVTime>().read({csv, sizeof(csv) - 1}, [&rows, &writer](const auto &row) {
    auto value = row.ctor();
    if (!rows++) {
      ZuCheck(value.time == ZuTime(0, 1));
      ZuCheck(writer(value));
    } else
      ZuCheck(!*value.time);
  });
  ZuCheck(rows == 2);
  ZuCheck(out == "time\n1970-01-01T00:00:00.000000001Z\n");
}

void testRealRange()
{
  ZuTestScope(testRealRange);

  char csv[] = "float_,fixed,decimal\n1.1,-0.1,1.1\n";
  auto reader = ZfCSV::reader<RealRange>();
  RealRange value;
  unsigned rows = 0;
  reader.read({csv, sizeof(csv) - 1}, [&value, &rows](const auto &row) {
    value = row.ctor();
    ++rows;
  });
  ZuCheck(rows == 1);
  ZuCheck(ZuCmp<double>::null(value.float_));
  ZuCheck(ZuCmp<ZuDecimal>::null(value.fixed));
  ZuCheck(ZuCmp<ZuDecimal>::null(value.decimal));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testHeaderSplitAndUnquote);
  ZuTestCall(testRowSplitArrays);
  ZuTestCall(testQuoteAndCodecWrappers);
  ZuTestCall(testScanBoolAndBytesFmt);
  ZuTestCall(testWriterBoundaries);
  ZuTestCall(testWriterHeaderMatch);
  ZuTestCall(testPullLimit);
  ZuTestCall(testIntegerRange);
  ZuTestCall(testRealRange);
  ZuTestCall(testISOTime);
  ZuTestCall(testTimeFmt);
  ZuTestCall(testUnixPrecision);
  ZuTestCall(testUDTCell);
  ZuTestCall(testReaderConsumptionAndInit);
  return 0;
}

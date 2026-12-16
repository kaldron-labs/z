//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <time.h>

#include <cstring>
#include <iostream>
#include <tuple>
#include <utility>
#include <array>

#include <zof/ZuTestUtil.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuDateTime.hh>
#include <zof/ZuArray.hh>

using namespace ZuTestUtil;

void testRoundTripAndDecimal()
{
  ZuTestScope(testRoundTripAndDecimal);

  ZuDateTimeFmt::CSV fmt;
  ZuCHECK((ZuCArray<48>{} << ZuDateTime{ZuTime{ZuDecimal{1}}}.fmt(fmt)) == "1970/01/01 00:00:01");
  log(ZuCArray<48>{} << ZuDateTime{ZuTime{ZuDecimal{-1}}}.fmt(fmt));
  ZuCHECK((ZuCArray<48>{} << ZuDateTime{ZuTime{ZuDecimal{-1}}}.fmt(fmt)) ==
    "1969/12/31 23:59:59");
  log(ZuCArray<48>{} << ZuDateTime{ZuTime{ZuDecimal{"-1.01"}}}.fmt(fmt));
  ZuCHECK((ZuCArray<48>{} << ZuDateTime{ZuTime{ZuDecimal{"-1.01"}}}.fmt(fmt)) ==
    "1969/12/31 23:59:58.99");
  ZuCHECK((ZuTime{ZuDecimal{1}} - ZuTime{ZuDecimal{1}}).as_decimal() == ZuDecimal{0});

  ZuTime t{ZuDecimal{"12345.678901234"}};
  ZuDecimal d = t.as_decimal();
  ZuTime rt{d};
  ZuCheck(t == rt);

  constexpr auto hi = ZuCmp<int64_t>::maximum();
  constexpr auto lo = ZuCmp<int64_t>::minimum();
  ZuCheck((ZuTime{ZuDecimal{"9223372036854775807.999999999999999999"}} ==
    ZuTime{hi, 999999999}));
  ZuCheck((ZuTime{ZuDecimal{"-9223372036854775807.000000000999999999"}} ==
    ZuTime{lo, 0}));
  ZuCheck(!*ZuTime{ZuDecimal{"9223372036854775808"}});
  ZuCheck(!*ZuTime{ZuDecimal{"-9223372036854775807.000000001"}});
  ZuCheck(!*ZuTime{ZuDecimal{}});
  ZuTime assigned;
  assigned = ZuDecimal{"-0.000000001999999999"};
  ZuCheck((assigned == ZuTime{-1, 999999999}));
  assigned = ZuDecimal{"-0.000000000999999999"};
  ZuCheck(assigned == ZuTime{0});
  assigned = ZuDecimal{"-9223372036854775808"};
  ZuCheck(!*assigned);

  ZuDateTime dt{t};
  ZuCheck(dt.as_time() == t);
}

void testInvalidFormatPaths()
{
  ZuTestScope(testInvalidFormatPaths);

  ZuTime t;
  ZuCheck(t.scan("not-a-time") < 0);

  ZuDateTime d;
  ZuDateTimeScan::CSV csv;
  ZuDateTimeScan::ISO iso;
  ZuDateTimeScan::FIX fix;

  ZuCheck(d.scan(csv, "not-a-time") < 0);
  ZuCheck(d.scan(iso, "not-a-time") < 0);
  ZuCheck(d.scan(fix, "not-a-time") < 0);
}

void testIncrementalScan()
{
  ZuTestScope(testIncrementalScan);

  constexpr char s[] = "1970/01/01 00:00:01junk";
  auto t = ZuTime::eov(s);
  ZuCheck(t.p<0>() == 19);
  ZuCheck(t.p<1>() == ZuTime{1});

  auto d = ZuDateTime::eov(ZuDateTimeScan::CSV{}, s);
  ZuCheck(d.p<0>() == 19);
  ZuCheck(d.p<1>().as_time() == ZuTime{1});

  auto iso = ZuDateTime::eov(
    ZuDateTimeScan::ISO{}, "1970-01-01T00:00:01junk");
  ZuCheck(iso.p<0>() == 19);
  ZuCheck(iso.p<1>().as_time() == ZuTime{1});

  auto invalid = ZuTime::eov("not-a-time");
  ZuCheck(invalid.p<0>() < 0);
  ZuCheck(!*invalid.p<1>());
}

void testNsecBoundaries()
{
  ZuTestScope(testNsecBoundaries);

  ZuTime t{1, 999999999};
  t += ZuTime{0, 1};
  ZuCheck(t.sec() == 2);
  ZuCheck(t.nsec() == 0);

  ZuTime u{2, 0};
  u -= ZuTime{0, 1};
  ZuCheck(u.sec() == 1);
  ZuCheck(u.nsec() == 999999999);

  ZuTime overflow{INT64_MAX, 999999999};
  overflow += ZuTime{0, 1};
  ZuCheck(!*overflow);

  ZuTime underflow{INT64_MIN + 1, 0};
  underflow -= ZuTime{1, 1};
  ZuCheck(!*underflow);
}

#ifdef linux
void testTimespecLayout()
{
  ZuTestScope(testTimespecLayout);
  ZuTime timeout{ZuTime::Nano{1000000}};
  timespec native;
  ZuAssert(sizeof(timeout) == sizeof(native));
  ZuAssert(alignof(ZuTime) == alignof(timespec));
  ZuAssert(sizeof(timeout.nsec()) == sizeof(native.tv_nsec));
  std::memcpy(&native, &timeout, sizeof(native));
  ZuCheck(native.tv_sec == 0);
  ZuCheck(native.tv_nsec == 1000000);
}
#endif

void testFIXPrecision()
{
  ZuTestScope(testFIXPrecision);
  ZuDateTime dt{ZuDateTimeScan::FIX{}, "20261026-12:34:56.123456789"};
  ZuDateTimeFmt::FIX<3> millis;
  ZuDateTimeFmt::FIX<6> micros;
  ZuDateTimeFmt::FIX<9> nanos;
  ZuDateTimeFmt::FIX<0> seconds;
  ZuCheck((ZuCArray<sizeof("20261026-12:34:56.123456789")>{} << dt.fmt(millis)) ==
    "20261026-12:34:56.123");
  ZuCheck((ZuCArray<sizeof("20261026-12:34:56.123456789")>{} << dt.fmt(micros)) ==
    "20261026-12:34:56.123456");
  ZuCheck((ZuCArray<sizeof("20261026-12:34:56.123456789")>{} << dt.fmt(nanos)) ==
    "20261026-12:34:56.123456789");
  ZuCheck((ZuCArray<sizeof("20261026-12:34:56.123456789")>{} << dt.fmt(seconds)) ==
    "20261026-12:34:56");
  ZuCheck((ZuCArray<sizeof("123")>{} << ZuBox<unsigned>{123456789}.
    fmt<ZuFmt::Frac<9, 3, '0'>>()) == "123");
  ZuCheck((ZuCArray<sizeof("123")>{} << ZuBox<int>{-123456789}.
    fmt<ZuFmt::Frac<9, 3, '0'>>()) == "123");
  ZuDateTime zero{ZuDateTimeScan::FIX{}, "20261026-12:34:56"};
  ZuCheck((ZuCArray<sizeof("20261026-12:34:56.123456789")>{} << zero.fmt(millis)) ==
    "20261026-12:34:56.000");
}

int main(int argc, char **argv)
{
  parse(argc, argv);

  ZuTestMain();
  ZuTestCall(testRoundTripAndDecimal);
  ZuTestCall(testInvalidFormatPaths);
  ZuTestCall(testIncrementalScan);
  ZuTestCall(testNsecBoundaries);
#ifdef linux
  ZuTestCall(testTimespecLayout);
#endif
  ZuTestCall(testFIXPrecision);
  return 0;
}

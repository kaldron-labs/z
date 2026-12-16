//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <math.h>
#include <limits.h>
#include <string.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZdbSLCodec.hh>
#include <zof/ZdbBuf.hh>

using namespace ZuTestUtil;

static void paramBounds()
{
  ZuTestScopeRT(paramBounds);
  for (unsigned limit: {3U, 4U, 31U, unsigned(Zdb_::MaxBufSize)}) {
    for (unsigned width: {1U, 2U, 4U, 8U, 12U, 16U}) {
      if (limit < sizeof(uint32_t)) {
	ZuCheckRT(ZdbSL::vecSize(0, width, limit) == UINT64_MAX);
	continue;
      }
      uint64_t n = (limit - sizeof(uint32_t))/width;
      ZuCheckRT(ZdbSL::vecSize(n, width, limit) == sizeof(uint32_t) + n * width);
      ZuCheckRT(ZdbSL::vecSize(n + 1, width, limit) == UINT64_MAX);
      ZuCheckRT(ZdbSL::vecSize(UINT64_MAX, width, limit) == UINT64_MAX);
    }
    ZuCheckRT(ZdbSL::sizeAdd(0, limit, limit) == limit);
    ZuCheckRT(ZdbSL::sizeAdd(limit, 1, limit) == UINT64_MAX);
    ZuCheckRT(ZdbSL::sizeAdd(UINT64_MAX, 1, limit) == UINT64_MAX);
    ZuCheckRT(ZdbSL::sizeAdd(1, UINT64_MAX, limit) == UINT64_MAX);
  }
  enum { Limit = Zdb_::MaxBufSize };
  ZuCheckRT(ZdbSL::vecVarSize(2, Limit, [](unsigned i) { return i + 1; }) == 15);
  ZuCheckRT(ZdbSL::vecVarSize(1, Limit, [](unsigned) { return Limit - 8; }) == Limit);
  ZuCheckRT(ZdbSL::vecVarSize(1, Limit, [](unsigned) { return Limit - 7; }) == UINT64_MAX);
  ZuCheckRT(ZdbSL::vecVarSize(1, Limit, [](unsigned) { return UINT64_MAX; }) == UINT64_MAX);
  unsigned visits = 0;
  ZuCheckRT(ZdbSL::vecVarSize(UINT_MAX, Limit, [&visits](unsigned) {
    ++visits; return 0;
  }) == UINT64_MAX);
  ZuCheckRT(!visits);
  // A smaller connection budget applies before payload traversal too.
  ZuCheckRT(ZdbSL::vecVarSize(1, 7, [&visits](unsigned) {
    ++visits; return 0;
  }) == UINT64_MAX);
  ZuCheckRT(!visits);
  ZuCheckRT(ZdbSL::sizeAdd(Limit/2, Limit/2, Limit) == Limit);
  ZuCheckRT(ZdbSL::sizeAdd(Limit/2, uint64_t(Limit)/2 + 1, Limit) == UINT64_MAX);
}

static void integers()
{
  ZuTestScope(integers);
  uint8_t data[16];
  ZdbSL::saveU64(data, uint64_t(0x0123456789abcdef));
  static const uint8_t expected[] = {
    0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
  ZuCHECK(!memcmp(data, expected, sizeof(expected)), "U64 golden bytes");
  uint64_t u64 = 0;
  ZuCHECK(ZdbSL::loadU64({data, 8}, u64) &&
      u64 == uint64_t(0x0123456789abcdef), "U64 round trip");
  ZdbSL::saveS128(data, -1);
  ZuCHECK(data[0] == 0x7f && data[15] == 0xff, "S128 sign bias");
  int128_t s128 = 0;
  ZuCHECK(ZdbSL::loadS128({data, 16}, s128) && s128 == -1,
    "S128 round trip");
}

static void floating()
{
  ZuTestScope(floating);
  uint8_t neg[8], zero[8], pos[8], nan[8];
  ZdbSL::saveFloat(neg, -1.0);
  ZdbSL::saveFloat(zero, -0.0);
  ZdbSL::saveFloat(pos, 1.0);
  ZdbSL::saveFloat(nan, NAN);
  ZuCHECK(memcmp(neg, zero, 8) < 0 && memcmp(zero, pos, 8) < 0 &&
    memcmp(pos, nan, 8) < 0, "F64 lexical numerical order");
  double v;
  ZuCHECK(ZdbSL::loadFloat({zero, 8}, v) && v == 0.0 && !signbit(v),
    "F64 signed zero normalization");
  uint8_t ninf[8], subnormal[8], inf[8];
  ZdbSL::saveFloat(ninf, -INFINITY);
  ZdbSL::saveFloat(subnormal, nextafter(0.0, 1.0));
  ZdbSL::saveFloat(inf, INFINITY);
  ZuCHECK(memcmp(ninf, neg, 8) < 0 && memcmp(zero, subnormal, 8) < 0 &&
      memcmp(subnormal, pos, 8) < 0 && memcmp(pos, inf, 8) < 0 &&
      memcmp(inf, nan, 8) < 0,
    "F64 infinities and subnormal order");
}

static void decimal()
{
  ZuTestScope(decimal);
  uint8_t neg[16], zero[16], one[16], next[16];
  ZdbSL::saveDecimal(neg, ZuDecimal{"-1"});
  ZdbSL::saveDecimal(zero, ZuDecimal{"0"});
  ZdbSL::saveDecimal(one, ZuDecimal{"1"});
  ZdbSL::saveDecimal(next, ZuDecimal{"1.000000000000000001"});
  ZuCHECK(memcmp(neg, zero, 16) < 0 && memcmp(zero, one, 16) < 0 &&
      memcmp(one, next, 16) < 0, "Decimal lexical numerical order");
  ZuDecimal value;
  ZuCHECK(ZdbSL::loadDecimal({next, 16}, value) &&
      value == ZuDecimal{"1.000000000000000001"}, "Decimal round trip");
  ZuDecimal low{"-99999999999999999999.999999999999999999"};
  ZuDecimal high{"99999999999999999999.999999999999999999"};
  uint8_t minimum[16], maximum[16], null[16];
  ZdbSL::saveDecimal(minimum, low);
  ZdbSL::saveDecimal(maximum, high);
  ZdbSL::saveDecimal(null, ZuDecimal{});
  ZuCHECK(memcmp(null, minimum, 16) < 0 && memcmp(minimum, neg, 16) < 0 &&
      memcmp(next, maximum, 16) < 0, "Wide decimal lexical numerical order");
  ZuCHECK(ZdbSL::loadDecimal({minimum, 16}, value) && value == low,
    "Negative decimal endpoint round trip");
  ZuCHECK(ZdbSL::loadDecimal({maximum, 16}, value) && value == high,
    "Positive decimal endpoint round trip");
  ZuCHECK(ZdbSL::loadDecimal({null, 16}, value) && !*value, "Decimal null round trip");
}

static void temporal()
{
  ZuTestScope(temporal);
  uint8_t data[sizeof(ZdbSL::TimeData)];
  ZuTime time{-1, 999999999};
  ZdbSL::saveTime(data, time);
  ZuTime time_;
  ZuCHECK(ZdbSL::loadTime({data, sizeof(ZdbSL::TimeData)}, time_) && time_ == time,
    "Time round trip");
  ZuDateTime datetime{ZuDateTime::Julian{-1}, 86399, 999999999};
  ZdbSL::saveDateTime(data, datetime);
  ZuDateTime datetime_;
  ZuCHECK(ZdbSL::loadDateTime({data, 12}, datetime_) && datetime_ == datetime,
    "DateTime round trip");
  uint8_t before[sizeof(data)], after[sizeof(data)];
  ZdbSL::saveTime(before, ZuTime{-1, 999999999});
  ZdbSL::saveTime(after, ZuTime{0, 0});
  ZuCHECK(memcmp(before, after, sizeof(ZdbSL::TimeData)) < 0, "Time second boundary order");
  ZdbSL::saveDateTime(before,
    ZuDateTime{ZuDateTime::Julian{-1}, 86399, 999999999});
  ZdbSL::saveDateTime(after, ZuDateTime{ZuDateTime::Julian{0}, 0, 0});
  ZuCHECK(memcmp(before, after, 12) < 0, "DateTime day boundary order");
}

static void malformed()
{
  ZuTestScope(malformed);
  uint8_t data[16] = {};
  uint64_t u64;
  uint128_t u128;
  int128_t s128;
  double floating;
  ZuTime time;
  ZuDateTime datetime;
  ZuDecimal decimal;
  ZuCHECK(!ZdbSL::loadU64({data, 7}, u64), "reject short U64");
  ZuCHECK(!ZdbSL::loadU128({data, 15}, u128), "reject short U128");
  ZuCHECK(!ZdbSL::loadS128({data, 15}, s128), "reject short S128");
  ZuCHECK(!ZdbSL::loadFloat({data, 7}, floating), "reject short float");
  ZuCHECK(!ZdbSL::loadTime({data, 11}, time), "reject short time");
  ZuCHECK(!ZdbSL::loadDateTime({data, 11}, datetime),
    "reject short datetime");
  ZuCHECK(!ZdbSL::loadDecimal({data, 15}, decimal),
    "reject short decimal");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(paramBounds);
  ZuTestCall(integers);
  ZuTestCall(floating);
  ZuTestCall(decimal);
  ZuTestCall(temporal);
  ZuTestCall(malformed);
  return 0;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <iostream>

#include <zof/ZuArray.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZuDecimal.hh>

#include <zof/zu_decimal.h>

template <typename ...Args>
static void log_(Args &&...args) {
  if constexpr (sizeof...(args))
    (std::cerr << ...<< ZuFwd<Args>(args)) << '\n';
}

static void testWideDecimal()
{
  ZuTestScope(testWideDecimal);
  constexpr auto integer = int128_t(ZuDecimal::Pow10<20>{}) - 1;
  constexpr char positive[] = "99999999999999999999.999999999999999999";
  constexpr char negative[] = "-99999999999999999999.999999999999999999";
  auto max = ZuDecimal{positive};
  auto min = ZuDecimal{negative};
  auto ulp = ZuDecimal{ZuDecimal::Unscaled{1}};
  auto reset = ZuDecimal{ZuDecimal::Unscaled{ZuDecimal::reset()}};
  ZuCheck(max.value == ZuDecimal::maximum());
  ZuCheck(min.value == ZuDecimal::minimum());
  ZuCheck(min == -max);
  ZuCheck((ZuDecimal{} < reset && reset < min));
  ZuCheck(reset.hash() == ZuHash<int128_t>::hash(ZuDecimal::reset()));
  ZuCheck(!*ZuDecimal::fromScaled(ZuDecimal::reset(), 18));
  ZuCheck(!*ZuDecimal::fromScaled(ZuDecimal::null(), 18));
  ZuCheck(!*(reset + ulp));
  ZuCheck(!*(max + ulp));
  ZuCheck(!*(min - ulp));
  ZuCheck(!*(max - min));
  ZuCheck(max + min == ZuDecimal{0});
  ZuCheck(max * ZuDecimal{1} == max);
  ZuCheck(min * ZuDecimal{-1} == max);
  ZuCheck(!*(max * ZuDecimal{2}));
  ZuCheck(max / ZuDecimal{1} == max);
  ZuCheck(min / ZuDecimal{-1} == max);
  ZuCheck(!*(max / ulp));
  ZuCheck(!*(max + ZuDecimal{}));
  ZuCheck(!*(max / ZuDecimal{0}));
  ZuCheck(max.floor() == integer);
  ZuCheck(min.floor() == -integer);
  ZuCheck(max.round() == integer + 1);
  ZuCheck(min.round() == -integer - 1);
  ZuCheck(ZuDecimal{}.frac() == 0);
  ZuCheck(ZuDecimal{}.floor() == ZuDecimal::null());
  ZuCheck(ZuDecimal{"12.5"}.round() == 13);
  ZuCheck(ZuDecimal{"-12.5"}.round() == -13);
  ZuCheck(ZuDecimal{"-12.499999999999999999"}.round() == -12);
  ZuCheck(ZuDecimal{integer}.floor() == integer);
  ZuCheck(ZuDecimal{-integer}.floor() == -integer);
  ZuCheck(!*ZuDecimal{integer + 1});
  ZuCheck(!*ZuDecimal{-integer - 1});
  ZuCheck(!*ZuDecimal{ZuDecimal::null()});
  ZuCheck(ZuDecimal{uint128_t(integer)}.floor() == integer);
  ZuCheck(!*ZuDecimal{uint128_t(integer + 1)});
  ZuCheck(!*ZuDecimal{~uint128_t(0)});
  ZuCheck(!*ZuDecimal{1e20L});
  ZuCheck(!*ZuDecimal{-1e20L});
  ZuCheck(!*ZuDecimal{ZuFP<double>::inf()});
  ZuCheck(!*ZuDecimal{ZuFP<double>::nan()});
  ZuCheck(!*ZuDecimal{"-100000000000000000000"});
  ZuCheck(!*ZuDecimal{"340282366920938463463374607431768211456"});
  ZuCheck((ZuCArray<41>{} << max) == positive);
  ZuCheck((ZuCArray<41>{} << min.vfmt()) == negative);
  ZuCheck((ZuCArray<48>{} << min.fmt<ZuFmt::Comma<>>()) ==
    "-99,999,999,999,999,999,999.999999999999999999");
  ZuCheck((ZuCArray<32>{} << ZuDecimal{"123"}.fp<2>()) == "123.00");
  ZuCheck((ZuCArray<32>{} << ZuDecimal{"123.456"}.vfmt().fp(2)) == "123.45");

  auto d = ZuDecimal::fromScaled(123456789, 12);
  ZuCheck(d.value == 123456789000000);
  ZuCheck(d.toScaled(12) == 123456789);
  ZuCheck(d.toScaled(20) == 12345678900000000);
  ZuCheck(!*ZuDecimal::fromScaled(1, 19));
  ZuCheck(ZuDecimal::fromScaled(10, 19) == ulp);
  ZuCheck(ZuDecimal::fromScaled(1, -1) == ZuDecimal{10});
  ZuCheck(ZuDecimal::fromScaled(0, ZuDecimal::null()) == ZuDecimal{0});
  ZuCheck(ZuDecimal{0}.toScaled(ZuDecimal::null()) == 0);
  ZuCheck(!*ZuDecimal::fromScaled(1, ZuDecimal::null()));
  ZuCheck(!*ZuDecimal::fromScaled(1, ZuCmp<int128_t>::maximum()));
  ZuCheck(ulp.toScaled(17) == ZuDecimal::null());
  ZuCheck(max.toScaled(19) == ZuDecimal::null());
  ZuCheck(ulp.toScaled(56) == int128_t(ZuDecimal::Pow10<38>{}));

  zu_decimal c;
  ZuCheck(zu_decimal_in(&c, negative) == sizeof(negative) - 1);
  ZuCheck(zu_decimal_to_int(&c) == -integer);
  ZuCheck(zu_decimal_round(&c) == -integer - 1);
  char buf[sizeof(negative)] = {'?'};
  ZuCheck(zu_decimal_out_len(&c) == sizeof(negative));
  ZuCheck(!zu_decimal_out(buf, sizeof(buf) - 1, &c));
  ZuCheck(buf[0] == '?');
  ZuCheck(zu_decimal_out(buf, sizeof(buf), &c) == buf + sizeof(buf) - 1);
  ZuCheck(ZuCSpan(&buf[0]) == negative);
  ZuCheck(zu_decimal_in(&c, positive) == sizeof(positive) - 1);
  ZuCheck(zu_decimal_to_int(&c) == integer);
  ZuCheck(zu_decimal_round(&c) == integer + 1);
  ZuCheck(zu_decimal_out_len(&c) == sizeof(positive));
  ZuCheck(zu_decimal_out(buf, sizeof(positive), &c) == buf + sizeof(positive) - 1);
  ZuCheck(ZuCSpan(&buf[0]) == positive);
  zu_decimal_from_int(&c, integer);
  ZuCheck(zu_decimal_to_int(&c) == integer);
  ZuCheck(zu_decimal_out_len(&c) == 21);
  ZuCheck(zu_decimal_out(buf, 21, &c) == buf + 20);
  ZuCheck(ZuCSpan(&buf[0]) == "99999999999999999999");
  zu_decimal_from_int(&c, integer + 1);
  ZuCheck(zu_decimal_to_int(&c) == zu_decimal_null());
  ZuCheck(zu_decimal_round(&c) == zu_decimal_null());
  ZuCheck(zu_decimal_out_len(&c) == 4);
  ZuCheck(zu_decimal_out(buf, 4, &c) == buf + 3);
  ZuCheck(ZuCSpan(&buf[0]) == "nan");
  zu_decimal_in(&c, "-0.012300");
  ZuCheck(zu_decimal_out_len(&c) == 8);
  ZuCheck(zu_decimal_out(buf, 8, &c) == buf + 7);
  ZuCheck(ZuCSpan(&buf[0]) == "-0.0123");
}

int main()
{
  ZuTestMain();
  ZuTestCall(testWideDecimal);
  // check basic string scan
  ZuCheck((double)(ZuDecimal{"0"}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"."}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{".0"}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"0."}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"0.0"}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"-0"}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"-."}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"-.0"}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"-0."}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"-0.0"}.as_fp()) == 0.0);
  ZuCheck((double)(ZuDecimal{"1000.42"}.as_fp()) == 1000.42);
  ZuCheck((double)(ZuDecimal{"-1000.42"}.as_fp()) == -1000.42);
  // check basic value scanning
  {
    auto v = ZuDecimal{"1000.42"};
    ZuCheck((ZuCArray<44>() << v.value) == "1000420000000000000000");
    ZuCheck((double)(v.as_fp()) == 1000.42);
    v = ZuDecimal{"-1000.4200000000000000001"};
    ZuCheck((ZuCArray<44>() << v.value) == "-1000420000000000000000");
    ZuCheck((double)(v.as_fp()) == -1000.42);
  }
  // check leading/trailing zeros
  ZuCheck((double)(ZuDecimal{"001"}.as_fp()) == 1.0);
  ZuCheck((double)(ZuDecimal{"1.000"}.as_fp()) == 1.0);
  ZuCheck((double)(ZuDecimal{"001.000"}.as_fp()) == 1.0);
  ZuCheck((double)(ZuDecimal{"00.100100100"}.as_fp()) == .1001001);
  ZuCheck((double)(ZuDecimal{"0.10010010"}.as_fp()) == .1001001);
  ZuCheck((double)(ZuDecimal{".1001001"}.as_fp()) == .1001001);
  {
    // check basic multiply
    double v = (ZuDecimal{"1000.42"} * ZuDecimal{2.5}).as_fp();
    ZuCheck(v == 2501.05);
    v = (ZuDecimal{"-1000.42"} * ZuDecimal{2.5}).as_fp();
    ZuCheck(v == -2501.05);
  }
  {
    // check overflow multiply
    ZuDecimal f{"10000000000000000"};
    int128_t v = (f * f).value;
    ZuCheck(!*ZuBoxed(v));
    f = 10;
    v = (f * f).value;
    ZuCheck((double)(ZuDecimal{ZuDecimal::Unscaled{v}}.as_fp()) == 100.0);
  }
  {
    // check underflow multiply
    ZuDecimal f{".000000000000000001"};
    ZuCheck((int)f.value == 1);
    auto v = (f * f).value;
    ZuCheck(!v);
    ZuDecimal g{".00000000000000001"};
    ZuCheck((int)g.value == 10);
    v = (g * ZuDecimal{".1"}).value;
    ZuCheck((ZuDecimal{ZuDecimal::Unscaled{v}}.as_fp() == .000000000000000001L));
    v = (g * ZuDecimal{".01"}).value;
    ZuCheck(!(int)v);
  }
  ZuCheck((!*ZuDecimal{""}));
  // check overflow/underflow strings
  ZuCheck((!*ZuDecimal{"100000000000000000000"}));
  ZuCheck((!ZuDecimal{".0000000000000000001"}));
  // check formatted printing
  {
    ZuCArray<60> s;
    s << ZuDecimal{"42000.42"}.fmt<ZuFmt::Comma<>>();
    ZuCheck(s == "42,000.42");
  }
  ZuCheck((ZuDecimal{".000000000000000001"}.ndp() == 18));
  ZuCheck((ZuDecimal{".10000000000000001"}.ndp() == 17));
  ZuCheck((ZuDecimal{".0000000000000001"}.ndp() == 16));
  ZuCheck((ZuDecimal{".100000000000001"}.ndp() == 15));
  ZuCheck((ZuDecimal{".00000000000001"}.ndp() == 14));
  ZuCheck((ZuDecimal{".1000000000001"}.ndp() == 13));
  ZuCheck((ZuDecimal{".000000000001"}.ndp() == 12));
  ZuCheck((ZuDecimal{".10000000001"}.ndp() == 11));
  ZuCheck((ZuDecimal{".0000000001"}.ndp() == 10));
  ZuCheck((ZuDecimal{".100000001"}.ndp() == 9));
  ZuCheck((ZuDecimal{".00000001"}.ndp() == 8));
  ZuCheck((ZuDecimal{".1000001"}.ndp() == 7));
  ZuCheck((ZuDecimal{".000001"}.ndp() == 6));
  ZuCheck((ZuDecimal{".10001"}.ndp() == 5));
  ZuCheck((ZuDecimal{".0001"}.ndp() == 4));
  ZuCheck((ZuDecimal{".101"}.ndp() == 3));
  ZuCheck((ZuDecimal{".01"}.ndp() == 2));
  ZuCheck((ZuDecimal{".1"}.ndp() == 1));
  ZuCheck((ZuDecimal{"0"}.ndp() == 0));
  ZuCheck((ZuDecimal{"1"}.ndp() == 0));
  ZuCheck((ZuDecimal{"100000000000000000"}.ndp() == 0));

  {
    ZuPun<zu_decimal, ZuDecimal> u;
    zu_decimal l_, r_;
    zu_decimal_in(&u.in, "42.01");
    ZuCheck(((ZuCArray<40>{} << u.out) == "42.01"));
    ZuCheck((!zu_decimal_cmp(&u.in, &u.in)));
    zu_decimal_in(&l_, "42");
    zu_decimal_in(&r_, "42.010000000000000001");
    ZuCheck((zu_decimal_cmp(&l_, &u.in) < 0));
    ZuCheck((zu_decimal_cmp(&u.in, &r_) < 0));
    zu_decimal_add(&u.in, &l_, &r_);
    ZuCheck(((ZuCArray<40>{} << u.out) == "84.010000000000000001"));
    zu_decimal_sub(&u.in, &u.in, &l_);
    ZuCheck((!zu_decimal_cmp(&u.in, &r_)));
    zu_decimal_mul(&u.in, &l_, &r_);
    ZuCheck(((ZuCArray<40>{} << u.out) == "1764.420000000000000042"));
    char buf[40] = { 0 };
    zu_decimal_out(buf, 39, &u.in);
    // ZuCSpan(buf) would span the entire buffer, not compute strlen
    ZuCheck(ZuCSpan(&buf[0]) == "1764.420000000000000042", log_(buf));
    zu_decimal_div(&u.in, &u.in, &r_);
    ZuCheck(((ZuCArray<40>{} << u.out) == "42"));
  }
  {
    ZuDecimal d;
    ZuCheck(d.scan("0") == 1);
  }
  {
    auto d = ZuDecimal::eov("42.5junk");
    ZuCheck(d.p<0>() == 4);
    ZuCheck(d.p<1>() == ZuDecimal{"42.5"});
    auto f = ZuDecimal::eov("junk");
    ZuCheck(f.p<0>() < 0);
    ZuCheck(!*f.p<1>());
    auto nan = ZuDecimal::eov("nanjunk");
    ZuCheck(nan.p<0>() == 3);
    ZuCheck(!*nan.p<1>());

  }
  {
    ZuDecimal d;
    ZuDecimal e = -d;
    ZuCheck(!*e);
  }
  {
    ZuDecimal d{"10000000000000000000"};
    ZuDecimal e{"-0.1"};
    d /= e; // overflow
    ZuCheck(!*d);
  }
}

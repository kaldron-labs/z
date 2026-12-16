//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZuDecimal - C API

#include <string.h>

#include <zof/ZuDecimal.hh>
#include <zof/ZuTuple.hh>
#include <zof/Zu_ntoa.hh>

#include <zof/zu_decimal.h>

static_assert(zu_decimal_minimum() == ZuDecimal::minimum());
static_assert(zu_decimal_maximum() == ZuDecimal::maximum());
static_assert(zu_decimal_null() == ZuDecimal::null());

int zu_decimal_in(zu_decimal *v_, const char *s)
{
  ZuDecimal v;
  auto n = v.scan(s);
  v_->value = v.value;
  return n;
}
unsigned zu_decimal_out_len(const zu_decimal *v_)
{
  ZuDecimal v{ZuDecimal::Unscaled{v_->value}};
  if (ZuUnlikely(!ZuDecimal::valid(v.value))) return sizeof("nan");
  auto integral = v.floor();
  auto magnitude = uint128_t(integral < 0 ? -integral : integral);
  auto digits = Zu_ntoa::Log10<sizeof(magnitude)>::log(magnitude);
  auto ndp = v.ndp();
  return 1 + (v.value < 0) + digits + (ndp ? 1 + ndp : 0);
}

char *zu_decimal_out(char *s, unsigned n, const zu_decimal *v_)
{
  ZuDecimal v{ZuDecimal::Unscaled{v_->value}};
  if (ZuUnlikely(!ZuDecimal::valid(v.value))) {
    if (n < sizeof("nan")) return nullptr;
    memcpy(s, "nan", sizeof("nan"));
    return s + sizeof("nan") - 1;
  }
  auto integral = v.floor();
  auto magnitude = uint128_t(integral < 0 ? -integral : integral);
  auto digits = Zu_ntoa::Log10<sizeof(magnitude)>::log(magnitude);
  auto [ndp, fraction] = v.ndp<ZuTuple<unsigned, uint64_t>>();
  bool negative = v.value < 0;
  if (n < 1 + unsigned(negative) + digits + (ndp ? 1 + ndp : 0))
    return nullptr;
  if (negative) *s++ = '-';
  Zu_ntoa::Base10_print(magnitude, digits, s);
  s += digits;
  if (ndp) {
    *s++ = '.';
    Zu_ntoa::Base10_print(fraction, ndp, s);
    s += ndp;
  }
  *s = 0;
  return s;
}

int128_t zu_decimal_to_int(const zu_decimal *v_)
{
  ZuDecimal v{ZuDecimal::Unscaled{v_->value}};
  return v.floor();
}

zu_decimal *zu_decimal_from_int(zu_decimal *v_, int128_t i)
{
  ZuDecimal v{i};
  v_->value = v.value;
  return v_;
}

double zu_decimal_to_double(const zu_decimal *v_)
{
  ZuDecimal v{ZuDecimal::Unscaled{v_->value}};
  return v.as_fp();
}

zu_decimal *zu_decimal_from_double(zu_decimal *v_, double d)
{
  ZuDecimal v{d};
  v_->value = v.value;
  return v_;
}

int128_t zu_decimal_round(const zu_decimal *v_)
{
  ZuDecimal v{ZuDecimal::Unscaled{v_->value}};
  return v.round();
}

int zu_decimal_cmp(const zu_decimal *l_, const zu_decimal *r_)
{
  ZuDecimal l{ZuDecimal::Unscaled{l_->value}};
  ZuDecimal r{ZuDecimal::Unscaled{r_->value}};
  return l.cmp(r);
}

uint32_t zu_decimal_hash(const zu_decimal *v_)
{
  ZuDecimal v{ZuDecimal::Unscaled{v_->value}};
  return v.hash();
}

zu_decimal *zu_decimal_neg(zu_decimal *v_, const zu_decimal *p_)
{
  ZuDecimal p{ZuDecimal::Unscaled{p_->value}};
  ZuDecimal v = -p;
  v_->value = v.value;
  return v_;
}

zu_decimal *zu_decimal_add(
    zu_decimal *v_, const zu_decimal *l_, const zu_decimal *r_)
{
  ZuDecimal l{ZuDecimal::Unscaled{l_->value}};
  ZuDecimal r{ZuDecimal::Unscaled{r_->value}};
  ZuDecimal v = l + r;
  v_->value = v.value;
  return v_;
}
zu_decimal *zu_decimal_sub(
    zu_decimal *v_, const zu_decimal *l_, const zu_decimal *r_)
{
  ZuDecimal l{ZuDecimal::Unscaled{l_->value}};
  ZuDecimal r{ZuDecimal::Unscaled{r_->value}};
  ZuDecimal v = l - r;
  v_->value = v.value;
  return v_;
}
zu_decimal *zu_decimal_mul(
    zu_decimal *v_, const zu_decimal *l_, const zu_decimal *r_)
{
  ZuDecimal l{ZuDecimal::Unscaled{l_->value}};
  ZuDecimal r{ZuDecimal::Unscaled{r_->value}};
  ZuDecimal v = l * r;
  v_->value = v.value;
  return v_;
}
zu_decimal *zu_decimal_div(
    zu_decimal *v_, const zu_decimal *l_, const zu_decimal *r_)
{
  ZuDecimal l{ZuDecimal::Unscaled{l_->value}};
  ZuDecimal r{ZuDecimal::Unscaled{r_->value}};
  ZuDecimal v = l / r;
  v_->value = v.value;
  return v_;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// 128bit decimal fixed point with 38 digits and constant 10^18 scaling
// - 20 integer digits and 18 fractional digits (i.e. 18 decimal places)

#ifndef ZuDecimal_HH
#define ZuDecimal_HH

#ifndef ZuLib_HH
#include <zof/ZuLib.hh>
#endif

#include <zof/ZuInt.hh>
#include <zof/ZuIntrin.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuDecimalFn.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuFmt.hh>
#include <zof/ZuTuple.hh>
#include <zof/Zu_aton.hh>
#include <zof/Zu_ntoa.hh>

template <typename Fmt> struct ZuDecimalFmt;	// internal
class ZuDecimalVFmt;				// ''

struct ZuDecimal {
  using ldouble = long double;

  template <unsigned N> using Pow10 = ZuDecimalFn::Pow10<N>;

  // null() is the sentinel value equivalent to NaN

  static constexpr const int128_t minimum() { return reset() + 1; }
  static constexpr const int128_t maximum() { return -minimum(); }
  static constexpr const int128_t reset()   { return -int128_t(Pow10<38U>{}); }
  static constexpr const int128_t null()    { return int128_t(1)<<127; }
  static constexpr const uint64_t scale()   { return Pow10<18U>{}; } // 10^18
  static constexpr const ldouble scale_fp() { // 10^18 as long double
    return 1000000000000000000.0L;
  }

  int128_t	value; // @z{suppress: struct_field_order}

  constexpr ZuDecimal() noexcept : value{null()} { }
  constexpr ZuDecimal(const ZuDecimal &v) noexcept : value{v.value} { }
  constexpr ZuDecimal &operator =(const ZuDecimal &v) noexcept {
    value = v.value;
    return *this;
  }
  constexpr ZuDecimal(ZuDecimal &&v) noexcept : value{v.value} { }
  constexpr ZuDecimal &operator =(ZuDecimal &&v) noexcept {
    value = v.value;
    return *this;
  }
  constexpr ~ZuDecimal() noexcept { }

  struct Unscaled { int128_t v; };

  constexpr ZuDecimal(Unscaled unscaled) noexcept : value{unscaled.v} { }

  template <typename V, ZuMatchIntegral<V, int> = 0>
  constexpr ZuDecimal(V v) noexcept : ZuDecimal{v, 0} { }

  template <typename V, ZuMatchFloatingPoint<V, int> = 0>
  constexpr ZuDecimal(V v) noexcept : value{null()} {
    // The comparisons also reject infinity and NaN before integer conversion.
    constexpr ldouble limit = 100000000000000000000.0L;
    if (ZuUnlikely(!(v > -limit && v < limit))) return;
    auto raw = int128_t(ldouble(v) * scale_fp());
    if (valid(raw)) value = raw;
  }

  template <typename V, ZuMatchIntegral<V, int> = 0>
  constexpr ZuDecimal(V v, unsigned ndp) noexcept : value{null()} {
    if constexpr (ZuTraits<V>::IsSigned)
      value = fromScaled(int128_t(v), ndp).value;
    else
      value = importScaled(uint128_t(v), ndp, false);
  }

  static constexpr bool valid(int128_t raw) {
    return raw >= minimum() && raw <= maximum();
  }

  // Scale is the number of fractional digits and may be negative.
  static constexpr ZuDecimal fromScaled(int128_t mantissa, int128_t sourceScale) {
    if (ZuUnlikely(mantissa == null())) return {};
    bool negative = mantissa < 0;
    return Unscaled{importScaled(
      uint128_t(negative ? -mantissa : mantissa), sourceScale, negative)};
  }

  // Return null on overflow or loss of precision.
  constexpr int128_t toScaled(int128_t targetScale) const {
    if (ZuUnlikely(!valid(value))) return null();
    if (!value || targetScale == 18) return value;
    if (targetScale < 18) {
      if (targetScale < -20) return null();
      auto factor = int128_t(ZuDecimalFn::pow10_128(unsigned(18 - targetScale)));
      if (value % factor) return null();
      return value/factor;
    }
    if (targetScale > 56) return null();
    auto factor = int128_t(ZuDecimalFn::pow10_128(unsigned(targetScale - 18)));
    if (value > ZuCmp<int128_t>::maximum()/factor ||
	value < ZuCmp<int128_t>::minimum()/factor) return null();
    return value * factor;
  }

  constexpr int128_t adjust(unsigned ndp) const {
    if (ZuUnlikely(!valid(value))) return null();
    if (ndp >= 18) return toScaled(ndp);
    return value/ZuDecimalFn::pow10_64(18 - ndp);
  }

private:
  static constexpr int128_t importScaled(
      uint128_t magnitude, int128_t sourceScale, bool negative) {
    if (!magnitude) return 0;
    if (sourceScale < 18) {
      if (sourceScale < -20) return null();
      auto factor = ZuDecimalFn::pow10_128(unsigned(18 - sourceScale));
      if (magnitude > uint128_t(maximum())/factor) return null();
      magnitude *= factor;
    } else if (sourceScale > 18) {
      if (sourceScale > 56) return null();
      auto factor = ZuDecimalFn::pow10_128(unsigned(sourceScale - 18));
      if (magnitude % factor) return null();
      magnitude /= factor;
    }
    if (magnitude > uint128_t(maximum())) return null();
    return negative ? -int128_t(magnitude) : int128_t(magnitude);
  }

public:
  constexpr ZuDecimal operator -() const {
    if (ZuUnlikely(!valid(value))) return {};
    return ZuDecimal{Unscaled{-value}};
  }

  constexpr ZuDecimal operator +(const ZuDecimal &v) const {
    if (ZuUnlikely(!valid(value) || !valid(v.value)))
      return ZuDecimal{Unscaled{null()}};
    int128_t result;
    if (ZuIntrin::add(value, v.value, &result) ||
	!valid(result))
      return ZuDecimal{Unscaled{null()}};
    return ZuDecimal{Unscaled{result}};
  }
  constexpr ZuDecimal &operator +=(const ZuDecimal &v) {
    if (ZuUnlikely(!valid(value) || !valid(v.value)))
      value = null();
    else if (ZuIntrin::add(value, v.value, &value) ||
	!valid(value))
      value = null();
    return *this;
  }

  constexpr ZuDecimal operator -(const ZuDecimal &v) const {
    if (ZuUnlikely(!valid(value) || !valid(v.value)))
      return ZuDecimal{Unscaled{null()}};
    int128_t result;
    if (ZuIntrin::sub(value, v.value, &result) ||
	!valid(result))
      return ZuDecimal{Unscaled{null()}};
    return ZuDecimal{Unscaled{result}};
  }
  constexpr ZuDecimal &operator -=(const ZuDecimal &v) {
    if (ZuUnlikely(!valid(value) || !valid(v.value)))
      value = null();
    else if (ZuIntrin::sub(value, v.value, &value) ||
	!valid(value))
      value = null();
    return *this;
  }

  // mul and div functions based on reference code (BSD licensed) at:
  // https://www.codeproject.com/Tips/618570/UInt-Multiplication-Squaring
  // (which in turn is based on Hacker's Delight)

  // h:l = u * v
  static void mul128by128(
      uint128_t u, uint128_t v,
      uint128_t &h, uint128_t &l) {
    uint128_t u1 = uint64_t(u);
    uint128_t v1 = uint64_t(v);
    uint128_t t = (u1 *v1);
    uint128_t w3 = uint64_t(t);
    uint128_t k = (t>>64);

    u >>= 64;
    t = (u *v1) + k;
    k = uint64_t(t);
    uint128_t w1 = (t>>64);

    v >>= 64;
    t = (u1 *v) + k;
    k = (t>>64);

    h = (u *v) + w1 + k;
    l = (t<<64) + w3;
  }

  // same as mul128by128, but constant multiplier 10^18
  // h:l = u * 10^18;
  static void mul128scale(
      uint128_t u,
      uint128_t &h, uint128_t &l) {
    uint128_t u1 = uint64_t(u);
    const uint128_t v1 = scale();
    uint128_t t = (u1 *v1);
    uint128_t w3 = uint64_t(t);
    uint128_t k = (t>>64);

    u >>= 64;

    t = u * v1 + k;
    k = uint64_t(t);

    h = (t>>64) + (k>>64);
    l = (k<<64) + w3;
  }

  // q = u1:u0 / v
  static void div256by128(
      const uint128_t u1, const uint128_t u0, uint128_t v,
      uint128_t &q) {// , uint128_t &r)
    const uint128_t b = ((uint128_t)1)<<64;
    uint128_t un1, un0, vn1, vn0, q1, q0, un128, un21, un10, rhat, left, right;
    size_t s;

    if (!v)
      s = 0;
    else if (v < b)
      s = ZuIntrin::clz(uint64_t(v)) + 64;
    else
      s = ZuIntrin::clz(uint64_t(v>>64));
    v <<= s;
    vn0 = uint64_t(v);
    vn1 = v>>64;

    if (s > 0) {
      un128 = (u1<<s) | (u0>>(128 - s));
      un10 = u0<<s;
    } else {
      un128 = u1;
      un10 = u0;
    }

    un1 = un10>>64;
    un0 = uint64_t(un10);

    q1 = un128 / vn1;
    rhat = un128 % vn1;

    left = q1 * vn0;
    right = (rhat<<64) + un1;

  loop1:
    if ((q1 >= b) || (left > right)) {
      --q1;
      rhat += vn1;
      if (rhat < b) {
	left -= vn0;
	right = (rhat<<64) | un1;
	goto loop1;
      }
    }

    un21 = (un128<<64) + (un1 - (q1 *v));

    q0 = un21 / vn1;
    rhat = un21 % vn1;

    left = q0 * vn0;
    right = (rhat<<64) | un0;

  loop2:
    if ((q0 >= b) || (left > right)) {
      --q0;
      rhat += vn1;
      if (rhat < b) {
	left -= vn0;
	right = (rhat<<64) | un0;
	goto loop2;
      }
    }

    // r = ((un21<<64) + (un0 - (q0 *v)))>>s;
    q = (q1<<64) | q0;
  }

  // same as div256by128, but constant divisor 10^18, no remainder
  // q = u1:u0 * 10^-18
  static uint128_t div256scale(const uint128_t u1, const uint128_t u0) {
    const uint128_t b = ((uint128_t)1)<<64;
    const uint128_t v = ((uint128_t)scale())<<68;

    uint128_t un1, un0, vn1, vn0, q1, q0, un128, un21, un10, rhat, left, right;

    vn0 = uint64_t(v);
    vn1 = v>>64;

    un128 = (u1<<68) | (u0>>60);
    un10 = u0<<68;

    un1 = un10>>64;
    un0 = uint64_t(un10);

    q1 = un128 / vn1;
    rhat = un128 % vn1;

    left = q1 * vn0;
    right = (rhat<<64) + un1;

  loop1:
    if ((q1 >= b) || (left > right)) {
      --q1;
      rhat += vn1;
      if (rhat < b) {
	left -= vn0;
	right = (rhat<<64) | un1;
	goto loop1;
      }
    }

    un21 = (un128<<64) + (un1 - (q1 *v));

    q0 = un21 / vn1;
    rhat = un21 % vn1;

    left = q0 * vn0;
    right = (rhat<<64) | un0;

  loop2:
    if ((q0 >= b) || (left > right)) {
      --q0;
      rhat += vn1;
      if (rhat < b) {
	left -= vn0;
	right = (rhat<<64) | un0;
	goto loop2;
      }
    }

    // r = ((un21<<64) + (un0 - (q0 *v)))>>s;
    return (q1<<64) | q0;
  }

  static int128_t mul(int128_t u_, int128_t v_) {
    bool negative = u_ < 0;
    if (negative) u_ = -u_;
    if (v_ < 0) negative = !negative, v_ = -v_;

    uint128_t u = u_, v = v_;

    uint128_t h, l;

    mul128by128(u, v, h, l);

    if (h >= scale()) return null(); // overflow

    u = div256scale(h, l);

    if (u > uint128_t(maximum())) return null(); // overflow

    if (negative) return -int128_t(u);
    return u;
  }

  static int128_t div(int128_t u_, int128_t v_) {
    bool negative = u_ < 0;
    if (negative) u_ = -u_;
    if (v_ < 0) negative = !negative, v_ = -v_;

    uint128_t u = u_, v = v_;

    uint128_t h, l;

    mul128scale(u, h, l);

    if (h >= v) return null(); // overflow

    div256by128(h, l, v, u);

    if (u > uint128_t(maximum())) return null(); // overflow

    if (negative) return -int128_t(u);
    return u;
  }

public:
  constexpr ZuDecimal operator *(const ZuDecimal &v) const {
    if (ZuUnlikely(!valid(value) || !valid(v.value)))
      return ZuDecimal{Unscaled{null()}};
    return ZuDecimal{Unscaled{mul(value, v.value)}};
  }

  ZuDecimal &operator *=(const ZuDecimal &v) {
    if (ZuUnlikely(!valid(value) || !valid(v.value)))
      value = null();
    else
      value = mul(value, v.value);
    return *this;
  }

  constexpr ZuDecimal operator /(const ZuDecimal &v) const {
    if (ZuUnlikely(!valid(value) || !valid(v.value) || !v.value))
      return ZuDecimal{Unscaled{null()}};
    return ZuDecimal{Unscaled{div(value, v.value)}};
  }
  ZuDecimal &operator /=(const ZuDecimal &v) {
    if (ZuUnlikely(!valid(value) || !valid(v.value) || !v.value))
      value = null();
    else
      value = div(value, v.value);
    return *this;
  }

  template <typename S, ZuMatchString<S, int> = 0>
  ZuDecimal(const S &s) {
    scan(s);
  }

  int scan(ZuCSpan s) {
    auto r = eov(s);
    *this = r.p<1>();
    return r.p<0>();
  }
  static ZuTuple<int, ZuDecimal> eov(ZuCSpan s) {
    ZuDecimal v;
    unsigned int m = 0;
    if (ZuUnlikely(!s)) goto null;
    if (ZuUnlikely(s.length() >= 3 &&
	  s[0] == 'n' && s[1] == 'a' && s[2] == 'n')) {
      return {3, v};
    }
    {
      bool negative = s[0] == '-';
      if (ZuUnlikely(negative)) {
	s.offset(1), ++m;
	if (ZuUnlikely(!s)) goto null;
      }
      while (s[0] == '0') {
	s.offset(1), ++m;
	if (!s) goto zero;
      }
      uint128_t iv = 0;
      uint64_t fv = 0;
      unsigned n = s.length();
      if (ZuUnlikely(s[0] == '.')) {
	++m;
	if (ZuUnlikely(n == 1)) goto zero;
	goto frac;
      }
      n = Zu_atou(iv, s.data(), n > 20 ? 21 : n);
      if (ZuUnlikely(!n)) goto null;
      if (ZuUnlikely(n > 20)) goto null; // overflow
      s.offset(n), m += n;
      if ((n = s.length()) > 1 && s[0] == '.') {
	++m;
  frac:
	if (--n > 18) n = 18;
	n = Zu_atou(fv, &s[1], n);
	m += n;
	if (fv && n < 18)
	  fv *= ZuDecimalFn::pow10_64(18 - n);
      }
      auto magnitude = iv * scale() + fv;
      v.value = negative ? -int128_t(magnitude) : int128_t(magnitude);
    }
    return {int(m), v};
  zero:
    v.value = 0;
    return {int(m), v};
  null:
    return {-1, ZuDecimal{}};
  }

  // convert to floating point
  ldouble as_fp() const {
    if (ZuUnlikely(!valid(value))) return ZuFP<ldouble>::nan();
    return ldouble(value) / scale_fp();
  }

  // comparisons (note that null() is more negative than minimum())
  constexpr int cmp(const ZuDecimal &v) const {
    return (value > v.value) - (value < v.value);
  }

  template <typename L, typename R, ZuDecimal * = nullptr,
    ZuIfT<ZuIsSame<L, ZuDecimal>{}, int> = 0>
  friend constexpr bool
  operator ==(const L &l, const R &r) {
    if constexpr (bool(ZuIsSame<L, ZuDecimal>{}) && bool(ZuIsSame<R, ZuDecimal>{})) {
      return l.value == r.value;
    } else {
      return l.value == ZuDecimal{r}.value;
    }
  }
  template <typename L, typename R, ZuDecimal * = nullptr,
    ZuIfT<ZuIsSame<L, ZuDecimal>{}, int> = 0>
  friend constexpr bool
  operator <(const L &l, const R &r) {
    if constexpr (bool(ZuIsSame<L, ZuDecimal>{}) && bool(ZuIsSame<R, ZuDecimal>{})) {
      return l.value < r.value;
    } else {
      return l.value < ZuDecimal{r}.value;
    }
  }
  template <typename L, typename R, ZuDecimal * = nullptr,
    ZuIfT<ZuIsSame<L, ZuDecimal>{}, int> = 0>
  friend constexpr int
  operator <=>(const L &l, const R &r) {
    if constexpr (bool(ZuIsSame<L, ZuDecimal>{}) && bool(ZuIsSame<R, ZuDecimal>{})) {
      return l.cmp(r);
    } else {
      return l.cmp(ZuDecimal{r});
    }
  }

  // ! is zero, unary * is !null
  bool operator !() const { return !value; }
  ZuOpBool

  constexpr bool operator *() const {
    return value != null(); // disabled due to compiler bug
    // int128_t v = value - null();
    // return bool(uint64_t(v>>64) | uint64_t(v));
  }

  // hash
  uint32_t hash() const {
    return ZuHash<int128_t>::hash(value);
  }

  constexpr int128_t floor() const {
    if (ZuUnlikely(!valid(value))) return null();
    return value/scale();
  }
  constexpr uint64_t frac() const {
    if (ZuUnlikely(!valid(value))) return 0;
    auto remainder = value % scale();
    return uint64_t(remainder < 0 ? -remainder : remainder);
  }
  constexpr int128_t round() const {
    if (ZuUnlikely(!valid(value))) return null();
    auto integral = value/scale();
    if (frac() < scale()/2) return integral;
    return integral + (value < 0 ? -1 : 1);
  }

  template <typename R = unsigned>
  constexpr R ndp() const {
    return ZuDecimalFn::ndp<R>(frac());
  }

  template <typename S> void print(S &s) const;

  template <typename Fmt> ZuDecimalFmt<Fmt> fmt() const;
  template <bool Upper = false, typename Fmt = ZuFmt::Default>
  ZuDecimalFmt<ZuFmt::Hex<Upper, Fmt>> hex() const;
  template <
    int NDP = -ZuFmt::Default::NDP_,
    char Trim = '\0',
    typename Fmt = ZuFmt::Default>
  ZuDecimalFmt<ZuFmt::FP<NDP, Trim, Fmt>> fp() const;

  ZuDecimalVFmt vfmt() const;
  template <typename VFmt>
  ZuDecimalVFmt vfmt(VFmt &&) const;

  // traits
  struct Traits : public ZuBaseTraits<ZuDecimal> {
    enum { IsReal = 1, IsSigned = 1 };
  };
  friend Traits ZuTraitsType(ZuDecimal *);

  // printing
  friend ZuPrintFn ZuPrintType(ZuDecimal *);
};
namespace ZuDecimal_ {
  template <typename S>
  void printFraction(S &s, uint64_t fraction, int ndp, char trim) {
    bool fixed = ndp >= 0;
    unsigned digits = unsigned(fixed ? ndp : -ndp);
    if (digits > 18) digits = 18;
    if (!digits) return;
    fraction /= ZuDecimalFn::pow10_64(18 - digits);
    if (!fixed && !fraction) return;
    char buf[18];
    if (fixed)
      Zu_ntoa::Base10_print(fraction, digits, buf);
    else if (trim)
      Zu_ntoa::Base10_print_frac(fraction, digits, digits, trim, buf);
    else
      digits = Zu_ntoa::Base10_print_frac_truncate(fraction, digits, digits, buf);
    s << '.' << ZuCSpan{buf, digits};
  }
}

template <typename Fmt> struct ZuDecimalFmt {
  const ZuDecimal	&decimal;

  template <typename S> void print(S &s) const {
    if (ZuUnlikely(!ZuDecimal::valid(decimal.value))) { s << "nan"; return; }
    uint128_t iv;
    if (ZuUnlikely(decimal.value < 0)) {
      s << '-';
      iv = -decimal.value;
    } else
      iv = decimal.value;
    auto fv = uint64_t(iv % ZuDecimal::scale());
    iv /= ZuDecimal::scale();
    char buf[Zu_nprint<Fmt>::template ulen<uint128_t>()];
    s << ZuCSpan{buf, Zu_nprint<Fmt>::utoa(iv, buf)};
    ZuDecimal_::printFraction(s, fv, Fmt::NDP_, Fmt::Trim_);
  }

  friend ZuPrintFn ZuPrintType(ZuDecimalFmt *);
};
template <class Fmt>
inline ZuDecimalFmt<Fmt> ZuDecimal::fmt() const
{
  return ZuDecimalFmt<Fmt>{*this};
}
template <bool Upper, typename Fmt>
inline ZuDecimalFmt<ZuFmt::Hex<Upper, Fmt>> ZuDecimal::hex() const
{
  return ZuDecimalFmt<ZuFmt::Hex<Upper, Fmt>>{*this};
}
template <int NDP, char Trim, typename Fmt>
inline ZuDecimalFmt<ZuFmt::FP<NDP, Trim, Fmt>> ZuDecimal::fp() const
{
  return ZuDecimalFmt<ZuFmt::FP<NDP, Trim, Fmt>>{*this};
}
template <typename S> inline void ZuDecimal::print(S &s) const
{
  s << ZuDecimalFmt<ZuFmt::Default>{*this};
}
class ZuDecimalVFmt : public ZuVFmtWrapper<ZuDecimalVFmt> {
public:
  ZuDecimalVFmt(const ZuDecimal &decimal) : m_decimal{decimal} { }
  template <typename VFmt>
  ZuDecimalVFmt(const ZuDecimal &decimal, VFmt &&fmt) :
    ZuVFmtWrapper<ZuDecimalVFmt>{ZuFwd<VFmt>(fmt)}, m_decimal{decimal} { }

  template <typename S> void print(S &s) const {
    if (ZuUnlikely(!ZuDecimal::valid(m_decimal.value))) { s << "nan"; return; }
    uint128_t iv;
    if (ZuUnlikely(m_decimal.value < 0)) {
      s << '-';
      iv = -m_decimal.value;
    } else
      iv = m_decimal.value;
    auto fv = uint64_t(iv % ZuDecimal::scale());
    iv /= ZuDecimal::scale();
    char buf[ZuFmt::MaxWidth];
    s << ZuCSpan{buf, Zu_vprint::utoa(fmt, iv, buf)};
    ZuDecimal_::printFraction(s, fv, fmt.ndp(), fmt.trim());
  }

  friend ZuPrintFn ZuPrintType(ZuDecimalVFmt *);

private:
  const ZuDecimal	&m_decimal;
};

inline ZuDecimalVFmt ZuDecimal::vfmt() const {
  return ZuDecimalVFmt{*this};
}
template <typename VFmt>
inline ZuDecimalVFmt ZuDecimal::vfmt(VFmt &&fmt) const {
  return ZuDecimalVFmt{*this, ZuFwd<VFmt>(fmt)};
}

template <> struct ZuCmp<ZuDecimal> {
  template <typename L, typename R>
  static constexpr int cmp(const L &l, const R &r) { return l.cmp(r); }
  template <typename L, typename R>
  static constexpr bool equals(const L &l, const R &r) { return l == r; }
  template <typename L, typename R>
  static constexpr bool less(const L &l, const R &r) { return l < r; }
  static constexpr bool null(const ZuDecimal &v) { return !*v; }
  static constexpr ZuDecimal null() { return {}; }
  static constexpr ZuDecimal minimum() {
    return {ZuDecimal::Unscaled{ZuDecimal::minimum()}};
  }
  static constexpr ZuDecimal maximum() {
    return {ZuDecimal::Unscaled{ZuDecimal::maximum()}};
  }
};

#endif /* ZuDecimal_HH */

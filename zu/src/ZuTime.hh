//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// nanosecond precision time class
// - essentially a C++ equivalent of POSIX timespec
// - normalized nanoseconds are in [0, 1000000000); storage matches the kernel ABI
// - used indiscriminately for intervals, relative and absolute times
// - default construction is sentinel null; use ZuTime{0} for zero
// - operator * tests for sentinel null; operator bool tests for non-zero

#ifndef ZuTime_HH
#define ZuTime_HH

#ifndef ZuLib_HH
#include <zof/ZuLib.hh>
#endif

#include <time.h>

#include <zof/ZuInt.hh>
#include <zof/ZuIntrin.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuHash.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuTuple.hh>

#ifdef _WIN32
#define ZuTime_FT_Epoch	0x019db1ded53e8000ULL	// 00:00:00 Jan 1 1970
#endif

class ZuAPI alignas(uint64_t) ZuTime {
  using ldouble = long double;

public:
  struct Nano { int128_t v; };

  constexpr ZuTime() = default;

  constexpr ZuTime(const ZuTime &t) noexcept :
    m_sec{t.m_sec}, m_nsec{t.m_nsec} { }
  constexpr ZuTime &operator =(const ZuTime &t) noexcept {
    if (this == &t) return *this;
    m_sec = t.m_sec, m_nsec = t.m_nsec;
    return *this;
  }

  constexpr ~ZuTime() noexcept { }

  template <typename T, typename U = ZuStrip<T>>
  struct IsInt : public ZuBool<
      ZuIsSame<U, int32_t>{} ||
      ZuIsSame<U, uint32_t>{} ||
      ZuIsSame<U, int64_t>{} ||
      ZuIsSame<U, uint64_t>{} ||
      ZuIsSame<U, time_t>{}> { };
  template <typename T, typename R = void>
  using MatchInt = ZuIfT<IsInt<T>{}, R>;

  template <typename T, MatchInt<T, int> = 0>
  constexpr ZuTime(T v) noexcept : m_sec{v}, m_nsec{0} { }
  constexpr ZuTime(ldouble v) noexcept {
    if (ZuNull(v) ||
	v >= ldouble(ZuCmp<int64_t>::maximum()) ||
	v <= ldouble(ZuCmp<int64_t>::minimum())) {
      null();
    } else {
      m_sec = v;
      m_nsec = (v - ldouble(m_sec)) * 1000000000;
    }
  }
  constexpr ZuTime(const ZuDecimal &v) noexcept { *this = v; }
  constexpr ZuTime(int64_t t, int64_t n) noexcept : m_sec{t}, m_nsec{n} { }

  // Value types with signed 64-bit second and nanosecond accessors.
  template <typename T>
  using MatchTime = ZuIfT<
    ZuIsSame<decltype(ZuDeclVal<const T &>().sec()), int64_t>{} &&
    ZuIsSame<decltype(ZuDeclVal<const T &>().nsec()), int64_t>{}, int>;

  template <typename T, MatchTime<T> = 0>
  constexpr ZuTime(const T &t) noexcept : ZuTime{t.sec(), t.nsec()} { }
  template <typename T, MatchTime<T> = 0,
    typename = decltype(T{int64_t{}, int64_t{}})>
  constexpr operator T() const { return T{m_sec, m_nsec}; }

  constexpr ZuTime(Nano nano) noexcept :
    m_sec{int64_t(nano.v / 1000000000)},
    m_nsec{int64_t(nano.v % 1000000000)} { }

#ifndef _WIN32
  constexpr ZuTime(const timespec &t) noexcept :
    m_sec{int64_t(t.tv_sec)}, m_nsec{int64_t(t.tv_nsec)} { }
  constexpr ZuTime &operator =(const timespec &t) noexcept {
    if (ZuConstEval())
      ZuNew<ZuTime>(this, t);
    else
      new (this) ZuTime{t};
    return *this;
  }
  constexpr ZuTime(const timeval &t) noexcept :
    m_sec{int64_t(t.tv_sec)}, m_nsec{int64_t(t.tv_usec) * 1000} { }
  constexpr ZuTime &operator =(const timeval &t) noexcept {
    if (ZuConstEval())
      ZuNew<ZuTime>(this, t);
    else
      new (this) ZuTime{t};
    return *this;
  }
#else
  constexpr ZuTime(FILETIME f) noexcept {
    auto t = ZuPun<FILETIME, int64_t>(f).out;
    t -= ZuTime_FT_Epoch;
    m_sec = t / 10000000;
    m_nsec = (t % 10000000) * 100;
  }
  constexpr ZuTime &operator =(FILETIME t) noexcept {
    if (ZuConstEval())
      ZuNew<ZuTime>(this, t);
    else
      new (this) ZuTime{t};
    return *this;
  }
#endif

  template <typename S, ZuMatchString<S, int> = 0>
  ZuTime(const S &s) noexcept { scan(s); }

  constexpr void null() {
    m_sec = ZuCmp<int64_t>::null();
    m_nsec = 0;
  }

  constexpr int64_t as_time_t() const { return(m_sec); }
  constexpr ldouble as_fp() const {
    if (ZuUnlikely(!**this)) return ZuCmp<double>::null();
    return (ldouble(m_sec) * 1000000000 + m_nsec) / 1000000000;
  }
  constexpr ZuDecimal as_decimal() const {
    if (ZuUnlikely(!**this)) return {};
    return ZuDecimal{ZuDecimal::Unscaled{
      (int128_t(m_sec) * 1000000000 + m_nsec) * 1000000000}};
  }
#ifndef _WIN32
  timeval as_timeval() const {
    return timeval{m_sec, m_nsec / 1000};
  }
#else
  FILETIME as_FILETIME() const {
    return ZuPun<int64_t, FILETIME>(
      int64_t(m_sec) * 10000000 + m_nsec / 100 + ZuTime_FT_Epoch).out;
  }
#endif

  constexpr int64_t millisecs() const {
    return int64_t(m_sec) * 1000 + m_nsec / 1000000;
  }
  constexpr int64_t microsecs() const {
    return int64_t(m_sec) * 1000000 + m_nsec / 1000;
  }
  constexpr int128_t nanosecs() const {
    return int128_t(m_sec) * 1000000000 + m_nsec;
  }

  constexpr ZuTime &operator =(int64_t t) noexcept {
    m_sec = t;
    m_nsec = 0;
    return *this;
  }
  constexpr ZuTime &operator =(const ZuDecimal &d) noexcept {
    if (ZuUnlikely(!ZuDecimal::valid(d.value))) {
      null();
      return *this;
    }
    auto nanosecs = d.value/1000000000;
    auto sec = nanosecs/1000000000;
    auto nsec = nanosecs % 1000000000;
    if (nsec < 0) {
      --sec;
      nsec += 1000000000;
    }
    if (ZuUnlikely(sec < ZuCmp<int64_t>::minimum() || sec > ZuCmp<int64_t>::maximum()))
      null();
    else {
      m_sec = int64_t(sec);
      m_nsec = int64_t(nsec);
    }
    return *this;
  }

  constexpr void normalize() {
    if (m_nsec >= 1000000000) {
      m_nsec -= 1000000000;
      if (ZuIntrin::add(m_sec, 1, &m_sec)) null();
    } else if (m_nsec < 0) {
      m_nsec += 1000000000;
      if (ZuIntrin::sub(m_sec, 1, &m_sec))
	null();
      else if (ZuUnlikely(m_nsec < 0)) {
	m_nsec += 1000000000;
	if (ZuIntrin::sub(m_sec, 1, &m_sec)) null();
      }
    }
  }

  constexpr ZuTime operator -() const {
    ZuTime t = *this;
    t.normalize();
    if (ZuUnlikely(!*t)) return {};
    if (!t.m_nsec) return ZuTime{-t.m_sec};
    return ZuTime{-t.m_sec - 1, 1000000000 - t.m_nsec};
  }

  template <typename T, MatchInt<T, int> = 0>
  constexpr ZuTime operator +(T v) const {
    return ZuTime::operator +(ZuTime{v, 0});
  }
  constexpr ZuTime operator +(const ZuDecimal &d) const {
    return ZuTime::operator +(ZuTime{d});
  }
  constexpr ZuTime operator +(const ZuTime &t_) const {
    int64_t sec, nsec;
    if (ZuUnlikely(!**this || !*t_ ||
	ZuIntrin::add(m_sec, t_.m_sec, &sec) ||
	ZuIntrin::add(m_nsec, t_.m_nsec, &nsec)))
      return ZuTime{};
    ZuTime t{sec, nsec};
    t.normalize();
    return t;
  }
  template <typename T, MatchInt<T, int> = 0>
  constexpr ZuTime & operator +=(T v) {
    return ZuTime::operator +=(ZuTime{v, 0});
  }
  constexpr ZuTime &operator +=(const ZuDecimal &d) {
    return ZuTime::operator +=(ZuTime{d});
  }
  constexpr ZuTime &operator +=(const ZuTime &t_) {
    if (ZuUnlikely(!**this || !*t_ ||
	ZuIntrin::add(m_sec, t_.m_sec, &m_sec) ||
	ZuIntrin::add(m_nsec, t_.m_nsec, &m_nsec)))
      null();
    else
      normalize();
    return *this;
  }
  template <typename T, MatchInt<T, int> = 0>
  constexpr ZuTime operator -(T v) const {
    return ZuTime::operator -(ZuTime{v, 0});
  }
  constexpr ZuTime operator -(const ZuDecimal &d) const {
    return ZuTime::operator -(ZuTime{d});
  }
  constexpr ZuTime operator -(const ZuTime &t_) const {
    int64_t sec, nsec;
    if (ZuUnlikely(!**this || !*t_ ||
	ZuIntrin::sub(m_sec, t_.m_sec, &sec) ||
	ZuIntrin::sub(m_nsec, t_.m_nsec, &nsec)))
      return ZuTime{};
    ZuTime t{sec, nsec};
    t.normalize();
    return t;
  }
  template <typename T, MatchInt<T, int> = 0>
  constexpr ZuTime & operator -=(T v) {
    return ZuTime::operator -=(ZuTime{v, 0});
  }
  constexpr ZuTime &operator -=(const ZuDecimal &d) {
    return ZuTime::operator -=(ZuTime{d});
  }
  constexpr ZuTime &operator -=(const ZuTime &t_) {
    if (ZuUnlikely(!**this || !*t_ ||
	ZuIntrin::sub(m_sec, t_.m_sec, &m_sec) ||
	ZuIntrin::sub(m_nsec, t_.m_nsec, &m_nsec)))
      null();
    else
      normalize();
    return *this;
  }

  constexpr ZuTime operator *(const ZuDecimal &d) {
    return ZuTime{as_decimal() * d};
  }
  constexpr ZuTime &operator *=(const ZuDecimal &d) {
    return operator =(as_decimal() *d);
  }
  constexpr ZuTime operator /(const ZuDecimal &d) {
    return ZuTime{as_decimal() / d};
  }
  constexpr ZuTime &operator /=(const ZuDecimal &d) {
    return operator =(as_decimal() / d);
  }

  constexpr bool equals(const ZuTime &t) const {
    return m_sec == t.m_sec && m_nsec == t.m_nsec;
  }
  constexpr int cmp(const ZuTime &t) const {
    // note that ZuCmp<int64_t>::null() is the most negative value
    if (int i = ZuCompare(m_sec, t.m_sec)) return i;
    return ZuCompare(m_nsec, t.m_nsec);
  }

  template <typename L, typename R, ZuTime * = nullptr,
    ZuIfT<ZuIsSame<L, ZuTime>{}, int> = 0>
  friend constexpr bool
  operator ==(const L &l, const R &r) {
    if constexpr (bool(ZuIsSame<L, ZuTime>{}) && bool(ZuIsSame<R, ZuTime>{})) {
      return l.equals(r);
    } else {
      return l.equals(ZuTime{r});
    }
  }
  template <typename L, typename R, ZuTime * = nullptr,
    ZuIfT<ZuIsSame<L, ZuTime>{}, int> = 0>
  friend constexpr bool
  operator <(const L &l, const R &r) {
    if constexpr (bool(ZuIsSame<L, ZuTime>{}) && bool(ZuIsSame<R, ZuTime>{})) {
      return l.cmp(r) < 0;
    } else {
      return l.cmp(ZuTime{r}) < 0;
    }
  }
  template <typename L, typename R, ZuTime * = nullptr,
    ZuIfT<ZuIsSame<L, ZuTime>{}, int> = 0>
  friend constexpr int
  operator <=>(const L &l, const R &r) {
    if constexpr (bool(ZuIsSame<L, ZuTime>{}) && bool(ZuIsSame<R, ZuTime>{})) {
      return l.cmp(r);
    } else {
      return l.cmp(ZuTime{r});
    }
  }

  constexpr bool operator *() const { return !ZuNull(m_sec); }
  constexpr bool operator !() const { return !m_sec && !m_nsec; }
  constexpr operator bool() const { return m_sec || m_nsec; }

  int64_t sec() const { return m_sec; }
  int64_t &sec() { return m_sec; }
  int64_t nsec() const { return m_nsec; }
  int64_t &nsec() { return m_nsec; }

  uint32_t hash() const {
    return ZuHash<int64_t>::hash(m_sec) ^ ZuHash<int64_t>::hash(m_nsec);
  }

  // CSV format scan/print
  int scan(ZuCSpan);
  static ZuTuple<int, ZuTime> eov(ZuCSpan);

  void ymdhmsn(
    int &year, int &month, int &day,
    int &hour, int &minute, int &sec, int64_t &nsec) const
  {
    {
      int julian;
      int i, j, l, n;

      julian = static_cast<int>((m_sec / 86400) + 2440588);
      sec = static_cast<int>(m_sec % 86400);

      l = julian + 68569;
      n = (l<<2) / 146097;
      l = l - ((146097 * n + 3)>>2);
      i = (4000 * (l + 1)) / 1461001;
      l = l - ((1461 *i)>>2) + 31;
      j = (80 *l) / 2447;
      day = l - (2447 *j) / 80;
      l = j / 11;
      month = j + 2 - 12 * l;
      year = (100 * (n - 49) + i + l);
      hour = sec / 3600, sec %= 3600,
      minute = sec / 60, sec %= 60;
    }
    nsec = m_nsec;
  }

  template <typename S> void print(S &s) const {
    if (ZuUnlikely(!**this)) return;
    int year, month, day, hour, minute, sec;
    int64_t nsec;
    ymdhmsn(year, month, day, hour, minute, sec, nsec);
    if (year < 0) { s << '-'; year = -year; }
    s <<
      ZuBoxed(year).fmt<ZuFmt::Right<4>>() << '/' <<
      ZuBoxed(month).fmt<ZuFmt::Right<2>>() << '/' <<
      ZuBoxed(day).fmt<ZuFmt::Right<2>>() << ' ' <<
      ZuBoxed(hour).fmt<ZuFmt::Right<2>>() << ':' <<
      ZuBoxed(minute).fmt<ZuFmt::Right<2>>() << ':' <<
      ZuBoxed(sec).fmt<ZuFmt::Right<2>>() << '.' <<
      ZuBoxed(nsec).fmt<ZuFmt::Frac<9, 9>>();
  }
  friend ZuPrintFn ZuPrintType(ZuTime *);

  // print as interval
  struct Interval {
    const ZuTime &time;
    template <typename S> void print(S &s) const {
      if (!time) return;
      s << ZuBoxed(time.m_sec) << '.' <<
	ZuBoxed(time.m_nsec).fmt<ZuFmt::Frac<9, 9>>();
    }
    friend ZuPrintFn ZuPrintType(Interval *);
  };
  Interval interval() const { return {*this}; }

  // traits
  struct Traits : public ZuBaseTraits<ZuTime> { enum { IsPOD = 1 }; };
  friend Traits ZuTraitsType(ZuTime *);

private:
  int64_t	m_sec = ZuCmp<int64_t>::null();
  int64_t	m_nsec = 0;
};

#endif /* ZuTime_HH */

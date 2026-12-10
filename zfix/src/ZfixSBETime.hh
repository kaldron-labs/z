//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// SBE decimal and calendar/time encodings with exact wire-domain values

#ifndef ZfixSBETime_HH
#define ZfixSBETime_HH

#include <zof/ZfixFmtLib.hh>

#include <stdint.h>

#include <zof/ZuCmp.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuDecimalFn.hh>
#include <zof/ZuTime.hh>

#include <zof/ZfixSBE.hh>

namespace ZuFieldProp::SBE {
  template <int8_t> struct Exponent { };
}

namespace ZfixSBE {

namespace TimeUnit {
  enum { Second = 0, Millisecond = 3, Microsecond = 6, Nanosecond = 9, Wire = 255 };
}

namespace Detail {

template <auto> struct ScalarMember;
template <typename O, typename W, W O::*Member>
struct ScalarMember<Member> : public Scalar<W> {
  template <typename Wire> static bool load(Wire wire, O &out) {
    if (!fits<W>(wire)) return false;
    out.*Member = W(wire);
    return true;
  }
  template <typename Wire> static bool save(const O &in, Wire &wire) {
    if (!fits<Wire>(in.*Member)) return false;
    wire = Wire(in.*Member);
    return true;
  }
  static bool empty(const O &in) { return ZuCmp<W>::null(in.*Member); }
};

inline bool rescale(
  int128_t value, int scale, int128_t lo, int128_t hi, int128_t &out)
{
  if (value) {
    if (scale < -36 || scale > 36) return false;
    auto factor = int128_t(ZuDecimalFn::pow10_128(unsigned(scale < 0 ? -scale : scale)));
    if (scale < 0) {
      if (value % factor) return false;
      value /= factor;
    } else {
      if (value < lo/factor || value > hi/factor) return false;
      value *= factor;
    }
  }
  if (value < lo || value > hi) return false;
  out = value;
  return true;
}

inline bool toDecimal(int64_t mantissa, int exponent, ZuDecimal &out)
{
  int128_t raw;
  if (!rescale(mantissa, exponent + 18, ZuDecimal::minimum(), ZuDecimal::maximum(), raw))
    return false;
  out = ZuDecimal{ZuDecimal::Unscaled{raw}};
  return true;
}

} // Detail

struct Decimal {
  int64_t	mantissa = INT64_MIN;
  int8_t	exponent = INT8_MIN;

  friend Composite ZfixSBE_Fmt(Decimal *);

  bool toDecimal(ZuDecimal &out) const {
    if (mantissa == INT64_MIN) { out = ZuDecimal{}; return true; }
    return Detail::toDecimal(mantissa, exponent, out);
  }
};

ZfStruct(, (Decimal, SBE),
  (mantissa, (SBE::Null<INT64_MIN>),	Int64),
  (exponent, (SBE::NoNull),		Int8));

// Reusable SBE composites supply the same fields in custom renderings.
template <typename Facet> ZfFields_Decimal ZuFields_(Decimal *, Facet *);

template <typename M, int8_t Exponent_> struct FixedDecimal {
  using Mantissa = M;
  static_assert(ZuTraits<M>::IsIntegral && ZuTraits<M>::IsSigned && sizeof(M) <= 8);
  enum { Exponent = Exponent_ };

  M	mantissa = ZuCmp<M>::null();

  friend Detail::ScalarMember<&FixedDecimal::mantissa> ZfixSBE_Fmt(FixedDecimal *);

  bool toDecimal(ZuDecimal &out) const {
    if (ZuCmp<M>::null(mantissa)) { out = ZuDecimal{}; return true; }
    return Detail::toDecimal(mantissa, Exponent, out);
  }
};

template <int8_t Exponent> using Decimal32 = FixedDecimal<int32_t, Exponent>;
template <int8_t Exponent> using Decimal64 = FixedDecimal<int64_t, Exponent>;

// Use this mapping when the application requires a ZuDecimal. A use site may
// choose the signed mantissa width and constant exponent independently.
struct FixedPrice {
  ZuDecimal	value;

  struct Format : public Scalar<int64_t> {
    template <typename T, typename Facet, typename Props> struct Handler {
      enum { Exponent = Detail::getProp<Props, ZuFieldProp::SBE::Exponent, -2>() };

      template <typename W> static bool load(W wire, FixedPrice &out) {
	static_assert(ZuTraits<W>::IsIntegral && ZuTraits<W>::IsSigned && sizeof(W) <= 8);
	if (ZuCmp<W>::null(wire)) { out.value = ZuDecimal{}; return true; }
	return Detail::toDecimal(wire, Exponent, out.value);
      }
      template <typename W> static bool save(const FixedPrice &in, W &wire) {
	static_assert(ZuTraits<W>::IsIntegral && ZuTraits<W>::IsSigned && sizeof(W) <= 8);
	int128_t value = in.value.value;
	if (value < ZuDecimal::minimum() || value > ZuDecimal::maximum()) return false;
	int128_t raw;
	if (!Detail::rescale(value, -Exponent - 18,
	    ZuCmp<W>::minimum(), ZuCmp<W>::maximum(), raw)) return false;
	wire = W(raw);
	return true;
      }
      static bool empty(const FixedPrice &in) { return in.value.value == ZuDecimal::null(); }
    };
  };

  friend Format ZfixSBE_Fmt(FixedPrice *);
};

struct MonthYear {
  uint16_t	year = UINT16_MAX;
  uint8_t	month = 0;
  uint8_t	day = UINT8_MAX;
  uint8_t	week = UINT8_MAX;

  friend Composite ZfixSBE_Fmt(MonthYear *);
};

ZfStruct(, (MonthYear, SBE),
  (year, (SBE::Null<UINT16_MAX>),	UInt16),
  (month, ((Range<1, 12>)),		UInt8),
  (day, ((Range<1, 31>), SBE::Opt),	UInt8),
  (week, ((Range<1, 5>), SBE::Opt),	UInt8));

template <typename Facet> ZfFields_MonthYear ZuFields_(MonthYear *, Facet *);

namespace Detail {

inline bool toTime(uint64_t ticks, unsigned unit, int128_t epoch, ZuTime &out)
{
  if (ticks == UINT64_MAX) { out = ZuTime{}; return true; }
  if (unit > TimeUnit::Nanosecond || unit % 3) return false;
  auto scale = ZuDecimalFn::pow10_64(unit);
  int128_t sec = int128_t(ticks/scale) + epoch;
  if (sec <= INT64_MIN || sec > INT64_MAX) return false;
  out = ZuTime{int64_t(sec), int64_t(ticks % scale * (1000000000U/scale))};
  return true;
}

struct Clock {
  uint64_t	time = UINT64_MAX;
  uint8_t	unit = TimeUnit::Nanosecond;
};

struct ZonedClock {
  uint64_t	time = UINT64_MAX;
  uint8_t	unit = TimeUnit::Nanosecond;
  int8_t	timezoneHour = 0;
  uint8_t	timezoneMinute = 0;
};

ZfStruct(, (Clock, SBE),
  (time, (SBE::Null<UINT64_MAX>),	UInt64),
  (unit, ((Range<0, 9>)),		UInt8));

ZfStruct(, (ZonedClock, SBE),
  (time, (SBE::Null<UINT64_MAX>),	UInt64),
  (unit, ((Range<0, 9>)),		UInt8),
  (timezoneHour, ((Range<-12, 14>)),	Int8),
  (timezoneMinute, ((Range<0, 59>)),	UInt8));

template <typename F, unsigned Unit> struct ClockUnit : public F {
  using Props = ZuTypeConcat<typename F::Props, ZfProps<SBE::Constant<Unit>>>;
};

template <unsigned Unit, typename T, typename U, typename ...Zone>
using ClockFields = ZuTypeList<T, ZuIf<Unit == TimeUnit::Wire, U, ClockUnit<U, Unit>>, Zone...>;

} // Detail

// Epoch is the declared epoch in seconds relative to the Unix epoch.
// A declared constant time unit consumes zero octets.
template <bool Date, unsigned Unit_, int64_t Epoch_>
struct UTCTime : public Detail::Clock {
  using TimeField = Detail::ZfField_Clock_time;
  using UnitField = Detail::ZfField_Clock_unit;

  enum { Unit = Unit_ };
  static_assert(Unit == TimeUnit::Wire || (Unit <= TimeUnit::Nanosecond && Unit % 3 == 0));
  static constexpr int64_t Epoch = Epoch_;

  UTCTime() : Detail::Clock{UINT64_MAX, defaultUnit()} { }
  explicit UTCTime(uint64_t time, uint8_t unit = defaultUnit()) :
    Detail::Clock{time, unit} { }

  friend Composite ZfixSBE_Fmt(UTCTime *);
  template <typename Facet>
  friend Detail::ClockFields<Unit, TimeField, UnitField> ZuFields_(UTCTime *, Facet *);

  bool toTime(ZuTime &out) const {
    return Detail::toTime(time, Unit == TimeUnit::Wire ? unit : unsigned(Unit), Epoch, out);
  }

  static constexpr uint8_t defaultUnit() {
    return Unit == TimeUnit::Wire ? uint8_t(TimeUnit::Nanosecond) : uint8_t(Unit);
  }
};

template <unsigned Unit = TimeUnit::Nanosecond, int64_t Epoch = 0>
using UTCTimestamp = UTCTime<true, Unit, Epoch>;
template <unsigned Unit = TimeUnit::Nanosecond>
using UTCTimeOnly = UTCTime<false, Unit, 0>;

template <bool Date, unsigned Unit_, int64_t Epoch_>
struct TZTime : public Detail::ZonedClock {
  using TimeField = Detail::ZfField_ZonedClock_time;
  using UnitField = Detail::ZfField_ZonedClock_unit;
  using HourField = Detail::ZfField_ZonedClock_timezoneHour;
  using MinuteField = Detail::ZfField_ZonedClock_timezoneMinute;

  enum { Unit = Unit_ };
  static_assert(Unit == TimeUnit::Wire || (Unit <= TimeUnit::Nanosecond && Unit % 3 == 0));
  static constexpr int64_t Epoch = Epoch_;

  TZTime() : Detail::ZonedClock{UINT64_MAX, defaultUnit()} { }
  TZTime(uint64_t time, int8_t hour, uint8_t minute, uint8_t unit = defaultUnit()) :
    Detail::ZonedClock{time, unit, hour, minute} { }

  friend Composite ZfixSBE_Fmt(TZTime *);
  template <typename Facet>
  friend Detail::ClockFields<Unit, TimeField, UnitField, HourField, MinuteField>
    ZuFields_(TZTime *, Facet *);

  bool toLocalTime(ZuTime &out) const {
    return Detail::toTime(time, Unit == TimeUnit::Wire ? unit : unsigned(Unit), Epoch, out);
  }

  bool toUTC(ZuTime &out) const {
    if (timezoneHour < -12 || timezoneHour > 14 || timezoneMinute > 59) return false;
    int offset = timezoneHour * 3600 + timezoneMinute * (timezoneHour < 0 ? -60 : 60);
    return Detail::toTime(
      time, Unit == TimeUnit::Wire ? unit : unsigned(Unit), int128_t(Epoch) - offset, out);
  }

  static constexpr uint8_t defaultUnit() {
    return Unit == TimeUnit::Wire ? uint8_t(TimeUnit::Nanosecond) : uint8_t(Unit);
  }
};

template <unsigned Unit = TimeUnit::Nanosecond, int64_t Epoch = 0>
using TZTimestamp = TZTime<true, Unit, Epoch>;
template <unsigned Unit = TimeUnit::Nanosecond>
using TZTimeOnly = TZTime<false, Unit, 0>;

// Local dates keep their market epoch and day count as a local calendar
// coordinate. toTime expresses this coordinate as seconds from the Unix epoch.
template <bool Local, int64_t Epoch_, typename W> struct DateOnly {
  static_assert(ZuTraits<W>::IsIntegral && !ZuTraits<W>::IsSigned && sizeof(W) <= 8);
  static constexpr int64_t Epoch = Epoch_;

  W	days = ZuCmp<W>::null();

  friend Detail::ScalarMember<&DateOnly::days> ZfixSBE_Fmt(DateOnly *);

  bool toTime(ZuTime &out) const {
    if (ZuCmp<W>::null(days)) { out = ZuTime{}; return true; }
    int128_t sec = int128_t(days) * 86400 + Epoch;
    if (sec <= INT64_MIN || sec > INT64_MAX) return false;
    out = ZuTime{int64_t(sec)};
    return true;
  }
};

template <int64_t Epoch = 0, typename W = uint16_t>
using UTCDateOnly = DateOnly<false, Epoch, W>;
template <int64_t Epoch = 0, typename W = uint16_t>
using LocalMktDate = DateOnly<true, Epoch, W>;

} // ZfixSBE

#endif

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfStruct CSV parser/generator
// - streaming functional-style API (can handle very large datasets)
// - column binding with ZfStruct

#ifndef ZfCSV_HH
#define ZfCSV_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuDateTime.hh>
#include <zof/ZuDecimalFn.hh>
#include <zof/Zu_aton.hh>
#include <zof/ZuStream.hh>
#include <zof/ZuMArray.hh>
#include <zof/ZuHex.hh>
#include <zof/ZuBase32.hh>
#include <zof/ZuBase64.hh>
#include <zof/ZuBase64URL.hh>

#include <zof/ZmScratch.hh>
#include <zof/ZtScratch.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZfStruct.hh>
#include <zof/ZtBytesFmt.hh>

ZuStructFacet(CSV); // canonical CSV facet, others can be defined

// --- facet configuration

struct ZfCSV_DefltConfig {
  enum { MaxRowLen = 4096 };
};

template <unsigned _, typename NTP = ZfCSV_DefltConfig>
struct ZfCSV_MaxRowLen : public NTP { enum { MaxRowLen = _ }; };

ZfCSV_DefltConfig ZfCSV_Config(...); // default

// Configure a facet at top level; overloads live in its namespace for ADL.
#define ZfCSVConfig(Facet, Config) \
  namespace ZuFacet { ZuPP_Strip(Config) ZfCSV_Config(Facet *); }

namespace ZfCSV {

template <typename Facet>
using Config = decltype(ZfCSV_Config(ZuDeclVal<Facet *>()));

// bytes format
using namespace ZtBytesFmt;

// Calendar formats bind the scanner and printer together for both field types.
template <typename Scan, typename Print>
struct DateFmt {
  template <typename S, typename T>
  static void save(S &s, const T &value) {
    ZuDateTime v{value};
    if (!*v) return;
    auto &fmt = ZmTLS<Print, (int DateFmt::*){}>();
    s << v.fmt(fmt);
  }

  template <typename T>
  static T load(ZuCSpan span) {
    auto &fmt = ZmTLS<Scan, (int DateFmt::*){}>();
    ZuDateTime v;
    auto n = v.scan(fmt, span);
    if (n < 0) return ZuCmp<T>::null();
    if constexpr (!ZuIsSame<Scan, ZuDateTimeScan::CSV>{})
      if (unsigned(n) != span.length()) return ZuCmp<T>::null();
    if constexpr (ZuIs_<T, ZuTime>{})
      return v.as_time();
    else
      return v;
  }
};

enum { Sec, MSec, USec, NSec };

template <unsigned Unit, unsigned NDP>
struct UnixFmt {
  ZuAssert(Unit <= NSec);
  static constexpr unsigned Width = 9 - 3 * Unit;
  ZuAssert(NDP <= Width);
  static constexpr unsigned Scale = ZuDecimalFn::pow10_64(Width);

  template <typename S>
  static void save(S &s, ZuTime v) {
    if (!*v) return;
    auto ns = v.nanosecs();
    if (ns < 0) {
      ns = -ns;
      if (ns >= ZuDecimalFn::pow10_64(Width - NDP)) s << '-';
    }
    s << ZuBoxed(ns/Scale);
    if constexpr (NDP)
      s << '.' << ZuBoxed(unsigned(ns%Scale)).fmt<ZuFmt::Frac<Width, NDP, '0'>>();
  }
  template <typename S>
  static void save(S &s, const ZuDateTime &v) { save(s, v.as_time()); }

  template <typename T>
  static T load(ZuCSpan span) {
    if (!span) return ZuCmp<T>::null();
    bool negative = span[0] == '-';
    if (negative) span.offset(1);
    while (span.length() > 1 && span[0] == '0' && span[1] != '.') span.offset(1);
    // A signed 64-bit second count takes at most 19 decimal digits.
    uint128_t whole;
    unsigned n = Zu_atou(whole, span.data(), span.length());
    if (!n || n > 19 + 3 * Unit) return ZuCmp<T>::null();
    span.offset(n);
    int128_t ns = int128_t(whole) * Scale;
    if (span) {
      if (span[0] != '.' || span.length() < 2 || span.length() > Width + 1)
	return ZuCmp<T>::null();
      span.offset(1);
      unsigned frac;
      n = Zu_atou(frac, span.data(), span.length());
      if (n != span.length()) return ZuCmp<T>::null();
      ns += frac * ZuDecimalFn::pow10_64(Width - n);
    }
    // INT64_MIN seconds is the null sentinel.
    constexpr int128_t max = int128_t(INT64_MAX) * 1000000000;
    if (ns > max + (negative ? 0 : 999999999)) return ZuCmp<T>::null();
    ZuTime v{ZuTime::Nano{negative ? -ns : ns}};
    v.normalize();
    return T{v};
  }
};

} // ZfCSV

namespace ZuFieldProp::CSV { // ZuStruct field properties

template <ZuString ID_> struct ID { }; // defaults to field ID
template <uint8_t I> struct BytesFmt { };
template <typename Fmt> struct TimeFmt { using T = Fmt; };

using ISO = TimeFmt<ZfCSV::DateFmt<ZuDateTimeScan::ISO, ZuDateTimeFmt::ISO>>;
template <int NDP>
using FIX = TimeFmt<ZfCSV::DateFmt<ZuDateTimeScan::FIX, ZuDateTimeFmt::FIX<NDP>>>;
template <unsigned Unit, unsigned NDP = 0>
using Unix = TimeFmt<ZfCSV::UnixFmt<Unit, NDP>>;

template <typename Props, bool = HasType<Props, TimeFmt>{}>
struct GetTimeFmt_ {
  using T = ZfCSV::DateFmt<ZuDateTimeScan::CSV, ZuDateTimeFmt::CSV>;
};
template <typename Props>
struct GetTimeFmt_<Props, true> { using T = GetType<Props, TimeFmt>; };
template <typename Props>
using GetTimeFmt = GetTimeFmt_<Props>::T;

// shorthand
using Base64 = BytesFmt<ZtBytesFmt::Base64>;
using Base64URL = BytesFmt<ZtBytesFmt::Base64URL>;
using Base32 = BytesFmt<ZtBytesFmt::Base32>;
using Hex = BytesFmt<ZtBytesFmt::Hex>;
using Raw = BytesFmt<ZtBytesFmt::Raw>;

// GetID<Field> - ZuStringT
// - gets the JSON-specific ID for the field
// - the Field is passed because the value defaults to Field::id()
template <
  typename Field,
  bool = HasValue<typename Field::Props, ID>{}>
struct GetID_ {
  using T = ZuStringT<Field::id()>;
};
template <typename Field>
struct GetID_<Field, true> {
  using T = GetValue<typename Field::Props, ID>;
};
template <typename Field>
using GetID = GetID_<Field>::T;

// obtain a consteval typelist of field IDs suitable for use with ZuMatcher_<>
template <typename> struct GetIDs_;
template <typename ...Field>
struct GetIDs_<ZuTypeList<Field...>> {
  using T = ZuTypeList<GetID<Field>...>;
};
template <typename O>
struct GetIDs_ : public GetIDs_<ZuActiveFields<O>> { };
template <typename U>
using GetIDs = GetIDs_<U>::T;

// GetBytesFmt - ZuConstant<uint8_t>
template <typename Props, bool = HasValue<Props, BytesFmt>{}>
struct GetBytesFmt_ {
  using T = ZuConstant<uint8_t, ZfCSV::Base64>; // default
};
template <typename Props>
struct GetBytesFmt_<Props, true> {
  using T = GetValue<Props, BytesFmt>;
};
template <typename Props>
using GetBytesFmt = GetBytesFmt_<Props>::T;

} // ZuFieldProp::CSV

namespace ZfCSV {

// CSV-specific formatting
struct Fmt : public ZtFmt::Default {
  static ZuDateTimeScan::CSV &DateScan_() {
    return ZmTLS([]{ return ZuDateTimeScan::CSV{}; });
  }
  static ZuDateTimeFmt::CSV &DatePrint_() {
    return ZmTLS([]{ return ZuDateTimeFmt::CSV{}; });
  }
  static constexpr ZuCSpan FlagsDelim() { return "|"; }

  // vector formatting
  static constexpr ZuCSpan VecPrefix() { return "={"; }
  static constexpr ZuCSpan VecDelim() { return ";"; }
  static constexpr ZuCSpan VecSuffix() { return "}"; }
};

namespace Quote {

using namespace ZtQuote;

// C string quoting (CSV style)
struct CString {
  const char *v;
  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const CString &print) {
    const char *v = print.v;
    s << '"';
    if (v) {
      char c;
      for (unsigned i = 0; c = v[i]; i++) {
	if (ZuUnlikely(c == '"')) s << '"';
	s << c;
      }
    }
    return s << '"';
  }
};

// string quoting (CSV style)
struct String {
  ZuCSpan v;
  template <typename S>
  friend inline decltype(auto) operator <<(S &s, const String &print) {
    const auto &v = print.v;
    s << '"';
    for (uint64_t i = 0, n = v.length(); i < n; i++) {
      char c = v[i];
      if (ZuUnlikely(c == '"')) s << '"';
      s << c;
    }
    return s << '"';
  }
};

} // Quote

// save/load handler for string-formatted types "..."
// - custom handler skeleton:
// struct Fmt {
//   template <typename O>
//   struct Handler {
//     template <typename S>
//     static void save(S &s, const O &o) { ...; }
//     static O load(ZuCSpan span) { return O{...}; }
//   }
// };
// class A {
//   ...
//   friend inline Fmt ZfCSV_StringFmt(A *); // bind Fmt to A
// };

ZuDerive(QuoteBuf, // temporary on-stack string buffer for quoting
  (ZtString<
    ZtStringBuiltin<128,
      ZtStringHeapID<"ZfCSV.Quote",
	ZtStringSharded<true>>>>));

struct AsStringDeflt {	// default string formatter
  template <typename O>
  struct Handler {
    template <typename S>
    ZuInline static void save(S &s, const O &o) {
      QuoteBuf buf;
      buf << o;
      s << Quote::String{buf.span()};
    }
    ZuInline static O load(ZuCSpan span) { // string is already unquoted
      return O(span);
    }
  };
};

} // ZfCSV

ZfCSV::AsStringDeflt ZfCSV_StringFmt(...);

namespace ZfCSV {

// --- output functions

template <
  unsigned TypeCode, typename Props,
  typename S, typename T_>
inline void saveValue_(S &s, const T_ &v_)
{
  using T = ZuDecay<T_>;
  if constexpr (TypeCode == ZfFieldTC::CString)
    s << Quote::CString{v_};
  else if constexpr (TypeCode == ZfFieldTC::String)
    s << Quote::String{v_};
  else if constexpr (TypeCode == ZfFieldTC::Bytes) {
    constexpr unsigned Fmt = ZuFieldProp::CSV::GetBytesFmt<Props>{};
    if constexpr (Fmt == ZfCSV::Base64) {
      ZuBSpan v{v_};
      auto n = ZuBase64::enclen(v.length());
      auto buf = ZtScratch(ZtBArray<>, n);
      buf.length(n);
      buf.length(ZuBase64::encode(buf, v));
      s << ZuCSpan(buf);
    } else if constexpr (Fmt == ZfCSV::Base64URL) {
      ZuBSpan v{v_};
      auto n = ZuBase64URL::enclen(v.length());
      auto buf = ZtScratch(ZtBArray<>, n);
      buf.length(n);
      buf.length(ZuBase64URL::encode(buf, v));
      s << ZuCSpan(buf);
    } else if constexpr (Fmt == ZfCSV::Base32) {
      ZuBSpan v{v_};
      auto n = ZuBase32::enclen(v.length());
      auto buf = ZtScratch(ZtBArray<>, n);
      buf.length(n);
      buf.length(ZuBase32::encode(buf, v));
      s << ZuCSpan(buf);
    } else if constexpr (Fmt == ZfCSV::Hex) {
      ZuBSpan v{v_};
      auto n = ZuHex::enclen(v.length());
      auto buf = ZtScratch(ZtBArray<>, n);
      buf.length(n);
      buf.length(ZuHex::encode(buf, v));
      s << ZuCSpan(buf);
    } else if constexpr (Fmt == ZfCSV::Raw) {
      s << Quote::String{v_};
    }
  } else if constexpr (TypeCode == ZfFieldTC::Bool) {
    bool v = v_;
    s << (v ? '1' : '0');
  } else if constexpr (
      TypeCode == ZfFieldTC::Int8 ||
      TypeCode == ZfFieldTC::UInt8 ||
      TypeCode == ZfFieldTC::Int16 ||
      TypeCode == ZfFieldTC::UInt16 ||
      TypeCode == ZfFieldTC::Int32 ||
      TypeCode == ZfFieldTC::UInt32 ||
      TypeCode == ZfFieldTC::Int64 ||
      TypeCode == ZfFieldTC::UInt64 ||
      TypeCode == ZfFieldTC::Int128 ||
      TypeCode == ZfFieldTC::UInt128) {
    if constexpr (ZuIsBoxed<T>{}) {
      if constexpr (
	  bool(ZuFieldProp::HasEnum<Props>{}) ||
	  bool(ZuFieldProp::HasFlags<Props>{})) {
	QuoteBuf buf;
	buf << ZfFieldPrintInt<Props, Fmt, T>(v_);
	s << Quote::String{buf.span()};
      } else
	s << ZfFieldPrintInt<Props, Fmt, T>(v_);
    } else {
      using B = ZuBox<ZfFieldTC::Type<TypeCode>>;
      auto v = B{v_};
      if (!*v) return;
      if constexpr (
	  bool(ZuFieldProp::HasEnum<Props>{}) ||
	  bool(ZuFieldProp::HasFlags<Props>{})) {
	QuoteBuf buf;
	buf << ZfFieldPrintInt<Props, Fmt, B>(v);
	s << Quote::String{buf.span()};
      } else
	s << ZfFieldPrintInt<Props, Fmt, B>(v);
    }
  } else if constexpr (TypeCode == ZfFieldTC::Float) {
    double v = v_;
    if (ZuUnlikely(ZuNull(v))) return;
    bool negative = v < 0;
    if (negative) v = -v;
    if (ZuUnlikely(v == ZuCmp<double>::inf())) {
      s << "#NUM!";
      return;
    }
    if (negative) s << '-';
    int e = 0;
    if (ZuUnlikely(v < 1.0e-9 || v >= 1.0e18)) {
      e = log10(v);
      if (e < 0) --e;
      v = v * pow(10, -e);
      if (v >= 10.0) { v /= 10.0; ++e; }
    }
    s << ZuBoxed(v).fmt<Fmt>();
    if (e) { s << 'E'; if (e > 0) s << '+'; s << e; }
  } else if constexpr (TypeCode == ZfFieldTC::Fixed) {
    ZuFixed v = v_;
    if (ZuUnlikely(!*v)) return;
    s << v.fmt<Fmt>();
  } else if constexpr (TypeCode == ZfFieldTC::Decimal) {
    ZuDecimal v = v_;
    if (ZuUnlikely(!*v)) return;
    s << v.fmt<Fmt>();
  } else if constexpr (
      TypeCode == ZfFieldTC::Time ||
      TypeCode == ZfFieldTC::DateTime) {
    ZuFieldProp::CSV::GetTimeFmt<Props>::save(s, v_);
  } else if constexpr (TypeCode == ZfFieldTC::UDT) {
    using Fmt = decltype(ZfCSV_StringFmt(ZuDeclVal<T *>()));
    using Handler = Fmt::template Handler<T>;
    Handler::save(s, v_);
  }
}

template <
  unsigned TypeCode, typename Props,
  typename S, typename T_>
inline void saveValue(S &s, const T_ &v)
{
  using T = ZuDecay<T_>;
  if constexpr (!ZfFieldTC::IsVec<TypeCode>{}) {
    saveValue_<TypeCode, Props>(s, v);
  } else {
    unsigned n = ZuTraits<T>::length(v);
    enum { ElemCode = ZfFieldTC::Elem<TypeCode>{} };
    s << Fmt::VecPrefix();
    for (unsigned i = 0; i < n; i++) {
      if (i) s << Fmt::VecDelim();
      saveValue_<ElemCode, Props>(s, v[i]);
    }
    s << Fmt::VecSuffix();
  }
}

template <typename Field, typename S, typename O>
inline void saveField(S &s, const O &o)
{
  enum { TypeCode = Field::Type::Code };
  using Props = Field::Props;
  saveValue<TypeCode, Props>(s, Field::get(o));
}

// --- input functions

ZuInline constexpr bool isspace__(char c) {
  return ((c >= '\t' && c <= '\r') || c == ' ');
}

// returns the number of columns in a CSV header line
// - returns -1 if the line is incomplete
ZfExtern int scan(ZuSpan<char> span);

// array of spans within a CSV header
ZuDerive(Header, (ZtArray<ZuSpan<char>, ZtArrayHeapID<"ZfCSV.Header">>));
// array of spans within a single cell (yes, Excel has that capability)
ZuDerive(ArrayCell, (ZtArray<ZuSpan<char>, ZtArrayHeapID<"ZfCSV.ArrayCell">>));
// individual cell (either a single value span, or an array value)
ZuDerive(Cell, (ZuUnion<ZuSpan<char>, ArrayCell>));
// array of spans within a CSV row (body line)
ZuDerive(Row, (ZtArray<Cell, ZtArrayHeapID<"ZfCSV.Row">>));
// field ID -> column index (used for reading)
// - each row is split into a Row
// - each object is loaded from the Row as indexed by Lookup
template <typename Fields>
struct FieldIDs { using Keys = ZuFieldProp::CSV::GetIDs<Fields>; };

template <typename Fields>
struct Lookup : ZuArray<int, Fields::N> {
  using Base = ZuArray<int, Fields::N>;
  using Base::Base;
  using Base::operator =;

  unsigned ncols;

  Lookup(const Header &header) : ncols(header.length()) {
    this->length(Fields::N);
    for (unsigned i = 0; i < Fields::N; i++) (*this)[i] = -1;
    constexpr auto matcher = ZuMatcher<FieldIDs<Fields>>();
    for (unsigned i = 0; i < ncols; i++) {
      auto j = matcher.exact(header[i]);
      if (j >= 0) (*this)[j] = i;
    }
  }
};

// splits a header line into comma-separated spans
// - fills header with scanned spans
// - returns +ve offset to the next line if a full line was scanned
// - returns -1 if the line is incomplete
ZfExtern int64_t split(ZuSpan<char> span, Header &header);
// splits a body line into comma-separated spans
// - placement-constructs row cells in the supplied storage and sets length
// - splits array cells into elements
// - returns +ve offset to the next row if a full line was scanned
// - returns -1 if the line is incomplete
ZfExtern int64_t split(ZuSpan<char> span, ZuSpan<Cell> row, uint64_t &length);
// idempotently unquote a span
// - un-quotes strings in-place, mutating the span
// - uses the byte following the span (the , or \n delimiter) as
//   a guaranteed null-terminator and an idempotence check
ZfExtern void unquote(ZuSpan<char> &span);

template <unsigned TypeCode, typename Props, typename T>
inline T loadValue_(ZuSpan<char> &span)
{
  unquote(span); // idempotent, null-terminates
  if constexpr (TypeCode == ZfFieldTC::CString) {
    return T(span.length() ? span.data() : "");
  } else if constexpr (TypeCode == ZfFieldTC::String) {
    return T(span);
  } else if constexpr (TypeCode == ZfFieldTC::Bytes) {
    auto n = span.length();
    if (ZuUnlikely(!n)) return ZuCmp<T>::null();
    ZuSpan<uint8_t> bytes(span);
    constexpr unsigned Fmt = ZuFieldProp::CSV::GetBytesFmt<Props>{};
    // encodings are idempotently decoded in-place
    // - zero-fill trailing bytes are used for idempotence
    // - the final trailing byte is used to stash the number of
    //   padding bytes from the original base32/64 encoding
    if constexpr (Fmt == ZfCSV::Base64) {
      uint64_t m = ZuBase64::declen(n), l;
      if (bytes[n - 1] >= 4) {
	l = ZuBase64::decode({&bytes[0], m}, bytes);
	memset(&bytes[l], 0, (n - 1) - l);
	bytes[n - 1] = m - l; // guaranteed to be < 4
      } else {
	l = m - bytes[n - 1];
      }
      bytes.trunc(l);
      return T(bytes);
    } else if constexpr (Fmt == ZfCSV::Base64URL) {
      uint64_t m = ZuBase64URL::declen(n), l;
      if (bytes[n - 1] >= 4) {
	l = ZuBase64URL::decode({&bytes[0], m}, bytes);
	memset(&bytes[l], 0, (n - 1) - l);
	bytes[n - 1] = m - l; // guaranteed to be < 4
      } else {
	l = m - bytes[n - 1];
      }
      bytes.trunc(l);
      return T(bytes);
    } else if constexpr (Fmt == ZfCSV::Base32) {
      uint64_t m = ZuBase32::declen(n), l;
      if (bytes[n - 1] >= 8) {
	l = ZuBase32::decode({&bytes[0], m}, bytes);
	memset(&bytes[l], 0, (n - 1) - l);
	bytes[n - 1] = m - l; // guaranteed to be < 8
      } else {
	l = m - bytes[n - 1];
      }
      bytes.trunc(l);
      return T(bytes);
    } else if constexpr (Fmt == ZfCSV::Hex) {
      uint64_t m = ZuHex::declen(n);
      if (bytes[n - 1]) {
	m = ZuHex::decode({const_cast<uint8_t *>(&bytes[0]), m}, bytes);
	memset(const_cast<uint8_t *>(&bytes[m]), 0, n - m);
      }
      bytes.trunc(m);
      return T(bytes);
    } else if constexpr (Fmt == ZfCSV::Raw) {
      return T(bytes);
    }
  } else if constexpr (TypeCode == ZfFieldTC::Bool) {
    return T(ZuBox<uint8_t>{span}.val());
  } else if constexpr (
      TypeCode == ZfFieldTC::Int8 ||
      TypeCode == ZfFieldTC::Int16 ||
      TypeCode == ZfFieldTC::Int32 ||
      TypeCode == ZfFieldTC::Int64 ||
      TypeCode == ZfFieldTC::Int128 ||
      TypeCode == ZfFieldTC::UInt8 ||
      TypeCode == ZfFieldTC::UInt16 ||
      TypeCode == ZfFieldTC::UInt32 ||
      TypeCode == ZfFieldTC::UInt64 ||
      TypeCode == ZfFieldTC::UInt128) {
    if constexpr (ZuIsBoxed<T>{}) {
      using Scan = ZfFieldScanInt<Props, Fmt, T>;
      return Scan{span}.value;
    } else {
      using B = ZuBox<ZfFieldTC::Type<TypeCode>>;
      using Scan = ZfFieldScanInt<Props, Fmt, B>;
      return T(Scan{span}.value.val());
    }
  } else if constexpr (TypeCode == ZfFieldTC::Float) {
    auto v = ZuBox<double>{span}.val();
    ZfFieldLimit<Props>(v);
    return v;
  } else if constexpr (
      TypeCode == ZfFieldTC::Fixed ||
      TypeCode == ZfFieldTC::Decimal) {
    ZuDecimal d{span};
    ZfFieldLimit<Props>(d);
    if constexpr (TypeCode == ZfFieldTC::Decimal)
      return d;
    else {
      if (!*d) return ZuFixed{};
      if constexpr (ZuFieldProp::HasNDP<Props>{})
	return ZuFixed{d, ZuFieldProp::GetNDP<Props>{}};
      else
	return ZuFixed{d};
    }
  } else if constexpr (
      TypeCode == ZfFieldTC::Time ||
      TypeCode == ZfFieldTC::DateTime) {
    return ZuFieldProp::CSV::GetTimeFmt<Props>::template load<T>(span);
  } else if constexpr (TypeCode == ZfFieldTC::UDT) {
    using Fmt = decltype(ZfCSV_StringFmt(ZuDeclVal<T *>()));
    using Handler = Fmt::template Handler<T>;
    return Handler::load(span);
  }
}

// LoadVec wraps an array of sub-spans, parsing each sub-span on demand
template <unsigned TypeCode, typename Props, typename T>
struct LoadVec :
  public ZuMArray<LoadVec<TypeCode, Props, T>, ArrayCell, T>
{
  ZuDerive_(LoadVec, (ZuMArray<LoadVec, ArrayCell, T>));
  using Base::underlying;
  T get(unsigned i) const & {
    return loadValue_<TypeCode, Props, T>(underlying[i]);
  }
  template <typename V> void set(unsigned, const V &) { } // unused
};

template <unsigned TypeCode, typename Props, typename T>
inline auto loadValue(Cell &cell)
{
  if constexpr (!ZfFieldTC::IsVec<TypeCode>{}) {
    if (cell.is<ZuSpan<char>>())
      return loadValue_<TypeCode, Props, T>(
	cell.p<ZuSpan<char>>());
    auto &array = cell.p<ArrayCell>();
    if (array.length()) return loadValue_<TypeCode, Props, T>(array[0]);
    ZuSpan<char> span;
    return loadValue_<TypeCode, Props, T>(span);
  } else {
    // coerce cell to an array
    if (cell.is<ZuSpan<char>>())
      cell = ArrayCell{cell.p<ZuSpan<char>>()};
    enum { ElemCode = ZfFieldTC::Elem<TypeCode>{} };
    using Actual = ZuDecay<decltype(ZuDeclVal<const T &>()[0])>;
    using Elem = ZuIf<
      ElemCode >= ZfFieldTC::Int8 && ElemCode <= ZfFieldTC::UInt128 &&
      bool(ZuIsBoxed<Actual>{}), Actual, ZfFieldTC::Type<ElemCode>>;
    using LoadVec_ = LoadVec<ElemCode, Props, Elem>;
    return LoadVec_(cell.p<ArrayCell>());
  }
}

using Columns = ZuSpan<unsigned>;

template <typename O_, typename Facet>
struct Writer {
  using O = O_;

  // CSVs are used for reporting and data export, so permit all fields
  // to be written including synthetic fields
  using AllFields = ZuActiveFields<O, Facet>;

  ZuArray<unsigned, AllFields::N>	columns;

  Writer() {
    columns.length(AllFields::N);
    for (unsigned i = 0; i < AllFields::N; i++) columns[i] = i;
  }
  Writer(Columns columns_) {
    unsigned n = columns_.length();
    if (ZuUnlikely(n > AllFields::N)) n = AllFields::N;
    columns.length(n);
    for (unsigned i = 0; i < n; i++) columns[i] = columns_[i];
  }

  template <typename S>
  void saveHdr(S &s) const {
    for (unsigned i = 0, n = columns.length(); i < n; i++) {
      ZuSwitch::dispatch<AllFields::N>(columns[i], [&s, i](auto I) {
	if (i) s << ',';
	using Field = ZuType<I, AllFields>;
	ZuCSpan fieldID = ZuFieldProp::CSV::GetID<Field>{}().cspan();
	s << fieldID;
      });
    }
    s << '\n';
  }

  // Match the same column set and adopt the header order for appends.
  bool matchHdr(Header &header) {
    unsigned n = columns.length();
    if (header.length() != n) return false;

    ZuArray<int, AllFields::N> lookup;
    lookup.length(AllFields::N);
    for (unsigned i = 0; i < AllFields::N; i++) lookup[i] = -1;
    for (unsigned i = 0; i < n; i++) {
      if (columns[i] >= AllFields::N) return false;
      lookup[columns[i]] = i;
    }

    ZuArray<uint8_t, AllFields::N> matched;
    matched.length(n);
    for (unsigned i = 0; i < n; i++) matched[i] = 0;
    ZuArray<unsigned, AllFields::N> columns_;
    columns_.length(n);
    constexpr auto matcher = ZuMatcher<FieldIDs<AllFields>>();

    for (unsigned i = 0; i < n; i++) {
      ZuSpan<char> hdr = header[i];
      unquote(hdr);
      int j = matcher.exact(hdr);
      int found = j >= 0 ? lookup[j] : -1;
      if (found < 0 || matched[found]) return false;
      matched[found] = 1;
      columns_[i] = columns[found];
    }

    for (unsigned i = 0; i < n; i++) columns[i] = columns_[i];
    return true;
  }

  template <typename S>
  void save(S &s, const O &o) const {
    for (unsigned i = 0, n = columns.length(); i < n; i++) {
      ZuSwitch::dispatch<AllFields::N>(columns[i], [&s, &o, i](auto I) {
	if (i) s << ',';
	using Field = ZuType<I, AllFields>;
	saveField<Field>(s, o);
      });
    }
    s << '\n';
  }
};

// there are two styles of write interface - push and pull
// - push write(output) takes a single parameter
//   and relies on the app repeatedly calling the returned writer;
// - the returned writer evaluates as true in a bool context if ok;
//   writer.overflow is true if the maximum row length was exceeded
// - pull write(output, fn) repeatedly calls
//   fn(auto save) -> bool, where save is a void(const O &) lambda
//   that should be called by the app at most once to write the next
//   row during this invocation; fn returns true to continue, false to stop

template <
  typename O,
  typename Facet,
  typename Out>
struct Push : public Writer<O, Facet> {
  using Base = Writer<O, Facet>;
  enum { MaxRowLen = Config<Facet>::MaxRowLen };

  Out		&out;
  bool		overflow = false;	// maximum row length exceeded

private:
  void writeHeader() {
    auto data = ZmScratch(char, MaxRowLen);
    ZuStream buf{ZuSpan(data.data(), data.size())};
    this->saveHdr(buf);
    if (ZuUnlikely(buf.overflow())) {
      overflow = true;
      return;
    }
    buf.finish(data);
    out << data;
  }

public:
  Push(Out &out_) : out{out_} { writeHeader(); }
  Push(Columns columns, Out &out_) : Base{columns}, out{out_} {
    writeHeader();
  }
  Push(Push &&) = default;
  Push &operator =(Push &&) = default;

  bool operator ()(const O &o) {
    if (ZuUnlikely(overflow)) return false;
    auto data = ZmScratch(char, MaxRowLen);
    ZuStream buf{ZuSpan(data.data(), data.size())};
    this->save(buf, o);
    if (ZuUnlikely(buf.overflow())) {
      overflow = true;
      return false;
    }
    buf.finish(data);
    out << data;
    return true;
  }

  bool operator !() const { return overflow; }
  ZuOpBool
};

template <
  typename O,
  typename Facet = ZuFacet::CSV,
  typename Out>
inline auto write(Out &out) {
  return Push<O, Facet, Out>{out};
}
template <
  typename O,
  typename Facet = ZuFacet::CSV,
  typename Out>
inline auto write(Columns columns, Out &out) {
  return Push<O, Facet, Out>{columns, out};
}

template <
  typename O,
  typename Facet>
struct Pull : public Writer<O, Facet> {
  using Base = Writer<O, Facet>;
  enum { MaxRowLen = Config<Facet>::MaxRowLen };

  bool		overflow = false;

private:
  template <typename Out, typename L>
  void write(Out &out, L l) {
    auto data = ZmScratch(char, MaxRowLen);
    {
      ZuStream buf{ZuSpan(data.data(), data.size())};
      this->saveHdr(buf);
      if (ZuUnlikely(buf.overflow())) { overflow = true; return; }
      buf.finish(data);
      out << data;
      data.null();
    }
    for (;;) {
      ZuStream buf{ZuSpan(data.data(), data.size())};
      // The producer may use its row emitter only during this invocation.
      // @z{push; disable: escaping_callback_borrow}
      if (!l([this, &buf](const O &o) { this->save(buf, o); })) return;
      // @z{pop}
      if (ZuUnlikely(buf.overflow())) { overflow = true; return; }
      buf.finish(data);
      out << data;
      data.null();
    }
  }

public:
  template <typename Out, typename L>
  Pull(Out &out, L l) { write(out, ZuMv(l)); }
  template <typename Out, typename L>
  Pull(Columns columns, Out &out, L l) : Base{columns} {
    write(out, ZuMv(l));
  }

  bool operator !() const { return overflow; }
  ZuOpBool
};

// lambda l is of the form:
// [...](auto l) -> bool {
//   ...;			// next object
//   if (!EOF) l(o);		// write object
//   return !EOF;		// return true while producing rows
// }
template <
  typename O,
  typename Facet = ZuFacet::CSV,
  typename Out, typename L>
inline ZuUnion<void, bool> write(Out &out, L l) {
  Pull<O, Facet> pull(out, ZuMv(l));
  if (pull) return {};
  return pull.overflow;
}

template <
  typename O,
  typename Facet = ZuFacet::CSV,
  typename Out, typename L>
inline ZuUnion<void, bool> write(Columns columns, Out &out, L l) {
  Pull<O, Facet> pull(columns, out, ZuMv(l));
  if (pull) return {};
  return pull.overflow;
}

template <typename O_, typename Facet = ZuFacet::CSV>
struct Reader {
  using O = O_;

  template <typename Field>
  using CtorIndex = ZuFieldProp::GetCtor<typename Field::Props>;

  using AllFields = ZuActiveFields<O, Facet>;
  using LoadFields = ZuTypeGrep<ZfFieldFilter::Load, AllFields>;
  using SaveFields = ZuTypeGrep<ZfFieldFilter::Save, AllFields>;
  using CtorFields_ = ZuTypeGrep<ZfFieldFilter::Ctor, AllFields>;
  using CtorFields = ZuTypeSort<CtorIndex, CtorFields_>;
  using InitFields = ZuTypeGrep<ZfFieldFilter::Init, AllFields>;
  using UpdFields = ZuTypeGrep<ZfFieldFilter::Upd, AllFields>;
  using DelFields = ZuTypeGrep<ZfFieldFilter::Del, AllFields>;

  using Lookup = ZfCSV::Lookup<SaveFields>;

  ZuUnion<void, Lookup>	lookup;
  mutable ZuSpan<Cell>	row;

  Reader() = default;

  // process a single line
  // - returns the number of bytes consumed
  template <typename L>
  uint64_t process_(ZuSpan<char> data, L &l) {
    if (lookup.template is<void>()) { // reading header line
      ZuSpan<char> header_[SaveFields::N];
      Header header(&header_[0], 0, SaveFields::N, false);
      auto n = split(data, header);
      if (n >= 0) new (lookup.template new_<Lookup, true>()) Lookup(header);
      return n < 0 ? 0 : n;
    } else { // reading body line
      const auto &lookup_ = lookup.template p<Lookup>();
      auto row_ = ZmScratch(Cell, lookup_.ncols);
      uint64_t length;
      auto n = split(data, ZuSpan(row_.data(), row_.size()), length);
      row_.template length<false>(length);
      row = ZuSpan<Cell>{row_};
      if (n >= 0) ZuFwd<L>(l)(*this);
      row = {};
      return n < 0 ? 0 : n;
    }
  }

  // process multiple lines, up to length
  // - returns the number of bytes consumed
  template <typename L>
  uint64_t process(ZuSpan<char> data, L &l) {
    uint64_t consumed = 0;
    while (data) {
      auto n = process_(data, l);
      if (!n) break;
      consumed += n;
      data.offset(n);
    }
    return consumed;
  }

  template <typename Field>
  auto loadField() const {
    enum { TypeCode = Field::Type::Code };
    using Props = Field::Props;
    using T = Field::T;
    using R = decltype(loadValue<TypeCode, Props, T>(ZuDeclVal<Cell &>()));
    {
      enum { I = ZuTypeIndex<Field, SaveFields>{} };
      auto j = lookup.template p<Lookup>()[I];
      if (j >= 0 && unsigned(j) < row.length()) return loadValue<TypeCode, Props, T>(row[j]);
    }
    if constexpr (ZfFieldTC::IsVec<TypeCode>{}) {
      static const ArrayCell empty;
      return R(empty);
    } else
      return R{Field::deflt()};
  }

  template <typename ...Field>
  struct Ctor {
    template <typename ...Args>
    static O ctor(const Reader &reader, Args &&...args) {
      return O(ZuFwd<Args>(args)..., reader.loadField<Field>()...);
    }
    template <typename ...Args>
    static O *alloc(const Reader &reader, Args &&...args) {
      return new O(ZuFwd<Args>(args)..., reader.loadField<Field>()...);
    }
    template <typename ...Args>
    static void new_(void *o, const Reader &reader, Args &&...args) {
      new (o) O(ZuFwd<Args>(args)..., reader.loadField<Field>()...);
    }
  };
  template <typename ...Args>
  O ctor(Args &&...args) const {
    if constexpr (!InitFields::N) // exploit guaranteed copy elision
      return ZuTypeApply<Ctor, CtorFields>::ctor(*this, ZuFwd<Args>(args)...);
    else {
      O o = ZuTypeApply<Ctor, CtorFields>::ctor(*this, ZuFwd<Args>(args)...);
      ZuUnroll::all<InitFields>([this, &o]<typename Field>() {
	Field::set(o, this->loadField<Field>());
      });
      return o;
    }
  }
  template <typename ...Args>
  O *alloc(Args &&...args) const {
    O *o = ZuTypeApply<Ctor, CtorFields>::alloc(
      *this, ZuFwd<Args>(args)...);
    ZuUnroll::all<InitFields>([this, o]<typename Field>() {
      Field::set(*o, this->loadField<Field>());
    });
    return o;
  }
  template <typename ...Args>
  void new_(void *o_, Args &&...args) const {
    ZuTypeApply<Ctor, CtorFields>::new_(o_, *this, ZuFwd<Args>(args)...);
    O &o = *static_cast<O *>(o_);
    ZuUnroll::all<InitFields>([this, &o]<typename Field>() {
      Field::set(o, this->loadField<Field>());
    });
  }

  void load(O &o) const {
    ZuUnroll::all<LoadFields>([this, &o]<typename Field>() {
      Field::set(o, this->loadField<Field>());
    });
  }
  void update(O &o) const {
    ZuUnroll::all<UpdFields>([this, &o]<typename Field>() {
      Field::set(o, this->loadField<Field>());
    });
  }

  template <typename L>
  unsigned read(ZuSpan<char> span, L l) {
    unsigned n = 0;
    unsigned r;
    while ((r = process(span, l)) > 0) {
      span.offset(r);
      n += r;
    }
    return n;
  }
};

template <typename O, typename Facet = ZuFacet::CSV>
inline auto reader() {
  return Reader<O, Facet>{};
}

} // ZfCSV

#endif /* ZfCSV_HH */

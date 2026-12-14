//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// compile-time formatted field printing/scanning
// - see ZfJSON for JSON-specific formatting

#ifndef ZtFmt_HH
#define ZtFmt_HH

#ifndef ZtLib_HH
#include <zof/ZtLib.hh>
#endif

#include <zof/ZuFmt.hh>
#include <zof/ZuDateTime.hh>

#include <zof/ZmSpecific.hh>

namespace ZtFmt {

using ZuFmt::MaxWidth;
using ZuFmt::MaxNDP;
using ZuFmt::Just;

struct Default : public ZuFmt::Default {
  static constexpr bool Compact_ = false;
  static constexpr bool QuoteKeys_ = false;

  static ZuDateTimeScan::Any &DateScan_() {
    return ZmTLS([]{ return ZuDateTimeScan::Any{}; });
  }
  static ZuDateTimeFmt::Any &DatePrint_() {
    return ZmTLS([]{ return ZuDateTimeFmt::Any{}; });
  }
  static constexpr ZuCSpan FlagsDelim() { return "|"; }

  // vector formatting
  static constexpr ZuCSpan VecOpen() { return "["; }
  static constexpr ZuCSpan VecDelim() { return ","; }
  static constexpr ZuCSpan VecClose() { return "]"; }

  // UDT formatting
  static constexpr ZuCSpan UDTOpen() { return "{"; }
  static constexpr ZuCSpan KeyDelim() { return ":"; }
  static constexpr ZuCSpan KVDelim() { return ","; }
  static constexpr ZuCSpan UDTClose() { return "}"; }
};

// Scalar directives retain the extended defaults unless a base is supplied.
template <unsigned Width, char Pad = '\0', typename NTP = Default>
using Left = ZuFmt::Left<Width, Pad, NTP>;
template <unsigned Width, char Pad = '0', typename NTP = Default>
using Right = ZuFmt::Right<Width, Pad, NTP>;
template <unsigned Width, unsigned NDP, char Trim = '\0', typename NTP = Default>
using Frac = ZuFmt::Frac<Width, NDP, Trim, NTP>;
template <bool Upper = false, typename NTP = Default>
using Hex = ZuFmt::Hex<Upper, NTP>;
template <bool Enable, bool Upper = false, typename NTP = Default>
using HexEnable = ZuFmt::HexEnable<Enable, Upper, NTP>;
template <char Char = ',', typename NTP = Default>
using Comma = ZuFmt::Comma<Char, NTP>;
template <typename NTP = Default>
using Alt = ZuFmt::Alt<NTP>;
template <bool Enable = true, typename NTP = Default>
using AltEnable = ZuFmt::AltEnable<Enable, NTP>;
template <int NDP = -MaxNDP, char Trim = '\0', typename NTP = Default>
using FP = ZuFmt::FP<NDP, Trim, NTP>;

template <typename NTP = Default>
struct Compact : public NTP {
  static constexpr bool Compact_ = true;
};

template <typename NTP = Default>
struct QuoteKeys : public NTP {
  static constexpr bool QuoteKeys_ = true;
};

// NTP - date/time scan format
template <auto Scan, typename NTP = Default>
struct DateScan : public NTP {
  static constexpr auto DateScan_ = Scan;
};

// NTP - date/time print format
template <auto Print, typename NTP = Default>
struct DatePrint : public NTP {
  static constexpr auto DatePrint_ = Print;
};

// NTP - flags formatting
template <auto Delim, typename NTP = Default>
struct Flags : public NTP {
  static constexpr auto FlagsDelim = Delim;
};

// NTP - vector formatting (none of these should have leading white space)
template <auto Open, auto Delim, auto Close, typename NTP = Default>
struct Vec : public NTP {
  static constexpr auto VecOpen = Open;
  static constexpr auto VecDelim = Delim;
  static constexpr auto VecClose = Close;
};

} // ZtFmt

// run-time dynamic polymorphic
struct ZtVFmt {
  ZuVFmt		scalar;			// scalar format
  ZuDateTimeScan::Any	dateScan;		// date/time scan format
  ZuDateTimeFmt::Any	datePrint;		// date/time print format
  ZuCSpan		flagsDelim = "|";	// flags delimiter
  bool			compact = false;
  bool			quoteKeys = false;

  // Borrowed tokens, without whitespace padding.
  ZuCSpan		vecOpen = "[";
  ZuCSpan		vecDelim = ",";
  ZuCSpan		vecClose = "]";
  ZuCSpan		udtOpen = "{";
  ZuCSpan		keyDelim = ":";
  ZuCSpan		kvDelim = ",";
  ZuCSpan		udtClose = "}";

  ZtVFmt() = default;

  template <
    typename Fmt,
    decltype(
      Fmt::Justification_, Fmt::Hex_, Fmt::Upper_, Fmt::Alt_, Fmt::Comma_,
      Fmt::Width_, Fmt::Pad_, Fmt::NDP_, Fmt::Trim_,
      Fmt::DateScan_(), Fmt::DatePrint_(), Fmt::FlagsDelim(), Fmt::Compact_, Fmt::QuoteKeys_,
      Fmt::VecOpen(), Fmt::VecDelim(), Fmt::VecClose(),
      Fmt::UDTOpen(), Fmt::KeyDelim(), Fmt::KVDelim(), Fmt::UDTClose(), int()) = 0>
  ZtVFmt(Fmt fmt) :
    scalar{fmt},
    dateScan{Fmt::DateScan_()},
    datePrint{Fmt::DatePrint_()},
    flagsDelim{Fmt::FlagsDelim()},
    compact{Fmt::Compact_},
    quoteKeys{Fmt::QuoteKeys_},
    vecOpen{Fmt::VecOpen()},
    vecDelim{Fmt::VecDelim()},
    vecClose{Fmt::VecClose()},
    udtOpen{Fmt::UDTOpen()},
    keyDelim{Fmt::KeyDelim()},
    kvDelim{Fmt::KVDelim()},
    udtClose{Fmt::UDTClose()} { }

  ZtVFmt(const ZtVFmt &) = default;
  ZtVFmt &operator =(const ZtVFmt &) = default;
  ZtVFmt(ZtVFmt &&) = default;
  ZtVFmt &operator =(ZtVFmt &&) = default;
};

#endif /* ZtFmt_HH */

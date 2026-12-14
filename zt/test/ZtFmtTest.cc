//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZtFmt.hh>
#include <zof/ZtString.hh>

using namespace ZuTestUtil;

static constexpr ZuCSpan customFlagsDelim() { return "/"; }
static constexpr ZuCSpan customVecOpen() { return "<"; }
static constexpr ZuCSpan customVecDelim() { return ";"; }
static constexpr ZuCSpan customVecClose() { return ">"; }

using CustomFmt = ZtFmt::Vec<
  customVecOpen,
  customVecDelim,
  customVecClose,
  ZtFmt::Flags<customFlagsDelim>>;

struct RecordFmt : CustomFmt {
  static constexpr ZuCSpan UDTOpen() { return "{{"; }
  static constexpr ZuCSpan UDTClose() { return "}}"; }
  static constexpr ZuCSpan KeyDelim() { return "=>"; }
  static constexpr ZuCSpan KVDelim() { return ";;"; }
};

struct KeyFmt : ZtFmt::Default {
  static constexpr ZuCSpan KeyDelim() { return "="; }
};

struct PairFmt : ZtFmt::Default {
  static constexpr ZuCSpan KVDelim() { return ";"; }
};

void testRuntimeDefaults()
{
  ZuTestScope(testRuntimeDefaults);

  ZtVFmt v;
  ZuCheck(!v.compact);
  ZuCheck(!v.quoteKeys);
  ZuCheck(v.flagsDelim == "|");
  ZuCheck(v.vecOpen == "[");
  ZuCheck(v.vecDelim == ",");
  ZuCheck(v.vecClose == "]");
  ZuCheck(v.udtOpen == "{" && v.udtClose == "}");
  ZuCheck(v.keyDelim == ":" && v.kvDelim == ",");

  ZtVFmt vFromFmt{ZtFmt::Default{}};
  ZuCheck(!vFromFmt.compact);
  ZuCheck(!vFromFmt.quoteKeys);
  ZuCheck(vFromFmt.flagsDelim == "|");
  ZuCheck(vFromFmt.vecOpen == "[");
  ZuCheck(vFromFmt.vecDelim == ",");
  ZuCheck(vFromFmt.vecClose == "]");
  ZuCheck(vFromFmt.udtOpen == v.udtOpen && vFromFmt.udtClose == v.udtClose);
  ZuCheck(vFromFmt.keyDelim == v.keyDelim && vFromFmt.kvDelim == v.kvDelim);

  ZtVFmt compact{ZtFmt::QuoteKeys<ZtFmt::Compact<CustomFmt>>{}};
  ZuCheck(compact.compact && compact.quoteKeys && compact.vecDelim == ";");
}

void testCustomFmtProjection()
{
  ZuTestScope(testCustomFmtProjection);

  ZtVFmt v{RecordFmt{}};
  ZuCheck(v.flagsDelim == "/");
  ZuCheck(v.vecOpen == "<");
  ZuCheck(v.vecDelim == ";");
  ZuCheck(v.vecClose == ">");
  ZuCheck(v.udtOpen == "{{" && v.udtClose == "}}");
  ZuCheck(v.keyDelim == "=>" && v.kvDelim == ";;");
  ZtVFmt key{KeyFmt{}};
  ZuCheck(key.keyDelim == "=" && key.kvDelim == "," && key.vecDelim == ",");
  ZtVFmt pair{PairFmt{}};
  ZuCheck(pair.keyDelim == ":" && pair.kvDelim == ";" && pair.vecDelim == ",");
}

void testRuntimeConversion()
{
  ZuTestScope(testRuntimeConversion);
  struct RuntimeFmt {
    ZtString<>	key = "=>";
    ZtString<>	pairs = ";;";

    operator ZtVFmt() const {
      ZtVFmt fmt;
      fmt.keyDelim = key;
      fmt.kvDelim = pairs;
      return fmt;
    }
  } custom;
  ZtVFmt v = custom;
  ZuCheck(v.keyDelim == "=>" && v.keyDelim.data() == custom.key.data());
  ZuCheck(v.kvDelim == ";;" && v.kvDelim.data() == custom.pairs.data());
}

template <typename Fmt> void checkScalarDefaults()
{
  ZuTestScope(checkScalarDefaults);
  ZtVFmt v{Fmt{}};
  ZuCheck(v.flagsDelim == "|");
  ZuCheck(v.vecOpen == "[" && v.vecDelim == "," && v.vecClose == "]");
  ZtString<> text;
  text << ZuDateTime{2026, 10, 1, 12, 34, 56, 123456789}.fmt(Fmt::DatePrint_());
  ZuCheck(text == "2026/10/01 12:34:56.123456789");
}

void testScalarDefaults()
{
  ZuTestScope(testScalarDefaults);
  ZuTestCall((checkScalarDefaults<ZtFmt::Left<20>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::Right<20>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::Frac<20, 3>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::Hex<>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::HexEnable<false>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::Comma<>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::Alt<>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::AltEnable<false>>));
  ZuTestCall((checkScalarDefaults<ZtFmt::FP<3>>));

  const ZtVFmt custom{ZtFmt::Right<20, ' ', ZtFmt::Comma<';', CustomFmt>>{}};
  ZuCheck(custom.scalar.width() == 20 && custom.scalar.pad() == ' ' &&
    custom.scalar.comma() == ';');
  ZuCheck(custom.flagsDelim == "/" && custom.vecOpen == "<" &&
    custom.vecDelim == ";" && custom.vecClose == ">");
  ZtString<> text;
  text << ZuBox<int64_t>{1234567}.fmt<ZtFmt::Comma<>>();
  ZuCheck(text == "1,234,567");
  text.length(0);
  text << ZuBox<int64_t>{1234567}.fmt<ZtFmt::Comma<'_'>>();
  ZuCheck(text == "1_234_567");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testRuntimeDefaults);
  ZuTestCall(testCustomFmtProjection);
  ZuTestCall(testRuntimeConversion);
  ZuTestCall(testScalarDefaults);
  return 0;
}

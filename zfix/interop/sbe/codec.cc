//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdio.h>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZfixSBE.hh>

using namespace ZuFieldProp;
using namespace ZfixSBE;

namespace CodecPeer {

struct Level {
  uint8_t	side;
  int64_t	price;
  uint32_t	quantity;
  ZuCSpan	venue;
};
ZfStruct(, (Level, SBE),
  (side,	(SBE::ID<3>),				UInt8),
  (price,	(SBE::ID<4>),				Int64),
  (quantity,	(SBE::ID<5>),				UInt32),
  (venue,	(SBE::ID<6>, SBE::VarData<uint16_t>),	String));

struct Quote {
  uint64_t	quoteId;
  ZtArray<Level>	levels;
  ZtString<>	symbol;
  ZuCSpan	note;
};
ZfStruct(, (Quote, SBE),
  (quoteId,	(SBE::ID<1>),				UInt64),
  (levels,	(SBE::ID<2>, SBE::Group<Level>),		UDTVec),
  (symbol,	(SBE::ID<7>, SBE::VarData<uint16_t>),	String),
  (note,	(SBE::ID<8>, SBE::VarData<uint16_t>),	String));

struct Order {
  uint32_t	token;
  int32_t	lots;
  ZuBSpan	annotation;
};
ZfStruct(, (Order, SBE),
  (token,	(SBE::ID<5>),				UInt32),
  (lots,	(SBE::ID<6>),				Int32),
  (annotation,	(SBE::ID<7>, SBE::VarData<uint16_t>),	Bytes));

struct Market {
  uint16_t	marketId;
  ZtArray<Order>	orders;
  ZuBSpan	marker;
};
ZfStruct(, (Market, SBE),
  (marketId,	(SBE::ID<3>),				UInt16),
  (orders,	(SBE::ID<4>, SBE::Group<Order>),		UDTVec),
  (marker,	(SBE::ID<8>, SBE::VarData<uint16_t>),	Bytes));

struct Check {
  uint16_t	code;
};
ZfStruct(, (Check, SBE), (code, (SBE::ID<10>), UInt16));

struct Book {
  uint32_t		catalogId;
  ZtArray<Market>	markets;
  ZtArray<Check>	checks;
  ZuBSpan		payload;
};
ZfStruct(, (Book, SBE),
  (catalogId,	(SBE::ID<1>),				UInt32),
  (markets,	(SBE::ID<2>, SBE::Group<Market>),	UDTVec),
  (checks,	(SBE::ID<9>, SBE::Group<Check>),		UDTVec),
  (payload,	(SBE::ID<11>, SBE::VarData<uint16_t>),	Bytes));

static Quote sampleQuote()
{
  Quote quote{.quoteId = 0x0102030405060708, .symbol = "EUR/USD"};
  quote.levels.push(Level{1, -73, 17, "X"});
  quote.levels.push(Level{2, 81, 300, "\xce\xbc"});
  return quote;
}

static constexpr uint8_t Annotation[] = {0, 0xff, 0x80};
static constexpr uint8_t Marker[] = {0xff, 0, 'Q'};
static constexpr auto Payload = [] {
  struct Bytes { uint8_t octets[259]; };
  Bytes result{};
  for (unsigned i = 0; i < 256; ++i) result.octets[i] = uint8_t(i);
  result.octets[256] = 0x80; result.octets[257] = 0xff;
  return result;
}();

static Book sampleBook()
{
  Book book{.catalogId = 0x01234567, .payload = Payload.octets};
  Market first{.marketId = 0x1234, .marker = Marker};
  first.orders.push(Order{0x55667788, -7, Annotation});
  first.orders.push(Order{0x10111213, 513, {}});
  book.markets.push(ZuMv(first));
  book.markets.push(Market{.marketId = 0x6688});
  book.checks.push(Check{0x7fee});
  book.checks.push(Check{0x1122});
  return book;
}

static bool same(const Quote &a, const Quote &b)
{
  if (a.quoteId != b.quoteId || a.symbol != b.symbol || a.note != b.note ||
    a.levels.length() != b.levels.length()) return false;
  for (unsigned i = 0; i < a.levels.length(); ++i) {
    auto &left = a.levels[i], &right = b.levels[i];
    if (left.side != right.side || left.price != right.price ||
      left.quantity != right.quantity || left.venue != right.venue) return false;
  }
  return true;
}

static bool same(const Book &a, const Book &b)
{
  if (a.catalogId != b.catalogId || a.payload != b.payload ||
    a.markets.length() != b.markets.length() || a.checks.length() != b.checks.length())
    return false;
  for (unsigned i = 0; i < a.markets.length(); ++i) {
    auto &left = a.markets[i], &right = b.markets[i];
    if (left.marketId != right.marketId || left.marker != right.marker ||
      left.orders.length() != right.orders.length()) return false;
    for (unsigned j = 0; j < left.orders.length(); ++j) {
      auto &x = left.orders[j], &y = right.orders[j];
      if (x.token != y.token || x.lots != y.lots || x.annotation != y.annotation) return false;
    }
  }
  for (unsigned i = 0; i < a.checks.length(); ++i)
    if (a.checks[i].code != b.checks[i].code) return false;
  return true;
}

template <typename Entry>
static bool exchange(bool writing, const char *path, const typename Entry::Object &expected)
{
  uint8_t bytes[1024];
  auto file = fopen(path, writing ? "wb" : "rb");
  if (!file) return false;
  bool ok;
  if (writing) {
    auto result = save<Entry>(bytes, expected);
    ok = result && fwrite(bytes, 1, result.extent, file) == result.extent;
  } else {
    auto length = fread(bytes, 1, sizeof(bytes), file);
    typename Entry::Object object{};
    auto result = load<Entry>(ZuBSpan(bytes, length), object);
    ok = feof(file) && !ferror(file) && result && result.extent == length &&
      same(object, expected);
    if constexpr (ZuIsSame<typename Entry::Object, Quote>{})
      if (ok) {
	auto venue = object.levels[0].venue;
	ok = venue.data() == reinterpret_cast<const char *>(bytes + 35);
	bytes[35] = 'Z';
	memset(bytes + length - object.symbol.length() - 2, 0, object.symbol.length());
	ok &= venue == "Z" && object.symbol == expected.symbol;
      }
  }
  return fclose(file) == 0 && ok;
}

template <unsigned Order>
static bool run(bool writing, ZuCSpan fixture, const char *path)
{
  using WireSchema = Schema<0, Order>;
  if (fixture == "quote") return exchange<MT<Quote, 41, 1, WireSchema>>(
    writing, path, sampleQuote());
  if (fixture == "book") return exchange<MT<Book, 42, 1, WireSchema>>(
    writing, path, sampleBook());
  return false;
}

} // CodecPeer

int main(int argc, char **argv)
{
  if (argc != 5 || (ZuCSpan(argv[1]) != "write" && ZuCSpan(argv[1]) != "read")) {
    fputs("usage: codec write|read little|big quote|book path\n", stderr);
    return 2;
  }
  bool writing = ZuCSpan(argv[1]) == "write";
  ZuCSpan order = argv[2], fixture = argv[3];
  bool ok = order == "little" ? CodecPeer::run<ByteOrder::Little>(writing, fixture, argv[4]) :
    order == "big" && CodecPeer::run<ByteOrder::Big>(writing, fixture, argv[4]);
  if (!ok) fprintf(stderr, "native %s failed for %s %s\n", argv[1], argv[2], argv[3]);
  return !ok;
}

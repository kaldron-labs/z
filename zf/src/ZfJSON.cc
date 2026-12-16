//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <limits.h>

#include <zof/ZuDecimal.hh>
#include <zof/ZuDecimalFn.hh>

#include <zof/ZfJSON.hh>

namespace ZfJSON {

int64_t bos(ZuCSpan span) {
  uint64_t n = span.length();

  if (ZuUnlikely(!n)) return -1;

  char c;

  for (uint64_t o = 0; o < n; o++) {
    c = span[o];
    if (ZuLikely(c == '"')) return o + 1;
    if (!isspace__(c)) return -1;
  }
  return -1;
}

ZuTuple<int64_t, int64_t> eos(ZuSpan<char> span) {
  const uint64_t len = span.length();
  if (ZuUnlikely(!len || len > uint64_t(INT64_MAX))) return {-1, -1};
  const int64_t n = len;

  // fast path
  int64_t i;
  for (i = 0; i < n; i++) {
    char c = span[i];
    if (ZuUnlikely(c == '"')) {
      span[i] = 0;
      return {i, i + 1};
    }
    if (ZuUnlikely(c == '\\')) goto slow;
  }
  goto bad;

slow:
  // slow path - span[i] == '\\' is a precondition
  {
    auto o = i;
    while (i < n) {
      char c = span[i];
      if (ZuUnlikely(c == '"')) {
	++i;
	memset(&span[o], 0, i - o); // terminate and pad with zeros
	return {o, i};
      }
      if (ZuUnlikely(c == '\\')) {
	if (ZuUnlikely(++i >= n)) break;
	c = span[i];
	switch (c) {
	  case 'b': c = '\b'; break;
	  case 'f': c = '\f'; break;
	  case 'n': c = '\n'; break;
	  case 'r': c = '\r'; break;
	  case 't': c = '\t'; break;
	  case 'u': {
	    using Fmt = ZuFmt::Hex<1, ZuFmt::Right<4>>;
	    if (ZuUnlikely(n - i <= 5)) goto bad;
	    uint16_t u16[2];
	    i += ZuBoxed(u16[0]).scan<Fmt>(ZuCSpan{&span[++i], 4});
	    if (ZuUTF16::in(u16[0]) == 2) {
	      if (ZuUnlikely(n - i <= 6)) goto bad;
	      if (span[i] != '\\') goto bad;
	      if (span[++i] != 'u') goto bad;
	      i += ZuBoxed(u16[1]).scan<Fmt>(ZuCSpan{&span[++i], 4});
	    }
	    uint32_t u32;
	    if (!ZuUTF16::in(&u16[0], 2, u32)) goto bad;
	    o += ZuUTF8::out(reinterpret_cast<uint8_t *>(&span[o]), n - o, u32);
	    continue;
	  } break;
	  default: break;
	}
      }
      ++i;
      span[o++] = c; // o < i is guaranteed
    }
  }

bad:
  return {-1, -1};
}

namespace Key {
  // UTF8 / ASCII, which is all we care about
  static constexpr const uint8_t lookup_[] = {
    0x10, 0x00, 0xff, 0x03, 0xfe, 0xff, 0xff, 0x87, 0xfe, 0xff, 0xff, 0x07
  };

  ZuInline constexpr bool is(uint8_t c) {
    c -= 32;
    return c > 94 ? false : bool(lookup_[c>>3] & (1<<(c & 7)));
  }
}

int64_t bok(ZuCSpan span) {
  uint64_t n = span.length();

  if (ZuUnlikely(!n)) return -1;

  char c;

  for (uint64_t o = 0; o < n; o++) {
    c = span[o];
    if (Key::is(c)) return o;
    if (!isspace__(c)) return -1;
  }
  return -1;
}

uint64_t eok(ZuCSpan span) { // no error return possible
  uint64_t n = span.length();

  char c;
  uint64_t o;

  for (o = 0; o < n; o++) {
    c = span[o];
    if (!Key::is(c)) break;
  }
  return o;
}

// beginning of top-level
ZuTuple<int64_t, int> botl(ZuCSpan span) {
  uint64_t n = span.length();

  if (ZuUnlikely(n < 2)) goto bad; // minimum is {} or []

  {
    char c;

    for (uint64_t o = 0; o < n; o++) {
      c = span[o];
      if (ZuLikely(c == '{')) return {o + 1, ValueTC::Object};
      if (ZuLikely(c == '[')) return {o + 1, ValueTC::Array};
      if (!isspace__(c)) break;
    }
  }

bad:
  return {-1, -1};
}

int64_t boc(ZuCSpan span) {
  uint64_t n = span.length();
  for (uint64_t o = 0; o < n; o++) {
    char c = span[o];
    if (ZuLikely(c == ':')) return o + 1;
    if (!isspace__(c)) break;
  }
  return -1;
}

namespace ValueTC {
  enum { W = -1, WhiteSpace = W };
  enum { B = -2, Bad = B };

  // UTF8 / ASCII, which is all we care about here
  static constexpr const int8_t lookup_[] = {
    B, B, B, B, B, B, B, B, B, W, W, W, W, W, B, B,
    B, B, B, B, B, B, B, B, B, B, B, B, B, B, B, B,
    W, B, S, B, B, B, B, B, B, B, B, B, B, N, B, B,
    N, N, N, N, N, N, N, N, N, N, B, B, B, B, B, B,
    B, B, B, B, B, B, B, B, B, N, B, B, B, B, N, B,
    B, B, B, B, B, B, B, B, B, B, B, A, B, B, B, B,
    B, B, B, B, B, B, F, B, B, N, B, B, B, B, N, B,
    B, B, B, B, T, B, B, B, B, B, B, O, B, B
  };

  ZuInline constexpr int lookup(uint8_t c) {
    return c > 126 ? B : lookup_[c];
  }
}

ZuTuple<int64_t, int> bov(ZuCSpan span) {
  uint64_t n = span.length();

  if (ZuUnlikely(!n)) goto bad;

  uint64_t o;

  for (o = 0; o < n; o++) {
    char c = span[o];
    int tc = ValueTC::lookup(c);
    if (tc == ValueTC::WhiteSpace) continue;
    if (tc == ValueTC::Bad) goto bad;
    if (c == 'n') { // null / nan ambiguity
      if (o + 1 >= n) goto bad;
      c = span[o + 1];
      if (c == 'u') return {o, ValueTC::Null};
    }
    switch (tc) {
      case ValueTC::Array:
      case ValueTC::Object:
      case ValueTC::String:
	++o;
	break;
    }
    return {o, tc};
  }
bad:
  return {-1, -1};
}

int eov_Null(ZuCSpan span) {
  uint64_t n = span.length();

  if (ZuUnlikely(n < 4)) return -1;
  if (ZuUnlikely(
      span[1] != 'u' ||
      span[2] != 'l' ||
      span[3] != 'l')) return -1;
  return 4;
}

// this implementation intentionally permits
// - trailing commas as in [a,b,]
ZuTuple<int64_t, ZuPtr<AnyNode>> eov_Array(ZuSpan<char> span) {
  if (ZuUnlikely(!span)) return {-1, nullptr};
  auto begin = span.begin();
  auto end = span.end();
  auto node = newNode<AnyNode::Array>();
  auto &array = node->data;
  int64_t o;
  for (;;) {
    // value
    auto bv = bov(span);
    if (ZuUnlikely((o = bv.p<0>()) < 0)) goto next;
    span.offset(o);
    switch (bv.p<1>()) {
      case ValueTC::Null:
	if ((o = eov_Null(span)) < 0) goto bad;
	array.push(newNode<AnyNode::Null>());
	span.offset(o);
	break;
      case ValueTC::Array: {
	auto ev = eov_Array(span);
	if ((o = ev.p<0>()) < 0) goto bad;
	array.push(ZuMv(ev.p<1>()));
	span.offset(o);
      } break;
      case ValueTC::Object: {
	auto ev = eov_Object(span);
	if ((o = ev.p<0>()) < 0) goto bad;
	array.push(ZuMv(ev.p<1>()));
	span.offset(o);
      } break;
      case ValueTC::String: {
	auto ev = eos({&span[0], span.length()});
	if ((o = ev.p<0>()) < 0) goto bad;
	array.push(newNode<AnyNode::String>(
	    ZuSpan<char>(&span[0], o)));
	span.offset(ev.p<1>());
      } break;
      case ValueTC::Number:
	if ((o = eov_Number(span)) < 0) goto bad;
	array.push(newNode<AnyNode::Number>(
	    ZuSpan<char>(&span[0], o)));
	span.offset(o);
        break;
      case ValueTC::True:
	if ((o = eov_True(span)) < 0) goto bad;
	array.push(newNode<AnyNode::True>());
	span.offset(o);
	break;
      case ValueTC::False:
	if ((o = eov_False(span)) < 0) goto bad;
	array.push(newNode<AnyNode::False>());
	span.offset(o);
	break;
    }
next:
    // comma or closing
    auto bd = bod<']'>(span);
    if ((o = bd.p<0>()) < 0) goto bad;
    span.offset(o);
    if (bd.p<1>() == ']') break;
  }
  if (span) end = span.begin();
  return {end - begin, ZuMv(node)};
bad:
  return {-1, nullptr};
}

// this implementation intentionally permits
// - trailing commas: {"a":"b",}
// - skipped fields: {"a":"b",,"c":"d"}
// - unquoted keys: {a:"b"}
ZuTuple<int64_t, ZuPtr<AnyNode>> eov_Object(ZuSpan<char> span) {
  if (ZuUnlikely(!span)) return {-1, nullptr};
  auto begin = span.begin();
  auto end = span.end();
  auto node = newNode<AnyNode::Object>();
  auto &object = node->data;
  ZuCSpan key;
  ZuPtr<AnyNode> value;
  int64_t o;
  for (;;) {
    // key
    if ((o = bos(span)) < 0) { // permit unquoted keys
      if ((o = bok(span)) < 0) goto next; // permit {} {k:v,} etc.
      span.offset(o);
      o = eok(span);
      key = ZuCSpan(&span[0], o);
      span.offset(o);
    } else {
      span.offset(o);
      {
	auto ek = eos({&span[0], span.length()});
	if ((o = ek.p<0>()) < 0) goto bad;
	key = ZuCSpan(&span[0], o);
	span.offset(ek.p<1>());
      }
    }
    // colon
    if ((o = boc(span)) < 0) goto bad;
    span.offset(o);
    {
      // value
      auto bv = bov(span);
      if ((o = bv.p<0>()) < 0) goto bad;
      span.offset(o);
      switch (bv.p<1>()) {
	case ValueTC::Null:
	  if ((o = eov_Null(span)) < 0) goto bad;
	  value = newNode<AnyNode::Null>();
	  span.offset(o);
	  break;
	case ValueTC::Array: {
	  auto ev = eov_Array(span);
	  if ((o = ev.p<0>()) < 0) goto bad;
	  value = ZuMv(ev.p<1>());
	  span.offset(o);
	} break;
	case ValueTC::Object: {
	  auto ev = eov_Object(span);
	  if ((o = ev.p<0>()) < 0) goto bad;
	  value = ZuMv(ev.p<1>());
	  span.offset(o);
	} break;
	case ValueTC::String: {
	  auto ev = eos({&span[0], span.length()});
	  if ((o = ev.p<0>()) < 0) goto bad;
	  value = newNode<AnyNode::String>(
	    ZuSpan<char>(&span[0], o));
	  span.offset(ev.p<1>());
	} break;
	case ValueTC::Number:
	  if ((o = eov_Number(span)) < 0) goto bad;
	  value = newNode<AnyNode::Number>(
	    ZuSpan<char>(&span[0], o));
	  span.offset(o);
	  break;
	case ValueTC::True:
	  if ((o = eov_True(span)) < 0) goto bad;
	  value = newNode<AnyNode::True>();
	  span.offset(o);
	  break;
	case ValueTC::False:
	  if ((o = eov_False(span)) < 0) goto bad;
	  value = newNode<AnyNode::False>();
	  span.offset(o);
	  break;
      }
      object.push(AnyNode::Field{key, ZuMv(value)});
    }
next:
    // comma or closing
    auto bd = bod<'}'>(span);
    if ((o = bd.p<0>()) < 0) goto bad;
    span.offset(o);
    if (bd.p<1>() == '}') break;
  }
  if (span) end = span.begin();
  return {end - begin, ZuMv(node)};
bad:
  return {-1, nullptr};
}

int64_t eov_Number(ZuCSpan span) {
  uint64_t n = span.length();
  if (!n) return -1;

  uint64_t o = 0;
  char c;

  // scan value
  c = span[o];
  if (c == '-') {
    if (++o >= n) return -1;
    c = span[o];
  }
  if (c == '.') goto ldot; // permits leading .
  if (c < '0' || c > '9') return -1;
  while (++o < n) {
    c = span[o];
    if (c < '0' || c > '9') goto dot;
  }
  goto end;
dot:
  if (o < n && c == '.') {
ldot:
    while (++o < n) {
      c = span[o];
      if (c < '0' || c > '9') goto exp; // permits trailing .
    }
    goto end;
  }
exp:
  if (c == 'e' || c == 'E') {
    if (++o >= n) return -1;
    c = span[o];
    if (c == '+' || c == '-') {
      if (++o >= n) return -1;
      c = span[o];
    }
    if (c < '0' || c > '9') return -1;
    while (++o < n) {
      c = span[o];
      if (c < '0' || c > '9') break;
    }
  }
end:
  if (!o) return -1;
  return o;
}

// Apply the exponent before retaining digits or doing arithmetic on the value.
bool scaledMagnitude(
  ZuCSpan digits, int64_t trailing, uint128_t maximum, uint128_t &out)
{
  auto begin = digits.begin();
  auto end = digits.end();
  while (trailing < 0 && end != begin) {
    char c = *--end;
    if (c != '.' && c != '_') ++trailing;
  }
  uint128_t value = 0;
  for (auto p = begin; p != end; ++p) {
    char c = *p;
    if (c == '.' || c == '_') continue;
    unsigned digit = c - '0';
    if (value > maximum/10 || (value == maximum/10 && digit > maximum%10))
      return false;
    value = value * 10 + digit;
  }
  if (value && trailing > 0) {
    if (trailing > 38) return false;
    auto power = ZuDecimalFn::pow10_128(unsigned(trailing));
    if (value > maximum/power) return false;
    value *= power;
  }
  out = value;
  return true;
}

ZuTuple<int, uint128_t, bool> eov_Scaled(
  ZuCSpan span, unsigned scale, uint128_t positive, uint128_t negative)
{
  auto end = eov_Number(span);
  if (end < 0 || end > INT_MAX) return {-1, 0, false};
  bool minus = span[0] == '-';
  unsigned i = minus, fraction = 0;
  bool dot = false;
  for (; i < unsigned(end); ++i) {
    char c = span[i];
    if (c == 'e' || c == 'E') break;
    if (c == '.') dot = true;
    else if (dot) ++fraction;
  }
  auto digits = ZuCSpan{span.data() + minus, i - minus};
  int64_t exp = 0;
  if (i < unsigned(end)) {
    bool expNegative = span[++i] == '-';
    if (expNegative || span[i] == '+') ++i;
    for (; i < unsigned(end); ++i)
      if (exp < INT64_MAX/20) exp = exp * 10 + span[i] - '0';
    if (expNegative) exp = -exp;
  }
  uint128_t value;
  if (!scaledMagnitude(digits, exp - fraction + scale,
      minus ? negative : positive, value)) return {-1, 0, false};
  return {int(end), value, minus};
}

ZuTuple<int, ZuDecimal> eov_Decimal(ZuCSpan span) {
  if (span.length() >= 3 &&
      (span[0] == 'n' || span[0] == 'N') &&
      (span[1] == 'a' || span[1] == 'A') &&
      (span[2] == 'n' || span[2] == 'N')) return {3, ZuDecimal{}};

  auto r = eov_Scaled(span, 18, ZuDecimal::maximum(), ZuDecimal::maximum());
  if (r.p<0>() < 0) return {-1, ZuDecimal{}};
  int128_t value = r.p<1>();
  if (r.p<2>()) value = -value;
  return {r.p<0>(), ZuDecimal::Unscaled{value}};
}

ZuTuple<int, double> eov_Float(ZuCSpan span) {
  unsigned n = span.length();

  using Double = ZuBox<double>;

  Double d;

  // handle nan, NaN and +/- inf, Inf, infinity, Infinity
  {
    char c = span[0];
    if (c == 'n' || c == 'N') {
      if (n < 3) goto bad;
      c = span[1];
      if (c != 'a' && c != 'A') goto bad;
      c = span[2];
      if (c != 'n' && c != 'N') goto bad;
      return {3, Double{}};
    }
    bool negative, inf;
    if (c == '-') {
      negative = true;
      c = span[1];
      if (inf = c == 'i' || c == 'I') {
	--n;
	span.offset(1);
      }
    } else {
      negative = false;
      inf = c == 'i' || c == 'I';
    }
    if (inf) {
      unsigned o = 3;
      if ((c = span[1]) != 'n' && c != 'N') goto bad;
      if ((c = span[2]) != 'f' && c != 'F') goto bad;
      if (n >= 8 && ((c = span[3]) == 'i' || c == 'I')) {
	o = 8;
	if ((c = span[4]) != 'n' && c != 'N') goto bad;
	if ((c = span[5]) != 'i' && c != 'I') goto bad;
	if ((c = span[6]) != 't' && c != 'T') goto bad;
	if ((c = span[7]) != 'y' && c != 'Y') goto bad;
      }
      d = ZuCmp<double>::inf();
      return {o + negative, negative ? -d : d};
    }
  }

  {
    // scan value
    int o = d.scan(span);
    if (o < 0) goto bad;
    if (o >= n) return {o, d};

    // check for optional exponent
    char c = span[o];
    if (ZuLikely(c != 'e' && c != 'E')) return {o, d};

    // scan exponent
    if (++o + 1 > n) goto bad;
    if (span[o] == '+') { if (++o + 1 > n) goto bad; }
    span.offset(o);
    ZuBox<int> e;
    {
      int o_ = e.scan(span);
      if (o_ < 0) goto bad;
      o += o_;
    }
    if (ZuLikely(e)) {
      if (e < 0) d /= ZuDecimalFn::pow10_64(-e);
      else d *= ZuDecimalFn::pow10_64(e);
    }
    return {o, d};
  }

bad:
  return {-1, Double{}};
}

int eov_True(ZuCSpan span) {
  unsigned n = span.length();

  if (ZuUnlikely(n < 4)) return -1;
  if (ZuUnlikely(
      span[1] != 'r' ||
      span[2] != 'u' ||
      span[3] != 'e')) return -1;
  return 4;
}

int eov_False(ZuCSpan span) {
  unsigned n = span.length();

  if (ZuUnlikely(n < 5)) return -1;
  if (ZuUnlikely(
      span[1] != 'a' ||
      span[2] != 'l' ||
      span[3] != 's' ||
      span[4] != 'e')) return -1;
  return 5;
}

ZuTuple<int64_t, ZuPtr<AnyNode>> scan(ZuPtr<AnyNode> root, ZuSpan<char> span)
{
  if (ZuUnlikely(!span)) return {0, ZuMv(root)};

  auto begin = span.begin();
  auto end = span.end();
  int64_t o;
  auto tl = botl(span);
  if ((o = tl.p<0>()) < 0) goto bad;
  span.offset(o);
  {
    ZuPtr<AnyNode> node;
    switch (tl.p<1>()) {
      case ValueTC::Array: {
	auto ev = eov_Array(span);
	if ((o = ev.p<0>()) < 0) goto bad;
	span.offset(o);
	node = ZuMv(ev.p<1>());
      } break;
      case ValueTC::Object: {
	auto ev = eov_Object(span);
	if ((o = ev.p<0>()) < 0) goto bad;
	span.offset(o);
	node = ZuMv(ev.p<1>());
      } break;
    }
    if (span) end = span.begin();
    root->data<AnyNode::Array>().push(ZuMv(node));
    return {end - begin, ZuMv(root)};
  }
bad:
  return {-1, nullptr};
}

ZuTuple<int64_t, ZuPtr<AnyNode>> scan(ZuSpan<char> span)
{
  ZuPtr<AnyNode> root = newNode<AnyNode::Array>();

  return scan(ZuMv(root), span);
}

} // ZfJSON

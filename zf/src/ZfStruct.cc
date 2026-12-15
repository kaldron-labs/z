
//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfStruct

#include <zof/ZfStruct.hh>
#include <zof/ZuBase64URL.hh>

ZtEnumImplNS(ZfFieldTC);
ZtEnumImplNS(ZfVFieldProp);

namespace ZfStruct_ {

void printBytes(ZuVStream &s, ZuBSpan v, unsigned fmt)
{
  switch (fmt) {
    case ZtBytesFmt::Base32: s << Print::Base32{v}; break;
    case ZtBytesFmt::Hex: s << Print::Hex{v}; break;
    case ZtBytesFmt::Raw: s << Print::EscapedString{ZuCSpan{v}}; break;
    case ZtBytesFmt::Base64URL: {
      auto n = ZuBase64URL::enclen(v.length());
      auto buf = ZtScratch(ZtBArray<>, n);
      buf.length(n);
      buf.length(ZuBase64URL::encode(buf, v));
      s << ZuCSpan{buf};
      break;
    }
    default: s << Print::Base64{v}; break;
  }
}

uint64_t scanBytes(ZuSpan<uint8_t> dst, ZuCSpan s, unsigned fmt)
{
  s.trim();
  switch (fmt) {
    case ZtBytesFmt::Base32: return ZuBase32::decode(dst, ZuBSpan{s});
    case ZtBytesFmt::Hex: return ZuHex::decode(dst, ZuBSpan{s});
    case ZtBytesFmt::Raw:
      return Scan::string({reinterpret_cast<char *>(dst.data()), dst.length()}, s);
    case ZtBytesFmt::Base64URL: return ZuBase64URL::decode(dst, ZuBSpan{s});
    default: return ZuBase64::decode(dst, ZuBSpan{s});
  }
}

static unsigned unixWidth(unsigned unit)
{
  switch (unit) {
    case ZfFieldFmt::Sec: return 9;
    case ZfFieldFmt::MSec: return 6;
    case ZfFieldFmt::USec: return 3;
    default: return 0;
  }
}

static void printTimeFraction(ZuVStream &s, int64_t fraction, unsigned width, int ndp)
{
  unsigned n = ndp < 0 ? -int64_t(ndp) : ndp;
  if (n > width) n = width;
  char digits[9];
  auto factor = ZuDecimalFn::pow10_64(width);
  for (unsigned i = 0; i < n; ++i) {
    factor /= 10;
    digits[i] = '0' + fraction / factor;
    fraction %= factor;
  }
  if (ndp < 0)
    while (n && digits[n - 1] == '0') --n;
  if (n) s << '.' << ZuCSpan{digits, n};
}

void printTime(ZuVStream &s, const ZuDateTime &v, const ZfVFieldFmt &fmt)
{
  if (!*v) return;
  switch (fmt.timeFmt) {
    case ZfFieldFmt::ISO: s << v.fmt(ZmTLS<ZuDateTimeFmt::ISO>()); break;
    case ZfFieldFmt::CSV: s << v.fmt(ZmTLS<ZuDateTimeFmt::CSV>()); break;
    case ZfFieldFmt::FIX:
      s << v.fmt(ZmTLS<ZuDateTimeFmt::FIX<0>>());
      printTimeFraction(s, v.nsec(), 9, fmt.timeNDP);
      break;
    case ZfFieldFmt::Unix: {
      auto ns = int128_t(v.as_time_t()) * 1000000000 + v.nsec();
      if (ns < 0) { s << '-'; ns = -ns; }
      unsigned width = unixWidth(fmt.timeUnit);
      auto factor = ZuDecimalFn::pow10_64(width);
      s << ZuBoxed(ns / factor);
      printTimeFraction(s, ns % factor, width, fmt.timeNDP);
      break;
    }
  }
}

int scanTime(ZuDateTime &v, ZuCSpan s, const ZfVFieldFmt &fmt)
{
  switch (fmt.timeFmt) {
    case ZfFieldFmt::ISO: return v.scan(ZmTLS<ZuDateTimeScan::ISO>(), s);
    case ZfFieldFmt::CSV: return v.scan(ZmTLS<ZuDateTimeScan::CSV>(), s);
    case ZfFieldFmt::FIX: return v.scan(ZmTLS<ZuDateTimeScan::FIX>(), s);
    case ZfFieldFmt::Unix: {
      bool negative = s && s[0] == '-';
      unsigned start = negative || (s && s[0] == '+');
      unsigned n = start;
      int128_t ns = 0;
      while (n < s.length() && s[n] >= '0' && s[n] <= '9') {
	if (n - start == 28) return -1;
	ns = ns * 10 + s[n++] - '0';
      }
      if (n == start) return -1;
      auto factor = ZuDecimalFn::pow10_64(unixWidth(fmt.timeUnit));
      ns *= factor;
      if (n < s.length() && s[n] == '.') {
	++n;
	while (n < s.length() && s[n] >= '0' && s[n] <= '9') {
	  if ((factor /= 10)) ns += factor * (s[n] - '0');
	  ++n;
	}
      }
      if (negative) ns = -ns;
      auto sec = ns / 1000000000;
      auto frac = ns % 1000000000;
      if (frac < 0) { --sec; frac += 1000000000; }
      if (sec < int128_t(ZuCmp<int64_t>::minimum()) ||
	  sec > int128_t(ZuCmp<int64_t>::maximum())) return -1;
      v = ZuDateTime{ZuTime{int64_t(sec), int64_t(frac)}};
      return *v ? int(n) : -1;
    }
    default: return -1;
  }
}

} // ZfStruct_

namespace ZfStruct_::Scan {

enum { Body, Vector, UDT };
enum { End, Close, Delim, AltDelim, Error };

struct Boundary {
  uint64_t	pos;
  unsigned	token;
};

static Boundary boundary(
  ZuCSpan s, const ZtVFmt &fmt, unsigned outer,
  ZuCSpan delim = {}, ZuCSpan altDelim = {})
{
  uint128_t kinds = outer == Vector;
  unsigned nest = outer != Body;
  bool quoted = false;
  auto length = s.length();
  while (s) {
    char c = s[0];
    if (c == '\\') {
      s.offset(s.length() > 1 ? 2 : 1);
      continue;
    }
    if (c == '"') {
      quoted = !quoted;
      s.offset(1);
      continue;
    }
    if (quoted) {
      s.offset(1);
      continue;
    }

    auto matches = [&s](ZuCSpan token) { return token && s.match(token); };
    if (!nest) {
      if (matches(delim)) return {length - s.length(), Delim};
      if (matches(altDelim)) return {length - s.length(), AltDelim};
    }
    auto close = kinds & 1 ? fmt.vecClose : fmt.udtClose;
    if (nest && matches(close)) {
      kinds >>= 1;
      if (!--nest && outer != Body) return {length - s.length(), Close};
      s.offset(close.length());
      continue;
    }
    if (matches(fmt.vecClose) || matches(fmt.udtClose)) return {0, Error};
    bool vector = matches(fmt.vecOpen);
    if (vector || matches(fmt.udtOpen)) {
      if (nest == 128) return {0, Error};
      kinds = (kinds << 1) | uint128_t(vector);
      ++nest;
      s.offset((vector ? fmt.vecOpen : fmt.udtOpen).length());
    } else {
      s.offset(1);
    }
  }
  return {length, End};
}

int vec(ZuCSpan &s, const ZtVFmt &fmt)
{
  s.trim();
  if (!fmt.vecOpen || !s.match(fmt.vecOpen)) return -1;
  s.offset(fmt.vecOpen.length());
  auto end = boundary(s, fmt, Vector);
  if (end.token == Error) return -1;
  s.trunc(end.pos);
  return end.token == Close;
}

bool elem(ZuCSpan &s, const ZtVFmt &fmt)
{
  auto end = boundary(s, fmt, Body, fmt.vecDelim);
  if (end.token != Delim) return false;
  s.trunc(end.pos);
  return true;
}

bool udt(ZuCSpan &s, const ZtVFmt &fmt, ZuCSpan &body)
{
  auto tail = s;
  tail.trim();
  if (!fmt.udtOpen || !tail.match(fmt.udtOpen)) return false;
  tail.offset(fmt.udtOpen.length());
  auto end = boundary(tail, fmt, UDT);
  if (end.token != Close) return false;
  body = tail;
  body.trunc(end.pos);
  body.trim();
  tail.offset(end.pos + fmt.udtClose.length());
  s = tail;
  return true;
}

unsigned string(ZuSpan<char> dst, ZuCSpan &src)
{
  bool dblQuoted = false;
  bool sglQuoted = false;
  unsigned i = 0, j = 0;
  unsigned n = src.length();
  unsigned m = dst.length();

  while (i < n && j < m) {
    char c = src[i++];
    if (sglQuoted) {
      sglQuoted = false;
    } else {
      if (c == '\\') { sglQuoted = true; continue; }
      if (dblQuoted) {
	if (c == '"') { dblQuoted = false; continue; }
      } else {
	if (c == '"') { dblQuoted = true; continue; }
	if (isspace__(c)) { --i; break; }
      }
    }
    dst[j++] = c;
  }
  src.offset(i);
  return j;
}

unsigned strElem(
  ZuSpan<char> dst, ZuCSpan &src,
  ZuCSpan delim, ZuCSpan suffix)
{
  bool quoted = false;
  unsigned i = 0, j = 0;
  while (i < src.length() && j < dst.length()) {
    ZuCSpan tail{src.data() + i, src.length() - i};
    char c = tail[0];
    if (!quoted && (isspace__(c) ||
	(delim && tail.match(delim)) || (suffix && tail.match(suffix)))) break;
    ++i;
    if (c == '"') { quoted = !quoted; continue; }
    if (c == '\\') {
      if (i == src.length()) break;
      c = src[i++];
    }
    dst[j++] = c;
  }
  src.offset(i);
  return j;
}

} // ZfStruct_::Scan

void ZfStruct_::VecScan::scanUDT(
  void *o, unsigned i, ZuCSpan s, const ZfVField *field, const ZtVFmt &fmt)
{
  if (!(field->props & ZfVFieldProp::Mutable())) return;
  auto udt = field->type->info.udt;
  if (!udt->vecFn && !udt->nativeScan && udt->scan) {
    udt->scan(nullptr, o, i, s, fmt);
    return;
  }
  auto native = udt->nativeScan ? udt->scan : nullptr;
  if (!native && (!udt->vecFn || !udt->schema)) return;

  auto view = field->get.get<ZfFieldTC::UDTVec>(o, i);
  if (!view.writable()) return;
  struct Indexed {
    UDTVec	&view;
    uint64_t	index = 0;
  } indexed{view};
  scan<true>(s, fmt, [o, i, udt, native, &fmt, &indexed](ZuCSpan &s) {
    ZuCSpan body;
    if (!Scan::udt(s, fmt, body)) return false;
    if (native) {
      native([](void *ctx, unsigned, const void *v) {
	auto &indexed = *static_cast<Indexed *>(ctx);
	indexed.view[indexed.index] = v;
      }, &indexed, i, body, fmt);
    } else {
      auto element = udt->vecFn(o, i, indexed.index);
      if (!element) return false;
      udt->schema->scanBody(element, body, fmt);
    }
    ++indexed.index;
    return true;
  });
}

template <typename Fn>
static bool scanFields(
  const ZfVSchema *schema, ZuCSpan body, const ZtVFmt &fmt, Fn fn)
{
  using namespace ZfStruct_::Scan;
  body.trim();
  while (body) {
    auto key = boundary(body, fmt, Body, fmt.keyDelim, fmt.kvDelim);
    if (key.token != Delim) return false;
    auto id = body;
    id.trunc(key.pos);
    id.chomp();
    if (!id) return false;

    body.offset(key.pos + fmt.keyDelim.length());
    body.trim();
    auto end = boundary(body, fmt, Body, fmt.kvDelim);
    if (end.token != End && end.token != Delim) return false;
    if (schema) {
      int i;
      if (id.length() >= 2 && id[0] == '"' && id[id.length() - 1] == '"') {
	auto buf = ZmScratch(char, unsigned(id.length())); // scan bounded by INT_MAX
	buf.length(id.length());
	buf.length(string(buf, id));
	i = schema->lookupName(buf);
      } else
	i = schema->lookupName(id);
      if (i >= 0) {
	auto field = schema->fields[i];
	if (field->writable) {
	  auto value = body;
	  value.trunc(end.pos);
	  if (!fn(field, i, value)) return false;
	}
      }
    }
    if (end.token == End) break;
    body.offset(end.pos + fmt.kvDelim.length());
    body.trim();
  }
  return true;
}

static bool scanFields(
  const ZfVSchema *schema, void *o, ZuCSpan body, const ZtVFmt &fmt)
{
  return scanFields(o ? schema : nullptr, body, fmt, [o, &fmt](
    const ZfVField *field, unsigned i, ZuCSpan value) {
    ZuSwitch::dispatch<ZfFieldTC::N>(
      field->type->code, [field, o, i, value, &fmt](auto Code) {
	field->set.scan<Code>(o, i, value, field, fmt);
      });
    return true;
  });
}

ZfSchemaResult ZfSchemaData::scanSchema(ZuCSpan input, const ZtVFmt &fmt)
{
  ZuCSpan body, value;
  if (!ZfStruct_::Scan::udt(input, fmt, body) || input ||
      !scanFields(ZfSchema<ZfSchemaData>::instance(), body, fmt,
	[&value](const ZfVField *, unsigned, ZuCSpan field) {
	  if (value) return false;
	  value = field;
	  return true;
	}) || !value)
    return ZeEXCEPT(Error, "ZfVSchema", "invalid schema text");
  ZmRef<Storage> data = new Storage{};
  auto meta = ZfSchema<Storage>::instance();
  if (meta->scan(data.ptr_(), value, fmt) != int(value.length()))
    return ZeEXCEPT(Error, "ZfVSchema", "invalid schema storage");
  return loadSchema(ZuMv(data));
}

namespace ZfStruct_ {

// A missing right-hand object selects the field's default constant.
static bool equalField(const ZfVField *field, unsigned i, const void *l, const void *r)
{
  using namespace ZfFieldTC;
  return ZuSwitch::dispatch<N>(field->type->code, [field, i, l, r](auto code) {
    auto a = field->get.get<code>(l, i);
    auto b = r ? field->get.get<code>(r, i) :
      field->constant.get<code>(ZfVField::cget(ZfVFieldConstant::Deflt), i);
    if constexpr (IsVec<code>{}) {
      if (a.length() != b.length()) return false;
      for (uint64_t j = 0; j < a.length(); ++j) {
	if constexpr (code == ZfFieldTC::UDTVec) {
	  if (!equalRecord(field->type->info.udt->schema, a[j].get(), b[j].get())) return false;
	} else if (!equalValue<Elem<code>{}>(a[j].get(), b[j].get())) return false;
      }
      return true;
    } else if constexpr (code == UDT)
      return equalRecord(field->type->info.udt->schema, a, b);
    else
      return equalValue<code>(a, b);
  });
}

bool equalRecord(const ZfVSchema *schema, const void *l, const void *r)
{
  if (l == r) return true;
  if (!schema || !l || !r) return false;
  for (unsigned i = 0; i < schema->fields.length(); ++i)
    if (!equalField(schema->fields[i], i, l, r)) return false;
  return true;
}

} // ZfStruct_

bool ZfVSchema::omit(const void *o, unsigned i) const
{
  auto field = fields[i];
  if (auto omit = field->fmt->omit) return omit(o);
  return ZfStruct_::equalField(field, i, o, nullptr);
}

void ZfVSchema::scanBody(void *o, ZuCSpan body, const ZtVFmt &fmt) const
{
  if (scanFields(this, nullptr, body, fmt)) scanFields(this, o, body, fmt);
}

int ZfVSchema::scan(void *o, ZuCSpan s, const ZtVFmt &fmt) const
{
  using namespace ZfStruct_::Scan;
  s.trunc(recordLimit(s.length()));
  auto tail = s;
  ZuCSpan body;
  if (!udt(tail, fmt, body) || !scanFields(this, nullptr, body, fmt)) return -1;
  scanFields(this, o, body, fmt);
  return int(s.length() - tail.length());
}

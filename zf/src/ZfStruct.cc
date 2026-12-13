
//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfStruct

#include <zof/ZfStruct.hh>

ZtEnumImplNS(ZfFieldTC);
ZtEnumImplNS(ZfVFieldProp);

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
  auto udt = field->type->info.udt;
  auto native = udt->nativeScan ? udt->scan : nullptr;
  auto schema = !native && field->childSchema ? field->childSchema(field) : nullptr;
  if (!native && !schema) return;
  if (!(field->props & ZfVFieldProp::Mutable())) {
    if (field->loadUDT) field->loadUDT(o, i, s, field, fmt);
    return;
  }

  auto view = field->get.get<ZfFieldTC::UDTVec>(o, i);
  if (!view.writable() || (!native && !field->growUDT)) return;
  struct Indexed {
    UDTVec	&view;
    uint64_t	index = 0;
  } indexed{view};
  scan<true>(s, fmt, [o, i, field, native, schema, &fmt, &indexed](ZuCSpan &s) {
    ZuCSpan body;
    if (!Scan::udt(s, fmt, body)) return false;
    if (native) {
      native([](void *ctx, unsigned, const void *v) {
	auto &indexed = *static_cast<Indexed *>(ctx);
	indexed.view[indexed.index] = v;
      }, &indexed, i, body, fmt);
    } else {
      auto child = field->growUDT(o, i, indexed.index);
      if (!child) return false;
      schema->scanBody(child, body, fmt);
    }
    ++indexed.index;
    return true;
  });
}

static bool scanFields(
  const ZfAnySchema *schema, void *o, ZuCSpan body, const ZtVFmt &fmt)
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
    if (o) {
      int i = schema->lookup(id);
      if (i >= 0) {
	auto field = schema->fields[i];
	if (field->writable) {
	  auto value = body;
	  value.trunc(end.pos);
	  ZuSwitch::dispatch<ZfFieldTC::N>(
	    field->type->code, [field, o, i, value, &fmt](auto Code) {
	      field->set.scan<Code>(o, i, value, field, fmt);
	    });
	}
      }
    }
    if (end.token == End) break;
    body.offset(end.pos + fmt.kvDelim.length());
    body.trim();
  }
  return true;
}

void ZfAnySchema::scanBody(void *o, ZuCSpan body, const ZtVFmt &fmt) const
{
  if (scanFields(this, nullptr, body, fmt)) scanFields(this, o, body, fmt);
}

int ZfAnySchema::scan(void *o, ZuCSpan s, const ZtVFmt &fmt) const
{
  using namespace ZfStruct_::Scan;
  s.trunc(recordLimit(s.length()));
  auto tail = s;
  ZuCSpan body;
  if (!udt(tail, fmt, body) || !scanFields(this, nullptr, body, fmt)) return -1;
  scanFields(this, o, body, fmt);
  return int(s.length() - tail.length());
}


//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZfStruct

#include <zof/ZfStruct.hh>

ZtEnumImplNS(ZfFieldTC);
ZtEnumImplNS(ZfVFieldProp);

namespace ZfStruct_::Scan {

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

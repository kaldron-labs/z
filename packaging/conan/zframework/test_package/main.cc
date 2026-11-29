//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZuArray.hh>
#include <zlib/ZuDemangle.hh>

#ifdef Z_CONSUMER_ZM
#include <zlib/ZmDemangle.hh>
#endif

#ifdef Z_CONSUMER_ZT
#include <zlib/ZtRegex.hh>
#endif

int main()
{
  ZuCArray<32> text;
  text << ZuDemangle_{"_Z3foov"};
  if (ZuCSpan{text} != "foo()") return 1;
#ifdef Z_CONSUMER_ZM
  if (ZuCSpan{ZmDemangle_{"_Z3foov"}} != "foo()") return 2;
#endif
#ifdef Z_CONSUMER_ZT
  ZtRegexCaptures(captures, 1);
  if (ZtREGEX("^Z$").m("Z", captures) <= 0) return 3;
#endif
  return 0;
}

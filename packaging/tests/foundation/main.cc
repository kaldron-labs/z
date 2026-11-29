//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZmDemangle.hh>
#include <zlib/ZtRegex.hh>
#include <zlib/ZvCf.hh>

int main()
{
  static_assert(Z_VERSION > 0);
  if (ZuCSpan{ZmDemangle_{"_Z3foov"}} != "foo()") return 1;
  ZtRegexCaptures(captures, 1);
  if (ZtREGEX("^Z$").m("Z", captures) <= 0) return 2;
  auto config = ZvCf::load(Zi::Path{"sample.cf"});
  return config.p<0>() >= 0 && config.p<1>() ? 0 : 3;
}

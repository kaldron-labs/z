//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZmDemangle.hh>
#include <zlib/ZhttpURL.hh>
#include <zlib/ZtlsMD.hh>

int main()
{
  Zhttp::URL url;
  if (!url.assign("https://Example.com/path").ok()) return 1;
  if (url.url().host != "example.com" || url.url().port != 443) return 2;
  if (ZuCSpan{ZmDemangle_{"_Z3foov"}} != "foo()") return 3;
  Ztls::MD<> digest;
  digest.update("abc");
  uint8_t hash[Ztls::MD<>::Size];
  digest.finish(hash);
  return hash[0] == 0xba && hash[1] == 0x78 ? 0 : 4;
}

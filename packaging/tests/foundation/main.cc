//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZvCf.hh>

int main()
{
  ZuAssert(Z_VERSION > 0);
  auto config = ZvCf::load(Zi::Path{"sample.cf"});
  return config.p<0>() >= 0 && config.p<1>() ? 0 : 1;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZgrpcFrame.hh>

int main()
{
  uint8_t prefix[Zgrpc::PrefixSize];
  Zgrpc::framePrefix(prefix, 0x12345678);
  return prefix[0] == 0 && prefix[1] == 0x12 && prefix[2] == 0x34 &&
    prefix[3] == 0x56 && prefix[4] == 0x78 ? 0 : 1;
}

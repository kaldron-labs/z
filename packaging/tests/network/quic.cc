//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/Zquic.hh>

int main()
{
  Zquic::TransportParams params;
  params.maxIdleTimeout = 30000;
  uint8_t wire[128];
  int length = params.encode(wire, sizeof(wire));
  if (length <= 0 || unsigned(length) != params.encodedLength()) return 1;

  Zquic::TransportParams decoded;
  return decoded.decode(ZuBSpan{wire, unsigned(length)}) >= 0 &&
    decoded.maxIdleTimeout == params.maxIdleTimeout ? 0 : 2;
}

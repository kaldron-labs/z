//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/Ztcp.hh>

int main()
{
  Ztcp::lib_init();
  Ztcp::ClientParams params{nullptr, "Rx", "Tx"};
  return ZuCSpan{params.rxThread} == "Rx" && ZuCSpan{params.txThread} == "Tx" ? 0 : 1;
}

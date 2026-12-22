//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Network interface lookup

#ifndef ZiIf_HH
#define ZiIf_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#ifdef __linux__
#include <zof/ZuSpan.hh>

class ZiIP;
class ZiMReq;
#endif

namespace ZiIf {
  // Native interface name (the NetIO name on Windows). Zero means failure.
  ZiAPI unsigned nameToIndex(const char *name);

#ifdef __linux__
  // Parse interface;receive-group;send-group at startup. Hostnames may block.
  // The send group defaults to the receive group.
  ZiAPI bool mreq(
    ZuCSpan network, ZiMReq &membership, ZiIP &local, ZiIP &destination,
    ZuCSpan default4 = {}, ZuCSpan default6 = {});
#endif
}

#endif /* ZiIf_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Galois field maths.
//
// Copyright (c) 2006-2008 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef ZmqPGMGalois_HH
#define ZmqPGMGalois_HH

#include <limits.h>

#include <zof/ZuAssert.hh>

#include <zof/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

// GF(256) symbols also access the object representation of packet options.
using GF8 = unsigned char;
ZuAssert(CHAR_BIT == 8);

inline constexpr unsigned GFElements = unsigned(1) << CHAR_BIT;
inline constexpr unsigned GFMax = GFElements - 1;

extern const GF8 gflog[GFElements];
extern const GF8 gfantilog[GFElements];

#ifdef USE_GALOIS_MUL_LUT
extern const GF8 gftable[GFElements * GFElements];
#endif

// In a finite field with characteristic 2, addition and subtraction are
// identical, and are accomplished using the XOR operator.
static inline GF8 gfadd(GF8 a, GF8 b) { return a ^ b; }

static inline GF8 gfaddEquals(GF8 a, GF8 b) { return a ^= b; }

static inline GF8 gfsub(GF8 a, GF8 b) { return gfadd(a, b); }

static inline GF8 gfsubEquals(GF8 a, GF8 b) { return gfaddEquals(a, b); }

static inline GF8 gfmul(GF8 a, GF8 b)
{
  if (ZuUnlikely(!(a && b))) {
    return 0;
  }

#ifdef USE_GALOIS_MUL_LUT
  return gftable[a << 8 | b];
#else
  const unsigned sum = gflog[a] + gflog[b];
  return sum >= GFMax ? gfantilog[sum - GFMax] : gfantilog[sum];
#endif
}

static inline GF8 gfdiv(GF8 a, GF8 b)
{
  // C89 version
  const int sum = gflog[a] - gflog[b];
  if (ZuUnlikely(!a)) {
    return 0;
  }

  return sum < 0 ? gfantilog[sum + GFMax] : gfantilog[sum];
}

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMGalois_HH */

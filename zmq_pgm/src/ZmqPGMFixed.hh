//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Copyright (c) 2010 Miru Limited.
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

// Fixed-point arithmetic with 8 or 16 fractional bits

#ifndef ZmqPGMFixed_HH
#define ZmqPGMFixed_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <stdint.h>

namespace Zmq {
  using Fixed32 = uint_fast32_t;
}

namespace Zmq::PGMImpl {

constexpr Fixed32 fp8(unsigned v) { return v << 8; }
constexpr Fixed32 fp16(unsigned v) { return v << 16; }

constexpr unsigned fp8tou(Fixed32 v) { return (v + 128) >> 8; }
constexpr unsigned fp16tou(Fixed32 v) { return (v + 32768) >> 16; }

constexpr Fixed32 fp8mul(Fixed32 a, Fixed32 b) { return (uint64_t(a) * b + 128) >> 8; }
constexpr Fixed32 fp16mul(Fixed32 a, Fixed32 b) { return (uint64_t(a) * b + 32768) >> 16; }

// Keep one extra fractional bit for rounding the quotient.
constexpr Fixed32 fp8div(Fixed32 a, Fixed32 b) { return ((uint64_t(a) << 9) / b + 1) / 2; }
constexpr Fixed32 fp16div(Fixed32 a, Fixed32 b) { return ((uint64_t(a) << 17) / b + 1) / 2; }

constexpr Fixed32 fp16pow(Fixed32 base, Fixed32 exponent)
{
  Fixed32 result = fp16(1);
  for (; exponent; exponent >>= 1) {
    if (exponent & 1) result = fp16mul(result, base);
    base = fp16mul(base, base);
  }
  return result;
}

} // Zmq::PGMImpl

#endif /* ZmqPGMFixed_HH */

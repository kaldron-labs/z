//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM checksum routines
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

#ifndef ZmqPGMChecksum_HH
#define ZmqPGMChecksum_HH

#include <zof/ZuSpan.hh>

#include <zof/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

void checksumInit();
uint16_t csumFold(uint32_t);
uint32_t csumBlockAdd(uint32_t, uint32_t, uint16_t);
uint32_t csumPartial(ZuBSpan data, uint32_t sum = 0);
uint32_t csumPartialCopy(ZuBSpan src, ZuSpan<uint8_t> dst);

#if defined(__i386__) || defined(__i386) || defined(__x86_64__) || defined(__amd64)
static inline uint32_t add32_with_carry(uint32_t a, uint32_t b)
{
  __asm__(
    "addl %2, %0 \n\t"
    "adcl $0, %0"
    : "=r"(a)	       // output operands
    : "0"(a), "r"(b)); // input operands
  return a;
}
#elif defined(__sparc__) || defined(__sparc) || defined(__sparcv9)
static inline uint32_t add32_with_carry(uint32_t a, uint32_t b)
{
  __asm__(
    "addcc %2, %0, %0 \n\t"
    "addx %0, %%g0, %0"
    : "=r"(a)	     // output operands
    : "0"(a), "r"(b) // input operands
    : "cc");	     // list of clobbered registers
  return a;
}
#else
static inline uint32_t add32_with_carry(uint32_t a, uint32_t b)
{
  a += b;
  a = (a >> 16) + (a & 0xffff);
  return a;
}
#endif

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMChecksum_HH */

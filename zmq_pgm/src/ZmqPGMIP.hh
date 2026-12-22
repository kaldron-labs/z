//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Copyright (c) 1982, 1986, 1993
//      The Regents of the University of California.  All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions
// are met:
// 1. Redistributions of source code must retain the above copyright
//    notice, this list of conditions and the following disclaimer.
// 2. Redistributions in binary form must reproduce the above copyright
//    notice, this list of conditions and the following disclaimer in the
//    documentation and/or other materials provided with the distribution.
// 4. Neither the name of the University nor the names of its contributors
//    may be used to endorse or promote products derived from this software
//    without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
// ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
// OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
// HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
// LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
// OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
// SUCH DAMAGE.
//
// Copyright (c) 1996-1999 by Internet Software Consortium.
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND INTERNET SOFTWARE CONSORTIUM DISCLAIMS
// ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES
// OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL INTERNET SOFTWARE
// CONSORTIUM BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
// DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR
// PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS
// ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS
// SOFTWARE.

// IP and UDP wire headers for native and encapsulated PGM

#ifndef ZmqPGMIP_HH
#define ZmqPGMIP_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#endif

#include <zof/ZuAssert.hh>
#include <zof/ZuByteSwap.hh>

namespace Zmq::PGMImpl {

#pragma pack(push, 1)

struct IPv4Header {
  uint8_t		versionIHL;
  uint8_t		tos;
  ZuBigEndian<uint16_t>	length;
  ZuBigEndian<uint16_t>	id;
  ZuBigEndian<uint16_t>	fragment;
  uint8_t		ttl;
  uint8_t		protocol;
  ZuBigEndian<uint16_t>	checksum;
  in_addr		src, dst;

  constexpr unsigned version() const { return versionIHL >> 4; }
  constexpr unsigned headerLength() const { return (versionIHL & 15) * 4; }
};

struct IPv6Header {
  ZuBigEndian<uint32_t>	versionClassFlow;
  ZuBigEndian<uint16_t>	payloadLength;
  uint8_t		nextHeader;
  uint8_t		hopLimit;
  in6_addr		src, dst;
};

struct UDPHeader {
  ZuBigEndian<uint16_t>	srcPort, dstPort;
  ZuBigEndian<uint16_t>	length;
  ZuBigEndian<uint16_t>	checksum;
};

#pragma pack(pop)

ZuAssert(sizeof(IPv4Header) == 20);
ZuAssert(sizeof(IPv6Header) == 40);
ZuAssert(sizeof(UDPHeader) == 8);

namespace IPOption {
  enum {
    End = 0, Nop = 1, RecordRoute = 7, Timestamp = 68
  };
}

} // Zmq::PGMImpl

#endif /* ZmqPGMIP_HH */

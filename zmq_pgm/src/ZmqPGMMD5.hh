//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// MD5 hashing algorithm.
//
// MD5 original source GNU C Library:
// Includes functions to compute MD5 message digest of files or memory blocks
// according to the definition of MD5 in RFC 1321 from April 1992.
//
// Copyright (C) 1995, 1996, 2001, 2003 Free Software Foundation, Inc.
//
// This file is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//
// This file is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// General General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this file; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef ZmqPGMMD5_HH
#define ZmqPGMMD5_HH

#include <zof/ZuSpan.hh>

#include <zof/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

class MD5 {
public:
  void process_bytes(ZuBSpan bytes);
  void *finish_ctx(void *resbuf);

private:
  void process_block(const void *buffer, size_t len);
  void *read_ctx(void *resbuf) const;

  uint32_t			m_a = 0x67452301;
  uint32_t			m_b = 0xefcdab89;
  uint32_t			m_c = 0x98badcfe;
  uint32_t			m_d = 0x10325476;
  uint32_t			m_total[2]{};
  uint32_t			m_buflen = 0;
  alignas(uint32_t) char	m_buffer[128];
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMMD5_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Reed-Solomon forward error correction based on Vandermonde matrices
//
// Copyright (c) 2006-2010 Miru Limited.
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

#ifndef ZmqPGMReedSolomon_HH
#define ZmqPGMReedSolomon_HH

#include <zof/ZuDerive.hh>

#include <zof/ZtArray.hh>

#include <zof/ZmqPGMTypes.hh>
#include <zof/ZmqPGMGalois.hh>

namespace Zmq::PGMImpl {

struct ReedSolomon {
  ZuDerive(Generator, (ZtArray<GF8, ZtArrayHeapID<"Zmq.PGM.FecGenerator">>));
  ZuDerive(Recovery, (ZtArray<GF8, ZtArrayHeapID<"Zmq.PGM.FecRecovery">>));

  uint8_t	n, k; // RS(n, k)
  Generator	GM;
  Recovery	RM;

  ReedSolomon() = default;
  ReedSolomon(uint8_t n, uint8_t k);
  void encode(const GF8 **src, const uint8_t offset, GF8 *dst,
	      const uint16_t len);
  void decode_parity_inline(GF8 **block, const uint8_t *offsets,
			    const uint16_t len);
  void decode_parity_appended(GF8 **block, const uint8_t *offsets,
			      const uint16_t len);
};

inline constexpr uint8_t DefaultRSSize = 255;

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMReedSolomon_HH */

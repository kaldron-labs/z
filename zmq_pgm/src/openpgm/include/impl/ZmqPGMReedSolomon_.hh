/*
 * Reed-Solomon forward error correction based on Vandermonde matrices
 *
 * Copyright (c) 2006-2010 Miru Limited.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifndef ZmqPGMReedSolomon__HH
#define ZmqPGMReedSolomon__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


namespace Zmq::PGMImpl { struct ReedSolomon; }

#include <zof/ZtArray.hh>

#include <pgm/ZmqPGMTypes.hh>
#include <impl/ZmqPGMGalois_.hh>

namespace Zmq::PGMImpl {

struct ReedSolomon {
	using Generator = ZtArray<GF8, ZtArrayHeapID<"Zmq.PGM.FecGenerator">>;
	using Recovery = ZtArray<GF8, ZtArrayHeapID<"Zmq.PGM.FecRecovery">>;

	uint8_t		n, k;		/* RS(n, k) */
	Generator	GM;
	Recovery	RM;

	void create(const uint8_t n, const uint8_t k);
	void destroy();
	void encode(
		const GF8** __restrict__ src,
		const uint8_t offset,
		GF8* __restrict__ dst,
		const uint16_t len);
	void decode_parity_inline(
		GF8** __restrict__ block,
		const uint8_t* __restrict__ offsets,
		const uint16_t len);
	void decode_parity_appended(
		GF8** __restrict__ block,
		const uint8_t* __restrict__ offsets,
		const uint16_t len);
};

#define ZmqPGM_RS_DEFAULT_N	255

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMReedSolomon__HH */

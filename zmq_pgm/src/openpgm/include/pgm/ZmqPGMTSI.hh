/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * transport session ID helper functions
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

#ifndef ZmqPGMTSI_HH
#define ZmqPGMTSI_HH

namespace Zmq::PGMImpl { struct TSI; }

#include <zof/ZuArray.hh>
#include <zof/ZuByteSwap.hh>

#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMGSI.hh>

namespace Zmq::PGMImpl {

#define ZmqPGM_TSI_INIT		{ ZmqPGM_GSI_INIT, 0 }

struct alignas(uint16_t) TSI {
	GSI			gsi;		/* global session identifier */
	ZuBigEndian<uint16_t>	sport;
	  /* source port: a random number to help detect session re-starts */

	using Text = ZuArray<char, sizeof("000.000.000.000.000.000.00000")>;
	Text text() const;
	bool equals(const TSI&) const;
	friend bool operator==(const TSI& left, const TSI& right) {
		return left.equals(right);
	}
	uint32_t hash() const;
	bool is_null() const;
};

static_assert(sizeof(struct TSI) == 8);


} // namespace Zmq::PGMImpl

#endif /* ZmqPGMTSI_HH */

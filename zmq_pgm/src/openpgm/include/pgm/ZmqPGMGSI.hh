/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * global session ID helper functions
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

#ifndef ZmqPGMGSI_HH
#define ZmqPGMGSI_HH

namespace Zmq::PGMImpl { struct GSI; }

#include <zof/ZuBox.hh>

#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMError.hh>

namespace Zmq::PGMImpl {

#define ZmqPGM_GSI_INIT		{{ 0, 0, 0, 0, 0, 0 }}

struct GSI {
	uint8_t	identifier[6];

	bool create_from_data(const uint8_t* __restrict__ data, const size_t length);
	bool create_from_string(const char* __restrict__ str, ssize_t length);
	bool create_from_hostname(Error** __restrict__ error);
	bool create_from_addr(Error** __restrict__ error);
	bool equals(const GSI&) const;
	template <typename S> void print(S& out) const {
		out << ZuBoxed(identifier[0]);
		for (unsigned i = 1; i < sizeof(identifier); ++i)
			out << '.' << ZuBoxed(identifier[i]);
	}
	friend ZuPrintFn ZuPrintType(GSI *);
};

static_assert(sizeof(struct GSI) == 6);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMGSI_HH */

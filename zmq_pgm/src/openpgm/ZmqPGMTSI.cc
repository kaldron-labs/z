/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * transport session ID helper functions.
 *
 * Copyright (c) 2006-2011 Miru Limited.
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

#ifdef ZmqPGM_HAVE_CONFIG
#	include <ZmqPGMConfig.hh>
#endif
#include <stdio.h>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

TSI::Text
TSI::text() const
{
	Text out;
	out << gsi << '.' << ZuBoxed(uint16_t(sport));
	return out;
}

bool
TSI::equals(const TSI& other) const
{
	return sport == other.sport && gsi.equals(other.gsi);
}

uint32_t
TSI::hash() const
{
	return ZuHash<ZuBSpan>::hash(
		ZuBSpan{reinterpret_cast<const uint8_t*>(this), sizeof(*this)});
}

bool
TSI::is_null() const
{
	return equals(TSI{});
}

} // namespace Zmq::PGMImpl

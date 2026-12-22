/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Winsock Error strings.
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

#ifndef ZmqPGMWsaError__HH
#define ZmqPGMWsaError__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

const char* wsastrerror (const int);
const char* adapterStrerror (const int);
/* non-const, result must be freed. */
char* winStrerror (char*, size_t, const int);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMWsaError__HH */

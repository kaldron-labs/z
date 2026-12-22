/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * OpenPGM version.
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

#ifndef ZmqPGMVersion_HH
#define ZmqPGMVersion_HH

#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

extern const unsigned majorVersion;
extern const unsigned minorVersion;
extern const unsigned microVersion;

extern const char* buildDate;
extern const char* buildTime;
extern const char* buildSystem;
extern const char* buildMachine;
extern const char* buildRevision;

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMVersion_HH */

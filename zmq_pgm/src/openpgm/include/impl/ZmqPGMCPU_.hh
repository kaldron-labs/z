/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * CPUID wrapper for run-time detection of platform capability.
 *
 * Copyright (c) 2016 Miru Limited.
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

#ifndef ZmqPGMCPU__HH
#define ZmqPGMCPU__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


namespace Zmq::PGMImpl { struct CPU; }

#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

struct CPU {
	bool		has_mmx;
	bool		has_sse;
	bool		has_sse2;
	bool		has_sse3;
	bool		has_ssse3;
	bool		has_sse41;
	bool		has_sse42;
	bool		has_avx;
	bool		has_avx2;

	void cpuid();
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMCPU__HH */

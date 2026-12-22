/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * high resolution timers.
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

#ifndef ZmqPGMTime_HH
#define ZmqPGMTime_HH

#include <zof/ZmTime.hh>

#include <pgm/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

using Time = uint64_t;

#define ZmqPGM_TO_SECS(t)	((uint64_t)( (t) / 1000000UL ))
#define ZmqPGM_TO_MSECS(t)	((uint64_t)( (t) / 1000UL ))
#define ZmqPGM_TO_USECS(t)	( (t) )
#define ZmqPGM_TO_NSECS(t)	((uint64_t)( (t) * 1000UL ))

#define ZmqPGM_TO_SECSF(t)	 ( (double)(t) / 1000000.0 )
#define ZmqPGM_TO_MSECSF(t) ( (double)(t) / 1000.0 )
#define ZmqPGM_TO_USECSF(t) ( (double)(t) )
#define ZmqPGM_TO_NSECSF(t) ( (double)(t) * 1000.0 )

#define ZmqPGM_SECS(t)	((uint64_t)( (uint64_t)(t) * 1000000UL ))
#define ZmqPGM_MSECS(t)	((uint64_t)( (uint64_t)(t) * 1000UL ))
#define ZmqPGM_USECS(t)	((uint64_t)( (t) ))
#define ZmqPGM_NSECS(t)	((uint64_t)( (t) / 1000UL ))

#define ZmqPGM_TIME_FORMAT	PRIu64

// PGM's protocol counters and rate arithmetic use microseconds.
inline Time monotonicUS() { return Zm::monotonicNS() / 1000; }

inline constexpr bool timeAfter(Time a, Time b) { return a > b; }
inline constexpr bool timeBefore(Time a, Time b) { return a < b; }
inline constexpr bool timeAfterEq(Time a, Time b) { return a >= b; }
inline constexpr bool timeBeforeEq(Time a, Time b) { return a <= b; }

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMTime_HH */

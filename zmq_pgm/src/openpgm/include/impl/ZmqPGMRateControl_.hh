/* vim:ts=8:sts=4:sw=4:noai:noexpandtab
 *
 * Rate regulation.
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

#ifndef ZmqPGMRateControl__HH
#define ZmqPGMRateControl__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


namespace Zmq::PGMImpl { struct Rate; }

#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMTime.hh>

namespace Zmq::PGMImpl {

struct Rate {
	ssize_t		rate_per_sec;
	ssize_t		rate_per_msec;
	size_t		iphdr_len;

	ssize_t		rate_limit;		/* signed for math */
	Time		last_rate_check;
	ZmSpinLock	spinlock;

	void create(const ssize_t rate_per_sec, const size_t iphdr_len, const uint16_t max_tpdu);
	void destroy();
	bool check(const size_t data_size, const bool is_nonblocking);
	Time remaining(const size_t n);
};

 bool rateCheck2 (Rate*, Rate*, const size_t, const bool);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMRateControl__HH */

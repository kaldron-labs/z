/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Rate regulation.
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
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

/* create machinery for rate regulation.
 * the rate_per_sec is ammortized over millisecond time periods.
 *
 * NB: bucket MUST be memset 0 before calling.
 */

void
Rate::create(
	const ssize_t		rate_per_sec,		/* 0 = disable */
	const size_t		iphdr_len,
	const uint16_t		max_tpdu
	)
{
/* pre-conditions */
	ZmAssert(rate_per_sec >= max_tpdu);

	this->rate_per_sec	= rate_per_sec;
	this->iphdr_len	= iphdr_len;
	last_rate_check	= monotonicUS ();
/* pre-fill bucket */
	if ((rate_per_sec / 1000) >= max_tpdu) {
		rate_per_msec	= this->rate_per_sec / 1000;
		rate_limit	= rate_per_msec;
	} else {
		rate_limit	= this->rate_per_sec;
	}

}

void
Rate::destroy()
{
/* pre-conditions */

}

/* check bit bucket whether an operation can proceed or should wait.
 *
 * returns TRUE when leaky bucket permits unless non-blocking flag is set.
 * returns FALSE if operation should block and non-blocking flag is set.
 */

bool
rateCheck2 (
	Rate*		major_bucket,
	Rate*		minor_bucket,
	const size_t		data_size,
	const bool		is_nonblocking
	)
{
	int64_t new_major_limit, new_minor_limit;
	Time now;

/* pre-conditions */
	ZmAssert(NULL != major_bucket);
	ZmAssert(NULL != minor_bucket);
	ZmAssert(data_size > 0);

	if (0 == major_bucket->rate_per_sec && 0 == minor_bucket->rate_per_sec)
		return true;

	if (0 != major_bucket->rate_per_sec)
	{
		major_bucket->spinlock.lock();
		now = monotonicUS();

		if (major_bucket->rate_per_msec)
		{
			const Time time_since_last_rate_check = now -
			  major_bucket->last_rate_check;
			if (time_since_last_rate_check > ZmqPGM_MSECS(1))
				new_major_limit = major_bucket->rate_per_msec;
			else {
				new_major_limit = major_bucket->rate_limit +
				  ((major_bucket->rate_per_msec * time_since_last_rate_check) /
				  1000UL);
				if (new_major_limit > major_bucket->rate_per_msec)
					new_major_limit = major_bucket->rate_per_msec;
			}
		}
		else
		{
			const Time time_since_last_rate_check = now -
			  major_bucket->last_rate_check;
			if (time_since_last_rate_check > ZmqPGM_SECS(1))
				new_major_limit = major_bucket->rate_per_sec;
			else {
				new_major_limit = major_bucket->rate_limit +
				  ((major_bucket->rate_per_sec * time_since_last_rate_check) /
				  1000000UL);
				if (new_major_limit > major_bucket->rate_per_sec)
					new_major_limit = major_bucket->rate_per_sec;
			}
		}

		new_major_limit -= ( major_bucket->iphdr_len + data_size );
		if (is_nonblocking && new_major_limit < 0) {
			major_bucket->spinlock.unlock();
			return false;
		}

		if (new_major_limit < 0) {
			const Time wait_start = now;
			ssize_t sleep_amount;
			do {
				Zm::yield();
				now = monotonicUS();
				sleep_amount = (ssize_t)ZmqPGM_TO_SECS (major_bucket->rate_per_sec
				  * (now - wait_start));
			} while (sleep_amount + new_major_limit < 0);
			new_major_limit += sleep_amount;
		}
	}
	else
	{
/* ensure we have a timestamp */
		now = monotonicUS();
	}

	if (0 != minor_bucket->rate_per_sec)
	{
		if (minor_bucket->rate_per_msec)
		{
			const Time time_since_last_rate_check = now -
			  minor_bucket->last_rate_check;
			if (time_since_last_rate_check > ZmqPGM_MSECS(1))
				new_minor_limit = minor_bucket->rate_per_msec;
			else {
				new_minor_limit = minor_bucket->rate_limit +
				  ((minor_bucket->rate_per_msec * time_since_last_rate_check) /
				  1000UL);
				if (new_minor_limit > minor_bucket->rate_per_msec)
					new_minor_limit = minor_bucket->rate_per_msec;
			}
		}
		else
		{
			const Time time_since_last_rate_check = now -
			  minor_bucket->last_rate_check;
			if (time_since_last_rate_check > ZmqPGM_SECS(1))
				new_minor_limit = minor_bucket->rate_per_sec;
			else {
				new_minor_limit = minor_bucket->rate_limit +
				  ((minor_bucket->rate_per_sec * time_since_last_rate_check) /
				  1000000UL);
				if (new_minor_limit > minor_bucket->rate_per_sec)
					new_minor_limit = minor_bucket->rate_per_sec;
			}
		}

		new_minor_limit -= ( minor_bucket->iphdr_len + data_size );
		if (is_nonblocking && new_minor_limit < 0) {
			if (0 != major_bucket->rate_per_sec)
				major_bucket->spinlock.unlock();
			return false;
		}

/* commit new rate limit */
		minor_bucket->rate_limit = new_minor_limit;
		minor_bucket->last_rate_check = now;
	}

	if (0 != major_bucket->rate_per_sec) {
		major_bucket->rate_limit = new_major_limit;
		major_bucket->last_rate_check = now;
		major_bucket->spinlock.unlock();
	}

/* sleep on minor bucket outside of lock */
	if (minor_bucket->rate_limit < 0) {
		ssize_t sleep_amount;
		do {
			Zm::yield();
			now = monotonicUS();
			sleep_amount = (ssize_t)ZmqPGM_TO_SECS (minor_bucket->rate_per_sec * (now
			  - minor_bucket->last_rate_check));
		} while (sleep_amount + minor_bucket->rate_limit < 0);
		minor_bucket->rate_limit += sleep_amount;
		minor_bucket->last_rate_check = now;
	}

	return true;
}

bool
Rate::check(
	const size_t		data_size,
	const bool		is_nonblocking
	)
{
	int64_t new_rate_limit;

/* pre-conditions */
	ZmAssert(data_size > 0);

	if (0 == rate_per_sec)
		return true;

	spinlock.lock();
	Time now = monotonicUS();

	if (rate_per_msec)
	{
		const Time time_since_last_rate_check = now - last_rate_check;
		if (time_since_last_rate_check > ZmqPGM_MSECS(1))
			new_rate_limit = rate_per_msec;
		else {
			new_rate_limit = rate_limit + ((rate_per_msec *
			  time_since_last_rate_check) / 1000UL);
			if (new_rate_limit > rate_per_msec)
				new_rate_limit = rate_per_msec;
		}
	}
	else
	{
		const Time time_since_last_rate_check = now - last_rate_check;
		if (time_since_last_rate_check > ZmqPGM_SECS(1))
			new_rate_limit = rate_per_sec;
		else {
			new_rate_limit = rate_limit + ((rate_per_sec * time_since_last_rate_check)
			  / 1000000UL);
			if (new_rate_limit > rate_per_sec)
				new_rate_limit = rate_per_sec;
		}
	}

	new_rate_limit -= ( iphdr_len + data_size );
	if (is_nonblocking && new_rate_limit < 0) {
		spinlock.unlock();
		return false;
	}

	rate_limit = new_rate_limit;
	last_rate_check = now;
	if (rate_limit < 0) {
		ssize_t sleep_amount;
		do {
			Zm::yield();
			now = monotonicUS();
			sleep_amount = (ssize_t)ZmqPGM_TO_SECS (rate_per_sec * (now -
			  last_rate_check));
		} while (sleep_amount + rate_limit < 0);
		rate_limit += sleep_amount;
		last_rate_check = now;
	}
	spinlock.unlock();
	return true;
}

Time
Rate::remaining(
	const size_t		n
	)
{
/* pre-conditions */

	if (ZuUnlikely(0 == rate_per_sec))
		return 0;

	spinlock.lock();
	const Time now = monotonicUS();
	const Time time_since_last_rate_check = now - last_rate_check;
	const int64_t bucket_bytes = rate_limit + ZmqPGM_TO_SECS (rate_per_sec *
	  time_since_last_rate_check) - n;
	spinlock.unlock();

	if (bucket_bytes >= 0)
		return 0;

	const int64_t outstanding_bytes = -bucket_bytes;
	const Time remaining = (1000000UL * outstanding_bytes) / rate_per_sec;

	return remaining;
}

/* eof */

} // namespace Zmq::PGMImpl

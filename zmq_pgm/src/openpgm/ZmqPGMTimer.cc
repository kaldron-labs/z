/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * PGM timer thread.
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
#include <impl/ZmqPGMI18n_.hh>
#include <impl/ZmqPGMFramework_.hh>
#include <impl/ZmqPGMReceiver_.hh>
#include <impl/ZmqPGMSource_.hh>
#include <impl/ZmqPGMSocket_.hh>

namespace Zmq::PGMImpl {

//#define TIMER_DEBUG


bool
Socket::timer_check()
{
	const Time now = monotonicUS();
	bool expired;

/* pre-conditions */

	timer_lock();
	expired = timeAfterEq (now, next_poll);
	timer_unlock();
	return expired;
}

/* return next timer expiration in microseconds (μs)
 */

Time
Socket::timer_expiration()
{
	const Time now = monotonicUS();
	Time expiration;

/* pre-conditions */

	timer_lock();
	expiration = timeAfter (next_poll, now) ? ZmqPGM_TO_USECS (next_poll - now) : 0;
	timer_unlock();
	return expiration;
}

/* Dispatch timers after timer_check() reports an expiration.
 *
 * returns TRUE on success, returns FALSE on blocked send-in-receive operation.
 */

bool
Socket::timer_dispatch()
{
	const Time now = monotonicUS();
	Time next_expiration = 0;

/* pre-conditions */

	ZmqPGM_LOG_DEBUG ("pgm_timer_dispatch (sock:%p)", (const void*)this);

/* find which timers have expired and call each */
	if (can_recv_data)
	{
		if (!check_peer_state(now))
			return false;
		next_expiration = min_receiver_expiry(now + peer_expiry);
	}

	if (can_send_data)
	{
/* reset congestion control on ACK timeout */
		if (use_pgmcc &&
		    tokens < fp8 (1) &&
		    0 != ack_expiry)
		{
			if (timeAfterEq (now, ack_expiry))
			{
#ifdef DEBUG_PGMCC
char nows[1024];
time_t t = time (NULL);
struct tm* tmp = localtime (&t);
strftime (nows, sizeof(nows), "%Y-%m-%d %H:%M:%S", tmp);
printf ("ACK timeout, T:%u W:%u\n", fp8tou(tokens), fp8tou(cwnd_size));
#endif
				tokens = cwnd_size = fp8 (1);
				ack_bitmap = 0xffffffff;
				ack_expiry = 0;

			}
			next_expiration = next_expiration > 0 ? std::min(next_expiration,
			  ack_expiry) : ack_expiry;
		}

/* SPM broadcast */
		timer_mutex.lock();
		const unsigned spm_heartbeat_state = this->spm_heartbeat_state;
		const Time next_heartbeat_spm = this->next_heartbeat_spm;
		timer_mutex.unlock();

/* no lock needed on ambient */
		const Time next_ambient_spm = this->next_ambient_spm;
		Time next_spm = spm_heartbeat_state ? std::min(next_heartbeat_spm,
		  next_ambient_spm) : next_ambient_spm;

		if (timeAfterEq (now, next_spm) &&
		   !send_spm(0))
			return false;

/* ambient timing not so important so base next event off current time */
		if (timeAfterEq (now, next_ambient_spm))
		{
			this->next_ambient_spm = now + spm_ambient_interval;
			next_spm = spm_heartbeat_state ? std::min(next_heartbeat_spm,
			  this->next_ambient_spm) : this->next_ambient_spm;
		}

/* heartbeat timing is often high resolution so base times to last event */
		if (spm_heartbeat_state && timeAfterEq (now, next_heartbeat_spm))
		{
			unsigned new_heartbeat_state = spm_heartbeat_state;
			Time new_heartbeat_spm = next_heartbeat_spm;
			do {
				if (new_heartbeat_state >= heartbeat.length()) {
					new_heartbeat_state = 0;
					new_heartbeat_spm   = now + spm_ambient_interval;
					break;
				}
				new_heartbeat_spm += heartbeat[new_heartbeat_state++];
			} while (timeAfterEq (now, new_heartbeat_spm));
/* check for reset heartbeat */
			timer_mutex.lock();
			if (next_heartbeat_spm == this->next_heartbeat_spm) {
				this->spm_heartbeat_state = new_heartbeat_state;
				this->next_heartbeat_spm  = new_heartbeat_spm;
				next_spm = std::min(this->next_ambient_spm, new_heartbeat_spm);
			} else
				next_spm = std::min(this->next_ambient_spm,
				  this->next_heartbeat_spm);
			next_poll = next_expiration > 0 ? std::min(next_expiration, next_spm) :
			  next_spm;
			timer_mutex.unlock();
			return true;
		}

		next_expiration = next_expiration > 0 ? std::min(next_expiration, next_spm) :
		  next_spm;

/* check for reset */
		timer_mutex.lock();
		next_poll = next_poll > now ? std::min(next_poll, next_expiration) :
		  next_expiration;
		timer_mutex.unlock();
	}
	else
		next_poll = next_expiration;

	return true;
}

/* eof */

} // namespace Zmq::PGMImpl

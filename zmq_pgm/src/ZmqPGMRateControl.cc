//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Rate regulation.
//
// Copyright (c) 2006-2011 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#include <zof/ZmAssert.hh>
#include <zof/ZmPlatform.hh>

#include <zof/ZmqPGMRateControl.hh>

namespace Zmq::PGMImpl {

void Rate::configure(ssize_t rate, size_t header, uint16_t max_tpdu)
{
  ZmAssert(rate >= max_tpdu);
  m_perSec = rate;
  m_header = header;
  m_lastCheck = monotonicUS();
  m_perMS = rate / 1000 >= max_tpdu ? rate / 1000 : 0;
  m_limit = m_perMS ? m_perMS : rate;
}

// check bit bucket whether an operation can proceed or should wait.
//
// returns TRUE when leaky bucket permits unless non-blocking flag is set.
// returns FALSE if operation should block and non-blocking flag is set.

bool Rate::check(Rate &minor, size_t data_size, bool is_nonblocking)
{
  int64_t new_major_limit, new_minor_limit;
  Time now;

  ZmAssert(data_size > 0);

  if (!m_perSec && !minor.m_perSec)
    return true;

  if (0 != m_perSec) {
    m_lock.lock();
    now = monotonicUS();

    if (m_perMS) {
      const Time time_since_last_rate_check = now - m_lastCheck;
      if (time_since_last_rate_check > fromMS(1))
	new_major_limit = m_perMS;
      else {
	new_major_limit = m_limit +
	  ((m_perMS * time_since_last_rate_check) / USPerMS);
	if (new_major_limit > m_perMS)
	  new_major_limit = m_perMS;
      }
    } else {
      const Time time_since_last_rate_check = now - m_lastCheck;
      if (time_since_last_rate_check > fromSecs(1))
	new_major_limit = m_perSec;
      else {
	new_major_limit = m_limit +
	  ((m_perSec * time_since_last_rate_check) / USPerSec);
	if (new_major_limit > m_perSec)
	  new_major_limit = m_perSec;
      }
    }

    new_major_limit -= (m_header + data_size);
    if (is_nonblocking && new_major_limit < 0) {
      m_lock.unlock();
      return false;
    }

    if (new_major_limit < 0) {
      const Time wait_start = now;
      ssize_t sleep_amount;
      do {
	Zm::yield();
	now = monotonicUS();
	sleep_amount = ssize_t(toSecs(m_perSec * (now - wait_start)));
      } while (sleep_amount + new_major_limit < 0);
      new_major_limit += sleep_amount;
    }
  } else {
    // ensure we have a timestamp
    now = monotonicUS();
  }

  if (0 != minor.m_perSec) {
    if (minor.m_perMS) {
      const Time time_since_last_rate_check = now - minor.m_lastCheck;
      if (time_since_last_rate_check > fromMS(1))
	new_minor_limit = minor.m_perMS;
      else {
	new_minor_limit = minor.m_limit +
	  ((minor.m_perMS * time_since_last_rate_check) / USPerMS);
	if (new_minor_limit > minor.m_perMS)
	  new_minor_limit = minor.m_perMS;
      }
    } else {
      const Time time_since_last_rate_check = now - minor.m_lastCheck;
      if (time_since_last_rate_check > fromSecs(1))
	new_minor_limit = minor.m_perSec;
      else {
	new_minor_limit = minor.m_limit +
	  ((minor.m_perSec * time_since_last_rate_check) / USPerSec);
	if (new_minor_limit > minor.m_perSec)
	  new_minor_limit = minor.m_perSec;
      }
    }

    new_minor_limit -= (minor.m_header + data_size);
    if (is_nonblocking && new_minor_limit < 0) {
      if (0 != m_perSec)
	m_lock.unlock();
      return false;
    }

    // commit new rate limit
    minor.m_limit = new_minor_limit;
    minor.m_lastCheck = now;
  }

  if (0 != m_perSec) {
    m_limit = new_major_limit;
    m_lastCheck = now;
    m_lock.unlock();
  }

  // sleep on minor bucket outside of lock
  if (minor.m_limit < 0) {
    ssize_t sleep_amount;
    do {
      Zm::yield();
      now = monotonicUS();
      sleep_amount = ssize_t(toSecs(
	minor.m_perSec * (now - minor.m_lastCheck)));
    } while (sleep_amount + minor.m_limit < 0);
    minor.m_limit += sleep_amount;
    minor.m_lastCheck = now;
  }

  return true;
}

bool Rate::check(const size_t data_size, const bool is_nonblocking)
{
  int64_t new_rate_limit;

  ZmAssert(data_size > 0);

  if (!m_perSec)
    return true;

  m_lock.lock();
  Time now = monotonicUS();

  if (m_perMS) {
    const Time time_since_last_rate_check = now - m_lastCheck;
    if (time_since_last_rate_check > fromMS(1))
      new_rate_limit = m_perMS;
    else {
      new_rate_limit = m_limit + ((m_perMS * time_since_last_rate_check) / USPerMS);
      if (new_rate_limit > m_perMS)
	new_rate_limit = m_perMS;
    }
  } else {
    const Time time_since_last_rate_check = now - m_lastCheck;
    if (time_since_last_rate_check > fromSecs(1))
      new_rate_limit = m_perSec;
    else {
      new_rate_limit = m_limit + ((m_perSec * time_since_last_rate_check) / USPerSec);
      if (new_rate_limit > m_perSec)
	new_rate_limit = m_perSec;
    }
  }

  new_rate_limit -= (m_header + data_size);
  if (is_nonblocking && new_rate_limit < 0) {
    m_lock.unlock();
    return false;
  }

  m_limit = new_rate_limit;
  m_lastCheck = now;
  if (m_limit < 0) {
    ssize_t sleep_amount;
    do {
      Zm::yield();
      now = monotonicUS();
      sleep_amount = ssize_t(toSecs(m_perSec * (now - m_lastCheck)));
    } while (sleep_amount + m_limit < 0);
    m_limit += sleep_amount;
    m_lastCheck = now;
  }
  m_lock.unlock();
  return true;
}

Time Rate::remaining(const size_t n)
{
  if (ZuUnlikely(!m_perSec))
    return 0;

  m_lock.lock();
  const Time now = monotonicUS();
  const Time time_since_last_rate_check = now - m_lastCheck;
  const int64_t bucket_bytes =
    m_limit + toSecs(m_perSec * time_since_last_rate_check) - n;
  m_lock.unlock();

  if (bucket_bytes >= 0)
    return 0;

  const int64_t outstanding_bytes = -bucket_bytes;
  const Time remaining = (USPerSec * outstanding_bytes) / m_perSec;

  return remaining;
}

} // namespace Zmq::PGMImpl

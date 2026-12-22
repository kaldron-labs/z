//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM protocol deadlines on the Rx worker.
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

#include <algorithm>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMCxn.hh>
#include <zof/ZmqPGMFixed.hh>
#include <zof/ZmqPGMTime.hh>

namespace Zmq::PGMImpl {

// A completed send restarts the heartbeat sequence. Only an earlier
// deadline needs to wake the receive loop ahead of its scheduled turn.
bool Cxn::resetHeartbeat(Time sent)
{
  if (m_usePgmcc) m_ackExpiry = sent + m_ackExpiryIvl;
  m_spmHeartbeatState = 1;
  m_nextHeartbeatSpm = sent + Heartbeat[0];
  if (m_nextPoll <= m_nextHeartbeatSpm) return false;
  m_nextPoll = m_nextHeartbeatSpm;
  return true;
}

Time Cxn::pollDelay() const
{
  auto now = monotonicUS();
  return m_nextPoll > now ? m_nextPoll - now : 0;
}

// ZmScheduler wakes Rx. A blocked control packet retries on the rate deadline.
bool Cxn::dispatchTimers()
{
  const auto now = monotonicUS();
  if (now < m_nextPoll) return true;

  Time next = UINT64_MAX;
  if (m_canRecvData) {
    if (!check_peer_state(now)) return false;
    next = min_receiver_expiry(now + PeerExpiry);
  }

  if (m_canSendData) {
    if (m_usePgmcc && m_tokens < fp8(1) && m_ackExpiry) {
      if (now >= m_ackExpiry) {
	ZiLOG(Debug, "Zmq.PGM", ([t = fp8tou(m_tokens), w = fp8tou(m_cwndSize)](auto &s) {
	  s << "ACK timeout tokens=" << t << " window=" << w;
	}));
	m_tokens = m_cwndSize = fp8(1);
	m_ackBitmap = UINT32_MAX;
	m_ackExpiry = 0;
      } else {
	next = std::min(next, m_ackExpiry);
      }
    }

    const bool ambient = now >= m_nextAmbientSpm;
    const bool pulse = m_spmHeartbeatState && now >= m_nextHeartbeatSpm;
    if ((ambient || pulse) && !send_spm(0)) return false;

    if (ambient) m_nextAmbientSpm = now + SpmAmbient;
    next = std::min(next, m_nextAmbientSpm);

    // Keep the cadence relative to the original send, skipping missed pulses.
    while (m_spmHeartbeatState && now >= m_nextHeartbeatSpm) {
      if (m_spmHeartbeatState >= std::size(Heartbeat)) {
	m_spmHeartbeatState = 0;
	break;
      }
      m_nextHeartbeatSpm += Heartbeat[m_spmHeartbeatState++];
    }
    if (m_spmHeartbeatState) next = std::min(next, m_nextHeartbeatSpm);
  }
  m_nextPoll = next;
  return true;
}

} // namespace Zmq::PGMImpl

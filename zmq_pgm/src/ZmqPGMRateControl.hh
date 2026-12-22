//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Rate regulation.
//
// Copyright (c) 2006-2010 Miru Limited.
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

#ifndef ZmqPGMRateControl_HH
#define ZmqPGMRateControl_HH

#include <zof/ZmSpinLock.hh>

#include <zof/ZmqPGMTypes.hh>
#include <zof/ZmqPGMTime.hh>

namespace Zmq::PGMImpl {

class Rate {
public:
  void configure(ssize_t rate, size_t header, uint16_t max_tpdu);
  bool check(size_t bytes, bool nonblocking);
  bool check(Rate &minor, size_t bytes, bool nonblocking);
  Time remaining(size_t bytes);

private:
  ssize_t	m_perSec = 0;
  ssize_t	m_perMS = 0;
  size_t	m_header = 0;
  ssize_t	m_limit = 0;
  Time		m_lastCheck = 0;
  ZmSpinLock	m_lock;
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMRateControl_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// high resolution timers.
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

#ifndef ZmqPGMTime_HH
#define ZmqPGMTime_HH

#include <zof/ZmTime.hh>

#include <zof/ZmqPGMTypes.hh>

namespace Zmq::PGMImpl {

using Time = uint64_t;

inline constexpr Time USPerSec = 1'000'000;
inline constexpr Time USPerMS = 1'000;

constexpr Time fromSecs(Time t) { return t * USPerSec; }
constexpr Time fromMS(Time t) { return t * USPerMS; }
constexpr Time toSecs(Time t) { return t / USPerSec; }
constexpr Time toMS(Time t) { return t / USPerMS; }
constexpr double toSecsF(Time t) { return double(t) / USPerSec; }

// PGM's protocol counters and rate arithmetic use microseconds.
inline Time monotonicUS() { return Zm::monotonicNS() / 1000; }

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMTime_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Vector message container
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

#ifndef ZmqPGMMsgVec_HH
#define ZmqPGMMsgVec_HH

#include <zof/ZmqPGMTypes.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>

namespace Zmq::PGMImpl {

struct MsgVec {
  uint64_t		source;
  ZmRef<ZiIOBuf>	backing;
  uint32_t		msgv_len; // number of elements in skb
  struct PacketState	*msgv_skb[MaxFragments];
  // Borrowed receive-window entries
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMMsgVec_HH */

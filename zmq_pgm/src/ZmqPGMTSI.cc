//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// transport session ID helper functions.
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

#include <string.h>

#include <zof/ZmqPGMTSI.hh>

namespace Zmq::PGMImpl {

uint32_t TSI::hash() const
{
  ZuBSpan bytes{reinterpret_cast<const uint8_t *>(this), sizeof(*this)};
  return bytes.hash();
}

// Preserve the eight wire bytes, including the network-order source port.
uint64_t TSI::source() const
{
  uint64_t id;
  memcpy(&id, this, sizeof(id));
  return id;
}

} // namespace Zmq::PGMImpl

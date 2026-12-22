//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// transport session ID helper functions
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

#ifndef ZmqPGMTSI_HH
#define ZmqPGMTSI_HH

#include <zof/ZuAssert.hh>
#include <zof/ZuByteSwap.hh>
#include <zof/ZuPrint.hh>

#include <zof/ZmqPGMGSI.hh>

namespace Zmq::PGMImpl {

struct alignas(uint16_t) TSI {
  GSI			gsi;
  ZuBigEndian<uint16_t>	sport; // Random source port distinguishes restarts.

  bool equals(const TSI &other) const {
    return sport == other.sport && gsi == other.gsi;
  }
  friend bool operator ==(const TSI &l, const TSI &r) {
    return l.equals(r);
  }
  bool operator *() const { return *this != TSI{}; }
  uint32_t hash() const;
  uint64_t source() const;

  friend ZuPrintFn ZuPrintType(TSI *);
  template <typename S> void print(S &s) const {
    s << gsi << '.' << ZuBoxed(uint16_t(sport));
  }
};

ZuAssert(sizeof(TSI) == 8);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMTSI_HH */

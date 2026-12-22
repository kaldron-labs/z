//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM sequence list.
//
// Copyright (c) 2010 Miru Limited.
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

#ifndef ZmqPGMSeqList_HH
#define ZmqPGMSeqList_HH

#include <zof/ZuPrint.hh>

#include <zof/ZmScratch.hh>

namespace Zmq::PGMImpl {

struct SeqList {
  uint8_t	len;
  uint32_t	sqn[63];

  friend ZuPrintFn ZuPrintType(SeqList *);
  template <typename S> void print(S &s) const {
    auto out = ZmScratch(char, 11U * len);
    for (unsigned i = 0; i < len; ++i) {
      if (i) out << ' ';
      out << sqn[i];
    }
    s << out.cspan();
  }
};

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMSeqList_HH */

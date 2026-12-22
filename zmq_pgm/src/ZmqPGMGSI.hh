//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// global session ID helper functions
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

#ifndef ZmqPGMGSI_HH
#define ZmqPGMGSI_HH

#include <zof/ZuAssert.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuSpan.hh>

namespace Zmq::PGMImpl {

class GSI {
friend ZuPrintFn ZuPrintType(GSI *);
friend bool operator ==(const GSI &l, const GSI &r) { return l.equals(r); }

public:
  static GSI fromData(ZuBSpan data);

  bool equals(const GSI &other) const {
    ZuBSpan bytes = m_identifier;
    return bytes == other.m_identifier;
  }

  template <typename S> void print(S &s) const {
    s << ZuBoxed(m_identifier[0]);
    for (unsigned i = 1; i < sizeof(m_identifier); ++i)
      s << '.' << ZuBoxed(m_identifier[i]);
  }

private:
  uint8_t m_identifier[6];
};

ZuAssert(sizeof(GSI) == 6);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMGSI_HH */

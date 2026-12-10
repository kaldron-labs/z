//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Ztcp.hh>

struct Server : Ztcp::Server<Server> {
  struct Link;
};

struct Server::Link : Ztcp::SrvLink<Server, Link> { };

using Cxn = Server::Link::Cxn;
using Pending = decltype(new Cxn{static_cast<Server *>(nullptr), ZiCxnInfo{}});
using Bound = decltype(new Cxn{
  static_cast<Server *>(nullptr), ZiCxnInfo{}, static_cast<Server::Link *>(nullptr)});
ZuAssert((ZuIsSame<Pending, Cxn *>{}));
ZuAssert((ZuIsSame<Bound, Cxn *>{}));

int main()
{
  Ztcp::lib_init();
  Ztcp::ClientParams params{nullptr, "Rx", "Tx"};
  return ZuCSpan{params.rxThread} == "Rx" && ZuCSpan{params.txThread} == "Tx" ? 0 : 1;
}

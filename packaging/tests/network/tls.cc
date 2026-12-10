//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Ztls.hh>
#include <zof/ZtlsMD.hh>

struct Server : Ztls::Server<Server> {
  struct Link;
};

struct Server::Link : Ztls::SrvLink<Server, Link, Ztls::RxBufAlloc<>> { };

using Cxn = Server::Link::Cxn;
using Pending = decltype(new Cxn{static_cast<Server *>(nullptr), ZiCxnInfo{}});
using Bound = decltype(new Cxn{
  static_cast<Server *>(nullptr), ZiCxnInfo{}, static_cast<Server::Link *>(nullptr)});
ZuAssert((ZuIsSame<Pending, Cxn *>{}));
ZuAssert((ZuIsSame<Bound, Cxn *>{}));

int main()
{
  if (!Ztls::cryptoInit()) return 1;
  Ztls::MD<> digest;
  digest.update("abc");
  uint8_t hash[Ztls::MD<>::Size];
  digest.finish(hash);
  return hash[0] == 0xba && hash[1] == 0x78 ? 0 : 2;
}

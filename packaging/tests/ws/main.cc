//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZwsURI.hh>

int main()
{
  Zws::URI uri;
  if (!Zws::URI::parse(uri, "wss://example.com/chat").ok()) return 1;
  return uri.secure() && uri.host == "example.com" && uri.port == 443 ? 0 : 2;
}

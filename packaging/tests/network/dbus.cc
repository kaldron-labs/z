//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zlib/ZdbusAddress.hh>

int main()
{
  ZdbusAddress address;
  if (!ZdbusAddress::parse(address, "unix:path=/tmp/zframework-sdk")) return 1;
  sockaddr_un socket{};
  socklen_t length = 0;
  return address && address.socketAddr(socket, length) && socket.sun_family == AF_UNIX &&
    !strcmp(socket.sun_path, "/tmp/zframework-sdk") ? 0 : 2;
}

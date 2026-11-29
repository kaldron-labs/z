//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/Zjrpc.hh>

int main()
{
  char request[] = "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"notify\"}";
  auto parsed = Zjrpc::parse(request, sizeof(request));
  if (!parsed || parsed.envelope.kind != Zjrpc::MessageKind::Request) return 1;
  const auto &id = parsed.envelope.id();
  return id.is<int64_t>() && id.p<int64_t>() == 7 && parsed.envelope.method() == "notify" ? 0 : 2;
}

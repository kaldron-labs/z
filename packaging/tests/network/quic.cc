//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zquic.hh>

struct Client : Zquic::Client<Client> {
  struct Cxn;
  struct Stream;
  using Link = Zquic::CliLink<Client, Cxn>;
};

struct Client::Stream : Zquic::CliStream<Cxn, Stream> { };
struct Client::Cxn : Zquic::CliCxn<Client, Cxn, Stream> { };

struct ServerCxn;
struct ServerStream;
struct Server : Zquic::Server<Server, ServerCxn> {
  ZmRef<ServerCxn> accepted(const Zquic::InitialInfo &);
};

struct ServerStream : Zquic::SrvStream<ServerCxn, ServerStream> { };
struct ServerCxn : Zquic::SrvCxn<Server, ServerCxn, ServerStream> { };

ZuAssert((ZuIsSame<decltype(ZuDeclVal<Client::Link &>().cxn()), Client::Cxn *>{}));
ZuAssert((ZuIsSame<decltype(ZuDeclVal<Client::Stream &>().cxn()), Client::Cxn *>{}));
ZuAssert((ZuIsSame<decltype(ZuDeclVal<Zquic::CIDRoute<ServerCxn> &>().cxn), ServerCxn *>{}));
ZuAssert((ZuIsBase<Client::Cxn, Zquic::Cxn<Client, Client::Cxn, Client::Stream>>{}));

int main()
{
  Zquic::TransportParams params;
  params.maxIdleTimeout = 30000;
  uint8_t wire[128];
  int length = params.encode(wire, sizeof(wire));
  if (length <= 0 || unsigned(length) != params.encodedLength()) return 1;

  Zquic::TransportParams decoded;
  return decoded.decode(ZuBSpan{wire, unsigned(length)}) >= 0 &&
    decoded.maxIdleTimeout == params.maxIdleTimeout ? 0 : 2;
}

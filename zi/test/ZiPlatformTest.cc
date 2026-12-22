//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZiIf.hh>
#ifdef __linux__
#include <zof/ZiMultiplex.hh>
#endif
#include <zof/ZiPlatform.hh>

#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <net/if.h>
#endif

using namespace ZuTestUtil;

void testUsernameHostname()
{
  ZuTestScope(testUsernameHostname);

  ZeError e;
  auto u = Zi::username(&e);
  auto h = Zi::hostname(&e);

  ZuCheck(!!u);
  ZuCheck(!!h);
}

static void testInterfaceIndex()
{
  ZuTestScope(testInterfaceIndex);

  ZuCheck(!ZiIf::nameToIndex(nullptr));
  ZuCheck(!ZiIf::nameToIndex(""));
  ZuCheck(!ZiIf::nameToIndex("no/such/interface"));
  char name[IF_NAMESIZE + 1];
#ifdef _WIN32
  MIB_IF_TABLE2 *table = nullptr;
  ZuCheck(GetIfTable2(&table) == NO_ERROR);
  if (!table) return;
  unsigned index = table->NumEntries ? table->Table[0].InterfaceIndex : 0;
  FreeMibTable(table);
#else
  unsigned index = ZiIf::nameToIndex("lo");
#endif
  ZuCheck(index && if_indextoname(index, name) && ZiIf::nameToIndex(name) == index);
}

#ifdef __linux__
static void testMulticastInterface()
{
  ZuTestScope(testMulticastInterface);
  ZiMReq req;
  ZiIP local, dst;
  ZuCheck(ZiIf::mreq("127.0.0.1;239.192.1.1;239.192.1.2", req, local, dst));
  ZuCheck(req.addr() == ZiIP{"239.192.1.1"} && req.mif() == local);
  ZuCheck(local == ZiIP{"127.0.0.1"} && dst == ZiIP{"239.192.1.2"});
  ZuCheck(ZiIf::mreq("127.0.0.1;239.192.1.1", req, local, dst));
  ZuCheck(dst == req.addr());
  ZuCheck(!ZiIf::mreq("127.0.0.1;ff08::1", req, local, dst));
  ZuCheck(!ZiIf::mreq("127.0.0.1;192.0.2.1", req, local, dst));
  ZuCheck(!ZiIf::mreq("127.0.0.1/33;239.192.1.1", req, local, dst));
}
#endif

void testVecInit()
{
  ZuTestScope(testVecInit);

  char buf[32] = {0};
  ZiVec v;
  ZiVec_init(v, buf, sizeof(buf));
  ZuCheck(ZiVec_ptr(v) == static_cast<ZiVecPtr>(buf));
  ZuCheck(static_cast<unsigned>(ZiVec_len(v)) == sizeof(buf));
}

void testNullPrimitives()
{
  ZuTestScope(testNullPrimitives);

  ZuCheck(Zi::nullHandle(Zi::nullHandle()));
  ZuCheck(Zi::nullSocket(Zi::nullSocket()));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testUsernameHostname);
  ZuTestCall(testInterfaceIndex);
#ifdef __linux__
  ZuTestCall(testMulticastInterface);
#endif
  ZuTestCall(testVecInit);
  ZuTestCall(testNullPrimitives);
  return 0;
}

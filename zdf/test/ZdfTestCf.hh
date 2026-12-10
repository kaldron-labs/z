//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

#ifndef ZdfTestCf_HH
#define ZdfTestCf_HH

#include <zof/ZtPlatform.hh>
#include <zof/ZtString.hh>

#include <zof/ZdbMemStore.hh>

#include "../../zdb/test/ZdbTestCf.hh"

namespace zdftest {

inline ZtString<> storeModule() {
  if (auto path = Zt::getpath("ZDB_MODULE")) return ZtString<>{path};
  return {};
}

inline ZuPtr<const ZfCf::AnyNode> testCf(ZuCSpan module, ZuCSpan connect, bool debug) {
  if (bool(module) != bool(connect))
    throw ZeEXCEPT(Error, "ZdfTestCf", "specify both ZDB_MODULE and ZDB_CONNECT");

  ZmRef<ZfCf::Defines> defines = new ZfCf::Defines();
  defines->add(ZfCf::DefKey{"DEBUG"}, ZfCf::DefVal{debug ? "true" : "false"});
  if (module) {
    defines->add(ZfCf::DefKey{"MODULE"}, ZfCf::DefVal{module});
    defines->add(ZfCf::DefKey{"CONNECT"}, ZfCf::DefVal{connect});
  }

  ZeString cf;
  cf << "zdb: {\n"
    "  thread: zdb,\n"
    "  hostID: 0,\n"
    "  hosts: {0: {standalone: true}},\n"
    "  tables: {},\n"
    "  debug: ${DEBUG},\n"
    "  store: {thread: zdb_store";
  if (module) cf << ", replicated: true, module: ${MODULE}, connect: ${CONNECT}";
  cf << "}\n"
    "},\n"
    "mx: {\n"
    "  nThreads: 4,\n"
    "  threads: {\n"
    "    1: {name: rx, isolated: true},\n"
    "    2: {name: tx, isolated: true},\n"
    "    3: {name: zdb, isolated: true},\n"
    "    4: {name: zdb_store, isolated: true}\n"
    "  },\n"
    "  rxThread: rx,\n"
    "  txThread: tx\n"
    "}\n";
  auto scan = ZfCf::scan(cf, {}, ZuMv(defines));
  return ZuMv(scan.p<1>());
}

inline ZmRef<Zdb_::Store> testStore(ZuCSpan module) {
  if (module) return {};
  return new ZdbMem::Store{};
}

} // zdftest

#endif /* ZdfTestCf_HH */

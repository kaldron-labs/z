//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)


#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmTrap.hh>

#include <zof/ZtcHash.hh>

#include <zof/ZiLog.hh>

#include <zof/ZiMxConfig.hh>

#include <zof/ZdfStore.hh>

#include "ZdfTestCf.hh"
#include "ZiTestResidue.hh"

// database
ZmRef<Zdb> db;

using namespace ZuTestUtil;

static ZmAtomic<unsigned> opened{0};

// dataframe store
ZuPtr<Zdf::Store> store;

// multiplexer
ZuPtr<ZiMultiplex> mx;

ZmSemaphore done;

void sigint()
{
  log_("SIGINT");
  done.post();
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  auto module = zdftest::storeModule();
  ZiTestResidue::init("ZdfStoreTest");
  ZiLog::init("zdfstoretest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ZiLog::start();

  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();

  bool lifecycleOK = false;
  try {
    auto cf = zdftest::testCf(module, getenv("ZDB_CONNECT"), true);
    auto cfFields = ZfCf::handler<zdbtest::ConfigFields>(cf).ctor();
    mx = new ZiMultiplex{ZiMxParams_load("mx", cfFields.mx.p<const ZfCf::AnyNode *>())};

    db = new Zdb();

    ZdbCf dbCf{cfFields.zdb.p<const ZfCf::AnyNode *>()};

    Zdf::Store::dbCf(cf, dbCf);

    db->init(ZuMv(dbCf), mx, ZdbHandler{
      .upFn = [](Zdb *, ZdbHost *host) {
	ZiLOG(Info, "zdfstoretest", ([id = host ? ZuID{host->id()} : ZuID{"unset"}](auto &s) {
	  s << "ACTIVE (was " << id << ')';
	}));
	done.post();
      },
      .downFn = [](Zdb *, bool) {
	ZiLOG(Info, "zdfstoretest", "INACTIVE");
      }
    }, zdftest::testStore(module));

    store = new Zdf::Store{};
    store->init(db);

    if (!mx->start()) throw ZeEXCEPT(Fatal, "zdfstoretest", "multiplexer start failed");
    if (!db->start()) throw ZeEXCEPT(Fatal, "zdfstoretest", "database start failed");
    done.wait(); // ensure active

    store->run(0, []() {
      store->open([](bool ok) {
	opened = ok;
	done.post();
      });
    });

    done.wait();

    db->stop(); // closes all tables

    db->final();

    ZiLOG(Debug, "zdfstoretest", (ZeString{} << '\n' << Ztc::hashCSV()));

    lifecycleOK = true;
  } catch (const ZeException &e) {
    log_(e);
  } catch (const ZeError &e) {
    log_(e);
  } catch (...) {
    log_("unknown exception");
  }

  if (mx) mx->stop();
  store = {};
  db = {};
  mx = {};

  ZiLog::stop();

  ZuCHECK(lifecycleOK && opened, "Zdf store lifecycle");
  return 0;
}

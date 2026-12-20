//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zdfexample_HH
#define zdfexample_HH

#include <iostream>

#include <zof/ZmBlock.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMxConfig.hh>
#include <zof/ZdbMemStore.hh>
#include <zof/ZdfDBStore.hh>

namespace zdfexample {

struct Config {
  ZfCf::Union<>	mx;
  ZfCf::Union<>	zdb;
};
ZfStruct(, (Config, Cf),
  (mx,		(Ctor<0>),	UDT),
  (zdb,		(Ctor<1>),	UDT));

template <typename ...T, typename L>
auto wait(L run) {
  return ZmBlock<T...>{}([&run](auto done) {
    run([done = ZuMv(done)](T... result) {
      auto wake = done;
      wake(ZuMv(result)...);
    });
  });
}

class DB : public ZmHeap<DB>, public ZdbSagaDB {
friend inline ZuStringT<"ZdfExample.DB"> ZmHeapID(DB *);

public:
  explicit DB(ZdfDB::Store *store) : m_store{store} { }

  void active() { m_active.post(); }
  void inactive() { m_store->close(); }
  void waitActive() { m_active.wait(); }

private:
  ZdfDB::Store	*m_store;
  ZmSemaphore	m_active;
};

class Session {
public:
  ZdfDB::Store &store() { return m_store; }

  void start() {
    auto config = ZfCf::scan(
      "zdb: {thread: zdb, hostID: self, hosts: {self: {standalone: true}},"
      "      store: {thread: store}, tables: {}},"
      "mx: {nThreads: 4, rxThread: rx, txThread: tx, threads: {"
      "  1: {name: rx, isolated: true}, 2: {name: tx, isolated: true},"
      "  3: {name: zdb, isolated: true}, 4: {name: store, isolated: true}}}");
    auto *cf = config.p<1>().ptr();
    auto fields = ZfCf::handler<Config>(cf).ctor();
    m_mx = new ZiMultiplex{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
    ZdbCf dbCf{fields.zdb.p<const ZfCf::AnyNode *>()};
    auto limits = ZdfDB::Store::dbCf(cf, dbCf);
    m_db = new DB{&m_store};
    m_db->init(ZuMv(dbCf), m_mx, ZdbHandler{
      .upFn = [](Zdb *db, ZdbHost *) { static_cast<DB *>(db)->active(); },
      .downFn = [](Zdb *db, bool) { static_cast<DB *>(db)->inactive(); }
    }, new ZdbMem::Store{});
    m_store.init(m_db, limits);
    Zdb_::SagaDefs defs;
    ZdfDB::Store::addSagas(defs);
    m_db->sagas(ZuMv(defs));
    if (!(m_mxStarted = m_mx->start()) || !(m_dbStarted = m_db->start()))
      throw ZeEXCEPT(Error, "Zdf", "unable to start the example store");
    m_db->waitActive();
    if (!wait<bool>([this](auto done) {
      m_store.run(0, [this, done] { m_store.open(done); });
    })) throw ZeEXCEPT(Error, "Zdf", "unable to open the example store");
  }

  int stop() {
    bool ok = true;
    if (m_dbStarted) {
      m_dbStarted = false;
      ok = m_db->stop();
    }
    if (m_db) {
      m_store.final();
      m_db->final();
      m_db = {};
    }
    if (m_mxStarted) {
      m_mxStarted = false;
      ok = m_mx->stop() && ok;
    }
    return ok ? 0 : 1;
  }

  ~Session() { stop(); }

private:
  ZuPtr<ZiMultiplex>	m_mx;
  ZmRef<DB>		m_db;
  ZdfDB::Store		m_store;
  bool			m_mxStarted = false;
  bool			m_dbStarted = false;
};

inline void report(ZeException error) { std::cerr << error << '\n'; }

template <typename Run>
int main(const char *name, Run run) {
  ZiLog::init(name);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZiLog::start();
  int result = 1;
  try {
    Session session;
    session.start();
    result = run(session.store());
    if (session.stop()) result = 1;
  } catch (const ZeException &error) {
    std::cerr << error << '\n';
  }
  ZiLog::stop();
  return result;
}

} // namespace zdfexample

#endif /* zdfexample_HH */

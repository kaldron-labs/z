//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ztccontrolled_HH
#define ztccontrolled_HH

#include <zof/ZiMultiplex.hh>
#include <zof/ZtcDB.hh>
#include <zof/ZtcHub.hh>

// Controlled telemetry sources, enumerated by the production publisher.
namespace ZtcControlled {

struct Host : public Ztc::DBHost {
  ZuID db;
  TelKey telKey() const override { return {db, "host"}; }
  void telemetry(Ztc::DBHostTelemetry &data) const override {
    data.dbID = db;
    data.id = "host";
  }
};
struct Table : public Ztc::DBTable {
  ZuID db;
  TelKey telKey() const override { return {db, "table"}; }
  void telemetry(Ztc::DBTableTelemetry &data) const override {
    data.dbID = db;
    data.id = "table";
  }
};
struct DB : public Ztc::DB {
  ZuID id;
  mutable Host host;
  mutable Table table;

  DB(ZuCSpan id_) : id{id_} { host.db = table.db = id; }
  TelKey telKey() const override { return {id}; }
  void telemetry(Ztc::DBTelemetry &data) const override {
    data.self = id;
    data.state = Ztc::DBHostState::Active;
  }
  bool start() override { return true; }
  bool stop() override { return true; }
  unsigned allDBHosts(AllDBHostsFn fn) const override { fn(&host); return 1; }
  unsigned allDBTables(AllDBTablesFn fn) const override { fn(&table); return 1; }
};
struct Queue : public Ztc::Queue {
  TelKey telKey() const override { return {"fixture-hub", "link", Ztc::QueueType::Rx}; }
  void telemetry(Ztc::QueueTelemetry &data) const override {
    data.ownerID = "fixture-hub";
    data.id = "link";
    data.type = Ztc::QueueType::Rx;
  }
};
struct Link : public Ztc::Link {
  mutable Queue queue;

  TelKey telKey() const override { return {"fixture-hub", "link"}; }
  void telemetry(Ztc::LinkTelemetry &data) const override {
    data.hubID = "fixture-hub";
    data.id = "link";
    data.type = Ztc::LinkType::TCP;
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn fn) const override { fn(&queue); return 1; }
  void up() override { }
  void down() override { }
};
struct Pool : public Ztc::Pool {
  TelKey telKey() const override { return {"fixture-hub", "pool"}; }
  void telemetry(Ztc::PoolTelemetry &data) const override {
    data.hubID = "fixture-hub";
    data.id = "pool";
    data.type = Ztc::LinkType::TCP;
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn) const override { return 0; }
};
struct Hub : public Ztc::Hub {
  mutable Link link;
  mutable Pool pool;

  TelKey telKey() const override { return {Ztc::LinkType::TCP, "fixture-hub"}; }
  void telemetry(Ztc::HubTelemetry &data) const override {
    data.id = "fixture-hub";
    data.linkType = Ztc::LinkType::TCP;
    data.state = Ztc::HubState::Running;
  }
  bool start() override { return true; }
  bool stop() override { return true; }
  unsigned allLinks(AllLinksFn fn) const override { fn(&link); return 1; }
  unsigned allPools(AllPoolsFn fn) const override { fn(&pool); return 1; }
};
class Mx : public ZiMultiplex {
public:
  Mx() : ZiMultiplex{ZiMxParams{}.scheduler(
      [](auto &s) { s.id("fixture-mx"); })} { }
};
struct Sources {
  DB db{"fixture-db"};
  DB db2{"fixture-db2"};
  Hub hub;
  Mx mx;
  bool enabled;

  Sources(bool enabled_) : enabled{enabled_} {
    if (!enabled) return;
    Ztc::DBMgr::add(&db);
    Ztc::DBMgr::add(&db2);
    Ztc::HubMgr::add(&hub);
  }
  ~Sources() {
    if (!enabled) return;
    Ztc::HubMgr::del(&hub);
    Ztc::DBMgr::del(&db2);
    Ztc::DBMgr::del(&db);
  }
};
} // ZtcControlled

#endif

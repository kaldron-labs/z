//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ztccontrolled_HH
#define ztccontrolled_HH

#include <zof/ZmAtomic.hh>

#include <zof/ZiMultiplex.hh>
#include <zof/ZtcDB.hh>
#include <zof/ZtcHub.hh>

// Controlled telemetry sources, enumerated by the production publisher.
namespace ZtcControlled {

using Update = ZmAtomic<unsigned>;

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
  const Update	*changed;
  ZuID		id;
  bool		busy;

  Queue(const Update *changed_, ZuID id_, bool busy_) :
    changed{changed_}, id{id_}, busy{busy_} { }
  TelKey telKey() const override { return {"fixture-hub", id, Ztc::QueueType::Rx}; }
  void telemetry(Ztc::QueueTelemetry &data) const override {
    bool overflow = busy && changed->load_();
    data.ownerID = "fixture-hub";
    data.id = id;
    data.type = Ztc::QueueType::Rx;
    data.count = overflow ? 90 : 50;
    data.size = 100;
    data.occupancyUnit = Ztc::QueueUnit::Packets;
    data.capacityUnit = Ztc::QueueUnit::Packets;
    data.departureUnit = Ztc::QueueUnit::Packets;
    data.fullMeasured = true;
    data.outCount = overflow ? 140 : 100;
    data.full = overflow ? 7 : 0;
  }
};
struct Link : public Ztc::Link {
  mutable Queue		queue;
  Ztc::LinkType::T	type;

  Link(const Update *changed, ZuID id, bool busy, Ztc::LinkType::T type_) :
    queue{changed, id, busy}, type{type_} { }
  TelKey telKey() const override { return {"fixture-hub", queue.id, type}; }
  void telemetry(Ztc::LinkTelemetry &data) const override {
    data.hubID = "fixture-hub";
    data.id = queue.id;
    data.type = type;
    data.state = Ztc::LinkState::Up;
    data.trafficMeasured = true;
    data.rxCalls = queue.busy ? (queue.changed->load_() ? 140 : 100) : 10000;
    data.rxBytes = data.rxCalls * 100;
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn fn) const override { fn(&queue); return 1; }
  void up() override { }
  void down() override { }
};
struct Pool : public Ztc::Pool {
  Ztc::LinkType::T type;

  Pool(Ztc::LinkType::T type_) : type{type_} { }
  TelKey telKey() const override { return {"fixture-hub", "pool", type}; }
  void telemetry(Ztc::PoolTelemetry &data) const override {
    data.hubID = "fixture-hub";
    data.id = "pool";
    data.type = type;
  }
  unsigned allQueues(Ztc::QueueMgr::AllFn) const override { return 0; }
};
struct Hub : public Ztc::Hub {
  mutable Link	link;
  mutable Link	idle;
  mutable Pool	pool;
  ZuID		mxID;

  Hub(const Update *changed, Ztc::LinkType::T type, ZuID mxID_) :
    link{changed, "link", type == Ztc::LinkType::TCP, type},
    idle{changed, "idle", false, type}, pool{type}, mxID{mxID_} { }
  TelKey telKey() const override { return {link.type, "fixture-hub"}; }
  void telemetry(Ztc::HubTelemetry &data) const override {
    data.id = "fixture-hub";
    data.mxID = mxID;
    data.linkType = link.type;
    data.state = Ztc::HubState::Running;
    data.nLinks = data.up = link.type == Ztc::LinkType::TCP ? 2 : 1;
  }
  bool start() override { return true; }
  bool stop() override { return true; }
  unsigned allLinks(AllLinksFn fn) const override {
    fn(&link);
    if (link.type != Ztc::LinkType::TCP) return 1;
    fn(&idle);
    return 2;
  }
  unsigned allPools(AllPoolsFn fn) const override { fn(&pool); return 1; }
};
class Mx : public ZiMultiplex {
public:
  Mx(ZuID id) : ZiMultiplex{ZiMxParams{}.scheduler(
      [id](auto &s) { s.id(id); })} { }
};
struct Sources {
  Update	changed{0};
  DB		db{"fixture-db"};
  DB		db2{"fixture-db2"};
  Hub		hub{&changed, Ztc::LinkType::TCP, "fixture-mx"};
  Hub		hub2{&changed, Ztc::LinkType::TLS, "fixture-mx-tls"};
  Mx		mx{"fixture-mx"};
  Mx		mx2{"fixture-mx-tls"};
  bool		enabled;

  Sources(bool enabled_) : enabled{enabled_} {
    if (!enabled) return;
    Ztc::DBMgr::add(&db);
    Ztc::DBMgr::add(&db2);
    Ztc::HubMgr::add(&hub);
    Ztc::HubMgr::add(&hub2);
  }
  ~Sources() {
    if (!enabled) return;
    Ztc::HubMgr::del(&hub2);
    Ztc::HubMgr::del(&hub);
    Ztc::DBMgr::del(&db2);
    Ztc::DBMgr::del(&db);
  }
};
} // ZtcControlled

#endif

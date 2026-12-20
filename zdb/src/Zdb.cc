//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z Database

// Notes on replication and failover:

// voted (connected, associated and heartbeated) hosts are sorted in
// priority order (i.e. SN then priority):
//   first-ranked is leader
//   second-ranked is leader's next
//   third-ranked is second-ranked's next
//   etc.

// a new next is selected and recovery/replication restarts when
// - an election ends
// - a new host heartbeats for first time after election completes
// - an existing host disconnects

// a new leader is selected (the local instance may activate/deactivate) when:
// - an election ends
// - a new host heartbeats for first time after election completes
//   - possible deactivation of local instance only -
//   - if self is leader and the new host < this one, we just heartbeat it
// - an existing host disconnects (if that is leader, a new election begins)

// if replicating from primary to DR and a down secondary comes back up,
// then primary's m_next will be DR and DR's m_next will be secondary

// if leader and not replicating, then no host is a replica, so leader runs
// as standalone until peers have recovered

#include <zof/Zdb.hh>
#include <zof/ZdbStore.hh>
#include <zof/ZfbReflect.hh>

#include <zof/ZuMatcher.hh>

#include <zof/ZtBitWindow.hh>
#include <zof/ZtHexDump.hh>

#include <zof/ZiDir.hh>
#include <zof/ZiModule.hh>

#include <assert.h>
#include <errno.h>

namespace Zdb_ {

void XField::bind(Zfb::Reflect::SchemaView s, Zfb::Reflect::FieldView f, unsigned i)
{
  namespace R = Zfb::Reflect;
  if (!f) { *this = XField{}; return; }
  nativeIndex = i;
  fbID = R::fieldID(f);
  required = R::isRequired(f);
  auto t = R::type(f);
  auto base = t.get<R::ZfField(Type, baseType)>();
  float32 = base == R::BaseType::Float ||
    (base == R::BaseType::Vector && t.get<R::ZfField(Type, element)>() == R::BaseType::Float);
  if (base == R::BaseType::Float || base == R::BaseType::Double)
    deflt.real = R::deflt<double>(f);
  else
    deflt.integer = R::deflt<int64_t>(f);
  align = R::alignment(f);
  bufAlign = R::bufferAlign(s, t, align);
}

struct TableKeys {
  using Keys = ZuStringTL<"shards", "threads">;
};

struct HostKeys {
  using Keys = ZuStringTL<"priority", "ip", "port">;
};

struct DBKeys {
  using Keys = ZuStringTL<"store", "tables", "hosts">;
};

template <typename Keys, unsigned N>
static void cfLookup(const ZfCf::AnyNode *cf, unsigned (&lookup)[N])
{
  ZuAssert(N == Keys::Keys::N);
  static constexpr auto matcher = ZuMatcher<Keys>();
  const auto &fields = cf->data<ZfCf::AnyNode::Object>();
  for (unsigned i = 0, n = fields.length(); i < n; ++i) {
    int id = matcher.exact(fields[i].p<0>());
    if (id >= 0) lookup[id] = i + 1;
  }
}

ZfStructImpl(Heartbeat);
ZfStructImpl(Heartbeat, FB);

TableCf::TableCf(ZuCSpan id_, const ZfCf::AnyNode *cf) :
  TableCf{id_}
{
  ZfCf::handler<TableCf>(cf).update(*this);
  unsigned lookup[2]{};
  cfLookup<TableKeys>(cf, lookup);
  if (lookup[0] || lookup[1]) {
    ZuCSpan key = lookup[0] ? ZuCSpan{"shards"} : ZuCSpan{"threads"};
    throw ZeEXCEPT(Error, "Zdb", ([
      id = ZeString{id_}, key = ZeString{key}
    ](auto &s) {
      s << "table \"" << id << "\" contains DB-wide \"" << key << '"';
    }));
  }
}

HostCf::HostCf(ZuCSpan id_, const ZfCf::AnyNode *cf) :
  id{id_}
{
  ZfCf::handler<HostCf>(cf).update(*this);
  if (!standalone) {
    if (!ip || !port)
      throw ZeEXCEPT(Error, "Zdb", ([id = id](auto &s) {
	s << '"' << id << "\": non-standalone host requires ip and port";
      }));
    unsigned lookup[3]{};
    cfLookup<HostKeys>(cf, lookup);
    if (!lookup[0])
      throw ZfCf_EXCEPT(ZfCfError::required(cf, "priority"));
    if (!lookup[1])
      throw ZfCf_EXCEPT(ZfCfError::required(cf, "ip"));
    if (!lookup[2])
      throw ZfCf_EXCEPT(ZfCfError::required(cf, "port"));
  }
}

DBCf::DBCf(const ZfCf::AnyNode *cf)
{
  ZfCf::handler<DBCf>(cf).update(*this);
  validate();
  unsigned lookup[3]{};
  cfLookup<DBKeys>(cf, lookup);
  const auto &fields = cf->data<ZfCf::AnyNode::Object>();
  storeCf = lookup[0] ? fields[lookup[0] - 1].p<1>().ptr() : nullptr;
  auto tables = lookup[1] ? fields[lookup[1] - 1].p<1>().ptr() : nullptr;
  if (!tables)
    throw ZfCf_EXCEPT(ZfCfError::required(cf, "tables"));
  if (!tables->has<ZfCf::AnyNode::Object>())
    throw ZfCf_EXCEPT(ZfCfError::badType(tables, "object"));
  // Materialize one retained lookup node per configured table at startup.
  for (auto &field: tables->data<ZfCf::AnyNode::Object>())
    tableCfs.addNode(new TableCfs::Node{ // @z{suppress: allocation_in_loop}
      field.p<0>(), field.p<1>()});

  auto hosts = lookup[2] ? fields[lookup[2] - 1].p<1>().ptr() : nullptr;
  if (!hosts)
    throw ZfCf_EXCEPT(ZfCfError::required(cf, "hosts"));
  if (!hosts->has<ZfCf::AnyNode::Object>())
    throw ZfCf_EXCEPT(ZfCfError::badType(hosts, "object"));
  // Materialize one retained lookup node per configured host at startup.
  for (auto &field: hosts->data<ZfCf::AnyNode::Object>())
    hostCfs.addNode(new HostCfs::Node{ // @z{suppress: allocation_in_loop}
      field.p<0>(), field.p<1>()});
}

DB::DB() { }
DB::~DB() { }


struct ReservedIDs {
  using Keys = ZuStringTL<"saga", "saga_step", "saga_type">;
};

static bool reservedTableID(ZuCSpan id)
{
  constexpr auto matcher = ZuMatcher<ReservedIDs>();
  return matcher.exact(id) >= 0;
}

void DB::init(
  DBCf config,
  ZiMultiplex *mx,
  DBHandler handler,
  ZmRef<Store> store)
{
  if (!ZmEngine<DB>::lock(ZmEngineState::Stopped,
	[this, &config, mx, &handler, store = ZuMv(store)]() mutable {
    if (state() != HostState::Instantiated) return false;

    static auto invalidSID = [](ZiMultiplex *mx, unsigned sid) -> bool {
      return !sid ||
	  sid > mx->params().nThreads() ||
	  sid == mx->rxThread() ||
	  sid == mx->txThread();
    };

    unsigned nShards = config.nShards;
    if (!nShards || nShards > 64 || (nShards & (nShards - 1)))
      throw ZeEXCEPT(Fatal, "Zdb", ([nShards](auto &s) {
	s << "invalid DB shard count " << nShards;
      }));
    unsigned nThreads = config.threads.length();
    if (nThreads &&
	((nThreads & (nThreads - 1)) || nThreads > nShards))
      throw ZeEXCEPT(Fatal, "Zdb", ([nThreads, nShards](auto &s) {
	s << "invalid DB shard thread count " << nThreads
	  << " (" << nShards << " shards)";
      }));

    config.sid = mx->sid(config.thread);
    if (invalidSID(mx, config.sid))
      throw ZeEXCEPT(Fatal, "Zdb", ([thread = config.thread](auto &s) {
	s << "Zdb thread misconfigured: " << thread; }));

    config.sids.length(0);
    if (!config.threads)
      config.sids.push(config.sid);
    else {
      config.sids.size(config.threads.length());
      config.threads.all([mx, &config](const String &thread) {
	auto sid = mx->sid(thread);
	if (invalidSID(mx, sid))
	  throw ZeEXCEPT(Fatal, "Zdb",
	      ([thread = ZeString{thread}](auto &s) {
		s << "Zdb shard thread misconfigured: " << thread; }));
	config.sids.push(sid);
      });
    }

    m_cf = ZuMv(config);
    m_mx = mx;
    m_rxAllocator = mx->allocator<Zi::IOBufType::Rx,
      ZiRxQueue::Node, DefltBufSize, ZiIOBuf_DefltAlign, ZiIOBuf_HeapID, MaxBufSize>();
    m_frameAllocator = mx->allocator<Zi::IOBufType::App,
      ZiRxQueue::Node, DefltBufSize, ZiIOBuf_Align, ZiIOBuf_HeapID, MaxBufSize>();
    m_hbAllocator = mx->allocator<Zi::IOBufType::TxTCP,
      ZiIOBuf, HBBufSize, ZiIOBuf_DefltAlign, ZiIOBuf_HeapID, MaxBufSize>();
    if (!m_rxAllocator || !m_frameAllocator || !m_hbAllocator)
      throw ZeEXCEPT(Fatal, "Zdb", "cannot acquire replication allocator handles");
    m_handler = ZuMv(handler);
    {
      if (!m_cf.storeCf)
	throw ZeEXCEPT(Fatal, "Zdb", ([](auto &s) {
	  s << "no data store configured"; }));
      if (store)
	m_store = ZuMv(store);
      else {
	StoreLoadCf storeCf;
	ZfCf::handler<StoreLoadCf>(m_cf.storeCf).update(storeCf);
	ZiModule module_;
	auto &path = storeCf.module;
	ZeString e; // dlerror() returns a string
	if (module_.load(path, storeCf.preload ? ZiModule::Pre : 0, &e) < 0)
	  throw ZeEXCEPT(Fatal, "Zdb", ([path = ZeString{path}, e](auto &s) {
	    s << "failed to load \"" << path << "\": " << e; }));
	auto storeFn =
	  reinterpret_cast<StoreFn>(module_.resolve(ZdbStoreFnSym, &e));
	if (!storeFn) {
	  module_.unload();
	  throw ZeEXCEPT(Fatal, "Zdb", ([path = ZeString{path}, e](auto &s) {
	    s << "failed to resolve \"" ZdbStoreFnSym "\" in \""
	      << path << "\": " << e; }));
	}
	m_store = (*storeFn)();
      }
      if (!m_store) throw ZeEXCEPT(Fatal, "Zdb", "null data store");
      InitResult result = m_store->init(
	  m_cf.storeCf, m_mx, m_cf.nShards,
	  FailFn{this, ZmFnPtr<&DB::storeFailed>{}});
      m_cf.storeCf = nullptr;
      if (result.is<Event>()) throw ZuMv(result).p<Event>();
      m_repStore = result.p<InitData>().replicated;
    }

    m_hostIndex.clean();
    m_hosts = new Hosts{};
    bool standalone = false;
    {
      unsigned tblCount = m_tables.count_();
      auto i = m_cf.hostCfs.citer();
      while (auto node = i()) {
	// The replication indexes retain independent state for each host.
	auto host = new Hosts::Node{ // @z{suppress: allocation_in_loop}
	  this, &(node->data()), tblCount};
	if (host->standalone()) standalone = true;
	m_hosts->addNode(host);
	m_hostIndex.addNode(host);
      }
    }
    if (standalone && m_hosts->count_() > 1)
      throw ZeEXCEPT(Fatal, "Zdb", ([id = m_cf.hostID](auto &s) {
	s << "Zdb multiple hosts defined but one or more is standalone"; }));

    m_self = m_hosts->findPtr(m_cf.hostID);
    if (!m_self)
      throw ZeEXCEPT(Fatal, "Zdb", ([id = m_cf.hostID](auto &s) {
	s << "Zdb own host ID " << id << " not in hosts table"; }));
    state(HostState::Initialized);

    return true;
  }))
    throw ZeEXCEPT(Fatal, "Zdb", "Zdb::init called out of order");
  Ztc::DBMgr::add(this);
}

ZmRef<AnyTable> DB::initTable_(
  ZuCSpan id, InitTableFn fn)
{
  if (reservedTableID(id))
    throw ZeEXCEPT(Error, "Zdb", ([id = ZeString{id}](auto &s) {
      s << "Zdb::initTable(\"" << id << "\") - reserved identifier";
    }));
  if (id.length() >= IDSize_)
    throw ZeEXCEPT(Error, "Zdb", ([id = ZeString{id}](auto &s) {
      s << "Zdb::initTable(\"" << id << "\") - identifier too long (>"
	<< IDSize_ << " bytes)"; }));
  ZmRef<AnyTable> table;
  if (!ZmEngine<DB>::lock(ZmEngineState::Stopped,
	[this, &table, id, fn = ZuMv(fn)]() {
    if (state() != HostState::Initialized) return false;
    if (m_tables.findVal(id)) return false;
    auto cf = m_cf.tableCfs.find(id);
    if (!cf) m_cf.tableCfs.addNode(cf = new TableCfs::Node{id});
    table = fn(this, &(cf->val()));
    m_tables.add(table);
    tableAdded_(table);
    return true;
  }))
    throw ZeEXCEPT(Fatal, "Zdb", "Zdb::initTable called out of order");
  return table;
}

void DB::sagaRun(ZmRef<AnySaga> saga)
{
  ZmAssert(invoked());
  m_sagaRunFn(ZuMv(saga));
}

void DB::sagaDrain(DrainFn fn)
{
  ZmAssert(invoked());
  m_sagaDrainFn = ZuMv(fn);
  if (!m_sagaPending) run([this]() { sagaDrained(); });
}

void DB::sagaRetire()
{
  ZmAssert(invoked() && m_sagaPending);
  if (!--m_sagaPending && m_sagaDrainFn)
    run([this]() { sagaDrained(); });
}

void DB::sagaDrained()
{
  ZmAssert(invoked());
  if (m_sagaPending || !m_sagaDrainFn) return;
  auto fn = ZuMv(m_sagaDrainFn);
  fn();
}

void DB::sagaClean()
{
  ZmAssert(invoked() && !m_sagaPending);
  m_sagaBlocked = nullptr;
  m_sagaUNHash = nullptr;
  m_sagaStepHash = nullptr;
  m_sagaQueue.clean();
  m_sagaHash = nullptr;
  m_sagaScan = nullptr;
  m_sagaLive = 0;
}

void DB::sagaDeactivate()
{
  ZmAssert(invoked());
  if (!m_sagaCatalogFn) return;
  ++m_sagaEpoch;
  m_sagaState = SagaState::Inactive;
  sagaDrain([this]() {
    sagaClean();
    if (Engine::stopping()) stop_0();
  });
}

bool DB::sagaPrepare(
    AnySaga *saga, AnyTable *table, Shard shard, SagaOp::T op,
    bool effect, UN &un, bool &saved)
{
  if (ZuUnlikely(!table || table->db() != this || shard >= nShards() ||
      saga->step() >= saga->shards().length())) {
    saga->result_(OpResult::Invalid, shard);
    return false;
  }
  if (!m_sagaUNHash) return true;
  if (auto rec = saga->rec()) {
    if (ZuUnlikely(rec->table != table || rec->shard != shard ||
	rec->op != op)) {
      saga->result_(OpResult::Invalid, shard);
      return false;
    }
    un = rec->un;
    saved = true;
    return true;
  }
  if (effect && m_sagaUNHash->find(
	SagaUNKey{table, shard, table->nextUN(shard)})) {
    saga->result_(OpResult::NotReady, shard);
    return false;
  }
  return true;
}

void DB::sagaResult(
    ZmRef<AnySaga> saga, uint64_t epoch, OpResult::T result, Shard shard)
{
  ZmAssert(invoked());
  if (ZuUnlikely(!saga)) return;
  if (ZuUnlikely(epoch != m_sagaEpoch || saga->epoch() != epoch)) {
    sagaRetire();
    return;
  }
  sagaRetire();
  switch (result) {
    case OpResult::NotReady: {
      auto head = m_sagaQueue.headPtr();
      if (ZuUnlikely(m_sagaState != SagaState::Rebuilding ||
	  !head || static_cast<AnySaga *>(head) != saga)) {
	sagaFail(saga, epoch, ZeEXCEPT(Fatal, "Zdb", "invalid saga deferral"));
	return;
      }
      if (m_sagaBlocked == saga) {
	sagaActivateFail(ZeEXCEPT(Fatal, "Zdb", "recovered sagas made no progress"));
	return;
      }
      if (!m_sagaBlocked) m_sagaBlocked = saga;
      m_sagaQueue.rshift();
      sagaReplay();
      return;
    }
    case OpResult::Missing:
      sagaFail(saga, epoch, ZeEXCEPT(Fatal, "Zdb", "saga mutation row is missing"));
      return;
    default:
      sagaFail(saga, epoch, ZeEXCEPT(Fatal, "Zdb", "invalid saga mutation"));
      return;
  }
}

void DB::sagaStepRecovered(
    ZmRef<AnySaga> saga, uint64_t epoch, uint32_t step, Shard shard)
{
  ZmAssert(invoked());
  if (ZuUnlikely(!saga || epoch != m_sagaEpoch || saga->epoch() != epoch)) {
    sagaRetire();
    return;
  }
  if (ZuUnlikely(saga->step() != step || step >= saga->shards().length())) {
    sagaRetire();
    sagaFail(ZuMv(saga), epoch,
	ZeEXCEPT(Fatal, "Zdb", "invalid saga step completion"));
    return;
  }
  if (auto rec = sagaRec(saga, step)) {
    if (rec->un != nullUN())
      m_sagaUNHash->delNode(static_cast<SagaUNHash::Node *>(rec));
    m_sagaStepHash->delNode(rec);
  }
  saga->stepShard(step, shard);
  m_sagaBlocked = nullptr;
  saga->stepInc();
  sagaRetire();
  sagaRun(ZuMv(saga));
}

void DB::sagaEnd(AnySaga *saga)
{
  bool rebuilding = m_sagaState == SagaState::Rebuilding;
  if (rebuilding) {
    ZmAssert(m_sagaHash);
    if (m_sagaBlocked == saga) m_sagaBlocked = nullptr;
    auto listNode = m_sagaQueue.headPtr();
    ZmAssert(listNode && static_cast<AnySaga *>(listNode) == saga);
    auto hashNode = static_cast<SagaHash::Node *>(listNode);
    m_sagaQueue.delNode(listNode);
    m_sagaHash->delNode(hashNode);
  } else {
    ZmAssert(!m_sagaHash && m_sagaLive);
    --m_sagaLive;
  }
  if (rebuilding)
    sagaReplay();
  else if (Engine::stopping() && !m_sagaLive)
    run([this]() { stop_0(); });
}

void DB::sagaFail(ZmRef<AnySaga> saga, uint64_t epoch, ZeException e)
{
  ZmAssert(invoked());
  if (ZuUnlikely(!saga || epoch != m_sagaEpoch ||
	saga->epoch() != epoch)) return;
  if (m_sagaState == SagaState::Rebuilding) {
    sagaActivateFail(ZuMv(e));
    return;
  }
  ZiLogEvent(ZuMv(e));
  fail();
}

void DB::final()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  if (!ZmEngine<DB>::lock(ZmEngineState::Stopped, [this]() {
    if (state() != HostState::Initialized) return false;
    // Drain telemetry captures before releasing the hosts, tables and store.
    Ztc::DBMgr::del(this);
    ZmAssert(!m_sagaPending && !m_sagaDrainFn);
    ZmAssert(!m_sagaLive);
    // reset recovery
    m_recovering = 0; m_recover.reset(); m_recoverEnd.reset();
    // reset replication (clearing m_self also sets state to Instantiated)
    m_self = m_leader = m_prev = m_next = nullptr;
    m_nPeers = 0; m_standalone = false;
    {
      auto i = m_tables.citer<ZmRBTreeLess>();
      while (auto table = i.val()) {
        tableDeleted_(table);
        // Failed writes can remain cached. Unlink the shadow index while
        // the typed table still owns the replication buffers.
        table->m_bufCacheUN.clear();
      }
    }
    {
      auto i = m_hosts->citer();
      while (auto host = i()) hostDeleted_(host);
    }
    m_cxns.clean(); m_hostIndex.clean(); m_hosts->clean(); m_hosts = {};
    // reset tables
    {
      ZmGuard guard{m_snLock};
      m_nextSN = 0;
    }
    m_tables.clean();
    m_sagaTable = nullptr;
    m_sagaStepTable = nullptr;
    m_sagaUNHash = nullptr;
    m_sagaStepHash = nullptr;
    m_sagaQueue.clean();
    m_sagaScan = nullptr;
    m_sagaHash = nullptr;
    m_sagaCatalogFn = SagaRecoveryFn{};
    m_sagaScanFn = SagaRecoveryFn{};
    m_sagaRunFn = SagaRunFn{};
    m_sagaState = SagaState::Inactive;
    m_sagaEpoch = 0;
    m_sagaLive = 0;
    m_sagaBlocked = nullptr;
    // reset handler
    m_handler = {};
    // reset backing data store
    if (m_store) {
      m_store->final();
      m_store = nullptr;
    }
    return true;
  }))
    throw ZeEXCEPT(Fatal, "Zdb", "Zdb::final called out of order");
}

unsigned DB::allDBHosts(Ztc::DB::AllDBHostsFn fn) const
{
  ZmRef<Hosts> hosts = m_hosts;
  if (!hosts) return 0;
  unsigned n = 0;
  auto i = hosts->citer();
  while (auto host = i()) {
    ++n;
    fn(host);
  }
  return n;
}

unsigned DB::allDBTables(Ztc::DB::AllDBTablesFn fn) const
{
  unsigned n = 0;
  auto i = m_tables.citer();
  while (auto table = i.val()) {
    ++n;
    fn(table);
  }
  return n;
}

void DB::wake()
{
  run([this]() { stopped(); });	// polling stopped(), may call stop_()
}

void DB::start_()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  using namespace HostState;

  if (state() != Initialized) {
    ZiLOG(Fatal, "Zdb", "DB::start_ called out of order");
    started(false);
    return;
  }
  if (m_failed) {
    ZiLOG(Error, "Zdb", "cannot start after unsuccessful cleanup");
    started(false);
    return;
  }

  ZiLOG(Info, "Zdb", "starting");

  // start backing data store
  m_store->start([this](StartResult result) {
    if (ZuUnlikely(result.is<Event>())) {
      ZiLogEvent(ZuMv(result).p<Event>());
      ZiLOG(Fatal, "Zdb", ([](auto &s) {
	s << "data store start failed";
      }));
      run([this]() { started(false); });
      return;
    }
    run([this]() { start_1(); });
  });
}

void DB::start_1()
{
  ZmAssert(invoked());

  if (m_failed) {
    startFailed();
    return;
  }

  ZdbDEBUG(this, "opening all tables");

  // open and recover all tables
  all([](AnyTable *table, DB::AllTableFn done) {
    table->open([done = ZuMv(done)](bool ok) mutable { done(ok); });
  }, [](DB *db, bool ok) {
    if (!ok || db->m_failed) {
      db->startFailed();
      return;
    }
    db->m_sagaCatalogFn ? db->m_sagaCatalogFn() : db->start_2();
  });
}

void DB::startFailed()
{
  ZmAssert(invoked());
  m_appActive = false;
  all([](AnyTable *table, DB::AllTableFn done) {
    table->close([done = ZuMv(done)]() mutable { done(true); });
  }, [](DB *db, bool) {
    db->m_store->stop([db](StopResult result) {
      bool ok = !result.is<Event>();
      if (!ok) ZiLogEvent(ZuMv(result).p<Event>());
      db->run([db, ok]() {
	db->drainShards(0, [db, ok]() {
	  db->state(HostState::Initialized);
	  if (ok) db->clearFailed();
	  else db->m_failed = true;
	  db->started(false);
	});
      });
    });
  });
}

void DB::clearFailed()
{
  ZmAssert(invoked());
  m_failed = false;
}

void DB::sagaActivate(Host *oldMaster)
{
  ZmAssert(invoked());
  ++m_sagaEpoch;
  m_sagaState = SagaState::Rebuilding;
  m_appActive = false;
  sagaDrain([this, oldMaster]() {
    sagaClean();
    m_sagaHash = new SagaHashObj{};
    m_sagaStepHash = new SagaStepHashObj{};
    m_sagaUNHash = new SagaUNHashObj{};
    m_sagaScan = new SagaScan{};
    m_sagaScan->oldMaster = oldMaster;
    m_sagaScan->epoch = m_sagaEpoch;
    m_sagaScanFn();
  });
}

SagaRec *DB::sagaRec(AnySaga *saga, unsigned step)
{
  ZmAssert(invoked());
  if (!m_sagaStepHash) return nullptr;
  auto rec = m_sagaStepHash->findPtr(SagaStepKey{saga->type(), saga->id(), step});
  return static_cast<SagaRec *>(rec);
}

bool DB::sagaReserved(AnyTable *table, Shard shard, UN un)
{
  ZmAssert(invoked());
  return m_sagaUNHash && m_sagaUNHash->find(SagaUNKey{table, shard, un});
}

void DB::sagaReplay()
{
  ZmAssert(invoked());
  if (ZuUnlikely(m_sagaState != SagaState::Rebuilding ||
	!m_sagaScan || m_sagaScan->epoch != m_sagaEpoch)) return;
  auto node = m_sagaQueue.headPtr();
  if (!node) {
    sagaActivateDone();
    return;
  }
  ZmRef<AnySaga> saga = static_cast<AnySaga *>(node);
  if (!saga->fwd()) {
    // Drop any surviving failed-step intent before reversing earlier effects.
    auto step = saga->step();
    SagaDriver::del_(this, ZuMv(saga), {}, step, false);
    return;
  }
  if (*saga->deadline() && saga->deadline() <= Zm::now()) {
    unsigned step = saga->shards().length();
    while (step && saga->stepShard(step - 1) == Shard(-1)) --step;
    saga->fwd(false);
    if (!step) {
      saga->step(saga->shards().length());
    } else {
      saga->step(--step);
	auto rec = sagaRec(saga, step);
	if (ZuUnlikely(!rec)) {
	sagaActivateFail(ZeEXCEPT(
	  Fatal, "Zdb", "missing expired saga step intent"));
	return;
      }
	bool applied = rec->un == nullUN() ||
	  ZuCmp<UN>::cmp(rec->table->nextUN(rec->shard), rec->un) > 0;
	if (applied && step + 1 == saga->shards().length()) {
	  saga->step(saga->shards().length());
	  saga->fwd(true);
	}
    }
  }
  sagaRun(ZuMv(saga));
}

void DB::sagaActivateDone()
{
  ZmAssert(invoked());
  Host *oldMaster = m_sagaScan->oldMaster;
  ZmAssert(!m_sagaUNHash->count_() && !m_sagaStepHash->count_());
  ZmAssert(!m_sagaHash->count_() && !m_sagaQueue.headPtr());
  m_sagaHash = nullptr;
  m_sagaUNHash = nullptr;
  m_sagaStepHash = nullptr;
  m_sagaScan = nullptr;
  m_sagaBlocked = nullptr;
  m_sagaState = SagaState::Active;
  m_appActive = true;
  up_(oldMaster);
  electionDone();
}

void DB::sagaActivateFail(ZeException e)
{
  ZmAssert(invoked());
  if (m_sagaState != SagaState::Rebuilding) return;
  e.severity = Ze::Fatal; // ensure Fatal
  ZiLogEvent(ZuMv(e));
  ++m_sagaEpoch;
  m_sagaState = SagaState::Inactive;
  sagaDrain([this]() {
    sagaClean();
    switch (ZmEngine::state()) {
    case ZmEngineState::Starting:
    case ZmEngineState::StopPending:
      startFailed();
      break;
    default:
      fail();
      break;
    }
  });
}

void DB::start_2()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  using namespace HostState;

  if (m_failed) {
    startFailed();
    return;
  }

  // refresh table state vector, begin election
  dbStateRefresh();
  repStop();
  state(Electing);

  if (!(m_nPeers = m_hosts->count_() - 1)) { // standalone
    holdElection();
    return;
  }

  mx()->add(&m_hbSendTimer, Zm::now(), ZmScheduler::Update,
      [this](auto &&arm) { return arm([this]() { hbSend(); }); },
      sid());
  mx()->add(&m_electTimer, Zm::now(int(m_cf.electionTimeout)),
      ZmScheduler::Update,
      [this](auto &&arm) { return arm([this]() { holdElection(); }); },
      sid());

  listen();

  {
    auto i = m_hostIndex.citer<ZmRBTreeLess>(Host::IndexAxor(*m_self));
    while (Host *host = i()) host->connect();
  }
}

void DB::stop_()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  using namespace HostState;

  switch (state()) {
    case Active:
    case Inactive:
      break;
    case Electing:	// holdElection will resume stop_0() at completion
      return;
    case Stopping:	// saga drain may precede the engine's queued stop wake
    case Initialized:	// tables closed; store stop/shard drain still in flight
      return;
    default:
      ZiLOG(Fatal, "Zdb", "DB::stop_ called out of order");
      stopped(false);
      return;
  }

  ZiLOG(Info, "Zdb", "stopping");

  stop_0();
}

void DB::stop_0()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  // re-check state, stop_0() is resumed via holdElection()

  using namespace HostState;

  switch (state()) {
    case Active:
    case Inactive:
      break;
    default:
      return;
  }

  // Keep admitted sagas running, including their row cleanup and done callback.
  // The engine state already rejects new admission. Completion resumes here.
  if (m_sagaPending || m_sagaDrainFn ||
      m_sagaState == SagaState::Rebuilding ||
      (m_sagaState == SagaState::Active && m_sagaLive)) return;
  m_sagaState = SagaState::Inactive;
  m_appActive = false;
  state(Stopping);
  repStop();
  m_mx->del(&m_hbSendTimer);
  m_mx->del(&m_electTimer);

  // cancel reconnects
  {
    auto i = m_hostIndex.citer<ZmRBTreeLess>(Host::IndexAxor(*m_self));
    while (Host *host = i()) host->cancelConnect();
  }

  stopListening();

  // An accept or connect already on Rx can still publish a connection to DB.
  m_mx->rxRun([this] { run([this] { disconnectAll(); }); });
}

void DB::stop_1()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  // close all tables
  all([](AnyTable *table, DB::AllTableFn done) {
    table->close([done = ZuMv(done)]() mutable { done(true); });
  }, [](DB *db, bool) {
    db->stop_2();
  });
}

void DB::stop_2()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  state(HostState::Initialized);

  // stop backing data store
  m_store->stop([this](StopResult result) {
    bool ok = !result.is<Event>();
    if (ZuUnlikely(!ok)) {
      ZiLogEvent(ZuMv(result).p<Event>());
      ZiLOG(Fatal, "Zdb", "data store stop failed");
    }
    run([this, ok]() {
      drainShards(0, [this, ok]() {
	if (ok) clearFailed();
	else m_failed = true;
	stopped(ok);
      });
    });
  });
}

void DB::disconnectAll()
{
  ZmAssert(invoked());

  if (!m_cxns.count_()) { stop_1(); return; }
  m_drainingCxns = true;
  auto i = m_cxns.citer();
  while (auto cxn = i())
    if (cxn->up()) cxn->Tx::send({}, true);
}

void DB::listen()
{
  ZmAssert(invoked());

  if (!m_self->standalone())
    m_mx->listen(
	ZiListenFn{this, ZmFnPtr<&DB::listening>{}},
	ZiFailFn{this, ZmFnPtr<&DB::listenFailed>{}},
	ZiConnectFn{this, ZmFnPtr<&DB::accepted>{}},
	m_self->ip(), m_self->port(), m_cf.nAccepts, m_rxAllocator);
}

void DB::listening(const ZiListenInfo &)
{
  ZiLOG(Info, "Zdb", ([ip = m_self->ip(), port = m_self->port()](auto &s) {
    s << "listening on (" << ip << ':' << port << ')';
  }));
}

void DB::listenFailed(bool transient)
{
  bool retry = transient && running();
  if (retry)
    m_mx->add(&m_listenTimer, Zm::now(int(m_cf.reconnectFreq)),
	ZmScheduler::Update,
	[this](auto &&arm) { return arm([this]() { listen(); }); },
	m_cf.sid);
  ZiLOG(Warning, "Zdb", ([ip = m_self->ip(), port = m_self->port(), retry](auto &s) {
    s << "listen failed on (" << ip << ':' << port << ')';
    if (retry) s << " - retrying...";
  }));
}

void DB::stopListening()
{
  m_mx->del(&m_listenTimer);
  if (!m_self->standalone()) {
    ZiLOG(Info, "Zdb", "stop listening");
    m_mx->stopListening(m_self->ip(), m_self->port());
  }
}

void DB::holdElection()
{
  ZdbDEBUG(this, ([hostID = m_cf.hostID, state = this->state()](auto &s) {
    s << hostID << " state=" << HostState::name(state);
  }));

  ZmAssert(invoked());

  bool won, appActive;
  Host *oldMaster;

  m_mx->del(&m_electTimer);

  using namespace HostState;

  if (m_failed || state() != Electing) return;

  appActive = m_appActive;

  oldMaster = setMaster();

  if (won = m_leader == m_self) {
    m_prev = nullptr;
    if (!m_nPeers)
      ZiLOG(Warning, "Zdb", "activating standalone");
    else
      hbSend_(); // announce new leader
  } else {
    m_appActive = false;
  }

  if (won) {
    if (!appActive && m_sagaCatalogFn) {
      state(Active);
      setNext();
      sagaActivate(oldMaster);
      return;
    }
    m_appActive = true;
    if (!appActive) up_(oldMaster);
  } else {
    sagaDeactivate();
    if (appActive) down_(false);
  }

  state(won ? Active : Inactive);
  setNext();

  electionDone();
}

void DB::electionDone()
{
  switch (ZmEngine::state()) {
    case ZmEngineState::Starting:
    case ZmEngineState::StopPending:
      started(true);
      break;
    case ZmEngineState::Stopping:
    case ZmEngineState::StartPending:
      run([this]() { stop_0(); });
      break;
  }
}

void DB::fail()
{
  ZmAssert(invoked());

  m_failed = true;
  // Do not replace an already-failing activation's startup completion.
  if (m_sagaState == SagaState::Inactive && m_sagaDrainFn) return;
  if (m_sagaState == SagaState::Rebuilding) {
    sagaActivateFail(ZeEXCEPT(Fatal, "Zdb", "DB failure during saga recovery"));
    return;
  }

  if (!m_self) {
    ZiLOG(Fatal, "Zdb", "DB::fail called out of order");
    return;
  }

  auto state = this->state();
  if (state == HostState::Initialized || state == HostState::Stopping) return;
  bool electing = state == HostState::Electing;
  if (electing) m_mx->del(&m_electTimer);
  deactivate(true);
  if (electing) electionDone();
}

void DB::deactivate(bool failed)
{
  ZmAssert(invoked());

  if (!m_self) {
badorder:
    ZiLOG(Fatal, "Zdb", "DB::deactivate called out of order");
    return;
  }

  using namespace HostState;

  switch (state()) {
    case Instantiated:
    case Initialized:
    case Stopping:
      goto badorder;
    case Inactive:
      return;
    default:
      break;
  }

  bool appActive = m_appActive;
  m_self->voted(false);
  setMaster();
  m_self->voted(true);
  m_appActive = false;
  sagaDeactivate();

  if (appActive) down_(failed);

  state(Inactive);
  setNext();
}

void Host::reactivate()
{
  m_db->reactivate(static_cast<Host *>(this));
}

void DB::reactivate(Host *host)
{
  ZmAssert(invoked());

  if (auto cxn = host->cxn()) cxn->hbSend();

  if (m_failed) return;

  bool appActive = m_appActive;
  if (!appActive && m_sagaCatalogFn) {
    sagaActivate(nullptr);
    return;
  }
  m_appActive = true;
  if (!appActive) up_(nullptr);
}

void DB::up_(Host *oldMaster)
{
  ZiLOG(Info, "Zdb", "ACTIVE");
  m_handler.upFn(this, oldMaster);
}

void DB::down_(bool failed)
{
  ZiLOG(Info, "Zdb", "INACTIVE");
  m_handler.downFn(this, failed);
}

void DB::all(AllFn fn, AllDoneFn doneFn)
{
  ZmAssert(invoked());

  if (ZuUnlikely(m_allCount)) {
    ZiLOG(Fatal, "Zdb", ([](auto &s) {
      s << "multiple overlapping calls to all()";
    }));
    doneFn(this, false);
    return;
  }
  auto i = m_tables.citer();
  m_allCount = m_allNotOK = m_tables.count_();
  if (ZuUnlikely(!m_allCount)) {
    doneFn(this, true);
    return;
  }
  m_allFn = ZuMv(fn);
  m_allDoneFn = ZuMv(doneFn);
  while (auto table = i.val().ptr())
    table->invoke(0, [table]() {
      auto db = table->db();
      db->m_allFn(table, AllTableFn{db, [](DB *db, bool ok) {
	db->invoke([db, ok]() { db->allDone(ok); });
      }});
    });
}

void DB::allDone(bool ok)
{
  ZmAssert(invoked());

  if (ZuUnlikely(!m_allCount)) return;
  if (ok) --m_allNotOK;
  if (!--m_allCount) {
    bool allOK = !m_allNotOK;
    auto doneFn = ZuMv(m_allDoneFn);
    m_allFn = AllFn{};
    m_allDoneFn = AllDoneFn{};
    m_allCount = m_allNotOK = 0;
    doneFn(this, allOK);
  }
}

void DB::telemetry(Ztc::DBTelemetry &data) const
{
  data.thread = m_cf.thread;
  data.threads = m_cf.threads;
  data.nShards = m_cf.nShards;
  data.self = telKey().p<0>();
  data.leader = m_leader ? m_leader->id() : ZuCSpan{};
  data.prev = m_prev ? m_prev->id() : ZuCSpan{};
  data.next = m_next ? m_next->id() : ZuCSpan{};
  data.nCxns = m_cxns.count_();
  data.heartbeatFreq = m_cf.heartbeatFreq;
  data.heartbeatTimeout = m_cf.heartbeatTimeout;
  data.reconnectFreq = m_cf.reconnectFreq;
  data.electionTimeout = m_cf.electionTimeout;
  data.nTables = m_tables.count_();
  data.nRows = 0;
  {
    auto i = m_tables.citer();
    while (auto table = i.val()) data.nRows += table->count();
  }
  auto size = m_store ? m_store->size() : StoreSize{};
  data.sizeBytes = size.bytes;
  data.sizeTime = size.time;
  data.sizeBasis = size.basis;
  data.nHosts = m_hosts ? m_hosts->count_() : 0;
  data.nPeers = m_nPeers;
  data.state = state();
  data.active = state() == HostState::Active;
  data.recovering = m_recovering;
  data.replicating = Host::replicating(m_next);
}

Ztc::DBHost::TelKey Host::telKey() const
{
  return {m_db->telKey().p<0>(), m_cf->id};
}

void Host::telemetry(Ztc::DBHostTelemetry &data) const
{
  data.ip = m_cf->ip;
  data.dbID = m_db->telKey().p<0>();
  data.id = m_cf->id;
  data.priority = m_cf->priority;
  data.port = m_cf->port;
  data.state = m_state;
  data.voted = m_voted;
}

Host::Host(DB *db, const HostCf *cf, unsigned tblCount) :
  m_db{db},
  m_cf{cf},
  m_mx{db->mx()},
  m_dbState{tblCount}
{
}

void Host::connect()
{
  if (m_cxn) return;

  ZiLOG(Info, "Zdb",
      ([id = ZeString{this->id()}, ip = config().ip, port = config().port](auto &s) {
	s << "Zdb connecting to host " << id
	  << " (" << ip << ':' << port << ')';
      }));

  m_mx->connect(
      ZiConnectFn{this, ZmFnPtr<&Host::connected>{}},
      ZiFailFn{this, ZmFnPtr<&Host::connectFailed>{}},
      ZiIP{}, 0, config().ip, config().port, m_db->rxAllocator());
}

void Host::connectFailed(bool transient)
{
  bool retry = transient && m_db->running();
  if (retry) reconnect();
  ZiLOG(Warning, "Zdb",
      ([id = ZeString{this->id()},
	ip = config().ip,
	port = config().port,
	retry](auto &s) {
    s << "failed to connect to host " << id
      << " (" << ip << ':' << port << ')';
    if (retry) s << " - retrying...";
  }));
}

ZiConnection *Host::connected(const ZiCxnInfo &ci)
{
  ZiLOG(Info, "Zdb",
      ([id = ZeString{this->id()},
	remoteIP = ci.remote.ip(), remotePort = ci.remote.port(),
	localIP = ci.local.ip(), localPort = ci.local.port()](auto &s) {
    s << "connected to host " << id << " ("
      << remoteIP << ':' << remotePort << "): "
      << localIP << ':' << localPort;
  }));

  if (!m_db->running()) return nullptr;

  return new Cxn{m_db, this, ci};
}

ZiConnection *DB::accepted(const ZiCxnInfo &ci)
{
  ZiLOG(Info, "Zdb",
      ([remoteIP = ci.remote.ip(), remotePort = ci.remote.port(),
	localIP = ci.local.ip(), localPort = ci.local.port()](auto &s) {
    s << "accepted cxn on ("
      << remoteIP << ':' << remotePort << "): "
      << localIP << ':' << localPort;
  }));

  if (!running()) return nullptr;

  return new Cxn{this, nullptr, ci};
}

Zi::IOBufAllocator *Cxn_::rxAllocator() const { return m_db->frameAllocator(); }

Cxn_::Cxn_(DB *db, Host *host, const ZiCxnInfo &ci) :
  ZiConnection{db->mx(), ci},
  m_db{db},
  m_host{host}
{
}

void Cxn_::connected(ZiRxContext &io)
{
  m_db->run([self = ZmRef(this)]() mutable {
    auto db = self->db();
    db->connected(ZuMv(self));
  });

  if (!m_db->running()) { io.disconnect(); return; }

  m_db->mx()->add(&m_hbTimer, Zm::now(int(m_db->config().heartbeatTimeout)),
      ZmScheduler::Defer,
      [this](auto &&arm) { return arm([this] { hbTimeout(); }); }, m_db->sid());

  msgRead(io);
}

void DB::connected(ZmRef<Cxn> cxn)
{
  ZmAssert(invoked());

  m_cxns.addNode(cxn);
  if (!cxn->up() || state() == HostState::Stopping) return;

  if (Host *host = cxn->host()) associate(cxn, host);

  hbSend_(cxn);
}

void DB::associate(Cxn *cxn, ZuCSpan hostID)
{
  ZmAssert(invoked());

  Host *host = m_hosts->find(hostID);

  if (!host) {
    ZiLOG(Error, "Zdb", ([hostID = ZeString{hostID}](auto &s) {
      s << "cannot associate incoming cxn: host ID "
	<< hostID << " not found";
    }));
    return;
  }

  if (host == m_self) {
    ZiLOG(Error, "Zdb", ([hostID = ZeString{hostID}](auto &s) {
      s << "cannot associate incoming cxn: host ID "
	<< hostID << " is same as self";
    }));
    return;
  }

  if (cxn->host() == host) return;

  associate(cxn, host);
}

void DB::associate(Cxn *cxn, Host *host)
{
  ZmAssert(invoked());

  ZiLOG(Info, "Zdb", ([hostID = ZeString{host->id()}](auto &s) {
    s << "host " << hostID << " CONNECTED";
  }));

  cxn->host(host);

  host->associate(cxn);

  host->voted(false);
}

void Host::associate(Cxn *cxn)
{
  ZmAssert(m_db->invoked());

  if (ZuUnlikely(m_cxn && m_cxn.ptr() != cxn)) {
    m_cxn->host(nullptr);
    m_cxn->disconnect();
  }
  m_cxn = cxn;
}

void Host::reconnect()
{
  m_mx->add(&m_connectTimer, Zm::now(int(m_db->config().reconnectFreq)),
      ZmScheduler::Defer,
      [this](auto &&arm) { return arm([this]() { connect(); }); },
      m_db->sid());
}

void Host::cancelConnect()
{
  m_mx->del(&m_connectTimer);
}

void Cxn_::hbTimeout()
{
  if (!up()) return;
  ZiLOG(Info, "Zdb",
      ([id = m_host ? ZuID{m_host->id()} : ZuID{"unknown"},
	ip = info().remote.ip(), port = info().remote.port()](auto &s) {
    s << "heartbeat timeout on host "
      << id << " (" << ip << ':' << port << ')';
  }));

  disconnect();
}

void Cxn_::disconnected(bool)
{
  mx()->del(&m_hbTimer);

  m_db->run([this] { m_db->disconnected(static_cast<Cxn *>(this)); });
}

void DB::disconnected(Cxn *cxn)
{
  ZmAssert(invoked());

  Host *host = cxn->host();

  ZiLOG(Info, "Zdb",
      ([id = host ? ZuID{host->id()} : ZuID{"unknown"},
	ip = cxn->info().remote.ip(), port = cxn->info().remote.port()](auto &s) {
    s << "disconnected from host "
      << id << " (" << ip << ':' << port << ')';
  }));

  // Rx has retired the transport. All Zdb sends go through this DB thread
  // and observe the down connection. Keep list ownership through the Tx drain.
  m_mx->txRun([this, cxn] {
    run([this, cxn] {
      m_cxns.delNode(cxn);
      if (m_drainingCxns && !m_cxns.count_()) {
	m_drainingCxns = false;
	stop_1();
      }
    });
  });

  if (!host || host->cxn() != cxn) return;

  ZiLOG(Info, "Zdb", ([id = ZeString{host->id()}](auto &s) {
    s << "host " << id << " DISCONNECTED";
  }));

  host->disconnected();

  using namespace HostState;

  host->state(Instantiated);
  host->voted(false);

  switch (state()) {
    case Active:
    case Inactive:
      break;
    default:
      goto ret;
  }

  if (host == m_prev) m_prev = nullptr;

  if (host == m_leader) {
    switch (state()) {
      case Inactive:
	if (m_failed) break;
	state(Electing);
	holdElection();
	break;
    }
    goto ret;
  }

  if (host == m_next) setNext();

ret:
  if (running() && Host::IndexAxor(*host) < Host::IndexAxor(*m_self))
    host->reconnect();
}

void Host::disconnected()
{
  m_cxn = nullptr;
}

Host *DB::setMaster()
{
  ZmAssert(invoked());

  Host *oldMaster = m_leader;

  dbStateRefresh();

  m_leader = nullptr;
  m_nPeers = 0;

  {
    auto i = m_hostIndex.citer();

    ZdbDEBUG(this, ZeString{} << "setMaster()\n"
      << " self=" << ZuPrintPtr{m_self} << '\n'
      << " prev=" << ZuPrintPtr{m_prev} << '\n'
      << " next=" << ZuPrintPtr{m_next} << '\n'
      << " recovering=" << m_recovering
      << " replicating=" << Host::replicating(m_next));

    while (Host *host = i()) {
      ZdbDEBUG(this, ZeString{}
	<< " host=" << ZuPrintPtr{host} << '\n'
	<< " leader=" << ZuPrintPtr{m_leader});

      if (host->voted()) {
	if (host != m_self) ++m_nPeers;
	if (!m_leader) { m_leader = host; continue; }
	int diff = host->cmp(m_leader);
	if (ZuNull(diff)) {
	  m_leader = nullptr;
	  break;
	} else if (diff > 0)
	  m_leader = host;
      }
    }
  }

  if (m_leader) {
    ZiLOG(Info, "Zdb", ([id = ZeString{m_leader->id()}](auto &s) {
      s << "host " << id << " is leader";
    }));
  } else
    ZiLOG(Fatal, "Zdb", "leader election failed");

  return oldMaster;
}

void DB::setNext(Host *host)
{
  ZmAssert(invoked());

  m_next = host;
  m_recovering = false;

  if (m_next) {
    m_standalone = false;
    repStart();
  } else {
    m_standalone = true;
  }
}

void DB::setNext()
{
  ZmAssert(invoked());

  Host *next = nullptr;

  {
    auto i = m_hostIndex.citer();

    ZdbDEBUG(this, ZeString{} << "setNext()\n"
      << " self=" << ZuPrintPtr{m_self} << '\n'
      << " leader=" << ZuPrintPtr{m_leader} << '\n'
      << " prev=" << ZuPrintPtr{m_prev} << '\n'
      << " next=" << ZuPrintPtr{m_next} << '\n'
      << " recovering=" << m_recovering
      << " replicating=" << Host::replicating(m_next));

    while (Host *host = i()) {
      if (host != m_self && host != m_prev && host->voted() &&
	  m_self->cmp(host) >= 0 && (!next || host->cmp(next) > 0))
	next = host;

      ZdbDEBUG(this, ZeString{}
	<< " host=" << ZuPrintPtr{host} << '\n'
	<< " next=" << ZuPrintPtr{next});
    }
  }

  setNext(next);
}

void DB::repStart()
{
  ZmAssert(invoked());

  if (m_failed) return;

  ZiLOG(Info, "Zdb", ([id = ZeString{m_next->id()}](auto &s) {
    s << "host " << id << " is next in line";
  }));

  dbStateRefresh();

  ZdbDEBUG(this, ZeString{} << "repStart()\n"
    << " self=" << ZuPrintPtr{m_self} << '\n'
    << " leader=" << ZuPrintPtr{m_leader} << '\n'
    << " prev=" << ZuPrintPtr{m_prev} << '\n'
    << " next=" << ZuPrintPtr{m_next} << '\n'
    << " recovering=" << m_recovering
    << " replicating=" << Host::replicating(m_next));

  if (m_self->dbState().cmp(m_next->dbState()) < 0 ||
      m_recovering ||			// already recovering
      m_repStore)			// backing data store is replicated
    return;

  // ZiLOG(Info, "Zdb", "repStart() initiating recovery");

  m_recover = m_next->dbState();
  m_recoverEnd = m_self->dbState();
  if (auto cxn = m_next->cxn()) {
    auto epoch = ++m_recoveryEpoch;
    cxn->recoveryEpoch(epoch);
    auto i = m_recover.citer();
    while (auto state = i()) {
      auto key = state->p<0>();
      if (auto endState = m_recoverEnd.find(key))
	if (auto table = m_tables.findVal(key.p<0>())) {
	  auto shard = key.p<1>();
	  auto un = state->p<1>();
	  auto endUN = endState->p<1>();
	  if (endUN <= un) continue;
	  ++m_recovering;
	  table->run(shard, [table, epoch, shard, un, endUN] {
	    table->recSend(epoch, shard, un, endUN);
	  });
	}
    }
  }
}

// send recovery record
void AnyTable::recSend(uint64_t epoch, Shard shard, UN un, UN endUN)
{
  ZmAssert(invoked(shard));

  if (!m_open) return;

  if (auto buf = mkBuf(shard, un)) {	// attempts copy from buffer cache
    recNext(epoch, shard, un, endUN, ZuMv(buf));
    return;
  }

  m_storeTbl->recover(shard, un, [this, epoch, shard, un, endUN](RowResult result) {
    ZmRef<IOBuf> buf;
    if (ZuLikely(result.is<RowData>()))
      buf = ZuMv(result).p<RowData>().buf;
    else if (ZuUnlikely(result.is<Event>())) {
      ZiLogEvent(ZuMv(result).p<Event>());
      ZiLOG(Error, "Zdb", ([id = this->id(), shard, un](auto &s) {
	s << "recovery of " << id << '/' << shard << '/' << un << " failed";
      }));
    }
    // A missing record was updated or deleted. Continue with the next UN.
    recNext(epoch, shard, un, endUN, ZuMv(buf));
  });
}

void AnyTable::recNext(
  uint64_t epoch, Shard shard, UN un, UN endUN, ZmRef<IOBuf> buf)
{
  m_db->invoke([this, epoch, shard, un, endUN, buf = ZuMv(buf)]() mutable {
    auto cxn = m_db->recoveryCxn(epoch);
    if (!cxn) return;
    if (buf) cxn->send(ZuMv(buf));
    if (++un == endUN) { m_db->recShardDone(); return; }
    run(shard, [this, epoch, shard, un, endUN] {
      recSend(epoch, shard, un, endUN);
    });
  });
}

// Store reads can finish after a disconnect or a new recovery on the same host.
Cxn *DB::recoveryCxn(uint64_t epoch) const
{
  ZmAssert(invoked());
  if (m_failed) return nullptr;
  auto cxn = m_next ? m_next->cxn() : nullptr;
  return m_recovering && cxn && cxn->recoveryEpoch() == epoch && cxn->up() ?
    cxn : nullptr;
}

// build replication buffer
// - first looks in buffer cache for a buffer to copy
// - falls back to row cache
ZmRef<IOBuf> AnyTable::mkBuf(Shard shard, UN un)
{
  ZmAssert(invoked(shard));

  // Copy the complete serialized message, preserving field presence, vtables
  // and nested data. Only the replication/recovery discriminator changes.
  if (auto buf = findBufUN(shard, un)) {
    ZmAssert(record_(msg_(buf->hdr())).get<Msg::ZfField(Record, shard)>() == shard);
    auto copy = allocBuf(shard);
    if (ZuUnlikely(!copy)) return nullptr;
    // Both allocations have pooled base alignment. Preserve the source
    // residue required by this row/envelope, including its nested roots.
    copy->skip = buf->skip & (rowAlign() - 1);
    if (!copy->append(buf->frameSpan())) return nullptr;
    copy->owner = this;
    auto message = msg_(copy->hdr());
    constexpr unsigned tagID =
      Zfb::As<Msg::Root>::template Handler<Msg::Root>::id<Msg::ZfField(Root, body)>() - 1;
    auto tag = Zfb::TableView{message.data()}.field(tagID);
    Zfb::write<uint8_t>(const_cast<uint8_t *>(tag), Msg::Tag::Recovery);
    return copy;
  }
  // build from row cache (without falling through to reading from disk)
  if (auto row = findUN(shard, un))
    return row->replicate(Msg::Tag::Recovery);
  return nullptr;
}

// send commit to replica
void AnyTable::commitSend(Shard shard, UN un)
{
  Zfb::IOBuilder<> fbb{allocBuf(shard)};
  auto commit = saveCommit(fbb, config().id, un, shard);
  fbb.finish(saveMsg(fbb, commit, Msg::Tag::Commit));
  m_db->invoke([db = m_db, buf = saveHdr(fbb, this)]() mutable {
    db->replicate(ZuMv(buf));
  });
}

// prepare replication data
ZmRef<IOBuf> AnyRow::replicate(int type)
{
  ZmAssert(state() == RowState::Committed || state() == RowState::Deleted);

  ZdbDEBUG(m_table->db(), ZeString{}
    << "AnyRow::replicate(" << type << ')');

  Builder fbb{m_table->allocBuf(m_shard), m_table->rowAlign()};
  auto nested = fbb.startNested();
  auto root = !m_vn ? m_table->rowSave(fbb, ptr_()) :
    m_vn > 0 ? m_table->rowSaveUpd(fbb, ptr_()) :
      m_table->rowSaveDel(fbb, ptr_());
  auto data = fbb.endNested(nested, root);
  auto record = saveRecord(fbb, m_table->config().id, m_un, m_sn, m_vn, m_shard, data);
  fbb.finish(saveMsg(fbb, record, type));
  return saveHdr(fbb, m_table);
}

void DB::repStop()
{
  ZmAssert(invoked());

  m_leader = nullptr;
  m_prev = nullptr;
  m_next = nullptr;
  m_recovering = false;
  {
    auto i = m_hostIndex.citer();
    while (Host *host = i()) host->voted(false);
  }
  m_self->voted(true);
  m_nPeers = 1;
}

void Cxn_::send(ZmRef<IOBuf> buf)
{
  ZmAssert(m_db->invoked());
  if (!buf || !up() || m_db->state() == HostState::Stopping) return;
  Tx::send(new TxBuf{m_db->hbAllocator(), ZuMv(buf)});
}

void Cxn_::sent(ZmRef<ZiIOBuf>, bool ok)
{
  // ZiConnection closes the socket after a failed write. A rejected queue
  // submission also needs to close this connection to recover the record gap.
  if (ZuUnlikely(!ok && txContext().length >= 0 && up())) close();
}

void Cxn_::msgRead(ZiRxContext &io)
{
  recv<
    [](Cxn_ *, const ZiRxContext &, ZiIOBuf *buf) -> int {
      if (buf->length < sizeof(Hdr)) return INT_MAX;
      Hdr hdr;
      memcpy(&hdr, buf->data(), sizeof(Hdr));
      unsigned length = hdr.length;
      return (length > INT_MAX - sizeof(Hdr)) ? -1 : int(sizeof(Hdr) + length);
    },
    [](Cxn_ *cxn, const ZiRxContext &, ZmRef<ZiIOBuf> buf) -> int {
      return cxn->msgRead2(new RxBuf{ZuMv(buf)});
    }>(io);
}
int Cxn_::msgRead2(ZmRef<IOBuf> buf)
{
  return verifyHdr(ZuMv(buf), [this](const Hdr *hdr, ZmRef<IOBuf> buf) -> int {
    auto msg = Zdb_::msg(hdr);
    ZmAssert(msg);
    if (ZuUnlikely(!msg)) return -1;

    auto length = uint32_t(hdr->length);

    switch (msg.get<Msg::ZfField(Root, body)>().tag()) {
      case Msg::Tag::Heartbeat:
      case Msg::Tag::Replication:
      case Msg::Tag::Recovery:
      case Msg::Tag::Commit:
	if (ZuLikely(buf->length))
	  m_db->run([this, buf = ZuMv(buf)]() mutable {
	    msgRead3(ZuMv(buf));
	  });
	break;
      default:
	break;
    }

    m_db->mx()->add(&m_hbTimer,
	Zm::now(int(m_db->config().heartbeatTimeout)),
	ZmScheduler::Defer,
	[this](auto &&arm) { return arm([this]() { hbTimeout(); }); },
	m_db->sid());

    return length;
  });
}
void Cxn_::msgRead3(ZmRef<IOBuf> buf)
{
  ZmAssert(m_db->invoked());

  if (!up()) return;

  auto msg = Zdb_::msg_(buf->hdr()); // verified before the DB-thread handoff
  switch (msg.get<Msg::ZfField(Root, body)>().tag()) {
    case Msg::Tag::Heartbeat:
      hbRcvd(hb(msg));
      break;
    case Msg::Tag::Replication:
    case Msg::Tag::Recovery:
      m_db->repRecordRcvd(m_host, ZuMv(buf));
      break;
    case Msg::Tag::Commit:
      repCommitRcvd(ZuMv(buf));
      break;
    default:
      break;
  }
}

void Cxn_::hbRcvd(Msg::HeartbeatView hb)
{
  if (ZuUnlikely(hb.get<Msg::ZfField(Heartbeat, nShards)>() != m_db->nShards())) {
    ZiLOG(Error, "Zdb", ([
      host = ZeString{hb.get<Msg::ZfField(Heartbeat, host)>()},
      peerNShards = hb.get<Msg::ZfField(Heartbeat, nShards)>(), nShards = m_db->nShards()
    ](auto &s) {
      s << "peer " << host << " has " << peerNShards
	<< " shards; local DB has " << nShards;
    }));
    disconnect();
    return;
  }
  if (auto dbState = hb.get<Msg::ZfField(Heartbeat, dbState)>())
    for (auto tableState: dbState.get<Msg::ZfField(DBState, tableStates)>())
      if (ZuUnlikely(tableState.get<Msg::ZfField(TableState, shard)>() >= m_db->nShards())) {
	disconnect();
	return;
      }

  if (!m_host)
    m_db->associate(
      static_cast<Cxn *>(this), hb.get<Msg::ZfField(Heartbeat, host)>());

  if (!m_host) { disconnect(); return; }

  m_db->hbRcvd(m_host, hb);
}

// process received heartbeat
void DB::hbRcvd(Host *host, Msg::HeartbeatView hb)
{
  ZdbDEBUG(this, ZeString{} << "hbDataRcvd()\n"
    << " host=" << ZuPrintPtr{host} << '\n'
    << " self=" << ZuPrintPtr{m_self} << '\n'
    << " leader=" << ZuPrintPtr{m_leader} << '\n'
    << " prev=" << ZuPrintPtr{m_prev} << '\n'
    << " next=" << ZuPrintPtr{m_next} << '\n'
    << " recovering=" << m_recovering
    << " replicating=" << Host::replicating(m_next));

  host->state(hb.get<Msg::ZfField(Heartbeat, state)>());
  auto dbState = hb.get<Msg::ZfField(Heartbeat, dbState)>();
  Zfb::handler(Zfb::View<DBState>{dbState.data()}).load(host->dbState());

  using namespace HostState;

  int state = this->state();

  switch (state) {
    case Electing:
      if (!host->voted()) {
	host->voted(true);
	if (--m_nPeers <= 0) holdElection();
      }
      return;
    case Active:
    case Inactive:
      break;
    default:
      return;
  }

  // check for duplicate leader (dual active)
  switch (state) {
    case Active:
      switch (host->state()) {
	case Active:
	  vote(host);
	  if (host->cmp(m_self) > 0)
	    deactivate(false);
	  else
	    reactivate(host);
	  return;
      }
  }

  // check for new host joining after election
  if (!host->voted()) {
    ++m_nPeers;
    vote(host);
  }
}

// check if new host should be our next in line
void DB::vote(Host *host)
{
  host->voted(true);
  dbStateRefresh();
  if (host != m_next && host != m_prev &&
      m_self->cmp(host) >= 0 && (!m_next || host->cmp(m_next) > 0))
    setNext(host);
}

// send replication message to next-in-line
bool DB::replicate(ZmRef<IOBuf> buf)
{
  ZmAssert(invoked());
  if (m_failed) return false;
  if (m_next)
    if (auto cxn = m_next->cxn()) {
      cxn->send(ZuMv(buf));
      return true;
    }
  return false;
}

// broadcast heartbeat
void DB::hbSend()
{
  ZmAssert(invoked());
  if (state() == HostState::Stopping) return;

  hbSend_();

  mx()->add(&m_hbSendTimer, Zm::now(int(m_cf.heartbeatFreq)),
    ZmScheduler::Defer,
    [this](auto &&arm) { return arm([this]() { hbSend(); }); },
    sid());
}

// send heartbeat (broadcast)
void DB::hbSend_()
{
  ZmAssert(invoked());

  dbStateRefresh();
  auto i = m_cxns.citer();
  while (auto cxn = i()) cxn->hbSend();
}

// send heartbeat (directed)
void DB::hbSend_(Cxn *cxn)
{
  ZmAssert(invoked());

  dbStateRefresh();
  cxn->hbSend();
}

// send heartbeat on a specific connection
void Cxn_::hbSend()
{
  ZmAssert(m_db->invoked());
  if (!up() || m_db->state() == HostState::Stopping) return;

  Host *self = m_db->self();
  auto allocator = m_db->hbAllocator();
  auto buf = allocator->allocBuf(this, 0, info().mps);
  if (ZuUnlikely(!buf)) { close(); return; }
  constexpr uint64_t align = Zfb::Wire::Align;
  uint64_t head = (uint64_t(buf->skip) + sizeof(Hdr) + align - 1) & ~(align - 1);
  unsigned tail = allocator->tailRoom;
  if (ZuUnlikely(head + tail > buf->size)) return;
  Zfb::IOBuilder<> fbb{ZuMv(buf), align, UINT32_MAX, tail, unsigned(head)};
  auto heartbeat = Zfb::save(fbb, Heartbeat{
    self->id(), uint32_t(m_db->state()), m_db->nShards(), &self->dbState()});
  fbb.finish(saveMsg(fbb, heartbeat, Msg::Tag::Heartbeat));

  Tx::send(ZmRef<ZiIOBuf>{saveHdr(fbb, this)});

  ZdbDEBUG(m_db, ZeString{}
    << "hbSend() self{id=" << self->id()
    << ", state=" << m_db->state()
    << ", dbState=" << self->dbState() << '}');
}

// refresh table state vector
void DB::dbStateRefresh()
{
  ZmAssert(invoked());

  DBState &dbState = m_self->dbState();
  SN nextSN;
  {
    ZmGuard guard{m_snLock};
    nextSN = m_nextSN;
  }
  dbState.updateSN(nextSN);
  all_([this, &dbState](AnyTable *table) {
    for (Shard i = 0, n = nShards(); i < n; i++)
      dbState.update(table->config().id, i, table->nextUN(i));
  });
}

// process received replicated record
void DB::repRecordRcvd(Host *host, ZmRef<IOBuf> buf)
{
  ZmAssert(invoked());

  if (!host || m_failed) return;
  if (repStore()) return; // backing data store is replicated
  auto record = Zdb_::record(msg_(buf->hdr())); // caller verified msg
  if (!record) return;
  ZuCSpan id = record.get<Msg::ZfField(Record, table)>();
  AnyTable *table = this->table(id);
  if (ZuUnlikely(!table)) return;

  auto shard = record.get<Msg::ZfField(Record, shard)>();
  if (ZuUnlikely(shard >= nShards())) return;
  if (ZuUnlikely(!table->rowVerify(record))) return;

  ZdbDEBUG(this, (ZeString{}
    << "repRecordRcvd(host=" << host->id() << ", "
    << Record_Print{record, table}));

  replicated(
    host, id, shard, record.get<Msg::ZfField(Record, un)>(),
    record.get<Msg::ZfField(Record, sn)>());
  table->invoke(shard, [table, shard, buf = ZuMv(buf)]() mutable {
    table->repRecordRcvd(shard, ZuMv(buf));
  });
}

// process received replication commit
void Cxn_::repCommitRcvd(ZmRef<IOBuf> buf)
{
  ZmAssert(m_db->invoked());

  if (!m_host || m_db->m_failed) return;
  auto commit = Zdb_::commit(msg_(buf->hdr())); // caller verified msg
  auto id = commit.get<Msg::ZfField(Commit, table)>();
  AnyTable *table = m_db->table(id);
  if (ZuUnlikely(!table)) return;

  ZdbDEBUG(m_db, ZeString{}
    << "repCommitRcvd(host=" << m_host->id() << ", "
    << commit.get<Msg::ZfField(Commit, un)>() << ')');

  auto shard = commit.get<Msg::ZfField(Commit, shard)>();
  if (ZuUnlikely(shard >= m_db->nShards())) return;
  table->invoke(shard, [table, shard, un = commit.get<Msg::ZfField(Commit, un)>()]() mutable {
    table->repCommitRcvd(shard, un);
  });
}

void DB::replicated(Host *host, ZuCSpan tblID, Shard shard, UN un, SN sn)
{
  ZmAssert(invoked());

  bool updated = host->dbState().updateSN(sn + 1);
  updated = host->dbState().update(tblID, shard, un + 1) || updated;
  if ((active() || host == m_next) && !updated) return;
  if (!m_prev) {
    m_prev = host;
    ZiLOG(Info, "Zdb", ([id = ZeString{m_prev->id()}](auto &s) {
      s << "host " << id << " is previous in line";
    }));
  }
}

AnyTable::AnyTable(
  DB *db, TableCf *cf, bool internal, IOBufAllocFactory factory) :
  m_db{db}, m_cf{cf}, m_mx{db->mx()}, m_internal{internal},
  m_storeBufAllocFn{factory(m_mx)}
{
  unsigned n = db->nShards();
  if (!m_storeBufAllocFn)
    throw ZeEXCEPT(Fatal, "Zdb", "cannot acquire store allocator handle");
  m_bufAllocFn.length(n);
  for (unsigned i = 0; i < n; ++i) {
    m_bufAllocFn[i] = factory(m_mx);
    if (!m_bufAllocFn[i]) {
      while (i) m_bufAllocFn[--i] = IOBufAllocFn{};
      throw ZeEXCEPT(Fatal, "Zdb", "cannot acquire shard allocator handle");
    }
  }
  m_nextUN.length(n);
  m_cacheUN.length(n);
  m_bufCacheUN.length(n);
  ZuID cacheID = "Zdb.CacheUN."; cacheID << cf->id;
  ZuID bufCacheID = "Zdb.BufCacheUN."; bufCacheID << cf->id;
  // Each shard owns an independent row cache and buffer cache.
  for (unsigned i = 0; i < n; i++) {
    m_nextUN[i] = 0;
    m_cacheUN[i] = new CacheUN{cacheID}; // @z{suppress: allocation_in_loop}
    m_bufCacheUN[i] = new BufCacheUN{bufCacheID}; // @z{suppress: allocation_in_loop}
  }
}

AnyTable::~AnyTable() noexcept
{
  // close(); // must be called while running
  m_cacheUN.clear();
  m_bufCacheUN.clear();
  // ZmFn is POD to ZtArray; release its captured allocators explicitly.
  for (auto &fn : m_bufAllocFn) fn = IOBufAllocFn{};
}

Ztc::DBTable::TelKey AnyTable::telKey() const
{
  return {m_db->telKey().p<0>(), m_cf->id};
}

void AnyTable::telemetry(Ztc::DBTableTelemetry &data) const
{
  data.dbID = m_db->telKey().p<0>();
  data.id = m_cf->id;
  data.count = count();
  data.cacheLoads = 0;
  data.cacheMisses = 0;
  data.cacheEvictions = 0;
  data.cacheSize = 0;
  for (unsigned i = 0, n = m_db->nShards(); i < n; ++i) {
    ZmCacheStats stats;
    cacheStats(i, stats);
    data.cacheSize += stats.size;
    data.cacheLoads += stats.loads;
    data.cacheMisses += stats.misses;
    data.cacheEvictions += stats.evictions;
  }
  data.cacheMode = m_cf->cacheMode;
}

void AnyTable::count(
  unsigned keyID, ZmRef<IOBuf> key, ZmRef<Count> context)
{
  m_storeTbl->count(keyID, ZuMv(key), CountFn{ZuMv(context),
    [](Count *context, CountResult result) {
      if (ZuUnlikely(result.is<Event>())) {
	ZiLogEvent(ZuMv(result).p<Event>());
	context->fn(Count::Result{});
	return;
      }
      context->fn(Count::Result{result.p<CountData>().count});
    }});
}

void AnyTable::retrieve(
  unsigned keyID, ZmRef<IOBuf> key, ZmRef<Find> context)
{
  m_storeTbl->find(keyID, ZuMv(key), RowFn{ZuMv(context),
    [](Find *context, RowResult result) {
      auto table = context->table;
      if (ZuUnlikely(result.is<Event>())) {
	ZiLogEvent(ZuMv(result).p<Event>());
	auto db = table->db();
	ZiLOG(Fatal, "Zdb", ([
	  id = ZeString{table->id()}, context = ZmRef(context)
	](auto &s) {
	  s << "find of " << id << '/';
	  ZuVStream s_{s};
	  context->printKey(s_);
	  s << " failed";
	}));
	// Invalidate the activation before releasing the failed lookup. Saga
	// continuations must still retire their pending work so teardown drains.
	db->run([db, context = ZmRef(context)]() mutable {
	  db->fail();
	  auto shard = context->shard;
	  db->shardRun(shard, [context = ZuMv(context)]() mutable {
	    context->found(nullptr);
	  });
	});
	return;
      }
      auto shard = context->shard;
      if (ZuLikely(result.is<RowData>())) {
	auto buf = ZuMv(ZuMv(result).p<RowData>().buf);
	table->run(shard, [
	  table, context = ZmRef(context), buf = ZuMv(buf)
	]() mutable {
	  auto shard = context->shard;
	  auto row = table->rowLoad(ZuMv(buf), shard);
	  if (row->shard() != shard) {
	    // sharding inconsistency is fatal, the app is broken
	    ZeString message;
	    message << "find of " << table->id() << '/';
	    {
	      ZuVStream s{message};
	      context->printKey(s);
	    }
	    message << " failed: row " << *row
	      << " shard != find context shard " << shard;
	    ZiLOG(Fatal, "Zdb", ([message = ZuMv(message)](auto &s) {
	      s << message;
	    }));
	    context->found(nullptr);
	  } else
	    context->found(ZuMv(row));
	});
      } else
	table->run(shard, [context = ZmRef(context)]() mutable {
	  context->found(nullptr);
	});
    }});
}

// process inbound replication - record
void AnyTable::repRecordRcvd(Shard shard, ZmRef<IOBuf> buf)
{
  ZmAssert(invoked(shard));

  if (!m_open) return;

  recover(shard, record_(msg_(buf->hdr())));
  write(shard, buf, false);
}

// process inbound replication - committed
void AnyTable::repCommitRcvd(Shard shard, UN un)
{
  ZmAssert(invoked(shard));

  if (!m_open) return;

  commitSend(shard, un);
  evictBuf(shard, un);
}

// recover record
void AnyTable::recover(Shard shard, Msg::RecordView record)
{
  rowRecover(record);
  m_db->recoveredSN(record.get<Msg::ZfField(Record, sn)>());
  recoveredUN(shard, record.get<Msg::ZfField(Record, un)>());
}

// outbound replication + persistency
void AnyTable::write(Shard shard, ZmRef<IOBuf> buf, bool active)
{
  ZmAssert(invoked(shard));

  cacheBuf(shard, buf);
  auto db = this->db();
  if (ZuLikely(active) || !db->repStore()) {
    // leader, or follower without replicated data store - will
    // evict buf when write to data store is committed
    db->invoke([db, buf]() mutable { db->replicate(ZuMv(buf)); });
    store(shard, ZuMv(buf));
  } else {
    // follower with replicated data store - will evict buf
    // when leader subsequently sends commit, unless message is recovery
    auto msg = msg_(buf->hdr());
    auto un = record_(msg).get<Msg::ZfField(Record, un)>();
    bool recovery = recovery_(msg);
    db->invoke([db, buf = ZuMv(buf)]() mutable { db->replicate(ZuMv(buf)); });
    if (recovery)
      evictBuf(shard, un);
  }
}

// low-level internal write to backing data store
void AnyTable::store(Shard shard, ZmRef<IOBuf> buf)
{
  ZmAssert(invoked(shard));

  if (ZuUnlikely(!m_open)) return; // table is closing

  store_(shard, ZuMv(buf));
}
void AnyTable::store_(Shard shard, ZmRef<IOBuf> buf)
{
  m_storeTbl->write(ZuMv(buf), CommitFn{this,
    [](AnyTable *this_, ZmRef<IOBuf> buf, CommitResult result) {
      this_->committed(ZuMv(buf), ZuMv(result));
    }});
}
void AnyTable::committed(ZmRef<IOBuf> buf, CommitResult result)
{
  auto msg = msg_(buf->hdr());
  auto record = record_(msg);
  auto shard = record.get<Msg::ZfField(Record, shard)>();
  auto un = record.get<Msg::ZfField(Record, un)>();
  if (ZuUnlikely(result.is<Event>())) {
    ZiLogEvent(ZuMv(result).p<Event>());
    ZiLOG(Fatal, "Zdb", ([id = this->id(), shard, un](auto &s) {
      s << "store of " << id << '/' << shard << '/' << un << " failed";
    }));
    auto db = this->db();
    db->run([db]() { db->fail(); }); // trigger failover
    return;
  }
  bool recovery = recovery_(msg);
  run(shard, [this, shard, un, recovery]() {
    evictBuf(shard, un);
    if (!recovery) commitSend(shard, un);
  });
}

// cache buffer
void AnyTable::cacheBuf(Shard shard, ZmRef<IOBuf> buf)
{
  cacheBufUN(shard, buf.mutablePtr());
  cacheBuf_(shard, ZuMv(buf));
}

// evict buffer
void AnyTable::evictBuf(Shard shard, UN un)
{
  if (auto buf = evictBufUN(shard, un))
    evictBuf_(shard, static_cast<IOBuf *>(buf));
}

// DB::open() iterates over tables, calling open()
// - each store table open calls table->opened(OpenResult) on success
template <typename L>
void AnyTable::open(L &&l)
{
  /* ZiLOG(Debug, "Zdb",
    ([hostID = db()->config().hostID, open = unsigned(m_open)](auto &s) {
      s << hostID << " m_open=" << open;
    })); */

  ZmAssert(invoked(0));
  ZmAssert(!m_open);

  if (m_open) {
    l(true);
    return;
  }

  SchemaBuf buf;
  auto schema = rowSchema(buf);
  db()->store()->open(
    m_internal,
    id(),
    rowFields(), rowKeyFields(), schema, m_storeBufAllocFn,
    [this, buf = ZuMv(buf), l = ZuFwd<L>(l)](OpenResult result) mutable {
      buf.null();
      invoke(0, [this, l = ZuMv(l), result = ZuMv(result)]() mutable {
	l(opened(ZuMv(result)));
      });
    });
}

bool AnyTable::opened(OpenResult result)
{
  ZdbDEBUG(m_db, ([
    hostID = m_db->config().hostID, open = unsigned(m_open)
  ](auto &s) {
    s << hostID << " m_open=" << open;
  }));

  ZmAssert(invoked(0));
  ZmAssert(!m_open);

  if (m_open) return true;

  if (!result.is<OpenData>()) {
    if (result.is<Event>())
      ZiLogEvent(ZuMv(result).p<Event>());
    return false;
  }

  const auto &data = result.p<OpenData>();
  if (ZuUnlikely(!data.storeTbl)) return false;
  m_storeTbl = data.storeTbl;
  m_open = 1; // close the handle even if recovery metadata is invalid
  if (ZuUnlikely(data.un.length() != m_db->nShards())) return false;
  m_count = data.count;
  m_db->recoveredSN(data.sn);
  for (unsigned i = 0, n = m_db->nShards(); i < n; i++)
    recoveredUN(i, data.un[i]);
  return true;
}

template <typename L>
void AnyTable::close(L &&l)
{
  /* ZiLOG(Debug, "Zdb",
    ([hostID = db()->config().hostID, open = unsigned(m_open)](auto &s) {
      s << hostID << " m_open=" << open;
    })); */

  ZmAssert(invoked(0));

  // ensure idempotence

  if (!m_open) {
    l();
    return;
  }

  if (!m_storeTbl) {
    l();
    m_open = 0;
    return;
  }

  m_storeTbl->close([this, l = ZuFwd<L>(l)]() mutable {
    invoke(0, [this, l = ZuMv(l)]() mutable {
      m_storeTbl = nullptr;
      l();
      m_open = 0;
    });
  });
}

// The local catalog stays outside the registry of replicated tables.
void SagaDB::sagaCatalogOpen(ZmRef<SagaCatalog> context)
{
  m_sagaTypeTable->run(0, [this, context = ZuMv(context)]() mutable {
    // A failed local write may have consumed a UN. Recover from storage on retry.
    m_sagaTypeTable->m_nextUN[0] = 0;
    m_sagaTypeTable->open([this, context = ZuMv(context)](bool ok) mutable {
      run([this, context = ZuMv(context), ok]() mutable {
        if (ZuUnlikely(!ok)) {
          context->error = ZeEXCEPT(Fatal, "Zdb", "saga_type open failed");
          sagaCatalogClose(ZuMv(context));
          return;
        }
        sagaCatalogScan(ZuMv(context), false);
      });
    });
  });
}

void SagaDB::sagaCatalogClose(ZmRef<SagaCatalog> context)
{
  m_sagaTypeTable->run(0, [this, context = ZuMv(context)]() mutable {
    m_sagaTypeTable->close([this, context = ZuMv(context)]() mutable {
      run([this, context = ZuMv(context)]() mutable {
        sagaCatalogFinish(ZuMv(context));
      });
    });
  });
}

bool AnyRow::insert_(UN un)
{
  if (m_state != RowState::Undefined) return false;
  m_state = RowState::Insert;
  m_un = un;
  return true;
}
bool AnyRow::update_(UN un)
{
  if (m_state != RowState::Committed) return false;
  m_state = RowState::Update;
  m_origUN = m_un;
  m_un = un;
  return true;
}
bool AnyRow::del_(UN un)
{
  if (m_state != RowState::Committed) return false;
  m_state = RowState::Delete;
  m_origUN = m_un;
  m_un = un;
  return true;
}

bool AnyRow::commit_()
{
  switch (m_state) {
    default: return false;
    case RowState::Insert:
    case RowState::Update:
    case RowState::Delete: break;
  }
  if (ZuUnlikely(!m_table->allocUN(m_shard, m_un))) {
    abort_();
    return false;
  }
  m_sn = m_table->db()->allocSN();
  switch (m_state) {
    case RowState::Insert:
      m_state = RowState::Committed;
      break;
    case RowState::Update:
      m_state = RowState::Committed;
      m_origUN = nullUN();
      ++m_vn;
      break;
    case RowState::Delete:
      m_state = RowState::Deleted;
      m_origUN = nullUN();
      m_vn = -m_vn - 1;
      break;
  }
  return true;
}

bool AnyRow::abort_()
{
  switch (m_state) {
    default: return false;
    case RowState::Insert:
      m_state = RowState::Undefined;
      m_un = nullUN();
      break;
    case RowState::Update:
      // The payload may have changed in place. Retire all pins before
      // the update wrapper removes the row from the cache.
      m_state = RowState::Aborted;
      if (pinned()) m_pinCount = 0;
      m_un = m_origUN;
      m_origUN = nullUN();
      break;
    case RowState::Delete:
      m_state = RowState::Committed;
      m_un = m_origUN;
      m_origUN = nullUN();
      break;
  }
  return true;
}

} // namespace Zdb_

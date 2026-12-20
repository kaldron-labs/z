//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdbTestBuffers.hh"

#include <zof/ZuTestUtil.hh>

#include <zof/ZfCf.hh>

#include "../../zdb/test/ZdbTestCf.hh"

#include <zof/ZiMxConfig.hh>

#include <zof/ZiLog.hh>

#include "ZiTest.hh"

#include <zof/Zdb.hh>

#include "ZdbMockStore.hh"
#include "ZdbTest.hh"
#include "ZdbRepairTest.hh"
#include <zof/ZfbReflect.hh>

#include "ZdbSagaTestDefs.hh"
#include "ZdbPolicyTable.hh"

using namespace ZuTestUtil;

namespace zdbtest {

struct SmallPolicy {
friend ZuUnsigned<256> ZdbBufSize(SmallPolicy *);
friend ZuStringT<"Zdb.Test.Small"> ZdbBufHeapID(SmallPolicy *);
friend Zfb::AsTable<"zdbtest.SmallPolicy"> ZfbFmt(SmallPolicy *);

  unsigned	id;
  ZtString<>	value;
};
PolicyTable<SmallPolicy> *ZdbTableType(SmallPolicy *);
ZfStruct(, (SmallPolicy, FB),
  (id, (Ctor<0>, Keys<0>), UInt32), (value, (Ctor<1>), String));

struct LargePolicy {
friend ZuUnsigned<1024> ZdbBufSize(LargePolicy *);
friend ZuStringT<"Zdb.Test.Large"> ZdbBufHeapID(LargePolicy *);
friend Zfb::AsTable<"zdbtest.LargePolicy"> ZfbFmt(LargePolicy *);

  uint64_t	id;
  ZtString<>	value;
};
PolicyTable<LargePolicy> *ZdbTableType(LargePolicy *);
ZfStruct(, (LargePolicy, FB),
  (id, (Ctor<0>, Keys<0>), UInt64), (value, (Ctor<1>), String));

struct KeyOrder {
  unsigned	member;
  unsigned	group;
};
ZfStruct(, KeyOrder,
  (member,	(Ctor<0>, (Keys<0, 1>), Group<0>),	UInt32),
  (group,	(Ctor<1>, (Keys<0, 1>), Group<1>),	UInt32));

struct MoveSubmit {
  bool		*result;
  ZmSemaphore	*done;

  MoveSubmit(bool *result_, ZmSemaphore *done_) :
    result{result_}, done{done_} { }
  MoveSubmit(const MoveSubmit &) = delete;
  MoveSubmit &operator =(const MoveSubmit &) = delete;
  MoveSubmit(MoveSubmit &&) = default;
  MoveSubmit &operator =(MoveSubmit &&) = default;

  void operator ()(bool ok) {
    *result = ok;
    done->post();
  }
};

struct MoveComplete {
  bool		*result;
  unsigned	*called;
  ZmSemaphore	*done;

  MoveComplete(bool *result_, unsigned *called_, ZmSemaphore *done_) :
    result{result_}, called{called_}, done{done_} { }
  MoveComplete(const MoveComplete &) = delete;
  MoveComplete &operator =(const MoveComplete &) = delete;
  MoveComplete(MoveComplete &&) = default;
  MoveComplete &operator =(MoveComplete &&) = default;

  void operator ()(bool ok) {
    *result = ok;
    ++*called;
    done->post();
  }
};

} // zdbtest

template <typename T>
static T roundTrip(const T &data)
{
  auto fbb = ZdbRowBuilder<T>{zdbtest::sampleAllocator<T>()};
  auto bytes = fbb.finish(Zfb::save(fbb, data));
  ZmAssert(Zfb::verify<T>(bytes));
  return Zfb::load<T>(bytes);
}

static bool data(unsigned size)
{
  Zdb_::SagaPayload payload;
  payload.length(size, false);
  for (unsigned i = 0; i < size; ++i) payload[i] = uint8_t(i);

  Zdb_::SagaData row{
    .type = "orderNew",
    .id = (uint128_t(1)<<127) | 42,
    .shard = 7,
    .data = ZuMv(payload),
    .rollback = 3
  };
  auto loaded = roundTrip(row);
  if (loaded.type != row.type || loaded.id != row.id ||
      loaded.shard != row.shard || loaded.data.length() != size ||
      loaded.rollback != row.rollback)
    return false;
  for (unsigned i = 0; i < size; ++i)
    if (loaded.data[i] != uint8_t(i)) return false;
  return true;
}

static void rows()
{
  ZuTestScope(rows);

  ZuCheck(data(ZdbSaga_BuiltinSize - 1));
  ZuCheck(data(ZdbSaga_BuiltinSize));
  ZuCheck(data(ZdbSaga_BuiltinSize + 1));

  Zdb_::SagaStep step{
    .type = "orderNew",
    .id = (uint128_t(1)<<96) | 7,
    .step = uint32_t(0xf1234567),
    .shard = 63,
    .un = uint64_t(0xf123456789abcdef)
  };
  auto loadedStep = roundTrip(step);
  ZuCheck(loadedStep.type == step.type);
  ZuCheck(loadedStep.id == step.id);
  ZuCheck(loadedStep.step == step.step);
  ZuCheck(loadedStep.shard == step.shard);
  ZuCheck(loadedStep.un == step.un);

  auto op = [](ZdbSagaOp::T op) {
    Zdb_::SagaTypePhase typePhase{
      .type = "orderNew",
      .table = "orders",
      .phase = 3,
      .op = op
    };
    auto loadedTypePhase = roundTrip(typePhase);
    return loadedTypePhase.type == typePhase.type &&
      loadedTypePhase.phase == typePhase.phase &&
      loadedTypePhase.table == typePhase.table &&
      loadedTypePhase.op == typePhase.op;
  };
  ZuCheck(op(ZdbSagaOp::Invalid));
  ZuCheck(op(ZdbSagaOp::Insert));
  ZuCheck(op(ZdbSagaOp::Update));
  ZuCheck(op(ZdbSagaOp::Delete));
}

static bool payload(unsigned size)
{
  Zdb_::SagaPayload input;
  input.length(size, false);
  for (unsigned i = 0; i < size; ++i) input[i] = uint8_t(i);
  auto saga = zdbtest::payloadSaga(ZuMv(input));
  Zdb_::SagaPayload saved;
  if (saga->save(saved)) return false;
  auto loaded = zdbtest::payloadSagaDef().load(saved);
  Zdb_::SagaPayload again;
  if (!loaded || loaded->db() || loaded->save(again)) return false;
  return saved == again;
}

static void dispatch()
{
  ZuTestScope(dispatch);
  auto saga = zdbtest::sagaA(42);
  ZuCheck(saga->type() == "sagaA");
  ZuCheck(saga->definition().phases.length() == 3 && saga->nSteps() == 3);
  auto pos = saga->position();
  auto phase = pos.seek(2);
  ZuCheck(phase && phase->table == "payment" && phase->op == ZdbSagaOp::Delete);
  Zdb_::SagaPayload data;
  ZuCheck(saga->save(data) == Zfb::Error::OK);
  auto loaded = zdbtest::sagaADef().load(data);
  ZuCheck(loaded->type() == "sagaA" && !loaded->db());
  Zdb_::SagaPayload again;
  ZuCheck(loaded->save(again) == Zfb::Error::OK && data == again);
  Zdb_::SagaDefs sagas{zdbtest::sagaADef(), zdbtest::sagaBDef()};
  ZtArray<Zdb_::SagaTypePhase, ZtArrayHeapID<"Zdb.Test.Saga.Catalog">> catalog;
  for (unsigned i = 0; i < sagas.length(); ++i) {
    Zdb_::SagaTypePhase row;
    for (unsigned j = 0; sagas[i].phaseDef(j, row); ++j)
      catalog.push(ZuMv(row));
  }
  ZuCheck(catalog.length() == 4);
  ZuCheck(catalog[0].type == "sagaA");
  ZuCheck(catalog[0].table == "order");
  ZuCheck(catalog[3].type == "sagaB");
  ZuCheck(catalog[3].op == ZdbSagaOp::Update);
  ZuCheck(payload(0));
  ZuCheck(payload(ZdbSaga_BuiltinSize - 1));
  ZuCheck(payload(ZdbSaga_BuiltinSize));
  ZuCheck(payload(ZdbSaga_BuiltinSize + 1));
  ZuCheck(payload(4 * ZdbSaga_BuiltinSize));
}

static void destruction()
{
  ZuTestScope(destruction);
  auto before = zdbtest::sagaADestroyed();
  {
    ZmRef<ZdbAnySaga> common = zdbtest::sagaA();
    ZuCheck(common->refCount() == 1);
  }
  ZuCheck(zdbtest::sagaADestroyed() == before + 1);
}

static void catalog()
{
  ZuTestScope(catalog);
  Zdb_::SagaDefs sagas{zdbtest::sagaADef(), zdbtest::sagaBDef()};
  ZmRef<Zdb_::SagaDefHash> hash =
    new Zdb_::SagaDefHash{unsigned(sagas.length())};
  for (unsigned i = 0; i < sagas.length(); ++i)
    hash->add(ZuCSpan{sagas[i].type}, i);
  auto context = []() {
    ZmRef<Zdb_::SagaCatalog> c = new Zdb_::SagaCatalog{};
    c->seen.length(2, false);
    memset(c->seen.data(), 0, c->seen.length());
    return c;
  };
  auto row = [&sagas](unsigned type, unsigned phase) {
    Zdb_::SagaTypePhase row;
    sagas[type].phaseDef(phase, row);
    return row;
  };

  auto empty = context();
  empty->end(empty->typeIndex >= 0 ? sagas[empty->typeIndex].phases.length() : 0);
  ZuCheck(!empty->error);
  ZuCheck(!empty->seen[0] && !empty->seen[1]);

  auto exact = context();
  exact->load(sagas, *hash, row(0, 0));
  exact->load(sagas, *hash, row(0, 1));
  exact->load(sagas, *hash, row(0, 2));
  exact->load(sagas, *hash, row(1, 0));
  exact->end(exact->typeIndex >= 0 ? sagas[exact->typeIndex].phases.length() : 0);
  ZuCheck(!exact->error);
  ZuCheck(exact->seen[0] && exact->seen[1]);

  auto historical = context();
  historical->load(sagas, *hash, {"oldSaga", "oldTable", 0, ZdbSagaOp::Insert});
  historical->load(sagas, *hash, row(1, 0));
  historical->end(historical->typeIndex >= 0 ? sagas[historical->typeIndex].phases.length() : 0);
  ZuCheck(!historical->error);
  ZuCheck(!historical->seen[0] && historical->seen[1]);

  auto partial = context();
  partial->load(sagas, *hash, row(0, 0));
  partial->end(partial->typeIndex >= 0 ? sagas[partial->typeIndex].phases.length() : 0);
  ZuCheck(bool(partial->error));

  auto boundary = context();
  boundary->load(sagas, *hash, row(0, 0));
  boundary->load(sagas, *hash, row(1, 0));
  ZuCheck(bool(boundary->error));

  auto missing = context();
  missing->load(sagas, *hash, row(0, 1));
  ZuCheck(bool(missing->error));

  auto gap = context();
  gap->load(sagas, *hash, row(0, 0));
  gap->load(sagas, *hash, row(0, 2));
  ZuCheck(bool(gap->error));

  auto duplicate = context();
  duplicate->load(sagas, *hash, row(0, 0));
  duplicate->load(sagas, *hash, row(0, 0));
  ZuCheck(bool(duplicate->error));

  auto table = context();
  auto wrongTable = row(0, 0);
  wrongTable.table = "wrong";
  table->load(sagas, *hash, ZuMv(wrongTable));
  ZuCheck(bool(table->error));

  auto op = context();
  auto wrongOp = row(0, 0);
  wrongOp.op = ZdbSagaOp::Update;
  op->load(sagas, *hash, ZuMv(wrongOp));
  ZuCheck(bool(op->error));

  auto extra = context();
  extra->load(sagas, *hash, row(1, 0));
  auto extraPhase = row(1, 0);
  extraPhase.phase = 1;
  extra->load(sagas, *hash, ZuMv(extraPhase));
  ZuCheck(bool(extra->error));

  Zdb_::SagaTypePhase unused;
  ZuCheck(!sagas[1].phaseDef(1, unused));
  ZuCheck(!sagas[0].phaseDef(3, unused));
}

static void groupKeys()
{
  ZuTestScope(groupKeys);
  using Model = zdbtest::KeyOrder;
  auto primary = Zdb_::SplitKey<Model, 0>::storeFields();
  auto secondary = Zdb_::SplitKey<Model, 1>::storeFields();
  ZuCheck(primary.length() == 2);
  ZuCheck(primary[0]->id == "member");
  ZuCheck(primary[1]->id == "group");
  ZuCheck(secondary.length() == 2);
  ZuCheck(secondary[0]->id == "group");
  ZuCheck(secondary[1]->id == "member");
  Model row{17, 23};
  using Key = ZuStructKeyT<Model, 1>;
  Key key{ZuStructKey<1>(row)};
  ZuCheck(key.p<0>() == 17);
  ZuCheck(key.p<1>() == 23);
  auto fields = ZfVFields<Key>();
  ZuCheck(fields.data() == ZfVKeyFields<Model>()[1].data());
  ZuCheck(fields[0]->get.get<ZfFieldTC::UInt32>(&key, 0) == 17);
  ZuCheck(secondary[0]->get.get<ZfFieldTC::UInt32>(&key, 1) == 23);
  ZuCheck(secondary[1]->get.get<ZfFieldTC::UInt32>(&key, 0) == 17);
  auto plain = Zdb_::SplitKey<zdbtest::Order, 0>::storeFields();
  ZuCheck(plain[0]->id == "symbol");
  ZuCheck(plain[1]->id == "orderID");
}

static void repeatedLayout()
{
  ZuTestScope(repeatedLayout);
  auto saga = zdbtest::repeatSaga(3, 2);
  ZuCheck(saga->definition().phases.length() == 4 && saga->nSteps() == 7);
  Zdb_::SagaPayload payload;
  ZuCheck(saga->save(payload) == Zfb::Error::OK);
  auto loaded = zdbtest::repeatSagaDef().load(payload);
  ZuCheck(loaded->nSteps() == 7);
  auto pos = loaded->position();
  const unsigned phases[] = {0, 0, 0, 1, 2, 2, 3};
  const unsigned iterations[] = {0, 1, 2, 0, 0, 1, 0};
  auto check = [&pos, &loaded, &phases, &iterations](unsigned step) {
    return pos.seek(step) == &loaded->definition().phases[phases[step]] &&
      pos.step() == step && pos.iteration() == iterations[step];
  };
  bool forward = true, reverse = true;
  for (unsigned i = 0; i < pos.size(); ++i) forward &= check(i);
  ZuCheck(forward);
  ZuCheck(!pos.seek(pos.size()));
  for (unsigned i = pos.size(); i; ) reverse &= check(--i);
  ZuCheck(reverse);
  ZuCheck(!loaded->iteration());
  auto empty = zdbtest::repeatSaga();
  auto emptyPos = empty->position();
  ZuCheck(emptyPos.size() == 2);
  ZuCheck(emptyPos.seek(0) == &empty->definition().phases[1]);
  ZuCheck(emptyPos.seek(1) == &empty->definition().phases[3]);
  ZuCheck(emptyPos.seek(0) == &empty->definition().phases[1]);
  auto large = zdbtest::repeatSaga(UINT32_MAX - 2, 0);
  auto largePos = large->position();
  ZuCheck(largePos.size() == UINT32_MAX);
  ZuCheck(largePos.seek(UINT32_MAX - 1) == &large->definition().phases[3]);
  ZuCheck(largePos.seek(1) == &large->definition().phases[0]);
  ZuCheck(largePos.iteration() == 1);
  ZuCheck(!zdbtest::repeatSaga(UINT32_MAX - 1, 0)->nSteps());
  ZuCheck(!zdbtest::repeatSaga(UINT64_MAX, UINT64_MAX)->nSteps());
  Zdb_::SagaDefs sagas{zdbtest::repeatSagaDef()};
  ZmRef<Zdb_::SagaDefHash> hash =
    new Zdb_::SagaDefHash{unsigned(sagas.length())};
  hash->add(ZuCSpan{sagas[0].type}, 0);
  ZmRef<Zdb_::SagaCatalog> catalog = new Zdb_::SagaCatalog{};
  catalog->seen.length(1);
  Zdb_::SagaTypePhase row;
  bool rows = true;
  for (unsigned phase = 0; phase < 4; ++phase) {
    rows &= empty->definition().phaseDef(phase, row);
    rows &= row.repeat == (phase == 0 || phase == 2);
    catalog->load(sagas, *hash, row);
  }
  catalog->end(sagas[0].phases.length());
  ZuCheck(rows && !catalog->error);
  catalog = new Zdb_::SagaCatalog{};
  catalog->seen.length(1);
  empty->definition().phaseDef(0, row);
  row.repeat = false;
  catalog->load(sagas, *hash, row);
  ZuCheck(bool(catalog->error));
}

static ZuPtr<const ZfCf::AnyNode> cf(bool separate = false, bool multiHost = false)
{
  auto scan = ZfCf::scan(ZtString<>{} <<
    "zdb: {\n"
    "  thread: zdb,\n" <<
    (separate ? "  threads: [shard],\n" : "") <<
    "  store: {thread: store},\n"
    "  hostID: self,\n" <<
    (multiHost ?
      "  electionTimeout: 60,\n"
      "  hosts: {self: {ip: 127.0.0.1, port: 1, priority: 10},\n"
      "          peer: {ip: 127.0.0.1, port: 1, priority: 100}},\n" :
      "  hosts: {self: {standalone: true}},\n") <<
    "  tables: {o: {cacheMode: All}}\n"
    "},\n"
    "mx: {\n"
    "  nThreads: " << (separate ? 5 : 4) << ",\n"
    "  threads: {\n"
    "    1: {name: rx, isolated: true},\n"
    "    2: {name: tx, isolated: true},\n"
    "    3: {name: zdb, isolated: true},\n"
    "    4: {name: store, isolated: true}\n" <<
    (separate ? "    ,5: {name: shard, isolated: true}\n" : "") <<
    "  },\n"
    "  rxThread: rx,\n"
    "  txThread: tx\n"
    "}\n");
  return ZuMv(scan.p<1>());
}

static ZmSemaphore *active_;
static ZmSemaphore *down_;
static unsigned activations;

namespace UpdateCase {
  enum { Abort, Return, Throw, Reject };
}

static void ordinaryUpdate(unsigned mode)
{
  ZuTestScopeRT(ordinaryUpdate);
  using namespace UpdateCase;
  using zdbtest::Order;
  using Row = ZdbRow<Order>;
  using Ref = ZdbRowRef<Order>;
  auto config = cf(true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<Zdb> db = new Zdb{};
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<Order>("o");
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());

  unsigned writes = 0, reads = 0;
  store->writeFn([&writes](ZuCSpan id) { if (id == "o") ++writes; });
  store->findFn([&reads](ZuCSpan id) { if (id == "o") ++reads; });
  auto run = [table = orders.ptr()](auto fn) {
    return ZmBlock<bool>{}([table, &fn](auto done) {
      table->run(0, [table, &fn, done = ZuMv(done)]() mutable {
	done(fn(table));
      });
    });
  };
  // Leave the insert pending so a new lookup must use its replication buffer.
  store->deferWork(true);
  Ref retained;
  bool invalidated = run([mode, &retained](auto *table) {
    retained = new Row{table, 0};
    table->insert(retained, [](Row *row) {
      if (!row) return;
      new (row->ptr()) Order{
	"IBM", 1, "FIX0", "original", 1, zdbtest::Side::Buy, {100}, {50}};
      row->commit();
    });
    if (retained->state() != ZdbRowState::Committed) return false;
    if (mode == Abort) {
      retained->pin();
      retained->pin();
    }
    auto un = retained->un();
    auto vn = retained->vn();
    auto sn = retained->sn();
    bool called = false, caught = false, ok = true;
    auto change = [mode, table, &called, &ok](Row *row) {
      if (!row) return;
      called = true;
      row->data().qtys[0] = 100;
      if (mode == Abort) ok = row->abort() && !row->abort();
      if (mode == Return || mode == Throw) {
	row->data().clOrdID = "abandoned";
	if (mode == Throw)
	  throw ZeEXCEPT(Error, "ZdbTest", "abandon update");
      }
      if (mode == Reject) {
	// Consume the pending UN before this update tries to commit.
	Ref other = new Row{table, 0};
	table->insert(other, [&ok](Row *insert) {
	  if (!insert) { ok = false; return; }
	  new (insert->ptr()) Order{
	    "ABC", 2, "FIX1", "other", 2, zdbtest::Side::Buy, {1}, {1}};
	  ok = bool(insert->commit());
	});
	ok &= !row->commit();
      }
    };
    try {
      if (mode == Return || mode == Throw)
	table->template update<ZuSeq<1>>(retained, change);
      else
	table->update(retained, change);
    } catch (ZeException &) { caught = true; }
    bool noUpdate = false, noDelete = false;
    table->update(retained, [&noUpdate](Row *row) { noUpdate = !row; });
    table->del(retained, [&noDelete](Row *row) { noDelete = !row; });
    return called && ok && caught == (mode == Throw) && noUpdate && noDelete &&
      retained->state() == ZdbRowState::Aborted && retained->evicted() &&
      retained->un() == un && retained->vn() == vn && retained->sn() == sn;
  });
  store->deferWork(false);
  unsigned inserts = mode == Reject ? 2 : 1;
  ZuCheckRT(invalidated && writes == inserts);
  auto find = [table = orders.ptr()](const char *secondary = nullptr,
      bool cold = false) {
    return ZmBlock<Ref>{}([table, secondary, cold](auto done) {
      table->run(0, [table, secondary, cold, done = ZuMv(done)]() mutable {
	if (cold) table->evict<0>(0, ZuFwdTuple("IBM", uint64_t(1)));
	if (secondary)
	  table->find<1>(0, ZuFwdTuple("FIX0", secondary), ZuMv(done));
	else
	  table->find<0>(0, ZuFwdTuple("IBM", uint64_t(1)), ZuMv(done));
      });
    });
  };
  auto loaded = find();
  ZuCheckRT(loaded && loaded.ptr() != retained.ptr() &&
    loaded->state() == ZdbRowState::Committed && loaded->data().qtys[0] == 50);
  ZuCheckRT(find("original").ptr() == loaded.ptr() && !reads);
  store->performWork();
  ZuCheckRT(!find("abandoned"));
  auto fresh = find(nullptr, true);
  ZuCheckRT(reads == 2 && fresh && fresh->data().qtys[0] == 50);
  bool accepted = run([&fresh, mode](auto *table) {
    if (!fresh) return false;
    auto vn = fresh->vn();
    auto un = table->nextUN(0);
    bool committed = false, caught = false;
    auto increment = [mode, &committed](Row *row) {
      if (!row) return;
      ++row->data().qtys[0];
      if (mode == Throw) row->data().clOrdID = "accepted";
      committed = bool(row->commit());
      if (mode == Throw)
	throw ZeEXCEPT(Error, "ZdbTest", "after commit");
    };
    try {
      if (mode == Throw)
	table->template update<ZuSeq<1>>(fresh, increment);
      else
	table->update(fresh, increment);
    } catch (ZeException &) { caught = true; }
    return committed && caught == (mode == Throw) &&
      fresh->un() == un && fresh->vn() == vn + 1 && fresh->data().qtys[0] == 51;
  });
  ZuCheckRT(accepted && writes == inserts + 1);
  ZuCheckRT(find().ptr() == fresh.ptr());
  ZuCheckRT(find(mode == Throw ? "accepted" : "original").ptr() == fresh.ptr());
  store->sync();
  // With no pending buffer, eviction must force a store read.
  bool aborted = run([&fresh](auto *table) {
    if (!fresh) return false;
    table->update(fresh, [](Row *row) {
      if (row) row->data().qtys[0] = 200;
    });
    return fresh->state() == ZdbRowState::Aborted && fresh->evicted();
  });
  ZuCheckRT(aborted && writes == inserts + 1);
  auto saved = find();
  ZuCheckRT(reads == 3 && saved && saved.ptr() != fresh.ptr() &&
    saved->data().qtys[0] == 51);
  store->writeFn({});
  store->findFn({});
  saved = {};
  fresh = {};
  loaded = {};
  retained = {};
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();
}

static void indexes()
{
  ZuTestScope(indexes);
  using namespace Zdb_;
  auto config = cf(true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  ZmSemaphore paused, completed;
  context->orders = orders;
  context->pauseStep = 0;
  context->paused = &paused;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  auto saga = zdbtest::liveSaga(44);
  bool accepted = ZmBlock<bool>{}([db, saga, &completed](auto wake) {
    db->saga(0, 44, saga,
      [wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
      [&completed](bool) { completed.post(); });
  });
  ZuCheck(accepted);
  paused.wait();
  ZmRef<SagaStepHashObj> steps = new SagaStepHashObj{};
  ZmRef<SagaUNHashObj> uns = new SagaUNHashObj{};
  ZmRef<SagaRec> effect = new SagaRec{saga, nullptr, 7, 0, 0, SagaOp::Insert};
  ZmRef<SagaRec> noop = new SagaRec{saga, nullptr, nullUN(), 1, 0, SagaOp::Delete};
  ZmRef<SagaRec> other = new SagaRec{saga, nullptr, 7, 2, 1, SagaOp::Update};
  steps->addNode(effect.ptr());
  steps->addNode(noop.ptr());
  steps->addNode(other.ptr());
  uns->addNode(static_cast<SagaUNHash::Node *>(effect.ptr()));
  uns->addNode(static_cast<SagaUNHash::Node *>(other.ptr()));
  effect = nullptr;
  noop = nullptr;
  other = nullptr;
  ZuCheck(steps->count_() == 3);
  ZuCheck(uns->count_() == 2);
  ZuCheck(bool(uns->find(SagaUNKey{nullptr, 0, 7})));
  ZuCheck(bool(uns->find(SagaUNKey{nullptr, 1, 7})));
  ZuCheck(!uns->find(SagaUNKey{nullptr, 0, nullUN()}));
  auto rec = steps->find(SagaStepKey{saga->type(), saga->id(), 0});
  ZuCheck(bool(rec));
  ZuCheck(rec->un == 7);
  uns->delNode(static_cast<SagaUNHash::Node *>(rec.ptr()));
  steps->delNode(rec.ptr());
  rec = nullptr;
  ZuCheck(!uns->find(SagaUNKey{nullptr, 0, 7}));
  ZuCheck(!steps->find(SagaStepKey{saga->type(), saga->id(), 0}));
  ZuCheck(steps->count_() == 2);
  uns->clean();
  steps->clean();
  ZuCheck(!uns->count_());
  ZuCheck(!steps->count_());
  db->run([context]() { context->release(); });
  completed.wait();
  ZuCheck(db->stop());
  orders = {};
  context->orders = nullptr;
  ZuCheck(mx.stop());
  db->final();
  db = {};
  store = {};
}

static void registration()
{
  ZuTestScope(registration);
  using DB = zdbtest::LiveDB;
  using SagaDefs = Zdb_::SagaDefs;
  ZmRef<DB> db = new DB{};
  auto reject = [db](SagaDefs sagaDefs) {
    try { db->sagas(ZuMv(sagaDefs)); }
    catch (ZeException &) { return true; }
    return false;
  };
  ZuCheck(reject({zdbtest::liveSagaDef()}));
  auto config = cf(true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  auto definition = zdbtest::liveSagaDef();
  ZtArray<ZdbSagaPhase, ZtArrayHeapID<"Zdb.Test.Saga.Phases">> phases{definition.phases};
  definition.phases = phases;
  ZuCheck(reject({}));
  ZuCheck(reject({{}}));
  ZuCheck(reject({definition, zdbtest::liveSagaDef()}));
  auto tables = [db](bool present) {
    bool saga = false, step = false;
    db->allDBTables([&saga, &step](Ztc::DBTable *table) {
      auto id = table->telKey().p<1>();
      saga |= id == "saga";
      step |= id == "saga_step";
    });
    return saga == present && step == present;
  };
  ZuCheck(tables(false));
  auto refs = context->refCount();
  db->sagas({definition});
  ZuCheck(context->refCount() == refs);
  ZuCheck(tables(true));
  ZuCheck(mx.start());
  ZuCheck(reject({zdbtest::liveSagaDef()}));
  ZuCheck(context->refCount() == refs);
  // Mutate the same registered object before a live execution.
  context->failStep = 0;
  ZuCheck(db->start());
  // This implementation also declares "liveSaga", with a different phase array.
  bool mismatch = true;
  ZmSemaphore rejected;
  ZuCheck(db->saga(0, 900, zdbtest::shortSaga(900),
    [&mismatch, &rejected](bool ok) { mismatch = ok; rejected.post(); },
    [](bool) { }));
  rejected.wait();
  ZuCheck(!mismatch);

  bool accepted = false, outcome = true, ordered = false;
  ZmSemaphore submitted, done;
  ZuCheck(db->saga(0, 901, zdbtest::liveSaga(901),
    [&accepted, &submitted](bool ok) { accepted = ok; submitted.post(); },
    [&accepted, &outcome, &ordered, &done](bool ok) {
      ordered = accepted;
      outcome = ok;
      done.post();
    }));
  submitted.wait();
  done.wait();
  ZuCheck(accepted && ordered && !outcome);
  ZuCheck(context->runs == 1);
  ZuCheck(db->stop());
  ZuCheck(definition.type == "liveSaga");
  orders = {};
  ZuCheck(mx.stop());
  db->final();
  ZuCheck(context->refCount() == refs);
  db = {};
  store = {};
}

static void tableIDs()
{
  ZuTestScopeRT(tableIDs);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<Zdb> db = new Zdb{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  for (auto id : {"saga", "saga_step", "saga_type"}) {
    bool rejected = false;
    try {
      db->initTable<zdbtest::Order>(id);
    } catch (ZeException &) {
      rejected = true;
    }
    ZuCheckRT(rejected);
  }
  for (auto id : {"saga_app", "saga_step_log", "saga_type_v2", "my_saga"}) {
    bool accepted = false;
    try {
      auto table = db->initTable<zdbtest::Order>(id);
      accepted = table && table->id() == id;
    } catch (ZeException &) { }
    ZuCheckRT(accepted);
  }
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  ZuCheckRT(db->stop());
  ZuCheckRT(mx.stop());
  db->final();
  db = {};
  store = {};
}

static void tableBufPolicies()
{
  ZuTestScopeRT(tableBufPolicies);
  using namespace Zdb_;
  auto config = cf(true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<Zdb> db = new Zdb{};
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto small = db->initTable<zdbtest::SmallPolicy>("small");
  auto other = db->initTable<zdbtest::SmallPolicy>("other");
  auto large = db->initTable<zdbtest::LargePolicy>("large");
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  ZmRef<IOBuf> first, second, third;
  ZmBlock<>{}([small, other, large, &first, &second, &third](auto done) {
    small->run(0, [small, other, large, &first, &second, &third, done = ZuMv(done)]() mutable {
      first = small->allocBuf(0);
      second = other->bufAllocFn(0)();
      third = large->allocBuf(0);
      done();
    });
  });
  ZuCheckRT(first && second && third);
  ZuCheckRT(first->size >= 256 && third->size >= 1024);
  ZuCheckRT(first->allocator() != second->allocator());
  ZuCheckRT(first->allocator()->mx == &mx && second->allocator()->mx == &mx);
  ZuCheckRT(bool(dynamic_cast<zdbtest::PolicyStorage<zdbtest::SmallPolicy> *>(first.ptr())));
  ZuCheckRT(bool(dynamic_cast<zdbtest::PolicyStorage<zdbtest::LargePolicy> *>(third.ptr())));
  *first << "policy growth";
  ZuCheckRT(first->ensure(first->size + 1));
  ZuCheckRT(!first->builtin() && first->cspan() == "policy growth" && !first->rep);
  auto check = [store]<typename T>(ZdbTable<T> *table, Zi::IOBufAllocator_ *allocator) {
    bool committed = ZmBlock<bool>{}([table](auto done) {
      table->run(0, [table, done = ZuMv(done)]() mutable {
        ZdbRowRef<T> row = new ZdbRow<T>{table, 0};
        table->insert(ZuMv(row), [done = ZuMv(done)](ZdbRow<T> *row) mutable {
          if (!row) { done(false); return; }
          new (row->ptr()) T{7, "retained policy row"};
          done(row->commit());
        });
      });
    });
    ZuCheckRT(committed);
    store->sync();
    auto result = ZmBlock<RowResult>{}([table](auto done) {
      table->recover(0, 0, ZuMv(done));
    });
    ZuCheckRT(result.template is<RowData>());
    if (result.template is<RowData>()) {
      auto buf = ZuMv(result).template p<RowData>().buf;
      ZuCheckRT(bool(buf));
      ZuCheckRT(!buf->rep);
      ZuCheckRT(buf->allocator() && buf->allocator() != allocator);
      auto record = record_(msg_(buf->hdr()));
      auto bytes = record.template get<Msg::ZfField(Record, data)>();
      ZuCheckRT(Zfb::verify<T>(bytes));
      ZuCheckRT(!(uintptr_t(bytes.data()) & (Zfb::BufferAlign<T>::N - 1)));
      auto value = Zfb::load<T>(bytes);
      ZuCheckRT(value.id == 7 && value.value == "retained policy row");
      ZuCheckRT(bool(dynamic_cast<zdbtest::PolicyStorage<T> *>(buf.ptr())));
      auto old = buf->hdr()->length;
      ZuCheckRT(buf->ensure(buf->size + 1024));
      ZuCheckRT(!buf->builtin() && buf->hdr()->length == old);
    }
  };
  check.template operator()<zdbtest::SmallPolicy>(small.ptr(), first->allocator());
  check.template operator()<zdbtest::SmallPolicy>(other.ptr(), second->allocator());
  check.template operator()<zdbtest::LargePolicy>(large.ptr(), third->allocator());
  first = {}; second = {}; third = {};
  auto retained = small->bufAllocFn(0);
  ZuCheckRT(db->stop());
  ZmRef<IOBuf> late;
  ZmBlock<>{}([small, retained, &late](auto done) {
    small->run(0, [retained, &late, done = ZuMv(done)]() mutable {
      late = retained();
      *late << "late policy";
      done();
    });
  });
  ZuCheckRT(late && !late->rep && late->cspan() == "late policy");
  ZuCheckRT(mx.stop());
  ZuCheckRT(late->cspan() == "late policy");
  late = {};
  retained = {};
  small = {}; other = {}; large = {};
  db->final();
  db = {}; store = {};

}

static void collisions()
{
  ZuTestScope(collisions);
  using namespace Zdb_;
  using zdbtest::Order;

  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  auto allocator = registerAppBufAllocator<Order>(&mx);
  ZuCheck(mx.start());
  ZmRef<ZdbMem::Store> store = new ZdbMem::Store{};
  auto storeFields = ZfCf::handler<zdbtest::ConfigFields>(
    configFields.zdb.p<const ZfCf::AnyNode *>()).ctor();
  auto init = store->init(storeFields.store.p<const ZfCf::AnyNode *>(), &mx, 1, {});
  ZuCheck(init.is<InitData>());
  ZuCheck(ZmBlock<StartResult>{}([store = store.ptr()](auto wake) {
    store->start(ZuMv(wake));
  }).is<void>());
  StoreTbl *table = nullptr;
  ZmSemaphore opened;
  SchemaBuf schema = SchemaBuf(Zfb::SchemaOut::Schema<Order>::Size);
  Zfb::saveSchema<Order>(schema);
  store->open(false, "collisions", ZfVFields<Order>(), ZfVKeyFields<Order>(),
    Schema::from<Order>(schema), appBufAllocFn(allocator),
    [&table, &opened](OpenResult result) {
      if (result.is<OpenData>()) table = result.p<OpenData>().storeTbl;
      opened.post();
    });
  opened.wait();
  ZuCheck(table);

  auto insert = [table, allocator](UN un, uint64_t seqNo) {
    Order row{"IBM", 1, "FIX0", "collision", seqNo,
      zdbtest::Side::Buy, {100}, {1}};
    Builder fbb{allocator->allocBuf()};
    auto nested = fbb.startNested();
    auto data = fbb.endNested(nested, Zfb::save(fbb, row));
    fbb.finish(saveMsg(fbb,
      saveRecord(fbb, "collisions", un, SN{un}, 0, 0, data),
      Msg::Tag::Replication));
    bool ok = false;
    ZmSemaphore done;
    table->write(saveHdr(fbb), [&ok, &done](ZmRef<IOBuf>, CommitResult result) {
      ok = result.is<void>();
      done.post();
    });
    done.wait();
    return ok;
  };
  ZuCheck(insert(0, 7));
  ZuCheck(insert(1, 99));

  bool unchanged = false;
  unsigned rows = 0;
  ZmSemaphore selected;
  Builder fbb{allocator->allocBuf()};
  using GroupKey = SplitKey<Order, 0>::GroupKey;
  fbb.finish(Zfb::save(fbb, GroupKey{}));
  table->select(true, false, false, 0, fbb.buf(), 10,
    [&unchanged, &rows, &selected](TupleResult result) {
      if (result.is<TupleData>()) {
	++rows;
	auto &data = result.p<TupleData>();
	ZuBSpan bytes{data.buf->data(), data.buf->length};
	unchanged = Zfb::verify<Order>(bytes) && Zfb::load<Order>(bytes).seqNo == 7;
	return;
      }
      selected.post();
    });
  selected.wait();
  ZuCheck(rows == 1);
  ZuCheck(unchanged);
  ZmSemaphore closed;
  table->close([&closed]() { closed.post(); });
  closed.wait();
  bool position = false;
  SchemaBuf replacement = SchemaBuf(Zfb::SchemaOut::Schema<Order>::Size);
  Zfb::saveSchema<Order>(replacement);
  schema = ZuMv(replacement); // release the first open's metadata owner
  store->open(false, "collisions", ZfVFields<Order>(), ZfVKeyFields<Order>(),
    Schema::from<Order>(schema), appBufAllocFn(allocator),
    [&position, &table, &opened](OpenResult result) {
      if (result.is<OpenData>()) {
	auto &data = result.p<OpenData>();
	table = data.storeTbl;
	position = data.count == 1 && data.un[0] == 1 && data.sn == 1;
      }
      opened.post();
    });
  opened.wait();
  ZuCheck(position);
  table->close([&closed]() { closed.post(); });
  closed.wait();
  ZuCheck(ZmBlock<StopResult>{}([store = store.ptr()](auto wake) {
    store->stop(ZuMv(wake));
  }).is<void>());
  store->final();
  store = {};
  ZuCheck(mx.stop());
}

struct HeapCount {
  uint64_t	allocs = 0;
  uint64_t	frees = 0;
};

static HeapCount heapCount(ZuCSpan id)
{
  HeapCount count;
  Ztc::HeapMgr::all([id, &count](Ztc::Heap *heap) {
    if (heap->telKey().p<0>() != id) return;
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    count.allocs += data.cacheAllocs + data.heapAllocs;
    count.frees += data.cacheFrees + data.heapFrees;
  });
  return count;
}

template <typename F, typename T>
static void valueOwnership(
  const typename F::O &row, ZuCSpan id, unsigned expected)
{
  using O = F::O;
  auto buf = ZtScratch(Zfb::Buffer, 0);
  Zfb::ArrayStorage<Zfb::BufferAlign<O>::N> storage{buf};
  Zfb::Builder builder{storage};
  auto bytes = builder.finish(
    Zfb::save<ZuFacet::FB, ZfFieldFilter::All>(builder, row));
  ZuCheckRT(!builder.failed());
  Zdb_::SchemaBuf schemaBuf = Zdb_::SchemaBuf(Zfb::SchemaOut::Schema<O>::Size);
  Zfb::saveSchema<O>(schemaBuf);
  auto schema = Zdb_::Schema::from<O>(schemaBuf);
  ZfVField native{F{}};
  constexpr unsigned i = ZuTypeIndex<F, ZuActiveFields<O>>{};
  auto field = ZdbMem::xField(schema.field(F::id()), &native, i, schema.view);
  ZuCheckRT(field.type == ZdbMem::Value::Index<T>{});
  auto before = heapCount(id);
  {
    ZdbMem::Value value;
    ZdbMem::loadValue(value, field, Zfb::TableView{Zfb::root(bytes)});
    auto loaded = heapCount(id);
    ZuCheckRT(value.is<T>());
    ZuCheckRT(loaded.allocs - before.allocs == expected);
    // The destination remains alive; no owning temporary was freed.
    ZuCheckRT(loaded.frees == before.frees);
  }
  auto after = heapCount(id);
  ZuCheckRT(after.frees - before.frees == expected);
}

static void repairOwnership()
{
  ZuTestScopeRT(repairOwnership);
  zdbtest::Order order{};
  order.flags = ZtBitmap{"0,63,64,130"};
  valueOwnership<zdbtest::ZfField(Order, flags), ZtBitmap>(order, "ZtBitmap", 1);
  order.flags = ZtBitmap{};
  valueOwnership<zdbtest::ZfField(Order, flags), ZtBitmap>(order, "ZtBitmap", 0);
  order.prices = {INT_MIN, 0, INT_MAX};
  valueOwnership<zdbtest::ZfField(Order, prices), ZdbMem::Int32Vec>(order, "ZdbMem.Vec", 1);
  zdbtest::RepairRow row{};
  row.stamp = "required";
  row.reals = {-0.0f, -2.5f, __builtin_inff(), __builtin_nanf("")};
  row.names = {"short", "a long string needing final owning element storage"};
  valueOwnership<zdbtest::ZfField(RepairRow, reals), ZdbMem::FloatVec>(row, "ZdbMem.Vec", 1);
  valueOwnership<zdbtest::ZfField(RepairRow, names), ZdbMem::StringVec>(row, "ZdbMem.Vec", 1);
  valueOwnership<zdbtest::ZfField(RepairRow, names), ZdbMem::StringVec>(row, "ZdbMem.String", 1);
  row.reals = {};
  row.names = {};
  valueOwnership<zdbtest::ZfField(RepairRow, reals), ZdbMem::FloatVec>(row, "ZdbMem.Vec", 0);
  valueOwnership<zdbtest::ZfField(RepairRow, names), ZdbMem::StringVec>(row, "ZdbMem.Vec", 0);

}

static void repairBindings()
{
  ZuTestScopeRT(repairBindings);
  using namespace Zdb_;
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  auto allocator = tableBufAllocFn<zdbtest::RepairRow>(&mx);
  auto replacement = tableBufAllocFn<zdbtest::RepairRow>(&mx);
  ZuCheckRT(mx.start());
  ZmRef<ZdbMem::Store> store = new ZdbMem::Store{};
  auto storeFields = ZfCf::handler<zdbtest::ConfigFields>(
    configFields.zdb.p<const ZfCf::AnyNode *>()).ctor();
  ZuCheckRT(store->init(storeFields.store.p<const ZfCf::AnyNode *>(), &mx, 1, {}).is<InitData>());
  ZuCheckRT(ZmBlock<StartResult>{}([store = store.ptr()](auto wake) {
    store->start(ZuMv(wake));
  }).is<void>());
  ZuTestCallRT((zdbtest::repairBindings<false>), store.ptr(), allocator, replacement);
  ZuCheckRT(ZmBlock<StopResult>{}([store = store.ptr()](auto wake) {
    store->stop(ZuMv(wake));
  }).is<void>());
  store->final();
  store = {};
  ZuCheckRT(mx.stop());
}

static void up(Zdb *, ZdbHost *)
{
  active_->post();
}

static void down(Zdb *, bool)
{
  down_->post();
}

static void repairSaga(bool fail, bool restart = false)
{
  ZuTestScopeRT(repairSaga);
  auto config = cf(true);
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZmRef<ZdbMem::Store> store = new ZdbMem::Store{};
  if (restart) store->preserve();
  ZuTestCallRT(zdbtest::repairSaga, configFields.zdb.p<const ZfCf::AnyNode *>(),
    configFields.mx.p<const ZfCf::AnyNode *>(), ZuMv(store), fail, ZdbShard{0}, false, restart);
}

static void live(unsigned race, bool separate = false, bool secondary = false)
{
  ZuTestScope(live);

  auto config = cf(separate);
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};

  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  ZmSemaphore active;
  active_ = &active;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmSemaphore completed;
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  context->done = &completed;
  context->secondary = secondary;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  active.wait();

  // The mock write hook runs on the committing shard, before Table::commit
  // returns. Queue an interloper at each intent to catch a yield before effect.
  using namespace zdbtest::Trace;
  enum { Steps = 3 };
  ZtArray<unsigned, ZtArrayHeapID<"Zdb.Test.Trace">> phases;
  phases.length(Steps, false);
  for (unsigned i = 0; i < Steps; ++i) phases[i] = 0;
  unsigned intents = 0, effects = 0;
  bool ordered = true;
  auto journal = ZmBlock<ZmRef<Zdb_::AnyTable>>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      wake(db->table("saga_step"));
    });
  });
  context->trace = [
    &phases, &ordered, orders = orders.ptr(), journal = journal.ptr()
  ](unsigned event, unsigned step) {
    if (event == Next) {
      return;
    }
    ordered &= step < Steps;
    if (step >= Steps) return;
    auto &phase = phases[step];
    ordered &= phase == event;
    phase = event + 1;
    ordered &= journal->nextUN(0) == step + 1;
    ordered &= orders->nextUN(0) == step + (event >= Commit);
  };
  store->writeFn([
    db = db.ptr(), context = context.ptr(), &intents, &effects
  ](ZuCSpan id) {
    if (id == "saga_step" && intents < Steps) {
      unsigned step = intents++;
      context->trace(Intent, step);
      db->shardRun(0, [context, step]() { context->trace(Probe, step); });
    } else if (id == "o")
      context->trace(Commit, effects++);
  });

  bool replaced = false;
  ZmSemaphore interloper;
  if (race) {
    store->writeFn({});
    context->trace = [
      db = db.ptr(), orders = orders.ptr(), race, secondary,
      &replaced, &interloper
    ](
	unsigned event, unsigned step) {
      if (event != Next || step != race) return;
      // The direct application shard post must precede this DB-turn
      // interloper; the old DB-control bounce let the interloper win.
      db->run([orders, secondary, &replaced, &interloper]() {
	orders->run(0, [orders, secondary, &replaced, &interloper]() {
	  if (secondary)
	    orders->findUpd<0, ZuSeq<1, 2>>(0, ZuFwdTuple("IBM", uint64_t(42)),
	      [](ZdbRow<zdbtest::Order> *row) {
		if (!row) return;
		row->data().link = "MOVED";
		row->data().clOrdID = "gone";
		row->commit();
	      });
	  orders->findDel<0>(0, ZuFwdTuple("IBM", uint64_t(42)),
	    [](ZdbRow<zdbtest::Order> *row) {
	      if (row) row->commit();
	    });
	  ZdbRowRef<zdbtest::Order> row =
	    new ZdbRow<zdbtest::Order>{orders, 0};
	  orders->insert(ZuMv(row), [
	    secondary, &replaced, &interloper
	  ](ZdbRow<zdbtest::Order> *row) {
	    new (row->ptr()) zdbtest::Order{
	      "IBM", 42, secondary ? "FIX0" : "FIX1",
	      secondary ? "saga" : "replacement", 0,
	      zdbtest::Side::Buy, {100}, {2}};
	    replaced = bool(row->commit());
	    interloper.post();
	  });
	});
      });
    };
  }

  bool submittedOK = false;
  ZmSemaphore submitted;
  ZmRef<ZdbAnySaga> saga =
    zdbtest::liveSaga(42);
  ZuCheck(db->saga(0, 1, ZuMv(saga),
    [&submittedOK, &submitted](bool ok) {
      submittedOK = ok;
      submitted.post();
    }, [context = context.ptr()](bool ok) {
      if (!ok) ++context->errors;
      context->done->post();
    }));
  submitted.wait();
  completed.wait();
  if (race) interloper.wait();
  ZuCheck(submittedOK);
  ZuCheck(!context->errors);
  ZuCheck(context->runs == 3);
  ZuCheck(context->inserts == 1);
  ZuCheck(context->updates == 1);
  ZuCheck(context->deletes == 1);
  ZuCheck(race ? replaced : ordered && intents == Steps && effects == Steps);

  bool absent = false;
  ZmSemaphore found;
  orders->run(0, [orders = orders.ptr(), &absent, &found]() {
    orders->find<0>(0, ZuFwdTuple("IBM", uint64_t(42)),
      [&absent, &found](ZdbRowRef<zdbtest::Order> row) {
	absent = !row;
	found.post();
      });
  });
  found.wait();
  ZuCheck(race || absent);

  ZuCheck(db->stop());
  journal = {};
  orders = {};
  ZuCheck(mx.stop());
  db->final();
  db = {};
  store = {};
}

// 0: after insert; 1: update intent only; 2: after delete; 3: absent delete;
// 4: main row only; 5: insert intent only; 6: delete intent only;
// 7: after update, before delete intent.
static void recovery(
    unsigned cut, bool separate = false, bool read = false,
    uint32_t skipStep = UINT32_MAX, bool expired = false)
{
  ZuTestScope(recovery);

  bool beforeInsert = cut == 4 || cut == 5;
  bool afterDelete = cut == 2 || cut == 3;
  int intentStep = cut == 1 ? 1 : cut == 5 ? 0 : cut == 6 ? 2 : -1;
  auto config = cf(separate);
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};

  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  ZmSemaphore active;
  ZmSemaphore inactive;
  ZmSemaphore paused;
  active_ = &active;
  down_ = &inactive;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up,
    .downFn = down
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> first = db;
  first->orders = orders;
  first->paused = &paused;
  first->read = read;
  first->skipStep = skipStep;
  first->pauseStep = beforeInsert ? 0U : cut < 2 ? 1U : cut == 2 ? 3U : 2U;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  active.wait();

  bool submittedOK = false;
  ZmSemaphore submitted;
  ZmRef<ZdbAnySaga> saga =
    zdbtest::liveSaga(43);
  ZuTime deadline = expired ? ZuTime{0} : ZuTime{};
  ZuCheck(db->saga(0, 2, ZuMv(saga),
    [&submittedOK, &submitted](bool ok) {
      submittedOK = ok;
      submitted.post();
    }, [](bool) { }, deadline));
  submitted.wait();
  paused.wait();
  // Model a crash after an intent reaches the store, before its effect.
  bool journaled = intentStep < 0;
  if (intentStep >= 0)
    ZmBlock<>{}([db = db.ptr(), orders = orders.ptr(), intentStep, &journaled](auto wake) {
      db->run([db, orders, intentStep, &journaled, wake = ZuMv(wake)]() mutable {
	using Step = Zdb_::SagaStep;
	auto table = static_cast<ZdbTable<Step> *>(
	  db->table("saga_step").ptr());
	table->run(0, [table, orders, intentStep, &journaled, wake = ZuMv(wake)]() mutable {
	  ZdbRowRef<Step> row = new ZdbRow<Step>{table, ZdbShard{0}};
	  table->insert(ZuMv(row), [orders, intentStep, &journaled](ZdbRow<Step> *o) {
	    if (!o) return;
	    new (o->ptr()) Step{
	      .type = "liveSaga", .id = 2, .step = unsigned(intentStep), .shard = 0,
	      .un = orders->nextUN(0)
	    };
	    journaled = bool(o->commit());
	  });
	  wake();
	});
      });
    });
  bool noopUN = true;
  if (cut == 3) {
    // A different actor deletes the row before the saga reaches findDel.
    ZmBlock<>{}([orders = orders.ptr()](auto wake) {
      orders->run(0, [orders, wake = ZuMv(wake)]() mutable {
	orders->findDel<0>(0, ZuFwdTuple("IBM", uint64_t(43)),
	  [wake = ZuMv(wake)](ZdbRow<zdbtest::Order> *o) mutable {
	    if (o) o->commit();
	    wake();
	});
      });
    });
    db->run([first = first.ptr()]() {
      first->pauseStep = 3;
      first->pausedOnce = false;
      first->resume()(true);
    });
    paused.wait();
    ZmBlock<>{}([orders = orders.ptr(), &noopUN](auto wake) {
      orders->run(0, [orders, &noopUN, wake = ZuMv(wake)]() mutable {
	noopUN = orders->nextUN(0) == 3;
	wake();
      });
    });
  }
  if (afterDelete)
    ZmBlock<>{}([orders = orders.ptr()](auto wake) {
      orders->run(0, [orders, wake = ZuMv(wake)]() mutable {
	ZdbRowRef<zdbtest::Order> replacement =
	  new ZdbRow<zdbtest::Order>{orders, ZdbShard{0}};
	orders->insert(ZuMv(replacement), [](ZdbRow<zdbtest::Order> *o) {
	  if (!o) return;
	  new (o->ptr()) zdbtest::Order{
	    "IBM", 43, "FIX0", "replacement", 99,
	    zdbtest::Side::Buy, {100}, {1}};
	  o->commit();
	});
	wake();
      });
    });
  store->sync();
  ZuCheck(journaled);
  ZuCheck(noopUN);
  ZuCheck(submittedOK);
  ZuCheck(first->runs ==
    (beforeInsert ? 1U : cut < 2 ? 2U : cut == 2 ? 3U : cut == 3 ? 4U : 3U));
  ZuCheck(first->inserts == unsigned(!beforeInsert));
  ZuCheck(!read || first->reads == first->inserts + first->updates + first->deletes);
  db->run([db = db.ptr(), first = first.ptr()]() {
    db->fail();
    first->release();
  });
  inactive.wait();
  ZuCheck(db->stop());
  orders = {};
  ZuCheck(mx.stop());
  db->final();

  active_ = &active;
  db = new zdbtest::LiveDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, ZdbHandler{
    .upFn = up
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> second = db;
  second->orders = orders;
  second->read = read;
  second->skipStep = skipStep;
  // A fresh DB has no cached target row. Observe lookup yielding before the
  // first new intent, then prove its intent/effect pair does not yield.
  unsigned phase = 0;
  bool ordered = true;
  bool trace = !expired && (cut == 0 || cut == 7);
  if (trace) {
    store->findFn([db = db.ptr(), &phase, &ordered](ZuCSpan id) {
      if (id != "o" || phase) return;
      phase = 1;
      db->shardRun(0, [&phase, &ordered]() {
	ordered &= phase == 1;
	phase = 2;
      });
    });
    store->writeFn([db = db.ptr(), &phase, &ordered](ZuCSpan id) {
      if (phase >= 7) return;
      if (id == "saga_step" && phase < 3) {
	ordered &= phase == 2;
	phase = 3;
	db->shardRun(0, [&phase, &ordered]() {
	  ordered &= phase == 6;
	  phase = 7;
	});
      } else if (id == "o") {
	ordered &= phase == 4;
	phase = 5;
      }
    });
    second->trace = [cut, &phase, &ordered](unsigned event, unsigned step) {
      if (step != (cut == 0 ? 1U : 2U)) return;
      switch (event) {
	case zdbtest::Trace::Enter:
	  ordered &= phase == 3;
	  phase = 4;
	  return;
	case zdbtest::Trace::Return:
	  ordered &= phase == 5;
	  phase = 6;
	  return;
      }
    };
  }
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(retryMx.start());
  bool started = db->start();
  if (started) {
    active.wait();
  }
  ZuCheck(started);
  unsigned expiredRuns = cut == 0 || cut == 1 ? 1U :
    cut == 7 || cut == 6 ? 2U : 0U;
  ZuCheck(second->runs == (expired ? expiredRuns : 3U));
  ZuCheck(!read || second->reads == second->runs);
  ZuCheck(!second->errors);
  ZuCheck(second->inserts == unsigned(!expired && beforeInsert));
  ZuCheck(second->updates == (expired ? unsigned(expiredRuns == 2) :
    unsigned(cut < 2 || beforeInsert)));
  ZuCheck(second->deletes == unsigned(!expired && !afterDelete));
  ZuCheck(!trace || (ordered && phase == 7));
  store->findFn({});
  store->writeFn({});

  bool retained = false;
  if (started)
    ZmBlock<>{}([orders = orders.ptr(), &retained, afterDelete](auto wake) {
      orders->run(0, [orders, &retained, afterDelete,
	  wake = ZuMv(wake)]() mutable {
	orders->find<0>(0, ZuFwdTuple("IBM", uint64_t(43)),
	  [&retained, afterDelete,
	    wake = ZuMv(wake)](ZdbRowRef<zdbtest::Order> o) mutable {
	    retained = o && (!afterDelete || o->data().seqNo == 99);
	    wake();
	  });
      });
    });
  ZuCheck(!afterDelete ? !retained : retained);
  ZuCheck(!expired || !second->runs ||
    (*second->deadline && second->deadline <= Zm::now()));

  bool stopped = !started || db->stop();
  ZuCheck(stopped);
  orders = {};
  ZuCheck(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static void repeatedRecovery(uint64_t count)
{
  ZuTestScopeRT(repeatedRecovery);
  auto config = cf(true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  using DB = zdbtest::LiveDB;
  ZmRef<DB> db = new DB{};
  ZmSemaphore active, paused;
  active_ = &active;
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {.upFn = up}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  context->paused = &paused;
  auto source = zdbtest::repeatLiveSaga();
  auto definition = zdbtest::repeatLiveSagaDef();
  Zdb_::SagaPayload original;
  ZuCheckRT(source->save(original) == Zfb::Error::OK);
  db->sagas({definition});
  // Pause after two repeated effects, or before terminal when the count is zero.
  context->pauseStep = count ? 3 : 1;
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  active.wait();
  unsigned completed = 0;
  bool accepted = ZmBlock<bool>{}([db, count, &completed](auto wake) {
    db->saga(0, 903, zdbtest::repeatLiveSaga(903, count),
      [wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
      [&completed](bool) { ++completed; });
  });
  ZuCheckRT(accepted);
  paused.wait();
  ZuCheckRT(context->inserts == 1 && context->updates == (count ? 2 : 0));
  db->run([db, context]() {
    db->fail();
    context->release();
  });
  ZuCheckRT(db->stop());
  orders = {};
  context->orders = nullptr;
  ZuCheckRT(mx.stop());
  db->final();
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, {.upFn = up}, store);
  orders = db->initTable<zdbtest::Order>("o");
  context->orders = orders;
  context->pausedOnce = false;
  context->pauseStep = count ? 3 : 1;
  db->sagas({definition});
  ZmSemaphore started;
  bool startOK = false;
  ZuCheckRT(retryMx.start());
  db->start([&started, &startOK](bool ok) { startOK = ok; started.post(); });
  paused.wait();
  // Application mutations after registration are observed by recovered objects.
  db->run([context]() {
    context->pauseStep = UINT32_MAX;
    context->resume()(true);
  });
  started.wait();
  ZuCheckRT(startOK);
  active.wait();
  ZuCheckRT(context->updates == count && context->deletes == 1);
  ZuCheckRT(!completed && !context->errors);
  Zdb_::SagaPayload after;
  ZuCheckRT(source->save(after) == Zfb::Error::OK && original == after);
  ZuCheckRT(!source->db());
  bool clean = ZmBlock<bool>{}([db, orders](auto wake) {
    db->run([db, orders, wake = ZuMv(wake)]() mutable {
      wake(!orders->count() && !db->table("saga")->count() &&
	!db->table("saga_step")->count());
    });
  });
  ZuCheckRT(clean);
  ZuCheckRT(db->stop());
  orders = {};
  context->orders = nullptr;
  ZuCheckRT(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static bool intent(
    ZdbTable<Zdb_::SagaStep> *table, ZdbSagaID id, uint32_t step, Zdb_::UN un)
{
  using Step = Zdb_::SagaStep;
  bool ok = false;
  ZdbRowRef<Step> row = new ZdbRow<Step>{table, 0};
  table->insert(row, [id, step, un, &ok](ZdbRow<Step> *row) {
    if (!row) return;
    new (row->ptr()) Step{
      .type = "liveSaga", .id = id, .step = step, .shard = 0, .un = un};
    ok = bool(row->commit());
  });
  return ok;
}

static void recoveryQueue(bool read = false)
{
  ZuTestScopeRT(recoveryQueue);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmSemaphore paused;
  ZmRef<zdbtest::LiveDB> first = db;
  first->orders = orders;
  first->paused = &paused;
  first->pauseStep = 0;
  first->pauseAll = true;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  for (unsigned i = 0; i < 2; ++i) {
    ZmRef<ZdbAnySaga> saga =
      zdbtest::liveSaga(43 + i);
    ZuCheckRT(db->saga(0, i + 1, ZuMv(saga),
      [](bool) { }, [](bool) { }));
    paused.wait();
  }
  bool seeded = ZmBlock<bool>{}([db = db.ptr(), orders = orders.ptr()](auto wake) {
    db->run([db, orders, wake = ZuMv(wake)]() mutable {
      auto table = static_cast<ZdbTable<Zdb_::SagaStep> *>(db->table("saga_step").ptr());
      orders->run(0, [table, orders, wake = ZuMv(wake)]() mutable {
	bool ok = true;
	// Seed one retained order per recovery intent.
	for (unsigned i = 0; i < 2; ++i) {
	  ZdbRowRef<zdbtest::Order> row =
	    new ZdbRow<zdbtest::Order>{orders, 0}; // @z{suppress: allocation_in_loop}
	  orders->insert(row, [i, &ok](ZdbRow<zdbtest::Order> *row) {
	    if (!row) { ok = false; return; }
	    new (row->ptr()) zdbtest::Order{
	      "IBM", 43 + i, i ? "FIXB" : "FIXA", "queue", 0,
	      zdbtest::Side::Buy, {100}, {1}};
	    ok &= bool(row->commit());
	  });
	  ok &= intent(table, i + 1, 0, i);
	  // A sorts first but needs B's UN 2 update before its own UN 3 update.
	  ok &= intent(table, i + 1, 1, i ? 2 : 3);
	}
	wake(ok);
      });
    });
  });
  ZuCheckRT(seeded);
  db->run([db = db.ptr(), first = first.ptr()]() {
    db->fail();
    first->release();
  });
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, {}, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> second = db;
  second->orders = orders;
  second->read = read;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(retryMx.start());
  bool started = db->start();
  ZuCheckRT(started);
  // A's update and B's fresh delete each defer once; the latter cannot take
  // A's reserved UN. All other body entries execute/skip exactly once.
  ZuCheckRT(second->runs == 8);
  ZuCheckRT(!read || second->reads == second->runs);
  ZuCheckRT(!second->errors);
  ZuCheckRT(second->inserts == 0);
  ZuCheckRT(second->updates == 2 && second->deletes == 2);
  ZuCheckRT(second->completed == 0);
  bool clean = ZmBlock<bool>{}([db = db.ptr(), orders = orders.ptr()](auto wake) {
    db->run([db, orders, wake = ZuMv(wake)]() mutable {
      wake(orders->nextUN(0) == 6 && orders->count() == 0 &&
	db->table("saga")->count() == 0 && db->table("saga_step")->count() == 0);
    });
  });
  ZuCheckRT(clean);
  ZuCheckRT(!started || db->stop());
  orders = {};
  ZuCheckRT(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

// 0: no-progress NotReady; 1: missing update row; 2: bad step; 3: bad no-op.
static void recoveryError(unsigned mode)
{
  ZuTestScopeRT(recoveryError);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmSemaphore paused;
  ZmRef<zdbtest::LiveDB> first = db;
  first->orders = orders;
  first->paused = &paused;
  first->pauseStep = 0;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  ZmRef<ZdbAnySaga> saga =
    zdbtest::liveSaga(43);
  ZuCheckRT(db->saga(0, 2, ZuMv(saga),
    [](bool) { }, [](bool) { }));
  paused.wait();
  bool seeded = ZmBlock<bool>{}([db = db.ptr(), orders = orders.ptr(), mode](auto wake) {
    db->run([db, orders, mode, wake = ZuMv(wake)]() mutable {
      if (mode >= 6) {
	using Data = Zdb_::SagaData;
	auto table = static_cast<ZdbTable<Data> *>(db->table("saga").ptr());
	table->run(0, [
	  table, mode, invalidShard = ZdbShard(db->nShards()), wake = ZuMv(wake)
	]() mutable {
	  table->findDel<0>(0, ZuFwdTuple("liveSaga", ZdbSagaID{2}),
	    [table, mode, invalidShard, wake = ZuMv(wake)](ZdbRow<Data> *dbRow) mutable {
	      if (!dbRow) { wake(false); return; }
	      Data data = dbRow->data();
	      if (!dbRow->commit()) { wake(false); return; }
	      switch (mode) {
		case 6: data.type = "unknownSaga"; break;
		case 7: data.shard = invalidShard; break;
		case 8: data.data.length(0); break;
		case 9: data.rollback = 4; break;
	      }
	      ZdbRowRef<Data> replacement = new ZdbRow<Data>{table, 0};
	      table->insert(ZuMv(replacement),
		[data = ZuMv(data), wake = ZuMv(wake)](ZdbRow<Data> *row) mutable {
		  if (!row) { wake(false); return; }
		  new (row->ptr()) Data{ZuMv(data)};
		  wake(bool(row->commit()));
		});
	    });
	});
	return;
      }
      using Step = Zdb_::SagaStep;
      auto table = static_cast<ZdbTable<Step> *>(db->table("saga_step").ptr());
      table->run(0, [table, orders, mode, wake = ZuMv(wake)]() mutable {
	bool ok = true;
	if (mode == 1) {
	  // Insert and delete advance the target stream to UN 2, but leave no
	  // row for an update at exactly that UN. Step zero replays as skipped.
	  ZdbRowRef<zdbtest::Order> row = new ZdbRow<zdbtest::Order>{orders, 0};
	  orders->insert(row, [&ok](ZdbRow<zdbtest::Order> *row) {
	    if (!row) { ok = false; return; }
	    new (row->ptr()) zdbtest::Order{
	      "IBM", 43, "FIX0", "missing", 0, zdbtest::Side::Buy, {100}, {1}};
	    ok &= bool(row->commit());
	  });
	  orders->del(row, [&ok](ZdbRow<zdbtest::Order> *row) {
	    ok &= row && row->commit();
	  });
	  ok &= intent(table, 2, 0, 0);
	  ok &= intent(table, 2, 1, 2);
	} else if (mode == 4) {
	  // Distinct logical steps cannot reserve the same target stream position.
	  ok &= intent(table, 2, 0, 0);
	  ok &= intent(table, 2, 1, 0);
	} else if (mode == 5) {
	  // A null UN is reserved for an absent-delete marker, never an update.
	  ok &= intent(table, 2, 1, Zdb_::nullUN());
	} else {
	  ok &= intent(table, 2, mode == 2 ? 99 : 0, mode == 3 ? Zdb_::nullUN() : 1);
	}
	wake(ok);
      });
    });
  });
  ZuCheckRT(seeded);
  db->run([db = db.ptr(), first = first.ptr()]() {
    db->fail();
    first->release();
  });
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();

  activations = 0;
  db = new zdbtest::LiveDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, ZdbHandler{
    .upFn = [](Zdb *, ZdbHost *) { ++activations; }
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> second = db;
  second->orders = orders;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(retryMx.start());
  bool started = db->start();
  ZuCheckRT(!started);
  ZuCheckRT(activations == 0);
  ZuCheckRT(second->runs == (mode < 2 ? 2U : 0U));
  ZuCheckRT(second->inserts == 0 && second->updates == 0 && second->deletes == 0);
  ZuCheckRT(second->completed == 0 && second->errors == 0);
  ZuCheckRT(!started || db->stop());
  orders = {};
  ZuCheckRT(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static bool catalogWrite(const Zdb_::OpenData &data, unsigned mode, Zi::IOBufAllocator *allocator)
{
  using namespace Zdb_;
  // Persist real catalog corruption, rather than only testing its decoder.
  bool partial = mode == 1;
  SagaTypePhase row{
    "liveSaga", partial ? "o" : "order", partial ? 2U : 1U,
    SagaOp::T(partial ? SagaOp::Delete : SagaOp::Update)};
  // Catalog columns are immutable: replace a row with delete/insert.
  for (unsigned i = 0, n = partial ? 1 : 2; i < n; ++i) {
    Builder fbb{allocator->allocBuf()};
    auto nested = fbb.startNested();
    auto payload = fbb.endNested(nested, Zfb::save(fbb, row));
    fbb.finish(saveMsg(fbb,
      saveRecord(fbb, "saga_type", data.un[0] + i + 1,
	data.sn + i + 1, i ? 0 : -1, 0, payload), Msg::Tag::Replication));
    if (!ZmBlock<bool>{}([
      table = data.storeTbl, buf = ZmRef<IOBuf>{saveHdr(fbb)}
    ](auto wake) mutable {
      table->write(ZuMv(buf), [wake = ZuMv(wake)](
	  ZmRef<IOBuf>, CommitResult result) mutable {
	wake(result.is<void>());
      });
    })) return false;
  }
  return true;
}

template <typename SagaDB, auto Factory>
static bool catalogStart(
    const ZfCf::AnyNode *config, ZiMultiplex *mx, zdbtest::Store *store,
    uint64_t expectedCount, unsigned corrupt = 0)
{
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  using namespace Zdb_;
  ZmRef<SagaDB> db = new SagaDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, mx, {}, store);
  auto orders = db->template initTable<zdbtest::Order>("o");
  auto otherOrders = db->template initTable<zdbtest::Order>("order");
  auto payments = db->template initTable<zdbtest::Order>("payment");
  if constexpr (ZuIsSame<SagaDB, zdbtest::SagaDB>{})
    db->sagas({zdbtest::sagaADef(), zdbtest::sagaBDef()});
  else
    db->sagas({Factory()});
  auto allocator = registerAppBufAllocator<SagaTypePhase>(mx);
  if (!mx->start()) return false;
  bool started = db->start();
  bool reconciled = false;
  if (started) {
    // Successful reconciliation must release the direct store handle.
    SchemaBuf schema = SchemaBuf(Zfb::SchemaOut::Schema<SagaTypePhase>::Size);
    Zfb::saveSchema<SagaTypePhase>(schema);
    OpenResult result = ZmBlock<OpenResult>{}([store, &schema, allocator](auto wake) {
      store->open(true, "saga_type",
	ZfVFields<SagaTypePhase>(), ZfVKeyFields<SagaTypePhase>(),
	Schema::from<SagaTypePhase>(schema),
	appBufAllocFn(allocator),
	[wake = ZuMv(wake)](OpenResult result) mutable { wake(ZuMv(result)); });
    });
    if (result.is<OpenData>()) {
      const auto &data = result.p<OpenData>();
      reconciled = data.count == expectedCount;
      if (corrupt) reconciled &= catalogWrite(data, corrupt, allocator);
      ZmBlock<>{}([table = data.storeTbl](auto wake) {
	table->close([wake = ZuMv(wake)]() mutable { wake(); });
      });
    }
  }
  bool stopped = !started || db->stop();
  orders = {}; otherOrders = {}; payments = {};
  stopped = mx->stop() && stopped;
  db->final();
  // Zero denotes an expected fatal startup, not an empty valid saga bundle.
  return started == bool(expectedCount) && stopped && (!started || reconciled);
}

static void catalogStartup()
{
  ZuTestScope(catalogStartup);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  auto params = ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>());
  ZiMultiplex runs[] = {
    ZiMultiplex{params}, ZiMultiplex{params}, ZiMultiplex{params},
    ZiMultiplex{params}, ZiMultiplex{params}, ZiMultiplex{params},
    ZiMultiplex{params}};
  unsigned next = 0;
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZuCheck((catalogStart<zdbtest::LiveDB, zdbtest::liveSagaDef>(
    config, &runs[next++], store, 3)));
  ZuCheck((catalogStart<zdbtest::LiveDB,
    zdbtest::shortSagaDef>(config, &runs[next++], store, 0)));
  ZuCheck((catalogStart<zdbtest::LiveDB,
    zdbtest::changedSagaDef>(config, &runs[next++], store, 0)));
  // All handles must have closed; neither failed build may alter the catalog.
  ZuCheck((catalogStart<zdbtest::LiveDB, zdbtest::liveSagaDef>(
    config, &runs[next++], store, 3)));
  // Whole new types are appended; types absent from this build are historical.
  ZuCheck((catalogStart<zdbtest::SagaDB, zdbtest::sagaADef>(
    config, &runs[next++], store, 7)));
  ZuCheck((catalogStart<zdbtest::LiveDB, zdbtest::liveSagaDef>(
    config, &runs[next++], store, 7)));
  ZuCheck((catalogStart<zdbtest::SagaDB, zdbtest::sagaADef>(
    config, &runs[next++], store, 7)));
  store = {};
}

static void catalogCorrupt(unsigned mode)
{
  ZuTestScope(catalogCorrupt);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  auto params = ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>());
  ZiMultiplex runs[] = {
    ZiMultiplex{params}, ZiMultiplex{params}, ZiMultiplex{params}};
  unsigned next = 0;
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZuCheck((catalogStart<zdbtest::LiveDB, zdbtest::liveSagaDef>(
    config, &runs[next++], store, 3, mode)));
  ZuCheck((catalogStart<zdbtest::LiveDB, zdbtest::liveSagaDef>(
    config, &runs[next++], store, 0)));
  // Failure releases its handles and must not silently repair the definition.
  ZuCheck((catalogStart<zdbtest::LiveDB, zdbtest::liveSagaDef>(
    config, &runs[next++], store, 0)));
  store = {};
}

static void findFail()
{
  ZuTestScope(findFail);
  using DB = zdbtest::LiveDB;
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<DB> db = new DB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmSemaphore paused;
  ZmRef<zdbtest::LiveDB> first = db;
  first->orders = orders;
  first->paused = &paused;
  first->pauseStep = 1;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  ZmRef<ZdbAnySaga> saga = zdbtest::liveSaga(61);
  ZuCheck(db->saga(0, 61, ZuMv(saga),
    [](bool) { }, [](bool) { }));
  paused.wait();
  db->run([db = db.ptr(), first = first.ptr()]() {
    db->fail();
    first->release();
  });
  ZuCheck(db->stop());
  orders = {};
  ZuCheck(mx.stop());
  db->final();

  activations = 0;
  db = new zdbtest::LiveDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, {
    .upFn = [](Zdb *, ZdbHost *) { ++activations; }
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> next = db;
  next->orders = orders;
  db->sagas({zdbtest::liveSagaDef()});
  store->findResultFn([](ZuCSpan id, Zdb_::RowResult &result) {
    if (id == "o")
      result = ZeEXCEPT(Fatal, "ZdbTest", "injected saga lookup failure");
  });
  ZuCheck(retryMx.start());
  ZuCheck(!db->start()); // failed lookup must retire before failed-start finishes
  ZuCheck(activations == 0);
  ZuCheck(next->runs == 2);
  ZuCheck(next->updates == 0 && next->deletes == 0 && next->completed == 0);

  store->findResultFn({});
  ZuCheck(db->start());
  ZuCheck(activations == 1);
  ZuCheck(next->runs == 5);
  ZuCheck(next->inserts == 0 && next->updates == 1 && next->deletes == 1);
  ZuCheck(next->completed == 0);
  ZuCheck(db->stop());
  orders = {};
  ZuCheck(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static void startupError(ZuCSpan table)
{
  ZuTestScopeRT(startupError);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  activations = 0;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {
    .upFn = [](Zdb *, ZdbHost *) { ++activations; }
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  db->sagas({zdbtest::liveSagaDef()});
  store->failWrites(!table);
  store->selectResultFn([table](ZuCSpan id, Zdb_::TupleResult &result) {
    if (id == table && result.is<void>())
      result = ZeEXCEPT(Fatal, "ZdbTest", "injected saga scan failure");
  });
  ZuCheckRT(mx.start());
  bool started = db->start();
  ZuCheckRT(!started);
  ZuCheckRT(activations == 0);
  ZuCheckRT(!started || db->stop());
  store->selectResultFn({});
  store->failWrites(false);
  ZuCheckRT(db->start());
  ZuCheckRT(activations == 1);
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();
  db = {};
  store = {};
}

static void scanFail(bool steps, bool stopPending)
{
  ZuTestScopeRT(scanFail);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  activations = 0;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = [](Zdb *, ZdbHost *) { ++activations; }
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  db->sagas({zdbtest::liveSagaDef()});
  ZmSemaphore selected;
  store->selectFn([store = store.ptr(), steps, &selected](ZuCSpan id) {
    if (id != (steps ? "saga_step" : "saga")) return;
    store->deferCallbacks(true);
    selected.post();
  });
  ZmSemaphore started;
  ZmSemaphore stopped;
  bool startOK = true;
  bool stopOK = false;
  bool finished = false;
  ZuCheckRT(mx.start());
  db->start([&startOK, &finished, &started](bool ok) {
    startOK = ok;
    finished = true;
    started.post();
  });
  selected.wait();
  ZmBlock<>{}([db = db.ptr(), stopPending, &stopOK, &stopped](auto wake) {
    db->run([db, stopPending, &stopOK, &stopped, wake = ZuMv(wake)]() mutable {
      db->fail();
      db->fail(); // duplicate failure must not replace failed-start completion
      if (stopPending) db->stop([&stopOK, &stopped](bool ok) {
	stopOK = ok;
	stopped.post();
      });
      wake();
    });
  });
  store->sync(); // the selected page's EOR is now in the deferred queue
  bool waiting = ZmBlock<bool>{}([db = db.ptr(), &finished](auto wake) {
    db->run([&finished, wake = ZuMv(wake)]() mutable { wake(!finished); });
  });
  ZuCheckRT(waiting);
  store->deferCallbacks(false);
  store->performCallbacks();
  started.wait();
  if (stopPending) stopped.wait();
  ZuCheckRT(!startOK);
  ZuCheckRT(!stopPending || stopOK);
  ZuCheckRT(activations == 0);

  store->selectFn({});
  bool restarted = db->start();
  ZuCheckRT(restarted);
  ZuCheckRT(activations == 1);
  ZuCheckRT(!restarted || db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();
  db = {};
  store = {};
}

namespace zdbtest {

class LatchedFailureTest {
public:
  static bool failed(Zdb *db) { return db->m_failed; }

  static void reactivate(Zdb *db) { db->reactivate(db->self()); }

  static void finishElection(Zdb *db) { db->holdElection(); }

  static void disableListener(Zdb *db) { db->m_cf.hostCf("self")->standalone = true; }

  static bool blocksReplication(Zdb *db, Zdb_::AnyTable *table, ZdbHost *peer) {
    auto sn = peer->dbState().sn;
    db->repRecordRcvd(peer, record(table, 20, 0));
    return sn == peer->dbState().sn;
  }

  static void lateSuccess(Zdb_::AnyTable *table, ZmRef<Zdb_::IOBuf> buf) {
    table->committed(ZuMv(buf), Zdb_::CommitResult{});
  }

  static ZmRef<Zdb_::IOBuf> record(Zdb_::AnyTable *table, unsigned id, Zdb_::VN vn) {
    using namespace Zdb_;
    Order order{"IBM", id + 100, "FIX", "latched", id, Side::Buy, {100}, {1}};
    Builder builder{table->allocBuf(0), table->rowAlign()};
    auto nested = builder.startNested();
    auto row = vn == 0 ? table->rowSave(builder, &order) :
      vn > 0 ? table->rowSaveUpd(builder, &order) : table->rowSaveDel(builder, &order);
    auto data = builder.endNested(nested, row);
    builder.finish(saveMsg(builder,
      saveRecord(builder, table->id(), id, id, vn, 0, data), Msg::Tag::Replication));
    return saveHdr(builder, table);
  }

  static void write(Zdb_::AnyTable *table, unsigned id, Zdb_::VN vn = 0) {
    table->store(0, record(table, id, vn));
  }

  static bool stored(Zdb_::AnyTable *table, Zdb_::UN un) {
    using namespace Zdb_;
    return ZmBlock<RowResult>{}([table, un](auto wake) {
      table->run(0, [table, un, wake = ZuMv(wake)]() mutable {
	table->m_storeTbl->recover(0, un, ZuMv(wake));
      });
    }).is<RowData>();
  }
};

template <typename Base = Zdb>
class FailureApp : public Base {
public:
  ZdbHandler handler() {
    return {
      .upFn = [](Zdb *db, ZdbHost *) { ++static_cast<FailureApp *>(db)->ups; },
      .downFn = [](Zdb *db, bool error) {
	auto app = static_cast<FailureApp *>(db);
	++app->downs;
	app->downFailed = error && db->invoked() && LatchedFailureTest::failed(db);
	app->pendingWork = false;
	app->retained = {};
      }
    };
  }

  ZdbRowRef<Order>	retained;
  unsigned		ups = 0;
  unsigned		downs = 0;
  bool			downFailed = false;
  bool			pendingWork = true;
};

} // zdbtest

static void writeLatch(Zdb_::VN vn)
{
  ZuTestScopeRT(writeLatch);
  using namespace Zdb_;
  using zdbtest::LatchedFailureTest;
  using zdbtest::Order;
  auto config = cf(true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<zdbtest::FailureApp<>> db = new zdbtest::FailureApp<>{};
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, db->handler(), store);
  auto &retained = db->retained;
  auto first = db->initTable<Order>("o");
  auto second = db->initTable<Order>("other");
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  bool committed = ZmBlock<bool>{}([table = first.ptr(), &retained](auto wake) {
    table->run(0, [table, &retained, wake = ZuMv(wake)]() mutable {
      retained = new ZdbRow<Order>{table, 0};
      table->insert(retained, [wake = ZuMv(wake)](ZdbRow<Order> *row) mutable {
	if (!row) { wake(false); return; }
	new (row->ptr()) Order{"IBM", 1, "FIX", "1", 1, zdbtest::Side::Buy, {100}, {1}};
	wake(bool(row->commit()));
      });
    });
  });
  store->sync();
  ZuCheckRT(committed && LatchedFailureTest::stored(first, 0));

  unsigned calls[6]{}, errors[6]{};
  bool returnedBuffers = true;
  store->commitObserve([&calls, &errors, &returnedBuffers](
    ZuCSpan, IOBuf *original, IOBuf *buf, bool ok) {
    auto un = record_(msg_(buf->hdr())).get<Msg::ZfField(Record, un)>();
    returnedBuffers &= un < 6 && buf == original;
    if (un >= 6) return;
    ++calls[un];
    errors[un] += !ok;
  });
  auto write = [](AnyTable *table, unsigned id, VN version = 0) {
    ZmBlock<>{}([table, id, version](auto wake) {
      table->run(0, [table, id, version, wake = ZuMv(wake)]() mutable {
	LatchedFailureTest::write(table, id, version);
	wake();
      });
    });
  };

  ZmSemaphore blocked, resume;
  db->run([&blocked, &resume]() {
    blocked.post();
    resume.wait();
  });
  blocked.wait();
  store->deferWork(true);
  store->failWrites(!vn);
  write(first, 1, vn);
  store->failWrites(false);
  write(first, 2);
  write(first, 3);
  store->deferWork(false);
  store->performWork(); // includes the store owner barrier
  write(second, 4); // different table first submitted after detection
  write(first, 0); // a duplicate must also be rejected
  store->sync();
  const bool backlogRejected = returnedBuffers &&
    calls[0] == 1 && errors[0] == 1 &&
    calls[1] == 1 && errors[1] == 1 && calls[2] == 1 && errors[2] == 1 &&
    calls[3] == 1 && errors[3] == 1 && calls[4] == 1 && errors[4] == 1;
  const bool durable = LatchedFailureTest::stored(first, 0) &&
    !LatchedFailureTest::stored(first, 1) && !LatchedFailureTest::stored(first, 2) &&
    !LatchedFailureTest::stored(first, 3) && !LatchedFailureTest::stored(second, 4);
  resume.post();
  ZuCheckRT(backlogRejected && durable);

  ZmBlock<>{}([db = db.ptr()](auto wake) { db->run(ZuMv(wake)); });
  auto late = ZmBlock<ZmRef<IOBuf>>{}([table = first.ptr()](auto wake) {
    table->run(0, [table, wake = ZuMv(wake)]() mutable {
      wake(LatchedFailureTest::record(table, 0, 0));
    });
  });
  store->run([table = first.ptr(), late = ZuMv(late)]() mutable {
    LatchedFailureTest::lateSuccess(table, ZuMv(late));
  });
  store->sync();
  bool remainedFailed = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      db->fail();
      LatchedFailureTest::reactivate(db);
      wake(LatchedFailureTest::failed(db) && !db->active());
    });
  });
  ZuCheckRT(remainedFailed && db->ups == 1 && db->downs == 1);
  ZuCheckRT(db->downFailed && !db->pendingWork && !retained);
  store->commitObserve({});

  ZmSemaphore stopping, stopped, started;
  bool stopOK = false, startOK = false;
  store->stopFn([store = store.ptr(), &stopping]() {
    store->deferCallbacks(true);
    stopping.post();
  });
  db->stop([&stopOK, &stopped](bool ok) { stopOK = ok; stopped.post(); });
  stopping.wait();
  store->sync();
  db->start([&startOK, &started](bool ok) { startOK = ok; started.post(); });
  const bool restartQueued = db->Engine::state() == ZmEngineState::StartPending;
  store->stopFn({});
  store->deferCallbacks(false);
  store->performCallbacks();
  stopped.wait();
  started.wait();
  ZuCheckRT(restartQueued && stopOK && startOK && db->ups == 2 && db->downs == 1);
  ZuCheckRT(LatchedFailureTest::stored(first, 0));
  write(first, 5);
  store->sync();
  ZuCheckRT(LatchedFailureTest::stored(first, 5));

  ZuCheckRT(db->stop());
  ZuCheckRT(db->start());
  ZuCheckRT(LatchedFailureTest::stored(first, 0) && LatchedFailureTest::stored(first, 5));
  ZuCheckRT(db->stop());
  first = {}; second = {};
  ZuCheckRT(mx.stop());
  db->final();
}

static void openLatch()
{
  ZuTestScopeRT(openLatch);
  using zdbtest::LatchedFailureTest;
  auto config = cf();
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  using App = zdbtest::FailureApp<zdbtest::LiveDB>;
  ZmRef<App> db = new App{};
  unsigned reads = 0, writes = 0, starts = 0, opens = 0;
  bool startOK = true;
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, db->handler(), store);
  auto table = db->initTable<zdbtest::Order>("o");
  db->sagas({zdbtest::liveSagaDef()});
  ZmSemaphore opening, started;
  store->selectFn([&reads](ZuCSpan) { ++reads; });
  store->writeFn([&writes](ZuCSpan) { ++writes; });
  store->openFn([store = store.ptr(), &opening, &opens](ZuCSpan) {
    if (++opens != 3) return; // application table, saga and saga_step
    store->deferCallbacks(true);
    opening.post();
  });
  ZuCheckRT(mx.start());
  db->start([&startOK, &starts, &started](bool ok) {
    startOK = ok; ++starts; started.post();
  });
  opening.wait();
  store->fail(ZeEXCEPT(Fatal, "ZdbTest", "injected store failure during open"));
  store->sync();
  const bool latched = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      wake(LatchedFailureTest::failed(db) &&
	db->Engine::state() == ZmEngineState::Starting &&
	db->state() == Zdb_::HostState::Initialized);
    });
  });
  store->deferCallbacks(false);
  store->performCallbacks();
  started.wait();
  ZuCheckRT(latched && !startOK && starts == 1);
  ZuCheckRT(opens == 3 && !db->ups && !reads && !writes);
  store->openFn({});
  ZuCheckRT(db->start());
  ZuCheckRT(db->ups == 1);
  ZuCheckRT(db->stop());
  table = {};
  ZuCheckRT(mx.stop());
  db->final();
}

static void electionLatch(bool pendingStop)
{
  ZuTestScopeRT(electionLatch);
  using zdbtest::LatchedFailureTest;
  auto config = cf(false, true);
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<zdbtest::FailureApp<>> db = new zdbtest::FailureApp<>{};
  unsigned writes = 0, starts = 0, stops = 0;
  bool startOK = false, stopOK = false;
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, db->handler(), store);
  // Keep both registered hosts and drive the election without live peers.
  LatchedFailureTest::disableListener(db);
  auto table = db->initTable<zdbtest::Order>("o");
  ZdbHost *peer = nullptr;
  db->allHosts([self = db->self(), &peer](ZdbHost *host) {
    if (host != self) peer = host;
  });
  ZuCheckRT(peer);
  ZmSemaphore opening, started, stopped;
  store->openFn([store = store.ptr(), &opening](ZuCSpan) {
    store->deferCallbacks(true);
    opening.post();
  });
  store->writeFn([&writes](ZuCSpan) { ++writes; });
  ZuCheckRT(mx.start());
  auto start = [&startOK, &starts, &started](bool ok) {
    startOK = ok; ++starts; started.post();
  };
  db->start(start);
  opening.wait();
  ZmBlock<>{}([db = db.ptr()](auto wake) { db->run(ZuMv(wake)); });
  store->deferCallbacks(false);
  store->performCallbacks();
  auto stop = [&stopOK, &stops, &stopped](bool ok) {
    stopOK = ok; ++stops; stopped.post();
  };
  const bool interrupted = ZmBlock<bool>{}([
    db = db.ptr(), table = table.ptr(), peer, pendingStop, &stop
  ](auto wake) {
    db->run([db, table, peer, pendingStop, &stop, wake = ZuMv(wake)]() mutable {
      const bool electing = db->state() == Zdb_::HostState::Electing;
      if (pendingStop) db->stop(stop);
      db->fail();
      db->fail();
      LatchedFailureTest::finishElection(db);
      wake(electing && LatchedFailureTest::failed(db) &&
	LatchedFailureTest::blocksReplication(db, table, peer));
    });
  });
  started.wait();
  bool heldUntilStop = true;
  if (!pendingStop) {
    heldUntilStop = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
      db->run([db, wake = ZuMv(wake)]() mutable {
	wake(LatchedFailureTest::failed(db) && db->state() == Zdb_::HostState::Inactive);
      });
    });
    db->stop(stop);
  }
  stopped.wait();
  ZuCheckRT(interrupted && heldUntilStop && startOK && starts == 1 &&
    stopOK && stops == 1);
  ZuCheckRT(!db->ups && !writes);

  db->start(start);
  opening.wait();
  ZmBlock<>{}([db = db.ptr()](auto wake) { db->run(ZuMv(wake)); });
  store->deferCallbacks(false);
  store->performCallbacks();
  db->run([db = db.ptr()]() { LatchedFailureTest::finishElection(db); });
  started.wait();
  store->openFn({});
  ZuCheckRT(startOK && starts == 2 && db->ups == 1);
  ZuCheckRT(db->stop());
  table = {};
  ZuCheckRT(mx.stop());
  db->final();
}

static void independentLatch(bool coreOnly)
{
  ZuTestScopeRT(independentLatch);
  using zdbtest::LatchedFailureTest;
  auto config = cf();
  auto fields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", fields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<zdbtest::FailureApp<>> db = new zdbtest::FailureApp<>{};
  db->init(ZdbCf{fields.zdb.p<const ZfCf::AnyNode *>()}, &mx, db->handler(), store);
  auto table = db->initTable<zdbtest::Order>("o");
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  if (!coreOnly) {
    store->fail(ZeEXCEPT(Fatal, "ZdbTest", "injected runtime store failure"));
    store->sync();
  }
  const bool latched = ZmBlock<bool>{}([
    db = db.ptr(), table = table.ptr(), coreOnly
  ](auto wake) {
    db->run([db, table, coreOnly, wake = ZuMv(wake)]() mutable {
      if (coreOnly) db->fail();
      const bool blocked = LatchedFailureTest::blocksReplication(db, table, db->self());
      LatchedFailureTest::reactivate(db);
      LatchedFailureTest::write(table, 1);
      wake(blocked && LatchedFailureTest::failed(db) && !db->active());
    });
  });
  store->sync();
  ZuCheckRT(latched && db->ups == 1 && db->downs == 1 && db->downFailed);
  ZuCheckRT(LatchedFailureTest::stored(table, 1) == coreOnly);
  ZuCheckRT(!LatchedFailureTest::stored(table, 20));
  store->failStop();
  ZuCheckRT(!db->stop());
  ZuCheckRT(!db->start());
  ZuCheckRT(ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable { wake(LatchedFailureTest::failed(db)); });
  }));
  // The mock failed before closing. Retire it explicitly for fixture teardown.
  ZmBlock<Zdb_::StopResult>{}([store = store.ptr()](auto wake) {
    store->stop(ZuMv(wake));
  });
  table = {};
  ZuCheckRT(mx.stop());
  db->final();
}

static void admission()
{
  ZuTestScope(admission);
  using DB = zdbtest::LiveDB;
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  {
    ZiMultiplex probeMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
    ZmRef<DB> unregistered = new DB{};
    unregistered->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &probeMx, {},
      new zdbtest::Store{});
    ZuCheck(probeMx.start());
    bool accepted = ZmBlock<bool>{}([db = unregistered.ptr()](auto wake) {
      if (!db->saga(0, 1, zdbtest::liveSaga(43),
	  [wake](bool ok) mutable { wake(ok); }, [](bool) { })) wake(false);
    });
    ZuCheck(!accepted);
    ZuCheck(probeMx.stop());
    unregistered->final();
  }
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<DB> db = new DB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  auto make = []() {
    ZmRef<ZdbAnySaga> saga = zdbtest::liveSaga(43);
    return saga;
  };
  ZmSemaphore paused;
  ZmSemaphore done;
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  context->done = &done;
  context->paused = &paused;
  context->pauseStep = 0;
  auto submit = [db = db.ptr(), context = context.ptr()](
      ZdbShard shard, ZmRef<ZdbAnySaga> saga, ZuTime deadline = {}) {
    return ZmBlock<bool>{}([
      db, context, shard, saga = ZuMv(saga), deadline
    ](auto wake) mutable {
      db->saga(shard, 1, ZuMv(saga),
	[wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
	[context](bool ok) {
	  if (!ok) {
	    ++context->errors;
	    context->done->post();
	    return;
	  }
	  if (++context->completed == 1) {
	    ZmRef<ZdbAnySaga> saga = zdbtest::liveSaga(43);
	    auto db = static_cast<DB *>(context->orders->db());
	    db->saga(0, 1, ZuMv(saga),
	      [context](bool ok) {
		if (!ok) { ++context->errors; context->done->post(); }
	      },
	      [context](bool ok) {
		if (!ok) ++context->errors;
		++context->completed;
		context->done->post();
	      });
	  }
	}, deadline);
    });
  };
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(!submit(0, make())); // before start
  ZuCheck(db->start());
  ZuCheck(!submit(0, {}));
  ZuCheck(!submit(0, {}));
  ZuCheck(!submit(1, make())); // this DB has one shard
  ZuCheck(submit(0, make()));
  paused.wait();
  ZuCheck(context->errors == 0);
  db->run([context = context.ptr()]() { context->resume()(true); });
  done.wait();
  ZuCheck(context->completed == 2 && context->errors == 0);
  ZuCheck(context->runs == 7); // one paused entry plus two complete executions
  ZuCheck(context->inserts == 2 && context->updates == 2 && context->deletes == 2);
  ZuCheck(db->stop());
  orders = {};
  ZuCheck(mx.stop());
  db->final();
  db = {};
  store = {};
}

static void requiredAdmission()
{
  ZuTestScope(requiredAdmission);
  using SagaDB = zdbtest::PayloadDB;
  auto config = cf(true);
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<SagaDB> db = new SagaDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<SagaDB> context = db;
  db->sagas({zdbtest::requiredSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  ZmRef<ZdbAnySaga> saga = zdbtest::requiredSaga(nullptr);
  Zdb_::SagaPayload saved;
  saved.length(3, false);
  ZuCheck(saga->save(saved) == Zfb::Error::Required);
  ZuCheck(!saved.length());
  unsigned completed = 0;
  bool admitted = ZmBlock<bool>{}([db = db.ptr(), saga, &completed](auto wake) mutable {
    db->saga(0, 1, ZuMv(saga),
      [wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
      [&completed](bool) { ++completed; });
  });
  ZuCheck(!admitted);
  bool clean = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      wake(!db->table("saga")->count() && !db->table("saga_step")->count());
    });
  });
  ZuCheck(clean);
  ZuCheck(db->stop());
  ZuCheck(!context->runs && !completed);
  orders = {};
  ZuCheck(mx.stop());
  db->final();
  db = {};
  store = {};
}

static void payloadAdmission(unsigned size)
{
  ZuTestScopeRT(payloadAdmission);
  using DB = zdbtest::PayloadDB;
  auto config = cf(true);
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<DB> db = new DB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::PayloadDB> context = db;
  db->sagas({zdbtest::payloadSagaDef()});
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  Zdb_::SagaPayload data;
  data.length(size, false);
  for (unsigned i = 0; i < size; ++i) data[i] = uint8_t(i);
  ZmRef<ZdbAnySaga> saga = zdbtest::payloadSaga(ZuMv(data));
  Zdb_::SagaPayload saved;
  ZuCheckRT(saga->save(saved) == Zfb::Error::OK);
  bool admitted = ZmBlock<bool>{}([
    db = db.ptr(), saga, context = context.ptr()
  ](auto wake) mutable {
    db->saga(0, 1, ZuMv(saga),
      [wake = ZuMv(wake)](bool ok) mutable { wake(ok); },
      [context](bool) { context->entered.post(); });
  });
  ZuCheckRT(admitted);
  if (admitted) {
    context->entered.wait();
    store->sync();
    bool stored = ZmBlock<bool>{}([db = db.ptr(), &saved](auto wake) {
      db->run([db, &saved, wake = ZuMv(wake)]() mutable {
	auto table = static_cast<ZdbTable<Zdb_::SagaData> *>(
	  db->table("saga").ptr());
	table->selectRows<0>({}, 1, [
	  &saved, wake = ZuMv(wake), matched = false
	](auto result, unsigned) mutable {
	  using Tuple = ZdbTable<Zdb_::SagaData>::Tuple;
	  if (result.template is<Tuple>()) {
	    const auto &row = result.template p<Tuple>();
	    matched = row.template p<0>() == zdbtest::payloadSaga()->type() &&
	      row.template p<1>() == 1 && row.template p<3>() == saved;
	  } else
	    wake(matched);
	});
      });
    });
    ZuCheckRT(stored);
  }
  // This fixture intentionally leaves the application body suspended.
  context->complete(false);
  ZuCheckRT(db->stop());
  saga = {};
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();
  db = {};
  store = {};
}

static void admissionDeactivated(bool read = false)
{
  ZuTestScope(admissionDeactivated);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, {}, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  context->read = read;
  ZmSemaphore readFailed;
  if (read)
    context->trace = [db = db.ptr(), &readFailed](unsigned event, unsigned) {
      if (event != zdbtest::Trace::Read) return;
      db->run([db]() { db->fail(); });
      readFailed.post();
    };
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());

  ZmSemaphore submitted;
  bool queued = false;
  bool rejected = false;
  db->run([db = db.ptr(), read, &queued, &rejected, &submitted]() {
    ZmRef<ZdbAnySaga> saga =
      zdbtest::liveSaga(61);
    queued = db->saga(0, 61, ZuMv(saga),
      [&rejected, &submitted](bool ok) {
	rejected = !ok;
	submitted.post();
      }, [](bool) { });
    // Admission runs first and posts the shard commit behind this failure.
    // Its completion must reject the old epoch, without deleting the intent.
    if (!read) db->run([db]() { db->fail(); });
  });
  submitted.wait();
  if (read) readFailed.wait();
  ZuCheck(queued);
  ZuCheck(rejected == !read);
  ZuCheck(context->runs == unsigned(read));
  ZuCheck(context->reads == unsigned(read));
  ZuCheck(context->inserts <= 1);
  ZuCheck(db->stop());
  orders = {};
  ZuCheck(mx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, {}, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> next = db;
  next->orders = orders;
  next->read = read;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(retryMx.start());
  ZuCheck(db->start());
  ZuCheck(next->runs == 3);
  ZuCheck(!read || next->reads == next->runs);
  ZuCheck(next->inserts + context->inserts == 1);
  ZuCheck(next->updates == 1);
  ZuCheck(next->deletes == 1);
  ZuCheck(db->stop());
  orders = {};
  ZuCheck(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static void gracefulStop(bool failed)
{
  ZuTestScope(gracefulStop);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  ZmSemaphore active;
  ZmSemaphore paused;
  active_ = &active;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  context->paused = &paused;
  context->pauseStep = 1;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  active.wait();
  ZmRef<ZdbAnySaga> saga =
    zdbtest::liveSaga(51);
  ZuCheck(db->saga(0, 51, ZuMv(saga), [](bool) { },
    [context = context.ptr()](bool ok) {
      if (ok) ++context->completed;
    }));
  paused.wait();

  ZmSemaphore stopped;
  bool stopOK = false;
  db->stop([context = context.ptr(), &stopOK, &stopped, failed](bool ok) {
    stopOK = ok && context->completed == !failed && context->deletes == !failed;
    stopped.post();
  });
  bool draining = false;
  ZmBlock<>{}([db = db.ptr(), &draining](auto wake) {
    db->run([db, &draining, wake = ZuMv(wake)]() mutable {
      draining = db->active() && db->Engine::stopping();
      wake();
    });
  });
  ZuCheck(draining);

  saga = zdbtest::liveSaga(52);
  bool rejected = false;
  ZmBlock<>{}([db = db.ptr(), saga = ZuMv(saga), &rejected](auto wake) mutable {
    db->saga(0, 52, ZuMv(saga),
      [&rejected, wake = ZuMv(wake)](bool ok) mutable {
	rejected = !ok;
	wake();
      }, [](bool) { });
  });
  ZuCheck(rejected);
  db->run([db = db.ptr(), context = context.ptr(), failed]() {
    // Queue failure before resumed shard work so the retained completion is
    // stale when that work drains.
    if (failed) db->run([db]() { db->fail(); });
    context->resume()(true);
  });
  stopped.wait();
  ZuCheck(stopOK);
  ZuCheck(context->runs == (failed ? 3 : 4));
  ZuCheck(context->updates == 1);
  orders = {};
  ZuCheck(mx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, ZdbHandler{
    .upFn = up
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> next = db;
  next->orders = orders;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(retryMx.start());
  bool started = db->start();
  ZuCheck(started);
  if (started) active.wait();
  ZuCheck(next->runs == (failed ? 3 : 0));
  ZuCheck(next->inserts == 0);
  ZuCheck(next->updates == 0);
  ZuCheck(next->deletes == unsigned(failed));
  ZuCheck(!started || db->stop());
  orders = {};
  ZuCheck(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

// Fail after deleting the main row (0), or after each step deletion (1..3).
static void recoveryCleanup(unsigned cut)
{
  ZuTestScope(recoveryCleanup);
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  ZmSemaphore active;
  ZmSemaphore inactive;
  ZmSemaphore paused;
  active_ = &active;
  down_ = &inactive;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up, .downFn = down
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> first = db;
  first->orders = orders;
  first->paused = &paused;
  first->pauseStep = 3;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(mx.start());
  ZuCheck(db->start());
  active.wait();
  ZmRef<ZdbAnySaga> saga =
    zdbtest::liveSaga(43);
  ZuCheck(db->saga(0, 2, ZuMv(saga),
    [](bool) { }, [](bool) { }));
  paused.wait();

  // The hook runs in the committing shard turn. Its posted failure precedes
  // the cleanup continuation, but the current commit still reaches the store.
  unsigned writes = 0;
  store->writeFn([db = db.ptr(), cut, &writes](ZuCSpan id) {
    if (id != "saga" && id != "saga_step") return;
    if (writes++ == cut) db->run([db]() { db->fail(); });
  });
  db->run([first = first.ptr()]() { first->resume()(true); });
  inactive.wait();
  ZuCheck(db->stop());
  store->writeFn({});
  store->sync();
  ZuCheck(writes == cut + 1);
  ZuCheck(first->inserts == 1);
  ZuCheck(first->updates == 1);
  ZuCheck(first->deletes == 1);
  bool residue = ZmBlock<bool>{}([db = db.ptr(), cut](auto wake) {
    db->run([db, cut, wake = ZuMv(wake)]() mutable {
      wake(db->table("saga")->count() == 0 &&
	db->table("saga_step")->count() == 3 - cut);
    });
  });
  ZuCheck(residue);
  orders = {};
  ZuCheck(mx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, ZdbHandler{
    .upFn = up
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmSemaphore completed;
  ZmRef<zdbtest::LiveDB> second = db;
  second->orders = orders;
  second->done = &completed;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheck(retryMx.start());
  bool started = db->start();
  ZuCheck(started);
  if (started) {
    active.wait();
    ZuCheck(second->runs == 0);
    bool cleaned = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
      db->run([db, wake = ZuMv(wake)]() mutable {
	wake(db->table("saga")->count() == 0 &&
	  db->table("saga_step")->count() == 0);
      });
    });
    ZuCheck(cleaned);
    saga = zdbtest::liveSaga(43);
    ZuCheck(db->saga(0, 2, ZuMv(saga), [](bool) { },
      [second = second.ptr()](bool) { second->done->post(); }));
    completed.wait();
    ZuCheck(second->runs == 3);
    ZuCheck(second->inserts == 1);
    ZuCheck(second->updates == 1);
    ZuCheck(second->deletes == 1);
    ZuCheck(db->stop());
  }
  orders = {};
  ZuCheck(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static void recoveryPages(bool orphan)
{
  ZuTestScopeRT(recoveryPages);
  enum { N = Zdb_::SagaScanSize + 1 }; // cross both main and step scan pages
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<zdbtest::LiveDB> db =
    new zdbtest::LiveDB{};
  ZmSemaphore active;
  ZmSemaphore inactive;
  ZmSemaphore paused;
  active_ = &active;
  down_ = &inactive;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up, .downFn = down
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> first = db;
  first->orders = orders;
  first->paused = &paused;
  first->pauseStep = 1;
  first->pauseAll = true;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  active.wait();
  for (unsigned i = 0; i < N; ++i) {
    ZmRef<ZdbAnySaga> saga =
      zdbtest::liveSaga(i);
    ZuCheckRT(db->saga(0, i, ZuMv(saga),
      [](bool) { }, [](bool) { }));
  }
  for (unsigned i = 0; i < N; ++i) paused.wait();
  if (orphan) {
    bool removed = false;
    ZmBlock<>{}([db = db.ptr(), &removed](auto wake) {
      db->run([db, &removed, wake = ZuMv(wake)]() mutable {
	auto table = static_cast<ZdbTable<Zdb_::SagaData> *>(db->table("saga").ptr());
	table->run(0, [table, &removed, wake = ZuMv(wake)]() mutable {
	  ZdbTable<Zdb_::SagaData>::template Key<0> key{
	    "liveSaga", N - 1};
	  table->findDel<0>(0, key,
	    [&removed, wake = ZuMv(wake)](ZdbRow<Zdb_::SagaData> *o) mutable {
	      removed = o && o->commit();
	      wake();
	    });
	});
      });
    });
    ZuCheckRT(removed);
  }
  store->sync();
  ZuCheckRT(first->runs == 2 * N);
  ZuCheckRT(first->inserts == N);
  db->run([db = db.ptr(), first = first.ptr()]() {
    db->fail();
    first->release();
  });
  inactive.wait();
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, ZdbHandler{
    .upFn = up
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> second = db;
  second->orders = orders;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(retryMx.start());
  bool started = db->start();
  ZuCheckRT(started);
  if (started) active.wait();
  unsigned recovered = N - unsigned(orphan);
  ZuCheckRT(second->runs == 3 * recovered);
  ZuCheckRT(second->inserts == 0);
  ZuCheckRT(second->updates == recovered);
  ZuCheckRT(second->deletes == recovered);
  if (started) {
    ZuCheckRT(orders->count() == unsigned(orphan));
    bool cleaned = false;
    ZmBlock<>{}([db = db.ptr(), &cleaned](auto wake) {
      db->run([db, &cleaned, wake = ZuMv(wake)]() mutable {
	cleaned = db->table("saga")->count() == 0 &&
	  db->table("saga_step")->count() == 0;
	wake();
      });
    });
    ZuCheckRT(cleaned);
  }
  ZuCheckRT(!started || db->stop());
  orders = {};
  ZuCheckRT(retryMx.stop());
  db->final();
  db = {};
  store = {};
}

static void rollback(
    unsigned failStep, bool absentReverse = false, bool failReverse = false,
    uint32_t skipStep = UINT32_MAX)
{
  ZuTestScopeRT(rollback);
  using DB = zdbtest::LiveDB;
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  ZmRef<DB> db = new DB{};
  ZmSemaphore active;
  active_ = &active;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  context->failStep = failStep;
  context->skipStep = skipStep;
  context->absentReverse = absentReverse;
  context->failReverse = failReverse;
  int contextRefs = context->refCount();
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(context->refCount() == contextRefs);
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  active.wait();

  bool skipped = skipStep < failStep;
  unsigned fwdWrites = failStep - skipped;
  unsigned stepWrites = 0;
  bool journalOrder = true;
  store->writeFn([context = context.ptr(), failStep, fwdWrites,
      &stepWrites, &journalOrder](ZuCSpan id) {
    if (id != "saga_step") return;
    ++stepWrites;
    if (stepWrites > fwdWrites)
      journalOrder &= context->dirs.length() == failStep + 1 +
	stepWrites - fwdWrites;
  });

  bool admitted = false, outcome = true;
  unsigned called = 0;
  ZmSemaphore submitted, done;
  ZmRef<ZdbAnySaga> saga = zdbtest::liveSaga(81);
  ZuCheckRT(db->saga(0, 81, ZuMv(saga),
    zdbtest::MoveSubmit{&admitted, &submitted},
    zdbtest::MoveComplete{&outcome, &called, &done}));
  submitted.wait();
  ZuCheckRT(admitted);
  done.wait();
  ZuCheckRT(!outcome);
  ZuCheckRT(called == 1);
  ZuCheckRT(context->refCount() == contextRefs);
  ZuCheckRT(context->dirs.length() == (failStep << 1) + 1 - skipped);
  bool ordered = true;
  for (unsigned i = 0; i <= failStep; ++i)
    ordered &= context->dirs[i] == int(i) + 1;
  unsigned j = failStep + 1;
  for (unsigned i = failStep; i-- > 0; )
    if (i != skipStep) ordered &= context->dirs[j++] == -int(i) - 1;
  ZuCheckRT(ordered);
  ZuCheckRT(stepWrites == (failStep - skipped) << 1);
  ZuCheckRT(journalOrder);
  bool clean = ZmBlock<bool>{}([db = db.ptr(), orders = orders.ptr()](auto wake) {
    db->run([db, orders, wake = ZuMv(wake)]() mutable {
      wake(!orders->count() && !db->table("saga")->count() &&
	!db->table("saga_step")->count());
    });
  });
  ZuCheckRT(clean);

  context->failStep = UINT32_MAX;
  saga = zdbtest::liveSaga(82);
  ZuCheckRT(db->saga(0, 82, ZuMv(saga), [](bool) { },
    [&outcome, &done](bool ok) { outcome = ok; done.post(); }));
  done.wait();
  ZuCheckRT(outcome);
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();
  ZuCheckRT(context->refCount() == contextRefs);
  db = {};
  store = {};
}

static void abandonRollback()
{
  ZuTestScopeRT(abandonRollback);
  using DB = zdbtest::LiveDB;
  auto config = cf();
  auto configFields = ZfCf::handler<zdbtest::ConfigFields>(config).ctor();
  ZiMultiplex mx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex retryMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZiMultiplex repairedMx{ZiMxParams_load("mx", configFields.mx.p<const ZfCf::AnyNode *>())};
  ZmRef<zdbtest::Store> store = new zdbtest::Store{};
  store->preserve();
  ZmRef<DB> db = new DB{};
  ZmSemaphore active, reverseFailed;
  active_ = &active;
  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &mx, ZdbHandler{
    .upFn = up
  }, store);
  auto orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> context = db;
  context->orders = orders;
  // Undo the update, then abandon the reverse delete. Only the delete remains.
  context->failStep = 2;
  context->failReverse = true;
  context->reverseFailed = &reverseFailed;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(mx.start());
  ZuCheckRT(db->start());
  active.wait();

  bool admitted = false, outcome = true;
  unsigned called = 0;
  ZmSemaphore submitted, done;
  ZmRef<ZdbAnySaga> saga = zdbtest::liveSaga(81);
  ZuCheckRT(db->saga(0, 81, ZuMv(saga),
    zdbtest::MoveSubmit{&admitted, &submitted},
    zdbtest::MoveComplete{&outcome, &called, &done}));
  submitted.wait();
  reverseFailed.wait();
  ZuCheckRT(admitted);

  context->failStep = UINT32_MAX;
  context->failReverse = false;
  saga = zdbtest::liveSaga(82);
  ZuCheckRT(db->saga(0, 82, ZuMv(saga), [](bool) { },
    [&outcome, &done](bool ok) { outcome = ok; done.post(); }));
  done.wait();
  ZuCheckRT(outcome);
  ZuCheckRT(!called);
  bool retained = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      wake(db->table("saga")->count() == 1 &&
	db->table("saga_step")->count() == 1);
    });
  });
  ZuCheckRT(retained);
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(mx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &retryMx, ZdbHandler{
    .upFn = up
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> retry = db;
  retry->orders = orders;
  retry->failReverse = true;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(retryMx.start());
  ZuCheckRT(db->start());
  active.wait();
  ZuCheckRT(retry->runs == 1 && retry->dirs[0] == -1);
  retained = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      wake(db->table("saga")->count() == 1 &&
	db->table("saga_step")->count() == 1);
    });
  });
  ZuCheckRT(retained);
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(retryMx.stop());
  db->final();

  db = new zdbtest::LiveDB{};

  db->init(ZdbCf{configFields.zdb.p<const ZfCf::AnyNode *>()}, &repairedMx, ZdbHandler{
    .upFn = up
  }, store);
  orders = db->initTable<zdbtest::Order>("o");
  ZmRef<zdbtest::LiveDB> repaired = db;
  repaired->orders = orders;
  db->sagas({zdbtest::liveSagaDef()});
  ZuCheckRT(repairedMx.start());
  ZuCheckRT(db->start());
  active.wait();
  ZuCheckRT(repaired->runs == 1 && repaired->dirs[0] == -1);
  bool clean = ZmBlock<bool>{}([db = db.ptr()](auto wake) {
    db->run([db, wake = ZuMv(wake)]() mutable {
      wake(!db->table("o")->count() && !db->table("saga")->count() &&
	!db->table("saga_step")->count());
    });
  });
  ZuCheckRT(clean);
  ZuCheckRT(!called);
  ZuCheckRT(db->stop());
  orders = {};
  ZuCheckRT(repairedMx.stop());
  db->final();
  db = {};
  store = {};
}

#include "../bench/zdbrepairbench.hh"

int main(int argc, char **argv)
{
  bool bench = argc == 5 && (!strcmp(argv[1], "--repair-bench") ||
      !strcmp(argv[1], "--repair-latency"));
  ZiTest::init("ZdbSagaTest");
  ZiLog::start();
  if (bench) {
    int result = RepairBench::run(ZuBox<unsigned>{argv[2]},
	ZuBox<unsigned>{argv[3]}, ZuBox<unsigned>{argv[4]},
	!strcmp(argv[1], "--repair-bench"));
    ZiLog::stop();
    return result;
  }
  ZuTestMain();
  ZuTestCall(rows);
  ZuTestCall(destruction);
  ZuTestCall(registration);
  ZuTestCall(repeatedRecovery, 0);
  ZuTestCall(repeatedRecovery, 4);
  ZuTestCall(groupKeys);
  ZuTestCall(repeatedLayout);
  ZuTestCall(dispatch);
  ZuTestCall(catalog);
  ZuTestCall(catalogStartup);
  ZuTestCall(catalogCorrupt, 1);
  ZuTestCall(catalogCorrupt, 2);
  ZuTestCall(findFail);
  ZuTestCall(startupError, ZuCSpan{}); // fail the first catalog write
  ZuTestCall(startupError, "saga_type");
  ZuTestCall(startupError, "saga");
  ZuTestCall(startupError, "saga_step");
  ZuTestCall(scanFail, false, false);
  ZuTestCall(scanFail, true, false);
  ZuTestCall(scanFail, false, true);
  ZuTestCall(scanFail, true, true);
  ZuTestCall(writeLatch, 0);
  ZuTestCall(writeLatch, 1);
  ZuTestCall(writeLatch, -1);
  ZuTestCall(openLatch);
  ZuTestCall(electionLatch, false);
  ZuTestCall(electionLatch, true);
  ZuTestCall(independentLatch, false);
  ZuTestCall(independentLatch, true);
  ZuTestCall(admission);
  ZuTestCall(requiredAdmission);
  ZuTestCall(payloadAdmission, 0);
  ZuTestCall(payloadAdmission, ZdbSaga_BuiltinSize);
  ZuTestCall(payloadAdmission, 2 * ZdbSaga_BuiltinSize);
  ZuTestCall(rollback, 0);
  ZuTestCall(rollback, 1);
  ZuTestCall(rollback, 2);
  ZuTestCall(rollback, 2, false, false, 1);
  ZuTestCall(rollback, 1, true);
  ZuTestCall(abandonRollback);
  ZuTestCall(admissionDeactivated);
  ZuTestCall(admissionDeactivated, true);
  ZuTestCall(ordinaryUpdate, UpdateCase::Abort);
  ZuTestCall(ordinaryUpdate, UpdateCase::Return);
  ZuTestCall(ordinaryUpdate, UpdateCase::Throw);
  ZuTestCall(ordinaryUpdate, UpdateCase::Reject);
  ZuTestCall(indexes);
  ZuTestCall(tableIDs);
  ZuTestCall(tableBufPolicies);
  ZuTestCall(collisions);
  ZuTestCall(repairBindings);
  ZuTestCall(repairOwnership);
  ZuTestCall(repairSaga, false);
  ZuTestCall(repairSaga, true);
  ZuTestCall(repairSaga, false, true);
  ZuTestCall(repairSaga, true, true);
  ZuTestCall(live, 0);
  ZuTestCall(live, 0, true);
  ZuTestCall(live, 1);
  ZuTestCall(live, 2);
  ZuTestCall(live, 1, true);
  ZuTestCall(live, 2, true);
  ZuTestCall(live, 1, false, true);
  ZuTestCall(live, 2, false, true);
  ZuTestCall(live, 1, true, true);
  ZuTestCall(live, 2, true, true);
  ZuTestCall(gracefulStop, false);
  ZuTestCall(gracefulStop, true);
  ZuTestCall(recovery, 0);
  ZuTestCall(recovery, 1);
  ZuTestCall(recovery, 2);
  ZuTestCall(recovery, 3);
  ZuTestCall(recovery, 4);
  ZuTestCall(recovery, 5);
  ZuTestCall(recovery, 6);
  ZuTestCall(recovery, 7);
  ZuTestCall(recovery, 0, true);
  ZuTestCall(recovery, 7, true);
  ZuTestCall(recovery, 7, false, false, 1);
  ZuTestCall(recovery, 0, true, true);
  ZuTestCall(recovery, 2, true, true);
  ZuTestCall(recovery, 0, false, false, UINT32_MAX, true);
  ZuTestCall(recovery, 1, false, false, UINT32_MAX, true);
  ZuTestCall(recovery, 2, false, false, UINT32_MAX, true);
  ZuTestCall(recovery, 4, false, false, UINT32_MAX, true);
  ZuTestCall(recovery, 5, false, false, UINT32_MAX, true);
  ZuTestCall(recovery, 6, false, false, UINT32_MAX, true);
  ZuTestCall(recovery, 7, false, false, UINT32_MAX, true);
  ZuTestCall(recoveryCleanup, 0);
  ZuTestCall(recoveryCleanup, 1);
  ZuTestCall(recoveryCleanup, 2);
  ZuTestCall(recoveryCleanup, 3);
  ZuTestCall(recoveryQueue);
  ZuTestCall(recoveryQueue, true);
  ZuTestCall(recoveryError, 0);
  ZuTestCall(recoveryError, 1);
  ZuTestCall(recoveryError, 2);
  ZuTestCall(recoveryError, 3);
  ZuTestCall(recoveryError, 4);
  ZuTestCall(recoveryError, 5);
  ZuTestCall(recoveryError, 6);
  ZuTestCall(recoveryError, 7);
  ZuTestCall(recoveryError, 8);
  ZuTestCall(recoveryError, 9);
  ZuTestCall(recoveryPages, false);
  ZuTestCall(recoveryPages, true);
  ZiLog::stop();
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z Database sagas

#ifndef ZdbSaga_HH
#define ZdbSaga_HH

#ifndef ZdbLib_HH
#include <zof/ZdbLib.hh>
#endif

#include <string.h>

#include <zof/ZuDerive.hh>
#include <zof/ZuInt.hh>
#include <zof/ZuPP.hh>
#include <zof/ZuSeq.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuString.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmFn.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmLHash.hh>
#include <zof/ZmList.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtBuiltin.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtString.hh>

#include <zof/ZePlatform.hh>

#include <zof/Zfb.hh>
#include <zof/ZfbReflect.hh>

#include <zof/ZdbBuf.hh>
#include <zof/ZdbTypes.hh>

#ifndef ZdbSaga_BuiltinSize
// Initial inline payload allocation, not a payload limit. 256 bytes covers
// ordinary saga state while ZtBuiltin retains its tagged heap fallback.
#define ZdbSaga_BuiltinSize 256
#endif

namespace Zdb_ {

class DB;
class AnyTable;
class Host;

struct SagaDriver;
class SagaDB;
struct SagaRec;
struct SagaUNHash;

template <typename Impl_> class Table_;
template <typename T_, typename Impl_ = void> class Table;

template <typename T, typename Impl> struct RowBase;
template <typename T> RowBase<T, void> *ZdbRowType(T *);
template <typename T>
using Row = ZuDecay<decltype(*ZdbRowType(ZuDeclVal<T *>()))>;

using SagaID = uint128_t;

ZuDerive(SagaType,
  (ZtString<ZtStringHeapID<"Zdb.Saga.Type">>));

ZuDerive(SagaPayload,
  (ZtBuiltin<
    ZtArray<uint8_t, ZtArrayHeapID<"Zdb.Saga.Data">>,
    ZdbSaga_BuiltinSize>));

ZuDerive(SagaKey, (ZuTuple<ZuCSpan, SagaID>));
ZuDerive(SagaCursor, (ZuTuple<SagaType, SagaID>));
ZuDerive(SagaShards,
  (ZtArray<Shard, ZtArrayHeapID<"Zdb.Saga.Shards">>));

struct SagaData {
friend ZuStringT<"Zdb.Saga"> ZdbHeapID(SagaData *);
friend ZuStringT<"Zdb.Saga.Buf"> ZdbBufHeapID(SagaData *);
friend Zfb::AsTable<"Zdb_.fbs.SagaData"> ZfbFmt(SagaData *);

  SagaType	type;
  SagaID	id;
  Shard		shard;
  SagaPayload	data;
  ZuTime	deadline;
  uint32_t	rollback = 0; // failed expanded step + 1, zero for forward execution
};

ZfStruct(ZdbAPI, (SagaData, FB),
  (type,	(Ctor<0>, Keys<0>),		String),
  (id,		(Ctor<1>, Keys<0>),		UInt128),
  (shard,	(Ctor<2>),			UInt8),
  (data,	(Ctor<3>),			Bytes),
  (deadline,	(Ctor<4>),			Time),
  (rollback,	(Ctor<5>, Mutable, Deflt<0>),	UInt32));

struct SagaStep {
friend ZuStringT<"Zdb.Saga.Step"> ZdbHeapID(SagaStep *);
friend ZuStringT<"Zdb.Saga.Step.Buf"> ZdbBufHeapID(SagaStep *);
friend Zfb::AsTable<"Zdb_.fbs.SagaStep"> ZfbFmt(SagaStep *);

  SagaType	type;
  SagaID	id;
  uint32_t	step;
  Shard		shard;
  UN		un;
};

ZfStruct(ZdbAPI, (SagaStep, FB),
  (type,	(Ctor<0>, Keys<0>),	String),
  (id,		(Ctor<1>, Keys<0>),	UInt128),
  (step,	(Ctor<2>, Keys<0>),	UInt32),
  (shard,	(Ctor<3>),		UInt8),
  (un,		(Ctor<4>),		UInt64));

ZtEnumNS(ZdbAPI, SagaOp, int8_t,
  Invalid,
  Insert,
  Update,
  Delete);
namespace SagaOp { Zfb::AsEnum<"Zdb_.fbs.SagaOp"> ZfbFmt(Map *); }

struct SagaTypePhase {
  SagaType	type;
  IDString	table;
  uint32_t	phase;
  SagaOp::T	op;
  bool		repeat = false;
};

ZfStruct(ZdbAPI, (SagaTypePhase, FB),
  (type,	(Ctor<0>, Keys<0>),		String),
  (phase,	(Ctor<2>, Keys<0>),		UInt32),
  (table,	(Ctor<1>),			String),
  (op,		(Ctor<3>, Enum<SagaOp::Map>),	Int8),
  (repeat,	(Ctor<4>),			Bool));

Zfb::AsTable<"Zdb_.fbs.SagaTypePhase"> ZfbFmt(SagaTypePhase *);

ZuDerive(SagaRecoveryFn,
  (ZmFn<void(), ZmFnHeapID<"Zdb.Saga.RecoveryFn">>));
ZuDerive(SagaCompleteFn,
  (ZmFn<void(bool), ZmFnHeapID<"Zdb.Saga.CompleteFn">>));

template <typename Fn, typename = void>
struct SagaCallbackValid : public ZuFalse { };
template <typename Fn>
struct SagaCallbackValid<Fn, decltype(
  ZuDeclVal<ZuDecay<Fn> &>()(bool{}), void())> :
  public ZuIsConstructible<Fn, ZuDecay<Fn>> { };

struct SagaDef;
struct SagaPhase;
class AnySaga;

// A cursor belongs to one payload. [m_begin, m_end) covers its current phase.
class SagaPosition {
friend AnySaga;

public:
  SagaPosition() = default;
  auto saga() const { return m_saga; }
  auto phase() const { return m_step < m_size ? m_phase : nullptr; }
  unsigned size() const { return m_size; }
  unsigned step() const { return m_step; }
  unsigned iteration() const { return m_step - m_begin; }
  ZdbAPI const SagaPhase *seek(unsigned);

private:
  SagaPosition(const AnySaga *, unsigned size);

  const AnySaga		*m_saga = nullptr;
  const SagaPhase	*m_phase = nullptr;
  unsigned		m_size = 0;
  unsigned		m_step = 0;
  unsigned		m_begin = 0;
  unsigned		m_end = 0;
};

template <typename KeyIDs, typename Impl, typename Call>
struct SagaFindUpdate;
template <typename Impl, typename Call>
struct SagaFindDelete;

namespace SagaState {
  using T = int8_t;
  enum {
    Inactive = 0,
    Rebuilding,
    Active
  };
}

struct SagaIndex : public ZmPolymorph {
  SagaKey	key;
};

ZmListDerive(SagaList, SagaIndex,
  ZmListNode<SagaIndex, ZmListShadow<>>);

inline const SagaKey &SagaKeyAxor(const SagaIndex &saga) {
  return saga.key;
}

ZmHashDerive(SagaHash, SagaList::Node,
  (ZmHashNode<SagaList::Node,
    ZmHashKey<SagaKeyAxor, ZmHashHeapID<"">>>));

template <typename Row>
ZuDerive(SagaRowFn, (ZmFn<void(Row *)>));

class AnySaga : public SagaHash::Node {
friend DB;
friend SagaDriver;
friend class SagaDB;
template <typename, typename, typename> friend struct SagaFindUpdate;
template <typename, typename> friend struct SagaFindDelete;

public:
  DB *db() const { return m_db; }
  virtual const SagaDef &definition() const = 0;
  ZuCSpan type() const;
  SagaID id() const { return key().p<1>(); }
  Shard shard() const { return m_shard; }
  uint32_t step() const { return m_position.step(); }
  uint32_t iteration() const { return m_position.iteration(); }
  uint64_t epoch() const { return m_epoch; }
  ZuTime deadline() const { return m_deadline; }
  const SagaShards &shards() const { return m_shards; }
  Shard stepShard(unsigned i) const { return m_shards[i]; }
  void stepShard(unsigned i, Shard v) { m_shards[i] = v; }

protected:
  AnySaga() = default;
  // The phase must belong to definition(). The DB lends the registered table.
  ZdbAPI AnyTable *phaseTable(const SagaPhase *) const;

private:
  void init_(
      DB *db, AnyTable *const *phaseTables, SagaKey key, Shard shard, uint64_t epoch,
      unsigned stepCount, ZuTime deadline) {
    m_db = db;
    m_phaseTables = phaseTables;
    SagaIndex::key = ZuMv(key);
    m_shards.length(stepCount, false);
    memset(m_shards.data(), 0xff, stepCount * sizeof(Shard));
    m_epoch = epoch;
    m_shard = shard;
    m_position = {this, stepCount};
    m_deadline = deadline;
    m_fwd = true;
    m_rec = nullptr;
  }

  auto phase() const { return m_position.phase(); }
  void step(uint32_t v) { m_position.seek(v); }
  void stepInc() { step(step() + 1); }
  void stepDec() { step(step() - 1); }
  bool fwd() const { return m_fwd; }
  void fwd(bool v) { m_fwd = v; }
  SagaRec *rec() const { return m_rec; }
  void rec(SagaRec *v) { m_rec = v; }

public:
  virtual int save(SagaPayload &) const = 0;
  ZdbAPI unsigned nSteps() const;
  ZdbAPI SagaPosition position() const;

  ZdbAPI void skip(SagaCompleteFn);
  template <typename Impl, typename L>
  void insert(Impl *, ZmRef<typename Impl::Row>, SagaCompleteFn, L &&);
  template <typename KeyIDs_ = ZuSeq<>, typename Impl, typename L>
  void update(Impl *, ZmRef<typename Impl::Row>, SagaCompleteFn, L &&);
  template <unsigned KeyID, typename KeyIDs_ = ZuSeq<>, typename Impl, typename L>
  void findUpd(Impl *, Shard,
    Impl::template Key<KeyID>, SagaCompleteFn, L &&);
  template <typename Impl, typename L>
  void del(Impl *, ZmRef<typename Impl::Row>, SagaCompleteFn, L &&);
  template <unsigned KeyID, typename Impl, typename L>
  void findDel(
    Impl *, Shard, Impl::template Key<KeyID>,
    SagaCompleteFn, L &&);

protected:
  ZdbAPI void result_(OpResult::T, Shard);

private:
  ZdbAPI void stepRecovered_(Shard);
  ZdbAPI bool prepare_(AnyTable *, Shard, SagaOp::T, bool, UN &, bool &);
  ZdbAPI void intent_(Shard, UN);
  ZdbAPI void replay_(OpResult::T, Shard);

  template <typename Impl>
  void insert_(Impl *, Shard, ZmRef<typename Impl::Row>, UN, bool,
    const SagaRowFn<typename Impl::Row> &);
  template <typename KeyIDs_, typename Impl>
  void update_(Impl *, Shard, ZmRef<typename Impl::Row>, UN, bool,
    const SagaRowFn<typename Impl::Row> &);
  template <typename Impl>
  void del_(Impl *, Shard, ZmRef<typename Impl::Row>, UN, bool,
    const SagaRowFn<typename Impl::Row> &);

  SagaPosition		m_position;
  SagaShards		m_shards; // indexed by expanded step
  DB			*m_db = nullptr;
  AnyTable *const	*m_phaseTables = nullptr; // borrowed from the owning DB
  uint64_t		m_epoch = 0;
  Shard			m_shard = 0;
  ZuTime		m_deadline;
  bool			m_fwd = true;
  SagaRec		*m_rec = nullptr;	// staged recovery step
};

template <typename Row, bool MissingOK, typename L>
struct SagaMutation {
  SagaCompleteFn	complete;
  L			fn;

  void operator ()(Row *row) {
    if (ZuUnlikely(!row)) { complete(MissingOK); return; }
    fn(row, ZuMv(complete));
  }

  // The lookup owns this callback until the row is available. The mutation
  // invokes the bound delegate synchronously while that owner is still live.
  SagaRowFn<Row> borrow() & {
    return {this, ZmFnPtr<&SagaMutation::operator ()>{}};
  }
};

ZuDerive(SagaRunFn,
  (ZmFn<void(ZmRef<AnySaga>), ZmFnHeapID<"Zdb.Saga.RunFn">>));

// A phase ordinal is its position in the type's static descriptor array.
struct SagaPhase {
  using Run = void (*)(AnySaga *, SagaCompleteFn);
  using Count = uint64_t (*)(const AnySaga &);

  ZuCSpan	table;
  SagaOp::T	op;
  Count		count;
  Run		fwd;
  Run		rev = nullptr;

  uint64_t size(const AnySaga &saga) const { return count ? count(saga) : 1; }
};

struct SagaDef {
  using LoadFn = ZmRef<AnySaga> (*)(ZuBSpan);
  using Phases = ZuSpan<const SagaPhase>;

  ZuCSpan	type;
  Phases	phases;
  LoadFn	load = nullptr;
  bool		fixed = true;

  SagaDef() = default;
  constexpr SagaDef(ZuCSpan type_, Phases phases_, LoadFn load_) :
    type{type_}, phases{phases_}, load{load_} {
    for (auto &phase : phases) if (phase.count) { fixed = false; break; }
  }

  constexpr bool valid() const {
    if (!type || !load || !phases || phases.length() > UINT32_MAX) return false;
    for (unsigned i = 0; i < phases.length(); ++i) {
      auto &p = phases[i];
      if (!p.table || !p.fwd || p.op < SagaOp::Insert || p.op > SagaOp::Delete)
        return false;
      if (i + 1 == phases.length() ? (p.rev || p.count) : !p.rev)
        return false;
    }
    return true;
  }
  ZdbAPI bool phaseDef(unsigned, SagaTypePhase &) const;
  unsigned size(const AnySaga &) const;
};

inline ZuCSpan AnySaga::type() const { return definition().type; }

ZuDerive(SagaDefs,
  (ZtArray<SagaDef, ZtArrayHeapID<"Zdb.SagaDefs">>));

ZmLHashKVDerive(SagaDefHash_, ZuCSpan, unsigned, ZmLHashLocal<>);
struct SagaDefHashT : public ZmHeap<SagaDefHashT>, public ZmPolymorph,
    public SagaDefHash_ {
friend inline ZuStringT<"Zdb.Saga.Def.Hash"> ZmHeapID(SagaDefHashT *);

  SagaDefHashT(unsigned n) : SagaDefHash_{ZmHashParams{n}} { }
};
using SagaDefHash = SagaDefHashT;

template <typename KeyIDs, typename Impl, typename Call>
struct SagaFindUpdate {
  AnySaga	*saga;
  Impl		*table;
  Shard		shard;
  UN		un;
  bool		saved;
  Call		call;

  void operator ()(ZmRef<typename Impl::Row>);
};

template <typename Impl, typename Call>
struct SagaFindDelete {
  AnySaga	*saga;
  Impl		*table;
  Shard		shard;
  UN		un;
  bool		saved;
  Call		call;

  void operator ()(ZmRef<typename Impl::Row>);
};

struct SagaDriver {
friend DB;

  ZmRef<AnySaga>	saga;
  uint64_t		epoch = 0;
  uint32_t		step = 0;
  bool			fwd = true;
  SagaCompleteFn	complete;

  ZdbAPI void operator ()(bool);
  ZdbAPI static void run_(DB *, ZmRef<AnySaga>, SagaCompleteFn);

private:
  void finish(bool);
  static void rollback_(DB *, ZmRef<AnySaga>, SagaCompleteFn);
  static void del_(DB *, ZmRef<AnySaga>, SagaCompleteFn, unsigned, bool);
  static void finish_(DB *, ZmRef<AnySaga>, SagaCompleteFn, bool);
  static void cleanup_(DB *, ZmRef<AnySaga>, SagaCompleteFn, unsigned);
  static void abandon_(DB *, ZmRef<AnySaga>);
  static void end_(DB *, AnySaga *);
  static void terminal_(DB *, ZmRef<AnySaga>, SagaCompleteFn, bool);
};

struct SagaHashObj : public ZmHeap<SagaHashObj>, public SagaHash {
friend inline ZuStringT<"Zdb.Saga.Hash"> ZmHeapID(SagaHashObj *);

  ZuDerive_(SagaHashObj, SagaHash)
};

using SagaTypeSeen = ZtArray<uint8_t, ZtArrayHeapID<"Zdb.Saga.Type.Seen">>;

struct SagaCatalog__ {
  SagaTypeSeen	seen;
  SagaType	type;
  ZeException	error;
  uint64_t	phase = 0;
  int		typeIndex = -1;
  unsigned	pageCount = 0;
  unsigned	writeType = 0;
  unsigned	writePhase = 0;

  ZdbAPI void load(const SagaDefs &, const SagaDefHash_ &, SagaTypePhase);
  ZdbAPI void end(unsigned);
};
struct SagaCatalog : public ZmHeap<SagaCatalog>, public ZmPolymorph, public SagaCatalog__ {
friend inline ZuStringT<"Zdb.Saga.Type"> ZmHeapID(SagaCatalog *);

  ZuDerive_(SagaCatalog, SagaCatalog__)
};

using SagaStepKey = ZuTuple<ZuCSpan, SagaID, uint32_t>;
using SagaUNKey = ZuTuple<AnyTable *, Shard, UN>;

struct SagaRec_ : public ZmPolymorph {
  AnySaga	*saga;
  AnyTable	*table;
  UN		un;
  uint32_t	step;
  Shard		shard;
  SagaOp::T	op;

  SagaRec_(
      AnySaga *saga_, AnyTable *table_, UN un_, uint32_t step_,
      Shard shard_, SagaOp::T op_) :
    saga{saga_}, table{table_}, un{un_}, step{step_}, shard{shard_}, op{op_} { }
};

inline SagaUNKey SagaUNAxor(const SagaRec_ &rec) {
  return {rec.table, rec.shard, rec.un};
}
inline SagaStepKey SagaStepAxor(const SagaRec_ &rec) {
  return {rec.saga->type(), rec.saga->id(), rec.step};
}

ZmHashDerive(SagaUNHash, SagaRec_,
  (ZmHashNode<SagaRec_,
    ZmHashKey<SagaUNAxor,
	ZmHashShadow<ZmHashHeapID<"">>>>));
ZmHashDerive(SagaStepHash, SagaUNHash::Node,
  (ZmHashNode<SagaUNHash::Node,
    ZmHashKey<SagaStepAxor, ZmHashHeapID<"Zdb.Saga.Rec">>>));

ZuDerive(SagaRec, SagaStepHash::Node);

struct SagaStepHashObj : public ZmHeap<SagaStepHashObj>, public SagaStepHash {
friend inline ZuStringT<"Zdb.Saga.StepHash"> ZmHeapID(SagaStepHashObj *);

  ZuDerive_(SagaStepHashObj, SagaStepHash)
};

struct SagaUNHashObj : public ZmHeap<SagaUNHashObj>, public SagaUNHash {
friend inline ZuStringT<"Zdb.Saga.UNHash"> ZmHeapID(SagaUNHashObj *);

  ZuDerive_(SagaUNHashObj, SagaUNHash)
};

ZuDerive(SagaDataRows,
  (ZtArray<SagaData, ZtArrayHeapID<"Zdb.Saga.Scan.Data">>));
ZuDerive(SagaStepRows,
  (ZtArray<SagaStep, ZtArrayHeapID<"Zdb.Saga.Scan.Step">>));

// saga recovery context
struct SagaScan__ {
  SagaCursor	cursor;
  SagaPosition	position; // follows the ordered step journal across scan pages
  Host		*oldMaster = nullptr; // passed through to up callback
  SagaDataRows	dataRows;
  SagaStepRows	stepRows;
  uint64_t	epoch = 0;
  unsigned	pageCount = 0;
  unsigned	pending = 0;
  uint32_t	step = 0;
};
struct SagaScan : public ZmHeap<SagaScan>, public ZmPolymorph, public SagaScan__ {
friend inline ZuStringT<"Zdb.Saga.Scan"> ZmHeapID(SagaScan *);

  ZuDerive_(SagaScan, SagaScan__)
};

template <typename Impl, typename DB>
class Saga : public AnySaga {
public:
  using Self = Impl;
  using CompleteFn = SagaCompleteFn;

  auto db() const { return static_cast<DB *>(AnySaga::db()); }

  template <void (Impl::*Fn)(CompleteFn)>
  static void call(AnySaga *saga, CompleteFn complete) {
    (static_cast<Impl *>(saga)->*Fn)(ZuMv(complete));
  }

  const SagaDef &definition() const override { return Impl::def(); }
  int save(SagaPayload &data) const override {
    data.length(0);
    return Zfb::save(data, *static_cast<const Impl *>(this));
  }

  static ZmRef<AnySaga> load(ZuBSpan data) {
    if (ZuUnlikely(!Zfb::verify<Impl>(data)))
      throw ZeEXCEPT(Fatal, "Zdb", "invalid saved saga");
    return Zfb::handler<Impl>(data).alloc();
  }
  static const SagaDef &def() { return define<load>(); }

protected:
  // The table implementation can bind a decoder defined in the payload translation unit.
  template <SagaDef::LoadFn Load>
  static const SagaDef &define() {
    static constexpr SagaDef def{Impl::Type::V.cspan(), Impl::phases, Load};
    ZuAssert(def.valid(), "invalid saga definition");
    return def;
  }

  Saga() = default;
};

} // Zdb_

using ZdbSagaID = Zdb_::SagaID;
using ZdbSagaType = Zdb_::SagaType;
namespace ZdbSagaOp = Zdb_::SagaOp;
using ZdbAnySaga = Zdb_::AnySaga;
using ZdbSagaPhase = Zdb_::SagaPhase;
#define ZdbSagaFn(fn) call<&Self::fn>
#define ZdbSagaBoth(fn) ZdbSagaFn(fn<true>), ZdbSagaFn(fn<false>)
#define ZdbSagaPhase(table, op, ...) { \
  ZuPP_Q(table), ZdbSagaOp::op, nullptr, __VA_ARGS__ }
#define ZdbSagaRepeatPhase(table, op, count_, ...) { \
  ZuPP_Q(table), ZdbSagaOp::op, \
  [](const Zdb_::AnySaga &base) -> uint64_t { \
    const auto &saga = static_cast<const Self &>(base); \
    return (count_); \
  }, __VA_ARGS__ }
template <typename Impl, typename DB>
using ZdbSaga = Zdb_::Saga<Impl, DB>;

#endif /* ZdbSaga_HH */

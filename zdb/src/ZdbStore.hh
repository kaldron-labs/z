//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z Database data store interface

#ifndef ZdbStore_HH
#define ZdbStore_HH

#ifndef ZdbLib_HH
#include <zof/ZdbLib.hh>
#endif

#include <limits.h>

#include <zof/ZuMatcher.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmPolymorph.hh>

#include <zof/ZfStruct.hh>
#include <zof/ZfbReflect.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiMultiplex.hh>

#include <zof/ZfCf.hh>

#include <zof/ZdbBuf.hh>
#include <zof/ZdbMsg.hh>
#include <zof/ZdbTypes.hh>

namespace Zdb_ {

// Borrowed BFBS plus a compiled native-ID resolver. Backends populate their
// existing XField records once; no second field-map container is retained.
struct Schema {
  Zfb::Reflect::SchemaView	view;
  unsigned			(*fieldSlot)(ZuCSpan);

  template <typename O>
  static Schema from(ZuBSpan bytes) {
    return {Zfb::view<Zfb::Reflect::Schema>(bytes), [](ZuCSpan name) -> unsigned {
      using Fields = ZuActiveFields<O>;
      using H = Zfb::As<O>::template Handler<O>;
      using Slots = Zfb::SchemaOut::ObjectNode<ZuUnder<O>,
	Zfb::SchemaOut::Graph<O>>::Fields;
      static constexpr auto matcher = ZuMatcher<ZfFieldMatcher<O, ZuFacet::Core>>();
      return ZuSwitch::dispatch<Fields::N>(matcher.exact(name), [](auto I) -> unsigned {
	using F = H::template Effective<ZuType<I, Fields>>;
	return unsigned(ZuTypeIndex<Zfb::SchemaOut::Slot<F>, Slots>{});
      }, UINT_MAX);
    }};
  }

  template <typename O>
  static Schema generate(SchemaBuf &buf) {
    buf.clear();
    buf.size(Zfb::SchemaOut::Schema<O>::Size);
    Zfb::saveSchema<O>(buf);
    return from<O>(buf);
  }

  auto field(ZuCSpan name) const {
    namespace R = Zfb::Reflect;
    auto i = fieldSlot(name);
    return i != UINT_MAX ?
      R::rootObject(view).get<R::ZfField(Object, fields)>()[i] : R::FieldView{};
  }
};

// Snapshot the wire metadata used by dynamic stores. No BFBS storage is borrowed.
struct XField {
  union {
    int64_t	  integer = 0;
    double	  real;
  }		deflt;
  uint16_t	fbID = 0;
  bool		required = false;
  bool		float32 = false;
  unsigned	align = 1;	// BFBS force_align
  unsigned	bufAlign = Zfb::Wire::Align;
  unsigned	nativeIndex = 0;	// position in the native field list before projection

  XField() = default;
  XField(Zfb::Reflect::SchemaView s, Zfb::Reflect::FieldView f, unsigned i) { bind(s, f, i); }

  ZdbAPI void bind(Zfb::Reflect::SchemaView, Zfb::Reflect::FieldView, unsigned);
  unsigned valueAlign(unsigned natural) const {
    return align > natural ? align : natural;
  }
};

inline uint16_t fieldID(const XField &f) { return f.fbID; }
inline bool isRequired(const XField &f) { return f.required; }
template <typename T>
T deflt(const XField &f) {
  if constexpr (ZuTraits<T>::IsFloatingPoint) return f.deflt.real;
  else return f.deflt.integer;
}

class Store;
class StoreTbl;

// monomorphic ZeEvent
using Event = ZeException;

// Independent store failure. The detecting store latches failure on its
// execution thread before notifying the DB.
using FailFn = ZmFn<void(Event), ZmFnHeapID<"Zdb.Store.FailFn">>;

// result of store init()
struct InitData {
  bool		replicated = false;	// replicated data store?
};
using InitResult = ZuUnion<
  InitData,			// succeeded
  Event>;			// error

// start result
using StartResult = ZuUnion<void, Event>;
// start callback
using StartFn = ZmFn<void(StartResult), ZmFnHeapID<"Zdb.Store.StartFn">>;

// stop result
using StopResult = ZuUnion<void, Event>;
// stop callback
using StopFn = ZmFn<void(StopResult), ZmFnHeapID<"Zdb.Store.StopFn">>;

// opened table data
// - (*) un and sn may refer to trailing deletions
// - any Zdb data store needs to maintain a "most recent deletes" (MRD)
//   internal table, with rows primary-keyed on the table ID, containing
//   the UN and SN of the last delete applied to each table; an eventually
//   consistent batch, saga or transaction is used to combine deletion
//   from the table with an upsert to the table's corresponding row in the
//   MRD table; the table's MRD row is consulted on open to ensure accurate
//   "last UN" and "last SN" numbers are recovered and returned
struct OpenData {
  using OpenUN = ZtArray<UN, ZtArrayHeapID<"Zdb.Store.OpenUN">>;

  StoreTbl	*storeTbl = nullptr;
  uint64_t	count = 0;		// row count
  OpenUN	un;			// last UN applied to each shard
  SN		sn = 0;			// last SN applied to table (*)
};
// result of table open
using OpenResult = ZuUnion<
  OpenData,			// succeeded
  Event>;			// error
// open callback
using OpenFn = ZmFn<void(OpenResult), ZmFnHeapID<"Zdb.Store.OpenFn">>;

// table close callback
using CloseFn = ZmFn<void(), ZmFnHeapID<"Zdb.Store.CloseFn">>;

// count data (returned by count)
struct CountData {
  uint64_t		count;
};
// key result
using CountResult = ZuUnion<
  CountData,		// count
  Event>;		// error
// count callback
using CountFn = ZmFn<void(CountResult), ZmFnHeapID<"Zdb.Store.CountFn">>;

// Tuple buffers are serialized locally by the store from decoded values.
// Consumers load them directly; nested opaque payloads retain their own
// verification boundary when recovered from external storage.
struct TupleData {
  KeyID			keyID;	// ZuStructKeyID::All for entire row tuple
  ZmRef<IOBuf>		buf;	// tuple data without replication header
  unsigned		count;	// number of results so far, including this one
};
// tuple result
using TupleResult = ZuUnion<
  void,			// end of results
  TupleData,		// matching tuple
  Event>;		// error
// tuple callback
// - app must process buf contents synchronously
using TupleFn = ZmFn<void(TupleResult), ZmFnHeapID<"Zdb.Store.TupleFn">>;

// row data
struct RowData {
  ZmRef<IOBuf>	buf;	// replication message
};
// row result
using RowResult = ZuUnion<
  void,			// missing
  RowData,		// succeeded
  Event>;		// error

// row callback
using RowFn = ZmFn<void(RowResult), ZmFnHeapID<"Zdb.Store.RowFn">>;

// commit result
using CommitResult = ZuUnion<void, Event>;
// Completes each write once with its buffer. The first failing write reports
// its original error after the store latches failure. Rejections also report
// errors here and do not initiate a new store failure notification.
using CommitFn = ZmFn<void(ZmRef<IOBuf>, CommitResult),
  ZmFnHeapID<"Zdb.Store.CommitFn">>;

namespace SizeBasis { enum { Unavailable = 0, Disk, Memory }; }

struct StoreSize {
  uint64_t	bytes = 0;
  uint64_t	time = 0;	// monotonic nanoseconds, zero for current estimates
  uint8_t	basis = SizeBasis::Unavailable;
};

// Single-writer publication for disk backends. The size and observation
// time belong to one sample even when read concurrently with a refresh.
class StoreSizeCache {
public:
  void set(uint64_t bytes, uint64_t time) {
    auto seq = m_seq.load_();
    m_seq.store_(seq + 1);
    ZmAtomic_release();
    m_bytes.store_(bytes);
    m_time.store_(time);
    m_seq = seq + 2;
  }
  StoreSize get() const {
    for (;;) {
      uint64_t seq = m_seq;
      if (seq & 1) continue;
      auto bytes = m_bytes.load_();
      auto time = m_time.load_();
      ZmAtomic_acquire();
      if (seq != m_seq.load_()) continue;
      return {bytes, time, uint8_t(time ? SizeBasis::Disk : SizeBasis::Unavailable)};
    }
  }

private:
  ZmAtomic<uint64_t>	m_seq;
  ZmAtomic<uint64_t>	m_bytes;
  ZmAtomic<uint64_t>	m_time;
};

// backing table interface
class StoreTbl {
public:
  virtual void close(CloseFn) = 0;	// idempotent

  virtual void warmup() = 0;

  // buf contains key data without replication message header
  virtual void count(KeyID keyID, ZmRef<IOBuf>, CountFn) = 0;

  // buf contains key data without replication message header
  virtual void select(
    bool selectRow, bool selectNext, bool inclusive,
    KeyID keyID, ZmRef<IOBuf>, unsigned limit, TupleFn) = 0;

  // buf contains key data without replication message header
  virtual void find(KeyID keyID, ZmRef<IOBuf>, RowFn) = 0;

  virtual void recover(Shard shard, UN, RowFn) = 0;

  // The buffer contains a replication message with UN as its idempotency key.
  // Before checking UN or modifying storage, reject writes while failed or
  // closing, including apparent duplicates. Normal shutdown rejections do
  // not latch a backend failure.
  virtual void write(ZmRef<IOBuf>, CommitFn) = 0;
};

// backing data store interface
class Store : public ZmPolymorph {
public:
  // init and final are synchronous / blocking
  virtual InitResult init(		// initialize data store - idempotent
      const ZfCf::AnyNode *cf,
      ZiMultiplex *mx,
      unsigned nShards,			// DB shard count
      FailFn failFn) = 0;		// asynchronous failure notification
  virtual void final() = 0;		// finalize data store - idempotent

  virtual void start(StartFn fn) { fn(StartResult{}); }
  // Finish pending callbacks and backend cleanup before successful completion.
  // Clear the store's failure latch on its execution thread only on success.
  // Keep write admission closed until the next start.
  virtual void stop(StopFn fn) { fn(StopResult{}); }

  // Cheap footprint estimate in bytes. May be read off the store owner,
  // without datastore I/O, a transaction lock or synchronous dispatch.
  virtual StoreSize size() const = 0;

  virtual void open(			// open table - idempotent, async
      bool internal,			// Zdb-internal physical namespace
      IDString id,			// name of table
      ZfVFieldSpan fields,		// fields
      ZfVKeyFieldSpan keyFields,	// keys and their fields
      Schema schema,			// borrows BFBS until OpenFn is invoked
      IOBufAllocFn,			// buffer allocator
      OpenFn) = 0;			// open result callback
};

// module entry point
using StoreFn = Store *(*)();

} // Zdb_

extern "C" {
  using ZdbStoreFn = Zdb_::StoreFn;
}
#define ZdbStoreFnSym	"ZdbStore"	// module symbol

#endif /* ZdbStore_HH */

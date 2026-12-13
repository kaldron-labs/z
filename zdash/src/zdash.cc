//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <libintl.h>

#include <zof/ZuDerive.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuSearch.hh>
#include <zof/ZuSort.hh>

#include <zof/ZmPlatform.hh>
#include <zof/ZmTrap.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmRing.hh>
#include <zof/ZmHeap.hh>

#include <zof/ZtBuiltin.hh>
#include <zof/ZtString.hh>
#include <zof/ZtPlatform.hh>

#include <zof/ZfCf.hh>
#include <zof/ZfCLI.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiIOBuf.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiMultiplex.hh>

#include <zof/ZiRingParams.hh>

#include <zof/ZhttpNative.hh>
#include <zof/Zws.hh>

#include <zof/ZtcFB.hh>
#include <zof/ZtcDB.hh>
#include <zof/ZtcMsg.hh>

#include <zof/ZGtkApp.hh>
#include <zof/ZGtkCallback.hh>
#include <zof/ZGtkTreeModel.hh>
#include <zof/ZGtkValue.hh>

#include "zdash_oauth.hh"
#include "zdash_module.hh"
#include <zof/ZiModule.hh>

// FIXME
// - right-click row selection in tree -> watch
// - drag/drop rowset in watchlist -> graph
// - field select in graph
//   - defaults to no field selected
//   - until field selected, no trace

static void usage()
{
  static const char *usage =
    "Usage: zdash --config=CONFIG [--wss=URL] [--no-browser]\n";
  std::cerr << usage << std::flush;
  ZiLog::stop();
  Zm::exit(1);
}

static void sigint();

namespace ZDash {

ZuDerive(String, (ZtString<ZtStringHeapID<"ZDash.String">>));
ZuDerive(Strings, (ZtArray<String, ZtArrayHeapID<"ZDash.Strings">>));
ZuDerive(Secret, (ZtString<ZtStringSecret<true,
  ZtStringHeapID<"ZDash.String">>>));

// Bound network reassembly and queued telemetry independently of ring size.
enum { FrameMax = 1U << 20, QueuedInputMax = 1U << 22 };
using Frame = ZmRef<ZiIOBuf>;
struct Subscription {
  using Filter = Ztc::RequestFilter;
  String	deviceID;
  ZuID		publisherID;
  Filter	filter{"*"};
  uint64_t	id = 1;
  unsigned	interval = 1000;
  Ztc::Group::T	group = Ztc::Group::App;
  uint64_t	generation = 0;
};

static uint64_t subKey(const Subscription &sub) { return sub.id; }
ZmHashDerive(Subscriptions, Subscription,
  (ZmHashNode<Subscription, ZmHashKey<subKey,
    ZmHashLock<ZmNoLock, ZmHashHeapID<"ZDash.Sub">>>>));

struct RoutedSource {
  // A source subscribes at most once per telemetry group.
  using Subs = ZtBuiltin<
    ZtArray<uint64_t, ZtArrayHeapID<"ZDash.SourceSubs">>, Ztc::Group::N>;

  String	device;
  String	publisher;
  uint64_t	generation;
  Subs		subs;
  auto key() const { return ZuFwdTuple(device, publisher); }
};
static auto routeKey(const RoutedSource &source) { return source.key(); }
ZmRBTreeDerive(RoutedSources, RoutedSource,
  ZmRBTreeNode<RoutedSource, ZmRBTreeKey<routeKey, ZmRBTreeUnique<true,
    ZmRBTreeLock<ZmNoLock, ZmRBTreeHeapID<"ZDash.RoutedSource">>>>>);

static Frame requestFrame(
    const Subscription &sub, bool subscribe, Frame frame, unsigned tailRoom = 0)
{
  Ztc::Builder builder{ZuMv(frame), Ztc::Builder::Align, FrameMax, tailRoom};
  auto nested = builder.startNested();
  auto filter = builder.string(sub.filter);
  auto publisher = sub.publisherID ? builder.string(sub.publisherID) : 0;
  auto table = builder.startTable();
  using H = Zfb::As<Ztc::Request>::template Handler<Ztc::Request>;
  H::template field<Ztc::ZfField(Request, seqNo)>(builder, table, uint64_t(0));
  H::template field<Ztc::ZfField(Request, group)>(builder, table, sub.group);
  H::template fieldOffset<Ztc::ZfField(Request, filter)>(builder, table, filter);
  H::template fieldOffset<Ztc::ZfField(Request, id)>(builder, table, publisher);
  H::template field<Ztc::ZfField(Request, interval)>(builder, table,
    subscribe ? sub.interval : 0);
  H::template field<Ztc::ZfField(Request, subscribe)>(builder, table, subscribe);
  H::template field<Ztc::ZfField(Request, alertDate)>(builder, table, uint32_t(0));
  H::template field<Ztc::ZfField(Request, alertSeqNo)>(builder, table, uint64_t(0));
  auto request = builder.endTable(table);
  builder.finish(Ztc::saveMsg(builder, nested, Ztc::Body::Request,
    request, sub.id, sub.deviceID));
  return builder.buf();
}

static bool accepts(const Subscription &sub, Ztc::MsgView msg)
{
  // receive_ has already verified the message; only subscription matching remains.
  if (msg.get<Ztc::ZfField(Msg, subID)>() != sub.id) return false;
  auto body = Ztc::msgBody(msg);
  auto generation = msg.get<Ztc::ZfField(Msg, agentGen)>();
  auto device = msg.get<Ztc::ZfField(Msg, deviceID)>();
  if (sub.deviceID && (device != sub.deviceID || !generation))
    return false;
  if (sub.generation && generation &&
      generation != sub.generation) return false;
  switch (body.tag()) {
    case Ztc::Body::Ack:
    case Ztc::Body::Error:
      return true;
    case Ztc::Body::EOS:
      // Snapshot completion may be per source or for the entire inventory.
      return (device && generation) ||
	(!sub.deviceID && !device && !generation &&
	  body.get<Ztc::Body::EOS>().get<Ztc::ZfField(EOS, id)>() == "inventory");
    case Ztc::Body::Telemetry: {
      if (!device || !generation) return false;
      auto tel = body.get<Ztc::Body::Telemetry>();
      if (sub.publisherID && tel.get<Ztc::ZfField(Telemetry, id)>() != sub.publisherID)
	return false;
      using namespace Ztc;
      switch (tel.get<Ztc::ZfField(Telemetry, value)>().tag()) {
	case TelemetryBody::AppTelemetry: return sub.group == Group::App;
	case TelemetryBody::HeapTelemetry: return sub.group == Group::Heap;
	case TelemetryBody::HashTelemetry: return sub.group == Group::Hash;
	case TelemetryBody::ThreadTelemetry: return sub.group == Group::Thread;
	case TelemetryBody::MxTelemetry: return sub.group == Group::Mx;
	case TelemetryBody::QueueTelemetry: return sub.group == Group::Queue;
	case TelemetryBody::HubTelemetry:
	case TelemetryBody::LinkTelemetry:
	case TelemetryBody::PoolTelemetry: return sub.group == Group::Hub;
	case TelemetryBody::DBTelemetry:
	case TelemetryBody::DBHostTelemetry:
	case TelemetryBody::DBTableTelemetry: return sub.group == Group::DB;
	case TelemetryBody::AlertTelemetry: return sub.group == Group::Alert;
	case TelemetryBody::Shutdown: return true;
	default: return false;
      }
    }
    default: return false;
  }
}

// Dedicated application shards; the transport uses scheduler threads 1/2.
enum { RxSID = 3, TxSID = 4, GtkSID = 5 };
// Amortize clock reads while bounding GTK work.
enum { RefreshBatch = 16 };

static ZfStruct_::StringVec defaultGroups() {
  static constexpr const char *names[] = {
    "Heap", "Hash", "Thread", "Mx", "Queue", "Hub", "DB"
  };
  return ZfStruct_::StringVec{names};
}

struct AppCf {
  ZiRingParams	telRing;
  String	gtkGlade = "zdash.glade";
  String	gtkStyle;
  String	wssURL;
  String	caPath;
  String	deviceID;
  Strings	groups;
  ZuID		publisherID;
  String	filter = "*";
  unsigned	gtkRefresh = 1;
  unsigned	gtkThread = 5;
  unsigned	queueBytes = QueuedInputMax;
  unsigned	interval = 1000;
  unsigned	alertRows = 1000;
  unsigned	maxSubscriptions = 32;
};

ZfStruct(, (AppCf, Cf),
  (telRing, (Mutable),						UDT),
  (gtkGlade, (Mutable),						String),
  (gtkStyle, (Mutable),						String),
  (gtkRefresh, (Mutable, (Range<1U, 60000U>)),			UInt32),
  (gtkThread, (Mutable),					UInt32),
  (queueBytes, (Mutable, (Range<FrameMax, INT_MAX>)),		UInt32),
  (interval, (Mutable, (Range<1U, 3600000U>)),			UInt32),
  (alertRows, (Mutable, (Range<1U, 1000000U>)),			UInt32),
  (wssURL, (Mutable),						String),
  (caPath, (Mutable),						String),
  (deviceID, (Mutable),						String),
  (groups, (Mutable),						StringVec),
  (maxSubscriptions, (Mutable, (Range<1U, 1000000U>)),		UInt32),
  (publisherID, (Mutable),					String),
  (filter, (Mutable),						String));

struct Options {
  String	config;
  String	wssURL;
  String	deviceID;
  String	caPath;
  bool		noBrowser = false;
  bool		help = false;
};
ZfStruct(, (Options, CLI),
  (config, (CLI::Long<"config">),			String),
  (wssURL, (CLI::Long<"wss">),				String),
  (deviceID, (CLI::Long<"device-id">),			String),
  (caPath, (CLI::Long<"ca">),				String),
  (noBrowser, (CLI::Long<"no-browser">),		Bool),
  (help, (CLI::Flag<'h'>, CLI::Long<"help">),		Bool));

struct CellFmt : public ZtFmt::Comma<> {
  static constexpr ZuCSpan UDTOpen() { return {}; }
  static constexpr ZuCSpan UDTClose() { return {}; }
};

template <typename Field>
using CellPrint = Field::Type::template Print<ZuIf<
  Field::Code == ZfFieldTC::UDT && ZuIsSame<ZuStructured<typename Field::T>, void>{},
  CellFmt, ZtFmt::Comma<>>>;

namespace Telemetry {
using TypeList = ZuTypeList<
  Ztc::HeapTelemetry, Ztc::HashTelemetry, Ztc::ThreadTelemetry,
  Ztc::MxTelemetry, Ztc::QueueTelemetry,
  Ztc::HubTelemetry, Ztc::LinkTelemetry, Ztc::DBTableTelemetry,
  Ztc::DBHostTelemetry, Ztc::DBTelemetry, Ztc::AppTelemetry,
  Ztc::AlertTelemetry, Ztc::PoolTelemetry>;

using HubSnapshot = ZuTypeList<
  Ztc::LinkTelemetry, Ztc::PoolTelemetry, Ztc::HubTelemetry>;
using QueueSnapshot = ZuTypeList<Ztc::QueueTelemetry>;
using SweepTypes = ZuTypeConcat<HubSnapshot, QueueSnapshot>;

template <typename T> bool hasValue(const T &value) {
  // Both boolean states are measurements.
  if constexpr (ZuIsSame<T, bool>{}) return true;
  else return !ZuNull(value);
}

template <typename Data>
using KeyFields = ZuStructKeyT_<Data, 0>::Fields;

template <typename Data> struct Item__ {
  static constexpr auto Axor = ZuFieldAxor<Data>();
  static decltype(auto) telKey(const Data &data) { return Axor(data); }
  using TelKey = ZuRDecay<decltype(telKey(ZuDeclVal<const Data &>()))>;
  template <unsigned I> static const char *keyName() {
    constexpr unsigned K = I + unsigned(ZuIsSame<Data, Ztc::HeapTelemetry>{});
    if constexpr (K < TelKey::N) return ZuType<K, KeyFields<Data>>::id();
    return nullptr;
  }
  template <unsigned I, typename S>
  void printKey(S &s, const Data &data) const {
    constexpr unsigned K = I + unsigned(ZuIsSame<Data, Ztc::HeapTelemetry>{});
    if constexpr (K < TelKey::N) {
      using Field = ZuType<K, KeyFields<Data>>;
      const auto &value = Field::get(data);
      if (!hasValue(value)) return;
      if constexpr (Field::Code == ZfFieldTC::String)
	s << value;
      else if constexpr (ZuIsSame<Data, Ztc::ThreadTelemetry>{})
	s << ZuBoxed(value);
      else
	s << CellPrint<Field>{value};
    }
  }
  static int rag(const Data &data) { return data.rag(); }
};
template <> struct Item__<Ztc::AppTelemetry> {
  ZuDerive(TelKey, (ZuTuple<ZuCSpan, ZuCSpan, uint64_t>));
  // Source owns these immutable strings and outlives the item and GTK row.
  ZuCSpan	publisher_;
  ZuCSpan	device_;
  uint64_t	generation_ = 0;
  template <unsigned I> static const char *keyName() {
    if constexpr (I == 0) return "Publisher";
    if constexpr (I == 1) return "Device";
    if constexpr (I == 2) return "Generation";
    return nullptr;
  }

  void initTelKey(ZuCSpan publisher, ZuCSpan device, uint64_t generation) {
    publisher_ = publisher;
    device_ = device;
    generation_ = generation;
  }
  TelKey telKey(const Ztc::AppTelemetry &) const {
    return {publisher_, device_, generation_};
  }
  template <unsigned I, typename S>
  void printKey(S &s, const Ztc::AppTelemetry &data) const {
    if constexpr (I == 2) {
      if (hasValue(generation_))
	s << ZuBoxed(generation_).template fmt<ZtFmt::Comma<>>();
    } else if constexpr (I < TelKey::N) s << telKey(data).template p<I>();
  }
  static int rag(const Ztc::AppTelemetry &data) {
    return data.rag;
  }
};
// A sampled value is comparable only within one subscription interval stream.
struct Rate {
  uint64_t time = 0;
  uint64_t value = 0;
  double perSec = NAN;

  template <typename T>
  void observe(uint64_t ns, T sample, bool cumulative, bool cached = false) {
    if (!ns || !hasValue(ns) || !hasValue(sample)) { *this = {}; return; }
    uint64_t current = sample;
    if (ns <= time) {
      if (cached) perSec = NAN;
      return;
    }
    perSec = NAN;
    if (time && (!cumulative || current >= value)) {
      double change = current >= value ? double(current - value) : -double(value - current);
      perSec = change * 1.0e9 / double(ns - time);
    }
    value = current;
    time = ns;
  }
};

template <typename Data_> struct Item_ : public Item__<Data_> {
  using Base = Item__<Data_>;
  using Data = Data_;
  using TelKey = Base::TelKey;

  Data			value;
  void			*gtkRow_ = nullptr;
  uint64_t		seenSub = 0;
  uint64_t		capture = 0;
  uint64_t		rateSub = 0;
  Rate			rates[4];
  bool			heapMember = false;
  bool			observed = false;
  bool			zombie = false;

  Item_() = default;
  Item_(Zfb::View<Data> fbo) : value{Zfb::handler<Data>(fbo).ctor()} { }

  Item_(const Item_ &) = delete;
  Item_ &operator =(const Item_ &) = delete;
  Item_(Item_ &&) = delete;
  Item_ &operator =(Item_ &&) = delete;

  template <typename T>
  T *gtkRow() const { return static_cast<T *>(gtkRow_); }
  template <typename T>
  void gtkRow(T *node) { gtkRow_ = node; }

  void resetRates() {
    capture = rateSub = 0;
    for (auto &rate : rates) rate = {};
  }
  void observe(uint64_t ns, uint64_t sub) {
    if (rateSub != sub) resetRates();
    rateSub = sub;
    capture = ns;
    observed = true;
    if constexpr (ZuIsSame<Data, Ztc::LinkTelemetry>{}) {
      auto time = value.trafficMeasured ? ns : 0;
      rates[0].observe(time, value.rxCalls, true);
      rates[1].observe(time, value.rxBytes, true);
      rates[2].observe(time, value.txCalls, true);
      rates[3].observe(time, value.txBytes, true);
    } else if constexpr (ZuIsSame<Data, Ztc::DBTelemetry>{}) {
      auto time = value.sizeBasis ? (value.sizeTime ? value.sizeTime : ns) : 0;
      rates[0].observe(time, value.sizeBytes, false, value.sizeTime != 0);
    } else if constexpr (ZuIsSame<Data, Ztc::DBTableTelemetry>{}) {
      rates[0].observe(ns, value.cacheMisses, true);
    } else if constexpr (ZuIsSame<Data, Ztc::HashTelemetry>{}) {
      rates[0].observe(ns, value.count, false);
    } else if constexpr (ZuIsSame<Data, Ztc::QueueTelemetry>{}) {
      auto time = value.occupancyUnit ? (value.occupancyNs ? value.occupancyNs : ns) : 0;
      rates[0].observe(time, value.count, false, value.occupancyNs != 0);
      rates[1].observe(value.departureUnit ? ns : 0,
	value.departureUnit == Ztc::QueueUnit::Bytes ? value.outBytes : value.outCount, true);
      rates[2].observe(value.fullMeasured ? ns : 0, value.full, true);
    }
  }

  void update(Zfb::View<Data> fbo) {
    auto decode = Zfb::handler<Data>(fbo);
    if constexpr (ZuIsSame<Data, Ztc::QueueTelemetry>{}) {
      auto occupancyUnit = value.occupancyUnit;
      auto departureUnit = value.departureUnit;
      decode.update(value);
      if (value.occupancyUnit != occupancyUnit) rates[0] = {};
      if (value.departureUnit != departureUnit) rates[1] = {};
    } else if constexpr (ZuIsSame<Data, Ztc::DBTelemetry>{}) {
      auto basis = value.sizeBasis;
      decode.update(value);
      if (value.sizeBasis != basis) rates[0] = {};
    } else decode.update(value);
  }

  TelKey telKey() const { return Base::telKey(value); }
  template <unsigned I, typename S>
  void printKey(S &s) const { Base::template printKey<I>(s, value); }
  int rag() const { return Base::rag(value); }
};

template <typename T>
struct SingletonItem : public ZmHeap<SingletonItem<T>>, public Item_<T> {
friend inline ZuStringT<"ZDash.Singleton"> ZmHeapID(SingletonItem *);

  using Item_<T>::Item_;
};

template <typename T>
static T::TelKey itemKey(const T &v) { return v.telKey(); }
ZmRBTreeDeriveT((T), ItemTree_, Item_<T>,
  (ZmRBTreeNode<Item_<T>,
    ZmRBTreeKey<ZDash::Telemetry::itemKey<Item_<T>>,
      ZmRBTreeUnique<true,
	ZmRBTreeLock<ZmNoLock,
	  ZmRBTreeHeapID<"ZDash.ItemTree">>>>>));
template <typename T>
class ItemTree : public ItemTree_<T> {
public:
  using Node = ItemTree_<T>::Node;
  void add(Node *node) { this->addNode(node); }
  Node *lookup(Zfb::View<T> fbo) const {
    return this->findPtr(ZuStructKey(fbo));
  }
};
template <typename T> class ItemSingleton {
  ItemSingleton(const ItemSingleton &) = delete;
  ItemSingleton &operator =(const ItemSingleton &) = delete;
  ItemSingleton(ItemSingleton &&) = delete;
  ItemSingleton &operator =(ItemSingleton &&) = delete;
public:
  using Node = SingletonItem<T>;
  ItemSingleton() = default;
  ~ItemSingleton() { if (m_node) delete m_node; }
  Node *lookup(Zfb::View<T>) const { return m_node; }
  Node *get() const { return m_node; }
  void add(Node *node) { if (m_node) delete m_node; m_node = node; }
private:
  Node	*m_node = nullptr;
};
struct AlertArray {
  using T = Ztc::AlertTelemetry;
  using Node = T;
  using Data = ZtArray<T, ZtArrayHeapID<"ZDash.Alert">>;
  Data	data;

  AlertArray(const AlertArray &) = delete;
  AlertArray &operator =(const AlertArray &) = delete;
  AlertArray(AlertArray &&) = delete;
  AlertArray &operator =(AlertArray &&) = delete;
  AlertArray() = default;
  ~AlertArray() = default;
};

template <typename U> struct Container_ { // default
  using T = ItemTree<U>;
};
template <> struct Container_<Ztc::AppTelemetry> {
  using T = ItemSingleton<Ztc::AppTelemetry>;
};
template <> struct Container_<Ztc::AlertTelemetry> {
  using T = AlertArray;
};
template <typename U>
using Container = Container_<U>::T;

using ContainerTL = ZuTypeMap<Container, TypeList>;
using Containers = ZuTypeApply<ZuTuple, ContainerTL>;

template <typename T> using Item = Container<T>::Node;
} // Telemetry

namespace GtkTree {

ZuDerive(ValueString, (ZtString<ZtStringHeapID<"ZDash.Value">>));
template <typename Impl, typename Item>
struct Row {
  Item	*item = nullptr;

  auto impl() const { return static_cast<const Impl *>(this); }
  auto impl() { return static_cast<Impl *>(this); }

  Row() = default;
  Row(Item *item_) : item{item_} { init_(); }
  void init(Item *item_) { item = item_; init_(); }
  void init_() { item->gtkRow(impl()); }

  using TelKey = Item::TelKey;
  template <unsigned I> static const char *keyName() {
    return Item::template keyName<I>();
  }
  template <unsigned I, typename S>
  void printKey(S &s) const { item->template printKey<I>(s); }
  TelKey telKey() const { return item->telKey(); }
  int rag() const { return item->rag(); }
  int cmp(const Impl &v) const {
    return item->telKey().cmp(v.telKey());
  }
};

template <unsigned Depth, typename Item> struct Leaf;
template <unsigned Depth, typename Item>
struct Leaf : public ZmHeap<Leaf<Depth, Item>>,
    public Row<Leaf<Depth, Item>, Item>,
    public ZGtk::TreeHierarchy::Leaf<Leaf<Depth, Item>, Depth> {
friend inline ZuStringT<"ZDash.Leaf"> ZmHeapID(Leaf *);

  Leaf() = default;
  Leaf(Item *item) : Row<Leaf<Depth, Item>, Item>{item} { }
  using Row<Leaf<Depth, Item>, Item>::cmp;
};

template <unsigned Depth, typename Item, typename Child> struct Parent;
template <unsigned Depth, typename Item, typename Child>
struct Parent : public ZmHeap<Parent<Depth, Item, Child>>,
    public Row<Parent<Depth, Item, Child>, Item>,
    public ZGtk::TreeHierarchy::Parent<
      Parent<Depth, Item, Child>, Depth, Child> {
friend inline ZuStringT<"ZDash.Parent"> ZmHeapID(Parent *);

  Parent() = default;
  Parent(Item *item) : Row<Parent<Depth, Item, Child>, Item>{item} { }
  using Row<Parent<Depth, Item, Child>, Item>::cmp;
  using Base = ZGtk::TreeHierarchy::Parent<Parent<Depth, Item, Child>, Depth, Child>;
  using Base::add;
  using Base::del;
};

template <unsigned Depth, typename Item, typename Tuple> struct Branch;
template <unsigned Depth, typename Item, typename Tuple>
struct Branch : public ZmHeap<Branch<Depth, Item, Tuple>>,
    public Row<Branch<Depth, Item, Tuple>, Item>,
    public ZGtk::TreeHierarchy::Branch<
      Branch<Depth, Item, Tuple>, Depth, Tuple> {
friend inline ZuStringT<"ZDash.Branch"> ZmHeapID(Branch *);

  Branch() = default;
  Branch(Item *item) : Row<Branch<Depth, Item, Tuple>, Item>{item} { }
  using Row<Branch<Depth, Item, Tuple>, Item>::cmp;
  using Base = ZGtk::TreeHierarchy::Branch<Branch<Depth, Item, Tuple>, Depth, Tuple>;
  using Base::add;
  using Base::del;
};

template <typename Impl>
struct BranchChild {
  ZuDerive(TelKey, (ZuTuple<const char *>));
  template <unsigned I> static const char *keyName() {
    if constexpr (I < Impl::Fields::N)
      return ZuType<I, typename Impl::Fields>::id();
    return nullptr;
  }
  template <unsigned I, typename S>
  static void printKey(S &s) {
    if constexpr (!I) s << Impl::telKey().template p<0>();
    else if constexpr (I < Impl::Fields::N)
      s << ZuType<I, typename Impl::Fields>::id();
  }
  static int rag() { return Ztc::RAG::Off; }
};

template <typename T> using TelItem = Telemetry::Item<T>;

using Heap = Leaf<4, TelItem<Ztc::HeapTelemetry>>;
using HashTbl = Leaf<4, TelItem<Ztc::HashTelemetry>>;
using Thread = Leaf<3, TelItem<Ztc::ThreadTelemetry>>;
using Mx = Leaf<3, TelItem<Ztc::MxTelemetry>>;
using Queue = Leaf<3, TelItem<Ztc::QueueTelemetry>>;
using Pool = Leaf<3, TelItem<Ztc::PoolTelemetry>>;
using Link = Leaf<4, TelItem<Ztc::LinkTelemetry>>;
using Engine = Parent<3, TelItem<Ztc::HubTelemetry>, Link>;
using DBHost = Leaf<5, TelItem<Ztc::DBHostTelemetry>>;
using DBTable = Leaf<5, TelItem<Ztc::DBTableTelemetry>>;

// DB hosts
struct DBHosts : public BranchChild<DBHosts> {
  using Fields = Telemetry::KeyFields<Ztc::DBHostTelemetry>;
  static auto telKey() { return TelKey{"hosts"}; }
};
using DBHostParent = Parent<4, DBHosts, DBHost>;
// DBTables
struct DBTables : public BranchChild<DBTables> {
  using Fields = Telemetry::KeyFields<Ztc::DBTableTelemetry>;
  static auto telKey() { return TelKey{"tables"}; }
};
using DBTableParent = Parent<4, DBTables, DBTable>;

// heaps
struct HeapIDParent;
struct HeapIDParent : public ZmHeap<HeapIDParent>,
    public ZGtk::TreeHierarchy::Parent<HeapIDParent, 3, Heap> {
friend inline ZuStringT<"ZDash.HeapID"> ZmHeapID(HeapIDParent *);
  ZuID		id;
  uint64_t	allocated = 0;
  uint64_t	fallback = 0;
  uint64_t	peak = 0;
  Telemetry::Rate growth;
  Telemetry::Rate activity;
  int		health = Ztc::RAG::Off;
  bool		complete = false;
  HeapIDParent(const ZuID &id_) : id{id_} { }
  using TelKey = ZuTuple<ZuCSpan>;
  TelKey telKey() const { return {id}; }
  template <unsigned I> static const char *keyName() {
    if constexpr (!I)
      return ZuType<0, Telemetry::KeyFields<Ztc::HeapTelemetry>>::id();
    return nullptr;
  }
  template <unsigned I, typename S> void printKey(S &s) const {
    if constexpr (!I) s << id;
  }
  int rag() const { return health; }
  int cmp(const HeapIDParent &other) const { return id.cmp(other.id); }
};

struct Heaps : public BranchChild<Heaps> {
  using Fields = ZuTypeTail<1, Telemetry::KeyFields<Ztc::HeapTelemetry>>;
  static auto telKey() { return TelKey{"heaps"}; }
};
using HeapParent = Parent<2, Heaps, HeapIDParent>;
// hashTbls
struct HashGroup : public ZmHeap<HashGroup>,
    public ZGtk::TreeHierarchy::Parent<HashGroup, 3, HashTbl> {
friend inline ZuStringT<"ZDash.HashGroup"> ZmHeapID(HashGroup *);
  ZuID		id;
  uint64_t	logicalID;
  uint64_t	addr;
  uint64_t	count = 0;
  uint64_t	resizes = 0;
  double	growth = NAN;
  int		health = Ztc::RAG::Off;
  bool		complete = false;
  bool		hasCount = false;

  HashGroup(const Ztc::HashTelemetry &d) :
    id{d.id}, logicalID{d.logicalID}, addr{d.logicalID ? 0 : d.addr} { }
  auto telKey() const { return ZuTuple{logicalID, logicalID ? ZuCSpan{} : ZuCSpan{id}, addr}; }
  int cmp(const HashGroup &other) const { return telKey().cmp(other.telKey()); }
  int rag() const { return health; }
  void finish(bool full) {
    complete = full;
    health = Ztc::RAG::Off;
    resizes = count = 0;
    growth = NAN;
    hasCount = false;
    for (unsigned i = 0; i < nChildren(); ++i)
      child(i, [this](auto index) {
	int rag = index->rag();
	if (rag && (!health || rag < health)) health = rag;
	auto &d = index->item->value;
	resizes += d.resized;
	if (d.primary || !d.logicalID) {
	  id = d.id;
	  hasCount = true;
	  count = d.count;
	  growth = index->item->rates[0].perSec;
	}
      });
  }
  template <unsigned I, typename S> void printKey(S &s) const {
    if constexpr (!I) s << id;
  }
};
struct HashTbls : public BranchChild<HashTbls> {
  using Fields = Telemetry::KeyFields<Ztc::HashTelemetry>;
  static auto telKey() { return TelKey{"hashTbls"}; }
};
using HashTblParent = Parent<2, HashTbls, HashGroup>;
// threads
struct Threads : public BranchChild<Threads> {
  using Fields = Telemetry::KeyFields<Ztc::ThreadTelemetry>;
  static auto telKey() { return TelKey{"threads"}; }
};
using ThreadParent = Parent<2, Threads, Thread>;
// multiplexers
struct Mxs : public BranchChild<Mxs> {
  using Fields = Telemetry::KeyFields<Ztc::MxTelemetry>;
  static auto telKey() { return TelKey{"multiplexers"}; }
};
using MxParent = Parent<2, Mxs, Mx>;
// queues
struct Queues : public BranchChild<Queues> {
  using Fields = Telemetry::KeyFields<Ztc::QueueTelemetry>;
  static auto telKey() { return TelKey{"queues"}; }
};
using QueueParent = Parent<2, Queues, Queue>;
struct Pools : public BranchChild<Pools> {
  using Fields = Telemetry::KeyFields<Ztc::PoolTelemetry>;
  static auto telKey() { return TelKey{"pools"}; }
};
using PoolParent = Parent<2, Pools, Pool>;
// engines
struct Engines : public BranchChild<Engines> {
  using Fields = Telemetry::KeyFields<Ztc::HubTelemetry>;
  static auto telKey() { return TelKey{"engines"}; }
};
using EngineParent = Parent<2, Engines, Engine>;

// db
ZuDeclTuple(DBTuple,
    (DBHostParent, hosts),
    (DBTableParent, tables));
using DB = Branch<3, TelItem<Ztc::DBTelemetry>, DBTuple>;
struct DBs : public BranchChild<DBs> {
  using Fields = Telemetry::KeyFields<Ztc::DBTelemetry>;
  static auto telKey() { return TelKey{"databases"}; }
};
using DBParent = Parent<2, DBs, DB>;
// applications
ZuDeclTuple(AppTuple,
    (HeapParent, heaps),
    (HashTblParent, hashTbls),
    (ThreadParent, threads),
    (MxParent, mxs),
    (QueueParent, queues),
    (PoolParent, pools),
    (EngineParent, engines),
    (DBParent, dbs));
using App = Branch<1, TelItem<Ztc::AppTelemetry>, AppTuple>;

struct Root : public ZGtk::TreeHierarchy::Parent<Root, 0, App> { };

// map telemetry items to corresponding tree nodes
using RowTypes = ZuTypeList<
  Heap, HashTbl, Thread, Mx, Queue, Engine, Link,
  DBTable, DBHost, DB, App, void, Pool>;
ZuAssert(RowTypes::N == Telemetry::TypeList::N);
template <typename Item>
auto row(Item *item) {
  using T = ZuType<
    ZuTypeIndex<typename Item::Data, Telemetry::TypeList>{}, RowTypes>;
  return item->template gtkRow<T>();
}

enum { Depth = 6 };

// (*) - branch
using Iter = ZuUnion<
  // Root *,
  App *,		// [app]

  // app children
  HeapParent *,	// app->heaps (*)
  HashTblParent *,	// app->hashTbls (*)
  ThreadParent *,	// app->threads (*)
  MxParent *,		// app->mxs (*)
  QueueParent *,	// app->queues (*)
  PoolParent *,	// app->pools (*)
  EngineParent *,	// app->engines (*)
  DBParent *,		// app->dbs (*)

  // app grandchildren
  HeapIDParent *,	// app->heaps->[ID]
  Heap *,		// app->heaps->ID->[arena]
  HashGroup *,		// app->hashTbls->[table]
  HashTbl *,		// app->hashTbls->[table]->[index]
  Thread *,		// app->threads->[thread]
  Mx *,		// app->mxs->[mx]
  Queue *,		// app->queues->[queue]
  Pool *,		// app->pools->[pool]
  Engine *,		// app->engines->[engine]

  // app great-grandchildren
  Link *,		// app->engines->engine->[link]

  DB *,		// app->dbs->[db] (*)

  // DB children
  DBHostParent *,	// app->dbs->db->hosts (*)
  DBTableParent *,	// app->dbs->db->tables (*)

  // DB grandchildren
  DBHost *,		// app->dbs->db->hosts->[host]
  DBTable *>;		// app->dbs->db->tables->[table]

struct SourceInfo {
  ZuCSpan publisher;
  ZuCSpan device;
  uint64_t generation;
};
ZfStruct(, (SourceInfo),
  (publisher,,		String),
  (device,,		String),
  (generation,,		UInt64));

class Model : public ZGtk::TreeHierarchy::Model<Model, Iter, Depth> {
  using Base = ZGtk::TreeHierarchy::Model<Model, Iter, Depth>;
public:
  // parent() - child->parent type map

  template <
    typename T,
    ZuIfT<
      (ZuIsSame<T, App>{}) ||
      (ZuIsSame<T, HeapParent>{} || ZuIsSame<T, HashTblParent>{} || ZuIsSame<T,
	ThreadParent>{} || ZuIsSame<T, MxParent>{} || ZuIsSame<T, QueueParent>{} ||
	ZuIsSame<T, PoolParent>{} || ZuIsSame<T, EngineParent>{} || ZuIsSame<T, DBParent>{}) ||
      (ZuIsSame<T, DB>{}) ||
      (ZuIsSame<T, Heap>{}) ||
      (ZuIsSame<T, HeapIDParent>{}) ||
      (ZuIsSame<T, HashTbl>{} || ZuIsSame<T, HashGroup>{}) ||
      (ZuIsSame<T, Thread>{}) ||
      (ZuIsSame<T, Mx>{}) ||
      (ZuIsSame<T, Queue>{}) ||
      (ZuIsSame<T, Pool>{}) ||
      (ZuIsSame<T, Engine>{}) ||
      (ZuIsSame<T, Link>{}) ||
      (ZuIsSame<T, DBHostParent>{} || ZuIsSame<T, DBTableParent>{}) ||
      (ZuIsSame<T, DBHost>{}) ||
      (ZuIsSame<T, DBTable>{}), int> = 0>
  static auto *parent(void *ptr) {
    if constexpr (ZuIsSame<T, App>{}) {
      return static_cast<Root *>(ptr);
    } else if constexpr (ZuIsSame<T, HeapParent>{} || ZuIsSame<T, HashTblParent>{} ||
      ZuIsSame<T, ThreadParent>{} || ZuIsSame<T, MxParent>{} || ZuIsSame<T,
      QueueParent>{} || ZuIsSame<T, PoolParent>{} || ZuIsSame<T, EngineParent>{} ||
      ZuIsSame<T, DBParent>{}) {
      return static_cast<App *>(ptr);
    } else if constexpr (ZuIsSame<T, DB>{}) {
      return static_cast<DBParent *>(ptr);
    } else if constexpr (ZuIsSame<T, HeapIDParent>{}) {
      return static_cast<HeapParent *>(ptr);
    } else if constexpr (ZuIsSame<T, Heap>{}) {
      return static_cast<HeapIDParent *>(ptr);
    } else if constexpr (ZuIsSame<T, HashGroup>{}) {
      return static_cast<HashTblParent *>(ptr);
    } else if constexpr (ZuIsSame<T, HashTbl>{}) {
      return static_cast<HashGroup *>(ptr);
    } else if constexpr (ZuIsSame<T, Thread>{}) {
      return static_cast<ThreadParent *>(ptr);
    } else if constexpr (ZuIsSame<T, Mx>{}) {
      return static_cast<MxParent *>(ptr);
    } else if constexpr (ZuIsSame<T, Queue>{}) {
      return static_cast<QueueParent *>(ptr);
    } else if constexpr (ZuIsSame<T, Pool>{}) {
      return static_cast<PoolParent *>(ptr);
    } else if constexpr (ZuIsSame<T, Engine>{}) {
      return static_cast<EngineParent *>(ptr);
    } else if constexpr (ZuIsSame<T, Link>{}) {
      return static_cast<Engine *>(ptr);
    } else if constexpr (ZuIsSame<T, DBHostParent>{} || ZuIsSame<T, DBTableParent>{}) {
      return static_cast<DB *>(ptr);
    } else if constexpr (ZuIsSame<T, DBHost>{}) {
      return static_cast<DBHostParent *>(ptr);
    } else {
      return static_cast<DBTableParent *>(ptr);
    }
  }


  // Include every key component; metadata determines the view's width.
  enum { NIDCols = ZuUnroll::all<Telemetry::TypeList>(0U,
    []<typename T>(unsigned n) {
      unsigned k = Telemetry::Item__<T>::TelKey::N;
      return n > k ? n : k;
    }), RAGCol = 0, IDCol0, IDCol1, NCols = IDCol0 + NIDCols };

  static Model *ctor() {
    auto model = Base::ctor();
    // Release GObject's notification data as well as the C++ tree members.
    G_OBJECT_GET_CLASS(model)->finalize = [](GObject *object) {
      auto parent = G_OBJECT_CLASS(
	g_type_class_peek_parent(G_OBJECT_GET_CLASS(object)));
      reinterpret_cast<Model *>(object)->~Model();
      parent->finalize(object);
    };
    return model;
  }

  // root()
  Root *root() { return &m_root; }

  gint get_n_columns() { return NCols; }
  GType get_column_type(gint i) {
    if (i == RAGCol) return G_TYPE_INT;
    if (i >= IDCol0 && i < NCols) return G_TYPE_STRING;
    return G_TYPE_NONE;
  }
  template <typename T>
  void value(const T *ptr, gint i, ZGtk::Value *v) {
    if (i == RAGCol) {
      v->init(G_TYPE_INT);
      v->set_int(ptr->rag());
      return;
    }
    if (i < IDCol0 || i >= NCols) return;
    m_value.length(0);
    ZuSwitch::dispatch<NIDCols>(i - IDCol0, [this, ptr](auto k) {
      ptr->template printKey<k>(m_value);
    });
    v->init(G_TYPE_STRING);
    // The view consumes this value before the next text-column read.
    v->set_static_string(m_value);
  }

  template <typename Fn>
  void fields(GtkTreeIter *iter, Fn fn) {
    reinterpret_cast<Iter *>(iter)->cdispatch([&fn](auto, auto ptr) {
      using Row = ZuDecay<decltype(*ptr)>;
      if constexpr (ZuTypeIn<Row, RowTypes>{}) {
	using T = ZuDecay<decltype(*ptr->item)>;
	if constexpr (ZuIsSame<Row, App>{}) {
	  SourceInfo source{ptr->item->publisher_, ptr->item->device_, ptr->item->generation_};
	  ZuUnroll::all<ZuActiveFields<SourceInfo>>([&fn, &source]<typename Field>() {
	    fn(Field{}, source);
	  });
	}
	using Fields = ZuTypeGrep<ZfStructPrint::Print_Filter,
	  ZuActiveFields<typename T::Data>>;
	ZuUnroll::all<Fields>([&fn, ptr]<typename Field>() {
	  fn(Field{}, ptr->item->value);
	});
      }
    });
  }
  static const void *identity(GtkTreeIter *iter) {
    return reinterpret_cast<Iter *>(iter)->cdispatch(
      [](auto, auto ptr) -> const void * { return ptr; });
  }

  static void initIter(GtkTreeIter &iter, unsigned type, void *key) {
    ZuSwitch::dispatch<Iter::N>(type, [&iter, key](auto i) {
      new (&iter) Iter{static_cast<typename Iter::template Type<i>>(key)};
    });
  }

private:
  Root		m_root;		// root of tree
  ValueString	m_value;	// GTK-owned reusable formatting buffer
};

// A flat view of the selected live object, formatted on demand on GTK.
// The row reference follows sorted insertions and invalidates on retirement.
class Details : public ZGtk::TreeModel<Details> {
  using Base = ZGtk::TreeModel<Details>;
public:
  ~Details() { if (m_row) gtk_tree_row_reference_free(m_row); }
  static Details *ctor() {
    auto model = Base::ctor();
    G_OBJECT_GET_CLASS(model)->finalize = [](GObject *object) {
      auto parent = G_OBJECT_CLASS(
	g_type_class_peek_parent(G_OBJECT_GET_CLASS(object)));
      reinterpret_cast<Details *>(object)->~Details();
      parent->finalize(object);
    };
    return model;
  }
  void init(Model *source, GtkTreeView *view) {
    m_source = source;
    auto context = gtk_widget_get_style_context(GTK_WIDGET(view));
    if (!gtk_style_context_lookup_color(context, "theme_fg_color", &m_stripe))
      gtk_style_context_get_color(context, GTK_STATE_FLAG_NORMAL, &m_stripe);
    m_stripe.alpha = 0.06;
    for (unsigned i = 0; i < 2; ++i) {
      auto cell = gtk_cell_renderer_text_new();
      auto col = gtk_tree_view_column_new_with_attributes(
	gettext(i ? "Value" : "Field"), cell, "text", i, nullptr);
      if (i) gtk_tree_view_column_add_attribute(col, cell, "xalign", 2);
      gtk_tree_view_column_set_cell_data_func(col, cell, [](
	  GtkTreeViewColumn *col, GtkCellRenderer *cell, GtkTreeModel *model,
	  GtkTreeIter *iter, gpointer p) {
	auto self = static_cast<Details *>(p);
	const char *foreground = nullptr;
	if (g_object_get_data(G_OBJECT(col), "zdash-details-value") && self->m_color) {
	  GtkTreeIter object{};
	  if (self->selected(&object)) {
	    ZGtk::Value key;
	    gtk_tree_model_get_value(model, iter, 0, &key);
	    foreground = self->m_color(object, key.get_string());
	  }
	}
	g_object_set(cell, "background-rgba",
	  (iter->stamp & 1) ? nullptr : &self->m_stripe, "foreground", foreground, nullptr);
      }, this, nullptr);
      if (i) g_object_set_data(G_OBJECT(col), "zdash-details-value", GINT_TO_POINTER(1));
      gtk_tree_view_column_set_resizable(col, true);
      gtk_tree_view_column_set_expand(col, i);
      gtk_tree_view_append_column(view, col);
    }
    gtk_tree_view_set_model(view, GTK_TREE_MODEL(this));
    g_signal_connect(source, "row-changed", G_CALLBACK(+[](
	GtkTreeModel *, GtkTreePath *, GtkTreeIter *iter, gpointer p) {
      auto self = static_cast<Details *>(p);
      if (Model::identity(iter) == self->m_identity) self->m_dirty = true;
    }), this);
    g_signal_connect(source, "row-deleted", G_CALLBACK(+[](
	GtkTreeModel *, GtkTreePath *, gpointer p) {
      static_cast<Details *>(p)->m_dirty = true;
    }), this);
  }
  const void *identity() const { return m_identity; }
  bool object(GtkTreeIter *iter) { return selected(iter); }
  using DisplayFn = unsigned (*)(
    GtkTreeIter &, ZuCSpan, unsigned, const char *&, ValueString &, bool &);
  void display(DisplayFn fn) { m_display = fn; }
  void decorate(ZmFn<const char *(GtkTreeIter, ZuCSpan)> fn) { m_color = ZuMv(fn); }
  void select(GtkTreePath *path) {
    GtkTreeIter object{};
    bool found = path && gtk_tree_model_get_iter(GTK_TREE_MODEL(m_source), &object, path);
    if (found && m_identity == Model::identity(&object) &&
	m_row && gtk_tree_row_reference_valid(m_row)) return;
    // Delete from the tail after mutating the row count.
    while (m_count) {
      auto index = --m_count;
      auto p = gtk_tree_path_new_from_indices(index, -1);
      gtk_tree_model_row_deleted(GTK_TREE_MODEL(this), p);
      gtk_tree_path_free(p);
    }
    if (m_row) gtk_tree_row_reference_free(m_row);
    m_row = path ? gtk_tree_row_reference_new(GTK_TREE_MODEL(m_source), path) : nullptr;
    m_identity = nullptr;
    if (!found) return;
    m_selected = object;
    m_identity = Model::identity(&object);
    unsigned count = 0;
    m_source->fields(&object, [&count](auto, const auto &) { ++count; });
    const char *name = nullptr;
    ValueString text;
    bool numeric = false;
    count += m_display(object, {}, UINT_MAX, name, text, numeric);
    m_detailCount = count;
    for (unsigned i = 0; i < count; ++i) {
      ++m_count;
      GtkTreeIter iter;
      iter_nth_child(&iter, nullptr, i);
      auto p = get_path(&iter);
      gtk_tree_model_row_inserted(GTK_TREE_MODEL(this), p, &iter);
      gtk_tree_path_free(p);
    }
    m_dirty = false;
  }
  void refresh() {
    if (!m_dirty) return;
    m_dirty = false;
    GtkTreeIter object;
    if (!selected(&object)) { select(nullptr); return; }
    for (int i = 0; i < m_count; ++i) {
      GtkTreeIter iter;
      iter_nth_child(&iter, nullptr, i);
      auto path = get_path(&iter);
      gtk_tree_model_row_changed(GTK_TREE_MODEL(this), path, &iter);
      gtk_tree_path_free(path);
    }
  }
  GtkTreeModelFlags get_flags() { return GTK_TREE_MODEL_LIST_ONLY; }
  gint get_n_columns() { return 3; }
  GType get_column_type(gint i) { return i == 2 ? G_TYPE_FLOAT : G_TYPE_STRING; }
  gboolean get_iter(GtkTreeIter *iter, GtkTreePath *path) {
    return gtk_tree_path_get_depth(path) == 1 &&
      iter_nth_child(iter, nullptr, gtk_tree_path_get_indices(path)[0]);
  }
  GtkTreePath *get_path(GtkTreeIter *iter) {
    return gtk_tree_path_new_from_indices(iter->stamp - 1, -1);
  }
  void get_value(GtkTreeIter *iter, gint col, ZGtk::Value *value) {
    value->init(get_column_type(col));
    if (col == 2) value->set_float(0);
    else value->set_static_string("");
    GtkTreeIter object;
    if (!selected(&object)) return;
    auto target = unsigned(iter->stamp - 1);
    unsigned index = 0;

    bool found = false;
    m_source->fields(&object, [this, &object, target, col, value, &index, &found](
	auto field, const auto &data) {
      using Field = decltype(field);
      using ID = ZuStringT<Field::id()>;
      if constexpr (ZuIsSame<ID, ZuStringT<"rag">>{}) {
	// Raw telemetry fields and dashboard measurements precede health.
	if (target + 1 != m_detailCount) return;
      } else if (index++ != target) return;
      found = true;
      if (!col) {
	if constexpr (ZuIsSame<ID, ZuStringT<"occupancyUnit">>{})
	  value->set_static_string("depthUnit");
	else if constexpr (ZuIsSame<ID, ZuStringT<"departureUnit">>{})
	  value->set_static_string("drainUnit");
	else value->set_static_string(Field::id());
	return;
      }
      const auto &raw = Field::get(data);
      if (col == 1 && !Telemetry::hasValue(raw)) return;
      m_value.length(0);
      bool aligned = false;
      const char *name = nullptr;
      if (m_display(object, Field::id(), UINT_MAX, name, m_value, aligned)) {
	if (col == 2) value->set_float(aligned ? 1 : 0);
	else value->set_static_string(m_value);
	return;
      }
      if (col == 2) {
	constexpr bool numeric = Field::Code >= ZfFieldTC::Int8 &&
	  Field::Code <= ZfFieldTC::Decimal &&
	  !ZuFieldProp::HasEnum<typename Field::Props>{} &&
	  !ZuFieldProp::HasFlags<typename Field::Props>{};
	value->set_float(numeric ? 1 : 0);
	return;
      }
      if constexpr (Field::Code == ZfFieldTC::String || Field::Code == ZfFieldTC::CString)
	m_value << raw;
      else if constexpr (Field::Code == ZfFieldTC::Bool)
	m_value << (raw ? "true" : "false");
      else
	m_value << CellPrint<Field>{raw};
      value->set_static_string(m_value);
    });
    if (!found && target >= index) {
      const char *name = nullptr;
      bool aligned = false;
      m_value.length(0);
      m_display(object, {}, target - index, name, m_value, aligned);
      if (!col && name) value->set_static_string(name);
      else if (col == 1) value->set_static_string(m_value);
      else if (col == 2) value->set_float(aligned ? 1 : 0);
    }
  }
  gboolean iter_next(GtkTreeIter *iter) { return iter_nth_child(iter, nullptr, iter->stamp); }
  gboolean iter_children(GtkTreeIter *iter, GtkTreeIter *parent) {
    return iter_nth_child(iter, parent, 0);
  }
  gboolean iter_has_child(GtkTreeIter *) { return false; }
  gint iter_n_children(GtkTreeIter *parent) { return parent ? 0 : m_count; }
  gboolean iter_nth_child(GtkTreeIter *iter, GtkTreeIter *parent, gint i) {
    if (parent || i < 0 || i >= m_count) return false;
    *iter = GtkTreeIter{i + 1, nullptr, nullptr, nullptr};
    return true;
  }
  gboolean iter_parent(GtkTreeIter *, GtkTreeIter *) { return false; }
  void ref_node(GtkTreeIter *) { }
  void unref_node(GtkTreeIter *) { }
private:
  bool selected(GtkTreeIter *iter) {
    if (!m_row || !gtk_tree_row_reference_valid(m_row)) return false;
    // Hierarchy iterators persist across sorted insertions; the reference
    // guards their lifetime without allocating a path for every cell read.
    *iter = m_selected;
    return true;
  }
  Model *m_source = nullptr;
  GtkTreeRowReference *m_row = nullptr;
  GtkTreeIter m_selected{};
  const void *m_identity = nullptr;
  int m_count = 0;
  unsigned m_detailCount = 0;
  bool m_dirty = false;
  GdkRGBA m_stripe{};
  DisplayFn m_display = nullptr;
  ZmFn<const char *(GtkTreeIter, ZuCSpan)> m_color;
  ValueString m_value;
};

} // GtkTree

#include "zdash_measurements.hh"
#include "zdash_browser.hh"

struct Source {
  using Containers = Telemetry::Containers;
  String	device;
  String	publisher;
  uint64_t	generation;
  ZuDateTime	startTime;
  bool		connected = true;
  uint64_t	heapCapture = 0;
  uint64_t	heapCompleted = 0;
  uint64_t	hashCapture = 0;
  uint64_t	hashCompleted = 0;
  Containers	telemetry;

  Source(ZuCSpan device_, ZuCSpan publisher_, uint64_t generation_) :
    device{device_}, publisher{publisher_}, generation{generation_} { }
  auto key() const { return ZuFwdTuple(device, publisher); }
};
static auto sourceKey(const Source &source) { return source.key(); }
ZmRBTreeDerive(Sources, Source,
  ZmRBTreeNode<Source, ZmRBTreeKey<sourceKey, ZmRBTreeUnique<true,
    ZmRBTreeLock<ZmNoLock, ZmRBTreeHeapID<"ZDash.Source">>>>>);

// Keep the FlatBuffers payload aligned for its widest scalar. The Ztc
// envelope carries source identity, so no connection pointer crosses threads.
struct alignas(uint64_t) TelHdr {
  unsigned	length;
  Ztc::Group::T	group;
  uint64_t	epoch;

  ZuBSpan data() const {
    return {reinterpret_cast<const uint8_t *>(this + 1), length};
  }
};
static unsigned telSize(const void *ptr) {
  return sizeof(TelHdr) + static_cast<const TelHdr *>(ptr)->length;
}
ZuDerive(TelRing, (ZmRing<ZmRingSizeAxor<telSize>>));

class App : public ZGtk::App {
public:
  using Client = Zws::Client<App, Zhttp::H1TLS>;
  using Link = Client::Link;
  template <typename T> using TelItem = Telemetry::Item<T>;
  using AppItem = TelItem<Ztc::AppTelemetry>;
  using DBItem = TelItem<Ztc::DBTelemetry>;

  bool init(ZiMultiplex *mx, AppCf config, const Zhttp::TLSConfig &tls,
      ZuCSpan token, ModuleSession *module) {
    m_frameAllocator = mx->allocator<Zi::IOBufType::App, ZiIOBuf, 1024, ZiIOBuf_Align,
      ZuStringT<"ZDash.Frame">, FrameMax>();
    m_rxAllocator = mx->allocator<Zi::IOBufType::App, ZiRxQueue::Node, 1024,
      ZiIOBuf_DefltAlign, ZiIOBuf_HeapID, FrameMax>();
    if (!m_frameAllocator || !m_rxAllocator) return false;
    m_module = module;
    m_offline = module && module->offline;
    if (!m_offline && (!Zws::URI::parse(m_uri, config.wssURL).ok() ||
	!m_uri.secure() || !m_uri.host || !m_uri.port ||
	!m_uri.target || !token))
      return false;
    m_sourceDevice = ZuMv(config.deviceID);
    m_sourcePublisher = config.publisherID;
    m_detailFilter = config.filter;
    m_sub.interval = config.interval;
    m_maxSubs = config.maxSubscriptions;
    if (!config.groups.length()) config.groups = Strings(defaultGroups());
    for (auto &name: config.groups) {
      auto group = Ztc::Group::lookup(name);
      if (group > Ztc::Group::DB) return false;
      unsigned bit = 1U << group;
      if (m_groups & bit) return false;
      m_groups |= bit;
    }

    m_queueBytes = config.queueBytes;
    m_alertRows = config.alertRows;
    auto &ring = config.telRing;
    m_telRing.init(ZmRingParams{ring.size()}
	.ll(ring.ll()).spin(ring.spin()).timeout(ring.timeout()));
    if (m_telRing.open(TelRing::Read | TelRing::Write) != Zu::OK)
      return false;
    m_gladePath = ZuMv(config.gtkGlade);
    m_stylePath = ZuMv(config.gtkStyle);
    int64_t refreshRate = int64_t(config.gtkRefresh) * 1000000;
    m_refreshQuantum = ZuTime{ZuTime::Nano{refreshRate >> 1}};
    if (m_refreshQuantum < mx->params().quantum()) {
      m_refreshQuantum = mx->params().quantum();
      m_refreshRate = m_refreshQuantum + m_refreshQuantum;
    } else
      m_refreshRate = ZuTime{ZuTime::Nano{refreshRate}};
    if (config.gtkThread <= TxSID ||
	config.gtkThread > mx->params().nThreads())
      return false;

    i18n("zdash", Zdash_DATADIR);
    m_mx = mx;
    m_gtkThread = config.gtkThread;
    return m_offline || transportInit(mx, tls);
  }

  bool start(ZuCSpan token) {
    attach(m_mx, m_gtkThread);
    m_attached = true;
    m_mx->run([this]() {
      gtkInit_();
      m_executed.post();
    }, m_gtkThread);
    m_executed.wait();
    if (!m_gtkReady) return false;
    if (m_offline) return true;

    if (!m_client.start()) return false;
    m_clientStarted = true;
    linkOpen(token);
    return true;
  }

  // Main-thread lifecycle; GTK and the TLS client survive credential renewal.
  bool transportInit(ZiMultiplex *mx, const Zhttp::TLSConfig &tls) {
    Zws::Config ws;
    ws.maxMessage = FrameMax;
    ws.maxQueuedInput = QueuedInputMax;
    ws.handshakeTimeout = 10;
    ws.closeTimeout = 5;
    ws.pingInterval = 30;
    ws.pongTimeout = 60;
    if (!m_client.init(Zhttp::HubConfig{mx, "rx", "tx"}, tls,
	Zhttp::Destination{m_uri.host, m_uri.port, m_uri.ipv6Literal}, ws))
      return false;
    m_clientInited = true;
    return true;
  }

  void linkOpen(ZuCSpan token) {
    Secret authorization{"Bearer "};
    authorization << token;
    m_link = new Link{&m_client, m_uri, Ztc::Protocol, authorization};
    authorization.null();
    m_client.rxRun([this]() {
      m_closing = false;
      m_link->connect();
    });
  }

  void linkClose() {
    m_client.rxRun([this]() {
      m_closing = true;
      if (m_connected) {
	if (m_subscribed) send(*m_link, m_sub, false);
	stopSubs_();
	m_link->close();
      } else
	m_down.post();
    });
  }

  void transportFinal() {
    if (m_clientStarted) {
      linkClose();
      (void)m_down.timedwait(Zm::now(6));
      ZmSemaphore stopped;
      m_client.stop([&stopped](bool) { stopped.post(); });
      stopped.wait();
      m_clientStarted = false;
    }
    m_link = nullptr;
    if (m_clientInited) {
      m_client.final();
      m_clientInited = false;
    }
  }

  bool renew(ZuCSpan token) {
    linkClose();
    // disconnected follows Codec finalization and the Rx/Tx/Rx drain.
    if (m_down.timedwait(Zm::now(6))) {
      ZiLOG(Error, "zdash", "WebSocket renewal close timed out");
      return false;
    }
    if (failed()) return false;
    linkOpen(token);
    return true;
  }

  void final() {
    if (m_offline && m_attached) {
      ZGtk::App::sched()->run([this]() {
	m_closing = true;
	m_executed.post();
      }, RxSID);
      m_executed.wait();
    }
    transportFinal();
    if (m_attached) {
      // Rx is drained. Cancel the GTK timer, then drain queued callbacks
      // before detaching the GLib integration and releasing model state.
      gtkRun([this]() {
	m_gtkClosing = true;
	ZGtk::App::sched()->del(&m_refreshTimer);
	gtkRun([this]() {
	  detach([this]() {
	    gtkFinal_();
	    m_executed.post();
	  });
	});
      });
      m_executed.wait();
      m_attached = false;
    }
    m_telRing.close();
  }

  void post() { m_done.post(); }
  bool wait(unsigned timeout = 0) {
    if (!timeout) { m_done.wait(); return true; }
    if (!m_done.timedwait(Zm::now(timeout))) return true;
    m_failed = true;
    ZiLOG(Error, "zdash", "session timed out");
    return false;
  }
  bool waitUntil(ZuTime deadline) {
    return !m_done.timedwait(deadline);
  }
  bool failed() const { return m_failed; }

  template <typename L>
  void send(L &link, const Subscription &sub, bool subscribe) {
    // txStream invokes its printer synchronously on Rx; the channel transfers
    // resulting owned output to Tx. Observe bytes before client-side masking.
    link.txStream([this, &sub, subscribe](auto &tx) {
      unsigned head = (tx.headRoom() + Ztc::Builder::Align - 1) &
	~(Ztc::Builder::Align - 1);
      auto frame = requestFrame(sub, subscribe, tx.allocBuf(head), tx.tailRoom());
      if (!frame) return;
      if (m_module && m_module->requested) m_module->requested(frame->cspan());
      tx << ZuMv(frame);
      tx.flush();
    }, Zws::Opcode::Binary);
  }

  template <typename L>
  void connected(L &link, const Zhttp::ConnectedInfo &) {
    if (m_closing) { link.close(); return; }
    m_connected = true;
    send(link, m_sub, true);
    m_subscribed = true;
  }

  template <typename L>
  int reject(L &link, Zws::CloseCode::T code) {
    m_failed = true;
    link.close(code);
    post();
    return -1;
  }

  template <typename L>
  int messageStart(L &link, Zws::Opcode::T opcode) {
    if (opcode != Zws::Opcode::Binary)
      return reject(link, Zws::CloseCode::Unsupported);
    m_frame.clean();
    return 1;
  }

  template <typename L, typename Rx>
  int process(L &link, Rx &rx) {
    auto &message = m_frame;
    unsigned incoming = rx.length();
    if (incoming > FrameMax - message.length()) { return reject(link, Zws::CloseCode::TooLarge); }
    auto alloc = [this]() -> ZmRef<ZiRxQueue::Node> { return m_rxAllocator->allocBuf(); };
    while (rx) {
      if (rx.splice(message,
	[](ZuBSpan span) -> int64_t { return span.length(); },
	alloc, alloc) <= 0)
	{ return reject(link, Zws::CloseCode::TooLarge); }
    }
    return 1;
  }

  template <typename L>
  int messageEnd(L &link) {
    uint64_t remaining = m_frame.length();
    ZmRef<ZiIOBuf> frame;
    auto length = m_frame.extract(
      [&remaining](ZuBSpan span) -> int64_t {
	if (remaining > span.length()) {
	  remaining -= span.length();
	  return 0;
	}
	return remaining;
      }, [this]() -> ZmRef<ZiRxQueue::Node> { return m_rxAllocator->allocBuf(); }, frame);
    auto code = length > 0 ? receive_(frame->cspan(), true) :
      Zws::CloseCode::InvalidData;
    m_frame.clean();
    return code == Zws::CloseCode::Normal ? 1 : reject(link, code);
  }

  Zws::CloseCode::T receive_(ZuBSpan data, bool filter) {
    auto msg = Ztc::msg(data);
    if (!msg) return Zws::CloseCode::InvalidData;
    if (m_closing) return Zws::CloseCode::Normal;
    auto body = Ztc::msgBody(msg);
    auto subID = msg.get<Ztc::ZfField(Msg, subID)>();
    auto device = msg.get<Ztc::ZfField(Msg, deviceID)>();
    auto generation = msg.get<Ztc::ZfField(Msg, agentGen)>();
    auto sub = subID == m_sub.id ? &m_sub :
      m_subs.findPtr(subID);
    if (filter && !sub) {
      // Cancelled routes retain no state; IDs are never reused in a session.
      if (subID > 1 && subID < m_nextSub)
	return Zws::CloseCode::Normal;
      return Zws::CloseCode::InvalidData;
    }
    if (filter && !accepts(*sub, msg))
      return Zws::CloseCode::InvalidData;
    bool inventory = sub == &m_sub;
    switch (body.tag()) {
      case Ztc::Body::Ack:
	if (body.get<Ztc::Body::Ack>()
	  .get<Ztc::ZfField(Ack, status)>() == Ztc::AckStatus::OK) break;
	ZiLOG(Error, "zdash", ([id = subID](auto &s) {
	  s << "subscription rejected id=" << id;
	}));
	if (inventory) return Zws::CloseCode::Policy;
	if (sub && !processTelemetry_(data, sub->group)) return Zws::CloseCode::TooLarge;
	m_subs.del(subID);
	break;
      case Ztc::Body::Error:
	ZiLOG(Error, "zdash", ([id = subID, message = ZeString{
	    body.get<Ztc::Body::Error>().get<Ztc::ZfField(Error, message)>()}](auto &s) {
	  s << "ztchub subscription=" << id << ": " << message;
	}));
	if (inventory) {
	  auto error = body.get<Ztc::Body::Error>();
	  if (error.get<Ztc::ZfField(Error, code)>() != Ztc::HubError::AgentGone ||
	      !device || !generation) return Zws::CloseCode::Policy;
	  retire_(device,
	    error.get<Ztc::ZfField(Error, id)>(), generation, false);
	  if (!processTelemetry_(data)) return Zws::CloseCode::TooLarge;
	} else {
	  if (sub && !processTelemetry_(data, sub->group)) return Zws::CloseCode::TooLarge;
	  m_subs.del(subID);
	}
	break;
      case Ztc::Body::EOS:
	if (sub && !inventory) {
	  auto eos = body.get<Ztc::Body::EOS>();
	  if (eos.get<Ztc::ZfField(EOS, id)>() != sub->publisherID)
	    return Zws::CloseCode::InvalidData;
	  if (!processTelemetry_(data, sub->group)) return Zws::CloseCode::TooLarge;
	}
	break;
      case Ztc::Body::Telemetry: {
	auto tel = body.get<Ztc::Body::Telemetry>();
	auto publisher = tel.get<Ztc::ZfField(Telemetry, id)>();
	if (inventory && ((m_sourceDevice && m_sourceDevice != device) ||
	    (m_sourcePublisher && m_sourcePublisher != publisher))) break;
	if (!processTelemetry_(data)) return Zws::CloseCode::TooLarge;
	if (inventory) {
	  if (tel.get<Ztc::ZfField(Telemetry, value)>().tag() == Ztc::TelemetryBody::AppTelemetry)
	    discover_(device, publisher, generation);
	  else if (tel
	    .get<Ztc::ZfField(Telemetry, value)>().tag() == Ztc::TelemetryBody::Shutdown)
	    retire_(device, publisher, generation);
	}
      } break;
      default: return Zws::CloseCode::Protocol;
    }
    return Zws::CloseCode::Normal;
  }

  void cancel_(RoutedSources::Node *source, bool unsubscribe = true) {
    for (auto id: source->subs) {
      if (auto sub = m_subs.findPtr(id)) {
	if (unsubscribe && m_connected) send(*m_link, *sub, false);
	m_subs.del(id);
      }
    }
    m_routes.del(source->key());
  }
  void retire_(ZuCSpan device, ZuCSpan publisher, uint64_t generation,
      bool unsubscribe = true) {
    auto source = m_routes.findPtr(ZuFwdTuple(device, publisher));
    if (source && source->generation == generation) cancel_(source, unsubscribe);
  }
  void discover_(ZuCSpan device, ZuCSpan publisher, uint64_t generation) {
    auto source = m_routes.findPtr(ZuFwdTuple(device, publisher));
    if (source) {
      if (source->generation >= generation) return;
      cancel_(source);
    }
    unsigned count = 0;
    for (Ztc::Group::T group = 0; group < Ztc::Group::N; ++group)
      if (m_groups & (1U << unsigned(group))) ++count;
    if (m_subs.count_() + count >= m_maxSubs ||
	m_routes.count_() >= m_maxSubs) {
      ZiLOG(Error, "zdash", "detail subscription capacity exhausted");
      return;
    }
    source = new RoutedSources::Node{RoutedSource{
      String{device}, String{publisher}, generation, {}}};
    m_routes.addNode(source);
    for (Ztc::Group::T group = 0; group < Ztc::Group::N; ++group) {
      if (!(m_groups & (1U << unsigned(group)))) continue;
      if (!m_nextSub || m_nextSub == UINT64_MAX) {
	ZiLOG(Error, "zdash", "subscription IDs exhausted");
	cancel_(source);
	return;
      }
      // Each group cancels independently and owns its pooled hash node.
      // Admission above bounds the retained nodes across all sources.
      auto sub = new Subscriptions::Node{Subscription{ // @z{suppress: allocation_in_loop}
	.deviceID = String{device}, .publisherID = ZuID{publisher},
	.filter = m_detailFilter, .id = m_nextSub++,
	.interval = m_sub.interval, .group = group, .generation = generation}};
      m_subs.addNode(sub);
      source->subs.push(sub->val().id);
      if (m_connected) send(*m_link, sub->val(), true);
    }
  }
  void stopSubs_() {
    while (auto source = m_routes.minimumPtr()) cancel_(source);
  }

  template <typename L>
  void connectFailed(L &, bool) {
    m_down.post();
    if (m_closing) return;
    m_failed = true;
    ZiLOG(Error, "zdash", "WebSocket connection failed");
    post();
  }

  template <typename L>
  void disconnected(L &, bool) {
    m_connected = false;
    stopSubs_();
    m_subscribed = false;
    ++m_rxEpoch;
    armRefresh();
    m_down.post();
    if (m_closing) return;
    m_failed = true;
    ZiLOG(Error, "zdash", "WebSocket disconnected");
    post();
  }

  bool processTelemetry_(ZuBSpan msg, Ztc::Group::T group = Ztc::Group::App) {
    if (msg.length() > FrameMax) return false;
    unsigned length = msg.length();
    unsigned size = sizeof(TelHdr) + length;
    if (size > m_telRing.size()) return false;
    if (length + m_telBytes.load_() > m_queueBytes) return false;
    auto slot = m_telRing.tryPush(size);
    if (!slot) return false;
    auto hdr = new (slot) TelHdr{length, group, m_rxEpoch.load_()};
    memcpy(hdr + 1, msg.data(), length);
    m_telBytes += length;
    // Count before publication so a concurrent GTK drain cannot underflow.
    auto pending = m_telCount++;
    m_telRing.push2(size);
    if (!pending) armRefresh();
    return true;
  }

  template <typename ...Args>
  void gtkRun(Args &&...args) {
    ZGtk::App::run(ZuFwd<Args>(args)...);
  }
  void gtkInit_() {
    gtk_init(nullptr, nullptr);

    auto builder = gtk_builder_new();
    GError *e = nullptr;

    if (!gtk_builder_add_from_file(builder, m_gladePath, &e)) {
      if (e) {
	ZiLOG(Error, "zdash", ZeString{e->message});
	g_error_free(e);
      }
      g_object_unref(G_OBJECT(builder));
      m_failed = true;
      post();
      return;
    }

    m_mainWindow = GTK_WINDOW(gtk_builder_get_object(builder, "window"));
    auto browser = GTK_OVERLAY(gtk_builder_get_object(builder, "browser"));
    auto scroll = GTK_SCROLLED_WINDOW(gtk_builder_get_object(builder, "browseScroll"));
    auto rows = GTK_BOX(gtk_builder_get_object(builder, "browseRows"));
    auto details = GTK_TREE_VIEW(gtk_builder_get_object(builder, "details"));
    auto actions = GTK_BOX(gtk_builder_get_object(builder, "detailActions"));
    g_object_unref(G_OBJECT(builder));

    auto header = GTK_HEADER_BAR(gtk_header_bar_new());
    gtk_header_bar_set_title(header, "zdash");
    gtk_header_bar_set_show_close_button(header, true);
    auto sweep = gtk_button_new_from_icon_name(
	"edit-clear-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_name(sweep, "sweep");
    auto label = gettext("Sweep zombie rows");
    gtk_widget_set_tooltip_text(sweep, label);
    atk_object_set_name(gtk_widget_get_accessible(sweep), label);
    g_signal_connect(sweep, "clicked",
	ZGtk::callback([](GtkButton *, gpointer app) {
	  static_cast<App *>(app)->sweep_();
	}), this);
    gtk_header_bar_pack_start(header, sweep);
    gtk_window_set_titlebar(m_mainWindow, GTK_WIDGET(header));
    gtk_widget_show(sweep);
    gtk_widget_show(GTK_WIDGET(header));

    if (m_stylePath) {
      auto file = g_file_new_for_path(m_stylePath);
      auto provider = gtk_css_provider_new();
      g_signal_connect(G_OBJECT(provider), "parsing-error",
	  ZGtk::callback([](
	      GtkCssProvider *, GtkCssSection *,
	      GError *e, gpointer) {
	    ZiLOG(Error, "zdash", ZeString{e->message});
	  }), 0);
      gtk_css_provider_load_from_file(provider, file, nullptr);
      g_object_unref(G_OBJECT(file));
      gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(GTK_WIDGET(browser)),
	  GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
      m_styleProvider = GTK_STYLE_PROVIDER(g_object_ref(provider));
      g_object_unref(G_OBJECT(provider));
    }

    m_gtkModel = GtkTree::Model::ctor();
    m_details = GtkTree::Details::ctor();
    m_details->init(m_gtkModel, details);
    m_browser.init(browser, scroll, rows, actions, details, m_gtkModel, m_details);
    m_mainDestroy = g_signal_connect(
	G_OBJECT(m_mainWindow), "destroy",
	ZGtk::callback([](GObject *, gpointer this_) {
	  reinterpret_cast<App *>(this_)->gtkDestroyed_();
	}), this);

    if (m_module && m_module->hidden) {
      // Realize without mapping; the module controls presentation.
      gtk_window_set_accept_focus(m_mainWindow, false);
      gtk_window_set_focus_on_map(m_mainWindow, false);
      gtk_widget_set_no_show_all(GTK_WIDGET(m_mainWindow), true);
      gtk_widget_realize(GTK_WIDGET(m_mainWindow));
    } else {
      gtk_widget_show_all(GTK_WIDGET(m_mainWindow));
      gtk_window_present(m_mainWindow);
    }

    m_gtkReady = m_telRing.attach() == Zu::OK;
    if (m_gtkReady && m_module && m_module->ready) {
      ModuleHost host;
      host.rxRun = {ZGtk::App::sched(), RxSID,
	{this, [](App *app) { return !app->m_closing; }}};
      host.gtkRun = {ZGtk::App::sched(), ZGtk::App::sid(),
	{this, [](App *app) { return !app->m_gtkClosing; }}};
      host.request_ = {this, [](App *app) {
	return requestFrame(app->m_sub, true, app->m_frameAllocator->allocBuf());
      }};
      host.subscription_ = {this, [](App *app, ZuCSpan device, ZuCSpan publisher,
	  unsigned group) -> uint64_t {
	if (auto source = app->m_routes.findPtr(ZuFwdTuple(device, publisher)))
	  for (auto id: source->subs)
	    if (auto sub = app->m_subs.findPtr(id); sub && unsigned(sub->group) == group)
	      return id;
	return 0;
      }};
      host.receive_ = {this, [](App *app, ZuBSpan data, bool filter) {
	return app->receive_(data, filter) == Zws::CloseCode::Normal;
      }};
      host.source_ = {this, [](App *app, ZuCSpan device, ZuCSpan publisher) {
	SourceView view;
	view.count = app->m_sources.count_();
	if (auto src = app->m_sources.findPtr(ZuTuple{device, publisher})) {
	  view.generation = src->generation;
	  auto &items = src->telemetry.p<
	    ZuTypeIndex<Ztc::AppTelemetry, Telemetry::TypeList>{}>();
	  if (auto item = items.get()) {
	    auto row = GtkTree::row(item);
	    view.identity = row;
	    view.row = row->row();
	    view.rag = item->value.rag;
	  }
	}
	return view;
      }};
      host.pending_ = {this, [](App *app) { return app->m_telCount.load_(); }};
      host.stop = {this, [](App *app) { app->post(); }};
      host.model = GTK_TREE_MODEL(m_gtkModel);
      host.window = m_mainWindow;
      host.browser = GTK_WIDGET(browser);
      host.select_ = {this, [](App *app, GtkTreeIter iter) {
	return app->m_browser.select(&iter);
      }};
      host.identity_ = [](GtkTreeIter iter) { return GtkTree::Model::identity(&iter); };
      host.zombie_ = [](GtkTreeIter iter) { return GtkTree::Browser::isZombie(iter); };
      host.action_ = {this, [](App *app) { return app->m_browser.actionButton(); }};
      host.selected_ = {this, [](App *app) { return app->m_details->identity(); }};
      host.expand_ = {this, [](App *app, GtkTreeIter iter, bool expand) {
	return app->m_browser.expand(&iter, expand);
      }};
      host.expanded_ = {this, [](App *app, GtkTreeIter iter) {
	return app->m_browser.expanded(&iter);
      }};
      host.header_ = {this, [](App *app, GtkTreeIter iter) {
	return app->m_browser.header(&iter);
      }};
      host.table_ = {this, [](App *app, GtkTreeIter iter) {
	return app->m_browser.table(&iter);
      }};
      host.details = details;
      host.publisherCol = GtkTree::Model::IDCol0;
      host.deviceCol = GtkTree::Model::IDCol1;
      m_module->ready(host);
    }
  }

  void gtkDestroyed_() {
    m_mainWindow = nullptr;
    if (m_module && m_module->closed) m_module->closed();
    post();
  }

  void gtkFinal_() {
    if (m_module && m_module->closing) m_module->closing();
    while (auto slot = m_telRing.tryShift()) {
      m_telRing.shift2(telSize(slot));
    }
    m_telRing.detach();

    m_browser.final();
    if (m_styleProvider) {
      gtk_style_context_remove_provider_for_screen(gdk_screen_get_default(), m_styleProvider);
      g_object_unref(m_styleProvider);
      m_styleProvider = nullptr;
    }
    if (m_mainWindow) {
      if (m_mainDestroy)
	g_signal_handler_disconnect(G_OBJECT(m_mainWindow), m_mainDestroy);
      gtk_widget_destroy(GTK_WIDGET(m_mainWindow));
      m_mainWindow = nullptr;
    }
    if (m_details) {
      g_signal_handlers_disconnect_by_data(m_gtkModel, m_details);
      g_object_unref(m_details);
      m_details = nullptr;
    }
    if (m_gtkModel) g_object_unref(G_OBJECT(m_gtkModel));
    m_gtkModel = nullptr;
    m_sources.clean();
  }

private:
  void armRefresh(int mode = ZmScheduler::Advance) {
    ZGtk::App::sched()->add(&m_refreshTimer, Zm::now() + m_refreshRate,
	mode,
	[this](auto &&arm) {
	  return arm([this]() { gtkRefresh_(); });
	}, ZGtk::App::sid());
  }

  void gtkRefresh_() {
    ZmAssert(sched()->invoked(sid()));
    if (m_gtkClosing) return;
    auto deadline = Zm::now() + m_refreshQuantum;
    unsigned n = 0;
    while (auto slot = m_telRing.tryShift()) {
      auto hdr = static_cast<const TelHdr *>(slot);
      auto length = hdr->length;
      if (hdr->epoch != m_gtkEpoch) interrupt_(hdr->epoch);
      // Decode directly from ring storage before allowing Rx to reuse it.
      processTel2_(hdr->data(), hdr->group);
      if (m_module && m_module->consumed) {
	auto offset = static_cast<const uint8_t *>(slot) -
	  static_cast<const uint8_t *>(m_telRing.data());
	m_module->consumed(offset + sizeof(TelHdr) + length > m_telRing.size());
      }
      m_telRing.shift2(sizeof(TelHdr) + length);
      m_telBytes -= length;
      --m_telCount;
      if (!(++n % RefreshBatch) && Zm::now() >= deadline) break;
    }
    auto pending = m_telCount.load_();
    uint64_t epoch = m_rxEpoch;
    if (!pending && epoch != m_gtkEpoch) interrupt_(epoch);
    m_details->refresh();
    m_browser.refresh();
    if (m_module && m_module->refreshed) m_module->refreshed(pending);
    if (pending) armRefresh(ZmScheduler::Defer);
    else if (m_module && m_module->drained) m_module->drained();
  }

  void interrupt_(uint64_t epoch) {
    m_gtkEpoch = epoch;
    auto sources = m_sources.iter();
    while (auto source = sources()) {
      source->connected = false;
      resetRates_(source);
      auto item = appItem_(source);
      item->value.rag = Ztc::RAG::Off;
      m_gtkModel->updated(GtkTree::row(item));
    }
  }

  void removeSource_(Sources::Node *source) {
    auto &container = source->telemetry.p<
      ZuTypeIndex<Ztc::AppTelemetry, Telemetry::TypeList>{}>();
    auto item = container.get();
    if (item) m_gtkModel->del(GtkTree::row(item));
    m_sources.del(source->key());
  }

  Source *source_(ZuCSpan device, ZuCSpan publisher, uint64_t generation,
      const ZuDateTime &startTime) {
    auto key = ZuFwdTuple(device, publisher);
    if (auto old = m_sources.findPtr(key)) {
      if (old->generation > generation) return nullptr;
      if (*startTime && *old->startTime && startTime != old->startTime)
	removeSource_(old); // confirmed publisher replacement
      else {
	old->generation = generation;
	if (*startTime) old->startTime = startTime;
	return old;
      }
    }
    auto source = new Sources::Node{device, publisher, generation};
    source->startTime = startTime;
    m_sources.addNode(source);
    return source;
  }

  void resetRates_(Source *src, uint64_t subID = 0) {
    using Types = ZuTypeList<Ztc::QueueTelemetry, Ztc::LinkTelemetry,
      Ztc::HashTelemetry, Ztc::DBTelemetry, Ztc::DBTableTelemetry>;
    ZuUnroll::all<Types>([this, src, subID]<typename T>() {
      auto &container = src->telemetry.template p<ZuTypeIndex<T, Telemetry::TypeList>{}>();
      auto iter = container.iter();
      while (auto item = iter()) {
	if (item->zombie || (subID && item->rateSub != subID)) continue;
	item->resetRates();
	item->seenSub = 0;
	m_gtkModel->updated(GtkTree::row(item));
      }
    });
    if (subID) return;
    src->heapCapture = src->heapCompleted = src->hashCapture = src->hashCompleted = 0;
    auto &items = src->telemetry.p<ZuTypeIndex<Ztc::HeapTelemetry, Telemetry::TypeList>{}>();
    auto iter = items.iter();
    while (auto item = iter()) {
      item->resetRates();
      item->seenSub = 0;
      item->heapMember = false;
    }
    auto publisher = GtkTree::row(appItem_(src));
    auto &heaps = publisher->heaps();
    for (unsigned i = 0; i < heaps.nChildren(); ++i)
      heaps.child(i, [this](auto heap) {
	heap->growth = {};
	heap->activity = {};
	m_gtkModel->updated(heap);
      });
    auto &hashes = publisher->hashTbls();
    for (unsigned i = 0; i < hashes.nChildren(); ++i)
      hashes.child(i, [this](auto group) {
	group->growth = NAN;
	m_gtkModel->updated(group);
      });
  }

  template <typename T>
  bool snapshotMatches_(Source *src, uint64_t subID, uint64_t capture, uint32_t expected) const {
    if (expected == UINT32_MAX) return true;
    auto &items = src->telemetry.template p<ZuTypeIndex<T, Telemetry::TypeList>{}>();
    unsigned n = 0;
    auto iter = items.iter();
    while (auto item = iter())
      if (item->seenSub == subID && item->capture == capture) ++n;
    return n == expected;
  }

  void finishHashes_(Source *src, bool complete) {
    auto &hashes = GtkTree::row(appItem_(src))->hashTbls();
    for (unsigned i = 0; i < hashes.nChildren(); ++i)
      hashes.child(i, [this, complete](auto group) {
	group->finish(complete || !group->logicalID);
	m_gtkModel->updated(group);
      });
  }

  void completeHeaps_(Source *src, uint64_t subID, bool incomplete, uint64_t capture = 0) {
    if (capture && (capture < src->heapCapture || capture <= src->heapCompleted)) return;
    if (capture) src->heapCapture = src->heapCompleted = capture;
    auto &heaps = GtkTree::row(appItem_(src))->heaps();
    bool whole = !incomplete && m_detailFilter == "*";
    for (unsigned i = 0; i < heaps.nChildren(); ++i)
      heaps.child(i, [this, src, subID, whole](auto heap) {
	bool first = true, comparable = heap->complete;
	uint64_t allocated = 0, activity = 0;
	int health = Ztc::RAG::Off;
	for (unsigned j = 0; j < heap->nChildren(); ++j)
	  heap->child(j, [src, subID, whole, heap, &first, &comparable,
	      &allocated, &activity, &health](auto arena) {
	    auto item = arena->item;
	    bool live = item->seenSub == subID && item->capture == src->heapCapture;
	    comparable &= live == item->heapMember;
	    item->heapMember = whole && live;
	    if (!whole) item->seenSub = 0;
	    if (!live) return;
	    auto &d = item->value;
	    if (first) {
	      heap->fallback = d.globalHeapAllocs;
	      heap->peak = d.globalHeapMax;
	      first = false;
	    }
	    allocated += d.allocated();
	    auto allocs = d.cacheAllocs + d.heapAllocs;
	    if (whole) {
	      auto &last = item->rates[0];
	      if (last.time && allocs < last.value) comparable = false;
	      last.time = item->capture;
	      last.value = allocs;
	    }
	    activity += allocs;
	    auto rag = d.rag();
	    if (rag && (!health || rag < health)) health = rag;
	  });
	heap->complete = whole && !first;
	heap->health = health;
	heap->allocated = allocated;
	if (!comparable || !heap->complete) {
	  heap->growth = {};
	  heap->activity = {};
	}
	if (heap->complete) {
	  heap->growth.observe(src->heapCapture, allocated, false);
	  heap->activity.observe(src->heapCapture, activity, true);
	}
	m_gtkModel->updated(heap);
      });
    if (whole) retireMissing_<Ztc::HeapTelemetry>(src, subID, src->heapCapture);
  }

  template <typename T>
  void retireMissing_(Source *src, uint64_t subID, uint64_t capture = 0) {
    auto &items = src->telemetry.template p<ZuTypeIndex<T, Telemetry::TypeList>{}>();
    auto iter = items.iter();
    while (auto item = iter()) {
      bool seen = item->seenSub == subID && (!capture || item->capture == capture);
      item->seenSub = 0;
      if (seen) continue;
      auto row = GtkTree::row(item);
      auto parent = row->template parent<GtkTree::Model>();
      m_gtkModel->del(row);
      iter.del(item);
      if (!parent->nChildren()) m_gtkModel->del(parent);
    }
  }

  template <typename Types>
  void completeSnapshot_(Source *src, uint64_t subID) {
    ZuUnroll::all<Types>([this, src, subID]<typename T>() {
      auto &container = src->telemetry.template p<ZuTypeIndex<T, Telemetry::TypeList>{}>();
      auto iter = container.iter();
      while (auto item = iter()) {
	bool zombie = item->seenSub != subID;
	item->seenSub = 0;
	if (item->zombie == zombie) continue;
	item->zombie = zombie;
	m_gtkModel->updated(GtkTree::row(item));
      }
    });
  }

  void sweep_() {
    auto sources = m_sources.iter();
    while (auto src = sources()) {
      ZuUnroll::all<Telemetry::SweepTypes>([this, src]<typename T>() {
	auto &container = src->telemetry.template p<ZuTypeIndex<T, Telemetry::TypeList>{}>();
	auto iter = container.iter();
	while (auto item = iter()) {
	  if (!item->zombie) continue;
	  auto row = GtkTree::row(item);
	  if constexpr (ZuIsSame<T, Ztc::HubTelemetry>{})
	    if (row->nChildren()) continue;
	  m_gtkModel->del(row);
	  iter.del(item);
	}
      });
    }
    m_details->refresh();
    m_browser.refresh();
  }

  void processTel2_(ZuBSpan data, Ztc::Group::T group) {
    auto msg = Zfb::view<Ztc::Msg>(data); // verified on Rx
    auto body = Ztc::msgBody(msg);
    auto device = msg.get<Ztc::ZfField(Msg, deviceID)>();
    auto generation = msg.get<Ztc::ZfField(Msg, agentGen)>();
    auto subID = msg.get<Ztc::ZfField(Msg, subID)>();
    ZmAssert(sched()->invoked(sid()));
    if (body.tag() == Ztc::Body::EOS) {
      auto eos = body.get<Ztc::Body::EOS>();
      auto publisher = eos.get<Ztc::ZfField(EOS, id)>();
      auto src = m_sources.findPtr(ZuFwdTuple(device, publisher));
      if (src && src->connected && src->generation == generation) {
	bool incomplete = eos.get<Ztc::ZfField(EOS, incomplete)>();
	auto capture = eos.get<Ztc::ZfField(EOS, captureNs)>();
	auto expected = eos.get<Ztc::ZfField(EOS, recordCount)>();
	if (group == Ztc::Group::Heap) {
	  incomplete |= !snapshotMatches_<Ztc::HeapTelemetry>(src, subID, capture, expected);
	  completeHeaps_(src, subID, incomplete, capture);
	} else if (group == Ztc::Group::Hash) {
	  if (capture && (capture < src->hashCapture || capture <= src->hashCompleted)) return;
	  src->hashCompleted = capture;
	  incomplete |= !snapshotMatches_<Ztc::HashTelemetry>(src, subID, capture, expected);
	  if (incomplete) resetRates_(src, subID);
	  else retireMissing_<Ztc::HashTelemetry>(src, subID, capture);
	  finishHashes_(src, !incomplete);
	} else if (incomplete) resetRates_(src, subID);
	else if (group == Ztc::Group::Hub)
	  completeSnapshot_<Telemetry::HubSnapshot>(src, subID);
	else if (group == Ztc::Group::Queue)
	  completeSnapshot_<Telemetry::QueueSnapshot>(src, subID);
      }
      return;
    }
    if (body.tag() == Ztc::Body::Ack ||
	(body.tag() == Ztc::Body::Error && group != Ztc::Group::App)) {
      auto publisher = body.tag() == Ztc::Body::Ack ?
	body.get<Ztc::Body::Ack>().get<Ztc::ZfField(Ack, id)>() :
	body.get<Ztc::Body::Error>().get<Ztc::ZfField(Error, id)>();
      auto old = m_sources.findPtr(ZuFwdTuple(device, publisher));
      if (old && old->generation == generation) {
	if (group == Ztc::Group::Heap) completeHeaps_(old, subID, true);
	else {
	  resetRates_(old, subID);
	  if (group == Ztc::Group::Hash) finishHashes_(old, false);
	}
      }
      return;
    }
    if (body.tag() == Ztc::Body::Error) {
      auto publisher = body.get<Ztc::Body::Error>().get<Ztc::ZfField(Error, id)>();
      if (auto old = m_sources.findPtr(ZuFwdTuple(device, publisher));
	  old && old->generation == generation) {
	old->connected = false;
	resetRates_(old);
	auto item = appItem_(old);
	item->value.rag = Ztc::RAG::Off;
	m_gtkModel->updated(GtkTree::row(item));
      }
      return;
    }
    if (body.tag() != Ztc::Body::Telemetry) return;
    auto tel = body.get<Ztc::Body::Telemetry>();
    auto value = tel.get<Ztc::ZfField(Telemetry, value)>();
    auto publisher = tel.get<Ztc::ZfField(Telemetry, id)>();
    if (value.tag() == Ztc::TelemetryBody::Shutdown) {
      if (auto old = m_sources.findPtr(
	  ZuFwdTuple(device, publisher)); old && old->generation <= generation)
	removeSource_(old);
      return;
    }
    bool app = value.tag() == Ztc::TelemetryBody::AppTelemetry;
    ZuDateTime startTime;
    if (app)
      startTime = value
	.get<Ztc::TelemetryBody::AppTelemetry>()
	.get<Ztc::ZfField(AppTelemetry, startTime)>();
    auto src = source_(device, publisher, generation, startTime);
    if (!src) return;
    auto capture = tel.get<Ztc::ZfField(Telemetry, captureNs)>();
    if (app) src->connected = true;
    else if (!src->connected) return;
    switch (value.tag()) {
#define ZDashLoad(Name) \
      case Ztc::TelemetryBody::Name: \
	processTel3_(src, subID, capture, value \
	  .get<Ztc::TelemetryBody::Name>()); break;
      ZDashLoad(HeapTelemetry)
      ZDashLoad(HashTelemetry)
      ZDashLoad(ThreadTelemetry)
      ZDashLoad(MxTelemetry)
      ZDashLoad(QueueTelemetry)
      ZDashLoad(HubTelemetry)
      ZDashLoad(LinkTelemetry)
      ZDashLoad(PoolTelemetry)
      ZDashLoad(DBTelemetry)
      ZDashLoad(DBHostTelemetry)
      ZDashLoad(DBTableTelemetry)
      ZDashLoad(AppTelemetry)
      ZDashLoad(AlertTelemetry)
#undef ZDashLoad
      default: break;
    }
  }

  void addGtkRow(Source *src, AppItem *item) {
    item->initTelKey(src->publisher, src->device, src->generation);
    auto row = new GtkTree::App{item};
    m_gtkModel->add(row, m_gtkModel->root());
  }
  AppItem *appItem_(Source *src) {
    ZuTypeIndex<Ztc::AppTelemetry, Telemetry::TypeList> i;
    auto &container = src->telemetry.p<i>();
    auto item = container.get();
    if (!item) {
      item = new TelItem<Ztc::AppTelemetry>;
      container.add(item);
      addGtkRow(src, item);
    }
    return item;
  }
  DBItem *dbItem_(Source *src, const ZuID &id) {
    ZuTypeIndex<Ztc::DBTelemetry, Telemetry::TypeList> i;
    auto &container = src->telemetry.p<i>();
    auto item = container.findPtr(ZuFwdTuple(id));
    if (!item) {
      item = new TelItem<Ztc::DBTelemetry>;
      item->value.self = id;
      container.add(item);
      addGtkRow(src, item);
    }
    return item;
  }
  template <typename ParentItem, typename Item, typename ParentFn>
  void addGtkRow_(ParentItem *parentItem, Item *item, ParentFn parentFn) {
    auto parentRow = GtkTree::row(parentItem);
    auto &parent = parentFn(parentRow);
    if (parent.row() < 0) m_gtkModel->add(&parent, parentRow);
    using GtkRow = ZuDecay<decltype(*GtkTree::row(item))>;
    m_gtkModel->add(new GtkRow{item}, &parent);
  }
  void addGtkRow(Source *src, TelItem<Ztc::HeapTelemetry> *item) {
    auto app = GtkTree::row(appItem_(src));
    auto &heaps = app->heaps();
    if (heaps.row() < 0) m_gtkModel->add(&heaps, app);
    auto index = ZuSearchPos(ZuInterSearch<false>(heaps.nChildren(),
	[&heaps, item](unsigned i) {
	  int cmp = 0;
	  heaps.child(i, [item, &cmp](auto group) {
	    cmp = item->value.id.cmp(group->id);
	  });
	  return cmp;
	}));
    GtkTree::HeapIDParent *group = nullptr;
    heaps.child(index, [item, &group](auto row) {
      if (row->id == item->value.id) group = row;
    });
    if (!group) {
      group = new GtkTree::HeapIDParent{item->value.id};
      m_gtkModel->add(group, &heaps);
    }
    m_gtkModel->add(new GtkTree::Heap{item}, group);
  }
  void addGtkRow(Source *src, TelItem<Ztc::HashTelemetry> *item) {
    auto app = GtkTree::row(appItem_(src));
    auto &tables = app->hashTbls();
    if (tables.row() < 0) m_gtkModel->add(&tables, app);
    GtkTree::HashGroup candidate{item->value};
    auto index = ZuSearchPos(ZuInterSearch<false>(tables.nChildren(),
	[&tables, &candidate](unsigned i) {
	  int order = 0;
	  tables.child(i, [&candidate, &order](auto group) { order = candidate.cmp(*group); });
	  return order;
	}));
    GtkTree::HashGroup *group = nullptr;
    tables.child(index, [&candidate, &group](auto node) {
      if (!candidate.cmp(*node)) group = node;
    });
    if (!group) {
      group = new GtkTree::HashGroup{item->value};
      m_gtkModel->add(group, &tables);
    }
    m_gtkModel->add(new GtkTree::HashTbl{item}, group);
    if (!item->value.logicalID) group->finish(true);
  }
  void addGtkRow(Source *src, TelItem<Ztc::ThreadTelemetry> *item) {
    addGtkRow_(appItem_(src), item,
	[](GtkTree::App *_) -> GtkTree::ThreadParent & {
	  return _->threads();
	});
  }
  void addGtkRow(Source *src, TelItem<Ztc::MxTelemetry> *item) {
    addGtkRow_(appItem_(src), item,
	[](GtkTree::App *_) -> GtkTree::MxParent & { return _->mxs(); });
  }
  void addGtkRow(Source *src, TelItem<Ztc::QueueTelemetry> *item) {
    addGtkRow_(appItem_(src), item,
	[](GtkTree::App *_) -> GtkTree::QueueParent & {
	  return _->queues();
	});
  }
  void addGtkRow(Source *src, TelItem<Ztc::PoolTelemetry> *item) {
    addGtkRow_(appItem_(src), item,
	[](GtkTree::App *app) -> GtkTree::PoolParent & {
	  return app->pools();
	});
  }
  void addGtkRow(Source *src, TelItem<Ztc::HubTelemetry> *item) {
    addGtkRow_(appItem_(src), item,
	[](GtkTree::App *_) -> GtkTree::EngineParent & {
	  return _->engines();
	});
  }
  void addGtkRow(Source *src, TelItem<Ztc::LinkTelemetry> *item) {
    ZuTypeIndex<Ztc::HubTelemetry, Telemetry::TypeList> i;
    auto &engContainer = src->telemetry.p<i>();
    auto engItem =
      engContainer.findPtr(ZuFwdTuple(item->value.type, item->value.hubID));
    if (!engItem) {
      engItem = new TelItem<Ztc::HubTelemetry>;
      engItem->value.linkType = item->value.type;
      engItem->value.id = item->value.hubID;
      engContainer.add(engItem);
      addGtkRow(src, engItem);
    }
    m_gtkModel->add(new GtkTree::Link{item}, GtkTree::row(engItem));
  }
  void addGtkRow(Source *src, DBItem *item) {
    addGtkRow_(appItem_(src), item,
	[](GtkTree::App *_) -> GtkTree::DBParent & { return _->dbs(); });
  }
  void addGtkRow(Source *src, TelItem<Ztc::DBHostTelemetry> *item) {
    addGtkRow_(dbItem_(src, item->value.dbID), item,
	[](GtkTree::DB *_) -> GtkTree::DBHostParent & {
	  return _->hosts();
	});
  }
  void addGtkRow(Source *src, TelItem<Ztc::DBTableTelemetry> *item) {
    addGtkRow_(dbItem_(src, item->value.dbID), item,
	[](GtkTree::DB *_) -> GtkTree::DBTableParent & {
	  return _->tables();
	});
  }
  template <typename T>
  void processTel3_(Source *src, uint64_t subID, uint64_t capture, Zfb::View<T> fbo) {
    if constexpr (!ZuIsSame<T, Ztc::AlertTelemetry>{}) {
      ZuTypeIndex<T, Telemetry::TypeList> I;
      auto &container = src->telemetry.p<I>();
      if constexpr (ZuIsSame<T, Ztc::HeapTelemetry>{}) {
	if (capture && (capture < src->heapCapture || capture <= src->heapCompleted)) return;
	src->heapCapture = capture;
      } else if constexpr (ZuIsSame<T, Ztc::HashTelemetry>{}) {
	if (capture && (capture < src->hashCapture || capture <= src->hashCompleted)) return;
	src->hashCapture = capture;
      }
      using Item = TelItem<T>;
      if (auto item = container.lookup(fbo)) {
	item->seenSub = subID;
	if (!item->zombie && capture && item->rateSub == subID &&
	    capture <= item->capture) return;
	if (item->zombie) item->resetRates();
	if (item->observed) item->update(fbo);
	else item->value = Zfb::handler<T>(fbo).ctor();
	item->observe(capture, subID);
	item->zombie = false;
	if constexpr (ZuIsSame<T, Ztc::AppTelemetry>{})
	  item->generation_ = src->generation;
	if constexpr (ZuIsSame<T, Ztc::HashTelemetry>{})
	  if (!item->value.logicalID)
	    GtkTree::row(item)->template parent<GtkTree::Model>()->finish(true);
	m_gtkModel->updated(GtkTree::row(item));
      } else {
	item = new Item{fbo};
	item->seenSub = subID;
	item->observe(capture, subID);
	container.add(item);
	addGtkRow(src, item);
      }
    } else {
      ZuTypeIndex<T, Telemetry::TypeList> i;
      auto &container = src->telemetry.p<i>();
      if (container.data.length() >= m_alertRows) container.data.splice(0, 1);
      processAlert(new (container.data.push()) T{Zfb::handler<T>(fbo).ctor()});
    }
  }

  void processAlert(const Ztc::AlertTelemetry *) {
    // FIXME - update alerts in UX
  }

private:
  // Immutable after init; shared read-only by Rx and GTK.
  Subscription		m_sub;
  String		m_sourceDevice;
  ZuID			m_sourcePublisher;
  Ztc::RequestFilter	m_detailFilter;
  unsigned		m_groups = 0;
  unsigned		m_maxSubs = 32;
  String		m_gladePath;
  String		m_stylePath;
  ZuTime		m_refreshQuantum;
  ZuTime		m_refreshRate;
  unsigned		m_queueBytes = QueuedInputMax;
  unsigned		m_alertRows = 1000;

  ModuleSession		*m_module = nullptr;
  bool			m_offline = false;

  // Main-thread lifecycle; callbacks are drained before final releases them.
  Zws::URI		m_uri;
  Client		m_client{this};
  ZmRef<Link>		m_link;
  bool			m_clientInited = false;
  bool			m_clientStarted = false;
  bool			m_attached = false;

  // Control and ring accounting require exact cross-thread publication.
  alignas(Zm::CacheLineSize)
  ZmSemaphore		m_done;
  ZmSemaphore		m_executed;
  ZmSemaphore		m_down;
  TelRing		m_telRing;
  Zi::IOBufAllocator	*m_frameAllocator = nullptr;
  Zi::IOBufAllocator	*m_rxAllocator = nullptr;
  ZmScheduler::Timer	m_refreshTimer;
  ZmAtomic<unsigned>	m_failed = false;
  ZmAtomic<unsigned>	m_telCount = 0;
  ZmAtomic<unsigned>	m_telBytes = 0;
  ZmAtomic<uint64_t>	m_rxEpoch = 0;

  alignas(Zm::CacheLineSize) // Rx-owned
  ZiRxStream<ZiRxQueue>		m_frame;
  Subscriptions		m_subs;
  RoutedSources		m_routes;
  uint64_t		m_nextSub = 2;
  bool			m_connected = false;
  bool			m_subscribed = false;
  bool			m_closing = false;

  alignas(Zm::CacheLineSize) // GTK-owned; main reads after handoff/drain
  uint64_t		m_gtkEpoch = 0;
  Sources		m_sources;
  GtkTree::Browser	m_browser;
  GtkTree::Details	*m_details = nullptr;
  GtkTree::Model	*m_gtkModel = nullptr;
  GtkStyleProvider	*m_styleProvider = nullptr;
  ZiMultiplex		*m_mx = nullptr;
  unsigned		m_gtkThread = 0;
  GtkWindow		*m_mainWindow = nullptr;
  gulong		m_mainDestroy = 0;
  bool			m_gtkReady = false;
  bool			m_gtkClosing = false;
};

} // namespace ZDash

static ZDash::App *signalApp = nullptr;
static void sigint() { if (signalApp) signalApp->post(); }

static bool session(
    ZDash::AppCf config, ZuCSpan caPath, ZuCSpan token,
    ZDash::ModuleSession *module = nullptr,
    ZDashOAuth::Lease *lease = nullptr)
{
  unsigned timeout = module ? module->timeout : 0;
  ZDash::App app;
  ZiMultiplex mx{ZiMxParams{}.scheduler([](auto &s) {
    s.nThreads(ZDash::GtkSID)
      .thread(1, [](auto &t) { t.name("io-rx"); t.isolated(1); })
      .thread(2, [](auto &t) { t.name("io-tx"); t.isolated(1); })
      .thread(ZDash::RxSID, [](auto &t) { t.name("rx"); t.isolated(1); })
      .thread(ZDash::TxSID, [](auto &t) { t.name("tx"); t.isolated(1); })
      .thread(ZDash::GtkSID, [](auto &t) { t.name("gtk"); t.isolated(1); });
  }).rxThread(1).txThread(2)};
  using TLS = Zhttp::NativeTraits<Zhttp::H1TLS>::Transport;
  auto tlsRx = TLS::registerRx(&mx);
  auto tlsTx = TLS::registerTx(&mx);
  auto tls = Zhttp::TLSConfig{}.caPath(caPath).rxAllocator(tlsRx).txAllocator(tlsTx)
    .rxPktAllocator(mx.allocator<Zi::IOBufType::Rx, ZiIOBuf,
      Ztls_::RxPacketCapacity>());
  bool ok = app.init(&mx, ZuMv(config), tls, token, module);
  if (!ok || !mx.start()) { app.final(); return false; }
  signalApp = &app;
  ZmTrap::sigintFn(sigint);
  ZmTrap::trap();
  ok = app.start(token);
  if (ok && lease) {
    while (!app.waitUntil(lease->renewAt)) {
      if (!lease->refresh(*lease)) { ok = false; break; }
      // A window close or signal during the HTTP request still wins.
      if (app.waitUntil(Zm::now())) break;
      if (!app.renew(lease->token)) { ok = false; break; }
    }
  } else if (ok)
    ok = app.wait(timeout);
  app.final();
  ok = ok && !app.failed();
  signalApp = nullptr;
  ZmTrap::sigintFn(nullptr);
  mx.stop();
  return ok;
}

int main(int argc, char **argv)
{
  try {
    ZDash::Options options;
    argc = ZfCLI::load(options, argc, argv);
    if (options.help) {
      std::cout << "Usage: zdash --config=CONFIG [--wss=URL] "
	"[--device-id=ID] [--ca=PATH] [--no-browser]\n";
      return 0;
    }
    auto modulePath = Zt::getpath("ZDASH_TEST");
    if (argc != 1 || (!options.config && !modulePath)) usage();
    ZDash::AppCf config;
    if (options.config) {
      ZiFile file;
      if (file.open(Zi::Path{options.config}, ZiFile::ReadOnly |
	  ZiFile::NoFollow | ZiFile::GC) != Zi::OK) return 1;
      auto size = file.size();
      if (size <= 0 || uint64_t(size) > ZDashOAuth::BodyMax) return 1;
      ZDash::String source;
      source.length(unsigned(size));
      if (file.read(source.data(), unsigned(size)) != int(size)) return 1;
      auto parsed = ZfCf::scan(source.span());
      if (parsed.p<0>() < 0 || !parsed.p<1>()) return 1;
      ZfCf::handler<ZDash::AppCf>(parsed.p<1>()).update(config);
    }
    if (options.wssURL) config.wssURL = ZuMv(options.wssURL);
    if (options.deviceID) config.deviceID = ZuMv(options.deviceID);
    if (options.caPath) config.caPath = ZuMv(options.caPath);
    if (modulePath) {
      ZiModule library;
      ZeString error;
      if (library.load(Zi::Path{modulePath}, 0, &error) < 0) {
	std::cerr << error << '\n';
	return 1;
      }
      // Keep the module resident after its factory has returned an object.
      // Its vtable and framework callbacks may remain reachable at teardown.
      auto factory = reinterpret_cast<ZDash::FactoryFn>(
	library.resolve(ZdashModuleFnSym, &error));
      if (!factory) {
	library.unload();
	std::cerr << error << '\n';
	return 1;
      }
      ZmRef<ZDash::Module> module{(*factory)()};
      if (!module) {
	std::cerr << "null dashboard module\n";
	return 1;
      }
      ZDash::ModuleSession run;
      run.online = !!config.wssURL;
      run.session = {&config,
	[](ZDash::AppCf *cf, ZDash::ModuleSession &run) {
	  auto caPath = ZuMv(cf->caPath);
	  return session(ZuMv(*cf), caPath, run.token, &run);
	}};
      return module->run(run);
    }
    if (!config.wssURL) return 1;
    ZDashOAuth::Config oauth;
    if (!ZDashOAuth::loadConfig(options.config, oauth)) return 1;
    oauth.caPath = ZuMv(config.caPath);
    return ZDashOAuth::run(oauth, options.noBrowser,
      [&config, &oauth](ZiMultiplex &, ZDashOAuth::Clients &,
	  ZDashOAuth::Lease &lease) {
	return session(ZuMv(config), oauth.caPath, lease.token, nullptr, &lease);
      }) ? 0 : 1;
  } catch (const ZeException &e) {
    std::cerr << e << '\n';
    return 1;
  }
}

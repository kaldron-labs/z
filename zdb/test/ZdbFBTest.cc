//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtScratch.hh>
#include <zof/ZtString.hh>

#include <zof/Zdb.hh>
#include <zof/ZdbStore.hh>
#include <zof/ZfbReflect.hh>

using namespace ZuTestUtil;
using namespace Zdb_;

namespace SchemaTest {

struct Row { unsigned id; int value; };
ZfStruct(, Row, (id, (Keys<0>), UInt32), (value,, Int32));
ZfStructRender(, Row, FB, id, (value, FB::ID<"a">));
Zfb::AsTable<"test.FacetRow"> ZfbFmt(Row *);

struct CachedRow { int value; ZuBSpan payload; };
ZfStruct(, (CachedRow, FB),
  (value,	(Deflt<-1>),			Int32),
  (payload,	(Required, FB::Align<32>),	Bytes));
Zfb::AsTable<"test.CachedRow"> ZfbFmt(CachedRow *);

static void run()
{
  ZuTestScope(schema);
  Zfb::Buffer bytes;
  Zfb::saveSchema<Row>(bytes);
  auto schema = Schema::from<Row>(bytes);
  namespace R = Zfb::Reflect;
  ZuCheck(schema.field("id").get<R::ZfField(Field, name)>() == "id");
  ZuCheck(schema.field("value").get<R::ZfField(Field, name)>() == "a");
  ZuCheck(!schema.field("a"));
}

static void cachedFields()
{
  ZuTestScope(cachedFields);
  namespace R = Zfb::Reflect;
  SchemaBuf bytes;
  auto schema = Schema::generate<CachedRow>(bytes);
  XField value{schema.view, schema.field("value"), ZfFieldIndex(CachedRow, value)};
  XField payload{schema.view, schema.field("payload"), ZfFieldIndex(CachedRow, payload)};
  ZuCheck(value.fbID == 0 && !value.required);
  ZuCheck(value.align == 1 && value.bufAlign == Zfb::Wire::Align);
  ZuCheck(payload.fbID == 1 && payload.required);
  ZuCheck(payload.align == 32 && payload.bufAlign == 32);
  auto rebound = payload;
  ZuCheck(rebound.nativeIndex == ZfFieldIndex(CachedRow, payload));
  rebound.bind(schema.view, schema.field("value"), ZfFieldIndex(CachedRow, value));
  ZuCheck(rebound.nativeIndex == value.nativeIndex);
  ZuCheck(rebound.align == value.align && rebound.bufAlign == value.bufAlign);

  // The store releases the schema before processing records.
  bytes.null();
  auto buf = ZtScratch(Zfb::Buffer, 0);
  Zfb::ArrayStorage<32> storage{buf};
  Zfb::Builder builder{storage, 32};
  auto table = builder.startTable();
  R::save(builder, table, value, -1);
  auto omitted = Zfb::root(builder.finish(builder.endTable(table)));
  ZuCheck(!builder.failed() && !omitted.has(0) && R::load<int>(omitted, value) == -1);
  builder.clear();
  table = builder.startTable();
  R::saveOffset(builder, table, payload, 0);
  ZuCheck(builder.error() == Zfb::Error::Required);
}

} // SchemaTest

namespace BufTest {

struct Small {
  friend ZuUnsigned<256> ZdbBufSize(Small *);
  friend ZuStringT<"Zdb.Test.Small"> ZdbBufHeapID(Small *);
};
struct Large {
  friend ZuUnsigned<1024> ZdbBufSize(Large *);
  friend ZuStringT<"Zdb.Test.Large"> ZdbBufHeapID(Large *);
};

struct Pool : ZmHeap<Pool>, Zi::IOBufPool {
friend inline ZuStringT<"ZdbFBTest.Pool"> ZmHeapID(Pool *);
  using ZmHeap<Pool>::operator new;
  using ZmHeap<Pool>::operator delete;

  alignas(ZiIOBuf_Align) uint8_t	bytes[ZdbBuf_Size<Small>{}];
  uint8_t				*available = bytes;

  Pool() : Zi::IOBufPool{Zi::IOBufType::TxTCP} {
    count = 1;
    size = sizeof(bytes);
    align = ZiIOBuf_Align;
  }
  uint8_t *alloc() override {
    auto ptr = available;
    available = nullptr;
    return ptr;
  }
  void free(uint8_t *ptr) override { available = ptr; }
};

struct Plugin : ZmHeap<Plugin>, ZiMxPlugin {
friend inline ZuStringT<"ZdbFBTest.Plugin"> ZmHeapID(Plugin *);
  using ZmHeap<Plugin>::operator new;
  using ZmHeap<Plugin>::operator delete;

  ZmRef<Pool>		pool = new Pool;
  Zi::IOBufType::T	reqType = Zi::IOBufType::App;
  unsigned		reqSize = 0, reqAlign = 0, reqCount = 0;

  Zi::IOBufPool *allocator(
    Zi::IOBufType::T type, unsigned size, unsigned align, unsigned count) override
  {
    reqType = type;
    reqSize = size;
    reqAlign = align;
    reqCount = count;
    return pool;
  }
  void start() override { }
  void stop() override { }
  void rx() override { }
  void listen(ZiListenFn, ZiFailFn, ZiConnectFn, ZiIP, uint16_t, unsigned,
    Zi::IOBufAllocator *, ZiCxnOptions) override { }
  void stopListening(ZiIP, uint16_t) override { }
  void connect(ZiConnectFn, ZiFailFn, ZiIPType::T, ZiIP, uint16_t, ZiIP, uint16_t,
    Zi::IOBufAllocator *, ZiCxnOptions) override { }
  void udp(ZiConnectFn, ZiFailFn, ZiIPType::T, ZiIP, uint16_t, ZiIP, uint16_t,
    Zi::IOBufAllocator *, ZiCxnOptions) override { }
  void recv(ZiConnection *) override { }
  void send(ZiConnection *) override { }
  void disconnect(ZiConnection *, bool) override { }
  void close(ZiConnection *, bool) override { }
  void wake() override { }
};

static void poolAllocation()
{
  ZuTestScope(poolAllocation);
  ZmRef<Plugin> transport = new Plugin;
  auto plugin = transport.ptr();
  ZiMultiplex mx{{}, ZuMv(transport)};
  auto alloc = tableBufAllocFn<Small>(&mx);
  ZuCheck(plugin->reqType == Zi::IOBufType::TxTCP);
  ZuCheck(plugin->reqSize == ZdbBuf_Size<Small>{});
  ZuCheck(plugin->reqAlign == ZiIOBuf_Align);
  ZuCheck(plugin->reqCount == ZiIOBuf_DefltCount);
  ZuCheck(alloc.allocator() && alloc.allocator()->pool == plugin->pool.ptr());
  auto buf = alloc();
  using Stub = Zi::IOBufStub<IOBuf, ZdbBuf_HeapID<Small>>;
  ZuCheck(bool(dynamic_cast<Stub *>(buf.ptr())));
  ZuCheck(buf && buf->registered() && buf->size == plugin->pool->size &&
    buf->data_() == plugin->pool->bytes && buf->skip == Zfb::Wire::MaxAlign);
  ZuCheck(!alloc());
  buf = {};
  auto reused = alloc();
  ZuCheck(reused && reused->data_() == plugin->pool->bytes &&
    reused->skip == Zfb::Wire::MaxAlign);
}

static void localAllocation()
{
  ZuTestScope(localAllocation);
  ZiMultiplex mx;
  auto alloc = appBufAllocFn(registerAppBufAllocator<Small>(&mx));
  ZuCheck(alloc && alloc.allocator() && alloc.allocator()->mx == &mx);
  auto buf = alloc();
  ZuCheck(buf && buf->builtin() && buf->allocator()->type == Zi::IOBufType::App &&
    buf->size >= ZdbBuf_Size<Small>{} && buf->skip == Zfb::Wire::MaxAlign);
}

static void run()
{
  ZuTestScope(buffers);
  ZiMultiplex mx{ZiMxParams{}};
  static_assert(ZdbBuf_Size<Small>{} == 256);
  static_assert(ZdbBuf_Size<Large>{} == 1024);
  static_assert(ZuIsSame<ZdbBuf_HeapID<Small>, ZuStringT<"Zdb.Test.Small">>{});
  static_assert(ZuIsSame<ZdbBuf_HeapID<Large>, ZuStringT<"Zdb.Test.Large">>{});
  auto first = tableBufAllocFn<Small>(&mx);
  auto second = tableBufAllocFn<Small>(&mx);
  auto large = tableBufAllocFn<Large>(&mx);
  ZuCheck(first.allocator() && second.allocator() && large.allocator());
  ZuCheck(first.allocator() != second.allocator());
  auto copied = first;
  ZuCheck(copied.allocator() == first.allocator());
  auto moved = ZuMv(copied);
  ZuCheck(moved.allocator() == first.allocator());
  IOBufAllocFn assigned;
  assigned = moved;
  ZuCheck(assigned.allocator() == first.allocator());
  assigned = IOBufAllocFn{};
  ZuCheck(!assigned && !assigned.allocator());
  auto a = first();
  auto b = second();
  auto c = large();
  ZuCheck(a && b && c);
  ZuCheck(a->size >= 256 && c->size >= 1024);
  ZuCheck(a->skip >= sizeof(Hdr));
  ZuCheck(!a->rep && !b->rep && !c->rep);
  ZuCheck(a->allocator() != b->allocator());
  auto ptr = a->data();
  Builder builder{ZuMv(a), Zfb::Wire::Align};
  builder.finish(saveMsg(builder,
    saveCommit(builder, "test", 42, 0), Msg::Tag::Commit));
  ZmRef<IOBuf> frame = saveHdr(builder);
  ZuCheck(frame && frame->data_() + Zfb::Wire::MaxAlign == ptr);
  ZuCheck(frame->hdr()->length == frame->length - sizeof(Hdr));
  auto txAllocator = mx.allocator<Zi::IOBufType::TxTCP, ZiIOBuf,
    Zdb_::HBBufSize, ZiIOBuf_DefltAlign, ZiIOBuf_HeapID, Zdb_::MaxBufSize>();
  auto firstSend = ZmRef<TxBuf>{new TxBuf{txAllocator, frame}};
  auto secondSend = ZmRef<TxBuf>{new TxBuf{txAllocator, frame}};
  auto frameData = frame->data();
  auto frameLength = frame->length;
  ZuCheck(firstSend->data() == frameData && secondSend->data() == frameData);
  firstSend->advance(sizeof(Hdr));
  ZuCheck(secondSend->data() == frameData && secondSend->length == frameLength);
  ZuCheck(frame->data() == frameData && frame->length == frameLength);
  firstSend = {}; secondSend = {};
  auto refs = frame->refCount();
  auto original = frame->data();
  auto hdr = frame->hdr();
  auto length = frame->length;
  auto view = ZmRef<RxBuf>{new RxBuf{frame}};
  frame->advance(sizeof(Hdr));
  ZuCheck(frame->refCount() == refs + 1);
  ZuCheck(view->data() == original && view->length == length);
  ZuCheck(view->hdr()->length == hdr->length);
  frame->advance(frame->length);
  ZuCheck(!frame->length && view->data() == original &&
    view->hdr()->length == length - sizeof(Hdr));
  ZuCheck(view->ensure(view->size + 1024));
  ZuCheck(!view->builtin());
  ZuCheck(view->backing && frame->refCount() == refs + 1);
  view = {};
  ZuCheck(frame->refCount() == refs);
  ZuCheck(hdr->length == length - sizeof(Hdr));
}

static void frameOrigin()
{
  ZuTestScope(frameOrigin);
  ZiMultiplex mx{ZiMxParams{}};
  auto alloc = tableBufAllocFn<Small>(&mx);
  Builder builder{alloc()};
  auto nested = builder.startNested();
  auto data = builder.endNested(nested, Zfb::save(builder, SchemaTest::Row{7, 11}));
  auto record = saveRecord(builder, "frame", 17, 23, 0, 1, data);
  builder.finish(saveMsg(builder, record, Msg::Tag::Replication));
  ZmRef<IOBuf> packet = saveHdr(builder);
  ZuCheck(packet && packet->skip &&
    reinterpret_cast<uint8_t *>(packet->hdr()) == packet->data());
  auto hdr = packet->hdr();
  auto span = packet->frameSpan();
  auto length = packet->length;
  ZmRef<RepBuf<SchemaTest::Row>> cached = new RepBuf<SchemaTest::Row>{packet};
  auto txAllocator = mx.allocator<Zi::IOBufType::TxTCP, ZiIOBuf,
    Zdb_::HBBufSize, ZiIOBuf_DefltAlign, ZiIOBuf_HeapID, Zdb_::MaxBufSize>();
  auto sending = ZmRef<TxBuf>{new TxBuf{txAllocator, packet}};
  sending->advance(length >> 1);
  ZuCheck(sending->data() == span.data() + (length >> 1));
  ZuCheck(packet->hdr() == hdr && packet->frameSpan() == span);
  ZuCheck(IOBuf_UNAxor(*packet) == 17 &&
    cached->fbo_().get<SchemaTest::ZfField(Row, id)>() == 7 &&
    cached->fbo_().get<SchemaTest::ZfField(Row, value)>() == 11);
  sending->advance(sending->length);
  ZuCheck(!sending->length && sending->data() == span.data() + length);
  ZuCheck(packet->hdr() == hdr && packet->frameSpan() == span &&
    packet->rep == cached.ptr());
  auto committed = record_(msg_(packet->hdr()));
  ZuCheck(committed.get<Msg::ZfField(Record, shard)>() == 1 &&
    committed.get<Msg::ZfField(Record, un)>() == 17 &&
    cached->fbo_().get<SchemaTest::ZfField(Row, value)>() == 11);
}

} // BufTest

static void heartbeat()
{
  ZuTestScope(heartbeat);
  DBState state{4};
  state.sn = (SN{1}<<80) + 17;
  state.add("orders", 0, 7);
  state.add("orders", 1, 11);
  Zfb::Buffer buf;
  Zfb::ArrayStorage<> storage{buf};
  Zfb::Builder builder{storage};
  auto body = Zfb::save(builder, Heartbeat{"self", 3, 2, &state});
  auto bytes = builder.finish(saveMsg(builder, body, Msg::Tag::Heartbeat));
  bool valid = !builder.failed() && Zfb::verify<Msg::Root>(bytes);
  ZuCheck(valid);
  if (!valid) return;
  auto hb = Zdb_::hb(Zfb::view<Msg::Root>(bytes));
  ZuCheck(hb.get<Msg::ZfField(Heartbeat, host)>() == "self");
  ZuCheck(hb.get<Msg::ZfField(Heartbeat, state)>() == 3);
  ZuCheck(hb.get<Msg::ZfField(Heartbeat, nShards)>() == 2);
  auto wire = hb.get<Msg::ZfField(Heartbeat, dbState)>();
  ZuCheck(wire.get<Msg::ZfField(DBState, sn)>() == state.sn);
  ZuCheck(wire.get<Msg::ZfField(DBState, tableStates)>().length() == 2);

  DBState peer{4};
  peer.sn = state.sn + 1;
  peer.add("orders", 0, 9);
  peer.add("other", 1, 13);
  auto load = Zfb::handler(Zfb::View<DBState>{wire.data()});
  load.load(peer);
  ZuCheck(peer.sn == state.sn && peer.count_() == 3);
  auto first = peer.find("orders", 0);
  auto second = peer.find("orders", 1);
  auto other = peer.find("other", 1);
  ZuCheck(first && first->p<1>() == 9);
  ZuCheck(second && second->p<1>() == 11);
  ZuCheck(other && other->p<1>() == 13);
  load.load(peer);
  ZuCheck(peer.count_() == 3);

  // Ordinary borrowed message data can also load through the hash adapter.
  builder.clear();
  Msg::TableState row{"orders", 15, 0};
  ZuArray<const Msg::TableState *, 1> rows;
  rows.push(&row);
  bytes = builder.finish(Zfb::save(builder, Msg::DBState{23, rows}));
  valid = !builder.failed() && Zfb::verify<DBState>(bytes);
  ZuCheck(valid);
  if (!valid) return;
  Zfb::handler<DBState>(bytes).load(peer);
  first = peer.find("orders", 0);
  ZuCheck(peer.sn == 23 && peer.count_() == 3 && first && first->p<1>() == 15);
  buf.null();
  ZuCheck(peer.find("orders", 1) && peer.find("other", 1));
}

static void heartbeatPrint()
{
  ZuTestScope(heartbeatPrint);
  Msg::TableState orders{"orders", 11, 1}, other{"other", 7, 0};
  ZtArray<const Msg::TableState *, ZtArrayHeapID<"Zdb.Test.FB.Rows">> rows{&orders, &other};
  Msg::DBState state{23, rows};
  Zfb::Buffer buf;
  Zfb::ArrayStorage<> storage{buf};
  Zfb::Builder builder{storage};
  auto bytes = builder.finish(Zfb::save(builder,
    Msg::Heartbeat{"self", HostState::Active, 2, &state}));
  ZtString text;
  text << HB_Print{Zfb::view<Msg::Heartbeat>(bytes)};
  ZuCheck(text == "{host=self state=Active dbState={sn=23 "
    "dbs=[{orders.1,11},{other.0,7}]}}");

  builder.clear();
  state.tableStates = {};
  bytes = builder.finish(Zfb::save(builder,
    Msg::Heartbeat{"self", HostState::Active, 2, &state}));
  text = ZtString{};
  text << HB_Print{Zfb::view<Msg::Heartbeat>(bytes)};
  ZuCheck(text == "{host=self state=Active dbState={sn=23 dbs=[]}}");
}

static void empty()
{
  ZuTestScope(empty);
  DBState state{4};
  state.sn = 19;
  Zfb::Buffer buf;
  Zfb::ArrayStorage<> storage{buf};
  Zfb::Builder builder{storage};
  auto bytes = builder.finish(Zfb::save(builder, state));
  bool valid = !builder.failed() && Zfb::verify<Msg::DBState>(bytes);
  ZuCheck(valid);
  if (!valid) return;
  auto wire = Zfb::view<Msg::DBState>(bytes);
  ZuCheck(wire.get<Msg::ZfField(DBState, sn)>() == 19);
  ZuCheck(!wire.get<Msg::ZfField(DBState, tableStates)>().length());

  builder.clear();
  bytes = builder.finish(Zfb::save<ZuFacet::FB, ZuAlwaysFalse>(builder, state));
  valid = !builder.failed() && Zfb::verify<Msg::DBState>(bytes);
  ZuCheck(valid);
  if (!valid) return;
  wire = Zfb::view<Msg::DBState>(bytes);
  ZuCheck(!wire.has<Msg::ZfField(DBState, sn)>());
  ZuCheck(!wire.has<Msg::ZfField(DBState, tableStates)>());

  builder.clear();
  bytes = builder.finish(Zfb::save(builder, Heartbeat{"self", 3, 2, nullptr}));
  valid = !builder.failed() && Zfb::verify<Msg::Heartbeat>(bytes);
  ZuCheck(valid);
  if (!valid) return;
  auto hb = Zfb::view<Msg::Heartbeat>(bytes);
  auto absent = hb.get<Msg::ZfField(Heartbeat, dbState)>();
  ZuCheck(!absent);
  state.add("orders", 0, 7);
  Zfb::handler(Zfb::View<DBState>{absent.data()}).load(state);
  ZuCheck(state.sn == ZuCmp<SN>::null() && state.count_() == 1);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(SchemaTest::run);
  ZuTestCall(SchemaTest::cachedFields);
  ZuTestCall(BufTest::poolAllocation);
  ZuTestCall(BufTest::localAllocation);
  ZuTestCall(BufTest::run);
  ZuTestCall(BufTest::frameOrigin);
  ZuTestCall(heartbeat);
  ZuTestCall(heartbeatPrint);
  ZuTestCall(empty);
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZfixTestAllocator.hh"

#include <zof/ZuPtr.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>
#include <zof/ZiTx.hh>
#include <zof/ZfixTxMsg.hh>
#include <zof/ZfixRxMsg.hh>

static ZmRef<ZiIOBuf> frameBuf() {
  using Allocator = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize>;
  return ZfixTest::Allocator<Allocator>::get()->allocBuf();
}

using namespace ZuTestUtil;
using namespace Zfix;
using namespace Zfix::Fmt;

struct Order {
  ZuCSpan	id;
  ZuCSpan	data;
};

ZfStruct(, (Order),
  (id, (FIX::ID<11>), String),
  (data, (FIX::ID<58>), String));
using OrderFIX = ZuTypeConcat<SessionFields<Order>, ZfFields_Order>;
OrderFIX ZuFields_(Order *, ZuFacet::FIX *);
ZfStructImpl(Order);
ZfStructImpl(Order, FIX);
using OrderMsg = MT<Order, "D">;

class ArchiveOnly {
public:
  inline static unsigned	getters = 0;
  inline static unsigned	constructed = 0;

  ArchiveOnly(void *, int value) : m_value{value} { ++constructed; }

  int value() const { ++getters; return m_value; }
private:
  int				m_value;
};

ZfStruct(, (ArchiveOnly),
  ((value, RdFn), (FIX::ID<38>, Required, Keys<0>), Int32));
using ArchiveOnlyFIX = ZuTypeConcat<SessionFields<ArchiveOnly>, ZfFields_ArchiveOnly>;
ArchiveOnlyFIX ZuFields_(ArchiveOnly *, ZuFacet::FIX *);
ZfStructImpl(ArchiveOnly);
ZfStructImpl(ArchiveOnly, FIX);
using ArchiveMsg = MT<ArchiveOnly, "D">;

struct Party {
  ZuCSpan	id;
  int		role = 0;
};

ZfStruct(, (Party, FIX),
  (id, (FIX::ID<448>, Required), String),
  (role, (FIX::ID<452>, Required), Int32));
ZfStructImpl(Party);
ZfStructImpl(Party, FIX);
struct Parties : ZtArray<Party, ZtArrayHeapID<"Zfix.ArchiveParties">> {
  ZuDerive_(Parties, (ZtArray<Party, ZtArrayHeapID<"Zfix.ArchiveParties">>));
};

struct GroupOrder {
  Parties	parties;
};

ZfStruct(, (GroupOrder), (parties, (FIX::ID<453>), UDTVec));
using GroupOrderFIX = ZuTypeConcat<SessionFields<GroupOrder>, ZfFields_GroupOrder>;
GroupOrderFIX ZuFields_(GroupOrder *, ZuFacet::FIX *);
ZfStructImpl(GroupOrder);
ZfStructImpl(GroupOrder, FIX);
using GroupMsg = MT<GroupOrder, "D">;

struct ArchiveComponent : ZmHeap<ArchiveComponent> {
friend ZuStringT<"Zfix.ArchiveComponent"> ZmHeapID(ArchiveComponent *);
  int	value = 0;
};

ZfStruct(, (ArchiveComponent, FIX), (value, (FIX::ID<21>, Required), Int32));
ZfStructImpl(ArchiveComponent);
ZfStructImpl(ArchiveComponent, FIX);
struct WithComponent {
  ZuPtr<ArchiveComponent>	component;
};

ZfStruct(, (WithComponent), (component, , UDT));
using WithComponentFIX = ZuTypeConcat<SessionFields<WithComponent>, ZfFields_WithComponent>;
WithComponentFIX ZuFields_(WithComponent *, ZuFacet::FIX *);
ZfStructImpl(WithComponent);
ZfStructImpl(WithComponent, FIX);
using ComponentMsg = MT<WithComponent, "D">;

static TxConfig config() {
  SessionConfig session;
  session.identity.version = Version::V4_4;
  session.identity.local = "CLIENT"; session.identity.peer = "SERVER";
  return txConfig(session);
}
static TxContext context() {
  return {.seqNo = 7,
    .sendingTime = ZuDateTime{ZuDateTimeScan::FIX{}, "20261027-12:34:56"}};
}
static ZmRef<RxQueue::Node> metadata(const FrameView &frame) {
  ZmRef<RxQueue::Node> node = new RxQueue::Node;
  auto &input = node->data();
  input.frame = frame;
  readSession(input);
  return node;
}

static void retained()
{
  ZuTestScope(retained);
  Error error;
  auto payload = TxBody::encode<OrderMsg>(ZfixTest::sampleBodyAllocator(), Order{"abc",
      ZuCSpan{"ABCD"}}, 91, error);
  ZuCheck(payload && !error && payload->id() == 91 && payload->msgType() == "D");
  constexpr char Original[] = "11=abc\1" "58=ABCD\1";
  ZuCheck(payload->body() == Original && !payload->administrative());
  auto h = context();
  auto wire = txFrame(frameBuf(), *payload, config(), h, error);
  ZuCheck(wire && !error);
  auto parsed = frame(ZuCSpan{wire->cspan()});
  MessageHandler<Order> decoded{parsed.view};
  auto order = decoded.ctor();
  ZuCheck(decoded.valid() && order.id == "abc" && order.data == ZuCSpan{"ABCD"});
  auto original = metadata(parsed.view);
  ZuCheck(original->data().seqNo == 7 && original->data().sendingTime == h.sendingTime);

  // Transport mutation and partial-send cursor changes cannot touch history.
  memset(wire->data(), 'X', wire->length);
  wire->advance(9);
  ZuCheck(payload->body() == Original);
  h.possDup = true;
  h.origSendingTime = h.sendingTime;
  h.sendingTime = ZuDateTime{ZuDateTimeScan::FIX{}, "20261027-13:00:00"};
  auto replay = txFrame(frameBuf(), *payload, config(), h, error);
  ZuCheck(replay && !error);
  MessageHandler<Order> restored{frame(ZuCSpan{replay->cspan()}).view};
  auto got = restored.ctor();
  ZuCheck(restored.valid() && got.id == "abc" && got.data == ZuCSpan{"ABCD"});
  auto replayNode = metadata(frame(replay->cspan()).view);
  auto &replayHeader = replayNode->data();
  ZuCheck(replayHeader.seqNo == 7 && replayHeader.possDup &&
    replayHeader.origSendingTime == h.origSendingTime &&
    replayHeader.sendingTime == h.sendingTime);
}

static void controls()
{
  ZuTestScope(controls);
  Error error;
  Session::Msg value;
  value.p<Session::HeartBt>(Session::HeartBt{});
  auto heartbeat = TxBody::control(ZfixTest::sampleBodyAllocator(), value, error);
  ZuCheck(heartbeat && !error && !heartbeat->body().length());
  ZuCheck(heartbeat->administrative());
  auto encoded = txFrame(frameBuf(), *heartbeat, config(), context(), error);
  ZuCheck(encoded && !error);
  Session::Msg got;
  auto input = metadata(frame(encoded->cspan()).view);

  ZuCheck(!Session::read(frame(ZuCSpan{encoded->cspan()}).view, got));
  ZuCheck(got.type() == Session::Msg::Index<Session::HeartBt>{} && input->data().seqNo == 7);
  value.p<Session::Reject>(Session::Reject{});
  auto &reject = value.p<Session::Reject>();
  reject.refSeqNo = 4;
  reject.reason = 5;
  auto body = TxBody::control(ZfixTest::sampleBodyAllocator(), value, error);
  ZuCheck(body && !error && body->administrative());
  ZuCheck(body->body() == "45=4\1" "373=5\1");
  value.p<Session::Logon>(Session::Logon{});
  auto invalid = TxBody::control(ZfixTest::sampleBodyAllocator(), value, error,
      Transport::FIXT11);
  ZuCheck(!invalid && error.code == ErrorCode::Required && error.tag == 1137);
  using ReservedMsg = MT<Order, "0">;
  auto reserved = TxBody::encode<ReservedMsg>(ZfixTest::sampleBodyAllocator(), Order{}, 1, error);
  ZuCheck(!reserved && error.code == ErrorCode::Reserved && error.tag == 35);
}

static void jumbo()
{
  ZuTestScope(jumbo);
  using Bytes = ZtArray<char, ZtArrayHeapID<"Zfix.TxMsgTest">>;
  Bytes bytes;
  unsigned n = ZiIOBuf_DefltSize<<3; // cross built-in pool capacity repeatedly
  bytes.length(n, false);
  for (unsigned i = 0; i < n; ++i) bytes[i] = 'A' + i % 26;
  Error error;
  Order order{"large", bytes};
  auto body = TxBody::encode<OrderMsg>(ZfixTest::sampleBodyAllocator(), order, 92, error);
  ZuCheck(body && !error && body->body().length() > n && body->size > ZiIOBuf_DefltSize);
  if (!body) return;
  auto output = txFrame(frameBuf(), *body, config(), context(), error);
  ZuCheck(output && !error && output->size > ZiIOBuf_DefltSize);
  MessageHandler<Order> decoder{frame(ZuCSpan{output->cspan()}).view};
  auto restored = decoder.ctor();
  ZuCheck(decoder.valid() && restored.data == order.data && restored.id == order.id);
  Limits limits;
  limits.frameBytes = output->length;
  auto exact = txFrame(frameBuf(), *body, config(), context(), error, limits);
  ZuCheck(exact && !error && exact->length == output->length);
  --limits.frameBytes;
  auto shortOut = txFrame(frameBuf(), *body, config(), context(), error, limits);
  ZuCheck(!shortOut && error.code == ErrorCode::Size);
  limits = {};
  limits.fieldBytes = n - 1;
  auto tooLong = TxBody::encode<OrderMsg>(ZfixTest::sampleBodyAllocator(), order, 93, error,
      limits);
  ZuCheck(!tooLong && error.code == ErrorCode::Size && error.tag == 58);
}

static void failures()
{
  ZuTestScope(failures);
  Error error;
  auto bad = TxBody::encode<OrderMsg>(ZfixTest::sampleBodyAllocator(), Order{"bad\1value", {}},
      1, error);
  ZuCheck(bad && !error);
  auto valid = TxBody::encode<OrderMsg>(ZfixTest::sampleBodyAllocator(), Order{"abc", {}}, 1,
      error);
  ZuCheck(valid && !error);
  auto h = context();
  h.seqNo = 0;
  auto noSequence = txFrame(frameBuf(), *valid, config(), h, error);
  ZuCheck(noSequence && !error);
  h = context();
  h.possDup = true;
  auto noOriginal = txFrame(frameBuf(), *valid, config(), h, error);
  ZuCheck(noOriginal && !error);
  h.origSendingTime = ZuDateTime{ZuDateTimeScan::FIX{}, "20261027-13:00:00"};
  auto futureOriginal = txFrame(frameBuf(), *valid, config(), h, error);
  ZuCheck(futureOriginal && !error);
  // Long declared versions must grow the envelope headroom before body output.
  ZtString<ZtStringHeapID<"Zfix.TxMsgTest">> version;
  version.ensure(ZiIOBuf_DefltSize<<1);
  for (unsigned i = 0; i < (ZiIOBuf_DefltSize<<1); ++i) version << 'V';
  h = context(); auto longConfig = config(); longConfig.beginString = version;
  auto longVersion = txFrame(frameBuf(), *valid, longConfig, h, error);
  ZuCheck(longVersion && !error);
  auto parsed = frame(ZuCSpan{longVersion->cspan()});
  ZuCheck(parsed.state == FrameState::Complete && parsed.view.beginString == version);
}

static void archive()
{
  ZuTestScope(archive);
  Error error;
  ArchiveOnly::getters = ArchiveOnly::constructed = 0;
  // Leading zeros and unknown extensions must survive without normalization.
  constexpr char Original[] = "38=0007\1" "9000=opaque\1";
  auto body = TxBody::restore<ArchiveMsg>(ZfixTest::sampleBodyAllocator(), Original, 83, error);
  ZuCheck(body && !error && body->id() == 83 && body->body() == Original);
  ZuCheck(!ArchiveOnly::getters && !ArchiveOnly::constructed);
  auto h = context(); h.possDup = true; h.origSendingTime = h.sendingTime;
  auto wire = txFrame(frameBuf(), *body, config(), h, error);
  ZuCheck(wire && !error && ZuCSpan{wire->cspan()}.find(Original) >= 0);
  auto bad = TxBody::restore<ArchiveMsg>(ZfixTest::sampleBodyAllocator(), "38=bad\1", 84, error);
  ZuCheck(bad && !error);
  bad = TxBody::restore<ArchiveMsg>(ZfixTest::sampleBodyAllocator(), "9000=opaque\1", 84, error);
  ZuCheck(!bad && error.code == ErrorCode::Required && error.tag == 38);
  bad = TxBody::restore<ArchiveMsg>(ZfixTest::sampleBodyAllocator(), "38=7\1" "49=INJECT\1", 84,
      error);
  ZuCheck(!bad && error.code == ErrorCode::Reserved && error.tag == 49);
  ZuCheck(!ArchiveOnly::getters && !ArchiveOnly::constructed);

  ZtString<ZtStringHeapID<"Zfix.ArchiveInput">> borrowed = ZuCSpan{Original};
  auto owned = TxBody::restore<ArchiveMsg>(ZfixTest::sampleBodyAllocator(), borrowed, 86, error);
  borrowed.clear(); borrowed << "reused storage";
  ZuCheck(owned && !error && owned->body() == Original);

  constexpr char Text[] = "11=abc\1" "58=ABCD\1";
  auto data = TxBody::restore<OrderMsg>(ZfixTest::sampleBodyAllocator(), Text, 85, error);
  ZuCheck(data && !error && data->body() == Text);
  auto output = txFrame(frameBuf(), *data, config(), context(), error);
  MessageHandler<Order> decoded{frame(ZuCSpan{output->cspan()}).view};
  auto got = decoded.ctor();
  ZuCheck(decoded.valid() && got.id == "abc" && got.data == ZuCSpan{"ABCD"});
  Limits limits;
  limits.frameBytes = (sizeof(Text) - 1);
  auto oversized = TxBody::restore<OrderMsg>(ZfixTest::sampleBodyAllocator(), Text, 85, error,
      limits);
  ZuCheck(!oversized && error.code == ErrorCode::Size);
  limits = {};
  limits.parseBytes = 0;
  auto zeroIndex = TxBody::restore<OrderMsg>(ZfixTest::sampleBodyAllocator(), Text, 85, error,
      limits);
  ZuCheck(!zeroIndex && error.code == ErrorCode::Size);
  limits.parseBytes = Schema<Order, ZuFacet::FIX>::Leaves::N * sizeof(Position) - 1;
  auto shortIndex = TxBody::restore<OrderMsg>(ZfixTest::sampleBodyAllocator(), Text, 85, error,
      limits);
  ZuCheck(!shortIndex && error.code == ErrorCode::Size);
  ++limits.parseBytes;
  auto exactIndex = TxBody::restore<OrderMsg>(ZfixTest::sampleBodyAllocator(), Text, 85, error,
      limits);
  ZuCheck(exactIndex && !error && exactIndex->body() == Text);
}

static void archiveGroups()
{
  ZuTestScope(archiveGroups);
  Error error;
  constexpr char Original[] = "453=2\1" "448=FIRST\1" "452=01\1" "448=SECOND\1" "452=02\1";
  auto body = TxBody::restore<GroupMsg>(ZfixTest::sampleBodyAllocator(), Original, 11, error);
  ZuCheck(body && !error && body->body() == Original);
  auto incomplete = TxBody::restore<GroupMsg>(ZfixTest::sampleBodyAllocator(),
      "453=1\1" "448=FIRST\1", 11, error);
  ZuCheck(!incomplete && error.code == ErrorCode::Required && error.tag == 452);
  auto malformed = TxBody::restore<GroupMsg>(ZfixTest::sampleBodyAllocator(),
      "453=1\1" "448=FIRST\1" "452=x\1", 11, error);
  ZuCheck(malformed && !error);
  auto absent = TxBody::restore<ComponentMsg>(ZfixTest::sampleBodyAllocator(), {}, 12, error);
  ZuCheck(absent && !error && !absent->body().length());
  auto present = TxBody::restore<ComponentMsg>(ZfixTest::sampleBodyAllocator(), "21=7\1", 12,
      error);
  ZuCheck(present && !error);
}

static void archiveControls()
{
  ZuTestScope(archiveControls);
  Error error;
  constexpr char Original[] = "45=0007\1" "373=05\1" "58=stored\1";
  auto reject = TxBody::restoreControl(ZfixTest::sampleBodyAllocator(), "3", Original, 0, error);
  ZuCheck(reject && !error && reject->body() == Original && reject->administrative());
  auto hb = TxBody::restoreControl(ZfixTest::sampleBodyAllocator(), "0", {}, 0, error);
  ZuCheck(hb && !error && !hb->body().length() && hb->administrative());
  auto bad = TxBody::restoreControl(ZfixTest::sampleBodyAllocator(), "3", "45=0\1", 0, error);
  ZuCheck(bad && !error);
  bad = TxBody::restoreControl(ZfixTest::sampleBodyAllocator(), "1", {}, 0, error);
  ZuCheck(!bad && error.code == ErrorCode::Required && error.tag == 112);
  bad = TxBody::restoreControl(ZfixTest::sampleBodyAllocator(), "D", "11=abc\1", 0, error);
  ZuCheck(!bad && error.code == ErrorCode::Unresolved && error.tag == 35);
  using RejectMsg = MT<Session::Reject, "3">;
  bad = TxBody::restore<RejectMsg>(ZfixTest::sampleBodyAllocator(), Original, 0, error);
  ZuCheck(!bad && error.code == ErrorCode::Reserved && error.tag == 35);
}

// An unmodeled root selector follows a group with distinct field tags.
struct KeyParty {
  Party		party;
  ZuCSpan	kind;
};

ZfStruct(, (KeyParty, FIX), (party, , UDT),
  (kind, (FIX::ID<9003>, Required), String));
ZfStructImpl(KeyParty);
ZfStructImpl(KeyParty, FIX);
struct KeyParties : ZtArray<KeyParty, ZtArrayHeapID<"Zfix.ArchiveKeys">> {
  ZuDerive_(KeyParties, (ZtArray<KeyParty, ZtArrayHeapID<"Zfix.ArchiveKeys">>));
};

struct KeyOrder {
  KeyParties	parties;
};

ZfStruct(, (KeyOrder, FIX), (parties, (FIX::ID<453>), UDTVec));
ZfStructImpl(KeyOrder);
ZfStructImpl(KeyOrder, FIX);

static void archiveGroupKey()
{
  ZuTestScope(archiveGroupKey);
  using Selected = MT<KeyOrder, "D", ZuFacet::FIX, Discrim<150, "A">>;
  KeyOrder order;
  order.parties.push(KeyParty{{"p", 3}, "A"});
  Error error;
  auto encoded = TxBody::encode<Selected>(ZfixTest::sampleBodyAllocator(), order, 42, error);
  constexpr char Bytes[] = "453=1\1" "448=p\1" "452=3\1" "9003=A\1" "150=A\1";
  ZuCheck(encoded && !error && encoded->body() == Bytes);
  auto restored = TxBody::restore<Selected>(ZfixTest::sampleBodyAllocator(), Bytes, 42, error);
  ZuCheck(restored && encoded && !error &&
    restored->body() == encoded->body() && restored->id() == 42);
  auto missing = TxBody::restore<Selected>(
    ZfixTest::sampleBodyAllocator(), "453=1\1" "448=p\1" "452=3\1" "9003=A\1", 42, error);
  ZuCheck(!missing && error.code == ErrorCode::Required && error.tag == 150);
  auto wrong = TxBody::restore<Selected>(
    ZfixTest::sampleBodyAllocator(), "453=1\1" "448=p\1" "452=3\1" "9003=A\1" "150=B\1", 42,
        error);
  ZuCheck(!wrong && error.code == ErrorCode::Unresolved && error.tag == 150);
}

static void archiveSelector()
{
  ZuTestScope(archiveSelector);
  using Selected = MT<GroupOrder, "D", ZuFacet::FIX, Discrim<150, "A">>;
  Error error;
  constexpr char Bytes[] = "453=1\1" "448=p\1" "452=3\1" "150=A\1";
  auto saved = TxBody::restore<Selected>(ZfixTest::sampleBodyAllocator(), Bytes, 42, error);
  ZuCheck(saved && !error && saved->body() == Bytes);
  auto missing = TxBody::restore<Selected>(ZfixTest::sampleBodyAllocator(),
      "453=1\1" "448=p\1" "452=3\1", 42, error);
  ZuCheck(!missing && error.code == ErrorCode::Required && error.tag == 150);
  auto duplicate = TxBody::restore<Selected>(
    ZfixTest::sampleBodyAllocator(), "150=A\1" "453=1\1" "448=p\1" "452=3\1" "150=A\1", 42,
        error);
  ZuCheck(!duplicate && error.code == ErrorCode::Duplicate && error.tag == 150);
  auto unordered = TxBody::restore<Selected>(
    ZfixTest::sampleBodyAllocator(), "150=A\1" "453=1\1" "452=3\1" "448=p\1", 42, error);
  ZuCheck(!unordered && error.code == ErrorCode::Group);
  using NoCtor = MT<ArchiveOnly, "D", ZuFacet::FIX, Discrim<150, "A">>;
  ArchiveOnly::constructed = ArchiveOnly::getters = 0;
  auto checked = TxBody::restore<NoCtor>(ZfixTest::sampleBodyAllocator(), "38=7\1" "150=A\1", 42,
      error);
  ZuCheck(checked && !error && !ArchiveOnly::constructed && !ArchiveOnly::getters);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(retained);
  ZuTestCall(controls);
  ZuTestCall(jumbo);
  ZuTestCall(failures);
  ZuTestCall(archive);
  ZuTestCall(archiveGroups);
  ZuTestCall(archiveControls);
  ZuTestCall(archiveSelector);
  ZuTestCall(archiveGroupKey);
  return 0;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZmPQueue unit test

#include <stdlib.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuObject.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuTuple.hh>

#include <zof/ZmPQueue.hh>
#include <zof/ZmNoLock.hh>

// zverify(disable: allocation_in_loop)

using namespace ZuTestUtil;

using Msg_Data = ZuTuple<uint32_t, uint64_t>;
struct Msg : public ZuObject, public Msg_Data {
  using Msg_Data::Msg_Data;
  using Msg_Data::operator =;
  Msg(const Msg_Data &v) : Msg_Data(v) { }
  Msg(Msg_Data &&v) : Msg_Data(ZuMv(v)) { }
  uint32_t key() const { return p<0>(); }
  uint64_t length() const { return p<1>(); }
  uint64_t clipHead(uint64_t length) {
    p<0>() += length;
    return p<1>() -= length;
  }
  uint64_t clipTail(uint64_t length) {
    return p<1>() -= length;
  }
  template <typename I>
  void write(const I &) { }
  unsigned elems() const { return 1; }
};

ZmPQueueDerive(PQueue, Msg,
  ZmPQueueNode<Msg, ZmPQueueBits<1, ZmPQueueLevels<4>>>);

using QMsg = PQueue::Node;

using PQueueDefault = ZmPQueue<Msg, PQueue_NTP>;
using PQueueExplicit = ZmPQueue<Msg, PQueue_NTP, PQueue_Node, PQueue>;
ZuAssert((ZuIsSame<PQueue::Impl, PQueue>{}));
ZuAssert((ZuIsSame<PQueue::Node, PQueue_Node>{}));
ZuAssert((ZuIsSame<PQueueExplicit::Node, PQueue::Node>{}));
ZuAssert((ZuIsSame<PQueueExplicit::NodeRef, PQueue::NodeRef>{}));
ZuAssert((ZuIsSame<PQueueExplicit::NodeMvRef, PQueue::NodeMvRef>{}));
ZuAssert((sizeof(PQueue::Node) == sizeof(PQueueDefault::Node)));
ZuAssert((alignof(PQueue::Node) == alignof(PQueueDefault::Node)));

ZmPQueueDerive(NoOverlapPQueue, Msg,
  ZmPQueueNode<Msg, ZmPQueueStats<false,
    ZmPQueueOverlap<false, ZmPQueueBits<3, ZmPQueueLevels<3>>>>>);

using NoOverlapQMsg = NoOverlapPQueue::Node;

using PlainMsg_Data = ZuTuple<uint32_t, uint64_t>;
struct PlainMsg : public PlainMsg_Data {
  using PlainMsg_Data::PlainMsg_Data;
  using PlainMsg_Data::operator =;
  PlainMsg(const PlainMsg_Data &v) : PlainMsg_Data(v) { }
  PlainMsg(PlainMsg_Data &&v) : PlainMsg_Data(ZuMv(v)) { }
  uint32_t key() const { return p<0>(); }
  uint64_t length() const { return p<1>(); }
  uint64_t clipHead(uint64_t length) {
    p<0>() += length;
    return p<1>() -= length;
  }
  uint64_t clipTail(uint64_t length) {
    return p<1>() -= length;
  }
  template <typename I>
  void write(const I &) { }
};

ZmPQueueDerive(PlainPQueue, PlainMsg,
  ZmPQueueBits<1, ZmPQueueLevels<3>>);

using PlainQMsg = PlainPQueue::Node;

using WriteMsg_Data = ZuTuple<uint32_t, uint64_t, unsigned>;
struct WriteMsg : public ZuObject, public WriteMsg_Data {
  using WriteMsg_Data::WriteMsg_Data;
  using WriteMsg_Data::operator =;
  WriteMsg(const WriteMsg_Data &v) : WriteMsg_Data(v) { }
  WriteMsg(WriteMsg_Data &&v) : WriteMsg_Data(ZuMv(v)) { }
  uint32_t key() const { return p<0>(); }
  uint64_t length() const { return p<1>(); }
  unsigned value() const { return p<2>(); }
  uint64_t clipHead(uint64_t length) {
    p<0>() += length;
    return p<1>() -= length;
  }
  uint64_t clipTail(uint64_t length) {
    return p<1>() -= length;
  }
  template <typename I>
  void write(const I &i) { p<2>() = i.value(); }
};

ZmPQueueDerive(WritePQueue, WriteMsg,
  ZmPQueueNode<WriteMsg, ZmPQueueBits<1, ZmPQueueLevels<3>>>);

ZmPQueueDerive(NoWritePQueue, WriteMsg,
  ZmPQueueNode<WriteMsg, ZmPQueueOverwrite<false,
    ZmPQueueBits<1, ZmPQueueLevels<3>>>>);

using WriteQMsg = WritePQueue::Node;
using NoWriteQMsg = NoWritePQueue::Node;

void testItemHelpers()
{
  ZuTestScope(testItemHelpers);

  const Msg_Data msgData{1, 5};
  Msg msgCopy{msgData};
  Msg_Data msgMoveData{2, 6};
  Msg msgMove{ZuMv(msgMoveData)};
  msgCopy.write(msgMove);
  ZuCheck(msgCopy.elems() == 1);
  ZuCheck(msgCopy.key() == 1 && msgCopy.length() == 5);
  ZuCheck(msgMove.key() == 2 && msgMove.length() == 6);

  const PlainMsg_Data plainData{10, 5};
  PlainMsg plainCopy{plainData};
  PlainMsg_Data plainMoveData{20, 6};
  PlainMsg plainMove{ZuMv(plainMoveData)};
  plainCopy.write(plainMove);
  ZuCheck(plainCopy.clipHead(2) == 3);
  ZuCheck(plainCopy.key() == 12 && plainCopy.length() == 3);
  ZuCheck(plainCopy.clipTail(1) == 2);
  ZuCheck(plainCopy.key() == 12 && plainCopy.length() == 2);
  ZuCheck(plainMove.key() == 20 && plainMove.length() == 6);

  const WriteMsg_Data writeData{30, 5, 1};
  WriteMsg writeCopy{writeData};
  WriteMsg_Data writeMoveData{40, 6, 2};
  WriteMsg writeMove{ZuMv(writeMoveData)};
  writeCopy.write(writeMove);
  ZuCheck(writeCopy.value() == 2);
  ZuCheck(writeCopy.clipHead(1) == 4);
  ZuCheck(writeCopy.key() == 31 && writeCopy.length() == 4);
  ZuCheck(writeCopy.clipTail(2) == 2);
  ZuCheck(writeCopy.key() == 31 && writeCopy.length() == 2);
  ZuCheck(writeMove.key() == 40 && writeMove.length() == 6 &&
    writeMove.value() == 2);
}

void head(PQueue &q, uint32_t seqNo)
{
  log("head ", seqNo);
  q.head(seqNo);
}
void dequeue(PQueue &q)
{
  while (ZmRef<QMsg> msg = q.dequeue())
    log("process ", msg->Msg::key(), ", ", msg->length());
}
void add(PQueue &q, uint32_t seqNo, uint64_t length)
{
  log("send ", seqNo, ", ", length);
  auto result = q.rotate(ZmRef<QMsg>(new QMsg(ZuFwdTuple(seqNo, length))));
  ZmRef<QMsg> msg = ZuMv(result.template p<1>());
  log("send - head ", q.head(),
      " gap ", q.gap().key(),
      ", ", q.gap().length());
  while (msg) {
    log("send - process ", msg->Msg::key(), ", ", msg->length());
    msg = q.dequeue();
    log("send - head ", q.head(),
	" gap ", q.gap().key(),
	", ", q.gap().length());
  }
}

void testIterators()
{
  ZuTestScope(testIterators);

  PQueue q(0);
  q.add(new QMsg(ZuFwdTuple(0, 1)));
  q.add(new QMsg(ZuFwdTuple(2, 2)));
  q.add(new QMsg(ZuFwdTuple(5, 1)));
  ZuCheck(q.verify());
  ZuCheck(q.has(0) && !q.has(1) && q.has(3) &&
    !q.has(4) && q.has(5) && !q.has(6));

  {
    auto i = q.citer();
    uint32_t keys[3]{};
    uint64_t lengths[3]{};
    unsigned n = 0;
    while (auto node = i()) {
      ZuCheck(n < 3);
      keys[n] = node->data().key();
      lengths[n] = node->data().length();
      ++n;
    }
    ZuCheck(n == 3 &&
      keys[0] == 0 && lengths[0] == 1 &&
      keys[1] == 2 && lengths[1] == 2 &&
      keys[2] == 5 && lengths[2] == 1);
  }

  {
    auto i = q.citer(3);
    auto node = i();
    ZuCheck(node && node->data().key() == 2 &&
      node->data().length() == 2);
    node = i();
    ZuCheck(node && node->data().key() == 5);
    ZuCheck(!i());
  }

  {
    auto i = q.citer(4);
    auto node = i();
    ZuCheck(node && node->data().key() == 5);
    ZuCheck(!i());
  }

  {
    auto i = q.citer(6);
    ZuCheck(!i());
  }

  {
    auto i = q.rciter();
    uint32_t keys[3]{};
    uint64_t lengths[3]{};
    unsigned n = 0;
    while (auto node = i()) {
      ZuCheck(n < 3);
      keys[n] = node->data().key();
      lengths[n] = node->data().length();
      ++n;
    }
    ZuCheck(n == 3 &&
      keys[0] == 5 && lengths[0] == 1 &&
      keys[1] == 2 && lengths[1] == 2 &&
      keys[2] == 0 && lengths[2] == 1);
  }

  {
    auto i = q.rciter(4);
    auto node = i();
    ZuCheck(node && node->data().key() == 2 &&
      node->data().length() == 2);
    node = i();
    ZuCheck(node && node->data().key() == 0);
    ZuCheck(!i());
  }

  {
    auto i = q.rciter(6);
    auto node = i();
    ZuCheck(node && node->data().key() == 5);
    node = i();
    ZuCheck(node && node->data().key() == 2);
    node = i();
    ZuCheck(node && node->data().key() == 0);
    ZuCheck(!i());
  }

  {
    auto i = q.rciter(0);
    auto node = i();
    ZuCheck(node && node->data().key() == 0);
    ZuCheck(!i());
  }

  {
    auto i = q.iter(2);
    auto node = i();
    ZuCheck(node && node->data().key() == 2);
    auto removed = i.del();
    ZuCheck(removed && removed->data().key() == 2 &&
      removed->data().length() == 2);
    node = i();
    ZuCheck(node && node->data().key() == 5);
    ZuCheck(!i());
  }

  {
    auto i = q.riter();
    auto node = i();
    ZuCheck(node && node->data().key() == 5);
    auto removed = i.del();
    ZuCheck(removed && removed->data().key() == 5 &&
      removed->data().length() == 1);
    node = i();
    ZuCheck(node && node->data().key() == 0);
    ZuCheck(!i());
  }

  ZuCheck(q.count_() == 1 && q.length_() == 1 &&
    !q.find(2) && !q.find(5));
  ZuCheck(q.verify());
}

void testSpansAndGaps()
{
  ZuTestScope(testSpansAndGaps);

  PQueue q(0);
  q.add(new QMsg(ZuFwdTuple(0, 1)));
  q.add(new QMsg(ZuFwdTuple(2, 2)));
  q.add(new QMsg(ZuFwdTuple(5, 1)));
  q.add(new QMsg(ZuFwdTuple(6, 2)));
  ZuCheck(q.verify());

  {
    uint32_t keys[3]{};
    uint64_t lengths[3]{};
    unsigned n = 0;
    bool boundsOk = true;
    bool ok = q.spans([&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &span) {
      if (n >= 3) { boundsOk = false; return false; }
      keys[n] = span.key();
      lengths[n] = span.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 3 &&
      keys[0] == 0 && lengths[0] == 1 &&
      keys[1] == 2 && lengths[1] == 2 &&
      keys[2] == 5 && lengths[2] == 3);
  }

  {
    uint32_t keys[3]{};
    uint64_t lengths[3]{};
    unsigned n = 0;
    bool boundsOk = true;
    bool ok = q.rspans([&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &span) {
      if (n >= 3) { boundsOk = false; return false; }
      keys[n] = span.key();
      lengths[n] = span.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 3 &&
      keys[0] == 5 && lengths[0] == 3 &&
      keys[1] == 2 && lengths[1] == 2 &&
      keys[2] == 0 && lengths[2] == 1);
  }

  {
    uint32_t keys[2]{};
    uint64_t lengths[2]{};
    unsigned n = 0;
    bool boundsOk = true;
    bool ok = q.spans(3, 4, [&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &span) {
      if (n >= 2) { boundsOk = false; return false; }
      keys[n] = span.key();
      lengths[n] = span.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 2 &&
      keys[0] == 3 && lengths[0] == 1 &&
      keys[1] == 5 && lengths[1] == 2);
  }

  {
    uint32_t keys[2]{};
    uint64_t lengths[2]{};
    unsigned n = 0;
    bool boundsOk = true;
    bool ok = q.rspans(3, 4, [&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &span) {
      if (n >= 2) { boundsOk = false; return false; }
      keys[n] = span.key();
      lengths[n] = span.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 2 &&
      keys[0] == 5 && lengths[0] == 2 &&
      keys[1] == 3 && lengths[1] == 1);
  }

  {
    uint32_t keys[2]{};
    uint64_t lengths[2]{};
    unsigned n = 0;
    bool boundsOk = true;
    bool ok = q.gaps([&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &gap) {
      if (n >= 2) { boundsOk = false; return false; }
      keys[n] = gap.key();
      lengths[n] = gap.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 2 &&
      keys[0] == 1 && lengths[0] == 1 &&
      keys[1] == 4 && lengths[1] == 1);
  }

  {
    uint32_t keys[1]{};
    uint64_t lengths[1]{};
    unsigned n = 0;
    bool boundsOk = true;
    bool ok = q.gaps(3, 4, [&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &gap) {
      if (n >= 1) { boundsOk = false; return false; }
      keys[n] = gap.key();
      lengths[n] = gap.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 1 && keys[0] == 4 && lengths[0] == 1);
  }

  {
    uint32_t keys[1]{};
    uint64_t lengths[1]{};
    unsigned n = 0;
    PQueue q2(10);
    q2.add(new QMsg(ZuFwdTuple(12, 2)));
    bool boundsOk = true;
    bool ok = q2.gaps(8, 6, [&keys, &lengths, &n, &boundsOk](
	const PQueue::Span &gap) {
      if (n >= 1) { boundsOk = false; return false; }
      keys[n] = gap.key();
      lengths[n] = gap.length();
      ++n;
      return true;
    });
    ZuCheck(ok && boundsOk);
    ZuCheck(n == 1 && keys[0] == 10 && lengths[0] == 2);
  }

  {
    unsigned n = 0;
    ZuCheck(!q.spans([&n](const PQueue::Span &) {
      ++n;
      return n < 2;
    }) && n == 2);
  }
}

void testOverwritePolicy()
{
  ZuTestScope(testOverwritePolicy);

  {
    WritePQueue q(0);
    q.add(new WriteQMsg(ZuFwdTuple(0, 5, 1)));
    q.add(new WriteQMsg(ZuFwdTuple(1, 1, 2)));
    ZmRef<WriteQMsg> msg = q.find(0);
    ZuCheck(msg && msg->data().value() == 2);
    ZuCheck(q.count_() == 1 && q.length_() == 5 && q.verify());
  }

  {
    NoWritePQueue q(0);
    q.add(new NoWriteQMsg(ZuFwdTuple(0, 5, 1)));
    q.add(new NoWriteQMsg(ZuFwdTuple(1, 1, 2)));
    ZmRef<NoWriteQMsg> msg = q.find(0);
    ZuCheck(msg && msg->data().value() == 1);
    ZuCheck(q.count_() == 1 && q.length_() == 5 && q.verify());
  }
}

void testAddResults()
{
  ZuTestScope(testAddResults);

  {
    PQueue q(0);
    ZuCheck(q.add(new QMsg(ZuFwdTuple(2, 1))) == ZmPQResult::Inserted);
    ZuCheck(q.add(new QMsg(ZuFwdTuple(~uint32_t{0}, 2))) ==
      ZmPQResult::Invalid);
  }

  {
    PQueue q(10);
    ZuCheck(q.add(new QMsg(ZuFwdTuple(9, 2))) == ZmPQResult::Clipped);
    ZuCheck(q.head() == 10 && q.tail() == 11 && q.verify());
  }

  {
    PQueue q(0);
    auto result = q.rotate(new QMsg(ZuFwdTuple(0, 1)));
    ZuCheck(result.template p<0>() == ZmPQResult::Inserted);
    ZmRef<QMsg> msg = ZuMv(result.template p<1>());
    ZuCheck(msg && msg->Msg::key() == 0 && q.head() == 1);

    auto queued = q.rotate(new QMsg(ZuFwdTuple(3, 1)));
    ZuCheck(queued.template p<0>() == ZmPQResult::Inserted);
    ZuCheck(!queued.template p<1>() && q.gap().equals(ZuFwdTuple(1, 2)));
  }

  {
    PQueue q(0);
    ZuCheck(q.add(new QMsg(ZuFwdTuple(2, 1))) == ZmPQResult::Inserted);
    auto result = q.rotate(new QMsg(ZuFwdTuple(0, 3)));
    ZuCheck(result.template p<0>() == ZmPQResult::Clipped);
    ZmRef<QMsg> msg = ZuMv(result.template p<1>());
    ZuCheck(msg && msg->Msg::key() == 0 && msg->length() == 3 &&
      q.head() == 3 && q.verify());
  }

  {
    WritePQueue q(0);
    ZuCheck(q.add(new WriteQMsg(ZuFwdTuple(0, 5, 1))) ==
      ZmPQResult::Inserted);
    ZuCheck(q.add(new WriteQMsg(ZuFwdTuple(1, 1, 2))) ==
      ZmPQResult::Overwrote);
  }

  {
    NoWritePQueue q(0);
    ZuCheck(q.add(new NoWriteQMsg(ZuFwdTuple(0, 5, 1))) ==
      ZmPQResult::Inserted);
    ZuCheck(q.add(new NoWriteQMsg(ZuFwdTuple(1, 1, 2))) ==
      ZmPQResult::Duplicate);
  }

  {
    PQueue q(10);
    ZuCheck(q.unshift(new QMsg(ZuFwdTuple(8, 2))) ==
      ZmPQResult::Inserted);
    ZuCheck(q.unshift(new QMsg(ZuFwdTuple(7, 2))) ==
      ZmPQResult::Clipped);
    ZuCheck(q.unshift(new QMsg(ZuFwdTuple(7, 1))) ==
      ZmPQResult::Duplicate);
    ZuCheck(q.head() == 7 && q.verify());

    PQueue q2(~uint32_t{0});
    ZuCheck(q2.unshift(new QMsg(ZuFwdTuple(~uint32_t{0} - 1, 3))) ==
      ZmPQResult::Invalid);
  }
}

void testNodeMvRef()
{
  ZuTestScope(testNodeMvRef);

  ZuAssert((
    ZuIsSame<PlainPQueue::NodeMvRef, ZuPtr<PlainPQueue::Node>>{}));
  ZuAssert((
    !ZuIsSame<PlainPQueue::NodeRef, PlainPQueue::NodeMvRef>{}));

  PlainPQueue q(0);
  q.add(new PlainQMsg(ZuFwdTuple(0, 1)));
  q.add(new PlainQMsg(ZuFwdTuple(2, 2)));
  ZuCheck(q.verify());

  PlainPQueue::NodeMvRef first = q.dequeue();
  ZuCheck(first && first->data().key() == 0 &&
    first->data().length() == 1);

  ZuCheck(!q.del(1) && !q.del(3) && !q.del(9) &&
    q.count_() == 1 && q.length_() == 2);
  PlainPQueue::NodeMvRef deleted = q.del(2);
  ZuCheck(deleted && deleted->data().key() == 2 &&
    deleted->data().length() == 2 && !q.count_());

  q.add(new PlainQMsg(ZuFwdTuple(5, 1)));
  PlainPQueue::NodeMvRef shifted = q.shift();
  ZuCheck(shifted && shifted->data().key() == 5 &&
    shifted->data().length() == 1 && q.head() == 6);

  q.add(new PlainQMsg(ZuFwdTuple(7, 1)));
  auto i = q.iter();
  ZuCheck(i());
  PlainPQueue::NodeMvRef removed = i.del();
  ZuCheck(removed && removed->data().key() == 7 && !q.count_());
  ZuCheck(q.verify());
}

void testNoStatsNoOverlap()
{
  ZuTestScope(testNoStatsNoOverlap);

  NoOverlapPQueue q(1);

  q.add(new NoOverlapQMsg(ZuFwdTuple(0, 2)));
  q.add(new NoOverlapQMsg(ZuFwdTuple(2, 2)));
  q.add(new NoOverlapQMsg(ZuFwdTuple(4, 2)));
  q.add(new NoOverlapQMsg(ZuFwdTuple(6, 2)));

  q.head(3);
  ZuCheck(q.head() == 2);

  {
    ZmRef<NoOverlapQMsg> msg = q.find(4);
    ZuCheck(msg);
    ZuCheck(msg->Msg::key() == 4 && msg->length() == 2);
  }

  {
    ZmRef<NoOverlapQMsg> msg = q.find(7);
    ZuCheck(msg);
    ZuCheck(msg->Msg::key() == 6 && msg->length() == 2);
  }

  ZuCheck(q.verify());
  log(q);
}

void testBoundedShift()
{
  ZuTestScope(testBoundedShift);
  PQueue q(1);
  q.add(new QMsg(ZuFwdTuple(3, 4)));
  q.add(new QMsg(ZuFwdTuple(9, 1)));
  // Prefix archival must preserve a node beyond a gap, and a node only
  // partially covered by the acknowledged prefix.
  ZuCheck(!q.shift(2));
  ZuCheck(q.count_() == 2 && q.has(3) && q.has(9));
  ZuCheck(!q.shift(5));
  ZuCheck(q.count_() == 2 && q.head() == 1);
  ZmRef<QMsg> msg = q.shift(7);
  ZuCheck(msg && msg->Msg::key() == 3 && msg->length() == 4);
  ZuCheck(q.head() == 7 && q.count_() == 1 && q.has(9));
  ZuCheck(!q.shift(8) && !q.shift(9));
  ZuCheck(q.count_() == 1 && q.has(9));
  msg = q.shift(10);
  ZuCheck(msg && msg->Msg::key() == 9 && q.head() == 10 && !q.count_());
  ZuCheck(q.verify());
}

static void testDeletedGap()
{
  ZuTestScope(testDeletedGap);
  PQueue q(100);
  q.add(new QMsg(100, 1));
  q.add(new QMsg(101, 1));
  q.add(new QMsg(102, 1));
  ZuCheck(q.tail() == 103 && q.count_() == 3);
  ZmRef<QMsg> removed = q.del(102);
  ZuCheck(removed && q.tail() == 103 && q.has(100) && q.has(101));
  removed = q.del(101);
  ZuCheck(removed && q.tail() == 103 && q.has(100));
  ZuCheck(q.gap().equals(ZuFwdTuple(101, 2)) && q.verify());
}

static void testLogicalTail()
{
  ZuTestScope(testLogicalTail);
  PQueue q(5);
  q.add(new QMsg(10, 0));
  ZuCheck(!q.count_() && q.head() == 5 && q.tail() == 10);
  ZuCheck(q.gap().equals(ZuFwdTuple(5, 5)));
  q.add(new QMsg(8, 0));
  ZuCheck(q.tail() == 10);
  q.add(new QMsg(5, 1));
  ZuCheck(q.gap().equals(ZuFwdTuple(6, 4)) && q.verify());
  q.head(10);
  ZuCheck(!q.count_() && !q.gap().length() && q.head() == q.tail() && q.verify());
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testItemHelpers);
  ZuTestCall(testIterators);
  ZuTestCall(testSpansAndGaps);
  ZuTestCall(testOverwritePolicy);
  ZuTestCall(testAddResults);
  ZuTestCall(testNodeMvRef);
  ZuTestCall(testBoundedShift);
  ZuTestCall(testDeletedGap);
  ZuTestCall(testLogicalTail);
  ZuTestCall(testNoStatsNoOverlap);
  PQueue q(1);

  add(q, 1, 1);
  add(q, 2, 2);
  add(q, 4, 1);

  add(q, 7, 1);
  add(q, 8, 2);
  add(q, 7, 3); // completely overlaps, should be fully clipped (ignored)
  add(q, 9, 2); // should be head-clipped
  add(q, 12, 2);
  add(q, 10, 3); // should be head- and tail-clipped
  add(q, 6, 3); // should be tail-clipped

  add(q, 4, 3); // should be head- and tail-clipped, trigger dequeue

  add(q, 15, 1);
  ZuCheck(q.gap().equals(ZuFwdTuple(14, 1)));
  add(q, 17, 1);
  add(q, 19, 1);
  add(q, 21, 3);
  add(q, 14, 8); // should overwrite 15,17,19 and be clipped by 21

  add(q, 28, 1);
  add(q, 27, 3); // should overwrite 28
  add(q, 24, 10); // should overwrite 27

  head(q, 1);

  add(q, 2, 1);
  add(q, 3, 1);
  add(q, 5, 1);
  add(q, 7, 1);
  add(q, 8, 2);
  add(q, 10, 1);
  add(q, 11, 3);

  head(q, 12); // should leave 12+2 in place
  add(q, 15, 1);
  ZuCheck(q.gap().equals(ZuFwdTuple(14, 1)));
  dequeue(q);
  ZuCheck(q.gap().equals(ZuFwdTuple(14, 1)));
  add(q, 14, 1);
}

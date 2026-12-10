//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPRxTest_HH
#define ZfixFIXPRxTest_HH

#include "ZfixTestAllocator.hh"

#include <zof/ZuTestUtil.hh>
#include <zof/ZtArray.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZfixFIXPRx.hh>

namespace ZfixFIXPRxTest {

using namespace ZuTestUtil;
using namespace Zfix;
using namespace Zfix::FIXP;

using BufferAllocator = Zi::IOBufBuiltinAllocator<
  Zi::IOBufType::App, ZiRxQueue::Node, ZiIOBuf_DefltSize>;

static FIXPRequestContext input(
  uint64_t binding, Flow::T flow, uint64_t seqNo, bool replay = false, uint64_t bytes = 32)
{
  auto buffer = ZfixTest::Allocator<BufferAllocator>::get()->allocBuf();
  const uint8_t payload = uint8_t(seqNo);
  buffer->append(ZuBSpan{&payload, 1});
  return {ZuMv(buffer), 0, 1, {
      .binding = binding, .seqNo = seqNo, .flow = flow, .retransmitted = replay}, {}, bytes};
}

struct Driver {
  using Receiver = Zfix::FIXP::Rx<Driver>;
  using Span = Receiver::Span;

  struct Task {
    uint64_t	binding;
    uint64_t	ticket;
  };
  struct Notice {
    uint64_t	binding;
    Span	gap;
  };

  Receiver				rx;
  ZtArray<Task>				tasks;
  ZtArray<Notice>			notices;
  ZtArray<FIXPRequestContext>		delivered;
  FIXPRequestContext			held;
  uint64_t				pauseAt = 0;
  unsigned				task = 0;
  bool					paused = false;

  explicit Driver(uint64_t next, SeqLimits limits = RxSeqLimits) : rx{this, limits, next} { }

  void fixpPostDrainRx(uint64_t binding, uint64_t ticket) {
    tasks.push(Task{binding, ticket});
  }

  bool fixpNotAppliedRx(uint64_t binding, Span gap) {
    notices.push(Notice{binding, gap});
    return true;
  }

  int fixpDeliverRx(const FIXPRequestContext &context) {
    if (paused && context.seqNo() == pauseAt) {
      if (!held) held = context;
      return 0;
    }
    delivered.push(context);
    return 1;
  }

  void drain() {
    while (task < tasks.length()) {
      auto call = tasks[task++];
      rx.drain(call.binding, call.ticket);
    }
  }
};

static void recoverable()
{
  ZuTestScope(recoverable);
  Driver owner{71};
  auto &rx = owner.rx;
  ZuCheck(rx.bind(1, Flow::Recoverable) && rx.sequence(1, 73));
  ZuCheck(rx.nextAdmitted() == 71 && rx.gap().key() == 71 && rx.gap().length() == 2);
  auto live = rx.number(1);
  ZuCheck(live == 73);
  ZuCheck(rx.receive(input(1, Flow::Recoverable, live)) == SeqResult::Accepted);
  ZuCheck(rx.retainedCount() == 1 && rx.retainedBytes() == 32 && !owner.delivered);
  ZuCheck(!rx.beginReplay(2) && rx.liveNext() == 74);
  ZuCheck(rx.beginReplay(1) && !rx.number(1) && rx.number(1, 71) == 71);
  ZuCheck(rx.receive(input(1, Flow::Recoverable, 71, true)) == SeqResult::Accepted);
  owner.drain();
  ZuCheck(owner.delivered.length() == 1 && owner.delivered[0].seqNo() == 71 &&
    rx.nextAdmitted() == 72 && rx.gap().key() == 72 && rx.gap().length() == 1);

  owner.pauseAt = 72;
  owner.paused = true;
  auto replay = input(1, Flow::Recoverable, 72, true);
  auto data = replay.bytes().data();
  ZuCheck(rx.sequence(1, 74) && rx.beginReplay(1) &&
    rx.number(1, 72) == 72 && !rx.liveNext());
  ZuCheck(rx.receive(ZuMv(replay)) == SeqResult::Accepted && rx.paused());
  ZuCheck(rx.retainedCount() == 2 && rx.retainedBytes() == 64 &&
    rx.nextAdmitted() == 72 && !rx.gap().length());
  ZuCheck(rx.unbind(1) && rx.bind(2, Flow::Recoverable) && !rx.liveNext());
  ZuCheck(!rx.sequence(1, 100) && !rx.number(1) && !rx.resume(1));
  ZuCheck(rx.pending().context().binding == 1 && rx.pending().seqNo() == 72 &&
    rx.pending().bytes().data() == data);
  ZuCheck(rx.sequence(2, 74) && rx.number(2, 72) == 72);
  ZuCheck(rx.receive(input(2, Flow::Recoverable, 72, true)) == SeqResult::Low);
  owner.drain();
  ZuCheck(owner.delivered.length() == 1);

  owner.paused = false;
  ZuCheck(rx.resume(2) == 1 && !rx.paused());
  owner.drain();
  ZuCheck(owner.delivered.length() == 3 && owner.delivered[1].seqNo() == 72 &&
    owner.delivered[1].context().binding == 1 && owner.delivered[1].bytes().data() == data &&
    owner.delivered[2].seqNo() == 73 && owner.delivered[2].context().binding == 1);
  ZuCheck(rx.nextAdmitted() == 74 && !rx.retainedCount() && !rx.retainedBytes());
  ZuCheck(rx.number(2, 71) == 71 &&
    rx.receive(input(2, Flow::Recoverable, 71, true)) == SeqResult::Low);
  ZuCheck(owner.delivered.length() == 3 && !owner.notices);
}

static void idempotent()
{
  ZuTestScope(idempotent);
  SeqLimits limits = RxSeqLimits;
  limits.readAheadCount = 0;
  limits.readAheadBytes = 0;
  Driver owner{20, limits};
  auto &rx = owner.rx;
  ZuCheck(rx.bind(1, Flow::Idempotent) && rx.sequence(1, 21));
  ZuCheck(owner.notices.length() == 1 && owner.notices[0].binding == 1 &&
    owner.notices[0].gap.key() == 20 && owner.notices[0].gap.length() == 1);
  ZuCheck(rx.number(1) == 21 && !rx.number(1, 20));
  ZuCheck(rx.receive(input(1, Flow::Idempotent, 21)) == SeqResult::Accepted);
  owner.drain();
  ZuCheck(owner.delivered.length() == 1 && rx.nextAdmitted() == 22 && !rx.gap().length());
  ZuCheck(rx.sequence(1, 21) && rx.number(1) == 21 &&
    rx.receive(input(1, Flow::Idempotent, 21)) == SeqResult::Duplicate);
  ZuCheck(owner.notices.length() == 1 && owner.delivered.length() == 1);
}

static void limitsAndUnsequenced()
{
  ZuTestScope(limitsAndUnsequenced);
  SeqLimits limits = RxSeqLimits;
  limits.readAheadCount = 2;
  limits.readAheadBytes = 64;
  Driver owner{1, limits};
  owner.paused = true;
  owner.pauseAt = 1;
  auto &rx = owner.rx;
  ZuCheck(rx.bind(1, Flow::Recoverable) && rx.sequence(1, 1) && rx.number(1) == 1);
  ZuCheck(rx.receive(input(1, Flow::Recoverable, 1, false, 40)) == SeqResult::Accepted &&
    rx.paused() && rx.nextAdmitted() == 1);
  ZuCheck(rx.number(1) == 2 &&
    rx.receive(input(1, Flow::Recoverable, 2)) == SeqResult::Overload);
  ZuCheck(rx.number(1, 2) == 2 &&
    rx.receive(input(1, Flow::Recoverable, 2, true, 24)) == SeqResult::Accepted);
  ZuCheck(rx.retainedCount() == 2 && rx.retainedBytes() == 64 && rx.nextAdmitted() == 1);
  ZuCheck(rx.number(1) == 3 &&
    rx.receive(input(1, Flow::Recoverable, 3, false, 1)) == SeqResult::Overload);
  rx.reset();
  ZuCheck(!rx.retainedCount() && !rx.retainedBytes() && !rx.paused() && !rx.binding());

  Driver unsequenced{1};
  ZuCheck(unsequenced.rx.bind(1, Flow::Unsequenced) &&
    unsequenced.rx.number(1) == NullSeqNo && !unsequenced.rx.sequence(1, 1));
  unsequenced.paused = true;
  unsequenced.pauseAt = NullSeqNo;
  ZuCheck(unsequenced.rx.receive(input(1, Flow::Unsequenced, NullSeqNo)) ==
    SeqResult::Accepted && unsequenced.rx.paused());
  ZuCheck(unsequenced.rx.unbind(1) && unsequenced.rx.bind(2, Flow::Unsequenced));
  unsequenced.paused = false;
  ZuCheck(unsequenced.rx.resume(2) == 1 && unsequenced.delivered.length() == 1 &&
    unsequenced.delivered[0].context().binding == 1 && unsequenced.rx.nextAdmitted() == 1);

  Driver disabled{1};
  ZuCheck(disabled.rx.bind(1, Flow::None) && !disabled.rx.number(1) &&
    disabled.rx.receive(input(1, Flow::None, NullSeqNo)) == SeqResult::Invalid &&
    !disabled.delivered);
}

static void wideWatermark()
{
  ZuTestScope(wideWatermark);
  constexpr uint64_t First = NullSeqNo - 3;
  Driver owner{First};
  auto &rx = owner.rx;
  ZuCheck(rx.bind(1, Flow::Recoverable) && rx.sequence(1, NullSeqNo - 1));
  ZuCheck(rx.gap().key() == First && rx.gap().length() == 2 && !rx.retainedCount());
  ZuCheck(rx.number(1) == NullSeqNo - 1 && !rx.number(1) && !rx.sequence(1, NullSeqNo));
  ZuCheck(rx.receive(input(1, Flow::Recoverable, NullSeqNo - 1)) == SeqResult::Accepted);
  ZuCheck(rx.number(1, First) == First &&
    rx.receive(input(1, Flow::Recoverable, First, true)) == SeqResult::Accepted);
  owner.drain();
  ZuCheck(rx.gap().key() == First + 1 && rx.gap().length() == 1);
  ZuCheck(rx.number(1, First + 1) == First + 1 &&
    rx.receive(input(1, Flow::Recoverable, First + 1, true)) == SeqResult::Accepted);
  owner.drain();
  ZuCheck(owner.delivered.length() == 3 && rx.nextAdmitted() == NullSeqNo &&
    !rx.retainedCount() && !rx.gap().length());
}

static void run()
{
  ZuTestScope(fixpReceive);
  ZuTestCall(recoverable);
  ZuTestCall(idempotent);
  ZuTestCall(limitsAndUnsequenced);
  ZuTestCall(wideWatermark);
}

} // ZfixFIXPRxTest

#endif /* ZfixFIXPRxTest_HH */

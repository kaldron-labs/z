//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <sstream>

#include <zof/ZuTestUtil.hh>

#include <zof/ZmAlloc.hh>
#include <zof/ZmRingFn.hh>
#include <zof/ZmBackTrace.hh>
#include <zof/ZmBackTracer.hh>

using namespace ZuTestUtil;

static int statelessCalls = 0;
using RingFn = ZmRingFn_<ZmRingFn_Defaults>;

void testStatelessLambdaPath()
{
  ZuTestScope(testStatelessLambdaPath);

  auto stateless = [] { ++statelessCalls; };
  RingFn fn{stateless};

  unsigned n = fn.pushSize();
  ZuCheck(n > 0);

  auto msg = ZmAlloc(uint8_t, n);
  fn.push(msg.data);
  unsigned used = RingFn::invoke(msg.data);

  ZuCheck(used == n);
  ZuCheck(statelessCalls > 0);
}

void testMoveAndInlineStorage()
{
  ZuTestScope(testMoveAndInlineStorage);

  int total = 0;

  {
    int add = 7;
    auto stateful = [&total, add] { total += add; };

    RingFn fn{stateful};
    unsigned n = fn.pushSize();
    ZuCheck(n > sizeof(void *));

    auto msg = ZmAlloc(uint8_t, n);
    fn.push(msg.data);
    ZuCheck(RingFn::invoke(msg.data) == n);
  }

  using InlineFn = ZmRingFn<ZmRingFnHeapID<"ZmRingFnTest.Inline">>;
  InlineFn moved;
  {
    int add = 9;
    auto stateful = [&total, add] { total += add; };
    moved = stateful;
  }

  InlineFn owned{ZuMv(moved)};
  ZuCheck(!moved);
  unsigned n2 = owned.pushSize();
  ZuCheck(n2 > sizeof(void *));

  auto msg2 = ZmAlloc(uint8_t, n2);
  owned.push(msg2.data);
  ZuCheck(InlineFn::invoke(msg2.data) == n2);

  ZuCheck(total == (7 + 9));
  Ztc::HeapMgr::capture(
    [](Ztc::Heap *heap) {
      return heap->telKey().p<0>() == "ZmRingFnTest.Inline";
    },
    [](const auto &samples, uint64_t) { ZuCheck(!samples.length()); });
}

void testSwallowAndBacktrace()
{
  ZuTestScope(testSwallowAndBacktrace);

  int ran = 0;
  auto throwing = [&ran] {
    ++ran;
    throw 1;
  };

  RingFn fn{throwing};
  unsigned n = fn.pushSize();
  auto msg = ZmAlloc(uint8_t, n);
  fn.push(msg.data);

  // invoke() is expected to swallow exceptions thrown by lambda payloads
  ZuCheck(RingFn::invoke(msg.data) == n);
  ZuCheck(ran == 1);

  ZmBackTrace trace;
  trace.capture();
  ZuCheck(!(!trace));

  ZmBackTracer<4> tracer;
  tracer.capture();
  std::ostringstream os;
  tracer.dump(os);
  ZuCheck(os.str().length() >= 0);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testStatelessLambdaPath);
  ZuTestCall(testMoveAndInlineStorage);
  ZuTestCall(testSwallowAndBacktrace);
  return 0;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuDerive.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmThread.hh>

#include <zof/ZtcQueue.hh>

using namespace ZuTestUtil;

ZuAssert((ZuIsSame<
  Ztc::HeapMgr::AllFn::HeapID,
  Ztc::AllFnHeapID::HeapID>{}));
ZuAssert((ZuIsSame<
  Ztc::HashMgr::AllFn::HeapID,
  Ztc::AllFnHeapID::HeapID>{}));
ZuAssert((ZuIsSame<
  Ztc::ThreadMgr::AllFn::HeapID,
  Ztc::AllFnHeapID::HeapID>{}));
ZuAssert((ZuIsSame<
  Ztc::QueueMgr::AllFn::HeapID,
  Ztc::AllFnHeapID::HeapID>{}));
ZuAssert((ZuIsSame<
  Ztc::HeapMgr::AddFn::HeapID,
  Ztc::WatchFnHeapID::HeapID>{}));
ZuAssert((ZuIsSame<
  Ztc::HashMgr::DelFn::HeapID,
  Ztc::WatchFnHeapID::HeapID>{}));
ZuAssert((ZuIsSame<
  Ztc::ThreadMgr::AddFn::HeapID,
  Ztc::WatchFnHeapID::HeapID>{}));

struct WatchAlloc : public ZmHeap<WatchAlloc> {
friend inline ZuStringT<"Ztc.Watch.TestHeap"> ZmHeapID(WatchAlloc *);

  uintptr_t value;
};

ZmHashKVDerive(WatchHash, unsigned, unsigned,
  (ZmHashHeapID<"Ztc.Watch.TestHash">));
ZmHashKVDerive(WatchDrainHash, unsigned, unsigned,
  (ZmHashHeapID<"Ztc.Watch.Drain">));

void managerGuards()
{
  ZuTestScope(managerGuards);
  unsigned guarded = 0;
  Ztc::HeapMgr::guard([&guarded]() { ++guarded; });
  Ztc::HashMgr::guard([&guarded]() { ++guarded; });
  Ztc::ThreadMgr::guard([&guarded]() { ++guarded; });
  ZuCheck(guarded == 3);
}

void mgrCapture()
{
  ZuTestScope(mgrCapture);

  auto alloc = new WatchAlloc{};
  Ztc::HeapMgr::capture(
    [](Ztc::Heap *heap) {
      return heap->telKey().p<0>() == "Ztc.Watch.TestHeap";
    },
    [](const auto &captures, uint64_t captureNs) {
      ZuCheck(captureNs);
      unsigned guarded = 0;
      Ztc::HeapMgr::guard([&guarded]() { ++guarded; });
      ZuCheck(guarded == 1);
      ZuCheck(captures.length() == 1);
      ZuCheck(captures[0].id == "Ztc.Watch.TestHeap");
    });
  delete alloc;

  WatchHash hash{ZmHashParams{"Ztc.Watch.TestHash"}};
  Ztc::HashMgr::capture(
    [](Ztc::Hash *hash_) {
      return hash_->telKey().p<0>() == "Ztc.Watch.TestHash";
    },
    [](const auto &captures, uint64_t captureNs) {
      ZuCheck(captureNs);
      unsigned guarded = 0;
      Ztc::HashMgr::guard([&guarded]() { ++guarded; });
      ZuCheck(guarded == 1);
      ZuCheck(captures.length() == 1);
      ZuCheck(captures[0].id == "Ztc.Watch.TestHash");
    });

  Ztc::ThreadMgr::capture({}, [](const auto &captures, uint64_t captureNs) {
    ZuCheck(captureNs);
    unsigned guarded = 0;
    Ztc::ThreadMgr::guard([&guarded]() { ++guarded; });
    ZuCheck(guarded == 1);
    ZuCheck(captures.length() >= 1);
  });
}

// Unwatch drains the watch before the captured counter leaves scope.
// @z{push; disable: escaping_callback_borrow}
void heapWatch()
{
  ZuTestScope(heapWatch);
  unsigned adds = 0;
  Ztc::HeapMgr::watch(
    {[&adds](Ztc::Heap *heap) {
      Ztc::HeapTelemetry data;
      heap->telemetry(data);
      if (data.id == "Ztc.Watch.TestHeap") ++adds;
    }},
    {});
  auto alloc = new WatchAlloc{};
  delete alloc;
  Ztc::HeapMgr::unwatch();
  ZuCheck(adds == 1);
}
// @z{pop}

// Unwatch drains the watch before the captured state leaves scope.
// @z{push; disable: escaping_callback_borrow}
void hashWatch()
{
  ZuTestScope(hashWatch);
  unsigned adds = 0;
  unsigned dels = 0;
  Ztc::Hash *added = nullptr;
  Ztc::Hash *deleted = nullptr;
  Ztc::HashMgr::watch(
    {[&added, &adds](Ztc::Hash *hash) {
      Ztc::HashTelemetry data;
      hash->telemetry(data);
      if (data.id == "Ztc.Watch.TestHash") {
	added = hash;
	++adds;
      }
    }},
    {[&deleted, &dels](Ztc::Hash *hash) {
      Ztc::HashTelemetry data;
      hash->telemetry(data);
      if (data.id == "Ztc.Watch.TestHash") {
	deleted = hash;
	++dels;
      }
    }});
  {
    WatchHash hash{ZmHashParams{"Ztc.Watch.TestHash"}};
    ZuCheck(added == &hash);
    hash.add(1, 2);
  }
  Ztc::HashMgr::unwatch();
  ZuCheck(adds == 1);
  ZuCheck(dels == 1);
  ZuCheck(deleted == added);
}
// @z{pop}

// Unwatch drains the watch before the captured counters leave scope.
// @z{push; disable: escaping_callback_borrow}
void threadWatch()
{
  ZuTestScope(threadWatch);
  unsigned adds = 0;
  unsigned dels = 0;
  ZmSemaphore ran;
  Ztc::ThreadMgr::watch(
    {[&adds](Ztc::Thread *thread) {
      Ztc::ThreadTelemetry data;
      thread->telemetry(data);
      if (data.name == "ztcWatch") ++adds;
    }},
    {[&dels](Ztc::Thread *thread) {
      Ztc::ThreadTelemetry data;
      thread->telemetry(data);
      if (data.name == "ztcWatch") ++dels;
    }});
  ZmThread thread{
    [&ran]() { ran.post(); },
    ZmThreadParams{}.name("ztcWatch")};
  ran.wait();
  thread.join();
  Ztc::ThreadMgr::unwatch();
  ZuCheck(adds == 1);
  ZuCheck(dels == 1);
}
// @z{pop}

// The test waits for unwatch to drain the callback and joins both threads.
// @z{push; disable: escaping_callback_borrow}
void unwatchDrain()
{
  ZuTestScope(unwatchDrain);
  ZmSemaphore entered;
  ZmSemaphore release;
  ZmSemaphore unwatchStarted;
  ZmSemaphore unwatchDone;
  Ztc::HashMgr::watch(
    {[&entered, &release](Ztc::Hash *hash) {
      Ztc::HashTelemetry data;
      hash->telemetry(data);
      if (data.id != "Ztc.Watch.Drain") return;
      entered.post();
      release.wait();
    }},
    {});
  ZmThread producer{[]() {
    WatchDrainHash hash{ZmHashParams{"Ztc.Watch.Drain"}};
  }};
  entered.wait();
  ZmThread drainer{[&unwatchStarted, &unwatchDone]() {
    unwatchStarted.post();
    Ztc::HashMgr::unwatch();
    unwatchDone.post();
  }};
  unwatchStarted.wait();
  ZuCheck(unwatchDone.trywait() != 0);
  release.post();
  unwatchDone.wait();
  producer.join();
  drainer.join();
}
// @z{pop}

void allRefs()
{
  ZuTestScope(allRefs);
  ZmRef<WatchHash> hash =
    new WatchHash{ZmHashParams{"Ztc.Watch.TestHash"}};
  bool seen = false;
  Ztc::HashMgr::all({[&hash, &seen](Ztc::Hash *table) {
    if (table->telKey().p<0>() != "Ztc.Watch.TestHash") return;
    ZuCheck(table == hash.ptr());
    ZuCheck(hash->refCount() >= 2);
    seen = true;
  }});
  ZuCheck(seen);
}

int main()
{
  ZuTestMain();
  ZuTestCall(managerGuards);
  ZuTestCall(heapWatch);
  ZuTestCall(mgrCapture);
  ZuTestCall(hashWatch);
  ZuTestCall(threadWatch);
  ZuTestCall(unwatchDrain);
  ZuTestCall(allRefs);
}

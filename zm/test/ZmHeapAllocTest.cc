//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuPtr.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmHeap.hh>

// zverify(disable: allocation_in_loop)

template <typename T>
struct Foo : public ZmHeap<Foo<T>> {
friend inline ZuStringT<"Foo"> ZmHeapID(Foo *);

  T	value;
};

template <typename T>
struct Bar : public ZmHeap<Bar<T>> {
friend inline ZuStringT<"Bar"> ZmHeapID(Bar *);
friend inline ZuTrue ZmHeapSharded(Bar *);

  T	value;
};

struct Plain : public ZmHeap<Plain> {
  int	value;
};
struct PlainExt : public Plain {
  uint64_t	other;
};

struct EmptyID : public ZmHeap<EmptyID> {
friend inline ZuStringT<""> ZmHeapID(EmptyID *);

  int	value;
};

struct alignas(Zm::CacheLineSize) Aligned : public ZmHeap<Aligned> {
friend inline ZuStringT<"ZmHeapAllocTest.Aligned"> ZmHeapID(Aligned *);
  uint64_t value = 0;
};
struct alignas(Zm::CacheLineSize) AlignedPlain : public ZmHeap<AlignedPlain> {
  uint64_t value = 0;
};
struct alignas(Zm::CacheLineSize) AlignedEmpty : public ZmHeap<AlignedEmpty> {
friend inline ZuStringT<""> ZmHeapID(AlignedEmpty *);
  uint64_t value = 0;
};
struct alignas(Zm::CacheLineSize) AlignedOff : public ZmHeap<AlignedOff, false> {
  uint64_t value = 0;
};

ZuAssert((ZuIsSame<ZmHeapID_<Foo<int>>, ZuStringT<"Foo">>{}));
ZuAssert((ZuIsSame<ZmHeapID_<Plain>, ZmHeapDisable>{}));
ZuAssert((ZuIsSame<ZmHeapID_<EmptyID>, ZmHeapDisable>{}));
ZuAssert(!ZmHeapSharded_<Foo<int>>{});
ZuAssert(ZmHeapSharded_<Bar<int>>{});

using namespace ZuTestUtil;

void heapTest()
{
  ZuTestScope(heapTest);

  // Two cached objects expose overlap if small blocks cannot hold a free-list link.
  ZmHeapMgr::init("Foo", 0, 0, ZmHeapConfig{2, {}});
  using FooI = Foo<int>;
  ZuPtr<FooI> foo = new FooI();
  foo->value = 42;
  ZuPtr<FooI> other = new FooI();
  ZuCheck(foo->value == 42);
  ZuCheck(other->value == 0);
  ZuCheck(foo.ptr() != other.ptr());

  using BarI = Bar<int>;
  ZuPtr<BarI> bar = new BarI();
  ZuCheck(bar->value == 0);

  ZuPtr<Plain> plain = new Plain();
  ZuPtr<EmptyID> empty = new EmptyID();
  ZuCheck(plain->value == 0);
  ZuCheck(empty->value == 0);

  ZuPtr<PlainExt> ext = new PlainExt();
  ext->other = 42;
  ZuCheck(ext->value == 0);
  ZuCheck(ext->other == 42);
}

template <typename T>
void alignedHeap()
{
  ZuTestScope(alignedHeap);
  T *objects[8];
  for (unsigned i = 0; i < 8; ++i) {
    objects[i] = new T;
    ZuCheck(!(uintptr_t(objects[i]) % alignof(T)));
    objects[i]->value = i + 1;
  }
  for (unsigned i = 0; i < 8; ++i) {
    ZuCheck(objects[i]->value == i + 1);
    for (unsigned j = 0; j < i; ++j)
      ZuCheck(objects[i] != objects[j]);
  }
  for (auto object : objects) delete object;
}

void alignedPlacement()
{
  ZuTestScope(alignedPlacement);
  alignas(AlignedPlain) unsigned char storage[sizeof(AlignedPlain)];
  auto object = new (storage) AlignedPlain;
  ZuCheck(static_cast<void *>(object) == storage);
  object->~AlignedPlain();
}

int main()
{
  ZuTestMain();
  ZuTestCall(heapTest);
  ZmHeapMgr::init("ZmHeapAllocTest.Aligned", 0, 0, ZmHeapConfig{8, {}});
  ZuTestCall(alignedHeap<Aligned>);
  ZuTestCall(alignedHeap<AlignedPlain>);
  ZuTestCall(alignedHeap<AlignedEmpty>);
  ZuTestCall(alignedHeap<AlignedOff>);
  ZuTestCall(alignedPlacement);
}

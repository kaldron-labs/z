//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <zof/ZuLib.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmRef.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZmLock.hh>
#include <zof/ZmAtomic.hh>

using namespace ZuTestUtil;

struct X : public ZmObject {
  unsigned x;

  X() : x(0) { }
  virtual ~X() { }

  virtual void helloWorld();

  void inc() { ++x; }
};

void X::helloWorld() { log("hello world"); }

struct Y : public X {
  virtual void helloWorld();
};

struct Z : public ZmObject { int m_z; };

template <typename>
struct ZCmp {
  static int cmp(const Z *z1, const Z *z2) { return z1->m_z - z2->m_z; }
  static bool less(const Z *z1, const Z *z2) { return z1->m_z < z2->m_z; }
  static bool equals(const Z *z1, const Z *z2) { return z1->m_z == z2->m_z; }
  static bool null(const Z *z) { return !z; }
  static const ZmRef<Z> &null() { static const ZmRef<Z> z; return z; }
};

// This test covers list and hash nodes retaining shared object references.
ZmListDerive(ZList, ZmRef<Z>, ZmListCmp<ZCmp>);
ZmHashKVDerive(ZHash, int, ZmRef<Z>, (ZmHash_Defaults));

ZmListDerive(ZList2, ZuCArray<20>, ZmListNode<ZuCArray<20>>);

using ShadowList = ZmList<unsigned, ZmListShadow<>>;

struct ShadowNode : ZmHeap<ShadowNode>, ShadowList::Node {
  unsigned *destroyed;

friend inline ZuStringT<"ZmTest.ShadowNode"> ZmHeapID(ShadowNode *);
  ShadowNode(unsigned *destroyed_) : ShadowList::Node{0U}, destroyed{destroyed_} { }
  ~ShadowNode() { ++*destroyed; }
};

using ZListDefault = ZmList<ZmRef<Z>, ZList_NTP>;
using ZListExplicit = ZmList<ZmRef<Z>, ZList_NTP, ZList_Node, ZList>;
ZuAssert((ZuIsSame<ZList::Impl, ZList>{}));
ZuAssert((ZuIsSame<ZList::Node, ZList_Node>{}));
ZuAssert((ZuIsSame<ZListExplicit::Node, ZList::Node>{}));
ZuAssert((ZuIsSame<ZListExplicit::NodeRef, ZList::NodeRef>{}));
ZuAssert((ZuIsSame<ZListExplicit::NodeMvRef, ZList::NodeMvRef>{}));
ZuAssert((sizeof(ZList::Node) == sizeof(ZListDefault::Node)));
ZuAssert((alignof(ZList::Node) == alignof(ZListDefault::Node)));

void Y::helloWorld() { log("hello world [Y]"); }

ZmRef<X> foo(X *xPtr) { return(xPtr); }

struct O : public ZmObject {
  mutable unsigned referenced, dereferenced;

  O() : referenced(0), dereferenced(0) { }
  ~O() { log("~O()"); }
#ifdef ZmObject_DEBUG
  void ref(const void *referrer = 0) const {
    ++referenced;
    ZmObject::ref(referrer);
  }
#else
  void ref() const { ++referenced; }
#endif
#ifdef ZmObject_DEBUG
  bool deref(const void *referrer = 0) const {
    ++dereferenced;
    return ZmObject::deref(referrer);
  }
#else
  bool deref() const { return ++dereferenced >= referenced; }
#endif
};

ZmListDerive(JoinList, unsigned, ZmListLock<ZmLock>);

static void testJoin()
{
  ZuTestScope(testJoin);
  {
    ZmList<unsigned> a, b;
    b.push(1U);
    a.unshift(ZuMv(b));
    b += ZuMv(a);
    ZuCHECK(a.empty() && b.head() == 1 && b.tail() == 1,
      "prepend to an empty list and append with +=");
    a.push(2U);
    a.push(3U);
    auto &result = (b -= ZuMv(a));
    ZuCHECK(&result == &b && a.empty() && !a.headPtr() && !a.tailPtr(),
      "-= returns the destination and drains the source");
    ZuCHECK(b.count_() == 3 && b.shiftVal() == 2 && b.shiftVal() == 3 &&
      b.shiftVal() == 1, "-= prepends the source in order");
  }
  JoinList list, src;
  auto drained = [&src] {
    return src.empty() && !src.headPtr() && !src.tailPtr();
  };
  src.push(3U);
  src.push(6U);
  auto first = src.headPtr(), last = src.tailPtr();
  list.push(ZuMv(src));
  ZuCHECK(drained() && list.headPtr() == first && list.tailPtr() == last,
    "push transfers both endpoints to an empty list");
  src.push(1U);
  src.push(2U);
  list.unshift(ZuMv(src));
  ZuCHECK(drained() && list.head() == 1 && list.tailPtr() == last,
    "unshift prepends the reused source");
  src.push(7U);
  list.push(ZuMv(src));
  list.unshift(ZuMv(src));
  ZuCHECK(drained() && list.count_() == 5 && list.tail() == 7,
    "append a singleton and prepend an empty list");
  {
    auto iter = list.iter();
    src.push(8U);
    iter.push(ZuMv(src));
    ZuCHECK(drained(), "iterator append drains the source");
    src.push(0U);
    iter.unshift(ZuMv(src));
    ZuCHECK(drained() && iter.key() == 0 && iter.key() == 1,
      "before iteration push appends and unshift prepends");
    ZuCHECK(iter.key() == 2 && iter() == first, "cursor reaches original node");
    src.push(4U);
    src.push(5U);
    iter.push(ZuMv(src));
    ZuCHECK(drained() && iter.key() == 4 && iter.key() == 5 && iter() == last,
      "iteration visits the inserted chain then resumes");
    src.push(9U);
    src.push(10U);
    iter.unshift(ZuMv(src));
    ZuCHECK(drained() && iter.count() == 11 && iter.key() == 7,
      "unshift leaves the cursor on the original node");
    iter.push(ZuMv(src));
    iter.unshift(ZuMv(list));
    ZuCHECK(iter.key() == 8 && !iter(), "empty and self joins preserve iteration");
  }
  static constexpr unsigned order[] = {0, 1, 2, 3, 4, 5, 9, 10, 6, 7, 8};
  unsigned i = sizeof(order) / sizeof(*order);
  while (i && list.popVal() == order[i - 1]) --i;
  ZuCHECK(!i, "reverse links across joins");
  ZuCHECK(list.empty() && !list.headPtr() && !list.tailPtr(), "all nodes removed");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testJoin);
  {
    unsigned destroyed = 0;
    {
      ShadowList list;
      auto first = new ShadowNode{&destroyed};
      auto second = new ShadowNode{&destroyed};
      list.pushNode(first);
      list.pushNode(second);
      delete first;
      delete second;
      // The owner has retired its nodes. Reset must not read their storage.
      list.clean();
      ZuCHECK(list.empty_() && !list.count_() && destroyed == 2,
	"shadow clean resets bookkeeping after node retirement");
      auto third = new ShadowNode{&destroyed};
      list.pushNode(third);
      delete third;
      // Destruction has the same borrowing contract as explicit clean.
    }
    ZuCHECK(destroyed == 3, "shadow destruction does not revisit retired nodes");
  }
  ZmRef<X> x = new X;

  {
    ZmRef<X> nullPtr;
    ZmRef<X> nullPtr_;

    ZuCHECK(!nullPtr, "null test 1");

    nullPtr = x;
    ZuCHECK(nullPtr, "null test 2");

    nullPtr = 0;
    ZuCHECK(!nullPtr, "null test 3");

    nullPtr_ = x;
    ZuCHECK(nullPtr_, "null test 5");

    nullPtr_ = nullPtr;
    ZuCHECK(!nullPtr_, "null test 6");

    nullPtr = x;
    ZuCHECK(nullPtr, "null test 7");

    nullPtr = nullPtr_;
    ZuCHECK(!nullPtr, "null test 8");

    nullPtr_ = (X *)0;
    ZuCHECK(!nullPtr_, "null test 9");
  }

  {
    ZmRef<X> xPtr = foo(x);
    ZmRef<X> xPtr_ = foo(x);

    ZuCHECK((X *)xPtr == &(*xPtr), "cast test 1");
    ZuCHECK((X *)xPtr_ == &(*xPtr_), "cast test 2");
  }

  {
    ZmRef<X> xPtr(x);

    xPtr->helloWorld();

    ZmRef<X> xPtr2 = x;

    (*xPtr2).helloWorld();

    xPtr = x;

    ZuCHECK(xPtr == xPtr2, "equality test 1");
    ZuCHECK(xPtr == (ZmRef<X>)xPtr2, "equality test 2");

    xPtr->helloWorld();

    X *xRealPtr = (X *)xPtr2;

    xRealPtr->helloWorld();
  }

  {
    ZmRef<Y> y = new Y;
    { ZmRef<Y> y2 = new Y; }

    {
      const ZmRef<Y> &source = y;
      ZmRef<X> copy{source};
      ZuCHECK(source && copy.ptr() == source.ptr(),
	"const derived reference copies into base without consuming source");
      ZmRef<X> copiedRvalue{ZuMv(source)};
      ZuCHECK(source && copiedRvalue.ptr() == source.ptr(),
	"const derived rvalue copies into base without consuming source");
    }

    ZmRef<Y> yPtr = y;
    ZmRef<X> xPtr = (ZmRef<X>)y;

    xPtr->helloWorld();
    yPtr->helloWorld();
    ((ZmRef<Y>)(Y *)(X *)xPtr)->helloWorld();
  }

  ZmRef<ZHash> hash = new ZHash(ZmHashParams().bits(8));
  ZmRef<Z> z = new Z;

  z->m_z = 1;

  hash->add(0, z);
  hash->add(1, z);
  hash->del(0);

  {
    ZHash::Iter i(*hash);

    ZuCHECK((Z *)i()->val() == (Z *)z, "collection test");
  }

  {
    ZList list;
    ZList list1;
    ZList list2;
    ZmRef<Z> z = new Z;

    z->m_z = 1234;

    list.add(z);
    list.add(z);
    list1.add(z);
    list2.add(z);
    list.del(z);
    list1.add(z);
    list2.add(z);
    z = list1.shiftVal();
    ZuCHECK(z->m_z == 1234, "list1 test 1");
    z = list2.shiftVal();
    ZuCHECK(z->m_z == 1234, "list2 test 1");
    list.del(z);
    z = list1.shiftVal();
    ZuCHECK(z->m_z == 1234, "list1 test 2");
    z = list2.shiftVal();
    ZuCHECK(z->m_z == 1234, "list2 test 2");

    ZList list3;
    ZmRef<Z> z2 = new Z, z3 = new Z;

    z2->m_z = 2345;
    z3->m_z = 3456;
    list1.add(z);
    list2.add(z);
    list3.add(z);
    list1.add(z2);
    list2.add(z2);
    list3.add(z2);
    list1.add(z3);
    list2.add(z3);
    list3.add(z3);
#ifdef ZmRef_DEBUG
    log("z:");
    z->debug();
    log("z2:");
    z2->debug();
    log("z3:");
    z3->debug();
#endif
    z = list1.shiftVal();
    ZuCHECK(z->m_z == 1234, "list1 test 3");
    z = list2.popVal();
    ZuCHECK(z->m_z == 3456, "list2 test 3");
    z = list1.shiftVal();
    ZuCHECK(z->m_z == 2345, "list1 test 4");
    z = list2.popVal();
    ZuCHECK(z->m_z == 2345, "list2 test 4");
    z = list1.shiftVal();
    ZuCHECK(z->m_z == 3456, "list1 test 5");
    z = list2.popVal();
    ZuCHECK(z->m_z == 1234, "list2 test 5");

    log("list3 iteration 1");
    {
      ZList::Iter iter(list3);

      while (z = iter.val())
	log("", z->m_z);
    }

    log("list3 iteration 2");
    {
      ZList::Iter iter(list3);

      while (z = iter.val())
	log("", z->m_z);
    }

    log("list3 iteration 3");
    {
      ZList::Iter iter(list3);

      while (z = iter.val())
	log("", z->m_z);
    }

    log("list tests 1 ok");
    log("list2 count: ", list2.count_());
  }

  {
    ZList2 list;
    list.addNode(new ZList2::Node("foo"));
    list.addNode(new ZList2::Node("bar"));
    list.addNode(new ZList2::Node("baz"));
    {
      ZList2::Iter iter(list);
      ZList2::NodeRef z;

      while (z = iter())
	log(z->data());
    }
  }

  {
    ZmRef<O> p;
    {
      ZmRef<O> o = new O();

      ZuCheck(o->referenced == 1 && !o->dereferenced);
      p = o;
    }
    ZuCheck(p->referenced == 2 && p->dereferenced == 1);
    ZmRef<O> q = ZuMv(p);
    ZuCheck(!p);
    ZuCheck(q->referenced == 2 && q->dereferenced == 1);
  }

  {
    ZmRef<O> p = new O();
    ZuCheck(p->referenced == 1 && !p->dereferenced);
    static auto fn = [](O *o) {
      ZuCheck(o->referenced == 1);
      ZmRef<O> p = o;
      ZuCheck(o->referenced == 2);
    };
    fn(p);
    ZuCheck(p->referenced == 2 && p->dereferenced == 1);
  }
}

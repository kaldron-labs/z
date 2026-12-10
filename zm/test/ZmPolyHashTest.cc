//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuDerive.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZuDemangle.hh>
#include <zof/ZuPrint.hh>

#include <zof/ZmPolyHash.hh>
#include <zof/ZmPolyCache.hh>
#include <zof/ZmLHash.hh>

using namespace ZuTestUtil;

struct Foo_ {
  int i, j, k, l;

  template <typename S> void print(S &s) const {
    s << '{' << i << ',' << j << ',' << k << ',' << l << '}';
  }
  friend ZuPrintFn ZuPrintType(Foo_ *);
};

ZuStruct(Foo_,
    ((i), (Keys<0>)),
    ((j), ((Keys<1, 2>))),
    ((k), ((Keys<0, 1>))),
    ((l), (Keys<3>)));

ZmPolyHashDerive(Hash, Foo_, ZmPolyHash_Defaults);
using Foo = Hash::Node;

static void directNodes()
{
  ZuTestScope(directNodes);
  using Direct = ZmPolyHash<Foo_>;
  Direct hash("direct");
  auto node = new Direct::Node{7, 8, 9, 10};
  hash.add(node);
  ZuCheck(hash.find<0>(ZuFwdTuple(7, 9)) == node);
  ZuCheck(hash.find<1>(ZuFwdTuple(8, 9)) == node);
  ZuCheck(hash.find<2>(ZuFwdTuple(8)) == node);
  ZuCheck(hash.find<3>(ZuFwdTuple(10)) == node);
  auto removed = hash.del<1>(ZuFwdTuple(8, 9));
  ZuCheck(removed == node);
  ZuCheck(!hash.find<0>(ZuFwdTuple(7, 9)) &&
      !hash.find<2>(ZuFwdTuple(8)) && !hash.find<3>(ZuFwdTuple(10)));
}

static void telemetry()
{
  ZuTestScope(telemetry);
  ZmPolyHash<Foo_> first{"grouped"};
  ZmPolyHash<Foo_> second{"grouped"};
  ZmPolyCache<Foo_> cache{"grouped"};
  auto movedCache = ZuMv(cache);
  ZmHash<int> hash{"grouped"};
  ZmLHash<int> linear{"grouped"};
  Ztc::HashTelemetry before, after;
  first.hash<0>()->telemetry(before);
  auto moved = ZuMv(first);
  moved.hash<0>()->telemetry(after);
  ZuCheck(before.logicalID && before.logicalID == after.logicalID &&
    after.indexID == 0 && after.primary);
  moved.hash<1>()->telemetry(after);
  ZuCheck(after.logicalID == before.logicalID && after.indexID == 1 && !after.primary);
  second.hash<0>()->telemetry(after);
  ZuCheck(after.logicalID != before.logicalID && after.primary);
  auto secondID = after.logicalID;
  second.add(new ZmPolyHash<Foo_>::Node{1, 2, 3, 4});
  ZmPolyHash<Foo_> replacement{"replaced"};
  replacement.add(new ZmPolyHash<Foo_>::Node{4, 3, 2, 1});
  replacement = ZuMv(second);
  replacement.hash<0>()->telemetry(after);
  ZuCheck(after.logicalID == secondID && replacement.find<1>(ZuFwdTuple(2, 3)));

  Ztc::HashMgr::capture(
    [](Ztc::Hash *object) { return object->telKey().p<0>() == "grouped"; },
    [a = before.logicalID, b = after.logicalID](auto captures, uint64_t) {
      uint64_t cacheID = 0, hashID = 0, linearID = 0;
      unsigned members = 0, primary = 0;
      for (const auto &data : captures) {
	if (data.logicalID == a || data.logicalID == b) continue;
	if (data.linear) linearID = data.logicalID;
	else if (!data.primary) cacheID = data.logicalID;
      }
      for (const auto &data : captures) {
	if (data.logicalID == cacheID && cacheID) {
	  ++members;
	  if (data.primary) ++primary;
	} else if (data.logicalID != a && data.logicalID != b && !data.linear) {
	  hashID = data.logicalID;
	}
      }
      ZuCheck(cacheID && members == 4 && primary == 1);
      ZuCheck(linearID && hashID && linearID != hashID && linearID != cacheID);
    });
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(directNodes);
  ZuTestCall(telemetry);
  Hash hash("test");
  hash.add(new Foo{1,2,3,4});
  hash.add(new Foo{2,3,4,5});
  hash.add(new Foo{3,4,5,6});
  hash.add(new Foo{5,5,5,5});
  {
    auto x = hash.del<0>(ZuFwdTuple(1,3));
    ZuCheck(x);
    ZuCheck(x->i == 1 && x->j == 2 && x->k == 3 && x->l == 4);
    log(ZuDemangle<decltype(x)>{});
    log(ZuBoxPtr(static_cast<Foo *>(x)).hex());
    log(*x);
  }
  {
    log("iteration:");
    auto i = hash.iter();
    unsigned n = 0;
    while (auto node = i()) {
      ++n;
      log(*node);
    }
    ZuCheck(n == 3);
  }
  {
    auto x = hash.find<0>(ZuFwdTuple(2,4));
    ZuCheck(x);
    ZuCheck(x->i == 2 && x->j == 3 && x->k == 4 && x->l == 5);
    log("find<0>({2,4}): ", *x);
    x = hash.find<1>(ZuFwdTuple(3,4));
    ZuCheck(x);
    ZuCheck(x->i == 2 && x->j == 3 && x->k == 4 && x->l == 5);
    log("find<1>({3,4}): ", *x);
    x = hash.find<2>(ZuFwdTuple(3));
    ZuCheck(x);
    ZuCheck(x->i == 2 && x->j == 3 && x->k == 4 && x->l == 5);
    log("find<2>({3}): ", *x);
    x = hash.find<3>(ZuFwdTuple(5));
    ZuCheck(x);
    ZuCheck(x->i == 5 && x->j == 5 && x->k == 5 && x->l == 5);
    log("find<3>({5}): ", *x);
  }
  {
    log("iteration<3>({5}):");
    auto i = hash.iter<3>(ZuFwdTuple(5));
    unsigned n = 0;
    while (auto node = i()) {
      ++n;
      log(*node);
    }
    ZuCheck(n == 2);
  }
}

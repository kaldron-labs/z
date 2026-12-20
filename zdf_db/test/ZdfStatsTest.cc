//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZdfDBStats.hh>

using namespace ZuTestUtil;

void describe(const ZdfDB::StatsTree<> &w) {
  if (!verbose) return;
  log("iteration");
  for (auto i = w.begin(), n = w.end(); i != n; ++i)
    log(i->first, ' ', i->second);
  log("\norder");
  for (unsigned i = 0, n = w.count(); i < n; i++) {
    auto j = w.order(i);
    log(j->first, ' ', j->second);
  }
  log("\nstats",
    "\ncount=", ZuBoxed(w.count()),
    " min=", ZuBoxed(w.minimum()),
    " max=", ZuBoxed(w.maximum()),
    " mean=", ZuBoxed(w.mean()).fp<-8>(),
    " stddev=", ZuBoxed(w.std()).fp<-8>(),
    " median=", ZuBoxed(w.median()).fp<-8>(),
    " 80%=", ZuBoxed(w.rank(0.80)),
    " 95%=", ZuBoxed(w.rank(0.95)), '\n');
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  using namespace ZdfDB;
  ZdfDB::StatsTree w;
  {
    describe(w);
    w.add(42);
    describe(w);
    w.add(42.1);
    describe(w);
    w.add(42);
    describe(w);
    w.add(42.2);
    describe(w);
    w.add(42);
    describe(w);
    w.add(42.3);
    describe(w);
    w.add(42.4);
    w.add(42.4);
    w.add(42.4);
    describe(w);
    w.del(42);
    w.del(42.4);
    describe(w);
    w.del(42);
    w.del(42.4);
    describe(w);
    w.del(42);
    w.del(42.4);
    describe(w);
    w.add(42);
    w.del(42.2);
    w.del(42.3);
    describe(w);
  }
  ZuCHECK(w.count() == 2, "final count");
  ZuCHECK(w.minimum() == 42 && w.maximum() == 42.1, "final range");
  return 0;
}

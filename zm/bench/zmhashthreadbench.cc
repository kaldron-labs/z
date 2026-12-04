//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <iostream>

#include <zof/ZuDerive.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmThread.hh>

struct Connection : public ZmObject { };

// Exercise concurrent insertion, removal, and lookup of shared connections.
ZmHashKVDerive(ConnHash, int, ZmRef<Connection>, (ZmHashLock<ZmPLock>));

struct TestObject {
  ZmRef<ConnHash>	connHash = new ConnHash;
  const ZmRef<Connection> connections[2] = {new Connection, new Connection};
  unsigned		inserted = 0;
  unsigned		removed = 0;
  unsigned		found = 0;
  unsigned		foundHits = 0;

  void inserter(unsigned count) {
    for (unsigned i = 0; i < count; i++)
      connHash->findAdd(15, connections[i & 1]);
    inserted = count;
  }
  void remover(unsigned count) {
    for (unsigned i = 0; i < count; i++) connHash->del(15);
    removed = count;
  }
  void finder(unsigned count) {
    unsigned hits = 0;
    for (unsigned i = 0; i < count; i++)
      if (connHash->findVal(15)) ++hits;
    foundHits = hits;
    found = count;
  }
};

void usage_()
{
  std::cout <<
    "Usage: zmhashthreadbench [ITERATIONS]\n"
    "  ITERATIONS defaults to 100000\n";
  Zm::exit(1);
}

int main(int argc, char **argv)
{
  unsigned iterations = 100000;

  if (argc > 2) usage_();
  if (argc == 2) {
    iterations = atoi(argv[1]);
    if (!iterations) usage_();
  }

  TestObject prog;
  ZmSemaphore ready, go;
  auto run = [&prog, &ready, &go, iterations](auto fn) {
    ready.post();
    go.wait();
    (prog.*fn)(iterations);
  };

  ZmThread inserter{[run]() { run(&TestObject::inserter); }};
  ZmThread remover{[run]() { run(&TestObject::remover); }};
  ZmThread finder{[run]() { run(&TestObject::finder); }};
  ZmAssert_(inserter && remover && finder);

  for (unsigned i = 0; i < 3; ++i) ready.wait();
  ZuTime start = Zm::now();
  for (unsigned i = 0; i < 3; ++i) go.post();

  inserter.join();
  remover.join();
  finder.join();

  ZuTime elapsed = Zm::now();
  elapsed -= start;

  unsigned inserted = prog.inserted;
  unsigned removed = prog.removed;
  unsigned found = prog.found;
  unsigned foundHits = prog.foundHits;
  unsigned remaining = prog.connHash->count_();

  std::cout << "iterations: " << iterations << '\n'
	    << "inserted: " << inserted << '\n'
	    << "removed: " << removed << '\n'
	    << "found: " << found << '\n'
	    << "foundHits: " << foundHits << '\n'
	    << "remaining: " << remaining << '\n'
	    << "elapsed: " << elapsed.interval() << '\n';

  if (inserted != iterations || removed != iterations || found != iterations ||
      foundHits > found || remaining > 1) {
    std::cout << "FAILED\n";
    return 1;
  }

  std::cout << "OK\n";
  return 0;
}

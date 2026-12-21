//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>
#include "../../zmq/test/ZmqTest.hh"
#include "ZmqPGM.hh"

using namespace ZuTestUtil;
using namespace Zmq;

static void lifecycle()
{
  ZuTestScope(lifecycle);
  ZiMultiplex mx{ZmqTest::params()};
  Hub a, b, late;
  auto network = getenv("ZMQ_NETWORK");
  PGMCf pgm{network ? network : ";239.192.42.1", 21100, 21101};
  HubCf cf{.module = getenv("ZMQ_MODULE"), .config = &pgm};
  cf.rx = "ioTx";
  ZuCheck(!a.init(cf, &mx, {}));
  cf.rx = "missing";
  ZuCheck(!a.init(cf, &mx, {}));
  cf.rx = cf.tx;
  ZuCheck(!a.init(cf, &mx, {}));
  cf.rx = "mqRx";
  ZuCheck(a.init(cf, &mx, {}));
  ZuCheck(!late.init(cf, &mx, {}));
  cf.rx = "rxB";
  cf.tx = "txB";
  ZuCheck(b.init(cf, &mx, {}));
  ZuCheck(!mx.alloc().is<ZeException>());
  ZuCheck(!late.init(cf, &mx, {}));
  ZuCheck(mx.start());
  ZuCheck(a.start() && b.start());
  ZmqTest::close(a);
  ZuCheck(b.alloc());
  ZmqTest::close(b);
  mx.stop();
}

// Leave exactly two descriptors for the Rx epoll and wake handles. Tx
// startup then fails after all Rx watches have been installed.
static void partial()
{
  ZuTestScope(partial);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  auto network = getenv("ZMQ_NETWORK");
  PGMCf pgm{network ? network : ";239.192.42.1", 21100, 21101};
  HubCf cf{.module = getenv("ZMQ_MODULE"), .config = &pgm};
  ZuCheck(hub.init(cf, &mx, {}) && mx.start());
  rlimit orig{};
  int first = dup(STDIN_FILENO);
  int second = dup(STDIN_FILENO);
  ZuCheck(first >= 0 && second >= 0 && !getrlimit(RLIMIT_NOFILE, &orig));
  rlimit limit{rlim_t(second + 1), orig.rlim_max};
  close(first);
  close(second);
  ZuCheck(!setrlimit(RLIMIT_NOFILE, &limit));
  bool started = hub.start();
  ZuCheck(!setrlimit(RLIMIT_NOFILE, &orig));
  if (started) ZmqTest::close(hub);
  mx.stop();
  ZuCheck(!started);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(lifecycle);
  ZuTestCall(partial);
}

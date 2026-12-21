//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZmqTest_HH
#define ZmqTest_HH

#include <zof/ZuTestUtil.hh>
#include <zof/ZmBlock.hh>
#include <zof/Zmq.hh>

namespace ZmqTest {

inline ZiMxParams params()
{
  return ZiMxParams{}.scheduler([](auto &p) {
    p.nThreads(6)
      .thread(3, [](auto &t) { t.isolated(true).name("mqRx"); })
      .thread(4, [](auto &t) { t.isolated(true).name("mqTx"); })
      .thread(5, [](auto &t) { t.isolated(true).name("rxB"); })
      .thread(6, [](auto &t) { t.isolated(true).name("txB"); });
  });
}

inline void close(Zmq::Hub &hub)
{
  ZmBlock<>{}([&hub](auto done) { hub.close(ZuMv(done)); });
}

}

#endif

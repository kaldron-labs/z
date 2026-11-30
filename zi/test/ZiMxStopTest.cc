//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifdef _WIN32

#include <zof/ZuTestUtil.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZiMultiplex.hh>

static void testStopWithPendingAccept()
{
  ZuTestScopeRT(testStopWithPendingAccept);
  ZiMultiplex mx;
  auto rx = mx.allocator<Zi::IOBufType::Rx>();
  ZuCheckRT(rx);
  if (!rx) return;
  bool started = mx.start();
  ZuCheckRT(started);
  if (!started) return;

  ZmSemaphore listening;
  bool ready = false;
  mx.listen([&ready, &listening](const ZiListenInfo &info) {
    ready = info.port != 0;
    listening.post();
  }, [&listening](bool) { listening.post(); },
    [](const ZiCxnInfo &) -> ZiConnection * { return nullptr; },
    ZiIP{"127.0.0.1"}, 0, 1, rx);
  ZuCheckRT(!listening.timedwait(Zm::now(5)) && ready);
  ZuCheckRT(mx.stop());
}

int main()
{
  ZuTestMain();
  ZuTestCall(testStopWithPendingAccept);
  return 0;
}

#endif

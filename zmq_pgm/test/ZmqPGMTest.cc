//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <errno.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <zof/ZmScratch.hh>
#include <zof/ZtString.hh>
#include <zof/ZfCf.hh>

#include "../../zmq/test/ZmqTest.hh"

using namespace ZuTestUtil;
using namespace Zmq;

static ZmAtomic<unsigned> refuseProvider;

extern "C" ZuExport_API int epoll_ctl(int epoll, int op, int fd, epoll_event *event) noexcept
{
  if (op == EPOLL_CTL_ADD && refuseProvider.load_()) {
    sockaddr_in local{};
    socklen_t size = sizeof(local);
    if (!getsockname(fd, reinterpret_cast<sockaddr *>(&local), &size) &&
        size == sizeof(local) && local.sin_family == AF_INET &&
        ntohs(local.sin_port) == 21101 && refuseProvider.xch(0)) {
      errno = ENOSPC;
      return -1;
    }
  }
  return syscall(SYS_epoll_ctl, epoll, op, fd, event);
}

static auto config()
{
  auto network = getenv("ZMQ_NETWORK");
  return ZfCf::scan(ZtString<>{} << "network: \"" <<
    (network ? network : ";239.192.42.1") << "\", port: 21100, udp: 21101");
}

static void invalidConfig()
{
  ZuTestScope(invalidConfig);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  HubCf cf{.module = getenv("ZMQ_MODULE")};
  ZuCheck(!hub.init(cf, &mx, {}));
  const char *invalid[] = {
    "port: 21100",
    "network: \";239.192.42.1\"",
    "network: \";239.192.42.1\", port: 0",
    "network: \";239.192.42.1\", port: 21100, fragment: invalid"
  };
  bool rejected = true;
  for (auto text : invalid) {
    auto [length, node] = ZfCf::scan(text);
    cf.protocolCf = node;
    rejected &= !hub.init(cf, &mx, {});
  }
  ZuCheck(rejected);
}

static void lifecycle()
{
  ZuTestScope(lifecycle);
  ZiMultiplex mx{ZmqTest::params()};
  Hub a, b, late;
  auto [length, node] = config();
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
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

static void multicast()
{
  ZuTestScopeRT(multicast);
  ZiMultiplex mx{ZmqTest::params()};
  ZmSemaphore received;
  Hub sender, receiver;
  auto [length, node] = config();
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t>) {
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
  };
  handler.dataFn = [&received](Sub *, RxMsg *msg, ZuSpan<uint8_t>) {
    if (msg->buf->cspan() == "IBM 123.45") received.post();
  };
  ZuCheckRT(sender.init(cf, &mx, {}), return);
  cf.rx = "rxB";
  cf.tx = "txB";
  ZuCheckRT(receiver.init(cf, &mx, ZuMv(handler)), return);
  auto feed = sender.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  sender.publish(feed);
  auto prices = receiver.addFeed("prices");
  receiver.subscribe(prices, prices->addTopic("IBM"));
  ZuCheckRT(mx.start(), return);
  bool rx = receiver.start();
  bool tx = rx && sender.start();
  ZuCheckRT(rx && tx);
  if (tx) {
    auto stream = sender.send(feed, topic, {});
    stream << "IBM 123.45";
    ZuCheckRT(stream.flush() && !received.timedwait(Zm::now(5)));
    ZmqTest::close(sender);
  }
  if (rx) ZmqTest::close(receiver);
  ZuCheckRT(mx.stop());
}

static void providerBindFailure()
{
  ZuTestScope(providerBindFailure);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  auto [length, node] = config();
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_port = htons(21101);
  ZuCheck(fd >= 0 && !bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local)));
  ZuCheck(hub.init(cf, &mx, {}) && mx.start());
  bool started = hub.start();
  ZuCheck(!started);
  if (started) ZmqTest::close(hub);
  close(fd);
  ZuCheck(mx.stop());
}

static void scratchFallback()
{
  ZuTestScope(scratchFallback);
  auto self = ZmSelf();
  const auto before = self->allocHeap();
  const unsigned size = unsigned(ZmStackAvail() / 2) + 2;
  {
    auto scratch = ZmScratch(uint8_t, size);
    scratch.data()[0] = 1;
    scratch.data()[size - 1] = 2;
    ZuCheck(scratch.data()[0] + scratch.data()[size - 1] == 3);
  }
  ZuCheck(self->allocHeap() == before + 1);
}

static void providerRegistrationFailure()
{
  ZuTestScope(providerRegistrationFailure);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  auto [length, node] = config();
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
  ZuCheck(hub.init(cf, &mx, {}) && mx.start());
  refuseProvider = 1;
  bool started = hub.start();
  bool refused = !refuseProvider.xch(0);
  ZuCheck(!started && refused);
  if (started) ZmqTest::close(hub);
  ZuCheck(mx.stop());
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(invalidConfig);
  ZuTestCall(lifecycle);
  ZuTestCall(multicast);
  ZuTestCall(providerBindFailure);
  ZuTestCall(providerRegistrationFailure);
  ZuTestCall(scratchFallback);
}

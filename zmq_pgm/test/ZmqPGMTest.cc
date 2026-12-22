//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <errno.h>
#include <stdlib.h>
#ifdef __linux__
#include <sys/epoll.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include <zof/ZuAssert.hh>

#include <zof/ZmScratch.hh>

#include <zof/ZtArray.hh>

#include <zof/ZfCf.hh>

#include <zof/ZiIOBuf.hh>
#include <zof/ZiIP.hh>

#include <zof/ZmqTest.hh>

#include <zof/ZmqPGMFixed.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMSeqList.hh>
#include <zof/ZmqPGMTSI.hh>

using namespace ZuTestUtil;
using namespace Zmq;

namespace Zmq::PGMImpl {
  ZuAssert(fp8tou(fp8(1) + 127) == 1 && fp8tou(fp8(1) + 128) == 2);
  ZuAssert(fp16tou(fp16(1) + 32767) == 1 && fp16tou(fp16(1) + 32768) == 2);
  ZuAssert(fp8mul(fp8div(fp8(3), fp8(2)), fp8(2)) == fp8(3));
  ZuAssert(fp16pow(fp16(2), 0) == fp16(1));
  ZuAssert(fp16pow(fp16div(fp16(1), fp16(2)), 3) == fp16(1) / 8);
}

#ifdef __linux__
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
#endif

static auto config(unsigned window = 1024)
{
  auto network = getenv("ZMQ_NETWORK");
  ZtArray<char, ZtArrayHeapID<"Zmq.PGM.TestConfig">> text;
  text << "network: \"" <<
    (network ? network : ";239.192.42.1") << "\", port: 21100, udp: 21101, window: " << window;
  return ZfCf::scan(text);
}

static void sessionIDs()
{
  ZuTestScope(sessionIDs);
  PGMImpl::TSI a{}, b{};
  ZuCheck(!*a && a == b);
  constexpr uint8_t wireID[] = {0, 0, 0, 0, 0, 1};
  a.gsi = ZuCast<PGMImpl::GSI>(wireID);
  ZuCheck(*a && a.gsi != b.gsi && a != b);
  b.gsi = a.gsi;
  ZuCheck(a.gsi == b.gsi && a == b);
  b.sport = 1234;
  ZuCheck(a != b);
  ZuArray<char, 64> out;
  out << b << ' ' << PGMImpl::SeqList{2, {0, UINT32_MAX}};
  ZuCheck(out == "0.0.0.0.0.1.1234 0 4294967295");
}

static void nakAddresses()
{
  ZuTestScope(nakAddresses);
  using namespace Zmq::PGMImpl;
  Zi::IOBufBuiltinAllocator<> storage;
  PacketState packet;
  packet.bind(storage.allocBuf());
  packet.pgmHeader = packet.backing->ptr<Header>();
  packet.offset = sizeof(Header);
  for (auto &source : {ZiIP{"192.0.2.1"}, ZiIP{"2001:db8::1"}}) {
    for (auto &group : {ZiIP{"239.192.42.1"}, ZiIP{"ff15::42"}}) {
      unsigned base = 20 + (source.v6() ? 12 : 0) + (group.v6() ? 12 : 0);
      Nak sent{source, group, {1, {UINT32_MAX}}}, received;
      sent.write(packet.pgmHeader, true);
      packet.len = base;
      ZuCheck(sent.length() == sizeof(Header) + base);
      ZuCheck(packet.pgmHeader->options == PacketFlags::Parity());
      ZuCheck(received.parse(packet));
      ZuCheck(received.source == source && received.group == group);
      ZuCheck(received.sequences.len == 1 && received.sequences.sqn[0] == UINT32_MAX);

      sent.sequences.len = std::size(sent.sequences.sqn);
      for (unsigned i = 1; i < sent.sequences.len; ++i)
	sent.sequences.sqn[i] = i - 1;
      sent.write(packet.pgmHeader, false);
      packet.len = sent.length() - sizeof(Header);
      ZuCheck(packet.len == base + 8 + 62 * sizeof(uint32_t));
      ZuCheck(packet.wire()[base] == Option::Length);
      ZuCheck(received.parse(packet));
      ZuCheck(received.sequences.len == sent.sequences.len);
      ZuCheck(!memcmp(received.sequences.sqn, sent.sequences.sqn, sizeof(sent.sequences.sqn)));
      bool rejected = true;
      while (packet.len) {
	--packet.len;
	if (received.parse(packet)) rejected = false;
      }
      ZuCheck(rejected);
    }
  }
}

static void nakOptions()
{
  ZuTestScope(nakOptions);
  using namespace Zmq::PGMImpl;
  Zi::IOBufBuiltinAllocator<> storage;
  PacketState packet;
  packet.bind(storage.allocBuf());
  packet.pgmHeader = packet.backing->ptr<Header>();
  packet.offset = sizeof(Header);
  Nak sent{ZiIP{"2001:db8::1"}, ZiIP{"239.192.42.1"}, {2, {7, 9}}}, received;
  sent.write(packet.pgmHeader, false);
  packet.len = sent.length() - sizeof(Header);
  auto bytes = packet.payload().data();
  auto length = reinterpret_cast<OptLength *>(bytes + 32);
  auto list = reinterpret_cast<OptHeader *>(length + 1);
  ZuCheck(received.parse(packet) && received.sequences.sqn[1] == 9);
  bytes[5] = 0;
  ZuCheck(!received.parse(packet));
  bytes[5] = AFI_IP6;
  bytes[25] = 0;
  ZuCheck(!received.parse(packet));
  bytes[25] = AFI_IP;
  ++list->opt_length;
  ZuCheck(!received.parse(packet));
  --list->opt_length;
  list->opt_type = Option::NAKList;
  ZuCheck(!received.parse(packet));

  // Add options after the list. The scan must reach the end marker.
  for (unsigned i = 3; i <= 17; ++i) {
    auto option = reinterpret_cast<OptHeader *>(bytes + packet.len);
    option->opt_type = Option::SYN | ZmqPGM_OPT_END;
    option->opt_length = sizeof(OptHeader);
    option->opt_reserved = 0;
    packet.len += sizeof(OptHeader);
    length->opt_total_length = packet.len - 32;
    ZuCheck(received.parse(packet) == (i <= 16));
    option->opt_type = Option::SYN;
  }
}

static void invalidConfig()
{
  ZuTestScope(invalidConfig);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  HubCf cf{.module = getenv("ZMQ_MODULE")};
  ZuCheck(!hub.init(cf, &mx, {}));
  const ZuCSpan invalid[] = {
    "port: 21100",
    "network: \";239.192.42.1,239.192.42.2\", port: 21100",
    "network: \";239.192.42.1;ff08::1\", port: 21100",
    "network: \";239.192.42.1;239.192.42.2;extra\", port: 21100",
    "network: \"192.0.2.1/33;239.192.42.1\", port: 21100",
    "network: \"[fe80::1%lo/129];ff08::1\", port: 21100",
    "network: \"127.0.0.1%lo;239.192.42.1\", port: 21100",
    "network: \"127.0.0.1;ff08::1\", port: 21100",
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
  ZmRef<Zi::IOBuf> first;
  auto [length, node] = config(3);
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t>) {
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
  };
  handler.dataFn = [&received, &first](Sub *, RxMsg *msg, ZuSpan<uint8_t>) {
    if (!first) first = msg->buf;
    if (msg->buf->cspan() == "IBM 123.45" || msg->buf->cspan() == "IBM 123.46")
      received.post();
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
    // Retain the first delivery through two complete turns of both windows.
    for (unsigned i = 0; i < 7; ++i) {
      auto stream = sender.send(feed, topic, {});
      stream << (i ? "IBM 123.46" : "IBM 123.45");
      bool delivered = stream.flush() && !received.timedwait(Zm::now(5));
      ZuCheckRT(delivered);
      if (!delivered) break;
    }
    ZmqTest::close(sender);
  }
  if (rx) ZmqTest::close(receiver);
  ZuCheckRT(first && first->cspan() == "IBM 123.45");
  first = nullptr;
  ZuCheckRT(mx.stop());
}

#ifdef __linux__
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
#endif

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

#ifdef __linux__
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
#endif

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(sessionIDs);
  ZuTestCall(nakAddresses);
  ZuTestCall(nakOptions);
  ZuTestCall(invalidConfig);
  ZuTestCall(lifecycle);
  ZuTestCall(multicast);
#ifdef __linux__
  ZuTestCall(providerBindFailure);
  ZuTestCall(providerRegistrationFailure);
#endif
  ZuTestCall(scratchFallback);
}

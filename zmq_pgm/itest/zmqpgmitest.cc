//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zof/ZmSemaphore.hh>
#include "../../zmq/test/ZmqTest.hh"
#include "ZmqPGM.hh"

using namespace ZuTestUtil;
using namespace Zmq;

// Fail the second full-size packet once, after OpenPGM has sent the first
// fragment. Match only the fixture's multicast destination.
static ZmAtomic<unsigned> sendFault{0};

extern "C" ZuExport_API ssize_t sendto(
  int fd, const void *data, size_t size, int flags,
  const sockaddr *addr, socklen_t addrLen)
{
  using Send = decltype(&sendto);
  static auto send = reinterpret_cast<Send>(dlsym(RTLD_NEXT, "sendto"));
  if (size > 1000 && addr && addr->sa_family == AF_INET &&
      reinterpret_cast<const sockaddr_in *>(addr)->sin_port == htons(21201)) {
    auto state = sendFault.load_();
    if (state == 1) sendFault = 2;
    else if (state == 2) {
      sendFault = 3;
      errno = ENOBUFS;
      return -1;
    } else if (state == 3) sendFault = 4;
  }
  return send(fd, data, size, flags, addr, addrLen);
}

struct Peer {
  pid_t		pid = -1;
  int		fd = -1;

  bool start(const char *network) {
    int input[2], output[2];
    if (pipe2(input, O_CLOEXEC) || pipe2(output, O_CLOEXEC)) return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, input[0], 0);
    posix_spawn_file_actions_adddup2(&actions, output[1], 1);
    char *args[] = {getenv("ZMQ_PEER"), const_cast<char *>(network), nullptr};
    int status = posix_spawn(&pid, args[0], &actions, nullptr, args, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(input[0]);
    close(output[1]);
    fd = input[1];
    char response[6];
    bool ok = !status && read(output[0], response, 6) == 6 &&
      !memcmp(response, "ready\n", 6);
    close(output[0]);
    return ok;
  }

  bool stop() {
    close(fd);
    int status;
    return pid > 0 && waitpid(pid, &status, 0) == pid && !status;
  }
};

static bool wait(ZmSemaphore &sem)
{
  return !sem.timedwait(Zm::now(5));
}

struct Delivery {
  ZmSemaphore		live, echo, repair, after, gap;
  RxQueue		updates;
  ZmRef<RxMsg>		retained;
  ZmRef<RxMsg>		reply;
  uint64_t		peer = 0;
  unsigned		active = 0;
  unsigned		count = 0;
  unsigned		resets = 0;

  void data(Sub *sub, RxMsg *msg, ZuSpan<uint8_t> span) {
    if (span[0] == 'Q') {
      ++count;
      if (sub->owner) {
	retained = msg;
	sub->close();
      } else {
	updates.add(msg);
      }
      live.post();
    } else if (span[0] == 'R') {
      peer = msg->source;
      reply = msg;
      echo.post();
    } else if (span[0] == 'S') {
      live.post();
    } else if (msg->buf->cspan() == "repair") {
      repair.post();
    } else if (msg->buf->cspan() == "after") {
      after.post();
    }
  }
};

static void multicast()
{
  ZuTestScope(multicast);
  ZiMultiplex mx{ZmqTest::params()};
  Hub sender, receiver;
  auto network = getenv("ZMQ_NETWORK");
  PGMCf pgm{network ? network : ";239.192.42.2",
    21200, 21201};
  HubCf cf{.module = getenv("ZMQ_MODULE"), .config = &pgm};
  Delivery delivery;
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t> span) {
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
    if (span.length() > 1) msg->seq = span[1];
  };
  handler.dataFn = {&delivery, ZmFnPtr<&Delivery::data>{}};
  handler.active = [&delivery](Sub *) { ++delivery.active; };
  handler.gap = [&delivery](Sub *, uint64_t source) {
    if (source == delivery.peer) {
      ++delivery.resets;
      delivery.gap.post();
    }
  };
  bool ready = sender.init(cf, &mx, {});
  cf.rx = "rxB";
  cf.tx = "txB";
  ready = ready && receiver.init(cf, &mx, ZuMv(handler));
  ZuCheck(ready);
  if (!ready) return;
  auto feed = sender.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  sender.publish(feed);
  auto prices = receiver.addFeed("prices");
  auto ibm = prices->addTopic("IBM");
  receiver.subscribe(prices, ibm, {}, &delivery);
  receiver.subscribe(prices, ibm);
  ZuCheck(mx.start() && sender.start());
  ZmSemaphore sent;
  unsigned accepted = 0;
  auto stream = sender.send(feed, topic,
    [&sent, &accepted](Pub *, Topic *, Outcome::T result) {
      accepted += result == Outcome::Accepted;
      sent.post();
    });
  stream << "before";
  ZuCheck(stream.flush() && wait(sent) && accepted == 1);
  ZuCheck(receiver.start() && delivery.active == 2);
  Peer peer;
  ZuCheck(peer.start(pgm.network));
  stream << "Q2";
  ZuCheck(stream.flush() && wait(sent) && wait(delivery.live) && wait(delivery.live));
  ZuCheck(wait(delivery.echo) && delivery.reply->buf->cspan() == "R2");
  // A multi-vector APDU followed by one exceeding PGM_MAX_FRAGMENTS.
  char multi[3951]{};
  multi[0] = 'Q';
  multi[1] = '3';
  sendFault = 1;
  stream << ZuCSpan{multi, sizeof(multi)};
  ZuCheck(stream.flush() && wait(sent) && wait(delivery.live));
  ZuCheck(sendFault == 4);
  multi[0] = 'R';
  ZuCheck(wait(delivery.echo) && delivery.reply->buf->cspan() ==
    (ZuCSpan{multi, sizeof(multi)}));
  char payload[18000];
  for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = char(i);
  payload[0] = 'Q';
  payload[1] = '4';
  stream << ZuCSpan{payload, sizeof(payload)};
  ZuCheck(stream.flush() && stream.flush() && wait(sent) && wait(delivery.live));
  payload[0] = 'R';
  ZuCheck(wait(delivery.echo) && delivery.reply->buf->cspan() ==
    (ZuCSpan{payload, sizeof(payload)}));
  auto over = sender.send(feed, topic);
  over << ZuCSpan{payload, sizeof(payload)} << ZuCSpan{payload, sizeof(payload)};
  ZuCheck(!over.flush());
  ZuCheck(write(peer.fd, "r", 1) == 1 && wait(delivery.repair) && wait(delivery.after));
  ZuCheck(write(peer.fd, "g", 1) == 1 && wait(delivery.gap));
  stream << "Still live";
  ZuCheck(stream.flush() && wait(sent) && wait(delivery.live));
  ZuCheck(peer.stop());
  ZmqTest::close(receiver);
  ZuCheck(delivery.resets && delivery.count == 4);
  // The application snapshot includes sequence 2. Apply the two later
  // updates only, using the original retained queue nodes after Hub close.
  delivery.updates.head('3');
  auto three = delivery.updates.dequeue();
  auto four = delivery.updates.dequeue();
  ZuCheck(three && four && three->seq == '3' && four->seq == '4' &&
    three->buf->length == sizeof(multi) && four->buf->length == sizeof(payload) &&
    !delivery.updates.dequeue());
  ZuCheck(delivery.retained && delivery.retained->seq > '1' &&
    delivery.retained->buf->cspan() == "Q2");
  // Admit a burst immediately before sealing the Hub's Tx queue.
  constexpr unsigned Burst = 64;
  bool admitted = true;
  for (unsigned i = 0; i < Burst; ++i) {
    stream << "final";
    admitted &= stream.flush();
  }
  ZuCheck(admitted);
  ZmqTest::close(sender);
  mx.stop();
  ZuCheck(accepted == 5 + Burst);
}

int main(int argc, char **argv)
{
  signal(SIGPIPE, SIG_IGN);
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(multicast);
}

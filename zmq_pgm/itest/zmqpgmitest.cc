//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zof/ZmSemaphore.hh>
#include <zof/ZmScratch.hh>

#include <zof/ZtcHeap.hh>
#include <zof/ZtArray.hh>

#include <zof/ZfCf.hh>

#include <zof/ZmqTest.hh>
#ifdef ZmqPGM_AFP_MODULE
#include <zof/Zutcp.hh>
#endif

using namespace ZuTestUtil;
using namespace Zmq;

// Fail the second full-size packet once, after OpenPGM has sent the first
// fragment. Match only the fixture's multicast destination.
static ZmAtomic<unsigned> sendFault{0};
static ZmAtomic<const uint8_t *> refusedBacking;
static ZmAtomic<unsigned> originals{0}, fragments{0};
static ZmAtomic<unsigned> dropped{0}, repairs{0};
static ZmAtomic<const uint8_t *> droppedBacking;
static ZmAtomic<unsigned> distinctRepairBacking{0};
static ZmAtomic<unsigned> awaitingSpm{0};
static ZmSemaphore pathAnnounced;
static bool native = false;

// PGM common header and ODATA fields precede the option-length record.
namespace Wire {
enum {
  Type = 4, Flags = 5, Payload = 24, FirstOption = 28,
  Spm = 0, OData = 4, RData = 5, OptPresent = 1, OptFragment = 1, OptEnd = 0x80
};
}

extern "C" ZuExport_API ssize_t sendmsg(int fd, const msghdr *msg, int flags)
{
  using Send = decltype(&sendmsg);
  static auto send = reinterpret_cast<Send>(dlsym(RTLD_NEXT, "sendmsg"));
  if (!msg || msg->msg_iovlen != 1) return send(fd, msg, flags);
  auto packet = static_cast<const uint8_t *>(msg->msg_iov[0].iov_base);
  auto size = msg->msg_iov[0].iov_len;
  auto addr = static_cast<const sockaddr *>(msg->msg_name);
  if (size <= Wire::Flags || !addr || addr->sa_family != AF_INET ||
      reinterpret_cast<const sockaddr_in *>(addr)->sin_port != htons(native ? 0 : 21201))
    return send(fd, msg, flags);
  if (packet[Wire::Type] == Wire::Spm) {
    auto sent = send(fd, msg, flags);
    if (sent > 0 && awaitingSpm.xch(0)) pathAnnounced.post();
    return sent;
  }
  if (packet[Wire::Type] == Wire::RData) {
    auto sent = send(fd, msg, flags);
    if (sent > 0) {
      ++repairs;
      if (size == Wire::Payload + 2 && !memcmp(packet + Wire::Payload, "L5", 2) &&
	  droppedBacking.load_() != packet) ++distinctRepairBacking;
    }
    return sent;
  }
  if (packet[Wire::Type] != Wire::OData) return send(fd, msg, flags);
  if (size == Wire::Payload + 2 && !packet[Wire::Flags] &&
      packet[Wire::Payload] == 'L') {
    // Preserve delivery to the sender's local receive window. Only the
    // remote peer should detect a gap and request this repair.
    int hops = 0;
    if (setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &hops, sizeof(hops))) return -1;
    auto sent = send(fd, msg, flags);
    int error = errno;
    hops = 1;
    if (setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &hops, sizeof(hops))) return -1;
    errno = error;
    if (sent > 0) {
      droppedBacking = packet;
      ++dropped;
    }
    return sent;
  }
  if (size > 1000) {
    auto state = sendFault.load_();
    if (state == 1) sendFault = 2;
    else if (state == 2) {
      refusedBacking = packet;
      sendFault = 3;
      errno = ENOBUFS;
      return -1;
    } else if (state == 3) sendFault = refusedBacking.load_() == packet ? 4 : 5;
  }
  auto sent = send(fd, msg, flags);
  if (sent > 0) {
    if (size > Wire::FirstOption && (packet[Wire::Flags] & Wire::OptPresent) &&
	(packet[Wire::FirstOption] & ~Wire::OptEnd) == Wire::OptFragment)
      ++fragments;
    ++originals;
  }
  return sent;
}

class Peer {
public:
  Peer() = default;
  Peer(const Peer &) = delete;
  Peer &operator =(const Peer &) = delete;
  ~Peer() { stop(); }

  bool start(ZuCSpan network) {
    auto program = getenv("ZMQ_PEER");
    if (!program) return false;
    auto launcher = getenv("ZMQ_PEER_LAUNCH");
    int input[2], output[2];
    if (pipe2(input, O_CLOEXEC)) return false;
    if (pipe2(output, O_CLOEXEC)) {
      close(input[0]);
      close(input[1]);
      return false;
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, input[0], 0);
    posix_spawn_file_actions_adddup2(&actions, output[1], 1);
    Zmq::CfString networkArg{network};
    const char *args[] = {launcher, "--peer", program, networkArg.data(),
      native ? "0" : "21201", launcher ? "isolated" : "shared", nullptr};
    auto argv = args + (launcher ? 0 : 2);
    int status = posix_spawn(&m_pid, argv[0], &actions, nullptr,
      const_cast<char *const *>(argv), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(input[0]);
    close(output[1]);
    m_fd = input[1];
    char response[6];
    bool ok = !status && read(output[0], response, 6) == 6 &&
      !memcmp(response, "ready\n", 6);
    close(output[0]);
    if (!ok) stop();
    return ok;
  }

  bool stop() {
    if (m_fd >= 0) {
      close(m_fd);
      m_fd = -1;
    }
    if (m_pid <= 0) return false;
    int status;
    pid_t reaped;
    do reaped = waitpid(m_pid, &status, 0); while (reaped < 0 && errno == EINTR);
    bool ok = reaped == m_pid && !status;
    m_pid = -1;
    return ok;
  }
  bool stopped() const { return m_fd == -1 && m_pid == -1; }
  bool command(char c) { return write(m_fd, &c, 1) == 1; }

private:
  pid_t		m_pid = -1;
  int		m_fd = -1;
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

static ZuCSpan network()
{
  if (auto value = getenv("ZMQ_NETWORK")) return value;
  return ";239.192.42.2";
}

static ZuCSpan peerNetwork()
{
  if (auto value = getenv("ZMQ_PEER_NETWORK")) return value;
  return network();
}

static auto config(ZuCSpan options)
{
  ZtArray<char, ZtArrayHeapID<"Zmq.PGM.InteropConfig">> text;
  text << "network: \"" << network() << "\", port: 21200, udp: " <<
    (native ? 0 : 21201) << options;
  if (auto window = getenv("ZMQ_WINDOW"); window && *window)
    text << ", window: " << window;
  return ZfCf::scan(text);
}

static void badPeer()
{
  ZuTestScope(badPeer);
  Peer peer;
  ZuCheck(!peer.start("192.0.2.250;239.192.42.2"));
  ZuCheck(peer.stopped());
}

static void multicast(ZuCSpan options)
{
  ZuTestScope(multicast);
  ZiMultiplex mx{ZmqTest::params()};
  Hub sender, receiver;
  auto [length, node] = config(options);
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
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
  ZuCheck(peer.start(peerNetwork()));
  unsigned beforeShort = originals, beforeFragments = fragments;
  auto odd = stream.allocBuf(stream.headRoom() + 1);
  auto tail = stream.allocBuf(stream.headRoom());
  odd->append("2od");
  tail->append("d!");
  stream << 'Q' << ZuMv(odd) << ZuMv(tail);
  ZuCheck(stream.flush() && wait(sent) && wait(delivery.live) && wait(delivery.live));
  ZuCheck(wait(delivery.echo) && delivery.reply->buf->cspan() == "R2odd!");
  ZuCheck(originals == beforeShort + 1 && fragments == beforeFragments);
  // A multi-vector APDU followed by one exceeding PGM_MAX_FRAGMENTS.
  auto multi = ZmScratch(char, 3951);
  multi.length<true>(3951);
  multi[0] = 'Q';
  multi[1] = '3';
  sendFault = 1;
  stream << multi.cspan();
  ZuCheck(stream.flush() && wait(sent) && wait(delivery.live));
  ZuCheck(sendFault == 4);
  ZuCheck(fragments > beforeFragments);
  multi[0] = 'R';
  ZuCheck(wait(delivery.echo) && delivery.reply->buf->cspan() ==
    (multi.cspan()));
  auto payload = ZmScratch(char, 18000);
  payload.length(18000);
  for (unsigned i = 0; i < payload.length(); ++i) payload[i] = char(i);
  payload[0] = 'Q';
  payload[1] = '4';
  stream << payload.cspan();
  ZuCheck(stream.flush() && stream.flush() && wait(sent) && wait(delivery.live));
  payload[0] = 'R';
  ZuCheck(wait(delivery.echo) && delivery.reply->buf->cspan() ==
    (payload.cspan()));
  auto over = sender.send(feed, topic);
  over << payload.cspan() << payload.cspan();
  ZuCheck(!over.flush());
  ZuCheck(peer.command('r') && wait(delivery.repair) && wait(delivery.after));
  ZuCheck(peer.command('g') && wait(delivery.gap));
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
    three->buf->length == multi.length() && four->buf->length == payload.length() &&
    !delivery.updates.dequeue());
  ZuCheck(delivery.retained && delivery.retained->seq > '1' &&
    delivery.retained->buf->cspan() == "Q2odd!" &&
    delivery.retained->buf->allocator()->type == Zi::IOBufType::Rx);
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

static void singlePacket()
{
  ZuTestScope(singlePacket);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  auto [length, node] = config(", fragment: false");
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
  ZmSemaphore echo, sent;
  ZmRef<RxMsg> reply;
  unsigned completions = 0, accepted = 0, echoes = 0;
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t> span) {
    if (span[0] != 'R') return;
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
  };
  handler.dataFn = [&echo, &reply, &echoes](Sub *, RxMsg *msg, ZuSpan<uint8_t>) {
    ++echoes;
    reply = msg;
    echo.post();
  };
  ZuCheck(hub.init(cf, &mx, ZuMv(handler)));
  auto feed = hub.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  hub.publish(feed);
  hub.subscribe(feed, topic);
  ZuCheck(mx.start() && hub.start());
  Peer peer;
  ZuCheck(peer.start(peerNetwork()));
  bool isolated = getenv("ZMQ_PEER_NETWORK");
  awaitingSpm = isolated;
  auto done = [&sent, &completions, &accepted](Pub *, Topic *, Outcome::T outcome) {
    ++completions;
    accepted += outcome == Outcome::Accepted;
    sent.post();
  };
  auto stream = hub.send(feed, topic, done);
  // IPv4 MTU 1500, minus IP (20), PGM ODATA (24), and UDP (8) or Router Alert (4).
  constexpr unsigned UDPMax = 1448, RawMax = UDPMax + 4;
  unsigned mps = native ? RawMax : UDPMax;
  ZuCheck(stream.maxSize() - stream.headRoom() - stream.tailRoom() == mps);
  auto payload = ZmScratch(char, RawMax + 1);
  payload.length<true>(RawMax + 1);
  unsigned before = originals, beforeFragments = fragments;
  auto rejected = hub.send(feed, topic, done);
  payload[0] = 'Q';
  rejected << payload.cspan().trunc(mps + 1);
  ZuCheck(rejected.failed() && !rejected.flush());
  auto publish = [&stream, &payload, &sent, &echo, &reply](unsigned size) {
    payload[0] = 'Q';
    payload[size - 1] = char(size);
    stream << payload.cspan().trunc(size);
    if (!stream.flush() || !wait(sent) || !wait(echo)) return false;
    payload[0] = 'R';
    return reply && reply->buf->cspan() == payload.cspan().trunc(size);
  };
  ZuCheck(publish(mps - 1));
  ZuCheck(publish(mps));
  ZuCheck(originals == before + 2 && fragments == beforeFragments);
  auto checkRepair = [&stream, &sent, &echo, &reply] {
    // PGM repair needs a path announcement sent after the peer joined.
    if (!wait(pathAnnounced)) return false;
    unsigned beforeDrop = dropped, beforeRepairs = repairs;
    unsigned beforeDistinct = distinctRepairBacking;
    stream << "L5";
    if (!stream.flush() || !wait(sent)) return false;
    stream << "advance";
    if (!stream.flush() || !wait(sent) || !wait(echo)) return false;
    return dropped == beforeDrop + 1 && repairs > beforeRepairs &&
      distinctRepairBacking > beforeDistinct &&
      reply->buf->cspan() == "R5";
  };
  // The single Hub owns the unicast repair port in the distinct namespace.
  ZuCheck(!isolated || checkRepair());
  ZuCheck(peer.stop());
  ZmqTest::close(hub);
  mx.stop();
  awaitingSpm = 0;
  ZuCheck(completions == (isolated ? 4 : 2) && accepted == completions &&
    echoes == (isolated ? 3 : 2));
}

static void transportHeaps()
{
  ZuTestScope(transportHeaps);
  uint64_t allocs = 0, frees = 0;
  uint64_t rxAllocs = 0, rxFrees = 0;
  uint64_t txAllocs = 0, txFrees = 0;
  unsigned peers = 0, windows = 0, slots = 0;
  Ztc::HeapMgr::all([&allocs, &frees, &rxAllocs, &rxFrees,
      &txAllocs, &txFrees, &peers, &windows, &slots](Ztc::Heap *heap) {
    Ztc::HeapTelemetry row;
    heap->telemetry(row);
    if (row.id == "Zmq.PGM.DatagramRx") {
      rxAllocs += row.cacheAllocs + row.heapAllocs;
      rxFrees += row.cacheFrees + row.heapFrees;
      return;
    }
    if (row.id == "Zmq.PGM.DatagramTx") {
      txAllocs += row.cacheAllocs + row.heapAllocs;
      txFrees += row.cacheFrees + row.heapFrees;
      return;
    }
    if (row.id == "Zmq.PGM.Peer") ++peers;
    else if (row.id == "Zmq.PGM.RxWindow") ++windows;
    else if (row.id == "Zmq.PGM.RxSlots" || row.id == "Zmq.PGM.TxSlots") ++slots;
    else if (row.id != "Zmq.PGM.Cxn") return;
    allocs += row.cacheAllocs + row.heapAllocs;
    frees += row.cacheFrees + row.heapFrees;
  });
  ZuCheck(peers && windows && slots && allocs > 0);
  ZuCheck(allocs == frees);
  ZuCheck(txAllocs > 0 && txAllocs == txFrees);
  ZuCheck(rxAllocs > 0 && rxAllocs == rxFrees);
}

#ifdef ZmqPGM_AFP_MODULE
template <Zi::IOBufType::T Type>
static Zi::IOBufAllocator *pgmAllocator(ZiMultiplex &mx)
{
  return mx.findAllocator<Zi::IOBufPoolAllocator<
    Type, ZiIOBuf, 2048, ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>>();
}

static void afp()
{
  ZuTestScopeRT(afp);
  ZmRef<Zpkt::Env> env = new Zpkt::Env;
  ZmRef<Zutcp::MxPlugin> transport = new Zutcp::MxPlugin;
  ZiMultiplex mx{ZmqTest::params(), transport};
  Hub hub;
  auto [envLength, envCf] = ZfCf::scan(
    "module: \"" ZmqPGM_AFP_MODULE "\", interfaces: { pgm0: {} }");
  try {
    env->init(envCf);
    auto opened = env->nif(&mx, "pgm0");
    if (opened.is<ZeException>()) throw ZuMv(opened.p<ZeException>());
    ZmRef<Zpkt::Nif> device = opened.p<Zpkt::Nif *>();
    transport->init(&mx, env, ZuMv(device), {});
  } catch (ZeException &e) {
    ZuCheckRT(false, log_(e));
    return;
  }

  auto [length, node] = config("");
  Delivery delivery;
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t> span) {
    if (span[0] == 'L' || span[0] == 'Q') return;
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
  };
  handler.dataFn = {&delivery, ZmFnPtr<&Delivery::data>{}};
  HubCf cf{.module = getenv("ZMQ_MODULE"), .protocolCf = node};
  bool ready = hub.init(cf, &mx, ZuMv(handler)) && mx.start();
  ZuCheckRT(ready, log_("Zutcp/AFP multiplexer started"));
  if (!ready) return;

  // Join before the Hub sends its startup source-path announcements.
  Peer peer;
  bool peerUp = peer.start(peerNetwork());
  ZuCheckRT(peerUp, log_("canonical peer started"));
  bool started = peerUp && hub.start();
  ZuCheckRT(started, log_("Zutcp/AFP Hub started"));
  if (!started) {
    if (!peerUp) ZmqTest::close(hub);
    mx.stop();
    return;
  }

  auto feed = hub.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  hub.publish(feed);
  hub.subscribe(feed, topic);
  ZmRef<RxMsg> retainedRepair;
  {
    ZmSemaphore sent;
    unsigned accepted = 0;
    auto stream = hub.send(feed, topic,
      [&sent, &accepted](Pub *, Topic *, Outcome::T result) {
	accepted += result == Outcome::Accepted;
	sent.post();
      });
    stream << "Qafd";
    ZuCheckRT(stream.flush() && wait(sent) && wait(delivery.echo) &&
      delivery.reply->buf->cspan() == "Rafd" && delivery.reply->buf->registered(),
      log_("original and registered echo"));
    // The first data-driven SPM is scheduled at 100 ms. The peers can only
    // request repair after learning each other's path from an SPM.
    Zm::sleep(ZuTime{0, 300000000});
    stream << "L5";
    bool repaired = stream.flush() && wait(sent);
    stream << "advance";
    ZuCheckRT(repaired && stream.flush() && wait(sent) && wait(delivery.echo) &&
      delivery.reply->buf->cspan() == "R5" && accepted == 3, log_("outbound repair"));
    retainedRepair = delivery.reply;
    bool requested = peer.command('r');
    bool recovered = requested && wait(delivery.repair);
    bool advanced = requested && wait(delivery.after);
    ZuCheckRT(recovered && advanced, log_("inbound repair, recovered=", recovered,
      " advanced=", advanced));
    auto allocator = native ?
      pgmAllocator<Zi::IOBufType::TxRaw>(mx) : pgmAllocator<Zi::IOBufType::TxUDP>(mx);
    ZuCheckRT(allocator, log_("PGM has a registered transmit allocator"));
    if (allocator) {
      ZtArray<ZmRef<ZiIOBuf>, ZtArrayHeapID<"Zmq.PGM.TestHold">> held;
      while (auto buf = allocator->allocBuf()) held.push(ZuMv(buf));
      if (held.length()) {
	held.pop(); // Leave room for the first fragment only.
	auto payload = ZmScratch(char, 3951);
	payload.length(3951);
	memset(payload.data(), 't', payload.length());
	payload[0] = 'Q';
	stream << payload.cspan();
	bool flushed = stream.flush();
	bool blocked = sent.timedwait(Zm::now(ZuTime{0, 30000000})) != 0;
	held.clear();
	bool completed = blocked ? wait(sent) : true;
	payload[0] = 'R';
	ZuCheckRT(flushed && blocked && completed && accepted == 4 && wait(delivery.echo) &&
	  delivery.reply->buf->cspan() == payload.cspan(),
	  log_("fragmented publication resumes when the transmit pool has capacity"));
      } else {
	ZuCheckRT(false, log_("fixture can reserve registered transmit buffers"));
      }
    }
    ZuCheckRT(peer.stop(), log_("canonical peer stopped"));
  }
  ZmqTest::close(hub);
  ZuCheckRT(retainedRepair && retainedRepair->buf->registered() &&
    retainedRepair->buf->cspan() == "R5", log_("retained provider buffer after Hub close"));
  retainedRepair = nullptr;
  delivery.reply = nullptr;
  ZuCheckRT(mx.stop(), log_("Zutcp/AFP multiplexer stopped"));
}
#endif

static void exchange()
{
  ZuTestScopeRT(exchange);
  if (getenv("ZMQ_AFP")) {
#ifdef ZmqPGM_AFP_MODULE
    ZuTestCallRT(afp);
#else
    ZuCheckRT(false, log_("fixture requires the Zutcp and AF_PACKET modules"));
#endif
    return;
  }
  ZuTestCallRT(badPeer);
  ZuTestCallRT(multicast, "");
  ZuTestCallRT(multicast, ", fragment: true");
  ZuTestCallRT(singlePacket);
  ZuTestCallRT(transportHeaps);
}

int main(int argc, char **argv)
{
  signal(SIGPIPE, SIG_IGN);
  if (auto mode = getenv("ZMQ_NATIVE")) native = !strcmp(mode, "1");
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(exchange);
}

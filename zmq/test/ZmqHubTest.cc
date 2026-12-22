//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZmqTest.hh"

using namespace ZuTestUtil;
using namespace Zmq;

struct TestProtocol : public ZmHeap<TestProtocol>, public Protocol {
  friend inline ZuStringT<"Zmq.Test"> ZmHeapID(TestProtocol *);

  ZuSpan<const unsigned>	sizes;
  unsigned			attempts = 0;
  unsigned			packet = 0;
  unsigned			maxPublication = UINT32_MAX;
  bool				blocked = true, cancelled = false, ordered = true;

  Outcome::T send(Batch_ &batch) override {
    ordered = ordered && attempts < sizes.length() && batch.bytes == sizes[attempts];
    if (packet) ordered = ordered && batch.bufs.count_() == 1;
    ++attempts;
    return blocked ? Outcome::Pending : Outcome::Accepted;
  }
  void cancel() override { cancelled = true; }
  bool init(Hub *, const ZfCf::AnyNode *, ZiMultiplex *) override { return true; }
  bool start() override { return true; }
  unsigned mps() override { return packet; }
  unsigned limit() const override { return maxPublication; }
  void stop(Done done) override { done(); }
};

static void lifecycle()
{
  ZuTestScope(lifecycle);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  char path[] = "/missing";
  const char *module = path;
  HubCf cf{.module = module};
  path[0] = 0;
  ZuCheck(cf.module == "/missing");
  ZuCheck(!hub.init(cf, &mx, {}));
  ZuCheck(!hub.init({.module = "libc.so.6"}, &mx, {}));
  ZuCheck(hub.init({}, &mx, {}, new TestProtocol));
  ZuCheck(mx.start());
  ZuCheck(hub.start());
  ZmqTest::close(hub);
  hub.close(Done{});
  mx.stop();
}

static void routing()
{
  ZuTestScope(routing);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  unsigned active = 0, gaps = 0, routes = 0;
  unsigned counts[4]{};
  ZmRef<RxMsg> retained;
  HubHandler handler;
  handler.active = [&active](Sub *) { ++active; };
  handler.gap = [&gaps](Sub *, uint64_t source) { gaps += source == 1; };
  handler.frameFn = [](ZuSpan<uint8_t> span) -> int64_t {
    for (unsigned i = 0; i < span.length(); ++i)
      if (span[i] == '\n') return i + 1;
    return 0;
  };
  handler.routeFn = [&routes](Hub *hub, RxMsg *msg, ZuSpan<uint8_t> span) {
    ++routes;
    msg->feed = hub->findFeed(span[0] == 'P' ? "prices" : "other");
    msg->topic = msg->feed->findTopic(span[1] == 'I' ? "IBM" : "AAPL");
  };
  handler.dataFn = [&counts, &retained](Sub *sub, RxMsg *msg, ZuSpan<uint8_t>) {
    ++*static_cast<unsigned *>(sub->owner);
    if (sub->owner == counts) {
      retained = msg;
      sub->close();
    }
  };
  ZuCheck(hub.init({}, &mx, ZuMv(handler), new TestProtocol));
  auto prices = hub.addFeed("prices");
  auto ibm = prices->addTopic("IBM");
  prices->addTopic("AAPL");
  auto other = hub.addFeed("other");
  other->addTopic("IBM");
  hub.subscribe(prices, nullptr, {}, counts);
  hub.subscribe(prices, nullptr, {}, counts + 1);
  hub.subscribe(prices, ibm, {}, counts + 2);
  hub.subscribe(other, nullptr, {}, counts + 3);
  ZuCheck(mx.start() && hub.start());
  ZmBlock<>{}([&hub, &mx](auto done) {
    mx.run([&hub, done]() mutable {
      auto input = [&hub](uint64_t source, ZuCSpan text) {
	auto buf = hub.alloc();
	buf->append(ZuBSpan{text});
	hub.receive(source, ZuMv(buf));
      };
      input(2, "PI");
      input(1, "discard");
      hub.interrupt(1);
      input(2, "BM\nPAAPL\n");
      input(1, "OIBM\n");
      done();
    }, hub.rx());
  });
  ZmqTest::close(hub);
  mx.stop();
  ZuCheck(active == 4 && gaps == 4 && routes == 3);
  ZuCheck(counts[0] == 1 && counts[1] == 2 && counts[2] == 1 && counts[3] == 1);
  ZuCheck(retained && retained->source == 2 && retained->buf->cspan() == "PIBM\n");
}

static void publications(bool timeout)
{
  ZuTestScope(publications);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  ZmRef<TestProtocol> protocol = new TestProtocol;
  const unsigned sizes[] = {1400, 1400, 1, 5};
  protocol->sizes = sizes;
  HubCf cf{.capacity = 2, .drainInterval = ZuTime{ZuTime::Nano{50000000}}};
  ZuCheck(hub.init(cf, &mx, {}, protocol));
  auto feed = hub.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  auto pub = hub.publish(feed);
  ZuCheck(mx.start() && hub.start());
  unsigned accepted = 0, unsent = 0, unknown = 0;
  auto completed = [&accepted, &unsent, &unknown](Pub *, Topic *, Outcome::T r) {
    accepted += r == Outcome::Accepted;
    unsent += r == Outcome::NotSent;
    unknown += r == Outcome::Unknown;
  };
  auto a = hub.send(feed, topic, completed);
  auto b = hub.send(feed, topic, completed);
  char payload[1400]{};
  a << ZuCSpan{payload, sizeof(payload)};
  b << "b";
  ZuCheck(a.flush() && a.flush() && b.flush());
  a << "full";
  ZuCheck(!a.flush());
  {
    auto abandoned = hub.send(feed, topic, completed);
    abandoned << ZuCSpan{payload, sizeof(payload)};
  }
  if (!timeout) {
    ZmBlock<>{}([&mx, &hub, &protocol](auto done) {
      mx.run([&hub, &protocol, done]() mutable {
	protocol->blocked = false;
	hub.resume();
	done();
      }, hub.tx());
    });
    b << "again";
    b.flush();
  }
  pub->close();
  b << "closed";
  ZuCheck(!b.flush());
  ZmqTest::close(hub);
  mx.stop();
  ZuCheck(timeout ? (!accepted && unknown == 1 && unsent == 1 && protocol->cancelled) :
    (accepted == 3 && !unknown && !unsent && !protocol->cancelled &&
      protocol->attempts == 4 && protocol->ordered));
}

static void singleBuffer()
{
  ZuTestScope(singleBuffer);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  ZmRef<TestProtocol> protocol = new TestProtocol;
  constexpr unsigned MPS = 1200;
  const unsigned sizes[] = {MPS - 1, MPS};
  protocol->sizes = sizes;
  protocol->packet = MPS;
  protocol->blocked = false;
  ZuCheck(hub.init({.capacity = 2}, &mx, {}, protocol));
  auto feed = hub.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  hub.publish(feed);
  ZuCheck(mx.start() && hub.start());
  unsigned completions = 0, accepted = 0;
  auto send = [&hub, feed, topic, &completions, &accepted] {
    return hub.send(feed, topic, [&completions, &accepted](Pub *, Topic *, Outcome::T r) {
      ++completions;
      accepted += r == Outcome::Accepted;
    });
  };
  const char payload[MPS + 1]{};
  {
    auto s = send();
    s << ZuCSpan{payload, MPS + 1};
    ZuCheck(s.failed());
    s << 'x';
    ZuCheck(!s.flush() && s.failed());
  }
  {
    auto s = send();
    s << ZuCSpan{payload, MPS - 1} << 'x';
    ZuCheck(!s.failed());
    s << 'x';
    ZuCheck(s.failed() && !s.flush());
  }
  {
    auto s = send();
    s << 'x';
    ZuCheck(!s.reserve(MPS + 1) && s.failed() && !s.flush());
  }
  {
    auto s = send();
    s << 'x';
    ZuCheck(!s.reserve(MPS) && s.failed() && !s.flush());
  }
  {
    auto s = send();
    auto buf = s.allocBuf(s.headRoom());
    buf->append(ZuBSpan{payload, MPS + 1});
    s << ZuMv(buf);
    ZuCheck(s.failed() && !s.flush());
  }
  {
    auto s = send();
    auto buf = s.allocBuf(s.headRoom());
    buf->append(ZuBSpan{payload, 1});
    s << 'x' << ZuMv(buf);
    ZuCheck(s.failed() && !s.flush());
  }
  auto s = send();
  s << ZuCSpan{payload, MPS - 1};
  ZuCheck(s.flush());
  auto buf = s.allocBuf(s.headRoom());
  buf->append(ZuBSpan{payload, MPS});
  s << ZuMv(buf);
  ZuCheck(s.flush());
  ZmqTest::close(hub);
  mx.stop();
  ZuCheck(completions == 2 && accepted == 2 && protocol->attempts == 2 && protocol->ordered);
}

static void publicationLimit(unsigned mps)
{
  ZuTestScope(publicationLimit);
  ZiMultiplex mx{ZmqTest::params()};
  Hub hub;
  ZmRef<TestProtocol> protocol = new TestProtocol;
  constexpr unsigned Limit = 1200;
  const unsigned sizes[] = {Limit};
  protocol->sizes = sizes;
  protocol->packet = mps;
  protocol->maxPublication = Limit;
  protocol->blocked = false;
  ZuCheck(hub.init({.capacity = 1}, &mx, {}, protocol));
  auto feed = hub.addFeed("prices");
  auto topic = feed->addTopic("IBM");
  hub.publish(feed);
  ZuCheck(mx.start() && hub.start());
  char payload[Limit + 1]{};
  auto rejected = hub.send(feed, topic, [](Pub *, Topic *, Outcome::T) { ZuCheck(false); });
  rejected << ZuCSpan{payload, Limit} << 'x';
  ZuCheck(!rejected.flush() && rejected.failed());
  auto valid = hub.send(feed, topic);
  valid << ZuCSpan{payload, Limit};
  ZuCheck(valid.flush());
  ZmqTest::close(hub);
  mx.stop();
  ZuCheck(protocol->attempts == 1 && protocol->ordered);
}

static void tx()
{
  ZuTestScope(tx);
  ZuTestCall(publications, false);
  ZuTestCall(publications, true);
  ZuTestCall(singleBuffer);
  ZuTestCall(publicationLimit, 0);
  ZuTestCall(publicationLimit, 1300);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(lifecycle);
  ZuTestCall(routing);
  ZuTestCall(tx);
}

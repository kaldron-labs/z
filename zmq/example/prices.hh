#ifndef prices_HH
#define prices_HH

#include <zof/ZmBlock.hh>
#include <zof/ZfCf.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/Zmq.hh>

struct Prices {
  ZiMultiplex	mx{ZiMxParams{}.scheduler([](auto &p) {
    p.nThreads(4)
      .thread(3, [](auto &t) { t.isolated(true).name("mqRx"); })
      .thread(4, [](auto &t) { t.isolated(true).name("mqTx"); });
  })};
  Zmq::Hub	hub;
  Zmq::Feed	*feed;
  Zmq::Topic	*ibm;

  bool init(Zmq::HubHandler handler = {}) {
    auto [length, node] = ZfCf::scan(
      R"(network: "127.0.0.1;239.192.42.3", port: 21300, udp: 21301)");
    Zmq::HubCf cf{.module = Zmq_PGM_MODULE, .protocolCf = node};
    if (!hub.init(ZuMv(cf), &mx, ZuMv(handler))) return false;
    feed = hub.addFeed("prices");
    ibm = feed->addTopic("IBM");
    return true;
  }

  bool start() {
    if (!mx.start()) return false;
    if (hub.start()) return true;
    mx.stop();
    return false;
  }

  bool stop() {
    ZmBlock<>{}([this](auto done) { hub.close(ZuMv(done)); });
    return mx.stop();
  }
};

#endif

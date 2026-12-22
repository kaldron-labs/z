#include <iostream>

#include <zof/ZmSemaphore.hh>

#include "prices.hh"

using namespace Zmq;

int main()
{
  ZmSemaphore received;
  Prices prices;
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t> span) {
    if (!ZuCSpan{span}.match("prices.IBM ")) return;
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
  };
  handler.dataFn = {&received, [](ZmSemaphore *received, Sub *sub, RxMsg *msg, ZuSpan<uint8_t>) {
    sub->close();
    std::cout.write(msg->buf->ptr<char>(), msg->buf->length) << '\n';
    received->post();
  }};
  if (!prices.init(ZuMv(handler))) return 1;
  prices.hub.subscribe(prices.feed, prices.ibm);
  if (!prices.start()) return 1;
  received.wait();
  return prices.stop() ? 0 : 1;
}

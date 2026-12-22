#include <iostream>

#include <zof/ZmSemaphore.hh>

#include "prices.hh"

using namespace Zmq;

int main()
{
  ZmSemaphore received;
  Prices prices;
  HubHandler handler;
  handler.routeFn = [](Hub *hub, RxMsg *msg, ZuSpan<uint8_t>) {
    constexpr char prefix[] = "prices.IBM ";
    if (msg->buf->cspan().prefix(prefix) != sizeof(prefix) - 1) return;
    msg->feed = hub->findFeed("prices");
    msg->topic = msg->feed->findTopic("IBM");
  };
  handler.dataFn = {&received, [](ZmSemaphore *done, Sub *sub, RxMsg *msg, ZuSpan<uint8_t>) {
    sub->close();
    std::cout.write(msg->buf->ptr<char>(), msg->buf->length) << '\n';
    done->post();
  }};
  if (!prices.init(ZuMv(handler))) return 1;
  prices.hub.subscribe(prices.feed, prices.ibm);
  if (!prices.start()) return 1;
  received.wait();
  return prices.stop() ? 0 : 1;
}

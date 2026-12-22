#include "prices.hh"

using namespace Zmq;

int main()
{
  bool accepted = false;
  Prices prices;
  if (!prices.init()) return 1;
  prices.hub.publish(prices.feed);
  if (!prices.start()) return 1;

  auto stream = prices.hub.send(prices.feed, prices.ibm,
    {&accepted, [](bool *accepted, Pub *, Topic *, Outcome::T result) {
      *accepted = result == Outcome::Accepted;
    }});
  stream << "prices.IBM 123.45";
  bool sent = stream.flush();
  return prices.stop() && sent && accepted ? 0 : 1;
}

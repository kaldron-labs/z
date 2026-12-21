for any particular back-end there are possibilities of assigning particular resources (e.g.
multicast addresses, ports) to particular feeds or topics, but this is back-end specific.

what is consistent is the need to provide a way of extracting the feed and the topic from the
rx data on ingress, then using it to route messages.

skeleton code:

```cpp
ZuDerive(FeedID, (ZtString<...>));
ZuDerive(TopicID, (ZtString<...>));

struct Topic_ : public ZmPolymorph {
  TopicID id;
  void *owner = nullptr; // for app use
};
ZmHashDerive(Topics, (...));
using Topic = Topics::Node;

struct Feed_ : public ZmPolymorph {
  FeedID id;
  Topics topics;
  void *owner = nullptr; // for app use

  Topic *addTopic(TopicID id, void *owner = nullptr);
  Topic *findTopic(ZuCSpan id);
};
ZmHashDerive(Feeds, (...));
using Feed = Feeds::Node;

struct RxMsg_ : public ZmObject {
  ZmRef<ZiIOBuf> buf;
  Feed *feed = nullptr; // assigned by app during framing
  Topic *topic = nullptr; // ''
};

ZmPQueueDerive(RxQueue, RxMsg_,
  ZmPQueueHeapID<"Zmq.Rx",
    ZmPQueueOverlap<false,
      ZmPQueueOverwrite<false>>>);

using RxMsg = RxQueue::Node;

// FIXME - need a tx queue

// back-end
struct Protocol {
  virtual Feed *addFeed(FeedID id, void *owner) = 0;
  virtual Topic *addTopic(Feed *feed, TopicID id, void *owner) = 0;
};

using RxFn = ZmFn<RxMsg *(Hub *)>; // allocate a RxMsg-derived queue node
using FrameFn = ZmFn<uint64_t(ZuSpan<uint8_t>)>; // ZiRxStream framing function

// the ZiRxStream data function used by Zmq calls these:
using RouteFn = ZmFn<void(Hub *, RxMsg *, ZuSpan<uint8_t>)>; // routing function - sets feed and topic
using DataFn = ZmFn<void(Sub *, RxMsg *, ZuSpan<uint8_t>)>; // delivery function, feed and topic are set

struct Hub {
  Protocol *protocol = nullptr; // back-end
  Feed feeds;
  RxFn rxFn; // allocates a RxMsg-derived queue node for a new message
  FrameFn frameFn; // frames incoming data
  RouteFn routeFn; // routes incoming data (sets feed and topic)
  DataFn dataFn; // delivers incoming data to app
  void *owner = nullptr; // for app use

  Feed *addFeed(FeedID id, void *owner = nullptr);
  Feed *findFeed(ZuCSpan id);

  ZiVTxStream send(feed, topic);
};
```

`zmq_pgm`'s `ZiVxStream`'s `send` will batch up buffers in a small TxQ batch,
(intrusive linked list of `ZiIOBuf` buffers per `ZiTx`, as usual)
then `Flush` will iterate over them populating their `OPT_FRAGMENT` options
(space provided in `headRoom`) before actually sending
- note that `ZmList` permits `push`ing a another list if needed

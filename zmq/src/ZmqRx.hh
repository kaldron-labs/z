//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Feed and topic registries, message retention and dispatch

#ifndef ZmqRx_HH
#define ZmqRx_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZmHash.hh>
#include <zof/ZmPQueue.hh>
#include <zof/ZtString.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZmqProtocol.hh>

namespace Zmq {

ZuDerive(FeedID, (ZtString<ZtStringHeapID<"Zmq.Feed">>));
ZuDerive(TopicID, (ZtString<ZtStringHeapID<"Zmq.Topic">>));

struct Topic_ : public ZmPolymorph {
  TopicID	id;
  void		*owner = nullptr;
  static ZuCSpan key(const Topic_ &t) { return t.id; }
};
ZmHashDerive(Topics, Topic_,
  (ZmHashNode<Topic_, ZmHashKey<Topic_::key, ZmHashHeapID<"Zmq.Topic">>>));
using Topic = Topics::Node;

struct Pub_;
struct ZmqAPI Feed_ : public ZmPolymorph {
  Topics	topics;
  FeedID	id;
  void		*owner = nullptr;
  Hub		*hub = nullptr;
  Pub_		*pub = nullptr;

  static ZuCSpan key(const Feed_ &f) { return f.id; }
  Topic *addTopic(TopicID, void *owner = nullptr);
  Topic *findTopic(ZuCSpan id) const { return topics.findPtr(id); }
};
ZmHashDerive(Feeds, Feed_,
  (ZmHashNode<Feed_, ZmHashKey<Feed_::key, ZmHashHeapID<"Zmq.Feed">>>));
using Feed = Feeds::Node;

struct Sub_ : public ZmObject {
  using Filter = ZmFn<bool(Topic *), ZmFnHeapID<"Zmq.Filter">>;
  Filter		filter;
  Feed			*feed = nullptr;
  Topic			*topic = nullptr;
  void			*owner = nullptr;
  uint64_t		source = 0;
  ZmAtomic<unsigned>	closed = 0;

  void close() { closed = 1; }
};
ZmListDerive(Subs, Sub_, ZmListNode<Sub_, ZmListHeapID<"Zmq.Sub">>);
using Sub = Subs::Node;

struct RxMsg_ : public ZmPolymorph {
  ZmRef<ZiIOBuf>	buf;
  Feed			*feed = nullptr;
  Topic			*topic = nullptr;
  uint64_t		source = 0;
  uint64_t		seq = 0;

  uint64_t key() const { return seq; }
  uint64_t length() const { return 1; }
};
ZmPQueueDerive(RxQueue, RxMsg_,
  ZmPQueueNode<RxMsg_, ZmPQueueHeapID<"Zmq.Rx",
    ZmPQueueOverlap<false, ZmPQueueOverwrite<false>>>>);
using RxMsg = RxQueue::Node;

using RxFn = ZmFn<RxMsg *(Hub *), ZmFnHeapID<"Zmq.RxFn">>;
using FrameFn = ZmFn<int64_t(ZuSpan<uint8_t>), ZmFnHeapID<"Zmq.Frame">>;
using RouteFn = ZmFn<void(Hub *, RxMsg *, ZuSpan<uint8_t>),
  ZmFnHeapID<"Zmq.Route">>;
using DataFn = ZmFn<void(Sub *, RxMsg *, ZuSpan<uint8_t>),
  ZmFnHeapID<"Zmq.Data">>;

struct Session_ : public ZmObject {
  ZiRxStream<ZiRxQueue>	stream;
  uint64_t		source = 0;
  static uint64_t key(const Session_ &s) { return s.source; }
};
ZmHashDerive(Sessions, Session_,
  (ZmHashNode<Session_, ZmHashKey<Session_::key, ZmHashHeapID<"Zmq.RxSession">>>));

} // Zmq

#endif

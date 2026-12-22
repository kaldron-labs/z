//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Messaging Hub

#ifndef Zmq_HH
#define Zmq_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZuDerive.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZtString.hh>
#include <zof/ZfCf.hh>
#include <zof/ZmqTx.hh>

namespace Zmq {

ZuDerive(CfString, (ZtString<ZtStringHeapID<"Zmq.CfString">>));

struct HubCf {
  CfString		module;
  const ZfCf::AnyNode	*protocolCf = nullptr;
  ZuCSpan		rx = "mqRx";
  ZuCSpan		tx = "mqTx";
  unsigned		capacity = 1024;
  unsigned		maxSessions = 1024;
  unsigned		maxFrame = 1U << 20;
  ZuTime		drainInterval = ZuTime{10};
};

struct HubHandler {
  using Active = ZmFn<void(Sub *), ZmFnHeapID<"Zmq.Active">>;
  using Gap = ZmFn<void(Sub *, uint64_t), ZmFnHeapID<"Zmq.Gap">>;

  RxFn		rxFn;
  FrameFn	frameFn;
  RouteFn	routeFn;
  DataFn	dataFn;
  Active	active;
  Gap		gap;
  void		*owner = nullptr;
};

class ZmqAPI Hub {
friend Feed_;
friend Pub_;
public:
  bool init(HubCf, ZiMultiplex *, HubHandler, ZmRef<Protocol> = {});
  bool start();
  void close(Done);

  Feed *addFeed(FeedID, void *owner = nullptr);
  Feed *findFeed(ZuCSpan id) const { return m_feeds.findPtr(id); }

  Sub *subscribe(Feed *, Topic * = nullptr, Sub_::Filter = {}, void * = nullptr);
  void receive(uint64_t source, ZmRef<ZiIOBuf>);
  void interrupt(uint64_t source);

  Pub *publish(Feed *, void *owner = nullptr);
  ZiVTxStream send(Feed *, Topic *, SendFn = {});
  void resume();

  Zi::IOBufAllocator *allocator() const { return m_allocator; }
  ZmRef<ZiIOBuf> alloc() const { return m_allocator->allocBuf(); }

  void *owner() const { return m_handler.owner; }
  unsigned rx() const { return m_rx; }
  unsigned tx() const { return m_tx; }

private:
  void dispatch(uint64_t, ZmRef<ZiIOBuf>);
  void hold(uint64_t, ZiRxStream<ZiRxQueue> &&);

  static constexpr unsigned Closed = 1U << 31;
  bool reserve(unsigned limit, unsigned flags = 0);
  void release();

  bool submit(ZmRef<Batch>);
  void settle(Batch *, Outcome::T);

  void close(Pub *);
  void drain(Pub *, ZuTime);
  void expire(Pub *);

  // Fixed after setup
  Pubs				m_pubs;
  Feeds				m_feeds;
  Subs				m_subs;
  ZmRef<Protocol>		m_protocol;
  ZiMultiplex			*m_mx = nullptr;
  Zi::IOBufAllocator		*m_allocator = nullptr;
  HubHandler			m_handler;
  ZuTime			m_drain;
  unsigned			m_rx = 0;
  unsigned			m_tx = 0;
  unsigned			m_capacity = 0;
  unsigned			m_maxSessions = 0;
  unsigned			m_maxFrame = 0;
  unsigned			m_limit = 0;
  unsigned			m_mps = 0;
  bool				m_started = false;

  // Incomplete frames on Rx, admitted publications and deadlines on Tx
  alignas(Zm::CacheLineSize)
  Sessions			m_sessions;

  alignas(Zm::CacheLineSize)
  Batches			m_queue;
  Done				m_done;
  bool				m_failed = false;

  alignas(Zm::CacheLineSize)
  ZmAtomic<unsigned>		m_pending = 0;
};

} // Zmq

#endif

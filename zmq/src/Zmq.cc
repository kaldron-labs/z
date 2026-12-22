//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmBlock.hh>
#include <zof/ZmList.hh>
#include <zof/ZmLock.hh>
#include <zof/ZmSingleton.hh>

#include <zof/ZiModule.hh>

#include <zof/Zmq.hh>

namespace Zmq {

struct WorkerPair {
  Protocol	*owner;
  ZiMultiplex	*mx;
  unsigned	rx, tx;
};

ZmListDerive(WorkerPairs, WorkerPair, ZmListHeapID<"Zmq.WorkerPairs">);

struct Workers {
  ZmLock	lock;
  WorkerPairs	pairs;
};

bool Protocol::reserveWorkers(Hub *hub, ZiMultiplex *mx)
{
  auto workers = ZmSingleton<Workers>::instance();
  ZmGuard guard{workers->lock};
  auto rx = hub->rx(), tx = hub->tx();
  {
    auto i = workers->pairs.citer();
    while (auto node = i()) {
      const auto &p = node->data();
      if (p.mx == mx && (rx == p.rx || rx == p.tx || tx == p.rx || tx == p.tx))
	return false;
    }
  }
  workers->pairs.push(WorkerPair{this, mx, rx, tx});
  return true;
}

void Protocol::releaseWorkers()
{
  auto workers = ZmSingleton<Workers>::instance();
  ZmGuard guard{workers->lock};
  auto i = workers->pairs.iter();
  while (auto node = i()) {
    if (node->data().owner == this) {
      i.del();
      break;
    }
  }
}

bool Hub::init(
  HubCf cf, ZiMultiplex *mx, HubHandler handler, ZmRef<Protocol> protocol)
{
  if (!mx || m_protocol || m_started) return false;
  if (!protocol) {
    ZiModule module;
    if (!cf.module || module.load(cf.module, 0) < 0) return false;
    auto factory = reinterpret_cast<FactoryFn>(module.resolve(ZmqProtocolFnSym));
    if (!factory) {
      module.unload();
      return false;
    }
    if (!(protocol = factory())) return false;
  }
  auto valid = [mx](unsigned sid) {
    return sid && sid <= mx->params().nThreads() &&
      sid != mx->rxThread() && sid != mx->txThread() &&
      mx->params().thread(sid).isolated();
  };
  m_rx = mx->sid(cf.rx);
  m_tx = mx->sid(cf.tx);
  if (!valid(m_rx) || !valid(m_tx) || m_rx == m_tx) return false;
  if (!(m_allocator = mx->allocator<>())) return false;
  m_mx = mx;
  if (!protocol->init(this, cf.protocolCf, mx)) return false;
  m_capacity = cf.capacity < Closed ? cf.capacity : Closed - 1;
  m_maxFrame = cf.maxFrame;
  m_maxSessions = cf.maxSessions;
  m_drain = cf.drainInterval;
  m_handler = ZuMv(handler);
  m_protocol = ZuMv(protocol);
  return true;
}

bool Hub::start()
{
  if (!m_protocol || m_started || m_mx->state() != ZmEngineState::Running)
    return false;
  m_started = true;
  if (!m_protocol->start()) {
    ZmBlock<>{}([this](auto done) { close(ZuMv(done)); });
    return false;
  }
  m_limit = m_protocol->limit();
  m_mps = m_protocol->mps();
  ZmBlock<>{}([this](auto done) {
    m_mx->run([this, done]() mutable {
      auto i = m_subs.citer();
      while (auto sub = i())
	if (!sub->closed) m_handler.active(sub);
      m_protocol->activate();
      done();
    }, m_rx);
  });
  return true;
}


Feed *Hub::addFeed(FeedID id, void *owner)
{
  if (auto feed = findFeed(id)) return feed;
  auto feed = new Feed;
  feed->hub = this;
  feed->owner = owner;
  feed->id = ZuMv(id);
  m_feeds.addNode(feed);
  m_protocol->addFeed(feed->id);
  return feed;
}

Topic *Feed_::addTopic(TopicID id, void *owner)
{
  if (auto topic = findTopic(id)) return topic;
  auto topic = new Topic;
  topic->id = ZuMv(id);
  topic->owner = owner;
  topics.addNode(topic);
  hub->m_protocol->addTopic(this->id, topic->id);
  return topic;
}

Sub *Hub::subscribe(Feed *feed, Topic *topic, Sub_::Filter filter, void *owner)
{
  auto sub = new Sub;
  sub->feed = feed;
  sub->topic = topic;
  sub->filter = ZuMv(filter);
  sub->owner = owner;
  m_subs.pushNode(sub);
  return sub;
}

void Hub::receive(uint64_t source, ZmRef<ZiIOBuf> buf)
{
  ZmAssert(m_mx->invoked(m_rx));
  if (!m_handler.routeFn || !m_handler.dataFn) return;
  ZiRxStream<ZiRxQueue> stream;
  auto session = m_sessions.findPtr(source);
  if (session) stream = ZuMv(session->stream);
  stream.push(ZuMv(buf));
  while (stream.length()) {
    ZmRef<ZiIOBuf> payload;
    auto n = stream.extract([this](ZuSpan<uint8_t> span) -> int64_t {
      return m_handler.frameFn ? m_handler.frameFn(span) : span.length();
    }, [this] { return alloc(); }, payload);
    if (n < 0 || n > m_maxFrame) { interrupt(source); return; }
    if (!n) {
      if (stream.length() > m_maxFrame) interrupt(source);
      else if (session) session->stream = ZuMv(stream);
      else hold(source, ZuMv(stream));
      return;
    }
    dispatch(source, ZuMv(payload));
  }
  if (session) m_sessions.delNode(session);
}

void Hub::hold(uint64_t source, ZiRxStream<ZiRxQueue> &&stream)
{
  if (m_sessions.count_() >= m_maxSessions) { interrupt(source); return; }
  auto session = new Sessions::Node;
  session->source = source;
  session->stream = ZuMv(stream);
  m_sessions.addNode(session);
}

void Hub::dispatch(uint64_t source, ZmRef<ZiIOBuf> payload)
{
  ZmRef<RxMsg> msg = m_handler.rxFn ? m_handler.rxFn(this) : new RxMsg;
  msg->source = source;
  msg->buf = ZuMv(payload);
  auto span = msg->buf->span();
  m_handler.routeFn(this, msg, span);
  if (!msg->feed || !msg->topic) return;
  auto i = m_subs.citer();
  while (auto sub = i())
    if (sub->feed == msg->feed && !sub->closed &&
	(!sub->source || sub->source == source) &&
	(!sub->topic || sub->topic == msg->topic) &&
	(!sub->filter || sub->filter(msg->topic)))
      m_handler.dataFn(sub, msg, span);
}

void Hub::interrupt(uint64_t source)
{
  ZmAssert(m_mx->invoked(m_rx));
  m_sessions.del(source);
  auto i = m_subs.citer();
  while (auto sub = i())
    if (!sub->closed && (!sub->source || sub->source == source))
      m_handler.gap(sub, source);
}

Pub *Hub::publish(Feed *feed, void *owner)
{
  if (feed->pub) return static_cast<Pub *>(feed->pub);
  auto pub = new Pub;
  pub->feed = feed;
  pub->owner = owner;
  m_pubs.pushNode(pub);
  feed->pub = pub;
  return pub;
}

ZiVTxStream Hub::send(Feed *feed, Topic *topic, SendFn done)
{
  auto pub = static_cast<Pub *>(feed->pub);
  unsigned maxSize = m_mps ? m_mps : ZiIOBuf_DefltSize;
  return {maxSize, 0, 0,
    {this, [](Hub *hub, unsigned) { return hub->alloc(); }},
    [this, pub, topic, done = ZuMv(done), batch = ZmRef<Batch>{}](
	ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) mutable {
      bool flush = flags & Zi::SendFlags::Flush();
      if (m_mps && !flush) return false;
      if (buf && buf->length) {
	if (!pub || pub->closed || buf->allocator() != m_allocator) return false;
	if (m_mps && buf->length > m_mps) return false;
	if (buf->length > m_limit - (batch ? batch->bytes : 0U)) return false;
	if (!batch) batch = new Batch;
	batch->bytes += buf->length;
	batch->bufs.pushNode(ZuMv(buf));
      }
      if (!flush || !batch) return true;
      batch->pub = pub;
      batch->topic = topic;
      batch->done = done;
      return submit(ZuMv(batch));
    }, true};
}

// The high bit seals the gate. The count includes posts not yet seen by Tx.
bool Hub::reserve(unsigned limit, unsigned flags)
{
  unsigned count = m_pending;
  while (count < limit) {
    unsigned old = m_pending.cmpXch((count + 1) | flags, count);
    if (old == count) return true;
    count = old;
  }
  return false;
}

bool Hub::submit(ZmRef<Batch> batch)
{
  if (batch->pub->closed || !reserve(m_capacity)) return false;
  m_mx->run([this, batch = ZuMv(batch)]() mutable {
    if (m_failed || batch->pub->expired) {
      settle(batch, Outcome::NotSent);
      return;
    }
    bool idle = !m_queue.headPtr();
    m_queue.pushNode(ZuMv(batch));
    if (idle) resume();
  }, m_tx);
  return true;
}

void Hub::resume()
{
  ZmAssert(m_mx->invoked(m_tx));
  while (auto batch = m_queue.headPtr()) {
    Outcome::T result = Outcome::NotSent;
    if (!m_failed) {
      batch->attempted = true;
      result = m_protocol->send(*batch);
      if (result == Outcome::Pending) return;
      if (result == Outcome::Unknown) {
	m_failed = true;
	m_protocol->cancel();
      }
    }
    settle(m_queue.shift(), result);
  }
}

void Hub::settle(Batch *batch, Outcome::T result)
{
  batch->done(batch->pub, batch->topic, result);
  while (batch->bufs.shift()) { }
  release();
}

void Pub_::close()
{
  feed->hub->close(static_cast<Pub *>(this));
}

void Hub::close(Pub *pub)
{
  if (!reserve(Closed)) return;
  if (pub->closed.xch(1)) {
    m_mx->run([this] { release(); }, m_tx);
    return;
  }
  m_mx->run([this, pub, deadline = Zm::now(m_drain)] {
    drain(pub, deadline);
    release();
  }, m_tx);
}

void Hub::drain(Pub *pub, ZuTime deadline)
{
  m_mx->add(&pub->timer, deadline, ZmScheduler::Update,
    [this, pub](auto &&arm) {
      return arm([this, pub] { expire(pub); });
    }, m_tx);
}

void Hub::expire(Pub *pub)
{
  ZmAssert(m_mx->invoked(m_tx));
  pub->expired = true;
  auto head = m_queue.headPtr();
  if (head && head->pub == pub && head->attempted) {
    m_failed = true;
    m_protocol->cancel();
    settle(m_queue.shift(), Outcome::Unknown);
    resume();
    return;
  }
  auto i = m_queue.iter();
  while (auto batch = i())
    if (batch->pub == pub) settle(i.del(), Outcome::NotSent);
}

void Hub::close(Done done)
{
  if (!reserve(Closed, Closed)) return;
  if (!m_started) {
    m_protocol = nullptr;
    done();
    return;
  }
  m_mx->run([this, deadline = Zm::now(m_drain), done = ZuMv(done)]() mutable {
    m_done = ZuMv(done);
    auto i = m_pubs.citer();
    while (auto pub = i())
      if (!pub->closed.xch(1)) drain(pub, deadline);
    release();
  }, m_tx);
}

void Hub::release()
{
  if (--m_pending != Closed) return;
  auto i = m_pubs.citer();
  while (auto pub = i()) m_mx->del(&pub->timer);
  m_protocol->stop({this, [](Hub *hub) {
    hub->m_mx->run([hub] {
      hub->m_sessions.clean();
      hub->m_mx->run([hub] {
	hub->m_protocol = nullptr;
	auto done = ZuMv(hub->m_done);
	done();
      }, hub->m_tx);
    }, hub->m_rx);
  }});
}

} // Zmq

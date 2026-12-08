//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// JSON-RPC WebSocket message assembly and profile-independent binding

#ifndef ZjrpcWS_HH
#define ZjrpcWS_HH

#ifndef ZjrpcLib_HH
#include <zof/ZjrpcLib.hh>
#endif

#include <zof/ZmSingleton.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmRef.hh>

#include <zof/ZiAssert.hh>

#include <zof/Zws.hh>

#include <zof/ZjrpcIO.hh>

namespace Zjrpc {

template <typename Link>
struct WSOpen : public ZmHeap<WSOpen<Link>>, public ZmObject {
friend inline ZuStringT<"Zjrpc.WS.Open"> ZmHeapID(WSOpen *);

  ZmRef<Link> link;
  Zhttp::ConnectedInfo info;
  WSOpen(Link *link_, Zhttp::ConnectedInfo info_) :
    link{link_}, info{ZuMv(info_)} { }
};

class WSConfig {
public:
  const Limits &limits() const { return m_limits; }
  WSConfig &&limits(Limits value) { m_limits = value; return ZuMv(*this); }
  Zws::Config &ws() { return m_ws; }
  const Zws::Config &ws() const { return m_ws; }
  template <typename L>
  WSConfig &&ws(L &&l) { ZuFwd<L>(l)(m_ws); return ZuMv(*this); }

  Zws::Config binding() const {
    auto config = m_ws;
    if (config.maxMessage > m_limits.maxJSONBytes) config.maxMessage = m_limits.maxJSONBytes;
    if (config.maxQueuedInput > m_limits.maxQueueBytes)
      config.maxQueuedInput = m_limits.maxQueueBytes;
    return config;
  }
private:
  Limits m_limits;
  Zws::Config m_ws;
};

// All state here is Rx-owned. Credits cover complete messages posted to Tx,
// where Zws's own Rx queue no longer accounts for their retained input buffers.
class WSRx {
public:
  int begin(Zws::Opcode::T opcode, const Limits &limits) {
    if (m_closed || opcode != Zws::Opcode::Text) return -1;
    return m_input.begin(0, limits.maxJSONBytes) ? 1 : -1;
  }
  template <typename Rx>
  int process(Rx &rx) {
    bool ok = true;
    while (rx && ok) ok = m_input.body(rx);
    return ok && m_input.buffer() ? 1 : -1;
  }
  template <typename Link>
  void open(Link &link) {
    using Hub = ZuDecay<decltype(*link.app())>;
    m_input.bind<&Hub::frameAllocator, &Hub::frameAllocator>(link.app());
    m_closed = false;
  }
  void close() { m_closed = true; m_input.reset(); }
  bool up() const { return !m_closed; }

  template <typename Endpoint, typename Link>
  int end(Endpoint *endpoint, Link &link) {
    auto body = m_input.take();
    if (m_closed || !body) return -1;
    if (!endpoint->wsAccept()) return 1;
    const auto &limits = endpoint->limits();
    unsigned length = body->length;
    if (m_count >= limits.maxQueue || m_bytes > limits.maxQueueBytes ||
	length > limits.maxQueueBytes - m_bytes) return -1;
    ++m_count;
    m_bytes += length;
    link.app()->txRun([
      endpoint, link = ZmRef{&link}, body = ZuMv(body), length]() mutable {
      endpoint->wsFrame_(*link, ZuMv(body));
      auto hub = link->app();
      hub->rxRun([link = ZuMv(link), length]() mutable {
	link->state().rx.ack(length);
      });
    });
    return 1;
  }
  void ack(unsigned length) { --m_count; m_bytes -= length; }
private:
  Input m_input;
  uint64_t m_bytes = 0;
  unsigned m_count = 0;
  bool m_closed = true;
};

struct WSClientState { WSRx rx; };

// Cross-thread connection publication, independent of endpoint lifecycle.
// StopPosted retains the posting credit until its owner-shard handoff arrives.
namespace WSConnectState {
  enum { Idle, Posted, Assigned, Stopped, StopPosted };
}


// Zws performs all framing, masking, fragmentation, control and close handling.
// The callbacks assemble one mutable JSON message, then hand it to its owner.
template <typename Endpoint>
class WSIO {
public:
  template <typename Link>
  int messageStart(Link &link, Zws::Opcode::T opcode) {
    if (opcode != Zws::Opcode::Text) {
      link.close(Zws::CloseCode::Unsupported);
      return -1;
    }
    int rc = link.state().rx.begin(opcode, endpoint()->limits());
    if (rc < 0) link.close(Zws::CloseCode::TooLarge);
    return rc;
  }
  template <typename Link, typename Rx>
  int process(Link &link, Rx &rx) {
    int rc = link.state().rx.process(rx);
    if (rc < 0) link.close(Zws::CloseCode::TooLarge);
    return rc;
  }
  template <typename Link>
  int messageEnd(Link &link) {
    int rc = link.state().rx.end(endpoint(), link);
    if (rc < 0) link.close(Zws::CloseCode::Policy);
    return rc;
  }

  template <typename Link>
  void pong(Link &link, ZuBSpan payload) { control_<false>(link, 0, payload); }

protected:
  void wsClosed() { }

  // Rx owner: established peers close through Zws's handshake and timer.
  // A connection still opening has no WebSocket channel to close yet.
  template <typename Link>
  void stopWS(Link &link) {
    if (link.state().rx.up()) link.close(Zws::CloseCode::GoingAway);
    else link.disconnect();
  }
  template <bool Closed, typename Link>
  void control_(Link &link, uint16_t code, ZuBSpan payload) {
    auto body = link.app()->frameAllocator()->allocBuf();
    if (!body || !body->append(payload)) { link.close(Zws::CloseCode::Internal); return; }
    link.app()->txRun([this, link = ZmRef{&link}, body = ZuMv(body), code]() mutable {
      (void)code;
      try {
	if constexpr (Closed) {
	  endpoint()->wsClosed();
	  Zws::H1_::closed(*endpoint()->impl(), *link, code, ZuBSpan{*body}, 0);
	} else
	  Zws::H1_::pong(*endpoint()->impl(), *link, ZuBSpan{*body}, 0);
      } catch (...) { link->close(Zws::CloseCode::Internal); }
    });
  }
  template <typename Link, typename M>
  bool sendWS_(Link &link, const M &message) {
    ZiAssert(endpoint()->invoked(), "Zjrpc", (), "WS send outside owner shard", return false);
    bool ok = false;
    link.txStream_([&message, &ok, this](auto &tx) {
      Output out{tx, endpoint()->limits().maxJSONBytes};
      message.write(out);
      if (!out) { tx.fail(); return; }
      ok = out.flush() && tx.valid();
    }, Zws::Opcode::Text);
    return ok;
  }
private:
  auto endpoint() { return static_cast<Endpoint *>(this); }
};

} // Zjrpc

#endif /* ZjrpcWS_HH */

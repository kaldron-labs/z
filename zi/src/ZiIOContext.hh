//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// IO context
// - intentionally sacrifices encapsulation for performance

#ifndef ZiIOContext_HH
#define ZiIOContext_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <stdint.h>

#include <zof/ZuUnion.hh>

#include <zof/ZmFn.hh>
#include <zof/ZmAssert.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZiIP.hh>
#include <zof/ZiIOBuf.hh>

class ZiConnection;

using ZiTOS = ZuUnion<void, uint8_t>;	// IP TOS raw byte

ZtFlagsNS(ZiAPI, ZiIOState, uint8_t, Disconnect, Close, Partial);

// One hardware dequeue, on the multiplexer Rx owner. Retain the physical
// receiver and move each consecutive run of its original nodes into one handoff.
class ZiRxBurst {
  ZiRxBurst(const ZiRxBurst &) = delete;
  ZiRxBurst &operator =(const ZiRxBurst &) = delete;

public:
  ZiRxBurst() = default;
  ~ZiRxBurst() { flush(); }

  void boundary(const ZmPolymorph *next) {
    if (m_receiver && m_receiver.ptr() != next) flush();
  }
  void append(ZmPolymorph *receiver, ZmRef<ZiIOBuf> buf,
      void (*deliver)(ZmPolymorph *, Zi::IOQueue)) {
    boundary(receiver);
    if (!m_receiver) {
      m_receiver = receiver;
      m_deliver = deliver;
    }
    m_packets.pushNode(ZuMv(buf));
  }
  void flush() {
    if (!m_receiver) return;
    auto receiver = ZuMv(m_receiver);
    m_deliver(receiver.ptr(), ZuMv(m_packets));
  }

private:
  ZmRef<ZmPolymorph>	m_receiver;
  void			(*m_deliver)(ZmPolymorph *, Zi::IOQueue) = nullptr;
  Zi::IOQueue		m_packets;
};

struct ZiRxContext {
  ZiSockAddr		src;		// TCP peer or datagram source
  ZiSockAddr		dst;		// TCP local endpoint or datagram destination
  ZmAnyFn		fn;		// callback - set by app
  ZiConnection		*cxn = nullptr;	// connection - set by ZiMultiplex
  ZmRef<Zi::IOBuf>	buf;		// original backing, moved through the I/O path
  ZiRxBurst		*burst = nullptr; // UDP burst - valid only during callback
  unsigned		ifIndex = 0;	// ingress interface
  unsigned		flags = 0;	// platform-native receive message flags
  ZiTOS			tos;		// TOS raw byte
  ZiIOState::T		state = 0;	// ZiIOState

  void clearDatagram() {
    src.null();
    dst.null();
    clearAncillary();
  }

  enum { IP6HdrLen = 40 };
  // Payload is already in the receive buffer, after the reserved header area.
  ZiAPI bool synthIP6(uint8_t protocol, uint8_t hops, unsigned length);

private:
friend ZiConnection;
  void clearAncillary() {
    ifIndex = 0;
    flags = 0;
    tos = {};
  }
  ZiAPI void resetMetadata();

  // initialize (called from within recv)
  template <typename L>
  void init_(L &&l) {
    fn = ZuFwd<L>(l);
    buf = nullptr;
    resetMetadata();
    state = 0;
    (*this)();
  }

public:
  // Available input is buf->length, not the latest receive count. A callback
  // may move the original backing out while leaving its callback armed.
  template <typename L>
  void init(L &&l, ZmRef<Zi::IOBuf> buf_) {
    ZmAssert(buf_);
    fn = ZuFwd<L>(l);
    buf = ZuMv(buf_);
    resetMetadata();
    state = 0;
  }

  bool initialized() const { return bool(buf); }
  void complete() { fn = {}; buf = nullptr; }
  bool completed() const { return !fn; }
  void disconnect() { complete(); state |= ZiIOState::Disconnect(); }
  bool disconnected() const { return state & ZiIOState::Disconnect(); }

  // True ends immediate callback processing; complete() separately disarms it.
  bool operator()();
};
using ZiRxFn = ZmFn<bool(ZiRxContext &), ZmFnHeapID<"ZiRxFn">>;
inline bool ZiRxContext::operator ()() { return fn.as<ZiRxFn>()(*this); }

struct ZiTxContext {
  ZiSockAddr		src;		// local endpoint, possibly wildcard
  ZiSockAddr		dst;		// TCP peer or datagram destination override
  ZmAnyFn		fn;		// callback - set by app
  ZiConnection		*cxn = nullptr;	// connection - set by ZiMultiplex
  ZmRef<Zi::IOBuf>	buf;		// backing for the current send
  unsigned		offset = 0;	// partial-send cursor
  int			length = 0;	// latest send result (-1 on error)
  ZiTOS			tos;		// TOS raw byte
  ZiIOState::T		state = 0;	// ZiIOState

  ZiAPI void resetMetadata(const ZiSockAddr &dst_ = {}, ZiTOS tos_ = {});

  template <typename L>
  void init(L &&l, ZmRef<Zi::IOBuf> buf_, ZiSockAddr dst_ = {}, ZiTOS tos_ = {}) {
    if (ZuUnlikely(state)) return; // the final send cannot be replaced
    ZmAssert(buf_);
    fn = ZuFwd<L>(l);
    buf = ZuMv(buf_);
    offset = 0;
    length = 0;
    resetMetadata(dst_, tos_);
  }

  bool initialized() const { return bool(buf); }
  ZiAPI void complete();
  bool completed() const { return !fn; }
  // Mark this buffer final. Short writes keep its callback, backing and cursor.
  // With no buffer the Tx owner dispatches graceful disconnect immediately.
  void disconnect() { if (!closed()) state |= ZiIOState::Disconnect(); }
  // Publish immediate close before disarming or waking a sync waiter.
  void close() { state = ZiIOState::Close(); complete(); }
  bool closed() const { return state & ZiIOState::Close(); }
  bool disconnected() const { return state & ZiIOState::Disconnect(); }

  bool operator()();
};
using ZiTxFn = ZmFn<bool(ZiTxContext &), ZmFnHeapID<"ZiTxFn">>;
inline bool ZiTxContext::operator ()() { return fn.as<ZiTxFn>()(*this); }

#endif /* ZiIOContext_HH */

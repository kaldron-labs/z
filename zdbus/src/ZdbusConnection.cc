//  -*- mode:c++; indent-tabs-mode:t; tab-width=8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <zof/ZmAssert.hh>
#include <zof/ZiMultiplex.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZuDerive.hh>
#include <zof/ZuObject.hh>
#include <zof/ZuRef.hh>
#include <zof/ZiAssert.hh>
#include <zof/ZdbusConnection.hh>

#include "ZdbusStop.hh"

namespace Zdbus_ {

ZtEnumImplNS(CxnState);

Zi::IOBufAllocator *Connection::registerAllocator(ZiMultiplex *mx)
{
  using Alloc = Zi::IOBufBuiltinAllocator<
    Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize, ZiIOBuf_Align,
    ZuStringT<"Zdbus.Frame">, Wire::MaxMessageSize>;
  if (auto allocator = mx->findAllocator<Alloc>()) return allocator;
  return mx->allocator<
    Zi::IOBufType::App, ZiIOBuf, ZiIOBuf_DefltSize, ZiIOBuf_Align,
    ZuStringT<"Zdbus.Frame">, Wire::MaxMessageSize>();
}

struct StopDispatch : ZmHeap<StopDispatch>, ZuObject {
friend inline ZuStringT<"Zdbus.CxnStopDispatch"> ZmHeapID(StopDispatch *);

  ZmScheduler	*sched;
  CxnStopQueue	waits;
  unsigned	sid;
  unsigned	budget;

  StopDispatch(ZmScheduler *sched_, unsigned sid_, unsigned budget_,
      CxnStopQueue waits_)
  : sched{sched_}, waits{ZuMv(waits_)}, sid{sid_}, budget{budget_} { }

  void run_();
};

static void drainStops(CxnStopQueue &waits, unsigned budget)
{
  while (budget-- && waits.count_()) {
    auto wait = waits.shift();
    auto fn = ZuMv(wait->fn);
    wait = {};
    if (fn) fn();
  }
}

void StopDispatch::run_()
{
  drainStops(waits, budget);
  if (waits.count_()) {
    ZuRef<StopDispatch> self{static_cast<StopDispatch *>(this)};
    sched->run([self = ZuMv(self)] { self->run_(); }, sid);
  }
}

void dispatchStops(ZmScheduler *sched, unsigned sid, unsigned budget,
  CxnStopQueue waits)
{
  if (!waits.count_()) return;
  if (!budget) budget = 1;
  drainStops(waits, budget);
  if (!waits.count_()) return;
  ZuRef<StopDispatch> dispatch = new StopDispatch{sched, sid, budget,
    ZuMv(waits)};
  sched->run([dispatch = ZuMv(dispatch)] { dispatch->run_(); }, sid);
}

Connection::~Connection()
{
  ZmAssert_(!m_sched && m_socket < 0 && !m_output.count_() &&
    !m_stopWaits.count_());
}

void Connection::init(
  ZiMultiplex *sched, unsigned rxSid, unsigned txSid,
  Address addr, CxnParams params, CxnReadyFn readyFn,
  CxnFrameFn frameFn, CxnFailFn failFn)
{
  ZmAssert_(!m_sched && sched && addr && rxSid && txSid);
  m_frameAllocator = registerAllocator(sched);
  if (!m_frameAllocator)
    throw ZeEXCEPT(Error, "Zdbus", "cannot register connection allocator");
  m_sched = sched;
  m_startRequested.store_(0);
  m_txStopping = m_txStopped = m_txActive = false;
  m_rxSid = rxSid;
  m_txSid = txSid;
  m_addr = ZuMv(addr);
  m_params = params;
  if (!m_params.rxBytes) m_params.rxBytes = 1;
  if (!m_params.txBytes) m_params.txBytes = 1;
  if (!m_params.msgs) m_params.msgs = 1;
  if (m_params.frameLimit > Wire::MaxMessageSize)
    m_params.frameLimit = Wire::MaxMessageSize;
  m_readyFn = ZuMv(readyFn);
  m_frameFn = ZuMv(frameFn);
  m_failFn = ZuMv(failFn);
  m_loop.init(sched, rxSid, [this](ZeException) {
    rxFail_0({0, 0, CxnError::System});
  });
}

void Connection::final()
{
  ZmAssert_(m_state == CxnState::Stopped &&
    !m_loopStarted && m_socket < 0 && !m_output.count_() &&
    !m_txMsgs && !m_txBytes && m_txStopped &&
    !m_stopWaits.count_());
  m_loop.final();
  m_sched = nullptr;
  m_frameAllocator = nullptr;
  m_readyFn = {};
  m_frameFn = {};
  m_failFn = {};
}

void Connection::start()
{
  ZmAssert_(m_sched);
  if (m_startRequested.cmpXch(1, 0)) return;
  m_sched->run([this] { txStart_(); }, m_txSid);
}

void Connection::txStart_()
{
  ZiAssert(m_sched->invoked(m_txSid), "Zdbus", (),
    "start off Tx", return);
  if (m_txStopping || m_txStopped) return;
  m_loop.start([this](ZiEvent::StartResult result) {
    if (result.is<ZiEvent::Exception>()) {
      rxFail_0({0, 0, CxnError::System});
      return;
    }
    m_loopStarted = true;
    connect_();
  });
}

void Connection::ready()
{
  m_loop.invoke([this] { rxReady_(); });
}

void Connection::rxReady_()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "ready off Rx", return);
  if (m_state == CxnState::Hello) m_state = CxnState::Ready;
}

void Connection::send(ZmRef<ZiIOBuf> buf, CxnSendFn fn)
{
  if (!buf) {
    m_sched->invoke([fn = ZuMv(fn)]() mutable { if (fn) fn(false); }, m_txSid);
    return;
  }
  buf->owner = this;
  m_sched->invoke([buf = ZuMv(buf), fn = ZuMv(fn)]() mutable {
    auto cxn = static_cast<Connection *>(buf->owner);
    cxn->txSend_(ZuMv(buf), ZuMv(fn));
  }, m_txSid);
}

void Connection::txSend_(ZmRef<ZiIOBuf> buf, CxnSendFn fn)
{
  ZiAssert(m_sched->invoked(m_txSid), "Zdbus", (), "send off Tx", return);
  unsigned n = buf ? buf->length : 0;
  if (m_txStopping || !m_txActive || !n || n > m_params.frameLimit ||
      m_txMsgs >= m_params.queueMsgs ||
      m_txBytes > m_params.queueBytes ||
      n > m_params.queueBytes - m_txBytes) {
    if (fn) fn(false);
    return;
  }
  m_txBytes += n;
  ++m_txMsgs;
  ZmRef<Out> out = new Out{ZuMv(buf), ZuMv(fn), n};
  m_sched->invoke([this, out = ZuMv(out)]() mutable {
    rxSend(ZuMv(out));
  }, m_rxSid);
}

void Connection::txDone_(ZmRef<Out> out, bool ok)
{
  ZiAssert(m_sched->invoked(m_txSid), "Zdbus", (), "done off Tx", return);
  ZmAssert_(m_txMsgs && m_txBytes >= out->charge);
  --m_txMsgs;
  m_txBytes -= out->charge;
  if (out->fn) out->fn(ok);
}

void Connection::rxSend(ZmRef<Out> out)
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "enqueue off Rx", return);
  if (m_state == CxnState::Stopped || m_state == CxnState::Stopping ||
      m_socket < 0) {
    m_sched->invoke([this, out = ZuMv(out)]() mutable {
      txDone_(ZuMv(out), false);
    }, m_txSid);
    return;
  }
  m_output.pushNode(ZuMv(out));
  rxWrite();
}

void Connection::connect_()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "connect off Rx", return);
  if (m_state != CxnState::Stopped) return;
  sockaddr_un addr;
  socklen_t length;
  if (!m_addr.socketAddr(addr, length)) {
    rxFail_0({0, EINVAL, CxnError::System});
    return;
  }
  m_socket = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (m_socket < 0 || !ZiEventLoop::unblock(m_socket)) {
    rxFail_0({0, errno, CxnError::System});
    return;
  }
  int rc = ::connect(m_socket, reinterpret_cast<sockaddr *>(&addr), length);
  if (rc < 0 && errno != EINPROGRESS) {
    rxFail_0({0, errno, CxnError::System});
    return;
  }
  if (!m_loop.addSocket(m_socket,
      [this](Zi::Socket) { rxWrite(); },
      [this](Zi::Socket) { rxRead(); }, false)) {
    rxFail_0({0, errno, CxnError::System});
    return;
  }
  m_state = CxnState::Connecting;
  if (!rc) {
    connected_();
    rxWrite();
  }
}

void Connection::connected_()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "connected off Rx", return);
  m_state = CxnState::Authenticating;
  auto buf = m_frameAllocator->allocBuf();
  m_auth.start(*buf, unsigned(geteuid()));
  m_output.pushNode(new Out{ZuMv(buf), {}, 0});
}

void Connection::rxWrite()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "write off Rx", return);
  if (m_socket < 0 || m_state == CxnState::Stopping) return;
  if (m_state == CxnState::Connecting) {
    int error = 0;
    socklen_t length = sizeof(error);
    if (getsockopt(m_socket, SOL_SOCKET, SO_ERROR, &error, &length) < 0)
      error = errno;
    if (error) {
      rxFail_0({0, error, CxnError::System});
      return;
    }
    connected_();
  }
  unsigned budget = m_params.txBytes;
  while (budget && m_output.count_()) {
    auto out = m_output.headPtr();
    unsigned left = out->buf->length - out->offset;
    unsigned n = left < budget ? left : budget;
    int sent = int(::send(m_socket, out->buf->data() + out->offset,
      n, MSG_NOSIGNAL));
    if (sent < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) break;
      rxFail_0({0, errno, CxnError::System});
      return;
    }
    if (!sent) {
      rxFail_0({0, ECONNRESET, CxnError::System});
      return;
    }
    out->offset += unsigned(sent);
    budget -= unsigned(sent);
    if (out->offset != out->buf->length) continue;
    auto done = m_output.shift();
    if (done->charge)
      m_sched->invoke([this, done = ZuMv(done)]() mutable {
        txDone_(ZuMv(done), true);
      }, m_txSid);
  }
  if (!budget && m_output.count_())
    m_loop.run([this] { rxWrite(); });
}

bool Connection::auth_()
{
  unsigned consumed = m_auth.feed(m_input->cspan());
  m_input->advance(consumed);
  if (m_auth.state() == AuthState::Failed) {
    rxFail_0({0, 0, CxnError::Auth});
    return false;
  }
  if (m_auth.state() != AuthState::Ready) {
    if (!m_input->length) m_input->clear();
    return true;
  }
  m_state = CxnState::Hello;
  auto begin = m_frameAllocator->allocBuf();
  *begin << Auth::begin();
  m_output.pushNode(new Out{ZuMv(begin), {}, 0});
  rxWrite();
  if (m_state != CxnState::Hello) return false;
  m_sched->invoke([this] { m_txActive = true; }, m_txSid);
  if (m_readyFn) m_readyFn();
  return true;
}

ZmRef<ZiIOBuf> splitFrame(ZmRef<ZiIOBuf> &input, const FrameInfo &info)
{
  ZmAssert_(input && info.total && input->length > info.total);
  auto complete = input;
  input->advance(info.total);
  return complete;
}

bool detachInput(ZmRef<ZiIOBuf> &input, unsigned size)
{
  ZmAssert_(input && size >= input->length);
  // A delivered frame still borrows this backing. Construct only the
  // unfinished tail in its final storage before receiving further bytes.
  auto next = input->allocator()->allocBuf();
  if (!next->ensure(size)) return false;
  unsigned n = input->length;
  if (n) memcpy(next->data(), input->data(), n);
  next->length = n;
  input = ZuMv(next);
  return true;
}

bool Connection::frame_()
{
  auto parsed = frame(m_input->cspan(), m_params.frameLimit);
  if (parsed.error == FrameError::NeedMore) return false;
  if (!parsed) {
    rxFail_0({parsed.offset, 0, CxnError::Frame});
    return false;
  }
  ZmRef<ZiIOBuf> complete;
  FrameInfo info = parsed.info;
  if (m_input->length == parsed.info.total)
    complete = ZuMv(m_input);
  else
    complete = splitFrame(m_input, info);
  if (m_frameFn) m_frameFn(ZuMv(complete), info);
  return true;
}

bool Connection::consume_(unsigned &msgs)
{
  if (m_state == CxnState::Authenticating && !auth_()) return false;
  while (m_input && m_input->length && msgs < m_params.msgs &&
      (m_state == CxnState::Hello || m_state == CxnState::Ready)) {
    if (!frame_()) return m_state == CxnState::Hello ||
      m_state == CxnState::Ready;
    ++msgs;
  }
  return true;
}

void Connection::rxRead()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "read off Rx", return);
  if (m_socket < 0 || m_state == CxnState::Connecting ||
      m_state == CxnState::Stopping) return;
  unsigned budget = m_params.rxBytes;
  unsigned msgs = 0;
  while (budget && msgs < m_params.msgs) {
    if (!m_input) m_input = m_frameAllocator->allocBuf();
    if (!consume_(msgs)) return;
    if (msgs == m_params.msgs) break;
    if (!m_input) m_input = m_frameAllocator->allocBuf();
    unsigned n = m_input->length;
    unsigned want, reserve;
    if (m_state == CxnState::Authenticating) {
      if (n >= Auth::MaxLine + 1) {
        rxFail_0({0, 0, CxnError::Auth});
        return;
      }
      // A malformed auth line cannot drive allocation up to rxBytes.
      reserve = Auth::MaxLine + 1;
      want = reserve - n;
    } else if (n < Wire::MinHeaderSize) {
      reserve = Wire::MinHeaderSize;
      want = reserve - n;
    } else {
      auto parsed = frame(m_input->cspan(), m_params.frameLimit);
      if (parsed.error != FrameError::NeedMore) {
        if (!consume_(msgs)) return;
        continue;
      }
      reserve = parsed.info.total;
      want = reserve - n;
    }
    if (want > budget) want = budget;
    bool reserved = m_input->refCount() > 1 ?
      detachInput(m_input, reserve) : bool(m_input->ensure(reserve));
    if (!reserved) {
      rxFail_0({0, 0, CxnError::Resource});
      return;
    }
    int received = int(::recv(m_socket, m_input->end(), want, 0));
    if (received < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return;
      rxFail_0({0, errno, CxnError::System});
      return;
    }
    if (!received) {
      rxFail_0({0, ECONNRESET, CxnError::System});
      return;
    }
    m_input->length += unsigned(received);
    budget -= unsigned(received);
  }
  if (m_socket >= 0)
    m_loop.run([this] { rxRead(); });
}

void Connection::close_()
{
  if (m_socket < 0) return;
  m_loop.delSocket(m_socket);
  ::close(m_socket);
  m_socket = -1;
}

void Connection::rxFail_0(CxnFailure failure)
{
  if (m_state == CxnState::Stopping) return;
  m_state = CxnState::Stopping;
  close_();
  m_input = {};
  if (m_failFn) m_failFn(failure);
  rxFail_1();
}

void Connection::rxFail_1()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (),
    "failure drain off Rx", return);
  if (m_state == CxnState::Stopped) return;
  unsigned budget = m_params.msgs;
  while (budget-- && m_output.count_()) {
    auto out = m_output.shift();
    if (out->charge)
      m_sched->invoke([this, out = ZuMv(out)]() mutable {
        txDone_(ZuMv(out), false);
      }, m_txSid);
  }
  if (m_output.count_())
    m_loop.run([this] { rxFail_1(); });
}

void Connection::stop(CxnStopFn fn)
{
  m_sched->invoke([this, fn = ZuMv(fn)]() mutable {
    if (m_txStopped) { if (fn) fn(); return; }
    if (fn) m_stopWaits.pushNode(new CxnStopQueue::Node{ZuMv(fn)});
    if (m_txStopping) return;
    m_txStopping = true;
    m_sched->invoke([this] { stop_0(); }, m_rxSid);
  }, m_txSid);
}

void Connection::stop_0()
{
  ZiAssert(m_loop.invoked(), "Zdbus", (), "stop off Rx", return);
  m_state = CxnState::Stopping;
  close_();
  m_input = {};
  stop_1();
}

void Connection::stop_1()
{
  unsigned budget = m_params.msgs;
  while (budget-- && m_output.count_()) {
    auto out = m_output.shift();
    if (out->charge)
      m_sched->invoke([this, out = ZuMv(out)]() mutable {
        txDone_(ZuMv(out), false);
      }, m_txSid);
  }
  if (m_output.count_()) {
    m_loop.run([this] { stop_1(); });
    return;
  }
  if (!m_loopStarted) {
    m_state = CxnState::Stopped;
    m_sched->invoke([this] { stop_2(); }, m_txSid);
    return;
  }
  m_loop.stop([this](ZiEvent::StopResult) {
    m_loopStarted = false;
    m_state = CxnState::Stopped;
    m_sched->invoke([this] { stop_2(); }, m_txSid);
  });
}

void Connection::stop_2()
{
  ZiAssert(m_sched->invoked(m_txSid), "Zdbus", (),
    "stop completion off Tx", return);
  CxnStopQueue waits{ZuMv(m_stopWaits)};
  m_txStopped = true;
  dispatchStops(m_sched, m_txSid, m_params.msgs, ZuMv(waits));
}

} // Zdbus_

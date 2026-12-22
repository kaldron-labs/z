//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include <zof/ZuTestUtil.hh>


#include <zof/ZiIOBuf.hh>
#include <zof/ZiTx.hh>

using namespace ZuTestUtil;


struct FakeConnection : ZiConnection {
  ZiTxContext	&io;
  unsigned	sendCalls = 0;

  explicit FakeConnection(int type = ZiCxnType::UDP) :
    ZiConnection{nullptr, {.local = {ZiIP{"127.0.0.1"}, 1234},
      .remote = {ZiIP{"127.0.0.2"}, 4321}, .type = type}}, io{txContext()} { }

  void connected(ZiRxContext &) override { }
  void disconnected(bool) override { }

  void send(ZiTxFn fn)
  {
    ++sendCalls;
    fn(io);
  }

  FakeConnection *mx() { return this; }

  template <typename L>
  void txInvoke(L &&l)
  {
    ZuFwd<L>(l)();
  }
};

struct TxHarness : public FakeConnection, public ZiTx<TxHarness> {
  using ZiConnection = FakeConnection;
  using FakeConnection::FakeConnection;

  unsigned	sentCount = 0;
  unsigned	abortedCount = 0;
  char		sentOrder[16] = {};
  bool		sentOK[16] = {};
  char		abortedOrder[16] = {};
  bool		abortedOK[16] = {};

  FakeConnection *cxn() { return this; }

  void sent(ZmRef<ZiIOBuf> buf, bool ok)
  {
    if (sentCount < 16) {
      sentOrder[sentCount] = char(buf->ptr<const uint8_t>()[0]);
      sentOK[sentCount] = ok;
    }
    ++sentCount;
  }

  void aborted(ZmRef<ZiIOBuf> buf, bool ok)
  {
    if (abortedCount < 16) {
      abortedOrder[abortedCount] = char(buf->ptr<const uint8_t>()[0]);
      abortedOK[abortedCount] = ok;
    }
    ++abortedCount;
  }

  void step(int length)
  {
    io.length = length;
    io();
  }

  void queue(ZmRef<ZiIOBuf> buf, bool finish = false)
  {
    ZiTx<TxHarness>::send(ZuMv(buf), finish);
  }
};

static ZmRef<ZiIOBuf> mkBuf(char c, unsigned n)
{
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, 32, ZiIOBuf_DefltAlign,
      ZiIOBuf_HeapID, 128> storage;
  auto *allocator = &storage;
  ZmRef<ZiIOBuf> buf{allocator->allocBuf().ptr<ZiIOBuf>()};
  for (unsigned i = 0; i < n; ++i)
    buf->append(ZuSpan{&c, 1});
  return buf;
}

static void testFifoPartialSend()
{
  ZuTestScope(testFifoPartialSend);

  TxHarness tx;

  auto a = mkBuf('A', 3);
  auto b = mkBuf('B', 3);
  auto c = mkBuf('C', 3);

  tx.queue(a);
  auto dst = ZiSockAddr{ZiIP{"127.0.0.1"}, 1234};
  tx.io.dst = dst;
  tx.io.tos = uint8_t(3);
  tx.queue(b);
  tx.queue(c);

  ZuCheck(tx.txQueue.count_() == 3);
  ZuCheck(tx.sendCalls == 3);

  tx.step(1);
  ZuCheck(tx.sentCount == 0);
  ZuCheck(tx.io.offset == 1);
  ZuCheck(tx.io.dst == dst);

  tx.step(int(tx.io.buf->length - tx.io.offset));
  ZuCheck(tx.sentCount == 1);
  ZuCheck(tx.sentOrder[0] == 'A');
  ZuCheck(tx.sentOK[0]);
  ZuCheck(tx.io.buf->length == 3);
  ZuCheck(tx.io.src == tx.info().local && !tx.io.dst && tx.io.tos.is<void>());
  tx.io.dst = ZiSockAddr{ZiIP{"127.0.0.2"}, 4321};

  tx.step(int(tx.io.buf->length - tx.io.offset));
  ZuCheck(tx.sentCount == 2);
  ZuCheck(tx.sentOrder[1] == 'B');
  ZuCheck(!tx.io.dst);
  ZuCheck(tx.sentOK[1]);
  ZuCheck(tx.io.buf->length == 3);

  tx.step(int(tx.io.buf->length - tx.io.offset));
  ZuCheck(tx.sentCount == 3);
  ZuCheck(tx.sentOrder[2] == 'C');
  ZuCheck(tx.sentOK[2]);

  ZuCheck(tx.txQueue.count_() == 0);
  ZuCheck(tx.io.completed());
}

static void testSendFailureDrainsQueue()
{
  ZuTestScope(testSendFailureDrainsQueue);

  TxHarness tx;

  auto a = mkBuf('A', 3);
  auto b = mkBuf('B', 3);

  tx.queue(a);
  tx.queue(b);
  ZuCheck(tx.txQueue.count_() == 2);

  tx.step(-1);

  ZuCheck(tx.sentCount == 1);
  ZuCheck(tx.sentOrder[0] == 'A');
  ZuCheck(!tx.sentOK[0]);
  ZuCheck(tx.txQueue.count_() == 0);
  ZuCheck(tx.io.completed());
}

static void testFinish()
{
  ZuTestScope(testFinish);

  for (bool empty : {false, true}) {
    TxHarness tx{ZiCxnType::TCPOut};
    tx.queue(mkBuf('A', 3));
    tx.queue(mkBuf('B', 2), !empty);
    if (empty) tx.queue({}, true);
    tx.queue(mkBuf('C', 1));
    ZuCheck(!tx.io.disconnected() && tx.txQueue.count_() == 2 &&
	tx.sentCount == 1 && tx.sentOrder[0] == 'C' && !tx.sentOK[0]);
    tx.step(1);
    ZuCheck(!tx.io.disconnected() && tx.io.offset == 1);
    tx.step(2);
    ZuCheck(tx.io.disconnected() && !tx.io.offset && tx.io.buf->length == 2);
    ZuCheck(tx.io.src == tx.info().local && tx.io.dst == tx.info().remote);
    tx.step(1);
    ZuCheck(tx.io.disconnected() && !tx.io.completed() && tx.io.offset == 1);
    tx.step(1);
    ZuCheck(tx.io.completed() && tx.io.disconnected() && tx.txQueue.empty_() &&
	tx.sentCount == 3 && tx.sentOrder[2] == 'B' && tx.sentOK[2]);
  }

  TxHarness active;
  active.queue(mkBuf('A', 3));
  active.step(1);
  active.queue({}, true);
  ZuCheck(active.io.disconnected() && active.io.offset == 1 && active.io.buf->length == 3);
  active.step(2);
  ZuCheck(active.io.completed() && active.sentCount == 1 && active.sentOK[0]);

  TxHarness idle;
  idle.queue({}, true);
  ZuCheck(idle.io.disconnected() && idle.io.completed() && idle.txQueue.empty_());
}

static void testAbortQueuedAndHeadCases()
{
  ZuTestScope(testAbortQueuedAndHeadCases);

  {
    TxHarness tx;

    auto a = mkBuf('A', 3);
    auto b = mkBuf('B', 3);
    auto c = mkBuf('C', 3);

    tx.queue(a);
    tx.queue(b);
    tx.queue(c);

    tx.abort(c);
    ZuCheck(tx.abortedCount == 1);
    ZuCheck(tx.abortedOrder[0] == 'C');
    ZuCheck(tx.abortedOK[0]);
    ZuCheck(tx.txQueue.count_() == 2);

    tx.step(int(tx.io.buf->length - tx.io.offset));
    tx.step(int(tx.io.buf->length - tx.io.offset));

    ZuCheck(tx.sentCount == 2);
    ZuCheck(tx.sentOrder[0] == 'A');
    ZuCheck(tx.sentOrder[1] == 'B');
  }

  {
    TxHarness tx;

    auto a = mkBuf('A', 3);
    auto b = mkBuf('B', 3);

    tx.queue(a);
    tx.queue(b);

    tx.abort(a);
    ZuCheck(tx.abortedCount == 1);
    ZuCheck(tx.abortedOrder[0] == 'A');
    ZuCheck(!tx.abortedOK[0]);

    tx.step(int(tx.io.buf->length - tx.io.offset));
    tx.step(int(tx.io.buf->length - tx.io.offset));

    ZuCheck(tx.sentCount == 2);
    ZuCheck(tx.sentOrder[0] == 'A');
    ZuCheck(tx.sentOrder[1] == 'B');
  }
}


int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testFifoPartialSend);
  ZuTestCall(testSendFailureDrainsQueue);
  ZuTestCall(testFinish);
  ZuTestCall(testAbortQueuedAndHeadCases);
  return 0;
}

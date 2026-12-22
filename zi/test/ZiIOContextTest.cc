//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stddef.h>
#include <stdlib.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZiIOContext.hh>
#include <zof/ZiMultiplex.hh>

using namespace ZuTestUtil;

#define CheckMemberOrder(T, First, Second) \
  ZuAssert(offsetof(T, First) < offsetof(T, Second) && sizeof(T::First) >= sizeof(T::Second))

CheckMemberOrder(ZiCxnInfo, options, local);
CheckMemberOrder(ZiCxnInfo, local, remote);
CheckMemberOrder(ZiCxnInfo, remote, rxAllocator);
CheckMemberOrder(ZiCxnInfo, rxAllocator, socket);
CheckMemberOrder(ZiCxnInfo, socket, type);
CheckMemberOrder(ZiCxnInfo, type, mps);
CheckMemberOrder(ZiCxnInfo, mps, ipProtocol);

CheckMemberOrder(ZiRxContext, src, dst);
CheckMemberOrder(ZiRxContext, dst, fn);
CheckMemberOrder(ZiRxContext, fn, cxn);
CheckMemberOrder(ZiRxContext, cxn, buf);
CheckMemberOrder(ZiRxContext, buf, burst);
CheckMemberOrder(ZiRxContext, burst, ifIndex);
CheckMemberOrder(ZiRxContext, ifIndex, flags);
CheckMemberOrder(ZiRxContext, flags, tos);
CheckMemberOrder(ZiRxContext, tos, state);

CheckMemberOrder(ZiTxContext, src, dst);
CheckMemberOrder(ZiTxContext, dst, fn);
CheckMemberOrder(ZiTxContext, fn, cxn);
CheckMemberOrder(ZiTxContext, cxn, buf);
CheckMemberOrder(ZiTxContext, buf, offset);
CheckMemberOrder(ZiTxContext, offset, length);
CheckMemberOrder(ZiTxContext, length, tos);
CheckMemberOrder(ZiTxContext, tos, state);

#undef CheckMemberOrder

static void testFamilies()
{
  ZuTestScope(testFamilies);
  ZiCxnInfo info{};
  ZuCheck(info.ipType() == ZiIPType::Null);
  info.type = ZiCxnType::Raw;
  ZuCheck(info.ipType() == ZiIPType::V4);
  info.remote.init(ZiIP{"::1"}, 0);
  ZuCheck(info.ipType() == ZiIPType::V6);
  info.remote.null();
  info.local.init(ZiIP{"::"}, 0);
  ZuCheck(info.ipType() == ZiIPType::V6);
  info.type = ZiCxnType::UDP;
  ZuCheck(info.ipType() == ZiIPType::V6);
  info.remote.init(ZiIP{"::1"}, 1234);
  ZuCheck(info.ipType() == ZiIPType::V6);
}

void testInitAndCallback()
{
  ZuTestScope(testInitAndCallback);

  bool called = false;
  ZiTxContext io;
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, 8> storage;
  auto *allocator = &storage;
  ZmRef<ZiIOBuf> buf = allocator->allocBuf();

  io.tos = uint8_t(3);
  io.init(ZiTxFn{[&called](ZiTxContext &ctx) {
      called = true;
      ctx.length = 3;
      ctx.complete();
      return true;
    }}, buf);

  ZuCheck(io.initialized());
  ZuCheck(io.buf == buf);
  ZuCheck(io.buf->size >= 8);
  ZuCheck(io.offset == 0);
  ZuCheck(!io.completed());
  ZuCheck(io.tos.template is<void>());

  ZuCheck(io());
  ZuCheck(called);
  ZuCheck(io.completed());
}

void testCompleteAndDisconnect()
{
  ZuTestScope(testCompleteAndDisconnect);

  ZiRxContext io;
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, 4> storage;
  auto *allocator = &storage;
  ZmRef<ZiIOBuf> buf = allocator->allocBuf();

  io.tos = uint8_t(2);
  io.init(ZiRxFn{[](ZiRxContext &) { return true; }}, buf);
  ZuCheck(io.initialized());
  ZuCheck(io.tos.template is<void>());

  io.complete();
  ZuCheck(io.completed());
  ZuCheck(!io.disconnected());

  io.tos = uint8_t(1);
  io.init(ZiRxFn{[](ZiRxContext &) { return true; }}, buf);
  ZuCheck(io.tos.template is<void>());
  io.disconnect();
  ZuCheck(io.disconnected());
  ZuCheck(io.completed());
}

static void testRawRxContext()
{
  ZuTestScope(testRawRxContext);
  ZiRxContext io;
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::Rx, ZiIOBuf, 64> storage;
  auto buf = storage.allocBuf();
  auto backing = buf->data_();
  auto receive = ZiRxFn{[](ZiRxContext &) { return true; }};
  io.init(receive, buf);
  io.src = {ZiIP{"2001:db8::1"}, 0};
  io.dst = {ZiIP{"ff02::1"}, 0};
  io.ifIndex = 7;
  io.flags = 1;
  io.tos = uint8_t(0xab);
  buf->skip = ZiRxContext::IP6HdrLen;
  buf->data()[0] = 0xda;
  auto moved = ZuMv(io);
  ZuCheck(moved.src.ip() == ZiIP{"2001:db8::1"} && moved.dst.ip() == ZiIP{"ff02::1"});
  ZuCheck(moved.ifIndex == 7 && moved.flags == 1 && moved.tos.p<uint8_t>() == 0xab);
  ZuCheck(moved.synthIP6(253, 5, 1));
  auto retained = ZuMv(moved.buf);
  moved.init(ZuMv(receive), storage.allocBuf());
  ZuCheck(!moved.src && !moved.dst && !moved.ifIndex && !moved.flags);
  ZuCheck(moved.tos.is<void>() && !moved.buf->synthIP());
  ZuCheck(retained == buf && retained->data() == backing && retained->synthIP());
  ZuCheck(retained->length == ZiRxContext::IP6HdrLen + 1);
  ZuCheck(backing[0] == 0x6a && backing[1] == 0xb0 && !backing[2] && !backing[3]);
  ZuCheck(!backing[4] && backing[5] == 1 && backing[6] == 253 && backing[7] == 5);
  ZuCheck(backing[8] == 0x20 && backing[23] == 1 && backing[24] == 0xff);
  ZuCheck(backing[40] == 0xda);
}

static void testTxTerminal()
{
  ZuTestScope(testTxTerminal);
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, 8> storage;
  auto *allocator = &storage;
  auto first = allocator->allocBuf();
  auto later = allocator->allocBuf();
  *first << "data";
  ZiTxContext io;
  ZiSockAddr dst{ZiIP{"127.0.0.1"}, 3210};
  io.init(ZiTxFn{[](ZiTxContext &) { return true; }}, first, dst, uint8_t(3));
  io.offset = 1;
  io.disconnect();
  io.disconnect();
  io.init(ZiTxFn{[](ZiTxContext &) { return false; }}, later);
  io.complete();
  ZuCheck(io.disconnected() && !io.closed() && !io.completed());
  ZuCheck(io.buf == first && io.offset == 1 && io());
  ZuCheck(io.dst == dst && io.tos.p<uint8_t>() == 3);
  io.close();
  io.close();
  io.disconnect();
  ZuCheck(io.closed() && !io.disconnected() && io.completed() && !io.buf);
  ZiTxContext idle;
  idle.disconnect();
  ZuCheck(idle.disconnected() && idle.completed() && !idle.buf);
  idle.close();
  ZuCheck(idle.closed() && idle.completed());
}

static void testTxDestination()
{
  ZuTestScope(testTxDestination);
  Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxRaw, ZiIOBuf, 8> storage;
  auto buf = storage.allocBuf();
  auto sent = ZiTxFn{[](ZiTxContext &) { return true; }};
  ZiTxContext io;
  ZiSockAddr dst{ZiIP{"127.0.0.2"}, 0};
  io.src = dst;
  io.init(sent, buf, dst);
  ZuCheck(!io.src);
  ZuCheck(io.dst == dst);
  io.init(sent, buf, io.dst);
  ZuCheck(io.dst == dst);
  auto moved = ZuMv(io);
  ZuCheck(moved.dst == dst);
  moved.complete();
  moved.init(sent, buf);
  ZuCheck(!moved.src && !moved.dst);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testFamilies);
  ZuTestCall(testInitAndCallback);
  ZuTestCall(testCompleteAndDisconnect);
  ZuTestCall(testTxTerminal);
  ZuTestCall(testTxDestination);
  ZuTestCall(testRawRxContext);
  return 0;
}

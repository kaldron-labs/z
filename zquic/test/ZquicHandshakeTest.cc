//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <limits.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zof/ZuPtr.hh>
#include <zof/ZuTestUtil.hh>
#include <zof/ZmBlock.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmList.hh>
#include <zof/ZtString.hh>
#include <zof/Zquic.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;


enum { TLSBufSize = Zquic::CryptoStream::MaxBufSize };

#if Zquic_DEBUG
static ZtString<> readFile(const Zi::Path &path)
{
  ZtString<> data;
  ZiFile file{path, ZiFile::ReadOnly | ZiFile::GC};
  if (!file) return data;
  auto size = file.size();
  if (size <= 0 || size > (1<<20)) return data;
  data.length(unsigned(size));
  int n = file.read(data.data(), data.length());
  if (n <= 0)
    data.length(0);
  else
    data.length(unsigned(n));
  return data;
}

static void closeQLog(ZquicLogger::Trace &trace)
{
  ZmBlock<>{}([&trace](auto wake) {
    ZquicLogger::close(trace, ZuMv(wake));
  });
}
#endif

struct TempDir {
  ZiTestDir	directory;
  Zi::Path	path;
  ZtString<>	certPath;
  ZtString<>	keyPath;

  bool init()
  {
    if (directory.init("ZquicHandshakeTest-cert") != Zi::OK) return false;
    path = directory.path();
    certPath << path << "/cert.pem";
    keyPath << path << "/key.pem";

    ZtString<> cmd;
    cmd <<
      "openssl req -x509 -newkey rsa:2048 -nodes -days 1 "
      "-subj /CN=localhost "
      "-addext basicConstraints=critical,CA:TRUE "
      "-addext keyUsage=critical,digitalSignature,keyEncipherment,keyCertSign "
      "-addext subjectAltName=DNS:localhost,IP:127.0.0.1 "
      "-keyout " << keyPath << ' ' <<
      "-out " << certPath << " >/dev/null 2>&1";
    return systemOK(system(cmd.data()));
  }

  static bool systemOK(int status)
  {
    return status != -1 && WIFEXITED(status) && !WEXITSTATUS(status);
  }

};

struct TLSMessage : public ZiIOBuf {
  size_t epoch = 0;
  using ZiIOBuf::ZiIOBuf;
};

ZmListDerive(TLSQueue, TLSMessage,
  ZmListNode<TLSMessage, ZmListHeapID<"">>);
using TLSBufAlloc = Zi::IOBufBuiltinAllocator<
  Zi::IOBufType::TxTLS, TLSQueue::Node, ZiIOBuf_DefltSize, ZiIOBuf_Align,
  ZuStringT<"Zquic.Test.TLSBufAlloc">, TLSBufSize>;

template <typename Policy>
Zi::IOBufAllocator *allocator()
{
  static Policy allocator;
  return &allocator;
}

struct TLSPeer : public ZmHeap<TLSPeer> {
friend inline ZuStringT<"Zquic.Test.TLSPeer"> ZmHeapID(TLSPeer *);

  Zquic::Crypto		*crypto;
  // The raw TLS flight has four encryption levels.
  ZuArray<Zquic::CryptoStream, 4> tx;
  ZuArray<Zquic::CryptoStream, 4> rx;

  explicit TLSPeer(Zquic::Crypto *crypto_) :
    crypto{crypto_}, tx(4), rx(4) {
    for (auto &stream : tx)
      stream.allocators(nullptr, allocator<Zquic::CryptoTxBufAlloc<>>());
    for (auto &stream : rx)
      stream.allocators(allocator<Zquic::CryptoRxBufAlloc<>>(), nullptr);
  }
};

static bool enqueueFlight(
  TLSPeer &peer, TLSQueue &queue, ZuBSpan data, const Zquic::CryptoOffsets &offsets)
{
  if (!Zquic::validCryptoOffsets(offsets, data.length())) return false;
  for (size_t epoch = 0; epoch < Zquic::TLSEpochCount; ++epoch) {
    if (offsets[epoch + 1] <= offsets[epoch]) continue;
    unsigned off = unsigned(offsets[epoch]);
    unsigned len = unsigned(offsets[epoch + 1] - offsets[epoch]);
    auto &tx = peer.tx[epoch];
    unsigned size = 1 + Zquic::VarInt::length(tx.txOffset()) +
      Zquic::VarInt::length(len) + len;
    if (size > TLSBufSize) return false;
    ZmRef<TLSQueue::Node> msg = allocator<TLSBufAlloc>()->allocBuf();
    int n = tx.writeFrame(msg->alloc(size), size, ZuBSpan{data.data() + off, len});
    if (n < 0) return false;
    msg->epoch = epoch;
    msg->length = unsigned(n);
    queue.pushNode(ZuMv(msg));
  }
  return true;
}

static bool handleTLS(
  TLSPeer &dst, TLSQueue &out, const TLSMessage *msg)
{
  ZmRef<ZiIOBuf> buf =
    allocator<Zquic::CryptoTxBufAlloc<TLSBufSize, TLSBufSize>>()->allocBuf();
  Zquic::CryptoOffsets offsets;
  ZuBSpan in;
  size_t inEpoch = msg ? msg->epoch : 0;
  if (msg) {
    Zquic::Frame frame;
    unsigned used = 0;
    if (Zquic::FrameCodec::parse(msg->cspan(), frame, used) ||
	used != msg->length)
      return false;
    if (dst.rx[inEpoch].receiveFrame(frame, in))
      return false;
    if (!in) return true;
  }
  int n = dst.crypto->handleTLSMessage(buf.ptr(), offsets, inEpoch, in);
  return n >= 0 && enqueueFlight(dst, out, buf->cspan(), offsets);
}

static bool drainTLS(TLSPeer &dst, TLSQueue &in, TLSQueue &out)
{
  while (auto msg = in.shift()) {
    if (dst.crypto->tlsReadEpoch() != msg->epoch) return false;
    if (!handleTLS(dst, out, msg.ptr())) return false;
  }
  return true;
}

static bool exchangeTLS(Zquic::Crypto &client, Zquic::Crypto &server)
{
  ZuPtr<TLSPeer> c = new TLSPeer{&client};
  ZuPtr<TLSPeer> s = new TLSPeer{&server};
  TLSQueue c2s, s2c;
  if (!handleTLS(*c, c2s, nullptr)) return false;
  for (unsigned round = 0; round < 16; ++round) {
    if (!drainTLS(*s, c2s, s2c)) return false;
    if (!drainTLS(*c, s2c, c2s)) return false;
    if (client.oneRTTReady() && server.oneRTTReady())
      return true;
    if (!c2s.count_() && !s2c.count_()) break;
  }
  return client.oneRTTReady() && server.oneRTTReady();
}



void testDeterministicHSProfile()
{
  ZuTestScope(testDeterministicHSProfile);

  Zquic::CxnID dcid{"client01"};
  Zquic::Crypto client;
  Zquic::Crypto server;
  ZuCHECK(client.init(Zquic::CryptoConfig{false, false, "h3"}),
    "client crypto init failed");
  ZuCHECK(server.init(Zquic::CryptoConfig{true, false, "h3"}),
    "server crypto init failed");
  ZuCHECK(client.alpn() == "h3" && server.alpn() == "h3",
    "handshake ALPN mismatch");
  ZuCHECK(!client.earlyDataEnabled() && !server.earlyDataEnabled(),
    "0-RTT was enabled");
  ZuCHECK(!server.diag().zeroRTTRejected,
    "server 0-RTT rejection changed unexpectedly");

  ZuCHECK(client.deriveInitial(dcid) && server.deriveInitial(dcid),
    "Initial key derivation failed");
  ZuCHECK(!memcmp(
      client.initialKeys().client.key.data(),
      server.initialKeys().client.key.data(),
      Zquic::InitialSecret::KeyLen),
    "client Initial keys differ across peers");
  ZuCHECK(!memcmp(
      client.initialKeys().server.key.data(),
      server.initialKeys().server.key.data(),
      Zquic::InitialSecret::KeyLen),
    "server Initial keys differ across peers");

  client.installSecret(Zquic::PktNumSpace::Initial, "client-initial");
  server.installSecret(Zquic::PktNumSpace::Initial, "server-initial");
  client.installSecret(Zquic::PktNumSpace::Handshake, "client-hs");
  server.installSecret(Zquic::PktNumSpace::Handshake, "server-hs");
  client.installSecret(Zquic::PktNumSpace::AppData, "client-app");
  server.installSecret(Zquic::PktNumSpace::AppData, "server-app");
  ZuCHECK(client.completeHandshake() && server.completeHandshake(),
    "1-RTT readiness not reached");
}

void testCryptoStreamFrames()
{
  ZuTestScope(testCryptoStreamFrames);

  uint8_t frame[64];
  Zquic::CryptoDiag diag;
  Zquic::CryptoStream tx{nullptr, allocator<Zquic::CryptoTxBufAlloc<>>()};
  int n = tx.writeFrame(frame, sizeof(frame), "abc", &diag);
  ZuCHECK(n > 0 && tx.txOffset() == 3 &&
      diag.cryptoBytesTx == 3,
    "CRYPTO Tx frame accounting failed");

  Zquic::Frame parsed;
  unsigned used = 0;
  ZuCHECK(!Zquic::FrameCodec::parse(
      Zquic::byteSpan(frame, unsigned(n)), parsed, used) &&
      used == unsigned(n) &&
      parsed.type == Zquic::FrameType::Crypto &&
      parsed.offset == 0 && parsed.payload == "abc",
    "CRYPTO Tx frame parse failed");
  ZuBSpan txPayload;
  ZuCHECK(tx.txPayload(0, 3, txPayload) && txPayload == "abc",
    "CRYPTO Tx payload retention failed");
  ZuCHECK(!tx.txPayload(2, 3, txPayload),
    "CRYPTO Tx payload retention accepted overrun");

  Zquic::CryptoStream directRx;
  Zquic::CryptoDiag directDiag;
  static const char directPayload[] = "direct";
  ZuBSpan directIn{directPayload, unsigned(sizeof(directPayload) - 1)};
  ZuBSpan directOut;
  ZuCHECK(!directRx.receive(0, directIn, directOut, &directDiag) &&
      directOut.data() == directIn.data() &&
      directOut.length() == directIn.length() &&
      directRx.rxOffset() == directIn.length() &&
      !directRx.rangeCount() &&
      directDiag.cryptoBytesRx == directIn.length(),
    "in-order CRYPTO fast path copied payload");

  uint8_t first[64];
  uint8_t second[64];
  int f1 = Zquic::FrameCodec::writeCrypto(first, sizeof(first), 0, "hello");
  int f2 = Zquic::FrameCodec::writeCrypto(second, sizeof(second), 5, "world");
  ZuCHECK(f1 > 0 && f2 > 0, "CRYPTO frame setup failed");

  Zquic::CryptoStream rx{allocator<Zquic::CryptoRxBufAlloc<>>()};
  ZuBSpan contiguous;
  ZuCHECK(!Zquic::FrameCodec::parse(Zquic::byteSpan(second, unsigned(f2)),
      parsed, used) &&
      !rx.receiveFrame(parsed, contiguous, &diag) &&
      !contiguous && rx.rxOffset() == 0 && rx.rangeCount() == 1,
    "out-of-order CRYPTO frame was delivered");
  ZuCHECK(!Zquic::FrameCodec::parse(Zquic::byteSpan(first, unsigned(f1)),
      parsed, used) &&
      !rx.receiveFrame(parsed, contiguous, &diag) &&
      contiguous == "helloworld" && rx.rxOffset() == 10 &&
      !rx.rangeCount(),
    "CRYPTO reassembly failed");
  ZuCHECK(!rx.receive(0, "hello", contiguous, &diag) &&
      !contiguous && rx.rxOffset() == 10,
    "duplicate CRYPTO data was delivered");
  ZuCHECK(diag.cryptoBytesRx == 10,
    "CRYPTO Rx diagnostics failed");

  Zquic::CryptoStream asyncRx{allocator<Zquic::CryptoRxBufAlloc<>>()};
  ZtString<> delivered;
  asyncRx.deliveryFn([&delivered](ZuBSpan bytes) {
    delivered << ZuCSpan{bytes};
  });
  ZuCHECK(!asyncRx.receive(5, "world", contiguous) && !delivered &&
      asyncRx.rangeCount() == 1,
    "asynchronous CRYPTO delivered a gap");
  ZuCHECK(!asyncRx.receive(3, "lowor", contiguous) &&
      !asyncRx.receive(0, "hello", contiguous) &&
      delivered == "helloworld" && !asyncRx.rangeCount() &&
      asyncRx.rxOffset() == 10,
    "asynchronous CRYPTO overlap reassembly lost bytes");
  ZuCHECK(!asyncRx.receive(20, "pending", contiguous) &&
      asyncRx.rangeCount() == 1,
    "CRYPTO reset setup failed");
  asyncRx.reset();
  delivered.null();
  ZuCHECK(!asyncRx.rangeCount() && !asyncRx.rxOffset() &&
      !asyncRx.receive(0, "reused", contiguous) &&
      ZuCSpan{contiguous} == "reused" && !delivered,
    "CRYPTO reset retained fragments or prevented reuse");
}

void testCryptoFragmentDelivery()
{
  ZuTestScope(testCryptoFragmentDelivery);

  Zquic::CryptoStream rx{allocator<Zquic::CryptoRxBufAlloc<>>()};
  uint8_t payload[Zquic::BufSize];
  memset(payload, 0x42, sizeof(payload));
  uint64_t delivered = 0;
  bool intact = true;
  rx.deliveryFn([&delivered, &intact](ZuBSpan bytes) {
    for (auto byte : bytes) intact &= byte == 0x42;
    delivered += bytes.length();
  });
  ZuBSpan contiguous;
  // Retain a multi-packet flight, then fill its gap.
  // Fragment callbacks must not allocate or populate that unused assembly buffer.
  enum { Fragments = 8 };
  for (unsigned i = 1; i <= Fragments; ++i)
    ZuCheck(!rx.receive(uint64_t(i) * sizeof(payload),
      ZuBSpan{payload, sizeof(payload)}, contiguous));
  ZuCHECK(!delivered && rx.rangeCount() == Fragments,
    "CRYPTO delivered data ahead of the gap");
  auto assemblyAllocs = [] {
    uint64_t count = 0;
    Ztc::HeapMgr::all([&count](Ztc::Heap *heap) {
      if (heap->telKey().p<0>() != "Zquic.CryptoDelivery") return;
      Ztc::HeapTelemetry data;
      heap->telemetry(data);
      count += data.cacheAllocs + data.heapAllocs;
    });
    return count;
  };
  uint64_t before = assemblyAllocs();
  ZuCHECK(!rx.receive(0, ZuBSpan{payload, sizeof(payload)}, contiguous) &&
      intact && delivered == uint64_t(Fragments + 1) * sizeof(payload) &&
      rx.rxOffset() == delivered && !rx.rangeCount() && !contiguous,
    "CRYPTO fragment delivery lost ordered bytes");
  ZuCHECK(assemblyAllocs() == before,
    "fragment callbacks allocated an unused contiguous CRYPTO assembly buffer");
}

void testMessageLevelTLSHandshake()
{
  ZuTestScope(testMessageLevelTLSHandshake);

  TempDir temp;
  ZuCHECK(temp.init(), "temporary TLS certificate generation failed");

  Zquic::TransportParams clientParams;
  clientParams.maxUDPPayloadSize = 1400;
  clientParams.initialMaxData = 8192;
  clientParams.initMaxStreamsDuplex = 8;
  clientParams.initialSCID = "clienttp";

  Zquic::TransportParams serverParams;
  serverParams.maxUDPPayloadSize = 1350;
  serverParams.initialMaxData = 16384;
  serverParams.initialMaxStreamsUni = 4;
  serverParams.initialSCID = "servertp";
  serverParams.preferredAddress = {
    .ipv4 = ZiSockAddr{ZiIP{"127.0.0.1"}, 8443},
    .ipv6 = ZiSockAddr{ZiIP{"::1"}, 8443},
    .cid = Zquic::CxnID{"prefer01"},
    .resetToken = Zquic::ResetToken{"0123456789abcdef"}
  };

  Zquic::Crypto client;
  Zquic::Crypto server;
  ZuCHECK(client.initTLS(Zquic::CryptoConfig{
      false, false, "h3", temp.certPath.cspan(), {}, {}, {}, "localhost",
      &clientParams}),
    "client TLS init failed");
  ZuCHECK(server.initTLS(Zquic::CryptoConfig{
      true, false, "h3", {}, temp.certPath.cspan(), temp.keyPath.cspan(), {},
      {}, &serverParams}),
    "server TLS init failed");
  ZuCHECK(!client.earlyDataEnabled() && !server.earlyDataEnabled(),
    "0-RTT enabled in TLS message path");

  ZuCHECK(exchangeTLS(client, server),
    "message-level TLS handshake did not complete");
  ZuCHECK(client.oneRTTReady() && server.oneRTTReady(),
    "1-RTT readiness not set after TLS handshake");
  ZuCHECK(client.secretInstalled(Zquic::PktNumSpace::Handshake) &&
      client.secretInstalled(Zquic::PktNumSpace::AppData) &&
      server.secretInstalled(Zquic::PktNumSpace::Handshake) &&
      server.secretInstalled(Zquic::PktNumSpace::AppData),
    "TLS traffic secrets not recorded");
  ZuCHECK(client.txSecretInstalled(Zquic::PktNumSpace::AppData) &&
      client.rxSecretInstalled(Zquic::PktNumSpace::AppData) &&
      server.txSecretInstalled(Zquic::PktNumSpace::AppData) &&
      server.rxSecretInstalled(Zquic::PktNumSpace::AppData),
    "TLS traffic keys not derived");
  ZuCHECK(client.txSecret(Zquic::PktNumSpace::AppData).tagLen == 16 &&
      server.rxSecret(Zquic::PktNumSpace::AppData).tagLen == 16,
    "TLS traffic key linkInfo mismatch");

  uint8_t payload[32] = {};
  ZuCHECK(Zquic::FrameCodec::writePing(payload, sizeof(payload)) == 1,
    "1-RTT traffic probe frame encode failed");
  Zquic::CxnID dcid{"server01"};
  uint8_t header[128];
  int h = Zquic::Pkt::writeShort(header, sizeof(header), dcid, 3, 2);
  ZuCHECK(h > 0, "1-RTT traffic probe short header encode failed");
  unsigned pnOffset = unsigned(h) - 2;
  uint8_t packet[256];
  Ztls_::Bytes plain = Ztls_::wireBytes(payload, sizeof(payload));
  Zquic::PktProtState tx;
  ZuCHECK(tx.init(client.txSecret(Zquic::PktNumSpace::AppData),
      Zquic::PktNumSpace::AppData, true),
    "standalone TLS consumer could not install its Tx protector");
  int n = Zquic::PktProt::protectShortV(
    packet, sizeof(packet), tx,
    3, Zquic::byteSpan(header, unsigned(h)), &plain, 1, pnOffset, 2);
  ZuCHECK(n == int(unsigned(h) + sizeof(payload) + 16),
    "1-RTT traffic probe protection failed");
  uint64_t pn = 0;
  unsigned payloadOffset = 0;
  int plainLen = Zquic::PktProt::unprotectShort(
    packet, unsigned(n), server.rxProtState(Zquic::PktNumSpace::AppData),
    0, pnOffset, pn, payloadOffset);
  ZuCHECK(plainLen == int(sizeof(payload)) &&
      pn == 3 && payloadOffset == unsigned(h) &&
      !memcmp(packet + payloadOffset, payload, sizeof(payload)),
    "1-RTT traffic probe decrypt failed");
  ZuCHECK(client.negotiatedProtocol() == "h3" &&
      server.negotiatedProtocol() == "h3",
    "ALPN negotiation failed");
  ZuCHECK(client.peerParamsSet() &&
      server.peerParamsSet(),
    "TLS transport parameters were not collected");
  ZuCHECK(client.peerParams().maxUDPPayloadSize == 1350 &&
      client.peerParams().initialMaxData == 16384 &&
      client.peerParams().initialSCID == serverParams.initialSCID,
    "client did not collect server transport parameters");
  const auto &preferred = client.peerParams().preferredAddress;
  ZuCHECK(preferred.ipv4 == serverParams.preferredAddress.ipv4 &&
      preferred.ipv6 == serverParams.preferredAddress.ipv6 &&
      preferred.cid == serverParams.preferredAddress.cid &&
      preferred.resetToken == serverParams.preferredAddress.resetToken,
    "TLS handshake did not preserve preferred endpoints, CID and reset token");
  ZuCHECK(!server.peerParams().preferredAddress,
    "client unexpectedly advertised a preferred address");
  ZuCHECK(server.peerParams().maxUDPPayloadSize == 1400 &&
      server.peerParams().initialMaxData == 8192 &&
      server.peerParams().initialSCID == clientParams.initialSCID,
    "server did not collect client transport parameters");
  ZuCHECK(client.diag().transportParamsEncoded &&
      client.diag().transportParamsDecoded &&
      server.diag().transportParamsEncoded &&
      server.diag().transportParamsDecoded,
    "TLS transport parameter diagnostics were not updated");
  ZuCHECK(!client.diag().zeroRTTRejected &&
      !server.diag().zeroRTTRejected,
    "0-RTT posture counters changed unexpectedly");
  ZuCHECK(client.diag().tlsMessagesHandled &&
      server.diag().tlsMessagesHandled &&
      client.diag().tlsMessagesEmitted &&
      server.diag().tlsMessagesEmitted,
    "TLS message diagnostics were not updated");
  ZuCheck(temp.directory.close() == Zi::OK);
}

void testZeroRTTPktDrop()
{
  ZuTestScope(testZeroRTTPktDrop);

  Zquic::CxnID dcid{"client01"};
  Zquic::CxnID scid{"server01"};
  uint8_t packet[128];
  int n = Zquic::Pkt::writeLong(
    packet, sizeof(packet), Zquic::PktType::ZeroRTT, dcid, scid, 8, 2);
  ZuCHECK(n > 0, "0-RTT packet header write failed");
  packet[n++] = 0;
  packet[n++] = 1;

  Zquic::LongHdr h;
  ZuCHECK(Zquic::Pkt::parseLong(
      ZuBSpan{packet, unsigned(n)}, h) > 0,
    "0-RTT packet parse failed");
  ZuCHECK(h.type == Zquic::PktType::ZeroRTT, "0-RTT type not recognized");

  Zquic::Crypto server;
#if Zquic_DEBUG
  ZiTestDir fixture;
  bool ready = fixture.init("ZquicHandshakeTest-qlog") == Zi::OK;
  ZuCheck(ready);
  if (!ready) return;
  Zi::Path qlogPath = ZiFile::append(fixture.path(), "ZquicHandshakeZeroRTT.sqlog");
	ZquicLogParams params;
	params.enabled(true).path(qlogPath);
	ZquicLogger::Trace trace;
	ZuCHECK(ZquicLogger::init(trace, params, Zquic::Vantage::Server),
	  "0-RTT qlog init failed");
	ZquicLogger::start();
#endif
	ZuCHECK(server.init(Zquic::CryptoConfig{
	    .isServer = true,
	    .enable0RTT = true,
	    .alpn = "h3",
#if Zquic_DEBUG
	    .qlogTrace = &trace
#endif
	  }),
	  "server crypto init failed");
  ZuCHECK(server.rejectZeroRTT(), "0-RTT reject failed");
  ZuCHECK(!server.oneRTTReady() &&
      !server.earlyDataEnabled() &&
      server.earlyDataRejected() &&
      server.diag().zeroRTTRejected == 1,
    "0-RTT reject affected handshake readiness");
#if Zquic_DEBUG
	closeQLog(trace);
	ZquicLogger::stop();
	ZquicLogger::final(trace);
	ZtString<> qlog = readFile(qlogPath);
  ZuCHECK(qlog.find<"zquic:zero_rtt_rejected">() >= 0 &&
      qlog.find<"\"reason\":\"0rtt\"">() >= 0 &&
      qlog.find<"\"success\":false">() >= 0,
    "0-RTT rejection qlog output missing");
  ZuCheck(fixture.close() == Zi::OK);
#endif
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZiTest::init("ZquicHandshakeTest");
  ZuTestMain();
  ZuTestCall(testDeterministicHSProfile);
  ZuTestCall(testCryptoStreamFrames);
  ZuTestCall(testCryptoFragmentDelivery);
  ZuTestCall(testMessageLevelTLSHandshake);
  ZuTestCall(testZeroRTTPktDrop);
}

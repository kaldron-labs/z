//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#ifndef _WIN32
#include <net/if.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZiMultiplex.hh>

#include "../test/ZiTest.hh"

using namespace ZuTestUtil;

enum { Protocol = 253, PeerMark = 0x31, ZiMark = 0x42 };

class RawCxn : public ZmHeap<RawCxn>, public ZiConnection {
friend inline ZuStringT<"zirawip.RawCxn"> ZmHeapID(RawCxn *);

public:
  RawCxn(
    ZiMultiplex *mx, const ZiCxnInfo &info, unsigned ifIndex, unsigned loopIndex, ZiIP group)
  :
    ZiConnection{mx, info}, m_group{group}, m_ifIndex{ifIndex}, m_loopIndex{loopIndex}
  { }

  void connected(ZiRxContext &io) override {
    auto buf = info().rxAllocator->allocBuf(this);
    m_backing = buf->data_();
    io.init(ZiRxFn{this, ZmFnPtr<&RawCxn::rxDone>{}}, ZuMv(buf));
    m_ready.post();
  }
  void disconnected(bool) override {
    ++m_disconnects;
    m_disconnected.post();
  }

  bool ready() { return !m_ready.timedwait(Zm::now(3)); }
  bool received() { return !m_received.timedwait(Zm::now(3)); }
  bool sent() { return !m_sent.timedwait(Zm::now(3)); }
  bool waitDisconnected() { return !m_disconnected.timedwait(Zm::now(3)); }
  bool valid(unsigned count = 2) const {
    unsigned header = info().ipType() == ZiIPType::V6 ? 40 : 20;
    return m_rxOK && m_txOK && m_count == count && m_disconnects == 1 &&
      m_retained && m_retained->data_() == m_backing && m_retained->data()[header] == PeerMark;
  }

  void sendPacket(Zi::IOBufAllocator *tx, ZiSockAddr dst, bool hold = false) {
    auto buf = tx->allocBuf(nullptr, 5);
    memset(buf->data(), ZiMark, buf->length);
    send(ZiTxFn{[this, buf = ZuMv(buf), dst, hold](ZiTxContext &io) mutable {
      io.init(ZiTxFn{this, ZmFnPtr<&RawCxn::txDone>{}}, ZuMv(buf), dst, uint8_t(0x28));
      if (hold) {
	// Hold Tx setup until the independent Rx owner has delivered a different packet.
	m_ready.post();
	m_txOK &= received();
      }
      if (io.src != info().local || io.dst != dst) m_txOK = false;
      return true;
    }});
  }

#ifndef _WIN32
  void sendQueued(Zi::IOBufAllocator *tx, Zi::IOBufAllocator *udp) {
    auto first = tx->allocBuf(nullptr, 5);
    auto next = udp->allocBuf(nullptr, 5);
    memset(first->data(), ZiMark, first->length);
    memset(next->data(), ZiMark, next->length);
    send(ZiTxFn{[this, first = ZuMv(first), next = ZuMv(next)](ZiTxContext &io) mutable {
      io.init(ZiTxFn{[this, next = ZuMv(next)](ZiTxContext &io) mutable {
	m_txOK &= io.length == 5;
	io.init(ZiTxFn{this, ZmFnPtr<&RawCxn::txRejected>{}}, ZuMv(next));
	return true;
      }}, ZuMv(first));
      return true;
    }});
  }
#endif

private:
  bool rxDone(ZiRxContext &io) {
    auto &buf = *io.buf;
    auto packet = buf.data();
    bool v6 = info().ipType() == ZiIPType::V6;
    unsigned header = v6 ? 40 : (packet[0] & 0xf) << 2;
    if (buf.length <= header || packet[header] != PeerMark) {
      buf.clear();
      return true;
    }
    bool group = m_count != 0;
    unsigned payload = group ? 9 : 5;
    unsigned index = group ? m_ifIndex : m_loopIndex;
    m_rxOK &= buf.length == header + payload &&
      (group ? bool(io.src.ip()) : io.src.ip().loopback()) &&
      !io.src.port() && !io.dst.port() && !io.flags &&
      (!index || io.ifIndex == index) &&
      (group ? io.dst.ip() == m_group : io.dst.ip().loopback()) &&
      buf.synthIP() == v6 && (packet[0] >> 4) == (v6 ? 6 : 4);
    if (v6)
      m_rxOK &= packet[5] == payload && packet[6] == Protocol &&
	(packet[7] == 31 || (!index && !packet[7]));
    else
      m_rxOK &= header == (group ? 24 : 20) && packet[9] == Protocol &&
	(!group || packet[20] == 1);
    for (unsigned i = header; i < buf.length; ++i) m_rxOK &= packet[i] == PeerMark;
    ++m_count;
    if (!group) m_retained = ZuMv(io.buf);
    else io.complete();
    m_received.post();
    return true;
  }
  bool txDone(ZiTxContext &io) {
    m_txOK &= io.length == 5;
    io.complete();
    m_sent.post();
    return true;
  }
#ifndef _WIN32
  bool txRejected(ZiTxContext &io) {
    m_txOK &= io.length == -1;
    io.complete();
    m_sent.post();
    return true;
  }
#endif

private:
  using RxBuf = ZmRef<ZiIOBuf>;
  ZiIP			m_group;
  RxBuf			m_retained;
  const uint8_t		*m_backing = nullptr;
  ZmSemaphore		m_ready;
  ZmSemaphore		m_received;
  ZmSemaphore		m_sent;
  ZmSemaphore		m_disconnected;
  unsigned		m_ifIndex;
  unsigned		m_loopIndex;
  unsigned		m_count = 0;
  unsigned		m_disconnects = 0;
  bool			m_rxOK = true;
  bool			m_txOK = true;
};

#ifndef _WIN32
static bool configPeer(int fd, const ZiMReq &member, unsigned index)
{
  int ttl = 31;
  if (member.type() == ZiIPType::V6)
    return !setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_IF, &index, sizeof(index)) &&
      !setsockopt(fd, IPPROTO_IPV6, IPV6_JOIN_GROUP, &member.ip6MReq(), sizeof(ZiIPv6MReq)) &&
      !setsockopt(fd, IPPROTO_IPV6, IPV6_UNICAST_HOPS, &ttl, sizeof(ttl)) &&
      !setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &ttl, sizeof(ttl));
  const auto &req = member.ipMReq();
  return !setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &req.imr_interface, sizeof(in_addr)) &&
    !setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &req, sizeof(req));
}

static bool peerReceived(int fd, ZiIP expected)
{
  uint8_t packet[128];
  for (unsigned i = 0; i != 8; ++i) {
    iovec data{packet, sizeof(packet)};
    alignas(cmsghdr) uint8_t control[CMSG_SPACE(sizeof(in6_pktinfo))];
    msghdr msg{};
    msg.msg_iov = &data;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    int n = ::recvmsg(fd, &msg, 0);
    bool v6 = expected.v6();
    if (n < 0) return false;
    unsigned header = v6 ? 0 : (packet[0] & 0xf) << 2;
    if (unsigned(n) <= header || packet[header] != ZiMark) continue;
    if (unsigned(n) != header + 5) return false;
    if (!v6) {
      auto ip = expected.inAddr();
      return header == 20 && !memcmp(packet + 16, &ip, sizeof(ip));
    }
    for (auto c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c))
      if (c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO &&
	  c->cmsg_len >= CMSG_LEN(sizeof(in6_pktinfo)))
	return ZiIP{reinterpret_cast<in6_pktinfo *>(CMSG_DATA(c))->ipi6_addr} == expected;
    return false;
  }
  return false;
}

// The multiplexer and peer are drained before the fixture leaves scope.
// @z{push; disable: escaping_callback_borrow}
static void testExchange(bool v6)
{
  ZuTestScopeRT(testExchange);
  const ZiIP loop{v6 ? "::1" : "127.0.0.1"};
  const ZiIP group{v6 ? "ff02::114" : "239.192.0.114"};
  unsigned index = if_nametoindex("zraw0");
  ZiIP interface{"192.0.2.1"};
  ZiMReq member = v6 ? ZiMReq{group, index} : ZiMReq{group, interface};
  int fd = ::socket(v6 ? AF_INET6 : AF_INET, SOCK_RAW | SOCK_CLOEXEC, Protocol);
  ZuCheckRT(fd >= 0);
  if (fd < 0) return;
  timeval timeout{3, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  int enabled = 1;
  bool configured = configPeer(fd, member, index) && (!v6 ||
    !setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &enabled, sizeof(enabled)));
  ZuCheckRT(configured);

  ZiMultiplex mx;
  auto rx = mx.allocator<Zi::IOBufType::Rx, ZiIOBuf, 128>();
  auto tx = mx.allocator<Zi::IOBufType::TxRaw>();
  auto udp = mx.allocator<Zi::IOBufType::TxUDP>();
  ZmSemaphore opened;
  ZmRef<RawCxn> cxn;
  bool started = mx.start();
  ZuCheckRT(started);
  if (started && configured) {
    ZiCxnOptions options;
    options.multicast(true).loopBack(true).mifIndex(index).ttl(31);
    if (!v6) options.mif(interface);
    options.mreq(member);
    mx.raw([&mx, &cxn, &opened, index, group](const ZiCxnInfo &info) -> ZiConnection * {
      cxn = new RawCxn{&mx, info, index, if_nametoindex("lo"), group};
      opened.post();
      return cxn;
    }, [&opened](bool) { opened.post(); }, v6 ? ZiIP{"::"} : ZiIP{"0.0.0.0"},
      loop, Protocol, rx, options);
    bool ready = !opened.timedwait(Zm::now(3)) && cxn && cxn->ready();
    ZuCheckRT(ready);
    if (ready) {
      uint8_t payload[512];
      memset(payload, PeerMark, sizeof(payload));
      ZiSockAddr unicast{loop, 0};
      ZiSockAddr multicast{group, 0};
      if (v6) multicast.sin6().sin6_scope_id = index;
      ZuCheckRT(::sendto(fd, payload, sizeof(payload), 0, unicast.sa(), unicast.len()) ==
	sizeof(payload)); // deliberately exceeds receive capacity
      cxn->sendPacket(tx, multicast, true);
      ZuCheckRT(cxn->ready());
      ZuCheckRT(::sendto(fd, payload, 5, 0, unicast.sa(), unicast.len()) == 5);
      ZuCheckRT(cxn->sent() && peerReceived(fd, group));
      if (!v6) {
	const uint8_t options[] = {1, 1, 0, 0};
	ZuCheckRT(!setsockopt(fd, IPPROTO_IP, IP_OPTIONS, options, sizeof(options)));
      }
      cxn->sendPacket(tx, {}, true);
      ZuCheckRT(cxn->ready());
      ZuCheckRT(::sendto(fd, payload, 9, 0, multicast.sa(), multicast.len()) == 9);
      ZuCheckRT(cxn->sent() && peerReceived(fd, loop));
      cxn->sendQueued(tx, udp);
      ZuCheckRT(cxn->sent() && cxn->waitDisconnected());
    }
  }
  if (started) ZuCheckRT(mx.stop());
  ZuCheckRT(cxn && cxn->valid());
  ::close(fd);
}

#else
static void testExchange(bool v6)
{
  ZuTestScopeRT(testExchange);
  ZiIP loop{v6 ? "::1" : "127.0.0.1"};
  ZiSockAddr peer{loop, 0};
  ZiMultiplex mx;
  auto rx = mx.allocator<Zi::IOBufType::Rx, ZiIOBuf, 128>();
  auto tx = mx.allocator<Zi::IOBufType::TxRaw>();
  bool started = mx.start();
  ZuCheckRT(started);
  if (!started) return;

  auto fd = ::socket(v6 ? AF_INET6 : AF_INET, SOCK_RAW, Protocol);
  bool openedPeer = !Zi::nullSocket(fd);
  ZuCheckRT(openedPeer);
  ZmRef<RawCxn> cxn;
  if (openedPeer) {
    DWORD timeout = 3000;
    DWORD hops = 31;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO,
      reinterpret_cast<const char *>(&timeout), sizeof(timeout));
    ZuCheckRT(!setsockopt(fd, v6 ? IPPROTO_IPV6 : IPPROTO_IP,
      v6 ? IPV6_UNICAST_HOPS : IP_TTL, reinterpret_cast<const char *>(&hops), sizeof(hops)));
    ZmSemaphore opened;
    mx.raw([&mx, &cxn, &opened](const ZiCxnInfo &info) -> ZiConnection * {
      cxn = new RawCxn{&mx, info, 0, 0, {}};
      opened.post();
      return cxn;
    }, [&opened](bool) { opened.post(); }, loop, loop, Protocol, rx);
    bool ready = !opened.timedwait(Zm::now(3)) && cxn && cxn->ready();
    ZuCheckRT(ready);
    if (ready) {
      char message[5];
      memset(message, PeerMark, sizeof(message));
      auto sent = sendto(fd, message, sizeof(message), 0, peer.sa(), peer.len());
      ZuCheckRT(sent == sizeof(message));
      ZuCheckRT(cxn->received());
      cxn->sendPacket(tx, {});
      ZuCheckRT(cxn->sent());
      bool observed = false;
      for (unsigned i = 0; i < 8 && !observed; ++i) {
	uint8_t bytes[128];
	int n = ::recv(fd, reinterpret_cast<char *>(bytes), sizeof(bytes), 0);
	if (n <= 0) break;
	unsigned head = v6 ? 0 : (bytes[0] & 0xf) << 2;
	observed = unsigned(n) == head + sizeof(message) && bytes[head] == ZiMark;
      }
      ZuCheckRT(observed);
      mx.txRun([cxn, tx] {
	cxn->sendPacket(tx, {});
	cxn->disconnect();
      });
      ZuCheckRT(cxn->waitDisconnected());
    }
    // The endpoint has rearmed Rx and still retains its first buffer.
    ZuCheckRT(mx.stop());
    closesocket(fd);
  } else {
    ZuCheckRT(mx.stop());
  }
  ZuCheckRT(cxn && cxn->valid(1));
}
#endif

static void testOpenFailure(bool permission)
{
  ZuTestScopeRT(testOpenFailure);
  ZiMultiplex mx;
  auto rx = mx.allocator<Zi::IOBufType::Rx>();
  ZmSemaphore done;
  unsigned failures = 0, connections = 0;
  bool started = mx.start();
  ZuCheckRT(started);
  if (!started) return;
  ZiIP group{"ff02::114"};
  ZiCxnOptions options;
  if (!permission) {
    options.multicast(true);
    options.mreq(ZiMReq{group, ~0U});
  }
  mx.raw([&connections, &done](const ZiCxnInfo &) -> ZiConnection * {
    ++connections;
    done.post();
    return nullptr;
  }, [&failures, &done](bool transient) {
    if (!transient) ++failures;
    done.post();
  }, ZiIP{"::"}, {}, Protocol, rx, options);
  ZuCheckRT(!done.timedwait(Zm::now(3)));
  ZuCheckRT(mx.stop());
  ZuCheckRT(failures == 1 && !connections);
}
// @z{pop}

static void testRawIP(const char *mode)
{
  ZuTestScopeRT(testRawIP);
  if (!strcmp(mode, "permission")) {
    ZuTestCallRT(testOpenFailure, true);
  } else {
    ZuTestCallRT(testExchange, false);
    ZuTestCallRT(testExchange, true);
    ZuTestCallRT(testOpenFailure, false);
  }
}

int main(int argc, char **argv)
{
  auto mode = getenv("ZI_RAW_IP_TEST");
  if (!mode) {
    puts("1..0 # SKIP requires isolated raw-socket privileges");
    return 0;
  }
  parse(argc, argv);
  ZiTest::init("zirawip");
  ZuTestMain();
  ZuTestCall(testRawIP, mode);
  return 0;
}

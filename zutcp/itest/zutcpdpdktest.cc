//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <iostream>
#include <string.h>

#include <rte_mempool.h>

#include <zof/ZuTestUtil.hh>
#include <zof/ZmThread.hh>

#include <zof/Ztcp.hh>
#include <zof/ZutcpCxn.hh>
#include <zof/Zutcp_.hh>
#include <zof/ZpktDpdkPool.hh>

#include "zutcpdpdkfixture.hh"

using namespace ZuTestUtil;
using namespace ZutcpDpdkTest;

#define Zutcp_CHECK_1(condition, ...) ZuCheckRT((condition), log_(__VA_ARGS__))

enum { TCPPort = 18210, UDPPortA = 18211, UDPPortB = 18212, RawProtocol = 253 };

static constexpr char TCPData[] = "DPDK carries the exact Ztcp byte stream";
static const ZuBSpan UDPData[] = {"first datagram", "", "a longer final datagram"};

// The transmitted IP/UDP frame must surround the caller's own payload backing.
// Completion leaves its descriptor and payload intact through the Zi callback.
static bool framedDatagram(const ZiIOBuf *buf, ZuBSpan payload, bool raw)
{
  if (!buf || !buf->registered() || buf->cspan() != payload) return false;
  for (auto family : {ZiIPType::V4, ZiIPType::V6}) {
    unsigned head = raw ? Zutcp::ipHead(family) : Zutcp::udpHead(family);
    if (buf->skip < head) continue;
    unsigned wire = head + buf->length;
    if (wire < 60) wire = 60; // Ethernet minimum, excluding FCS
    if (wire > buf->size - buf->skip + head) continue;
    Zutcp::IPView ip;
    Zutcp::UDPView udp;
    if (!Zutcp::readIP({buf->data() - head, wire}, ip)) continue;
    if (raw) {
      if (ip.protocol == RawProtocol && ip.payload.data() == buf->data() &&
	  ip.payload == payload) return true;
    } else if (Zutcp::readUDP(ip, udp) && udp.payload.data() == buf->data() &&
	udp.payload == payload) return true;
  }
  return false;
}

template <unsigned Kind> struct Input : ZiIOBuf { using ZiIOBuf::ZiIOBuf; };
using TCPInput = Input<0>;
using ReconnectInput = Input<1>;
using UDPInput = Input<2>;
struct StreamInput : Ztcp_::RxQueue::Node { using Ztcp_::RxQueue::Node::Node; };

static bool checked(Result result, const char *description)
{
  bool ok = result.is<void>();
  Zutcp_CHECK_1(ok, description, " [", ZpktDpdkTest::errorText(result.p<ZeException>()), "]");
  return ok;
}

static bool wait(ZmSemaphore &event) { return !event.timedwait(Zm::now(6)); }

struct Peer {
  Zpkt::Env *env = nullptr;
  ZmRef<Zpkt::Nif> device;
  ZmRef<Zutcp::MxPlugin> tcp = new Zutcp::MxPlugin;
  ZiMultiplex mx{ZiMxParams{}.rxBufSize(128).rxQuantum(16).scheduler([](auto &s) {
    s.nThreads(5)
      .thread(3, [](auto &t) { t.name("appRx"); t.isolated(true); })
      .thread(4, [](auto &t) { t.name("appTx"); t.isolated(true); });
  }), tcp};
  Zi::IOBufAllocator *rx = nullptr, *reconnectRx = nullptr, *udpRx = nullptr;
  Zi::IOBufAllocator *tx = nullptr, *smallTx = nullptr, *udpTx = nullptr, *app = nullptr;
  Zi::IOBufAllocator		*rawTx = nullptr;

  bool init(Fixture &fixture, unsigned index)
  {
    env = fixture.runtime.env();
    const auto &link = Links[index];
    auto opened = env->nif(&mx, link.selector);
    if (opened.is<ZeException>()) return checked(opened.p<ZeException>(), "open named device");
    device = opened.p<Zpkt::Nif *>();
    Zutcp_CHECK_1((device->name() == ZuCSpan{link.selector} && fixture.ifindex[index] &&
	device->mx() == &mx && !device->ifindex() &&
	device->mtu() == 1500 && device->rxQueues() == 1 &&
	device->mac() == ZuBSpan{link.address.addr_bytes, 6} &&
	!device->allocated() && device->state() == ZmEngineState::Stopped),
      "resolve native Ethernet geometry with a distinct Linux routing interface [", index, "]");
    auto repeatedNif = env->nif(&mx, link.selector);
    Zutcp_CHECK_1(repeatedNif.is<Zpkt::Nif *>() && repeatedNif.p<Zpkt::Nif *>() == device.ptr(),
      "identical named lookup returns the existing device");
    ZiMultiplex conflictingMx;
    Zutcp_CHECK_1(
      env->nif(&conflictingMx, link.selector).is<ZeException>() && device->mx() == &mx,
      "a conflicting multiplexer preserves the originally opened device");
    auto moving = device;
    bool noRoute = false;
    try { tcp->init(&mx, env, ZuMv(moving), tcpParams(0)); }
    catch (ZeException &) { noRoute = true; }
    Zutcp_CHECK_1(noRoute && moving.ptr() == device.ptr(),
      "a native device without a Linux ifindex requires explicit routing configuration");
    if (!noRoute) return false;
    auto params = tcpParams(fixture.ifindex[index]);
    try { tcp->init(&mx, env, ZuMv(moving), params); }
    catch (ZeException &e) { std::cerr << e << '\n' << std::flush; return false; }
    bool repeated = false;
    try { tcp->init(&mx, env, ZuMv(moving), params); repeated = true; }
    catch (ZeException &e) {
      std::cerr << e << '\n' << std::flush;
    }
    Zutcp_CHECK_1(!moving && repeated,
      "moved-from repeated TCP init identifies the owned device");
    bool routingChanged = false;
    try { tcp->init(&mx, env, ZuMv(moving), tcpParams(fixture.ifindex[index ^ 1])); }
    catch (ZeException &) { routingChanged = true; }
    Zutcp_CHECK_1(routingChanged,
      "repeated initialization rejects a different routing interface");
    if (!index) {
      auto alt = env->nif(&mx, Links[1].selector);
      if (alt.is<ZeException>()) return checked(alt.p<ZeException>(), "open another device");
      ZmRef<Zpkt::Nif> other = alt.p<Zpkt::Nif *>();
      bool rejected = false;
      try { tcp->init(&mx, env, ZuMv(other), params); }
      catch (ZeException &e) {
        std::cerr << e << '\n' << std::flush;
        rejected = true;
      }
      Zutcp_CHECK_1(rejected && other &&
	  other->mx() == &mx,
	"conflicting TCP init leaves a different eligible device with its caller");
      other->final();
    }
    Zutcp_CHECK_1(mx.plugin() == tcp.ptr(),
      "constructor-injected plugin retains identity after repeated initialization");

    if (index) rx = mx.allocator<Zi::IOBufType::Rx, StreamInput>(128);
    else rx = mx.allocator<Zi::IOBufType::Rx, TCPInput>(128);
    reconnectRx = mx.allocator<Zi::IOBufType::Rx, ReconnectInput, 272>(32);
    udpRx = mx.allocator<Zi::IOBufType::Rx, UDPInput>(64);
    tx = mx.allocator<Zi::IOBufType::TxTCP, ZiIOBuf, 65536>(16);
    smallTx = mx.allocator<Zi::IOBufType::TxTCP, ZiIOBuf, 192, 256>(1);
    udpTx = mx.allocator<Zi::IOBufType::TxUDP>(16);
    rawTx = mx.allocator<Zi::IOBufType::TxRaw, ZiIOBuf, 256>(5);
    app = mx.allocator<Zi::IOBufType::App>();
    if (!rx || !reconnectRx || !udpRx || !tx || !smallTx || !udpTx || !rawTx || !app) {
      Zutcp_CHECK_1(false, "register every typed handle before the first allocation attempt");
      return false;
    }
    auto stub = rx->allocBuf();
    auto udpStub = udpRx->allocBuf();
    Zutcp_CHECK_1(rx != reconnectRx && rx != udpRx && rx->pool == reconnectRx->pool &&
	udpRx->pool == rx->pool && rx->pool->type == Zi::IOBufType::Rx &&
	stub && stub->registered() && !stub->data_() && udpStub && !udpStub->data_() &&
	dynamic_cast<UDPInput *>(udpStub.ptr()) && !tx->allocBuf() && !smallTx->allocBuf() &&
	!udpTx->allocBuf(),
      "typed Rx stubs share backingless ingress and Tx remains deferred");
    Zutcp_CHECK_1(tx->pool != smallTx->pool && tx->pool != udpTx->pool &&
	tx->pool->type == Zi::IOBufType::TxTCP && smallTx->pool->type == Zi::IOBufType::TxTCP &&
	udpTx->pool->type == Zi::IOBufType::TxUDP && tx->size == device->mtu() + 14 &&
	smallTx->size == 192 + 114 && smallTx->headRoom == 114 && smallTx->pool->align == 256,
      "registration retains distinct Tx pools, caps large Tx at MTU"
      " and preserves small geometry");
    return true;
  }

  bool path(unsigned index, bool v6)
  {
    auto &local = Links[index];
    auto &peer = Links[index ^ 1];
    bool matched = false;
    ZmSemaphore done;
    mx.rxRun([this, &local, &peer, &matched, &done, v6] {
      auto result = tcp->resolve(ZiIP{v6 ? peer.ip6 : peer.ip},
	ZiIP{v6 ? local.ip6 : local.ip});
      if (result.is<Zutcp::IPPath>()) {
	const auto &path = result.p<Zutcp::IPPath>();
	matched = path.mtu == 1500 && !memcmp(path.localMAC, local.address.addr_bytes, 6) &&
	  !memcmp(path.remoteMAC, peer.address.addr_bytes, 6);
      }
      done.post();
    });
    done.wait();
    return matched;
  }
};

struct Peers {
  Fixture &fixture;
  Peer a, b;

  bool stop() {
    fixture.wire.quiesce();
    bool astop = a.mx.stop(), bstop = b.mx.stop();
    fixture.drain();
    return astop && bstop && !a.device->error() && !b.device->error();
  }
  ~Peers() { if (a.mx.running() || b.mx.running()) stop(); }
};

struct Operation;
class Connection : public ZmHeap<Connection>, public ZiConnection {
friend inline ZuStringT<"Zutcp.DpdkTest.Connection"> ZmHeapID(Connection *);
public:
  using ZmHeap<Connection>::operator new;
  using ZmHeap<Connection>::operator delete;
  Connection(ZiMultiplex *mx, const ZiCxnInfo &info, Operation *operation) :
    ZiConnection{mx, info}, m_operation{operation} { }
  void connected(ZiRxContext &) override;
  void disconnected(bool) override;
  void write(ZuBSpan, ZiSockAddr peer = {});

private:
  bool received(ZiRxContext &);
  Operation *m_operation;
  ZiIOBuf *m_stub = nullptr;
  unsigned m_bytes = 0, m_datagrams = 0;
};

struct Operation {
  Zi::IOBufAllocator *rx, *tx;
  ZiSockAddr remote;
  bool			udp, reconnect = false, raw = false;
  ZmRef<Connection> cxn;
  ZmRef<ZiIOBuf> retained;
  ZmAtomic<unsigned> errors{0};
  ZmSemaphore opened, closed, input, output;

  ZiConnectFn accept(ZiMultiplex *mx) {
    return {[this, mx](const ZiCxnInfo &info) -> ZiConnection * {
      cxn = new Connection{mx, info, this};
      return cxn;
    }};
  }
  ZiFailFn failed() {
    return {[this](bool) { ++errors; opened.post(); }};
  }
  bool typed(ZiIOBuf *buf) const {
    if (udp) return dynamic_cast<UDPInput *>(buf);
    if (reconnect) return dynamic_cast<ReconnectInput *>(buf);
    return dynamic_cast<TCPInput *>(buf);
  }
};

void Connection::connected(ZiRxContext &io)
{
  auto state = m_operation;
  auto buf = info().rxAllocator->allocBuf(this);
  if (!up() || !plugin() || !Zi::nullSocket(info().socket) || info().rxAllocator != state->rx ||
      info().datagram() != state->udp || (info().type == ZiCxnType::Raw) != state->raw ||
      !buf || !state->typed(buf.ptr()) || buf->data_()) ++state->errors;
  if (buf) {
    m_stub = buf.ptr();
    io.init(ZiRxFn{this, ZmFnPtr<&Connection::received>{}}, ZuMv(buf));
  }
  state->opened.post();
}

void Connection::disconnected(bool)
{
  auto state = m_operation;
  if (up() || plugin() || !rxContext().completed() || !txContext().completed()) ++state->errors;
  state->closed.post();
}

bool Connection::received(ZiRxContext &io)
{
  auto state = m_operation;
  auto buf = io.buf.ptr();
  if (!state->udp && buf && !buf->length) return true; // TCP EOF is not a message
  if (!buf || buf != m_stub || !state->typed(buf) || buf->allocator() != state->rx ||
      !buf->registered() || buf->owner != this) {
    ++state->errors;
  } else if (state->udp) {
    auto i = m_datagrams++;
    auto payload = buf->cspan();
    if (state->raw) {
      Zutcp::IPView ip;
      if (buf->synthIP() || io.src.port() || io.dst.port() ||
	  !Zutcp::readIP({buf->data() - 14, buf->length + 14}, ip) ||
	  ip.protocol != RawProtocol || ip.ipLength != buf->length || ip.local != io.dst.ip())
	++state->errors;
      else payload = ip.payload;
    }
    if (i >= sizeof(UDPData)/sizeof(UDPData[0]) || payload != UDPData[i] ||
	io.src != state->remote || !io.tos.is<uint8_t>() || io.tos.p<uint8_t>() != 0x28)
      ++state->errors;
  } else if (buf->length > (sizeof(TCPData) - 1) - m_bytes ||
      memcmp(buf->data(), TCPData + m_bytes, buf->length)) {
    ++state->errors;
  } else {
    m_bytes += buf->length;
  }
  if (buf && !state->retained) state->retained = io.buf;
  io.buf = state->rx->allocBuf(this);
  m_stub = io.buf.ptr();
  if (state->udp || m_bytes == (sizeof(TCPData) - 1) || state->errors) state->input.post();
  return true;
}

void Connection::write(ZuBSpan data, ZiSockAddr peer)
{
  send(ZiTxFn{[data, peer, this](ZiTxContext &io) {
    auto state = m_operation;
    auto destination = peer;
    auto buf = state->tx->allocBuf(this);
    if (!buf || !buf->append(data)) {
      ++state->errors;
      io.complete();
      state->output.post();
      return false;
    }
    auto complete = ZiTxFn{[state, data, original = buf.ptr(),
	backing = buf->data_(), skip = buf->skip, size = buf->size,
	owner = buf->owner](ZiTxContext &io) {
      if (state->udp && (!io.buf || io.buf.ptr() != original ||
	  io.buf->data_() != backing || io.buf->skip != skip || io.buf->size != size ||
	  io.buf->owner != owner)) ++state->errors;
      auto output = &state->output;
      if (io.length != int(data.length()) ||
	  (state->udp && !framedDatagram(io.buf.ptr(), data, state->raw))) ++state->errors;
      io.complete();
      output->post();
      return true;
    }};
    io.init(ZuMv(complete), ZuMv(buf), destination, ZiTOS{uint8_t(0x28)});
    return true;
  }});
}

static bool nativeBacking(ZiIOBuf *);

struct Server : Ztcp::Server<Server> {
  struct Link;
  Zi::IOBufAllocator *input;
  ZiIP local;
  ZmSemaphore ready, retired;
  ZmAtomic<unsigned> errors{0}, connections{0}, messages{0}, nativeRx{0};

  Server(Zi::IOBufAllocator *input_, ZiIP local_) : input{input_}, local{local_} { }
  ZiIP localIP() const { return local; }
  uint16_t localPort() const { return TCPPort; }
  unsigned nAccepts() const { return 4; }
  ZiConnection *accepted(const ZiCxnInfo &);
  void listening(const ZiListenInfo &) { ready.post(); }
  void listenFailed(bool) { ++errors; ready.post(); }
};

struct Server::Link : ZmHeap<Link>, Ztcp::SrvLink<Server, Link> {
friend inline ZuStringT<"Zutcp.DpdkTest.ZtcpLink"> ZmHeapID(Link *);
  using Base = Ztcp::SrvLink<Server, Link>;
  using ZmHeap<Link>::operator new;
  using ZmHeap<Link>::operator delete;
  Link(Server *server) : Base{server} { }
  void connected(Ztcp::Connected) { ++app()->connections; }
  void disconnected(bool) { app()->retired.post(); }
  int process(Ztcp::RxStream &rx) {
    if (rx.length() < (sizeof(TCPData) - 1)) return 0;
    unsigned offset = 0;
    rx.each((sizeof(TCPData) - 1), [server = app(), &offset](auto bytes) {
      if (memcmp(bytes.data(), TCPData + offset, bytes.length())) ++server->errors;
      offset += bytes.length();
      return bytes.length();
    });
    rx.advance((sizeof(TCPData) - 1));
    ++app()->messages;
    auto tx = txStream();
    tx << TCPData << Zi::flush();
    return 1;
  }
};

class StreamConnection : public ZmHeap<StreamConnection>, public Server::Link::Cxn {
friend inline ZuStringT<"Zutcp.DpdkTest.StreamCxn"> ZmHeapID(StreamConnection *);

  using Base = Server::Link::Cxn;
public:
  using ZmHeap<StreamConnection>::operator new;
  using ZmHeap<StreamConnection>::operator delete;
  StreamConnection(Server *app, const ZiCxnInfo &info, Server::Link *link) :
    Base{app, info, link}, m_server{app} { }
  void connected(ZiRxContext &io) override {
    Base::connected(io);
    auto buf = io.buf;
    if (info().rxAllocator != m_server->input || !buf || buf->allocator() != m_server->input ||
	!dynamic_cast<StreamInput *>(buf.ptr()) || buf->data_() || !buf->registered() ||
	!plugin() || !Zi::nullSocket(info().socket)) ++m_server->errors;
    m_receive = ZuMv(io.fn);
    io.fn = ZiRxFn{this, ZmFnPtr<&StreamConnection::received>{}};
  }

private:
  bool received(ZiRxContext &io) {
    if (io.buf && io.buf->length) {
      if (io.buf->allocator() == m_server->input &&
	  dynamic_cast<StreamInput *>(io.buf.ptr()) && nativeBacking(io.buf.ptr()))
	++m_server->nativeRx;
      else
	++m_server->errors;
    }
    return m_receive.as<ZiRxFn>()(io);
  }

  Server	*m_server;
  ZmAnyFn	m_receive;
};

ZiConnection *Server::accepted(const ZiCxnInfo &info)
{
  ZmRef<Link> link = new Link{this};
  auto cxn = new StreamConnection{this, info, link.ptr()};
  ownLink(ZuMv(link));
  return cxn;
}

static bool ready(Operation &operation)
{
  return wait(operation.opened) && operation.cxn && !operation.errors;
}

static bool sendUDP(Operation &a, Operation &b, unsigned index)
{
  auto data = UDPData[index];
  a.cxn->write(data);
  if (!wait(a.output) || !wait(b.input) || a.errors || b.errors) return false;
  b.cxn->write(data, b.remote);
  return wait(b.output) && wait(a.input) && !a.errors && !b.errors;
}

static bool connectTCP(Peer &client, Operation &input, ZiIP local, ZiIP remote)
{
  client.mx.connect(input.accept(&client.mx), input.failed(),
    local, 0, remote, TCPPort, input.rx);
  return ready(input);
}

// Check the retained application's allocation against the receiver's actual
// native mempool. This diagnostic walks private objects only in the fixture.
static bool nativeBacking(ZiIOBuf *buf)
{
  if (!buf || !buf->registered() || !buf->data_()) return false;
  auto pool = ZpktDpdkTest::native(buf->allocator()->pool);
  if (!pool || !rte_mempool_in_use_count(pool)) return false;
  struct Check {
    const void *packet;
    bool found = false;
  } check{buf->data_()};
  rte_mempool_obj_iter(pool, [](rte_mempool *, void *opaque, void *obj, unsigned) {
    auto check = static_cast<Check *>(opaque);
    auto slot = Zpkt::Dpdk::BufPool::slot(static_cast<rte_mbuf *>(obj));
    check->found |= slot->packet == check->packet;
  }, &check);
  return check.found;
}

static bool echoTCP(Operation &client)
{
  client.cxn->write(TCPData);
  return wait(client.output) && wait(client.input) && !client.errors && client.retained &&
    client.retained->allocator() == client.rx && client.typed(client.retained.ptr()) &&
    nativeBacking(client.retained.ptr());
}

static bool connectedUDP(Peer &a, Peer &b, Operation &one, Operation &two, ZiIP ipA, ZiIP ipB)
{
  auto options = ZiCxnOptions{}.udp(true);
  b.mx.udp(two.accept(&b.mx), two.failed(), ipB, UDPPortB, {}, 0, two.rx, options);
  a.mx.udp(one.accept(&a.mx), one.failed(), ipA, UDPPortA,
    one.remote.ip(), one.remote.port(), one.rx, options);
  return ready(one) && ready(two);
}

static bool allReturned(Peer &peer)
{
  auto pool = ZpktDpdkTest::native(peer.rx->pool);
  return pool && !rte_mempool_in_use_count(pool);
}

// This endpoint and synthetic established connection exercise the same borrowed
// source view and encoder as native output, while the peer holds the PMD mbuf.
struct HeldEndpoint : Zutcp_::Endpoint_<HeldEndpoint> {
  ZmSemaphore ready;
  enum { EndpointRef = false };
  void endpointReady(Zutcp_::Endpoint_<HeldEndpoint> *) { ready.post(); }
  void endpointFailed(bool) { ready.post(); }
  void endpointDown_(Zutcp_::Endpoint_<HeldEndpoint> *) { }
  void endpointDatagram(Zutcp::Datagram) { }
};

struct HeldCxn : ZmHeap<HeldCxn>, Zutcp::Cxn_<Zutcp::MxPlugin, HeldCxn, Zutcp::TxBufAlloc<>> {
friend inline ZuStringT<"Zutcp.DpdkTest.Held"> ZmHeapID(HeldCxn *);
  using Base = Zutcp::Cxn_<Zutcp::MxPlugin, HeldCxn, Zutcp::TxBufAlloc<>>;
  using ZmHeap<HeldCxn>::operator new;
  using ZmHeap<HeldCxn>::operator delete;
  Zutcp::SentFrameRef original;
  unsigned encodes = 0;

  explicit HeldCxn(Zutcp::MxPlugin *app) : Base{app} { }
  void prepareRx() {
    Base::startHandshake();
    Base::setTCPOriginsRx({.local = UINT32_MAX, .peer = UINT32_MAX,
      .localKnown = true, .peerKnown = true});
    Base::establish();
  }
  bool prepareTx(const Zutcp::IPPath &path, bool fin) {
    Base::initClientPathTx({path.local, 18219}, {path.remote, 18220});
    Base::extendTxCredit(8 + fin);
    auto writer = Base::writer_();
    auto packet = writer.allocBuf(writer.headRoom());
    if (!packet) return false;
    packet->append(reinterpret_cast<const uint8_t *>("held----"), 8);
    if (!writer.appendBuf(ZuMv(packet))) return false;
    Zutcp::TxRange range;
    if (!Base::txRange(0, range)) return false;
    original = Zutcp::SentFrameRef::data(range, fin);
    if (fin) Base::fin();
    return true;
  }
  bool output(HeldEndpoint &endpoint, const Zutcp::IPPath &path, unsigned mode,
      uint32_t ack, uint8_t *&frame, unsigned &length) {
    return Base::sendTCP(original, false, 0,
      [this, &path]() { return app()->allocPacket(this, path.local.type()); },
      [this, &endpoint, &path, mode, ack, &frame, &length](auto packet, auto ecn) {
	++encodes;
	packet->tcp.ack = ack;
	packet->tcp.window = uint16_t(ack);
	packet->tcp.options = {};
	if (mode & 1) {
	  packet->tcp.options.flags = Zutcp::TCPOptions::TS;
	  packet->tcp.options.tsval = ack;
	  packet->tcp.options.tsecr = ack - 1;
	  packet->tcp.options.sackCount = ack == 100 ? 1 : 2;
	  packet->tcp.options.sack[0] = {ack + 10, ack + 20};
	  packet->tcp.options.sack[1] = {ack + 30, ack + 40};
	}
	// The retained reference carries FIN through original send and recovery.
	auto head = Zutcp::tcpHead(path.local.type(), packet->tcp);
	frame = packet->data() - head;
	auto &source = *original.range.storage;
	packet->data__ = uintptr_t(frame) | ZiIOBuf::Builtin | ZiIOBuf::Registered;
	packet->size = source.size - unsigned(frame - source.data);
	packet->skip = head;
	length = head + packet->length;
	if (length < 60) length = 60;
	return endpoint.send(ZuMv(packet), {path.remote, 18220}, ecn, true, &path);
      });
  }
  void ack() {
    Base::applyTCP({.ack = unsigned(8 + original.fin), .window = 8, .flags = 0x10});
  }
  void finishRx() { Base::resetLink(); }
  bool flushTx() { return false; }
  void queueTxFlush(ZiSockAddr = {}) { }
  void queueRetransmit() { }
  void pto() { }
  bool retransmit(bool = false, unsigned = 2) { return false; }
  int process(Zutcp::Reader &) { return 0; }
};

static unsigned heldSum(const uint8_t *data, unsigned length)
{
  unsigned sum = 0;
  for (; length > 1; data += 2, length -= 2) sum += (unsigned(data[0])<<8) | data[1];
  if (length) sum += unsigned(*data)<<8;
  while (sum>>16) sum = (sum & 0xffff) + (sum>>16);
  return sum;
}

static bool heldChecksum(
  const uint8_t *frame, unsigned length, bool v6, unsigned ack, unsigned mode)
{
  unsigned l3 = v6 ? 40 : 20, segment = length - 14 - l3;
  auto ip = frame + 14;
  auto tcp = ip + l3;
  unsigned options = mode & 1 ? (ack == 100 ? 24 : 32) : 0;
  unsigned encoded = v6 ? (unsigned(ip[4])<<8) | ip[5] :
    ((unsigned(ip[2])<<8) | ip[3]) - l3;
  unsigned sum = heldSum(ip + (v6 ? 8 : 12), v6 ? 32 : 8) + segment + 6 +
    heldSum(ip + l3, segment);
  while (sum>>16) sum = (sum & 0xffff) + (sum>>16);
  return sum == 0xffff && (v6 || heldSum(ip, l3) == 0xffff) && encoded == segment &&
    segment == 20 + options + 8 && unsigned(tcp[12]>>4)<<2 == 20 + options &&
    !tcp[4] && !tcp[5] && !tcp[6] && !tcp[7] && !tcp[8] && !tcp[9] &&
    tcp[10] == ack>>8 && tcp[11] == (ack & 255) &&
    tcp[14] == ack>>8 && tcp[15] == (ack & 255) && bool(tcp[13] & 1) == bool(mode & 2) &&
    !memcmp(frame + length - 8, "held----", 8);
}

static void heldOwnership(Peers &pair)
{
  ZuTestScopeRT(heldOwnership);
  auto &peer = pair.a;
  ZmSemaphore owner;
  for (unsigned mode = 0; mode < 8; ++mode) {
    bool v6 = mode & 4;
    Zutcp::IPPath path{.local = ZiIP{v6 ? Links[0].ip6 : Links[0].ip},
      .remote = ZiIP{v6 ? Links[1].ip6 : Links[1].ip}, .mtu = 1500};
    memcpy(path.localMAC, Links[0].address.addr_bytes, 6);
    memcpy(path.remoteMAC, Links[1].address.addr_bytes, 6);
    HeldEndpoint endpoint;
    // A fresh connection keeps retained send state independent of earlier profiles.
    ZmRef<HeldCxn> cxn = new HeldCxn{peer.tcp.ptr()}; // @z{suppress: allocation_in_loop}
    auto finish = [&peer, &owner, cxn, &endpoint] {
      peer.mx.rxRun([cxn, &peer, &owner] {
	cxn->finishRx();
	peer.mx.txRun([&peer, &owner] { peer.mx.rxRun([&owner] { owner.post(); }); });
      });
      owner.wait();
      endpoint.disconnect([&owner] { owner.post(); });
      owner.wait();
    };
    bool opened = false;
    peer.mx.rxRun([&endpoint, cxn, &peer, &path, &opened, &owner] {
      cxn->prepareRx();
      opened = endpoint.init(peer.tcp.ptr()) && endpoint.open(
	Zutcp::PathMode::ServerUnconnected, path.local, 18219);
      owner.post();
    });
    owner.wait();
    bool ready = opened && wait(endpoint.ready);
    Zutcp_CHECK_1(ready, "open retained endpoint profile ", mode);
    if (!ready) { finish(); return; }
    bool prepared = false, accepted = false;
    uint8_t *frame = nullptr;
    unsigned length = 0;
    peer.mx.txRun([cxn, &endpoint, &path, mode, &prepared, &accepted,
	&frame, &length, &owner] {
      prepared = cxn->prepareTx(path, mode & 2);
      if (prepared) accepted = cxn->output(endpoint, path, mode, 100, frame, length);
      owner.post();
    });
    owner.wait();
    auto take = [&pair]() {
      rte_mbuf *packet;
      auto deadline = Zm::now(2);
      do { packet = pair.fixture.ports[0].take(); }
      while (!packet && Zm::now() < deadline);
      return packet;
    };
    auto packet = accepted ? take() : nullptr;
    Zutcp_CHECK_1(prepared && accepted && packet,
      "submit through TCP/endpoint into the actual PMD");
    if (!packet) { finish(); return; }
    auto slot = Zpkt::Dpdk::BufPool::slot(packet);
    auto pool = slot->pool;
    unsigned available = pool->available();
    uint8_t snapshot[1600];
    bool exact = length <= sizeof(snapshot) && rte_pktmbuf_pkt_len(packet) == length &&
      rte_pktmbuf_mtod(packet, uint8_t *) == frame && heldChecksum(frame, length, v6, 100, mode);
    if (exact) memcpy(snapshot, frame, length);
    bool refused = false;
    peer.mx.txRun([cxn, &endpoint, &path, &peer, mode, frame, length,
	&snapshot, &refused, exact, slot, packet, &owner] {
      auto pending = peer.tcp->txAdmission().outstanding;
      auto calls = cxn->encodes;
      refused = peer.device->txReady(frame) == Zi::NotReady && exact && pending == 1 &&
	rte_mbuf_refcnt_read(packet) == 1 &&
	slot->leases.load_() == (Zpkt::Dpdk::Slot::Caller | Zpkt::Dpdk::Slot::Submitted);
      for (unsigned attempt = 1; refused && attempt <= 3; ++attempt) {
	auto view = frame;
	auto bytes = length;
	refused &= !cxn->output(endpoint, path, mode, 100 + 100 * attempt, view, bytes) &&
	  !memcmp(frame, snapshot, length) && rte_mbuf_refcnt_read(packet) == 1 &&
	  peer.tcp->txAdmission().outstanding == pending;
      }
      refused &= cxn->encodes == calls + 3;
      owner.post();
    });
    owner.wait();
    Zutcp_CHECK_1(refused,
      "held PMD bytes/refcount/admission survive changed ACK/window/options");
    rte_pktmbuf_free(packet);
    auto retired = [&peer, &owner]() {
      bool idle = false;
      auto deadline = Zm::now(2);
      do {
	peer.mx.txRun([&peer, &idle, &owner] {
	  idle = !peer.tcp->txAdmission().outstanding;
	  owner.post();
	});
	owner.wait();
      } while (!idle && Zm::now() < deadline);
      return idle;
    };
    bool first = retired();
    peer.mx.txRun([cxn, &endpoint, &path, mode, &accepted, &frame, &length, &owner] {
      accepted = cxn->output(endpoint, path, mode, 500, frame, length);
      owner.post();
    });
    owner.wait();
    packet = accepted ? take() : nullptr;
    bool recovery = first && packet && Zpkt::Dpdk::BufPool::slot(packet) == slot &&
      rte_pktmbuf_mtod(packet, uint8_t *) == frame &&
      heldChecksum(frame, length, v6, 500, mode);
    bool before = false;
    if (mode & 1) {
      peer.mx.txRun([cxn, slot, pool, available, &before, &owner] {
	cxn->ack();
	before = !cxn->original.range.storage->data &&
	  slot->leases.load_() == Zpkt::Dpdk::Slot::Submitted &&
	  pool->available() == available;
	owner.post();
      });
      owner.wait();
    }
    bool finished = false;
    if (mode == 7 && recovery) {
      // The peer ACK has released transport retention, but the PMD still owns
      // the frame. Drain connection/endpoint owners before stopping the mux.
      uint8_t stopping[1600];
      memcpy(stopping, frame, length);
      finish();
      finished = true;
      bool observed = false;
      ZmThread release{[tcp = peer.tcp, packet, frame, length, &stopping, &observed] {
	auto deadline = Zm::now(2);
	while (tcp->ready() && Zm::now() < deadline) Zm::yield();
	observed = !tcp->ready() && !memcmp(frame, stopping, length);
	rte_pktmbuf_free(packet);
      }};
      bool stopped = peer.mx.stop();
      release.join();
      bool restarted = peer.mx.start();
      Zutcp_CHECK_1(stopped && observed && restarted && !peer.device->error(),
	"stop drains the held PMD submission unchanged and restarts on the same arena");
    } else if (packet) rte_pktmbuf_free(packet);
    bool second = retired();
    bool returned = false;
    peer.mx.txRun([cxn, slot, pool, available, mode, &before, &returned, &owner] {
      if (!(mode & 1)) {
	before = slot->leases.load_() == Zpkt::Dpdk::Slot::Caller &&
	  pool->available() == available;
	cxn->ack();
      }
      returned = !slot->leases.load_() && pool->available() == available + 1;
      owner.post();
    });
    owner.wait();
    Zutcp_CHECK_1(recovery && second && before && returned,
      "same backing recovers after PMD release and returns once; ACK-before-CQ ", bool(mode & 1));
    if (!finished) finish();
  }
}

static void traffic(Peers &pair, bool useTCP, bool useUDP, bool reconnect, bool v6)
{
  ZuTestScopeRT(traffic);
  auto &a = pair.a;
  auto &b = pair.b;
  ZiIP ipA{v6 ? Links[0].ip6 : Links[0].ip}, ipB{v6 ? Links[1].ip6 : Links[1].ip};
  Operation mainTCP{a.rx, a.tx, {ipB, TCPPort}, false};
  Operation again{a.reconnectRx, a.tx, {ipB, TCPPort}, false, true};
  Operation one{a.udpRx, a.udpTx, {ipB, UDPPortB}, true};
  Operation two{b.udpRx, b.udpTx, {ipA, UDPPortA}, true};
  Operation rawA{a.udpRx, a.rawTx, {ipB, 0}, true, false, true};
  Operation rawB{b.udpRx, b.rawTx, {ipA, 0}, true, false, true};
  Server server{b.rx, ipB};
  bool appInit = false;
  bool ok = checked(pair.fixture.startWire(a.rx->pool, b.rx->pool),
    "start independent ring wire");
  if (ok && useUDP) {
    ok = connectedUDP(a, b, one, two, ipA, ipB);
    ZuCheckRT(ok, log_("open connected and wildcard UDP with independent typed handles"));
  }
  if (ok) {
    a.mx.raw(rawA.accept(&a.mx), rawA.failed(), ipA, ipB, RawProtocol, rawA.rx);
    b.mx.raw(rawB.accept(&b.mx), rawB.failed(), ipB, {}, RawProtocol, rawB.rx);
    ok = ready(rawA) && ready(rawB) && sendUDP(rawA, rawB, 0);
    ZuCheckRT(ok, log_("raw endpoints exchange exact IP packets over the DPDK rings"));
  }
  if (ok && useTCP) {
    Ztcp::ServerParams params{&b.mx, "appRx", "appTx"};
    params.rxAllocator(b.rx).txAllocator(b.tx);
    appInit = server.init(ZuMv(params));
    ok = appInit && server.start();
    if (ok) {
      server.listen();
      ok = wait(server.ready) && !server.errors && connectTCP(a, mainTCP, ipA, ipB);
    }
    ZuCheckRT(ok, log_("connect Zi client to a real Ztcp listener over two DPDK ports"));
  }
  if (ok && useUDP) {
    ok = sendUDP(one, two, 0);
    ZuCheckRT(ok, log_("send connected datagram and addressed response with correct peers"));
  }
  if (ok && useTCP) {
    ok = echoTCP(mainTCP) && !server.errors &&
      server.connections == 1 && server.messages == 1 && server.nativeRx;
    ZuCheckRT(ok,
      log_("verify bidirectional Ztcp bytes, typed client delivery and accepted stub"));
    if (ok && reconnect) {
      mainTCP.retained = nullptr;
      mainTCP.cxn->disconnect();
      ok = wait(mainTCP.closed) && wait(server.retired) && !mainTCP.errors &&
	connectTCP(a, again, ipA, ipB) && echoTCP(again) &&
	!server.errors && server.connections == 2 && server.messages == 2 && server.nativeRx >= 2;
      ZuCheckRT(ok,
	log_("reconnect through the same listener with the separately typed client Rx"));
    }
  }
  if (ok && useUDP) {
    ok = sendUDP(one, two, 1) && sendUDP(one, two, 2);
    ZuCheckRT(ok && one.retained && two.retained &&
	one.retained->cspan() == UDPData[0] && two.retained->cspan() == UDPData[0] &&
	one.retained->allocator() == one.rx && two.retained->allocator() == two.rx &&
	nativeBacking(one.retained.ptr()) && nativeBacking(two.retained.ptr()),
      log_("preserve zero-length datagram, boundaries and retained ingress provenance"));
  }
  if (ok) {
    ok = sendUDP(rawA, rawB, 1) && sendUDP(rawA, rawB, 2);
    ZuCheckRT(ok && nativeBacking(rawA.retained.ptr()) && nativeBacking(rawB.retained.ptr()),
      log_("raw packets retain the original ingress mbuf across further sends"));
  }
  mainTCP.retained = again.retained = one.retained = two.retained = nullptr;
  if (appInit) {
    ZuCheckRT(server.stop(), log_("stop application while native I/O continues to drain"));
    server.final();
  }
  ZuCheckRT(pair.stop(), log_("stop both multiplexers without injecting a wake packet"));
  if (ok)
    ZuCheckRT(nativeBacking(rawA.retained.ptr()) && nativeBacking(rawB.retained.ptr()),
      log_("raw receive backing stays readable after stop"));
  rawA.retained = rawB.retained = nullptr;
  bool returnedA = allReturned(a), returnedB = allReturned(b);
  ZuCheckRT(!mainTCP.errors && !again.errors && !server.errors && !one.errors && !two.errors &&
      !rawA.errors && !rawB.errors && returnedA && returnedB,
    log_("quiesce callbacks and return ingress before restart, TCP errors ",
      unsigned(mainTCP.errors), '/', unsigned(again.errors), " server ", unsigned(server.errors),
      " UDP ", unsigned(one.errors), '/', unsigned(two.errors),
      " raw ", unsigned(rawA.errors), '/', unsigned(rawB.errors),
      " ingress returned ", returnedA, '/', returnedB));
}

static void noStartFinal(Fixture &fixture, bool allocate)
{
  ZuTestScopeRT(noStartFinal);
  ZmRef<Zpkt::Nif> device;
  ZmRef<Zutcp::MxPlugin> plugin;
  ZmRef<Zi::IOBufPool> ingress, transmit;
  {
    Peer peer;
    if (!peer.init(fixture, 0)) return;
    device = peer.device;
    plugin = peer.tcp;
    ingress = peer.rx->pool;
    transmit = peer.tx->pool;
    if (allocate &&
        !checked(peer.mx.alloc(), "allocate through the mx before final without start"))
      return;
  }
  ZuCheckRT(device && plugin && !device->mx() && !plugin->mx() && !device->allocated() &&
      !ingress->alloc() && !transmit->alloc(),
    log_("final without starting clears both borrowed mx pointers and releases backing"));
  {
    ZiMultiplex next;
    auto reopened = fixture.runtime.env()->nif(&next, Links[0].selector);
    if (reopened.is<Zpkt::Nif *>()) device = reopened.p<Zpkt::Nif *>();
    ZuCheckRT(reopened.is<Zpkt::Nif *>(),
      log_("previous final releases the exclusive port for a fresh open"));
    device->final();
  }
}

static void testDpdk()
{
  ZuTestScopeRT(testDpdk);
  Fixture fixture;
  if (!checked(fixture.network(), "set up two dummy links in an isolated network namespace"))
    return;
  Zutcp_CHECK_1(checksFatalHandoff("allocated", "!xdp || !xdp->allocated()"),
    "separate EAL process aborts specifically on preallocated handoff");
  Zutcp_CHECK_1(checksFatalHandoff("repeat", "!xdp || !xdp->allocated()"),
    "repeat init checks a supplied device's allocation before comparing ownership");
  Zutcp_CHECK_1(checksFatalHandoff("device-mx", "xdp->mx() == mx_"),
    "device handoff to a different multiplexer is fatal");
  if (!checked(fixture.devices(), "initialize EAL and register two named stock ring ports"))
    return;
  Zutcp_CHECK_1(fixture.runtime.env()->loopback(),
    "the loaded DPDK Env supports backend loopback");
  ZuTestCallRT(noStartFinal, fixture, false);
  ZuTestCallRT(noStartFinal, fixture, true);
  ZmRef<Zpkt::Nif> device;
  ZmRef<Zutcp::MxPlugin> plugin;
  {
    Peers pair{fixture};
    auto &a = pair.a;
    auto &b = pair.b;
    if (!a.init(fixture, 0) || !b.init(fixture, 1)) return;
    device = a.device;
    plugin = a.tcp;
    failAllocation(2);
    auto failure = a.mx.alloc();
    Zutcp_CHECK_1(failure.is<ZeException>() && allocationRolledBack() && !device->allocated() &&
	a.mx.state() == ZmEngineState::Stopped && !a.tx->allocBuf(),
      "partial native allocation failure frees provisional resources through the mux");
    Zutcp_CHECK_1((!a.mx.allocator<Zi::IOBufType::Rx, TCPInput>(128) &&
	!a.mx.allocator<Zi::IOBufType::TxTCP>() && !a.mx.allocator<Zi::IOBufType::App>() &&
	a.app->allocBuf()),
      "failed allocation freezes new registrations while existing App storage remains available");
    failAllocation(0);
    if (!checked(a.mx.alloc(), "retry allocation with the frozen pool collection")) return;
    auto nativeIngress = ZpktDpdkTest::native(a.rx->pool);
    Zutcp_CHECK_1(nativeIngress && a.mx.alloc().is<void>() &&
	ZpktDpdkTest::native(a.rx->pool) == nativeIngress && !b.device->allocated(),
      "repeated stopped alloc reuses A's backing and B still awaits implicit allocation");
    auto hold = a.smallTx->allocBuf(nullptr, 16);
    if (hold) memset(hold->data(), 0x5a, hold->length);
    auto address = hold ? hold->data_() : nullptr;
    auto intact = [aTx = a.smallTx, &hold, address] {
      if (!hold || hold->data_() != address || (uintptr_t(address) & 255) ||
	  hold->allocator() != aTx || hold->length != 16 || aTx->allocBuf()) return false;
      for (auto octet : hold->cspan()) if (octet != 0x5a) return false;
      return true;
    };
    failActivation();
    bool activated = a.mx.start();
    Zutcp_CHECK_1(!activated && activationFailed() && device->allocated() && !device->ready() &&
	a.mx.state() == ZmEngineState::Stopped && portStopped(fixture.ports[0].name()) &&
	intact(),
      "failure after native start deactivates both queues and preserves caller-held Tx backing");
    if (activated || !activationFailed()) return;
    for (bool v6 : {false, true}) for (unsigned cycle = 0; cycle < 3; ++cycle) {
      bool startA = a.mx.start();
      bool startB = b.mx.start();
      Zutcp_CHECK_1(startA && startB && a.device->ready() && b.device->ready() &&
	  a.device->allocated() && b.device->allocated() && intact(),
	"start/restart both plugins with retained backing [IPv", v6 ? 6 : 4,
	", cycle ", cycle, "]");
      if (!startA || !startB) return;
      if (!cycle) Zutcp_CHECK_1(a.path(0, v6) && b.path(1, v6),
	"route and static neighbor use the Linux links with native MAC and MTU [IPv",
	v6 ? 6 : 4, "]");
      if (!v6 && !cycle) ZuTestCallRT(heldOwnership, pair);
      ZuTestCallRT(traffic, pair, cycle != 1, cycle != 0, cycle == 0, v6);
      auto other = fixture.runtime.env()->nif(&a.mx, "net_ring_loopa");
      Zutcp_CHECK_1(a.mx.state() == ZmEngineState::Stopped &&
	  b.mx.state() == ZmEngineState::Stopped &&
	  a.device->allocated() && b.device->allocated() && intact() &&
	  other.is<ZeException>(),
	"stop preserves native pool addresses and exclusive port use [", cycle, "]");
    }
    hold = nullptr;
    auto recycled = a.smallTx->allocBuf();
    Zutcp_CHECK_1(recycled && recycled->data_() == address,
      "returning the caller-held buffer makes that exact slot reusable");
  }
  Zutcp_CHECK_1(device && plugin && !device->mx() && !plugin->mx() && !device->allocated(),
    "mux destruction finalizes both instances after the last stop");
  ZiMultiplex next;
  auto fresh = fixture.runtime.env()->nif(&next, Links[0].selector);
  Zutcp_CHECK_1(fresh.is<Zpkt::Nif *>(),
    "a fresh device can claim the port after mux finalization");
  if (fresh.is<Zpkt::Nif *>()) {
    ZmRef<Zpkt::Nif> opened = fresh.p<Zpkt::Nif *>();
    opened->final();
  }
}

int main(int argc, char **argv)
{
  if (argc == 3 && !strcmp(argv[1], "--fatal-handoff")) return fatalHandoff(argv[2]);
  parse(argc, argv);
  if (geteuid()) {
    std::cout << "1..0 # SKIP requires private dummy kernel Nif fixture privileges\n";
    return 0;
  }
  ZuTestMain();
  ZuTestCall(testDpdk);
}

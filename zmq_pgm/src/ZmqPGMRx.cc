//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZmqPGM_.hh"

namespace Zmq {

class PGM::DatagramRx : public ZiConnection {
public:
  DatagramRx(PGM *pgm, const ZiCxnInfo &info, bool alert) :
    ZiConnection(pgm->m_mx, info), m_pgm{pgm}, m_alert{alert} { }

  ~DatagramRx() override {
    if (m_connected) return;
    // A provider can release a connection that failed registration before
    // calling connected(). Complete startup after its socket is released.
    m_pgm->m_mx->rxRun([pgm = ZmRef<PGM>{m_pgm}] { pgm->datagramReady(false); });
  }

  void connected(ZiRxContext &io) override {
    if (!m_alert)
      io.init(ZiRxFn{this, ZmFnPtr<&DatagramRx::receive>{}},
	info().rxAllocator->allocBuf(this));
    m_connected = true;
    m_pgm->m_datagrams[m_alert] = this;
    m_pgm->datagramReady(true);
  }

  void disconnected(bool) override {
    m_pgm->m_mx->txRun([this] {
      if (m_active) completeOutput(-1);
      while (auto next = m_queue.shift()) {
	--m_queued;
	if (next->data().original) originalComplete(-1);
      }
      m_pgm->m_mx->run([pgm = m_pgm, alert = m_alert] {
	pgm->datagramClosed(alert);
      }, m_pgm->m_hub->rx());
    });
  }

  bool push(ZmRef<ZiIOBuf> buf, ZiSockAddr addr, bool original) {
    if (!txUp().load_()) return false;
    if (m_queued.xchAdd(1) >= 1024 && !original) {
      --m_queued;
      return false;
    }
    m_pgm->m_mx->txRun([this, packet = Output{ZuMv(buf), addr, original}]() mutable {
      if (!txUp().load_()) {
	--m_queued;
	if (packet.original) originalComplete(-1);
	return;
      }
      m_queue.push(ZuMv(packet));
      pump();
    });
    return true;
  }

private:
  struct Output {
    ZmRef<ZiIOBuf>	buf;
    ZiSockAddr		addr;
    bool		original;
  };

  void pump() {
    if (m_active || !txUp().load_()) return;
    auto head = m_queue.shift();
    if (!head) return;
    auto &packet = head->data();
    m_active = true;
    m_original = packet.original;
    send_(ZiTxFn{[this, buf = ZuMv(packet.buf), addr = packet.addr](ZiTxContext &io) mutable {
      io.init(ZiTxFn{this, ZmFnPtr<&DatagramRx::sent>{}}, ZuMv(buf), addr);
      return true;
    }});
  }

  bool sent(ZiTxContext &io) {
    int result = io.length == int(io.buf->length) ? io.length : -1;
    io.complete();
    completeOutput(result);
    if (!m_queue.empty()) m_pgm->m_mx->txRun([this] { pump(); });
    return true;
  }

  void completeOutput(int result) {
    --m_queued;
    m_active = false;
    if (m_original) originalComplete(result);
  }

  void originalComplete(int result) {
    m_pgm->m_mx->run([pgm = m_pgm, result] {
      pgm->m_originalResult = result;
      pgm->retry();
    }, m_pgm->m_hub->tx());
  }

  bool receive(ZiRxContext &io) {
    m_pgm->datagram(io);
    return true;
  }

  using OutputQueue = ZmList<Output, ZmListHeapID<"Zmq.PGM.Output">>;

  PGM			*m_pgm;
  const bool		m_alert;
  bool			m_connected = false;
  bool			m_active = false;
  bool			m_original = false;
  ZmAtomic<unsigned>	m_queued;
  OutputQueue		m_queue;
};

bool PGM::startDatagram(bool alert)
{
  if (m_datagramAllocator->size < m_socket->max_tpdu) return false;
  const auto &group = m_addr->recvGroups[0];
  const auto &sendGroup = m_addr->sendGroups[0];
  const auto &address = group.gsr_group;
  const bool v6 = address.ss_family == AF_INET6;
  ZiIP multicast = v6 ?
    ZiIP{reinterpret_cast<const sockaddr_in6 &>(address).sin6_addr} :
    ZiIP{reinterpret_cast<const sockaddr_in &>(address).sin_addr};
  ZiCxnOptions options;
  options.udp(m_udpPort != 0).multicast(true).loopBack(true).routerAlert(alert);
  if (v6) {
    options.mifIndex(sendGroup.gsr_interface);
    if (!alert) options.mreq(ZiMReq{multicast, group.gsr_interface});
  } else {
    const auto interfaceIP = [](const sockaddr_storage &addr) {
      return ZiIP{addr.ss_family == AF_INET ?
	reinterpret_cast<const sockaddr_in &>(addr).sin_addr : in_addr{}};
    };
    options.mif(interfaceIP(sendGroup.gsr_addr));
    if (!alert) options.mreq(ZiMReq{multicast, interfaceIP(group.gsr_addr)});
  }

  ZiIP local = v6 ? ZiIP{in6addr_any} : ZiIP{in_addr{}};
  return ZmBlock<bool>{}([this, local, options, alert](auto done) {
    m_datagramReady = ZuMv(done);
    ZiConnectFn connect{[this, alert](const ZiCxnInfo &info) -> ZiConnection * {
      return new DatagramRx{this, info, alert};
    }};
    ZiFailFn fail{this, [](PGM *p, bool) { p->datagramReady(false); }};
    if (m_udpPort)
      m_mx->udp(ZuMv(connect), ZuMv(fail), local, m_udpPort, {}, 0,
	m_datagramAllocator, options);
    else
      m_mx->raw(ZuMv(connect), ZuMv(fail), local, {}, IPPROTO_PGM,
	m_datagramAllocator, options);
  });
}

ssize_t PGM::output(
  const sockaddr *addr, socklen_t size, bool alert, ZmRef<ZiIOBuf> buf)
{
  if (!buf) {
    int result = m_originalResult;
    m_originalResult = 0;
    if (result > 0) return result;
    errno = result ? EIO : EAGAIN;
    return -1;
  }
  auto endpoint = static_cast<DatagramRx *>(m_datagrams[alert && !m_udpPort].ptr());
  bool original = reinterpret_cast<const PGMImpl::Header *>(buf->data())->type ==
    PGMImpl::PacketType::ODATA;
  auto type = addr->sa_family == AF_INET6 ? ZiIPType::V6 : ZiIPType::V4;
  ZiSockAddr dest;
  dest.init(type);
  memcpy(dest.sa(), addr, size);
  if (!endpoint->txUp().load_()) {
    if (original) m_originalResult = -1;
    errno = EIO;
    return -1;
  }
  unsigned length = buf->length;
  if (!endpoint->push(ZuMv(buf), dest, original)) {
    if (original) m_originalResult = -1;
    errno = original ? EIO : ENOBUFS;
    return -1;
  }
  if (!original) return length;
  errno = EAGAIN;
  return -1;
}

void PGM::datagramReady(bool ready)
{
  auto done = ZuMv(m_datagramReady);
  if (done) done(ready);
}

void PGM::datagram(ZiRxContext &io)
{
  if (!io.buf->length || io.buf->length > m_socket->max_tpdu ||
      !io.src || !io.dst || (io.flags & (MSG_TRUNC | MSG_CTRUNC))) {
    io.buf->length = 0;
    return;
  }

  if (m_postedDatagrams.xchAdd(1) >= PGMImpl::Socket::IngressLimit) {
    --m_postedDatagrams;
    io.buf->length = 0;
    return;
  }
  m_mx->run([this, buf = ZuMv(io.buf), src = io.src, dst = io.dst]() mutable {
    --m_postedDatagrams;
    if (m_stoppingRx) return;
    m_socket->enqueue({ZuMv(buf), src, dst});
    scheduleReceive();
  }, m_hub->rx());
  io.buf = m_datagramAllocator->allocBuf(io.cxn);
}

void PGM::datagramClosed(bool alert)
{
  m_datagramClosed[alert] = true;
  if (m_stoppingRx) stopRx();
}

void PGM::scheduleReceive()
{
  if (m_receiveScheduled.xch(1)) return;
  m_mx->run([this] {
    m_receiveScheduled = 0;
    receive();
  }, m_hub->rx());
}

void PGM::receive()
{
  ZmAssert(m_mx->invoked(m_hub->rx()));
  if (!m_receiving) return;
  m_mx->del(&m_rxTimer);
  for (unsigned turn = 0; turn < ZiMxParams::RxQuantum; ++turn) {
    PGMImpl::MsgVec msg{};
    size_t bytes = 0;
    int status = m_socket->receiveMessage(msg, bytes);
    if (status == PGMImpl::IOStatus::Normal || status == PGMImpl::IOStatus::Reset) {
      if (status == PGMImpl::IOStatus::Reset) {
	m_hub->interrupt(msg.source);
	continue;
      }
      auto buf = ZuMv(msg.backing);
      if (!buf) {
	buf = m_hub->alloc();
	buf->alloc(bytes);
	for (unsigned i = 0; i < msg.msgv_len; ++i) {
	  auto skb = msg.msgv_skb[i];
	  buf->append(static_cast<const uint8_t *>(skb->data), skb->len);
	}
      }
      m_hub->receive(msg.source, ZuMv(buf));
      continue;
    }
    if (status == PGMImpl::IOStatus::TimerPending ||
	status == PGMImpl::IOStatus::RateLimited)
      m_mx->add(&m_rxTimer, deadline(status, true), ZmScheduler::Update,
	[this](auto &&arm) { return arm([this] { receive(); }); }, m_hub->rx());
    return;
  }
  scheduleReceive();
}

} // Zmq

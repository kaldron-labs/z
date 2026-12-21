//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmBlock.hh>
#include <zof/ZmLock.hh>
#include <zof/ZmSingleton.hh>
#include "ZmqPGM_.hh"

namespace Zmq {

ZmListDerive(Instances, PGM *, ZmListHeapID<"Zmq.Instances">);

struct Engine {
  Instances	instances;
  ZmLock	lock;
};

static Engine *engine()
{
  return ZmSingleton<Engine>::instance();
}

PGM::~PGM()
{
  if (m_socket) pgm_close(m_socket, false);
  if (m_addr) pgm_freeaddrinfo(m_addr);
  if (m_init) {
    ZmGuard<ZmLock> guard(engine()->lock);
    engine()->instances.del(this);
    pgm_shutdown();
  }
}

bool PGM::init(Hub *hub, const ProtocolCf *config, ZiMultiplex *mx)
{
  auto pgm = dynamic_cast<const PGMCf *>(config);
  if (!pgm) return false;
  auto &cf = *pgm;
  if (!cf.network || cf.port <= 0 || cf.port > 65535 ||
      cf.udp < 0 || cf.udp > 65535) return false;
  m_hub = hub;
  m_mx = mx;
  {
    auto e = engine();
    ZmGuard<ZmLock> guard(e->lock);
    {
      auto i = e->instances.citer();
      while (auto node = i()) {
	auto p = node->data();
	if (p->m_mx != mx) continue;
	auto other = p->m_hub;
	if (hub->rx() == other->rx() || hub->rx() == other->tx() ||
	    hub->tx() == other->rx() || hub->tx() == other->tx()) return false;
      }
    }
    if (!(m_init = pgm_init(nullptr))) return false;
    e->instances.push(this);
  }
  if (!pgm_getaddrinfo(cf.network, nullptr, &m_addr, nullptr) ||
      m_addr->ai_send_addrs_len != 1 || m_addr->ai_recv_addrs_len != 1)
    return false;
  auto &group = m_addr->ai_send_addrs[0];
  if (!pgm_socket(&m_socket, group.gsr_group.ss_family, SOCK_SEQPACKET,
      cf.udp ? IPPROTO_UDP : IPPROTO_PGM, nullptr)) return false;
  if (cf.udp && (!set(PGM_UDP_ENCAP_UCAST_PORT, cf.udp) ||
      !set(PGM_UDP_ENCAP_MCAST_PORT, cf.udp))) return false;
  // Fast initial loss discovery followed by ambient source announcements.
  const int heartbeat[] = {100000, 100000, 200000, 400000, 800000, 1600000};
  if (!set(PGM_MTU, 1500) || !set(PGM_TXW_SQNS, cf.window) ||
      !set(PGM_RXW_SQNS, cf.window) ||
      (cf.rate && !set(PGM_TXW_MAX_RTE, cf.rate)) ||
      !set(PGM_AMBIENT_SPM, int(pgm_secs(10))) ||
      !set(PGM_HEARTBEAT_SPM, heartbeat) ||
      !set(PGM_PEER_EXPIRY, int(pgm_secs(300))) ||
      !set(PGM_SPMR_EXPIRY, int(pgm_msecs(250))) ||
      !set(PGM_NAK_BO_IVL, int(pgm_msecs(20))) ||
      !set(PGM_NAK_RPT_IVL, int(pgm_msecs(100))) ||
      !set(PGM_NAK_RDATA_IVL, int(pgm_msecs(100))) ||
      !set(PGM_NAK_DATA_RETRIES, 5) || !set(PGM_NAK_NCF_RETRIES, 5))
    return false;
  pgm_sockaddr_t addr{};
  addr.sa_port = cf.port;
  pgm_interface_req_t iface{};
  iface.ir_interface = group.gsr_interface;
  iface.ir_address = group.gsr_addr;
  return pgm_gsi_create_from_hostname(&addr.sa_addr.gsi, nullptr) &&
    pgm_bind3(m_socket, &addr, sizeof(addr), &iface, sizeof(iface),
      &iface, sizeof(iface), nullptr) &&
    set(PGM_SEND_GROUP, group) && set(PGM_MULTICAST_LOOP, 1) &&
    set(PGM_MULTICAST_HOPS, 1) && set(PGM_NOBLOCK, 1);
}

bool PGM::start()
{
  if (!set(PGM_JOIN_GROUP, m_addr->ai_recv_addrs[0]) ||
      !pgm_connect(m_socket, nullptr) || !get(PGM_PDU, m_limit)) return false;
  auto fail = [](ZeException) { };
  m_rx.init(m_mx, m_hub->rx(), fail);
  m_tx.init(m_mx, m_hub->tx(), fail);
  if (!ZmBlock<bool>{}([this](auto done) {
    m_rx.start([this, done](ZiEvent::StartResult result) mutable {
      m_rxUp = !result.is<ZeException>();
      done(m_rxUp && watch());
    });
  })) return false;
  return ZmBlock<bool>{}([this](auto done) {
    m_tx.start([this, done](ZiEvent::StartResult result) mutable {
      m_txUp = !result.is<ZeException>();
      int fd;
      done(m_txUp && get(PGM_SEND_SOCK, fd) &&
	m_tx.addSocket(fd, {this, [](PGM *p, int) {
	  if (p->m_writable) p->retry();
	}}, {}, false));
    });
  });
}

bool PGM::watch()
{
  const int options[] = {PGM_RECV_SOCK, PGM_PENDING_SOCK, PGM_REPAIR_SOCK};
  for (int option : options) {
    int fd;
    if (!get(option, fd) || !m_rx.addSocket(fd, {},
	{this, [](PGM *p, int) { p->receive(); }}, false)) return false;
  }
  return true;
}

void PGM::activate()
{
  m_receiving = true;
  receive();
}

ZuTime PGM::deadline(int status)
{
  timeval tv{};
  get(status == PGM_IO_STATUS_RATE_LIMITED ? PGM_RATE_REMAIN :
    PGM_TIME_REMAIN, tv);
  return Zm::now(ZuTime{tv.tv_sec, tv.tv_usec * 1000});
}

void PGM::stop(Done done)
{
  m_done = ZuMv(done);
  cancel();
  m_mx->run([this] {
    m_receiving = false;
    m_mx->del(&m_rxTimer);
    if (!m_rxUp) {
      m_mx->run([this] { stopTx(); }, m_hub->tx());
      return;
    }
    m_rx.stop({this, [](PGM *p, ZiEvent::StopResult) {
      p->m_rx.final();
      p->m_mx->run([p] { p->stopTx(); }, p->m_hub->tx());
    }});
  }, m_hub->rx());
}

void PGM::stopTx()
{
  if (!m_txUp) { m_done(); return; }
  m_tx.stop({this, [](PGM *p, ZiEvent::StopResult) {
    p->m_tx.final();
    p->m_done();
  }});
}

} // Zmq

extern "C" ZuExport_API Zmq::Protocol *ZmqProtocol()
{
  return new Zmq::PGM;
}

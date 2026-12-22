//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmBlock.hh>
#include <zof/ZmLock.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZtString.hh>
#include <zof/ZfCf.hh>
#include "ZmqPGM_.hh"

#include <pgm/ZmqPGMEngine.hh>

namespace Zmq {

struct PGMCf {
  using Network = ZtString<ZtStringHeapID<"Zmq.PGM.Network">>;
  Network	network;
  int		port = 0;
  int		udp = 0;
  int		window = 1024;
  int		rate = 0;
  bool		fragment = true;
};

ZfStruct(, (PGMCf, Cf),
  (network, (Required),		String),
  (port, (Required),		Int32),
  (udp, (Mutable),		Int32),
  (window, (Mutable),		Int32),
  (rate, (Mutable),		Int32),
  (fragment, (Mutable),		Bool));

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
  delete m_socket;
  if (m_addr) PGMImpl::freeAddrInfo(m_addr);
  if (m_init) {
    ZmGuard<ZmLock> guard(engine()->lock);
    engine()->instances.del(this);
    PGMImpl::shutdown();
  }
}

bool PGM::init(Hub *hub, const ZfCf::AnyNode *config, ZiMultiplex *mx)
{
  PGMCf cf;
  try {
    ZfCf::handler<PGMCf>(config).load(cf);
  } catch (const ZeException &) {
    return false;
  }
  if (!cf.network || cf.port <= 0 || cf.port > 65535 ||
      cf.udp < 0 || cf.udp > 65535 || cf.window <= 0 ||
      unsigned(cf.window) >= (UINT32_MAX / 2) - 1 || cf.rate < 0) return false;
  m_hub = hub;
  m_mx = mx;
  m_fragment = cf.fragment;
  m_udpPort = cf.udp;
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
    if (!(m_init = PGMImpl::init(nullptr))) return false;
    e->instances.push(this);
  }
  if (!PGMImpl::getAddrInfo(cf.network, nullptr, &m_addr, nullptr) ||
      m_addr->sendGroups.length() != 1 || m_addr->recvGroups.length() != 1)
    return false;
  auto &group = m_addr->sendGroups[0];
  auto socket = m_socket = PGMImpl::Socket::create(group.gsr_group.ss_family);
  socket->udp_encap_ucast_port = socket->udp_encap_mcast_port = cf.udp;
  socket->max_tpdu = 1500;
  socket->txw_sqns = socket->rxw_sqns = cf.window;
  socket->txw_max_rte = cf.rate;
  socket->is_controlled_odata = socket->is_controlled_rdata = cf.rate != 0;
  socket->spm_ambient_interval = ZmqPGM_SECS(10);
  // Fast initial loss discovery followed by ambient source announcements.
  constexpr unsigned heartbeat[] = {100000, 100000, 200000, 400000, 800000, 1600000};
  socket->heartbeat.length(sizeof(heartbeat) / sizeof(heartbeat[0]), true);
  for (unsigned i = 0; i < socket->heartbeat.length(); ++i)
    socket->heartbeat[i] = heartbeat[i];
  socket->peer_expiry = ZmqPGM_SECS(300);
  socket->spmr_expiry = ZmqPGM_MSECS(250);
  socket->nak_bo_ivl = ZmqPGM_MSECS(20);
  socket->nak_rpt_ivl = socket->nak_rdata_ivl = ZmqPGM_MSECS(100);
  socket->nak_data_retries = socket->nak_ncf_retries = 5;

  PGMImpl::SockAddr addr{};
  addr.sa_port = cf.port;
  PGMImpl::InterfaceReq iface{};
  iface.ir_interface = group.gsr_interface;
  iface.ir_address = group.gsr_addr;
  if (!addr.sa_addr.gsi.create_from_hostname(nullptr) ||
      !socket->bind_interfaces(&addr, sizeof(addr), &iface, sizeof(iface),
	&iface, sizeof(iface), nullptr) ||
      !socket->configureGroups(group, m_addr->recvGroups[0]))
    return false;
  m_datagramAllocator = mx->allocator<Zi::IOBufType::Rx, ZiIOBuf, 2048,
    ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramRx">>();
  if (m_udpPort)
    socket->wireAllocator = mx->allocator<Zi::IOBufType::TxUDP, ZiIOBuf, 2048,
      ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>(cf.window + 128);
  else
    socket->wireAllocator = mx->allocator<Zi::IOBufType::TxRaw, ZiIOBuf, 2048,
      ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>(cf.window + 128);
  return m_datagramAllocator && socket->wireAllocator;
}

bool PGM::start()
{
  m_socket->wakeRx = {this, [](PGM *p) { p->scheduleReceive(); }};
  if (!startDatagram(false) || (!m_udpPort && !startDatagram(true))) return false;
  m_socket->output = {this, [](PGM *p, const sockaddr *addr,
      socklen_t length, bool alert, ZmRef<ZiIOBuf> buf) {
    return p->output(addr, length, alert, ZuMv(buf));
  }};
  if (!m_socket->connect_group(nullptr)) return false;
  m_limit = m_socket->max_apdu;
  if (!m_fragment && !(m_mps = m_socket->max_tsdu)) return false;
  return true;
}

void PGM::activate()
{
  m_receiving = true;
  receive();
}

ZuTime PGM::deadline(int status, bool receive)
{
  auto usecs = status == PGMImpl::IOStatus::RateLimited ?
    std::max<PGMImpl::Time>(m_socket->sendDelay(receive), 1000) : m_socket->timer_expiration();
  return Zm::now(ZuTime{int64_t(usecs / 1000000), int(usecs % 1000000) * 1000});
}

void PGM::stop(Done done)
{
  m_done = ZuMv(done);
  cancel();
  m_mx->run([this] {
    m_receiving = false;
    m_mx->del(&m_rxTimer);
    m_stoppingRx = true;
    for (unsigned i = 0; i < 2; ++i)
      if (m_datagrams[i] && !m_datagramClosed[i]) m_datagrams[i]->close();
    stopRx();
  }, m_hub->rx());
}

void PGM::stopRx()
{
  for (unsigned i = 0; i < 2; ++i)
    if (m_datagrams[i] && !m_datagramClosed[i]) return;
  m_mx->run([this] { m_done(); }, m_hub->tx());
}

} // Zmq

extern "C" ZuExport_API Zmq::Protocol *ZmqProtocol()
{
  return new Zmq::PGM;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <zof/ZmBlock.hh>

#include <zof/ZfCf.hh>

#include <zof/ZiLog.hh>

#include <zof/ZmqPGMChecksum.hh>
#include <zof/ZmqPGMCxn.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMVersion.hh>
#include <zof/ZmqPGM.hh>

namespace Zmq {

ZfStruct(, (PGMCf, Cf),
  (network, (Required),		String),
  (port, (Required),		Int32),
  (udp, (Mutable),		Int32),
  (window, (Mutable),		Int32),
  (rate, (Mutable),		Int32),
  (fragment, (Mutable),		Bool));

PGM::~PGM()
{
  delete m_cxn;
  if (m_workersReserved) releaseWorkers();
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
  if (!reserveWorkers(hub, mx)) return false;
  m_workersReserved = true;
  PGMImpl::checksumInit();
  ZiLOG(Debug, "Zmq.PGM", ([](auto &s) {
    s << "OpenPGM " << PGMImpl::majorVersion << '.' << PGMImpl::minorVersion
      << '.' << PGMImpl::microVersion;
  }));
  m_datagramAllocator = mx->allocator<Zi::IOBufType::Rx, ZiIOBuf, 2048,
    ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramRx">>();
  Zi::IOBufAllocator *wire;
  if (cf.udp)
    wire = mx->allocator<Zi::IOBufType::TxUDP, ZiIOBuf, 2048,
      ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>(cf.window + 128);
  else
    wire = mx->allocator<Zi::IOBufType::TxRaw, ZiIOBuf, 2048,
      ZiIOBuf_DefltAlign, ZuStringT<"Zmq.PGM.DatagramTx">>(cf.window + 128);
  if (!m_datagramAllocator || !wire) return false;
  m_cxn = new PGMImpl::Cxn{};
  auto result = m_cxn->init(cf, hub->allocator(), wire);
  if (result.is<ZeException>()) {
    ZiLogEvent(ZuMv(result).p<ZeException>());
    return false;
  }
  return true;
}

bool PGM::start()
{
  if (!startDatagram(false) || (!m_cxn->udpPort() && !startDatagram(true))) return false;
  auto result = m_cxn->start({this, [](
    PGM *p, const ZiSockAddr &addr, bool alert, ZmRef<ZiIOBuf> buf) {
    return p->output(addr, alert, ZuMv(buf));
  }});
  if (result.is<ZeException>()) {
    ZiLogEvent(ZuMv(result).p<ZeException>());
    return false;
  }
  m_limit = m_cxn->limit();
  if (!m_fragment && !(m_mps = m_cxn->mps())) return false;
  return true;
}

void PGM::activate()
{
  m_receiving = true;
  receive();
}

ZuTime PGM::deadline(PGMImpl::Time usecs)
{
  return Zm::now(ZuTime{int64_t(usecs / PGMImpl::USPerSec),
    int(usecs % PGMImpl::USPerSec) * 1000});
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

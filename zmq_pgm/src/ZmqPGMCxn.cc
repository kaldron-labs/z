//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// PGM connection and window lifecycle.
//
// Copyright (c) 2006-2011 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#include <errno.h>
#include <stdio.h>
#include <new>

#include <zof/ZuBox.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmRandom.hh>

#include <zof/ZiIf.hh>
#include <zof/ZiLog.hh>
#include <zof/ZiPlatform.hh>

#include <zof/ZmqPGMError.hh>
#include <zof/ZmqPGMGSI.hh>
#include <zof/ZmqPGMIP.hh>
#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMTime.hh>
#include <zof/ZmqPGMTxWindow.hh>
#include <zof/ZmqPGMFixed.hh>
#include <zof/ZmqPGMCxn.hh>
#include <zof/ZmqPGMRx.hh>

namespace Zmq::PGMImpl {

unsigned Cxn::pktOffset(bool fragment) const
{
  unsigned size = sizeof(Header) + sizeof(Data);
  if (fragment || m_usePgmcc) size += sizeof(OptLength) + sizeof(OptHeader);
  if (fragment) size += sizeof(OptFragment);
  if (m_usePgmcc)
    size += m_family == AF_INET6 ? sizeof(Opt6PgmccData) : sizeof(OptPgmccData);
  return size;
}

Cxn::~Cxn()
{
  while (auto *peer = m_peers.headPtr())
    unlinkPeer(peer);
  m_peerIndex = nullptr;
}

Time Cxn::sendDelay(bool receive)
{
  auto bytes = receive ? m_rxBlockedBytes : m_txBlockedBytes;
  auto delay = std::max<Time>(m_rateControl.remaining(bytes), USPerMS);
  if (!receive)
    delay = std::max(delay, m_odataRateControl.remaining(bytes));
  else if (m_rxRepairBlocked)
    delay = std::max(delay, m_rdataRateControl.remaining(bytes));
  return delay;
}

InitResult Cxn::init(
  const PGMCf &cf, Zi::IOBufAllocator *app, Zi::IOBufAllocator *wire)
{
  if (m_isBound)
    return ZeEXCEPT(Error, "Zmq.PGM", "Connection cannot bind in its current state");

  ZiIP local, destination;
  if (!ZiIf::mreq(cf.network, m_membership, local, destination, "239.192.0.1", "ff08::1"))
    return ZeEXCEPT(Error, "Zmq.PGM", "Cannot resolve multicast network");
  m_localAddr.init(local, 0);
  m_txGroup.init(destination, cf.udp);
  if (local.v6() && IN6_IS_ADDR_LINKLOCAL(&local.in6Addr()))
    m_localAddr.sin6().sin6_scope_id = m_membership.ifIndex();
  m_appAllocator = app;
  m_wireAllocator = wire;
  m_windowSize = cf.window;
  m_isControlledOdata = m_isControlledRdata = cf.rate != 0;

  m_family = m_txGroup.sa()->sa_family;
  m_ackerNla = m_family == AF_INET6 ? ZiIP{in6_addr{}} : ZiIP{in_addr{}};
  m_canSendData = m_canSendNak = m_canRecvData = true;
  m_isNonblocking = true;
  Zi::Name name{Zi::hostname()};
  if (!name)
    return ZeEXCEPT(Error, "Zmq.PGM", ([e = ZeLastError](auto &s) {
      s << "Cannot read hostname " << e;
    }));
  m_tsi.gsi = GSI::fromData(name);
  m_dport = cf.port;

  if (!m_tsi.sport) {
    do {
      m_tsi.sport = ZmRand::randInt(UINT16_MAX - 1);
    } while (m_tsi.sport == m_dport);
  }

  // PGM Children support of POLLs requires 32-bit random node identifier RAND_NODE_ID
  if (m_canRecvData) {
    m_randNodeId = ZmRand::randInt();
  }

  // determine IP header size for rate regulation engine & stats
  m_ipHeaderLen = (AF_INET == m_family) ? sizeof(IPv4Header) : sizeof(IPv6Header);
  ZiLOG(Debug, "Zmq.PGM", ([iphdr_len = m_ipHeaderLen](auto &s) {
    s << "Assuming IP header size of " << iphdr_len << " bytes";
  }));

  if (udpPort()) {
    const size_t udphdr_len = sizeof(UDPHeader);
    ZiLOG(Debug, "Zmq.PGM", ([udphdr_len](auto &s) {
      s << "Assuming UDP header size of " << udphdr_len << " bytes";
    }));
    m_ipHeaderLen += udphdr_len;
  }

  const auto capacity = wireCapacity();
  const auto fragmentHeader = pktOffset(true);
  if (capacity <= fragmentHeader)
    return ZeEXCEPT(Error, "Zmq.PGM", "Transmit buffer too small for PGM headers");
  m_maxTSDU = capacity - pktOffset(false);
  m_maxFragment = capacity - fragmentHeader;
  const unsigned fragments = std::min(MaxFragments, m_windowSize);
  m_maxAPDU = std::min(MaxAPDU, fragments * m_maxFragment);

  if (m_canSendData) {
    ZiLOG(Debug, "Zmq.PGM", "Create transmit window.");
    m_window.init(m_tsi.gsi, m_appAllocator, m_windowSize,
      m_useOndemandParity || m_useProactiveParity, m_rsN, m_rsK);
  }

  // create peer list
  if (m_canRecvData)
    m_peerIndex = new PeerIndex{};

  if (m_canSendData) {
    // setup rate control
    if (cf.rate > 0) {
      ZiLOG(Debug, "Zmq.PGM", ([rate = cf.rate](auto &s) {
	s << "Setting rate regulation to " << rate << " bytes per second.";
      }));
      m_rateControl.configure(cf.rate, m_ipHeaderLen, MaxTPDU);
      m_isControlledSpm = true; // must always be set
    } else
      m_isControlledSpm = false;

    if (m_odataMaxRte > 0) {
      ZiLOG(Debug, "Zmq.PGM", ([odata_max_rte = m_odataMaxRte](auto &s) {
	s << "Setting ODATA rate regulation to " << odata_max_rte << " bytes per second.";
      }));
      m_odataRateControl.configure(m_odataMaxRte, m_ipHeaderLen, MaxTPDU);
      m_isControlledOdata = true;
    }
    if (m_rdataMaxRte > 0) {
      ZiLOG(Debug, "Zmq.PGM", ([rdata_max_rte = m_rdataMaxRte](auto &s) {
	s << "Setting RDATA rate regulation to " << rdata_max_rte << " bytes per second.";
      }));
      m_rdataRateControl.configure(m_rdataMaxRte, m_ipHeaderLen, MaxTPDU);
      m_isControlledRdata = true;
    }
  }

  // bind complete
  m_isBound = true;

  ZiLOG(Debug, "Zmq.PGM", "PGM connection initialized.");
  return {};
}

StartResult Cxn::start(Output output)
{
  if (m_isConnected || !m_isBound)
    return ZeEXCEPT(Error, "Zmq.PGM", "Connection cannot start in its current state");
  m_output = ZuMv(output);
  if (m_canSendData) {
    // announce new cxn by sending out SPMs
    if (!send_spm(Option::SYN) || !send_spm(Option::SYN) || !send_spm(Option::SYN)) {
      return ZeEXCEPT(Error, "Zmq.PGM", ([e = ZeLastError](auto &s) {
	s << "Sending SPM broadcast " << ErrorCode::name(errorFromErrno(e.errNo()))
	  << ' ' << e;
      }));
    }

    m_nextPoll = m_nextAmbientSpm = monotonicUS() + SpmAmbient;

    // start PGMCC with one token
    m_tokens = m_cwndSize = fp8(1);

    // slow start threshold
    m_ssthresh = fp8(4);

    // ACK timeout, should be greater than first SPM heartbeat interval in order to be scheduled
    // correctly
    m_ackExpiryIvl = fromSecs(3);

    // start full history
    m_ackBitmap = 0xffffffff;
  } else {
    ZmAssert(m_canRecvData);
    m_nextPoll = monotonicUS() + fromSecs(30);
  }

  m_isConnected = true;

  ZiLOG(Debug, "Zmq.PGM", "PGM connection started.");
  return {};
}

ZtEnumImplNS(IOStatus);
ZtEnumImplNS(TxCounter);

} // namespace Zmq::PGMImpl

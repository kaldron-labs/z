//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// network send wrapper.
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

#include <zof/ZmAssert.hh>

#include <zof/ZmqPGMPacket.hh>
#include <zof/ZmqPGMPacketState.hh>
#include <zof/ZmqPGMRateControl.hh>
#include <zof/ZmqPGMCxn.hh>

namespace Zmq::PGMImpl {

unsigned Cxn::wireCapacity() const
{
  auto headers = m_ipHeaderLen + routerAlertBytes();
  if (headers >= MaxTPDU) return 0;
  return std::min<unsigned>(MaxTPDU - headers, m_wireAllocator->capacity());
}

unsigned Cxn::routerAlertBytes() const { return udpPort() ? 0 : m_family == AF_INET6 ? 8 : 4; }

ZmRef<ZiIOBuf> Cxn::wireBuffer(unsigned length)
{
  if (length > m_wireAllocator->capacity()) return {};
  return m_wireAllocator->allocBuf();
}

PacketState *Cxn::allocateOriginal()
{
  auto backing = wireBuffer(wireCapacity());
  if (!backing)
    return nullptr;
  m_original = PacketState{};
  m_original.bind(ZuMv(backing));
  return &m_original;
}

// Rate-regulated submission to the selected Zi endpoint.
//
// on success, returns number of bytes sent.  on error, -1 is returned, and
// errno set appropriately.

ssize_t Cxn::send_packet(
  bool use_rate_limit, Rate *minor_rate_control, bool use_router_alert, size_t len,
  const ZiSockAddr &to, ZmRef<ZiIOBuf> backing)
{
  ZmAssert(NULL != this);
  ZmAssert(backing);
  ZmAssert(len > 0);
  ZmAssert(to);
  const auto header = reinterpret_cast<const Header *>(backing->data());
  bool original = header->type == PacketType::ODATA;
  if (original && m_awaitingOriginal) {
    auto result = m_output(ZiSockAddr{}, false, ZmRef<ZiIOBuf>{});
    m_awaitingOriginal = result < 0 && errno == EAGAIN;
    return result;
  }
  if (use_rate_limit) {
    if (NULL == minor_rate_control) {
      if (!m_rateControl.check(len, m_isNonblocking)) {
	errno = ENOBUFS;
	return -1;
      }
    } else {
      if (!m_rateControl.check(*minor_rate_control, len, m_isNonblocking)) {
	errno = ENOBUFS;
	return -1;
      }
    }
  }

  backing->length = len;
  auto result = m_output(to, use_router_alert, ZuMv(backing));
  if (original)
    m_awaitingOriginal = result < 0 && errno == EAGAIN;
  return result;
}

} // namespace Zmq::PGMImpl

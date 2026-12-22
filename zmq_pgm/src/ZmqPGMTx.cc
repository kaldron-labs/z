//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZmqPGM_.hh"

namespace Zmq {

Outcome::T PGM::send(Batch_ &batch)
{
  ZmAssert(m_mx->invoked(m_hub->tx()));
  if (m_originalResult < 0) return Outcome::Unknown;
  if (!m_sending && (batch.bytes > unsigned(m_limit) ||
      (!m_fragment && (batch.bytes > unsigned(m_mps) || batch.bufs.count_() != 1))))
    return Outcome::NotSent;
  m_sending = true;
  size_t bytes = 0;
  int status = m_fragment ?
    m_socket->sendPublication(batch.bufs, batch.bytes, &bytes) :
    m_socket->send(batch.bufs.headPtr()->span().data(), batch.bytes, &bytes);
  if (m_originalResult < 0) return Outcome::Unknown;
  switch (status) {
    case PGMImpl::IOStatus::Normal:
      m_sending = false;
      return bytes == batch.bytes ? Outcome::Accepted : Outcome::Unknown;
    case PGMImpl::IOStatus::WouldBlock:
      return Outcome::Pending;
    case PGMImpl::IOStatus::RateLimited:
    case PGMImpl::IOStatus::TimerPending:
      m_mx->add(&m_txTimer, deadline(status, false), ZmScheduler::Update,
	[this](auto &&arm) { return arm([this] { retry(); }); }, m_hub->tx());
      return Outcome::Pending;
    default:
      return Outcome::Unknown;
  }
}

void PGM::retry()
{
  if (m_sending) m_hub->resume();
}

void PGM::cancel()
{
  m_sending = false;
  m_mx->del(&m_txTimer);
}

} // Zmq

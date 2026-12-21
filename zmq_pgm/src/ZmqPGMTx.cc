//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZmqPGM_.hh"

namespace Zmq {

Outcome::T PGM::send(Batch_ &batch)
{
  ZmAssert(m_tx.invoked());
  if (!m_count) {
    if (batch.bytes > unsigned(m_limit)) return Outcome::NotSent;
    if (batch.bufs.count_() > PGM_MAX_FRAGMENTS) {
      auto storage = m_hub->alloc();
      storage->alloc(batch.bytes);
      while (auto buf = batch.bufs.shift()) storage->append(buf->span());
      batch.bufs.pushNode(ZuMv(storage));
    }
    auto i = batch.bufs.citer();
    while (auto buf = i())
      m_vector[m_count++] = {buf->span().data(), buf->length};
  }
  size_t bytes = 0;
  int status = pgm_sendv(m_socket, m_vector, m_count, true, &bytes);
  switch (status) {
    case PGM_IO_STATUS_NORMAL:
      m_count = 0;
      return bytes == batch.bytes ? Outcome::Accepted : Outcome::Unknown;
    case PGM_IO_STATUS_WOULD_BLOCK:
      m_writable = true;
      return Outcome::Pending;
    case PGM_IO_STATUS_RATE_LIMITED:
    case PGM_IO_STATUS_TIMER_PENDING:
      m_mx->add(&m_txTimer, deadline(status), ZmScheduler::Update,
	[this](auto &&arm) { return arm([this] { retry(); }); }, m_hub->tx());
      return Outcome::Pending;
    default:
      return Outcome::Unknown;
  }
}

void PGM::retry()
{
  m_writable = false;
  if (m_count) m_hub->resume();
}

void PGM::cancel()
{
  m_writable = false;
  m_count = 0;
  m_mx->del(&m_txTimer);
}

} // Zmq

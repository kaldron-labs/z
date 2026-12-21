//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "ZmqPGM_.hh"

namespace Zmq {

void PGM::receive()
{
  ZmAssert(m_mx->invoked(m_hub->rx()));
  if (!m_receiving) return;
  m_mx->del(&m_rxTimer);
  for (unsigned turn = 0; turn < ZiMxParams::RxQuantum; ++turn) {
    pgm_msgv_t msg{};
    size_t bytes = 0;
    int status = pgm_recvmsgv(m_socket, &msg, 1, MSG_ERRQUEUE, &bytes, nullptr);
    if (status == PGM_IO_STATUS_NORMAL || status == PGM_IO_STATUS_RESET) {
      uint64_t source;
      memcpy(&source, &msg.msgv_skb[0]->tsi, sizeof(source));
      if (status == PGM_IO_STATUS_RESET) {
	pgm_free_skb(msg.msgv_skb[0]);
	m_hub->interrupt(source);
	continue;
      }
      auto buf = m_hub->alloc();
      buf->alloc(bytes);
      for (unsigned i = 0; i < msg.msgv_len; ++i) {
	auto skb = msg.msgv_skb[i];
	buf->append(static_cast<const uint8_t *>(skb->data), skb->len);
      }
      m_hub->receive(source, ZuMv(buf));
      continue;
    }
    if (status == PGM_IO_STATUS_TIMER_PENDING ||
	status == PGM_IO_STATUS_RATE_LIMITED)
      m_mx->add(&m_rxTimer, deadline(status), ZmScheduler::Update,
	[this](auto &&arm) { return arm([this] { receive(); }); }, m_hub->rx());
    return;
  }
  m_mx->run([this] { receive(); }, m_hub->rx());
}

} // Zmq

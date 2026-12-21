//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// OpenPGM worker state

#ifndef ZmqPGM__HH
#define ZmqPGM__HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#define restrict __restrict__
#include <pgm/pgm.h>
#undef restrict

#include <zof/ZiEventLoop.hh>
#include <zof/Zmq.hh>
#include "ZmqPGM.hh"

namespace Zmq {

class PGM : public ZmHeap<PGM>, public Protocol {
friend inline ZuStringT<"Zmq.PGM"> ZmHeapID(PGM *);

public:
  ~PGM() override;
  bool init(Hub *, const ProtocolCf *, ZiMultiplex *) override;
  bool start() override;
  void activate() override;
  void stop(Done) override;
  unsigned limit() const override { return m_limit; }
  Outcome::T send(Batch_ &) override;
  void cancel() override;

private:
  template <typename T> bool set(int option, const T &value) {
    return pgm_setsockopt(m_socket, IPPROTO_PGM, option, &value, sizeof(value));
  }
  template <typename T> bool get(int option, T &value) {
    socklen_t size = sizeof(value);
    return pgm_getsockopt(m_socket, IPPROTO_PGM, option, &value, &size);
  }
  bool watch();
  void receive();
  void retry();
  void stopTx();
  ZuTime deadline(int);

  Hub				*m_hub = nullptr;
  ZiMultiplex			*m_mx = nullptr;
  pgm_sock_t			*m_socket = nullptr;
  pgm_addrinfo_t		*m_addr = nullptr;
  int				m_limit = 0;
  bool				m_init = false;

  alignas(64) ZiEventLoop	m_rx;
  ZmScheduler::Timer		m_rxTimer;
  bool				m_receiving = false;
  bool				m_rxUp = false;

  alignas(64) ZiEventLoop	m_tx;
  ZmScheduler::Timer		m_txTimer;
  pgm_iovec			m_vector[PGM_MAX_FRAGMENTS];
  Done				m_done;
  unsigned			m_count = 0;
  bool				m_txUp = false;
  bool				m_writable = false;
};

} // Zmq

#endif

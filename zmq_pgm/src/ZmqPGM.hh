//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// SPDX-License-Identifier: LGPL-2.1-or-later

// OpenPGM worker state

#ifndef ZmqPGM_HH
#define ZmqPGM_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/Zmq.hh>

#include <zof/ZmqPGMCxn.hh>
#include <zof/ZmqPGMTime.hh>

namespace Zmq {

class PGM : public ZmHeap<PGM>, public Protocol {
friend inline ZuStringT<"Zmq.PGM"> ZmHeapID(PGM *);

public:
  ~PGM() override;
  bool init(Hub *, const ZfCf::AnyNode *, ZiMultiplex *) override;
  bool start() override;
  void activate() override;
  void stop(Done) override;
  unsigned limit() const override { return m_limit; }
  unsigned mps() override { return m_mps; }
  Outcome::T send(Batch_ &) override;
  void cancel() override;

private:
  class DatagramRx;
  bool startDatagram(bool alert);
  void datagramReady(bool);
  void datagram(ZiRxContext &);
  void datagramClosed(bool alert);
  ssize_t output(const ZiSockAddr &, bool alert, ZmRef<ZiIOBuf>);
  void scheduleReceive();
  void stopRx();
  void receive();
  void retry();
  static ZuTime deadline(PGMImpl::Time usecs);

  Hub					*m_hub = nullptr;
  ZiMultiplex				*m_mx = nullptr;
  PGMImpl::Cxn				*m_cxn = nullptr;
  int					m_limit = 0;
  int					m_mps = 0;
  bool					m_fragment = true;
  bool					m_workersReserved = false;
  Zi::IOBufAllocator			*m_datagramAllocator = nullptr;
  ZmRef<ZiConnection>			m_datagrams[2];
  ZmFn<void(bool)>			m_datagramReady;

  alignas(Zm::CacheLineSize)
  ZmAtomic<unsigned>			m_postedDatagrams;
  ZmAtomic<unsigned>			m_receiveScheduled;

  alignas(Zm::CacheLineSize)
  ZmScheduler::Timer			m_rxTimer;
  bool					m_datagramClosed[2]{};
  bool					m_stoppingRx = false;
  bool					m_receiving = false;

  alignas(Zm::CacheLineSize)
  ZmScheduler::Timer			m_txTimer;
  Done					m_done;
  bool					m_sending = false;
  int					m_originalResult = 0;
};

} // Zmq

#endif /* ZmqPGM_HH */

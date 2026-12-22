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

#include <impl/ZmqPGMSocket_.hh>
#undef ZmqPGM_TR

#include <zof/Zmq.hh>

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
  ssize_t output(const sockaddr *, socklen_t, bool alert, ZmRef<ZiIOBuf>);
  void scheduleReceive();
  void stopRx();
  void receive();
  void retry();
  ZuTime deadline(int status, bool receive);

  Hub					*m_hub = nullptr;
  ZiMultiplex				*m_mx = nullptr;
  PGMImpl::Socket			*m_socket = nullptr;
  PGMImpl::AddrInfo			*m_addr = nullptr;
  int					m_limit = 0;
  int					m_mps = 0;
  bool					m_fragment = true;
  bool					m_init = false;
  uint16_t				m_udpPort = 0;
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

#endif

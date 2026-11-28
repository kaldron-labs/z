//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Solarflare packet interface and owner handoff.

#ifndef ZpktSfNif_HH
#define ZpktSfNif_HH

#ifndef ZpktLib_HH
#include <zlib/ZpktLib.hh>
#endif

#include <zlib/ZmLock.hh>

#include "ZpktSfCf.hh"
#include "ZpktSfLoop.hh"
#include "ZpktSfQueue.hh"

namespace Zpkt::Sf {

struct OpenedPort {
  ef_pd			pd{};
  ef_driver_handle	driver = -1;
  int			ingress = -1;
};

class Nif final : public ZmNHeap<Nif>, public Zpkt::Nif {
friend inline ZuStringT<"Zpkt.Sf.Nif"> ZmNHeapID(Nif *);

public:
  using ZmNHeap<Nif>::operator new;
  using ZmNHeap<Nif>::operator delete;
  using Result = PoolSet::Result;

  Nif(ZiMultiplex *, const NifCf &, const NifInfo &, OpenedPort);
  ~Nif() override;
  static OpenedPort openPort(ZuCSpan, const NifCf &, const NifInfo &);

  ZmRef<Zi::IOBufPool> bufPool(
    Zi::IOBufType::T, unsigned, unsigned, unsigned, unsigned, unsigned) override;
  void reserveTxPools(ZuSpan<Zi::IOBufPool *const>) override;
  Result alloc(Zi::IOBufPool *, const Zi::IOBufPoolList &) override;
  bool allocated() const override { return m_pools.allocated(); }
  bool ready() const override { return uint64_t(m_gate) & Ready; }
  void final() override;

  void rx() override;
  void wake() override;
  Zu::IO::Result txReady(uint8_t *) const override;
  Zu::IO::Result send(uint8_t *, unsigned) override;
  unsigned send(ZuSpan<const TxPacket>) override;
  unsigned pollTx() override;
  void status() override;
  unsigned allQueues(Ztc::QueueMgr::AllFn) const override;

private:
  enum { RxBurst = 32, Ready = 1, FinishWaiting = 2, Writer = 4 };
  static constexpr uint64_t RunStep = uint64_t(1) << 32;
  static constexpr uint64_t RunMask = ~(RunStep - 1);
  static constexpr uint64_t WriterMask = uint64_t(UINT32_MAX) & ~(uint64_t(Writer) - 1);

  void start_() override;
  void stop_() override;
  void finishStop();
  void drainRun(StartFn);
  bool retryStop(StartFn &) override;
  void fail(int);
  unsigned drainTx(unsigned limit = MaxTxBatch);
  int activate();
  void signal();
  void returned();
  void releaseWriter();
  bool admitWriter();
  unsigned receive();
  Slot *txSlot(uint8_t *) const;
  Slot *txSlot(uint8_t *, unsigned length) const;
  void sent(unsigned count, uint64_t bytes);

  NifCf			m_config;
  PoolSet		m_pools;
  PoolSet::PoolRefs	m_reserves;
  Loop			m_loop;
  Queue			m_queue;
  ef_pd			m_pd{};
  ef_driver_handle	m_driver = -1;
  int			m_ingressFD = -1;
  bool			m_physical = false, m_pdOpen = false;
  bool			m_cleanup = false, m_runningCallbacks = false;
  bool			m_stopOK = false;
  bool			m_txDma = false;
  bool			m_finalizing = false;
  StopFn		m_pendingStopped;
  mutable ZmLock	m_observe;
  const char		*m_rxMode = "unallocated", *m_txMode = "unallocated";
  ZmAtomic<unsigned>	m_waitMode{0};
  ZmAtomic<unsigned>	m_refillArmed{0};
  ZmAtomic<int>		m_serviceError{0};
  ZmAtomic<unsigned>	m_steering{0};
  ZmAtomic<unsigned>	m_rxDepth{0}, m_txDepth{0};
  ZmAtomic<unsigned>	m_starved{0}, m_badFrames{0}, m_unresolved{0};
  alignas(Zm::CacheLineSize) ZmAtomic<uint64_t> m_rxPackets{0}, m_rxBytes{0}, m_discards{0};
  RxFrame		m_rxFrames[RxBurst];
  unsigned		m_rxPos = 0, m_rxEnd = 0;
  alignas(Zm::CacheLineSize) ZmAtomic<uint64_t> m_txPackets{0}, m_txBytes{0};
  ZmAtomic<uint64_t>	m_txRetired{0}, m_txRetiredBytes{0};
  ZmAtomic<unsigned>	m_txPending{0};
  ZuTime		m_txStopDeadline{};
  alignas(Zm::CacheLineSize) ZmAtomic<uint64_t> m_gate{0};
};

} // namespace Zpkt::Sf
#endif /* ZpktSfNif_HH */

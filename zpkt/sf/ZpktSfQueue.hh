//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Service state for the separate Solarflare receive and transmit VIs.

#ifndef ZpktSfQueue_HH
#define ZpktSfQueue_HH

#ifndef ZpktLib_HH
#include <zof/ZpktLib.hh>
#endif

#include <etherfabric/vi.h>

#include <zof/Zpkt.hh>

#include "ZpktSfPool.hh"

namespace Zpkt::Sf {

struct NifCf;
using ViFlags = decltype(EF_VI_FLAGS_DEFAULT);

class Queue {
public:
  int open(ef_pd &, ef_driver_handle, const NifCf &, unsigned frame);
  int close();
  bool opened() const { return m_rx.opened && m_tx.opened; }
  bool cleanupPending() const { return m_cleanup; }
  DmaConfig dma() const;
  int prepare(BufPool &, unsigned txCapacity);
  int steer(bool wakeups);
  int unsteer();
  bool steered() const { return m_steered; }

  int refill(BufPool &);
  bool refillReady(const BufPool &) const;
  unsigned rxPosted() const { return m_rxPublished; }
  bool rxLow() const {
    return m_rxMode != RefCopy && (m_rxPublished < m_group || m_rxPublished <= (m_rxDepth>>1));
  }
  bool rxPending() const { return m_rxPos != m_rxEnd; }
  int receive(BufPool &, ZuSpan<RxFrame>, int &);
  int flushRx(BufPool *);
  int arm();
  int fd() const { return m_irq ? m_rx.driver : -1; }

  struct SendResult {
    bool	accepted;
    int		error;
  };
  SendResult send(Slot *, uint8_t *, unsigned);
  bool dmaTx() const { return m_txMode == Dma; }
  int stageTx(Slot *, uint8_t *, unsigned);
  void pushTx() { ef_vi_transmit_push(&m_tx.vi); }
  int retire(ZuSpan<Completion>, int &);
  int flushTx(unsigned &unresolved);

  unsigned rxDepth() const { return m_rxDepth; }
  unsigned txDepth() const { return m_txDepth; }
  unsigned rxDropped() const { return m_rxDropped; }
  unsigned rxStarved() const { return m_rxStarved; }
  bool zeroCopy() const { return m_rxMode == Posted && m_txMode == Dma; }
  const char *rxMode() const;
  const char *txMode() const;

private:
  enum { Posted, SDKCopy, RefCopy };
  enum { Dma, CTPIO, CompatCTPIO };
  enum { Batch = 32 };
  enum { NoID = -1 };

  struct Vi {
    ef_vi		vi{};
    ef_driver_handle	driver = -1;
    bool		opened = false, flushed = false;

    int open(ef_pd &, ef_driver_handle, int rx, int tx, ViFlags);
    int flush();
    int close();
  };
  struct Ledger {
    Slot	*slot = nullptr;
    unsigned	length = 0;
    bool	unresolved = false;
    ef_request_id next = NoID;
  };

  int prepareRx(BufPool &);
  int receiveEvent(BufPool &, const ef_event &, RxFrame &);
  bool takePosted(BufPool &, ef_request_id, RxFrame &);
  bool complete(ef_request_id, Completion &);
  void holdTx(ef_request_id, Slot *, unsigned);
  void freeTx(ef_request_id);

  ef_pd		*m_pd = nullptr;
  ef_driver_handle	m_pdDriver = -1;
  Vi			m_rx, m_tx;
  ef_filter_cookie	m_cookie{};
  bool			m_steered = false, m_cleanup = false, m_irq = false;
  unsigned		m_rxMode = Posted, m_txMode = Dma;
  unsigned		m_rxDepth = 0, m_txDepth = 0, m_frame = 0;
  unsigned		m_prefix = 0, m_extent = 0, m_group = 1;

  ZtArray<uint8_t, ZtArrayHeapID<"Zpkt.Sf.Posted">> m_posted;
  ef_event		m_rxEvents[Batch];
  unsigned		m_rxPos = 0, m_rxEnd = 0, m_rxStaged = 0, m_rxPublished = 0;
  unsigned		m_rxDropped = 0, m_rxStarved = 0;

  ZtArray<Ledger, ZtArrayHeapID<"Zpkt.Sf.Ledger">> m_ledger;
  ef_event		m_txEvents[Batch];
  ef_request_id		m_txIDs[EF_VI_TRANSMIT_BATCH];
  unsigned		m_txPos = 0, m_txEnd = 0, m_txIDPos = 0, m_txIDEnd = 0;
  unsigned		m_txPending = 0;
  ef_request_id		m_txFree = NoID;
};

} // namespace Zpkt::Sf
#endif /* ZpktSfQueue_HH */

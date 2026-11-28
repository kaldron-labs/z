//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Physical raw packet queues and work request ownership.

#ifndef ZpktMlxQueue_HH
#define ZpktMlxQueue_HH

#ifndef ZpktLib_HH
#include <zlib/ZpktLib.hh>
#endif

#include <zlib/ZuSpan.hh>
#include <zlib/ZtArray.hh>

#include "ZpktMlxPool.hh"

namespace Zpkt::Mlx {

class Queue {
public:
  int start(ibv_pd *, unsigned port, unsigned rxDepth, unsigned txDepth);
  int steer(unsigned port);
  int unsteer();
  int close(); // both service owners quiesced
  bool open() const { return m_channel; }
  bool steered() const { return m_flow; }
  bool udpChksumOffload() const { return m_udpChksumOffload; }

  int refill(BufPool &); // Rx owner
  unsigned rxPosted() const { return m_rx.pending(); }
  int receive(RxFrame *, unsigned, int &error);
  int arm();
  int ack();
  int fd() const { return m_channel->fd; }

  int send(Slot *, const uint8_t *, unsigned); // Tx owner
  bool stageTx(Slot *, const uint8_t *, unsigned);
  int pushTx();
  int retire(Completion *, unsigned, int &error);
  unsigned txPending() const { return unsigned(m_txPosted - m_txRetired); }

private:
  struct Work {
    Completion	frame;
    unsigned	next;
  };

  class WorkSet {
  public:
    void init(unsigned);
    unsigned next() const { return m_head; }
    void add(Completion);
    Completion take(uint64_t);
    void reclaim(unsigned lease);
    unsigned pending() const { return m_pending; }

  private:
    ZtArray<Work, ZtArrayHeapID<"Zpkt.Mlx.Work">> m_work;
    unsigned	m_head = 0, m_pending = 0;
  };

  void emitTx(bool signalled);
  Completion takeTx();

  ibv_comp_channel	*m_channel = nullptr;
  ibv_cq		*m_rxCQ = nullptr, *m_txCQ = nullptr;
  ibv_qp		*m_qp = nullptr;
  ibv_qp_ex		*m_txQP = nullptr;
  ibv_flow		*m_flow = nullptr;
  bool			m_rxArmed = false;
  bool			m_udpChksumOffload = false;
  alignas(Zm::CacheLineSize) WorkSet m_rx;
  alignas(Zm::CacheLineSize)
    ZtArray<Completion, ZtArrayHeapID<"Zpkt.Mlx.TxWork">> m_txWork;
  uint64_t		m_txPosted = 0, m_txCompleted = 0, m_txRetired = 0;
  unsigned		m_txHead = 0, m_txTail = 0, m_txBegin = 0;
  unsigned		m_txStaged = 0, m_txLast = 0;
  const uint8_t		*m_txData = nullptr;
  bool			m_txFault = false;
};

} // namespace Zpkt::Mlx
#endif /* ZpktMlxQueue_HH */

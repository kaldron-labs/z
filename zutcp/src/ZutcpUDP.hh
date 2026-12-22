//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZutcpUDP_HH
#define ZutcpUDP_HH

#ifndef ZutcpUDPPathCacheSize
#define ZutcpUDPPathCacheSize 8
#endif

#ifndef ZutcpUDPRouteRxBudget
#define ZutcpUDPRouteRxBudget 16
#endif

#ifndef ZutcpUDPMcastMatchMax
// Inline snapshot of multicast recipients on the Rx stack.
#define ZutcpUDPMcastMatchMax 64
#endif

#include <zof/ZuAssert.hh>

#include <zof/ZmScheduler.hh>

#include <zof/Zutcp.hh>

ZuAssert(ZutcpUDPPathCacheSize >= 2);
ZuAssert(ZutcpUDPRouteRxBudget > 0);
ZuAssert(ZutcpUDPMcastMatchMax > 0 && ZutcpUDPMcastMatchMax < 65535);

namespace Zutcp {

class MxPlugin::DatagramCxn :
  public ZmHeap<DatagramCxn>, public Cxn, public DatagramBindings::Node {
friend class ZutcpTest::MxPlugin;
friend inline ZuStringT<"Zutcp.UDP.Cxn"> ZmHeapID(DatagramCxn *);

public:
  using ZmHeap<DatagramCxn>::operator new;
  using ZmHeap<DatagramCxn>::operator delete;
  using State = DatagramCxn;

  DatagramCxn(MxPlugin *, const ZiCxnInfo &, IPPath);
  ~DatagramCxn() override;

  const ZiCxnInfo &info() const { return m_info; }
  ZuUnion<void, ZeException> join();
  bool accepts(ZiIP, const ZiSockAddr &) const;
  ZiIOBuf *rxBuf() const;
  bool receive(
    uint8_t *, unsigned, unsigned,
    const ZiSockAddr &src, const ZiSockAddr &dst, uint8_t, ZiRxBurst *);
  void receiveCopy(
    ZuBSpan frame, ZuBSpan data,
    const ZiSockAddr &src, const ZiSockAddr &dst, uint8_t tos, ZiRxBurst *burst);
  void send(ZiConnection *);
  void close(bool);
  void cancelTx();
  void resumeTx(int) override;

  void abortRx() override { close(false); }
  ClosedTupleKey closedKeyRx() const override { return {}; }
  bool established() const override { return mxCxn && !retiring; }
  void recvMx() { } // Datagram input delivers directly into the currently armed context
  void releaseCxnRx();

private:
  ZiSockAddr destination(const ZiTxContext &) const;
  const IPPath *findPath(const ZiIP &, uint64_t);
  void sendNext(ZiConnection *);
  void routed(
    ZiConnection *, ZiIOBuf *, const ZiSockAddr &, uint64_t, ZuUnion<IPPath, ZeException>);
  bool sendingTx() const { return m_sending; }
  bool parkedTx() const { return m_parked; }
  void backoff(ZuTime deadline);
  bool cancelRetry();
  void retryTx();
  bool sendPath(ZiConnection *, const ZiSockAddr &, const IPPath &);
  int submit(const ZiTxContext &, const ZiSockAddr &, const IPPath &);
  void sent(ZiConnection *, int);

  using Timer = ZmScheduler::Timer;

  MxPlugin	*m_owner;
  ZiCxnInfo	m_info;
  int		m_membershipFD = -1; // multicast control only
  // Tx owner. The common same-peer lookup reads only the current slot.
  enum { NPaths = ZutcpUDPPathCacheSize };
  alignas(Zm::CacheLineSize)
  uint64_t	m_generation = 0;
  unsigned	m_pathIndex = 0, m_pathCount = 0, m_nextPath = 0;
  ZmRef<ZiIOBuf>	m_txCopy; // offset ranges without usable in-place header space
  bool		m_sending = false;
  ZiIOBuf	*m_parked = nullptr; // borrowed from the active Tx context
  Timer		m_retryTimer;
  IPPath	m_paths[NPaths];
};

} // Zutcp

#endif /* ZutcpUDP_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <limits.h>
#include <string.h>

#include <etherfabric/capabilities.h>
#include <etherfabric/efct_vi.h>

#include <zlib/ZmAssert.hh>

#include "ZpktSfCf.hh"
#include "ZpktSfQueue.hh"

namespace Zpkt::Sf {

int Queue::Vi::open(ef_pd &pd, ef_driver_handle pdDriver, int rx, int tx, ViFlags flags)
{
  if (int rc = ef_driver_open(&driver); rc < 0) {
    driver = -1;
    return -rc;
  }
  int rc = ef_vi_alloc_from_pd(&vi, driver, &pd, pdDriver, -1, rx, tx, nullptr, driver, flags);
  if (rc < 0) {
    close();
    return -rc;
  }
  opened = true;
  flushed = false;
  return 0;
}

int Queue::Vi::flush()
{
  if (!opened || flushed) return 0;
  if (int rc = ef_vi_flush(&vi, driver); rc < 0) return -rc;
  flushed = true;
  return 0;
}

int Queue::Vi::close()
{
  if (opened) {
    if (int rc = ef_vi_free(&vi, driver); rc < 0) return -rc;
    opened = false;
    vi = {};
  }
  if (driver < 0) return 0;
  int rc = ef_driver_close(driver);
  driver = -1;
  return rc < 0 ? -rc : 0;
}

static int capability(ef_pd &pd, ef_driver_handle driver, ef_vi_capability cap, bool &enabled)
{
  unsigned long value = 0;
  int rc = ef_pd_capabilities_get(driver, &pd, driver, cap, &value);
  if (rc < 0 && rc != -EOPNOTSUPP && rc != -ENOSYS) return -rc;
  enabled = rc >= 0 && value;
  return 0;
}

int Queue::open(ef_pd &pd, ef_driver_handle driver, const NifCf &cf, unsigned frame)
{
  if (m_rx.opened || m_tx.opened || m_cleanup) return EBUSY;
  bool ref, ctpioOnly;
  if (int rc = capability(pd, driver, EF_VI_CAP_RX_REF, ref)) return rc;
  if (int rc = capability(pd, driver, EF_VI_CAP_CTPIO_ONLY, ctpioOnly)) return rc;

  auto failed = [this](int error) {
    close();
    return error;
  };
  // The reported descriptor capacity excludes the ring's sentinel entry.
  const int rxDepth = int(cf.rxDepth) + 1, txDepth = int(cf.txDepth) + 1;
  if (int rc = m_rx.open(pd, driver, rxDepth, 0, EF_VI_FLAGS_DEFAULT)) return failed(rc);
  unsigned flags = ctpioOnly ? EF_VI_TX_CTPIO : 0;
  flags |= EF_VI_TX_IP_CSUM_DIS | EF_VI_TX_TCPUDP_CSUM_DIS;
  if (int rc = m_tx.open(pd, driver, 0, txDepth, ViFlags(flags))) return failed(rc);
  const auto &rxVI = m_rx.vi;
  const auto &txVI = m_tx.vi;
  if (rxVI.nic_type.arch == EF_VI_ARCH_AF_XDP || txVI.nic_type.arch == EF_VI_ARCH_AF_XDP)
    return failed(EOPNOTSUPP);
  const bool actualRef = rxVI.nic_type.arch == EF_VI_ARCH_EFCT ||
    rxVI.nic_type.arch == EF_VI_ARCH_EF10CT;
  const bool actualCTPIO = txVI.vi_flags & EF_VI_TX_CTPIO;
  if ((ref && !rxVI.compat_data && !actualRef) ||
      ((ctpioOnly || txVI.compat_data) && !actualCTPIO))
    return failed(EOPNOTSUPP);
  m_rxMode = rxVI.compat_data ? SDKCopy : actualRef ? RefCopy : Posted;
  m_txMode = txVI.compat_data ? CompatCTPIO : actualCTPIO ? CTPIO : Dma;
  if (m_txMode != Dma &&
      (!txVI.ops.transmitv_ctpio || !txVI.ops.transmit_ctpio_fallback ||
       txVI.vi_txq.ct_fifo_bytes < frame))
    return failed(EOPNOTSUPP);
  if (m_rxMode != RefCopy && (!rxVI.ops.receive_init || !rxVI.ops.receive_push))
    return failed(EOPNOTSUPP);
  if (dmaTx() && (!txVI.ops.transmitv_init || !txVI.ops.transmit_push))
    return failed(EOPNOTSUPP);
  if (ef_vi_receive_capacity(&rxVI) < int(cf.rxDepth) ||
      ef_vi_transmit_capacity(&txVI) < int(cf.txDepth) ||
      ef_eventq_capacity(&m_rx.vi) < int(cf.rxDepth) ||
      ef_eventq_capacity(&m_tx.vi) < int(cf.txDepth))
    return failed(ENOSPC);
  m_frame = frame;
  m_rxDepth = unsigned(ef_vi_receive_capacity(&rxVI));
  m_txDepth = unsigned(ef_vi_transmit_capacity(&txVI));
  m_prefix = m_rxMode == RefCopy ? 0 : unsigned(ef_vi_receive_prefix_len(&rxVI));
  unsigned reportedExtent = unsigned(ef_vi_receive_buffer_len(&rxVI));
  m_extent = m_rxMode == RefCopy ? 0 : reportedExtent;
  if (m_rxMode != Posted) {
    if (ef_vi_mtu(&m_rx.vi, m_rx.driver) < frame - 22) return failed(EMSGSIZE);
    if (!reportedExtent) {
      // Onload 9.2.1.70 leaves rx_buffer_len unset on reference VIs, even
      // through its EF10 compatibility layer. The SDK checks the design's
      // fixed 64-byte frame offset in its two-KiB receive packet stride.
      enum { RefStride = 2048, RefOffset = 64 };
      if (strcmp(ef_vi_version_str(), "9.2.1.70 ef_vi")) return failed(EOPNOTSUPP);
      if (frame > RefStride - RefOffset) return failed(EMSGSIZE);
      if (m_rxMode == SDKCopy) m_extent = RefStride + m_prefix;
    } else if (m_rxMode == RefCopy && frame > reportedExtent) {
      return failed(EMSGSIZE);
    }
  }
  if (m_rxMode != RefCopy &&
      (m_prefix > m_extent || frame > m_extent - m_prefix ||
       m_extent > EF_VI_NIC_PAGE_SIZE))
    return failed(EMSGSIZE);
  m_group = m_rxMode == Posted && rxVI.nic_type.arch == EF_VI_ARCH_EF10 ? 8 : 1;
  if (m_rxDepth < m_group) return failed(ENOSPC);
  m_pd = &pd;
  m_pdDriver = driver;
  m_irq = m_rxMode == Posted;
  m_rxDropped = m_rxStarved = 0;
  return 0;
}

DmaConfig Queue::dma() const
{
  return {m_pd, m_pdDriver, m_prefix, m_extent, m_rxMode == Posted, m_txMode == Dma};
}

int Queue::prepare(BufPool &pool, unsigned txCapacity)
{
  if (!txCapacity || txCapacity >= INT_MAX || !pool.count || pool.count >= INT_MAX)
    return EINVAL;
  if (m_rxMode == Posted && !pool.rxLayout(m_prefix, m_extent, m_frame)) return EMSGSIZE;
  if (m_rxMode == SDKCopy &&
      (pool.geometry().prefix < sizeof(Slot) + size_t(m_prefix) ||
       pool.geometry().backing < m_extent - m_prefix))
    return EMSGSIZE;
  const auto credits = txCapacity < m_txDepth ? txCapacity : m_txDepth;
  m_ledger.length(credits);
  for (unsigned i = 0; i < credits; ++i)
    m_ledger[i] = {nullptr, 0, false, i + 1 < credits ? ef_request_id(i + 1) : NoID};
  m_txFree = 0;
  m_posted.length(pool.count);
  memset(m_posted.data(), 0, pool.count);
  return prepareRx(pool);
}

int Queue::prepareRx(BufPool &pool)
{
  if (m_rxMode == RefCopy) return pool.hasFree() ? 0 : ENOBUFS;
  if (int rc = refill(pool)) return rc;
  return m_rxPublished >= m_group ? 0 : ENOBUFS;
}

int Queue::steer(bool wakeups)
{
  ef_filter_spec spec;
  auto add = [this, &spec](ef_filter_flags flags) {
    ef_filter_spec_init(&spec, flags);
    int rc = ef_filter_spec_set_port_sniff(&spec, 1);
    return rc < 0 ? rc : ef_vi_filter_add(&m_rx.vi, m_rx.driver, &spec, &m_cookie);
  };
  int rc;
  if (m_rxMode == Posted || !wakeups) {
    rc = add(EF_FILTER_FLAG_NONE);
  } else {
    rc = add(EF_FILTER_FLAG_REQUEST_WAKEUPS);
    if (rc == -EOPNOTSUPP || rc == -ENOSYS) rc = add(EF_FILTER_FLAG_NONE);
    else if (rc >= 0) m_irq = true;
  }
  if (rc < 0) return -rc;
  m_steered = true;
  return 0;
}

int Queue::unsteer()
{
  if (!m_steered) return 0;
  int rc = ef_vi_filter_del(&m_rx.vi, m_rx.driver, &m_cookie);
  if (rc < 0) return -rc;
  m_steered = false;
  return 0;
}

int Queue::refill(BufPool &pool)
{
  if (m_rxMode == RefCopy) return 0;
  int space = ef_vi_receive_space(&m_rx.vi);
  while (space-- > 0) {
    auto p = pool.alloc();
    if (!p) break;
    auto id = pool.find(p)->id;
    auto start = p - m_prefix;
    ef_addr addr = m_rxMode == Posted ? pool.dmaAddr(start) : ef_addr(uintptr_t(start));
    if (int rc = ef_vi_receive_init(&m_rx.vi, addr, id); rc < 0) {
      pool.discard(p);
      return -rc;
    }
    m_posted[id] = 1;
    ++m_rxStaged;
  }
  const unsigned group = m_rxStaged & ~(m_group - 1);
  if (group) {
    ef_vi_receive_push(&m_rx.vi);
    m_rxStaged -= group;
    m_rxPublished += group;
  }
  return 0;
}

bool Queue::refillReady(const BufPool &pool) const
{
  return m_rxMode != RefCopy && ef_vi_receive_space(&m_rx.vi) > 0 && pool.hasFree();
}

bool Queue::takePosted(BufPool &pool, ef_request_id id, RxFrame &frame)
{
  if (id >= m_posted.length() || !m_posted[id] || !m_rxPublished) return false;
  m_posted[id] = 0;
  --m_rxPublished;
  frame.data = pool.at(id)->packet();
  return true;
}

int Queue::receiveEvent(BufPool &pool, const ef_event &event, RxFrame &frame)
{
  switch (EF_EVENT_TYPE(event)) {
    case EF_EVENT_TYPE_RX: case EF_EVENT_TYPE_RX_DISCARD: {
      const bool discard = EF_EVENT_TYPE(event) == EF_EVENT_TYPE_RX_DISCARD &&
        EF_EVENT_RX_DISCARD_TYPE(event) != EF_EVENT_RX_DISCARD_CSUM_BAD &&
        EF_EVENT_RX_DISCARD_TYPE(event) != EF_EVENT_RX_DISCARD_INNER_CSUM_BAD;
      if (m_rxMode == RefCopy || !takePosted(pool, EF_EVENT_RX_RQ_ID(event), frame))
	return -EPROTO;
      unsigned wire = EF_EVENT_RX_BYTES(event);
      if (discard || !EF_EVENT_RX_SOP(event) || EF_EVENT_RX_CONT(event) ||
	  wire < m_prefix + 14 || wire > m_prefix + m_frame) {
	pool.discard(frame.data);
	++m_rxDropped;
	return 0;
      }
      frame.length = wire - m_prefix;
      return 1;
    }
    case EF_EVENT_TYPE_RX_REF: case EF_EVENT_TYPE_RX_REF_DISCARD: {
      const bool discard = EF_EVENT_TYPE(event) == EF_EVENT_TYPE_RX_REF_DISCARD;
      const unsigned id = discard ? event.rx_ref_discard.pkt_id : event.rx_ref.pkt_id;
      const unsigned length = discard ? event.rx_ref_discard.len : event.rx_ref.len;
      if (m_rxMode != RefCopy) {
	efct_vi_rxpkt_release(&m_rx.vi, id);
	return -EPROTO;
      }
      if (discard || length < 14 || length > m_frame) {
	efct_vi_rxpkt_release(&m_rx.vi, id);
	++m_rxDropped;
	return 0;
      }
      auto p = pool.alloc();
      if (p) {
	auto source = efct_vi_rxpkt_get(&m_rx.vi, id);
	if (!source) {
	  efct_vi_rxpkt_release(&m_rx.vi, id);
	  pool.discard(p);
	  return -EPROTO;
	}
	memcpy(p, source, length);
      }
      efct_vi_rxpkt_release(&m_rx.vi, id);
      if (!p) {
	++m_rxStarved;
	return 0;
      }
      frame = {p, length};
      return 1;
    }
    case EF_EVENT_TYPE_RX_NO_DESC_TRUNC:
      ++m_rxStarved;
      return 0;
    case EF_EVENT_TYPE_OFLOW:
      return -EOVERFLOW;
    default:
      return -EPROTO;
  }
}

int Queue::receive(BufPool &pool, ZuSpan<RxFrame> frames, int &error)
{
  if (m_rxPos == m_rxEnd) {
    int n = ef_eventq_poll(&m_rx.vi, m_rxEvents, Batch);
    if (n <= 0) {
      if (n < 0) error = -n;
      return 0;
    }
    m_rxPos = 0;
    m_rxEnd = unsigned(n);
  }
  unsigned n = 0, budget = frames.length();
  while (budget-- && m_rxPos < m_rxEnd) {
    int rc = receiveEvent(pool, m_rxEvents[m_rxPos++], frames[n]);
    if (rc < 0) {
      error = -rc;
      break;
    }
    n += unsigned(rc);
  }
  return int(n);
}

int Queue::arm()
{
  if (!m_irq) return 0;
  int rc = ef_vi_prime(&m_rx.vi, m_rx.driver, ef_eventq_current(&m_rx.vi));
  if (rc == -EOPNOTSUPP || rc == -ENOSYS) {
    m_irq = false;
    return 0;
  }
  return rc < 0 ? -rc : 0;
}

int Queue::flushRx(BufPool *pool)
{
  if (!m_rx.opened) return 0;
  if (m_rxMode == RefCopy)
    while (m_rxPos < m_rxEnd) {
      const auto &event = m_rxEvents[m_rxPos++];
      if (EF_EVENT_TYPE(event) == EF_EVENT_TYPE_RX_REF)
	efct_vi_rxpkt_release(&m_rx.vi, event.rx_ref.pkt_id);
      else if (EF_EVENT_TYPE(event) == EF_EVENT_TYPE_RX_REF_DISCARD)
	efct_vi_rxpkt_release(&m_rx.vi, event.rx_ref_discard.pkt_id);
    }
  if (int rc = m_rx.flush()) return rc;
  for (unsigned i = 0; i < m_posted.length(); ++i)
    if (m_posted[i]) {
      m_posted[i] = 0;
      pool->discard(pool->at(i)->packet());
    }
  m_rxPos = m_rxEnd = m_rxStaged = m_rxPublished = 0;
  return 0;
}

int Queue::stageTx(Slot *slot, uint8_t *packet, unsigned length)
{
  auto id = m_txFree;
  if (id == NoID) return EAGAIN;
  auto &vi = m_tx.vi;
  enum { MaxSegments = 18 }; // 16-bit MTU plus headers and an unaligned start
  ef_iovec iov[MaxSegments];
  int n = 0;
  unsigned remaining = length;
  for (auto p = packet; remaining;) {
    unsigned extent = EF_VI_NIC_PAGE_SIZE - (uintptr_t(p) & (EF_VI_NIC_PAGE_SIZE - 1));
    if (extent > remaining) extent = remaining;
    if (n == MaxSegments) return EMSGSIZE;
    iov[n++] = {slot->pool->dmaAddr(p), extent};
    remaining -= extent;
    p += extent;
  }
  if (ef_vi_transmit_space(&vi) < n || !slot->submit()) return EAGAIN;
  int rc = ef_vi_transmitv_init(&vi, iov, n, id);
  if (rc < 0) {
    slot->release(Slot::Submitted);
    return -rc;
  }
  holdTx(id, slot, length);
  return 0;
}

Queue::SendResult Queue::send(Slot *slot, uint8_t *packet, unsigned length)
{
  if (dmaTx()) {
    if (int rc = stageTx(slot, packet, length)) return {false, rc};
    pushTx();
    return {true, 0};
  }
  auto id = m_txFree;
  if (id == NoID) return {false, EAGAIN};
  auto &vi = m_tx.vi;
  if (ef_vi_transmit_space_bytes(&vi) < int(length) ||
      ef_vi_transmit_space(&vi) < 1 || !slot->submit())
    return {false, EAGAIN};
  holdTx(id, slot, length);
  // Both the native cut-through and the compatibility ops copy from a
  // userspace address. The explicit CTPIO op bypasses checksum emulation.
  ef_vi_transmit_ctpio(&vi, packet, length, 64);
  int rc = ef_vi_transmit_ctpio_fallback(&vi, ef_addr(uintptr_t(packet)), length, id);
  if (rc < 0) {
    m_ledger[id].unresolved = true;
    return {true, -rc};
  }
  return {true, 0};
}

void Queue::holdTx(ef_request_id id, Slot *slot, unsigned length)
{
  auto &entry = m_ledger[id];
  m_txFree = entry.next;
  entry = {slot, length};
  ++m_txPending;
}

void Queue::freeTx(ef_request_id id)
{
  m_ledger[id] = {nullptr, 0, false, m_txFree};
  m_txFree = id;
  --m_txPending;
}

bool Queue::complete(ef_request_id id, Completion &result)
{
  if (unsigned(id) >= m_ledger.length()) return false;
  auto &entry = m_ledger[id];
  if (!entry.slot || entry.unresolved) return false;
  result = {entry.slot, entry.length};
  freeTx(id);
  return true;
}

int Queue::retire(ZuSpan<Completion> results, int &error)
{
  unsigned n = 0;
  while (n < results.length()) {
    if (m_txIDPos < m_txIDEnd) {
      if (!complete(m_txIDs[m_txIDPos++], results[n])) {
	error = EPROTO;
	break;
      }
      ++n;
      continue;
    }
    if (m_txPos == m_txEnd) {
      int rc = ef_eventq_poll(&m_tx.vi, m_txEvents, Batch);
      if (rc <= 0) {
	if (rc < 0) error = -rc;
	break;
      }
      m_txEnd = unsigned(rc);
      m_txPos = 0;
    }
    const auto &event = m_txEvents[m_txPos++];
    if (EF_EVENT_TYPE(event) != EF_EVENT_TYPE_TX) {
      error = EF_EVENT_TYPE(event) == EF_EVENT_TYPE_OFLOW ? EOVERFLOW : EIO;
      break;
    }
    int rc = ef_vi_transmit_unbundle(&m_tx.vi, &event, m_txIDs);
    if (rc < 0) {
      error = -rc;
      break;
    }
    m_txIDPos = 0;
    m_txIDEnd = unsigned(rc);
  }
  return int(n);
}

int Queue::flushTx(unsigned &unresolved)
{
  if (int rc = m_tx.flush()) return rc;
  if (m_txPending)
    for (unsigned id = 0; id < m_ledger.length(); ++id) {
      auto &entry = m_ledger[id];
      if (entry.slot) {
	++unresolved;
	entry.slot->release(Slot::Submitted);
	freeTx(id);
	if (!m_txPending) break;
      }
    }
  m_txPos = m_txEnd = m_txIDPos = m_txIDEnd = 0;
  return 0;
}

int Queue::close()
{
  int rc = unsteer();
  if (!rc && (m_txPending || m_rxStaged || m_rxPublished)) rc = EBUSY;
  if (!rc) rc = m_tx.close();
  if (!rc) rc = m_rx.close();
  m_cleanup = bool(rc);
  return rc;
}

const char *Queue::rxMode() const
{
  switch (m_rxMode) {
    case Posted: return "posted DMA";
    case SDKCopy: return "SDK copy";
    default: return "Zpkt copy";
  }
}

const char *Queue::txMode() const
{
  switch (m_txMode) {
    case Dma: return "DMA";
    case CTPIO: return "CTPIO";
    default: return "CTPIO (SDK compatibility VI)";
  }
}

} // namespace Zpkt::Sf

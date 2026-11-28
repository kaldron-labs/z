//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

#include <etherfabric/vi.h>

#include <zlib/ZmAssert.hh>
#include <zlib/ZmPlatform.hh>

#include <zlib/ZiLog.hh>

#include "ZpktSfPool.hh"

namespace Zpkt::Sf {

static ZeException poolError(const char *operation, int err)
{
  return ZeEXCEPT(Error, "Zpkt.Sf", ([operation, err](auto &s) {
    s << operation << ": " << ZeError{err};
  }));
}

static bool alignUp(size_t n, size_t alignment, size_t &out)
{
  if (__builtin_add_overflow(n, alignment - 1, &out)) return false;
  out &= ~(alignment - 1);
  return true;
}

BufPool::Prepared::Prepared(Prepared &&other) noexcept :
  m_geometry{other.m_geometry}, m_slab{other.m_slab},
  m_mem{other.m_mem}, m_driver{other.m_driver}
{
  other.m_slab = nullptr;
  other.m_driver = -1;
}

BufPool::Prepared &BufPool::Prepared::operator =(Prepared &&other) noexcept
{
  ZmAssert_(!m_slab && !registered());
  m_geometry = other.m_geometry;
  m_slab = other.m_slab;
  m_mem = other.m_mem;
  m_driver = other.m_driver;
  other.m_slab = nullptr;
  other.m_driver = -1;
  return *this;
}

BufPool::Prepared::~Prepared()
{
  // Provisional registrations have no dependent queues. If the provider
  // still refuses deregistration, keep the slab pinned and report the error.
  if (int rc = deregister()) {
    ZiLogEvent(poolError("deregister provisional Solarflare backing", rc));
    return;
  }
  ::free(m_slab);
}

int BufPool::Prepared::deregister()
{
  if (!registered()) return 0;
  if (int rc = ef_memreg_free(&m_mem, m_driver); rc < 0) return -rc;
  // The provider releases the kernel registration when this handle closes.
  int rc = ef_driver_close(m_driver);
  m_driver = -1;
  return rc < 0 ? -rc : 0;
}

int BufPool::Prepared::init(BufPool &pool, const DmaConfig &dma, unsigned frame)
{
  if (pool.allocated() || m_slab) return EBUSY;
  if (!pool.count || !pool.size || !pool.align || (pool.align & (pool.align - 1)) ||
      pool.headRoom > pool.size || pool.tailRoom > pool.size - pool.headRoom)
    return EINVAL;

  constexpr size_t line = Zm::CacheLineSize;
  constexpr size_t page = EF_VI_NIC_PAGE_SIZE;
  ZuAssert(!(line & (line - 1)) && line >= alignof(Slot));
  const bool rx = pool.type == Zi::IOBufType::Rx;
  const bool post = rx && dma.rxExtent;
  const bool dmaBacked = dma.pd && (rx ? dma.rxDma : dma.txDma);
  const bool postDma = post && dmaBacked;
  Geometry geometry;
  geometry.alignment = pool.align > line ? pool.align : line;
  size_t registrationAlign = page;
  if (dmaBacked) {
    long hostPage = sysconf(_SC_PAGESIZE);
    if (hostPage <= 0 || (hostPage & (hostPage - 1))) return EINVAL;
    if (size_t(hostPage) > registrationAlign) registrationAlign = size_t(hostPage);
  }
  size_t slabAlign =
    dmaBacked && registrationAlign > geometry.alignment ? registrationAlign : geometry.alignment;
  size_t strideAlign = postDma && page > geometry.alignment ? page : geometry.alignment;
  size_t slotSize;
  size_t extent = pool.size;
  if (rx && extent < frame) extent = frame;
  if (post && dma.rxExtent >= dma.rxPrefix && extent < dma.rxExtent - dma.rxPrefix)
    extent = dma.rxExtent - dma.rxPrefix;
  if (!alignUp(sizeof(Slot) + size_t(dma.rxPrefix) * post,
	       geometry.alignment, geometry.prefix) ||
      !alignUp(extent, line, geometry.backing) || geometry.backing > UINT_MAX ||
      __builtin_add_overflow(geometry.prefix, geometry.backing, &slotSize) ||
      !alignUp(slotSize, strideAlign, geometry.stride) ||
      __builtin_mul_overflow(geometry.stride, pool.count, &geometry.bytes) ||
      (dmaBacked && !alignUp(geometry.bytes, registrationAlign, geometry.bytes)) ||
      geometry.bytes > PTRDIFF_MAX)
    return EOVERFLOW;
  if (post) {
    size_t start = geometry.prefix - dma.rxPrefix;
    if (dma.rxExtent < dma.rxPrefix || frame > dma.rxExtent - dma.rxPrefix ||
	(postDma && dma.rxExtent > page - (start & (page - 1))))
      return EMSGSIZE;
  }

  void *slab;
  if (int rc = posix_memalign(&slab, slabAlign, geometry.bytes)) return rc;
  m_slab = static_cast<uint8_t *>(slab);
  m_geometry = geometry;
  if (dmaBacked) {
    ef_driver_handle driver;
    if (int rc = ef_driver_open(&driver); rc < 0) return -rc;
    if (int rc = ef_memreg_alloc(&m_mem, driver, dma.pd, dma.driver, slab, geometry.bytes);
	rc < 0) {
      ef_driver_close(driver);
      return -rc;
    }
    m_driver = driver;
  }
  for (unsigned i = 0; i < pool.count; ++i) {
    uintptr_t next = i + 1 < pool.count ? uintptr_t(at(i + 1)) : 0;
    new (at(i)) Slot{&pool, next, i};
  }
  return 0;
}

BufPool::BufPool(
  Zi::IOBufType::T type_, unsigned count_, unsigned size_,
  unsigned headRoom_, unsigned tailRoom_, unsigned align_) :
  Zi::IOBufPool{type_}
{
  count = count_;
  size = size_;
  headRoom = headRoom_;
  tailRoom = tailRoom_;
  align = align_;
}

BufPool::~BufPool() { ZmAssert_(!used()); }

void BufPool::publish(Prepared &&prepared)
{
  ZmAssert_(!allocated() && prepared);
  m_storage = ZuMv(prepared);
  m_head = uintptr_t(m_storage.at(0));
}

void BufPool::final()
{
  ZmAssert_(!used());
  m_head = 0;
  m_returned = {};
  Prepared storage{ZuMv(m_storage)};
}

uint8_t *BufPool::alloc()
{
  uintptr_t p;
  for (;;) {
    p = m_head.load_();
    if (ZuUnlikely(!p)) return nullptr;
    if (ZuUnlikely(p & 1)) { ZmAtomic_acquire(); continue; }
    if (m_head.cmpXch(p | 1, p) == p) break;
  }
  auto slot = reinterpret_cast<Slot *>(p);
  ++m_used;
  slot->leases.store_(Slot::Caller);
  m_head = slot->next;
  return slot->packet();
}

void BufPool::free(uint8_t *packet)
{
  auto slot = find(packet);
  ZmAssert_(slot);
  slot->release(Slot::Caller);
}

void BufPool::discard(uint8_t *packet)
{
  auto slot = find(packet);
  ZmAssert_(slot);
  slot->release(Slot::Caller, false);
}

bool BufPool::rxLayout(unsigned prefix, unsigned extent, unsigned frame) const
{
  constexpr size_t page = EF_VI_NIC_PAGE_SIZE;
  const auto &g = geometry();
  if (frame > g.backing || extent < prefix || frame > extent - prefix ||
      extent - prefix > g.backing || g.prefix < sizeof(Slot) + size_t(prefix))
    return false;
  return registered() && !(g.stride & (page - 1)) &&
    extent <= page - ((g.prefix - prefix) & (page - 1));
}

Slot *BufPool::find(const void *packet) const
{
  if (ZuUnlikely(!m_storage)) return nullptr;
  auto ptr = uintptr_t(packet), begin = m_storage.begin();
  if (ptr < begin || ptr >= m_storage.end()) return nullptr;
  auto offset = ptr - begin, stride = m_storage.geometry().stride;
  auto i = offset/stride;
  return i < count && offset - i * stride < size ? m_storage.at(unsigned(i)) : nullptr;
}

void BufPool::recycle(Slot *slot, bool notify)
{
  // Lock-marked head protects a pop across reading next. A slot is
  // exclusively ours until the successful push publishes it.
  for (;;) {
    auto next = m_head.load_();
    if (next & 1) { ZmAtomic_acquire(); continue; }
    slot->next = next;
    if (m_head.cmpXch(uintptr_t(slot), next) == next) break;
  }
  if (notify && m_returned) m_returned();
  ZmAssert_(m_used--);
}

uint8_t *Slot::packet()
{
  return reinterpret_cast<uint8_t *>(this) + pool->geometry().prefix;
}

void Slot::release(unsigned lease, bool notify)
{
  unsigned old = leases.xchAnd(~lease);
  ZmAssert_(old & lease);
  if (old == lease) pool->recycle(this, notify);
}

PoolSet::~PoolSet() { ZmAssert_(!allocated() && !m_retry.length()); }

int PoolSet::deregister(Prepared &backing)
{
  for (unsigned i = backing.length(); i; --i)
    if (int rc = backing[i - 1].deregister()) return rc;
  backing.null();
  return 0;
}

PoolSet::Result PoolSet::alloc(
  Zi::IOBufPool *rxPool, const Zi::IOBufPoolList &txPools,
  const PoolRefs &reserves, unsigned mtu, const DmaConfig &dma)
{
  if (int rc = deregister(m_retry))
    return poolError("retry deregistration of provisional Solarflare pools", rc);
  if (allocated()) {
    if (rxPool == m_rx.ptr() && txPools.count_() == m_appTx &&
	reserves.length() == m_tx.length() - m_appTx) {
      bool same = true;
      {
	auto it = txPools.citer();
	while (auto pool = it()) {
	  bool found = false;
	  for (unsigned i = 0; i < m_appTx; ++i) found |= pool == m_tx[i].ptr();
	  same &= found;
	}
      }
      for (unsigned i = 0; i < reserves.length(); ++i)
	same &= reserves[i].ptr() == m_tx[m_appTx + i].ptr();
      if (same) return {};
    }
    return poolError("conflicting Solarflare pool set", EINVAL);
  }

  auto ingress = dynamic_cast<BufPool *>(rxPool);
  if (!ingress || ingress->type != Zi::IOBufType::Rx || ingress->size < 14 ||
      ingress->size - 14 < mtu)
    return poolError("invalid Solarflare ingress pool or frame geometry", EINVAL);

  PoolRefs tx;
  size_t capacity = 0;
  auto add = [&tx, &capacity](BufPool *pool) {
    if (!pool || !pool->count ||
	(pool->type != Zi::IOBufType::TxTCP && pool->type != Zi::IOBufType::TxUDP))
      return false;
    for (const auto &seen : tx) if (seen.ptr() == pool) return false;
    if (__builtin_add_overflow(capacity, pool->count, &capacity) || capacity > UINT_MAX)
      return false;
    tx.push(ZmRef<BufPool>{pool});
    return true;
  };
  {
    auto it = txPools.citer();
    while (auto pool = it())
      if (!add(dynamic_cast<BufPool *>(pool)))
	return poolError("invalid Solarflare Tx pool", EINVAL);
  }
  unsigned appTx = tx.length();
  for (const auto &pool : reserves)
    if (!add(pool.ptr())) return poolError("invalid or duplicate Solarflare Tx reserve", EINVAL);
  if (!capacity)
    return poolError("invalid Solarflare Tx completion capacity", EINVAL);

  Prepared backing;
  backing.length(tx.length() + 1);
  auto failed = [this, &backing](const char *operation, int code) {
    if (int rc = deregister(backing)) {
      m_retry = ZuMv(backing);
      ZiLogEvent(poolError("deregister provisional Solarflare pools", rc));
    }
    return poolError(operation, code);
  };
  if (mtu > UINT_MAX - 22) return failed("invalid Solarflare MTU", EOVERFLOW);
  if (int err = backing[0].init(*ingress, dma, mtu + 22))
    return failed("allocate Solarflare Rx pool", err);
  Index index;
  index.length(tx.length());
  for (unsigned i = 0; i < tx.length(); ++i) {
    auto &storage = backing[i + 1];
    if (int err = storage.init(*tx[i], dma, 0))
      return failed("allocate Solarflare Tx pool", err);
    index[i] = {storage.begin(), storage.end(), tx[i].ptr()};
  }
  qsort(index.data(), index.length(), sizeof(Range), [](const void *a, const void *b) {
    auto lhs = static_cast<const Range *>(a)->begin;
    auto rhs = static_cast<const Range *>(b)->begin;
    return (lhs > rhs) - (lhs < rhs);
  });
  m_txCapacity = unsigned(capacity);
  m_appTx = appTx;
  m_rx = ingress;
  m_tx = ZuMv(tx);
  m_index = ZuMv(index);
  m_rx->publish(ZuMv(backing[0]));
  for (unsigned i = 0; i < m_tx.length(); ++i) m_tx[i]->publish(ZuMv(backing[i + 1]));
  return {};
}

bool PoolSet::released() const
{
  if (m_rx && m_rx->used()) return false;
  for (const auto &pool : m_tx)
    if (pool->used()) return false;
  return true;
}

PoolSet::Result PoolSet::final()
{
  if (int rc = deregister(m_retry))
    return poolError("deregister provisional Solarflare pools", rc);
  if (m_rx && m_rx->used()) return poolError("Solarflare Rx buffers still held", EBUSY);
  for (const auto &pool : m_tx)
    if (pool->used()) return poolError("Solarflare Tx buffers still held", EBUSY);
  for (unsigned i = m_tx.length(); i; --i)
    if (int rc = m_tx[i - 1]->deregister())
      return poolError("deregister Solarflare Tx pool", rc);
  if (m_rx)
    if (int rc = m_rx->deregister()) return poolError("deregister Solarflare Rx pool", rc);
  if (m_rx) m_rx->final();
  for (const auto &pool : m_tx) pool->final();
  m_index.null();
  m_rx = nullptr;
  m_tx.null();
  m_appTx = 0;
  m_txCapacity = 0;
  return {};
}

Slot *PoolSet::findTx(const void *packet) const
{
  auto address = uintptr_t(packet);
  unsigned lo = 0, hi = m_index.length();
  while (lo < hi) {
    unsigned mid = lo + ((hi - lo)>>1);
    const auto &range = m_index[mid];
    if (address < range.begin) hi = mid;
    else if (address >= range.end) lo = mid + 1;
    else return range.pool->find(packet);
  }
  return nullptr;
}

} // namespace Zpkt::Sf

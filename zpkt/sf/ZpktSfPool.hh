//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Solarflare packet backing and independent caller and submission leases.

#ifndef ZpktSfPool_HH
#define ZpktSfPool_HH

#ifndef ZpktLib_HH
#include <zlib/ZpktLib.hh>
#endif

#include <stdint.h>

#include <etherfabric/memreg.h>
#include <etherfabric/pd.h>

#include <zlib/ZuSpan.hh>
#include <zlib/ZuUnion.hh>

#include <zlib/ZmAtomic.hh>
#include <zlib/ZmFn.hh>
#include <zlib/ZmHeap.hh>

#include <zlib/ZtArray.hh>

#include <zlib/ZePlatform.hh>

#include <zlib/ZiIOBuf.hh>

namespace Zpkt::Sf {

class BufPool;

struct DmaConfig {
  ef_pd			*pd = nullptr;
  ef_driver_handle	driver = -1;
  unsigned		rxPrefix = 0, rxExtent = 0;
  bool			rxDma = false, txDma = false;
};

struct Slot {
  enum { Caller = 1, Submitted = 2 };

  BufPool	*pool;
  uintptr_t	next;
  unsigned	id;
  ZmAtomic<unsigned> leases{0};

  bool submit() { return leases.cmpXch(Caller | Submitted, Caller) == Caller; }
  void release(unsigned lease, bool notify = true);
  uint8_t *packet();
};

class BufPool final : public ZmNHeap<BufPool>, public Zi::IOBufPool {
friend inline ZuStringT<"Zpkt.Sf.Pool"> ZmNHeapID(BufPool *);
friend struct Slot;

public:
  using ZmNHeap<BufPool>::operator new;
  using ZmNHeap<BufPool>::operator delete;

  struct Geometry {
    size_t	prefix = 0, backing = 0, stride = 0, alignment = 0, bytes = 0;
  };

  class Prepared {
  public:
    Prepared() = default;
    Prepared(Prepared &&) noexcept;
    Prepared &operator =(Prepared &&) noexcept;
    ~Prepared();

    int init(BufPool &, const DmaConfig &, unsigned frame);
    int deregister();
    bool registered() const { return m_driver >= 0; }
    ef_addr dmaAddr(const void *p) {
      return ef_memreg_dma_addr(&m_mem, uintptr_t(p) - uintptr_t(m_slab));
    }
    uintptr_t begin() const { return uintptr_t(m_slab) + m_geometry.prefix; }
    uintptr_t end() const { return uintptr_t(m_slab) + m_geometry.bytes; }
    const Geometry &geometry() const { return m_geometry; }
    Slot *at(unsigned i) const {
      return reinterpret_cast<Slot *>(m_slab + i * m_geometry.stride);
    }
    explicit operator bool() const { return m_slab; }

  private:
    Geometry	m_geometry;
    uint8_t	*m_slab = nullptr;
    ef_memreg		m_mem{};
    ef_driver_handle	m_driver = -1;
  };

  BufPool(
    Zi::IOBufType::T, unsigned count, unsigned size,
    unsigned headRoom, unsigned tailRoom, unsigned align);
  ~BufPool() override;

  int deregister() { return m_storage.deregister(); }
  bool registered() const { return m_storage.registered(); }
  ef_addr dmaAddr(const void *p) { return m_storage.dmaAddr(p); }
  Slot *at(unsigned id) const { return m_storage.at(id); }
  bool rxLayout(unsigned prefix, unsigned extent, unsigned frame) const;
  void publish(Prepared &&);
  void final();

  uint8_t *alloc() override;
  void free(uint8_t *) override;
  void discard(uint8_t *);
  Slot *find(const void *) const;
  const Geometry &geometry() const { return m_storage.geometry(); }
  bool hasFree() const { return uintptr_t(m_head); }
  unsigned used() const { return unsigned(m_used); }
  bool allocated() const { return bool(m_storage); }
  void returned(ZmFn<void()> fn) { m_returned = ZuMv(fn); }

private:
  void recycle(Slot *, bool notify);

  Prepared			m_storage;
  ZmFn<void()>			m_returned;
  alignas(Zm::CacheLineSize) ZmAtomic<uintptr_t> m_head{0};
  ZmAtomic<unsigned>		m_used{0};
};

struct RxFrame {
  uint8_t	*data;
  unsigned	length;
};

struct Completion {
  Slot		*slot;
  unsigned	length;
};

class PoolSet {
public:
  using PoolRefs = ZtArray<ZmRef<BufPool>, ZtArrayHeapID<"Zpkt.Sf.PoolRefs">>;
  using Result = ZuUnion<void, ZeException>;

  PoolSet() = default;
  ~PoolSet();
  PoolSet(const PoolSet &) = delete;
  PoolSet &operator =(const PoolSet &) = delete;

  Result alloc(
    Zi::IOBufPool *, const Zi::IOBufPoolList &, const PoolRefs &,
    unsigned mtu, const DmaConfig &);
  bool released() const;
  Result final();
  bool allocated() const { return bool(m_rx); }
  BufPool *rx() const { return m_rx.ptr(); }
  unsigned txCapacity() const { return m_txCapacity; }
  Slot *findTx(const void *) const;

private:
  struct Range {
    uintptr_t	begin, end;
    BufPool	*pool;
  };
  using Index = ZtArray<Range, ZtArrayHeapID<"Zpkt.Sf.AddressIndex">>;
  using Prepared = ZtArray<BufPool::Prepared, ZtArrayHeapID<"Zpkt.Sf.Prepared">>;
  static int deregister(Prepared &);

  ZmRef<BufPool>	m_rx;
  PoolRefs		m_tx;
  Index			m_index;
  Prepared		m_retry;
  unsigned		m_txCapacity = 0;
  unsigned		m_appTx = 0;
};

} // namespace Zpkt::Sf
#endif /* ZpktSfPool_HH */

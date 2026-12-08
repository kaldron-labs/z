//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Bounded REST entity assembly

#ifndef ZrestInput_HH
#define ZrestInput_HH

#include <zof/ZrestLib.hh>

#include <limits.h>
#include <stdint.h>

#include <zof/ZuPtr.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTraits.hh>

#include <zof/ZiMultiplex.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>

#include <zof/ZfJSON.hh>
#include <zof/ZfURI.hh>

#include <zof/ZiIOBuf.hh>
#include <zof/ZiRxStream.hh>

namespace Zrest {

class Input {
  template <typename Buf>
  using Alloc = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, Buf,
    ZiIOBuf_DefltSize, ZiIOBuf_DefltAlign, ZuStringT<"Zrest.Input">>;

  template <typename Buf>
  static Zi::IOBufAllocator *registerAllocator(ZiMultiplex *mx) {
    if (auto allocator = mx->findAllocator<Alloc<Buf>>()) return allocator;
    return mx->allocator<Zi::IOBufType::App, Buf, ZiIOBuf_DefltSize,
      ZiIOBuf_DefltAlign, ZuStringT<"Zrest.Input">>();
  }

public:
  static bool registerAllocators(ZiMultiplex *mx) {
    return registerAllocator<ZiIOBuf>(mx) && registerAllocator<ZiRxQueue::Node>(mx);
  }

  template <typename Owner>
  void bind(const Owner *owner) {
    m_bytes = owner ? owner->appAllocator() : nullptr;
    m_nodes = owner ? owner->nodeAllocator() : nullptr;
    if (m_bytes && m_bytes->mx) {
      auto mx = m_bytes->mx;
      if (auto allocator = mx->findAllocator<Alloc<ZiIOBuf>>())
	m_bytes = allocator;
      if (auto allocator = mx->findAllocator<Alloc<ZiRxQueue::Node>>())
	m_nodes = allocator;
    }
  }

  bool begin(uint64_t length, uint64_t max) {
    reset();
    if (!max || length > max) return false;
    if (max > UINT_MAX) max = UINT_MAX;
    if (length > max) return false;
    m_max = unsigned(max);
    return true;
  }

  // Borrowed-memory ingress acquires ownership once at this boundary.
  bool feed(ZuSpan<uint8_t> span) {
    if (!fits_(span.length())) { reset(); return false; }
    if (!span.length()) return true;
    if (!buffer()) return false;
    auto source = m_body->allocator();
    ZmRef<ZiIOBuf> shared;
    if (m_body->refCount() > 1 || !source || source->type != Zi::IOBufType::App) {
      shared = ZuMv(m_body);
      m_body = m_bytes ? m_bytes->allocBuf() : nullptr;
      if (!m_body || !m_body->ensure(m_length + span.length()) ||
	  !m_body->append(shared->cspan())) {
	reset();
	return false;
      }
    }
    if (!m_body->append(span)) { reset(); return false; }
    m_length += span.length();
    return true;
  }

  bool feed(ZmRef<ZiIOBuf> buf) {
    if (!buf || !fits_(buf->length)) { reset(); return false; }
    if (!m_body) {
      m_length = buf->length;
      m_body = ZuMv(buf);
      return true;
    }
    return feed(buf->span());
  }

  template <typename Rx>
  bool body(Rx &rx) {
    if (!fits_(rx.length())) { reset(); return false; }
    while (rx.length()) {
      ZmRef<ZiIOBuf> buf;
      auto n = rx.extract(
        [](ZuSpan<uint8_t> span) -> int64_t { return span.length(); },
        [this]() -> ZmRef<ZiRxQueue::Node> {
	  if (!m_nodes) return {};
	  return m_nodes->allocBuf();
        }, buf);
      if (n <= 0 || !feed(ZuMv(buf))) { reset(); return false; }
    }
    return true;
  }

  const ZmRef<ZiIOBuf> &buffer() {
    if (!m_body && m_max && m_bytes)
      m_body = m_bytes->allocBuf();
    return m_body;
  }
  ZmRef<ZiIOBuf> take() {
    buffer();
    auto result = ZuMv(m_body);
    reset();
    return result;
  }
  void reset() { m_body = nullptr; m_max = m_length = 0; }

private:
  bool fits_(uint64_t length) const {
    return m_max && length <= m_max - m_length;
  }

  Zi::IOBufAllocator *m_bytes = nullptr;
  Zi::IOBufAllocator *m_nodes = nullptr;
  ZmRef<ZiIOBuf> m_body;
  unsigned m_max = 0;
  unsigned m_length = 0;
};

inline bool jsonTail(ZuSpan<uint8_t> span, int64_t offset) {
  if (offset <= 0 || offset > span.length()) return false;
  for (uint64_t i = offset; i < span.length(); ++i)
    switch (span[i]) {
      case ' ': case '\t': case '\r': case '\n': break;
      default: return false;
    }
  return true;
}

struct BorrowedData : public ZmHeap<BorrowedData>, public ZmObject {
friend inline ZuStringT<"Zrest.Borrowed"> ZmHeapID(BorrowedData *);

  ZuPtr<ZfJSON::AnyNode> json;
  ZuPtr<ZfURI::AnyNode> query;
  ZuPtr<ZfURI::AnyNode> body;
  using Bytes = ZtBArray<ZtArrayHeapID<"Zrest.Borrowed.Bytes">>;
  ZtArray<Bytes,
    ZtArrayHeapID<"Zrest.Borrowed.Buffers">> buffers;

  template <typename Span>
  bool retain(Span input, Span &output) {
    if (!input.length()) { output = input; return true; }
    Bytes buffer{ZuBSpan{input}};
    output = Span{buffer.data(), buffer.length()};
    buffers.push(ZuMv(buffer));
    return true;
  }
};

} // Zrest

#endif /* ZrestInput_HH */

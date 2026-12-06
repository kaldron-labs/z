//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// I/O Receive Stream
// - owns a queue of receive buffers and presents a consumable stream view
// - applications define:
//   - queue type, which must support:
//     count_(), headNode(), shift(), pushNode(node), clean()
// - stream operations:
//   - scan(frame, pos) recognizes a complete prefix without consuming it
//   - consume(frame, data) returns the total number of bytes consumed across all spans
//     - int64_t frame(mutableSpan) returns the number of bytes to be consumed
//     - data(mutableSpan) delivers contiguous frame data to the app
//   - extract(frame, alloc, out) detaches one complete frame into out
//     - frame(span) has the same boundary contract as consume()
//     - alloc() returns a queue-compatible pooled buffer when gathering or
//       preserving a coalesced trailing remainder is required
//     - null rejects the request; nonzero Z heap allocations use ZmHeapFail
//   - empty()   - true when no readable bytes remain
//   - length()  - maintained readable-byte count
// - queue operations:
//   - push(node)
//   - clean()
//   - count_()

#ifndef ZiRxStream_HH
#define ZiRxStream_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <stdint.h>
#include <string.h>

#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmList.hh>
#include <zof/ZmNoLock.hh>
#include <zof/ZmScratch.hh>

#include <zof/ZtArray.hh>

#include <zof/ZiIOBuf.hh>

ZmListDerive(ZiRxQueue, ZiIOBuf, ZmListNode<ZiIOBuf, ZmListHeapID<"">>);

namespace Zi {

// A queue-compatible view retains the original buffer rather than owning its
// bytes. Growth detaches only this view; the other views keep the source alive.
// The embedded allocator must be released before the IOBuf base destructor.
template <typename Node> struct RxSlice : ZmHeap<RxSlice<Node>>, Node {
friend inline ZuStringT<"Zi.RxSlice"> ZmHeapID(RxSlice *);
  struct Allocator : IOBufAllocator {
    mutable ZmRef<ZiIOBuf> source;
    IOBufAllocator *heap;

    Allocator(ZmRef<ZiIOBuf> source_, IOBufAllocator *heap_) :
      IOBufAllocator{nullptr, IOBufType::App, 0},
      source{ZuMv(source_)}, heap{heap_} { }

    uint8_t *alloc(unsigned size) const override { return heap->alloc(size); }
    void free(uint8_t *ptr, unsigned size, bool registered) const override {
      if (source) source = nullptr;
      else heap->free(ptr, size, registered);
    }
    ZmRef<IOBuf> allocBuf(
      void *owner = nullptr, uint32_t length = 0,
      uint32_t mps = ~uint32_t(0)) override {
      return heap->allocBuf(owner, length, mps);
    }
  };

  Allocator slice;

  // heap must outlive this view and its detached storage; a source's embedded
  // allocator (such as a transport receive slice) is not necessarily stable.
  RxSlice(Node *source, uint8_t *data, unsigned length, IOBufAllocator *heap) :
    Node{data, length, &slice, source->owner, length, false, source->registered()},
    slice{root(source), heap} { }

  ~RxSlice() {
    this->free_();
    this->data__ = 0;
  }

private:
  // Repeated splits of one packet share its root instead of building a chain
  // of view descriptors. A grown view has its own heap backing and is a root.
  static ZmRef<ZiIOBuf> root(Node *source) {
    if (auto view = dynamic_cast<RxSlice *>(source))
      if (view->slice.source) return view->slice.source;
    return ZmRef<ZiIOBuf>{source};
  }
};

struct RxPass {
  template <typename Span>
  void operator ()(Span) const { }
};

struct RxFramePos {
  uint64_t	count = 0;
  uint64_t	total = 0;
  unsigned	length = 0;
};

template <typename Queue_>
class RxStream {
  RxStream(const RxStream &) = delete;
  RxStream &operator =(const RxStream &) = delete;

public:
  using Queue = Queue_;

  RxStream() = default;
  ~RxStream() = default;

  RxStream(RxStream &&stream) :
    m_queue{ZuMv(stream.m_queue)}, m_length{stream.m_length}
  {
    stream.m_length = 0;
  }
  RxStream &operator =(RxStream &&stream) {
    if (this == &stream) return *this;
    m_queue = ZuMv(stream.m_queue);
    m_length = stream.m_length;
    stream.m_length = 0;
    return *this;
  }

  template <typename NodeRef>
  void push(NodeRef &&node) {
    if (node->length) { // filter out empty buffers
      ZmAssert(m_length <= UINT64_MAX - node->length);
      m_length += node->length;
      m_queue.pushNode(ZuFwd<NodeRef>(node));
    }
  }

  void clean() { m_queue.clean(); m_length = 0; }

  auto count_() const { return m_queue.count_(); }
  uint64_t length() const { return m_length; }

  auto shift() {
    auto node = m_queue.shift();
    if (node) m_length -= node->length;
    return node;
  }

private:
  enum { Locked = !ZuIsSame<ZmNoLock, typename Queue::Lock>{} };
  using NodeRef = ZuIf<Locked, typename Queue::NodeRef, typename Queue::NodePtr>;
  auto head() const {
    if constexpr (Locked)
      return m_queue.headNode();
    else
      return m_queue.headPtr();
  }

public:
  auto span() {
    NodeRef node = head();
    return node ? node->span() : ZuSpan<uint8_t>{};
  }
  auto span() const {
    NodeRef node = head();
    return node ? node->span() : ZuSpan<const uint8_t>{};
  }
  uint64_t advance(uint64_t n) {
    if (n > m_length) n = m_length;
    uint64_t advanced = n;
    while (n) {
      NodeRef node = head();
      unsigned length = n < node->length ? unsigned(n) : node->length;
      if (length < node->length)
	node->advance(length);
      else
	m_queue.shift();
      m_length -= length;
      n -= length;
    }
    return advanced;
  }

  unsigned copy(uint64_t offset, ZuSpan<uint8_t> out) const {
    if (offset >= m_length || !out) return 0;
    uint64_t available = m_length - offset;
    if (out.length() > available) out.trunc(unsigned(available));
    unsigned copied = 0;
    auto i = m_queue.citer();
    while (auto node = i()) {
      auto span = node->cspan();
      if (offset >= span.length()) {
	offset -= span.length();
	continue;
      }
      span.offset(unsigned(offset));
      offset = 0;
      unsigned n = out.length() - copied;
      if (n > span.length()) n = span.length();
      memcpy(&out[copied], span.data(), n);
      copied += n;
      if (copied == out.length()) break;
    }
    return copied;
  }

  template <typename L>
  int64_t each(uint64_t offset, uint64_t length, L &&l) {
    if (offset > m_length || length > m_length - offset) return 0;
    if (length > uint64_t(INT64_MAX)) return -1;
    uint64_t traversed = 0;
    auto i = m_queue.citer();
    while (length) {
      auto node = i();
      auto span = node->span();
      if (offset >= span.length()) {
	offset -= span.length();
	continue;
      }
      span.offset(unsigned(offset));
      offset = 0;
      if (span.length() > length) span.trunc(unsigned(length));
      int64_t n = l(span);
      if (ZuUnlikely(n < 0)) return n;
      if (ZuUnlikely(uint64_t(n) != span.length())) return -1;
      traversed += uint64_t(n);
      length -= uint64_t(n);
    }
    return int64_t(traversed);
  }

  template <typename L>
  int64_t each(uint64_t length, L &&l) {
    return each(0, length, ZuFwd<L>(l));
  }

  template <typename Frame>
  int64_t scan(Frame &&frame, Zi::RxFramePos &pos) {
    pos = {};
    return scan_(ZuFwd<Frame>(frame), pos);
  }

  // Scan from an absolute stream offset; the returned position and total
  // remain relative to the stream head.
  template <typename Frame>
  int64_t scan(Frame &&frame, Zi::RxFramePos &pos, uint64_t offset) {
    pos = {};
    return scan_(ZuFwd<Frame>(frame), pos, offset);
  }

  // consume(frame, data) returns the total number of bytes consumed across all spans
  // - int64_t frame(mutableSpan)
  //   - returns the number of bytes N to be consumed in span
  //   - N < 0 indicates an error:
  //     - iteration ends
  //     - no consumption occurs
  //     - data(span) is not called
  //   - if !N, iteration continues to the next span
  //   - if N > 0:
  //     - iteration ends
  //     - prior spans will be consumed entirely
  //     - the current span is consumed by N
  //     - the current span will be included in the data if N > Padding
  // - data(mutableSpan) delivers contiguous frame data to the app
  //   (length == total - Padding)
  // - iteration may complete without any consumption having occurred (will return 0)
  template <
    unsigned Padding = 0,
    ZuString HeapID = typename Queue::HeapID{}(),
    typename Frame, typename Data>
  int64_t consume(Frame &&frame /* @z{nr} */, Data &&data /* @z{nr} */) {
    RxFramePos pos;
    int64_t framed = scan_(ZuFwd<Frame>(frame), pos);
    if (framed <= 0) return framed;
    uint64_t count = pos.count;
    uint64_t total = pos.total;
    unsigned consumed = pos.length;

    {
      uint64_t dataLen = total;
      uint64_t dataCount = count;
      if constexpr (Padding > 0) {
	if (dataLen > Padding)
	  dataLen -= Padding;
	else
	  dataLen = 0;
	if (ZuUnlikely(dataCount == 1 && consumed <= Padding))
	  // edge case - 2 spans - but 2nd span is entirely padding
	  dataCount = 0;
      }
      if (!dataLen) {
	// edge case - short data
	data(ZuSpan<uint8_t>{});
      } else if (ZuLikely(!dataCount)) {
	// single span - fast path - can be passed directly
	NodeRef head = this->head();
	auto span = head->span();
	span.trunc(dataLen);
	data(span);
      } else {
	// multiple spans - need gathering into contiguous scratch buffer
	using Scratch = ZtArray<uint8_t, ZtArrayHeapID<HeapID>>;
	if (ZuUnlikely(dataLen > UINT_MAX)) return -1;
	unsigned dataSize = unsigned(dataLen);
	auto scratch = ZmScratch(
	  uint8_t, dataSize, typename Scratch::VHeap);
	auto i = m_queue.citer();
	while (dataLen) {
	  auto node = i();
	  auto span = node->span();
	  if (span.length() > dataLen) span.trunc(dataLen);
	  scratch << span;
	  dataLen -= span.length();
	}
	data(scratch.span());
      }
    }

    while (count--) m_queue.shift();
    NodeRef head = this->head();
    if (consumed < head->length)
      head->advance(consumed);
    else
      m_queue.shift();
    m_length -= total;
    return total;
  }

  // Detach one complete frame.  A frame wholly occupying the head buffer is
  // returned unchanged.  At a coalesced boundary, copy the smaller of the
  // frame or trailing remainder.  A fragmented frame is copied directly into
  // one final pooled buffer.
  template <typename Frame, typename Alloc>
  int64_t extract(Frame &&frame, Alloc &&alloc, ZmRef<ZiIOBuf> &out) {
    return extract_<false>(ZuFwd<Frame>(frame), ZuFwd<Alloc>(alloc), nullptr, out);
  }

  // Explicit shared-view path. sliceAlloc(source, data, length) must authorize
  // each descriptor and return a queue-compatible node or null. Both views are
  // prepared before the source is removed, preserving refusal atomicity.
  template <typename Frame, typename Alloc, typename SliceAlloc>
  int64_t extractShared(Frame &&frame, Alloc &&alloc, SliceAlloc &&sliceAlloc,
      ZmRef<ZiIOBuf> &out) {
    return extract_<true>(ZuFwd<Frame>(frame), ZuFwd<Alloc>(alloc),
      ZuFwd<SliceAlloc>(sliceAlloc), out);
  }

private:
  template <bool Shared, typename Frame, typename Alloc, typename SliceAlloc>
  int64_t extract_(Frame &&frame, Alloc &&alloc, SliceAlloc &&sliceAlloc,
      ZmRef<ZiIOBuf> &out) {
    out = nullptr;
    RxFramePos pos;
    int64_t framed = scan_(ZuFwd<Frame>(frame), pos);
    if (framed <= 0) return framed;
    uint64_t total = pos.total;
    if (ZuUnlikely(total > UINT32_MAX)) return -1;
    unsigned consumed = pos.length;
    unsigned count = unsigned(pos.count);
    unsigned length = unsigned(total);
    if (!count) {
      NodeRef node = head();
      if (ZuUnlikely(consumed < node->length)) {
	unsigned right = node->length - consumed;
	if constexpr (Shared) {
	  typename Queue::Node *source;
	  if constexpr (Locked) source = node.ptr();
	  else source = node;
	  auto frame = sliceAlloc(source, node->span().data(), consumed);
	  if (ZuUnlikely(!frame)) return -1;
	  auto tail = sliceAlloc(source, node->span().data() + consumed, right);
	  if (ZuUnlikely(!tail)) return -1;
	  out = ZuMv(frame);
	  m_queue.shift();
	  m_queue.unshiftNode(ZuMv(tail));
	} else if (consumed <= right) {
	  auto frame = alloc();
	  if (ZuUnlikely(!frame)) return -1;
	  frame->alloc(consumed);
	  frame->append(node->span().data(), consumed);
	  out = ZuMv(frame);
	  node->advance(consumed);
	} else {
	  ZmRef<typename Queue::Node> next = alloc();
	  if (ZuUnlikely(!next)) return -1;
	  next->alloc(right);
	  next->append(node->span().data() + consumed, right);
	  node->length = consumed;
	  out = m_queue.shift();
	  m_queue.unshiftNode(ZuMv(next));
	}
      } else {
	out = m_queue.shift();
      }
      m_length -= length;
      return length;
    }

    auto buf = alloc();
    if (ZuUnlikely(!buf)) return -1;
    buf->alloc(length);
    {
      unsigned remaining = length;
      auto i = m_queue.citer();
      while (remaining) {
	auto node = i();
	auto span = node->span();
	if (span.length() > remaining) span.trunc(remaining);
	buf->append(span);
	remaining -= span.length();
      }
    }
    while (count--) m_queue.shift();
    NodeRef node = head();
    if (consumed < node->length)
      node->advance(consumed);
    else
      m_queue.shift();
    out = ZuMv(buf);
    m_length -= length;
    return length;
  }

public:

  // Atomically consume one complete wire frame and append its decoded payload
  // to dst.  head/tail bytes are framing.  srcAlloc/dstAlloc provision a
  // boundary split for the queue which retains the copied side.
  template <typename Frame,
    typename SrcAlloc, typename DstAlloc, typename Transform = RxPass>
  int64_t splice(
    RxStream &dst, Frame &&frame,
    SrcAlloc &&srcAlloc, DstAlloc &&dstAlloc,
    uint64_t headLen = 0, uint64_t tailLen = 0,
    Transform &&transform = {})
  {
    RxFramePos pos;
    int64_t framed = scan_(ZuFwd<Frame>(frame), pos);
    if (framed <= 0) return framed;
    uint64_t total = pos.total;
    if (ZuUnlikely(headLen > total || tailLen > total - headLen))
      return -1;
    uint64_t payloadLen = total - (headLen + tailLen);
    if (!payloadLen) {
      discard_(total);
      return int64_t(total);
    }

    uint64_t payloadEnd = headLen + payloadLen;
    ZiIOBuf *boundary = nullptr;
    unsigned startOff = 0, endOff = 0;
    {
      uint64_t offset = 0;
      auto i = m_queue.citer();
      while (auto node = i()) {
	uint64_t next = offset + node->length;
	if (payloadEnd < next) {
	  boundary = node;
	  endOff = unsigned(payloadEnd - offset);
	  if (headLen > offset) startOff = unsigned(headLen - offset);
	  break;
	}
	offset = next;
      }
    }

    using NodeRef_ = Queue::NodeRef;
    NodeRef_ srcSplit;
    NodeRef_ dstSplit;
    bool copyPayload = false;
    if (boundary) {
      unsigned payloadPart = endOff - startOff;
      unsigned right = boundary->length - endOff;
      copyPayload = payloadPart <= right;
      if (copyPayload) {
	dstSplit = dstAlloc();
	if (ZuUnlikely(!dstSplit || !dstSplit->ensure(payloadPart))) return -1;
	dstSplit->append(boundary->data() + startOff, payloadPart);
      } else {
	srcSplit = srcAlloc();
	if (ZuUnlikely(!srcSplit || !srcSplit->ensure(right))) return -1;
	srcSplit->append(boundary->data() + endOff, right);
      }
    }

    discard_(headLen);
    uint64_t remaining = payloadLen;
    while (remaining) {
      NodeRef node = head();
      if (remaining >= node->length) {
	unsigned length = node->length;
	transform(node->span());
	auto moved = m_queue.shift();
	m_length -= length;
	dst.push(ZuMv(moved));
	remaining -= length;
	continue;
      }

      unsigned length = unsigned(remaining);
      if (copyPayload) {
	transform(dstSplit->span());
	dst.push(ZuMv(dstSplit));
	advance(length);
      } else {
	node->length = length;
	transform(node->span());
	auto moved = m_queue.shift();
	m_length -= length;
	m_queue.unshiftNode(ZuMv(srcSplit));
	dst.push(ZuMv(moved));
      }
      remaining = 0;
    }
    discard_(tailLen);
    return int64_t(total);
  }

  bool empty() const { return !head(); }

  bool operator !() const { return empty(); }
  ZuOpBool

private:

  template <typename Frame>
  int64_t scan_(Frame &&frame, RxFramePos &pos, uint64_t offset = 0) {
    if (ZuUnlikely(offset > m_length)) return -1;
    auto i = m_queue.citer();
    while (auto node = i()) {
      auto span = node->span();
      if (offset >= span.length()) {
	offset -= span.length();
	++pos.count;
	pos.total += span.length();
	continue;
      }
      unsigned skipped = unsigned(offset);
      if (skipped) {
	span.offset(skipped);
	pos.total += skipped;
	offset = 0;
      }
      int64_t n = frame(span);
      if (ZuUnlikely(n < 0)) return n;
      if (n) {
	if (ZuUnlikely(uint64_t(n) > span.length())) return -1;
	if (ZuUnlikely(pos.total > uint64_t(INT64_MAX) - uint64_t(n)))
	  return -1;
	pos.length = skipped + unsigned(n);
	pos.total += uint64_t(n);
	return int64_t(pos.total);
      }
      if (ZuUnlikely(pos.total > uint64_t(INT64_MAX) - span.length()))
	return -1;
      ++pos.count;
      pos.total += span.length();
    }
    return 0;
  }

  void discard_(uint64_t length) {
    advance(length);
  }

  Queue			m_queue;
  uint64_t		m_length = 0;
};

// Receive-side protocol geometry. Each layer adds its framing head/tail room
// to the complete requirement exposed by the layer below it. The outermost
// values are passed to the lowest pooled-buffer allocation boundary.
template <typename Below>
class RxLayer {
  RxLayer(const RxLayer &) = delete;
  RxLayer &operator =(const RxLayer &) = delete;

public:
  RxLayer(Below &below, unsigned headRoom, unsigned tailRoom) :
    m_below{below},
    m_headRoom{headRoom}, m_tailRoom{tailRoom}
  {
    ZmAssert(m_headRoom <= UINT_MAX - below.headRoom());
    ZmAssert(m_tailRoom <= UINT_MAX - below.tailRoom());
    m_headRoom += below.headRoom();
    m_tailRoom += below.tailRoom();
    ZmAssert(m_headRoom <= maxSize());
    ZmAssert(m_tailRoom <= maxSize() - m_headRoom);
  }
  unsigned maxSize() const { return m_below.maxSize(); }
  unsigned headRoom() const { return m_headRoom; }
  unsigned tailRoom() const { return m_tailRoom; }

private:
  Below			&m_below;
  unsigned		m_headRoom;
  unsigned		m_tailRoom;
};

} // Zi

template <typename Queue>
using ZiRxStream = Zi::RxStream<Queue>;

template <typename Below>
using ZiRxLayer = Zi::RxLayer<Below>;

#endif /* ZiRxStream_HH */

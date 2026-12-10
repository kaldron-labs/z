//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Pooled FIX frame extraction from TCP/TLS receive streams

#ifndef ZfixRxFramer_HH
#define ZfixRxFramer_HH

#ifndef ZfixLib_HH
#include <zof/ZfixLib.hh>
#endif

#include <string.h>

#include <zof/ZmRef.hh>
#include <zof/ZiIOBuf.hh>
#include <zof/ZiRxStream.hh>
#include <zof/ZfixDispatch.hh>
#include <zof/ZfixFrame.hh>
#include <zof/ZfixRxMsg.hh>
#include <zof/ZfixSBE.hh>

namespace Zfix {

namespace RxFraming_ {

template <typename Stream, typename Alloc, typename SliceAlloc>
int64_t extract(
  Stream &stream, uint64_t length,
  Alloc &&alloc, SliceAlloc &&sliceAlloc, ZmRef<ZiIOBuf> &out)
{
  uint64_t remaining = length;
  auto frameEnd = [&remaining](auto span) -> int64_t {
    if (span.length() >= remaining) return int64_t(remaining);
    remaining -= span.length();
    return 0;
  };
  if constexpr (ZuIsSame<ZuDecay<SliceAlloc>, decltype(nullptr)>{})
    return stream.extract(frameEnd, ZuFwd<Alloc>(alloc), out);
  else
    return stream.extractShared(
      frameEnd, ZuFwd<Alloc>(alloc), ZuFwd<SliceAlloc>(sliceAlloc), out);
}

} // RxFraming_

// Rx-owned, reset for each physical connection. next_ returns 1 for one
// detached frame, 0 for incomplete input and -1 for a sticky framing error.
// Alloc supplies a queue-compatible pooled buffer. The caller retains a
// completed frame across admission pauses and must not call next_ until that
// frame is consumed. Reset only after abandoning the old stream on disconnect.
// Complete input uses RxStream::extract's detach/smaller-side-copy policy,
// or its explicit shared-view path when the caller budgets slice descriptors.
// Fragmented input is gathered once directly into its final pooled buffer.
// An optional view borrows that output buffer and reuses the validated offsets.
class RxFramer {
public:
  explicit RxFramer(Fmt::Limits limits = {}) : m_framer{limits} { }

  const Fmt::Limits &limits() const { return m_framer.limits(); }
  const Fmt::Error &error_() const { return m_error; }

  void reset_() {
    m_prefix = nullptr; m_expected = 0; m_error = {}; m_framer.reset();
  }

  template <typename Stream, typename Alloc>
  int next_(Stream &stream, Alloc &&alloc, ZmRef<ZiIOBuf> &out,
      Fmt::FrameView *view = nullptr) {
    return next_0(stream, ZuFwd<Alloc>(alloc), nullptr, out, view);
  }

  template <typename Stream, typename Alloc, typename SliceAlloc>
  int nextShared_(Stream &stream, Alloc &&alloc, SliceAlloc &&sliceAlloc,
      ZmRef<ZiIOBuf> &out, Fmt::FrameView *view = nullptr) {
    return next_0(stream, ZuFwd<Alloc>(alloc),
      ZuFwd<SliceAlloc>(sliceAlloc), out, view);
  }

private:
  template <typename Stream, typename Alloc, typename SliceAlloc>
  int next_0(Stream &stream, Alloc &&alloc, SliceAlloc &&sliceAlloc,
      ZmRef<ZiIOBuf> &out, Fmt::FrameView *view) {
    out = nullptr;
    if (view) *view = {};
    Fmt::FrameView parsed;
    if (m_error) return -1;
    if (!stream) return 0;
    bool validated = false;
    if (!m_prefix && !m_expected) {
      auto span = stream.span();
      auto r = Fmt::frame(ZuCSpan{span}, m_framer.limits());
      if (r.error) return fail(r.error);
      m_expected = r.expected;
      validated = r.state == Fmt::FrameState::Complete;
      if (validated) parsed = r.view;
    }
    if (!m_expected) {
      if (!m_prefix) {
	m_prefix = alloc();
	if (!m_prefix) return fail({Fmt::ErrorCode::Output});
      }
      // Only the leading 8/9 fields need gathering to learn the full length.
      // Append spans up to each field boundary, then inspect the prefix.
      Zi::RxFramePos pos;

      unsigned frameBytes = m_framer.limits().frameBytes;
      stream.scan([this, frameBytes](auto span) -> int64_t {
	unsigned used = 0, length = span.length();
	while (used < length) {
	  if (m_prefix->length >= frameBytes) {
	    m_error = {Fmt::ErrorCode::Size}; return -1;
	  }
	  unsigned n = length - used, available = frameBytes - m_prefix->length;
	  if (n > available) n = available;
	  auto data = span.data() + used;
	  auto end = static_cast<const uint8_t *>(memchr(data, '\1', n));
	  if (end) n = unsigned(end - data) + 1;
	  if (!m_prefix->append(data, n)) {
	    m_error = {Fmt::ErrorCode::Output}; return -1;
	  }
	  used += n;
	  auto r = m_framer.scan(ZuCSpan{m_prefix->cspan()});
	  if (r.error) { m_error = r.error; return -1; }
	  if (r.expected) { m_expected = r.expected; return used; }
	}
	return 0;
      }, pos, m_prefix->length);
      if (m_error) return -1;
      if (!m_expected) return 0;
    }
    if (stream.length() < m_expected) return 0;
    if (m_prefix) {
      // The gathered envelope already occupies the final pooled buffer.
      // Copy only the remaining bytes, then retire the stream's fragments.
      unsigned prefix = m_prefix->length;
      // BodyLength is final: retain extract()'s exact jumbo allocation size.
      if (!m_prefix->ensure<[](unsigned, unsigned n) { return n; }>(m_expected))
	return fail({Fmt::ErrorCode::Output});
      auto n = stream.each(prefix, m_expected - prefix, [this](auto span) -> int64_t {
	return m_prefix->append(span) ? int64_t(span.length()) : -1;
      });
      if (n < 0) return fail({Fmt::ErrorCode::Output});
      stream.advance(m_expected);
      out = ZuMv(m_prefix);
    } else {
      auto n = RxFraming_::extract(
	stream, m_expected, ZuFwd<Alloc>(alloc), ZuFwd<SliceAlloc>(sliceAlloc), out);
      if (n < 0) return fail({Fmt::ErrorCode::Output});
      if (!n) return 0;
    }
    if (!validated) {
      auto r = Fmt::frame(ZuCSpan{out->cspan()}, m_framer.limits());
      if (r.error) { out = nullptr; return fail(r.error); }
      parsed = r.view;
    }
    if (view) {
      // Extraction may have copied or sliced the validated head buffer.
      // Rebase validated offsets without repeating the checksum traversal.
      auto bytes = ZuCSpan{out->cspan()};
      auto rebase = [old = parsed.wire.data(), data = bytes.data()](ZuCSpan span) {
	return ZuCSpan{data + (span.data() - old), span.length()};
      };
      parsed.beginString = rebase(parsed.beginString);
      parsed.msgType = rebase(parsed.msgType); parsed.content = rebase(parsed.content);
      parsed.wire = bytes; *view = parsed;
    }
    m_expected = 0; m_framer.reset();
    return 1;
  }

private:
  int fail(Fmt::Error error) { m_error = error; return -1; }

  // Rx thread exclusive; immutable limits belong to the embedded framer.
  Fmt::Framer		m_framer;
  ZmRef<ZiIOBuf>	m_prefix;
  unsigned		m_expected = 0;
  Fmt::Error		m_error;
};

// Peek never consumes the native stream, so a pending FIXP handshake can
// choose a logical link without moving its frame or the coalesced suffix.
template <typename Framing>
class SBERxFramer {
public:
  using FrameInfo = ZfixSBE::FrameInfo;

  explicit SBERxFramer(Fmt::Limits limits = {}) : m_cap{limits.frameBytes} { }
  explicit SBERxFramer(uint64_t frameBytes) :
      m_cap{frameBytes > UINT_MAX ? UINT_MAX : frameBytes} { }

  uint64_t capacity() const { return m_cap; }
  const ZfixSBE::Result &error_() const { return m_error; }
  void reset_() { m_error = {}; }

  template <typename Stream>
  int inspect_(Stream &stream, FrameInfo &info) {
    info = {};
    if (!m_error) return -1;
    if (stream.length() < Framing::HeaderLength) return 0;
    auto span = stream.span();
    if (span.length() >= Framing::HeaderLength) {
      m_error = Framing::inspect(span, m_cap, info);
    } else {
      typename Framing::HeaderType hdr;
      auto first = reinterpret_cast<uint8_t *>(&hdr);
      auto copied = stream.copy(0, ZuSpan<uint8_t>{first, sizeof(hdr)});
      if (copied != sizeof(hdr)) return fail({ZfixSBE::Status::Truncated, copied, 0});
      m_error = Framing::inspectHeader(hdr, m_cap, info);
    }
    if (!m_error) return -1;
    return stream.length() >= info.length ? 1 : 0;
  }

  template <typename Stream, typename Alloc>
  int next_(Stream &stream, Alloc &&alloc, ZmRef<ZiIOBuf> &out, FrameInfo *info = nullptr) {
    return next_0(stream, ZuFwd<Alloc>(alloc), nullptr, out, info);
  }

  template <typename Stream, typename Alloc, typename SliceAlloc>
  int nextShared_(
    Stream &stream, Alloc &&alloc, SliceAlloc &&sliceAlloc,
    ZmRef<ZiIOBuf> &out, FrameInfo *info = nullptr)
  {
    return next_0(stream, ZuFwd<Alloc>(alloc), ZuFwd<SliceAlloc>(sliceAlloc), out, info);
  }

private:
  template <typename Stream, typename Alloc, typename SliceAlloc>
  int next_0(
    Stream &stream, Alloc &&alloc, SliceAlloc &&sliceAlloc,
    ZmRef<ZiIOBuf> &out, FrameInfo *info)
  {
    out = nullptr;
    if (info) *info = {};
    FrameInfo local;
    int status = inspect_(stream, local);
    if (status <= 0) return status;
    auto n = RxFraming_::extract(
      stream, local.length, ZuFwd<Alloc>(alloc), ZuFwd<SliceAlloc>(sliceAlloc), out);
    if (n < 0) return fail({ZfixSBE::Status::Capacity, 0, 0});
    if (!n) return 0;
    if (info) *info = local;
    return 1;
  }

  int fail(ZfixSBE::Result error) { m_error = error; return -1; }

  const uint64_t	m_cap;
  ZfixSBE::Result	m_error;
};

// Inspect the first Logon on an unbound physical connection. The input stays
// in the native stream, with its receive charge, until admission completes.
// The returned fields borrow from the stream or this object's fragment buffer
// and are valid only during the pending receive callback.
class PendingLogon {
public:
  explicit PendingLogon(Fmt::Limits limits) : m_framer{limits} { }

  void reset_() {
    m_buffer = nullptr;
    m_expected = 0;
    m_framer.reset();
  }

  template <typename Stream>
  int inspect_(Stream &stream, Zi::IOBufAllocator *allocator, RxMsg &msg) {
    Fmt::FrameResult r;
    if (!m_buffer) {
      auto head = stream.span();
      r = m_framer.scan(ZuCSpan{head});
      if (r.state != Fmt::FrameState::Incomplete) return decode(r, msg);
      m_expected = r.expected;
      if (head.length() == stream.length()) return 0;
      m_buffer = allocator->allocBuf();
      if (!m_buffer) return -1;
    }
    auto bound = m_expected ? m_expected : m_framer.limits().frameBytes;
    unsigned length = stream.length() < bound ? unsigned(stream.length()) : bound;
    unsigned offset = m_buffer->length;
    if (!m_buffer->ensure(length)) return -1;
    auto copied = stream.copy(offset,
      ZuSpan<uint8_t>{m_buffer->data() + offset, length - offset});
    m_buffer->length += copied;
    r = m_framer.scan(ZuCSpan{m_buffer->cspan()});
    m_expected = r.expected;
    if (r.state == Fmt::FrameState::Incomplete) return 0;
    return decode(r, msg);
  }

private:
  int decode(const Fmt::FrameResult &r, RxMsg &msg) const {
    if (r.error || r.view.msgType != "A") return -1;
    msg.frame = r.view;
    auto limits = m_framer.limits();
    if (catalogSession<Session::MTs>(msg, limits) ||
	Session::read(msg.frame, msg.control, limits) || !msg.seqNo) return -1;
    return 1;
  }

  Fmt::Framer		m_framer;
  ZmRef<ZiIOBuf>	m_buffer;
  unsigned		m_expected = 0;
};

} // Zfix

#endif /* ZfixRxFramer_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Direct text and binary entries share one tagged block format.

#ifndef ZdfDBBytes_HH
#define ZdfDBBytes_HH

#ifndef ZdfDBLib_HH
#include <zof/ZdfDBLib.hh>
#endif

#include <string.h>

#include <zof/ZuByteSwap.hh>
#include <zof/ZuSpan.hh>

#include <zof/ZdfDBTypes.hh>
#ifdef Zdf_TEST
#include <zof/ZdfDBTest.hh>
#endif

namespace Zcomp { struct Codec; }

namespace ZdfDB {

using namespace Zdf;

enum {
  DirectPrefix = 3,
  DirectMaxTag = 3,
  DirectMaxLength = BlkSize - DirectPrefix,
  DirectMaxCount = BlkSize/DirectPrefix
};

struct DirectEntry {
  uint8_t	tag;
  ZuBSpan	payload;
};

inline unsigned frameDirect(DirectEntry entry, ZuSpan<uint8_t> output)
{
  auto size = DirectPrefix + entry.payload.length();
  if (output.length() < size) return 0;
  auto dst = output.data();
  dst[0] = entry.tag;
  ZuLittleEndian<uint16_t> length = entry.payload.length();
  memcpy(dst + 1, &length, sizeof(length));
  if (entry.payload) memcpy(dst + DirectPrefix, entry.payload.data(), entry.payload.length());
  return size;
}

class DirectEncoder;

template <typename Span_>
class DirectDecoder {
public:
  using Value = DirectEntry;
  using Span = Span_;
  using Encoder = DirectEncoder;

  DirectDecoder() = default;
  DirectDecoder(const uint8_t *start, const uint8_t *end) :
    m_pos{start}, m_end{end} { }

  bool operator !() const { return !m_pos; }
  ZuOpBool

  const uint8_t *pos() const { return m_pos; }
  const uint8_t *end() const { return m_end; }
  unsigned offset() const { return m_offset; }
  void extend(const uint8_t *end) { m_end = end; }

  // Read one entry from a writer-owned or already checked block.
  Value next() {
#ifdef Zdf_TEST
    if (auto test = testState()) ++test->counts.trustedFrames;
#endif
    auto entry = peek();
    advance(entry.payload.length());
    return entry;
  }

  bool read(Value &value) {
#ifdef Zdf_TEST
    if (auto test = testState()) ++test->counts.checkedFrames;
#endif
    if (!m_pos || m_end - m_pos < DirectPrefix) return false;
    auto entry = peek();
    auto length = entry.payload.length();
    if (entry.tag > DirectMaxTag || (entry.tag && !length) ||
	uint64_t(m_end - m_pos - DirectPrefix) < length) return false;
    advance(length);
    value = entry;
    return true;
  }

  bool seek(unsigned count) {
    Value entry;
    while (count--) if (!read(entry)) return false;
    return true;
  }

  // The caller checks tag zero before exposing this shadow.
  static Span span(const Value &entry) { return Span{entry.payload}; }

  // MaxBlkCount denotes success. A trailing byte fails at the declared end.
  static unsigned check(
    ZuBSpan bytes, unsigned count, unsigned requested, DirectDecoder &cursor)
  {
    if (!bytes || bytes.length() > BlkSize || !count || count > DirectMaxCount) return 0;
    DirectDecoder decoder{bytes.data(), bytes.data() + bytes.length()};
    for (unsigned i = 0; i < count; ++i) {
      if (i == requested) cursor = decoder;
      Value entry;
      if (!decoder.read(entry)) return i;
    }
    if (decoder.pos() != decoder.end()) return count;
    if (requested >= count) cursor = decoder;
    return MaxBlkCount;
  }

  static bool validate(ZuBSpan bytes, unsigned count) {
    DirectDecoder cursor;
    return check(bytes, count, 0, cursor) == MaxBlkCount;
  }

private:
  Value peek() const {
    ZuLittleEndian<uint16_t> length;
    memcpy(&length, m_pos + 1, sizeof(length));
    return {*m_pos, {m_pos + DirectPrefix, uint16_t(length)}};
  }

  void advance(unsigned length) {
    m_pos += DirectPrefix + length;
    ++m_offset;
  }

  const uint8_t	*m_pos = nullptr;
  const uint8_t	*m_end = nullptr;
  unsigned	m_offset = 0;
};

using StrDecoder = DirectDecoder<ZuCSpan>;
using ByteDecoder = DirectDecoder<ZuBSpan>;

class DirectEncoder {
public:
  DirectEncoder() = default;
  DirectEncoder(uint8_t *start, uint8_t *end) : m_pos{start}, m_end{end} { }

  template <typename Span>
  DirectEncoder(const DirectDecoder<Span> &decoder, uint8_t *end) :
    m_pos{const_cast<uint8_t *>(decoder.pos())}, m_end{end},
    m_offset{decoder.offset()} { }

  bool operator !() const { return !m_pos; }
  ZuOpBool

  uint8_t *pos() const { return m_pos; }
  uint8_t *end() const { return m_end; }
  unsigned offset() const { return m_offset; }

  bool write(DirectEntry entry, ZuBSpan &written) {
    if (!m_pos) return false;
    auto size = frameDirect(entry, {m_pos, uint64_t(m_end - m_pos)});
#ifdef Zdf_TEST
    if (auto test = testState()) {
      if (!size) ++test->counts.placementRetries;
      else if (entry.payload) {
	++test->counts.appendCopies;
	test->counts.appendBytes += entry.payload.length();
      }
    }
#endif
    if (!size) return false;
    written = {m_pos + DirectPrefix, entry.payload.length()};
    m_pos += size;
    ++m_offset;
    return true;
  }

  // Accept one entry produced by encodeDirect or taken from a validated block.
  bool write(ZuBSpan framed) {
    if (!m_pos || framed.length() < DirectPrefix || m_end < m_pos ||
	uint64_t(m_end - m_pos) < framed.length()) return false;
    memcpy(m_pos, framed.data(), framed.length());
    m_pos += framed.length();
    ++m_offset;
    return true;
  }

  void finish() { }

private:
  uint8_t	*m_pos = nullptr;
  uint8_t	*m_end = nullptr;
  unsigned	m_offset = 0;
};

ZdfDBAPI unsigned directBound(Zcomp::Codec &codec, ZuBSpan input);
ZdfDBAPI bool compressDirect(
  Zcomp::Codec &codec, DirectEntry &entry, uint8_t tag, ZuSpan<uint8_t> scratch);

// Prepare once; the writer can retry placement in a new block.
ZdfDBAPI unsigned encodeDirect(
  uint8_t tag, Zcomp::Codec *codec,
  ZuBSpan input, ZuSpan<uint8_t> output);

// Return the number of decoded bytes or -1 on malformed input.
ZdfDBAPI int decodeDirect(Zcomp::Codec *, DirectEntry, ZuSpan<uint8_t> output);

} // namespace ZdfDB

#endif /* ZdfDBBytes_HH */

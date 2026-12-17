/*
   LZ4 - Fast LZ compression algorithm
   Copyright (C) 2011-2023, Yann Collet.

   BSD 2-Clause License (http://www.opensource.org/licenses/bsd-license.php)

   Redistribution and use in source and binary forms, with or without
   modification, are permitted provided that the following conditions are
   met:

       * Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
       * Redistributions in binary form must reproduce the above
   copyright notice, this list of conditions and the following disclaimer
   in the documentation and/or other materials provided with the
   distribution.

   THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
   "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
   LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
   A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
   OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
   SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
   LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
   DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
   THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
   (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
   OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

   You can contact the author at :
    - LZ4 homepage : http://www.lz4.org
    - LZ4 source repository : https://github.com/lz4/lz4
*/

#include <zof/Zcomp.hh>
#include <zof/ZcompBytes.hh>

#include "ZcompLz4Block.hh"

namespace Zcomp::Lz4 {

enum { MinMatch = 4, LastLiterals = 5, MatchLimit = 12, LengthMask = 15 };

static unsigned hashPosition(const uint8_t *p) noexcept {
  return (readLE<uint32_t>(p) * 2654435761U) >> (32 - HashBits);
}

static unsigned extensionSize(unsigned length) noexcept {
  return length < LengthMask ? 0 : 1 + (length - LengthMask) / 255;
}

static uint8_t *writeLength(uint8_t *dst, unsigned length) noexcept {
  if (length >= LengthMask) {
    length -= LengthMask;
    unsigned extra = length / 255;
    if (extra) {
      memset(dst, 255, extra);
      dst += extra;
    }
    *dst++ = uint8_t(length % 255);
  }
  return dst;
}

static unsigned finishBlock(uint8_t *dst, const uint8_t *src, unsigned size) noexcept
{
  *dst++ = uint8_t((size < LengthMask ? size : LengthMask) << 4);
  auto out = writeLength(dst, size);
  if (size) memcpy(out, src, size);
  return 1 + unsigned(out - dst) + size;
}

template <bool Wrap>
static unsigned encode(
  Table &table, uint8_t *dst, unsigned capacity,
  const uint8_t *src, unsigned size) noexcept
{
  if (size <= MatchLimit) return finishBlock(dst, src, size);
  memset(table, 0, sizeof(table));

  unsigned anchor = 0, pos = 1, written = 0;
  unsigned end = size - MatchLimit;
  unsigned skip = 1U << 6;
  while (pos <= end) {
    unsigned hash = hashPosition(src + pos);
    unsigned match = table[hash];
    table[hash] = uint16_t(pos);
    if constexpr (Wrap) {
      // Reconstruct the nearest preceding position represented by the low bits.
      match |= pos & ~unsigned(UINT16_MAX);
      if (match >= pos) match -= BlockSize;
    }
    if ((Wrap && pos - match > UINT16_MAX) ||
	readLE<uint32_t>(src + match) != readLE<uint32_t>(src + pos)) {
      pos += skip++ >> 6;
      continue;
    }
    while (pos > anchor && match && src[pos - 1] == src[match - 1]) {
      --pos;
      --match;
    }

    unsigned offset = pos - match;
    unsigned literals = pos - anchor;
    unsigned extraMatch = matchLen(
      src + pos + MinMatch, src + match + MinMatch,
      size - LastLiterals - pos - MinMatch);
    unsigned seqSize =
      1 + extensionSize(literals) + literals + 2 + extensionSize(extraMatch);
    if (seqSize > capacity - written) return 0;

    auto out = dst + written;
    *out++ = uint8_t(
      (literals < LengthMask ? literals : LengthMask) << 4 |
      (extraMatch < LengthMask ? extraMatch : LengthMask));
    out = writeLength(out, literals);
    if (literals) memcpy(out, src + anchor, literals);
    out += literals;
    writeLE(out, uint16_t(offset));
    writeLength(out + 2, extraMatch);
    written += seqSize;

    pos += MinMatch + extraMatch;
    table[hashPosition(src + pos - 2)] = uint16_t(pos - 2);
    anchor = pos;
    skip = 1U << 6;
  }

  unsigned literals = size - anchor;
  unsigned tailSize = 1 + extensionSize(literals) + literals;
  if (tailSize > capacity - written) return 0;
  return written + finishBlock(dst + written, src + anchor, literals);
}

unsigned encodeBlock(
  Table &table, uint8_t *dst, const uint8_t *src, unsigned size) noexcept
{
  // The frame falls back to stored bytes if compression cannot shrink this block.
  return size > MatchLimit ? encode<false>(table, dst, size - 1, src, size) : 0;
}

unsigned encodeRawBlock(
  Table &table, uint8_t *dst, unsigned capacity,
  const uint8_t *src, unsigned size) noexcept
{
  if (auto written = encode<true>(table, dst, capacity, src, size)) return written;
  return finishBlock(dst, src, size);
}

static bool readLength(
  const uint8_t *&src, const uint8_t *end, unsigned &length) noexcept
{
  if (length == LengthMask) {
    unsigned extension;
    do {
      if (src == end) return false;
      extension = *src++;
      if (length > UINT32_MAX - extension) return false;
      length += extension;
    } while (extension == 255);
  }
  return true;
}

int64_t decodeBlock(
  uint8_t *dst, unsigned capacity, unsigned maxBlock,
  unsigned history, int limitError,
  const uint8_t *src, unsigned size) noexcept
{
  const auto end = src + size;
  unsigned written = 0, lastMatch = 0;
  bool matched = false;
  while (src < end) {
    unsigned token = *src++;
    unsigned literals = token >> 4;
    if (!readLength(src, end, literals) || literals > unsigned(end - src))
      return Error::Invalid;
    const auto literalSrc = src;
    src += literals;
    unsigned matchLength = 0, offset = 0;
    if (src != end) {
      if (end - src < 2) return Error::Invalid;
      offset = readLE<uint16_t>(src);
      src += 2;
      if (!offset || offset > uint64_t(history) + written + literals)
	return Error::Invalid;
      matchLength = token & LengthMask;
      if (!readLength(src, end, matchLength) || src == end) return Error::Invalid;
      if (matchLength > UINT32_MAX - MinMatch) return Error::Invalid;
      matchLength += MinMatch;
    } else if (matched &&
	       (literals < LastLiterals || written - lastMatch + literals < MatchLimit)) {
      return Error::Invalid;
    }

    uint64_t seqSize = uint64_t(literals) + matchLength;
    if (seqSize > capacity - written)
      return seqSize > maxBlock - written ? Error::Invalid : limitError;
    if (literals) memcpy(dst + written, literalSrc, literals);
    written += literals;
    if (!matchLength) return written;
    lastMatch = written;
    matched = true;
    copyMatch(dst + written, offset, matchLength);
    written += matchLength;
  }
  return Error::Invalid;
}

} // namespace Zcomp::Lz4

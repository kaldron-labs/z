/*
 * LZ4 auto-framing library
 * Copyright (C) 2011-2016, Yann Collet.
 *
 * BSD 2-Clause License (http://www.opensource.org/licenses/bsd-license.php)
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above
 *   copyright notice, this list of conditions and the following disclaimer
 *   in the documentation and/or other materials provided with the
 *   distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * You can contact the author at :
 * - LZ4 homepage : http://www.lz4.org
 * - LZ4 source repository : https://github.com/lz4/lz4
 */

/*
*  xxHash - Fast Hash algorithm
*  Copyright (C) 2012-2016, Yann Collet
*
*  BSD 2-Clause License (http://www.opensource.org/licenses/bsd-license.php)
*
*  Redistribution and use in source and binary forms, with or without
*  modification, are permitted provided that the following conditions are
*  met:
*
*  * Redistributions of source code must retain the above copyright
*  notice, this list of conditions and the following disclaimer.
*  * Redistributions in binary form must reproduce the above
*  copyright notice, this list of conditions and the following disclaimer
*  in the documentation and/or other materials provided with the
*  distribution.
*
*  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
*  "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
*  LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
*  A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
*  OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
*  SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
*  LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
*  DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
*  THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
*  (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
*  OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*
*  You can contact the author at :
*  - xxHash homepage: http://www.xxhash.com
*  - xxHash source repository : https://github.com/Cyan4973/xxHash
*/

#include <zof/ZmHeap.hh>

#include <zof/Zcomp.hh>
#include <zof/ZcompBytes.hh>

#include "ZcompLz4Block.hh"

namespace Zcomp::Lz4 {

static constexpr uint32_t Magic = 0x184d2204;
static constexpr uint32_t Stored = uint32_t(1) << 31;
static constexpr uint8_t EncodeFlags = 0x60; // version 1, independent blocks
static constexpr uint8_t EncodeBlockID = 0x40; // 64 KiB

static constexpr uint32_t Prime1 = 2654435761U;
static constexpr uint32_t Prime2 = 2246822519U;
static constexpr uint32_t Prime3 = 3266489917U;
static constexpr uint32_t Prime4 = 668265263U;
static constexpr uint32_t Prime5 = 374761393U;

static inline uint32_t rotate(uint32_t v, unsigned n) noexcept {
  return (v << n) | (v >> (32 - n));
}

static inline uint32_t checksumRound(uint32_t seed, const uint8_t *p) noexcept {
  return rotate(seed + readLE<uint32_t>(p) * Prime2, 13) * Prime1;
}

static uint32_t checksum(const uint8_t *p, unsigned length) noexcept {
  uint32_t hash = Prime5;
  unsigned left = length;
  if (left >= 16) {
    uint32_t a = Prime1 + Prime2, b = Prime2, c = 0, d = 0U - Prime1;
    do {
      a = checksumRound(a, p);
      b = checksumRound(b, p + 4);
      c = checksumRound(c, p + 8);
      d = checksumRound(d, p + 12);
      p += 16;
      left -= 16;
    } while (left >= 16);
    hash = rotate(a, 1) + rotate(b, 7) + rotate(c, 12) + rotate(d, 18);
  }
  hash += length;
  while (left >= 4) {
    hash = rotate(hash + readLE<uint32_t>(p) * Prime3, 17) * Prime4;
    p += 4;
    left -= 4;
  }
  for (; left; --left) hash = rotate(hash + *p++ * Prime5, 11) * Prime1;

  hash ^= hash >> 15;
  hash *= Prime2;
  hash ^= hash >> 13;
  hash *= Prime3;
  return hash ^ (hash >> 16);
}

struct Lz4Header {
  int64_t	contentSize; // negative when the content-size field is absent
  unsigned	length;
  unsigned	maxBlock;
  bool		independent;
  bool		blockChecksum;
  bool		contentChecksum;
};

static int readHeader(Lz4Header &header, ZuBSpan src) noexcept {
  auto p = src.data();
  uint64_t length = src.length();
  if (length < 4) return Error::Invalid;
  uint32_t magic = readLE<uint32_t>(p);
  if ((magic & 0xfffffff0U) == 0x184d2a50U) return Error::Unsupported;
  if (magic != Magic || length < 7) return Error::Invalid;
  unsigned flags = p[4], descriptor = p[5];
  if ((flags >> 6) != 1 || (flags & 0x02U) || (descriptor & 0x8fU))
    return Error::Invalid;
  unsigned blockID = descriptor >> 4;
  if (blockID < 4 || blockID > 7) return Error::Invalid;

  bool dictionary = flags & 0x01U;
  bool hasSize = flags & 0x08U;
  header.length = 7 + (hasSize ? 8 : 0) + (dictionary ? 4 : 0);
  if (length < header.length) return Error::Invalid;
  if (uint8_t(checksum(p + 4, header.length - 5) >> 8) != p[header.length - 1])
    return Error::Invalid;
  if (dictionary) return Error::Unsupported;

  uint64_t contentSize = hasSize ? readLE<uint64_t>(p + 6) : 0;
  if (contentSize > UINT32_MAX) return Error::Overflow;
  header.contentSize = hasSize ? int64_t(contentSize) : -1;
  header.maxBlock = BlockSize << ((blockID - 4) * 2);
  header.independent = flags & 0x20U;
  header.blockChecksum = flags & 0x10U;
  header.contentChecksum = flags & 0x04U;
  return 0;
}

struct Lz4Work : public ZmHeap<Lz4Work> {
friend inline ZuStringT<"Zcomp.Lz4.Work"> ZmHeapID(Lz4Work *);

  Table	table;
};

class Lz4Codec final : public ZmHeap<Lz4Codec>, public Codec {
friend inline ZuStringT<"Zcomp.Lz4"> ZmHeapID(Lz4Codec *);

public:
  ~Lz4Codec() override { final(); }

  Kind::T kind() const noexcept override { return Kind::Lz4; }

  ZeException init() override {
    if (!m_work) m_work = new Lz4Work;
    return {};
  }
  void final() override {
    delete m_work;
    m_work = nullptr;
  }

  int64_t compressLen(uint64_t n) const noexcept override {
    if (n > UINT32_MAX) return Error::Overflow;
    uint64_t blocks = (n >> 16) + ((n & 0xffffU) != 0);
    uint64_t bound = 7 + n + 4 * blocks + 4;
    if (bound > UINT32_MAX) return Error::Overflow;
    return int64_t(bound);
  }

  int64_t decompressLen(ZuBSpan src) const noexcept override {
    if (src.length() > UINT32_MAX) return Error::Overflow;
    Lz4Header header;
    if (int status = readHeader(header, src)) return status;
    if (header.contentSize >= 0) return header.contentSize;
    uint64_t bound = src.length() << 8;
    return bound > UINT32_MAX ? UINT32_MAX : int64_t(bound);
  }

  int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    if (dst.length() > UINT32_MAX) return Error::Overflow;
    int64_t bound = compressLen(src.length());
    if (bound < 0) return bound;
    if (dst.length() < uint64_t(bound)) return Error::Capacity;

    auto out = dst.data();
    auto in = src.data();
    writeLE(out, Magic);
    out[4] = EncodeFlags;
    out[5] = EncodeBlockID;
    out[6] = uint8_t(checksum(out + 4, 2) >> 8);
    unsigned written = 7;
    unsigned left = unsigned(src.length());
    while (left) {
      auto block = out + written;
      unsigned size = left < BlockSize ? left : BlockSize;
      unsigned encoded = encodeBlock(m_work->table, block + 4, in, size);
      if (encoded) {
	writeLE(block, uint32_t(encoded));
      } else {
	writeLE(block, Stored | size);
	memcpy(block + 4, in, size);
	encoded = size;
      }
      written += 4 + encoded;
      in += size;
      left -= size;
    }
    writeLE(out + written, uint32_t(0));
    return written + 4;
  }

  int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    if (dst.length() > UINT32_MAX || src.length() > UINT32_MAX) return Error::Overflow;
    Lz4Header header;
    if (int status = readHeader(header, src)) return status;
    unsigned capacity = unsigned(dst.length());
    if (header.contentSize >= 0) {
      if (header.contentSize > capacity) return Error::Capacity;
      capacity = header.contentSize;
    }

    auto p = src.data() + header.length;
    unsigned left = unsigned(src.length()) - header.length;
    unsigned written = 0;
    while (left >= 4) {
      uint32_t block = readLE<uint32_t>(p);
      p += 4;
      left -= 4;
      if (!block) {
	if (header.contentSize >= 0 && written != header.contentSize) return Error::Invalid;
	if (header.contentChecksum) {
	  if (left != 4 || readLE<uint32_t>(p) != checksum(dst.data(), written))
	    return Error::Invalid;
	} else if (left) {
	  return Error::Invalid;
	}
	return written;
      }

      unsigned size = block & ~Stored;
      unsigned trailer = header.blockChecksum ? 4 : 0;
      if (size > header.maxBlock || left < size + trailer)
	return Error::Invalid;
      if (header.blockChecksum && readLE<uint32_t>(p + size) != checksum(p, size))
	return Error::Invalid;

      unsigned remaining = capacity - written;
      int limitError = header.contentSize >= 0 ? Error::Invalid : Error::Capacity;
      if (block & Stored) {
	if (size > remaining) return limitError;
	if (size) memcpy(dst.data() + written, p, size);
	written += size;
      } else {
	if (remaining > header.maxBlock) remaining = header.maxBlock;
	auto blockDst = dst.data();
	if (written) blockDst += written;
	int64_t count = decodeBlock(
	  blockDst, remaining, header.maxBlock,
	  header.independent ? 0 : written, limitError, p, size);
	if (count < 0) return count;
	written += unsigned(count);
      }
      p += size + trailer;
      left -= size + trailer;
    }
    return Error::Invalid;
  }

  int64_t compressBlockLen(uint64_t n) const noexcept override {
    if (n > 0x7e000000U) return Error::Overflow;
    return n + n/255 + 16;
  }

  int64_t compressBlock(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    if (dst.length() > UINT32_MAX) return Error::Overflow;
    auto bound = compressBlockLen(src.length());
    if (bound < 0) return bound;
    if (dst.length() < uint64_t(bound)) return Error::Capacity;
    return encodeRawBlock(m_work->table, dst.data(), dst.length(), src.data(), src.length());
  }

  int64_t decompressBlock(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    if (dst.length() > UINT32_MAX || src.length() > UINT32_MAX) return Error::Overflow;
    if (!src) return Error::Invalid;
    return decodeBlock(dst.data(), dst.length(), UINT32_MAX, 0,
      Error::Capacity, src.data(), src.length());
  }

private:
  Lz4Work	*m_work = nullptr;
};

} // namespace Zcomp::Lz4

extern "C" ZuExport_API Zcomp::Codec *ZcompPlugin() {
  return new Zcomp::Lz4::Lz4Codec;
}

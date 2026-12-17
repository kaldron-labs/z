//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

/*
Copyright 2011, Google Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

  * Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.
  * Redistributions in binary form must reproduce the above
copyright notice, this list of conditions and the following disclaimer
in the documentation and/or other materials provided with the
distribution.
  * Neither the name of Google Inc. nor the names of its
contributors may be used to endorse or promote products derived from
this software without specific prior written permission.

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

File modified for the Linux Kernel by
Zeev Tarantov <zeev.tarantov@gmail.com>

File modified for Sereal by
Steffen Mueller <smueller@cpan.org>
*/

// Raw block algorithms adapted from csnappy_compress.c and csnappy_decompress.c.

#include <string.h>

#include <zof/Zcomp.hh>
#include <zof/ZcompBytes.hh>

#include "ZcompSnappyBlock.hh"

namespace Zcomp::Snappy {

static constexpr unsigned FragmentSize = 1U << 15;
static constexpr unsigned InputMargin = 15;

static unsigned hash(uint32_t word) noexcept {
  return (word * 0x1e35a7bdU) >> 18;
}

static uint8_t *emitLiteral(
  uint8_t *dst, const uint8_t *src, unsigned length) noexcept
{
  auto n = length - 1;
  if (n < 60) {
    *dst++ = uint8_t(n << 2);
  } else {
    auto tag = dst++;
    unsigned width = 0;
    do {
      *dst++ = uint8_t(n);
      ++width;
    } while (n >>= 8);
    *tag = uint8_t((59 + width) << 2);
  }
  memcpy(dst, src, length);
  return dst + length;
}

static uint8_t *emitCopyTag(
  uint8_t *dst, unsigned offset, unsigned length) noexcept
{
  if (length < 12 && offset < 2048) {
    *dst++ = uint8_t(1 | ((length - 4) << 2) | ((offset >> 8) << 5));
    *dst++ = uint8_t(offset);
  } else {
    *dst++ = uint8_t(2 | ((length - 1) << 2));
    auto trailer = ZuLE(uint16_t(offset));
    memcpy(dst, &trailer, sizeof(trailer));
    dst += sizeof(trailer);
  }
  return dst;
}

static uint8_t *emitCopy(
  uint8_t *dst, unsigned offset, unsigned length) noexcept
{
  while (length >= 68) {
    dst = emitCopyTag(dst, offset, 64);
    length -= 64;
  }
  if (length > 64) {
    dst = emitCopyTag(dst, offset, 60);
    length -= 60;
  }
  return emitCopyTag(dst, offset, length);
}

static uint8_t *encodeFragment(
  uint8_t *dst, const uint8_t *src, unsigned length, uint16_t *table) noexcept
{
  if (length <= InputMargin) return emitLiteral(dst, src, length);
  memset(table, 0, TableSize * sizeof(*table));
  const auto limit = length - InputMargin;
  unsigned literal = 0, pos = 1;
  auto word = readLE<uint32_t>(src + pos);
  while (pos < limit) {
    // Increase the probe stride after every 32 failed matches.
    unsigned skip = 32;
    unsigned match;
    for (;;) {
      auto key = hash(word);
      match = table[key];
      table[key] = uint16_t(pos);
      if (word == readLE<uint32_t>(src + match)) break;
      pos += skip++ >> 5;
      if (pos >= limit) return emitLiteral(dst, src + literal, length - literal);
      word = readLE<uint32_t>(src + pos);
    }
    dst = emitLiteral(dst, src + literal, pos - literal);
    for (;;) {
      auto n = 4 + matchLen(src + pos + 4, src + match + 4, length - pos - 4);
      dst = emitCopy(dst, pos - match, n);
      literal = pos += n;
      if (pos >= limit) {
	if (literal < length) dst = emitLiteral(dst, src + literal, length - literal);
	return dst;
      }
      // Seed the table at the end of the match and try the immediate successor.
      auto words = readLE<uint64_t>(src + pos - 1);
      table[hash(uint32_t(words))] = uint16_t(pos - 1);
      word = uint32_t(words >> 8);
      auto key = hash(word);
      match = table[key];
      table[key] = uint16_t(pos);
      if (word != readLE<uint32_t>(src + match)) {
	word = uint32_t(words >> 16);
	++pos;
	break;
      }
    }
  }
  return emitLiteral(dst, src + literal, length - literal);
}

unsigned readSize(ZuBSpan src, uint32_t &size) noexcept {
  size = 0;
  auto bytes = src.data();
  auto length = src.length();
  for (unsigned i = 0, shift = 0; i < length && shift < 32; ++i, shift += 7) {
    auto byte = bytes[i];
    if (shift == 28 && byte > 15) break;
    size |= uint32_t(byte & 0x7f) << shift;
    if (!(byte & 0x80)) return i + 1;
  }
  return 0;
}

int64_t encode(uint8_t *dst, ZuBSpan src, uint16_t *table) noexcept {
  auto out = dst;
  auto length = unsigned(src.length());
  auto n = length;
  while (n >= 128) {
    *out++ = uint8_t(n | 128);
    n >>= 7;
  }
  *out++ = uint8_t(n);

  auto in = src.data();
  while (length) {
    auto fragment = length < FragmentSize ? length : FragmentSize;
    out = encodeFragment(out, in, fragment, table);
    in += fragment;
    length -= fragment;
  }
  return out - dst;
}

static uint32_t readLiteralSize(const uint8_t *src, unsigned width) noexcept {
  uint32_t size = 0;
  for (unsigned i = 0; i < width; ++i) size |= uint32_t(src[i]) << (i << 3);
  return size;
}

int64_t decode(uint8_t *dst, ZuBSpan body, uint32_t size) noexcept {
  auto src = body.data();
  auto remaining = unsigned(body.length());
  unsigned written = 0;
  while (remaining) {
    auto tag = *src++;
    --remaining;
    unsigned length = (tag >> 2) + 1;
    auto type = tag & 3;
    if (!type) {
      if (length > 60) {
	auto width = length - 60;
	if (width > remaining) return Error::Invalid;
	auto extra = readLiteralSize(src, width);
	if (extra == UINT32_MAX) return Error::Invalid;
	length = extra + 1;
	src += width;
	remaining -= width;
      }
      if (length > remaining || length > size - written) return Error::Invalid;
      memcpy(dst + written, src, length);
      src += length;
      remaining -= length;
    } else {
      auto width = 1U << (type - 1);
      if (width > remaining) return Error::Invalid;
      unsigned offset;
      if (type == 1) {
	length = ((tag >> 2) & 7) + 4;
	offset = ((tag & 0xe0U) << 3) | *src;
      } else if (type == 2) {
	offset = readLE<uint16_t>(src);
      } else {
	offset = readLE<uint32_t>(src);
      }
      if (offset - 1 >= written || length > size - written) return Error::Invalid;
      src += width;
      remaining -= width;
      copyMatch(dst + written, offset, length);
    }
    written += length;
  }
  return written == size ? int64_t(written) : Error::Invalid;
}

} // Zcomp::Snappy

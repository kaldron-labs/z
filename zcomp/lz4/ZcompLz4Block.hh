//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see ../../LICENSE for details)

// Private LZ4 block operations and unaligned little-endian access

#ifndef ZcompLz4Block_HH
#define ZcompLz4Block_HH

#include <string.h>

#include <zof/ZuByteSwap.hh>

namespace Zcomp::Lz4 {

enum { HashBits = 13, BlockSize = 1U << 16 };
using Table = uint16_t[1U << HashBits];

template <typename T>
inline void writeLE(uint8_t *p, T v) noexcept {
  v = ZuLE(v);
  memcpy(p, &v, sizeof(T));
}

unsigned encodeBlock(
  Table &table, uint8_t *dst, const uint8_t *src, unsigned size) noexcept;

unsigned encodeRawBlock(
  Table &table, uint8_t *dst, unsigned capacity,
  const uint8_t *src, unsigned size) noexcept;

int64_t decodeBlock(
  uint8_t *dst, unsigned capacity, unsigned maxBlock,
  unsigned history, int limitError,
  const uint8_t *src, unsigned size) noexcept;

} // namespace Zcomp::Lz4

#endif /* ZcompLz4Block_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Unaligned reads and match operations for the private block encoders.

#ifndef ZcompBytes_HH
#define ZcompBytes_HH

#include <string.h>

#include <zof/ZuByteSwap.hh>
#include <zof/ZuIntrin.hh>

namespace Zcomp {

template <typename T>
inline T readLE(const uint8_t *src) noexcept {
  T word;
  memcpy(&word, src, sizeof(word));
  return ZuLE(word);
}

inline unsigned matchLen(
  const uint8_t *src, const uint8_t *match, unsigned length) noexcept
{
  unsigned n = 0;
  for (; length - n >= 8; n += 8) {
    auto diff = readLE<uint64_t>(src + n) ^ readLE<uint64_t>(match + n);
    if (diff) return n + (ZuIntrin::ctz(diff) >> 3);
  }
  while (n < length && src[n] == match[n]) ++n;
  return n;
}

inline void copyMatch(uint8_t *dst, unsigned offset, unsigned length) noexcept
{
  auto src = dst - offset;
  if (length <= offset) {
    memcpy(dst, src, length);
    return;
  }
  if (offset == 1) {
    memset(dst, *src, length);
    return;
  }
  // Each disjoint copy doubles the initialized part of the repeated pattern.
  do {
    memcpy(dst, src, offset);
    dst += offset;
    length -= offset;
    offset += offset;
  } while (length > offset);
  memcpy(dst, src, length);
}

} // Zcomp

#endif /* ZcompBytes_HH */

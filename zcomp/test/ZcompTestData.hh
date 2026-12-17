//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZcompTestData_HH
#define ZcompTestData_HH

#include <stdlib.h>

#include <zof/Zcomp.hh>
#include <zof/ZtArray.hh>

namespace ZcompTest {

using Bytes = ZtBArray<>;

inline constexpr Zcomp::Kind::T Kinds[] = {
  Zcomp::Kind::Snappy, Zcomp::Kind::Lz4, Zcomp::Kind::Zstd
};
inline constexpr const char *Names[] = {"Snappy", "Lz4", "Zstd"};
inline constexpr const char *Modules[] = {
  "ZCOMP_SNAPPY_MODULE", "ZCOMP_LZ4_MODULE", "ZCOMP_ZSTD_MODULE"
};

inline void fill(ZuSpan<uint8_t> dst, bool random)
{
  uint32_t state = 0x243f6a88;
  auto length = dst.length();
  if (!random) {
    for (uint64_t i = 0; i < length; ++i) dst[i] = uint8_t('A' + (i & 3));
    return;
  }
  for (uint64_t i = 0; i < length; ++i) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    dst[i] = uint8_t(state);
  }
}

} // ZcompTest

#endif /* ZcompTestData_HH */

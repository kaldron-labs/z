//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZcompSnappyBlock_HH
#define ZcompSnappyBlock_HH

#include <stdint.h>

#include <zof/ZuSpan.hh>

namespace Zcomp::Snappy {

  constexpr unsigned TableSize = 1U << 14;
  constexpr unsigned MaxInputSize = 3681400511U;

  unsigned readSize(ZuBSpan src, uint32_t &size) noexcept;
  int64_t encode(uint8_t *dst, ZuBSpan src, uint16_t *table) noexcept;
  int64_t decode(uint8_t *dst, ZuBSpan body, uint32_t size) noexcept;

} // Zcomp::Snappy

#endif

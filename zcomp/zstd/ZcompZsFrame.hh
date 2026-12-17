//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZcompZsFrame_HH
#define ZcompZsFrame_HH

#include "ZcompZsCodec.hh"
#include "ZcompZsErrors.hh"

size_t ZcompZsDecode(
  ZSTD_DCtx *, void *dst, size_t dstSize, const void *src, size_t srcSize,
  const ZSTD_FrameHeader &);
unsigned long long ZcompZsDecodeLen(const void *src, size_t srcSize);
void ZcompZsResetCCtx(ZSTD_CCtx *);
void ZcompZsResetDCtx(ZSTD_DCtx *);

#endif /* ZcompZsFrame_HH */

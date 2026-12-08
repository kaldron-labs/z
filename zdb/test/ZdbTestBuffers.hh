//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdbTestBuffers_HH
#define ZdbTestBuffers_HH

#include <zof/ZdbBuf.hh>

namespace zdbtest {

// Synthetic buffers for codec fixtures without a workload multiplexer.
template <typename T = void>
Zi::IOBufAllocator *sampleAllocator() {
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, Zdb_::IOBuf,
    ZdbBuf_Size<T>{}, ZiIOBuf_Align, ZdbBuf_HeapID<T>, Zdb_::MaxBufSize> allocator;
  return &allocator;
}

} // namespace zdbtest

#endif /* ZdbTestBuffers_HH */

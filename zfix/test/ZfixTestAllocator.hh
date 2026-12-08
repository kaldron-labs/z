//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixTestAllocator_HH
#define ZfixTestAllocator_HH

#include <zof/ZiMultiplex.hh>
#include <zof/ZfixTxMsg.hh>
#include <zof/ZfixTrace.hh>

namespace ZfixTest {

template <typename Policy> struct Allocator;

template <
  Zi::IOBufType::T Type, typename Buf, unsigned Size, unsigned Align,
  typename HeapID, unsigned VHMaxSize, auto Grow>
struct Allocator<Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>> {
  static Zi::IOBufAllocator *registerWith(ZiMultiplex &mx) {
    return mx.allocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>();
  }
  static Zi::IOBufAllocator *get() {
    static Zi::IOBufBuiltinAllocator<Type, Buf, Size, Align, HeapID, VHMaxSize, Grow>
      allocator;
    return &allocator;
  }
};

inline Zi::IOBufAllocator *sampleBodyAllocator() {
  using Policy = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, Zfix::TxBody,
    ZiIOBuf_DefltSize, ZiIOBuf_DefltAlign, ZuStringT<"Zfix.TxBody">>;
  return Allocator<Policy>::get();
}

inline Zi::IOBufAllocator *sampleTraceAllocator() {
  using Policy = Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, Zfix::TraceQueue::Node,
    ZiIOBuf_DefltSize, ZiIOBuf_DefltAlign, ZuStringT<"Zfix.TraceBuf">>;
  return Allocator<Policy>::get();
}

} // ZfixTest

#endif /* ZfixTestAllocator_HH */

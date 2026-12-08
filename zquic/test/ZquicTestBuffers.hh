// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZquicTestBuffers_HH
#define ZquicTestBuffers_HH

#include <zof/Zquic.hh>

namespace ZquicTest {

// These packet fixtures fabricate bytes for codec and queue tests. Transport
// fixtures register their packet allocators on the running multiplexer.
template <unsigned Size = Zquic::BufSize, unsigned Max = ZiIOBuf_DefltVHMaxSize,
  ZuString Heap = "Zquic.Pkt.Rx">
Zi::IOBufAllocator *sampleRxAllocator() {
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::Rx, Zquic::RxPkt,
    Size, ZiIOBuf_Align, ZuStringT<Heap>, Max> allocator;
  return &allocator;
}

template <unsigned Size = Zquic::BufSize, unsigned Max = ZiIOBuf_DefltVHMaxSize,
  ZuString Heap = "Zquic.Pkt.Tx">
Zi::IOBufAllocator *sampleTxAllocator() {
  static Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxUDP, Zquic_::TxPkt,
    Size, ZiIOBuf_Align, ZuStringT<Heap>, Max> allocator;
  return &allocator;
}

} // ZquicTest

#endif /* ZquicTestBuffers_HH */

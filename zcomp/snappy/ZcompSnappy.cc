//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmHeap.hh>

#include <zof/Zcomp.hh>

#include "ZcompSnappyBlock.hh"

namespace Zcomp::Snappy {

struct Work : public ZmHeap<Work> {
friend inline ZuStringT<"Zcomp.Snappy.Work"> ZmHeapID(Work *);

  uint16_t	table[TableSize];
};

class CodecImpl final : public ZmHeap<CodecImpl>, public Codec {
friend inline ZuStringT<"Zcomp.Snappy"> ZmHeapID(CodecImpl *);

public:
  ~CodecImpl() override { final(); }

  Kind::T kind() const noexcept override { return Kind::Snappy; }

  ZeException init() override {
    if (!m_work) m_work = new Work;
    return {};
  }

  void final() override {
    delete m_work;
    m_work = nullptr;
  }

  int64_t compressLen(uint64_t n) const noexcept override {
    if (n > MaxInputSize) return Error::Overflow;
    return 32 + n + n/6;
  }

  int64_t decompressLen(ZuBSpan src) const noexcept override {
    if (src.length() > UINT32_MAX) return Error::Overflow;
    uint32_t size;
    if (!readSize(src, size)) return Error::Invalid;
    return size;
  }

  int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    if (dst.length() > UINT32_MAX) return Error::Overflow;
    auto bound = compressLen(src.length());
    if (bound < 0) return bound;
    if (dst.length() < uint64_t(bound)) return Error::Capacity;
    return encode(dst.data(), src, m_work->table);
  }

  int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override {
    if (dst.length() > UINT32_MAX || src.length() > UINT32_MAX) return Error::Overflow;
    uint32_t size;
    auto prefix = readSize(src, size);
    if (!prefix) return Error::Invalid;
    if (dst.length() < size) return Error::Capacity;
    return decode(dst.data(), {src.data() + prefix, src.length() - prefix}, size);
  }

private:
  Work	*m_work = nullptr;
};

} // Zcomp::Snappy

extern "C" ZuExport_API Zcomp::Codec *ZcompPlugin() {
  return new Zcomp::Snappy::CodecImpl;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zcomp.hh>

#include <zof/ZmHeap.hh>

class FailingCodec final : public ZmHeap<FailingCodec>, public Zcomp::Codec {
friend inline ZuStringT<"ZdfDB.Test.FailingCodec"> ZmHeapID(FailingCodec *);

public:
  Zcomp::Kind::T kind() const noexcept override { return Zcomp::Kind::Lz4; }
  ZeException init() override { return {}; }
  void final() override { }

  int64_t compressLen(uint64_t n) const noexcept override { return int64_t(n); }
  int64_t compress(ZuSpan<uint8_t>, ZuBSpan) noexcept override {
    return Zcomp::Error::Invalid;
  }
  int64_t decompressLen(ZuBSpan) const noexcept override { return Zcomp::Error::Unsupported; }
  int64_t decompress(ZuSpan<uint8_t>, ZuBSpan) noexcept override {
    return Zcomp::Error::Unsupported;
  }
};

extern "C" ZuExport_API Zcomp::Codec *ZcompPlugin()
{
  return new FailingCodec;
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// One-shot compression and decompression into caller-owned buffers

#ifndef Zcomp_HH
#define Zcomp_HH

#ifndef ZcompLib_HH
#include <zof/ZcompLib.hh>
#endif

#include <zof/ZuSpan.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiPlatform.hh>

namespace Zcomp {

ZtEnumNS(ZcompAPI, Kind, int8_t, Snappy, Lz4, Zstd);

namespace Error {
  enum { Invalid = -1, Capacity = -2, Overflow = -3, Unsupported = -4 };
}

struct ZcompAPI Codec : public ZmPolymorph {
  static ZuUnion<ZmRef<Codec>, ZeException> load(const Zi::Path &name);
  static ZuUnion<ZmRef<Codec>, ZeException> load(Kind::T kind, const Zi::Path &dir);

  virtual Kind::T kind() const noexcept = 0;
  virtual ZeException init() = 0;
  virtual void final() = 0;

  // Required encoder capacity.
  virtual int64_t compressLen(uint64_t n) const noexcept = 0;
  // Declared decoded size, or a conservative capacity if the size is absent.
  virtual int64_t decompressLen(ZuBSpan src) const noexcept = 0;
  virtual int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept = 0;
  virtual int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept = 0;
  // Unframed LZ4 blocks use caller-provided decoded lengths.
  virtual int64_t compressBlockLen(uint64_t) const noexcept { return Error::Unsupported; }
  virtual int64_t compressBlock(ZuSpan<uint8_t>, ZuBSpan) noexcept { return Error::Unsupported; }
  virtual int64_t decompressBlock(ZuSpan<uint8_t>, ZuBSpan) noexcept {
    return Error::Unsupported;
  }
};

using PluginFn = Codec *(*)();

} // Zcomp

extern "C" { using ZcompPluginFn = Zcomp::PluginFn; }
#define ZcompPluginFnSym "ZcompPlugin"

#endif /* Zcomp_HH */

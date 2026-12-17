//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZmHeap.hh>
#include <zof/ZmVHeap.hh>
#include <zof/Zcomp.hh>

#include "ZcompZsFrame.hh"

namespace Zcomp {

class ZstdCodec final : public ZmHeap<ZstdCodec>, public Codec {
  friend inline ZuStringT<"Zcomp.Zstd"> ZmHeapID(ZstdCodec *);

  using WorkHeap = ZmVHeap<"Zcomp.Zstd.Work", 1U << 10, 1U << 25, 8>;

  static int64_t readHeader(ZSTD_FrameHeader &header, ZuBSpan src) noexcept
  {
    if (!src.length()) return Error::Invalid;
    auto result = ZSTD_getFrameHeader(&header, src.data(), src.length());
    if (ZSTD_isError(result)) {
      if (ZSTD_getErrorCode(result) == ZSTD_error_frameWindowTooBig) return Error::Overflow;
      return Error::Invalid;
    }
    if (result) return Error::Invalid;
    if (header.frameType != ZSTD_frame || header.dictID) return Error::Unsupported;
    if (header.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN &&
      header.frameContentSize > UINT32_MAX)
      return Error::Overflow;
    return 0;
  }
public:
  ~ZstdCodec() override { final(); }

  Kind::T kind() const noexcept override { return Kind::Zstd; }

  ZeException init() override
  {
    if (m_work) return {};
    auto cSize = ZSTD_estimateCCtxSize(ZSTD_CLEVEL_DEFAULT);
    auto dSize = ZSTD_estimateDCtxSize();
    if (!cSize || ZSTD_isError(cSize) || !dSize || ZSTD_isError(dSize) || cSize > SIZE_MAX - 7)
      return ZeEXCEPT(Error, "Zcomp.Zstd", "invalid static workspace estimates");
    auto dOffset = (cSize + 7) & ~size_t(7);
    if (dSize > SIZE_MAX - dOffset)
      return ZeEXCEPT(Error, "Zcomp.Zstd", "static workspace size overflow");

    m_size = dOffset + dSize;
    m_work = static_cast<uint8_t *>(WorkHeap::alloc(m_size));
    m_enc = ZSTD_initStaticCCtx(m_work, cSize);
    m_dec = ZSTD_initStaticDCtx(m_work + dOffset, dSize);
    if (!m_enc || !m_dec) {
      final();
      return ZeEXCEPT(Error, "Zcomp.Zstd", "static context initialization failed");
    }
    return {};
  }

  void final() override
  {
    WorkHeap::free(m_work, m_size);
    m_work = nullptr;
    m_size = 0;
    m_enc = nullptr;
    m_dec = nullptr;
  }

  int64_t compressLen(uint64_t n) const noexcept override
  {
    if (n > UINT32_MAX) return Error::Overflow;
    auto result = ZSTD_compressLen(n);
    if (ZSTD_isError(result) || result > UINT32_MAX) return Error::Overflow;
    return result;
  }

  int64_t decompressLen(ZuBSpan src) const noexcept override
  {
    if (src.length() > UINT32_MAX) return Error::Overflow;
    ZSTD_FrameHeader header;
    if (auto error = readHeader(header, src)) return error;
    if (header.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN) return header.frameContentSize;
    auto result = ZcompZsDecodeLen(src.data(), src.length());
    if (result == ZSTD_CONTENTSIZE_ERROR) return Error::Invalid;
    return result > UINT32_MAX ? UINT32_MAX : result;
  }

  int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override
  {
    if (dst.length() > UINT32_MAX) return Error::Overflow;
    auto bound = compressLen(src.length());
    if (bound < 0) return bound;
    if (dst.length() < uint64_t(bound)) return Error::Capacity;
    uint8_t empty = 0;
    auto    result = ZSTD_compressCCtx(
      m_enc, dst.data(), dst.length(), src.length() ? src.data() : &empty, src.length(),
      ZSTD_CLEVEL_DEFAULT);
    ZcompZsResetCCtx(m_enc);
    if (ZSTD_isError(result)) return Error::Invalid;
    return result;
  }

  int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src) noexcept override
  {
    if (dst.length() > UINT32_MAX || src.length() > UINT32_MAX) return Error::Overflow;
    ZSTD_FrameHeader header;
    if (auto error = readHeader(header, src)) return error;
    bool declared = header.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN;
    if (declared && dst.length() < header.frameContentSize) return Error::Capacity;
    size_t  limit = declared ? header.frameContentSize : dst.length();
    uint8_t empty;
    auto    result = ZcompZsDecode(
      m_dec, limit ? dst.data() : &empty, limit, src.data(), src.length(), header);
    ZcompZsResetDCtx(m_dec);
    if (ZSTD_isError(result)) {
      if (!declared && ZSTD_getErrorCode(result) == ZSTD_error_dstSize_tooSmall)
	return Error::Capacity;
      return Error::Invalid;
    }
    if (declared && result != limit) return Error::Invalid;
    return result;
  }
private:
  uint8_t	*m_work = nullptr;
  size_t	m_size = 0;
  ZSTD_CCtx	*m_enc = nullptr;
  ZSTD_DCtx	*m_dec = nullptr;
};

} // namespace Zcomp

extern "C" ZuExport_API Zcomp::Codec *ZcompPlugin() { return new Zcomp::ZstdCodec{}; }

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <csnappy.h>
#include <lz4frame.h>
#include <zstd.h>

#include "zcompreference.hh"

ZcompReference::ZcompReference(unsigned kind) : m_kind{kind}
{
  switch (m_kind) {
    case 1:
      m_lz4 = nullptr;
      if (LZ4F_isError(LZ4F_createDecompressionContext(&m_lz4, LZ4F_VERSION)))
	m_lz4 = nullptr;
      break;
    case 2:
      m_zstd = {ZSTD_createCCtx(), ZSTD_createDCtx()};
      break;
  }
}

ZcompReference::~ZcompReference()
{
  switch (m_kind) {
    case 1:
      LZ4F_freeDecompressionContext(m_lz4);
      break;
    case 2:
      ZSTD_freeCCtx(m_zstd.enc);
      ZSTD_freeDCtx(m_zstd.dec);
      break;
  }
}

bool ZcompReference::ready() const
{
  switch (m_kind) {
    case 0: return true;
    case 1: return m_lz4;
    case 2: return m_zstd.enc && m_zstd.dec;
    default: return false;
  }
}

uint64_t ZcompReference::workspace() const
{
  switch (m_kind) {
    case 0: return sizeof(m_snappy);
    case 2: return ZSTD_sizeof_CCtx(m_zstd.enc) + ZSTD_sizeof_DCtx(m_zstd.dec);
    default: return 0;
  }
}

static LZ4F_preferences_t lz4Preferences()
{
  LZ4F_preferences_t prefs = LZ4F_INIT_PREFERENCES;
  prefs.frameInfo.blockSizeID = LZ4F_max64KB;
  prefs.frameInfo.blockMode = LZ4F_blockIndependent;
  return prefs;
}

int64_t ZcompReference::compressLen(uint64_t n) const
{
  switch (m_kind) {
    case 0: return csnappy_max_compressed_length(n);
    case 1: {
      auto prefs = lz4Preferences();
      auto size = LZ4F_compressFrameBound(n, &prefs);
      return LZ4F_isError(size) ? -1 : int64_t(size);
    }
    case 2: {
      auto size = ZSTD_compressBound(n);
      return ZSTD_isError(size) ? -1 : int64_t(size);
    }
    default: return -1;
  }
}

int64_t ZcompReference::compress(ZuSpan<uint8_t> dst, ZuBSpan src, bool features)
{
  uint8_t empty = 0;
  auto input = src.length() ? src.data() : &empty;
  switch (m_kind) {
    case 0: {
      if (dst.length() < csnappy_max_compressed_length(src.length())) return -1;
      uint32_t n = 0;
      csnappy_compress(reinterpret_cast<const char *>(input), src.length(),
	reinterpret_cast<char *>(dst.data()), &n, m_snappy, 15);
      return n;
    }
    case 1: {
      auto prefs = lz4Preferences();
      if (features) {
	prefs.frameInfo.blockMode = LZ4F_blockLinked;
	prefs.frameInfo.contentChecksumFlag = LZ4F_contentChecksumEnabled;
	prefs.frameInfo.blockChecksumFlag = LZ4F_blockChecksumEnabled;
	prefs.frameInfo.contentSize = src.length();
      }
      auto n = LZ4F_compressFrame(dst.data(), dst.length(), input, src.length(), &prefs);
      return LZ4F_isError(n) ? -1 : int64_t(n);
    }
    case 2: {
      size_t n;
      if (features) {
	if (ZSTD_isError(ZSTD_CCtx_setParameter(m_zstd.enc, ZSTD_c_contentSizeFlag, 0)) ||
	    ZSTD_isError(ZSTD_CCtx_setParameter(m_zstd.enc, ZSTD_c_checksumFlag, 1))) return -1;
	n = ZSTD_compress2(m_zstd.enc, dst.data(), dst.length(), input, src.length());
      } else
	n = ZSTD_compressCCtx(m_zstd.enc, dst.data(), dst.length(),
	  input, src.length(), ZSTD_CLEVEL_DEFAULT);
      return ZSTD_isError(n) ? -1 : int64_t(n);
    }
    default: return -1;
  }
}

int64_t ZcompReference::decompress(ZuSpan<uint8_t> dst, ZuBSpan src)
{
  uint8_t empty = 0;
  auto output = dst.length() ? dst.data() : &empty;
  switch (m_kind) {
    case 0: {
      auto input = reinterpret_cast<const char *>(src.data());
      uint32_t n;
      int header = csnappy_get_uncompressed_length(input, src.length(), &n);
      if (header < 0 || n > dst.length()) return -1;
      auto dstLen = n;
      if (csnappy_decompress_noheader(input + header, src.length() - header,
	  reinterpret_cast<char *>(output), &dstLen) || dstLen != n) return -1;
      return n;
    }
    case 1: {
      LZ4F_resetDecompressionContext(m_lz4);
      size_t consumed = src.length(), produced = dst.length();
      auto status = LZ4F_decompress(m_lz4, output, &produced, src.data(), &consumed, nullptr);
      return !status && consumed == src.length() ? int64_t(produced) : -1;
    }
    case 2: {
      auto n = ZSTD_decompressDCtx(m_zstd.dec, output, dst.length(), src.data(), src.length());
      return ZSTD_isError(n) ? -1 : int64_t(n);
    }
    default: return -1;
  }
}

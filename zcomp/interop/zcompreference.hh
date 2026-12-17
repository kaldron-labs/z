//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zcompreference_HH
#define zcompreference_HH

#include <zof/ZuSpan.hh>

struct LZ4F_dctx_s;
struct ZSTD_CCtx_s;
struct ZSTD_DCtx_s;

class ZcompReference {
  ZcompReference(const ZcompReference &) = delete;
  ZcompReference &operator =(const ZcompReference &) = delete;

public:
  explicit ZcompReference(unsigned kind);
  ~ZcompReference();

  bool ready() const;
  uint64_t workspace() const;
  int64_t compressLen(uint64_t n) const;
  int64_t compress(ZuSpan<uint8_t> dst, ZuBSpan src, bool features = false);
  int64_t decompress(ZuSpan<uint8_t> dst, ZuBSpan src);

private:
  unsigned	m_kind;
  union {
    uint16_t		m_snappy[1U << 14];
    LZ4F_dctx_s		*m_lz4;
    struct {
      ZSTD_CCtx_s	  *enc;
      ZSTD_DCtx_s	  *dec;
    }			m_zstd;
  };
};

#endif /* zcompreference_HH */

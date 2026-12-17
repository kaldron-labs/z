//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Internal Parquet metadata and row decoding.

#ifndef ZdfPqWire_HH
#define ZdfPqWire_HH

#ifndef ZdfPqLib_HH
#include <zof/ZdfPqLib.hh>
#endif

#include <zof/ZuInt.hh>
#include <zof/ZuPtr.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZtString.hh>

#include <zof/ZePlatform.hh>

#include <zof/ZiPlatform.hh>

#include <zof/Zcomp.hh>

namespace ZdfPq {

namespace Compact {
  enum { Stop, True, False, Byte, I16, I32, I64, Double, Binary, List, Set, Map, Struct };
}

namespace Physical {
  enum { Int32 = 1, Int64 = 2, Float = 4, Double = 5, ByteArray = 6, Fixed = 7 };
}

namespace Logical {
  enum { None, String, Decimal, Integer, Timestamp };
}

namespace Codec {
  enum { Raw = 0, Snappy = 1, Zstd = 6, Lz4 = 7 };

  constexpr Zcomp::Kind::T kind(int codec) {
    switch (codec) {
      case Snappy: return Zcomp::Kind::Snappy;
      case Lz4: return Zcomp::Kind::Lz4;
      case Zstd: return Zcomp::Kind::Zstd;
      default: return Zcomp::Kind::T(-1);
    }
  }

  constexpr const char *name(int codec) {
    switch (codec) {
      case Snappy: return "Snappy";
      case Lz4: return "LZ4_RAW";
      case Zstd: return "Zstandard";
      default: return "Raw";
    }
  }
}

// Bound both stored and expanded page bodies, excluding the compact header.
enum { MaxPage = 64<<20 };
constexpr bool validPageSize(uint64_t size) { return size <= MaxPage; }

using FieldName = ZtString<ZtStringHeapID<"ZdfPq.FieldName">>;

struct Field {
  FieldName	name;
  int		physical = -1;
  int		logical = Logical::None;
  int		width = 0;
  int		precision = -1;
  int		scale = -1;
  int		bitWidth = 0;
  bool		isSigned = true;
  bool		optional = false;
};

using Cell = ZuUnion<void, int128_t, double, ZuCSpan>;

struct Row {
  unsigned		group = 0;
  uint64_t		index = 0;
  ZuSpan<const Cell>	cells;
  ZuCSpan		field;
};

class Reader {
public:
  // Combined capacity of expanded pages, dictionary bytes and entry spans.
  explicit Reader(Zi::Path codecDir, unsigned maxResident = 256U<<20);
  ~Reader();

  ZeException open(const Zi::Path &);
  ZuSpan<const Field> fields() const;

  // Cell spans borrow storage until the next call.
  ZuUnion<bool, ZeException> next(Row &);

private:
  class Impl;
  ZuPtr<Impl> m_impl;
};

} // namespace ZdfPq

#endif /* ZdfPqWire_HH */

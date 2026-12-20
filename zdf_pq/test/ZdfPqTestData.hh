//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfPqTestData_HH
#define ZdfPqTestData_HH

#include <stdlib.h>

#include <zof/ZuBox.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZtArray.hh>
#include <zof/ZiFile.hh>
#include <zof/Zcomp.hh>

#include "../src/ZdfPqWire.hh"

namespace ZdfPqTest {

enum {
  Good, Repeated, BadCodec, BadDictionary, BadLevels, BadCompression, BadEncoding,
  BadFooter, BeforeEpoch, NullTime, VaryingText, Mixed, BadSnappy, BadLaterSnappy,
  ShortSnappy, WrongPrefix,
  StopFailure, Alternating, Growing, Numeric, Legacy, BadIndex, FirstIndex,
  BadLength, BadWidth, ShortRun,
  NoDictionary, LateDictionary, DuplicateDictionary, LongRun
};

enum { Symbol, Time, Price, Fraction, Count, Signal, Fields };
enum { Rows = 4, Groups = 2 };

constexpr int64_t EpochNs = 1577836800000000000L;
constexpr int128_t PriceMantissa = 123450000000000;
constexpr uint64_t SignalBits[] = {
  0x405ec00000000000ULL, 0x8000000000000000ULL, 0, 0x7ff8000000000042ULL
};
constexpr int64_t Counts[] = {-9223372036854775807LL - 1, 9223372036854775807LL, 0, 9};

constexpr int128_t pow10(unsigned power)
{
  int128_t value = 1;
  while (power--) value *= 10;
  return value;
}

// Price is DECIMAL(38,12): row 1 reaches the Zdf magnitude limit.
// Fraction is DECIMAL(38,20): row 1 has a nonzero discarded digit.
constexpr int128_t Prices[] = {PriceMantissa, pow10(32), 0, -PriceMantissa};
constexpr int128_t Fractions[] = {100, 101, 0, -100};

inline bool valid(unsigned column, unsigned row)
{
  return row != 2 || column == Symbol || column == Time;
}

inline ZuCSpan symbol(unsigned group)
{
  return group ? "MSFT" : "AAPL";
}

inline int64_t timestamp(unsigned group, unsigned row)
{
  return EpochNs + group * Rows + row;
}

using Bytes = ZtBArray<ZtArrayHeapID<"ZdfPqTest.Bytes">>;

inline void word(Bytes &bytes, uint64_t value, unsigned size)
{
  for (unsigned i = 0; i < size; ++i) {
    bytes.push(uint8_t(value));
    value >>= 8;
  }
}

struct Field {
  const char	*name;
  int		physical;
  unsigned	scale;
};

constexpr Field Meta[] = {
  {"symbol", 6, 0}, {"timestamp", 2, 0}, {"price", 7, 12},
  {"fraction", 7, 20}, {"trade_count", 2, 0}, {"signal", 5, 0}
};

inline int physical(unsigned column, int fault)
{
  return column == Signal && fault == VaryingText ? ZdfPq::Physical::ByteArray :
    Meta[column].physical;
}

inline void decimal(Bytes &bytes, int128_t value)
{
  auto bits = uint128_t(value);
  for (unsigned byte = 16; byte; --byte)
    bytes.push(uint8_t(bits>>((byte - 1) * 8)));
}

inline Bytes values(unsigned field, unsigned group, unsigned first, unsigned count, int fault)
{
  Bytes bytes;
  if (field != Time || fault == NullTime) {
    // One packed run with eight definition levels, padding within the final group.
    word(bytes, fault == BadLevels && field == Signal ? 99 : 2, 4);
    bytes.push(3);
    unsigned mask = 0;
    for (unsigned i = 0; i < count; ++i)
      if (valid(field, first + i) &&
	  (field != Time || group || first + i != 1)) mask |= 1<<i;
    bytes.push(uint8_t(mask));
  }
  if (field == Symbol) {
    bytes.push(fault == Numeric ? 0 : 1);
    if (fault == Alternating) {
      bytes.push(3);
      bytes.push(10);
      return bytes;
    }
    bytes.push(uint8_t(count<<1)); // one run of the same dictionary index
    if (fault != Numeric) bytes.push(fault == BadDictionary ? 1 : 0);
    return bytes;
  }
  for (unsigned row = first; row < first + count; ++row) {
    if (!valid(field, row)) continue;
    switch (field) {
      case Time:
	if (group || row != 1 || fault != NullTime)
	  word(bytes, (!group && row == 1 && fault == BeforeEpoch) ?
	    EpochNs - 1 : !group && !row && fault == StopFailure ? EpochNs + 2 :
	    timestamp(group, row), 8);
	break;
      case Price: decimal(bytes, Prices[row]); break;
      case Fraction: decimal(bytes, Fractions[row]); break;
      case Count: word(bytes, Counts[row], 8); break;
      case Signal:
	if (fault == VaryingText) {
	  word(bytes, 1, 4);
	  bytes.push(uint8_t('A' + row));
	} else {
	  word(bytes, SignalBits[row], 8);
	}
	break;
    }
  }
  return bytes;
}

struct Chunk {
  unsigned	start;
  unsigned	data;
  unsigned	codec;
  unsigned	compressed = 0;
  unsigned	uncompressed = 0;
};

// Describe the fixtures with independent Compact Protocol metadata. All
// field IDs used here are increasing, and each delta fits in four bits.
class CompactOut {
  using Bytes = ZdfPqTest::Bytes;

public:
  explicit CompactOut(Bytes &bytes) : m_bytes{bytes} { }

  void integer(unsigned id, int64_t value, unsigned type = ZdfPq::Compact::I32) {
    header(id, type);
    varint((uint64_t(value)<<1) ^ uint64_t(value >> 63));
  }

  void string(unsigned id, ZuCSpan value) {
    header(id, ZdfPq::Compact::Binary);
    text(value);
  }

  void text(ZuCSpan value) {
    varint(value.length());
    m_bytes.append(reinterpret_cast<const uint8_t *>(value.data()), value.length());
  }

  template <typename Fn>
  void record(unsigned id, Fn fn) {
    header(id, ZdfPq::Compact::Struct);
    item(fn);
  }

  template <typename Fn>
  void records(unsigned id, unsigned count, Fn fn) {
    list(id, count, ZdfPq::Compact::Struct);
    for (unsigned i = 0; i < count; ++i)
      item([i, &fn](CompactOut &out) { fn(out, i); });
  }

  void integers(unsigned id, ZuSpan<const unsigned> values) {
    list(id, values.length(), ZdfPq::Compact::I32);
    for (unsigned value : values) varint(uint64_t(value)<<1);
  }

  void textList(unsigned id, ZuCSpan value) {
    list(id, 1, ZdfPq::Compact::Binary);
    text(value);
  }

  void finish() { m_bytes.push(0); }

private:
  void header(unsigned id, unsigned type) {
    m_bytes.push(uint8_t(((id - m_prev)<<4) | type));
    m_prev = id;
  }

  void list(unsigned id, unsigned size, unsigned type) {
    header(id, ZdfPq::Compact::List);
    m_bytes.push(uint8_t(((size < 15 ? size : 15)<<4) | type));
    if (size >= 15) varint(size);
  }

  void varint(uint64_t value) {
    while (value >= 128) {
      m_bytes.push(uint8_t(value | 128));
      value >>= 7;
    }
    m_bytes.push(uint8_t(value));
  }

  template <typename Fn>
  void item(Fn fn) {
    CompactOut out{m_bytes};
    fn(out);
    out.finish();
  }

  Bytes		&m_bytes;
  unsigned	m_prev = 0;
};

inline bool appendPage(
  Bytes &file, Chunk &chunk, const Bytes &payload,
  bool dictionary, unsigned count, unsigned encoding, bool corrupt, int fault = Good)
{
  Bytes compressed;
  const Bytes *data = &payload;
  if (chunk.codec == ZdfPq::Codec::Snappy || chunk.codec == ZdfPq::Codec::Zstd) {
    const bool snappy = chunk.codec == ZdfPq::Codec::Snappy;
    auto kind = snappy ? Zcomp::Kind::Snappy : Zcomp::Kind::Zstd;
    auto loaded = Zcomp::Codec::load(kind, Zi::Path{getenv("ZDF_LIBDIR")});
    if (loaded.type()) return false;
    auto encoder = ZuMv(loaded.p<0>());
    auto bound = encoder->compressLen(payload.length());
    if (bound <= 0) return false;
    compressed.length(bound);
    auto size = encoder->compress({compressed.data(), uint64_t(bound)}, payload);
    if (size <= 0 || size > bound) return false;
    if (snappy) {
      // Keep just the dictionary length, or change it without touching the body.
      if (fault == ShortSnappy) size = 1;
      if (fault == WrongPrefix) ++compressed[0];
      if (corrupt) --size;
    } else if (corrupt) {
      compressed[0] ^= 1;
    }
    compressed.length(size);
    data = &compressed;
  }

  auto start = file.length();
  CompactOut out{file};
  out.integer(1, dictionary ? 2 : 0);
  out.integer(2, payload.length());
  out.integer(3, data->length());
  out.record(dictionary ? 7 : 5, [dictionary, count, encoding](CompactOut &record) {
    record.integer(1, count);
    record.integer(2, encoding);
    if (!dictionary) {
      record.integer(3, 3); // definition level encoding RLE
      record.integer(4, 3); // repetition level encoding RLE
    }
  });
  out.finish();
  auto header = file.length() - start;
  file.append(data->data(), data->length());
  chunk.compressed += header + data->length();
  chunk.uncompressed += header + payload.length();
  return true;
}

inline unsigned codec(unsigned column, unsigned group, int fault, bool badSnappy)
{
  if (column == Symbol)
    return !group && (fault == Mixed || fault == ShortSnappy || fault == WrongPrefix) ? 1 : 6;
  if (column != Signal) return 0;
  if (fault == BadCodec) return 2; // GZIP
  if (badSnappy || (fault == Mixed && group)) return 1;
  return 6;
}

inline bool writeFixture(const Zi::Path &path, int fault)
{
  using namespace ZdfPq;
  Bytes file;
  file.append(reinterpret_cast<const uint8_t *>("PAR1"), 4);
  unsigned groups = fault == StopFailure ? 1 : Groups;
  unsigned rows = fault == StopFailure ? 3 : Rows;
  Chunk chunks[Groups][Fields];
  for (unsigned group = 0; group < groups; ++group) {
    bool badSnappy = (fault == BadSnappy && !group) || (fault == BadLaterSnappy && group);
    for (unsigned column = 0; column < Fields; ++column) {
      auto &chunk = chunks[group][column];
      chunk.start = file.length();
      chunk.codec = codec(column, group, fault, badSnappy);
      if (column == Symbol) {
	Bytes dictionary;
	unsigned entries = fault == Alternating ? 2 : 1;
	for (unsigned i = 0; i < entries; ++i) {
	  auto text = symbol(fault == Alternating ? i : group);
	  word(dictionary, text.length(), 4);
	  dictionary.append(reinterpret_cast<const uint8_t *>(text.data()), text.length());
	}
	if (!appendPage(file, chunk, dictionary, true, entries, 0, false, fault)) return false;
      }
      bool numeric = column != Symbol && (fault == Numeric || fault == Legacy ||
	(column == Count && fault >= BadIndex && fault != LateDictionary));
      if (numeric && fault != NoDictionary) {
	auto dictionary = values(column, group, 0, Rows, fault);
	if (column != Time) dictionary.splice(0, 6);
	if (fault == BadLength) dictionary.push(1);
	if (!appendPage(file, chunk, dictionary, true, column == Time ? Rows : Rows - 1,
	    fault == Legacy ? 2 : 0, false)) return false;
      }
      if (column == Count && fault == DuplicateDictionary) {
	Bytes extra;
	word(extra, 0, 8);
	if (!appendPage(file, chunk, extra, true, 1, 0, false)) return false;
      }
      chunk.data = file.length();
      // One column spans both pages of another; logical row positions
      // must agree even though the corresponding page starts differ.
      auto pageRows = column == Signal || (column == Count && fault == LateDictionary) ?
	2U : unsigned(Rows);
      for (unsigned first = 0; first < rows; first += pageRows) {
	if (column == Signal && (fault == Growing || fault == FirstIndex))
	  pageRows = first ? rows - first : 1;
	if (pageRows > rows - first) pageRows = rows - first;
	if (first && column == Count && fault == LateDictionary) {
	  Bytes extra;
	  word(extra, 0, 8);
	  if (!appendPage(file, chunk, extra, true, 1, 0, false)) return false;
	}
	auto payload = values(column, group, first, pageRows, fault);
	unsigned encoding = column == Symbol ? 8 : 0;
	if (numeric && !first) {
	  // Fall back to PLAIN on the second signal page.
	  encoding = fault == Legacy ? 2 : 8;
	  payload.length(column == Time ? 0 : 6);
	  payload.push(fault == BadWidth ? 33 : 2);
	  unsigned entries = column == Time ? Rows : column == Signal ? 2 : Rows - 1;
	  for (unsigned i = 0; i < entries; ++i) {
	    if (i && fault == ShortRun) break;
	    payload.push(fault == LongRun && i == entries - 1 ? 4 : 2);
	    payload.push(i == 1 && (fault == BadIndex || fault == FirstIndex) ? entries : i);
	  }
	}
	if (column == Signal && fault == BadEncoding) encoding = 9;
	bool corrupt = column == Signal &&
	  (fault == BadCompression || (badSnappy && first == pageRows));
	if (!appendPage(file, chunk, payload, false, pageRows, encoding, corrupt)) return false;
      }
    }
  }

  auto footer = file.length();
  CompactOut out{file};
  out.integer(1, 1);
  out.records(2, Fields + 1, [fault](CompactOut &item, unsigned i) {
    if (!i) {
      item.string(4, "schema");
      item.integer(5, Fields);
      return;
    }
    auto column = i - 1;
    const auto &field = Meta[column];
    item.integer(1, physical(column, fault));
    if (field.scale) item.integer(2, 16);
    item.integer(3, column == Signal && fault == Repeated ? 2 :
      column != Time || fault == NullTime);
    item.string(4, field.name);
    if (column == Symbol || (column == Signal && fault == VaryingText))
      item.integer(6, 0); // UTF8
    if (field.scale) {
      item.integer(6, 5); // DECIMAL
      item.integer(7, field.scale);
      item.integer(8, 38);
    }
  });
  out.integer(3, rows * groups, Compact::I64);
  out.records(4, groups, [&chunks, fault, rows](CompactOut &group, unsigned g) {
    group.records(1, Fields, [&chunks, fault, g, rows](CompactOut &column, unsigned c) {
      const auto &chunk = chunks[g][c];
      column.integer(2, chunk.start, Compact::I64);
      column.record(3, [&chunk, fault, c, rows](CompactOut &meta) {
	meta.integer(1, physical(c, fault));
	constexpr unsigned plain[] = {0, 3};
	unsigned dictionary[] = {0, 3, fault == Legacy && c != Symbol ? 2U : 8U};
	meta.integers(2, chunk.data != chunk.start ? ZuSpan<const unsigned>{dictionary, 3} :
	  ZuSpan<const unsigned>{plain, 2});
	meta.textList(3, Meta[c].name);
	meta.integer(4, chunk.codec);
	meta.integer(5, rows, Compact::I64);
	meta.integer(6, chunk.uncompressed, Compact::I64);
	meta.integer(7, chunk.compressed, Compact::I64);
	meta.integer(9, chunk.data, Compact::I64);
	if (chunk.data != chunk.start) meta.integer(11, chunk.start, Compact::I64);
      });
    });
    unsigned size = 0;
    for (const auto &chunk : chunks[g]) size += chunk.uncompressed;
    group.integer(2, size, Compact::I64);
    group.integer(3, rows, Compact::I64);
  });
  out.finish();
  auto footerSize = fault == BadFooter ? file.length() : file.length() - footer;
  word(file, footerSize, 4);
  file.append(reinterpret_cast<const uint8_t *>("PAR1"), 4);

  ZiFile output{path, ZiFile::Write | ZiFile::GC};
  return output && output.write(file.data(), file.length()) == Zi::OK;
}

// Repeat one carrier across the 32-row boundary. Compact metadata uses
// converted types so these fixtures also exercise the legacy annotations.
struct Carrier {
  int		physical;
  int		converted;
  unsigned	width;
  int		scale;
  int128_t	value;
};

inline bool writeCarrier(const Zi::Path &path, Carrier spec, bool dictionary)
{
  using namespace ZdfPq;
  constexpr unsigned rows = 39;
  Bytes file;
  file.append(reinterpret_cast<const uint8_t *>("PAR1"), 4);
  Chunk chunk{4, 4, 0};
  Bytes entry;
  if (spec.physical == Physical::Fixed) {
    for (unsigned i = spec.width; i; --i)
      entry.push(uint8_t(uint128_t(spec.value)>>((i - 1)<<3)));
  } else word(entry, uint64_t(spec.value), spec.width);
  Bytes payload;
  if (dictionary) {
    if (!appendPage(file, chunk, entry, true, 1, 0, false)) return false;
    chunk.data = file.length();
    payload.push(0);
    payload.push(rows<<1);
  } else {
    for (unsigned i = 0; i < rows; ++i) payload.append(entry.data(), entry.length());
  }
  if (!appendPage(file, chunk, payload, false, rows, dictionary ? 8 : 0, false))
    return false;
  auto footer = file.length();
  CompactOut out{file};
  out.integer(1, 1);
  out.records(2, 2, [spec](CompactOut &item, unsigned i) {
    if (!i) {
      item.string(4, "schema");
      item.integer(5, 1);
      return;
    }
    item.integer(1, spec.physical);
    if (spec.physical == Physical::Fixed) item.integer(2, spec.width);
    item.integer(3, 0);
    item.string(4, "x");
    if (spec.converted >= 0) item.integer(6, spec.converted);
    if (spec.converted == 5) {
      item.integer(7, spec.scale);
      item.integer(8, spec.width == 16 ? 38 : spec.width == 1 ? 2 : 4);
    }
  });
  out.integer(3, rows, Compact::I64);
  out.records(4, 1, [&chunk, spec, dictionary](CompactOut &group, unsigned) {
    group.records(1, 1, [&chunk, spec, dictionary](CompactOut &column, unsigned) {
      column.integer(2, chunk.start, Compact::I64);
      column.record(3, [&chunk, spec, dictionary](CompactOut &meta) {
	meta.integer(1, spec.physical);
	constexpr unsigned encodings[] = {0, 8};
	meta.integers(2, {encodings, dictionary ? 2U : 1U});
	meta.textList(3, "x");
	meta.integer(4, 0);
	meta.integer(5, rows, Compact::I64);
	meta.integer(6, chunk.uncompressed, Compact::I64);
	meta.integer(7, chunk.compressed, Compact::I64);
	meta.integer(9, chunk.data, Compact::I64);
	if (dictionary) meta.integer(11, chunk.start, Compact::I64);
      });
    });
    group.integer(2, chunk.uncompressed, Compact::I64);
    group.integer(3, rows, Compact::I64);
  });
  out.finish();
  word(file, file.length() - footer, 4);
  file.append(reinterpret_cast<const uint8_t *>("PAR1"), 4);
  ZiFile output{path, ZiFile::Write | ZiFile::GC};
  return output && output.write(file.data(), file.length()) == Zi::OK;
}

} // namespace ZdfPqTest

#endif /* ZdfPqTestData_HH */

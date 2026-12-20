//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/ZuByteSwap.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuDecimalFn.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuUTF.hh>

#include <zof/ZmHeap.hh>

#include <zof/ZtArray.hh>

#include <zof/ZfStruct.hh>

#include <zof/ZiFile.hh>

#include <zof/Zcomp.hh>

#include "ZdfPqWire.hh"

namespace ZdfPq {

enum { MaxFooter = 64<<20, MaxHeader = 64<<10, MaxFields = 4096 };

namespace Encoding {
  enum { Plain, PlainDict = 2, RLE = 3, Dict = 8 };
}

namespace PageType {
  enum { Data, Dictionary = 2 };
}

template <typename T>
using ReadArray = ZtArray<T, ZtArrayHeapID<"ZdfPq.Read">>;

using Bytes = ZtBArray<ZtArrayHeapID<"ZdfPq.Bytes">>;

class Cursor {
public:
  Cursor() = default;
  Cursor(ZuBSpan bytes) : m_bytes{bytes} { }

  bool good() const { return m_good; }
  bool reject() { m_good = false; return false; }
  uint64_t remaining() const { return m_bytes.length(); }

  ZuBSpan take(uint64_t n) {
    if (n > remaining()) {
      reject();
      return {};
    }
    auto data = m_bytes.data();
    if (n) m_bytes = {data + n, remaining() - n};
    return {data, n};
  }

  uint8_t byte() {
    auto value = take(1);
    return value.length() ? value[0] : 0;
  }

  template <typename T>
  T little() {
    auto value = take(sizeof(T));
    if (!value.length()) return T(0);
    ZuLittleEndian<T> storage;
    memcpy(&storage, value.data(), sizeof(T));
    return storage;
  }

  uint64_t var() {
    uint64_t value = 0;
    for (unsigned shift = 0; shift < 64; shift += 7) {
      auto b = byte();
      if (shift == 63 && b > 1) break;
      value |= uint64_t(b & 127)<<shift;
      if (!(b & 128)) return value;
    }
    reject();
    return 0;
  }

  int64_t zigzag() {
    auto raw = var();
    return int64_t((raw>>1) ^ (uint64_t(0) - (raw & 1)));
  }

  int i32(int type) {
    if (type != Compact::I32) { reject(); return 0; }
    auto value = zigzag();
    if (value != int32_t(value)) { reject(); return 0; }
    return int(value);
  }

  int64_t i64(int type) {
    if (type != Compact::I64) { reject(); return 0; }
    return zigzag();
  }

  bool boolean(int type) {
    if (type != Compact::True && type != Compact::False) reject();
    return type == Compact::True;
  }

  ZuCSpan text(int type) {
    if (type != Compact::Binary) { reject(); return {}; }
    auto bytes = take(var());
    return {reinterpret_cast<const char *>(bytes.data()), bytes.length()};
  }

  unsigned list(int type, int &element) {
    if (type != Compact::List && type != Compact::Set) { reject(); return 0; }
    auto header = byte();
    element = header & 15;
    unsigned shortCount = header>>4;
    auto count = shortCount == 15 ? var() : shortCount;
    if (element <= Compact::Stop || element > Compact::Struct || count > remaining()) {
      reject();
      return 0;
    }
    return unsigned(count);
  }

  template <typename Fn>
  bool object(int type, Fn fn) {
    if (type != Compact::Struct) return reject();
    int last = 0;
    while (good()) {
      auto tag = byte();
      if (!tag) return good();
      auto delta = tag>>4;
      auto id = delta ? last + delta : zigzag();
      auto fieldType = tag & 15;
      if (id <= 0 || id > INT16_MAX || fieldType <= Compact::Stop ||
	  fieldType > Compact::Struct) return reject();
      last = int(id);
      if (!fn(last, fieldType)) return reject();
    }
    return false;
  }

  bool skip(int type, unsigned depth = 0, bool element = false) {
    if (depth == 32) return reject();
    switch (type) {
      case Compact::True: case Compact::False:
	if (element) boolean(byte());
	break;
      case Compact::Byte: byte(); break;
      case Compact::I16: case Compact::I32: case Compact::I64: var(); break;
      case Compact::Double: take(8); break;
      case Compact::Binary: take(var()); break;
      case Compact::List: case Compact::Set: {
	int elem = 0;
	auto n = list(type, elem);
	for (unsigned i = 0; i < n && good(); ++i) skip(elem, depth + 1, true);
      } break;
      case Compact::Map: {
	auto n = var();
	if (!n) break;
	auto elem = byte();
	if (n > (remaining()>>1)) return reject();
	for (unsigned i = 0; i < n && good(); ++i) {
	  skip(elem>>4, depth + 1, true);
	  skip(elem & 15, depth + 1, true);
	}
      } break;
      case Compact::Struct:
	return object(type, [this, depth](int, int elem) { return skip(elem, depth + 1); });
      default: return reject();
    }
    return good();
  }

private:
  ZuBSpan	m_bytes;
  bool		m_good = true;
};

struct Element {
  Field	field;
  int	repeat = -1;
  int	children = -1;
  int	converted = -1;
  int	unit = -1;
  int	scale = -1;
  int	precision = -1;
  bool	utc = false;
};

static bool parseLogical(Cursor &in, int type, Element &e)
{
  unsigned count = 0;
  return in.object(type, [&in, &e, &count](int id, int elem) {
    if (++count != 1 || elem != Compact::Struct) return false;
    switch (id) {
      case 1:
	e.field.logical = Logical::String;
	return in.skip(elem);
      case 5:
	e.field.logical = Logical::Decimal;
	return in.object(elem, [&in, &e](int id, int field) {
	  if (id == 1) e.field.scale = in.i32(field);
	  else if (id == 2) e.field.precision = in.i32(field);
	  else return in.skip(field);
	  return in.good();
	});
      case 8:
	e.field.logical = Logical::Timestamp;
	return in.object(elem, [&in, &e](int id, int field) {
	  if (id == 1) e.utc = in.boolean(field);
	  else if (id == 2)
	    return in.object(field, [&in, &e](int id, int unit) {
	      if (e.unit != -1) return false;
	      e.unit = id;
	      return in.skip(unit);
	    });
	  else return in.skip(field);
	  return in.good();
	});
      case 10: {
	e.field.logical = Logical::Integer;
	bool haveSign = false;
	return in.object(elem, [&in, &e, &haveSign](int id, int field) {
	  if (id == 1) {
	    if (field != Compact::Byte) return false;
	    e.field.bitWidth = in.byte();
	  } else if (id == 2) {
	    e.field.isSigned = in.boolean(field);
	    haveSign = true;
	  } else return in.skip(field);
	  return in.good();
	}) && haveSign;
      }
      default:
	e.field.logical = -1;
	return in.skip(elem);
    }
  }) && count == 1;
}

static bool parseElement(Cursor &in, Element &e)
{
  return in.object(Compact::Struct, [&in, &e](int id, int type) {
    switch (id) {
      case 1: e.field.physical = in.i32(type); break;
      case 2: e.field.width = in.i32(type); break;
      case 3: e.repeat = in.i32(type); break;
      case 4: e.field.name = in.text(type); break;
      case 5: e.children = in.i32(type); break;
      case 6: e.converted = in.i32(type); break;
      case 7: e.scale = in.i32(type); break;
      case 8: e.precision = in.i32(type); break;
      case 10: return parseLogical(in, type, e);
      default: return in.skip(type);
    }
    return in.good();
  });
}

static bool bindField(Element &e)
{
  auto &f = e.field;
  if (!f.name || e.children > 0 || e.repeat < 0 || e.repeat > 1) return false;
  f.optional = e.repeat == 1;
  if (f.logical == Logical::None && e.converted >= 0) {
    if (!e.converted) f.logical = Logical::String;
    else if (e.converted == 5) {
      f.logical = Logical::Decimal;
      f.precision = e.precision;
      f.scale = e.scale;
    } else if (e.converted >= 11 && e.converted <= 18) {
      f.logical = Logical::Integer;
      f.isSigned = e.converted >= 15;
      f.bitWidth = 8<<((e.converted - 11) & 3);
    } else return false;
  }
  auto rawWidth = f.physical == Physical::Int64 ? 64 :
    f.physical == Physical::Int32 ? 32 : 0;
  switch (f.logical) {
    case Logical::None:
      f.bitWidth = rawWidth;
      return rawWidth || f.physical == Physical::Float || f.physical == Physical::Double;
    case Logical::String:
      return f.physical == Physical::ByteArray;
    case Logical::Integer:
      return rawWidth == 32 ? f.bitWidth == 8 || f.bitWidth == 16 || f.bitWidth == 32 :
	rawWidth == 64 && f.bitWidth == 64;
    case Logical::Timestamp:
      f.bitWidth = 64;
      return rawWidth == 64 && e.utc && e.unit == 3;
    case Logical::Decimal: {
      int maxPrecision;
      if (f.physical == Physical::Fixed) {
	if (f.width < 1 || f.width > 16) return false;
	maxPrecision = ((f.width<<3) - 1) * 30103/100000;
      } else if (rawWidth) {
	maxPrecision = rawWidth == 32 ? 9 : 18;
      } else return false;
      return f.scale >= 0 && f.precision > 0 &&
	f.scale <= f.precision && f.precision <= maxPrecision;
    }
    default: return false;
  }
}

struct Chunk {
  FieldName	name;
  int64_t	count = -1;
  int64_t	size = -1;
  int64_t	data = -1;
  int64_t	dict = -1;
  int		physical = -1;
  int		codec = -1;
  bool		encodings = false;
  bool		badEncoding = false;
  bool		valid = true;
};

struct Group {
  ReadArray<Chunk>	chunks;
  int64_t		count = -1;
};

static bool readChunk(Cursor &in, Chunk &chunk)
{
  return in.object(Compact::Struct, [&in, &chunk](int id, int type) {
    if (id == 1) {
      if (in.text(type).length()) chunk.valid = false;
      return in.good();
    }
    if (id == 8 || id == 9) chunk.valid = false;
    if (id != 3) return in.skip(type);
    return in.object(type, [&in, &chunk](int id, int type) {
      switch (id) {
	case 1: chunk.physical = in.i32(type); break;
	case 2: {
	  int elem = 0;
	  auto count = in.list(type, elem);
	  if (elem != Compact::I32) return false;
	  chunk.encodings = count;
	  for (unsigned i = 0; i < count && in.good(); ++i) {
	    auto enc = in.i32(elem);
	    if (enc != Encoding::Dict && enc != Encoding::PlainDict &&
		enc != Encoding::Plain && enc != Encoding::RLE) chunk.badEncoding = true;
	  }
	} break;
	case 3: {
	  int elem = 0;
	  auto count = in.list(type, elem);
	  if (elem != Compact::Binary || count != 1) return false;
	  chunk.name = in.text(elem);
	} break;
	case 4: chunk.codec = in.i32(type); break;
	case 5: chunk.count = in.i64(type); break;
	case 7: chunk.size = in.i64(type); break;
	case 9: chunk.data = in.i64(type); break;
	case 11: chunk.dict = in.i64(type); break;
	default: return in.skip(type);
      }
      return in.good();
    });
  });
}

static bool readGroup(Cursor &in, Group &group, unsigned &chunksLeft)
{
  return in.object(Compact::Struct, [&in, &group, &chunksLeft](int id, int type) {
    if (id == 1) {
      int elem = 0;
      auto count = in.list(type, elem);
      if (elem != Compact::Struct || !count || count > MaxFields || count > chunksLeft)
	return false;
      chunksLeft -= count;
      group.chunks.length(count);
      for (auto &chunk : group.chunks)
	if (!readChunk(in, chunk)) return false;
    } else if (id == 3) group.count = in.i64(type);
    else return in.skip(type);
    return in.good();
  });
}

struct Page {
  int	type = -1;
  int	uncompressed = -1;
  int	compressed = -1;
  int	rows = -1;
  int	encoding = -1;
  int	definition = -1;
  int	body = -1;
};

static bool readPage(Cursor &in, Page &page)
{
  return in.object(Compact::Struct, [&in, &page](int id, int type) {
    switch (id) {
      case 1: page.type = in.i32(type); break;
      case 2: page.uncompressed = in.i32(type); break;
      case 3: page.compressed = in.i32(type); break;
      case 5: case 7:
	if (page.body >= 0) return false;
	page.body = id;
	return in.object(type, [&in, &page, id](int field, int type) {
	  if (field == 1) page.rows = in.i32(type);
	  else if (field == 2) page.encoding = in.i32(type);
	  else if (id == 5 && field == 3) page.definition = in.i32(type);
	  else return in.skip(type);
	  return in.good();
	});
      default: return in.skip(type);
    }
    return in.good();
  });
}

// Definition levels and dictionary indices share the RLE/bit-packed hybrid.
class Hybrid {
public:
  Hybrid() = default;
  Hybrid(ZuBSpan bytes, unsigned width) : m_input{bytes}, m_width{width} { }

  bool get(unsigned &value) {
    if (!m_left) {
      auto code = m_input.var();
      if (code < 2 || code > UINT32_MAX) return false;
      m_packed = code & 1;
      m_left = code>>1;
      if (m_packed) {
	m_group = m_input.take(uint64_t(m_left) * m_width);
	m_left <<= 3;
	m_bit = 0;
      } else {
	m_repeated = 0;
	unsigned n = (m_width + 7)>>3;
	for (unsigned i = 0; i < n; ++i) m_repeated |= unsigned(m_input.byte())<<(i<<3);
	if (m_width < 32 && m_repeated >= unsigned(1)<<m_width) return false;
      }
      if (!m_input.good()) return false;
    }
    --m_left;
    if (!m_packed) { value = m_repeated; return true; }
    value = 0;
    for (unsigned taken = 0; taken < m_width; ) {
      unsigned avail = 8 - (m_bit & 7);
      auto n = avail < m_width - taken ? avail : m_width - taken;
      auto part = unsigned(m_group[m_bit>>3])>>(m_bit & 7);
      value |= (part & ((1U<<n) - 1))<<taken;
      m_bit += n;
      taken += n;
    }
    return true;
  }

  bool complete() const {
    return m_input.good() && !m_input.remaining() && (!m_left || (m_packed && m_left < 8));
  }

private:
  Cursor	m_input;
  ZuBSpan	m_group;
  uint64_t	m_left = 0;
  uint64_t	m_bit = 0;
  unsigned	m_width = 0;
  unsigned	m_repeated = 0;
  bool		m_packed = false;
};

static bool validText(ZuCSpan text)
{
  auto in = reinterpret_cast<const uint8_t *>(text.data());
  uint64_t left = text.length();
  while (left) {
    if (*in < 128) { ++in; --left; continue; }
    uint32_t point;
    auto n = ZuUTF8::in(in, left, point);
    if (!n || n != ZuUTF8::out(point) || point > 0x10ffff ||
	(point >= 0xd800 && point <= 0xdfff)) return false;
    for (unsigned i = 1; i < n; ++i)
      if ((in[i] & 0xc0) != 0x80) return false;
    in += n;
    left -= n;
  }
  return true;
}

static ZuCSpan plainText(Cursor &in)
{
  auto bytes = in.take(in.little<uint32_t>());
  ZuCSpan text{reinterpret_cast<const char *>(bytes.data()), bytes.length()};
  if (!validText(text)) in.reject();
  return text;
}

int Field::code() const
{
  using namespace ZfFieldTC;
  switch (logical) {
    case Logical::String: return String;
    case Logical::Timestamp: return DateTime;
    case Logical::Decimal: return Decimal;
  }
  switch (bitWidth) {
    case 8: return isSigned ? Int8 : UInt8;
    case 16: return isSigned ? Int16 : UInt16;
    case 32: return isSigned ? Int32 : UInt32;
    case 64: return isSigned ? Int64 : UInt64;
    default: return Float;
  }
}

static unsigned physicalWidth(const Field &field)
{
  switch (field.physical) {
    case Physical::Float: case Physical::Int32: return 4;
    case Physical::Double: case Physical::Int64: return 8;
    default: return field.width;
  }
}

template <unsigned PhysicalType, bool Divide>
static ZuDecimal decimal(Cursor &in, unsigned width, int128_t factor, uint8_t &outcome)
{
  int128_t n;
  if constexpr (PhysicalType == Physical::Int32) n = in.little<int32_t>();
  else if constexpr (PhysicalType == Physical::Int64) n = in.little<int64_t>();
  else {
    auto bytes = in.take(width);
    if (!in.good()) return {};
    auto raw = bytes[0] & 0x80 ? ~uint128_t(0) : uint128_t(0);
    for (auto b : bytes) raw = (raw<<8) | b;
    n = int128_t(raw);
  }
  if constexpr (Divide) {
    auto quotient = n/factor;
    if (n % factor) outcome = quotient ? Outcome::Rounded : Outcome::Zeroed;
    return ZuDecimal::Unscaled{quotient};
  }
  int128_t scaled;
  if (__builtin_mul_overflow(n, factor, &scaled) || !ZuDecimal::valid(scaled)) {
    outcome = Outcome::Nulled;
    return {};
  }
  return ZuDecimal::Unscaled{scaled};
}

template <typename T, unsigned PhysicalType, bool Divide>
static T plain(Cursor &in, unsigned width, int128_t factor, uint8_t &outcome)
{
  if constexpr (ZuIs_<T, ZuCSpan>{}) return plainText(in);
  else if constexpr (ZuIs_<T, ZuDateTime>{})
    return ZuDateTime{ZuTime{ZuTime::Nano{in.little<int64_t>()}}};
  else if constexpr (ZuIs_<T, ZuDecimal>{})
    return decimal<PhysicalType, Divide>(in, width, factor, outcome);
  else if constexpr (ZuIs_<T, double>{})
    return PhysicalType == Physical::Float ? double(in.little<float>()) : in.little<double>();
  else if constexpr (sizeof(T) < 4) {
    auto n = in.little<int32_t>();
    if (int32_t(T(n)) != n) in.reject();
    return T(n);
  } else return in.little<T>();
}

struct Storage : public ZmHeap<Storage>, public ZmPolymorph {
friend inline ZuStringT<"ZdfPq.Storage"> ZmHeapID(Storage *);

  ReadArray<Values>	columns;
};

struct Column;
struct ChunkState {
  using Decode = unsigned (*)(Column &, Values &, unsigned);

  Decode		decode = nullptr;
  Bytes			page;
  Bytes			dictBytes;
  ReadArray<ZuCSpan>	dict;
  Cursor		values;
  Hybrid		definitions;
  Hybrid		indices;
  int64_t		next = 0;
  int64_t		end = 0;
  int64_t		data = 0;
  uint64_t		rows = 0;
  unsigned		dictCount = 0;
  bool			dictionary = false;
  bool			dictRead = false;
};

struct Column : public ChunkState {
  using Publish = void (*)(Zdf::VColumn &, unsigned);

  Publish	publish;
  Decode	plain;
  Decode	indexed;
  int128_t	factor = 1;
  unsigned	width;
};

class Reader::Impl : public ZmHeap<Reader::Impl> {
friend inline ZuStringT<"ZdfPq.Reader"> ZmHeapID(Impl *);

public:
  Impl(unsigned maxResident, Zi::Path codecDir) :
    m_codecDir{ZuMv(codecDir)}, m_maxResident{maxResident} { }

  ZeException open(const Zi::Path &path) {
    m_path = path;
    if (m_file.open(path, ZiFile::ReadOnly | ZiFile::GC) != Zi::OK)
      return ioError("open input");
    auto size = m_file.size();
    if (size < 0) return ioError("get input size");
    if (size < 12) return error("file is shorter than the Parquet envelope");
    uint8_t start[4], end[8];
    if (auto err = read(0, {start, sizeof(start)})) return err;
    if (auto err = read(size - sizeof(end), {end, sizeof(end)})) return err;
    if (memcmp(start, "PAR1", 4) || memcmp(end + 4, "PAR1", 4))
      return error("invalid Parquet magic");
    auto n = Cursor{{end, sizeof(end)}}.little<uint32_t>();
    if (!n || n > MaxFooter || n > size - 12) return error("invalid Parquet footer length");
    m_footer = size - sizeof(end) - n;
    Bytes footer;
    footer.length(n);
    if (auto err = read(m_footer, {footer.data(), n})) return err;
    return parseFooter({footer.data(), n});
  }

  ZuSpan<const Field> fields() const { return {m_fields.data(), m_fields.length()}; }

  uint64_t rows() const { return m_rows; }
  uint64_t rows(unsigned group) const {
    return group < m_groups.length() ? uint64_t(m_groups[group].count) : UINT64_MAX;
  }

  bool time(unsigned index) {
    if (index >= m_fields.length() || m_values->columns.length()) return false;
    auto &field = m_fields[index];
    if (field.code() != ZfFieldTC::Int64 && field.code() != ZfFieldTC::DateTime)
      return false;
    field.logical = Logical::Timestamp;
    return true;
  }

#ifdef Zdf_TEST
  ReadCounts counts() const { return m_counts; }
#endif

  ZuUnion<bool, ZeException> next(Batch &out) {
    if (m_failure) return m_failure;
    out = {};
    while (m_group < m_groups.length() && m_row == uint64_t(m_groups[m_group].count)) {
      ++m_group;
      m_row = 0;
      for (auto &column : m_columns) static_cast<ChunkState &>(column) = {};
      m_resident = 0;
    }
    if (m_group == m_groups.length()) return false;
    const auto &group = m_groups[m_group];
    if (!m_columns.length()) {
      m_columns.length(group.chunks.length());
      // Each Values owns exactly BatchRows slots and their outcomes.
      static_assert(sizeof(Values) * MaxFields <= 4U<<20);
      m_values->columns.length(group.chunks.length());
      m_batch->columns.size(group.chunks.length());
      for (unsigned i = 0; i < m_columns.length(); ++i)
	bind(m_fields[i], m_values->columns[i], i);
    }
    if (!m_row) {
      for (unsigned i = 0; i < m_columns.length(); ++i) {
	auto &column = m_columns[i];
	const auto &chunk = group.chunks[i];
	column.next = chunk.dict >= 0 ? chunk.dict : chunk.data;
	column.end = column.next + chunk.size;
	column.data = chunk.data;
      }
    }
    out.group = m_group;
    out.index = m_row;
    unsigned length = BatchRows;
    for (unsigned i = 0; i < m_columns.length(); ++i) {
      auto &column = m_columns[i];
      const auto &field = m_fields[i];
      const auto &chunk = group.chunks[i];
      out.field = field.name;
      if (!column.rows) {
	if (auto err = dataPage(column, field, chunk, group.count - m_row)) {
	  m_failure = ZuMv(err);
	  return m_failure;
	}
      }
      if (column.rows < length) length = column.rows;
    }
    for (unsigned i = 0; i < m_columns.length(); ++i) {
      auto &column = m_columns[i];
      const auto &field = m_fields[i];
#ifdef Zdf_TEST
      ++m_counts.ranges;
#endif
      auto filled = column.decode(column, m_values->columns[i], length);
      column.rows -= filled;
      const char *why = nullptr;
      if (filled < length)
	why = "invalid value, dictionary index or definition level";
      else if (!column.rows &&
	  ((!column.values.good() || column.values.remaining()) ||
	    (field.optional && !column.definitions.complete()) ||
	    (column.dictionary && !column.indices.complete())))
	why = "data page has an invalid value count or trailing data";
      else if (m_row + length == uint64_t(group.count) && column.next != column.end)
	why = "column chunk has trailing pages or bytes";
      if (why) {
	out.field = field.name;
	out.index = m_row += filled < length ? filled : length - 1;
	m_failure = rowError(why, field.name);
	return m_failure;
      }
    }
    m_row += length;
    out.length = length;
    publish(out.length);
    out.native = m_batch.ptr();
    out.columns = {m_values->columns.data(), m_values->columns.length()};
    out.field = {};
    return true;
  }

private:
  ZeException error(const char *message, ZuCSpan field = {}) const {
    return ZeEXCEPT(Error, "ZdfPq", ([
      path = m_path, message, field = FieldName{field}
    ](auto &s) {
      s << '"' << path << "\" " << message;
      if (field) s << " in " << field;
    }));
  }

  ZeException rowError(
    const char *message, ZuCSpan field, ZeException cause = {}, const char *codec = nullptr
  ) const {
    return ZeEXCEPT(Error, "ZdfPq", ([
      path = m_path, message, field = FieldName{field}, group = m_group, row = m_row,
      cause = ZuMv(cause), codec
    ](auto &s) {
      s << '"' << path << "\" row group " << group << " row " << row
	<< " field " << field << ": " << message;
      if (codec) s << ' ' << codec << " page";
      if (cause) s << ": " << cause;
    }));
  }

  ZeException ioError(const char *message) const {
    return ZeEXCEPT(Error, "ZdfPq", ([
      path = m_path, message, os = m_file.error()
    ](auto &s) { s << '"' << path << "\" " << message << ": " << os; }));
  }

  ZeException read(int64_t offset, ZuSpan<uint8_t> dest) {
    auto read = m_file.pread(offset, dest.data(), unsigned(dest.length()));
    if (read < 0 && read != Zi::EndOfFile) return ioError("read input");
    if (read != int(dest.length())) return error("short read");
    return {};
  }

  ZeException parseFooter(ZuBSpan bytes) {
    Cursor in{bytes};
    ReadArray<Element> elements;
    int version = 0;
    int64_t rows = -1;
    bool haveGroups = false;
    if (!in.object(Compact::Struct, [
      this, &in, &elements, &version, &rows, &haveGroups
    ](int id, int type) {
      switch (id) {
	case 1: version = in.i32(type); break;
	case 2: {
	  int elem = 0;
	  auto n = in.list(type, elem);
	  if (elem != Compact::Struct || !n || n > MaxFields + 1) return false;
	  elements.length(n);
	  for (auto &e : elements)
	    if (!parseElement(in, e)) return false;
	} break;
	case 3: rows = in.i64(type); break;
	case 4: {
	  int elem = 0;
	  auto n = in.list(type, elem);
	  if (elem != Compact::Struct || n > MaxFooter/sizeof(Group)) return false;
	  haveGroups = true;
	  m_groups.length(n);
	  unsigned chunksLeft = MaxFooter/sizeof(Chunk);
	  for (auto &group : m_groups)
	    if (!readGroup(in, group, chunksLeft)) return false;
	} break;
	case 8: case 9: return false; // encryption
	default: return in.skip(type);
      }
      return in.good();
    }) || in.remaining() || (version != 1 && version != 2) || rows < 0 || !haveGroups)
      return error("invalid or unsupported Parquet footer");
    if (elements.length() < 2 || elements[0].field.physical >= 0 ||
	elements[0].children != int(elements.length() - 1))
      return error("only flat Parquet schemas are supported");
    m_fields.size(elements.length() - 1);
    for (unsigned i = 1; i < elements.length(); ++i) {
      auto &elem = elements[i];
      if (!bindField(elem) || !validText(elem.field.name))
	return error("invalid or unsupported Parquet declaration", elem.field.name);
      m_fields.push(ZuMv(elem.field));
    }
    m_rows = rows;
    for (const auto &group : m_groups) {
      if (group.count < 0 || group.count > rows || group.chunks.length() != m_fields.length())
	return error("invalid row group shape or row count");
      rows -= group.count;
      for (unsigned i = 0; i < m_fields.length(); ++i) {
	const auto &chunk = group.chunks[i];
	const auto &field = m_fields[i];
	if (!chunk.valid) return error("external or encrypted column chunk", field.name);
	if (chunk.codec != Codec::Raw && chunk.codec != Codec::Snappy &&
	    chunk.codec != Codec::Zstd && chunk.codec != Codec::Lz4)
	  return error("unsupported column compression codec", field.name);
	if (chunk.badEncoding)
	  return error("unsupported column encoding", field.name);
	if (!chunk.encodings || chunk.physical != field.physical ||
	    chunk.name != field.name || chunk.count != group.count)
	  return error("invalid column chunk metadata", field.name);
	if (chunk.size == 0 && !group.count) continue;
	int64_t first = chunk.dict >= 0 ? chunk.dict : chunk.data;
	if (!group.count || first < 4 || chunk.data < first || chunk.data >= m_footer ||
	    chunk.size <= 0 || chunk.size > m_footer - first ||
	    chunk.data - first >= chunk.size ||
	    (chunk.dict >= 0 && chunk.dict == chunk.data))
	  return error("column chunk lies outside the data range", field.name);
      }
    }
    if (rows) return error("file row count differs from row groups");
    return {};
  }

  template <typename T, typename NTP>
  bool reserve(ZtArray<T, NTP> &array, unsigned count) {
    if (count > array.size()) {
      auto bytes = (count - array.size()) * sizeof(T);
      if (bytes > m_maxResident - m_resident) return false;
      m_resident += bytes;
      array.null(); // Release the old page before allocating its replacement.
    }
    array.length(count);
    return true;
  }

  ZeException unpack(Column &column, const Field &field, int codec, Page &page) {
    int64_t left = column.end - column.next;
    if (left <= 0) return rowError("column chunk ended before its row count", field.name);
    unsigned n = left < 1024 ? unsigned(left) : 1024;
    m_header.length(n);
    if (auto err = read(column.next, {m_header.data(), n})) return err;
    Cursor in{{m_header.data(), n}};
    if (!readPage(in, page)) {
      auto larger = left < MaxHeader ? unsigned(left) : MaxHeader;
      if (larger == n) return rowError("invalid page header", field.name);
      n = larger;
      m_header.length(n);
      if (auto err = read(column.next, {m_header.data(), n})) return err;
      in = Cursor{{m_header.data(), n}};
      page = {};
      if (!readPage(in, page)) return rowError("invalid or oversized page header", field.name);
    }
    if (page.type == PageType::Data) {
      if (page.body != 5) return rowError("invalid V1 data page header", field.name);
    } else if (page.type == PageType::Dictionary) {
      if (page.body != 7) return rowError("invalid dictionary page header", field.name);
    } else return rowError("only V1 data and dictionary pages are supported", field.name);
    auto consumed = n - in.remaining();
    if (page.compressed < 0 || !validPageSize(page.compressed) ||
	page.uncompressed < 0 || !validPageSize(page.uncompressed) ||
	page.compressed > left - int64_t(consumed) ||
	(codec == Codec::Raw && page.compressed != page.uncompressed))
      return rowError("invalid page size", field.name);
    if (!reserve(column.page, page.uncompressed))
      return rowError("combined page and dictionary buffer limit exceeded", field.name);
    auto offset = column.next + consumed;
    column.next = offset + page.compressed;
    auto direct = uint64_t(page.compressed) <= in.remaining();
    auto src = m_header.data() + consumed;
    if (codec == Codec::Raw) {
      if (page.uncompressed) {
	if (direct) memcpy(column.page.data(), src, page.uncompressed);
	else if (auto err = read(offset, {column.page.data(), unsigned(page.uncompressed)}))
	  return err;
      }
      return {};
    }
    if (!direct) {
      m_compressed.clear();
      m_compressed.length(page.compressed);
      src = m_compressed.data();
      if (auto err = read(offset, {src, unsigned(page.compressed)})) return err;
    }
    auto kind = Codec::kind(codec);
    auto &decoder = m_decoders[kind];
    if (!decoder) {
      auto result = Zcomp::Codec::load(kind, m_codecDir);
      if (result.type())
	return rowError("cannot load page codec", field.name, ZuMv(result.p<1>()));
      decoder = ZuMv(result.p<0>());
    }
    const auto length = unsigned(page.uncompressed);
    uint8_t empty;
    auto dest = length ? column.page.data() : &empty;
    ZuSpan<uint8_t> output{dest, length};
    ZuBSpan input{src, unsigned(page.compressed)};
    auto got = codec == Codec::Lz4 ? decoder->decompressBlock(output, input) :
      decoder->decompress(output, input);
    if (got != length)
      return rowError("invalid", field.name, {}, Codec::name(codec));
    return {};
  }

  bool readDictionary(Column &column, const Field &field, const Page &page) {
    if (column.dictRead ||
	(page.encoding != Encoding::Plain && page.encoding != Encoding::PlainDict) ||
	page.rows < 0) return false;
    column.dictCount = page.rows;
    if (field.logical == Logical::String) {
      if (column.dictCount > column.page.length()>>2 ||
	  !reserve(column.dict, column.dictCount)) return false;
    } else if (uint64_t(column.dictCount) * physicalWidth(field) != column.page.length())
      return false;
    column.dictRead = true;
    column.dictBytes = ZuMv(column.page);
    // Drop the borrowed view so reserve() charges the next page separately.
    column.page.clear();
    if (field.logical != Logical::String) return true;
    Cursor in{{column.dictBytes.data(), column.dictBytes.length()}};
    for (auto &entry : column.dict) {
      entry = plainText(in);
      if (!in.good()) return false;
    }
    return !in.remaining();
  }

  ZeException dataPage(
    Column &column, const Field &field, const Chunk &chunk, uint64_t rows)
  {
    for (;;) {
      auto offset = column.next;
      Page page;
      if (auto err = unpack(column, field, chunk.codec, page)) return err;
      if (page.type == PageType::Dictionary) {
	if (offset != chunk.dict || column.next != column.data ||
	    !readDictionary(column, field, page))
	  return rowError("invalid or unsupported dictionary page", field.name);
	continue;
      }
      if (offset < column.data || page.rows <= 0 || uint64_t(page.rows) > rows ||
	  (offset == column.data && chunk.dict >= 0 && !column.dictRead))
	return rowError("invalid data page location or row count", field.name);
      column.rows = page.rows;
      column.dictionary = page.encoding == Encoding::Dict || page.encoding == Encoding::PlainDict;
      if (column.dictionary ? !column.dictRead : page.encoding != Encoding::Plain)
	return rowError("unsupported data page encoding", field.name);
      Cursor body{{column.page.data(), column.page.length()}};
      if (field.optional) {
	if (page.definition != Encoding::RLE)
	  return rowError("definition levels must use RLE", field.name);
	auto n = body.little<uint32_t>();
	column.definitions = Hybrid{body.take(n), 1};
      }
      if (column.dictionary) {
	if (body.remaining()) {
	  auto width = body.byte();
	  if (width > 32) return rowError("invalid dictionary index width", field.name);
	  column.indices = Hybrid{body.take(body.remaining()), width};
	} else column.indices = {};
      }
      if (!body.good()) return rowError("truncated data page", field.name);
      column.values = body;
      column.decode = column.dictionary ? column.indexed : column.plain;
#ifdef Zdf_TEST
      ++m_counts.pages;
#endif
      return {};
    }
  }

  template <
    typename T, unsigned PhysicalType, bool Divide, bool Optional, bool Dictionary>
  static unsigned decode(Column &column, Values &out, unsigned length)
  {
    auto values = out.values.p<Block<T>>().values;
    for (unsigned row = 0; row < length; ++row) {
      auto &value = values[row];
      auto &outcome = out.outcomes[row];
      outcome = Outcome::Exact;
      if constexpr (Optional) {
	unsigned valid;
	if (!column.definitions.get(valid)) return row;
	if (!valid) {
	  outcome = Outcome::Null;
	  if constexpr (ZuIs_<T, ZuCSpan>{} || ZuIs_<T, ZuDecimal>{} || ZuIs_<T, ZuDateTime>{})
	    value = T{};
	  else value = ZuCmp<T>::null();
	  continue;
	}
      }
      if constexpr (!Dictionary) {
	value = plain<T, PhysicalType, Divide>(
	  column.values, column.width, column.factor, outcome);
	if (!column.values.good()) return row;
      } else {
	unsigned index;
	if (!column.indices.get(index) || index >= column.dictCount) return row;
	if constexpr (ZuIs_<T, ZuCSpan>{}) value = column.dict[index];
	else {
	  auto width = column.width;
	  Cursor in{{column.dictBytes.data() + uint64_t(index) * width, width}};
	  value = plain<T, PhysicalType, Divide>(in, width, column.factor, outcome);
	  if (!in.good()) return row;
	}
      }
    }
    return length;
  }

  template <typename T, unsigned PhysicalType = 0, bool Divide = false>
  void decoder(Values &out, unsigned i) {
    auto &column = m_columns[i];
    column.publish = [](Zdf::VColumn &array, unsigned length) {
      auto &span = array.data.p<ZuSpan<T>>();
      span = ZuSpan<T>{span.data(), length};
    };
    out.values = Block<T>{};
    auto ptr = out.values.p<Block<T>>().values;
    m_batch->columns.push(new Zdf::Column<T>{ZuSpan<T>{ptr, 0}, m_values, BatchRows});
    if (m_fields[i].optional) {
      column.plain = decode<T, PhysicalType, Divide, true, false>;
      column.indexed = decode<T, PhysicalType, Divide, true, true>;
    } else {
      column.plain = decode<T, PhysicalType, Divide, false, false>;
      column.indexed = decode<T, PhysicalType, Divide, false, true>;
    }
  }

  template <unsigned PhysicalType>
  void bindDecimal(Values &out, unsigned i) {
    int scale = m_fields[i].scale - 18;
    m_columns[i].factor = ZuDecimalFn::pow10_128(scale > 0 ? scale : -scale);
    if (scale > 0) decoder<ZuDecimal, PhysicalType, true>(out, i);
    else decoder<ZuDecimal, PhysicalType>(out, i);
  }

  void publish(unsigned length) {
    m_batch->rows = length;
    for (unsigned i = 0; i < m_columns.length(); ++i)
      m_columns[i].publish(*m_batch->columns[i], length);
  }

  void bind(const Field &field, Values &out, unsigned i) {
#ifdef Zdf_TEST
    ++m_counts.bindings;
#endif
    m_columns[i].width = physicalWidth(field);
    switch (field.code()) {
      case ZfFieldTC::Int8: return decoder<int8_t>(out, i);
      case ZfFieldTC::Int16: return decoder<int16_t>(out, i);
      case ZfFieldTC::Int32: return decoder<int32_t>(out, i);
      case ZfFieldTC::Int64: return decoder<int64_t>(out, i);
      case ZfFieldTC::UInt8: return decoder<uint8_t>(out, i);
      case ZfFieldTC::UInt16: return decoder<uint16_t>(out, i);
      case ZfFieldTC::UInt32: return decoder<uint32_t>(out, i);
      case ZfFieldTC::UInt64: return decoder<uint64_t>(out, i);
      case ZfFieldTC::Float:
	if (field.physical == Physical::Float) return decoder<double, Physical::Float>(out, i);
	return decoder<double, Physical::Double>(out, i);
      case ZfFieldTC::Decimal:
	if (field.physical == Physical::Int32) return bindDecimal<Physical::Int32>(out, i);
	if (field.physical == Physical::Int64) return bindDecimal<Physical::Int64>(out, i);
	return bindDecimal<Physical::Fixed>(out, i);
      case ZfFieldTC::DateTime: return decoder<ZuDateTime>(out, i);
      case ZfFieldTC::String: return decoder<ZuCSpan>(out, i);
      default: ZmAssert_(false);
    }
  }

#ifdef Zdf_TEST
  ReadCounts		m_counts;
#endif
  Zi::Path		m_path;
  ZiFile		m_file;
  ReadArray<Field>	m_fields;
  ReadArray<Group>	m_groups;
  ReadArray<Column>	m_columns;
  ZmRef<Storage>	m_values{new Storage};
  ZmRef<Zdf::Table>	m_batch{new Zdf::Table};
  Bytes			m_header;
  Bytes			m_compressed;
  ZeException		m_failure;
  Zi::Path		m_codecDir;
  ZmRef<Zcomp::Codec>	m_decoders[Zcomp::Kind::Zstd + 1];
  int64_t		m_footer = 0;
  uint64_t		m_rows = 0;
  uint64_t		m_row = 0;
  unsigned		m_maxResident;
  unsigned		m_resident = 0;
  unsigned		m_group = 0;
};

Reader::Reader(Zi::Path codecDir, unsigned maxResident) :
  m_impl{new Impl{maxResident, ZuMv(codecDir)}} { }

Reader::~Reader() = default;

ZeException Reader::open(const Zi::Path &path)
{
  return m_impl->open(path);
}

ZuSpan<const Field> Reader::fields() const
{
  return m_impl->fields();
}

uint64_t Reader::rows() const { return m_impl->rows(); }
uint64_t Reader::rows(unsigned group) const { return m_impl->rows(group); }
#ifdef Zdf_TEST
ReadCounts Reader::counts() const { return m_impl->counts(); }
#endif
bool Reader::time(unsigned index) { return m_impl->time(index); }

ZuUnion<bool, ZeException> Reader::next(Batch &batch)
{
  return m_impl->next(batch);
}

} // namespace ZdfPq

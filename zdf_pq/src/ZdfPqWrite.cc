//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Parquet export from native Zdf schemas.

#include <limits.h>
#include <string.h>

#include "csnappy/csnappy.h"
#include <zstd.h>

#include <zof/ZuByteSwap.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmPlatform.hh>
#include <zof/ZmTime.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>

#include <zof/ZiFile.hh>

#include <zof/ZdfStore.hh>

#include <zof/ZdfPq.hh>

#include "ZdfPqWire.hh"

namespace ZdfPq {

ZtEnumImplNS(Compression);

namespace TC = ZfFieldTC;
namespace Prop = ZfVFieldProp;

using Event = ZeException;
using WriteBytes = ZtArray<uint8_t, ZtArrayHeapID<"ZdfPq.WriteBytes">>;

template <typename T>
static void octets(WriteBytes &out, const T &value)
{
  out.append(reinterpret_cast<const uint8_t *>(&value), sizeof(T));
}

static void varint(WriteBytes &out, uint64_t value)
{
  while (value >= 128) {
    out.push(uint8_t(value | 128));
    value >>= 7;
  }
  out.push(uint8_t(value));
}

class CompactOut {
public:
  explicit CompactOut(WriteBytes &out) : m_out{out} { }

  void field(unsigned id, unsigned type) {
    unsigned delta = id - m_prev;
    if (delta && delta <= 15) {
      m_out.push(uint8_t((delta<<4) | type));
    } else {
      m_out.push(uint8_t(type));
      integer(id);
    }
    m_prev = id;
  }
  void integer(int64_t value) {
    varint(m_out, (uint64_t(value)<<1) ^ uint64_t(-int64_t(value < 0)));
  }
  void i32(unsigned id, int32_t value) {
    field(id, Compact::I32);
    integer(value);
  }
  void i64(unsigned id, int64_t value) {
    field(id, Compact::I64);
    integer(value);
  }
  void byte(unsigned id, uint8_t value) {
    field(id, Compact::Byte);
    m_out.push(value);
  }
  void boolean(unsigned id, bool value) { field(id, value ? Compact::True : Compact::False); }
  void binary(ZuCSpan value) {
    varint(m_out, value.length());
    m_out.append(reinterpret_cast<const uint8_t *>(value.data()), value.length());
  }
  void binary(unsigned id, ZuCSpan value) {
    field(id, Compact::Binary);
    binary(value);
  }
  void list(unsigned id, unsigned type, unsigned count) {
    field(id, Compact::List);
    if (count < 15) {
      m_out.push(uint8_t((count<<4) | type));
    } else {
      m_out.push(uint8_t(0xf0 | type));
      varint(m_out, count);
    }
  }
  void stop() { m_out.push(uint8_t(Compact::Stop)); }

private:
  WriteBytes	&m_out;
  unsigned	m_prev = 0;
};

enum {
  PlainEncoding = 0,
  RLEEncoding = 3,
  DataPageV1 = 0,
  Required = 0,
  Optional = 1,
  PageRows = 1024,
  PageBytes = 4<<20
};

struct ExportColumn {
  using Encode = bool (*)(ExportColumn &, const void *);

  const ZfVField	*field = nullptr;
  unsigned		slot = 0;
  unsigned		physical = 0;
  unsigned		logical = Logical::None;
  unsigned		bits = 0;
  bool			sign = false;
  bool			required = false;
  bool			series = false;
  bool			constantPresent = false;
  bool			lastPresent = false;
  unsigned		run = 0;
  Encode		encode = nullptr;
  WriteBytes		values;
  WriteBytes		levels;
  WriteBytes		constant;

  ZuCSpan name() const { return field->name; }
  void flushLevel() {
    if (!run) return;
    varint(levels, uint64_t(run)<<1);
    levels.push(uint8_t(lastPresent));
    run = 0;
  }
  void level(bool present) {
    if (required) return;
    if (run && present != lastPresent) flushLevel();
    lastPresent = present;
    ++run;
  }
  void clearPage() {
    levels.clear();
    values.clear();
  }
};

static bool stringValue(ExportColumn &column, ZuCSpan value, bool present)
{
  // PLAIN strings include a four-byte length, even for an empty string.
  if (value.length() > MaxPage - sizeof(uint32_t)) return false;
  if (column.required && !present) return false;
  column.level(present);
  if (present) {
    octets(column.values, ZuLittleEndian<uint32_t>{uint32_t(value.length())});
    column.values.append(ZuBSpan{value}.data(), value.length());
  }
  return true;
}

template <unsigned Code>
static bool encodeValue(ExportColumn &column, const void *row)
{
  auto value = column.field->get.get<Code>(row, column.slot);
  using T = decltype(value);
  if constexpr (Code == TC::String || Code == TC::CString) {
    ZuCSpan string{value};
    return stringValue(column, string, string.data());
  } else {
    const bool present = !ZuNull(value);
    if (!present && column.required) return false;
    column.level(present);
    if (!present) return true;
    if constexpr (Code == TC::Decimal) {
      if (!ZuDecimal::valid(value.value)) return false;
      octets(column.values, ZuBigEndian<int128_t>{value.value});
    } else if constexpr (Code == TC::Float) {
      octets(column.values, ZuLittleEndian<uint64_t>{ZuPun<double, uint64_t>(value).out});
    } else if constexpr (Code == TC::Time) {
      // Widen before combining seconds and nanoseconds, including negative instants.
      auto ns = int128_t(value.sec()) * 1000000000 + value.nsec();
      if (ns < INT64_MIN || ns > INT64_MAX) return false;
      octets(column.values, ZuLittleEndian<uint64_t>{uint64_t(ns)});
    } else {
      if constexpr (ZuIsSame<T, int128_t>{}) {
	if (value < INT64_MIN || value > INT64_MAX) return false;
      }
      if constexpr (ZuIsSame<T, uint128_t>{}) {
	if (value > UINT64_MAX) return false;
      }
      if constexpr (sizeof(T) <= 4)
	octets(column.values, ZuLittleEndian<uint32_t>{uint32_t(value)});
      else
	octets(column.values, ZuLittleEndian<uint64_t>{uint64_t(value)});
    }
    return true;
  }
}

static bool bindColumn(ExportColumn &column)
{
  switch (column.field->type->code) {
    case TC::CString:
      column.encode = encodeValue<TC::CString>;
      column.physical = Physical::ByteArray;
      column.logical = Logical::String;
      return !column.series;
    case TC::String:
      column.encode = encodeValue<TC::String>;
      column.physical = Physical::ByteArray;
      column.logical = Logical::String;
      return !column.series;
    case TC::Float:
      column.encode = encodeValue<TC::Float>;
      column.physical = Physical::Double;
      return true;
    case TC::Time:
      column.encode = encodeValue<TC::Time>;
      column.physical = Physical::Int64;
      column.logical = Logical::Timestamp;
      return true;
    case TC::Decimal:
      column.encode = encodeValue<TC::Decimal>;
      column.physical = Physical::Fixed;
      column.logical = Logical::Decimal;
      return true;
    default:
	return ZuSwitch::dispatch<TC::UInt128 + 1>(
	column.field->type->code, [&column](auto code) {
	  if constexpr (code >= TC::Int8 && code <= TC::UInt128) {
	    using T = TC::Type<code>;
	    column.encode = encodeValue<code>;
	    column.physical = sizeof(T) <= 4 ? Physical::Int32 : Physical::Int64;
	    column.logical = Logical::Integer;
	    column.bits = sizeof(T) <= 8 ? sizeof(T)<<3 : 64;
	    column.sign = ZuTraits<T>::IsSigned;
	    return true;
	  } else {
	    return false;
	  }
	});
  }
}

static void schemaLeaf(WriteBytes &out, const ExportColumn &column)
{
  CompactOut leaf{out};
  leaf.i32(1, column.physical);
  if (column.logical == Logical::Decimal) leaf.i32(2, 16);
  leaf.i32(3, column.required ? Required : Optional);
  leaf.binary(4, column.name());
  switch (column.logical) {
    case Logical::String: leaf.i32(6, 0); break; // UTF8
    case Logical::Decimal:
      leaf.i32(6, 5); // DECIMAL
      leaf.i32(7, 18);
      leaf.i32(8, 38);
      break;
    case Logical::Integer:
      leaf.i32(6, (column.sign ? 15 : 11) + ZuIntrin::ctz(column.bits) - 3);
      break;
  }
  if (column.logical != Logical::None) {
    leaf.field(10, Compact::Struct);
    CompactOut logical{out};
    switch (column.logical) {
      case Logical::String: {
	logical.field(1, Compact::Struct);
	CompactOut{out}.stop();
      } break;
      case Logical::Decimal: {
	logical.field(5, Compact::Struct);
	CompactOut decimal{out};
	decimal.i32(1, 18);
	decimal.i32(2, 38);
	decimal.stop();
      } break;
      case Logical::Timestamp: {
	logical.field(8, Compact::Struct);
	CompactOut timestamp{out};
	timestamp.boolean(1, true);
	timestamp.field(2, Compact::Struct);
	CompactOut unit{out};
	unit.field(3, Compact::Struct); // NANOS
	CompactOut{out}.stop();
	unit.stop();
	timestamp.stop();
      } break;
      case Logical::Integer: {
	logical.field(10, Compact::Struct);
	CompactOut integer{out};
	integer.byte(1, column.bits);
	integer.boolean(2, column.sign);
	integer.stop();
      } break;
    }
    logical.stop();
  }
  leaf.stop();
}

class Export : public ZmHeap<Export>, public ZmObject {
friend inline ZuStringT<"ZdfPq.Export"> ZmHeapID(Export *);

  using Columns = ZtArray<ExportColumn, ZtArrayHeapID<"ZdfPq.ExportColumns">>;

public:
  Export(Zi::Path path, SaveFn done, int codec) :
    m_path{ZuMv(path)}, m_done{ZuMv(done)}, m_codec{codec} { }
  ~Export() {
    cleanup();
    ZSTD_freeCCtx(m_zstd);
  }

  void start(ZmRef<Zdf::DataFrame> frame) {
    if (!frame || !frame->opened()) {
      finish(ZeEXCEPT(Error, "ZdfPq", "could not reopen dataframe for export"));
      return;
    }
    m_frame = ZuMv(frame);
    if (auto event = schema(); !!event) { finish(ZuMv(event)); return; }
    auto binding = m_frame->bind(static_cast<ZfVSchema *>(m_frame->factory()));
    if (!binding) {
      finish(ZeEXCEPT(Error, "ZdfPq", "could not bind native dataframe schema"));
      return;
    }
    if (auto event = open(); !!event) { finish(ZuMv(event)); return; }
    binding->scan(0, m_frame->count(), [
      self = ZmRef{this}
    ](Zdf::Offset offset, ZuTime, const void *row) {
      return self->append(offset, row);
    }, [self = ZmRef{this}](Zdf::ReadResult result) {
      if (result.type()) self->finish(ZuMv(result.p<1>()));
      else self->complete(result.p<0>().filled);
    });
  }

private:
  static Event columnError(const ExportColumn &column, Zdf::Offset row, const char *reason) {
    return ZeEXCEPT(Error, "ZdfPq", ([
      name = Zdf::FrameString{column.name()}, row, reason
    ](auto &s) { s << name << " at dataframe offset " << row << ": " << reason; }));
  }

  Event schema() {
    const auto &fields = m_frame->schema()->fields;
    auto constants = m_frame->constants();
    const auto key = m_frame->idField();
    uint64_t rowBytes = 0;
    m_columns.size(fields.length());
    for (unsigned i = 0; i < fields.length(); ++i) {
      auto field = fields[i];
      bool series = field->props & Prop::Series();
      if (!series && !constants && field != key) continue;
      auto &column = *m_columns.push(ExportColumn{});
      column.field = field;
      column.slot = i;
      column.series = series;
      column.required = field == key || (series && field->type->code == TC::Time &&
	  ((field->props | field->type->props) & Prop::Index()));
      if (!bindColumn(column)) return columnError(column, 0, "unsupported native field type");
      if (series) {
	rowBytes += 18; // At most one 16-byte value and two definition-level bytes.
	continue;
      }
      bool ok;
      if (field == key) {
	auto name = ZuCSpan{m_frame->frameKey().name};
	ok = stringValue(column, name, bool(name));
	column.constantPresent = true;
      } else {
	ok = column.encode(column, constants);
	column.constantPresent = column.lastPresent;
      }
      if (!ok) return columnError(column, 0, "constant outside Parquet field range");
      column.constant = ZuMv(column.values);
      column.values.clear(); // ZtArray moves leave a view of the original bytes.
      column.run = 0;
      rowBytes += column.constant.length() + 2;
    }
    if (rowBytes > PageBytes/PageRows) {
      auto cap = PageBytes/rowBytes;
      m_pageRows = cap ? cap : 1;
    }
    return {};
  }

  Event open() {
    Zi::Path leaf;
    leaf << ".zdf-pq-" << Zm::getPID() << "-" << Zm::getTID() << "-" << Zm::monotonicNS();
    auto path = ZiFile::append(ZiFile::dirname(m_path), leaf);
    if (m_file.open(path, ZiFile::WriteOnly | ZiFile::Create | ZiFile::Exclusive |
	ZiFile::NoFollow | ZiFile::GC, 0600) != Zi::OK)
      return fileError("opening temporary output", m_file.error());
    m_temp = ZuMv(path);
    static constexpr uint8_t magic[] = {'P', 'A', 'R', '1'};
    return write(magic);
  }

  Event append(Zdf::Offset offset, const void *row) {
    for (auto &column : m_columns) {
      if (column.series) {
	if (!column.encode(column, row))
	  return columnError(column, offset, "value outside Parquet field range");
      } else {
	column.level(column.constantPresent);
	column.values.append(column.constant.data(), column.constant.length());
      }
    }
    if (++m_rows < m_pageRows) return {};
    return flushGroup();
  }

  Event flushGroup() {
    if (!m_rows) return {};
    if (m_groupCount == INT32_MAX)
      return ZeEXCEPT(Error, "ZdfPq", "too many row groups for a Parquet footer");
    ++m_groupCount;
    CompactOut group{m_groups};
    group.list(1, Compact::Struct, m_columns.length());
    uint64_t expandedTotal = 0;
    for (auto &column : m_columns) {
      const auto start = m_offset;
      auto result = page(column);
      if (result.is<Event>()) return ZuMv(result.p<Event>());
      auto expanded = result.p<uint64_t>();
      expandedTotal += expanded;
      CompactOut chunk{m_groups};
      chunk.i64(2, 0); // Deprecated offset of a separate column metadata record.
      chunk.field(3, Compact::Struct);
      CompactOut meta{m_groups};
      meta.i32(1, column.physical);
      meta.list(2, Compact::I32, column.required ? 1 : 2);
      meta.integer(PlainEncoding);
      if (!column.required) meta.integer(RLEEncoding);
      meta.list(3, Compact::Binary, 1);
      meta.binary(column.name());
      meta.i32(4, m_codec);
      meta.i64(5, m_rows);
      meta.i64(6, expanded);
      meta.i64(7, m_offset - start);
      meta.i64(9, start);
      meta.stop();
      chunk.stop();
      column.clearPage();
    }
    group.i64(2, expandedTotal);
    group.i64(3, m_rows);
    group.stop();
    m_rows = 0;
    return {};
  }

  Event pageError(const ExportColumn &column, const char *reason) const {
    return ZeEXCEPT(Error, "ZdfPq", ([
      name = Zdf::FrameString{column.name()}, group = m_groupCount - 1, codec = m_codec, reason
    ](auto &s) {
      s << "row group " << group << " field " << name << " ("
	<< (codec == Codec::Raw ? "Raw" : codec == Codec::Snappy ? "Snappy" : "Zstd")
	<< "): " << reason;
    }));
  }

  Event compress(const ExportColumn &column, uint64_t expanded) {
    ZuCSpan input{column.values};
    if (!column.required) {
      // V1 compresses the definition length, levels and values as one block.
      m_body.clear();
      if (expanded > m_body.size()) m_body.size(expanded);
      octets(m_body, ZuLittleEndian<uint32_t>{uint32_t(column.levels.length())});
      m_body.append(column.levels.data(), column.levels.length());
      m_body.append(column.values.data(), column.values.length());
      input = m_body;
    }
    m_compressed.clear();
    size_t size;
    if (m_codec == Codec::Snappy) {
      // csnappy accepts workspaces up to 2^15 bytes. Reuse one across pages.
      constexpr unsigned workBits = 15;
      if (!m_work.length()) m_work.length(1U<<workBits);
      m_compressed.length(csnappy_max_compressed_length(expanded));
      uint32_t stored;
      csnappy_compress(
	input.data(), expanded, ZuSpan<char>{m_compressed}.data(), &stored,
	m_work.data(), workBits);
      size = stored;
    } else {
      if (!m_zstd) m_zstd = ZSTD_createCCtx();
      if (!m_zstd) return pageError(column, "could not initialize compressor");
      auto bound = ZSTD_compressBound(expanded);
      if (ZSTD_isError(bound)) return pageError(column, ZSTD_getErrorName(bound));
      m_compressed.length(bound);
      size = ZSTD_compressCCtx(
	m_zstd, m_compressed.data(), bound, input.data(), expanded, ZSTD_CLEVEL_DEFAULT);
      if (ZSTD_isError(size)) return pageError(column, ZSTD_getErrorName(size));
    }
    if (!validPageSize(size)) return pageError(column, "stored page body exceeds 64 MiB");
    m_compressed.length(size);
    return {};
  }

  void pageHeader(uint64_t expanded, uint64_t stored) {
    m_pageHeader.clear();
    CompactOut header{m_pageHeader};
    header.i32(1, DataPageV1);
    header.i32(2, expanded);
    header.i32(3, stored);
    header.field(5, Compact::Struct);
    CompactOut info{m_pageHeader};
    info.i32(1, m_rows);
    info.i32(2, PlainEncoding);
    info.i32(3, RLEEncoding);
    info.i32(4, RLEEncoding);
    info.stop();
    header.stop();
  }

  ZuUnion<uint64_t, Event> page(ExportColumn &column) {
    column.flushLevel();
    const auto expanded = column.values.length() + column.levels.length() +
      (column.required ? 0 : sizeof(uint32_t));
    if (!validPageSize(expanded)) return pageError(column, "expanded page body exceeds 64 MiB");
    const bool raw = m_codec == Codec::Raw;
    if (!raw) {
      if (auto event = compress(column, expanded); !!event) return event;
    }
    auto stored = raw ? expanded : m_compressed.length();
    pageHeader(expanded, stored);
    // The compact header's length depends on both body sizes. For Raw,
    // the level length shares its buffer but still counts as body data.
    const auto header = m_pageHeader.length();
    const auto length = header + stored;
    if (uint64_t(INT64_MAX) - m_offset < length)
      return ZeEXCEPT(Error, "ZdfPq", "output exceeds the Parquet file offset range");
    if (raw && !column.required)
      octets(m_pageHeader, ZuLittleEndian<uint32_t>{uint32_t(column.levels.length())});
    ZiVec vec[3];
    ZiVec_init(vec[0], m_pageHeader.data(), m_pageHeader.length());
    unsigned n = 1;
    if (raw && column.levels.length())
      ZiVec_init(vec[n++], column.levels.data(), column.levels.length());
    auto &values = raw ? column.values : m_compressed;
    if (values.length()) ZiVec_init(vec[n++], values.data(), values.length());
    if (m_file.writev(vec, n) != Zi::OK)
      return fileError("writing Parquet page", m_file.error());
    m_offset += length;
    return header + expanded;
  }

  Event footer(Zdf::Offset rows) {
    WriteBytes prefix;
    CompactOut footer{prefix};
    footer.i32(1, 1);
    footer.list(2, Compact::Struct, m_columns.length() + 1);
    CompactOut root{prefix};
    root.binary(4, "zdf");
    root.i32(5, m_columns.length());
    root.stop();
    for (const auto &column : m_columns) schemaLeaf(prefix, column);
    if (rows > uint64_t(INT64_MAX))
      return ZeEXCEPT(Error, "ZdfPq", "row count exceeds the Parquet range");
    footer.i64(3, rows);
    footer.list(4, Compact::Struct, m_groupCount);
    constexpr uint8_t stop = Compact::Stop;
    uint64_t length = prefix.length() + m_groups.length() + 1;
    if (length > UINT32_MAX)
      return ZeEXCEPT(Error, "ZdfPq", "Parquet footer exceeds the file format limit");
    if (auto event = write(prefix); !!event) return event;
    if (auto event = write(m_groups); !!event) return event;
    uint8_t trailer[9] = {stop, 0, 0, 0, 0, 'P', 'A', 'R', '1'};
    ZuLittleEndian<uint32_t> len{uint32_t(length)};
    memcpy(trailer + 1, &len, sizeof(len));
    return write(trailer);
  }

  Event write(ZuBSpan bytes) {
    if (uint64_t(INT64_MAX) - m_offset < bytes.length())
      return ZeEXCEPT(Error, "ZdfPq", "output exceeds the Parquet file offset range");
    // ZiFile::write uses an int-sized syscall result on Linux.
    constexpr unsigned max = INT_MAX;
    for (auto left = bytes.length(); left; ) {
      unsigned n = left < max ? left : max;
      if (m_file.write(bytes.data() + bytes.length() - left, n) != Zi::OK)
	return fileError("writing Parquet output", m_file.error());
      left -= n;
    }
    m_offset += bytes.length();
    return {};
  }

  static Event fileError(const char *op, ZeError error) {
    return ZeEXCEPT(Error, "ZdfPq", ([op, error](auto &s) { s << op << ": " << error; }));
  }

  void complete(Zdf::Offset rows) {
    if (auto event = flushGroup(); !!event) { finish(ZuMv(event)); return; }
    if (auto event = footer(rows); !!event) { finish(ZuMv(event)); return; }
    if (m_file.sync() != Zi::OK) {
      finish(fileError("syncing Parquet output", m_file.error()));
      return;
    }
    if (m_file.close() != Zi::OK) {
      finish(fileError("closing Parquet output", m_file.error()));
      return;
    }
    ZeError error;
    if (ZiFile::rename(m_temp, m_path, &error) != Zi::OK) {
      finish(fileError("publishing Parquet output", error));
      return;
    }
    m_temp = {};
    finish(rows);
  }
  void cleanup() {
    m_file.close();
    if (m_temp) {
      ZiFile::remove(m_temp);
      m_temp = {};
    }
  }
  void finish(SaveResult result) {
    cleanup();
    auto done = ZuMv(m_done);
    done(ZuMv(result));
  }

  Zi::Path		m_path;
  Zi::Path		m_temp;
  ZiFile		m_file;
  SaveFn		m_done;
  ZmRef<Zdf::DataFrame>	m_frame;
  Columns		m_columns;
  WriteBytes		m_pageHeader;
  WriteBytes		m_groups;
  WriteBytes		m_body;
  WriteBytes		m_work;
  WriteBytes		m_compressed;
  ZSTD_CCtx		*m_zstd = nullptr;
  uint64_t		m_offset = 0;
  const int		m_codec;
  unsigned		m_pageRows = PageRows;
  unsigned		m_rows = 0;
  unsigned		m_groupCount = 0;
};

void save(
  Zi::Path path, Zdf::Store &store, Zdf::FrameKey key,
  SaveFn done, Compression::T compression)
{
  int codec;
  switch (compression) {
    case Compression::Raw: codec = Codec::Raw; break;
    case Compression::Zstd: codec = Codec::Zstd; break;
    case Compression::Snappy: codec = Codec::Snappy; break;
    default:
      store.run(store.shard(key), [done = ZuMv(done), compression] {
	done(ZeEXCEPT(Error, "ZdfPq", ([compression](auto &s) {
	  s << "invalid compression selection " << int(compression);
	})));
      });
      return;
  }
  ZmRef<Export> out = new Export{ZuMv(path), ZuMv(done), codec};
  store.openDF(ZuMv(key), [out](ZmRef<Zdf::DataFrame> frame) { out->start(ZuMv(frame)); });
}

} // namespace ZdfPq

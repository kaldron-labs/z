//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Parquet export from native Zdf schemas.

#include <limits.h>
#ifdef Zdf_TEST
#include <stdlib.h>
#endif
#include <string.h>

#include <zof/ZuByteSwap.hh>
#include <zof/ZuCmp.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuSwitch.hh>
#include <zof/ZuUnion.hh>

#ifdef Zdf_TEST
#include <zof/ZmAtomic.hh>
#endif
#include <zof/ZmTime.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtEnum.hh>
#include <zof/ZtScratch.hh>

#include <zof/ZiFile.hh>
#ifdef Zdf_TEST
#include <zof/ZiLog.hh>
#endif

#include <zof/Zcomp.hh>

#include <zof/ZfArray.hh>
#include <zof/ZdfStore.hh>

#include <zof/ZdfPq.hh>

#include "ZdfPqWire.hh"

namespace ZdfPq {

ZtEnumImplNS(Compression);

#ifdef Zdf_TEST
static ZmAtomic<unsigned> bindings, ranges, width8, width9;
Test::WriteCounts Test::exportCounts() { return {bindings, ranges, width8, width9}; }
static ZmAtomic<int> probe{Test::Normal};
void Test::exportProbe(int mode) { probe = mode; }
#endif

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
  DictEncoding = 8,
  DictPage = 2,
  DataPageV1 = 0,
  Required = 0,
  Optional = 1,
  PageRows = 1024,
  PageBytes = 4<<20
};

template <typename T>
struct Output : public ZmHeap<Output<T>>, public ZmPolymorph {
friend inline ZuStringT<"ZdfPq.Output"> ZmHeapID(Output *);

  T	values[Zdf::ReadBatch::Size];
};

struct ExportColumn {
  using Encode = bool (*)(
    ExportColumn &, const void *, unsigned, unsigned, Zdf::SeriesIOContext &);
  using Reset = void (*)(ZfVArray &, unsigned);

  const ZfVField	*field = nullptr;
  ZfVArray		*input = nullptr;
  Reset			reset = nullptr;
  int128_t		minimum = INT64_MIN;
  int128_t		maximum = INT64_MAX;
  int128_t		epoch = 0;
  Zdf::Offset		start = 0;
  Zdf::Offset		inserted = 0;
  bool			clamp = false;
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

static int128_t nanoseconds(ZuDateTime value)
{
  return int128_t(value.as_time_t()) * 1000000000 + value.nsec();
}

template <unsigned Code, bool Series, bool Clamp>
static bool encodeValue(
  ExportColumn &column, const void *constants, unsigned pos, Zdf::SeriesIOContext &counts)
{
  auto get = [&column, constants] { return column.field->get.get<Code>(constants, column.slot); };
  if constexpr (Code == TC::String) {
    auto value = get();
    return stringValue(column, value, value.length());
  } else if constexpr (Code == TC::Decimal || Code == TC::Float) {
    using T = TC::Type<Code>;
    auto value = Series ? column.input->data.p<ZuSpan<T>>()[pos] : get();
    bool present = !ZuNull(value);
    column.level(present);
    if (!present) return !column.required;
    if constexpr (Code == TC::Decimal) {
      if constexpr (!Series) if (!ZuDecimal::valid(value.value)) return false;
      octets(column.values, ZuBigEndian<int128_t>{value.value});
    } else
      octets(column.values, ZuLittleEndian<uint64_t>{ZuPun<double, uint64_t>(value).out});
  } else {
    int128_t value = 0;
    bool present;
    if constexpr (Code == TC::DateTime) {
      if constexpr (Series) {
	auto delta = column.input->data.p<ZuSpan<ZuDecimal>>()[pos];
	present = !ZuNull(delta);
	if (present) value = column.epoch + delta.value/1000000000;
      } else {
	auto instant = get();
	present = *instant;
	if (present) value = nanoseconds(instant);
      }
    } else if constexpr (Series) {
      value = column.input->data.p<ZuSpan<int128_t>>()[pos];
      present = !ZuNull(value);
    } else {
      auto scalar = get();
      present = !ZuNull(scalar);
      if constexpr (Code == TC::UInt128)
	value = scalar > UINT64_MAX ? UINT64_MAX : uint64_t(scalar);
      else
	value = scalar;
    }
    if (present && (value < column.minimum || value > column.maximum)) {
      if constexpr (Clamp) {
	++counts.clamped;
	value = value < column.minimum ? column.minimum : column.maximum;
      } else {
	++counts.nulled;
	present = false;
      }
    }
    column.level(present);
    if (!present) return !column.required;
    if constexpr (Code != TC::DateTime && sizeof(TC::Type<Code>) <= 4)
      octets(column.values, ZuLittleEndian<uint32_t>{uint32_t(value)});
    else
      octets(column.values, ZuLittleEndian<uint64_t>{uint64_t(value)});
  }
  return true;
}

template <unsigned Code, bool Series, bool Clamp>
static bool encode(
  ExportColumn &column, const void *constants,
  unsigned first, unsigned end, Zdf::SeriesIOContext &counts)
{
  for (; first < end; ++first)
    if (!encodeValue<Code, Series, Clamp>(column, constants, first, counts)) return false;
  return true;
}

template <unsigned Code>
static void bind(ExportColumn &column, ZfVBatch &batch)
{
#ifdef Zdf_TEST
  ++bindings;
#endif
  if (!column.series) {
    column.encode = column.clamp ? encode<Code, false, true> : encode<Code, false, false>;
    return;
  }
  if constexpr (Code != TC::String) {
    using T = ZuIf<Code == TC::Float, double,
      ZuIf<Code == TC::Decimal || Code == TC::DateTime, ZuDecimal, int128_t>>;
    ZmRef<Output<T>> owner = new Output<T>;
    column.input = new ZfArray<T>{
      ZuSpan<T>{owner->values, 0}, owner, Zdf::ReadBatch::Size};
    batch.columns.push(column.input);
    column.reset = [](ZfVArray &array, unsigned size) {
      auto &span = array.data.p<ZuSpan<T>>();
      span = ZuSpan<T>{span.data(), 0};
      array.size = size;
    };
    column.encode = column.clamp ? encode<Code, true, true> : encode<Code, true, false>;
  }
}

static bool bindColumn(ExportColumn &column, ZfVBatch &batch)
{
  switch (column.field->type->code) {
    case TC::String:
      bind<TC::String>(column, batch);
      column.physical = Physical::ByteArray;
      column.logical = Logical::String;
      return !column.series;
    case TC::Float:
      bind<TC::Float>(column, batch);
      column.physical = Physical::Double;
      return true;
    case TC::DateTime:
      bind<TC::DateTime>(column, batch);
      column.physical = Physical::Int64;
      column.logical = Logical::Timestamp;
      return true;
    case TC::Decimal:
      bind<TC::Decimal>(column, batch);
      column.physical = Physical::Fixed;
      column.logical = Logical::Decimal;
      return true;
    default:
      if (column.field->type->code > TC::UInt128) return false;
      return ZuSwitch::dispatch<TC::UInt128 + 1>(
	column.field->type->code, [&column, &batch](auto code) {
	  if constexpr (code >= TC::Int8 && code <= TC::UInt128) {
	    using T = TC::Type<code>;
	    bind<code>(column, batch);
	    column.physical = sizeof(T) <= 4 ? Physical::Int32 : Physical::Int64;
	    column.logical = Logical::Integer;
	    column.bits = sizeof(T) <= 8 ? sizeof(T)<<3 : 64;
	    column.sign = ZuTraits<T>::IsSigned;
	    using Output = ZuIf<sizeof(T) <= 8, T,
	      ZuIf<ZuTraits<T>::IsSigned, int64_t, uint64_t>>;
	    column.minimum = ZuCmp<Output>::minimum();
	    column.maximum = ZuCmp<Output>::maximum();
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
  Export(Zi::Path path, SaveFn done, ConvModes modes, int codec, Zi::Path codecDir) :
    m_path{ZuMv(path)}, m_done{ZuMv(done)}, m_codecDir{ZuMv(codecDir)}, m_codec{codec},
    m_modes{ZuMv(modes)} { }

#ifdef Zdf_TEST
  void edit(Test::EditFn fn) { m_edit = ZuMv(fn); }
#endif

  void start(ZmRef<Zdf::DataFrame> frame) {
    if (!frame || !frame->opened()) {
      finish(ZeEXCEPT(Error, "ZdfPq", "could not reopen dataframe for export"));
      return;
    }
    m_frame = ZuMv(frame);
    const auto &list = m_frame->seriesList();
    Zdf::Offset first = 0;
    for (const auto &info : list)
      if (auto head = info.retained(); head > first) first = head;
    m_end = m_frame->count();
    m_io.inRows = first < m_end ? m_end - first : 0;
    if (auto event = schema(first); !!event) { finish(ZuMv(event)); return; }
    if (m_codec != Codec::Raw) {
      auto result = Zcomp::Codec::load(Codec::kind(m_codec), m_codecDir);
      if (result.type()) { finish(ZuMv(result.p<1>())); return; }
      m_encoder = ZuMv(result.p<0>());
    }
    if (auto event = open(); !!event) { finish(ZuMv(event)); return; }
    read(first);
  }

private:
  // Each join validates its own fills. Also check the coordinates of the
  // original range so an insertion cannot move a row across two joins.
  bool shifted() const {
    const auto &list = m_frame->seriesList();
    unsigned i = 0;
    for (const auto &column : m_columns) {
      if (!column.series) continue;
      const auto &info = list[i++];
      if (column.start != info.start || column.inserted != info.inserted()) return true;
    }
    return false;
  }

  void read(Zdf::Offset first) {
    if (first >= m_end) { complete(m_io.outRows); return; }
    auto size = m_end - first < Zdf::ReadBatch::Size ?
      unsigned(m_end - first) : unsigned(Zdf::ReadBatch::Size);
    m_batch->rows = 0;
    for (auto &column : m_columns)
      if (column.series) column.reset(*column.input, size);
    m_frame->read(first, m_batch.ptr(), [self = ZmRef{this}, first](
      const Zdf::DFReaderContext &result)
    {
      if (result.error.type()) { self->finish(result.error.p<1>()); return; }
      if (!result.outRows || result.next != first + result.outRows || self->shifted()) {
	self->finish(ZeEXCEPT(Error, "ZdfPq", "frame range changed during export"));
	return;
      }
      if (auto event = self->append(first, result.outRows); !!event) {
	self->finish(ZuMv(event));
	return;
      }
#ifdef Zdf_TEST
      if (auto edit = ZuMv(self->m_edit)) {
	edit(*self->m_frame, [self, next = result.next] { self->read(next); });
	return;
      }
#endif
      self->m_frame->run([self, next = result.next] { self->read(next); });
    });
  }

  static Event columnError(const ExportColumn &column, Zdf::Offset row, const char *reason) {
    return ZeEXCEPT(Error, "ZdfPq", ([
      name = Zdf::FrameString{column.name()}, row, reason
    ](auto &s) { s << name << " at dataframe offset " << row << ": " << reason; }));
  }

  Event schema(Zdf::Offset first) {
    const auto &fields = m_frame->schema()->fields;
    auto constants = m_frame->constants();
    const auto key = m_frame->idField();
    uint64_t rowBytes = 0;
    const auto &list = m_frame->seriesList();
    m_batch->columns.size(list.length());
    unsigned index = 0;
    m_columns.size(fields.length());
    for (unsigned i = 0; i < fields.length(); ++i) {
      auto field = fields[i];
      bool series = field->props & Prop::Series();
      if (!series && !constants && field != key) continue;
      auto &column = *m_columns.push(ExportColumn{});
      column.field = field;
      column.slot = i;
      column.series = series;
      column.required = field == key || (series && field->type->code == TC::DateTime &&
	  ((field->props | field->type->props) & Prop::Index()));
      if (m_modes.length() && m_columns.length() > m_modes.length())
	return columnError(column, 0, "missing export mode");
      column.clamp = column.required || !m_modes.length() ||
	m_modes[m_columns.length() - 1] == Zdf::ConvMode::Clamp;
      if (field->type->code == TC::DateTime) column.epoch = nanoseconds(m_frame->epoch());
      if ((field == key && field->type->code != TC::String) || !bindColumn(column, *m_batch))
	return columnError(column, 0, "unsupported native field type");
      if (series) {
	column.start = list[index].start;
	column.inserted = list[index].inserted();
	++index;
	if (column.required && first < m_end && first < column.start)
	  return columnError(column, first, "missing required timestamp prefix");
	rowBytes += 18; // At most one 16-byte value and two definition-level bytes.
	continue;
      }
      bool ok;
      if (field == key) {
	auto name = ZuCSpan{m_frame->key().name};
	ok = stringValue(column, name, bool(name));
	column.constantPresent = true;
      } else {
	ok = column.encode(column, constants, 0, 1, m_constantCounts);
	column.constantPresent = column.lastPresent;
      }
      if (!ok) return columnError(column, 0, "constant outside Parquet field range");
      column.constant = ZuMv(column.values);
      column.values.null();
      column.run = 0;
      rowBytes += column.constant.length() + 2;
    }
    if (m_modes.length() && m_modes.length() != m_columns.length())
      return ZeEXCEPT(Error, "ZdfPq", "unexpected export mode count");
    if (rowBytes > PageBytes/PageRows) {
      auto cap = PageBytes/rowBytes;
      m_pageRows = cap ? cap : 1;
    }
    return {};
  }

  Event open() {
    if (m_file.open(m_path, ZiFile::Write | ZiFile::NoFollow | ZiFile::GC, 0600) != Zi::OK)
      return fileError("opening Parquet output", m_file.error());
    static constexpr uint8_t magic[] = {'P', 'A', 'R', '1'};
    return write(magic);
  }

  Event append(Zdf::Offset offset, unsigned length) {
    for (unsigned first = 0; first < length; ) {
      unsigned count = length - first;
      if (count > m_pageRows - m_rows) count = m_pageRows - m_rows;
      Zdf::SeriesIOContext counts;
      for (auto &column : m_columns) {
	if (column.series) {
#ifdef Zdf_TEST
	  ++ranges;
#endif
	  if (!column.encode(column, nullptr, first, first + count, counts))
	    return columnError(column, offset + first, "value outside Parquet field range");
	} else {
	  for (unsigned i = 0; i < count; ++i) {
	    column.level(column.constantPresent);
	    column.values.append(column.constant.data(), column.constant.length());
	  }
	}
      }
      for (unsigned i = 0; i < count; ++i) counts += m_constantCounts;
      m_io += counts;
      m_io.outRows += count;
      first += count;
      m_rows += count;
      if (m_rows == m_pageRows)
	if (auto e = flushGroup(); !!e) return e;
    }
    return {};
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
      uint64_t data = start, expanded;
      if (auto event = page(column, data, expanded); !!event) return event;
      if (expanded > uint64_t(INT64_MAX) - expandedTotal)
	return pageError(column, "row group exceeds the Parquet size range");
      const bool dictionary = data != start;
      expandedTotal += expanded;
      CompactOut chunk{m_groups};
      chunk.i64(2, 0); // Deprecated offset of a separate column metadata record.
      chunk.field(3, Compact::Struct);
      CompactOut meta{m_groups};
      meta.i32(1, column.physical);
      meta.list(2, Compact::I32, (column.required ? 1 : 2) + dictionary);
      meta.integer(PlainEncoding);
      if (dictionary) meta.integer(DictEncoding);
      if (!column.required) meta.integer(RLEEncoding);
      meta.list(3, Compact::Binary, 1);
      meta.binary(column.name());
      meta.i32(4, m_codec);
      meta.i64(5, m_rows);
      meta.i64(6, expanded);
      meta.i64(7, m_offset - start);
      meta.i64(9, data);
      if (dictionary) meta.i64(11, start);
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
	<< Codec::name(codec)
	<< "): " << reason;
    }));
  }

  struct Page {
    WriteBytes		  header;
    WriteBytes		  compressed;
    unsigned		  expanded = 0;
    unsigned		  stored = 0;

    uint64_t length() const { return header.length() + stored; }
    uint64_t size() const { return header.length() + expanded; }
  };

  Event prepare(
    const ExportColumn &column, Page &page, ZuBSpan input,
    unsigned encoding, unsigned entries = 0)
  {
    page.stored = page.expanded = input.length();
    if (m_codec != Codec::Raw) {
      const auto lz4 = m_codec == Codec::Lz4;
      auto bound = lz4 ? m_encoder->compressBlockLen(page.expanded) :
	m_encoder->compressLen(page.expanded);
      if (bound <= 0 || uint64_t(bound) > UINT32_MAX)
	return pageError(column, "invalid compressor capacity");
      page.compressed.length(bound);
      ZuSpan<uint8_t> output{page.compressed};
      auto size = lz4 ? m_encoder->compressBlock(output, input) :
	m_encoder->compress(output, input);
      if (size <= 0 || size > bound) return pageError(column, "compression failed");
      if (!validPageSize(size)) return pageError(column, "stored page exceeds 64 MiB");
      page.compressed.length(size);
      page.stored = size;
    }
    page.header.clear();
    CompactOut header{page.header};
    header.i32(1, entries ? DictPage : DataPageV1);
    header.i32(2, page.expanded);
    header.i32(3, page.stored);
    header.field(entries ? 7 : 5, Compact::Struct);
    CompactOut info{page.header};
    info.i32(1, entries ? entries : m_rows);
    info.i32(2, encoding);
    if (!entries) {
      info.i32(3, RLEEncoding);
      info.i32(4, RLEEncoding);
    }
    info.stop();
    header.stop();
    return {};
  }

#ifdef Zdf_TEST
  void measure(uint64_t scratch) {
    scratch += m_plain.header.size() + m_plain.compressed.size() +
      m_dict.header.size() + m_dict.compressed.size() +
      m_indices.header.size() + m_indices.compressed.size();
    if (scratch > m_peak) m_peak = scratch;
  }
#endif

  Event emit(Page &page, WriteBytes &raw) {
#ifdef Zdf_TEST
    if (m_started) {
      auto elapsed = Zm::monotonicNS() - m_started;
      m_started = 0;
      ZiLOG(Info, "ZdfPq", ([
	codec = m_codec, plain = probe == Test::PlainOnly, slot = m_slot, elapsed,
	peak = m_peak, dictionary = &page == &m_dict
      ](auto &s) {
	s << "chunk " << Codec::name(codec) << " slot " << slot <<
	  (plain ? " plain" : " select") << (dictionary ? " dictionary" : " plain") <<
	  " ns " << elapsed << " scratch " << peak;
      }));
    }
#endif
    if (uint64_t(INT64_MAX) - m_offset < page.length())
      return ZeEXCEPT(Error, "ZdfPq", "output exceeds the Parquet file offset range");
    auto &body = m_codec == Codec::Raw ? raw : page.compressed;
    ZiVec vec[2];
    ZiVec_init(vec[0], page.header.data(), page.header.length());
    ZiVec_init(vec[1], body.data(), body.length());
    if (m_file.writev(vec, 2) != Zi::OK)
      return fileError("writing Parquet page", m_file.error());
    m_offset += page.length();
    return {};
  }

  using Indices = ZtArray<unsigned, ZtArrayHeapID<"ZdfPq.Indices">>;

  // The input consists solely of present, already converted PLAIN values.
  // Hash the exact carrier bytes so signed zeros remain distinct.
  unsigned dictionary(const ExportColumn &column, WriteBytes &entries, Indices &indices) {
    unsigned capacity = 2;
    while (capacity < (m_rows<<1)) capacity <<= 1;
    auto slots = ZtScratch(Indices, capacity, capacity);
    memset(slots.data(), 0, capacity * sizeof(unsigned));
    auto offsets = ZtScratch(Indices, m_rows + 1);
    offsets.push(0);
#ifdef Zdf_TEST
    if (m_started)
      measure(m_base + (slots.size() + offsets.size()) * sizeof(unsigned));
#endif
    const auto &values = column.values;
    unsigned width = column.physical == Physical::Int32 ? 4 :
      column.physical == Physical::Fixed ? 16 : 8;
    for (unsigned i = 0; i < values.length(); i += width) {
      auto data = values.data() + i;
      if (column.physical == Physical::ByteArray) {
	ZuLittleEndian<uint32_t> n;
	memcpy(&n, data, sizeof(n));
	width = sizeof(n) + uint32_t(n);
      }
      auto slot = ZuBSpan{data, width}.hash() & (capacity - 1);
      while (auto id = slots[slot]) {
	auto offset = offsets[id - 1];
	if (offsets[id] - offset == width && !memcmp(entries.data() + offset, data, width))
	  break;
	slot = (slot + 1) & (capacity - 1);
      }
      if (!slots[slot]) {
	slots[slot] = offsets.length();
	entries.append(data, width);
	offsets.push(entries.length());
      }
      indices.push(slots[slot] - 1);
    }
    return offsets.length() - 1;
  }

  static void encodeIndices(WriteBytes &out, unsigned count, const Indices &indices) {
    unsigned width = 1;
    while ((1U<<width) < count) ++width;
    out.push(uint8_t(width));
    if (count == 1) {
      varint(out, indices.length()<<1);
      out.push(uint8_t(0));
      return;
    }
    // One bit-packed run, padded only at the end to groups of eight values.
    unsigned groups = (indices.length() + 7)>>3;
    varint(out, (groups<<1) | 1);
    unsigned bits = 0, value = 0;
    for (unsigned i = 0; i < (groups<<3); ++i) {
      if (i < indices.length()) value |= indices[i]<<bits;
      bits += width;
      while (bits >= 8) {
	out.push(uint8_t(value));
	bits -= 8;
	value >>= 8;
      }
    }
  }

  Event page(ExportColumn &column, uint64_t &data, uint64_t &expanded) {
#ifdef Zdf_TEST
    if (m_measure && m_rows == PageRows) {
      m_slot = column.slot;
      m_peak = 0;
      m_started = Zm::monotonicNS();
    }
#endif
    column.flushLevel();
    auto prefix = column.required ? 0 : sizeof(uint32_t) + column.levels.length();
    auto length = prefix + column.values.length();
    if (!validPageSize(length)) return pageError(column, "expanded page exceeds 64 MiB");
    auto body = ZtScratch(WriteBytes, prefix ? length : 0);
    if (prefix) {
      octets(body, ZuLittleEndian<uint32_t>{uint32_t(column.levels.length())});
      body.append(column.levels.data(), column.levels.length());
    }
    WriteBytes &plain = prefix ? body : column.values;
    if (prefix) plain.append(column.values.data(), column.values.length());
    if (auto event = prepare(column, m_plain, plain, PlainEncoding); !!event) return event;
#ifdef Zdf_TEST
    if (m_started) measure(body.size());
    if (probe == Test::PlainOnly) {
      expanded = m_plain.size();
      return emit(m_plain, plain);
    }
#endif
    if (m_rows > 1 && column.values.length()) {
      auto entries = ZtScratch(WriteBytes, column.values.length());
      auto indices = ZtScratch(Indices, m_rows);
#ifdef Zdf_TEST
      if (m_started) m_base = body.size() + entries.size() + indices.size() * sizeof(unsigned);
#endif
      auto count = dictionary(column, entries, indices);
      if (count < indices.length()) {
	auto codes = ZtScratch(WriteBytes, prefix + 4 + (((indices.length() + 7)>>3) * 10));
	if (prefix) codes.append(plain.data(), prefix);
	encodeIndices(codes, count, indices);
	if (auto event = prepare(column, m_dict, entries, PlainEncoding, count); !!event)
	  return event;
	if (auto event = prepare(column, m_indices, codes, DictEncoding); !!event)
	  return event;
#ifdef Zdf_TEST
	if (m_started) measure(m_base + codes.size());
#endif
	if (m_dict.length() + m_indices.length() < m_plain.length()) {
#ifdef Zdf_TEST
	  if (codes[prefix] == 8) ++width8;
	  if (codes[prefix] == 9) ++width9;
#endif
	  expanded = m_dict.size() + m_indices.size();
	  if (auto event = emit(m_dict, entries); !!event) return event;
#ifdef Zdf_TEST
	  if (probe == Test::FailDataPage)
	    return pageError(column, "injected dictionary data page failure");
#endif
	  data = m_offset;
	  return emit(m_indices, codes);
	}
      }
    }
    expanded = m_plain.size();
    return emit(m_plain, plain);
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
    finish({});
  }
  void finish(Event event) {
    if (event) m_io.error = ZuMv(event);
    m_file.close();
    auto done = ZuMv(m_done);
    done(ZuMv(m_io));
  }

  Zi::Path		m_path;
  ZiFile		m_file;
  SaveFn		m_done;
  ZmRef<Zdf::DataFrame>	m_frame;
  Zdf::DFIOContext	m_io;
  Zdf::SeriesIOContext	m_constantCounts;
  Zdf::Offset		m_end = 0;
  ZmRef<ZfVBatch>	m_batch{new ZfVBatch};
  Columns		m_columns;
  Page			m_plain;
  Page			m_dict;
  Page			m_indices;
  WriteBytes		m_groups;
  Zi::Path		m_codecDir;
  ZmRef<Zcomp::Codec>	m_encoder;
  uint64_t		m_offset = 0;
  const int		m_codec;
  ConvModes		m_modes;
  unsigned		m_pageRows = PageRows;
  unsigned		m_rows = 0;
  unsigned		m_groupCount = 0;
#ifdef Zdf_TEST
  Test::EditFn		m_edit;
  bool			m_measure = getenv("ZDF_PQ_MEASURE");
  unsigned		m_slot = 0;
  uint64_t		m_started = 0;
  uint64_t		m_base = 0;
  uint64_t		m_peak = 0;
#endif
};

void save(
  Zi::Path path, Zdf::Store &store, Zdf::FrameKey key, ConvModes modes,
  SaveFn done, Compression::T compression)
{
  int codec;
  switch (compression) {
    case Compression::Raw: codec = Codec::Raw; break;
    case Compression::Zstd: codec = Codec::Zstd; break;
    case Compression::Snappy: codec = Codec::Snappy; break;
    case Compression::Lz4: codec = Codec::Lz4; break;
    default: codec = -1; break;
  }
  bool valid = codec >= 0;
  for (auto mode : modes)
    if (mode != Zdf::ConvMode::Clamp && mode != Zdf::ConvMode::Null) valid = false;
  if (!valid) {
    store.run(store.shard(key), [done = ZuMv(done)] {
      Zdf::DFIOContext io;
      io.error = ZeEXCEPT(Error, "ZdfPq", "invalid compression or export mode");
      done(ZuMv(io));
    });
    return;
  }
  ZmRef<Export> out = new Export{ZuMv(path), ZuMv(done), ZuMv(modes), codec, store.codecDir()};
  store.openDF(ZuMv(key), [out](ZmRef<Zdf::DataFrame> frame) { out->start(ZuMv(frame)); });
}

#ifdef Zdf_TEST
void Test::saveAcrossEdit(
  Zi::Path path, Zdf::Store &store, Zdf::FrameKey key, EditFn edit, SaveFn done)
{
  ZmRef<Export> out = new Export{
    ZuMv(path), ZuMv(done), {}, Codec::Raw, {}};
  out->edit(ZuMv(edit));
  store.openDF(ZuMv(key), [out](ZmRef<Zdf::DataFrame> frame) { out->start(ZuMv(frame)); });
}
#endif

} // namespace ZdfPq

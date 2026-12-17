//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <limits.h>

#include <zof/ZuSort.hh>
#include <zof/ZuUTF.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtScratch.hh>

#include "Zarrow_.hh"

namespace Zarrow {

static ZmAtomic<uint64_t> balance[Heap::N];

template <unsigned HeapID, ZuString Name>
class Store : public ZmHeap<Store<HeapID, Name>>, public ZmPolymorph {
friend auto ZmHeapID(Store *) { return ZuStringT<Name>{}; }

public:
  explicit Store(uint64_t n) : m_data{static_cast<uint8_t *>(Alloc::alloc(n))}, m_size{n} {
    balance[HeapID] += n;
  }
  ~Store() {
    Alloc::free(m_data, m_size);
    balance[HeapID] -= m_size;
  }
  ZuSpan<uint8_t> bytes() { return {m_data, m_size}; }

private:
  using Alloc = ZmVHeap<Name, ZmVHeap_DefltMin, ZmVHeap_DefltMax, 16>;

  uint8_t	*m_data;
  uint64_t	m_size;
};

uint64_t ownedBytes(unsigned heap)
{
  return heap < Heap::N ? balance[heap].load_() : 0;
}

Allocation allocate(unsigned heap, uint64_t length)
{
  if (!length) return {};
  ZmRef<ZmPolymorph> owner;
  ZuSpan<uint8_t> bytes;
  switch (heap) {
    case Heap::Batch: {
      auto p = new Store<Heap::Batch, "Zarrow.Batch">{length};
      owner = p;
      bytes = p->bytes();
    } break;
    case Heap::Dictionary: {
      auto p = new Store<Heap::Dictionary, "Zarrow.Dictionary">{length};
      owner = p;
      bytes = p->bytes();
    } break;
    default: {
      auto p = new Store<Heap::IPC, "Zarrow.IPC">{length};
      owner = p;
      bytes = p->bytes();
    } break;
  }
  return {ZuMv(owner), bytes};
}

Buffer copy(unsigned heap, ZuBSpan bytes)
{
  auto dst = allocate(heap, bytes.length());
  if (bytes) memcpy(dst.bytes.data(), bytes.data(), bytes.length());
  return dst.view();
}

Buffer Buffer::copy(ZuBSpan bytes)
{
  return Zarrow::copy(Heap::Batch, bytes);
}

Buffer Buffer::slice(uint64_t first, uint64_t count) const
{
  if (!range(m_bytes.length(), first, count)) return {};
  return Buffer{subspan(m_bytes, first, count), m_owner};
}

ZeException error(int kind, const char *op, const char *msg, uint64_t at)
{
  static constexpr const char *names[] = {
    "invalid input", "unsupported layout", "overflow", "codec", "cancelled", "I/O"
  };
  return ZeEXCEPT(Error, "Zarrow", ([kind, op, msg, at](auto &s) {
    s << op << ": " << names[kind] << ": " << msg;
    if (at != uint64_t(-1)) s << " at " << at;
  }));
}

template <typename Fn> static auto fixedType(int type, Fn fn)
{
  using namespace ZfFieldTC;
  switch (type) {
    case Int8: return fn.template operator()<int8_t>();
    case Bool: case UInt8: return fn.template operator()<uint8_t>();
    case Int16: return fn.template operator()<int16_t>();
    case UInt16: return fn.template operator()<uint16_t>();
    case Int32: return fn.template operator()<int32_t>();
    case UInt32: return fn.template operator()<uint32_t>();
    case Int64: return fn.template operator()<int64_t>();
    case UInt64: return fn.template operator()<uint64_t>();
    case Float: return fn.template operator()<double>();
    case Decimal: return fn.template operator()<ZuDecimal>();
    case Time: return fn.template operator()<ZuTime>();
    default: return decltype(fn.template operator()<int8_t>()){};
  }
}

unsigned width(int type)
{
  return fixedType(type, []<typename T>() -> unsigned { return sizeof(T); });
}

unsigned alignment(int type)
{
  return fixedType(type, []<typename T>() -> unsigned { return alignof(T); });
}

bool utf8(ZuBSpan bytes)
{
  static constexpr unsigned minimum[] = {0, 0, 0x80, 0x800, 0x10000};
  const auto end = bytes.length();
  for (uint64_t i = 0; i < end;) {
    auto data = bytes.data() + i;
    uint32_t point;
    unsigned n = ZuUTF8::in(data, end - i, point);
    if (!n || point < minimum[n] || point > 0x10ffff ||
	(point >= 0xd800 && point <= 0xdfff)) return false;
    for (unsigned j = 1; j < n; ++j)
      if ((data[j] & 0xc0) != 0x80) return false;
    i += n;
  }
  return true;
}

static bool variable(int type)
{
  return type == ZfFieldTC::String || type == ZfFieldTC::Bytes;
}

Result<SchemaRef> Schema::make(
  ZuSpan<const Field> fields, ZuSpan<const KeyValue> metadata)
{
  uint64_t bytes = 0, keys = 0;
  auto count = [&bytes](ZuCSpan str) {
    if (str.length() > SIZE_MAX - bytes) return false;
    bytes += str.length();
    return true;
  };
  auto countKeys = [&count, &keys](ZuSpan<const KeyValue> pairs) {
    if (pairs.length() > SIZE_MAX/sizeof(KeyValue) - keys) return false;
    keys += pairs.length();
    for (const auto &pair : pairs) if (!count(pair.key) || !count(pair.value)) return false;
    return true;
  };
  if (!countKeys(metadata) || fields.length() > SIZE_MAX/sizeof(Field))
    return error(Error::Overflow, "schema", "metadata size");
  for (const auto &field : fields) {
    if ((!width(field.type) && !variable(field.type)) ||
	(field.dictionary && field.type != ZfFieldTC::String) ||
	(field.ordered && !field.dictionary))
      return error(Error::Unsupported, "schema", "field type", &field - fields.data());
    for (const auto &pair : field.metadata)
      if (pair.key == "ARROW:extension:name")
	return error(Error::Unsupported, "schema", "extension field", &field - fields.data());
    if (!count(field.name) || !countKeys(field.metadata))
      return error(Error::Overflow, "schema", "field metadata", &field - fields.data());
  }

  ZmRef<Schema> schema = new Schema;
  schema->m_fields.length(fields.length());
  schema->m_metadata.length(keys);
  auto backing = allocate(Heap::Batch, bytes);
  auto out = backing.bytes.data();
  auto copyString = [&out](ZuCSpan str) -> ZuCSpan {
    if (!str) return {};
    auto start = out;
    memcpy(start, str.data(), str.length());
    out += str.length();
    return {reinterpret_cast<const char *>(start), str.length()};
  };
  auto key = schema->m_metadata.data();
  auto copyKeys = [&key, &copyString](ZuSpan<const KeyValue> pairs) -> ZuSpan<const KeyValue> {
    auto start = key;
    for (const auto &pair : pairs) *key++ = {copyString(pair.key), copyString(pair.value)};
    return {start, pairs.length()};
  };
  for (uint64_t i = 0; i < fields.length(); ++i) {
    const auto &field = fields[i];
    schema->m_fields[i] = {copyString(field.name), field.type,
      field.dictionary, field.ordered, copyKeys(field.metadata)};
  }
  // Store the schema metadata view after copying the field-level pairs.
  schema->m_meta = copyKeys(metadata);
  schema->m_owner = ZuMv(backing.owner);
  return SchemaRef{schema};
}

Result<Array> Array::fixed(int type, uint64_t rows, Buffer values)
{
  unsigned size = width(type);
  auto data = values.bytes();
  if (!size) return error(Error::Unsupported, "array", "fixed type");
  if (rows > SIZE_MAX/size || data.length() != rows*size ||
      (rows && uintptr_t(data.data())%alignment(type)))
    return error(Error::Invalid, "array", "fixed buffer extent or alignment");
  if (type == ZfFieldTC::Bool)
    for (uint64_t i = 0; i < rows; ++i)
      if (data[i] > 1 && data[i] != ZuCmp<uint8_t>::null())
	return error(Error::Invalid, "array", "boolean value", i);
  if (type == ZfFieldTC::Decimal) {
    auto decimal = reinterpret_cast<const ZuDecimal *>(data.data());
    for (uint64_t i = 0; i < rows; ++i)
      if (*decimal[i] && !ZuDecimal::valid(decimal[i].value))
	return error(Error::Overflow, "array", "decimal coefficient", i);
  } else if (type == ZfFieldTC::Time) {
    auto times = reinterpret_cast<const ZuTime *>(data.data());
    for (uint64_t i = 0; i < rows; ++i)
      if (*times[i] && (times[i].nsec() < 0 || times[i].nsec() >= 1000000000))
	return error(Error::Invalid, "array", "time fraction", i);
  }
  return Array{type, rows, ZuMv(values)};
}

Result<Array> Array::variable(int type, uint64_t rows, Buffer offsets, Buffer payload)
{
  if (!Zarrow::variable(type)) return error(Error::Unsupported, "array", "variable type");
  auto off = offsets.bytes();
  auto data = payload.bytes();
  if (rows >= SIZE_MAX/sizeof(int32_t) || off.length() != ((rows + 1)<<2) ||
      uintptr_t(off.data())%alignof(int32_t) || data.length() > INT32_MAX)
    return error(Error::Invalid, "array", "offset or payload extent");
  auto ptr = reinterpret_cast<const int32_t *>(off.data());
  int32_t prev = ptr[0];
  if (prev < 0 || uint64_t(prev) > data.length())
    return error(Error::Invalid, "array", "initial offset");
  for (uint64_t i = 0; i < rows; ++i) {
    int32_t next = ptr[i + 1];
    if (next < prev || uint64_t(next) > data.length())
      return error(Error::Invalid, "array", "offset", i);
    if (type == ZfFieldTC::String && !utf8(subspan(data, prev, next - prev)))
      return error(Error::Invalid, "array", "UTF-8", i);
    prev = next;
  }
  Array result{type, rows, ZuMv(offsets), payload.slice(ptr[0], prev - ptr[0])};
  result.m_offsetBase = ptr[0];
  return result;
}

template <typename T> static Result<Array> copyVariable(int type, ZuSpan<const T> values)
{
  if (!variable(type)) return error(Error::Unsupported, "array", "variable type");
  if (values.length() >= SIZE_MAX/sizeof(int32_t))
    return error(Error::Overflow, "array", "offset count");
  uint64_t length = 0;
  for (const auto &value : values) {
    if (value.length() > INT32_MAX - length)
      return error(Error::Overflow, "array", "payload size", &value - values.data());
    length += value.length();
  }
  auto offsets = allocate(Heap::Batch, (values.length() + 1)<<2);
  auto payload = allocate(Heap::Batch, length);
  auto off = reinterpret_cast<int32_t *>(offsets.bytes.data());
  off[0] = 0;
  uint64_t i = 0;
  for (const auto &value : values) {
    if (value) memcpy(payload.bytes.data() + off[i], value.data(), value.length());
    off[i + 1] = off[i] + value.length();
    ++i;
  }
  return Array::variable(type, values.length(), offsets.view(), payload.view());
}

Result<Array> Array::copy(int type, ZuSpan<const ZuBSpan> values)
{
  return copyVariable(type, values);
}

Result<Array> Array::copy(ZuSpan<const ZuCSpan> values)
{
  return copyVariable(ZfFieldTC::String, values);
}

Result<Array> Array::indices(uint64_t rows, Buffer codes, DictionaryRef labels)
{
  auto result = fixed(ZfFieldTC::Int32, rows, ZuMv(codes));
  if (result.is<ZeException>()) return result.p<ZeException>();
  auto array = ZuMv(result.p<Array>());
  auto values = array.values<int32_t>();
  for (uint64_t i = 0; i < rows; ++i) {
    int32_t code = values[i];
    if (ZuCmp<int32_t>::null(code)) continue;
    if (!labels || code < 0 || uint64_t(code) >= labels->labels().rows() ||
	labels->labels().null(code))
      return error(Error::Invalid, "dictionary array", "code or label", i);
  }
  array.m_type = ZfFieldTC::String;
  array.m_labels = ZuMv(labels);
  array.m_dict = true;
  return array;
}

DictionaryRef Array::labels() const
{
  return DictionaryRef{static_cast<const Dictionary *>(m_labels.ptr())};
}

bool Array::borrowed() const
{
  return m_values.borrowed() || m_payload.borrowed();
}

bool Array::null(uint64_t row) const
{
  if (row >= m_rows) return true;
  if (m_dict) return ZuCmp<int32_t>::null(values<int32_t>()[row]);
  if (Zarrow::variable(m_type)) {
    auto off = values<int32_t>();
    return off[row] == off[row + 1];
  }
  return fixedType(m_type, [data = values(), row]<typename T>() {
    const auto &v = reinterpret_cast<const T *>(data.data())[row];
    if constexpr (ZuIsSame<T, ZuTime>{} || ZuIsSame<T, ZuDecimal>{}) return !*v;
    else return ZuCmp<T>::null(v);
  });
}

ZuBSpan Array::bytes(uint64_t row) const
{
  if (row >= m_rows) return {};
  if (m_dict) {
    int32_t code = values<int32_t>()[row];
    if (ZuCmp<int32_t>::null(code)) return {};
    return static_cast<const Dictionary *>(m_labels.ptr())->labels().bytes(code);
  }
  if (!Zarrow::variable(m_type)) return {};
  auto off = values<int32_t>();
  auto start = off[row];
  return subspan(payload(), start - m_offsetBase, off[row + 1] - start);
}

ZuCSpan Array::text(uint64_t row) const
{
  if (m_type != ZfFieldTC::String) return {};
  auto data = bytes(row);
  return {reinterpret_cast<const char *>(data.data()), data.length()};
}

Result<Array> Array::slice(uint64_t first, uint64_t count) const
{
  if (!range(m_rows, first, count)) return error(Error::Invalid, "slice", "row range", first);
  if (m_dict || !Zarrow::variable(m_type)) {
    unsigned size = m_dict ? sizeof(int32_t) : width(m_type);
    Array result{m_type, count, m_values.slice(first*size, count*size)};
    result.m_labels = m_labels;
    result.m_dict = m_dict;
    return result;
  }
  auto off = values<int32_t>();
  int32_t start = off[first], end = off[first + count];
  Array result{m_type, count, m_values.slice(first<<2, (count + 1)<<2),
    m_payload.slice(start - m_offsetBase, end - start)};
  result.m_offsetBase = start;
  return result;
}

void Array::own()
{
  own(Heap::Batch);
}

void Array::own(unsigned heap)
{
  if (m_values.borrowed()) m_values = Zarrow::copy(heap, values());
  if (m_payload.borrowed()) m_payload = Zarrow::copy(heap, payload());
}

Result<DictionaryRef> Dictionary::make(Array labels, bool ordered)
{
  if (labels.type() != ZfFieldTC::String || labels.dictionary() ||
      labels.rows() > INT32_MAX)
    return error(Error::Invalid, "dictionary", "label layout");
  labels.own(Heap::Dictionary);
  return DictionaryRef{new Dictionary{ZuMv(labels), ordered}};
}

Result<RecordBatch> RecordBatch::make(SchemaRef schema, uint64_t rows, Columns columns)
{
  if (!schema || schema->fields().length() != columns.length())
    return error(Error::Invalid, "record batch", "schema or column count");
  auto fields = schema->fields();
  for (uint64_t i = 0; i < fields.length(); ++i) {
    const auto &col = columns[i];
    const auto &field = fields[i];
    if (field.type != col.type() || col.rows() != rows ||
	field.dictionary != col.dictionary())
      return error(Error::Invalid, "record batch", "column layout", i);
    if (col.dictionary()) {
      auto labels = col.labels();
      if (labels && labels->ordered() != field.ordered)
	return error(Error::Invalid, "record batch", "dictionary ordering", i);
    }
  }
  return RecordBatch{ZuMv(schema), rows, ZuMv(columns)};
}

Result<RecordBatch> RecordBatch::slice(uint64_t first, uint64_t count) const
{
  if (!m_schema || !range(m_rows, first, count))
    return error(Error::Invalid, "record batch slice", "row range", first);
  Columns columns;
  columns.size(m_columns.length());
  for (const auto &col : m_columns) {
    auto slice = col.slice(first, count);
    if (slice.is<ZeException>()) return slice.p<ZeException>();
    columns.push(ZuMv(slice.p<Array>()));
  }
  return RecordBatch{m_schema, count, ZuMv(columns)};
}

bool RecordBatch::borrowed() const
{
  for (const auto &col : m_columns) if (col.borrowed()) return true;
  return false;
}

void RecordBatch::own()
{
  if (!borrowed()) return;
  using Ranges = ZtArray<Buffer *, BatchHeap>;
  auto ranges = ZtScratch(Ranges, m_columns.length()<<1);
  for (auto &col : m_columns) col.borrowedRanges([&ranges](Buffer &buffer) {
    ranges.push(&buffer);
  });
  auto start = [](const Buffer *buffer) { return uintptr_t(buffer->bytes().data()); };
  ZuSort(ranges.data(), ranges.length(), [start](const Buffer *a, const Buffer *b) {
    return ZuCmp<uintptr_t>::cmp(start(a), start(b));
  });
  uint64_t first = 0;
  while (first < ranges.length()) {
    auto address = start(ranges[first]);
    auto end = address + ranges[first]->bytes().length();
    uint64_t next = first + 1;
    while (next < ranges.length() && start(ranges[next]) < end) {
      auto upper = start(ranges[next]) + ranges[next]->bytes().length();
      if (upper > end) end = upper;
      ++next;
    }
    auto lead = start(ranges[next - 1]) != address ? (address & 15U) : 0;
    auto backing = allocate(Heap::Batch, end - address + lead);
    memcpy(backing.bytes.data() + lead,
      reinterpret_cast<const uint8_t *>(address), end - address);
    auto owner = backing.view().slice(lead, end - address);
    for (; first < next; ++first) {
      auto buffer = ranges[first];
      *buffer = owner.slice(start(buffer) - address, buffer->bytes().length());
    }
  }
}

} // Zarrow

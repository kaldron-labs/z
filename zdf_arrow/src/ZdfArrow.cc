//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <limits.h>

#include <zof/ZuSort.hh>
#include <zof/ZuUTF.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmSpecific.hh>
#include <zof/ZmVHeap.hh>

#include <zof/ZtScratch.hh>

#include "ZdfArrow_.hh"

namespace ZdfArrow {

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
      auto p = new Store<Heap::Batch, "ZdfArrow.Batch">{length};
      owner = p;
      bytes = p->bytes();
    } break;
    case Heap::Dictionary: {
      auto p = new Store<Heap::Dictionary, "ZdfArrow.Dictionary">{length};
      owner = p;
      bytes = p->bytes();
    } break;
    default: {
      auto p = new Store<Heap::IPC, "ZdfArrow.IPC">{length};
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
  return ZdfArrow::copy(Heap::Batch, bytes);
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
  return ZeEXCEPT(Error, "ZdfArrow", ([kind, op, msg, at](auto &s) {
    s << op << ": " << names[kind] << ": " << msg;
    if (at != uint64_t(-1)) s << " at " << at;
  }));
}

Probe &probe()
{
  return ZmTLS<Probe>();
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
  return type == ZfFieldTC::StringVec || type == ZfFieldTC::BytesVec;
}

Result<MetaRef> MetaOwner::make(
  ZuSpan<const FieldMeta> fields, ZuSpan<const KeyValue> metadata)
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
  if (!countKeys(metadata) || fields.length() > SIZE_MAX/sizeof(FieldMeta))
    return error(Error::Overflow, "schema", "metadata size");
  for (const auto &field : fields) {
    if ((!width(field.type) && !variable(field.type)) ||
	(field.indexType >= 0 && field.type != ZfFieldTC::StringVec) ||
	(field.ordered && field.indexType < 0))
      return error(Error::Unsupported, "schema", "field type", &field - fields.data());
    for (const auto &pair : field.keys)
      if (pair.key == "ARROW:extension:name")
	return error(Error::Unsupported, "schema", "extension field", &field - fields.data());
    if (!count(field.name) || !countKeys(field.keys))
      return error(Error::Overflow, "schema", "field metadata", &field - fields.data());
  }

  ZmRef<MetaOwner> schema = new MetaOwner;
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
      copyKeys(field.keys), field.ordered, field.indexType};
  }
  // Store the schema metadata view after copying the field-level pairs.
  schema->m_meta = copyKeys(metadata);
  schema->m_owner = ZuMv(backing.owner);
  return MetaRef{schema};
}

bool ArrayView::borrowed() const
{
  return m_values.borrowed() || m_payload.borrowed();
}

bool ArrayView::null(uint64_t row) const
{
  if (row >= m_rows) return true;

  if (!dictionary() && ZdfArrow::variable(m_type)) {
    auto off = values<int32_t>();
    return off[row] == off[row + 1];
  }
  return fixedType(dictionary() ? m_indexType : m_type, [data = values(), row]<typename T>() {
    const auto &v = reinterpret_cast<const T *>(data.data())[row];
    if constexpr (ZuIsSame<T, ZuTime>{} || ZuIsSame<T, ZuDateTime>{} ||
	ZuIsSame<T, ZuDecimal>{}) return !*v;
    else return ZuCmp<T>::null(v);
  });
}

ZuBSpan ArrayView::bytes(uint64_t row) const
{
  if (row >= m_rows) return {};
  if (dictionary()) {
    if (null(row)) return {};
    auto code = fixedType(m_indexType, [this, row]<typename T>() -> uint64_t {
      if constexpr (ZuTraits<T>::IsIntegral) return values<T>()[row];
      return 0;
    });
    auto text = m_labels->data.p<ZuSpan<ZuCSpan>>()[code];
    return {reinterpret_cast<const uint8_t *>(text.data()), text.length()};
  }
  if (!ZdfArrow::variable(m_type)) return {};
  auto off = values<int32_t>();
  auto start = off[row];
  return subspan(payload(), start - m_offsetBase, off[row + 1] - start);
}

ZuCSpan ArrayView::text(uint64_t row) const
{
  if (m_type != ZfFieldTC::StringVec) return {};
  auto data = bytes(row);
  return {reinterpret_cast<const char *>(data.data()), data.length()};
}

Result<ArrayView> ArrayView::slice(uint64_t first, uint64_t count) const
{
  if (!range(m_rows, first, count)) return error(Error::Invalid, "slice", "row range", first);
  if (dictionary() || !ZdfArrow::variable(m_type)) {
    unsigned size = width(dictionary() ? m_indexType : m_type);
    ArrayView result{m_type, count, m_values.slice(first*size, count*size)};
    result.m_labels = m_labels;
    result.m_indexType = m_indexType;
    return result;
  }
  auto off = values<int32_t>();
  int32_t start = off[first], end = off[first + count];
  ArrayView result{m_type, count, m_values.slice(first<<2, (count + 1)<<2),
    m_payload.slice(start - m_offsetBase, end - start)};
  result.m_offsetBase = start;
  return result;
}

Result<BatchView> BatchView::slice(uint64_t first, uint64_t count) const
{
  if (!range(m_rows, first, count))
    return error(Error::Invalid, "record batch slice", "row range", first);
  Views columns;
  columns.size(m_columns.length());
  for (const auto &col : m_columns) {
    auto slice = col.slice(first, count);
    if (slice.is<ZeException>()) return slice.p<ZeException>();
    columns.push(ZuMv(slice.p<ArrayView>()));
  }
  return BatchView{m_meta, m_owner, count, ZuMv(columns)};
}

bool BatchView::borrowed() const
{
  for (const auto &col : m_columns) if (col.borrowed()) return true;
  return false;
}

Result<BatchView> BatchView::own() const
{
  BatchView result{*this};
  if (!m_owner && (m_meta.fields || m_meta.keys)) {
    auto meta = MetaOwner::make(m_meta.fields, m_meta.keys);
    if (meta.is<ZeException>()) return meta.p<ZeException>();
    result.m_meta = meta.p<MetaRef>()->view();
    result.m_owner = ZuMv(meta.p<MetaRef>());
  }
  if (!borrowed()) return ZuMv(result);
  using Ranges = ZtArray<Buffer *, BatchHeap>;
  auto ranges = ZtScratch(Ranges, m_columns.length()<<1);
  for (auto &col : result.m_columns) col.borrowedRanges([&ranges](Buffer &buffer) {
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
  return ZuMv(result);
}

} // ZdfArrow

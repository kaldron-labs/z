//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

// Private batch storage and layout operations.

#ifndef ZdfArrow__HH
#define ZdfArrow__HH

#include <string.h>

#include "ZdfArrow.hh"

namespace ZdfArrow {

class MetaOwner : public ZmHeap<MetaOwner>, public ZmPolymorph {
friend inline ZuStringT<"ZdfArrow.Batch"> ZmHeapID(MetaOwner *);
friend ZmHeap<MetaOwner>;

public:
  static Result<ZmRef<MetaOwner>> make(
    ZuSpan<const FieldMeta> fields, ZuSpan<const KeyValue> metadata = {});

  Metadata view() const { return {m_fields, m_meta}; }
  ZuSpan<const FieldMeta> fields() const { return m_fields; }
  ZuSpan<const KeyValue> metadata() const { return m_meta; }

private:
  MetaOwner() = default;

  ZtArray<FieldMeta, BatchHeap>	m_fields;
  ZtArray<KeyValue, BatchHeap>	m_metadata;
  ZmRef<ZmPolymorph>		m_owner;
  ZuSpan<const KeyValue>	m_meta;
};

using MetaRef = ZmRef<MetaOwner>;

template <typename Fn> static auto fixedType(int type, Fn fn)
{
  using namespace ZfFieldTC;
  switch (type) {
    case Int8Vec: return fn.template operator()<int8_t>();
    case BoolVec: case UInt8Vec: return fn.template operator()<uint8_t>();
    case Int16Vec: return fn.template operator()<int16_t>();
    case UInt16Vec: return fn.template operator()<uint16_t>();
    case Int32Vec: return fn.template operator()<int32_t>();
    case UInt32Vec: return fn.template operator()<uint32_t>();
    case Int64Vec: return fn.template operator()<int64_t>();
    case UInt64Vec: return fn.template operator()<uint64_t>();
    case FloatVec: return fn.template operator()<double>();
    case DecimalVec: return fn.template operator()<ZuDecimal>();
    case TimeVec: return fn.template operator()<ZuTime>();
    case DateTimeVec: return fn.template operator()<ZuDateTime>();
    default: return decltype(fn.template operator()<int8_t>()){};
  }
}

template <typename T>
inline bool valid(const Zdf::VColumn &col, uint64_t rows)
{
  if (!col.data.is<ZuSpan<T>>()) return false;
  auto span = col.data.p<ZuSpan<T>>();
  return rows <= span.length() && span.length() <= col.size &&
    col.size <= INT64_MAX/sizeof(T) &&
    (!col.size || (col.owner && span.data() && !(uintptr_t(span.data())%alignof(T))));
}

namespace Error {
  enum { Invalid, Unsupported, Overflow, Codec, Cancelled, IO };
}

ZeException error(int kind, const char *op, const char *msg, uint64_t at = uint64_t(-1));

struct Allocation {
  ZmRef<ZmPolymorph>	owner;
  ZuSpan<uint8_t>	bytes;

  Buffer view() const { return Buffer{bytes, owner}; }
};

Allocation allocate(unsigned heap, uint64_t length);
Buffer copy(unsigned heap, ZuBSpan bytes);
bool utf8(ZuBSpan bytes);
unsigned width(int type);
unsigned alignment(int type);

inline bool range(uint64_t size, uint64_t start, uint64_t length) {
  return start <= size && length <= size - start;
}

inline ZuBSpan subspan(ZuBSpan bytes, uint64_t start, uint64_t length) {
  return {start ? bytes.data() + start : bytes.data(), length};
}

template <typename T> T load(const uint8_t *data) {
  T value;
  memcpy(&value, data, sizeof(T));
  return value;
}

} // ZdfArrow

#endif /* ZdfArrow__HH */

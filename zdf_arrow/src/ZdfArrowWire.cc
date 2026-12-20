//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdfArrowWire.hh"

namespace ZdfArrow::Wire {

class MetaStorage {
public:
  uint8_t *data() const { return const_cast<uint8_t *>(m_storage.bytes.data()); }
  uint64_t size() const { return m_storage.bytes.length(); }
  static bool canGrow(unsigned) { return true; }

  uint8_t *grow(unsigned oldSize, unsigned newSize, unsigned head, unsigned tail) {
    auto next = allocate(Heap::IPC, newSize);
    auto dst = next.bytes.data();
    auto src = data();
    if (head) memcpy(dst, src, head);
    if (tail) memcpy(dst + newSize - tail, src + oldSize - tail, tail);
    m_storage = ZuMv(next);
    return dst;
  }

private:
  Allocation m_storage;
};

using Maker = Zfb::Builder<MetaStorage>;

Result<uint64_t> prefix(ZuBSpan bytes)
{
  if (bytes.length() < 8 || Zfb::read<uint32_t>(bytes.data()) != UINT32_MAX)
    return error(Error::Invalid, "IPC prefix", "continuation marker");
  unsigned n = Zfb::read<uint32_t>(bytes.data() + 4);
  if ((n & 7) || n >= Zfb::Wire::MaxSize - 8)
    return error(Error::Invalid, "IPC prefix", "metadata length");
  return uint64_t(n);
}

Result<Frame> frame(ZuBSpan metadata)
{
  if (!Zfb::verify<Message>(metadata))
    return error(Error::Invalid, "IPC message", "FlatBuffer metadata");
  auto root = Zfb::root(metadata);
  if (root.scalar<int16_t>(0, 0) != 4)
    return error(Error::Unsupported, "IPC message", "metadata version");
  int kind = root.scalar<uint8_t>(1, 0);
  auto header = root.table(2);
  auto body = root.scalar<int64_t>(3, 0);
  if (!header || body < 0 || (body & 7) || (kind == Kind::Schema && body))
    return error(Error::Invalid, "IPC message", "header or body length");
  if (kind < Kind::Schema || kind > Kind::Record)
    return error(Error::Unsupported, "IPC message", "message kind");
  return Frame{header, metadata.length(), uint64_t(body), kind};
}

static int intWidth(Table table, bool &sign)
{
  if (!table) { sign = true; return 4; }
  int bits = table.scalar<int32_t>(0, 0);
  sign = table.scalar<uint8_t>(1, 0);
  switch (bits) {
    case 8: case 16: case 32: case 64: return bits>>3;
    default: return 0;
  }
}

static bool layout(Layout &out, Table type)
{
  using namespace ZfFieldTC;
  switch (out.tag) {
    case Type::Int: {
      bool sign;
      out.width = intWidth(type, sign);
      switch (out.width) {
	case 1: out.type = sign ? Int8Vec : UInt8Vec; return true;
	case 2: out.type = sign ? Int16Vec : UInt16Vec; return true;
	case 4: out.type = sign ? Int32Vec : UInt32Vec; return true;
	case 8: out.type = sign ? Int64Vec : UInt64Vec; return true;
	default: return false;
      }
    }
    case Type::Bool: out.type = BoolVec; return true;
    case Type::Float: {
      auto p = type.scalar<int16_t>(0, 0);
      if (p < 0 || p > 2) return false;
      out.type = FloatVec;
      out.width = 2<<p;
      return true;
    }
    case Type::Decimal: {
      auto bits = type.scalar<int32_t>(2, 128);
      if (bits != 32 && bits != 64 && bits != 128 && bits != 256) return false;
      out.type = ZfFieldTC::DecimalVec;
      out.width = bits>>3;
      out.param = type.scalar<int32_t>(1, 0);
      return type.scalar<int32_t>(0, 0) > 0;
    }
    case Type::Date:
      out.type = ZfFieldTC::DateTimeVec;
      out.param = type.scalar<int16_t>(0, 1);
      out.width = out.param ? 8 : 4;
      return out.param == 0 || out.param == 1;
    case Type::Time:
      out.type = ZfFieldTC::DateTimeVec;
      out.param = type.scalar<int16_t>(0, 1);
      out.width = out.param < 2 ? 4 : 8;
      return out.param >= 0 && out.param <= 3 &&
	type.scalar<int32_t>(1, 32) == (out.width<<3);
    case Type::Timestamp: case Type::Duration:
      out.type = out.tag == Type::Timestamp ? ZfFieldTC::DateTimeVec : TimeVec;
      out.param = type.scalar<int16_t>(0, out.tag == Type::Duration ? 1 : 0);
      out.width = 8;
      return out.param >= 0 && out.param <= 3;
    case Type::Utf8: case Type::LargeUtf8: case Type::Binary: case Type::LargeBinary:
      out.type = out.tag == Type::Utf8 || out.tag == Type::LargeUtf8 ?
	StringVec : ZfFieldTC::BytesVec;
      out.width = out.tag == Type::LargeUtf8 || out.tag == Type::LargeBinary ? 8 : 4;
      return true;
    default: return false;
  }
}

static void metadata(List<KeyValue> &out, Zfb::VectorView v)
{
  for (unsigned i = 0; i < v.length(); ++i) {
    Table item{v.object(i)};
    out.push(KeyValue{item.vector(0).string(), item.vector(1).string()});
  }
}

static int indexCode(int bytes, bool sign)
{
  using namespace ZfFieldTC;
  switch (bytes) {
    case 1: return sign ? Int8Vec : UInt8Vec;
    case 2: return sign ? Int16Vec : UInt16Vec;
    case 4: return sign ? Int32Vec : UInt32Vec;
    case 8: return sign ? Int64Vec : UInt64Vec;
    default: return -1;
  }
}

static bool matches(const Layout &spec, const Zdf::VColumn &col, uint64_t rows)
{
  if (bool(spec.index) != !!col.dictionary) return false;
  if (spec.index && (col.dictionary->dictionary || !valid<ZuCSpan>(*col.dictionary, 0)))
    return false;
  return spec.valid && spec.valid(col, rows);
}

bool matches(const Binding &binding, const Zdf::Table &batch)
{
  if (batch.rows > INT64_MAX || batch.columns.length() != binding.fields.length())
    return false;
  for (uint64_t i = 0; i < batch.columns.length(); ++i)
    if (!batch.columns[i] || !matches(binding.fields[i], *batch.columns[i], batch.rows))
      return false;
  return true;
}

Result<Binding> bind(const Zdf::Table &layout, Metadata meta)
{
  if (layout.columns.length() != meta.fields.length() || meta.fields.length() > UINT_MAX)
    return error(Error::Invalid, "IPC writer", "field count");
  Binding out;
  List<FieldMeta> fields;
  fields.size(meta.fields.length());
  out.fields.size(meta.fields.length());
  for (unsigned i = 0; i < meta.fields.length(); ++i) {
    auto field = meta.fields[i];
    const auto &col = layout.columns[i];
    Layout spec;
    spec.type = field.type;
    spec.ordered = field.ordered;
    if (col && col->dictionary) {
      spec.id = i;
      if (col->data.type() >= Zdf::VColumnData::N)
	return error(Error::Invalid, "IPC writer", "dictionary index", i);
      col->data.cdispatch([&spec]<typename T>(auto, ZuSpan<T>) {
	if constexpr (ZuTraits<T>::IsIntegral && sizeof(T) <= 8) {
	  spec.index = sizeof(T);
	  spec.indexSigned = ZuTraits<T>::IsSigned;
	  spec.indexType = indexCode(spec.index, spec.indexSigned);
	}
      });
    }
    field.indexType = spec.indexType;
    fields.push(field);
    if (spec.index) {
      spec.slot = out.labels.length();
      Layout label;
      label.type = ZfFieldTC::StringVec;
      label.width = 4;
      bindConversion(label);
      out.labels.push(label);
    }
    bindConversion(spec);
    out.fields.push(spec);
  }
  if (!matches(out, layout)) return error(Error::Invalid, "IPC writer", "layout");
  auto result = MetaOwner::make(fields, meta.keys);
  if (result.is<ZeException>()) return result.p<ZeException>();
  out.schema = ZuMv(result.p<MetaRef>());
  return ZuMv(out);
}

Result<Binding> bind(Table schema)
{
  if (!schema || schema.scalar<int16_t>(0, 0))
    return error(Error::Unsupported, "IPC schema", "endianness");
  auto features = schema.vector(3);
  for (unsigned i = 0; i < features.length(); ++i) {
    auto feature = features.scalar<int64_t>(i);
    if (feature != Feature::DictionaryReplacement && feature != Feature::CompressedBody)
      return error(Error::Unsupported, "IPC schema", "feature", i);
  }
  auto v = schema.vector(1);
  List<FieldMeta> fields;
  List<KeyValue> keys;
  List<unsigned> starts;
  Binding out;
  fields.size(v.length());
  starts.size(v.length());
  out.fields.size(v.length());
  for (unsigned i = 0; i < v.length(); ++i) {
    Table field{v.object(i)};
    Layout spec;
    spec.tag = field.scalar<uint8_t>(2, 0);
    auto type = field.table(3);
    if (!type || field.vector(5).length() || !layout(spec, type))
      return error(Error::Unsupported, "IPC schema", "field type", i);
    auto dict = field.table(4);
    if (dict) {
      spec.id = dict.scalar<int64_t>(0, 0);
      spec.index = intWidth(dict.table(1), spec.indexSigned);
      spec.ordered = dict.scalar<uint8_t>(2, 0);
      if (dict.scalar<int16_t>(3, 0) || !spec.index || spec.type != ZfFieldTC::StringVec)
	return error(Error::Unsupported, "IPC schema", "dictionary encoding", i);
      spec.indexType = indexCode(spec.index, spec.indexSigned);
      // One reader-owned hash, allocated only on the first dictionary field.
      if (!out.dicts) out.dicts = new Dictionaries; // @z{suppress: allocation_in_loop}
      auto &state = *out.dicts;
      if (auto found = state.ids.findPtr(spec.id)) {
	spec.slot = found->val();
	const auto &prev = state.slots[spec.slot].layout;
	if (prev.tag != spec.tag || prev.ordered != spec.ordered)
	  return error(Error::Invalid, "IPC schema", "shared dictionary layout", i);
      } else {
	spec.slot = state.slots.length();
	state.ids.add(spec.id, spec.slot);
	auto label = spec;
	label.index = 0;
	label.indexType = -1;
	bindConversion(label);
	state.slots.push(Slot{label, {}});
      }
    }
    auto first = keys.length();
    metadata(keys, field.vector(6));
    starts.push(unsigned(first));
    fields.push(FieldMeta{field.vector(0).string(), spec.type, {}, spec.ordered, spec.indexType});
    bindConversion(spec);
    out.fields.push(spec);
  }
  auto first = keys.length();
  metadata(keys, schema.vector(2));
  for (unsigned i = 0; i < v.length(); ++i) {
    unsigned end = i + 1 < v.length() ? starts[i + 1] : first;
    if (end != starts[i]) fields[i].keys = {keys.data() + starts[i], end - starts[i]};
  }
  ZuSpan<const KeyValue> meta;
  if (keys.length() != first) meta = {keys.data() + first, keys.length() - first};
  auto result = MetaOwner::make(fields, meta);
  if (result.is<ZeException>()) return result.p<ZeException>();
  out.schema = ZuMv(result.p<MetaRef>());
  return ZuMv(out);
}

bool sameKeys(ZuSpan<const KeyValue> a, ZuSpan<const KeyValue> b)
{
  if (a.length() != b.length()) return false;
  for (uint64_t i = 0; i < a.length(); ++i)
    if (a[i].key != b[i].key || a[i].value != b[i].value) return false;
  return true;
}

bool sameSchema(const Binding &a, const Binding &b)
{
  if (a.fields.length() != b.fields.length() ||
      !sameKeys(a.schema->metadata(), b.schema->metadata())) return false;
  auto left = a.schema->fields(), right = b.schema->fields();
  for (uint64_t i = 0; i < a.fields.length(); ++i) {
    const auto &x = a.fields[i], &y = b.fields[i];
    if (x.id != y.id || x.type != y.type || x.tag != y.tag || x.width != y.width ||
	x.param != y.param || x.index != y.index || x.indexSigned != y.indexSigned ||
	x.ordered != y.ordered || left[i].name != right[i].name ||
	!sameKeys(left[i].keys, right[i].keys)) return false;
  }
  return true;
}

static unsigned putMeta(Maker &b, ZuSpan<const KeyValue> metadata)
{
  if (!metadata) return 0;
  List<Zfb::Offset> entries;
  entries.size(metadata.length());
  for (const auto &item : metadata) {
    auto key = b.string(item.key);
    auto value = b.string(item.value);
    auto t = b.startTable();
    b.fieldOffset(t, 0, key);
    b.fieldOffset(t, 1, value);
    entries.push(b.endTable(t));
  }
  return b.offsets(entries);
}

static unsigned putInt(Maker &b, unsigned width, bool sign)
{
  auto t = b.startTable();
  b.field<int32_t>(t, 0, width<<3, 0);
  b.field<uint8_t>(t, 1, sign, 0);
  return b.endTable(t);
}

static unsigned putType(Maker &b, int type, int &tag)
{
  using namespace ZfFieldTC;
  switch (type) {
    case Int8Vec: case UInt8Vec: case Int16Vec: case UInt16Vec:
    case Int32Vec: case UInt32Vec: case Int64Vec: case UInt64Vec:
      tag = Type::Int;
      return putInt(b, width(type), type == Int8Vec || type == Int16Vec || type == Int32Vec ||
	type == Int64Vec);
    case FloatVec: {
      tag = Type::Float;
      auto t = b.startTable();
      b.field<int16_t>(t, 0, 2, 0);
      return b.endTable(t);
    }
    case ZfFieldTC::DecimalVec: {
      tag = Type::Decimal;
      auto t = b.startTable();
      b.field<int32_t>(t, 0, 38, 0);
      b.field<int32_t>(t, 1, 18, 0);
      return b.endTable(t);
    }
    case ZfFieldTC::TimeVec: {
      tag = Type::Duration;
      auto t = b.startTable();
      b.field<int16_t>(t, 0, 3, 1);
      return b.endTable(t);
    }
    case ZfFieldTC::DateTimeVec: {
      tag = Type::Timestamp;
      auto utc = b.string("UTC");
      auto t = b.startTable();
      b.field<int16_t>(t, 0, 3, 0);
      b.fieldOffset(t, 1, utc);
      return b.endTable(t);
    }
    default:
      tag = type == StringVec ? Type::Utf8 :
	type == ZfFieldTC::BytesVec ? Type::Binary : Type::Bool;
      return b.endTable(b.startTable());
  }
}

static unsigned putSchema(Maker &b, const Binding &schema, int codec, bool file)
{
  List<Zfb::Offset> fields;
  fields.size(schema.schema->fields().length());
  int64_t id = 0;
  bool hasDict = false;
  for (const auto &field : schema.schema->fields()) {
    auto name = b.string(field.name);
    auto meta = putMeta(b, field.keys);
    int tag;
    auto type = putType(b, field.type, tag);
    unsigned dict = 0;
    if (field.indexType >= 0) {
      hasDict = true;
      const auto &spec = schema.fields[id];
      auto idx = putInt(b, spec.index, spec.indexSigned);
      auto t = b.startTable();
      b.field<int64_t>(t, 0, id, 0);
      b.fieldOffset(t, 1, idx);
      b.field<uint8_t>(t, 2, field.ordered, 0);
      dict = b.endTable(t);
    }
    ++id;
    auto t = b.startTable();
    b.fieldOffset(t, 0, name);
    b.field<uint8_t>(t, 1, 1, 0);
    b.field<uint8_t>(t, 2, tag, 0);
    b.fieldOffset(t, 3, type);
    b.fieldOffset(t, 4, dict);
    b.fieldOffset(t, 6, meta);
    fields.push(b.endTable(t));
  }
  auto list = b.offsets(fields);
  auto meta = putMeta(b, schema.schema->metadata());
  int64_t features[2];
  unsigned n = 0;
  if (hasDict && !file) features[n++] = Feature::DictionaryReplacement;
  if (codec >= 0) features[n++] = Feature::CompressedBody;
  auto flags = n ? b.vector(ZuSpan<const int64_t>{features, n}) : 0;
  auto t = b.startTable();
  b.fieldOffset(t, 1, list);
  b.fieldOffset(t, 2, meta);
  b.fieldOffset(t, 3, flags);
  return b.endTable(t);
}

template <typename T> static unsigned inlineVec(Maker &b, ZuSpan<const T> values)
{
  using Handler = typename Zfb::As<T>::template Handler<T>;
  return b.vector(values.length(), Handler::Size, Handler::Align, [values](uint8_t *p) {
    for (const auto &value : values) {
      Zfb::save(p, value);
      p += Handler::Size;
    }
  });
}

static Result<Buffer> emit(Maker &b, int kind, unsigned header, ZuBSpan body)
{
  auto t = b.startTable();
  b.field<int16_t>(t, 0, 4, 0);
  b.field<uint8_t>(t, 1, kind, 0);
  b.fieldOffset(t, 2, header);
  b.field<int64_t>(t, 3, body.length(), 0);
  auto flat = b.finish(b.endTable(t));
  if (b.failed() || body.length() > SIZE_MAX - 8 - padded(flat.length()))
    return error(Error::Overflow, "IPC write", "frame size");
  auto len = padded(flat.length());
  auto out = allocate(Heap::IPC, 8 + len + body.length());
  auto p = out.bytes.data();
  Zfb::write<uint32_t>(p, UINT32_MAX);
  Zfb::write<uint32_t>(p + 4, len);
  memcpy(p + 8, flat.data(), flat.length());
  memset(p + 8 + flat.length(), 0, len - flat.length());
  if (body) memcpy(p + 8 + len, body.data(), body.length());
  return out.view();
}

Result<Buffer> schemaFrame(const Binding &schema, int codec, bool file)
{
  MetaStorage storage;
  Maker b{storage, 8};
  return emit(b, Kind::Schema, putSchema(b, schema, codec, file), {});
}

Result<Buffer> batchFrame(const Body &body, int64_t rows, bool dict, int64_t id, bool delta)
{
  MetaStorage storage;
  Maker b{storage, 8};
  auto nodes = inlineVec(b, ZuSpan<const Node>{body.nodes});
  auto ranges = inlineVec(b, ZuSpan<const Range>{body.ranges});
  unsigned codec = 0;
  if (body.codec >= 0) {
    auto t = b.startTable();
    b.field<int8_t>(t, 0, body.codec, 0);
    codec = b.endTable(t);
  }
  auto t = b.startTable();
  b.field<int64_t>(t, 0, rows, 0);
  b.fieldOffset(t, 1, nodes);
  b.fieldOffset(t, 2, ranges);
  b.fieldOffset(t, 3, codec);
  auto header = b.endTable(t);
  if (!dict) return emit(b, Kind::Record, header, body.bytes);
  t = b.startTable();
  b.field<int64_t>(t, 0, id, 0);
  b.fieldOffset(t, 1, header);
  b.field<uint8_t>(t, 2, delta, 0);
  return emit(b, Kind::Dictionary, b.endTable(t), body.bytes);
}

Result<Buffer> footer(
  const Binding &schema, const Blocks &dicts, const Blocks &records, int codec)
{
  MetaStorage storage;
  Maker b{storage, 8};
  auto header = putSchema(b, schema, codec, true);
  auto ds = inlineVec(b, ZuSpan<const Block>{dicts});
  auto rs = inlineVec(b, ZuSpan<const Block>{records});
  auto t = b.startTable();
  b.field<int16_t>(t, 0, 4, 0);
  b.fieldOffset(t, 1, header);
  b.fieldOffset(t, 2, ds);
  b.fieldOffset(t, 3, rs);
  auto data = b.finish(b.endTable(t));
  if (b.failed()) return error(Error::Overflow, "IPC footer", "metadata size");
  return copy(Heap::IPC, data);
}

} // ZdfArrow::Wire

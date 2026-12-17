//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZarrowIPC.hh"

namespace Zarrow {

DictionaryRef find(const Dicts &dicts, int64_t id)
{
  for (const auto &entry : dicts) if (entry.id == id) return entry.labels;
  return {};
}

Result<DictionaryRef> appendLabels(DictionaryRef base, DictionaryRef delta)
{
  const auto &left = base->labels(), &right = delta->labels();
  uint64_t rows = left.rows() + right.rows();
  auto a = left.payload(), b = right.payload();
  if (rows > INT32_MAX || b.length() > INT32_MAX - a.length())
    return error(Error::Overflow, "IPC dictionary", "delta extent");
  auto offsets = allocate(Heap::Dictionary, (rows + 1)<<2);
  auto payload = allocate(Heap::Dictionary, a.length() + b.length());
  auto out = reinterpret_cast<int32_t *>(offsets.bytes.data());
  auto off = left.values<int32_t>();
  for (uint64_t i = 0; i <= left.rows(); ++i) out[i] = off[i] - left.offsetBase();
  off = right.values<int32_t>();
  for (uint64_t i = 1; i <= right.rows(); ++i)
    out[left.rows() + i] = a.length() + off[i] - right.offsetBase();
  if (a) memcpy(payload.bytes.data(), a.data(), a.length());
  if (b) memcpy(payload.bytes.data() + a.length(), b.data(), b.length());
  auto labels = Array::variable(ZfFieldTC::String, rows, offsets.view(), payload.view());
  if (labels.is<ZeException>()) return labels.p<ZeException>();
  return Dictionary::make(ZuMv(labels.p<Array>()), base->ordered());
}

Result<> dictionary(
  const Wire::Binding &binding, Dicts &dicts, Wire::Table header,
  ZuBSpan bytes, Codecs &codecs, bool file)
{
  auto id = header.scalar<int64_t>(0, 0);
  bool delta = header.scalar<uint8_t>(2, 0);
  auto rec = header.table(1);
  if (!rec) return error(Error::Invalid, "IPC dictionary", "missing values");
  Wire::Layout layout;
  for (const auto &field : binding.fields)
    if (field.index && field.id == id) { layout = field; break; }
  if (!layout.index) return error(Error::Invalid, "IPC dictionary", "unknown ID", id);
  layout.index = 0;

  auto slot = dicts.data();
  auto end = dicts.length() ? slot + dicts.length() : slot;
  while (slot != end && slot->id != id) ++slot;
  bool known = slot != end;
  if (delta && !known) return error(Error::Invalid, "IPC dictionary", "delta without base", id);
  if (file && known && !delta)
    return error(Error::Invalid, "IPC file dictionary", "duplicate base", id);
  BodyReader body{rec, bytes, codecs};
  auto ok = body.verify(1, 3);
  if (ok.is<ZeException>()) return ok;
  if (body.rows() > INT32_MAX)
    return error(Error::Overflow, "IPC dictionary", "label count", id);
  auto nulls = body.nulls(0);
  if (nulls.is<ZeException>()) return nulls.p<ZeException>();
  auto result = decode(body, layout, nulls.p<uint64_t>(), {}, Heap::Dictionary);
  if (result.is<ZeException>()) return result.p<ZeException>();
  auto made = Dictionary::make(ZuMv(result.p<Array>()), layout.ordered);
  if (made.is<ZeException>()) return made.p<ZeException>();
  if (delta) {
    auto merged = appendLabels(slot->labels, made.p<DictionaryRef>());
    if (merged.is<ZeException>()) return merged.p<ZeException>();
    slot->labels = ZuMv(merged.p<DictionaryRef>());
  } else if (known) slot->labels = ZuMv(made.p<DictionaryRef>());
  else dicts.push(DictEntry{id, ZuMv(made.p<DictionaryRef>())});
  return {};
}

Result<RecordBatch> record(
  const Wire::Binding &binding, const Dicts &dicts, Wire::Table header,
  ZuBSpan bytes, Codecs &codecs)
{
  uint64_t count = 0;
  for (const auto &field : binding.fields) count += buffers(field);
  if (count > UINT_MAX) return error(Error::Overflow, "IPC record", "buffer count");
  BodyReader body{header, bytes, codecs};
  auto ok = body.verify(binding.fields.length(), count);
  if (ok.is<ZeException>()) return ok.p<ZeException>();
  Columns columns;
  columns.size(binding.fields.length());
  unsigned i = 0;
  for (const auto &field : binding.fields) {
    auto nulls = body.nulls(i++);
    if (nulls.is<ZeException>()) return nulls.p<ZeException>();
    auto col = decode(body, field, nulls.p<uint64_t>(), field.index ? find(dicts, field.id) :
      DictionaryRef{});
    if (col.is<ZeException>()) return col.p<ZeException>();
    columns.push(ZuMv(col.p<Array>()));
  }
  return RecordBatch::make(binding.schema, body.rows(), ZuMv(columns));
}

} // Zarrow

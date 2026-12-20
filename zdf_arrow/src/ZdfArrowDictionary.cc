//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdfArrowIPC.hh"

namespace ZdfArrow {

using DictHeap = ZtArrayHeapID<"ZdfArrow.Dictionary">;
using LabelBytes = ZtCArray<DictHeap>;
using LabelViews = ZtArray<ZuCSpan, DictHeap>;

struct LabelBlock : public ZmHeap<LabelBlock>, public ZmObject {
friend inline ZuStringT<"ZdfArrow.Dictionary"> ZmHeapID(LabelBlock *);

  LabelBytes	bytes;
};

struct Labels : public ZmHeap<Labels>, public ZmPolymorph {
friend inline ZuStringT<"ZdfArrow.Dictionary"> ZmHeapID(Labels *);

  using Blocks = ZtArray<ZmRef<LabelBlock>, DictHeap>;
  Blocks	blocks;
  LabelViews	views;
  uint64_t	bytes = 0;

  ZuCSpan store(ZuCSpan value) {
    if (!value) return {};
    auto n = value.length();
    auto tail = blocks.length() ? blocks[blocks.length() - 1].ptr() : nullptr;
    if (!tail || n > tail->bytes.size() - tail->bytes.length()) {
      tail = new LabelBlock;
      tail->bytes.size(n > 4096 ? n : 4096);
      blocks.push(ZmRef<LabelBlock>{tail});
    }
    auto start = tail->bytes.length();
    tail->bytes.append(value.data(), n);
    bytes += n;
#ifdef Zdf_TEST
    probe().labelBytes += n;
#endif
    return {tail->bytes.data() + start, n};
  }
};

static ZmRef<const ZfVArray> publish(ZmRef<Labels> labels)
{
  ZmRef<ZfVArray> version = new ZfVArray;
  version->size = labels->views.length();
  version->data = ZuSpan<ZuCSpan>{labels->views.data(), version->size};
  version->owner = ZuMv(labels);
  return version;
}

Result<> dictionary(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes, Codecs &codecs, bool file)
{
  auto id = header.scalar<int64_t>(0, 0);
  bool delta = header.scalar<uint8_t>(2, 0);
  auto rec = header.table(1);
  if (!rec) return error(Error::Invalid, "IPC dictionary", "missing values");
#ifdef Zdf_TEST
  ++probe().dictLookups;
#endif
  auto found = binding.dicts ? binding.dicts->ids.findPtr(id) : nullptr;
  if (!found) return error(Error::Invalid, "IPC dictionary", "unknown ID", id);
  auto &slot = binding.dicts->slots[found->val()];
  if (delta && !slot.labels)
    return error(Error::Invalid, "IPC dictionary", "delta without base", id);
  if (file && slot.labels && !delta)
    return error(Error::Invalid, "IPC file dictionary", "duplicate base", id);
  BodyReader body{rec, bytes, codecs};
  auto ok = body.verify(1, 3);
  if (ok.is<ZeException>()) return ok;
  ZmRef<Labels> labels = delta ? static_cast<Labels *>(slot.labels->owner.ptr()) : new Labels;
  auto first = labels->views.length();
  if (body.rows() > INT32_MAX - first)
    return error(Error::Overflow, "IPC dictionary", "label count", id);
  auto nulls = body.nulls(0);
  if (nulls.is<ZeException>()) return nulls.p<ZeException>();
  ZfVArray suffix;
  ok = decode(body, slot.layout, nulls.p<uint64_t>(), &suffix, nullptr, {}, Heap::Dictionary);
  if (ok.is<ZeException>()) return ok;
  auto added = suffix.data.p<ZuSpan<ZuCSpan>>();
  auto total = labels->bytes;
  for (auto value : added) {
    if (value.length() > INT32_MAX - total)
      return error(Error::Overflow, "IPC dictionary", "delta extent", id);
    total += value.length();
  }
  auto count = first + added.length();
  if (count > labels->views.size()) {
    auto capacity = labels->views.size() << 1;
    ZmRef<Labels> next = new Labels;
    next->views.size(count > capacity ? count : capacity);
    if (first) {
      next->blocks = labels->blocks;
      next->bytes = labels->bytes;
      next->views.append(labels->views.data(), first);
#ifdef Zdf_TEST
      probe().descriptors += first;
#endif
    }
    labels = ZuMv(next);
  }
  for (auto value : added) labels->views.push(labels->store(value));
#ifdef Zdf_TEST
  probe().descriptors += added.length();
#endif
  slot.labels = publish(ZuMv(labels));
  return {};
}

Result<> record(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes, Codecs &codecs,
  Zdf::DFIOContext &io, BatchFn batch, ViewFn view)
{
  uint64_t count = 0;
  for (const auto &field : binding.fields) count += buffers(field);
  if (count > UINT_MAX) return error(Error::Overflow, "IPC record", "buffer count");
  BodyReader body{header, bytes, codecs};
  auto ok = body.verify(binding.fields.length(), count);
  if (ok.is<ZeException>()) return ok;
  io.inRows += body.rows();
  Views views;
  ZmRef<ZfVBatch> native;
  if (view) views.length(binding.fields.length());
  else {
    native = new ZfVBatch;
    native->rows = body.rows();
    native->columns.length(binding.fields.length());
  }
  unsigned i = 0;
  for (const auto &field : binding.fields) {
    auto nulls = body.nulls(i);
    if (nulls.is<ZeException>()) return nulls.p<ZeException>();
    ZmRef<const ZfVArray> labels;
    if (field.index) {
      auto &state = *binding.dicts;
      labels = state.slots[field.slot].labels;
      if (!labels) {
	// A shared immutable version can outlive the reader.
	if (!state.empty)
	  state.empty = publish(new Labels); // @z{suppress: allocation_in_loop}
	labels = state.empty;
      }
    }
    ZfVArray *col = nullptr;
    // Each delivered native column has an independent lifetime.
    if (native) native->columns[i] = col = new ZfVArray; // @z{suppress: allocation_in_loop}
    ok = decode(body, field, nulls.p<uint64_t>(), col, view ? &views[i] : nullptr, ZuMv(labels));
    if (ok.is<ZeException>()) return ok;
    ++i;
  }
  io += body.context();
  io.outRows += body.rows();
  if (view) view(BatchView{binding.schema->view(), binding.schema, body.rows(), ZuMv(views)});
  else if (batch) batch(ZuMv(native));
  return {};
}

} // ZdfArrow

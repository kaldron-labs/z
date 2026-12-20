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

  // Descriptor generations share byte blocks without relocating published bytes.
  using Blocks = ZtArray<ZmRef<LabelBlock>, DictHeap>;
  Blocks	blocks;
  LabelViews	views;
  uint64_t	bytes = 0;

  void append(ZuBSpan value) {
    if (!value) {
      new (views.push()) ZuCSpan{};
      return;
    }
    auto n = value.length();
    auto tail = blocks.length() ? blocks[blocks.length() - 1].ptr() : nullptr;
    if (!tail || n > tail->bytes.size() - tail->bytes.length()) {
      tail = new LabelBlock;
      tail->bytes.size(n > 4096 ? n : 4096);
      blocks.push(ZmRef<LabelBlock>{tail});
    }
    auto start = tail->bytes.length();
    tail->bytes.append(reinterpret_cast<const char *>(value.data()), n);
    new (views.push()) ZuCSpan{tail->bytes.data() + start, n};
  }
};

static ZmRef<const Zdf::VColumn> publish(ZmRef<Labels> labels)
{
  ZmRef<Zdf::VColumn> version = new Zdf::VColumn;
  version->size = labels->views.length();
  version->data = ZuSpan<ZuCSpan>{labels->views.data(), version->size};
  version->owner = ZuMv(labels);
  return version;
}

template <typename Offset>
static Result<> extend(
  BodyReader &body, uint64_t nulls, ZmRef<Labels> labels, Wire::Slot &slot)
{
  auto validity = readValidity(body, nulls);
  if (validity.is<ZeException>()) return validity.p<ZeException>();
  Validity valid{validity.p<Buffer>().bytes()};
  VarBuffers<Offset> input;
  Result<> ok = input.read(body, Heap::IPC);
  if (ok.is<ZeException>()) return ok;
  auto rows = body.rows();
  auto prior = labels->bytes;
  auto total = prior;
  ok = input.template scan<true>(
    rows, valid, total, [](uint64_t, uint64_t, ZuBSpan, bool) { });
  if (ok.is<ZeException>()) return ok;
  ok = valid.verify(nulls);
  if (ok.is<ZeException>()) return ok;

  auto first = labels->views.length();
  auto count = first + rows;
  if (count > labels->views.size()) {
    auto capacity = labels->views.size()<<1;
    ZmRef<Labels> next = new Labels;
    next->views.size(count > capacity ? count : capacity);
    if (first) {
      next->blocks = labels->blocks;
      next->views.append(labels->views.data(), first);
#ifdef Zdf_TEST
      probe().descriptors += first;
#endif
    }
    labels = ZuMv(next);
  }
  // Reuse the checked wire offsets and validity bitmap to place bytes directly.
  auto bytes = input.payload.bytes();
  auto prev = input.start;
  for (uint64_t i = 0; i < rows; ++i) {
    auto next = input.offset(i + 1);
    labels->append(!valid.bitmap || bit(valid.bitmap, i) ?
      subspan(bytes, prev, next - prev) : ZuBSpan{});
    prev = next;
  }
#ifdef Zdf_TEST
  probe().labelBytes += total - prior;
  probe().descriptors += rows;
#endif
  labels->bytes = total;
  slot.labels = publish(ZuMv(labels));
  return {};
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
  if (slot.layout.width == 8)
    return extend<int64_t>(body, nulls.p<uint64_t>(), ZuMv(labels), slot);
  return extend<int32_t>(body, nulls.p<uint64_t>(), ZuMv(labels), slot);
}

Result<> record(
  const Wire::Binding &binding, Wire::Table header, ZuBSpan bytes, Codecs &codecs,
  Zdf::TblIOContext &io, BatchFn batch, ViewFn view)
{
  uint64_t count = 0;
  for (const auto &field : binding.fields) count += buffers(field);
  if (count > UINT_MAX) return error(Error::Overflow, "IPC record", "buffer count");
  BodyReader body{header, bytes, codecs};
  auto ok = body.verify(binding.fields.length(), count);
  if (ok.is<ZeException>()) return ok;
  io.inRows += body.rows();
  Views views;
  ZmRef<Zdf::Table> native;
  if (view) views.length(binding.fields.length());
  else {
    native = new Zdf::Table;
    native->rows = body.rows();
    native->columns.length(binding.fields.length());
  }
  unsigned i = 0;
  for (const auto &field : binding.fields) {
    auto nulls = body.nulls(i);
    if (nulls.is<ZeException>()) return nulls.p<ZeException>();
    ZmRef<const Zdf::VColumn> labels;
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
    Zdf::VColumn *col = nullptr;
    // Each delivered native column has an independent lifetime.
    if (native) native->columns[i] = col = new Zdf::VColumn; // @z{suppress: allocation_in_loop}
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

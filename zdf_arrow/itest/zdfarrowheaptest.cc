//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZtcHeap.hh>

#include "zdfarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

static constexpr const char *heapIDs[] = {
  "Zdf.VColumn", "Zdf.Batch", "Zdf.Columns",
  "ZdfArrow.Batch", "ZdfArrow.Dictionary", "ZdfArrow.IPC",
  "Zcomp.Lz4", "Zcomp.Lz4.Work", "Zcomp.Zstd", "Zcomp.Zstd.Work"
};
static constexpr unsigned NHeaps = sizeof(heapIDs)/sizeof(heapIDs[0]);

struct Blocks {
  uint64_t count[NHeaps] = {};
};

static Blocks counts()
{
  Blocks result;
  bool seen[NHeaps] = {};
  Ztc::HeapMgr::all([&result, &seen](Ztc::Heap *heap) {
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    for (unsigned i = 0; i < NHeaps; ++i) {
      if (data.id != ZuID{heapIDs[i]}) continue;
      result.count[i] += data.cacheAllocs - data.cacheFrees;
      if (!seen[i]) {
	result.count[i] += data.globalHeapAllocs - data.globalHeapFrees;
	seen[i] = true;
      }
      break;
    }
  });
  return result;
}

template <typename T>
static bool exercise(unsigned width, unsigned rows, int type, int codec, Options options)
{
  using Values = ZtArray<T, ZtArrayHeapID<"ZdfArrow.Test.Matrix">>;
  Values src;
  src.length(rows);
  for (unsigned i = 0; i < rows; ++i) src[i] = i & 1;
  if constexpr (ZuIsSame<T, double>{}) src[0] = ZuCmp<double>::null();
  auto input = batch(rows);
  FieldMeta fields[16];
  for (unsigned i = 0; i < width; ++i) {
    input->columns.push(column<T>(ZuSpan<const T>{src}));
    fields[i] = {"", type};
  }
  Bytes image;

  {
    probe() = {};
    StreamWriter writer{collect(image), options};
    if (!ok(writer.open(*input, {{fields, width}}, codec, {})) ||
	!ok(writer.write(input, {})) || !ok(writer.finish({})) ||
	input->refCount() != 1 || (instrumented && probe().selections != width) ||
	probe().copied) return false;
  }
  input = nullptr;
  auto aligned = Buffer::copy(image);
  auto before = ownedBytes(Heap::Batch);
  constexpr bool raw = ZuIsSame<T, int32_t>{};
  bool plain = codec == Compression::Plain;
  bool inspected = false;
  BatchView slice;
  {
    probe() = {};
    StreamReader reader{{}, ViewFn{[
      &inspected, &slice, &aligned, plain, before](const BatchView &view) {
      auto data = view.columns()[0].values<T>();
      inspected = data[1] == 1;
      if (raw && plain) {
	auto p = reinterpret_cast<const uint8_t *>(data.data());
	inspected &= p >= aligned.bytes().data() &&
	  p < aligned.bytes().data() + aligned.bytes().length() &&
	  ownedBytes(Heap::Batch) == before;
      }
      slice = take(take(view.slice(1, 1)).own());
    }}, {}, options};
    if (!ok(reader.feed(Buffer{aligned.bytes()})) || !inspected || probe().copied ||
	(instrumented && probe().selections != width)) return false;
  }
  auto retained = ownedBytes(Heap::Batch) - before;
  if (raw && plain && retained != width*sizeof(T)) return false;
  Batch saved;
  auto base = counts();
  {
    probe() = {};
    StreamReader reader{{}, BatchFn{[&saved](Batch batch) { saved = ZuMv(batch); }}, {},
      options};
    if (!ok(reader.feed(Buffer{aligned.bytes()})) || !saved || saved->columns.length() != width ||
	(instrumented && probe().selections != width)) return false;
  }
  auto pinned = ownedBytes(Heap::Batch) - before - retained;
  auto expected = width*rows*sizeof(T);
  if (pinned != expected ||
      (instrumented && probe().copied != (raw && plain ? expected : 0))) return false;
  if (instrumented && raw && !plain &&
      probe().adopted != uintptr_t(values<T>(saved, width - 1).data()))
    return false;
  auto live = counts();
  if (live.count[0] - base.count[0] != width || live.count[1] - base.count[1] != 1)
    return false;
  memset(aligned.writable().data(), 0, aligned.bytes().length());
  for (unsigned i = 0; i < width; ++i) {
    auto span = values<T>(saved, i);
    if (slice.columns()[i].values<T>()[0] != 1 || span[1] != 1 ||
	span.length() != rows || span[rows - 1] != 1) return false;
    if constexpr (ZuIsSame<T, double>{}) if (!ZuCmp<double>::null(span[0])) return false;
  }
  log_("matrix width ", width, " rows ", rows, " type ", type, " codec ", codec,
    " native bytes ", pinned, " retained ", retained, " copied ", probe().copied,
    " live columns ", live.count[0] - base.count[0]);
  saved = nullptr;
  slice = BatchView{};
  return ownedBytes(Heap::Batch) == before;
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  auto baseline = counts();
  auto base = ownedBytes(Heap::Batch);
  auto ipc = ownedBytes(Heap::IPC);
  auto dict = ownedBytes(Heap::Dictionary);
  {
    Bytes large;
    large.length(2U<<20);
    memset(large.data(), 0, large.length());
    auto buffer = Buffer::copy(large);
    ZuCHECK(ownedBytes(Heap::Batch) == base + large.length());
    auto shared = buffer.slice(17, 42);
    buffer = {};
    ZuCHECK(ownedBytes(Heap::Batch) == base + large.length());
    shared = {};
    ZuCHECK(ownedBytes(Heap::Batch) == base);

    DoneFn pending;
    unsigned settled = 0;
    auto schema = trade(true);
    StreamWriter writer{[&pending](Buffer, DoneFn done) { pending = ZuMv(done); }};
    ZuCHECK(ok(writer.open(*schema, tradeMeta(), Compression::Plain, {})));
    auto ack = ZuMv(pending);
    ack(Result<>{});
    ZuCHECK(ok(writer.write(schema, [&settled](Result<> result) {
      settled += result.is<ZeException>();
    })));
    ZuCHECK(ownedBytes(Heap::IPC) > ipc);
    writer.cancel();
    ZuCHECK(settled == 0);
    ack = ZuMv(pending);
    ack(Result<>{});
    ZuCHECK(settled == 1);
  }
  ZuCHECK(ownedBytes(Heap::Batch) == base);
  ZuCHECK(ownedBytes(Heap::IPC) == ipc);
  ZuCHECK(ownedBytes(Heap::Dictionary) == dict);
  ZuCHECK(mappedBytes() == 0);
  {
    auto options = plugins();
    options.worker = new CodecWorker{options.lz4, options.zstd};
    auto schema = trade(true);
    Bytes image;
    StreamWriter lz4{collect(image), options}, zstd{collect(image), options};
    ZuCHECK(ok(lz4.open(*schema, tradeMeta(), Compression::Lz4, {})) &&
      ok(zstd.open(*schema, tradeMeta(), Compression::Zstd, {})));
    ZuCHECK(ok(lz4.write(schema, {})) && ok(zstd.write(schema, {})));
    ZuCHECK(ok(lz4.finish({})) && ok(zstd.finish({})));
  }
  {
    ZuTestRT(matrix);
    auto options = plugins();
    options.worker = new CodecWorker{options.lz4, options.zstd};
    for (unsigned width : {2, 16})
      for (unsigned rows : {32, 65536})
	for (int codec = Compression::Plain; codec <= Compression::Zstd; ++codec) {
	  ZuCheckRT(exercise<int32_t>(width, rows, ZfFieldTC::Int32Vec, codec, options));
	  ZuCheckRT(exercise<double>(width, rows, ZfFieldTC::FloatVec, codec, options));
	  ZuCheckRT(exercise<uint8_t>(width, rows, ZfFieldTC::BoolVec, codec, options));
	}
  }
  auto final = counts();
  {
    ZuTestRT(outstandingBlocks);
    for (unsigned i = 0; i < NHeaps; ++i)
      ZuCheckRT(baseline.count[i] == final.count[i],
	log_(heapIDs[i], ' ', baseline.count[i], " -> ", final.count[i]));
  }
}

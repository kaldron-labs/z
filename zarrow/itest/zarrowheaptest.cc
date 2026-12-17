//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZtcHeap.hh>

#include "zarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZarrowTest;

static constexpr const char *heapIDs[] = {
  "Zarrow.Batch", "Zarrow.Dictionary", "Zarrow.IPC",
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
    auto schema = tradeSchema(true);
    StreamWriter writer{[&pending](Buffer, DoneFn done) { pending = ZuMv(done); }};
    ZuCHECK(ok(writer.open(schema, Compression::Plain, {})));
    auto ack = ZuMv(pending);
    ack(Result<>{});
    ZuCHECK(ok(writer.write(trade(schema), [&settled](Result<> result) {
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
    auto schema = tradeSchema(true);
    Bytes image;
    StreamWriter lz4{collect(image), options}, zstd{collect(image), options};
    ZuCHECK(ok(lz4.open(schema, Compression::Lz4, {})) &&
      ok(zstd.open(schema, Compression::Zstd, {})));
    ZuCHECK(ok(lz4.write(trade(schema), {})) && ok(zstd.write(trade(schema), {})));
    ZuCHECK(ok(lz4.finish({})) && ok(zstd.finish({})));
  }
  auto final = counts();
  {
    ZuTestRT(outstandingBlocks);
    for (unsigned i = 0; i < NHeaps; ++i)
      ZuCheckRT(baseline.count[i] == final.count[i],
	log_(heapIDs[i], ' ', baseline.count[i], " -> ", final.count[i]));
  }
}

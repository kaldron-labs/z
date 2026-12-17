//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <iostream>

#include <zof/ZuBox.hh>

#include <zof/ZmTime.hh>
#include <zof/ZtcHeap.hh>
#include <zof/ZtArray.hh>

#include "../test/ZcompTestData.hh"
#include "../interop/zcompreference.hh"

using Bytes = ZtBArray<ZtArrayHeapID<"Zcomp.Bench.Bytes">>;

static constexpr const char *Paths[] = {
  Zcomp_SNAPPY_MODULE, Zcomp_LZ4_MODULE, Zcomp_ZSTD_MODULE
};
static constexpr const char *WorkHeaps[] = {
  "Zcomp.Snappy.Work", "Zcomp.Lz4.Work", "Zcomp.Zstd.Work"
};

struct Sample {
  uint64_t	capacity;
  uint64_t	encoded;
  uint64_t	firstEncNS;
  uint64_t	firstDecNS;
  uint64_t	encNS;
  uint64_t	decNS;
  unsigned	iterations;
};

static uint64_t workspace(ZuCSpan id)
{
  uint64_t size = 0;
  Ztc::HeapMgr::all([id, &size](Ztc::Heap *heap) {
    if (heap->telKey().p<0>() != id) return;
    Ztc::HeapTelemetry data;
    heap->telemetry(data);
    size += data.allocated() * data.size;
  });
  return size;
}

template <typename Codec>
static bool measure(Codec &codec, ZuBSpan plain, Sample &sample)
{
  auto bound = codec.compressLen(plain.length());
  if (bound <= 0) return false;
  uint64_t capacity = bound;
  Bytes encoded(capacity, capacity);
  Bytes decoded(plain.length(), plain.length());

  auto t = Zm::monotonicNS();
  auto count = codec.compress(encoded, plain);
  auto firstEncNS = Zm::monotonicNS() - t;
  if (count <= 0 || count > bound) return false;
  ZuBSpan frame{encoded.data(), uint64_t(count)};

  t = Zm::monotonicNS();
  auto size = codec.decompress(decoded, frame);
  auto firstDecNS = Zm::monotonicNS() - t;
  if (size != int64_t(plain.length()) || ZuBSpan{decoded} != plain) return false;

  unsigned iterations = (64U << 20) / plain.length();
  t = Zm::monotonicNS();
  for (unsigned i = 0; i < iterations; ++i)
    if (codec.compress(encoded, plain) != count) return false;
  auto encNS = Zm::monotonicNS() - t;

  t = Zm::monotonicNS();
  for (unsigned i = 0; i < iterations; ++i)
    if (codec.decompress(decoded, frame) != size) return false;
  auto decNS = Zm::monotonicNS() - t;

  if (ZuBSpan{decoded} != plain) return false;
  sample = {capacity, uint64_t(count), firstEncNS, firstDecNS, encNS, decNS, iterations};
  return true;
}

static void report(
  unsigned codec, const char *impl, bool random, unsigned n,
  uint64_t setupNS, uint64_t work, const Sample &s)
{
  std::cout << ZcompTest::Names[codec] << ',' << impl << ','
    << (random ? "pseudorandom" : "repeated") << ',' << n << ',' << s.iterations << ','
    << work << ',' << s.capacity << ',' << s.encoded << ','
    << ZuBoxed(double(s.encoded)/n).fmt<ZuFmt::FP<6>>() << ','
    << setupNS << ',' << s.firstEncNS << ',' << s.firstDecNS << ','
    << ZuBoxed(double(s.encNS)/s.iterations).fmt<ZuFmt::FP<2>>() << ','
    << ZuBoxed(double(s.decNS)/s.iterations).fmt<ZuFmt::FP<2>>() << '\n';
}

static bool bench(unsigned codec, unsigned n, bool random)
{
  Bytes plain(n, n);
  if (random)
    ZcompTest::fill(plain, true);
  else
    memset(plain.data(), 'A', n);
  Sample sample;

  auto t = Zm::monotonicNS();
  auto loaded = Zcomp::Codec::load(Zi::Path{Paths[codec]});
  auto setupNS = Zm::monotonicNS() - t;
  using Ref = ZmRef<Zcomp::Codec>;
  if (!loaded.is<Ref>()) return false;
  auto &port = loaded.p<Ref>();
  if (!measure(*port, plain, sample)) return false;
  report(codec, "port", random, n, setupNS, workspace(WorkHeaps[codec]), sample);

  t = Zm::monotonicNS();
  ZcompReference reference{codec};
  setupNS = Zm::monotonicNS() - t;
  if (!reference.ready() || !measure(reference, plain, sample)) return false;
  report(codec, "upstream", random, n, setupNS, reference.workspace(), sample);
  return true;
}

int main()
{
  if (!Zm::monotonicNS()) return 1;
  std::cout << "codec,implementation,input,input_bytes,iterations,workspace_bytes,bound_bytes,"
    "encoded_bytes,encoded_ratio,setup_ns,first_encode_ns,first_decode_ns,encode_ns,decode_ns\n";
  for (unsigned codec = 0; codec < sizeof(Paths)/sizeof(*Paths); ++codec)
    for (unsigned n : {4U << 10, 64U << 10, 1U << 20})
      for (bool random : {false, true})
	if (!bench(codec, n, random)) {
	  std::cerr << ZcompTest::Names[codec] << " benchmark failed for " << n
	    << (random ? " pseudorandom" : " repeated") << " bytes\n";
	  return 1;
	}
}

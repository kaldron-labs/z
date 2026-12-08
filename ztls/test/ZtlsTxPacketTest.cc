//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/ZuTestUtil.hh>

#include <zof/ZtlsBuf.hh>
#include <zof/ZtlsEngineOpenSSL.hh>

#if ZtlsFusion
#include <zof/ZtlsFusion.hh>

#endif

#include <zof/ZiMultiplex.hh>

using namespace ZuTestUtil;

// Fixed registered backing with observable allocation, lifetime and framing.
struct PacketPool : Zi::IOBufAllocator {
  enum { Slots = 32, Size = 128, Head = 17, Tail = 9 };
  alignas(64)
  uint8_t	bytes[Slots][Size];
  bool		used[Slots]{};
  unsigned	extent[Slots]{};
  unsigned	attempts = 0, acquired = 0, released = 0, live = 0;
  unsigned	failAt = unsigned(-1);
  uint32_t	cap = 0;
  bool		intact = true;

  PacketPool() : Zi::IOBufAllocator{nullptr, Zi::IOBufType::TxTCP, Size, Head, Tail} { }
  uint8_t *alloc(unsigned) const override { return nullptr; }
  void free(uint8_t *ptr, unsigned, bool registered) const override
  {
    auto self = const_cast<PacketPool *>(this);
    for (unsigned i = 0; i < Slots; ++i)
      if (ptr == bytes[i]) {
	self->intact &= registered && used[i];
	for (unsigned j = 0; j < Head; ++j) self->intact &= ptr[j] == 0xa5;
	for (unsigned j = extent[i] - Tail; j < Size; ++j) self->intact &= ptr[j] == 0xa5;
	self->used[i] = false;
	--self->live;
	++self->released;
	return;
      }
    self->intact = false;
  }
  ZmRef<ZiIOBuf> allocBuf(void *owner, uint32_t length, uint32_t mps) override
  {
    cap = mps;
    if (attempts++ == failAt) return nullptr;
    unsigned payload = capacity();
    if (payload > mps) payload = mps;
    if (!payload || length > payload) return nullptr;
    unsigned i = 0;
    while (i < Slots && used[i]) ++i;
    if (i == Slots) return nullptr;

    used[i] = true;
    ++live;
    ++acquired;
    memset(bytes[i], 0xa5, Size);
    extent[i] = payload + Head + Tail;
    auto buf = ZmRef<ZiIOBuf>{
      new Zi::IOBufStub<Ztls::TxPacket>{bytes[i], extent[i], this, owner, length, false, true}
    };
    buf->skip = Head;
    return buf;
  }
};

struct Published : Ztls::RecordPublisher {
  Zi::IOQueue	packets;
  unsigned	calls = 0, failAt = unsigned(-1);
  unsigned	readyCalls = 0;
  const ZiIOBuf	*last = nullptr;
  bool		ordered = true;
  void ready(ZmRef<ZiIOBuf> buf) override
  {
    ordered &= !calls && buf && buf->length;
    ++readyCalls;
    last = buf.ptr();
  }
  int publish(ZmRef<ZiIOBuf> buf) override
  {
    ordered &= readyCalls == 1;
    if (calls++ == failAt) return Ztls_ErrorLibrary;
    packets.pushNode(ZuMv(buf));
    return 0;
  }
};

static int write(Ztls::RecordSink &sink, const uint8_t *input, size_t length)
{
  size_t off = 0;
  while (off < length) {
    void  *base = nullptr;
    size_t capacity = 0;
    int	   n = sink.next(&base, &capacity);
    if (n) return n;
    if (capacity > length - off) capacity = length - off;
    memcpy(base, input + off, capacity);
    if ((n = sink.commit(capacity))) return n;
    off += capacity;
  }
  return 0;
}

void reservationFailure()
{
  ZuTestScopeRT(reservationFailure);
  uint8_t plaintext[301], original[301];
  memset(plaintext, 0x37, sizeof(plaintext));
  memcpy(original, plaintext, sizeof(plaintext));
  // 301 bytes at a 53-byte MPS requires six detached reservations.
  for (unsigned fail = 0; fail < 6; ++fail) {
    PacketPool pool;
    pool.failAt = fail;
    Published	     output;
    Ztls::RecordSink writer{&pool, &output, 53, output};
    auto	    &sink = writer;
    ZuCheckRT(sink.reserve(sizeof(plaintext)) == Ztls_ErrorNoMemory);
    sink.discard();
    ZuCheckRT(!pool.live && pool.acquired == fail && pool.released == fail);
    ZuCheckRT(pool.intact && !output.calls && !output.readyCalls && pool.cap == 53);
    ZuCheckRT(!memcmp(plaintext, original, sizeof(plaintext)));
  }
}

void geometryAndLifetime()
{
  ZuTestScopeRT(geometryAndLifetime);
  uint32_t limits[] = {1U, 53U, 1024U, UINT32_MAX};
  for (uint32_t mps : limits) {
    PacketPool	     pool;
    Published	     output;
    Ztls::RecordSink writer{&pool, &output, mps, output};
    auto	    &sink = writer;
    uint8_t	     input[23];
    for (unsigned i = 0; i < sizeof(input); ++i) input[i] = uint8_t(i);
    ZuCheckRT(!sink.reserve(sizeof(input)));
    ZuCheckRT(!output.calls && pool.live);
    ZuCheckRT(!write(sink, input, sizeof(input)));
    ZuCheckRT(!sink.finish());
    ZuCheckRT(
      output.ordered && output.readyCalls == 1 && output.last == output.packets.tailPtr());
    unsigned off = 0;
    unsigned payload = pool.capacity();
    if (payload > mps) payload = mps;
    while (auto buf = output.packets.shift()) {
      ZuCheckRT(buf->owner == &output && buf->registered() && buf->skip == PacketPool::Head);
      ZuCheckRT(
	buf->allocator() == &pool && buf->size == payload + PacketPool::Head + PacketPool::Tail);
      ZuCheckRT(buf->length <= payload && buf->data_() != input);
      ZuCheckRT(!memcmp(static_cast<ZiIOBuf *>(buf.ptr())->data(), input + off, buf->length));
      off += buf->length;
    }
    ZuCheckRT(off == sizeof(input) && pool.intact && !pool.live);
    ZuCheckRT(pool.acquired == pool.released && pool.cap == mps);
  }
}

void sharedGeometry()
{
  ZuTestScopeRT(sharedGeometry);
  PacketPool	   pool;
  Published	   first, second;
  Ztls::RecordSink small{&pool, &first, 31, first};
  Ztls::RecordSink large{&pool, &second, 73, second};
  auto		  &a = small, &b = large;
  uint8_t	   bytes[97]{};
  ZuCheckRT(!a.reserve(sizeof(bytes)) && !b.reserve(sizeof(bytes)));
  ZuCheckRT(
    pool.size == PacketPool::Size && pool.headRoom == PacketPool::Head &&
    pool.tailRoom == PacketPool::Tail);
  ZuCheckRT(!write(a, bytes, sizeof(bytes)) && !write(b, bytes, sizeof(bytes)));
  ZuCheckRT(!a.finish() && !b.finish());
  ZuCheckRT(first.calls == 4 && second.calls == 2);
  while (auto buf = first.packets.shift())
    ZuCheckRT(buf->size == 31 + PacketPool::Head + PacketPool::Tail);
  while (auto buf = second.packets.shift())
    ZuCheckRT(buf->size == 73 + PacketPool::Head + PacketPool::Tail);
  ZuCheckRT(!pool.live && pool.intact && pool.acquired == pool.released);

  Zi::IOBufBuiltinAllocator<Zi::IOBufType::TxTCP, Ztls::TxPacket, 64> storage;
  auto *kernel = &storage;
  ZuCheckRT(!kernel->allocBuf(nullptr, 18, 17));
  Published	   output;
  Ztls::RecordSink builtin{kernel, &output, 17, output};
  auto		  &sink = builtin;
  ZuCheckRT(!sink.reserve(sizeof(bytes)));
  ZuCheckRT(!write(sink, bytes, sizeof(bytes)) && !sink.finish());
  unsigned length = 0;
  while (auto buf = output.packets.shift()) {
    ZuCheckRT(!buf->skip && !buf->registered() && buf->size == 17);
    length += buf->length;
  }
  ZuCheckRT(length == sizeof(bytes));
}

void sequencingAndPublishFailure()
{
  ZuTestScopeRT(sequencingAndPublishFailure);
  PacketPool	   pool;
  Published	   output;
  Ztls::RecordSink writer{&pool, &output, 13, output};
  auto		  &sink = writer;
  void		  *base;
  size_t	   capacity;
  ZuCheckRT(sink.next(&base, &capacity) == Ztls_ErrorLibrary);
  ZuCheckRT(!sink.reserve(31));
  ZuCheckRT(sink.reserve(31) == Ztls_ErrorLibrary);
  ZuCheckRT(sink.finish() == Ztls_ErrorLibrary);
  ZuCheckRT(!sink.next(&base, &capacity));
  ZuCheckRT(sink.commit(capacity + 1) == Ztls_ErrorLibrary);
  uint8_t bytes[31]{};
  ZuCheckRT(!write(sink, bytes, sizeof(bytes)));
  output.failAt = 1;
  ZuCheckRT(sink.finish() == Ztls_ErrorLibrary);
  ZuCheckRT(output.calls == 2 && pool.live == 1 && pool.released == 2);
  ZuCheckRT(output.ordered && output.readyCalls == 1);
  output.packets.clean();
  ZuCheckRT(!pool.live && pool.intact && pool.acquired == pool.released);
  // Reuse after failed publication and after discarding a partially filled record.
  output.calls = output.readyCalls = 0;
  output.failAt = unsigned(-1);
  ZuCheckRT(!sink.reserve(sizeof(bytes)));
  ZuCheckRT(!write(sink, bytes, 13));
  sink.discard();
  ZuCheckRT(!pool.live);
  ZuCheckRT(!sink.reserve(sizeof(bytes)));
  ZuCheckRT(!write(sink, bytes, sizeof(bytes)) && !sink.finish());
  ZuCheckRT(output.calls == 3 && output.readyCalls == 1 && output.ordered);
  ZuCheckRT(output.last == output.packets.tailPtr());
  unsigned length = 0;
  while (auto buf = output.packets.shift()) {
    ZuCheckRT(
	!memcmp(static_cast<ZiIOBuf *>(buf.ptr())->data(), bytes + length, buf->length));
    length += buf->length;
  }
  ZuCheckRT(length == sizeof(bytes));
  ZuCheckRT(!pool.live && pool.intact && pool.acquired == pool.released);
  Ztls::RecordSink zero{&pool, nullptr, 0, output};
  auto		  &invalid = zero;
  auto		   attempts = pool.attempts;
  ZuCheckRT(invalid.reserve(1) == Ztls_ErrorLibrary);
  ZuCheckRT(pool.attempts == attempts);
}

// Exercise the serial and optimized vector backends from the migration input.
static void serialAndVector(const Ztls_::AeadAlgo *algo, const Ztls_::AeadAlgo *reference)
{
  ZuTestScopeRT(serialAndVector);
  enum { Length = 257, Tag = 16 };
  uint8_t key[32], iv[12], aad[33], input[Length], expected[Length + Tag];
  uint8_t output[Length + Tag + 2], plaintext[Length];
  memset(key, 0x43, sizeof(key));
  memset(iv, 0x17, sizeof(iv));
  memset(aad, 0x3b, sizeof(aad));
  for (unsigned i = 0; i < Length; ++i) input[i] = uint8_t(i * 31 + 7);
  auto	  enc = Ztls_::aeadNew_(algo, 1, key, iv);
  auto	  dec = Ztls_::aeadNew_(algo, 0, key, iv);
  auto	  ref = Ztls_::aeadNew_(reference, 1, key, iv);
  ZuGuard release{[enc, dec, ref]()
  {
    if (enc) Ztls_::aeadFree(enc);
    if (dec) Ztls_::aeadFree(dec);
    if (ref) Ztls_::aeadFree(ref);
  }};
  ZuCheckRT(enc && dec && ref);
  if (!enc || !dec || !ref) return;

  for (unsigned split : {0U, 1U, 15U, 16U, 17U, 63U, 64U, 65U, 256U, 257U}) {
    uint64_t seq = split + 1;
    Ztls_::aeadEncrypt(ref, expected, input, Length, seq, aad, sizeof(aad));
    Ztls_::Bytes spans[] = {
      Ztls_::wireBytes(input, split), Ztls_::wireBytes(input + split, Length - split)};
    memset(output, 0xa5, sizeof(output));
    auto encrypted =
      Ztls_::aeadEncryptVS(enc, output + 1, spans, 2, seq, aad, sizeof(aad), nullptr);
    ZuCheckRT(encrypted == sizeof(expected) && !memcmp(expected, output + 1, encrypted));
    ZuCheckRT(output[0] == 0xa5 && output[sizeof(output) - 1] == 0xa5);

    memset(output, 0xa5, sizeof(output));
    size_t written = 0;
    ZuCheckRT(!enc->encBegin(seq, aad, sizeof(aad)));
    ZuCheckRT(!enc->encChunk(output + 1, input, split, &written) && written == split);
    ZuCheckRT(
      !enc->encChunk(output + 1 + split, input + split, Length - split, &written) &&
      written == Length - split);
    ZuCheckRT(!enc->encEnd(output + 1 + Length, Tag, &written) && written == Tag);
    ZuCheckRT(!memcmp(expected, output + 1, sizeof(expected)));
    ZuCheckRT(output[0] == 0xa5 && output[sizeof(output) - 1] == 0xa5);

    ZuCheckRT(!dec->decBegin(seq, aad, sizeof(aad)));
    ZuCheckRT(!dec->decChunk(plaintext, Length, expected, split, &written) && written == split);
    ZuCheckRT(
      !dec->decChunk(
	plaintext + split, Length - split, expected + split, Length - split, &written) &&
      written == Length - split);
    ZuCheckRT(!dec->decEnd(expected + Length, Tag));
    ZuCheckRT(!memcmp(plaintext, input, Length));
  }
}

static void recordBackends()
{
  ZuTestScope(recordBackends);
  ZuTestCall(serialAndVector, &Ztls_::opensslAes128gcm, &Ztls_::opensslAes128gcm);
  ZuTestCall(serialAndVector, &Ztls_::opensslAes256gcm, &Ztls_::opensslAes256gcm);
#if ZtlsOpenSSLHaveChaCha
  ZuTestCall(serialAndVector, &Ztls_::opensslChacha20poly1305, &Ztls_::opensslChacha20poly1305);
#endif
#if ZtlsFusion
  if (Ztls_::fusionSupported()) {
    ZuTestCall(serialAndVector, &Ztls_::fusionAes128gcm, &Ztls_::opensslAes128gcm);
    ZuTestCall(serialAndVector, &Ztls_::fusionAes256gcm, &Ztls_::opensslAes256gcm);
  }
#endif
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(reservationFailure);
  ZuTestCall(geometryAndLifetime);
  ZuTestCall(sequencingAndPublishFailure);
  ZuTestCall(sharedGeometry);
  ZuTestCall(recordBackends);
}

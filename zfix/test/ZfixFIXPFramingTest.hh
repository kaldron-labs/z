//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZfixFIXPFramingTest_HH
#define ZfixFIXPFramingTest_HH

#include "ZfixTestAllocator.hh"

#include <zof/ZuTestUtil.hh>
#include <zof/ZfixRxFramer.hh>

namespace ZfixFIXPFramingTest {

using namespace ZuTestUtil;
using namespace ZuFieldProp;
using namespace ZfixSBE;

#pragma pack(push, 1)
struct ExclusiveHeader {
  using Props = ZfProps<SBE::PrefixLength<10>>;
  friend Props ZfStruct_Props(ExclusiveHeader *);

  ZuBigEndian<uint64_t>		length;
  ZuBigEndian<uint16_t>		encoding;
  ZuLittleEndian<uint16_t>	blockLength;
  ZuLittleEndian<uint16_t>	templateID;
  ZuLittleEndian<uint16_t>	schemaID;
  ZuLittleEndian<uint16_t>	version;
};
#pragma pack(pop)

ZfStruct(, (ExclusiveHeader, SBE),
  (length, (SBE::ExcLength, SBE::ByteOrder<ByteOrder::Big>, SBE::Encoding<uint64_t>), UDT),
  (encoding, (SBE::EncodingID<42>, SBE::ByteOrder<ByteOrder::Big>,
    SBE::Encoding<uint16_t>), UDT),
  (blockLength, (SBE::HeaderField<HeaderMember::BlockLength>, SBE::Encoding<uint16_t>), UDT),
  (templateID, (SBE::HeaderField<HeaderMember::TemplateID>, SBE::Encoding<uint16_t>), UDT),
  (schemaID, (SBE::HeaderField<HeaderMember::SchemaID>, SBE::Encoding<uint16_t>), UDT),
  (version, (SBE::HeaderField<HeaderMember::Version>, SBE::Encoding<uint16_t>), UDT));

struct Fixed {
  uint16_t	value = 0;
};
ZfStruct(, (Fixed, SBE), (value,, UInt16));
using FixedMessage = MT<Fixed, 7, 42>;

struct Wider {
  uint32_t	value = 0;
};
ZfStruct(, (Wider, SBE), (value,, UInt32));
using WiderMessage = MT<Wider, 7, 43>;

struct Dynamic {
  uint16_t	value = 0;
  ZuBSpan	text;
};
ZfStruct(, (Dynamic, SBE),
  (value,, UInt16),
  (text, (SBE::VarData<uint8_t>), Bytes));
using DynamicMessage = MT<Dynamic, 7, 44>;

struct Leaf { ZuBSpan payload; };
ZfStruct(, (Leaf, SBE), (payload, (SBE::VarData<uint8_t>), Bytes));

struct Grouped { ZtArray<Leaf> entries; };
ZfStruct(, (Grouped, SBE), (entries, (SBE::Group<Leaf>), UDTVec));
using GroupedMessage = MT<Grouped, 7, 45>;

using Bare = StreamFrame<Header4>;
using Inclusive = StreamFrame<SOFH>;
using Exclusive = StreamFrame<ExclusiveHeader>;

static_assert(Bare::compatibleCatalog<MTList<FixedMessage, WiderMessage>>());
static_assert(!Bare::compatibleCatalog<MTList<FixedMessage, DynamicMessage>>());
static_assert(Inclusive::compatibleCatalog<MTList<FixedMessage, DynamicMessage>>());
static_assert(Exclusive::compatible<DynamicMessage>());

static constexpr uint8_t Payload[] = {'A', 0, 'B'};
static constexpr uint8_t SBEWire[] = {
  2, 0, 44, 0, 7, 0, 0, 0, 0x34, 0x12, 3, 'A', 0, 'B'
};
static constexpr uint8_t SOFHWire[] = {
  0, 0, 0, 20, 0xeb, 0x50, 2, 0, 44, 0, 7, 0, 0, 0, 0x34, 0x12, 3, 'A', 0, 'B'
};
static constexpr uint8_t ExclusiveWire[] = {
  0, 0, 0, 0, 0, 0, 0, 14, 0, 42,
  2, 0, 44, 0, 7, 0, 0, 0, 0x34, 0x12, 3, 'A', 0, 'B'
};

using Queue = ZiRxQueue;
using Stream = ZiRxStream<Queue>;
using BufferAllocator = Zi::IOBufBuiltinAllocator<
  Zi::IOBufType::App, Queue::Node, ZiIOBuf_DefltSize>;

static auto alloc() { return ZfixTest::Allocator<BufferAllocator>::get()->allocBuf(); }

static void push(Stream &stream, ZuBSpan bytes) {
  if (!bytes) return;
  auto buf = alloc();
  buf->append(bytes);
  stream.push(ZuMv(buf));
}

static void wireLengths()
{
  ZuTestScope(wireLengths);
  Dynamic message{0x1234, Payload};
  auto measured = encodedSize<DynamicMessage>(message);
  auto inclusiveSize = Inclusive::size<DynamicMessage>(message);
  auto exclusiveSize = Exclusive::size<DynamicMessage>(message);
  ZuCheck(measured && measured.extent == sizeof(SBEWire));
  ZuCheck(inclusiveSize && inclusiveSize.extent == sizeof(SOFHWire));
  ZuCheck(exclusiveSize && exclusiveSize.extent == sizeof(ExclusiveWire));

  alignas(8) uint8_t storage[sizeof(ExclusiveWire) + 1];
  ZuSpan<uint8_t> output{storage + 1, sizeof(ExclusiveWire)};
  auto inclusive = Inclusive::save<DynamicMessage>(output, message);
  ZuCheck(inclusive && inclusive.extent == sizeof(SOFHWire) &&
    ZuBSpan(output.data(), inclusive.extent) == ZuBSpan(SOFHWire));
  FrameInfo info;
  auto parsed = Inclusive::inspect(output, sizeof(SOFHWire), info);
  ZuCheck(parsed && info.length == sizeof(SOFHWire) && info.header.blockLength == 2 &&
    info.header.schemaID == 7 && info.header.templateID == 44);
  auto exclusive = Exclusive::save<DynamicMessage>(output, message);
  ZuCheck(exclusive && exclusive.extent == sizeof(ExclusiveWire) &&
    ZuBSpan(output.data(), exclusive.extent) == ZuBSpan(ExclusiveWire));
  parsed = Exclusive::inspect(output, sizeof(ExclusiveWire), info);
  ZuCheck(parsed && info.length == sizeof(ExclusiveWire) &&
    Exclusive::bare(output) == ZuBSpan(SBEWire));
  Dynamic loaded;
  ZuCheck(load<DynamicMessage>(Exclusive::bare(output), loaded) &&
    loaded.value == message.value && loaded.text == ZuBSpan(Payload));
  unsigned callbacks = 0;
  auto visit = [&callbacks]<typename Entry>(View<Entry>) { ++callbacks; };
  auto dispatched = Exclusive::dispatch<MTList<DynamicMessage>>(output, info, visit);
  ZuCheck(dispatched && dispatched.extent == exclusive.extent && callbacks == 1);

  auto shortWrite = Exclusive::save<DynamicMessage>(
    {output.data(), output.length() - 1}, message);
  ZuCheck(shortWrite.status == Status::Capacity && shortWrite.offset == output.length() - 1);
}

static void measureGroups()
{
  ZuTestScope(measureGroups);
  Grouped grouped;
  grouped.entries.push(Leaf{Payload});
  grouped.entries.push(Leaf{});
  auto bare = encodedSize<GroupedMessage>(grouped);
  auto framed = Inclusive::size<GroupedMessage>(grouped);
  ZuCheck(bare && bare.extent == 17 && framed && framed.extent == 23);
  uint8_t bytes[23];
  auto result = Inclusive::save<GroupedMessage>(bytes, grouped);
  ZuCheck(result && result.extent == framed.extent &&
    verify<GroupedMessage>(Inclusive::bare(bytes)).extent == bare.extent);
  auto deleted = encodedSize<GroupedMessage, ZuFacet::SBE, ZfFieldFilter::Del>(grouped);
  ZuCheck(deleted && deleted.extent == 12); // The zero-count dimensions remain.
}

static void splitsAndSuffix()
{
  ZuTestScope(splitsAndSuffix);
  for (unsigned split = 0; split < sizeof(SOFHWire); ++split) {
    Stream stream;
    Zfix::SBERxFramer<Inclusive> framer;
    push(stream, {SOFHWire, split});
    FrameInfo info;
    ZuCheck(framer.inspect_(stream, info) == 0 && stream.length() == split);
    auto tail = alloc();
    tail->append(ZuBSpan{SOFHWire + split, sizeof(SOFHWire) - split});
    tail->append(ZuBSpan(SOFHWire));
    stream.push(ZuMv(tail));

    ZuCheck(framer.inspect_(stream, info) == 1 && info.length == sizeof(SOFHWire) &&
      stream.length() == 2 * sizeof(SOFHWire));
    ZmRef<ZiIOBuf> first, second;
    ZuCheck(framer.next_(stream, alloc, first, &info) == 1 &&
      first && info.header.templateID == DynamicMessage::TemplateID &&
      first->cspan() == ZuBSpan(SOFHWire));
    ZuCheck(framer.next_(stream, alloc, second) == 1 && !stream && second &&
      second->cspan() == ZuBSpan(SOFHWire));
  }

  Stream stream;
  Zfix::SBERxFramer<Inclusive> framer;
  auto storage = alloc();
  storage->append(ZuBSpan(SOFHWire));
  storage->append(ZuBSpan(SOFHWire));
  auto data = storage->data();
  stream.push(ZuMv(storage));
  unsigned copies = 0;
  auto copy = [&copies] { ++copies; return alloc(); };
  auto slice = [](Queue::Node *source, uint8_t *p, unsigned n) -> ZmRef<Queue::Node> {
    auto heap = source->allocator();
    if (auto view = dynamic_cast<Zi::RxSlice<Queue::Node> *>(source)) heap = view->slice.heap;
    return new Zi::RxSlice<Queue::Node>{source, p, n, heap};
  };
  ZmRef<ZiIOBuf> first, second;
  ZuCheck(framer.nextShared_(stream, copy, slice, first) == 1 && first &&
    first->data() == data);
  ZuCheck(framer.nextShared_(stream, copy, slice, second) == 1 && second &&
    second->data() == data + sizeof(SOFHWire) && !copies && !stream);
  stream.clean();
  ZuCheck(first && first->cspan() == second->cspan());
}

static void fixedOnly()
{
  ZuTestScope(fixedOnly);
  uint8_t storage[22];
  auto first = Bare::save<FixedMessage>(storage, Fixed{1});
  ZuCheck(first && first.extent == 10);
  auto second = Bare::save<WiderMessage>({storage + 10, 12}, Wider{2});
  ZuCheck(second && second.extent == 12);
  Stream stream;
  push(stream, storage);
  Zfix::SBERxFramer<Bare> framer;
  FrameInfo info;
  ZmRef<ZiIOBuf> bytes;
  ZuCheck(framer.next_(stream, alloc, bytes, &info) == 1 &&
    info.length == 10 && info.header.blockLength == 2 && stream.length() == 12);
  ZuCheck(framer.next_(stream, alloc, bytes, &info) == 1 &&
    info.length == 12 && info.header.blockLength == 4 && !stream);
  ZuCheck(bytes && verify<WiderMessage>(Bare::bare(bytes->cspan())));
}

static void badHeader()
{
  ZuTestScope(badHeader);
  uint8_t storage[sizeof(ExclusiveWire)];
  FrameInfo info;
  memcpy(storage, SOFHWire, sizeof(SOFHWire));
  auto result = Inclusive::inspect({storage, 4}, sizeof(SOFHWire), info);
  ZuCheck(result.status == Status::Truncated && result.offset == 4);
  result = Inclusive::inspect(storage, sizeof(SOFHWire) - 1, info);
  ZuCheck(result.status == Status::FrameLength && result.offset == 0);
  storage[3] = 15; // Below the complete header plus acting fixed block.
  result = Inclusive::inspect(storage, sizeof(SOFHWire), info);
  ZuCheck(result.status == Status::FrameLength && result.offset == 0);
  storage[3] = sizeof(SOFHWire);
  storage[4] = 0;
  result = Inclusive::inspect(storage, sizeof(SOFHWire), info);
  ZuCheck(result.status == Status::Encoding && result.offset == 4);

  Zfix::SBERxFramer<Inclusive> framer;
  Stream stream;
  push(stream, {storage, sizeof(SOFHWire)});
  ZmRef<ZiIOBuf> out;
  ZuCheck(framer.next_(stream, alloc, out) == -1 && !out &&
    framer.error_().status == Status::Encoding && stream.length() == sizeof(SOFHWire));
  stream.clean();
  push(stream, SOFHWire);
  ZuCheck(framer.next_(stream, alloc, out) == -1 && !out);
  framer.reset_();
  ZuCheck(framer.next_(stream, alloc, out) == 1 && !stream);

  memcpy(storage, SOFHWire, sizeof(SOFHWire));
  storage[3] = sizeof(SOFHWire) + 1;
  result = Inclusive::inspect(storage, sizeof(storage), info);
  ZuCheck(result && info.length == sizeof(SOFHWire) + 1);
  unsigned callbacks = 0;
  auto visit = [&callbacks]<typename Entry>(View<Entry>) { ++callbacks; };
  result = Inclusive::dispatch<MTList<DynamicMessage>>(
    {storage, info.length}, info, visit);
  ZuCheck(result.status == Status::FrameLength && result.offset == sizeof(SOFHWire) &&
    !callbacks);

  uint8_t fixedWithGroups[12]{};
  fixedWithGroups[8] = 1;
  result = StreamFrame<Header6>::inspect(fixedWithGroups, sizeof(fixedWithGroups), info);
  ZuCheck(result.status == Status::UnsupportedLayout && result.offset == 8);

  memcpy(storage, ExclusiveWire, sizeof(ExclusiveWire));
  memset(storage, 0xff, 8);
  result = Exclusive::inspect(storage, UINT64_MAX, info);
  ZuCheck(result.status == Status::FrameLength && result.offset == 0);
}

static void run()
{
  ZuTestScope(fixpFraming);
  ZuTestCall(wireLengths);
  ZuTestCall(measureGroups);
  ZuTestCall(splitsAndSuffix);
  ZuTestCall(fixedOnly);
  ZuTestCall(badHeader);
}

} // ZfixFIXPFramingTest

#endif /* ZfixFIXPFramingTest_HH */

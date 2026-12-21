//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <stdlib.h>

#include <zof/ZuTestUtil.hh>


#include <zof/ZtArray.hh>

#include <zof/ZiMultiplex.hh>
#include <zof/ZiTxStream.hh>

using namespace ZuTestUtil;

namespace ZiTxStreamTest_ {

struct BigPrint_Print;
struct BigPrint {
  unsigned n;
  friend struct BigPrint_Print;
  friend BigPrint_Print ZuPrintType(BigPrint *);
};
struct BigPrint_Print : public ZuPrintBuffer {
  static unsigned length(const BigPrint &v) { return v.n; }
  static unsigned print(char *buf, unsigned n, const BigPrint &) {
    for (unsigned i = 0; i < n; ++i) buf[i] = 'X';
    return n;
  }
};
BigPrint_Print ZuPrintType(BigPrint *);

struct StreamHarness {
  struct Sent {
    ZmRef<ZiIOBuf>	buf;
    unsigned		length = 0;
    unsigned		skip = 0;
    Zi::SendFlags::T	flags = 0;
  };
  using SentBufs =
    ZtArray<Sent, ZtArrayHeapID<"ZiTxStreamTest.Sent">>;

  Zi::IOBufBuiltinAllocator<Zi::IOBufType::App, ZiIOBuf, 64, ZiIOBuf_DefltAlign, ZiIOBuf_HeapID,
      256> storage;
  Zi::IOBufAllocator *allocator = &storage;
  SentBufs		sent;
  unsigned		allocCount = 0;
  bool			sendOK = true;
  unsigned		rejectAt = 0;

  ZmRef<ZiIOBuf> alloc(unsigned headRoom) {
    // Model lower-layer admission rejection, not Z heap allocation failure.
    if (++allocCount == rejectAt) return nullptr;
    ZmRef<ZiIOBuf> buf = allocator->allocBuf();
    buf->skip += headRoom;
    buf->length = 0;
    return buf;
  }

  bool send(ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
    sent.push(Sent{
      .buf = buf,
      .length = buf ? buf->length : 0,
      .skip = buf ? buf->skip : 0,
      .flags = flags
    });
    return sendOK;
  }
};

struct TestTxStream : public ZiVTxStream {
  TestTxStream(
    StreamHarness &h,
    unsigned maxSize, unsigned headRoom, unsigned tailRoom)
  :
    ZiVTxStream{
      maxSize, headRoom, tailRoom,
      {&h, ZmFnPtr<&StreamHarness::alloc>{}},
      {&h, ZmFnPtr<&StreamHarness::send>{}}}
  {
  }
};

void testWhole()
{
  ZuTestScope(testWhole);
  StreamHarness h;
  unsigned commits = 0;
  auto open = [&h, &commits] {
    return ZiVTxStream{4, 0, 0,
      {&h, ZmFnPtr<&StreamHarness::alloc>{}},
      [&commits](ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
	if (buf && (flags & Zi::SendFlags::Flush())) ++commits;
	return true;
      }, true};
  };
  auto stream = open();
  stream << "abcde" << BigPrint{5};
  ZuCheck(stream.failed() && !stream.flush() && !commits);
  auto other = open();
  other << "abcde";
  other = open();
  ZuCheck(!commits);
  other << "moved";
  auto moved = ZuMv(other);
  ZuCheck(moved.flush() && commits == 1);
}

void testCapturedSend()
{
  ZuTestScope(testCapturedSend);

  StreamHarness h;
  unsigned finishes = 0;
  {
    ZiVTxStream stream{
      12, 2, 1,
      {&h, ZmFnPtr<&StreamHarness::alloc>{}},
      [&h, &finishes](ZmRef<ZiIOBuf> buf, Zi::SendFlags::T flags) {
	if (flags & Zi::SendFlags::Finish()) ++finishes;
	return h.send(ZuMv(buf), flags);
      }};
    stream << "last";
    ZiVTxStream moved{ZuMv(stream)};
    ZuCheck(moved.flush(true));
  }
  ZuCheck(finishes == 1 && h.sent.length() == 1);
  ZuCheck(h.sent[0].buf->cspan() == "last");
  ZuCheck(h.sent[0].flags == (Zi::SendFlags::Flush() | Zi::SendFlags::Finish()));
}

void testSplitAndFlush()
{
  ZuTestScope(testSplitAndFlush);

  StreamHarness h;
  TestTxStream stream{h, 12, 2, 1};

  char payload[20];
  for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = 'a' + i;

  stream << ZuCSpan(payload, sizeof(payload));

  ZuCheck(h.allocCount == 3);
  ZuCheck(h.sent.length() == 2);
  ZuCheck(h.sent[0].length == 9);
  ZuCheck(h.sent[1].length == 9);
  ZuCheck(h.sent[0].skip == 2);
  ZuCheck(h.sent[1].skip == 2);
  ZuCheck(h.sent[0].flags == 0);
  ZuCheck(h.sent[1].flags == 0);

  stream << Zi::flush();

  ZuCheck(h.allocCount == 3);
  ZuCheck(h.sent.length() == 3);
  ZuCheck(h.sent[2].length == 2);
  ZuCheck(h.sent[2].skip == 2);
  ZuCheck(h.sent[2].flags == Zi::SendFlags::Flush());
}

void testAdoptedBuffers()
{
  ZuTestScope(testAdoptedBuffers);
  StreamHarness direct;
  TestTxStream same{direct, 12, 2, 1};
  ZmRef<ZiIOBuf> small = direct.allocator->allocBuf();
  small->skip = 3;
  small->append(ZuBSpan{"small"});
  same << small;
  ZuCheck(same.flush() && direct.sent.length() == 1);
  ZuCheck(direct.sent[0].buf.ptr() == small.ptr() && direct.sent[0].skip == 3);
  ZuCheck(!direct.allocCount);

  StreamHarness split;
  TestTxStream frames{split, 12, 2, 1};
  ZmRef<ZiIOBuf> large = split.allocator->allocBuf();
  large->skip = 7;
  large->append(ZuBSpan{"abcdefghijklmnopqrst"});
  frames << large;
  ZuCheck(frames.flush() && split.sent.length() == 3);
  ZtString<> joined;
  for (const auto &sent : split.sent) {
    ZuCheck(sent.length <= 9 && sent.skip >= 2 && sent.buf->avail() >= 1);
    joined << sent.buf->cspan();
  }
  ZuCheck(joined == "abcdefghijklmnopqrst" && large->skip == 7 && large->length == 20);

  StreamHarness geometry;
  TestTxStream adjusted{geometry, 12, 2, 1};
  ZmRef<ZiIOBuf> noRoom = geometry.allocator->allocBuf();
  noRoom->append(ZuBSpan{"space"});
  noRoom->size = noRoom->length; // readable storage has no head or tail space
  adjusted << noRoom;
  ZuCheck(adjusted.flush() && geometry.sent.length() == 1);
  ZuCheck(geometry.sent[0].buf.ptr() != noRoom.ptr() && geometry.sent[0].skip == 2);
  ZuCheck(geometry.sent[0].buf->cspan() == "space");

  StreamHarness refused;
  refused.rejectAt = 2;
  TestTxStream rejected{refused, 12, 2, 1};
  rejected << large;
  ZuCheck(rejected.failed() && !rejected.flush() && refused.sent.length() == 1);
  ZuCheck(refused.sent[0].buf->cspan() == "abcdefghi");
}

void testPrimitiveAppend()
{
  ZuTestScope(testPrimitiveAppend);

  StreamHarness h;
  TestTxStream stream{h, 10, 1, 1};

  stream << 'A' << 'B' << 'C';
  ZuCheck(!h.sent);

  stream << Zi::flush();
  ZuCheck(h.sent.length() == 1);
  ZuCheck(h.sent[0].length == 3);
  ZuCheck(h.sent[0].skip == 1);
  ZuCheck(h.sent[0].flags == Zi::SendFlags::Flush());
}

void testRealPrimitiveFormatting()
{
  ZuTestScope(testRealPrimitiveFormatting);

  StreamHarness h;
  TestTxStream stream{h, 64, 1, 1};

  stream << uint64_t(1234567890123456789ULL) << ' ' << int64_t(-42) <<
    ' ' << unsigned(17) << Zi::flush();

  ZuCheck(h.sent.length() == 1);
  ZuCheck(h.sent[0].flags == Zi::SendFlags::Flush());
  ZuCheck(h.sent[0].length == 26);
  ZuCSpan sent = h.sent[0].buf->cspan();
  ZuCheck(sent == "1234567890123456789 -42 17");
}

void testFlushElidesEmptyBuffer()
{
  ZuTestScope(testFlushElidesEmptyBuffer);

  StreamHarness h;
  TestTxStream stream{h, 10, 1, 1};

  ZuCheck(h.allocCount == 0);
  ZuCheck(!h.sent);

  stream << Zi::flush();
  ZuCheck(h.allocCount == 0);
  ZuCheck(!h.sent);

  stream << 'Z' << Zi::flush();
  ZuCheck(h.allocCount == 1);
  ZuCheck(h.sent.length() == 1);
  ZuCheck(h.sent[0].length == 1);
  ZuCheck(h.sent[0].skip == 1);
  ZuCheck(h.sent[0].flags == Zi::SendFlags::Flush());

  stream << Zi::flush();
  ZuCheck(h.allocCount == 1);
  ZuCheck(h.sent.length() == 1);
}

struct Delegate {
  unsigned *calls;
  template <typename S> void print(S &s) const {
    ++*calls;
    s << "abcdefghijklmnopqrst";
  }
  friend ZuPrintFn ZuPrintType(Delegate *);
};

void testOversizePrintableFails()
{
  ZuTestScope(testOversizePrintableFails);

  StreamHarness h;
  TestTxStream empty{h, 12, 2, 1};
  empty << BigPrint{32};
  ZuCheck(empty.failed());
  ZuCheck(!empty.flush());
  ZuCheck(!h.allocCount && !h.sent);

  {
    TestTxStream prefix{h, 12, 2, 1};
    prefix << "abc" << BigPrint{32} << "ignored";
    ZuCheck(prefix.failed());
    ZuCheck(!h.sent);
    ZuCheck(!prefix.flush());
    ZuCheck(h.sent.length() == 1);
    ZuCheck(h.sent[0].buf->cspan() == "abc");
    ZuCheck(h.sent[0].flags == Zi::SendFlags::Flush());
    ZuCheck(!prefix.flush());
  }
  ZuCheck(h.sent.length() == 1);

  StreamHarness d;
  {
    TestTxStream prefix{d, 12, 2, 1};
    prefix << "prefix" << BigPrint{32};
  }
  ZuCheck(!d.sent);
}

void testDelegateAndAdmission()
{
  ZuTestScope(testDelegateAndAdmission);

  StreamHarness h;
  unsigned calls = 0;
  TestTxStream stream{h, 12, 2, 1};
  stream << Delegate{&calls};
  ZuCheck(stream.flush());
  ZuCheck(calls == 1 && h.sent.length() == 3);
  ZuCheck(h.sent[0].length == 9 && h.sent[1].length == 9);
  ZuCheck(h.sent[2].length == 2);

  StreamHarness initial;
  initial.rejectAt = 1;
  TestTxStream noBuf{initial, 12, 2, 1};
  noBuf << "a" << Delegate{&calls};
  ZuCheck(noBuf.failed() && !noBuf.flush());
  ZuCheck(initial.allocCount == 1 && !initial.sent);
  ZuCheck(calls == 1);

  StreamHarness rollover;
  rollover.rejectAt = 2;
  TestTxStream noNext{rollover, 12, 2, 1};
  noNext << Delegate{&calls} << "ignored";
  ZuCheck(noNext.failed() && !noNext.flush());
  ZuCheck(rollover.allocCount == 2 && rollover.sent.length() == 1);
  ZuCheck(rollover.sent[0].buf->cspan() == "abcdefghi");
}

void testMoveFailure()
{
  ZuTestScope(testMoveFailure);

  StreamHarness src, dest;
  TestTxStream from{src, 12, 2, 1};
  TestTxStream to{dest, 12, 2, 1};
  from << "source";
  to << "dest";
  dest.sendOK = false;
  to = ZuMv(from);
  ZuCheck(to.failed());
  ZuCheck(!to.flush());
  ZuCheck(!from.failed() && from.flush());
  ZuCheck(dest.sent.length() == 1 && !src.sent);

  StreamHarness h;
  TestTxStream prefix{h, 12, 2, 1};
  prefix << "abc" << BigPrint{32};
  TestTxStream moved{ZuMv(prefix)};
  ZuCheck(moved.failed() && !prefix.failed());
  ZuCheck(!moved.flush());
  ZuCheck(h.sent.length() == 1 && h.sent[0].buf->cspan() == "abc");
}

void testDiscardOnDestruction()
{
  ZuTestScope(testDiscardOnDestruction);

  StreamHarness h;
  {
    TestTxStream stream{h, 6, 1, 1};
    stream << "abcd";
    ZuCheck(!h.sent);
  }
  ZuCheck(!h.sent);
}

void testMove()
{
  ZuTestScope(testMove);

  StreamHarness h1;
  {
    TestTxStream stream1{h1, 16, 1, 1};
    stream1 << "one";
    TestTxStream stream2{ZuMv(stream1)};
    ZuCheck(!h1.sent);
    ZuCheck(stream2.flush());
  }
  ZuCheck(h1.sent.length() == 1);
  ZuCheck(h1.sent[0].flags == Zi::SendFlags::Flush());
  ZuCheck(h1.sent[0].buf->cspan() == "one");

  StreamHarness h2, h3;
  {
    TestTxStream stream2{h2, 16, 1, 1};
    TestTxStream stream3{h3, 16, 1, 1};
    stream2 << "two";
    stream3 << "three";
    stream3 = ZuMv(stream2);
    ZuCheck(h3.sent.length() == 1);
    ZuCheck(h3.sent[0].flags == Zi::SendFlags::Flush());
    ZuCheck(h3.sent[0].buf->cspan() == "three");
    ZuCheck(stream3.flush());
  }
  ZuCheck(h2.sent.length() == 1);
  ZuCheck(h2.sent[0].flags == Zi::SendFlags::Flush());
  ZuCheck(h2.sent[0].buf->cspan() == "two");
}

void testFailureState()
{
  ZuTestScope(testFailureState);

  StreamHarness h;
  h.sendOK = false;
  TestTxStream stream{h, 6, 1, 1};

  stream << "abcdefgh";
  ZuCheck(stream.failed());
  ZuCheck(!stream);
  ZuCheck(h.allocCount == 1);
  ZuCheck(h.sent.length() == 1);
  ZuCheck(h.sent[0].length == 4);
  ZuCheck(h.sent[0].flags == 0);

  stream << "ignored" << Zi::flush();
  ZuCheck(h.allocCount == 1);
  ZuCheck(h.sent.length() == 1);

  StreamHarness flushHarness;
  flushHarness.sendOK = false;
  TestTxStream flushStream{flushHarness, 16, 1, 1};
  flushStream << "flush" << Zi::flush();
  ZuCheck(flushStream.failed());
  ZuCheck(flushHarness.sent.length() == 1);
  ZuCheck(flushHarness.sent[0].flags == Zi::SendFlags::Flush());
}

template <typename Lower>
struct TestLayer : public ZiTxLayer<TestLayer<Lower>, Lower> {
  using Base = ZiTxLayer<TestLayer<Lower>, Lower>;

  using Finals = ZtArray<bool, ZtArrayHeapID<"ZiTxStreamTest.Finals">>;
  Finals	finals;
  unsigned	reserve = 0, actual = 0;
  bool		valid = true, prepareOK = true;

  TestLayer(
      Lower &lower, unsigned reserve_, unsigned actual_, unsigned tail_) :
    Base{lower, reserve_, tail_}, reserve{reserve_}, actual{actual_} { }

  ~TestLayer() { this->flush(); }

  bool prepareBuf_(ZiIOBuf *buf, bool final) {
    if (!prepareOK) return false;
    valid &= buf->skip >= reserve;
    finals.push(final);
    if (actual) {
      buf->rewind(actual);
      memset(buf->data(), int('0' + actual), actual);
    }
    return true;
  }
};

void testLayerComposition()
{
  ZuTestScope(testLayerComposition);

  StreamHarness h;
  TestTxStream native{h, 32, 2, 3};
  TestLayer inner{native, 4, 2, 2};
  TestLayer outer{inner, 5, 1, 1};

  ZuCheck(outer.headRoom() == 11);
  ZuCheck(outer.tailRoom() == 6);
  outer << "payload" << Zi::flush();

  ZuCheck(h.allocCount == 1);
  ZuCheck(h.sent.length() == 1);
  ZuCheck(h.sent[0].flags == Zi::SendFlags::Flush());
  ZuCheck(h.sent[0].skip == 8);
  ZuCheck(h.sent[0].length == 10);
  ZuCheck(inner.finals.length() == 1 && inner.finals[0]);
  ZuCheck(outer.finals.length() == 1 && outer.finals[0]);
  ZuCheck(inner.valid && outer.valid);
  ZuCheck(h.sent[0].buf->cspan() == "221payload");
  outer << "last" << Zi::finish();
  ZuCheck(h.sent.length() == 2 && h.sent[1].buf->cspan() == "221last" &&
    h.sent[1].flags == (Zi::SendFlags::Flush() | Zi::SendFlags::Finish()));

  StreamHarness empty;
  {
    TestTxStream stream{empty, 32, 0, 0};
    stream << Zi::finish();
  }
  ZuCheck(empty.sent.length() == 1 && !empty.sent[0].buf &&
    empty.sent[0].flags == (Zi::SendFlags::Flush() | Zi::SendFlags::Finish()) &&
    !empty.allocCount);
}


void testLayerFailure()
{
  ZuTestScope(testLayerFailure);

  StreamHarness h;
  TestTxStream native{h, 32, 2, 3};
  TestLayer inner{native, 4, 2, 2};
  TestLayer outer{inner, 5, 1, 1};
  inner.prepareOK = false;
  outer << "payload";
  ZuCheck(!outer.flush());
  ZuCheck(outer.failed() && inner.failed());
  ZuCheck(!native.failed() && !h.sent);
  outer << "ignored";
  ZuCheck(!outer.flush() && h.allocCount == 1);

  StreamHarness reject;
  reject.sendOK = false;
  TestTxStream below{reject, 32, 2, 3};
  TestLayer above{below, 4, 2, 2};
  above << "payload";
  ZuCheck(!above.flush());
  ZuCheck(above.failed() && below.failed());
  ZuCheck(reject.sent.length() == 1);
}

} // namespace ZiTxStreamTest_

int main(int argc, char **argv)
{
  using namespace ZiTxStreamTest_;

  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testCapturedSend);
  ZuTestCall(testWhole);
  ZuTestCall(testSplitAndFlush);
  ZuTestCall(testAdoptedBuffers);
  ZuTestCall(testPrimitiveAppend);
  ZuTestCall(testRealPrimitiveFormatting);
  ZuTestCall(testFlushElidesEmptyBuffer);
  ZuTestCall(testOversizePrintableFails);
  ZuTestCall(testDelegateAndAdmission);
  ZuTestCall(testMoveFailure);
  ZuTestCall(testLayerFailure);
  ZuTestCall(testDiscardOnDestruction);
  ZuTestCall(testMove);
  ZuTestCall(testFailureState);
  ZuTestCall(testLayerComposition);
  return 0;
}

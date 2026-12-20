//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "zdfarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

static bool fallback(const char *path)
{
  ZiFile input{Zi::Path{path}, ZiFile::ReadOnly | ZiFile::GC};
  auto size = input.size();
  if (!input || size <= 0 || size > UINT_MAX) return false;
  Bytes bytes;
  bytes.length(size);
  if (input.read(bytes.data(), size) != size) return false;
  auto aligned = Buffer::copy(bytes);
  bool checked = false;
  StreamReader reader{{}, [&checked](const BatchView &batch) {
    auto cols = batch.columns();
    checked = batch.rows() == 1 && cols[0].borrowed() && cols[0].values<int32_t>()[0] == 7;
  }, {}};
  return ok(reader.feed(Buffer{aligned.bytes()})) && ok(reader.finish()) && checked;
}

int main(int argc, char **argv)
{
  if (argc == 3 && !strcmp(argv[1], "fallback")) return fallback(argv[2]) ? 0 : 1;
  parse(argc, argv);
  ZuTestMain();

  Bytes payload;
  payload.length(8192);
  memset(payload.data(), 'v', payload.length());
  FieldMeta field[] = {{"text", ZfFieldTC::StringVec}};
  ZuCSpan text[] = {{reinterpret_cast<const char *>(payload.data()), payload.length()}};
  auto input = batch(1, column(text));
  auto options = plugins();
  options.worker = new CodecWorker{options.lz4, options.zstd};
  ZuCHECK(options.lz4 && options.zstd);

  int32_t repeated[1024] = {};
  auto numbers = batch(1024, column(repeated));
  FieldMeta number[] = {{"price", ZfFieldTC::Int32Vec}};

  StreamWriter absent{collect(payload)};
  ZuCHECK(absent.open(*input, {field}, Compression::Lz4, {}).is<ZeException>());
  {
    ZuTestRT(roundTrip);
    for (int codec = Compression::Plain; codec <= Compression::Zstd; ++codec) {
      Bytes image;
      StreamWriter writer{collect(image), options};
      ZuCheckRT(ok(writer.open(*input, {field}, codec, {})));
      ZuCheckRT(ok(writer.write(input, {})));
      ZuCheckRT(ok(writer.finish({})));

      auto aligned = Buffer::copy(image);
      bool offsetsMoved = false, payloadMoved = false;
      BatchView saved;
      StreamReader reader{{}, [&offsetsMoved, &payloadMoved, &saved](const BatchView &batch) {
	auto cols = batch.columns();
	const auto &col = cols[0];
	auto offsets = col.values().data();
	auto payload = col.payload().data();
	saved = take(batch.own());
	offsetsMoved = offsets != saved.columns()[0].values().data();
	payloadMoved = payload == saved.columns()[0].payload().data();
      }, {}, options};
      ZuCheckRT(ok(reader.feed(Buffer{aligned.bytes()})));
      ZuCheckRT(saved.rows() == 1 && saved.columns()[0].bytes(0) == ZuBSpan{payload});
      ZuCheckRT(offsetsMoved && payloadMoved == (codec != Compression::Plain),
	log_("codec ", codec, " offsets detached ", offsetsMoved,
	  " payload retained ", payloadMoved));

      Bytes compressed;
      StreamWriter fixedWriter{collect(compressed), options};
      ZuCheckRT(ok(fixedWriter.open(*numbers, {number}, codec, {})) &&
	ok(fixedWriter.write(numbers, {})) && ok(fixedWriter.finish({})));
      auto alignedFixed = Buffer::copy(compressed);
      Batch adopted;
      probe() = {};
      StreamReader fixedReader{{}, [&adopted](Batch value) { adopted = ZuMv(value); },
	{}, options};
      ZuCheckRT(ok(fixedReader.feed(Buffer{alignedFixed.bytes()})) &&
	adopted && adopted->rows == 1024);
      if (adopted && instrumented) {
	auto addr = uintptr_t(values<int32_t>(adopted, 0).data());
	ZuCheckRT(codec == Compression::Plain ?
	  probe().copied == sizeof(repeated) && !probe().adopted :
	  !probe().copied && probe().adopted == addr);
      }

      ZtCArray<ZtArrayHeapID<"ZdfArrow.Test.Retained">> copied;
      Batch retained;
      StreamReader own{{}, [&copied, &retained](Batch value) {
	value->columns[0]->retain(copied);
	retained = ZuMv(value);
      }, {}, options};
      ZuCheckRT(ok(own.feed(Buffer{image})));
      memset(image.data(), 0, image.length());
      ZuCheckRT(retained && values<ZuCSpan>(retained, 0)[0] == text[0]);
    }
  }

  // Only fallback buffers are stored. The child imports them before loading any codec.
  auto path = ZtString<ZtStringHeapID<"ZdfArrow.Test">>{}
    << "zdf_arrow-fallback-" << Zm::getPID();
  ZuGuard cleanup{[&path] { ZiFile::remove(Zi::Path{path}); }};
  FieldMeta integer[] = {{"n", ZfFieldTC::Int32Vec}};
  int32_t value[] = {7};
  auto fixed = batch(1, column(value));
  Bytes image;
  StreamWriter fallbackWriter{collect(image), options};
  ZuCHECK(ok(fallbackWriter.open(*fixed, {integer}, Compression::Zstd, {})));
  ZuCHECK(ok(fallbackWriter.write(fixed, {})));
  ZuCHECK(ok(fallbackWriter.finish({})));
  {
    ZiFile output{Zi::Path{path}, ZiFile::Write | ZiFile::GC};
    ZuCHECK(output && output.write(image.data(), image.length()) == Zi::OK);
  }
  ZuCHECK(launch(argv[0], "fallback", path.data()));

}

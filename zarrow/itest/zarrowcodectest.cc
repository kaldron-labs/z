//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "zarrowtest.hh"

using namespace ZuTestUtil;
using namespace ZarrowTest;

static bool fallback(const char *path)
{
  ZiFile input{Zi::Path{path}, ZiFile::ReadOnly | ZiFile::GC};
  auto size = input.size();
  if (!input || size <= 0 || size > UINT_MAX) return false;
  Bytes bytes;
  bytes.length(size);
  if (input.read(bytes.data(), size) != size) return false;
  bool checked = false;
  StreamReader reader{{}, [&checked](RecordBatch batch) {
    auto cols = batch.columns();
    checked = batch.rows() == 1 && cols[0].borrowed() && cols[0].values<int32_t>()[0] == 7;
  }, {}};
  return ok(reader.feed(Buffer{bytes})) && ok(reader.finish()) && checked;
}

int main(int argc, char **argv)
{
  if (argc == 3 && !strcmp(argv[1], "fallback")) return fallback(argv[2]) ? 0 : 1;
  parse(argc, argv);
  ZuTestMain();

  Bytes payload;
  payload.length(8192);
  memset(payload.data(), 'v', payload.length());
  Field field{"text", ZfFieldTC::String};
  auto schema = take(Schema::make({&field, 1}));
  auto options = plugins();
  options.worker = new CodecWorker{options.lz4, options.zstd};
  ZuCHECK(options.lz4 && options.zstd);

  StreamWriter absent{collect(payload)};
  ZuCHECK(absent.open(schema, Compression::Lz4, {}).is<ZeException>());
  {
    ZuTestRT(roundTrip);
    for (int codec = Compression::Plain; codec <= Compression::Zstd; ++codec) {
      Bytes image;
      StreamWriter writer{collect(image), options};
      ZuCheckRT(ok(writer.open(schema, codec, {})));
      ZuCSpan value{reinterpret_cast<const char *>(payload.data()), payload.length()};
      Columns columns;
      columns.push(take(Array::copy(ZuSpan<const ZuCSpan>{&value, 1})));
      ZuCheckRT(ok(writer.write(take(RecordBatch::make(schema, 1, ZuMv(columns))), {})));
      ZuCheckRT(ok(writer.finish({})));

      bool offsetsMoved = false, payloadMoved = false;
      RecordBatch saved;
      StreamReader reader{{}, [&offsetsMoved, &payloadMoved, &saved](RecordBatch batch) {
	auto cols = batch.columns();
	const auto &col = cols[0];
	auto offsets = col.values().data();
	auto payload = col.payload().data();
	batch.own();
	offsetsMoved = offsets != col.values().data();
	payloadMoved = payload == col.payload().data();
	saved = ZuMv(batch);
      }, {}, options};
      ZuCheckRT(ok(reader.feed(Buffer{image})));
      ZuCheckRT(saved.rows() == 1 && saved.columns()[0].bytes(0) == ZuBSpan{payload});
      ZuCheckRT(offsetsMoved && payloadMoved == (codec != Compression::Plain),
	log_("codec ", codec, " offsets detached ", offsetsMoved,
	  " payload retained ", payloadMoved));
    }
  }

  // Only fallback buffers are stored. The child imports them before loading any codec.
  auto path = ZtString<ZtStringHeapID<"Zarrow.Test">>{} << "zarrow-fallback-" << Zm::getPID();
  ZuGuard cleanup{[&path] { ZiFile::remove(Zi::Path{path}); }};
  Field integer{"n", ZfFieldTC::Int32};
  auto fixed = take(Schema::make({&integer, 1}));
  int32_t value[] = {7};
  Columns columns;
  columns.push(take(Array::fixed(ZfFieldTC::Int32, 1, Buffer::copy(raw(value)))));
  Bytes image;
  StreamWriter fallbackWriter{collect(image), options};
  ZuCHECK(ok(fallbackWriter.open(fixed, Compression::Zstd, {})));
  ZuCHECK(ok(fallbackWriter.write(take(RecordBatch::make(fixed, 1, ZuMv(columns))), {})));
  ZuCHECK(ok(fallbackWriter.finish({})));
  {
    ZiFile output{Zi::Path{path}, ZiFile::Write | ZiFile::GC};
    ZuCHECK(output && output.write(image.data(), image.length()) == Zi::OK);
  }
  ZuCHECK(launch(argv[0], "fallback", path.data()));

}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZarrowTest.hh"

using namespace ZuTestUtil;
using namespace ZarrowTest;

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  Bytes image;
  auto schema = tradeSchema(true);
  uint64_t frameStart = 0;
  FileWriter writer{[&image, &frameStart](Buffer buffer, DoneFn done) {
    frameStart = image.length();
    auto bytes = buffer.bytes();
    image.append(bytes.data(), bytes.length());
    done(Result<>{});
  }};
  ZuCHECK(ok(writer.open(schema, Compression::Plain, {})));
  ZuCHECK(ok(writer.write(trade(schema), {})));
  auto firstRecord = frameStart;
  ZuCHECK(writer.write(trade(schema, false, "XNYS"), {}).is<ZeException>());
  ZuCHECK(ok(writer.write(trade(schema), {})));
  ZuCHECK(ok(writer.finish({})));

  FileReader reader;
  ZuCHECK(ok(reader.open(Buffer::copy(image))));
  ZuCHECK(reader.batches() == 2);
  RecordBatch saved;
  ZuCHECK(ok(reader.read(1, [&saved](RecordBatch batch) {
    saved = take(batch.slice(0, 2));
    saved.own();
  })));
  reader.close();
  ZuCHECK(saved.rows() == 2 && saved.columns()[1].text(0) == "XNAS");
  ZuCHECK(saved.rows() == 2 && saved.columns()[1].null(1));

  // The record is the last frame written by the first write operation.
  memset(image.data() + firstRecord + 8, 0, 4);
  ZuCHECK(ok(reader.open(Buffer::copy(image))));
  ZuCHECK(ok(reader.read(1, {})));
  ZuCHECK(reader.read(0, {}).is<ZeException>());
  reader.close();

  {
    ZuTestRT(emptyFile);
    for (unsigned zeroRow = 0; zeroRow <= 1; ++zeroRow) {
      image.clear();
      auto plain = tradeSchema();
      FileWriter empty{collect(image)};
      ZuCheckRT(ok(empty.open(plain, Compression::Plain, {})));
      if (zeroRow) ZuCheckRT(ok(empty.write(take(trade(plain).slice(0, 0)), {})));
      ZuCheckRT(ok(empty.finish({})));
      ZuCheckRT(ok(reader.open(Buffer::copy(image))));
      ZuCheckRT(reader.batches() == zeroRow);
      if (zeroRow) {
	uint64_t rows = 1;
	ZuCheckRT(ok(reader.read(0, [&rows](RecordBatch batch) { rows = batch.rows(); })));
	ZuCheckRT(!rows);
      }
      reader.close();
    }
  }
}

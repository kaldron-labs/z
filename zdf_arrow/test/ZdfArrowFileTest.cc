//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdfArrowTest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  unsigned reset[] = {1};

  Bytes image;
  auto schema = trade(true);
  uint64_t frameStart = 0;
  FileWriter writer{[&image, &frameStart](Buffer buffer, DoneFn done) {
    frameStart = image.length();
    auto bytes = buffer.bytes();
    image.append(bytes.data(), bytes.length());
    done(Result<>{});
  }};
  ZuCHECK(ok(writer.open(*schema, tradeMeta(), Compression::Plain, {})));
  ZuCHECK(ok(writer.write(schema, {})));
  auto firstRecord = frameStart;
  auto end = image.length();
  ZuCHECK(writer.write(trade(), {}).is<ZeException>() && image.length() == end);
  ZuCHECK(writer.write(trade(true, "XNYS"), {}, reset).is<ZeException>());
  ZuCHECK(ok(writer.write(schema, {})));
  ZuCHECK(ok(writer.finish({})));
  ZuCHECK(writer.context().inRows == 6 && writer.context().outRows == 6 &&
    !writer.context().error.type());

  FileReader reader;
  ZuCHECK(ok(reader.open(Buffer::copy(image))));
  ZuCHECK(reader.batches() == 2);
  BatchView saved;
  ZuCHECK(ok(reader.read(1, [&saved](const BatchView &batch) {
    saved = take(batch.slice(0, 2));
    saved = take(saved.own());
  })));
  reader.close();
  ZuCHECK(reader.context().inRows == 3 && reader.context().outRows == 3 &&
    !reader.context().error.type());
  ZuCHECK(saved.rows() == 2 && saved.columns()[1].text(0) == "XNAS");
  ZuCHECK(saved.rows() == 2 && saved.columns()[1].null(1));

  // The record is the last frame written by the first write operation.
  memset(image.data() + firstRecord + 8, 0, 4);
  ZuCHECK(ok(reader.open(Buffer::copy(image))));
  ZuCHECK(!reader.context().inRows && !reader.context().outRows);
  ZuCHECK(ok(reader.read(1, BatchFn{})));
  ZuCHECK(reader.read(0, BatchFn{}).is<ZeException>());
  ZuCHECK(reader.context().error.type() && reader.context().outRows == 3);
  reader.close();

  {
    ZuTestRT(emptyFile);
    for (unsigned zeroRow = 0; zeroRow <= 1; ++zeroRow) {
      image.clear();
      auto plain = trade();
      plain->rows = 0;
      FileWriter empty{collect(image)};
      ZuCheckRT(ok(empty.open(*plain, tradeMeta(), Compression::Plain, {})));
      if (zeroRow) ZuCheckRT(ok(empty.write(plain, {})));
      ZuCheckRT(ok(empty.finish({})));
      ZuCheckRT(ok(reader.open(Buffer::copy(image))));
      ZuCheckRT(reader.batches() == zeroRow);
      if (zeroRow) {
	uint64_t rows = 1;
	ZuCheckRT(ok(reader.read(0, [&rows](const BatchView &batch) { rows = batch.rows(); })));
	ZuCheckRT(!rows);
      }
      reader.close();
    }
  }
}

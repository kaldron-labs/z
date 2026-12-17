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

  auto schema = tradeSchema();
  Bytes image;
  StreamWriter writer{collect(image)};
  auto good = [](Result<> result) { if (!ok(ZuMv(result))) abort(); };
  ZuCHECK(ok(writer.open(schema, Compression::Plain, good)));
  auto schemaEnd = image.length();
  ZuCHECK(writer.write(trade(schema, true), {}).is<ZeException>());
  ZuCHECK(ok(writer.write(trade(schema), good)));
  auto firstEnd = image.length();
  ZuCHECK(ok(writer.write(take(trade(schema).slice(0, 0)), good)));
  ZuCHECK(ok(writer.finish(good)));

  unsigned headers = 0, rows = 0, batches = 0, ends = 0;
  RecordBatch saved;
  StreamReader reader{
    [&headers](SchemaRef schema) { headers += schema->fields().length(); },
    [&rows, &batches, &saved](RecordBatch batch) {
      ++batches;
      rows += batch.rows();
      if (batch.rows()) {
	batch.own();
	saved = ZuMv(batch);
      }
    },
    [&ends](Result<> result) { if (ok(ZuMv(result))) ++ends; }};
  bool complete = true;
  for (uint64_t i = 0; complete && i < image.length(); ++i)
    complete = ok(reader.feed(Buffer{{image.data() + i, 1}}));
  ZuCHECK(complete && headers == 2 && rows == 3 && batches == 2 && ends == 1);
  ZuCHECK(saved.rows() == 3 && saved.columns()[0].values<int32_t>()[2] == 97);
  ZuCHECK(saved.rows() == 3 && saved.columns()[1].text(0) == "XNAS");
  ZuCHECK(ok(reader.finish()));

  unsigned delivered = 0;
  StreamReader *handle = nullptr;
  bool borrowed = false;
  StreamReader cancel{{}, [&handle, &delivered, &borrowed](RecordBatch batch) {
    ++delivered;
    borrowed = batch.columns()[1].borrowed();
    handle->cancel();
    borrowed &= batch.columns()[1].text(2) == "BATS";
  }, {}};
  handle = &cancel;
  ZuCHECK(cancel.feed(Buffer{image}).is<ZeException>());
  ZuCHECK(delivered == 1 && borrowed);

  StreamReader schemaOnly{{}, {}, {}};
  ZuCHECK(ok(schemaOnly.feed(Buffer{{image.data(), schemaEnd}})));
  ZuCHECK(ok(schemaOnly.finish()));
  StreamReader cleanEOF{{}, {}, {}};
  ZuCHECK(ok(cleanEOF.feed(Buffer{{image.data(), firstEnd}})));
  ZuCHECK(ok(cleanEOF.finish()));
  StreamReader empty{{}, {}, {}};
  ZuCHECK(empty.finish().is<ZeException>());
  StreamReader partial{{}, {}, {}};
  ZuCHECK(ok(partial.feed(Buffer{{image.data(), firstEnd - 1}})));
  ZuCHECK(partial.finish().is<ZeException>());

  DoneFn pending;
  Buffer output;
  StreamWriter delayed{[&pending, &output](Buffer buffer, DoneFn done) {
    output = ZuMv(buffer);
    pending = ZuMv(done);
  }};
  ZuCHECK(ok(delayed.open(schema, Compression::Plain, good)));
  auto ack = ZuMv(pending);
  ack(Result<>{});
  unsigned settled = 0;
  ZuCHECK(ok(delayed.write(trade(schema), [&settled](Result<> result) {
    settled += ok(ZuMv(result));
  })));
  ZuCHECK(settled == 0 && output.bytes().length() > 8);
  ack = ZuMv(pending);
  ack(Result<>{});
  ZuCHECK(settled == 1);
}

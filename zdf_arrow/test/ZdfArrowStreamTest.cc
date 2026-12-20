//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdfArrowTest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

static bool retry()
{
  FieldMeta fields[] = {{"venue", ZfFieldTC::StringVec}, {"name", ZfFieldTC::StringVec}};
  ZuCSpan base[] = {"A"}, more[] = {"A", "B"}, bad[] = {"A", "\xff"};
  int32_t a[] = {0}, b[] = {1};
  auto first = batch(1, indexed(a, base), column(base));
  auto next = batch(1, indexed(b, more), column(base));
  Bytes image;
  StreamWriter writer{collect(image)};
  if (!ok(writer.open(*first, {fields}, -1, {})) || !ok(writer.write(first, {}))) return false;
  auto end = image.length();
  unsigned direct[] = {1}, unknown[] = {2};
  if (!writer.write(next, {}, direct).is<ZeException>() ||
      !writer.write(next, {}, unknown).is<ZeException>() ||
      !writer.write(batch(1, indexed(b, bad), column(base)), {}).is<ZeException>() ||
      !writer.write(batch(1, indexed(b, more), column<ZuCSpan>({bad + 1, 1})),
	{}).is<ZeException>() || end != image.length()) return false;
  if (!ok(writer.write(next, {})) || !ok(writer.finish({}))) return false;
  unsigned calls = 0;
  StreamReader reader{{}, ViewFn{[&calls](const BatchView &view) {
    if (view.columns()[0].text(0) == (calls ? "B" : "A")) ++calls;
  }}, {}};
  return ok(reader.feed(Buffer{image})) && calls == 2;
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuCHECK(retry());

  auto schema = trade();
  Bytes image;
  StreamWriter writer{collect(image)};
  auto good = [](Result<> result) { if (!ok(ZuMv(result))) abort(); };
  ZuCHECK(ok(writer.open(*schema, tradeMeta(), Compression::Plain, good)));
  auto schemaEnd = image.length();
  auto invalid = trade();
  invalid->rows = 4;
  ZuCHECK(writer.write(invalid, {}).is<ZeException>());
  ZuCHECK(writer.write(trade(true), {}).is<ZeException>() && image.length() == schemaEnd);
  ZuCHECK(ok(writer.write(schema, good)));
  auto firstEnd = image.length();
  auto emptyBatch = trade();
  emptyBatch->rows = 0;
  ZuCHECK(ok(writer.write(emptyBatch, good)));
  ZuCHECK(values<int32_t>(schema, 0).length() == 3 && schema->columns[0]->size == 4);
  ZuCHECK(ok(writer.finish(good)));
  ZuCHECK(writer.context().inRows == 3 && writer.context().outRows == 3 &&
    !writer.context().error.type());

  unsigned headers = 0, rows = 0, batches = 0, ends = 0;
  BatchView saved;
  StreamReader reader{
    [&headers](Metadata schema) { headers += schema.fields.length(); },
    [&rows, &batches, &saved](const BatchView &batch) {
      ++batches;
      rows += batch.rows();
      if (batch.rows()) {
	saved = take(batch.own());
      }
    },
    [&ends](Result<> result) { if (ok(ZuMv(result))) ++ends; }};
  bool complete = true;
  for (uint64_t i = 0; complete && i < image.length(); ++i)
    complete = ok(reader.feed(Buffer{{image.data() + i, 1}}));
  ZuCHECK(complete && headers == 2 && rows == 3 && batches == 2 && ends == 1);
  ZuCHECK(reader.context().inRows == 3 && reader.context().outRows == 3 &&
    !reader.context().error.type());
  ZuCHECK(saved.rows() == 3 && saved.columns()[0].values<int32_t>()[2] == 97);
  ZuCHECK(saved.rows() == 3 && saved.columns()[1].text(0) == "XNAS");
  ZuCHECK(ok(reader.finish()));

  unsigned delivered = 0;
  StreamReader *handle = nullptr;
  bool borrowed = false;
  StreamReader cancel{{}, [&handle, &delivered, &borrowed](const BatchView &batch) {
    ++delivered;
    borrowed = batch.columns()[1].borrowed();
    handle->cancel();
    borrowed &= batch.columns()[1].text(2) == "BATS";
  }, {}};
  handle = &cancel;
  ZuCHECK(cancel.feed(Buffer{image}).is<ZeException>());
  ZuCHECK(delivered == 1 && borrowed);
  ZuCHECK(cancel.context().error.type() && cancel.context().outRows == 3);

  StreamReader schemaOnly{{}, BatchFn{}, {}};
  ZuCHECK(ok(schemaOnly.feed(Buffer{{image.data(), schemaEnd}})));
  ZuCHECK(ok(schemaOnly.finish()));
  StreamReader cleanEOF{{}, BatchFn{}, {}};
  ZuCHECK(ok(cleanEOF.feed(Buffer{{image.data(), firstEnd}})));
  ZuCHECK(ok(cleanEOF.finish()));
  StreamReader empty{{}, BatchFn{}, {}};
  ZuCHECK(empty.finish().is<ZeException>());
  StreamReader partial{{}, BatchFn{}, {}};
  ZuCHECK(ok(partial.feed(Buffer{{image.data(), firstEnd - 1}})));
  ZuCHECK(partial.finish().is<ZeException>());
  ZuCHECK(partial.context().error.type() && !partial.context().outRows);

  DoneFn pending;
  Buffer output;
  StreamWriter delayed{[&pending, &output](Buffer buffer, DoneFn done) {
    output = ZuMv(buffer);
    pending = ZuMv(done);
  }};
  ZuCHECK(ok(delayed.open(*schema, tradeMeta(), Compression::Plain, good)));
  auto ack = ZuMv(pending);
  ack(Result<>{});
  unsigned settled = 0;
  ZuCHECK(ok(delayed.write(schema, [&settled](Result<> result) {
    settled += ok(ZuMv(result));
  })));
  ZuCHECK(schema->refCount() == 2);
  ZuCHECK(settled == 0 && output.bytes().length() > 8);
  ZuCHECK(delayed.context().inRows == 3 && !delayed.context().outRows);
  ack = ZuMv(pending);
  ack(Result<>{});
  ZuCHECK(settled == 1 && schema->refCount() == 1);
  ZuCHECK(delayed.context().outRows == 3);
  ZuCHECK(ok(delayed.write(schema, [](Result<> result) {
    if (!result.is<ZeException>()) abort();
  })));
  delayed.cancel();
  ack = ZuMv(pending);
  ack(Result<>{});
  ZuCHECK(delayed.context().inRows == 6 && delayed.context().outRows == 3 &&
    delayed.context().error.type());
}

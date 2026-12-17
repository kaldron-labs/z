//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zfb.hh>

#include "ZarrowTest.hh"

using namespace ZuTestUtil;
using namespace ZarrowTest;

static Result<> indexWidth(
  RecordBatch &saved, unsigned width, bool sign, uint64_t value, bool missing)
{
  Field field{"code", ZfFieldTC::String, true, false};
  auto schema = take(Schema::make({&field, 1}));
  ZuCSpan strings[] = {"first", "second"};
  int32_t codes[] = {0};
  auto labels = take(Dictionary::make(take(Array::copy(strings)), false));
  Columns columns;
  columns.push(take(Array::indices(1, Buffer::copy(raw(codes)), labels)));
  Bytes image;
  uint64_t block = 0;
  StreamWriter writer{[&image, &block](Buffer buffer, DoneFn done) {
    block = image.length();
    auto bytes = buffer.bytes();
    image.append(bytes.data(), bytes.length());
    done(Result<>{});
  }};
  auto opened = writer.open(schema, Compression::Plain, {});
  if (opened.is<ZeException>()) return opened;
  auto written = writer.write(take(RecordBatch::make(schema, 1, ZuMv(columns))), {});
  if (written.is<ZeException>()) return written;

  auto p = image.data();
  auto meta = Zfb::read<uint32_t>(p + 4);
  auto msg = Zfb::root(ZuBSpan{p + 8, meta});
  auto fields = msg.table(2).vector(1);
  auto dictionary = Zfb::TableView{fields.object(0)}.table(4);
  auto index = dictionary.table(1);
  if (missing) {
    // The Int32 index table is optional. Clear its vtable entry.
    Zfb::write<uint16_t>(const_cast<uint8_t *>(dictionary.vtable()) + 6, 0);
  } else {
    Zfb::write<int32_t>(const_cast<uint8_t *>(index.field(0)), width<<3);
    *const_cast<uint8_t *>(index.field(1)) = sign;
  }
  auto record = p + block;
  auto recordMeta = Zfb::read<uint32_t>(record + 4);
  auto ranges = Zfb::root(ZuBSpan{record + 8, recordMeta}).table(2).vector(2);
  auto slot = const_cast<uint8_t *>(ranges.data()) + 16;
  auto offset = Zfb::read<int64_t>(slot);
  Zfb::write<int64_t>(slot + 8, width);
  Zfb::write<uint64_t>(record + 8 + recordMeta + offset, value);
  StreamReader reader{{}, [&saved](RecordBatch batch) {
    batch.own();
    saved = ZuMv(batch);
  }, {}};
  auto decoded = reader.feed(Buffer{image});
  if (decoded.is<ZeException>()) return decoded;
  return reader.finish();
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  auto schema = tradeSchema(true);
  Bytes image;
  StreamWriter writer{collect(image)};
  ZuCHECK(ok(writer.open(schema, Compression::Plain, {})));
  ZuCHECK(ok(writer.write(trade(schema), {})));
  ZuCHECK(ok(writer.write(trade(schema, false, "XNYS"), {})));
  ZuCHECK(ok(writer.finish({})));

  unsigned batches = 0;
  RecordBatch retained, latest;
  StreamReader reader{{}, [&batches, &retained, &latest](RecordBatch batch) {
    ++batches;
    batch.own();
    (batches == 1 ? retained : latest) = ZuMv(batch);
  }, {}};
  ZuCHECK(ok(reader.feed(Buffer{image})));
  ZuCHECK(batches == 2);
  if (batches != 2) return 1;
  ZuCHECK(retained.columns()[1].text(0) == "XNAS");
  ZuCHECK(latest.columns()[1].text(0) == "XNYS");
  ZuCHECK(retained.columns()[1].null(1) && latest.columns()[1].null(1));

  // Two dictionary IDs can use code zero for independent labels. Appended
  // labels extend a file dictionary without changing its previous values.
  Field fields[] = {{"venue", ZfFieldTC::String, true, true},
    {"symbol", ZfFieldTC::String, true, false}};
  auto pairSchema = take(Schema::make(fields));
  auto pair = [&pairSchema](ZuSpan<const ZuCSpan> first, int32_t code) {
    int32_t lhs[] = {code}, rhs[] = {0};
    ZuCSpan ticker[] = {"AAPL"};
    Columns cols;
    cols.push(take(Array::indices(1, Buffer::copy(raw(lhs)),
      take(Dictionary::make(take(Array::copy(first)), true)))));
    cols.push(take(Array::indices(1, Buffer::copy(raw(rhs)),
      take(Dictionary::make(take(Array::copy(ticker)), false)))));
    return take(RecordBatch::make(pairSchema, 1, ZuMv(cols)));
  };
  ZuCSpan initial[] = {"XNAS"};
  ZuCSpan extended[] = {"XNAS", "XNYS"};
  Bytes disk;
  ZtArray<Buffer, BatchHeap> frames;
  FileWriter files{[&disk, &frames](Buffer buffer, DoneFn done) {
    auto bytes = buffer.bytes();
    disk.append(bytes.data(), bytes.length());
    frames.push(ZuMv(buffer));
    done(Result<>{});
  }};
  ZuCHECK(ok(files.open(pairSchema, Compression::Plain, {})));
  ZuCHECK(ok(files.write(pair(initial, 0), {})));
  ZuCHECK(ok(files.write(pair(extended, 1), {})));
  ZuCHECK(ok(files.finish({})));
  FileReader indexed;
  ZuCHECK(ok(indexed.open(Buffer::copy(disk))) && indexed.batches() == 2);
  ZuCHECK(ok(indexed.read(1, [&latest](RecordBatch batch) {
    batch.own();
    latest = ZuMv(batch);
  })));
  ZuCHECK(ok(indexed.read(0, [&retained](RecordBatch batch) {
    batch.own();
    retained = ZuMv(batch);
  })));
  indexed.close();
  ZuCHECK(retained.rows() == 1 && retained.columns()[0].text(0) == "XNAS" &&
    retained.columns()[1].text(0) == "AAPL");
  ZuCHECK(latest.rows() == 1 && latest.columns()[0].text(0) == "XNYS" &&
    latest.columns()[1].text(0) == "AAPL");


  // Place the dictionary delta before its base physically. The footer still
  // lists the base first, including for a record that precedes the base on disk.
  ZuCHECK(frames.length() == 10);
  if (frames.length() != 10) return 1;
  unsigned order[] = {0, 1, 5, 3, 4, 2, 6, 7, 8, 9};
  uint64_t offsets[10];
  disk.clear();
  for (unsigned index : order) {
    offsets[index] = disk.length();
    auto bytes = frames[index].bytes();
    disk.append(bytes.data(), bytes.length());
  }
  auto footer = Zfb::root(ZuBSpan{disk.data() + offsets[8], frames[8].bytes().length()});
  auto dictBlocks = const_cast<uint8_t *>(footer.vector(2).data());
  auto recBlocks = const_cast<uint8_t *>(footer.vector(3).data());
  Zfb::write<int64_t>(dictBlocks, offsets[2]);
  Zfb::write<int64_t>(dictBlocks + 24, offsets[3]);
  Zfb::write<int64_t>(dictBlocks + 48, offsets[5]);
  Zfb::write<int64_t>(recBlocks, offsets[4]);
  Zfb::write<int64_t>(recBlocks + 24, offsets[6]);
  ZuCHECK(ok(indexed.open(Buffer::copy(disk))));
  ZuCHECK(ok(indexed.read(0, [&retained](RecordBatch batch) {
    batch.own();
    retained = ZuMv(batch);
  })));
  ZuCHECK(retained.rows() == 1 && retained.columns()[0].text(0) == "XNAS");
  indexed.close();

  {
    ZuTestRT(indices);
    for (unsigned width = 1; width <= 8; width <<= 1)
      for (bool sign : {false, true}) {
	ZuCheckRT(ok(indexWidth(latest, width, sign, 1, false)));
	ZuCheckRT(latest.rows() == 1 && latest.columns()[0].text(0) == "second");
      }
    ZuCheckRT(ok(indexWidth(latest, 4, true, 1, true)));
    ZuCheckRT(latest.rows() == 1 && latest.columns()[0].text(0) == "second");
    ZuCheckRT(indexWidth(latest, 8, false, UINT64_MAX, false).is<ZeException>());
    ZuCheckRT(indexWidth(latest, 8, true, uint64_t(INT64_MIN), false).is<ZeException>());
  }

}

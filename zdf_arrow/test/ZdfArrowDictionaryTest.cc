//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/Zfb.hh>

#include "ZdfArrowTest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

template <typename T>
static bool roundTrip(int type, bool file)
{
  ZuCSpan names[] = {"first", "last", {}};
  T codes[] = {0, 1, ZuCmp<T>::null(), 2};
  FieldMeta fields[] = {{"code", ZfFieldTC::StringVec}};
  auto layout = batch(0, indexed(codes, names));
  auto input = batch(4, indexed(codes, names));
  Bytes image;
  auto send = [&layout, &input, &fields](auto &writer) {
    return ok(writer.open(*layout, {fields}, -1, {})) &&
      ok(writer.write(input, {})) && ok(writer.finish({}));
  };
  Batch saved;
  BatchView slice;
  BatchFn native{[&saved](Batch batch) { saved = ZuMv(batch); }};
  ViewFn view{[&slice](const BatchView &batch) {
    slice = take(take(batch.slice(1, 3)).own());
  }};
  bool schema = false;
  if (file) {
    FileWriter writer{collect(image)};
    FileReader reader;
    if (!send(writer) || !ok(reader.open(Buffer::copy(image)))) return false;
    schema = reader.metadata().fields[0].indexType == type;
    if (!ok(reader.read(0, native)) || !ok(reader.read(0, view))) return false;
  } else {
    StreamWriter writer{collect(image)};
    StreamReader reader{[&schema, type](Metadata meta) {
      schema = meta.fields[0].indexType == type;
    }, native, {}};
    StreamReader borrowed{{}, view, {}};
    if (!send(writer) || !ok(reader.feed(Buffer{image})) ||
	!ok(borrowed.feed(Buffer{image}))) return false;
  }
  if (!schema || !saved || slice.rows() != 3 ||
      !saved->columns[0]->data.is<ZuSpan<T>>()) return false;
  auto indices = values<T>(saved, 0);
  auto col = slice.columns()[0];
  return slice.metadata().fields[0].indexType == type &&
    indices[0] == 0 && indices[1] == 1 && ZuCmp<T>::null(indices[2]) &&
    ZuCmp<T>::null(indices[3]) && col.values<T>()[0] == 1 &&
    col.text(0) == "last" && col.null(1) && col.null(2);
}

// Change present wire values to the native sentinel while leaving source validity intact.
static bool sentinel(unsigned n)
{
  ZuCSpan labels[256];
  for (auto &label : labels) label = "label";
  uint8_t indices[] = {254, 1, 255, 1};
  if (n == 255) indices[0] = 255;
  auto input = batch(4, indexed(indices, {labels, n}));
  FieldMeta field[] = {{"code", ZfFieldTC::StringVec}};
  Bytes image;
  uint64_t block = 0;
  StreamWriter writer{[&image, &block](Buffer buffer, DoneFn done) {
    block = image.length();
    auto bytes = buffer.bytes();
    image.append(bytes.data(), bytes.length());
    done(Result<>{});
  }};
  if (!ok(writer.open(*input, {field}, -1, {})) || !ok(writer.write(input, {}))) return false;
  auto record = image.data() + block;
  auto meta = Zfb::read<uint32_t>(record + 4);
  auto ranges = Zfb::root(ZuBSpan{record + 8, meta}).table(2).vector(2);
  auto data = record + 8 + meta + Zfb::read<int64_t>(ranges.data() + 16);
  data[1] = data[3] = 255;
  Batch saved;
  BatchView view;
  StreamReader reader{{}, BatchFn{[&saved](Batch batch) { saved = ZuMv(batch); }}, {}};
  StreamReader borrowed{{}, ViewFn{[&view](const BatchView &batch) {
    view = take(batch.own());
  }}, {}};
  auto direct = reader.feed(Buffer{image});
  auto inspected = borrowed.feed(Buffer{image});
  if (n == 255) {
    if (!direct.is<ZeException>() || !inspected.is<ZeException>() || saved || view.rows())
      return false;
    ZeLogBuf message;
    auto &error = direct.p<ZeException>();
    error.l(message, error);
    return ZuCSpan{message}.find<"at 1">() >= 0;
  }
  if (!ok(ZuMv(direct)) || !ok(ZuMv(inspected)) || !saved || view.rows() != 4) return false;
  auto codes = values<uint8_t>(saved, 0);
  auto col = view.columns()[0];
  Bytes exported;
  StreamWriter reexport{collect(exported)};
  if (!ok(reexport.open(*saved, view.metadata(), -1, {})) ||
      !ok(reexport.write(saved, {})) || !ok(reexport.finish({}))) return false;
  Batch repeated;
  StreamReader again{{}, [&repeated](Batch input) { repeated = ZuMv(input); }, {}};
  if (!ok(again.feed(Buffer{exported})) || again.context().nulled || !repeated ||
      memcmp(codes.data(), values<uint8_t>(repeated, 0).data(), 4)) return false;
  return codes[0] == 254 && codes[1] == 255 && codes[2] == 255 && codes[3] == 255 &&
    col.text(0) == "label" && col.null(1) && col.null(2) && col.null(3) &&
    reader.context().nulled == 2 && borrowed.context().nulled == 2;
}

static bool growth()
{
  FieldMeta fields[] = {{"code", ZfFieldTC::StringVec}};
  constexpr unsigned Count = 256;
  constexpr char Pattern[] = "dictionary label number 000";
  char text[Count][sizeof(Pattern)];
  ZuCSpan labels[Count];
  for (unsigned i = 0; i < Count; ++i) {
    memcpy(text[i], Pattern, sizeof(Pattern));
    text[i][sizeof(Pattern) - 4] = '0' + i/100;
    text[i][sizeof(Pattern) - 3] = '0' + i/10%10;
    text[i][sizeof(Pattern) - 2] = '0' + i%10;
    labels[i] = ZuCSpan{text[i], sizeof(Pattern) - 1};
  }
  uint16_t index[] = {ZuCmp<uint16_t>::null()};
  auto empty = batch(1, indexed(index, {}));
  Bytes image;
  StreamWriter writer{collect(image)};
  if (!ok(writer.open(*empty, {fields}, -1, {})) ||
      !ok(writer.write(empty, {}))) return false;
  for (unsigned i = 0; i < Count; ++i) {
    index[0] = i;
    if (!ok(writer.write(batch(1, indexed(index, {labels, i + 1})), {}))) return false;
  }
  if (!writer.write(empty, {}).is<ZeException>()) return false;
  unsigned reset[] = {0};
  if (!ok(writer.write(empty, {}, reset)) || !ok(writer.finish({}))) return false;

  auto strings = [](const Batch &batch) {
    return batch->columns[0]->dictionary->data.p<ZuSpan<ZuCSpan>>();
  };
  struct Retained {
    Batch	batch;
    const char	*bytes = nullptr;
  };
  ZtArray<Retained, BatchHeap> retained;
  retained.length(Count);
  unsigned calls = 0;
  bool valid = true;
  probe() = {};
  {
    StreamReader reader{{}, BatchFn{[&retained, &calls, &strings, &valid](Batch batch) {
      auto count = calls++;
      if (!count || count > Count) return;
      auto labels = strings(batch);
      if (labels.length() != count) {
	valid = false;
	return;
      }
      retained[count - 1] = Retained{ZuMv(batch), labels[count - 1].data()};
    }}, {}};
    if (!ok(reader.feed(Buffer{image}))) return false;
  }
  if (calls != Count + 2 || !valid) return false;
  if (instrumented && (probe().dictLookups != Count + 2 ||
      probe().labelBytes != Count*labels[0].length() ||
      probe().descriptors != 2*Count - 1)) return false;

  auto latest = strings(retained[Count - 1].batch);
  for (unsigned i = 0; i < Count; ++i) {
    auto &version = retained[i];
    auto old = strings(version.batch);
    if (old.length() != i + 1 || values<uint16_t>(version.batch, 0)[0] != i ||
	old[i] != labels[i] || latest[i] != labels[i] ||
	old[i].data() != version.bytes || latest[i].data() != version.bytes)
      return false;
    if (i) {
      auto prior = strings(retained[i - 1].batch);
      bool grown = !(i & (i - 1));
      if ((prior.data() != old.data()) != grown) return false;
    }
  }
  return true;
}

// Let a null slot cover a physical byte between two present delta labels.
static bool deltaValidity()
{
  FieldMeta fields[] = {{"code", ZfFieldTC::StringVec}};
  ZuCSpan labels[] = {"A", "B", {}, "CD"};
  uint8_t first[] = {0}, last[] = {3};
  auto base = batch(1, indexed(first, {labels, 1}));
  Bytes image;
  StreamWriter writer{collect(image)};
  if (!ok(writer.open(*base, {fields}, Compression::Plain, {})) ||
      !ok(writer.write(base, {}))) return false;
  auto start = image.length();
  if (!ok(writer.write(batch(1, indexed(last, labels)), {})) ||
      !ok(writer.finish({}))) return false;

  auto delta = image.data() + start;
  auto meta = Zfb::read<uint32_t>(delta + 4);
  auto ranges = Zfb::root(ZuBSpan{delta + 8, meta}).table(2).table(1).vector(2);
  if (ranges.length() != 3) return false;
  auto body = delta + 8 + meta;
  auto bitmap = body + Zfb::read<int64_t>(ranges.data());
  auto offsets = body + Zfb::read<int64_t>(ranges.data() + 16);
  auto bytes = body + Zfb::read<int64_t>(ranges.data() + 32);
  Zfb::write<int32_t>(offsets + 8, 2);
  bytes[1] = 0xff;
  auto check = [&image](bool valid) {
    Batch saved[2];
    unsigned calls = 0;
    StreamReader reader{{}, BatchFn{[&saved, &calls](Batch batch) {
      if (calls < 2) saved[calls] = ZuMv(batch);
      ++calls;
    }}, {}};
    probe() = {};
    auto result = reader.feed(Buffer{image});
    if (calls != (valid ? 2U : 1U) || result.is<ZeException>() == valid) return false;
    auto old = saved[0]->columns[0]->dictionary->data.p<ZuSpan<ZuCSpan>>();
    if (old.length() != 1 || old[0] != "A") return false;
    if (!valid) return !instrumented || (probe().labelBytes == 1 && probe().descriptors == 1);
    auto all = saved[1]->columns[0]->dictionary->data.p<ZuSpan<ZuCSpan>>();
    return all.length() == 4 && all[0].data() == old[0].data() && all[1] == "B" &&
      !all[2] && all[3] == "D" && (!instrumented || probe().labelBytes == 3);
  };
  if (!check(true)) return false;
  for (int32_t end : {0, 4}) {
    Zfb::write<int32_t>(offsets + 8, end);
    if (!check(false)) return false;
  }
  Zfb::write<int32_t>(offsets + 8, 2);
  bytes[2] = 0xff;
  if (!check(false)) return false;
  bytes[2] = 'D';
  *bitmap &= ~1U;
  return check(false);
}

// Reuse the two index widths but point both fields at the same sparse wire ID.
// The first record precedes its dictionary and has only source nulls.
static bool shared()
{
  FieldMeta fields[] = {
    {"number", ZfFieldTC::Int32Vec}, {"one", ZfFieldTC::StringVec, {}, true},
    {"two", ZfFieldTC::StringVec, {}, true}
  };
  auto make = [](ZuSpan<const ZuCSpan> labels, int code) {
    int32_t value[] = {7};
    uint8_t first[] = {code < 0 ? ZuCmp<uint8_t>::null() : uint8_t(code)};
    int16_t second[] = {code < 0 ? ZuCmp<int16_t>::null() : int16_t(code)};
    return batch(1, column(value), indexed(first, labels), indexed(second, labels));
  };
  ZuCSpan base[] = {"A"}, more[] = {"A", "B"}, replace[] = {"C"};
  auto input = make(base, -1);
  ZtArray<Bytes, ZtArrayHeapID<"ZdfArrow.Test.Frames">> frames;
  StreamWriter writer{[&frames](Buffer buffer, DoneFn done) {
    auto src = buffer.bytes();
    Bytes bytes;
    bytes.append(src.data(), src.length());
    frames.push(ZuMv(bytes));
    done(Result<>{});
  }};
  unsigned reset[] = {1, 2};
  if (!ok(writer.open(*input, {fields}, -1, {})) || !ok(writer.write(input, {})) ||
      !ok(writer.write(make(more, 1), {})) || !ok(writer.write(make(replace, 0), {}, reset)) ||
      !ok(writer.finish({})) || frames.length() != 11) return false;
  auto header = [&frames](unsigned i) {
    auto p = frames[i].data();
    return Zfb::root(ZuBSpan{p + 8, Zfb::read<uint32_t>(p + 4)}).table(2);
  };
  auto setID = [](auto table) {
    Zfb::write<int64_t>(const_cast<uint8_t *>(table.field(0)), int64_t(1)<<50);
  };
  auto schema = header(0).vector(1);
  auto first = Zfb::TableView{schema.object(1)}.table(4);
  auto second = Zfb::TableView{schema.object(2)}.table(4);
  setID(first);
  setID(second);
  for (unsigned i : {1, 4, 7}) setID(header(i));
  auto rejected = [&frames](unsigned i) {
    StreamReader reader{{}, BatchFn{}, {}};
    return ok(reader.feed(Buffer{frames[0]})) && reader.feed(Buffer{frames[i]}).is<ZeException>();
  };
  if (!rejected(2) || !rejected(4) || !rejected(6)) return false;
  probe() = {};
  Batch saved[3];
  unsigned calls = 0;
  {
    StreamReader reader{{}, BatchFn{[&saved, &calls](Batch value) {
      if (calls < 3) saved[calls++] = ZuMv(value);
    }}, {}};
    for (unsigned i : {0, 3, 1, 4, 6, 7, 9, 10})
      if (!ok(reader.feed(Buffer{frames[i]}))) return false;
  }
  if (calls != 3 || (instrumented && probe().dictLookups != 3)) return false;
  for (auto &value : saved)
    if (value->columns[1]->dictionary != value->columns[2]->dictionary) return false;
  auto labels = [&saved](unsigned i) {
    return saved[i]->columns[1]->dictionary->data.p<ZuSpan<ZuCSpan>>();
  };
  if (labels(0).length() || labels(1).length() != 2 || labels(1)[1] != "B" ||
      labels(2).length() != 1 || labels(2)[0] != "C" ||
      values<uint8_t>(saved[1], 1)[0] != 1 || values<int16_t>(saved[1], 2)[0] != 1)
    return false;
  *const_cast<uint8_t *>(second.field(2)) = 0;
  StreamReader invalid{{}, BatchFn{}, {}};
  return invalid.feed(Buffer{frames[0]}).is<ZeException>();
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();

  auto layout = trade(true);
  Bytes image;
  StreamWriter writer{collect(image)};
  ZuCHECK(ok(writer.open(*layout, tradeMeta(), Compression::Plain, {})));
  ZuCHECK(ok(writer.write(layout, {})));
  unsigned reset[] = {1};
  ZuCHECK(ok(writer.write(trade(true, "XNYS"), {}, reset)));
  ZuCHECK(ok(writer.finish({})));

  unsigned batches = 0;
  BatchView retained, latest;
  StreamReader reader{{}, [&batches, &retained, &latest](const BatchView &batch) {
    ++batches;
    (batches == 1 ? retained : latest) = take(batch.own());
  }, {}};
  ZuCHECK(ok(reader.feed(Buffer{image})));
  ZuCHECK(batches == 2);
  if (batches != 2) return 1;
  ZuCHECK(retained.columns()[1].text(0) == "XNAS");
  ZuCHECK(latest.columns()[1].text(0) == "XNYS");
  ZuCHECK(retained.columns()[1].null(1) && latest.columns()[1].null(1));
  ZuCHECK(growth());
  ZuCHECK(deltaValidity());
  ZuCHECK(shared());
  ZuCHECK(sentinel(256));
  ZuCHECK(sentinel(255));
  {
    ZuTestRT(indices);
    for (bool file : {false, true}) {
      ZuCheckRT(roundTrip<int8_t>(ZfFieldTC::Int8Vec, file));
      ZuCheckRT(roundTrip<uint8_t>(ZfFieldTC::UInt8Vec, file));
      ZuCheckRT(roundTrip<int16_t>(ZfFieldTC::Int16Vec, file));
      ZuCheckRT(roundTrip<uint16_t>(ZfFieldTC::UInt16Vec, file));
      ZuCheckRT(roundTrip<int32_t>(ZfFieldTC::Int32Vec, file));
      ZuCheckRT(roundTrip<uint32_t>(ZfFieldTC::UInt32Vec, file));
      ZuCheckRT(roundTrip<int64_t>(ZfFieldTC::Int64Vec, file));
      ZuCheckRT(roundTrip<uint64_t>(ZfFieldTC::UInt64Vec, file));
    }
  }

  FieldMeta fields[] = {{"venue", ZfFieldTC::StringVec, {}, true},
    {"symbol", ZfFieldTC::StringVec}};
  auto pair = [](ZuSpan<const ZuCSpan> first, int32_t code) {
    int32_t lhs[] = {code}, rhs[] = {0};
    ZuCSpan ticker[] = {"AAPL"};
    return batch(1, indexed(lhs, first), indexed(rhs, ticker));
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
  ZuCHECK(ok(files.open(*pair(initial, 0), {fields}, Compression::Plain, {})));
  ZuCHECK(ok(files.write(pair(initial, 0), {})));
  ZuCHECK(ok(files.write(pair(extended, 1), {})));
  ZuCHECK(ok(files.finish({})));
  FileReader indexed;
  ZuCHECK(ok(indexed.open(Buffer::copy(disk))) && indexed.batches() == 2);
  ZuCHECK(ok(indexed.read(1, [&latest](const BatchView &batch) {
    latest = take(batch.own());
  })));
  ZuCHECK(ok(indexed.read(0, [&retained](const BatchView &batch) {
    retained = take(batch.own());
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
  ZuCHECK(ok(indexed.read(0, [&retained](const BatchView &batch) {
    retained = take(batch.own());
  })));
  ZuCHECK(retained.rows() == 1 && retained.columns()[0].text(0) == "XNAS");
  indexed.close();

}

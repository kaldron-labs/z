//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "ZdfArrowTest.hh"

using namespace ZuTestUtil;
using namespace ZdfArrowTest;

static bool metadata(Metadata meta)
{
  using namespace ZfFieldTC;
  auto f = meta.fields;
  return f.length() == 4 && f[0].name == "" && f[1].name == "price" &&
    f[2].name == "price" && f[3].name == "unique" &&
    f[0].type == StringVec && f[1].type == StringVec && f[2].type == StringVec &&
    !f[0].ordered && !f[1].ordered && !f[2].ordered &&
    f[0].indexType == -1 && f[1].indexType == UInt8Vec && f[2].indexType == Int16Vec &&
    f[3].keys.length() == 1 && f[3].keys[0].value == "XNAS" &&
    meta.keys.length() == 1 && meta.keys[0].key == "exchange";
}

static Batch make(unsigned rows)
{
  ZuCSpan labels[] = {"A", "B"};
  uint8_t a[] = {0};
  int16_t b[] = {1};
  int32_t n[] = {42};
  return batch(rows, column(labels), indexed(a, labels), indexed(b, labels), column(n));
}

template <typename Writer>
static bool emit(Bytes &image, bool records)
{
  using namespace ZfFieldTC;
  auto layout = make(0);
  char name[] = "price", value[] = "XNAS", key[] = "exchange";
  KeyValue keys[] = {{key, value}};
  FieldMeta fields[] = {
    {"", StringVec}, {name, StringVec}, {name, StringVec}, {"unique", Int32Vec, keys}
  };
  DoneFn pending;
  Writer writer{[&pending, &image](Buffer frame, DoneFn done) {
    auto bytes = frame.bytes();
    image.append(bytes.data(), bytes.length());
    pending = ZuMv(done);
  }};
  if (!ok(writer.open(*layout, {fields, keys}, Compression::Plain, {}))) return false;
  layout = nullptr;
  name[0] = value[0] = key[0] = '!';
  fields[3].name = "";
  auto drain = [&pending] {
    while (pending) {
      auto ack = ZuMv(pending);
      ack(Result<>{});
    }
  };
  drain();
  if (records) {
    if (!ok(writer.write(make(1), {}))) return false;
    drain();
  }
  if (!ok(writer.finish({}))) return false;
  drain();
  return true;
}

static bool roundTrip(bool file, bool records)
{
  Bytes image;
  bool valid = false;
  unsigned calls = 0;
  BatchFn check{[&calls](Batch batch) {
    if (batch->rows == 1 && values<ZuCSpan>(batch, 0)[0] == "A" &&
	values<uint8_t>(batch, 1)[0] == 0 && values<int16_t>(batch, 2)[0] == 1 &&
	values<int32_t>(batch, 3)[0] == 42) ++calls;
  }};
  if (file) {
    FileReader reader;
    if (!emit<FileWriter>(image, records) || !ok(reader.open(Buffer::copy(image)))) return false;
    valid = metadata(reader.metadata()) && reader.batches() == unsigned(records);
    if (records && !ok(reader.read(0, check))) return false;
  } else {
    StreamReader reader{[&valid](Metadata meta) { valid = metadata(meta); }, check, {}};
    if (!emit<StreamWriter>(image, records) ||
	!ok(reader.feed(Buffer{image})) || !ok(reader.finish())) return false;
  }
  return valid && calls == unsigned(records);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuCHECK(roundTrip(false, false));
  ZuCHECK(roundTrip(false, true));
  ZuCHECK(roundTrip(true, false));
  ZuCHECK(roundTrip(true, true));

  auto baseline = ownedBytes(Heap::Batch);
  {
    int32_t prices[] = {12, 13, ZuCmp<int32_t>::null(), 17};
    FieldMeta fields[] = {{"bid", ZfFieldTC::Int32Vec}, {"ask", ZfFieldTC::Int32Vec}};
    Views views;
    for (auto &field : fields) views.push(ArrayView{field.type, 4, Buffer{raw(prices)}});
    BatchView pair{{fields}, {}, 4, ZuMv(views)};
    auto slice = take(pair.slice(1, 2));
    ZuCHECK(slice.borrowed() && slice.columns()[0].values<int32_t>().data() == prices + 1);
    auto saved = take(slice.own());
    ZuCHECK(!saved.borrowed());
    ZuCHECK(ownedBytes(Heap::Batch) == baseline + 6 + 2*sizeof(int32_t));
    auto ptr = saved.columns()[0].values().data();
    ZuCHECK(saved.columns()[1].values().data() == ptr);
    ZuCHECK(take(saved.own()).columns()[0].values().data() == ptr);
    prices[1] = 99;
    ZuCHECK(saved.columns()[0].values<int32_t>()[0] == 13 && saved.columns()[0].null(1));
    ZuCHECK(take(saved.slice(2, 0)).rows() == 0);
    ZuCHECK(saved.slice(3, 0).is<ZeException>());
  }
  ZuCHECK(ownedBytes(Heap::Batch) == baseline);
}

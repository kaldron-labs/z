//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/Zarrow.hh>

using namespace ZuTestUtil;
using namespace Zarrow;

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  auto baseline = ownedBytes(Heap::Batch);
  {
    char name[] = "trade";
    KeyValue metadata[] = {{"exchange", "XNAS"}};
    Field fields[] = {{name, ZfFieldTC::Int32}, {name, ZfFieldTC::String}};
    auto made = Schema::make(fields, metadata);
    ZuCHECK(made.is<SchemaRef>());
    if (!made.is<SchemaRef>()) return 1;
    auto schema = ZuMv(made.p<SchemaRef>());
    name[0] = 'X';
    ZuCHECK(schema->fields()[0].name == "trade" && schema->fields()[1].name == "trade");
    ZuCHECK(schema->metadata()[0].value == "XNAS");

    int32_t prices[] = {12, 13, ZuCmp<int32_t>::null(), 17};
    ZuCSpan symbols[] = {"MSFT", "AAPL", {}, "IBM"};
    auto text = Array::copy(ZuSpan<const ZuCSpan>{symbols});
    auto price = Array::fixed(ZfFieldTC::Int32, 4,
      Buffer{ZuBSpan{reinterpret_cast<const uint8_t *>(prices), sizeof(prices)}});
    ZuCHECK(text.is<Array>() && price.is<Array>());
    if (!text.is<Array>() || !price.is<Array>()) return 1;
    ZuCHECK(Array::fixed(ZfFieldTC::Int32, 3, {}).is<ZeException>());

    Columns columns;
    columns.push(ZuMv(price.p<Array>()));
    columns.push(ZuMv(text.p<Array>()));
    auto batch = RecordBatch::make(schema, 4, ZuMv(columns));
    ZuCHECK(batch.is<RecordBatch>());
    if (!batch.is<RecordBatch>()) return 1;
    auto retained = batch.p<RecordBatch>().slice(1, 2);
    ZuCHECK(retained.is<RecordBatch>());
    if (!retained.is<RecordBatch>()) return 1;
    RecordBatch saved;
    auto textAddr = batch.p<RecordBatch>().columns()[1].bytes(1).data();
    BatchFn keep{[&saved](RecordBatch view) {
      view.own();
      saved = ZuMv(view);
    }};
    ZuCHECK(retained.p<RecordBatch>().borrowed());
    ZuCHECK(retained.p<RecordBatch>().columns()[0].values<int32_t>().data() == prices + 1);
    auto before = ownedBytes(Heap::Batch);
    keep(ZuMv(retained.p<RecordBatch>()));
    ZuCHECK(!saved.borrowed());
    ZuCHECK(ownedBytes(Heap::Batch) == before + 2*sizeof(int32_t));
    auto ptr = saved.columns()[0].values().data();
    saved.own();
    ZuCHECK(saved.columns()[0].values().data() == ptr);
    ZuCHECK(saved.columns()[1].bytes(0).data() == textAddr);
    batch = RecordBatch{};
    prices[1] = 99;
    ZuCHECK(saved.columns()[0].values<int32_t>()[0] == 13);
    ZuCHECK(saved.columns()[0].null(1));
    ZuCHECK(saved.columns()[1].text(0) == "AAPL" && saved.columns()[1].null(1));
    ZuCHECK(saved.slice(2, 0).p<RecordBatch>().rows() == 0);
    ZuCHECK(saved.slice(3, 0).is<ZeException>());

    // The same borrowed allocation can back two native columns.
    Field twins[] = {{"bid", ZfFieldTC::Int32}, {"ask", ZfFieldTC::Int32}};
    auto paired = Schema::make(twins);
    auto storage = Buffer{ZuBSpan{reinterpret_cast<const uint8_t *>(prices), sizeof(prices)}};
    auto both = Array::fixed(ZfFieldTC::Int32, 4, storage);
    Columns twinsCols;
    twinsCols.push(both.p<Array>());
    twinsCols.push(both.p<Array>());
    auto twinBatch = RecordBatch::make(paired.p<SchemaRef>(), 4, ZuMv(twinsCols));
    before = ownedBytes(Heap::Batch);
    auto &pair = twinBatch.p<RecordBatch>();
    pair.own();
    ZuCHECK(ownedBytes(Heap::Batch) == before + sizeof(prices));
    ZuCHECK(pair.columns()[0].values().data() == pair.columns()[1].values().data());

    auto empty = Schema::make({});
    ZuCHECK(RecordBatch::make(empty.p<SchemaRef>(), 3, {}).p<RecordBatch>().rows() == 3);
  }
  ZuCHECK(ownedBytes(Heap::Batch) == baseline);
}

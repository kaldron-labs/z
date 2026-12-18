//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZfArray.hh>
#include <zof/ZfStruct.hh>

using namespace ZuTestUtil;

namespace ArrayTest {

struct Data : public ZmHeap<Data>, public ZmPolymorph {
friend inline ZuStringT<"ZfArrayTest.Data"> ZmHeapID(Data *);

  int8_t	values[3] = {0, -1, 2};
  char		text[4] = "abc";
  ZuCSpan	labels[1] = {ZuCSpan{text, 3}};
};

struct Columns {
  ZfArray<int8_t>	bar;
  ZfArray<ZuCSpan>	labels;
};
ZfStruct(, Columns, (bar, (Mutable), Int8Vec), (labels, (Mutable), StringVec));

static void columns()
{
  ZuTestScopeRT(columns);
  using namespace ZfFieldTC;
  auto fields = ZfSchema<Columns>::instance()->fields;
  Columns row;
  ZmRef<Data> data = new Data;
  row.bar = {ZuSpan<int8_t>{data->values, 3}, {}};
  ZuCheckRT(!row.bar.length());
  row.bar = {ZuSpan<int8_t>{data->values + 1, 2}, data};
  row.labels = {ZuSpan<ZuCSpan>{data->labels, 1}, data};
  auto field = fields[0];
  ZuCheckRT(field->type->code == Int8Vec);
  auto view = field->get.get<Int8Vec>(&row, 0);
  ZuCheckRT(view.writable() && view.length() == 2 && view[0].get() == -1);
  view[1] = 7;
  ZuCheckRT(data->values[2] == 7);
  auto read = field->get.get<Int8Vec>(static_cast<const Columns *>(&row), 0);
  ZuCheckRT(!read.writable());
  field->set.set<Int8Vec>(&row, 0, {});
  ZuCheckRT(row.bar.span().data() == data->values + 1 && row.bar.owner == data.ptr());
  auto labels = fields[1]->get.get<StringVec>(&row, 1);
  ZuCheckRT(!labels.writable() && labels[0].get().data() == data->text);

  auto saved = row;
  ZuCheckRT(saved.bar.span().data() == data->values + 1 && data->refCount() == 5);
  data = nullptr;
  row = {};
  ZuCheckRT(saved.bar[1] == 7 && saved.labels[0] == "abc");
  ZuCheckRT(!row.bar.length() && !row.bar.owner);
}

} // ArrayTest

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(ArrayTest::columns);
}

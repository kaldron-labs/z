//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZarrowTest_HH
#define ZarrowTest_HH

#include <zof/ZuTestUtil.hh>
#include <zof/Zarrow.hh>

namespace ZarrowTest {

using namespace Zarrow;
using Bytes = ZtBArray<ZtArrayHeapID<"Zarrow.Test">>;

template <typename T> T take(Result<T> object)
{
  if (object.template is<ZeException>()) {
    auto &e = object.template p<ZeException>();
    ZeLogBuf message;
    e.l(message, e);
    ZuTestUtil::log_(message);
    abort();
  }
  return ZuMv(object.template p<T>());
}

inline bool ok(Result<> result)
{
  if (result.is<ZeException>()) {
    auto &e = result.p<ZeException>();
    ZeLogBuf message;
    e.l(message, e);
    ZuTestUtil::log_(message);
    return false;
  }
  return true;
}

template <typename T, unsigned N> ZuBSpan raw(const T (&values)[N])
{
  return {reinterpret_cast<const uint8_t *>(values), sizeof(values)};
}

inline OutputFn collect(Bytes &dst)
{
  return OutputFn{[&dst](Buffer src, DoneFn done) {
    auto bytes = src.bytes();
    dst.append(bytes.data(), bytes.length());
    done(Result<>{});
  }};
}

inline SchemaRef tradeSchema(bool dict = false)
{
  Field fields[] = {
    {"price", ZfFieldTC::Int32}, {"venue", ZfFieldTC::String, dict}
  };
  return take(Schema::make(fields));
}

inline RecordBatch trade(SchemaRef schema, bool borrow = false, const char *venue = "XNAS")
{
  static constexpr int32_t prices[] = {95, ZuCmp<int32_t>::null(), 97};
  ZuCSpan strings[] = {venue, "", "BATS"};
  Columns columns;
  auto data = borrow ? Buffer{raw(prices)} : Buffer::copy(raw(prices));
  columns.push(take(Array::fixed(ZfFieldTC::Int32, 3, ZuMv(data))));
  auto labels = take(Array::copy(strings));
  if (schema->fields()[1].dictionary) {
    int32_t codes[] = {0, ZuCmp<int32_t>::null(), 2};
    columns.push(take(Array::indices(3, Buffer::copy(raw(codes)),
      take(Dictionary::make(ZuMv(labels), false)))));
  } else columns.push(ZuMv(labels));
  return take(RecordBatch::make(ZuMv(schema), 3, ZuMv(columns)));
}

} // ZarrowTest

#endif /* ZarrowTest_HH */

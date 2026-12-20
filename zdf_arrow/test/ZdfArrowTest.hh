//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfArrowTest_HH
#define ZdfArrowTest_HH

#include <zof/ZuTestUtil.hh>
#include <zof/ZdfArrow.hh>

namespace ZdfArrowTest {

using namespace ZdfArrow;
using Bytes = ZtBArray<ZtArrayHeapID<"ZdfArrow.Test">>;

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

#ifdef Zdf_TEST
inline constexpr bool instrumented = true;
#else
inline constexpr bool instrumented = false;
#endif

using Batch = ZmRef<Zdf::Table>;
using Column = ZmRef<Zdf::VColumn>;

template <typename T> struct Storage : public ZmHeap<Storage<T>>, public ZmPolymorph {
friend inline ZuStringT<"ZdfArrow.Test.Storage"> ZmHeapID(Storage *);

  ZtArray<T, ZtArrayHeapID<"ZdfArrow.Test.Values">>	values;
};

template <typename T>
Column column(ZuSpan<const T> values, uint64_t spare = 0)
{
  ZmRef<Storage<T>> owner = new Storage<T>;
  owner->values.append(values.data(), values.length());
  owner->values.length(values.length() + spare);
  auto p = owner->values.data();
  return new Zdf::Column<T>{{p, values.length()}, ZuMv(owner), values.length() + spare};
}

template <typename T, unsigned N>
Column column(const T (&values)[N], uint64_t spare = 0)
{
  return column<T>(ZuSpan<const T>{values}, spare);
}

template <typename T, unsigned N>
Column indexed(const T (&codes)[N], ZuSpan<const ZuCSpan> labels)
{
  auto result = column(codes);
  result->dictionary = column(labels);
  return result;
}

template <typename ...Cols>
Batch batch(uint64_t rows, Cols ...cols)
{
  Batch result = new Zdf::Table;
  result->rows = rows;
  (result->columns.push(ZuMv(cols)), ...);
  return result;
}

template <typename T>
ZuSpan<T> values(const Batch &batch, unsigned ordinal)
{
  return batch->columns[ordinal]->data.p<ZuSpan<T>>();
}

inline Metadata tradeMeta()
{
  static const FieldMeta fields[] = {
    {"price", ZfFieldTC::Int32Vec}, {"venue", ZfFieldTC::StringVec}
  };
  return {fields};
}

inline Batch trade(bool dictionary = false, const char *venue = "XNAS")
{
  int32_t prices[] = {95, ZuCmp<int32_t>::null(), 97};
  ZuCSpan strings[] = {venue, "", "BATS"};
  int32_t codes[] = {0, ZuCmp<int32_t>::null(), 2};
  return batch(3, column(prices, 1),
    dictionary ? indexed(codes, strings) : column(strings, 1));
}

} // ZdfArrowTest

#endif /* ZdfArrowTest_HH */

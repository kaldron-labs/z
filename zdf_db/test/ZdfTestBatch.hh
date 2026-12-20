//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#ifndef ZdfTestBatch_HH
#define ZdfTestBatch_HH

#include <zof/ZdfTable.hh>

namespace zdftest {

template <typename T>
struct Values : public ZmHeap<Values<T>>, public ZmPolymorph {
friend inline ZuStringT<"ZdfDB.Test.Values"> ZmHeapID(Values *);

  ZtArray<T, ZtArrayHeapID<"ZdfDB.Test.Slots">>	slots;
};

template <typename T>
ZuSpan<T> column(Zdf::Table &batch, uint64_t size)
{
  ZmRef<Values<T>> owner = new Values<T>{};
  owner->slots.length(size);
  ZuSpan<T> slots{owner->slots.data(), size};
  batch.columns.push(new Zdf::Column<T>{{slots.data(), batch.rows}, owner, size});
  return slots;
}

} // zdftest

#endif

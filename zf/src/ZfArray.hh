//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Runtime-typed columns and batches

#ifndef ZfArray_HH
#define ZfArray_HH

#ifndef ZfLib_HH
#include <zof/ZfLib.hh>
#endif

#include <zof/ZuDateTime.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuInt.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuString.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>

// - !dictionary means direct values, otherwise data contains integer indices
// - a dictionary contains direct values of any supported type
// - dictionary indices use their native null sentinel
// - dictionaries can be shared across columns and batches
using ZfVArrayData =
  ZuUnion<
    ZuSpan<int8_t>,
    ZuSpan<uint8_t>,
    ZuSpan<int16_t>,
    ZuSpan<uint16_t>,
    ZuSpan<int32_t>,
    ZuSpan<uint32_t>,
    ZuSpan<int64_t>,
    ZuSpan<uint64_t>,
    ZuSpan<int128_t>,
    ZuSpan<uint128_t>,
    ZuSpan<float>,
    ZuSpan<double>,
    ZuSpan<ZuDecimal>,
    ZuSpan<ZuTime>,
    ZuSpan<ZuDateTime>,
    ZuSpan<ZuCSpan>,
    ZuSpan<ZuBSpan>>;

// The caller supplies the owner of the column and any string or byte payloads.
struct ZfVArray : public ZmHeap<ZfVArray>, public ZmObject {
friend inline ZuStringT<"ZfVArray"> ZmHeapID(ZfVArray *);

  ZmRef<ZmPolymorph>	owner;
  ZmRef<const ZfVArray>	dictionary;	// optional
  ZfVArrayData		data;
};

// A direct column. ZfStruct borrows a ZuVArray view of the typed span.
template <typename T> struct ZfArray : public ZfVArray {
  ZfArray() { data = ZuSpan<T>{}; }
  ZfArray(ZuSpan<T> data_, ZmRef<ZmPolymorph> owner_) {
    data = owner_ ? data_ : ZuSpan<T>{};
    owner = ZuMv(owner_);
  }
  ZfArray(const ZfArray &a) : ZfArray{a.span(), a.owner} { }
  ZfArray &operator =(const ZfArray &a) {
    data = a.span();
    owner = a.owner;
    return *this;
  }

  decltype(auto) span(this auto &self) {
    return self.data.template p<ZuSpan<T>>();
  }
  uint64_t length() const { return span().length(); }
  decltype(auto) operator [](this auto &self, uint64_t i) {
    return self.span()[i];
  }

  struct Traits : public ZuBaseTraits<ZfArray> {
    using Elem = T;
    enum { IsArray = 1, IsSpan = 1 };
    static T *data(ZfArray &a) { return a.span().data(); }
    static const T *data(const ZfArray &a) { return a.span().data(); }
    static uint64_t length(const ZfArray &a) { return a.length(); }
  };
  friend Traits ZuTraitsType(ZfArray *);
};

using ZfVColumns = ZtArray<ZmRef<ZfVArray>, ZtArrayHeapID<"ZfVColumns">>;

struct ZfVBatch : public ZmHeap<ZfVBatch>, public ZmObject {
friend inline ZuStringT<"ZfVBatch"> ZmHeapID(ZfVBatch *);

  uint64_t	rows = 0;
  ZfVColumns	columns;
};

#endif // ZfArray_HH

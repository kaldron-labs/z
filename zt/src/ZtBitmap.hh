//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// variable-size heap-allocated bitmap
// - heap-allocated counterpart to ZuBitmap

#ifndef ZtBitmap_HH
#define ZtBitmap_HH

#ifndef ZtLib_HH
#include <zof/ZtLib.hh>
#endif

#include <zof/ZuInt.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuPrint.hh>
#include <zof/ZuBox.hh>
#include <zof/ZuBitmap.hh>
#include <zof/ZuDerive.hh>

#include <zof/ZtArray.hh>

namespace ZtBitmap_ {

template <ZuString HeapID>
struct Data {
  ZuDerive(Words, (ZtArray<uint64_t, ZtArrayHeapID<HeapID>>));
  enum { Fixed = 0 };

  enum { BitShift = 6 };
  enum { ByteShift = 3 };

  Words		data;

public:
  Data() = default;
  Data(const Data &b) = default;
  Data &operator =(const Data &b) = default;
  Data(Data &&b) = default;
  Data &operator =(Data &&b) = default;

  Data(unsigned n) {
    n = (n + 63)>>BitShift;
    data = Words(n);
    data.length(n);
    memset(&data[0], 0, n<<(BitShift - ByteShift));
  }

  // return length resulting from combining this with another instance
  // - ZtBitmap grows as necessary to match
  unsigned combine(const Data &b) {
    unsigned l = data.length();
    unsigned r = b.data.length();
    if (l < r) {
      data.length(r);
      memset(&data[l], 0, (r - l)<<(BitShift - ByteShift));
    }
    return r;
  }

  unsigned length() const {
    return data.length()<<BitShift;
  }
  void length(unsigned n) {
    n = (n + 63)>>BitShift;
    unsigned o = data.length();
    if (n <= o) {
      if (n < o) data.length(n);
      return;
    }
    data.length(n);
    memset(&data[o], 0, (n - o)<<(BitShift - ByteShift));
  }
};

template <ZuString HeapID>
struct Bitmap : public ZuBitmap_::Bitmap_<Data<HeapID>> {
  ZuDerive_(Bitmap, ZuBitmap_::Bitmap_<Data<HeapID>>)
};

} // ZtBitmap_

template <ZuString HeapID>
using ZtBitmapT = ZtBitmap_::Bitmap<HeapID>;

using ZtBitmap = ZtBitmapT<"ZtBitmap">;

#endif /* ZtBitmap_HH */

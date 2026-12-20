//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// monomorphic (type-erased) series data columns and batches

#ifndef ZdfTable_HH
#define ZdfTable_HH

#ifndef ZdfLib_HH
#include <zof/ZdfLib.hh>
#endif

#include <string.h>

#include <zof/ZuDateTime.hh>
#include <zof/ZuDecimal.hh>
#include <zof/ZuInt.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuString.hh>
#include <zof/ZuTime.hh>
#include <zof/ZuTraits.hh>
#include <zof/ZuUnion.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmHeap.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmPolymorph.hh>
#include <zof/ZmRef.hh>

#include <zof/ZtArray.hh>

namespace Zdf {

// - !dictionary means direct values, otherwise data contains integer indices
// - a dictionary contains direct values of any supported type
// - dictionary indices use their native null sentinel
// - dictionaries can be shared across columns and batches
using VColumnData =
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

// The owner backs all size slots. Only the published prefix is readable.
// Payloads referenced by string and byte descriptors can borrow callback scratch.
struct VColumn : public ZmHeap<VColumn>, public ZmObject {
friend inline ZuStringT<"Zdf.VColumn"> ZmHeapID(VColumn *);

  ZmRef<ZmPolymorph>	owner;
  ZmRef<const VColumn>	dictionary;	// optional
  VColumnData		data;
  uint64_t		size = 0;

  // Requires exclusive descriptors and separate, stable destination storage.
  template <
    typename T, typename NTP,
    ZuIfT<ZuIsSame<T, char>{} || ZuIsSame<T, uint8_t>{}, int> = 0>
  void retain(ZtArray<T, NTP> &dest) {
    auto copy = [&dest]<typename Span>(ZuSpan<Span> spans) {
      uint64_t total = 0;
      for (auto span : spans) {
	ZmAssert_(span.length() <= INT64_MAX - total);
	total += span.length();
      }
      dest.length(total, false);
      auto ptr = reinterpret_cast<ZuStrip<typename Span::T> *>(dest.data());
      for (auto &span : spans) {
	if (!span.data()) continue;
	auto length = span.length();
	if (length) memcpy(ptr, span.data(), length);
	span = Span{ptr, length};
	ptr += length;
      }
    };
    if (data.is<ZuSpan<ZuCSpan>>()) copy(data.p<ZuSpan<ZuCSpan>>());
    else if (data.is<ZuSpan<ZuBSpan>>()) copy(data.p<ZuSpan<ZuBSpan>>());
  }
};

// A direct column.
template <typename T> struct Column : public VColumn {
  Column() { data = ZuSpan<T>{}; }
  Column(ZuSpan<T> data_, ZmRef<ZmPolymorph> owner_) :
    Column{data_, ZuMv(owner_), data_.length()} { }
  Column(ZuSpan<T> data_, ZmRef<ZmPolymorph> owner_, uint64_t size_) {
    ZmAssert_(owner_);
    ZmAssert_(data_.length() <= size_);
    ZmAssert_(!size_ || data_.data());
    size = size_;
    data = data_;
    owner = ZuMv(owner_);
  }
  Column(const Column &a) { *this = a; }
  Column &operator =(const Column &a) {
    size = a.size;
    data = a.span();
    dictionary = a.dictionary;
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

  struct Traits : public ZuBaseTraits<Column> {
    using Elem = T;
    enum { IsArray = 1, IsSpan = 1 };
    static T *data(Column &a) { return a.span().data(); }
    static const T *data(const Column &a) { return a.span().data(); }
    static uint64_t length(const Column &a) { return a.length(); }
  };
  friend Traits ZuTraitsType(Column *);
};

using Columns = ZtArray<ZmRef<VColumn>, ZtArrayHeapID<"Zdf.Columns">>;

struct Table : public ZmHeap<Table>, public ZmObject {
friend inline ZuStringT<"Zdf.Batch"> ZmHeapID(Table *);

  uint64_t	rows = 0;
  Columns	columns;
};

} // namespace Zdf

#endif // ZdfTable_HH

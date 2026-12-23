//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <iostream>

#include <zof/ZuTestUtil.hh>
#include <zof/ZuAssert.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuStream.hh>
#include <zof/ZuUnroll.hh>
#include <zof/ZuDemangle.hh>
#include <zof/ZuSeq.hh>
#include <zof/ZuTL.hh>
#include <zof/ZuString.hh>

using namespace ZuTestUtil;

#define DEFINE(ID, I_) \
struct ID { enum { I = I_ }; static const char *id() { return #ID; } }

DEFINE(A, 3);
DEFINE(B, 2);
DEFINE(C, 1);
DEFINE(D, 5);
DEFINE(E, 4);

template <typename T> struct Index : public ZuUnsigned<T::I> { };

using Sorted = ZuTypeSort<Index, A, B, C, D, E>;

template <typename T> struct Wrap { };
template <typename T> struct IsIntegralT : public ZuBool<ZuTraits<T>::IsIntegral> { };

using TL = ZuTypeList<int, double, char>;
using TLMap = ZuTypeMap<Wrap, TL>;
using TLGrep = ZuTypeGrep<IsIntegralT, TL>;
using TLHead = ZuTypeHead<2, TL>;
using TLTail = ZuTypeTail<1, TL>;
using TLConcat = ZuTypeConcat<
  ZuTypeList<int, double>, ZuTypeList<char, long>>;
using TLConcatNested = ZuTypeConcat<
  ZuTypeList<ZuTypeList<int, double>>, ZuTypeList<char, long>>;
using TLApply = ZuTypeApply<ZuTypeList, TL>;
using TLApplyNested = ZuTypeApply<
  ZuTypeList, ZuTypeList<ZuTypeList<int, double>>>;
using TLUnique = ZuTypeUnique<int, double, int, char, double>;
using TLUniqueList = ZuTypeUnique<ZuTypeList<int, double, int, char, double>>;

ZuAssert((ZuIsSame<ZuType<0, int, double, char>, int>{}));
ZuAssert((ZuIsSame<ZuType<1, int, double, char>, double>{}));
ZuAssert((ZuIsSame<ZuType<2, int, double, char>, char>{}));
ZuAssert((ZuIsSame<ZuType<0, TL>, int>{}));
ZuAssert((ZuIsSame<ZuType<1, TL>, double>{}));
ZuAssert((ZuIsSame<ZuType<2, TL>, char>{}));
ZuAssert((ZuIsSame<ZuType<0, const int>, const int>{}));
ZuAssert((ZuIsSame<ZuType<0, ZuTypeList<TL>>, TL>{}));
ZuAssert((ZuIsSame<ZuType<2, int &, const int &&, int &>, int &>{}));
ZuAssert((ZuIsSame<ZuType<1, ZuTypeList<int &, const int &&>>, const int &&>{}));

template <unsigned ...I>
static constexpr bool selectAll(ZuSeq<I...>) {
  using List = ZuTypeList<ZuUnsigned<I>...>;
  return (ZuIsSame<ZuType<I, List>, ZuUnsigned<I>>{} && ...);
}
ZuAssert(selectAll(ZuMkSeq<128>{}));

ZuAssert(TLMap::N == 3);
ZuAssert(TLGrep::N == 2);
ZuAssert(TLHead::N == 2);
ZuAssert(TLTail::N == 2);
ZuAssert((ZuIsSame<TLConcat, ZuTypeList<int, double, char, long>>{}));
ZuAssert((ZuIsSame<TLConcatNested,
  ZuTypeList<ZuTypeList<int, double>, char, long>>{}));
ZuAssert((ZuIsSame<TLApply, TL>{}));
ZuAssert((ZuIsSame<TLApplyNested,
  ZuTypeList<ZuTypeList<int, double>>>{}));
ZuAssert((ZuIsSame<TLUnique, ZuTypeList<int, double, char>>{}));
ZuAssert((ZuIsSame<TLUniqueList, TLUnique>{}));

using ConvertFrom = ZuTypeList<short, int>;
using ConvertTo = ZuTypeList<int, long>;
ZuAssert((ZuTLConverts<ConvertFrom, ConvertTo>{}));
ZuAssert((ZuTLConstructs<ConvertFrom, ConvertTo>{}));

struct X {
  int i = 42, j = 43, k = 44;

  X() = default;
  X(int j_, int k_) : j{j_}, k{k_} { }
};

int main(int argc, char **argv)
{
  parse(argc, argv);

  ZuTestMain();

  {
    ZuCArray<32> buf;
    ZuStream s(buf.span());
    ZuUnroll::all<Sorted>([&s]<typename T>() {
      s << T::I << ':' << T::id() << '|';
    });
    s.finish(buf);
    ZuCHECK(buf == "1:C|2:B|3:A|4:E|5:D|");
    X x;
    // X y = x;
    [[maybe_unused]] X z{x};
    X q;
    q = x;
  }
  {
    ZuCArray<32> buf;
    ZuStream s(buf.span());
    ZuUnroll::all<4>([&s](auto i) { s << i() << '|'; });
    s.finish(buf);
    ZuCHECK(buf == "0|1|2|3|");
    ZuCHECK(ZuUnroll::all<4>(0, [](auto i, int j) {
      return j + 1;
    }) == 4);
  }
  {
    ZuCArray<32> buf;
    ZuStream s(buf.span());
    ZuUnroll::all<ZuTypeRev<ZuSeqTL<ZuMkSeq<4>>>>([&s]<typename I>() {
      s << I{}() << '|';
    });
    s.finish(buf);
    ZuCHECK(buf == "3|2|1|0|");
  }
  {
    ZuCArray<32> buf;
    ZuStream s(buf.span());
    ZuUnroll::all<ZuTypeTail<1, ZuSeqTL<ZuMkSeq<4>>>>([&s]<typename I>() {
      s << I{}() << '|';
    });
    s.finish(buf);
    ZuCHECK(buf == "1|2|3|");
  }
  {
    ZuCArray<32> buf;
    ZuStream s(buf.span());
    ZuUnroll::all<ZuTypeHead<3, ZuSeqTL<ZuMkSeq<4>>>>([&s]<typename I>() {
      s << I{}() << '|';
    });
    s.finish(buf);
    ZuCHECK(buf == "0|1|2|");
  }
  {
    ZuCArray<32> buf;
    ZuStream s(buf.span());
    ZuUnroll::all<ZuTypeRepeat<3, ZuInt<42>>>([&s]<typename I>() {
      s << I{}() << '|';
    });
    s.finish(buf);
    ZuCHECK(buf == "42|42|42|");
  }
  {
    using TL = ZuStringTL<"foo", "bar", "baz">;
    using Bar = ZuStringT<"bar">;
    ZuCHECK((ZuTypeIndex<Bar, TL>{}() == 1));
  }
  {
    using Foo = ZuTypeList<ZuStringT<"foo">, ZuStringT<"one">>;
    using Bar = ZuTypeList<ZuStringT<"bar">, ZuStringT<"two">>;
    using TL = ZuTypeList<Foo, Bar>;
    ZuCHECK((ZuTypeIndex<Foo, TL>{}() == 0));
    ZuCHECK((ZuTypeIndex<Bar, TL>{}() == 1));
    ZuCHECK((ZuTypeIndex<Bar, Foo, Bar>{}() == 1));
  }
}

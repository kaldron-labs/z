//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z library compile-time numerical sequence

#ifndef ZuSeq_HH
#define ZuSeq_HH

#ifndef ZuLib_HH
#include <zof/ZuLib.hh>
#endif

#include <zof/ZuTL.hh>

template <unsigned> struct ZuString;
namespace Zu_ { template <typename, unsigned> struct Array; }

// main template
template <unsigned ...I> struct ZuSeq {
  enum { N = sizeof...(I) };
  template <unsigned ...I_>
  using Unshift = ZuSeq<I_..., I...>;
  template <unsigned ...I_>
  using Push = ZuSeq<I..., I_...>;

  // Sparse values (including zero) require storage proportional to the count.
  static constexpr bool unique = []() consteval {
    constexpr unsigned values[] = {I..., 0};
    constexpr unsigned capacity = 2*N + 1;
    unsigned slots[capacity]{};
    for (unsigned n = 0; n < N; ++n) {
      unsigned i = values[n] % capacity;
      while (slots[i]) {
	if (values[slots[i] - 1] == values[n]) return false;
	if (++i == capacity) i = 0;
      }
      slots[i] = n + 1;
    }
    return true;
  }();
};

// generate unsigned sequence [0, N) without instantiating intermediate packs
#ifdef __clang__
template <typename, unsigned ...I> using ZuMkSeq_ = ZuSeq<I...>;
template <unsigned N> using ZuMkSeq = __make_integer_seq<ZuMkSeq_, unsigned, N>;
#else
template <unsigned N> using ZuMkSeq = ZuSeq<__integer_pack(N)...>;
#endif

// convert ZuSeq to a uint64_t bitmap
template <typename> struct ZuSeqBitmap_;
template <>
struct ZuSeqBitmap_<ZuSeq<>> {
  static constexpr uint64_t bits() { return 0; }
};
template <unsigned I>
struct ZuSeqBitmap_<ZuSeq<I>> {
  static constexpr uint64_t bits() { return uint64_t(1)<<I; }
};
template <unsigned I, unsigned ...Seq>
struct ZuSeqBitmap_<ZuSeq<I, Seq...>> {
  static constexpr uint64_t bits() {
    return (uint64_t(1)<<I) | ZuSeqBitmap_<ZuSeq<Seq...>>::bits();
  }
};
template <typename Seq>
constexpr uint64_t ZuSeqBitmap() { return ZuSeqBitmap_<Seq>::bits(); }
// ... and back again
template <typename, unsigned Bit, uint64_t V, bool = (V & (uint64_t(1)<<Bit))>
struct ZuBitmapSeq_;
template <typename Seq, unsigned Bit>
struct ZuBitmapSeq_<Seq, Bit, uint64_t(0), false> { using T = Seq; };
template <typename Seq, unsigned Bit, uint64_t V>
struct ZuBitmapSeq_<Seq, Bit, V, false> {
  using T = ZuBitmapSeq_<
    Seq, Bit + 1, V & ~(uint64_t(1)<<Bit)>::T;
};
template <unsigned ...Seq, unsigned Bit, uint64_t V>
struct ZuBitmapSeq_<ZuSeq<Seq...>, Bit, V, true> {
  using T = ZuBitmapSeq_<
    ZuSeq<Seq..., Bit>, Bit + 1, V & ~(uint64_t(1)<<Bit)>::T;
};
template <uint64_t V>
using ZuBitmapSeq = ZuBitmapSeq_<ZuSeq<>, 0, V>::T;

// convert ZuSeq to typelist
template <typename> struct ZuSeqTL_;
template <> struct ZuSeqTL_<ZuSeq<>> { using T = ZuTypeList<>; };
template <unsigned I> struct ZuSeqTL_<ZuSeq<I>> {
  using T = ZuTypeList<ZuUnsigned<I>>;
};
template <unsigned I, unsigned ...Seq>
struct ZuSeqTL_<ZuSeq<I, Seq...>> {
  using T = ZuTypeList<ZuUnsigned<I>>::template Push<
    typename ZuSeqTL_<ZuSeq<Seq...>>::T>;
};
template <typename Seq> using ZuSeqTL = ZuSeqTL_<Seq>::T;
// ... and back again
template <typename ...Seq> struct ZuTLSeq_ { using T = ZuSeq<Seq{}...>; };
template <typename ...Seq>
struct ZuTLSeq_<ZuTypeList<Seq...>> : public ZuTLSeq_<Seq...> { };
template <typename ...Seq> using ZuTLSeq = ZuTLSeq_<Seq...>::T;

// convert ZuSeq to ZuString
template <typename> struct ZuSeqString_;
template <unsigned ...Seq>
struct ZuSeqString_<ZuSeq<Seq...>> {
  static constexpr auto string() {
    return ZuString<sizeof...(Seq) + 1>({ Seq..., 0 });
  }
};
template <typename Seq>
constexpr auto ZuSeqString() { return ZuSeqString_<Seq>::string(); }
// ... and back again
template <auto, unsigned> struct ZuStringSeq_;
template <auto S> struct ZuStringSeq_<S, 0> { using T = ZuSeq<>; };
template <auto S> struct ZuStringSeq_<S, 1> { using T = ZuSeq<>; };
template <auto S> struct ZuStringSeq_<S, 2> { using T = ZuSeq<S[0]>; };
template <auto S, unsigned N> struct ZuStringSeq_ {
  using T = ZuStringSeq_<S, N - 1>::T::template Push<S[N - 2]>;
};
template <ZuString S>
using ZuStringSeq = ZuStringSeq_<S, S.length()>::T;

// convert ZuSeq to ZuArray
template <typename, typename> struct ZuSeqArray_;
template <unsigned ...Seq, typename Elem>
struct ZuSeqArray_<ZuSeq<Seq...>, Elem> {
  static constexpr auto array() {
    return Zu_::Array<Elem, sizeof...(Seq)>({ Seq... });
  }
};
template <typename Seq, typename Elem>
constexpr auto ZuSeqArray() { return ZuSeqArray_<Seq, Elem>::array(); }
// ... and back again
template <auto, unsigned> struct ZuArraySeq_;
template <auto A> struct ZuArraySeq_<A, 0> { using T = ZuSeq<>; };
template <auto A> struct ZuArraySeq_<A, 1> { using T = ZuSeq<A[0]>; };
template <auto A, unsigned N> struct ZuArraySeq_ {
  using T = ZuArraySeq_<A, N - 1>::T::template Push<A[N - 1]>;
};
template <Zu_::Array A>
using ZuArraySeq = ZuArraySeq_<A, A.length()>::T;

// min/max of a numerical sequence
template <typename> struct ZuMin;
template <> struct ZuMin<ZuSeq<>> : public ZuUnsigned<UINT_MAX> { };
template <unsigned I> struct ZuMin<ZuSeq<I>> : public ZuUnsigned<I> { };
template <unsigned I, unsigned J>
struct ZuMin<ZuSeq<I, J>> : public ZuUnsigned<(I < J) ? I : J> { };
template <unsigned I, unsigned J, unsigned ...Seq>
struct ZuMin<ZuSeq<I, J, Seq...>> :
    public ZuMin<ZuSeq<((I < J) ? I : J), Seq...>> { };

template <typename> struct ZuMax;
template <> struct ZuMax<ZuSeq<>> : public ZuUnsigned<0> { };
template <unsigned I> struct ZuMax<ZuSeq<I>> : public ZuUnsigned<I> { };
template <unsigned I, unsigned J>
struct ZuMax<ZuSeq<I, J>> : public ZuUnsigned<(I > J) ? I : J> { };
template <unsigned I, unsigned J, unsigned ...Seq>
struct ZuMax<ZuSeq<I, J, Seq...>> :
    public ZuMax<ZuSeq<((I > J) ? I : J), Seq...>> { };

// ZuSeqCall<Axor, N>(value, lambda)
// invokes lambda(Axor.operator ()<I>(value), ...) for I in [0,N)
template <auto Axor, typename Seq, typename T> struct ZuSeqCall_;
template <auto Axor, unsigned ...I, typename T>
struct ZuSeqCall_<Axor, ZuSeq<I...>, T> {
  template <typename L>
  static decltype(auto) fn(const T &v, L &&l) {
    return ZuFwd<L>(l)(Axor.template operator ()<I>(v)...);
  }
  template <typename L>
  static decltype(auto) fn(T &v, L &&l) {
    return ZuFwd<L>(l)(Axor.template operator()<I>(v)...);
  }
  template <typename L>
  static decltype(auto) fn(T &&v, L &&l) {
    return ZuFwd<L>(l)(Axor.template operator()<I>(ZuMv(v))...);
  }
};
template <unsigned N, auto Axor = ZuDefaultAxor(), typename T, typename L>
inline decltype(auto) ZuSeqCall(T &&v, L &&l) {
  return ZuSeqCall_<Axor, ZuMkSeq<N>, ZuDecay<T>>::fn(ZuFwd<T>(v), ZuFwd<L>(l));
}

#endif /* ZuSeq_HH */

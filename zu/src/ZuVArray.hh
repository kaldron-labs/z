//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// monomorphic (type-erased) meta-array
// - uses function pointers to wrap any array type into a single
//   realized type for compiled interfaces

#ifndef ZuVArray_HH
#define ZuVArray_HH

#ifndef ZuLib_HH
#include <zof/ZuLib.hh>
#endif

#include <iterator>

#include <zof/ZuCmp.hh>
#include <zof/ZuFmt.hh>
#include <zof/ZuIter.hh>

namespace ZuVArray_ {

struct View { };

template <typename A, typename E, typename = void>
struct CanGrow : public ZuFalse { };
template <typename A, typename E>
struct CanGrow<A, E, decltype(
  ZuDeclVal<A &>().push(ZuDeclVal<E>()),
  ZuDeclVal<A &>().length(uint64_t{}), void())> : public ZuTrue { };

template <typename A, typename = void>
struct InitLength : public ZuFalse { };
template <typename A>
struct InitLength<A, decltype(
  ZuDeclVal<A &>().length(uint64_t{}, true), void())> : public ZuTrue { };

// Convert the input before calling this function, since growth can relocate
// the backing elements.
template <typename A, typename E>
uint64_t write(A &array, uint64_t i, E &&elem) {
  uint64_t n = ZuTraits<A>::length(array);
  if (i < n) {
    array[i] = ZuFwd<E>(elem);
  } else if constexpr (CanGrow<A, E>{}) {
    using Size = decltype(array.length());
    // Dynamic arrays reserve the top bit of their 64-bit length.
    constexpr uint64_t limit = sizeof(Size) >= sizeof(uint64_t) ?
      (uint64_t(-1) >> 1)/sizeof(typename ZuTraits<A>::Elem) : static_cast<Size>(-1);
    if (i >= limit) return n;
    if (i == n) {
      array.push(ZuFwd<E>(elem));
    } else {
      if constexpr (InitLength<A>{})
	array.length(i + 1, true);
      else
	array.length(static_cast<Size>(i + 1));
      if (i < array.length()) array[i] = ZuFwd<E>(elem);
    }
  }
  return ZuTraits<A>::length(array);
}

template <typename Array_>
class Elem {
public:
  using Array = Array_;
  using T = Array::T;
  static constexpr bool Mutable = Array::Mutable;
  using R = Array::R;
  using U = ZuUnder<R>;

  Elem() = delete;
  Elem(Array &array_, uint64_t i_) : m_array{array_}, m_i{i_} { }
  Elem(const Elem &) = default;
  Elem &operator =(ZuIf<Mutable, const Elem &, View> r) {
    return operator =(T(r.get()));
  }
  Elem(Elem &&) = default;

  R get() const;

  operator R() const { return get(); }
  template <typename _ = T, ZuNotSame<U, _, int> = 0>
  operator U() const { return get(); }

  template <typename A = Array, ZuIfT<Mutable && ZuIsSame<A, Array>{}, int> = 0>
  Elem &operator =(T v);

  bool equals(const Elem &r) const { return get() == r.get(); }
  int cmp(const Elem &r) const { return ZuCmp<T>::cmp(get(), r.get()); }
  friend inline bool
  operator ==(const Elem &l, const Elem &r) { return l.equals(r); }
  friend inline int
  operator <=>(const Elem &l, const Elem &r) { return l.cmp(r); }

  bool operator !() const { return !get(); }

  template <typename ...Args>
  decltype(auto) operator [](Args &&...args) const {
    return get().operator [](ZuFwd<Args>(args)...);
  }

  // traits
  using Traits = ZuWrapTraits<Elem, R>;
  friend Traits ZuTraitsType(Elem *);

  // underlying type
  friend R ZuUnderType(Elem *);

private:
  Array		&m_array;
  uint64_t	m_i;
};

template <typename T, bool Mutable>
struct Array_SetFn {
  using SetFn = uint64_t (*)(void *, uint64_t, T);
  using BoundSetFn = uint64_t (*)(void *, uint64_t, T, const void *);

  SetFn		setFn = nullptr;
  BoundSetFn	boundSetFn = nullptr;
  const void	*context = nullptr;
};
template <typename T>
struct Array_SetFn<T, false> { };

template <typename T_, bool Mutable_ = true, typename R_ = T_>
class Array : public View, private Array_SetFn<T_, Mutable_> {
public:
  using T = T_;
  static constexpr bool Mutable = Mutable_;
  using R = R_;
  using SetFn_ = Array_SetFn<T, Mutable>;
  using Elem = ZuVArray_::Elem<Array>;

friend Elem;
template <typename, bool, typename> friend class Array;

  template <typename Array_, ZuIfT<!ZuIs_<Array_, View>{}, int> = 0>
  Array(const Array_ &array) noexcept :
    m_ptr{readPtr(&array)},
    m_length{ZuTraits<Array_>::length(array)},
    m_getFn{[](const void *ptr, uint64_t i) -> R {
      return (*static_cast<const Array_ *>(ptr))[i];
    }} { }

  template <
    typename Array_,
    ZuIfT<
      Mutable && !ZuIsConst<Array_>{} && !ZuIs_<Array_, View>{}, int> = 0>
  Array(Array_ &array) noexcept :
    SetFn_{[](void *ptr, uint64_t i, T elem) -> uint64_t {
      using E = ZuTraits<Array_>::Elem;
      return write(*static_cast<Array_ *>(ptr), i, E(ZuMv(elem)));
    }},
    m_ptr{&array},
    m_length{ZuTraits<Array_>::length(array)},
    m_getFn{[](const void *ptr, uint64_t i) -> R {
      return (*static_cast<const Array_ *>(ptr))[i];
    }} { }

  template <typename Array_, typename GetFn_>
  Array(Array_ &array, uint64_t length, GetFn_ getFn) noexcept :
    m_ptr{readPtr(&array)},
    m_length{length},
    m_getFn{getFn} { }

  template <
    typename Array_, typename GetFn_, typename SetFn__,
    ZuIfT<Mutable && !ZuIsConst<Array_>{}, int> = 0>
  Array(Array_ &array, uint64_t length, GetFn_ getFn, SetFn__ setFn) noexcept :
    SetFn_{setFn},
    m_ptr{&array},
    m_length{length},
    m_getFn{getFn} { }

  template <
    typename Array_, typename GetFn_, typename SetFn__,
    ZuIfT<Mutable && !ZuIsConst<Array_>{}, int> = 0>
  Array(
    Array_ &array, uint64_t length, GetFn_ getFn, SetFn__ setFn,
    const void *context) noexcept :
    SetFn_{nullptr, setFn, context},
    m_ptr{&array},
    m_length{length},
    m_getFn{getFn} { }

  Array() = default;
  Array(const Array &) = default;
  template <bool M, ZuIfT<M != Mutable, int> = 0>
  Array(const Array<T, M, R> &view) noexcept :
    m_ptr{readPtr(view.m_ptr)}, m_length{view.m_length}, m_getFn{view.m_getFn} { }
  Array &operator =(const Array &) = default;
  Array(Array &&) = default;
  Array &operator =(Array &&) = default;
  ~Array() = default;

  uint64_t length() const { return m_length; }
  bool writable() const {
    if constexpr (Mutable) return SetFn_::setFn || SetFn_::boundSetFn;
    return false;
  }
  void readOnly() {
    if constexpr (Mutable) static_cast<SetFn_ &>(*this) = {};
  }

  const Elem operator[](uint64_t i) const {
    return {const_cast<Array &>(*this), i};
  }
  Elem operator[](uint64_t i) { return {*this, i}; }

// iteration - all() is const by default, all<true>() is mutable
  template <bool _ = false, typename L, ZuIfT<!_, int> = 0>
  void all(L &&l) const {
    for (uint64_t i = 0, n = m_length; i < n; i++) ZuFwd<L>(l)((*this)[i]);
  }
  template <bool _, typename L, ZuIfT<_, int> = 0>
  void all(L &&l) {
    for (uint64_t i = 0, n = m_length; i < n; i++) ZuFwd<L>(l)((*this)[i]);
  }

// find element - lambda should return true on match
  template <typename L>
  int64_t find(L &&l) const {
    for (uint64_t i = 0, n = m_length; i < n; i++)
      if (ZuFwd<L>(l)((*this)[i])) return i;
    return -1;
  }

// match at start
  template <typename A>
  bool match(const A &a) const {
    uint64_t n = ZuTraits<A>::length(a);
    if (m_length < n) return false;
    for (uint64_t i = 0; i < n; i++)
      if (!(R((*this)[i]) == a[i])) return false;
    return true;
  }

  bool equals(const Array &r) const {
    if (this == &r) return true;
    uint64_t l = length();
    uint64_t n = r.length();
    if (l != n) return false;
    for (uint64_t i = 0; i < n; i++)
      if (R((*this)[i]) != R(r[i])) return false;
    return true;
  }
  int cmp(const Array &r) const {
    if (this == &r) return 0;
    uint64_t ln = m_length;
    uint64_t rn = r.m_length;
    uint64_t n = ln < rn ? ln : rn;
    for (uint64_t i = 0; i < n; i++)
      if (int j = ZuCmp<T>::cmp(R((*this)[i]), R(r[i]))) return j;
    return ZuCompare(ln, rn);
  }
  friend inline bool
  operator ==(const Array &l, const Array &r) { return l.equals(r); }
  friend inline bool
  operator <(const Array &l, const Array &r) { return l.cmp(r) < 0; }
  friend inline int
  operator <=>(const Array &l, const Array &r) { return l.cmp(r); }

  bool operator !() const { return !m_length; }
  ZuOpBool

  using iterator = ZuIter<Array, Elem>;
  using const_iterator = ZuIter<const Array, const Elem>;
  using iterator_category = std::random_access_iterator_tag;
  const_iterator begin() const { return const_iterator{*this, 0}; }
  const_iterator end() const { return const_iterator{*this, m_length}; }
  const_iterator cbegin() const { return const_iterator{*this, 0}; }
  const_iterator cend() const { return const_iterator{*this, m_length}; }
  iterator begin() { return iterator{*this, 0}; }
  iterator end() { return iterator{*this, m_length}; }

private:
  R get(uint64_t i) const { return (*m_getFn)(m_ptr, i); }
  void set(uint64_t i, T &&v) {
    if (SetFn_::setFn)
      m_length = SetFn_::setFn(m_ptr, i, ZuMv(v));
    else if (SetFn_::boundSetFn)
      m_length = SetFn_::boundSetFn(m_ptr, i, ZuMv(v), SetFn_::context);
  }

  using Ptr = ZuIf<Mutable, void *, const void *>;
  using GetFn = R (*)(const void *, uint64_t);

  static Ptr readPtr(const void *ptr) {
    if constexpr (Mutable)
      return const_cast<void *>(ptr);
    else
      return ptr;
  }

  Ptr		m_ptr = nullptr;
  uint64_t	m_length = 0;
  GetFn		m_getFn = nullptr;
};

template <typename Array>
inline Array::R Elem<Array>::get() const {
  return m_array.get(m_i);
}

template <typename Array>
template <typename A, ZuIfT<Elem<Array>::Mutable && ZuIsSame<A, Array>{}, int>>
inline Elem<Array> &
Elem<Array>::operator =(Array::T v) {
  m_array.set(m_i, ZuMv(v));
  return *this;
}

} // ZuVArray_

template <typename T, bool Mutable = true, typename R = T>
using ZuVArray = ZuVArray_::Array<T, Mutable, R>;

#endif /* ZuVArray_HH */

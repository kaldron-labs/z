//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// generic blocking call to async function with continuation
// - consolidates thread-local semaphore usage into a single instance
// Each wait keeps the borrowed storage alive until its matching post.

#ifndef ZmBlock_HH
#define ZmBlock_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuTuple.hh>

#include <zof/ZmSemaphore.hh>
#include <zof/ZmSpecific.hh>
#include <zof/ZmScratch.hh>
#include <zof/ZmVHeap.hh>

// @z{push; disable: escaping_callback_borrow}

namespace ZmBlock_ {
  inline ZmSemaphore &sem() { return ZmTLS<ZmSemaphore, sem>(); }

  using VHeap = ZmVHeap<"ZmBlock">;
}

template <typename ...Args> struct ZmBlock {
  using R = ZuTuple<Args...>;
  template <typename L>
  R operator ()(L &&l /* @z{nr} */) const {
    R r;
    auto &sem = ZmBlock_::sem();
    ZuFwd<L>(l)([&sem, &r](Args... args) mutable {
      r = ZuMvTuple(ZuMv(args)...);
      sem.post();
    });
    sem.wait();
    return r;
  }
  template <typename L, typename Reduce>
  R operator ()(unsigned n, L &&l /* @z{nr} */, Reduce &&reduce /* @z{nr} */) const {
    auto r = ZmScratch(R, n, ZmBlock_::VHeap);
    auto &sem = ZmBlock_::sem();
    for (unsigned i = 0; i < n; i++) {
      auto ptr = r.push();
      l(i, [&sem, ptr](Args... args) mutable {
	new (ptr) R{ZuMvTuple(ZuMv(args)...)};
	sem.post();
      });
    }
    for (unsigned i = 0; i < n; i++) sem.wait();
    for (unsigned i = 1; i < n; i++) reduce(r[0], r[i]);
    return r[0];
  }
};
template <typename Arg> struct ZmBlock<Arg> {
  using R = Arg;
  template <typename L>
  R operator ()(L &&l /* @z{nr} */) const {
    R r;
    auto &sem = ZmBlock_::sem();
    ZuFwd<L>(l)([&sem, &r](Arg arg) mutable {
      r = ZuMv(arg);
      sem.post();
    });
    sem.wait();
    return r;
  }
  template <typename L, typename Reduce>
  R operator ()(unsigned n, L &&l /* @z{nr} */, Reduce &&reduce /* @z{nr} */) const {
    auto r = ZmScratch(R, n, ZmBlock_::VHeap);
    auto &sem = ZmBlock_::sem();
    for (unsigned i = 0; i < n; i++) {
      auto ptr = r.push();
      l(i, [&sem, ptr](Arg arg) mutable {
	new (ptr) R{ZuMv(arg)};
	sem.post();
      });
    }
    for (unsigned i = 0; i < n; i++) sem.wait();
    for (unsigned i = 1; i < n; i++) reduce(r[0], r[i]);
    return r[0];
  }
};
template <> struct ZmBlock<> {
  template <typename L>
  void operator ()(L &&l /* @z{nr} */) const {
    auto &sem = ZmBlock_::sem();
    ZuFwd<L>(l)([&sem]() mutable { sem.post(); });
    sem.wait();
    return;
  }
  template <typename L>
  void operator ()(unsigned n, L &&l /* @z{nr} */) const {
    auto &sem = ZmBlock_::sem();
    for (unsigned i = 0; i < n; i++)
      l(i, [&sem]() mutable { sem.post(); });
    for (unsigned i = 0; i < n; i++) sem.wait();
    return;
  }
};

// @z{pop}

#endif /* ZmBlock_HH */

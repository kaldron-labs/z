//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// high precision timer

#ifndef ZmTime_HH
#define ZmTime_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZuTime.hh>

namespace Zm {

#ifndef _WIN32
inline ZuTime now() {
  timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  return ZuTime{t};
}
#else
ZmExtern ZuTime now();
#endif

template <typename T>
inline ZuTime::MatchInt<T, ZuTime>::T
now(T d) { ZuTime t = now(); return t += d; }
inline ZuTime now(const ZuTime &d) { ZuTime t = now(); return t += d; }

// Monotonic nanoseconds, comparable within the current process lifetime.
// Zero indicates that a reading could not be obtained.
ZmExtern uint64_t monotonicNS();

ZmExtern void sleep(ZuTime);

#ifdef _WIN32
ZmExtern uint64_t cpuFreq();
#endif

} // Zm

#endif /* ZmTime_HH */

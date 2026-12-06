//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef global_HH
#define global_HH

#include <zof/ZmAtomic.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmPLock.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmTimeInterval.hh>

class Global {
  Global() :
    m_recvRequests(0), m_recvBytes(0),
    m_sendRequests(0), m_sendBytes(0) { }

public:
  Global(const Global &) = delete;
  Global &operator =(const Global &) = delete;

  using TimeInterval = ZmTimeInterval<ZmPLock>;

  ZuInline static void wait() { instance()->m_sem.wait(); }
  ZuInline static void post() { instance()->m_sem.post(); }

  ZuInline static TimeInterval &timeInterval(int i) {
    return instance()->m_timeIntervals[i];
  }

  ZuInline static void sent(unsigned n) { instance()->sent_(n); }
  ZuInline static void rcvd(unsigned n) { instance()->rcvd_(n); }

  ZuInline static void dumpStats() { instance()->dumpStats_(); }

private:
  ZuInline void sent_(unsigned n) { ++m_sendRequests; m_sendBytes += n; }
  ZuInline void rcvd_(unsigned n) { ++m_recvRequests; m_recvBytes += n; }

  void dumpStats_();

  static Global *instance();

  enum { NIntervals = 3 }; // connect, send and receive observations
  ZmSemaphore		m_sem;
  TimeInterval		m_timeIntervals[NIntervals];
  alignas(Zm::CacheLineSize)
  uint64_t		m_recvRequests;
  uint64_t		m_recvBytes;
  alignas(Zm::CacheLineSize)
  uint64_t		m_sendRequests;
  uint64_t		m_sendBytes;
};

#endif /* global_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// timeout class with exponential backoff

#ifndef ZmTimeout_HH
#define ZmTimeout_HH

#ifndef ZmLib_HH
#include <zof/ZmLib.hh>
#endif

#include <zof/ZmFn.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmBackoff.hh>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif

class ZmAPI ZmTimeout {
public:
  using Fn = ZmFn<void(), ZmFnHeapID<"ZmTimeout.Fn">>;

  // sid 0 selects the first non-isolated worker, if one is configured.
  ZmTimeout(
    ZmScheduler *scheduler, const ZmBackoff &backoff, int maxCount,
    unsigned sid = 0) // maxCount <= 0 retries indefinitely
  :
    m_scheduler{scheduler}, m_sid{sid ? sid : scheduler->workerID(0)},
    m_backoff{backoff}, m_maxCount{maxCount}
  {
    ZmAssert(m_sid <= scheduler->params().nThreads());
  }

  ZmTimeout(const ZmTimeout &) = delete;
  ZmTimeout &operator =(const ZmTimeout &) = delete;

  void start(Fn retryFn, Fn finalFn = {}) {
    ZmGuard<ZmLock> guard(m_lock);

    m_retryFn = ZuMv(retryFn);
    m_finalFn = ZuMv(finalFn);
    start_();
  }

  void reset() {
    ZmGuard<ZmLock> guard(m_lock);
    start_();
  }

  void stop() {
    ZmGuard<ZmLock> guard(m_lock);
    disarm_();
    m_count = -1;
    m_retryFn = {};
    m_finalFn = {};
  }

  // Keep the timeout alive until done runs. For final teardown, prevent
  // further starts/resets and keep the scheduler running through completion.
  void stop(Fn done) {
    stop();
    if (!done) return;
    if (!m_sid) { done(); return; } // no worker could have received a timer
    m_scheduler->run([this, done = ZuMv(done)] { // @z{suppress: escaping_callback_borrow}
      // A retry inside an explicit work() on another thread may have called stop(done).
      ZmGuard<ZmLock> guard(m_lock);
      guard.unlock();
      done();
    }, m_sid);
  }

  // Advance the current timeout explicitly, replacing any outstanding tick.
  void work() {
    ZmGuard<ZmLock> guard(m_lock);
    if (m_count < 0) return;
    disarm_();
    work_(m_generation);
  }

private:
  void disarm_() {
    ++m_generation;
    m_scheduler->del(&m_timer);
  }

  void start_() {
    disarm_();
    if (!m_sid) return;
    m_count = 0;
    m_interval = m_backoff.initial();
    arm_();
  }

  void arm_() {
    // stop(done) drains queued ticks on this same worker before destruction.
    // @z{push; disable: escaping_callback_borrow}
    m_scheduler->add(
      &m_timer, Zm::now() + m_interval, ZmScheduler::Update,
      [this](auto &&arm) {
	return arm([this, generation = m_generation] {
	  ZmGuard<ZmLock> guard(m_lock);
	  if (generation == m_generation) work_(generation);
	});
      }, m_sid);
    // @z{pop}
  }

  void work_(uint64_t generation) {
    if (m_maxCount <= 0 || ++m_count < m_maxCount) {
      // A retry may stop, reset or restart the timeout from inside the call.
      if (auto retry = m_retryFn) retry();
      if (generation == m_generation) {
	m_interval = m_backoff.backoff(m_interval);
	arm_();
      }
    } else {
      m_count = -1;
      m_retryFn = {};
      auto final = ZuMv(m_finalFn);
      final();
    }
  }

  ZmScheduler		*m_scheduler;
  unsigned		m_sid;
  ZmLock		m_lock;
    uint64_t		m_generation = 0;
    Fn			m_retryFn;
    Fn			m_finalFn;
    ZmBackoff		m_backoff;
    int			m_maxCount;
    int			m_count = -1;
    ZuTime		m_interval;
    ZmScheduler::Timer	m_timer;
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#endif /* ZmTimeout_HH */

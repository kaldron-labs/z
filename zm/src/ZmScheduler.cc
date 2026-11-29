//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// scheduler with thread pool

#include <zlib/ZuBox.hh>

#include <zlib/ZmScheduler.hh>

#ifdef ZmSchedProgress_TEST
#include "ZmSchedProgressTest.hh"
#endif

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4800)
#endif

ZmScheduler::ZmScheduler(ZmSchedParams params) : m_params{ZuMv(params)}
{
  unsigned n = m_params.nThreads();
  for (unsigned sid = 0; sid <= n; sid++) {
    auto &thread = m_params.thread(sid);
    if (!thread.name()) {
      if (!sid)
	thread.name(ZuID{} << m_params.id() << ":timer");
      else
	thread.name(ZuID{} << m_params.id() << ':' << ZuBoxed(sid));
    }
    if (!thread.stackSize()) thread.stackSize(m_params.stackSize());
    if (thread.priority() < 0) thread.priority(m_params.priority());
    if (thread.partition() < 0) thread.partition(m_params.partition());
  }
  m_threads = new Thread[n];
  m_workers = new Thread *[n];
  for (unsigned i = 0; i < n; i++) {
    unsigned sid = i + 1;
    Thread &thread = m_threads[i];
    thread.owner = this;
    thread.id = m_params.thread(sid).name();
    Ring &ring = thread.ring;
    ring.init(ZmRingParams{m_params.queueSize()}.
	ll(m_params.ll()).
	spin(m_params.spin()).
	timeout(m_params.timeout()).
	cpuset(m_params.thread(sid).cpuset()));
    int r;
    if ((r = ring.open(Ring::Read | Ring::Write)) != Zu::OK)
      throw Zu::IOResult{r};
    // if ((r = ring.attach()) != Zu::OK) throw Zu::IOResult{r};
    // m_threads[i].queue.init(ZmQueueParams{});
    if (!m_params.thread(sid).isolated())
      m_workers[m_nWorkers++] = &m_threads[i];
  }
}

ZmScheduler::~ZmScheduler()
{
  // Do not use ZmSelf(): TLS may already be in teardown.
  auto self = Zm::getTID();
  bool own = m_thread && m_thread.tid() == self;
  for (unsigned i = 0, n = m_params.nThreads(); i < n; i++)
    if (m_threads[i].thread && m_threads[i].thread.tid() == self) own = true;
  if (m_thread) {
    if (own) {
      // Preserve nonblocking self-destruction from a scheduler thread.
      m_thread.detach();
    } else {
      if (state() != ZmEngineState::Stopped) stop();
      m_thread.join();
    }
  }
  for (unsigned i = 0, n = m_params.nThreads(); i < n; i++) {
    auto &ring = m_threads[i].ring;
    auto &thread = m_threads[i].thread;
    // protect against blocking on self-destruction, do NOT use ZmSelf()
    // - ZmSelf() depends on TLS and should not be called during exit
    if (!ring.closed()) {
      if (thread) {
	ring.eof(true);
	if (thread.tid() != self) thread.join();
      }
      ring.close();
    }
  }
  delete [] m_workers;
  delete [] m_threads;
}

ZmScheduler::Thread::TelKey ZmScheduler::Thread::telKey() const
{
  return {owner->id(), id, Ztc::QueueType::Thread};
}

void ZmScheduler::Thread::telemetry(Ztc::QueueTelemetry &data) const
{
  data.ownerID = owner->id();
  data.id = id;
  ring.stats(data.inCount, data.inBytes, data.outCount, data.outBytes);
  data.count = ring.count_();
  data.size = ring.params().size;
  data.full = ring.full();
  data.type = Ztc::QueueType::Thread;
}

unsigned ZmScheduler::allQueues(Ztc::QueueMgr::AllFn fn) const
{
  SpawnReadGuard spawnGuard(m_spawnLock);
  unsigned i = 0;
  for (unsigned n = m_params.nThreads(); i < n; i++)
    fn(&m_threads[i]);
  return i;
}

void ZmScheduler::start_()
{
  bool ok = start__();
  started(ok);
  if (ok) timer();
}
bool ZmScheduler::start__()
{
  {
    unsigned n = m_params.nThreads();
    SpawnGuard spawnGuard(m_spawnLock);
    for (unsigned i = 0; i < n; i++)
      m_threads[i].ring.eof(false);
    while (m_runThreads < n) {
      int sid = ++m_runThreads;
      if (m_threads[sid - 1].thread.run(
	  [this]() { work(); },
	  m_params.thread(sid), sid) < 0) {
	--m_runThreads;
	spawnGuard.unlock();
	// Earlier workers belong to this failed start attempt. Drain them before
	// started(false) allows its owner to finalize the stopped scheduler.
	ZmScheduler::stop__();
	return false;
      }
    }
  }
  return true;
}
bool ZmScheduler::stop()
{
  // protect against blocking on self-destruction, do NOT use ZmSelf()
  // - ZmSelf() depends on TLS and should not be called during exit
  auto self = Zm::getTID();
  {
    unsigned n = m_params.nThreads();
    SpawnReadGuard spawnGuard(m_spawnLock);
    for (unsigned i = 0; i < n; i++)
      if (m_threads[i].tid == self) {
	spawnGuard.unlock();
	ZmEngine::stop({});	// async
	return true;		// return success
      }
  }
  return ZmEngine::stop();
}
void ZmScheduler::wake()
{
  m_pending.post();
}
void ZmScheduler::stop_()
{
  stopped(stop__());
}
bool ZmScheduler::stop__()
{
  {
    unsigned n = m_params.nThreads();
    SpawnGuard spawnGuard(m_spawnLock);
    for (unsigned i = 0; i < n; i++)
      m_threads[i].ring.eof(true);
    for (unsigned i = 0; i < n; i++) {
      auto &thread = m_threads[i].thread;
      if (thread) {
	wake(&m_threads[i]);
	thread.join();
	thread = {};
      }
    }
  }
  return true;
}
bool ZmScheduler::reset()
{
  if (running()) return false;

  {
    unsigned n = m_params.nThreads();
    SpawnGuard spawnGuard(m_spawnLock);
    for (unsigned i = 0; i < n; i++) {
      auto thread = &m_threads[i];
      if (!thread->thread) {
	thread->queueCount = 0;
	thread->queue.clean();
	thread->ring.reset(); // ok to ignore errors
      }
    }
  }

  return true;
}

void ZmScheduler::wakeFn(unsigned sid, WakeFn fn)
{
  ZmAssert(sid && sid <= m_params.nThreads());
  m_threads[sid - 1].wakeFn = ZuMv(fn);
}

void ZmScheduler::serviceFn(unsigned sid, ServiceFn fn)
{
  ZmAssert(sid && sid <= m_params.nThreads());
  ZmAssert(state() == ZmEngineState::Stopped || invoked(sid));
  m_threads[sid - 1].serviceFn = ZuMv(fn);
}

void ZmScheduler::timer()
{
#ifdef _WIN32
  const auto self = Zm::getTID();
  auto ownsTimer = [this, self]() {
    SpawnReadGuard guard(m_spawnLock);
    return m_thread && m_thread.tid() == self;
  };
#endif
  for (;;) {
#ifdef _WIN32
    // A startup callback can stop and restart the scheduler before this
    // control thread reaches the timer loop.
    if (!ownsTimer() || state() == ZmEngineState::Stopped) return;
#endif
    if (stopped()) return;

    {
      ZuTime minimum;

      {
	SchedGuard schedGuard(m_schedLock);

	if (Timer *first = m_schedule.minimum()) minimum = first->timeout;
      }

      if (*minimum)
	m_pending.timedwait(minimum);
      else
	m_pending.wait();
    }

#ifdef _WIN32
    if (!ownsTimer() || state() == ZmEngineState::Stopped) return;
#endif
    if (stopped()) return;

    ZuTime now = Zm::now();
    now += m_params.quantum();

    {
      SchedGuard schedGuard(m_schedLock);
      auto i = m_schedule.iter<ZmRBTreeLessEqual>(now);
      while (Timer *timer = i()) {
	i.del(timer);
	bool ok;
	unsigned sid = timer->sid;
	if (ZuLikely(sid))
	  ok = tryRun_(&m_threads[sid - 1], timer->fn);
	else
	  ok = timerAdd(timer->fn);
	if (ZuUnlikely(!ok)) {
	  m_schedule.addNode(timer);
	  schedGuard.unlock();
	  Zm::sleep(m_params.quantum());
	  break;
	}
	timer->fn = Fn{};
	timer->timeout = ZuTime{};
      }
    }
  }
}

bool ZmScheduler::timerAdd(Fn &fn)
{
  if (ZuUnlikely(!m_nWorkers)) return false;
  unsigned first = m_next++;
  unsigned next = first;
  do {
    Thread *thread = m_workers[next % m_nWorkers];
    if (tryRun_(thread, fn)) return true;
  } while (((next = m_next++) - first) < m_nWorkers);
  return false;
}

bool ZmScheduler::cancel_(Timer *timer)
{
  if (!*timer) return false;
  bool found = !!m_schedule.delNode(timer);
  timer->timeout = ZuTime{};
  return found;
}

bool ZmScheduler::cancel(Timer *timer)
{
  SchedGuard schedGuard(m_schedLock);
  return cancel_(timer);
}

bool ZmScheduler::del(Timer *timer)
{
  SchedGuard schedGuard(m_schedLock);
  bool found = cancel_(timer);
  timer->fn = Fn{};
  return found;
}

void ZmScheduler::run_(Fn &fn)
{
  if (ZuUnlikely(!m_nWorkers)) return;
  unsigned first = m_next++;
  unsigned next = first;
  do {
    auto thread = m_workers[next % m_nWorkers];
    if (tryRun_(thread, fn)) return;
  } while (((next = m_next++) - first) < m_nWorkers);
  run_(m_workers[first % m_nWorkers], fn);
}

void ZmScheduler::run_(Thread *thread, Fn &fn)
{
  if (ZuLikely(push_(thread, fn))) wake(thread);
}

bool ZmScheduler::tryRun_(Thread *thread, Fn &fn)
{
  if (ZuLikely(tryPush_(thread, fn))) { wake(thread); return true; }
  return false;
}

bool ZmScheduler::push_(Thread *thread, Fn &fn)
{
  if (ZuLikely(tryPush_(thread, fn))) return true;
#ifdef ZmSchedProgress_TEST
  ZmSchedProgressTest::hook(ZmSchedProgressTest::Overflow, this);
#endif
  thread->queue.push(ZuMv(fn));
  ++thread->queueCount;
  return true;
}

bool ZmScheduler::tryPush_(Thread *thread, Fn &fn)
{
  // New work must not overtake callbacks waiting for ring space.
  if (ZuUnlikely(thread->queueCount.load_())) return false;
  {
    unsigned size = fn.pushSize();
    void *ptr;
    if (ZuLikely(ptr = thread->ring.tryPush(size))) {
      fn.push(ptr);
      thread->ring.push2(ptr, size);
      return true;
    }
  }
  return false;
}

void ZmScheduler::work()
{
  Thread *thread = &m_threads[ZmSelf()->sid() - 1];

  thread->tid = thread->thread.tid();

  m_threadInitFn();

  unsigned serviceLeft = ServiceQuantum;
  for (;;) { // Note: this is single-threaded, but queueCount is SWMR
    if (ZuLikely(!thread->queueCount.load_())) goto shift;
    if (Fn fn = thread->queue.shift()) {
      unsigned size = fn.pushSize();
      void *ptr;
      if (ZuLikely(ptr = thread->ring.tryPush(size))) {
	fn.push(ptr);
	thread->ring.push2(ptr, size);
	--thread->queueCount;
      } else {
	thread->queue.unshift(ZuMv(fn));
      }
    }
shift:
#ifdef ZmSchedProgress_TEST
    ZmSchedProgressTest::hook(
      ZmSchedProgressTest::Shift, this, !thread->ring.count_());
#endif
    // Continuous polling must revisit overflow work as well as the ring.
    // A service retains idle progress without adding callbacks to either queue.
    if (void *ptr = m_params.ll() || thread->serviceFn ?
	thread->ring.tryShift() : thread->ring.shift()) {
      thread->ring.shift2(Fn::invoke(ptr));
      if (!thread->serviceFn) { serviceLeft = ServiceQuantum; continue; }
      if (--serviceLeft) continue;
    } else {
      if (thread->ring.readStatus() == Zu::EndOfFile) break;
    }
    serviceLeft = ServiceQuantum;
    // Keep the delegate alive when the service unregisters or replaces itself.
    // A raw context binding copies two words without allocation/refcount churn.
    if (auto service = thread->serviceFn) service();
  }

  m_threadFinalFn();

  --m_runThreads;
}

#ifdef _MSC_VER
#pragma warning(pop)
#endif

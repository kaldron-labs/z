//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// A library worker must retain its TLS keys until its exit destructors drain.

#ifdef __linux__
#include <errno.h>
#endif

#include <zof/ZuTestUtil.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmThread.hh>

using namespace ZuTestUtil;

namespace ZmThreadExitTest_ {

#ifdef _WIN32
void joinAfterExit()
{
  ZuTestScope(joinAfterExit);

  ZmSemaphore ready, stop;
  ZmThread thread{[&ready, &stop]() {
    ready.post();
    stop.wait();
  }};
  ZuCheck(bool(thread));
  if (!thread) return;
  ready.wait();
  auto tid = thread.tid();
  auto observer = OpenThread(SYNCHRONIZE, FALSE, tid);
  stop.post();
  ZuCheck(bool(observer));
  if (!observer) {
    thread.join();
    return;
  }
  auto observed = WaitForSingleObject(observer, INFINITE);
  CloseHandle(observer);
  ZuCheck(observed == WAIT_OBJECT_0);
  if (observed != WAIT_OBJECT_0) return;
  bool sameThread = GetThreadId(thread.context()->handle()) == tid;
  ZuCheck(sameThread);
  if (sameThread) ZuCheck(thread.join() == 0);
}
#elif defined(__linux__)
void joinSelf()
{
  ZuTestScope(joinSelf);

  ZmSemaphore start, attempted;
  ZmThread thread;
  int result = 0;
  // The worker completes before the referenced locals leave scope.
  int started = thread.run(
    [&start, &attempted, &thread, &result]() { // zverify(suppress: escaping_callback_borrow)
      start.wait();
      result = thread.join();
      attempted.post();
    });
  ZuCheck(started == 0);
  if (started) return;
  ZmThread waiter = thread;
  start.post();
  attempted.wait();
  ZuCheck(waiter.join() == 0);
  ZuCheck(result == EDEADLK);
}
#endif

class Worker {
public:
  Worker() {
    m_started = !m_thread.run([this]() {
      m_ready.post();
      m_stop.wait();
    });
    if (m_started) m_ready.wait();
  }
  ~Worker() {
    if (m_started) {
      m_stop.post();
      m_thread.join();
    }
  }
  bool started() const { return m_started; }

  static Worker *instance() {
    return ZmSingleton<Worker, ZmSingletonCleanup<ZmCleanup::Library>>::instance();
  }

private:
  ZmThread m_thread;
  ZmSemaphore m_ready;
  ZmSemaphore m_stop;
  bool m_started = false;
};

} // namespace ZmThreadExitTest_

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
#ifdef _WIN32
  using ZmThreadExitTest_::joinAfterExit;
  ZuTestCall(joinAfterExit);
#elif defined(__linux__)
  using ZmThreadExitTest_::joinSelf;
  ZuTestCall(joinSelf);
#endif
  ZuCheck(ZmThreadExitTest_::Worker::instance()->started());
  // Deliberately leave the worker to its library cleanup, after application
  // globals have retired. Run under Valgrind to check the TLS exit ownership.
  return 0;
}

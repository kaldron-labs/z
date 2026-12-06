//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZmTimeout.hh>

using namespace ZuTestUtil;

// Hold the selected worker while immediate expiries and observations queue in FIFO order.
static void restartAndReset(unsigned sid)
{
  ZuTestScopeRT(restartAndReset);
  ZmSemaphore entered, release, drained;
  unsigned old = 0, current = 0, afterStop = 0, afterReset = 0, firedOn = 0;
  ZmSchedParams params;
  params.nThreads(2).thread(1).isolated(!sid);
  ZmScheduler scheduler{ZuMv(params)};
  ZmTimeout timer{&scheduler, ZmBackoff{0, 0, 1, 0}, 1, sid};
  bool started = scheduler.start();
  ZuCheckRT(started);
  if (!started) return;
  scheduler.run([&entered, &release] { entered.post(); release.wait(); }, 2);
  entered.wait();
  timer.start({}, [&old] { ++old; });
  scheduler.run([&afterStop, &current] { afterStop = current; }, 2);
  timer.stop();
  timer.start({}, [&current, &firedOn] { ++current; firedOn = ZmSelf()->sid(); });
  scheduler.run([&afterReset, &current] { afterReset = current; }, 2);
  timer.reset();
  scheduler.run([&drained] { drained.post(); }, 2);
  release.post();
  drained.wait();
  ZuCheckRT(scheduler.stop());
  ZuCheckRT(!old && !afterStop && !afterReset && current == 1 && firedOn == 2);
}

// The stop completion drains the expiry and signals done after deleting the timer.
// @z{push; disable: escaping_callback_borrow}
static void drainQueuedExpiry()
{
  ZuTestScopeRT(drainQueuedExpiry);
  ZmSemaphore done;
  unsigned calls = 0, finishedOn = 0;
  bool returned = false, drained = false;
  ZmScheduler scheduler;
  bool started = scheduler.start();
  ZuCheckRT(started);
  if (!started) return;
  auto timer = new ZmTimeout{&scheduler, ZmBackoff{0, 0, 1, 0}, 1};
  scheduler.run([timer, &calls, &returned, &drained, &finishedOn, &done] {
    timer->start({}, [&calls] { ++calls; });
    timer->stop([timer, &returned, &drained, &finishedOn, &done] {
      drained = returned;
      finishedOn = ZmSelf()->sid();
      delete timer;
      done.post();
    });
    returned = true;
  }, 1);
  done.wait();
  ZuCheckRT(scheduler.stop());
  ZuCheckRT(drained && !calls && finishedOn == 1);
}
// @z{pop}

// The test waits for the stop completion and stops the scheduler before returning.
// @z{push; disable: escaping_callback_borrow}
static void stopInsideRetry(bool manual)
{
  ZuTestScopeRT(stopInsideRetry);
  ZmSemaphore done;
  unsigned retries = 0;
  ZmAtomic<unsigned> finished = 0;
  bool drained = false;
  ZmScheduler scheduler;
  ZuTime interval{manual ? 60 : 0};
  ZmTimeout timer{&scheduler, ZmBackoff{interval, interval, 1, 0}, 0};
  bool started = scheduler.start();
  ZuCheckRT(started);
  if (!started) return;
  timer.start([&timer, &retries, &done, &finished, &drained] {
    ++retries;
    timer.stop([&finished, &drained, &done] {
      drained = finished;
      done.post();
    });
    finished = true;
  });
  if (manual) timer.work();
  done.wait();
  ZuCheckRT(scheduler.stop());
  ZuCheckRT(retries == 1 && drained);
}
// @z{pop}

static void noSharedWorker()
{
  ZuTestScopeRT(noSharedWorker);
  ZmSchedParams params;
  params.thread(1).isolated(true);
  bool fired = false, done = false;
  ZmScheduler scheduler{ZuMv(params)};
  ZmTimeout timer{&scheduler, ZmBackoff{0, 0, 1, 0}, 1};
  timer.start({}, [&fired] { fired = true; });
  timer.stop([&done] { done = true; });
  ZuCheckRT(!fired && done);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(restartAndReset, 0);
  ZuTestCall(restartAndReset, 2);
  ZuTestCall(drainQueuedExpiry);
  ZuTestCall(stopInsideRetry, false);
  ZuTestCall(stopInsideRetry, true);
  ZuTestCall(noSharedWorker);
}

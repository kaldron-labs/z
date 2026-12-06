//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <iostream>

#include <zof/ZuTime.hh>

#include <zof/ZmRef.hh>
#include <zof/ZmObject.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmAssert.hh>
#include <zof/ZmSemaphore.hh>
#include <zof/ZmThread.hh>
#include <zof/ZmSingleton.hh>
#include <zof/ZmSpecific.hh>

#define mb() __asm__ __volatile__("":::"memory")

template <typename... Ts>
void out(const Ts &...values) {
  (std::cout << ... << values) << '\n';
}

struct X : public ZmObject {
  unsigned x;

  X() : x(0) { }
  virtual ~X() { }
  virtual void helloWorld();
  void inc() { ++x; }
};

void X::helloWorld() { out("hello world"); }

void semPost(ZmSemaphore *sema) {
  int i;

  ZmSpecific<X>::instance()->inc();
  for (i = 0; i < 10; i++) sema->post();
}

void semWait(ZmSemaphore *sema) {
  int i;

  ZmSpecific<X>::instance()->inc();
  for (i = 0; i < 10; i++) sema->wait();
}

struct S : public ZmObject {
  enum { Iterations = 100000 };
  static ZmAtomic<unsigned> constructions;

  S() noexcept { ++constructions; }

  ZuInline static void observe(const S *s) {
    __asm__ __volatile__(""::"r"(s):"memory");
  }

  ZuInline static S *meyersInstance() noexcept {
    static ZmRef<S> s = new S();
    return s.ptr();
  }

  ZuInline static S *instance() noexcept { return ZmSingleton<S>::instance(); }
  ZuInline static S *specificInstance() noexcept { return ZmSpecific<S>::instance(); }

  ZuInline static S *tlsInstance() noexcept {
    auto &s = ZmTLS([]() -> ZmRef<S> { return new S(); });
    return s.ptr();
  }
};

ZmAtomic<unsigned> S::constructions{0};

// The worker joins keep both semaphores alive through the callbacks.
// @z{push; disable: escaping_callback_borrow}
template <auto Lookup>
static void benchLookup(ZmThread *threads, unsigned n, const char *label)
{
  ZmSemaphore ready, go;
  for (unsigned j = 0; j < n; ++j) {
    int error = threads[j].run([&ready, &go]() {
      S::observe(Lookup());
      ready.post();
      go.wait();
      for (unsigned i = 0; i < S::Iterations; ++i) S::observe(Lookup());
    });
    ZmAssert_(!error);
  }
  for (unsigned j = 0; j < n; ++j) ready.wait();

  S::constructions.store_(0);
  ZuTime start = Zm::now();
  for (unsigned j = 0; j < n; ++j) go.post();
  for (unsigned j = 0; j < n; ++j) threads[j].join(0);
  ZuTime elapsed = Zm::now() - start;

  unsigned calls = n * S::Iterations;
  out(label,
    (ZuCArray<32>{} << elapsed.interval()).data(),
    " / ", calls, " = ",
    (ZuCArray<32>{} << (elapsed.as_decimal() / ZuDecimal{calls})).data());
  out("S() called during timing ", S::constructions.load_(), " times");
}
// @z{pop}

class W {
public:
  void fn(const char *prefix, const ZmThreadContext *c) {
    ZuCSpan s = c->name();
    if (!s)
      out(prefix, ": ", c->tid());
    else
      out(prefix, ": ", ZuCSpan{s});
  }
  void fn1(const ZmThreadContext *c) { fn("list1", c); }
  void fn2(const ZmThreadContext *c) { fn("list2", c); }
  void post() { m_sem.post(); }
  void wait() { m_sem.wait(); }

private:
  ZmSemaphore				m_sem;
};

int main(int argc, char **argv)
{
  ZuTime overallStart, overallEnd;

  overallStart = Zm::now();

  ZmThread r[80];
  int j;

  {
    ZmSemaphore *sema = new ZmSemaphore;

    out("spawning 80 threads...");

    for (j = 0; j < 80; j++)
      r[j] = ZmThread{[sema]() { semPost(sema); }};

    for (j = 0; j < 80; j++) sema->wait();

    for (j = 0; j < 80; j++) r[j].join(0);

    out("80 threads finished");

    out("spawning 80 threads...");

    for (j = 0; j < 40; j++)
      r[j] = ZmThread{[sema]() { semWait(sema); }};

    for (j = 40; j < 80; j++)
      r[j] = ZmThread{[sema]() { semPost(sema); }};

    for (j = 0; j < 80; j++) r[j].join(0);

    out("80 threads finished");

    ZuTime start, end;

    start = Zm::now();

    for (j = 0; j < 1000000; j++) {
      sema->post();
      sema->wait();
    }

    end = Zm::now();
    end -= start;
    out("sem post/wait time: ",
      (ZuCArray<32>{} << end.interval()).data(),
      " / 1000000 = ",
      (ZuCArray<32>{} << (end.as_decimal() / ZuDecimal{1000000})).data());

    delete sema;
  }

  {
    out("starting ZmPLock lock/unlock time test");

    ZmPLock lock;

    ZuTime start, end;

    start = Zm::now();

    for (j = 0; j < 1000000; j++) { lock.lock(); lock.unlock(); }

    end = Zm::now();
    end -= start;
    out("lock/unlock time: ",
      (ZuCArray<32>{} << end.interval()).data(),
      " / 1000000 = ",
      (ZuCArray<32>{} << (end.as_decimal() / ZuDecimal{1000000})).data());
  }

  {
    out("starting ref/deref time test");

    ZmRef<ZmObject> l = new ZmObject;

    ZuTime start, end;

    start = Zm::now();

    for (j = 0; j < 1000000; j++) { l->ref(); mb(); }

    end = Zm::now();
    end -= start;
    out("ref time: ",
      (ZuCArray<32>{} << end.interval()).data(),
      " / 1000000 = ",
      (ZuCArray<32>{} << (end.as_decimal() / ZuDecimal{1000000})).data());

    start = Zm::now();

    for (j = 0; j < 1000000; j++) { l->deref(); mb(); }

    end = Zm::now();
    end -= start;
    out("deref time: ",
      (ZuCArray<32>{} << end.interval()).data(),
      " / 1000000 = ",
      (ZuCArray<32>{} << (end.as_decimal() / ZuDecimal{1000000})).data());
  }

  int n = Zm::getncpu();
  benchLookup<S::meyersInstance>(r, n, "Meyers singleton time: ");
  benchLookup<S::instance>(r, n, "ZmSingleton::instance() time: ");
  benchLookup<S::specificInstance>(r, n, "ZmSpecific::instance() time: ");
  benchLookup<S::tlsInstance>(r, n, "thread_local time: ");

  {
    W w;
    for (j = 0; j < n; j++)
      r[j] = ZmThread{[w = &w]() { w->wait(); }};
    Zm::sleep(1);
    ZmThreadContextTLS::all(
	[&w](const ZmThreadContext *tc) { w.fn1(tc); });
    for (j = 0; j < n; j++) w.post();
    for (j = 0; j < n; j++) r[j].join(0);
    ZmThreadContextTLS::all(
	[&w](const ZmThreadContext *tc) { w.fn2(tc); });
  }

  overallEnd = Zm::now();
  overallEnd -= overallStart;
  out("overall time: ",
    (ZuCArray<32>{} << overallEnd.interval()).data());
}

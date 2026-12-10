//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZiTest diagnostic stream integration test

#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <signal.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuTestUtil.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmScheduler.hh>
#include <zof/ZmSemaphore.hh>

#include <zof/ZfCLI.hh>

#include <zof/ZiEventLoop.hh>
#include <zof/ZiFile.hh>
#include <zof/ZiLog.hh>

#include "ZiTest.hh"
#include "ZiTestDir.hh"

using namespace ZuTestUtil;

#ifndef _WIN32
// The child-monitor scheduler is drained before the callback state leaves scope.
// @z{push; disable: escaping_callback_borrow}
static int waitChild(pid_t pid)
{
  enum { ChildTimeout = 1 }; // fixture child should exit promptly
  int fd = int(::syscall(SYS_pidfd_open, pid, 0));
  if (fd < 0) {
    ::kill(pid, SIGKILL);
    int status;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    return 255;
  }

  ZmScheduler sched{ZmSchedParams().id("ZiTestLog.Child")};
  ZiEventLoop loop;
  ZmSemaphore done, stopped;
  ZmAtomic<int> result = 0;
  int status = 0;
  auto finish = [&result, &done](int value) {
    if (!result.cmpXch(value, 0)) done.post();
  };
  sched.start();
  loop.init(&sched, 1, [&finish](ZeException) { finish(-1); });
  loop.start([&loop, fd, pid, &status, &finish](ZiEvent::StartResult started) {
    if (started.is<ZiEvent::Exception>()) {
      finish(-1);
      return;
    }
    if (!loop.addHandle(fd, {}, [pid, &status, &finish](Zi::Handle) {
          pid_t child;
          do child = ::waitpid(pid, &status, WNOHANG);
          while (child < 0 && errno == EINTR);
          if (child == pid) finish(1);
          else if (child < 0) finish(-1);
        })) finish(-1);
  });
  bool exited = done.timedwait(Zm::now(ChildTimeout)) == 0 &&
    result.load_() == 1;
  if (!exited) ::kill(pid, SIGKILL);
  loop.stop([&stopped](ZiEvent::StopResult) { stopped.post(); });
  bool drained = stopped.timedwait(Zm::now(ChildTimeout)) == 0;
  sched.stop();
  loop.final();
  ::close(fd);
  if (!exited) {
    pid_t child;
    do child = ::waitpid(pid, &status, 0);
    while (child < 0 && errno == EINTR);
    return result.load_() < 0 ? 255 : 254;
  }
  if (!drained || !WIFEXITED(status)) return 128;
  return WEXITSTATUS(status);
}
// @z{pop}

#endif

static int run(
  const char *self, const char *mode,
  const Zi::Path &tapPath, const Zi::Path &diagPath)
{
  ZiFile tap, diag;
  if (tap.open(tapPath, ZiFile::Write | ZiFile::GC, 0600) != Zi::OK ||
      diag.open(diagPath, ZiFile::Write | ZiFile::GC, 0600) != Zi::OK) return 255;
#ifdef _WIN32
  if (!SetHandleInformation(tap.handle(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
      !SetHandleInformation(diag.handle(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
    return 255;
  ZtString<> command;
  ZfCLI::CmdQuote::quote(command, self);
  command << ' ';
  ZfCLI::CmdQuote::quote(command, mode);
  STARTUPINFOA start{};
  start.cb = sizeof(start);
  start.dwFlags = STARTF_USESTDHANDLES;
  start.hStdOutput = tap.handle();
  start.hStdError = diag.handle();
  start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION process{};
  if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0,
      nullptr, nullptr, &start, &process)) return 255;
  DWORD wait = WaitForSingleObject(process.hProcess, 1000);
  DWORD status = 255;
  if (wait == WAIT_TIMEOUT) {
    TerminateProcess(process.hProcess, 254);
    WaitForSingleObject(process.hProcess, INFINITE);
    status = 254;
  } else if (wait == WAIT_OBJECT_0) {
    GetExitCodeProcess(process.hProcess, &status);
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return int(status);
#else
  auto pid = ::fork();
  if (pid < 0) return 255;
  if (!pid) {
    if (::dup2(tap.handle(), STDOUT_FILENO) < 0 ||
        ::dup2(diag.handle(), STDERR_FILENO) < 0) _exit(126);
    const char *argv[] = { self, mode, nullptr };
    ::execv(self, const_cast<char *const *>(argv));
    _exit(127);
  }
  return waitChild(pid);
#endif
}

static ZtString<> read(const Zi::Path &path)
{
  ZiFile file;
  if (file.open(path, ZiFile::ReadOnly | ZiFile::GC) != Zi::OK) return {};
  ZtString<> data;
  char buf[1024];
  for (;;) {
    int n = file.read(buf, sizeof(buf));
    if (n <= 0) break;
    data << ZuCSpan(buf, unsigned(n));
  }
  return data;
}

static int child(bool pass)
{
  ZuTestMain();
  ZiTest::init("zitestlog-child");
  ZuCheck(ZiLog::program() == "zitestlog-child");
  ZuCheck(ZiLog::level() == 0);
  ZuCheck(pass);
  ZiLOG(Info, "zitestlog-child", "final child diagnostic");
  ZiLog::stop();
  return 0;
}

static void testChild(const char *self, const char *mode, bool pass)
{
  ZuTestScopeRT(testChild);
  ZiTestDir fixture;
  bool ready = fixture.init("zitestlog") == Zi::OK;
  ZuCheckRT(ready);
  if (!ready) return;
  auto tapPath = ZiFile::append(fixture.path(), "child.tap");
  auto diagPath = ZiFile::append(fixture.path(), "child.stderr");
  ZuCheckRT(run(self, mode, tapPath, diagPath) == (pass ? 0 : 1));
  auto tap = read(tapPath);
  auto diag = read(diagPath);
  ZuCheckRT(tap.find("1..3") >= 0);
  ZuCheckRT(tap.find("ok 3") >= 0);
  ZuCheckRT((tap.find("not ok") >= 0) == !pass);
  ZuCheckRT(tap.find("final child diagnostic") < 0);
  ZuCheckRT(diag.find("[zitestlog-child]") >= 0);
  ZuCheckRT(diag.find("final child diagnostic") >= 0);
  ZuCheckRT(diag.find("1..3") < 0);
  ZuCheckRT(fixture.close() == Zi::OK);
}

int main(int argc, char **argv)
{
  if (argc == 2 && !strcmp(argv[1], "--pass")) return child(true);
  if (argc == 2 && !strcmp(argv[1], "--fail")) return child(false);
  if (argc != 1) return 2;

  ZiTest::init("zitestlog");
  ZuTestMain();
  ZuTestCall(testChild, argv[0], "--pass", true);
  ZuTestCall(testChild, argv[0], "--fail", false);
  return 0;
}

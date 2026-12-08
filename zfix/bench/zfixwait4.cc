//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details).

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

// The collector stays alive when the runner stops the measured process.
static volatile sig_atomic_t peerGroup;

static void stopPeer(int signal)
{
  const auto saved = errno;
  if (peerGroup > 0) kill(-peerGroup, signal == SIGUSR1 ? SIGKILL : signal);
  errno = saved;
}

static int error(const char *what)
{
  perror(what);
  return 1;
}

int main(int argc, char **argv)
{
  if (argc < 3) {
    fputs("Usage: zfixwait4 REPORT PROGRAM [ARGUMENT ...]\n", stderr);
    return 2;
  }
  sigset_t signals, previous;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  sigaddset(&signals, SIGUSR1);
  if (sigprocmask(SIG_BLOCK, &signals, &previous) < 0) return error("block collector signals");
  struct sigaction action{};
  action.sa_handler = stopPeer;
  action.sa_mask = signals;
  if (sigaction(SIGINT, &action, nullptr) < 0 ||
      sigaction(SIGTERM, &action, nullptr) < 0 ||
      sigaction(SIGUSR1, &action, nullptr) < 0) return error("install collector signals");

  const auto peer = fork();
  if (peer < 0) return error("fork measured process");
  if (!peer) {
    action.sa_handler = SIG_DFL;
    if (setpgid(0, 0) < 0 ||
	sigaction(SIGINT, &action, nullptr) < 0 ||
	sigaction(SIGTERM, &action, nullptr) < 0 ||
	sigaction(SIGUSR1, &action, nullptr) < 0 ||
	sigprocmask(SIG_SETMASK, &previous, nullptr) < 0) {
      perror("prepare measured process");
      _exit(126);
    }
    execvp(argv[2], argv + 2);
    perror(argv[2]);
    _exit(127);
  }

  // Set the group from both sides to cover cancellation before exec.
  if (setpgid(peer, peer) < 0 && errno != EACCES && errno != ESRCH) {
    perror("set measured process group");
    kill(peer, SIGKILL);
  }
  peerGroup = peer;
  if (sigprocmask(SIG_SETMASK, &previous, nullptr) < 0) {
    perror("unblock collector signals");
    kill(-peer, SIGKILL);
  }
  rusage usage{};
  int status;
  pid_t waited;
  do { waited = wait4(peer, &status, 0, &usage); } while (waited < 0 && errno == EINTR);
  peerGroup = 0;
  if (waited != peer) return error("wait4 measured process");

  auto *file = fopen(argv[1], "wx");
  if (!file) return error("open wait4 report");
  const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
#if defined(__APPLE__)
  const auto rss = static_cast<long long>(usage.ru_maxrss);
#else
  const auto rss = static_cast<long long>(usage.ru_maxrss) * 1024;
#endif
  const auto written = fprintf(file,
    "{\"pid\":%lld,\"exit\":%d,\"wait4\":{\"userSeconds\":%lld.%06lld,"
    "\"systemSeconds\":%lld.%06lld,\"maxRssBytes\":%lld,\"minorFaults\":%ld,"
    "\"majorFaults\":%ld,\"voluntarySwitches\":%ld,\"involuntarySwitches\":%ld}}\n",
    static_cast<long long>(peer), code,
    static_cast<long long>(usage.ru_utime.tv_sec), static_cast<long long>(usage.ru_utime.tv_usec),
    static_cast<long long>(usage.ru_stime.tv_sec), static_cast<long long>(usage.ru_stime.tv_usec),
    rss, usage.ru_minflt, usage.ru_majflt, usage.ru_nvcsw, usage.ru_nivcsw);
  if (fclose(file) || written < 0) return error("write wait4 report");
  return 0;
}

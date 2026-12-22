//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <iostream>

#include <zof/ZuBox.hh>
#include <zof/ZuTestUtil.hh>

#include <zof/ZmBitmap.hh>

#include <zof/ZtArray.hh>
#include <zof/ZtString.hh>

#include "ZhttpTestUtil.hh"
#include "zrestitestports.hh"

enum { CaseTimeout = 15, ReadyTimeout = 5 };

namespace TestTransport {
  enum { H1, H2, H3 };
}

static volatile sig_atomic_t interrupted;

static void interrupt(int sig) { interrupted = sig; }

ZuDerive(MatrixString, (ZtString<ZtStringHeapID<"zrest.Matrix.String">>));
ZuDerive(MatrixArgs, (ZtArray<MatrixString,
  ZtArrayHeapID<"zrest.Matrix.Args">>));
ZuDerive(MatrixArgv, (ZtArray<char *,
  ZtArrayHeapID<"zrest.Matrix.Argv">>));

struct Command {
  MatrixArgs args;

  Command &add(ZuCSpan value) { args.push(value); return *this; }
  Command &option(ZuCSpan name, ZuCSpan value) {
    MatrixString arg;
    arg << "--" << name << '=' << value;
    return add(arg);
  }
  Command &option(ZuCSpan name, uint64_t value) {
    MatrixString arg;
    arg << "--" << name << '=' << value;
    return add(arg);
  }
};

struct Child {
  MatrixString name;
  MatrixString output;
  pid_t pid = -1;
  int fd = -1;
  int status = -1;
};

static uint64_t monoMS()
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000 + uint64_t(ts.tv_nsec) / 1000000;
}

static bool exists(ZuCSpan path)
{
  MatrixString value{path};
  return !access(value.data(), X_OK);
}

static bool spawn(Child &child, ZuCSpan name, Command &command)
{
  int fds[2];
  if (pipe(fds)) return false;
  MatrixArgv argv;
  for (unsigned i = 0, n = command.args.length(); i < n; ++i)
    argv.push(command.args[i].data());
  argv.push(nullptr);
  pid_t pid = fork();
  if (!pid) {
    close(fds[0]);
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    execv(argv[0], argv.data());
    _exit(127);
  }
  close(fds[1]);
  if (pid < 0) { close(fds[0]); return false; }
  int flags = fcntl(fds[0], F_GETFL, 0);
  if (flags >= 0) (void)fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);
  child.name = name;
  child.pid = pid;
  child.fd = fds[0];
  return true;
}

static void drain(Child &child)
{
  char buf[4096];
  for (;;) {
    ssize_t n = read(child.fd, buf, sizeof(buf));
    if (n > 0) { child.output << ZuCSpan{buf, unsigned(n)}; continue; }
    if (n < 0 && errno == EINTR) continue;
    break;
  }
}

static bool pollChild(Child &child)
{
  if (child.pid < 0 || child.status >= 0) return true;
  drain(child);
  int status;
  pid_t pid = waitpid(child.pid, &status, WNOHANG);
  if (!pid) return false;
  if (pid < 0) status = 0xff00;
  child.status = status;
  drain(child);
  close(child.fd);
  child.fd = -1;
  return true;
}

static void terminate(Child &child)
{
  if (child.pid < 0 || child.status >= 0) return;
  kill(child.pid, SIGTERM);
  uint64_t deadline = monoMS() + 1000;
  while (monoMS() < deadline && !pollChild(child)) usleep(1000);
  if (!pollChild(child)) {
    kill(child.pid, SIGKILL);
    while (waitpid(child.pid, &child.status, 0) < 0 && errno == EINTR) { }
    drain(child);
    close(child.fd);
    child.fd = -1;
  }
}

static bool waitChild(Child &child, uint64_t deadline)
{
  while (!interrupted && monoMS() < deadline) {
    if (pollChild(child)) return WIFEXITED(child.status) && !WEXITSTATUS(child.status);
    usleep(1000);
  }
  terminate(child);
  return false;
}

static bool waitListening(Child &server, uint64_t deadline)
{
  while (!interrupted && monoMS() < deadline) {
    drain(server);
    if (server.output.find("event=listening") >= 0) return true;
    if (pollChild(server)) return false;
    usleep(1000);
  }
  return false;
}

static int findAfter(ZuCSpan text, ZuCSpan needle, unsigned offset)
{
  if (offset >= text.length()) return -1;
  int found = ZuCSpan{text.data() + offset, text.length() - offset}.find(needle);
  return found < 0 ? -1 : int(offset) + found;
}

static bool sequence(ZuCSpan log)
{
  int auth = log.find("event=authorize");
  int pong1 = auth >= 0 ? findAfter(log, "event=pong", unsigned(auth + 1)) : -1;
  int refresh = pong1 >= 0 ? findAfter(log, "event=refresh", unsigned(pong1 + 1)) : -1;
  int pong2 = refresh >= 0 ? findAfter(log, "event=pong", unsigned(refresh + 1)) : -1;
  return auth >= 0 && pong1 > auth && refresh > pong1 && pong2 > refresh;
}

static bool pongIDs(ZuCSpan log, unsigned expected)
{
  static constexpr char prefix[] = "event=pong id=";
  ZmBitmap seen;
  unsigned offset = 0, count = 0, l = log.length();
  while (offset < l) {
    int found = findAfter(log, prefix, offset);
    if (found < 0) break;
    unsigned valueOffset = unsigned(found) + (sizeof(prefix) - 1);
    ZuBox<unsigned> value;
    int n = value.scan(log.data() + valueOffset,
      l - valueOffset);
    if (n <= 0 || value >= expected || seen.get(value)) return false;
    seen.set(value);
    ++count;
    offset = valueOffset + unsigned(n);
  }
  return count == expected;
}

static bool pacedWaves(
    ZuCSpan log, unsigned expected, unsigned count, uint64_t &lastNS)
{
  static constexpr char prefix[] = "event=ping-wave tick=";
  unsigned offset = 0;
  for (unsigned i = 1; i <= expected; ++i) {
    int found = findAfter(log, prefix, offset);
    if (found < 0) return false;
    unsigned valueOffset = unsigned(found) + (sizeof(prefix) - 1);
    ZuBox<unsigned> tick;
    int n = tick.scan(log.data() + valueOffset, log.length() - valueOffset);
    if (n <= 0 || tick != i) return false;
    int countAt = findAfter(log, " count=", valueOffset + unsigned(n));
    if (countAt < 0) return false;
    ZuBox<unsigned> waveCount;
    unsigned countOffset = unsigned(countAt) + strlen(" count=");
    n = waveCount.scan(log.data() + countOffset, log.length() - countOffset);
    if (n <= 0 || waveCount != count) return false;
    int timeAt = findAfter(log, " time_ns=", countOffset + unsigned(n));
    if (timeAt < 0) return false;
    unsigned timeOffset = unsigned(timeAt) + strlen(" time_ns=");
    ZuBox<uint64_t> time;
    n = time.scan(log.data() + timeOffset, log.length() - timeOffset);
    if (n <= 0) return false;
    lastNS = time;
    offset = timeOffset + unsigned(n);
  }
  return findAfter(log, prefix, offset) < 0;
}

static Command serverCommand(bool go, unsigned port,
    const Zhttp::Test::TempDir &temp, unsigned requests,
    ZuCSpan accessLifetime, ZuCSpan refreshLifetime, int transport)
{
  Command command;
  if (go) {
    MatrixString addr;
    addr << "127.0.0.1:" << port;
    command.add("../interop/go/server").option("addr", addr)
      .option("cert", temp.certPath).option("key", temp.keyPath);
  } else {
    command.add("./zrestoauthd").add("--https");
    if (transport == TestTransport::H3)
      command.add("--http3").option("http2", "disable");
    else
      command.option("http2",
        transport == TestTransport::H2 ? "force" : "disable");
    command.option("addr", "127.0.0.1")
      .option("port", port).option("cert", temp.certPath)
      .option("key", temp.keyPath).option("log", "-");
  }
  command.option("access-token-lifetime", accessLifetime)
    .option("refresh-token-lifetime", refreshLifetime)
    .option("requests", requests).add("--verbose");
  return command;
}

static Command clientCommand(bool go, unsigned port,
    const Zhttp::Test::TempDir &temp, unsigned requests, unsigned jobs,
    ZuCSpan interval, int transport)
{
  MatrixString issuerURL, resource;
  issuerURL << "https://localhost:" << port << "/oauth2/ping";
  resource << "https://localhost:" << port << "/api/ping";
  Command command;
  if (go) {
    command.add("../interop/go/client").option("issuer", issuerURL)
      .option("resource", resource).option("browser", "./zrestua")
      .option("cert", temp.certPath).option("requests", requests)
      .option("interval", interval);
  } else {
    command.add("./zrestoauth");
    if (transport == TestTransport::H3)
      command.option("http3", "force").option("http2", "disable");
    else
      command.option("http3", "disable").option("http2",
        transport == TestTransport::H2 ? "force" : "disable");
    command.option("ca", temp.certPath)
      .option("issuer", issuerURL).option("resource", resource)
      .option("browser", "./zrestua")
      .option("requests", requests).option("jobs", jobs)
      .option("links", jobs).option("link-max", 1)
      .option("interval", interval).add("--verbose");
  }
  return command;
}

static void printOutput(const Child &child)
{
  ZuTestUtil::log(child.name, ':');
  unsigned offset = 0;
  while (offset < child.output.length()) {
    ZuCSpan tail{child.output.data() + offset, child.output.length() - offset};
    int eol = tail.find("\n");
    unsigned n = eol < 0 ? tail.length() : unsigned(eol);
    ZuTestUtil::log(ZuCSpan{tail.data(), n});
    offset += n + (eol >= 0);
  }
}

static void failureOutput(const Child &server, const Child &client)
{
  printOutput(server);
  printOutput(client);
}

static bool runPair(bool goClient, bool goServer, unsigned requests,
    unsigned jobs, ZuCSpan interval, ZuCSpan accessLifetime,
    bool expectRefresh, bool fractional, int transport)
{
  Zhttp::Test::TempDir temp;
  if (!temp.init("zrestmatrix") || !Zhttp::Test::writeLocalhostCert(
	temp, temp.certPath, temp.keyPath)) return false;
  static unsigned nextPort = ZrestITestPort::Matrix;
  unsigned port = Zhttp::Test::loopbackPort(nextPort++);
  if (!port) return false;
  Command serverCmd = serverCommand(
    goServer, port, temp, requests, accessLifetime, "1h", transport);
  Command clientCmd = clientCommand(
    goClient, port, temp, requests, jobs, interval, transport);
  Child server, client;
  if (!spawn(server, goServer ? "go server" : "zrestoauthd", serverCmd)) return false;
  bool ok = waitListening(server, monoMS() + ReadyTimeout * 1000);
  if (ok) ok = spawn(client, goClient ? "go client" : "zrestoauth", clientCmd);
  uint64_t deadline = monoMS() + CaseTimeout * 1000;
  if (ok) ok = waitChild(client, deadline);
  if (ok) ok = waitChild(server, deadline);
  else terminate(server);
  if (ok) {
    MatrixString summary;
    summary << "summary authorize=1 token=1 refresh=" <<
      (expectRefresh ? 1 : 0) <<
      " revoke=1 pong=" << requests;
    ok = server.output.find(summary) >= 0 &&
      (!expectRefresh || sequence(server.output));
    if (!goClient) ok = ok && pongIDs(client.output, requests);
    if (fractional) {
      int auth = client.output.find("event=authorize time_ns=");
      uint64_t tenthNS = 0;
      ok = ok && pacedWaves(client.output, 10, 2, tenthNS);
      if (auth < 0) ok = false;
      else {
	ZuBox<uint64_t> authNS;
	authNS.scan(client.output.data() + auth +
	  strlen("event=authorize time_ns="));
	ok = ok && tenthNS >= authNS + 90000000ULL;
      }
    }
  }
  terminate(server);
  terminate(client);
  if (!ok) failureOutput(server, client);
  return ok;
}

static bool runProbe(bool goServer, bool expiry)
{
  Zhttp::Test::TempDir temp;
  if (!temp.init("zrestprobe") || !Zhttp::Test::writeLocalhostCert(
	temp, temp.certPath, temp.keyPath)) return false;
  static unsigned nextPort = ZrestITestPort::MatrixEnd - 1;
  unsigned port = Zhttp::Test::loopbackPort(nextPort++);
  Command serverCmd = serverCommand(
    goServer, port, temp, 1000000, "1s", expiry ? "2s" : "1h",
    TestTransport::H1);
  if (expiry) serverCmd.option("state-limit", 1);
  MatrixString issuerURL, resource;
  issuerURL << "https://localhost:" << port << "/oauth2/ping";
  resource << "https://localhost:" << port << "/api/ping";
  Command probeCmd;
  probeCmd.add("./zrestprobe").option("issuer", issuerURL)
    .option("resource", resource).option("cert", temp.certPath)
    .option("browser", "./zrestua");
  if (expiry)
    probeCmd.add("--expiry");
  else if (!goServer)
    probeCmd.add("--authority").add("--second-app");
  Child server, probe;
  if (!spawn(server, goServer ? "go server" : "zrestoauthd", serverCmd)) return false;
  bool ok = waitListening(server, monoMS() + ReadyTimeout * 1000);
  if (ok) ok = spawn(probe, "zrestprobe", probeCmd);
  if (ok) ok = waitChild(probe, monoMS() + CaseTimeout * 1000);
  terminate(server);
  terminate(probe);
  if (!ok) failureOutput(server, probe);
  return ok;
}

static void runMatrix()
{
  ZuTestScopeRT(runMatrix);
#define RUN(name, expression) do { \
    if (interrupted) break; \
    ZuTestMgr::check(nullptr, (expression), name); \
  } while (0)
  RUN("zrestoauth to Go server", runPair(false, true, 2, 1, "2", "3s", true,
    false, TestTransport::H1));
  RUN("Go client to zrestoauthd", runPair(true, false, 2, 1, "2s", "1s", true,
    false, TestTransport::H1));
  RUN("zrestoauth to zrestoauthd", runPair(false, false, 2, 1, "2", "3s", true,
    false, TestTransport::H1));
  RUN("Go client to Go server", runPair(true, true, 2, 1, "2s", "1s", true,
    false, TestTransport::H1));
  RUN("concurrent zrestoauth to zrestoauthd", runPair(false, false, 8, 4, "2", "3s",
    true, false, TestTransport::H1));
  RUN("concurrent zrestoauth to Go", runPair(false, true, 8, 4, "2", "3s", true,
    false, TestTransport::H1));
  RUN("fractional zrestoauth pacing", runPair(false, false, 20, 2, "0.01", "5m",
    false, true, TestTransport::H1));
  RUN("zrestoauth HTTP/2", runPair(false, false, 1, 1, "0", "5m", false,
    false, TestTransport::H2));
  RUN("zrestoauth HTTP/3", runPair(false, false, 1, 1, "0", "5m", false,
    false, TestTransport::H3));
  RUN("zrestoauthd OAuth negative cases", runProbe(false, false));
  RUN("Go OAuth negative cases", runProbe(true, false));
  RUN("zrestoauthd bounded state expiry", runProbe(false, true));
#undef RUN
  if (interrupted) ZuCheckRT(!interrupted);
}

int main(int argc, char **argv)
{
  ZuTestUtil::parse(argc, argv);
#ifdef _WIN32
  std::cout << "1..0 # SKIP process fixture is not available on Windows\n";
  return 0;
#else
  struct sigaction action{};
  action.sa_handler = interrupt;
  sigemptyset(&action.sa_mask);
  sigaction(SIGINT, &action, nullptr);
  sigaction(SIGTERM, &action, nullptr);
  if (!exists("../interop/go/client") || !exists("../interop/go/server") ||
      !exists("./zrestprobe") || !exists("./zrestua")) {
    std::cout << "1..0 # SKIP Go interoperability fixtures unavailable\n";
    return 0;
  }
  ZiTest::init("zrestmatrix");
  ZuTestMain();
  ZuTestCall(runMatrix);
  if (interrupted) return 128 + interrupted;
  return 0;
#endif
}

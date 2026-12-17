//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifdef _WIN32
#include <process.h>
#else
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zof/ZuBox.hh>
#include <zof/ZuTestUtil.hh>

#include "ZiTestDir.hh"
#include "../test/ZcompTestData.hh"
#include "zcomppeerio.hh"

using namespace ZuTestUtil;
using namespace Zcomp;
using ZcompTest::Bytes;

static bool runPeer(
    const char *exec, unsigned kind, const char *mode,
    const Zi::Path &input, const Zi::Path &output, unsigned expected)
{
  const char kindArg[] = {char('0' + kind), '\0'};
  ZtString<> count;
  count << ZuBoxed(expected);
  ZtString<> inputName{input}, outputName{output};
  const char *args[]{
    exec, kindArg, mode, inputName.data(), outputName.data(), count.data(), nullptr
  };
#ifdef _WIN32
  return _spawnv(_P_WAIT, exec, args) == 0;
#else
  auto pid = fork();
  if (pid < 0) return false;
  if (!pid) {
    execv(exec, const_cast<char *const *>(args));
    _exit(127);
  }
  int status = 0;
  pid_t result;
  do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
  return result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

static void exchange(
    Codec &codec, const char *peer, unsigned kind, const Zi::Path &directory,
    ZuBSpan plain, bool features)
{
  ZuTestScopeRT(exchange);
  auto in = ZiFile::append(directory, "plain");
  auto wire = ZiFile::append(directory, "encoded");
  auto out = ZiFile::append(directory, "decoded");
  auto n = unsigned(plain.length());
  ZuCheckRT(ZcompPeerIO::write(in, plain), log_("write original input"));
  if (features) {
    auto encoded = runPeer(peer, kind, "features", in, wire, n);
    ZuCheckRT(encoded, log_("peer encodes optional frame fields"));
    if (!encoded) return;
  } else {
    auto bound = codec.compressLen(n);
    ZuCheckRT(bound > 0, log_("plugin capacity for ", n, " bytes"));
    if (bound <= 0) return;
    Bytes compressed(bound, bound);
    auto count = codec.compress(compressed, plain);
    auto wrote = count > 0 && count <= bound &&
      ZcompPeerIO::write(wire, {compressed.data(), uint64_t(count)});
    ZuCheckRT(wrote, log_("write plugin encoding for ", n, " bytes"));
    if (!wrote) return;
    Bytes output;
    ZuCheckRT(runPeer(peer, kind, "decode", wire, out, n) &&
      ZcompPeerIO::read(out, output) && ZuBSpan{output} == plain,
      log_("peer decodes plugin encoding for ", n, " bytes"));
    auto encoded = runPeer(peer, kind, "encode", in, wire, n);
    ZuCheckRT(encoded, log_("peer encodes ", n, " bytes"));
    if (!encoded) return;
  }

  Bytes compressed;
  auto read = ZcompPeerIO::read(wire, compressed);
  ZuCheckRT(read && compressed.length(), log_("read upstream encoding"));
  if (!read || !compressed.length()) return;
  Bytes output(n, n);
  ZuCheckRT(codec.decompressLen(compressed) >= n, log_("upstream frame capacity"));
  ZuCheckRT(codec.decompress(output, compressed) == n && ZuBSpan{output} == plain,
    log_("plugin decodes peer encoding for ", n, " bytes, optional fields ", features));
  if (features) {
    if (n) ZuCheckRT(codec.decompress({output.data(), n - 1}, compressed) == Error::Capacity,
      log_("short capacity with optional fields"));
    compressed[compressed.length() - 1] ^= 0x80;
    ZuCheckRT(codec.decompress(output, compressed) == Error::Invalid,
      log_("corrupt upstream content checksum"));
  }
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  auto peer = getenv("ZCOMP_PEER");
  ZuCHECK(peer);
  if (!peer) return 1;
  ZiTestDir fixture;
  auto created = fixture.init("zcomp-interop") == Zi::OK;
  ZuCHECK(created);
  if (!created) return 1;

  Bytes plain(262145, 262145);
  using Ref = ZmRef<Codec>;
  {
    ZuTestRT(exchangeMatrix);
    for (unsigned kind = 0; kind < 3; ++kind) {
      auto path = getenv(ZcompTest::Modules[kind]);
      ZuCheckRT(path, log_("plugin ", ZcompTest::Names[kind]));
      if (!path) return 1;
      auto loaded = Codec::load(Zi::Path{path});
      ZuCheckRT(loaded.is<Ref>(), log_("load ", path));
      if (!loaded.is<Ref>()) return 1;
      auto codec = ZuMv(loaded.p<Ref>());
      ZuTestCallRT(exchange, *codec, peer, kind, fixture.path(), ZuBSpan{}, false);
      ZcompTest::fill(plain, false);
      auto repetitive = ZuBSpan{plain.data(), 4096};
      ZuTestCallRT(exchange, *codec, peer, kind, fixture.path(), repetitive, false);
      ZcompTest::fill(plain, true);
      ZuTestCallRT(exchange, *codec, peer, kind, fixture.path(), ZuBSpan{plain}, false);
      if (kind) {
        // Match across a 64 KiB block boundary within LZ4's 16-bit offset range.
        enum { History = 60000 };
        auto length = plain.length();
        for (unsigned i = History; i < length; ++i) plain[i] = plain[i - History];
        ZuTestCallRT(exchange, *codec, peer, kind, fixture.path(), ZuBSpan{plain}, true);
        ZuTestCallRT(exchange, *codec, peer, kind, fixture.path(), ZuBSpan{}, true);
      }
    }
  }
}

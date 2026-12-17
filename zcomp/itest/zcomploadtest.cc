//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZiFile.hh>

#include "../test/ZcompTestData.hh"

using namespace ZuTestUtil;
using namespace Zcomp;

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  using Ref = ZmRef<Codec>;
  Ref instances[3][2];
  ZuCHECK(Codec::load(Zi::Path{"unknown-plugin"}).is<ZeException>());
  {
    ZuTestRT(loadAndRoundTrip);
    for (unsigned i = 0; i < 3; ++i) {
      auto kind = ZcompTest::Kinds[i];
      ZuCheckRT(Kind::name(kind) == ZuCSpan{ZcompTest::Names[i]});
      ZuCheckRT(Kind::lookup(ZcompTest::Names[i]) == kind);
      auto path = getenv(ZcompTest::Modules[i]);
      ZuCheckRT(path);
      if (!path) return 1;
      auto name = Zi::Path{path};
      auto absent = ZiFile::append("absent-zcomp-test-directory", ZiFile::leafname(name));
      ZuCheckRT(Codec::load(absent).is<ZeException>(), log_("module missing before binding"));
      for (auto &instance : instances[i]) {
        auto loaded = Codec::load(name);
        ZuCheckRT(loaded.is<Ref>(), log_("initialize ", path));
        if (!loaded.is<Ref>()) return 1;
        instance = ZuMv(loaded.p<Ref>());
        ZuCheckRT(instance->kind() == kind);
      }
      auto conflicting = ZiFile::append(ZiFile::dirname(name),
        ZiFile::append(".", ZiFile::leafname(name)));
      ZuCheckRT(Codec::load(conflicting).is<ZeException>(), log_("path conflict after binding"));
      ZuCheckRT(instances[i][0].ptr() != instances[i][1].ptr());
    }

    constexpr uint8_t Plain[] = {1, 2, 3, 4};
    uint8_t encoded[256], decoded[sizeof(Plain)];
    for (auto &pair : instances) {
      auto count = pair[0]->compress(encoded, Plain);
      ZuCheckRT(count > 0 && count <= sizeof(encoded));
      if (count <= 0 || count > sizeof(encoded)) continue;
      pair[0]->final();
      pair[0]->final();
      ZuCheckRT(pair[1]->decompress(decoded, {encoded, uint64_t(count)}) == sizeof(Plain) &&
        ZuBSpan{decoded} == ZuBSpan{Plain}, log_("independent instance after finalization"));
      pair[1]->final();
    }
  }
}

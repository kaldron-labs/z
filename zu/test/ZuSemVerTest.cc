//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuSemVer.hh>
#include <zof/ZuArray.hh>
#include <zof/ZuTestUtil.hh>

using namespace ZuTestUtil;

void version()
{
  ZuTestScope(version);
  ZuAssert(sizeof(ZuSemVer) == sizeof(uint64_t));
  ZuAssert(ZuSemVer(Z_VMAJOR, Z_VMINOR, Z_VPATCH).value() == Z_VERSION);
  ZuAssert(ZuSemVer(1, 0, 0).value() == (uint64_t(1)<<42));
  ZuAssert(ZuSemVer(0, 1, 0).value() == (uint64_t(1)<<21));
  ZuAssert(ZuSemVer(0, 0, 1).value() == 1);
  ZuCheck(ZuSemVer(Z_VERNAME).value() == Z_VERSION);
  ZuSemVer v{uint64_t(10)<<42};
  ZuCheck(v.major() == 10 && v.minor() == 0 && v.patch() == 0);
  ZuCArray<3 * Zu_ulen<unsigned>() + 3> s;
  s << v;
  ZuCheck(s == "10.0.0");
  ZuCheck(v.scan("12.34.567") == 9);
  ZuCheck(v == ZuSemVer(12, 34, 567));
  ZuCheck(uint64_t(v) == ((uint64_t(12)<<42) | (uint64_t(34)<<21) | 567));
  ZuCheck(v > ZuSemVer(12, 34, 566));
  ZuCheck(v < ZuSemVer(12, 35, 0));
  ZuCheck(v.hash() == ZuSemVer("12.34.567").hash());
  ZuCheck(v.hash() == ZuHash<uint64_t>::hash(v.value()));
  ZuCheck(ZuSemVer(1, 0, 0) > ZuSemVer(0, 2097151, 2097151));
  ZuCheck(ZuSemVer(0, 1, 0) > ZuSemVer(0, 0, 2097151));
  ZuCheck(ZuSemVer(0, 2097152, 2097152).value() == 0);
  ZuCheck(ZuSemVer(UINT64_MAX).value() == 0x7fffffffffffffffULL);
  v.value(uint64_t(1)<<63);
  ZuCheck(v.value() == 0);
  v = "0.0.0";
  ZuCheck(v.value() == 0);
  ZuCheck(v.scan("2097151.2097151.2097151") == 23);
  ZuCheck(v.value() == 0x7fffffffffffffffULL);
  ZuCheck(v == ZuSemVer(2097151, 2097151, 2097151));
  s.length(0);
  s << v;
  ZuCheck(s == "2097151.2097151.2097151");
  for (auto bad : {"", "1", "1.2", "1..3", "-1.2.3", "2097152.0.0",
      "1.2097152.0", "1.0.2097152", "999999999999.0.0"}) {
    ZuCHECK(!v.scan(bad), bad);
    ZuCHECK(v.value() == 0x7fffffffffffffffULL, bad);
  }
  ZuCheck(v.scan(ZuCSpan{"1.2.3/end", 9}) == 5);
  ZuCheck(v == ZuSemVer(1, 2, 3));
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(version);
}

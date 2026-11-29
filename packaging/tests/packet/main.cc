//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <stdio.h>
#include <dlfcn.h>

#include <zlib/ZpktPlugin.hh>
#include <zlib/ZutcpChecksum.hh>

int main(int argc, char **argv)
{
  const uint8_t sample[]{0x12, 0x34};
  if (Zutcp::TCPChecksum::sum(sample, sizeof(sample)) != 0x1234) return 1;
  for (int i = 1; i < argc; ++i) {
    auto *module = dlopen(argv[i], RTLD_NOW | RTLD_LOCAL);
    if (!module) {
      fprintf(stderr, "%s: %s\n", argv[i], dlerror());
      return 2;
    }
    bool found = dlsym(module, ZpktPluginFnSym) != nullptr;
    dlclose(module);
    if (!found) {
      fprintf(stderr, "%s has no %s entry point\n", argv[i], ZpktPluginFnSym);
      return 3;
    }
  }
}

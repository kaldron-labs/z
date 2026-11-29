//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z Type Library

#include <zlib/ZtLib.hh>

ZtExtern const char ZtLib[] = "@(#) Z Type Library v" Z_VERNAME;

#ifdef _WIN32
#include <zlib/ZtPlatform.hh>
#include <zlib/ZtScratch.hh>
#include <zlib/ZtString.hh>

namespace Zt {

ZuDerive(EnvWScratch, (ZtWString<ZtStringSharded<true,
  ZtStringHeapID<"Zt.EnvWString">>>));

void setenv(ZuCSpan name, const wchar_t *value)
{
  auto key = ZtScratch(EnvWScratch, name.length());
  key = name;
  _wputenv_s(key.data(), value ? value : L"");
}

wchar_t *getpath(const char *name)
{
  ZuCSpan name_{name};
  auto key = ZtScratch(EnvWScratch, name_.length());
  key = name_;
  return _wgetenv(key.data());
}

} // namespace Zt
#endif

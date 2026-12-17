//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#ifndef zcomppeerio_HH
#define zcomppeerio_HH

#include <zof/ZiFile.hh>
#include <zof/ZtArray.hh>

namespace ZcompPeerIO {

inline constexpr unsigned MaxSize = 4U << 20;

inline bool read(const Zi::Path &path, ZtBArray<> &bytes)
{
  ZiFile file{path, ZiFile::ReadOnly | ZiFile::GC};
  if (!file) return false;
  auto n = file.size();
  if (n < 0 || n > MaxSize) return false;
  bytes.length(n);
  return file.read(bytes.data(), n) == n;
}

inline bool write(const Zi::Path &path, ZuBSpan bytes)
{
  ZiFile file{path, ZiFile::Write | ZiFile::GC, 0600};
  return file && file.write(bytes.data(), bytes.length()) == Zi::OK && file.close() == Zi::OK;
}

} // ZcompPeerIO

#endif /* zcomppeerio_HH */

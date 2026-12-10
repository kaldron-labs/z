//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// owned temporary fixture directory

#ifndef ZiTestDir_HH
#define ZiTestDir_HH

#include <zof/ZuBox.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmPlatform.hh>

#include <zof/ZiFile.hh>

class ZiTestDir {
  ZiTestDir(const ZiTestDir &) = delete;
  ZiTestDir &operator =(const ZiTestDir &) = delete;
  ZiTestDir(ZiTestDir &&) = delete;
  ZiTestDir &operator =(ZiTestDir &&) = delete;

public:
  ZiTestDir() = default;
  ~ZiTestDir() { close(); }

  int init(ZuCSpan tag, ZeError *error = nullptr) {
    if (m_path) return Zi::OK;
    if (!tag || tag.find("/") >= 0 || tag.find("\\") >= 0) {
#ifdef _WIN32
      if (error) *error = ERROR_INVALID_NAME;
#else
      if (error) *error = EINVAL;
#endif
      return Zi::IOError;
    }

    static ZmAtomic<unsigned> counter = 0;
    auto root = ZiFile::tmpDir();
    for (;;) {
      Zi::Path leaf;
      leaf << "ZiTest." << tag << '.' << ZuBoxed(Zm::getPID())
        << '.' << ZuBoxed(++counter);
      auto candidate = ZiFile::append(root, leaf);
      ZeError err;
      if (ZiFile::mkdir(candidate, 0700, &err) == Zi::OK) {
        m_path = ZuMv(candidate);
        return Zi::OK;
      }
#ifdef _WIN32
      if (err.errNo() == ERROR_ALREADY_EXISTS) continue;
#else
      if (err.errNo() == EEXIST) continue;
#endif
      if (error) *error = err;
      return Zi::IOError;
    }
  }

  const Zi::Path &path() const { return m_path; }

  int close(ZeError *error = nullptr) {
    if (!m_path) return Zi::OK;
    int result = ZiFile::removeTree(m_path, error);
    if (result == Zi::OK) m_path = {};
    return result;
  }

private:
  Zi::Path	m_path;
};

#endif /* ZiTestDir_HH */

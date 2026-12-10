//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// temporary shared-memory ring name owned by its fixture

#ifndef ZiTestRing_HH
#define ZiTestRing_HH

#ifndef _WIN32
#include <sys/mman.h>
#endif

#include <zof/ZuBox.hh>

#include <zof/ZmAtomic.hh>
#include <zof/ZmPlatform.hh>

#include <zof/ZiPlatform.hh>

class ZiTestRing {
  ZiTestRing(const ZiTestRing &) = delete;
  ZiTestRing &operator =(const ZiTestRing &) = delete;
  ZiTestRing(ZiTestRing &&) = delete;
  ZiTestRing &operator =(ZiTestRing &&) = delete;

public:
  ZiTestRing() = default;
  explicit ZiTestRing(ZuCSpan tag) { init(tag); }
  ~ZiTestRing() { close(); }

  void init(ZuCSpan tag) {
    close();
    static ZmAtomic<unsigned> counter = 0;
    m_name << "ZiTest." << tag << '.' << ZuBoxed(Zm::getPID())
      << '.' << ZuBoxed(++counter);
  }

  const Zi::Name &name() const { return m_name; }

  void close() {
    if (!m_name) return;
#ifndef _WIN32
    for (const char *suffix : {".ctrl", ".data"}) {
      Zi::Path path;
      path << '/' << m_name << suffix;
      ::shm_unlink(path);
    }
#endif
    m_name = {};
  }

private:
  Zi::Name	m_name;
};

#endif /* ZiTestRing_HH */

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// test diagnostic logging

#ifndef ZiTest_HH
#define ZiTest_HH

namespace ZiTest {
  // The program identity must remain valid while the logger uses it.
  void init(const char *program);
}

#endif /* ZiTest_HH */

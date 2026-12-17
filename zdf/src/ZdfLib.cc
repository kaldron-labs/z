//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Z DataFrame Library

#include <zof/ZdfLib.hh>

ZdfExtern const char ZdfLib[] = "@(#) Z DataFrame Library v" Z_VERNAME;

#ifdef Zdf_TEST
#include <zof/ZmSpecific.hh>
#include <zof/ZdfTest.hh>

Zdf::TestState *&Zdf::testState()
{
  return ZmTLS<TestState *>();
}
#endif

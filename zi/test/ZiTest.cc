//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZiLog.hh>

#include "ZiTest.hh"

void ZiTest::init(const char *program)
{
  ZiLog::init(program);
  ZiLog::level(0);
  ZiLog::sink(ZiLog::fileSink(ZiSinkOptions{}.path("&2")));
  ZuTestUtil::diagnostic = [](ZuCSpan text) {
    ZiLOG(Info, ZiLog::program(), ZeString{text});
  };
}

//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZuPP.hh>
#include <zof/ZuReserved.hh>

using namespace ZuTestUtil;

#define ZuPP_ENUM_ITEM(x) x
#define ZuPP_TRUE(word) 1
#define ZuPP_FALSE(word) 0
#define ZuPP_INC(x) ((x) + 1)

enum {
  ZuPP_Eval(ZuPP_MapComma(ZuPP_ENUM_ITEM, ValueA, ValueB, ValueC))
};

void testPPMapAndStrip()
{
  ZuTestScope(testPPMapAndStrip);

  int ZuPP_Strip((strippedName)) = 7;
  ZuCheck(strippedName == 7);

  constexpr int deferred = ZuPP_Eval(ZuPP_Defer(ZuPP_INC)(41));
  ZuCheck(deferred == 42);

  ZuCheck(ValueA == 0);
  ZuCheck(ValueB == 1);
  ZuCheck(ValueC == 2);
}

void testReservedWords()
{
  ZuTestScope(testReservedWords);

  constexpr int isClass = ZuIfReserved(class, ZuPP_TRUE, ZuPP_FALSE);
  constexpr int isStruct = ZuIfReserved(struct, ZuPP_TRUE, ZuPP_FALSE);
  constexpr int isWidget = ZuIfReserved(widget, ZuPP_TRUE, ZuPP_FALSE);

  ZuAssert(isClass == 1);
  ZuAssert(isStruct == 1);
  ZuAssert(isWidget == 0);

  ZuCheck(isClass == 1);
  ZuCheck(isStruct == 1);
  ZuCheck(isWidget == 0);
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(testPPMapAndStrip);
  ZuTestCall(testReservedWords);
  return 0;
}

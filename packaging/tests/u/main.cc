//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZuLib.hh>
#include <zlib/zu_decimal.h>

int main()
{
  static_assert(Z_VERSION > 0);
  zu_decimal value{};
  if (zu_decimal_in(&value, "42.5") != 4) return 1;
  return zu_decimal_to_int(&value) == 42 && zu_decimal_round(&value) == 43 ? 0 : 2;
}

//  -*- mode:c; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <string.h>

#include <zof/zu_decimal.h>

int main(void)
{
  _Static_assert(sizeof(zu_decimal) == 16, "packed decimal");
  const int128_t whole = (int128_t)10000000000000000000ULL * 9;
  const char endpoint[] = "-99999999999999999999.999999999999999999";
  char output[sizeof endpoint];
  zu_decimal value;
  zu_decimal_from_int(&value, whole);
  if (zu_decimal_to_int(&value) != whole) return 1;
  if (zu_decimal_in(&value, endpoint) != sizeof endpoint - 1) return 2;
  if (zu_decimal_round(&value) != -((int128_t)10000000000000000000ULL * 10)) return 3;
  if (zu_decimal_out_len(&value) != sizeof endpoint) return 4;
  if (zu_decimal_out(output, sizeof output, &value) != output + sizeof output - 1)
    return 5;
  return strcmp(output, endpoint) != 0;
}

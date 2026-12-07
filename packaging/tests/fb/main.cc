//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include "record.hh"

int main()
{
  Example::Record record{};
  record.value = 42;
  Zfb::Buffer bytes;
  if (Zfb::save(bytes, record) != Zfb::Error::OK || !Zfb::verify<Example::Record>(bytes))
    return 1;
  return Zfb::handler<Example::Record>(bytes).ctor().value == 42 ? 0 : 2;
}

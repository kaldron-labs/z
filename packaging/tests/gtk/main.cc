//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZGtkApp.hh>
#include <zlib/ZGtkTreeModel.hh>
#include <zlib/ZGtkValue.hh>

int main()
{
  ZGtk::App app;
  app.i18n("zframework", ".");
  ZGtk::Value value{G_TYPE_INT};
  value.set_int(42);
  return value.get_int() == 42 ? 0 : 1;
}

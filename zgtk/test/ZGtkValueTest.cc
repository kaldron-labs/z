//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>
#include <zof/ZtFmt.hh>
#include <zof/ZfStruct.hh>
#include <zof/ZGtkTreeModel.hh>
#include <zof/ZGtkValue.hh>

using namespace ZuTestUtil;

struct Row { int id, count; };
ZfStruct(, Row, (id,, Int32), (count,, Int32));

struct Model : public ZGtk::TreeArray<Model, Row *, Row> {
  Row *data(Row *row) const { return row; }
  ZtVFmt fmt(unsigned) const { return {}; }
};

static void columns()
{
  ZuTestScope(columns);
  Model model{};
  Row row{3, 42};
  GtkTreeIter iter{};
  new (&iter) Row *{&row};
  ZGtk::Value id, count;
  ZuCheck(model.get_n_columns() == 2);
  model.get_value(&iter, 0, &id);
  model.get_value(&iter, 1, &count);
  ZuCheck(ZuCSpan{id.get_string()} == "3");
  ZuCheck(ZuCSpan{count.get_string()} == "42");
}

static void value()
{
  ZuTestScope(value);
  ZGtk::Value v{G_TYPE_INT};
  v.set_int(42);
  ZuCHECK(v.get_int() == 42, "integer value round trip");
  v.unset();
  ZuCHECK(!G_VALUE_TYPE(&v), "unset clears the type");
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(value);
  ZuTestCall(columns);
  return 0;
}

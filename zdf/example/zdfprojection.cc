//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zdfexample.hh"

using namespace ZuFieldProp;

struct Trade {
  uint64_t	sequence;
  double	price;
  uint64_t	quantity;
};
ZfStruct(, Trade,
  (sequence,	(Ctor<0>, Series, Index, Delta),	UInt64),
  (price,	(Ctor<1>, Series),			Float),
  (quantity,	(Ctor<2>, Series, Delta),		UInt64));

using namespace Zdf;

static int followTrade(Store &store)
{
  FrameWriter<Trade> writer;
  return zdfexample::wait<int>([&store, &writer](auto done) {
    auto schema = ZfSchema<Trade>::instance();
    store.openDF({"market", "trades"}, {1, 0, 0}, schema, OpenMode::CreateIfMissing,
      [&writer, schema, done](auto frame) {
	if (!frame) { done(1); return; }
	if (!frame->bind(schema).write([frame, &writer, done](auto ready) {
	  writer = ZuMv(ready);
	  if (!writer.write({10, 101.5, 5}) || !writer.write({20, 102.5, 7})) return;
	  const SeriesIndex selection[]{
	    frame->seriesIndex("price"), frame->seriesIndex("quantity")
	  };
	  frame->followBy(frame->seriesIndex("sequence"), int128_t{20}, selection,
	    [&writer, done](FollowCtrl &ctrl, Offset offset, const ZfVTuple &tuple) {
	      auto fields = tuple.schema->fields;
	      auto price = fields[0]->get.get<ZfFieldTC::Float>(&tuple, 0);
	      auto quantity = fields[1]->get.get<ZfFieldTC::UInt64>(&tuple, 1);
	      std::cout << price << ' ' << quantity << '\n';
	      if (offset == 2) ctrl.stop([&writer, done] { writer.stop([done] { done(0); }); });
	    },
	    [&writer] { writer.write({30, 103.5, 8}); },
	    [&writer, done](ZeException error) {
	      zdfexample::report(ZuMv(error));
	      writer.stop([done] { done(1); });
	    });
	}, [done](ZeException error) {
	  zdfexample::report(ZuMv(error));
	  done(1);
	})) done(1);
      });
  });
}

int main()
{
  return zdfexample::main("zdfprojection", followTrade);
}

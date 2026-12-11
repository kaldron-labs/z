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
  (price,	(Ctor<1>, Series),		Float),
  (quantity,	(Ctor<2>, Series, Delta),	UInt64));

using Frame = Zdf::DataFrame<Trade>;
using Sequence = ZfField(Trade, sequence);
using Price = ZfField(Trade, price);
using Quantity = ZfField(Trade, quantity);

struct Receiver {
  ZmRef<Frame::Writer>	writer;
  Zdf::StopFn		done;

  bool value(Frame::FollowCtrl &ctrl, Zdf::Offset offset, double price, ZuFixed qty) {
    std::cout << price << ' ' << qty << '\n';
    if (offset == 2) {
      ctrl.stop();
      writer->stop();
      done();
      return false;
    }
    return true;
  }
  void caughtUp() { writer->write(Trade{30, 103.5, 8}); }
  void error(ZeException error) { writer->fail(ZuMv(error)); }
};

int main()
{
  return zdfexample::main("zdfprojection", [](Zdf::Store &store) {
    return zdfexample::wait<int>([&store](auto done) {
      store.openDF<Trade, false, true>(0, "trades", [done](auto frame) {
	if (!frame) { done(1); return; }
	if (!frame->write([frame, done](auto writer) {
	  writer->write(Trade{10, 101.5, 5});
	  if (writer->failed()) return;
	  writer->write(Trade{20, 102.5, 7});
	  if (writer->failed()) return;
	  frame->template followBy<Sequence, Price, Quantity>(
	    ZuFixed{20, 0}, Receiver{writer, [done] { done(0); }});
	}, [done](ZeException error) {
	  zdfexample::report(ZuMv(error));
	  done(1);
	})) done(1);
      });
    });
  });
}

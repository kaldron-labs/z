//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zdfexample.hh"

using Column = ZdfDB::Column<ZdfDB::DecimalDecoder>;
using Done = ZmFn<void(int), ZmFnHeapID<"ZdfExample.Done">>;

struct Receiver {
  ZmRef<Column>		series;
  ZmRef<Column::Writer>	writer;
  Done			done;

  bool value(Column::Reader::Ctrl &ctrl, ZuDecimal value) {
    std::cout << value << '\n';
    if (value == 30) {
      ctrl.stop([series = series, writer = writer, done = done] {
	std::cout << "stopped\n";
	writer->stop([done] { done(0); });
      });
      return false;
    }
    return true;
  }
  void caughtUp() {
    std::cout << "caught up\n";
    writer->write(30);
  }
  void error(ZeException error) {
    zdfexample::report(ZuMv(error));
    writer->stop([series = series, done = done] { done(1); });
  }
};

int main()
{
  return zdfexample::main("zdffollow", [](ZdfDB::Store &store) {
    return zdfexample::wait<int>([&store](auto done) {
      store.openColumn<ZdfDB::DecimalDecoder, true>(0, "samples", [done](auto series) {
	if (!series) { done(1); return; }
	if (!series->write([series, done](auto writer) {
	  if (!writer->write(10) || !writer->write(20)) return;
	  series->follow(0, Receiver{series, writer, done});
	}, [done](ZeException error) {
	  zdfexample::report(ZuMv(error));
	  done(1);
	})) done(1);
      });
    });
  });
}

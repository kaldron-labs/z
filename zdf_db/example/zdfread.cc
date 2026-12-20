//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include "zdfexample.hh"

int main()
{
  return zdfexample::main("zdfread", [](ZdfDB::Store &store) {
    ZuDecimal values[2];
    return zdfexample::wait<int>([&store, &values](auto done) {
      store.openColumn<ZdfDB::DecimalDecoder, true>(0, "samples", [&values, done](auto series) {
	if (!series) { done(1); return; }
	auto failed = [done](ZeException error) {
	  zdfexample::report(ZuMv(error));
	  done(1);
	};
	if (!series->write([series, &values, done, failed](auto writer) {
	  if (!writer->write(10) || !writer->write(20) || !writer->write(30))
	    return;
	  writer->stop([series, &values, done, failed] {
	    auto read = [&values, done, failed](ZdfDB::ReadResult result) {
	      if (result.is<ZeException>()) {
		failed(ZuMv(result.p<ZeException>()));
		return;
	      }
	      auto range = result.p<ZdfDB::ReadRange>();
	      if (range.filled != 2) { done(1); return; }
	      std::cout << values[0] << ' ' << values[1] << " next=" << range.next << '\n';
	      done(0);
	    };
	    series->read(0, ZuSpan<ZuDecimal>{values}, ZuMv(read));
	  });
	}, failed)) done(1);
      });
    });
  });
}

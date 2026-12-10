//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZuTestUtil.hh>

#include <zof/ZdfCompress.hh>

using namespace ZuTestUtil;

template <typename Decoder>
static bool roundTrip() {
  using Encoder = Zdf::Encoder<Decoder>;

  uint8_t p[4096], n[4096];
  for (int64_t i = 0; i < 63; i++) {
    int64_t j = 1; j <<= i;
    {
      Encoder pw{p, p + 4096};
      Encoder nw{n, n + 4096};
      for (int64_t k = 0; k < 10; k++) {
	for (unsigned l = 0; l < 10; l++) if (!pw.write(j + k)) return false;
	if (!pw.write(j + k + 1)) return false;
	if (!pw.write(j + k + 2)) return false;
	if (!pw.write(j + k + 4)) return false;
	if (!pw.write(j + k + 8)) return false;
	if (!pw.write(j + k * k)) return false;
	if (!nw.write(-(j + k))) return false;
	if (!nw.write(-(j + k + 1))) return false;
	if (!nw.write(-(j + k + 2))) return false;
	if (!nw.write(-(j + k + 4))) return false;
	if (!nw.write(-(j + k + 8))) return false;
	if (!nw.write(-(j + k * k))) return false;
      }
    }
    {
      Decoder pr{p, p + 4096};
      Decoder nr{n, n + 4096};
      int64_t v;
      for (int64_t k = 0; k < 10; k++) {
	for (unsigned l = 0; l < 10; l++) {
	  if (!pr.read(v) || v != (j + k)) return false;
	}
	if (!pr.read(v) || v != (j + k + 1)) return false;
	if (!pr.read(v) || v != (j + k + 2)) return false;
	if (!pr.read(v) || v != (j + k + 4)) return false;
	if (!pr.read(v) || v != (j + k + 8)) return false;
	if (!pr.read(v) || v != (j + k * k)) return false;
	if (!nr.read(v) || v != (-(j + k))) return false;
	if (!nr.read(v) || v != (-(j + k + 1))) return false;
	if (!nr.read(v) || v != (-(j + k + 2))) return false;
	if (!nr.read(v) || v != (-(j + k + 4))) return false;
	if (!nr.read(v) || v != (-(j + k + 8))) return false;
	if (!nr.read(v) || v != (-(j + k * k))) return false;
      }
    }
  }
  return true;
}

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  using namespace Zdf;
  ZuCHECK(roundTrip<Decoder>(), "integer codec round trip");
  ZuCHECK(roundTrip<DeltaDecoder<>>(), "delta codec round trip");
  ZuCHECK(roundTrip<DeltaDecoder<DeltaDecoder<>>>(), "delta-of-delta codec round trip");
  return 0;
}

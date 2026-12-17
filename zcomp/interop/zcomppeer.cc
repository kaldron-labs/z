//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <stdlib.h>

#include "zcomppeerio.hh"
#include "zcompreference.hh"

int main(int argc, char **argv)
{
  if (argc != 6) return 1;
  auto kind = ZuCSpan{argv[1]};
  if (kind.length() != 1 || kind[0] < '0' || kind[0] > '2') return 1;
  auto mode = ZuCSpan{argv[2]};
  bool encode = mode == "encode" || mode == "features";
  if (!encode && mode != "decode") return 1;
  ZcompReference peer{unsigned(kind[0] - '0')};
  if (!peer.ready()) return 1;
  ZtBArray<> input;
  if (!ZcompPeerIO::read(Zi::Path{argv[3]}, input)) return 1;
  char *end = nullptr;
  auto expected = strtoul(argv[5], &end, 10);
  if (end == argv[5] || *end || expected > ZcompPeerIO::MaxSize) return 1;
  auto bound = encode ? peer.compressLen(input.length()) : int64_t(expected);
  // The optional LZ4 fields add a content size and a checksum per block.
  if (mode == "features") bound += 1024;
  if (bound < 0 || bound > ZcompPeerIO::MaxSize) return 1;
  ZtBArray<> output(bound, bound);
  auto n = encode ? peer.compress(output, input, mode == "features") :
    peer.decompress(output, input);
  if (n < 0 || n > bound) return 1;
  return !ZcompPeerIO::write(Zi::Path{argv[4]}, {output.data(), uint64_t(n)});
}

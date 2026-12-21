//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// OpenPGM multicast configuration

#ifndef ZmqPGM_HH
#define ZmqPGM_HH

#ifndef ZmqLib_HH
#include <zof/ZmqLib.hh>
#endif

#include <zof/ZmqProtocol.hh>

namespace Zmq {

struct PGMCf : ProtocolCf {
  const char	*network = nullptr; // interface;group
  int		port = 0;
  int		udp = 0; // zero selects native PGM
  int		window = 1024;
  int		rate = 0;

  PGMCf(const char *network, int port, int udp = 0) :
    network{network}, port{port}, udp{udp} { }
};

}

extern "C" ZuExport_API Zmq::Protocol *ZmqProtocol();

#endif

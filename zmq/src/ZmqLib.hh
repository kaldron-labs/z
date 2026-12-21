//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// Publish and subscribe messaging

#ifndef ZmqLib_HH
#define ZmqLib_HH

#include <zof/ZuLib.hh>

#ifdef _WIN32

#ifdef Zmq_EXPORTS
#define ZmqAPI ZuExport_API
#define ZmqExplicit ZuExport_Explicit
#else
#define ZmqAPI ZuImport_API
#define ZmqExplicit ZuImport_Explicit
#endif
#define ZmqExtern extern ZmqAPI

#else

#define ZmqAPI ZuExport_API
#define ZmqExplicit ZuExport_Explicit
#define ZmqExtern extern ZmqAPI

#endif

namespace Zmq {

ZmqExtern void lib_init(); // can be called repeatedly

}

#endif /* ZmqLib_HH */

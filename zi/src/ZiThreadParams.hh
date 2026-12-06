//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// ZmThread configuration

#ifndef ZiThreadParams_HH
#define ZiThreadParams_HH

#ifndef ZiLib_HH
#include <zof/ZiLib.hh>
#endif

#include <limits.h>

#include <zof/ZmThread.hh>

#include <zof/ZtEnum.hh>

#include <zof/ZfCf.hh>

namespace ZmThreadPriority {
  using T = int8_t;
  ZtEnumMap(ZiAPI, ZmThreadPriority, Map, "RealTime", "High", "Normal", "Low");
}

using ZiThreadP = ZmThreadParams;
ZfStruct(ZiAPI, (ZiThreadP, Cf),
  ((stackSize, Fn),	(Mutable, (Range<16384U, INT_MAX>)),		UInt32),
  ((priority, Fn),	(Mutable, (Enum<ZmThreadPriority::Map>)),	Int32),
  ((partition, Fn),	(Mutable),					UInt32),
  ((cpuset, Fn),	(Mutable),					String));

inline ZmThreadParams ZiThreadParams(
    const ZfCf::AnyNode *cf, ZmThreadParams params = {})
{
  if (cf) ZfCf::handler<ZmThreadParams>(cf).update(params);
  return params;
}

#endif /* ZiThreadParams_HH */
